#include "DecoderLlvmReference.hpp"
#include "RdnaDecoder/RdnaImageOpDecoder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace ShaderRecompiler;
using namespace DecoderLlvmReference;

namespace {

constexpr std::uint32_t EndProgram = 0xbf810000u;
constexpr std::array<std::string_view, 7> SdwaSelects{"BYTE_0", "BYTE_1", "BYTE_2", "BYTE_3", "WORD_0", "WORD_1", "DWORD"};
constexpr std::array<std::string_view, 3> SdwaUnused{"UNUSED_PAD", "UNUSED_SEXT", "UNUSED_PRESERVE"};
constexpr std::array<std::string_view, 4> OutputModifiers{"", "mul:2", "mul:4", "div:2"};
constexpr std::array<std::string_view, 5> ScalarMemoryNames{"s_load", "s_store", "s_buffer", "s_scratch", "s_atomic"};
constexpr std::array<std::string_view, 7> ReturningDataShare{"_rtn", "_read", "_ordered_count", "_append", "_consume", "_swizzle", "permute"};
constexpr std::array<std::string_view, 3> WaitCounters{"vmcnt", "expcnt", "lgkmcnt"};
constexpr std::array<std::string_view, 3> InterpolationParameters{"p10", "p20", "p0"};
constexpr std::array<std::string_view, 8> ImageDimensions{"", "1D", "1D_ARRAY", "2D", "3D", "2D_ARRAY", "2D_MSAA", "2D_MSAA_ARRAY"};

constexpr std::array<Op, 5> ShufflesSecondSource{Op::VSubrevNcU32, Op::VSubrevCoCiU32, Op::VLshlrevB32, Op::VLshrrevB32, Op::VAshrrevI32};
constexpr std::array<Op, 3> MixedPrecision{Op::VFmaF32, Op::VMadMixloF16, Op::VMadMixhiF16};
constexpr std::array<Op, 4> SelectsThirdSource{Op::VAlignbitB32, Op::VAlignbyteB32, Op::VMadU32U16, Op::VMadI32I16};
constexpr std::size_t SampleNameStart = 6u;
constexpr std::array<std::uint32_t, 8> GradientCounts{0u, 1u, 1u, 2u, 3u, 2u, 2u, 2u};

struct SampleSuffix {
    std::string_view name;
    std::uint32_t flags;
};

constexpr std::array<SampleSuffix, 10> SampleSuffixes{{
    {"c", RdnaImageSampleFlagCompare},
    {"l", RdnaImageSampleFlagLod},
    {"b", RdnaImageSampleFlagBias},
    {"d", RdnaImageSampleFlagDerivative},
    {"cd", RdnaImageSampleFlagDerivative | RdnaImageSampleFlagCd},
    {"o", RdnaImageSampleFlagOffset},
    {"lz", RdnaImageSampleFlagLevelZero},
    {"cl", RdnaImageSampleFlagLodClamp},
    {"g16", RdnaImageSampleFlagG16},
    {"a", RdnaImageSampleFlagAdjust},
}};

std::uint32_t Number(std::string_view text) {
    return static_cast<std::uint32_t>(std::strtoll(std::string(text).c_str(), nullptr, 0));
}

bool IsNumber(std::string_view text) {
    return !text.empty() && std::isdigit(static_cast<unsigned char>(text.front() == '-' && text.size() > 1u ? text[1] : text.front())) != 0;
}

std::uint32_t RegisterCount(std::string_view text) {
    if (text == "vcc" || text == "exec") return 2u;
    const auto bracket = text.find('[');
    const auto colon = text.find(':', bracket == std::string_view::npos ? 0u : bracket);
    if (bracket == std::string_view::npos || colon == std::string_view::npos) return 1u;
    return Number(text.substr(colon + 1u, text.size() - colon - 2u)) - Number(text.substr(bracket + 1u, colon - bracket - 1u)) + 1u;
}

struct Modifier {
    std::string_view text;
    bool read = false;
};

struct Reading {
    std::string_view mnemonic;
    std::vector<std::string_view> operands;
    std::vector<Modifier> modifiers;
    std::string_view scalarOffset = "0";

    bool has(std::string_view name) {
        const auto modifier = std::ranges::find(modifiers, name, &Modifier::text);
        if (modifier == modifiers.end()) return false;
        modifier->read = true;
        return true;
    }

    std::optional<std::string_view> value(std::string_view key) {
        for (auto& modifier : modifiers) {
            if (!modifier.text.starts_with(key) || modifier.text.size() <= key.size() || modifier.text[key.size()] != ':') continue;
            modifier.read = true;
            return modifier.text.substr(key.size() + 1u);
        }
        return std::nullopt;
    }

    std::uint32_t number(std::string_view key, std::uint32_t missing) {
        const auto text = value(key);
        return text ? Number(*text) : missing;
    }

    std::vector<std::uint32_t> list(std::string_view key) {
        std::vector<std::uint32_t> numbers;
        const std::string_view text = value(key).value_or(std::string_view{});
        for (const char c : text) {
            if (std::isdigit(static_cast<unsigned char>(c)) != 0) numbers.push_back(static_cast<std::uint32_t>(c - '0'));
        }
        return numbers;
    }

