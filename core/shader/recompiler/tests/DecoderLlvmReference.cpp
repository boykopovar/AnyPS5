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
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;
using namespace DecoderLlvmReference;

namespace {

using Family = RdnaInstructionFamily;
using Kind = RdnaOperandKind;

constexpr std::uint32_t EndProgram = 0xbf810000u;
constexpr std::uint32_t WordIndex = 1u;
constexpr std::uint32_t ProgramCounter = WordIndex * 4u;

struct Encoding {
    Family family;
    std::uint32_t low;
    std::uint32_t value;
    std::uint32_t opcodeHigh;
    std::uint32_t opcodeLow;
};

constexpr std::array<Encoding, 18> Encodings{{
    {Family::VOP1, 25u, 0x3fu, 16u, 9u},
    {Family::VOPC, 25u, 0x3eu, 24u, 17u},
    {Family::VOP2, 31u, 0u, 30u, 25u},
    {Family::SOP1, 23u, 0x17du, 15u, 8u},
    {Family::SOPC, 23u, 0x17eu, 22u, 16u},
    {Family::SOPP, 23u, 0x17fu, 22u, 16u},
    {Family::SOPK, 28u, 0xbu, 27u, 23u},
    {Family::SOP2, 30u, 2u, 29u, 23u},
    {Family::VINTRP, 26u, 0x32u, 17u, 16u},
    {Family::VOP3P, 26u, 0x33u, 22u, 16u},
    {Family::VOP3, 26u, 0x35u, 25u, 16u},
    {Family::DS, 26u, 0x36u, 25u, 18u},
    {Family::FLAT, 26u, 0x37u, 24u, 18u},
    {Family::MUBUF, 26u, 0x38u, 25u, 18u},
    {Family::MTBUF, 26u, 0x3au, 18u, 16u},
    {Family::MIMG, 26u, 0x3cu, 24u, 18u},
    {Family::SMEM, 26u, 0x3du, 25u, 18u},
    {Family::EXP, 26u, 0x3eu, 9u, 4u},
}};

constexpr std::array<std::pair<std::string_view, Kind>, 16> NamedRegisters{{
    {"vcc", Kind::VccLo},
    {"vcc_lo", Kind::VccLo},
    {"vcc_hi", Kind::VccHi},
    {"exec", Kind::ExecLo},
    {"exec_lo", Kind::ExecLo},
    {"exec_hi", Kind::ExecHi},
    {"src_scc", Kind::Scc},
    {"null", Kind::Null},
    {"src_vccz", Kind::VccZ},
    {"src_execz", Kind::ExecZ},
    {"m0", Kind::M0},
    {"src_pops_exiting_wave_id", Kind::PopsExitingWaveId},
    {"src_shared_base", Kind::SrcSharedBase},
    {"src_shared_limit", Kind::SrcSharedLimit},
    {"src_private_base", Kind::SrcPrivateBase},
    {"src_private_limit", Kind::SrcPrivateLimit},
}};

constexpr std::array<std::string_view, 7> SdwaSelects{"BYTE_0", "BYTE_1", "BYTE_2", "BYTE_3", "WORD_0", "WORD_1", "DWORD"};
constexpr std::array<std::string_view, 3> SdwaUnused{"UNUSED_PAD", "UNUSED_SEXT", "UNUSED_PRESERVE"};
constexpr std::uint32_t LowHalf = 4u;
constexpr std::uint32_t HighHalf = 5u;
constexpr std::uint32_t WholeRegister = 6u;
constexpr std::uint32_t PadUnused = 0u;

constexpr std::array<std::string_view, 4> OutputModifiers{"", "mul:2", "mul:4", "div:2"};
constexpr std::array<std::string_view, 5> ScalarMemoryNames{"s_load", "s_store", "s_buffer", "s_scratch", "s_atomic"};
constexpr std::array<std::string_view, 7> ReturningDataShare{"_rtn", "_read", "_ordered_count", "_append", "_consume", "_swizzle", "permute"};
constexpr std::array<std::string_view, 3> InterpolationParameters{"p10", "p20", "p0"};
constexpr std::array<std::string_view, 8> ImageDimensions{"", "1D", "1D_ARRAY", "2D", "3D", "2D_ARRAY", "2D_MSAA", "2D_MSAA_ARRAY"};
constexpr std::array<std::uint32_t, 8> CoordinateCounts{0u, 1u, 2u, 2u, 3u, 3u, 3u, 4u};
constexpr std::array<std::uint32_t, 8> GradientCounts{0u, 1u, 1u, 2u, 3u, 2u, 2u, 2u};
constexpr std::uint32_t BvhAddressComponents = 11u;
constexpr std::uint32_t BvhShortAddressComponents = 8u;
constexpr std::uint32_t DefaultTypedFormat = 1u;

constexpr std::array<Op, 5> ShufflesSecondSource{Op::VSubrevNcU32, Op::VSubrevCoCiU32, Op::VLshlrevB32, Op::VLshrrevB32, Op::VAshrrevI32};
constexpr std::array<std::string_view, 4> WithoutDestination{"s_setpc", "s_rfe", "s_version", "s_waitcnt"};
constexpr std::array<std::string_view, 10> UncountedImmediates{"s_branch", "s_cbranch_exec", "s_cbranch_scc", "s_cbranch_vcc", "s_endpgm", "s_setkill", "s_code_end", "s_barrier", "s_wakeup", "s_version"};
constexpr std::array<std::string_view, 3> CountedAsOneRegister{"s_mem", "s_dcache", "s_atc_probe"};

struct SampleSuffix {
    std::string_view name;
    std::uint32_t flags;
};

constexpr std::size_t SampleNameStart = 6u;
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

#define EVERY_FIELD(Type, ...)                                                     \
    auto Fields(const Type& compared) {                                            \
        const auto& [__VA_ARGS__] = compared;                                      \
        return std::tie(__VA_ARGS__);                                              \
    }                                                                              \
    constexpr std::string_view FieldNames(const Type&) { return #__VA_ARGS__ ", "; }

EVERY_FIELD(RdnaOperand, kind, value, signedVal, reg, sdwaSel, sdwaDstUnused, omod, dppCtrl, dppRowMask, dppBankMask, explicitSdwaDst, sdwaSext, dppFetchInactive, dppBoundCtrl, opSel, opSelHi, negate, negateHi, absolute, clamp, dpp, dpp8)
EVERY_FIELD(RdnaInstruction, op, programCounter, destination, source0, source1, source2, source3, branchOffset, memoryOffset, dataDwordCount, clampResult, is64Bit, exportTarget, exportEnableMask, exportIsCompressed, exportIsLast, imageOpcodeId, imageDmask, imageDimension, imageR128, imageSampler, imageGlc, imageSlc, imageA16, imageD16, imageNsaDwordCount, imageNsaVectorRegisters, wordCount, rawWords, family, opcodeId, destination2, sourceCount, secondaryOffset, offsetFromAddress, dataComponents, dataBits, dataFormat, numberFormat, imageSampleFlags, imageAddressComponents, memorySegment, dataSigned, typed, formatted, gds, glc, dlc, slc, idxen, offen, addr64, lds, branchTarget, exportValidMask, unsupportedReason)

template <typename T>
std::string Difference(const T& expected, const T& decoded) {
    if constexpr (std::is_same_v<T, RdnaOperand> || std::is_same_v<T, RdnaInstruction>) {
        std::string difference;
        std::string_view names = FieldNames(expected);
        const auto compare = [&](const auto& expectedField, const auto& decodedField) {
            const auto name = names.substr(0u, names.find(", "));
            names.remove_prefix(name.size() + 2u);
            if (!difference.empty()) return;
            const auto found = Difference(expectedField, decodedField);
            if (!found.empty()) difference = std::string(name) + (found.front() == ' ' ? "" : ".") + found;
        };
        std::apply([&](const auto&... expectedFields) { std::apply([&](const auto&... decodedFields) { (compare(expectedFields, decodedFields), ...); }, Fields(decoded)); }, Fields(expected));
        return difference;
    } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
        return expected == decoded ? std::string() : " is " + std::to_string(static_cast<std::int64_t>(decoded)) + ", not " + std::to_string(static_cast<std::int64_t>(expected));
    } else {
        return expected == decoded ? std::string() : std::string(" differs");
    }
}

std::uint32_t Number(std::string_view text) {
    return static_cast<std::uint32_t>(std::strtoll(std::string(text).c_str(), nullptr, 0));
}

std::uint32_t SignExtended(std::uint32_t immediate) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)));
}

