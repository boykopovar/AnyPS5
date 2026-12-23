#include "DecoderLlvmReference.hpp"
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
constexpr std::array<std::string_view, 3> InterpolationParameters{"p10", "p20", "p0"};
constexpr std::array<std::string_view, 8> ImageDimensions{"", "1D", "1D_ARRAY", "2D", "3D", "2D_ARRAY", "2D_MSAA", "2D_MSAA_ARRAY"};

struct Reading {
    std::string_view mnemonic;
    std::vector<std::string_view> operands;
    std::vector<std::string_view> modifiers;

    bool has(std::string_view name) const {
        return std::ranges::find(modifiers, name) != modifiers.end();
    }

    std::optional<std::string_view> value(std::string_view key) const {
        for (const auto modifier : modifiers) {
            if (modifier.starts_with(key) && modifier.size() > key.size() && modifier[key.size()] == ':') return modifier.substr(key.size() + 1u);
        }
        return std::nullopt;
    }

    std::uint32_t number(std::string_view key, std::uint32_t missing) const {
        const auto text = value(key);
        return text ? static_cast<std::uint32_t>(std::strtoll(std::string(*text).c_str(), nullptr, 0)) : missing;
    }

    std::vector<std::uint32_t> list(std::string_view key) const {
        std::vector<std::uint32_t> numbers;
        const std::string_view text = value(key).value_or(std::string_view{});
        for (const char c : text) {
            if (std::isdigit(static_cast<unsigned char>(c)) != 0) numbers.push_back(static_cast<std::uint32_t>(c - '0'));
        }
        return numbers;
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
        else if (operandsEnded || modifier) reading.modifiers.push_back(token);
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
    const auto bits = std::bit_cast<std::uint32_t>(value);
    return ((bits >> 16u) & 0x8000u) | ((((bits >> 23u) & 0xffu) - 112u) << 10u) | ((bits >> 13u) & 0x3ffu);
}

bool SameConstant(const RdnaInstruction& instruction, const RdnaOperand& operand, const std::string& text) {
    if (text.find('.') != std::string::npos) {
        const float value = std::strtof(text.c_str(), nullptr);
        return operand.value == std::bit_cast<std::uint32_t>(value) || operand.value == HalfBits(value);
    }
    const auto value = static_cast<std::uint32_t>(std::strtoll(text.c_str(), nullptr, 0));
    return operand.value == value || (instruction.family == RdnaInstructionFamily::SOPK && (operand.value & 0xffffu) == value);
}

bool SameHardwareRegisterField(const RdnaOperand& operand, std::string_view text) {
    const auto offsetAt = text.find(',');
    if (offsetAt == std::string_view::npos) return (operand.value >> 6u) == (31u << 5u);
    const auto widthAt = text.find(',', offsetAt + 1u);
    const auto number = [&](std::size_t comma) { return static_cast<std::uint32_t>(std::strtoul(std::string(text.substr(comma + 1u)).c_str(), nullptr, 10)); };
    return ((operand.value >> 6u) & 31u) == number(offsetAt) && (operand.value >> 11u) + 1u == number(widthAt);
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
    const bool packed = instruction.family == RdnaInstructionFamily::VOP3P;
    if (!packed && (operand.sdwaSext != sext || operand.negate != negate || operand.absolute != absolute)) return false;
    if (IsConstant(operand)) return SameConstant(instruction, operand, std::string(text));
    return Name(operand) == RegisterName(text);
}

std::vector<const RdnaOperand*> OperandsInTextOrder(const RdnaInstruction& instruction, std::string_view mnemonic) {
    const auto& i = instruction;
    if (i.family == RdnaInstructionFamily::FLAT && mnemonic.find("atomic") != std::string_view::npos) return {&i.destination, &i.source0, &i.source2, &i.source1};
    if (i.family == RdnaInstructionFamily::FLAT && mnemonic.find("store") != std::string_view::npos) return {&i.source0, &i.destination, &i.source1};
    if (mnemonic.starts_with("s_setreg")) return {&i.source1, &i.source0};
    return {&i.destination, &i.destination2, &i.source0, &i.source1, &i.source2, &i.source3};
}

bool MayBeUnprinted(const RdnaInstruction& instruction, const RdnaOperand& operand) {
    if (instruction.family >= RdnaInstructionFamily::VINTRP) return true;
    const auto name = Name(operand);
    if (instruction.op == RdnaOpcode::VMbcntLoU32B32 || instruction.op == RdnaOpcode::VMbcntHiU32B32) return name.empty() || &operand == &instruction.source2;
    return (name.empty() && !IsConstant(operand)) || name == "src_scc" || name == "vcc_lo" || name == "exec_lo" || name == Name(instruction.destination);
}

std::optional<std::uint32_t> DppControl(const Reading& reading) {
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

const char* CompareOperands(const RdnaInstruction& instruction, const Reading& reading) {
    if (instruction.family == RdnaInstructionFamily::SOPP) return nullptr;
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
        if (next < texts.size() && SameOperand(instruction, *operand, texts[next])) ++next;
        else if (!MayBeUnprinted(instruction, *operand)) return "operand";
    }
    return next == texts.size() ? nullptr : "operand";
}

const char* CompareAluModifiers(const RdnaInstruction& instruction, const Reading& reading) {
    const auto& destination = instruction.destination;
    std::vector<const RdnaOperand*> sources;
    for (const auto* source : {&instruction.source0, &instruction.source1, &instruction.source2, &instruction.source3}) {
        if (!Name(*source).empty() || IsConstant(*source)) sources.push_back(source);
    }
    if (destination.clamp != reading.has("clamp") && !reading.mnemonic.starts_with("v_cmp")) return "clamp";
    if (destination.omod >= OutputModifiers.size() || (destination.omod == 0u ? reading.value("mul") || reading.value("div") : !reading.has(OutputModifiers[destination.omod]))) return "output modifier";
    if (const auto text = reading.value("dst_sel"); text && *text != SdwaSelects.at(destination.sdwaSel)) return "dst_sel";
    if (const auto text = reading.value("dst_unused"); text && *text != SdwaUnused.at(destination.sdwaDstUnused)) return "dst_unused";
    if (const auto text = reading.value("src0_sel"); text && *text != SdwaSelects.at(instruction.source0.sdwaSel)) return "src0_sel";
    if (const auto text = reading.value("src1_sel"); text && *text != SdwaSelects.at(instruction.source1.sdwaSel)) return "src1_sel";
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
    if (!compareBits("op_sel", 0u, [](const RdnaOperand& source) { return source.opSel; })) return "op_sel";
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

const char* CompareMemoryModifiers(const RdnaInstruction& instruction, const Reading& reading) {
    const bool image = instruction.family == RdnaInstructionFamily::MIMG;
    const bool data = instruction.family == RdnaInstructionFamily::DS;
    if (!data && (instruction.glc || instruction.imageGlc) != reading.has("glc")) return "glc";
    if (!data && instruction.dlc != reading.has("dlc")) return "dlc";
    if ((instruction.slc || instruction.imageSlc) != reading.has("slc")) return "slc";
    if (instruction.gds != reading.has("gds")) return "gds";
    if (const auto format = reading.value("format"); format && !format->starts_with('[') && (instruction.dataFormat | instruction.numberFormat << 4u) != reading.number("format", 0u)) return "format";
    if (instruction.idxen != reading.has("idxen") || instruction.offen != reading.has("offen")) return "idxen or offen";
    if (!data && instruction.lds != reading.has("lds")) return "lds";
    if (image) {
        auto dimension = reading.value("dim").value_or("");
        if (dimension == "SQ_RSRC_IMG_CUBE") dimension = "SQ_RSRC_IMG_2D_ARRAY";
        if (reading.mnemonic.starts_with("image_bvh")) return instruction.imageA16 == reading.has("a16") ? nullptr : "a16";
        if (instruction.imageDmask != reading.number("dmask", 0u)) return "dmask";
        if (dimension != "SQ_RSRC_IMG_" + std::string(ImageDimensions.at(static_cast<std::size_t>(instruction.imageDimension)))) return "dimension";
        return instruction.imageA16 == reading.has("a16") && instruction.imageD16 == reading.has("d16") && instruction.imageR128 == reading.has("r128") ? nullptr : "a16, d16 or r128";
    }
    if (reading.mnemonic.find("_src2_") != std::string_view::npos) return nullptr;
    if (reading.value("offset0") || reading.value("offset1") || instruction.secondaryOffset != 0u) {
        const std::uint32_t unit = (reading.mnemonic.ends_with("b64") ? 8u : 4u) * (reading.mnemonic.find("2st64") != std::string_view::npos ? 64u : 1u);
        return instruction.memoryOffset == reading.number("offset0", 0u) * unit && instruction.secondaryOffset == reading.number("offset1", 0u) * unit ? nullptr : "offset pair";
    }
    return instruction.memoryOffset == reading.number("offset", 0u) ? nullptr : "offset";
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

const char* Compare(const LlvmReading& expected, const RdnaInstruction& instruction) {
    const auto reading = Read(expected.text);
    if (instruction.op != expected.op) return "opcode";
    if (instruction.wordCount != expected.wordCount) return "length";
    if (!instruction.unsupportedReason.empty()) return "unsupported";
    if (instruction.family == RdnaInstructionFamily::EXP) return CompareExport(instruction, reading);
    if (const auto* difference = CompareOperands(instruction, reading)) return difference;
    return instruction.family >= RdnaInstructionFamily::SMEM ? CompareMemoryModifiers(instruction, reading) : instruction.family == RdnaInstructionFamily::VINTRP || instruction.family == RdnaInstructionFamily::SOPP ? nullptr : CompareAluModifiers(instruction, reading);
}

}

int main() {
    std::size_t failures = 0;
    for (const auto& expected : LlvmReadings) {
        std::vector<std::uint32_t> code(expected.words.begin(), expected.words.end());
        code.resize(expected.wordCount);
        code.push_back(EndProgram);
        const char* difference = nullptr;
        std::string refusal;
        try {
            difference = Compare(expected, DecodeRdnaInstruction(0u, code, 0u));
        } catch (const std::exception& error) {
            refusal = error.what();
            difference = refusal.c_str();
        }
        if (difference != nullptr) {
            std::fprintf(stderr, "%08x %s: %s\n", expected.words[0], std::string(expected.text).c_str(), difference);
            ++failures;
        }
    }
    std::fprintf(stderr, "%zu of %zu instructions decode as %s reads them\n", std::size(LlvmReadings) - failures, std::size(LlvmReadings), Source.data());
    return failures == 0u ? 0 : 1;
}