    bool ignore(std::string_view text) {
        if (const auto modifier = std::ranges::find(modifiers, text, &Modifier::text); modifier != modifiers.end()) {
            modifiers.erase(modifier);
            return true;
        }
        const auto operand = std::ranges::find(operands, text);
        if (operand == operands.end()) return false;
        operands.erase(operand);
        return true;
    }
};

Reading Read(std::string_view text) {
    Reading reading;
    int depth = 0;
    bool operandsEnded = false;
    std::size_t start = 0;
    const auto finish = [&](std::size_t end, bool comma) {
        const auto token = text.substr(start, end - start);
        start = end + 1u;
        if (token.empty()) return;
        const auto colon = token.find(':');
        const bool modifier = colon != std::string_view::npos && colon < token.find('[');
        if (reading.mnemonic.empty()) reading.mnemonic = token;
        else if (operandsEnded || modifier) reading.modifiers.push_back({token});
        else reading.operands.push_back(token);
        operandsEnded = !comma && (operandsEnded || modifier || (!reading.operands.empty() && !reading.mnemonic.starts_with("exp")));
    };
    for (std::size_t at = 0; at < text.size(); ++at) {
        const char c = text[at];
        depth += (c == '[' || c == '(') - (c == ']' || c == ')');
        if (depth != 0 || (c != ',' && c != ' ')) continue;
        const bool comma = c == ',';
        finish(at, comma);
        if (comma) {
            while (at + 1u < text.size() && text[at + 1u] == ' ') start = ++at + 1u;
        }
    }
    finish(text.size(), false);
    const bool scalarMemory = std::ranges::any_of(ScalarMemoryNames, [&](std::string_view name) { return reading.mnemonic.starts_with(name); });
    if (scalarMemory && IsNumber(reading.operands.back())) {
        reading.scalarOffset = reading.operands.back();
        reading.operands.back() = "null";
    }
    return reading;
}

std::string RegisterName(std::string_view text) {
    if (text == "vcc") return "vcc_lo";
    if (text == "exec") return "exec_lo";
    const auto bracket = text.find('[');
    if (bracket == std::string_view::npos) return std::string(text);
    return std::string(text.substr(0u, bracket)) + std::string(text.substr(bracket + 1u, text.find(':') - bracket - 1u));
}

std::string Name(const RdnaOperand& operand) {
    switch (operand.kind) {
        case RdnaOperandKind::ScalarRegister: return "s" + std::to_string(operand.reg);
        case RdnaOperandKind::VectorRegister: return "v" + std::to_string(operand.reg);
        case RdnaOperandKind::VccLo: return "vcc_lo";
        case RdnaOperandKind::VccHi: return "vcc_hi";
        case RdnaOperandKind::ExecLo: return "exec_lo";
        case RdnaOperandKind::ExecHi: return "exec_hi";
        case RdnaOperandKind::Scc: return "src_scc";
        case RdnaOperandKind::Null: return "null";
        case RdnaOperandKind::VccZ: return "src_vccz";
        case RdnaOperandKind::ExecZ: return "src_execz";
        case RdnaOperandKind::M0: return "m0";
        case RdnaOperandKind::PopsExitingWaveId: return "src_pops_exiting_wave_id";
        case RdnaOperandKind::SrcSharedBase: return "src_shared_base";
        case RdnaOperandKind::SrcSharedLimit: return "src_shared_limit";
        case RdnaOperandKind::SrcPrivateBase: return "src_private_base";
        case RdnaOperandKind::SrcPrivateLimit: return "src_private_limit";
        default: return "";
    }
}

bool IsConstant(const RdnaOperand& operand) {
    return operand.kind == RdnaOperandKind::LiteralConstant || operand.kind == RdnaOperandKind::IntegerInlineConstant || operand.kind == RdnaOperandKind::FloatInlineConstant;
}

std::uint32_t HalfBits(float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value) + 0x1000u;
    return ((bits >> 16u) & 0x8000u) | ((((bits >> 23u) & 0xffu) - 112u) << 10u) | ((bits >> 13u) & 0x3ffu);
}

bool SameConstant(const RdnaInstruction& instruction, const RdnaOperand& operand, std::string_view text) {
    if (text.find('.') != std::string_view::npos) {
        const float value = std::strtof(std::string(text).c_str(), nullptr);
        return operand.kind == RdnaOperandKind::FloatInlineConstant && operand.value == std::bit_cast<std::uint32_t>(value);
    }
    if (!IsNumber(text)) return false;
    const auto value = Number(text);
    if (operand.kind == RdnaOperandKind::FloatInlineConstant) return HalfBits(std::bit_cast<float>(operand.value)) == value;
    if (instruction.family == RdnaInstructionFamily::SOPK && operand.value != value) return (operand.value & 0xffffu) == value && ((static_cast<std::uint32_t>(operand.signedVal) ^ value) & 0xffffu) == 0u;
    if (static_cast<std::uint32_t>(operand.signedVal) != operand.value) return false;
    const bool halfLiteral = operand.kind == RdnaOperandKind::LiteralConstant && operand.value == instruction.rawWords.at(instruction.wordCount - 1u);
    return operand.value == value || (halfLiteral && (operand.value & 0xffffu) == value);
}

bool SameHardwareRegisterField(const RdnaOperand& operand, std::string_view text) {
    text = text.substr(6u, text.size() - 7u);
    const auto offsetAt = text.find(',');
    const std::uint32_t offset = (operand.value >> 6u) & 31u;
    const std::uint32_t width = ((operand.value >> 11u) & 31u) + 1u;
    if (!IsNumber(text) || (operand.value & 63u) != Number(text.substr(0u, offsetAt))) return false;
    if (offsetAt == std::string_view::npos) return offset == 0u && width == 32u;
    const auto widthAt = text.find(',', offsetAt + 1u);
    return offset == Number(text.substr(offsetAt + 1u, widthAt - offsetAt - 1u)) && width == Number(text.substr(widthAt + 1u));
}