bool IsNumber(std::string_view text) {
    return !text.empty() && std::isdigit(static_cast<unsigned char>(text.front() == '-' && text.size() > 1u ? text[1] : text.front())) != 0;
}

template <std::size_t Count>
bool StartsWithAny(std::string_view text, const std::array<std::string_view, Count>& starts) {
    return std::ranges::any_of(starts, [&](std::string_view start) { return text.starts_with(start); });
}

template <std::size_t Count>
std::uint32_t IndexIn(const std::array<std::string_view, Count>& names, std::string_view text) {
    const auto found = std::ranges::find(names, text);
    if (found == names.end()) throw std::runtime_error("unknown name: " + std::string(text));
    return static_cast<std::uint32_t>(found - names.begin());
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

struct Expectation {
    const LlvmReading& llvm;
    Reading reading;
    RdnaInstruction instruction{};
    std::uint32_t statusRegisters = 0;

    std::uint32_t bits(std::uint32_t high, std::uint32_t low) const {
        return (llvm.words.at(low / 32u) >> (low % 32u)) & (0xffffffffu >> (31u - high + low));
    }

    bool named(std::string_view part) const { return reading.mnemonic.find(part) != std::string_view::npos; }
    bool starts(std::string_view part) const { return reading.mnemonic.starts_with(part); }
};

RdnaOperand Register(Kind kind, std::uint32_t reg = 0u) {
    RdnaOperand operand;
    operand.kind = kind;
    operand.reg = reg;
    return operand;
}

RdnaOperand Constant(Kind kind, std::uint32_t value) {
    RdnaOperand operand;
    operand.kind = kind;
    operand.value = value;
    if (kind != Kind::FloatInlineConstant) operand.signedVal = static_cast<std::int32_t>(value);
    return operand;
}

bool Unwrap(std::string_view& text, std::string_view before, std::string_view after) {
    if (!text.starts_with(before)) return false;
    text = text.substr(before.size(), text.size() - before.size() - after.size());
    return true;
}

RdnaOperand HardwareRegister(const Expectation& expected, std::string_view text) {
    std::array<std::uint32_t, 3> fields{0u, 0u, 32u};
    for (std::size_t field = 0; field < fields.size() && !text.empty(); ++field) {
        const auto end = std::min(text.find(','), text.size());
        fields[field] = Number(text.substr(0u, end));
        text.remove_prefix(std::min(end + 1u, text.size()));
    }
    const std::uint32_t encoded = fields[0] | fields[1] << 6u | (fields[2] - 1u) << 11u;
    auto operand = Constant(expected.starts("s_setreg_b32") ? Kind::LiteralConstant : Kind::IntegerInlineConstant, SignExtended(encoded));
    if (!expected.starts("s_setreg_imm32")) operand.value = encoded;
    return operand;
}

RdnaOperand PlainOperand(const Expectation& expected, std::string_view text) {
    if (Unwrap(text, "hwreg(", ")")) return HardwareRegister(expected, text);
    if (text == "off") return expected.starts("scratch") ? Constant(Kind::IntegerInlineConstant, 0u) : Register(Kind::VectorRegister, expected.bits(39u, 32u) + (expected.starts("global") ? 1u : 0u));
    if (const auto named = std::ranges::find(NamedRegisters, text, &std::pair<std::string_view, Kind>::first); named != NamedRegisters.end()) return Register(named->second);
    if (const auto parameter = std::ranges::find(InterpolationParameters, text); parameter != InterpolationParameters.end()) return Constant(Kind::IntegerInlineConstant, static_cast<std::uint32_t>(parameter - InterpolationParameters.begin()));
    if (text.starts_with('v') || text.starts_with('s')) return Register(text.front() == 'v' ? Kind::VectorRegister : Kind::ScalarRegister, Number(text.substr(text[1] == '[' ? 2u : 1u)));
    if (!IsNumber(text)) throw std::runtime_error("unknown operand: " + std::string(text));
    if (text.find('.') != std::string_view::npos) return Constant(Kind::FloatInlineConstant, std::bit_cast<std::uint32_t>(std::strtof(std::string(text).c_str(), nullptr)));
    if (expected.instruction.family == Family::SOPK && expected.llvm.wordCount == 1u) return Constant(Kind::IntegerInlineConstant, expected.reading.mnemonic.ends_with("_u32") || expected.starts("s_waitcnt") ? Number(text) : SignExtended(Number(text)));
    if (text.starts_with("0x") || expected.starts("s_setreg_imm32")) {
        const std::uint32_t literal = expected.llvm.words.at(expected.llvm.wordCount - 1u);
        if (Number(text) != literal) throw std::runtime_error("not the encoded literal: " + std::string(text));
        return Constant(Kind::LiteralConstant, literal);
    }
    return Constant(Kind::IntegerInlineConstant, Number(text));
}

RdnaOperand Operand(const Expectation& expected, std::string_view text) {
    const bool sext = Unwrap(text, "sext(", ")");
    const bool negate = Unwrap(text, "neg(", ")") || (!IsNumber(text) && Unwrap(text, "-", ""));
    const bool absolute = Unwrap(text, "|", "|");
    auto operand = PlainOperand(expected, text);
    operand.sdwaSext = sext;
    operand.negate = negate;
    operand.absolute = absolute;
    return operand;
}

std::vector<RdnaOperand> PrintedOperands(Expectation& expected) {
    std::vector<RdnaOperand> operands;
    for (auto text : expected.reading.operands) {
        if (Unwrap(text, "attr", "")) {
            const auto dot = text.find('.');
            operands.push_back(Constant(Kind::IntegerInlineConstant, Number(text.substr(0u, dot))));
            operands.push_back(Constant(Kind::IntegerInlineConstant, static_cast<std::uint32_t>(std::string_view("xyzw").find(text[dot + 1u]))));
        } else if (Unwrap(text, "[", "]")) {
            operands.push_back(PlainOperand(expected, text.substr(0u, text.find(','))));
            for (std::size_t component = 0; text.find(',') != std::string_view::npos; ++component) {
                text.remove_prefix(text.find(',') + 2u);
                expected.instruction.imageNsaVectorRegisters.at(component) = PlainOperand(expected, text.substr(0u, text.find(','))).reg;
            }
        } else {
            operands.push_back(Operand(expected, text));
        }
    }
    return operands;
}

void ExpectMemoryFlags(Expectation& expected) {
    auto& i = expected.instruction;
    auto& reading = expected.reading;
    i.glc = reading.has("glc");
    i.dlc = reading.has("dlc");
    i.slc = reading.has("slc");
    i.gds = reading.has("gds");
    i.idxen = reading.has("idxen");
    i.offen = reading.has("offen");
    i.lds = reading.has("lds");
}

std::vector<RdnaOperand*> MemorySlots(Expectation& expected) {
    auto& i = expected.instruction;
    if (i.family == Family::SMEM) return {&i.destination, &i.source0, &i.source1};
    if (i.family == Family::MIMG) {
        i.source2 = Register(Kind::ScalarRegister, expected.bits(57u, 53u) * 4u);
        return {&i.destination, &i.source0, &i.source1, &i.source2};
    }
    if (i.family == Family::DS) {
        i.source0 = Register(Kind::VectorRegister, expected.bits(39u, 32u));
        i.source1 = Register(Kind::VectorRegister, expected.bits(47u, 40u));
        i.source2 = Register(Kind::VectorRegister, expected.bits(55u, 48u));
        i.destination = expected.starts("ds_gws") ? Register(Kind::None) : Register(Kind::VectorRegister, expected.bits(63u, 56u));
        if (expected.starts("ds_write_addtid")) return {&i.source1};
        if (std::ranges::any_of(ReturningDataShare, [&](std::string_view part) { return expected.named(part); })) return {&i.destination, &i.source0, &i.source1, &i.source2};
        return {&i.source0, &i.source1, &i.source2};
    }
    if (i.family != Family::FLAT) {
        if (i.lds) return {&i.source0, &i.source1, &i.source2};
        return {&i.destination, &i.source0, &i.source1, &i.source2};
    }
    if (expected.starts("flat")) i.source1 = Register(Kind::VectorRegister, expected.bits(39u, 32u) + 1u);
    if (expected.named("store")) return {&i.source0, &i.destination, &i.source1};
    if (!expected.named("atomic")) return {&i.destination, &i.source0, &i.source1};
    if (i.glc) return {&i.destination, &i.source0, &i.source2, &i.source1};
    i.destination = Register(Kind::None);
    return {&i.source0, &i.source2, &i.source1};
}

std::vector<RdnaOperand*> AluSlots(Expectation& expected) {
    auto& i = expected.instruction;
    std::vector<RdnaOperand*> slots;
    if (expected.starts("s_setreg")) {
        i.destination = Register(Kind::Null);
        return {&i.source1, &i.source0};
    }
    if (expected.starts("s_addk") || expected.starts("s_mulk")) return {&i.destination, &i.source1};
    if (expected.starts("v_cmpx")) i.destination = Register(Kind::ExecLo);
    else if (i.family == Family::SOPC || expected.starts("s_cmpk")) i.destination = Register(Kind::Scc);
    else if (expected.reading.operands.empty() || StartsWithAny(expected.reading.mnemonic, WithoutDestination)) i.destination = Register(Kind::Null);
    else slots.push_back(&i.destination);
    if (expected.named("_co_") || expected.starts("v_mad_u64") || expected.starts("v_mad_i64") || expected.starts("v_div_scale")) slots.push_back(&i.destination2);
    for (auto* source : {&i.source0, &i.source1, &i.source2, &i.source3}) slots.push_back(source);
    return slots;
}

std::uint32_t NamedRegisterCount(std::string_view mnemonic) {
    return mnemonic.find("64") < mnemonic.find("32") ? 2u : 1u;
}

void ExpectOperands(Expectation& expected) {
    auto& i = expected.instruction;
    const bool memory = i.family >= Family::SMEM;
    if (expected.starts("v_cndmask") && !expected.reading.mnemonic.ends_with("_e64")) {
        if (expected.reading.operands.back() != "vcc_lo") throw std::runtime_error("not selected by vcc_lo");
        expected.reading.operands.pop_back();
    }
    const auto operands = PrintedOperands(expected);
    if (operands.empty() && memory && i.family != Family::DS) return;
    const auto slots = memory ? MemorySlots(expected) : AluSlots(expected);
    if (operands.size() > slots.size()) throw std::runtime_error("more operands than expected");
    for (std::size_t at = 0; at < operands.size(); ++at) {
        *slots[at] = operands[at];
        if (slots[at] != &i.destination && slots[at] != &i.destination2) ++i.sourceCount;
    }
    if (i.family <= Family::SOPK && !operands.empty() && slots.front() == &i.destination) i.dataDwordCount = expected.reading.operands.front() == "null" ? NamedRegisterCount(expected.reading.mnemonic) : RegisterCount(expected.reading.operands.front());
    if (i.family == Family::MIMG) i.sourceCount = 3u;
    if (expected.starts("flat")) ++i.sourceCount;
    if (expected.starts("s_addk") || expected.starts("s_mulk")) {
        i.source0 = i.destination;
        ++i.sourceCount;
    }
    if (expected.starts("v_mbcnt")) {
        i.source2 = Register(Kind::ScalarRegister, expected.bits(58u, 50u));
        ++i.sourceCount;
    }
    if (StartsWithAny(expected.reading.mnemonic, UncountedImmediates)) i.sourceCount = 0u;
}

void ExpectBranch(Expectation& expected, std::uint32_t distance) {
    expected.instruction.branchTarget = ProgramCounter + 4u + SignExtended(distance) * 4u;
}

void ExpectProgramFlow(Expectation& expected) {
    auto& reading = expected.reading;
    std::uint32_t immediate = 0;
    if (reading.mnemonic == "s_waitcnt") {
        std::array<std::uint32_t, 3> counters{63u, 7u, 63u};
        const auto read = [&](std::string_view text) {
            constexpr std::array<std::string_view, 3> names{"vmcnt", "expcnt", "lgkmcnt"};
            counters[IndexIn(names, text.substr(0u, text.find('(')))] = Number(text.substr(text.find('(') + 1u));
        };
        for (const auto text : reading.operands) read(text);
        for (auto& modifier : reading.modifiers) {
            read(modifier.text);
            modifier.read = true;
        }
        immediate = (counters[0] & 15u) | (counters[0] >> 4u) << 14u | counters[1] << 4u | counters[2] << 8u;
    } else if (!reading.operands.empty()) {
        if (reading.operands.size() != 1u || !IsNumber(reading.operands.front())) throw std::runtime_error("unknown immediate");
        immediate = Number(reading.operands.front()) & 0xffffu;
    }
    auto& instruction = expected.instruction;
    const std::uint32_t used = expected.starts("s_trap") ? immediate & 0xffu : immediate;
    instruction.source0 = Constant(Kind::LiteralConstant, used);
    instruction.source0.signedVal = static_cast<std::int32_t>(SignExtended(used));
    instruction.sourceCount = StartsWithAny(reading.mnemonic, UncountedImmediates) ? 0u : 1u;
    ExpectBranch(expected, immediate);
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

void ExpectAluModifiers(Expectation& expected) {
    auto& i = expected.instruction;
    auto& reading = expected.reading;
    i.destination.clamp = reading.has("clamp");
    for (std::uint32_t modifier = 1u; modifier < OutputModifiers.size(); ++modifier) {
        if (reading.has(OutputModifiers[modifier])) i.destination.omod = modifier;
    }
    if (const auto select = reading.value("dst_sel")) {
        i.destination.explicitSdwaDst = true;
        i.destination.sdwaSel = IndexIn(SdwaSelects, *select);
        i.destination.sdwaDstUnused = IndexIn(SdwaUnused, reading.value("dst_unused").value());
    }
    i.source0.sdwaSel = IndexIn(SdwaSelects, reading.value("src0_sel").value_or("DWORD"));
    i.source1.sdwaSel = IndexIn(SdwaSelects, reading.value("src1_sel").value_or("DWORD"));
    if (const auto control = DppControl(reading)) {
        auto& shuffled = std::ranges::find(ShufflesSecondSource, i.op) == ShufflesSecondSource.end() ? i.source0 : i.source1;
        shuffled.dpp = true;
        shuffled.dpp8 = reading.value("dpp8").has_value();
        shuffled.dppCtrl = *control;
        shuffled.dppRowMask = reading.number("row_mask", 15u);
        shuffled.dppBankMask = reading.number("bank_mask", 15u);
        shuffled.dppBoundCtrl = reading.number("bound_ctrl", 0u) != 0u;
        shuffled.dppFetchInactive = reading.number("fi", 0u) == 1u;
    }
}

bool HasHalfResult(const Expectation& expected) {
    if (expected.reading.mnemonic.ends_with("_e64") || expected.named("pk") || expected.starts("v_sad")) return false;
    const auto type = std::min({expected.reading.mnemonic.find("_u16"), expected.reading.mnemonic.find("_i16"), expected.reading.mnemonic.find("_b16"), expected.reading.mnemonic.find("_f16")});
    return type < expected.reading.mnemonic.find("32");
}

void ExpectHalfSelects(Expectation& expected) {
    auto& i = expected.instruction;
    auto& reading = expected.reading;
    const auto selects = reading.list("op_sel");
    const auto bit = [](const std::vector<std::uint32_t>& bits, std::size_t at, bool missing = false) { return at < bits.size() ? bits[at] != 0u : missing; };
    const std::array<RdnaOperand*, 3> sources{&i.source0, &i.source1, &i.source2};
    if (i.family == Family::VOP3P) {
        const bool mixed = expected.starts("v_fma_mix");
        const auto high = reading.list("op_sel_hi");
        const auto negateLow = reading.list("neg_lo");
        const auto negateHigh = reading.list("neg_hi");
        for (std::size_t at = 0; at < i.sourceCount; ++at) {
            sources[at]->opSel = bit(selects, at);
            sources[at]->opSelHi = bit(high, at, !mixed);
            sources[at]->negate |= bit(negateLow, at);
            sources[at]->negateHi = bit(negateHigh, at);
        }
        if (i.sourceCount == 2u) i.source2.opSelHi = expected.bits(14u, 14u) != 0u;
        if (mixed && i.op != Op::VFmaF32) i.destination.sdwaSel = i.op == Op::VMadMixhiF16 ? HighHalf : LowHalf;
        return;
    }
    if (expected.starts("v_pk_fmac")) {
        i.destination.opSelHi = i.source0.opSelHi = i.source1.opSelHi = true;
        i.source0.negateHi = i.source0.negate;
        i.source1.negateHi = i.source1.negate;
    }
    if (i.family != Family::VOP3) return;
    if (expected.starts("v_interp")) {
        i.source1.opSel = reading.has("high");
        i.source3.opSel = i.source1.opSel && expected.starts("v_interp_p1lv");
        return;
    }
    if (expected.starts("v_permlane")) {
        i.destination.opSel = bit(selects, 0u);
        i.destination.opSelHi = bit(selects, 1u);
        return;
    }
    const bool highResult = bit(selects, i.sourceCount);
    if (expected.starts("v_align")) {
        const std::uint32_t select = (bit(selects, 0u) ? 1u : 0u) | (bit(selects, 1u) ? 2u : 0u);
        if (select != 0u) i.source2.sdwaSel = select;
    } else {
        for (std::size_t at = 0; at < i.sourceCount && at < sources.size(); ++at) sources[at]->opSel = bit(selects, at);
    }
    if (HasHalfResult(expected)) {
        i.destination.sdwaSel = highResult ? HighHalf : LowHalf;
        if (i.sourceCount == 3u && expected.named("_f16")) i.source0.opSelHi = i.source1.opSelHi = i.source2.opSelHi = true;
    } else if (expected.starts("v_mad_u32_u16") || expected.starts("v_mad_i32_i16")) {
        i.destination.opSel = highResult;
        if (std::exchange(i.source2.opSel, false)) i.source2.sdwaSel = HighHalf;
    } else if (highResult) {
        i.destination.sdwaSel = HighHalf;
        i.destination.sdwaDstUnused = PadUnused;
    }
}

std::uint32_t SampleFlags(const Expectation& expected) {
    const auto& i = expected.instruction;
    const auto mnemonic = expected.reading.mnemonic;
    std::uint32_t flags = i.imageA16 ? RdnaImageSampleFlagA16 : 0u;
    if (!mnemonic.starts_with("image_gather4") && !mnemonic.starts_with("image_sample")) return flags;
    if (mnemonic.starts_with("image_gather4h")) flags |= RdnaImageSampleFlagGatherHorizontal;
    for (std::size_t at = mnemonic.find('_', SampleNameStart); at != std::string_view::npos;) {
        const auto end = mnemonic.find('_', at + 1u);
        const auto suffix = std::ranges::find(SampleSuffixes, mnemonic.substr(at + 1u, end - at - 1u), &SampleSuffix::name);
        if (suffix != SampleSuffixes.end()) flags |= suffix->flags;
        at = end;
    }
    if ((flags & RdnaImageSampleFlagDerivative) != 0u) flags |= GradientCounts.at(static_cast<std::size_t>(i.imageDimension)) << RdnaImageSampleGradientCountShift;
    return flags;
}

void ExpectImageAddress(Expectation& expected, std::string_view printed) {
    auto& i = expected.instruction;
    const auto flags = i.imageSampleFlags;
    const std::uint32_t gradients = (flags & RdnaImageSampleGradientCountMask) >> RdnaImageSampleGradientCountShift;
    const std::uint32_t whole = std::popcount(flags & (RdnaImageSampleFlagOffset | RdnaImageSampleFlagBias | RdnaImageSampleFlagCompare));
    const std::uint32_t levels = std::popcount(flags & (RdnaImageSampleFlagLod | RdnaImageSampleFlagLodClamp)) + (expected.named("_mip") ? 1u : 0u);
    const std::uint32_t coordinates = expected.starts("image_get_resinfo") ? 1u : CoordinateCounts.at(static_cast<std::size_t>(i.imageDimension)) + levels;
    const auto registers = [](std::uint32_t components, bool halves) { return halves ? (components + 1u) / 2u : components; };
    std::uint32_t addressRegisters = whole + 2u * registers(gradients, (flags & RdnaImageSampleFlagG16) != 0u) + registers(coordinates, i.imageA16);
    i.imageAddressComponents = whole + 2u * gradients + coordinates;
    if (expected.starts("image_bvh")) i.imageAddressComponents = addressRegisters = (i.imageA16 ? BvhShortAddressComponents : BvhAddressComponents) + (expected.starts("image_bvh64") ? 1u : 0u);
    const auto printedRegisters = printed.starts_with('[') ? static_cast<std::uint32_t>(std::ranges::count(printed, ',')) + 1u : RegisterCount(printed);
    if (addressRegisters != printedRegisters) throw std::runtime_error("LLVM reads " + std::to_string(printedRegisters) + " address registers, not " + std::to_string(addressRegisters));
}

void ExpectImage(Expectation& expected) {
    auto& i = expected.instruction;
    auto& reading = expected.reading;
    const bool intersects = expected.starts("image_bvh");
    i.imageOpcodeId = i.opcodeId;
    i.imageGlc = i.glc;
    i.imageSlc = i.slc;
    i.imageA16 = reading.has("a16");
    i.imageD16 = reading.has("d16");
    i.imageR128 = intersects ? expected.bits(15u, 15u) != 0u : reading.has("r128");
    i.imageDmask = intersects ? expected.bits(11u, 8u) : reading.number("dmask", 0u);
    i.imageSampler = reading.operands.size() == 4u;
    auto dimension = reading.value("dim").value_or("SQ_RSRC_IMG_1D");
    if (dimension == "SQ_RSRC_IMG_CUBE") dimension = "SQ_RSRC_IMG_2D_ARRAY";
    i.imageDimension = static_cast<RdnaImageDimension>(IndexIn(ImageDimensions, dimension.substr(std::string_view("SQ_RSRC_IMG_").size())));
    i.dataComponents = expected.starts("image_gather4") || expected.starts("image_msaa_load") ? 4u : static_cast<std::uint32_t>(std::popcount(i.imageDmask));
    i.imageSampleFlags = intersects ? 0u : SampleFlags(expected);
    i.imageNsaDwordCount = expected.bits(2u, 1u);
    ExpectImageAddress(expected, reading.operands.at(1u));
}

std::uint32_t DataDwords(const Expectation& expected) {
    const auto& i = expected.instruction;
    const auto& operands = expected.reading.operands;
    const auto name = expected.reading.mnemonic;
    const auto contains = [&](std::string_view part) { return expected.named(part); };
    if (operands.empty() || i.lds || StartsWithAny(name, CountedAsOneRegister)) return 1u;
    if (i.family == Family::SMEM && operands.front() == "null") {
        const auto count = name.substr(name.find_last_of('x') + 1u);
        return IsNumber(count) ? Number(count) : 1u;
    }
    if (name == "image_msaa_load") return i.imageD16 ? 2u : 4u;
    if (i.formatted) return static_cast<std::uint32_t>(name.size() - name.find_last_of('_') - 1u);
    if (i.family == Family::DS) return (contains("128") ? 4u : contains("96") ? 3u : contains("64") && !contains("2st64_b32") && !contains("2st64_rtn_b32") ? 2u : 1u) * (contains("read2") || contains("write2") || contains("wrxchg2") ? 2u : 1u);
    const bool dataLast = i.family == Family::FLAT && (contains("store") || (contains("atomic") && !i.glc));
    const std::uint32_t registers = RegisterCount(operands.at(dataLast ? 1u : 0u)) - expected.statusRegisters;
    const bool pair = contains("cmpswap") && i.family != Family::MIMG && (i.family != Family::FLAT || dataLast);
    return pair ? registers / 2u : registers;
}

void ExpectData(Expectation& expected) {
    auto& i = expected.instruction;
    const auto name = expected.reading.mnemonic;
    const auto contains = [&](std::string_view part) { return expected.named(part); };
    const bool image = i.family == Family::MIMG;
    const bool byte = contains("byte") || contains("_u8") || contains("_i8") || contains("_b8");
    const bool half = image ? i.imageD16 : contains("short") || contains("_u16") || contains("_i16") || contains("_b16");
    const bool wide = image && contains("atomic") && !contains("_f") && !half && i.imageDmask == (contains("cmpswap") ? 15u : 3u);
    i.dataBits = byte ? 8u : half ? 16u : wide ? 64u : 32u;
    i.dataSigned = contains("sbyte") || contains("sshort") || contains("_i8") || contains("_i16");
    i.typed = expected.starts("tbuffer");
    i.formatted = contains("buffer") && contains("format");
    i.memorySegment = expected.starts("scratch") ? 1u : expected.starts("global") ? 2u : 0u;
    i.dataDwordCount = DataDwords(expected);
    if (image || !contains("_d16") || contains("format_d16_xy") || name == "buffer_store_format_d16_hi_x") return;
    const std::uint32_t select = contains("_d16_hi") ? HighHalf : contains("store") ? WholeRegister : LowHalf;
    i.destination.sdwaSel = select;
    if (contains("write")) i.source1.sdwaSel = select;
}

void ExpectOffsets(Expectation& expected) {
    auto& i = expected.instruction;
    auto& reading = expected.reading;
    if (expected.named("_src2_")) {
        const auto offset = reading.number("offset", 0u);
        i.offsetFromAddress = (offset & 0x8000u) != 0u;
        if (!i.offsetFromAddress) i.secondaryOffset = static_cast<std::uint32_t>(static_cast<std::int32_t>(offset << 17u) >> 17u) * 4u;
    } else if (expected.named("read2") || expected.named("write2") || expected.named("wrxchg2")) {
        const std::uint32_t unit = (reading.mnemonic.ends_with("b64") ? 8u : 4u) * (expected.named("2st64") ? 64u : 1u);
        i.memoryOffset = reading.number("offset0", 0u) * unit;
        i.secondaryOffset = reading.number("offset1", 0u) * unit;
    } else {
        i.memoryOffset = Number(reading.value("offset").value_or(reading.scalarOffset));
    }
}

void ExpectMemory(Expectation& expected) {
    auto& i = expected.instruction;
    auto& reading = expected.reading;
    if (i.family == Family::MTBUF) {
        const auto format = reading.number("format", DefaultTypedFormat);
        i.dataFormat = format & 15u;
        i.numberFormat = format >> 4u;
    }
    if (i.family == Family::MIMG) ExpectImage(expected);
    ExpectData(expected);
    ExpectOffsets(expected);
}

void ExpectExport(Expectation& expected) {
    constexpr std::uint32_t PrimitiveTarget = 20u;
    auto& i = expected.instruction;
    const auto& operands = expected.reading.operands;
    const auto has = [&](std::string_view flag) { return std::ranges::find(operands, flag) != operands.end(); };
    const std::string_view name = operands.at(0u);
    const auto number = Number(name.substr(std::min(name.find_first_of("0123456789"), name.size())));
    i.exportTarget = name == "mrtz" ? 8u : name == "null" ? 9u : name == "prim" ? PrimitiveTarget : number + (name.starts_with("pos") ? 12u : name.starts_with("param") ? 32u : 0u);
    i.exportIsLast = has("done");
    i.exportIsCompressed = has("compr");
    i.exportValidMask = has("vm");
    const std::array<RdnaOperand*, 4> sources{&i.source0, &i.source1, &i.source2, &i.source3};
    for (std::uint32_t source = 0; source < sources.size(); ++source) {
        *sources[source] = Register(Kind::VectorRegister, expected.bits(39u + source * 8u, 32u + source * 8u));
        const auto text = operands.at(source + 1u);
        if (i.exportIsCompressed && text != operands.at((source | 1u) + 1u)) throw std::runtime_error("compressed export pair differs");
        if (text == "off") continue;
        i.exportEnableMask |= 1u << source;
        *sources[i.exportIsCompressed ? source / 2u : source] = Operand(expected, text);
    }
    if (operands.size() != 1u + sources.size() + i.exportIsLast + i.exportIsCompressed + i.exportValidMask) throw std::runtime_error("unread export operand");
    const bool primitive = i.exportTarget == PrimitiveTarget && i.exportIsLast && i.exportEnableMask == 1u;
    i.sourceCount = i.exportEnableMask == 0u ? 0u : primitive ? 1u : i.exportIsCompressed ? 2u : 4u;
}

RdnaInstruction Expect(const LlvmReading& llvm) {
    Expectation expected{llvm, Read(llvm.text)};
    auto& i = expected.instruction;
    for (std::string_view rest = llvm.ignored; !rest.empty();) {
        const auto word = rest.substr(0u, rest.find(' '));
        rest.remove_prefix(std::min(rest.size(), word.size() + 1u));
        if (!expected.reading.ignore(word)) throw std::runtime_error("not in the text: " + std::string(word));
        if (word == "tfe") expected.statusRegisters = 1u;
    }
    const auto encoding = std::ranges::find_if(Encodings, [&](const Encoding& candidate) { return llvm.words[0] >> candidate.low == candidate.value; });
    if (encoding == Encodings.end()) throw std::runtime_error("unknown encoding");
    i.op = llvm.op;
    i.programCounter = ProgramCounter;
    i.wordCount = llvm.wordCount;
    i.rawWords = llvm.words;
    i.family = encoding->family;
    i.opcodeId = expected.bits(encoding->opcodeHigh, encoding->opcodeLow);
    if (i.family == Family::MTBUF) i.opcodeId |= expected.bits(53u, 53u) << 3u;
    if (i.family == Family::MIMG) i.opcodeId |= expected.bits(0u, 0u) << 7u;
    if (i.family == Family::EXP) {
        ExpectExport(expected);
    } else if (i.family == Family::SOPP) {
        ExpectProgramFlow(expected);
    } else {
        if (i.family >= Family::SMEM) {
            ExpectMemoryFlags(expected);
            ExpectOperands(expected);
            ExpectMemory(expected);
        } else {
            ExpectOperands(expected);
            ExpectAluModifiers(expected);
            ExpectHalfSelects(expected);
            if (expected.starts("s_call") || expected.starts("s_subvector")) ExpectBranch(expected, i.source0.value);
        }
    }
    const auto unread = std::ranges::find(expected.reading.modifiers, false, &Modifier::read);
    if (unread != expected.reading.modifiers.end()) throw std::runtime_error("not compared: " + std::string(unread->text));
    return i;
}

RdnaInstruction Decode(const LlvmReading& llvm) {
    std::vector<std::uint32_t> code(WordIndex, EndProgram);
    code.insert(code.end(), llvm.words.begin(), llvm.words.begin() + llvm.wordCount);
    code.push_back(EndProgram);
    return DecodeRdnaInstruction(ProgramCounter, code, WordIndex);
}

}

int main() {
    std::size_t failures = 0;
    for (const auto& llvm : LlvmReadings) {
        std::string difference;
        try {
            difference = Difference(Expect(llvm), Decode(llvm));
        } catch (const std::exception& error) {
            difference = error.what();
        }
        if (difference.empty()) continue;
        std::fprintf(stderr, "%08x %s: %s\n", llvm.words[0], std::string(llvm.text).c_str(), difference.c_str());
        ++failures;
    }
    std::fprintf(stderr, "%zu of %zu instructions decode as %s reads them\n", std::size(LlvmReadings) - failures, std::size(LlvmReadings), Source.data());
    return failures == 0u ? 0 : 1;
}