bool SameOperand(const RdnaInstruction& instruction, const RdnaOperand& operand, std::string_view text) {
    if (text.starts_with("hwreg(")) return IsConstant(operand) && SameHardwareRegisterField(operand, text);
    bool sext = false;
    bool negate = false;
    bool absolute = false;
    if (text.starts_with("sext(")) {
        sext = true;
        text = text.substr(5u, text.size() - 6u);
    }
    if (text.starts_with("neg(")) {
        negate = true;
        text = text.substr(4u, text.size() - 5u);
    } else if (text.size() > 1u && text[0] == '-' && std::isdigit(static_cast<unsigned char>(text[1])) == 0) {
        negate = true;
        text.remove_prefix(1u);
    }
    if (text.starts_with('|')) {
        absolute = true;
        text = text.substr(1u, text.size() - 2u);
    }
    const bool packed = instruction.family == RdnaInstructionFamily::VOP3P && std::ranges::find(MixedPrecision, instruction.op) == MixedPrecision.end();
    if (!packed && (operand.sdwaSext != sext || operand.negate != negate || operand.absolute != absolute)) return false;
    if (IsConstant(operand)) return SameConstant(instruction, operand, text);
    return Name(operand) == RegisterName(text);
}

std::vector<const RdnaOperand*> OperandsInTextOrder(const RdnaInstruction& instruction, std::string_view mnemonic) {
    const auto& i = instruction;
    if (i.family == RdnaInstructionFamily::FLAT && mnemonic.find("atomic") != std::string_view::npos) return {&i.destination, &i.source0, &i.source2, &i.source1};
    if (i.family == RdnaInstructionFamily::FLAT && mnemonic.find("store") != std::string_view::npos) return {&i.source0, &i.destination, &i.source1};
    if (mnemonic.starts_with("s_setreg")) return {&i.source1, &i.source0};
    if (mnemonic == "ds_write_addtid_b32") return {&i.source1};
    if (i.family == RdnaInstructionFamily::DS && std::ranges::none_of(ReturningDataShare, [&](std::string_view part) { return mnemonic.find(part) != std::string_view::npos; })) return {&i.source0, &i.source1, &i.source2};
    return {&i.destination, &i.destination2, &i.source0, &i.source1, &i.source2, &i.source3};
}

std::size_t SourceIndex(const RdnaInstruction& instruction, const RdnaOperand& operand) {
    const std::array<const RdnaOperand*, 4> sources{&instruction.source0, &instruction.source1, &instruction.source2, &instruction.source3};
    return static_cast<std::size_t>(std::ranges::find(sources, &operand) - sources.begin());
}

bool IsUnprintedMemoryOperand(const RdnaInstruction& i, const RdnaOperand& operand, std::string_view mnemonic) {
    const bool scratch = i.family == RdnaInstructionFamily::FLAT && mnemonic.starts_with("scratch");
    if (&operand == &i.destination) return i.family == RdnaInstructionFamily::DS || (i.family == RdnaInstructionFamily::FLAT && mnemonic.find("atomic") != std::string_view::npos && !i.glc);
    if (scratch) return operand.kind == RdnaOperandKind::IntegerInlineConstant && operand.value == 0u;
    if (i.family == RdnaInstructionFamily::FLAT) return &operand == &i.source1 && operand.kind == RdnaOperandKind::VectorRegister && operand.reg == i.source0.reg + 1u;
    if (i.family == RdnaInstructionFamily::MIMG) return &operand == &i.source2 && !i.imageSampler;
    return (i.family == RdnaInstructionFamily::MUBUF || i.family == RdnaInstructionFamily::MTBUF) && &operand == &i.source0 && !i.idxen && !i.offen;
}

bool MayBeUnprinted(const RdnaInstruction& instruction, const RdnaOperand& operand, std::string_view mnemonic) {
    const auto name = Name(operand);
    const auto source = SourceIndex(instruction, operand);
    if (source < 4u && source >= instruction.sourceCount) return true;
    if (name.empty() && !IsConstant(operand)) return source == 4u;
    if (instruction.family >= RdnaInstructionFamily::VINTRP) return IsUnprintedMemoryOperand(instruction, operand, mnemonic);
    if (&operand == &instruction.destination) return name == (mnemonic.starts_with("v_cmpx") ? "exec_lo" : mnemonic.starts_with("s_cmp") || mnemonic.starts_with("s_bitcmp") ? "src_scc" : "null");
    if (instruction.op == RdnaOpcode::VMbcntLoU32B32 || instruction.op == RdnaOpcode::VMbcntHiU32B32) return &operand == &instruction.source2;
    return name == "src_scc" || name == "vcc_lo" || name == "exec_lo" || name == Name(instruction.destination);
}

const char* CompareOperandFields(const RdnaInstruction& instruction, std::string_view mnemonic) {
    using O = RdnaOperand;
    const auto family = instruction.family;
    const bool packed = family == RdnaInstructionFamily::VOP3P;
    const bool selects = packed || family == RdnaInstructionFamily::VOP3;
    const bool vector = selects || family == RdnaInstructionFamily::VOP1 || family == RdnaInstructionFamily::VOP2 || family == RdnaInstructionFamily::VOPC;
    const auto half = mnemonic.find("_d16_hi") != std::string_view::npos ? 5u : mnemonic.find("_d16") != std::string_view::npos && mnemonic.find("store") == std::string_view::npos ? 4u : 6u;
    const auto* shuffled = std::ranges::find(ShufflesSecondSource, instruction.op) == ShufflesSecondSource.end() ? &instruction.source0 : &instruction.source1;
    for (const auto* operand : {&instruction.destination, &instruction.destination2, &instruction.source0, &instruction.source1, &instruction.source2, &instruction.source3}) {
        const auto unset = [&](auto... fields) { return ((operand->*fields == RdnaOperand{}.*fields) && ...); };
        const bool destination = operand == &instruction.destination;
        if (!Name(*operand).empty() && !unset(&O::value, &O::signedVal)) return "a register with a value";
        if (operand->dpp || operand->dpp8 ? operand != shuffled || !vector : !unset(&O::dppCtrl, &O::dppRowMask, &O::dppBankMask, &O::dppBoundCtrl, &O::dppFetchInactive)) return "a DPP field";
        if (operand->dpp8 && (!operand->dpp || !unset(&O::dppRowMask, &O::dppBankMask, &O::dppBoundCtrl))) return "a DPP field";
        if (packed && !unset(&O::sdwaSext)) return "sext";
        if (packed && std::ranges::find(MixedPrecision, instruction.op) == MixedPrecision.end() && !unset(&O::absolute)) return "abs";
        if (vector && (operand->sdwaSel > 6u || (operand == &instruction.source2 && operand->sdwaSel != 6u && std::ranges::find(SelectsThirdSource, instruction.op) == SelectsThirdSource.end()))) return "data half";
        if (destination ? !unset(&O::negate, &O::negateHi, &O::absolute, &O::sdwaSext) : !unset(&O::clamp, &O::omod, &O::sdwaDstUnused, &O::explicitSdwaDst)) return "a field of another operand";
        if (!selects && instruction.op != RdnaOpcode::VPkFmacF16 && !unset(&O::opSel, &O::opSelHi)) return "op_sel";
        if (!packed && instruction.op != RdnaOpcode::VPkFmacF16 && !unset(&O::negateHi)) return "neg_hi";
        if (vector) continue;
        if (!unset(&O::negate, &O::absolute, &O::sdwaSext, &O::clamp, &O::omod, &O::sdwaDstUnused, &O::explicitSdwaDst)) return "a vector modifier";
        const bool data = destination || (family == RdnaInstructionFamily::DS && operand == &instruction.source1 && mnemonic.find("write") != std::string_view::npos);
        if (operand->sdwaSel != (data && family != RdnaInstructionFamily::MIMG && operand->kind == RdnaOperandKind::VectorRegister && mnemonic.find("format_d16_xy") == std::string_view::npos && mnemonic != "buffer_store_format_d16_hi_x" ? half : 6u) && !(destination && family == RdnaInstructionFamily::DS)) return "data half";
    }
    return nullptr;
}

std::optional<std::uint32_t> DppControl(Reading& reading) {
    if (const auto lanes = reading.list("quad_perm"); lanes.size() == 4u) return lanes[0] | lanes[1] << 2u | lanes[2] << 4u | lanes[3] << 6u;
    if (const auto lanes = reading.list("dpp8"); lanes.size() == 8u) {
        std::uint32_t control = 0;
        for (std::uint32_t lane = 0; lane < 8u; ++lane) control |= lanes[lane] << (lane * 3u);
        return control;
    }
    constexpr std::array<std::pair<std::string_view, std::uint32_t>, 5> counted{{{"row_shl", 0x100u}, {"row_shr", 0x110u}, {"row_ror", 0x120u}, {"row_share", 0x150u}, {"row_xmask", 0x160u}}};
    for (const auto& [name, base] : counted) {
        if (reading.value(name)) return base + reading.number(name, 0u);
    }
    if (reading.has("row_mirror")) return 0x140u;
    if (reading.has("row_half_mirror")) return 0x141u;
    return std::nullopt;
}

bool IsScalarJump(RdnaOpcode op) {
    return op == RdnaOpcode::SCallB64 || op == RdnaOpcode::SSubvectorLoopBegin || op == RdnaOpcode::SSubvectorLoopEnd;
}

bool SameBranch(const RdnaInstruction& instruction, std::string_view distance) {
    return instruction.branchTarget == 4u + static_cast<std::uint32_t>(static_cast<std::int16_t>(Number(distance))) * 4u;
}

const char* CompareProgramFlow(const RdnaInstruction& instruction, Reading& reading) {
    const std::uint32_t value = instruction.source0.value;
    if (reading.mnemonic == "s_waitcnt") {
        std::array<std::uint32_t, 3> counters{63u, 7u, 63u};
        const auto read = [&](std::string_view text) {
            const auto name = text.substr(0u, text.find('('));
            const auto counter = std::ranges::find(WaitCounters, name);
            if (counter == WaitCounters.end()) return false;
            counters[static_cast<std::size_t>(counter - WaitCounters.begin())] = Number(text.substr(name.size() + 1u));
            return true;
        };
        for (const auto text : reading.operands) {
            if (!read(text)) return "wait counter";
        }
        for (auto& modifier : reading.modifiers) modifier.read = read(modifier.text);
        return counters == std::array<std::uint32_t, 3>{(value & 15u) | ((value >> 10u) & 48u), (value >> 4u) & 7u, (value >> 8u) & 63u} ? nullptr : "wait counter";
    }
    if (reading.operands.size() > 1u) return "operand";
    const std::string_view text = reading.operands.empty() ? std::string_view("0") : reading.operands.front();
    if (!IsNumber(text) || value != (reading.mnemonic == "s_trap" ? Number(text) & 0xffu : Number(text))) return "immediate";
    return reading.mnemonic.find("branch") == std::string_view::npos || SameBranch(instruction, text) ? nullptr : "branch target";
}

const char* CompareOperands(const RdnaInstruction& instruction, const Reading& reading) {
    std::vector<std::string> texts;
    for (const auto text : reading.operands) {
        if (text == "off") continue;
        if (text.starts_with("attr")) {
            const auto dot = text.find('.');
            texts.emplace_back(text.substr(4u, dot - 4u));
            texts.push_back(std::to_string(std::string_view("xyzw").find(text[dot + 1u])));
        } else if (const auto parameter = std::ranges::find(InterpolationParameters, text); parameter != InterpolationParameters.end()) {
            texts.push_back(std::to_string(parameter - InterpolationParameters.begin()));
        } else if (text.starts_with("[v")) {
            std::size_t start = 1u;
            for (std::uint32_t component = 0; start < text.size(); ++component) {
                const auto end = std::min(text.find_first_of(",]", start), text.size() - 1u);
                const auto name = text.substr(start, end - start);
                if (component == 0u) texts.emplace_back(name);
                else if (name != "v" + std::to_string(instruction.imageNsaVectorRegisters.at(component - 1u))) return "NSA register";
                start = end + (text[end] == ',' ? 2u : 1u);
            }
        } else {
            texts.emplace_back(text);
        }
    }
    if (!texts.empty() && texts.back() == "vcc_lo" && reading.mnemonic.starts_with("v_cndmask") && !reading.mnemonic.ends_with("_e64")) texts.pop_back();
    std::size_t next = 0;
    for (const auto* operand : OperandsInTextOrder(instruction, reading.mnemonic)) {
        const auto source = SourceIndex(instruction, *operand);
        if (next < texts.size() && (source == 4u || source < instruction.sourceCount || instruction.op == RdnaOpcode::SVersion || instruction.op == RdnaOpcode::DsWriteAddtidB32) && SameOperand(instruction, *operand, texts[next])) ++next;
        else if (!MayBeUnprinted(instruction, *operand, reading.mnemonic)) return "operand";
    }
    if (next != texts.size()) return "operand";
    return !IsScalarJump(instruction.op) || SameBranch(instruction, texts.back()) ? nullptr : "branch target";
}

const char* CompareAluModifiers(const RdnaInstruction& instruction, Reading& reading) {
    const auto& destination = instruction.destination;
    std::vector<const RdnaOperand*> sources;
    for (const auto* source : {&instruction.source0, &instruction.source1, &instruction.source2, &instruction.source3}) {
        if (!Name(*source).empty() || IsConstant(*source)) sources.push_back(source);
    }
    if (destination.clamp != reading.has("clamp")) return "clamp";
    if (destination.omod >= OutputModifiers.size() || (destination.omod == 0u ? reading.value("mul") || reading.value("div") : !reading.has(OutputModifiers[destination.omod]))) return "output modifier";
    const bool vop3 = instruction.family == RdnaInstructionFamily::VOP3 || instruction.family == RdnaInstructionFamily::VOP3P;
    if (const auto text = reading.value("dst_sel"); text ? *text != SdwaSelects.at(destination.sdwaSel) : !vop3 && destination.sdwaSel != 6u) return "dst_sel";
    if (const auto text = reading.value("dst_unused"); text ? *text != SdwaUnused.at(destination.sdwaDstUnused) : !vop3 && destination.sdwaDstUnused != 2u) return "dst_unused";
    if (reading.value("src0_sel").value_or("DWORD") != SdwaSelects.at(instruction.source0.sdwaSel)) return "src0_sel";
    if (reading.value("src1_sel").value_or("DWORD") != SdwaSelects.at(instruction.source1.sdwaSel)) return "src1_sel";
    const auto control = DppControl(reading);
    const auto shuffled = std::ranges::find_if(sources, [](const RdnaOperand* source) { return source->dpp || source->dpp8; });
    if (control.has_value() != (shuffled != sources.end())) return "DPP";
    if (control) {
        const RdnaOperand& source = **shuffled;
        if (source.dppCtrl != *control || source.dpp8 != reading.value("dpp8").has_value()) return "DPP control";
        if (!source.dpp8 && (source.dppRowMask != reading.number("row_mask", 15u) || source.dppBankMask != reading.number("bank_mask", 15u) || source.dppBoundCtrl != reading.value("bound_ctrl").has_value())) return "DPP masks";
        if (source.dppFetchInactive != (reading.number("fi", 0u) == 1u)) return "DPP fetch inactive";
    }
    const bool packed = instruction.family == RdnaInstructionFamily::VOP3P;
    if (instruction.family != RdnaInstructionFamily::VOP3 && !packed) return nullptr;
    if (reading.mnemonic.starts_with("v_interp_")) return instruction.source1.opSel == reading.has("high") ? nullptr : "high";
    const auto compareBits = [&](std::string_view key, std::uint32_t missing, auto select) {
        const auto bits = reading.list(key);
        for (std::size_t source = 0; source < sources.size(); ++source) {
            if (select(*sources[source]) != ((source < bits.size() ? bits[source] : missing) != 0u)) return false;
        }
        return true;
    };
    if (reading.mnemonic.starts_with("v_align")) {
        const auto bits = reading.list("op_sel");
        const auto bit = [&](std::size_t index) { return index < bits.size() ? bits[index] : 0u; };
        const std::uint32_t select = bit(0u) | bit(1u) << 1u;
        return instruction.source2.sdwaSel == (select == 0u ? 6u : select) && destination.sdwaSel == (bit(3u) != 0u ? 5u : 6u) ? nullptr : "op_sel";
    }
    if (reading.mnemonic.starts_with("v_permlane")) {
        const auto bits = reading.list("op_sel");
        return destination.opSel == (!bits.empty() && bits[0] != 0u) && destination.opSelHi == (bits.size() > 1u && bits[1] != 0u) ? nullptr : "op_sel";
    }
    if (!compareBits("op_sel", 0u, [&](const RdnaOperand& source) { return source.opSel || (&source == &instruction.source2 && source.sdwaSel == 5u); })) return "op_sel";
    if (!packed) {
        const auto bits = reading.list("op_sel");
        return (destination.opSel || destination.sdwaSel == 5u) == (bits.size() > sources.size() && bits.back() != 0u) ? nullptr : "destination op_sel";
    }
    const bool mixed = reading.mnemonic.starts_with("v_fma_mix");
    if (!compareBits("op_sel_hi", mixed ? 0u : 1u, [](const RdnaOperand& source) { return source.opSelHi; })) return "op_sel_hi";
    if (mixed) return nullptr;
    if (!compareBits("neg_lo", 0u, [](const RdnaOperand& source) { return source.negate; })) return "neg_lo";
    return compareBits("neg_hi", 0u, [](const RdnaOperand& source) { return source.negateHi; }) ? nullptr : "neg_hi";
}

std::uint32_t SampleFlags(std::string_view mnemonic, const RdnaInstruction& instruction) {
    std::uint32_t flags = instruction.imageA16 ? RdnaImageSampleFlagA16 : 0u;
    if (!mnemonic.starts_with("image_gather4") && !mnemonic.starts_with("image_sample")) return flags;
    if (mnemonic.starts_with("image_gather4h")) flags |= RdnaImageSampleFlagGatherHorizontal;
    for (std::size_t at = mnemonic.find('_', SampleNameStart); at != std::string_view::npos;) {
        const auto end = mnemonic.find('_', at + 1u);
        const auto suffix = std::ranges::find(SampleSuffixes, mnemonic.substr(at + 1u, end - at - 1u), &SampleSuffix::name);
        if (suffix != SampleSuffixes.end()) flags |= suffix->flags;
        at = end;
    }
    if ((flags & RdnaImageSampleFlagDerivative) != 0u) flags |= GradientCounts.at(static_cast<std::size_t>(instruction.imageDimension)) << RdnaImageSampleGradientCountShift;
    return flags;
}

const char* CompareImage(const RdnaInstruction& instruction, Reading& reading) {
    const auto address = reading.operands.at(1u);
    const auto addressRegisters = address.starts_with('[') ? static_cast<std::uint32_t>(std::ranges::count(address, ',')) + 1u : RegisterCount(address);
    const auto addressDwords = GetRdnaImageAddressDwordCount(instruction.imageSampleFlags, instruction.imageAddressComponents);
    if (address.starts_with('[') ? addressDwords > addressRegisters || instruction.imageNsaDwordCount != (addressRegisters + 2u) / 4u : addressDwords != addressRegisters) return "address registers";
    if (instruction.imageSampler != (reading.operands.size() == 4u)) return "sampler";
    const bool fourTexels = reading.mnemonic.starts_with("image_gather4");
    if (instruction.dataComponents != (fourTexels || reading.mnemonic == "image_msaa_load" ? 4u : static_cast<std::uint32_t>(std::popcount(instruction.imageDmask)))) return "data components";
    if (instruction.imageA16 != reading.has("a16")) return "a16";
    if (reading.mnemonic.starts_with("image_bvh")) return nullptr;
    if (instruction.imageSampleFlags != SampleFlags(reading.mnemonic, instruction)) return "sample flags";
    auto dimension = reading.value("dim").value_or("");
    if (dimension == "SQ_RSRC_IMG_CUBE") dimension = "SQ_RSRC_IMG_2D_ARRAY";
    if (instruction.imageDmask != reading.number("dmask", 0u)) return "dmask";
    if (dimension != "SQ_RSRC_IMG_" + std::string(ImageDimensions.at(static_cast<std::size_t>(instruction.imageDimension)))) return "dimension";
    if (instruction.imageD16 != reading.has("d16")) return "d16";
    return instruction.imageR128 == reading.has("r128") ? nullptr : "r128";
}

std::uint32_t DataDwords(const RdnaInstruction& instruction, const Reading& reading, bool status) {
    const auto name = reading.mnemonic;
    const auto contains = [&](std::string_view part) { return name.find(part) != std::string_view::npos; };
    if (name.starts_with("s_mem") || name.starts_with("s_atc_probe") || name.starts_with("s_dcache")) return 1u;
    if (name == "image_msaa_load") return instruction.imageD16 ? 2u : 4u;
    if (instruction.formatted) return static_cast<std::uint32_t>(name.size() - name.find_last_of('_') - 1u);
    if (instruction.family == RdnaInstructionFamily::DS) return (contains("128") ? 4u : contains("96") ? 3u : contains("64") && !contains("2st64_b32") && !contains("2st64_rtn_b32") ? 2u : 1u) * (contains("read2") || contains("write2") || contains("wrxchg2") ? 2u : 1u);
    if (reading.operands.empty() || instruction.lds || (reading.operands.front() == "off" && !contains("store"))) return 1u;
    const bool dataLast = instruction.family == RdnaInstructionFamily::FLAT && (contains("store") || (contains("atomic") && !instruction.glc));
    const std::uint32_t registers = RegisterCount(reading.operands.at(dataLast ? 1u : 0u)) - (status ? 1u : 0u);
    const bool pair = contains("cmpswap") && instruction.family != RdnaInstructionFamily::MIMG && (instruction.family != RdnaInstructionFamily::FLAT || dataLast);
    return pair ? registers / 2u : registers;
}

const char* CompareData(const RdnaInstruction& instruction, const Reading& reading, bool status) {
    const auto name = reading.mnemonic;
    const auto contains = [&](std::string_view part) { return name.find(part) != std::string_view::npos; };
    const bool image = instruction.family == RdnaInstructionFamily::MIMG;
    const bool byte = contains("byte") || contains("_u8") || contains("_i8") || contains("_b8");
    const bool half = image ? instruction.imageD16 : contains("short") || contains("_u16") || contains("_i16") || contains("_b16");
    const bool wide = image && contains("atomic") && !contains("_f") && !half && instruction.imageDmask == (contains("cmpswap") ? 15u : 3u);
    if (instruction.dataBits != (byte ? 8u : half ? 16u : wide ? 64u : 32u)) return "data bits";
    if (instruction.dataSigned != (contains("sbyte") || contains("sshort") || contains("_i8") || contains("_i16"))) return "data sign";
    if (instruction.typed != name.starts_with("tbuffer") || instruction.formatted != (contains("buffer") && contains("format"))) return "typed or formatted";
    if (instruction.memorySegment != (name.starts_with("scratch") ? 1u : name.starts_with("global") ? 2u : 0u)) return "segment";
    if (!reading.operands.empty() && reading.operands.front() == "null") return nullptr;
    return instruction.dataDwordCount == DataDwords(instruction, reading, status) ? nullptr : "data registers";
}

const char* CompareMemoryModifiers(const RdnaInstruction& instruction, Reading& reading, bool status) {
    const bool image = instruction.family == RdnaInstructionFamily::MIMG;
    if (const auto* difference = CompareData(instruction, reading, status)) return difference;
    if (instruction.glc != reading.has("glc") || (image && instruction.imageGlc != instruction.glc)) return "glc";
    if (instruction.dlc != reading.has("dlc")) return "dlc";
    if (instruction.slc != reading.has("slc") || (image && instruction.imageSlc != instruction.slc)) return "slc";
    if (instruction.gds != reading.has("gds")) return "gds";
    if (const auto format = reading.value("format"); format && (!IsNumber(*format) || (instruction.dataFormat | instruction.numberFormat << 4u) != Number(*format))) return "format";
    if (instruction.idxen != reading.has("idxen") || instruction.offen != reading.has("offen")) return "idxen or offen";
    if (instruction.lds != reading.has("lds")) return "lds";
    if (image) return CompareImage(instruction, reading);
    if (reading.mnemonic.find("_src2_") != std::string_view::npos) {
        const auto offset = reading.number("offset", 0u);
        const bool fromAddress = (offset & 0x8000u) != 0u;
        const auto distance = static_cast<std::uint32_t>(static_cast<std::int32_t>(offset << 17u) >> 17u) * 4u;
        return instruction.offsetFromAddress == fromAddress && instruction.secondaryOffset == (fromAddress ? 0u : distance) && instruction.memoryOffset == 0u ? nullptr : "offset";
    }
    if (reading.value("offset0") || reading.value("offset1") || instruction.secondaryOffset != 0u) {
        const std::uint32_t unit = (reading.mnemonic.ends_with("b64") ? 8u : 4u) * (reading.mnemonic.find("2st64") != std::string_view::npos ? 64u : 1u);
        return !instruction.offsetFromAddress && instruction.memoryOffset == reading.number("offset0", 0u) * unit && instruction.secondaryOffset == reading.number("offset1", 0u) * unit ? nullptr : "offset pair";
    }
    const auto offset = reading.value("offset").value_or(reading.scalarOffset);
    return IsNumber(offset) && instruction.memoryOffset == Number(offset) && !instruction.offsetFromAddress ? nullptr : "offset";
}

const char* CompareExport(const RdnaInstruction& instruction, const Reading& reading) {
    const std::uint32_t target = instruction.exportTarget;
    const auto name = target < 8u ? "mrt" + std::to_string(target) : target == 8u ? "mrtz" : target == 9u ? "null" : target < 20u ? "pos" + std::to_string(target - 12u) : target == 20u ? "prim" : "param" + std::to_string(target - 32u);
    if (reading.operands.size() < 5u || reading.operands[0] != name) return "export target";
    const std::array<const RdnaOperand*, 4> sources{&instruction.source0, &instruction.source1, &instruction.source2, &instruction.source3};
    for (std::uint32_t source = 0; source < 4u; ++source) {
        const auto text = reading.operands[source + 1u];
        if (((instruction.exportEnableMask >> source) & 1u) != (text == "off" ? 0u : 1u)) return "export mask";
        if (text != "off" && Name(*sources[instruction.exportIsCompressed ? source / 2u : source]) != text) return "export source";
    }
    const auto has = [&](std::string_view flag) { return std::ranges::find(reading.operands, flag) != reading.operands.end(); };
    return instruction.exportIsLast == has("done") && instruction.exportIsCompressed == has("compr") && instruction.exportValidMask == has("vm") ? nullptr : "export flags";
}

bool SameDestinationWidth(const RdnaInstruction& instruction, const std::vector<std::string_view>& operands) {
    const bool scalar = instruction.family == RdnaInstructionFamily::SOP1 || instruction.family == RdnaInstructionFamily::SOP2;
    if (scalar && !operands.empty()) {
        if (operands.front() == "null") return true;
        if (Name(instruction.destination) == RegisterName(operands.front())) return instruction.dataDwordCount == RegisterCount(operands.front());
    }
    return instruction.dataDwordCount == (instruction.op == RdnaOpcode::SCallB64 ? 2u : 1u);
}

const char* CompareUnset(const RdnaInstruction& instruction, const std::vector<std::string_view>& operands) {
    using I = RdnaInstruction;
    const auto unset = [&](auto... fields) { return ((instruction.*fields == RdnaInstruction{}.*fields) && ...); };
    const auto family = instruction.family;
    const bool memory = family >= RdnaInstructionFamily::SMEM && family != RdnaInstructionFamily::EXP;
    const bool jumps = family == RdnaInstructionFamily::SOPP || IsScalarJump(instruction.op);
    if (!unset(&I::branchOffset, &I::clampResult, &I::is64Bit) || (!jumps && !unset(&I::branchTarget))) return "a field no instruction or no branch sets";
    if (!memory && !SameDestinationWidth(instruction, operands)) return "destination registers";
    if (!memory && !unset(&I::memoryOffset, &I::secondaryOffset, &I::offsetFromAddress, &I::memorySegment, &I::dataBits, &I::dataSigned, &I::typed, &I::formatted, &I::gds, &I::glc, &I::dlc, &I::slc, &I::idxen, &I::offen, &I::lds)) return "a memory field";
    if (family != RdnaInstructionFamily::MTBUF && !unset(&I::dataFormat, &I::numberFormat)) return "a format field";
    if (family != RdnaInstructionFamily::EXP && !unset(&I::exportTarget, &I::exportEnableMask, &I::exportIsCompressed, &I::exportIsLast, &I::exportValidMask)) return "an export field";
    if (family != RdnaInstructionFamily::MIMG && !unset(&I::dataComponents, &I::imageOpcodeId, &I::imageDmask, &I::imageDimension, &I::imageR128, &I::imageSampler, &I::imageGlc, &I::imageSlc, &I::imageA16, &I::imageD16, &I::imageNsaDwordCount, &I::imageNsaVectorRegisters, &I::imageSampleFlags, &I::imageAddressComponents)) return "an image field";
    return family != RdnaInstructionFamily::MIMG || (unset(&I::memoryOffset, &I::secondaryOffset, &I::offsetFromAddress) && instruction.imageOpcodeId == instruction.opcodeId) ? nullptr : "a buffer field";
}

std::string Compare(const LlvmReading& expected, const RdnaInstruction& instruction) {
    auto reading = Read(expected.text);
    if (instruction.op != expected.op) return "opcode";
    if (instruction.wordCount != expected.wordCount) return "length";
    if (!instruction.unsupportedReason.empty()) return "unsupported";
    bool status = false;
    for (std::string_view rest = expected.ignored; !rest.empty();) {
        const auto word = rest.substr(0u, rest.find(' '));
        rest.remove_prefix(std::min(rest.size(), word.size() + 1u));
        if (!reading.ignore(word)) return "not in the text: " + std::string(word);
        status |= word == "tfe";
    }
    const auto family = instruction.family;
    const char* difference = family == RdnaInstructionFamily::EXP ? CompareExport(instruction, reading) : family == RdnaInstructionFamily::SOPP ? CompareProgramFlow(instruction, reading) : CompareOperands(instruction, reading);
    if (difference == nullptr && family >= RdnaInstructionFamily::SMEM && family != RdnaInstructionFamily::EXP) difference = CompareMemoryModifiers(instruction, reading, status);
    if (difference == nullptr && family < RdnaInstructionFamily::VINTRP && family != RdnaInstructionFamily::SOPP) difference = CompareAluModifiers(instruction, reading);
    if (difference == nullptr) difference = CompareUnset(instruction, reading.operands);
    if (difference == nullptr) difference = CompareOperandFields(instruction, reading.mnemonic);
    if (difference != nullptr) return difference;
    const auto unread = std::ranges::find(reading.modifiers, false, &Modifier::read);
    return unread == reading.modifiers.end() ? std::string() : "not compared: " + std::string(unread->text);
}

}

int main() {
    std::size_t failures = 0;
    for (const auto& expected : LlvmReadings) {
        std::vector<std::uint32_t> code(expected.words.begin(), expected.words.end());
        code.resize(expected.wordCount);
        code.push_back(EndProgram);
        std::string difference;
        try {
            difference = Compare(expected, DecodeRdnaInstruction(0u, code, 0u));
        } catch (const std::exception& error) {
            difference = error.what();
        }
        if (difference.empty()) continue;
        std::fprintf(stderr, "%08x %s: %s\n", expected.words[0], std::string(expected.text).c_str(), difference.c_str());
        ++failures;
    }
    std::fprintf(stderr, "%zu of %zu instructions decode as %s reads them\n", std::size(LlvmReadings) - failures, std::size(LlvmReadings), Source.data());
    return failures == 0u ? 0 : 1;
}
