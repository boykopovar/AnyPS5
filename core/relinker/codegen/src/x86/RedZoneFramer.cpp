#include <codegen/x86/RedZoneFramer.hpp>
#include <codegen/CodegenException.hpp>
#include <codegen/IInstructionScanner.hpp>
#include <codegen/x86/Amd64OnlySubstitutionTable.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>

namespace Codegen {

namespace {

constexpr std::uint8_t kRegRsp = 4;
constexpr std::uint8_t kRegRbp = 5;
constexpr std::size_t kJumpBytes = 5;
constexpr std::size_t kMaxInstructionBytes = 15;
constexpr std::int64_t kRedZoneBytes = 0x80;
constexpr std::int64_t kStackAlignment = 16;
constexpr std::uint8_t kJumpBack[] = {0xe9, 0x00, 0x00, 0x00, 0x00};

constexpr std::int64_t kThunkGapLimit = 0x800;
constexpr std::int64_t kJumpTableEntryLimit = 4096;

std::vector<std::uint8_t> lowerRsp(const std::int64_t shift) {
    if (shift <= 0x80) return {0x48, 0x8d, 0x64, 0x24, static_cast<std::uint8_t>(-shift)};
    const auto value = static_cast<std::uint32_t>(-shift);
    return {0x48, 0x8d, 0xa4, 0x24, static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
}

std::vector<std::uint8_t> raiseRsp(const std::int64_t shift) {
    const auto value = static_cast<std::uint32_t>(shift);
    return {0x48, 0x8d, 0xa4, 0x24, static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
}

struct MemoryUse {
    bool UsesRsp = false;
    bool RegisterRsp = false;
    bool RbpBased = false;
    std::int64_t RbpDisp = 0;
    bool RspBased = false;
    std::int64_t RspDisp = 0;
    std::uint8_t Mod = 0;
    std::size_t DispOffset = 0;
    bool Indexed = false;
    bool Address = false;
};

struct Insn {
    std::size_t Offset;
    std::size_t Length;
    DecodedInstructionInfo Info;
    MemoryUse Use{};
};

bool segmentAccess(const DecodedInstructionInfo& info) {
    return info.HasMemoryOperand && (info.SegmentPrefix == 0x64 || info.SegmentPrefix == 0x65);
}

std::optional<std::uint8_t> pushedRegister(const std::uint8_t* code, const Insn& insn) {
    if (insn.Length == 1 && code[0] >= 0x50 && code[0] <= 0x57 && code[0] != 0x50 + kRegRsp) return static_cast<std::uint8_t>(code[0] - 0x50);
    if (insn.Length == 2 && code[0] == 0x41 && code[1] >= 0x50 && code[1] <= 0x57) return static_cast<std::uint8_t>(code[1] - 0x50 + 8);
    return std::nullopt;
}

std::optional<std::uint8_t> poppedRegister(const std::uint8_t* code, const Insn& insn) {
    if (insn.Length == 1 && code[0] >= 0x58 && code[0] <= 0x5f && code[0] != 0x58 + kRegRsp) return static_cast<std::uint8_t>(code[0] - 0x58);
    if (insn.Length == 2 && code[0] == 0x41 && code[1] >= 0x58 && code[1] <= 0x5f) return static_cast<std::uint8_t>(code[1] - 0x58 + 8);
    return std::nullopt;
}

bool pushesOrPops(const std::uint8_t* code, const Insn& insn) {
    if (pushedRegister(code, insn) || poppedRegister(code, insn)) return true;
    const auto& info = insn.Info;
    const auto lead = code[info.OpcodeOffset];
    if (info.RexPrefix == 0 && (lead == 0xc4 || lead == 0xc5 || lead == 0x62 || lead == 0x8f) && info.Opcode != 0x8f) return false;
    if (info.IsTwoByteOpcode) return info.Opcode == 0xa0 || info.Opcode == 0xa1 || info.Opcode == 0xa8 || info.Opcode == 0xa9;
    const auto reg = static_cast<std::uint8_t>((info.ModRmByte >> 3) & 7);
    return (info.Opcode >= 0x50 && info.Opcode <= 0x5f) || info.Opcode == 0x68 || info.Opcode == 0x6a || info.Opcode == 0x9c || info.Opcode == 0x9d || (info.Opcode == 0x8f && info.HasModRm && reg == 0) || (info.Opcode == 0xff && info.HasModRm && reg == 6);
}

std::optional<std::int64_t> rspAdjustment(const std::uint8_t* code, const Insn& insn) {
    std::int32_t value = 0;
    if (insn.Length == 4 && code[0] == 0x48 && code[1] == 0x83 && (code[2] == 0xec || code[2] == 0xc4)) {
        const std::int64_t amount = static_cast<std::int8_t>(code[3]);
        return code[2] == 0xec ? -amount : amount;
    }
    if (insn.Length == 7 && code[0] == 0x48 && code[1] == 0x81 && (code[2] == 0xec || code[2] == 0xc4)) {
        std::memcpy(&value, code + 3, 4);
        return code[2] == 0xec ? -std::int64_t{value} : std::int64_t{value};
    }
    if (insn.Length == 5 && std::memcmp(code, "\x48\x8d\x64\x24", 4) == 0) return static_cast<std::int8_t>(code[4]);
    if (insn.Length == 8 && std::memcmp(code, "\x48\x8d\xa4\x24", 4) == 0) {
        std::memcpy(&value, code + 4, 4);
        return value;
    }
    return std::nullopt;
}

std::optional<std::uint8_t> scratchBesideOperand(const std::uint8_t* code, const Insn& insn) {
    const auto& info = insn.Info;
    if (!info.HasModRm || (info.ModRmByte >> 6) == 3) return std::nullopt;
    std::set<std::uint8_t> named;
    const auto rm = static_cast<std::uint8_t>(info.ModRmByte & 7);
    if (rm == 4) {
        if (info.ModRmOffset + 1 >= insn.Length) return std::nullopt;
        const auto sib = code[info.ModRmOffset + 1];
        named.insert(static_cast<std::uint8_t>((sib & 7) | ((info.RexPrefix & 1) << 3)));
        named.insert(static_cast<std::uint8_t>(((sib >> 3) & 7) | ((info.RexPrefix & 2) << 2)));
    } else {
        named.insert(static_cast<std::uint8_t>(rm | ((info.RexPrefix & 1) << 3)));
    }
    for (std::uint8_t reg = 0; reg < 4; ++reg)
        if (!named.contains(reg)) return reg;
    return std::nullopt;
}

std::vector<std::uint8_t> withRegField(const std::uint8_t* code, const Insn& insn, const std::uint8_t reg) {
    std::vector<std::uint8_t> bytes(code, code + insn.Length);
    bytes[insn.Info.ModRmOffset] = static_cast<std::uint8_t>((bytes[insn.Info.ModRmOffset] & 0xc7) | ((reg & 7) << 3));
    return bytes;
}

bool xopPrefixed(const std::uint8_t* code, const Insn& insn) {
    const auto at = insn.Info.OpcodeOffset;
    return code[at] == 0x8f && at + 1 < insn.Length && (code[at + 1] & 0x1f) >= 8;
}

void extensionBits(const std::uint8_t* code, const Insn& insn, bool& r, bool& x, bool& b) {
    const auto& info = insn.Info;
    r = x = b = false;
    if (info.RexPrefix != 0) {
        r = (info.RexPrefix & 4) != 0;
        x = (info.RexPrefix & 2) != 0;
        b = (info.RexPrefix & 1) != 0;
        return;
    }
    const auto lead = code[info.OpcodeOffset];
    if ((lead == 0xc4 || lead == 0x62 || xopPrefixed(code, insn)) && info.OpcodeOffset + 1 < insn.Length) {
        r = (code[info.OpcodeOffset + 1] & 0x80) == 0;
        x = (code[info.OpcodeOffset + 1] & 0x40) == 0;
        b = (code[info.OpcodeOffset + 1] & 0x20) == 0;
    } else if (lead == 0xc5 && info.OpcodeOffset + 1 < insn.Length) {
        r = (code[info.OpcodeOffset + 1] & 0x80) == 0;
    }
}

std::uint8_t legacyPp(const std::uint8_t* code, const Insn& insn) {
    std::uint8_t repeat = 0;
    bool operandSize = false;
    for (std::size_t index = 0; index < insn.Info.OpcodeOffset; ++index) {
        if (code[index] == 0x66) operandSize = true;
        else if (code[index] == 0xf3) repeat = 2;
        else if (code[index] == 0xf2) repeat = 3;
    }
    return repeat != 0 ? repeat : (operandSize ? std::uint8_t{1} : std::uint8_t{0});
}

bool twoByteScalarRegisterIsGeneral(const std::uint8_t op) {
    return op == 0x02 || op == 0x03 || (op >= 0x40 && op <= 0x4f) || op == 0xa3 || op == 0xa4 || op == 0xa5 || op == 0xab || op == 0xac || op == 0xad || op == 0xaf || op == 0xb0 || op == 0xb1 || op == 0xb3 || op == 0xb6 || op == 0xb7 || op == 0xb8 || (op >= 0xbb && op <= 0xbf) || op == 0xc0 || op == 0xc1 || op == 0xc3;
}

bool map1RegisterIsGeneral(const std::uint8_t op, const std::uint8_t pp, const std::uint8_t mod, const bool vex, const bool evex) {
    if (!vex && !evex && twoByteScalarRegisterIsGeneral(op)) return true;
    if ((op == 0x2c || op == 0x2d) && (pp == 2 || pp == 3)) return true;
    if (op == 0x50 && !evex && mod == 3 && (pp == 0 || pp == 1)) return true;
    return (op == 0xc5 || (op == 0xd7 && !evex)) && mod == 3 && (pp == 1 || (!vex && !evex && pp == 0));
}

bool map1RmIsGeneral(const std::uint8_t op, const std::uint8_t pp, const std::uint8_t reg, const std::uint8_t rex, const bool vex, const bool evex) {
    if (!vex && !evex) {
        if (twoByteScalarRegisterIsGeneral(op) || op == 0xba) return true;
        if ((op == 0x00 && reg <= 1) || (op == 0x01 && reg == 4)) return true;
        if (op >= 0x90 && op <= 0x9f && pp == 0 && rex != 0) return true;
        if (op == 0xae && pp == 2 && reg <= 3) return true;
        if (op == 0xc7 && reg >= 6 && (pp <= 1 || (pp == 2 && reg == 7))) return true;
    }
    if (op == 0x2a && (pp == 2 || pp == 3)) return true;
    return (op == 0x6e || op == 0x7e || op == 0xc4) && (pp == 1 || (!vex && !evex && pp == 0));
}

bool extendedOpcodeUsesRsp(const std::uint8_t* code, const Insn& insn, const std::uint8_t mod, const std::uint8_t reg, const std::uint8_t rm, const bool r, const bool b) {
    const auto& info = insn.Info;
    const auto at = info.OpcodeOffset;
    const auto lead = code[at];
    const bool regRsp = reg == kRegRsp && !r;
    const bool rmRsp = mod == 3 && rm == kRegRsp && !b;
    if (info.RexPrefix == 0 && xopPrefixed(code, insn)) {
        if (at + 3 >= insn.Length) return false;
        const auto map = static_cast<std::uint8_t>(code[at + 1] & 0x1f);
        const auto vvvv = static_cast<std::uint8_t>((~code[at + 2] >> 3) & 0xf);
        const auto op = code[at + 3];
        if (map == 9 && (op == 0x01 || op == 0x02)) return rmRsp || vvvv == kRegRsp;
        if (map == 10 && op == 0x10) return regRsp || rmRsp;
        return false;
    }
    std::uint8_t map = 0;
    std::uint8_t pp = 0;
    std::uint8_t op = 0;
    std::uint8_t vvvv = 0;
    bool isVex = false;
    bool isEvex = false;
    if (info.RexPrefix == 0 && (lead == 0xc4 || lead == 0xc5)) {
        if (at + (lead == 0xc5 ? 2u : 3u) >= insn.Length) return false;
        isVex = true;
        map = lead == 0xc5 ? std::uint8_t{1} : static_cast<std::uint8_t>(code[at + 1] & 0x1f);
        const auto second = code[lead == 0xc5 ? at + 1 : at + 2];
        pp = static_cast<std::uint8_t>(second & 3);
        vvvv = static_cast<std::uint8_t>((~second >> 3) & 0xf);
        op = code[lead == 0xc5 ? at + 2 : at + 3];
    } else if (info.RexPrefix == 0 && lead == 0x62) {
        if (at + 4 >= insn.Length) return false;
        isEvex = true;
        map = static_cast<std::uint8_t>(code[at + 1] & 0x07);
        pp = static_cast<std::uint8_t>(code[at + 2] & 3);
        op = code[at + 4];
    } else if (info.IsTwoByteOpcode) {
        pp = legacyPp(code, insn);
        if (info.Opcode == 0x38 || info.Opcode == 0x3a) {
            if (at + 2 >= insn.Length) return false;
            map = info.Opcode == 0x38 ? std::uint8_t{2} : std::uint8_t{3};
            op = code[at + 2];
        } else {
            map = 1;
            op = info.Opcode;
        }
    } else {
        return false;
    }
    if (map == 1) return (regRsp && map1RegisterIsGeneral(op, pp, mod, isVex, isEvex)) || (rmRsp && map1RmIsGeneral(op, pp, reg, info.RexPrefix, isVex, isEvex));
    if (map == 2) {
        if (isVex) return (op == 0xf2 || op == 0xf3 || op == 0xf5 || op == 0xf6 || op == 0xf7) && ((op != 0xf3 && regRsp) || rmRsp || vvvv == kRegRsp);
        if (!isEvex) {
            const bool regGen = ((op == 0xf0 || op == 0xf1) && (pp <= 1 || pp == 3)) || (op == 0xf6 && (pp == 1 || pp == 2)) || (op == 0xf8 && pp == 1) || (op == 0xf9 && pp == 0);
            const bool rmGen = (op == 0xf0 && pp == 3 && info.RexPrefix != 0) || (op == 0xf1 && pp == 3) || (op == 0xf6 && (pp == 1 || pp == 2));
            return (regRsp && regGen) || (rmRsp && rmGen);
        }
        return false;
    }
    if (map == 3) {
        if (isVex && op == 0xf0 && pp == 3) return regRsp || rmRsp;
        return rmRsp && pp == 1 && ((op >= 0x14 && op <= 0x17) || op == 0x20 || op == 0x22);
    }
    return false;
}

MemoryUse memoryUse(const std::uint8_t* code, const Insn& insn) {
    MemoryUse use;
    const auto& info = insn.Info;
    if (!info.HasModRm) {
        const auto op = info.Opcode;
        if ((info.RexPrefix & 1) == 0
            && ((!info.IsTwoByteOpcode && (op == 0x54 || op == 0x5c || op == 0x94 || op == 0xbc || (op == 0xb4 && info.RexPrefix != 0)))
                || (info.IsTwoByteOpcode && op == 0xcc)))
            use.UsesRsp = use.RegisterRsp = true;
        return use;
    }
    if (info.ModRmOffset == 0 || info.ModRmOffset >= insn.Length) return use;
    bool r = false;
    bool x = false;
    bool b = false;
    extensionBits(code, insn, r, x, b);
    const auto modrm = info.ModRmByte;
    const auto mod = static_cast<std::uint8_t>(modrm >> 6);
    const auto reg = static_cast<std::uint8_t>((modrm >> 3) & 7);
    const auto rm = static_cast<std::uint8_t>(modrm & 7);
    const bool vex = info.RexPrefix == 0 && (code[info.OpcodeOffset] == 0xc4 || code[info.OpcodeOffset] == 0xc5 || code[info.OpcodeOffset] == 0x62 || xopPrefixed(code, insn));
    const auto op = info.Opcode;
    const bool ah = info.RexPrefix == 0 && !vex;
    const bool byteOneByte = !info.IsTwoByteOpcode && ((op <= 0x3f && (op & 7) <= 3 && (op & 1) == 0) || op == 0x80 || op == 0x82 || op == 0x84 || op == 0x86 || op == 0x88 || op == 0x8a || op == 0xc0 || op == 0xc6 || op == 0xd0 || op == 0xd2 || op == 0xf6 || op == 0xfe);
    const bool byteTwoByteReg = info.IsTwoByteOpcode && (op == 0xb0 || op == 0xc0);
    const bool byteTwoByteRm = info.IsTwoByteOpcode && (op == 0xb0 || op == 0xc0 || op == 0xb6 || op == 0xbe);
    if (!vex && !info.IsTwoByteOpcode && reg == kRegRsp && !r && !(ah && byteOneByte)) {
        if ((op <= 0x3f && (op & 7) <= 3) || op == 0x63 || op == 0x69 || op == 0x6b || (op >= 0x84 && op <= 0x8b) || op == 0x8d) use.UsesRsp = use.RegisterRsp = true;
    }
    if ((vex || info.IsTwoByteOpcode) && extendedOpcodeUsesRsp(code, insn, mod, reg, rm, r, b)) {
        const bool regRsp = reg == kRegRsp && !r;
        const bool rmRsp = mod == 3 && rm == kRegRsp && !b;
        const bool regAh = ah && byteTwoByteReg && regRsp;
        const bool rmAh = ah && byteTwoByteRm && rmRsp;
        const bool onlyAh = (regAh || rmAh) && (!regRsp || regAh) && (!rmRsp || rmAh);
        if (!onlyAh) use.UsesRsp = use.RegisterRsp = true;
    }
    if (mod == 3) {
        const bool generalPurpose = !vex && !info.IsTwoByteOpcode && !(info.Opcode >= 0xd8 && info.Opcode <= 0xdf) && !(ah && byteOneByte);
        if (generalPurpose && rm == kRegRsp && !b) use.UsesRsp = use.RegisterRsp = true;
        return use;
    }
    std::size_t at = info.ModRmOffset + 1;
    std::uint8_t base = rm;
    bool baseExtended = b;
    bool indexed = false;
    if (rm == 4) {
        if (at >= insn.Length) return use;
        const auto sib = code[at++];
        base = sib & 7;
        indexed = ((sib >> 3) & 7) != 4 || x;
        if (mod == 0 && base == 5) return use;
    } else if (mod == 0 && rm == 5) {
        return use;
    }
    std::int64_t disp = 0;
    if (mod == 1 && at < insn.Length) disp = static_cast<std::int8_t>(code[at]);
    if (mod == 2 && at + 4 <= insn.Length) {
        std::int32_t value = 0;
        std::memcpy(&value, code + at, 4);
        disp = value;
    }
    if (base == kRegRsp && !baseExtended) {
        use.UsesRsp = true;
        use.RspBased = true;
        use.RspDisp = disp;
        use.Mod = mod;
        use.DispOffset = at;
        use.Indexed = indexed;
        use.Address = !vex && !info.IsTwoByteOpcode && info.Opcode == 0x8d;
    }
    if (base == kRegRbp && !baseExtended && mod != 0) {
        use.RbpBased = true;
        use.RbpDisp = disp;
        use.Indexed = indexed;
    }
    return use;
}

std::optional<std::vector<std::uint8_t>> movedDisplacement(const MemoryUse& use, const std::int64_t shift) {
    const auto moved = use.RspDisp + shift;
    if (use.Mod == 1 && moved <= std::numeric_limits<std::int8_t>::max()) return std::vector<std::uint8_t>{static_cast<std::uint8_t>(moved)};
    if (use.Mod == 2 && moved <= std::numeric_limits<std::int32_t>::max()) {
        const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(moved));
        return std::vector<std::uint8_t>{static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
    }
    return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> withDisplacement(const std::uint8_t* code, const Insn& insn, const MemoryUse& use, const std::int64_t disp, const bool wide = false) {
    if (disp < std::numeric_limits<std::int32_t>::min() || disp > std::numeric_limits<std::int32_t>::max()) return std::nullopt;
    const std::size_t oldBytes = use.Mod == 1 ? 1 : use.Mod == 2 ? 4 : 0;
    if (use.DispOffset + oldBytes > insn.Length) return std::nullopt;
    const bool narrow = !wide && disp >= std::numeric_limits<std::int8_t>::min() && disp <= std::numeric_limits<std::int8_t>::max();
    std::vector<std::uint8_t> bytes(code, code + use.DispOffset);
    bytes[insn.Info.ModRmOffset] = static_cast<std::uint8_t>((bytes[insn.Info.ModRmOffset] & 0x3f) | (narrow ? 0x40 : 0x80));
    const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(disp));
    for (std::size_t index = 0; index < (narrow ? 1u : 4u); ++index) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    bytes.insert(bytes.end(), code + use.DispOffset + oldBytes, code + insn.Length);
    return bytes;
}

bool fitsBeforeStubLiterals(const TrampolineSite& site, const RedZoneSiteEdit& edit) {
    if (edit.ReplacedLength == 0 || edit.ReplacedLength >= edit.Bytes.size() ||
        edit.Bytes.size() > kMaxInstructionBytes ||
        edit.BodyOffset > site.ReturnBranchOffset || edit.ReplacedLength != site.ReturnBranchOffset - edit.BodyOffset ||
        site.ReturnBranchOffset > site.Body.size() || kJumpBytes > site.Body.size() - site.ReturnBranchOffset) return false;
    const auto growth = edit.Bytes.size() - edit.ReplacedLength;
    const auto padding = site.ReturnBranchOffset + kJumpBytes;
    constexpr auto align = Amd64OnlySubstitutionTable::kStubAlignment;
    if (growth > site.Body.size() - padding ||
        growth > (align - padding % align) % align ||
        std::any_of(site.Relocations.begin(), site.Relocations.end(), [&](const StubRelocation& relocation) { return relocation.InstructionEnd > edit.BodyOffset; })) return false;
    const auto branch = site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset);
    return std::equal(std::begin(kJumpBack), std::end(kJumpBack), branch) &&
        std::all_of(branch + kJumpBytes, branch + kJumpBytes + growth, [](const auto byte) { return byte == Amd64OnlySubstitutionTable::kTrapFill; });
}

std::optional<std::pair<std::uint8_t, std::uint8_t>> modRmFields(const std::uint8_t* code, const Insn& insn, const std::uint8_t opcode, const bool wide, const bool registerForm) {
    const auto& info = insn.Info;
    if (info.IsTwoByteOpcode || info.Opcode != opcode || code[info.OpcodeOffset] != opcode || !info.HasModRm) return std::nullopt;
    if (wide && (info.RexPrefix & 0x08) == 0) return std::nullopt;
    if (((info.ModRmByte >> 6) == 3) != registerForm) return std::nullopt;
    const auto reg = static_cast<std::uint8_t>(((info.ModRmByte >> 3) & 7) | ((info.RexPrefix & 0x04) << 1));
    const auto rm = static_cast<std::uint8_t>((info.ModRmByte & 7) | ((info.RexPrefix & 0x01) << 3));
    return std::pair{reg, rm};
}

struct JumpTableDispatch {
    std::optional<std::int64_t> Table;
};

std::optional<JumpTableDispatch> jumpTableDispatch(const std::vector<Insn>& body, const std::size_t k, const std::uint8_t* segment) {
    const auto at = [&](const std::size_t j) { return segment + body[j].Offset; };
    const auto& jump = body[k];
    if (jump.Info.FlowKind != ControlFlowKind::IndirectJump) return std::nullopt;
    const auto jumpForm = modRmFields(at(k), jump, 0xff, false, true);
    if (!jumpForm || (jump.Info.ModRmByte >> 3 & 7) != 4) return std::nullopt;
    const auto target = jumpForm->second;
    std::optional<std::uint8_t> addBase;
    bool loaded = false;
    bool sameBase = false;
    std::set<std::uint8_t> holders;
    const auto vectorOnly = [&](const std::uint8_t* code, const Insn& insn) {
        const auto at = insn.Info.OpcodeOffset;
        const auto lead = code[at];
        if (insn.Info.RexPrefix != 0 || (lead != 0xc4 && lead != 0xc5) || at + 3 >= insn.Length) return false;
        const auto map = lead == 0xc5 ? std::uint8_t{1} : static_cast<std::uint8_t>(code[at + 1] & 0x1f);
        const auto op = code[lead == 0xc5 ? at + 2 : at + 3];
        if (map == 1) return op != 0x7e && op != 0x50 && op != 0xd7 && op != 0xc5 && op != 0x2c && op != 0x2d;
        if (map == 2) return op < 0xf0;
        if (map == 3) return op < 0x14 || op > 0x17;
        return false;
    };
    for (std::size_t back = 1, counted = 0; back <= 64 && back <= k && counted < 16; ++back) {
        const auto j = k - back;
        const auto* code = at(j);
        const auto& insn = body[j];
        if (!vectorOnly(code, insn)) ++counted;
        if (!addBase) {
            if (const auto add = modRmFields(code, insn, 0x01, true, true); add && add->second == target) addBase = add->first;
            else if (const auto add3 = modRmFields(code, insn, 0x03, true, true); add3 && add3->first == target) addBase = add3->second;
            if (addBase) holders.insert(*addBase);
            continue;
        }
        if (!loaded) {
            const auto load = modRmFields(code, insn, 0x63, true, false);
            if (!load || load->first != target || (insn.Info.ModRmByte & 7) != 4) continue;
            if (insn.Info.ModRmOffset == 0 || insn.Info.ModRmOffset + 2 > insn.Length) return std::nullopt;
            const auto sib = code[insn.Info.ModRmOffset + 1];
            const auto mod = insn.Info.ModRmByte >> 6;
            const auto base = static_cast<std::uint8_t>((sib & 7) | ((insn.Info.RexPrefix & 0x01) << 3));
            const auto index = static_cast<std::uint8_t>(((sib >> 3) & 7) | ((insn.Info.RexPrefix & 0x02) << 2));
            if ((sib >> 6) != 2 || index == 4 || ((sib & 7) == 5 && mod == 0)) return std::nullopt;
            if (mod == 1 && code[insn.Info.ModRmOffset + 2] != 0) return std::nullopt;
            if (mod == 2) return std::nullopt;
            holders.insert(base);
            loaded = true;
            sameBase = base == *addBase;
            continue;
        }
        if (const auto copy = modRmFields(code, insn, 0x89, true, true); copy && holders.contains(copy->second)) {
            holders.erase(copy->second);
            holders.insert(copy->first);
            continue;
        }
        if (const auto copy = modRmFields(code, insn, 0x8b, true, true); copy && holders.contains(copy->first)) {
            holders.erase(copy->first);
            holders.insert(copy->second);
            continue;
        }
        if (const auto lea = modRmFields(code, insn, 0x8d, true, false); lea && insn.Info.HasRipRelativeDisp && holders.contains(lea->first)) {
            if (holders.size() != 1) return std::nullopt;
            std::int32_t disp = 0;
            std::memcpy(&disp, code + insn.Info.RipRelativeDispOffset, 4);
            return JumpTableDispatch{static_cast<std::int64_t>(insn.Offset + insn.Length) + disp};
        }
    }
    if (loaded && sameBase) return JumpTableDispatch{std::nullopt};
    return std::nullopt;
}

bool absoluteTableJump(const std::uint8_t* code, const Insn& insn) {
    const auto& info = insn.Info;
    if (info.FlowKind != ControlFlowKind::IndirectJump || info.IsTwoByteOpcode || info.Opcode != 0xff || !info.HasModRm || ((info.ModRmByte >> 3) & 7) != 4) return false;
    const auto mod = info.ModRmByte >> 6;
    if ((info.ModRmByte & 7) != 4 || mod >= 2 || info.ModRmOffset == 0 || info.ModRmOffset + 1 >= insn.Length) return false;
    const auto sib = code[info.ModRmOffset + 1];
    if ((sib >> 6) != 3 || (((sib >> 3) & 7) == 4 && (info.RexPrefix & 2) == 0)) return false;
    if ((mod == 0 && (sib & 7) == 5) || ((sib & 7) == kRegRsp && (info.RexPrefix & 1) == 0)) return false;
    return mod == 0 || (info.ModRmOffset + 2 < insn.Length && code[info.ModRmOffset + 2] == 0);
}

std::vector<std::uint8_t> memoryOperand(const std::uint8_t opcode, const std::uint8_t reg, const std::uint8_t base, const std::int32_t disp, const bool rexW = true) {
    const bool narrow = disp >= std::numeric_limits<std::int8_t>::min() && disp <= std::numeric_limits<std::int8_t>::max();
    std::vector<std::uint8_t> out;
    const auto rex = static_cast<std::uint8_t>((rexW ? 0x48 : 0x40) | ((reg & 8) >> 1) | ((base & 8) >> 3));
    if (rex != 0x40) out.push_back(rex);
    out.push_back(opcode);
    out.push_back(static_cast<std::uint8_t>((narrow ? 0x40 : 0x80) | ((reg & 7) << 3) | (base & 7)));
    if ((base & 7) == kRegRsp) out.push_back(0x24);
    const auto value = static_cast<std::uint32_t>(disp);
    for (std::size_t index = 0; index < (narrow ? 1u : 4u); ++index) out.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    return out;
}

constexpr std::int64_t kRelocatedShift = kRedZoneBytes;

struct CopiedRip {
    std::size_t Offset;
    std::size_t End;
    std::int64_t Target;
    bool AddressSize32;
};

struct Copied {
    std::vector<std::uint8_t> Bytes;
    std::vector<CopiedRip> Rips;

    void Append(const Copied& other) {
        for (auto rip : other.Rips) {
            rip.Offset += Bytes.size();
            rip.End += Bytes.size();
            Rips.push_back(rip);
        }
        Bytes.insert(Bytes.end(), other.Bytes.begin(), other.Bytes.end());
    }

    void Prepend(const Copied& other) {
        for (auto& rip : Rips) {
            rip.Offset += other.Bytes.size();
            rip.End += other.Bytes.size();
        }
        Rips.insert(Rips.begin(), other.Rips.begin(), other.Rips.end());
        Bytes.insert(Bytes.begin(), other.Bytes.begin(), other.Bytes.end());
    }
};

struct OperandStub {
    std::size_t First;
    std::size_t Last;
    std::size_t Begin;
    std::size_t End;
    Copied Body;
    std::size_t Operands = 0;
    std::vector<StubRelocation> Relocations = {};
};

struct ExitSite {
    std::size_t First;
    std::size_t Tail;
    std::size_t Begin;
    std::size_t TailBegin;
    std::size_t End;
    Copied Lead;
    std::size_t Operands = 0;
    Copied Trail;
};

void markRangeBits(std::vector<std::uint64_t>& bits, const std::size_t begin, const std::size_t end, const std::size_t limit) {
    const auto hi = std::min(end, limit);
    if (begin >= hi) return;
    const auto firstWord = begin >> 6;
    const auto lastWord = (hi - 1) >> 6;
    const auto headMask = ~std::uint64_t{0} << (begin & 63);
    const auto tailShift = hi & 63;
    const auto tailMask = tailShift == 0 ? ~std::uint64_t{0} : (std::uint64_t{1} << tailShift) - 1;
    if (firstWord == lastWord) {
        bits[firstWord] |= headMask & tailMask;
        return;
    }
    bits[firstWord] |= headMask;
    for (auto w = firstWord + 1; w < lastWord; ++w) bits[w] = ~std::uint64_t{0};
    bits[lastWord] |= tailMask;
}

bool anyBitInRange(const std::vector<std::uint64_t>& bits, const std::size_t begin, const std::size_t end, const std::size_t limit) {
    const auto hi = std::min(end, limit);
    if (begin >= hi) return false;
    const auto firstWord = begin >> 6;
    const auto lastWord = (hi - 1) >> 6;
    const auto headMask = ~std::uint64_t{0} << (begin & 63);
    const auto tailShift = hi & 63;
    const auto tailMask = tailShift == 0 ? ~std::uint64_t{0} : (std::uint64_t{1} << tailShift) - 1;
    if (firstWord == lastWord) return (bits[firstWord] & headMask & tailMask) != 0;
    if ((bits[firstWord] & headMask) != 0) return true;
    for (auto w = firstWord + 1; w < lastWord; ++w)
        if (bits[w] != 0) return true;
    return (bits[lastWord] & tailMask) != 0;
}

struct InsnLookup {
    std::size_t Base = 0;
    std::size_t Span = 0;
    std::vector<std::int32_t> IndexByOffset;
    bool Direct = false;

    void Reset(const std::vector<Insn>& body) {
        if (!Direct) return;
        for (const auto& insn : body) IndexByOffset[insn.Offset - Base] = -1;
        Direct = false;
    }

    void Prepare(const std::vector<Insn>& body) {
        if (body.empty()) return;
        Base = body.front().Offset;
        const auto end = body.back().Offset + body.back().Length;
        Span = end > Base ? end - Base : 0;
        if (Span <= 1048576 && body.size() <= static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
            if (IndexByOffset.size() < Span) IndexByOffset.resize(Span, -1);
            for (std::size_t i = 0; i < body.size(); ++i)
                IndexByOffset[body[i].Offset - Base] = static_cast<std::int32_t>(i);
            Direct = true;
        }
    }

    std::optional<std::size_t> Find(const std::vector<Insn>& body, const std::size_t offset) const {
        if (Direct) {
            if (offset < Base || offset - Base >= Span) return std::nullopt;
            const auto index = IndexByOffset[offset - Base];
            if (index < 0) return std::nullopt;
            return static_cast<std::size_t>(index);
        }
        const auto it = std::lower_bound(body.begin(), body.end(), offset, [](const Insn& insn, const std::size_t target) { return insn.Offset < target; });
        if (it == body.end() || it->Offset != offset) return std::nullopt;
        return static_cast<std::size_t>(it - body.begin());
    }
};

struct ScopedInsnLookup {
    InsnLookup& Lookup;
    const std::vector<Insn>& Body;
    ~ScopedInsnLookup() { Lookup.Reset(Body); }
};

std::optional<std::vector<RedZoneFunction>> liveRedZoneSpans(const std::uint8_t* seg, const std::vector<Insn>& body, const InsnLookup& lookup, const std::uint64_t base, const std::size_t limit) {
    if (body.empty()) return std::nullopt;
    const auto begin = static_cast<std::int64_t>(body.front().Offset);
    const auto end = static_cast<std::int64_t>(body.back().Offset + body.back().Length);
    std::vector<std::vector<std::size_t>> predecessors(body.size());
    std::vector<bool> live(body.size(), false);
    std::vector<std::size_t> work;
    const auto mark = [&](const std::size_t k) {
        if (live[k]) return;
        live[k] = true;
        work.push_back(k);
    };
    for (std::size_t k = 0; k < body.size(); ++k) {
        const auto& insn = body[k];
        const auto* code = seg + insn.Offset;
        const auto flow = insn.Info.FlowKind;
        if (flow == ControlFlowKind::Call || flow == ControlFlowKind::IndirectCall || flow == ControlFlowKind::IndirectJump) return std::nullopt;
        const auto lead = code[insn.Info.OpcodeOffset];
        if (pushesOrPops(code, insn) || rspAdjustment(code, insn) || (!insn.Info.IsTwoByteOpcode && (lead == 0xc8 || lead == 0xc9))) return std::nullopt;
        const auto& use = insn.Use;
        if (use.RegisterRsp || (use.RspBased && (use.Indexed || use.Address))) return std::nullopt;
        if (use.RspBased && use.RspDisp < 0) mark(k);
        if (insn.Length == 1 && code[0] == 0xcc) for (std::size_t j = k; j < body.size(); ++j) mark(j);
        bool leaves = false;
        if (flow == ControlFlowKind::Sequential || flow == ControlFlowKind::ConditionalBranch || flow == ControlFlowKind::Trap) {
            if (k + 1 < body.size() && body[k + 1].Offset == insn.Offset + insn.Length) predecessors[k + 1].push_back(k);
            else leaves = true;
        }
        if (flow == ControlFlowKind::ConditionalBranch || flow == ControlFlowKind::UnconditionalJump) {
            if (!insn.Info.HasBranchTarget || insn.Info.HasRipRelativeDisp) return std::nullopt;
            const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
            if (target < begin || target >= end) leaves = true;
            else {
                const auto found = lookup.Find(body, static_cast<std::size_t>(target));
                if (!found) return std::nullopt;
                predecessors[*found].push_back(k);
            }
        }
        if (leaves) mark(k);
    }
    while (!work.empty()) {
        const auto k = work.back();
        work.pop_back();
        for (const auto previous : predecessors[k]) mark(previous);
    }
    std::vector<RedZoneFunction> spans;
    for (std::size_t k = 0; k < body.size(); ++k) {
        if (!live[k]) continue;
        const auto first = base + body[k].Offset;
        const auto last = first + body[k].Length;
        if (!spans.empty() && spans.back().End == first) spans.back().End = last;
        else spans.push_back({first, last});
    }
    if (static_cast<std::size_t>(end) < limit) {
        if (!spans.empty() && spans.back().End == base + static_cast<std::uint64_t>(end)) spans.back().End = base + limit;
        else spans.push_back({base + static_cast<std::uint64_t>(end), base + limit});
    }
    return spans;
}

bool isLegacyOrRexPrefix(const std::uint8_t b) {
    return (b >= 0x40 && b <= 0x4f) ||
           b == 0x26 || b == 0x2e || b == 0x36 || b == 0x3e || b == 0x64 || b == 0x65 ||
           b == 0x66 || b == 0x67 || b == 0xf0 || b == 0xf2 || b == 0xf3;
}

bool mightBeDirectBranchOrJump(const std::uint8_t* data, const std::size_t available) {
    if (available < kMaxInstructionBytes) return true;
    for (std::size_t pos = 0; pos < kMaxInstructionBytes; ++pos) {
        const std::uint8_t b = data[pos];
        if (isLegacyOrRexPrefix(b)) continue;
        if ((b >= 0x70 && b <= 0x7f) || (b >= 0xe0 && b <= 0xe3) || b == 0xe9 || b == 0xeb) return true;
        if (b == 0x0f) return pos + 1 >= kMaxInstructionBytes || (data[pos + 1] >= 0x80 && data[pos + 1] <= 0x8f);
        return false;
    }
    return true;
}

bool mightBeDirectCall(const std::uint8_t* data, const std::size_t available) {
    if (available < kMaxInstructionBytes) return true;
    for (std::size_t pos = 0; pos < kMaxInstructionBytes; ++pos) {
        const std::uint8_t b = data[pos];
        if (isLegacyOrRexPrefix(b)) continue;
        return b == 0xe8;
    }
    return true;
}

template<typename TPred, typename TVisit>
void scanDecoded(const X64InstructionDecoder& decoder, const std::uint8_t* data, const std::size_t size, TPred&& mightNeedInfo, TVisit&& visit) {
    for (std::size_t offset = 0; offset < size;) {
        const auto* cursor = data + offset;
        const auto available = size - offset;
        if (!mightNeedInfo(cursor, available)) {
            std::size_t length = 0;
            try {
                length = decoder.Decode(cursor, available);
            } catch (const CodegenException& e) {
                if (std::all_of(cursor, cursor + available, [](const std::uint8_t b) { return b == 0; })) break;
                throw CodegenException(std::string("Cannot decode instruction: ") + e.what(), offset);
            }
            offset += length;
            continue;
        }
        DecodedInstructionInfo info{};
        try {
            info = decoder.DecodeInstruction(cursor, available);
        } catch (const CodegenException& e) {
            if (std::all_of(cursor, cursor + available, [](const std::uint8_t b) { return b == 0; })) break;
            throw CodegenException(std::string("Cannot decode instruction: ") + e.what(), offset);
        }
        visit(offset, info);
        offset += info.Length;
    }
}

void frameSegment(
    const std::vector<std::uint8_t>& fileBytes,
    const Domain::ProgramHeader& ph,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<Domain::CodeRange>& data,
    const std::vector<TrampolineSite>& existing,
    std::vector<TrampolineSite>& sites,
    std::vector<RedZoneDisplacement>& displacements,
    RedZoneFrameReport& report,
    const std::vector<Domain::ProgramHeader>& loadSegments,
    const std::map<std::uint64_t, std::uint64_t>& relativeAddends
) {
    const auto segOffset = static_cast<std::size_t>(ph.Offset);
    const auto segSize = static_cast<std::size_t>(ph.FileSize);
    if (segOffset > fileBytes.size() || segSize > fileBytes.size() - segOffset) return;
    const auto* seg = fileBytes.data() + segOffset;
    const X64InstructionDecoder decoder;

    const auto inSegment = [&](const std::uint64_t begin, const std::uint64_t end) -> std::optional<Domain::CodeRange> {
        if (end <= begin || end <= ph.MappedAddress || (begin >= ph.MappedAddress && begin - ph.MappedAddress >= segSize)) return std::nullopt;
        return Domain::CodeRange{std::max(begin, ph.MappedAddress) - ph.MappedAddress, std::min<std::uint64_t>(end - ph.MappedAddress, segSize)};
    };
    std::vector<Domain::CodeRange> functionRanges;
    for (const auto& function : functions)
        if (const auto range = inSegment(function.Begin, function.End)) functionRanges.push_back(*range);
    functionRanges = MergeCodeRanges(std::move(functionRanges));
    std::vector<Domain::CodeRange> dataRanges;
    for (const auto& range : data)
        if (const auto inside = inSegment(range.Begin, range.End)) dataRanges.push_back(*inside);
    dataRanges = MergeCodeRanges(std::move(dataRanges));
    const auto byBegin = [](const std::uint64_t offset, const Domain::CodeRange& range) { return offset < range.Begin; };
    const auto byEnd = [](const std::uint64_t offset, const Domain::CodeRange& range) { return offset < range.End; };
    std::vector<Domain::CodeRange> codeRanges;
    for (const auto& range : functionRanges) {
        auto begin = range.Begin;
        for (auto table = std::upper_bound(dataRanges.begin(), dataRanges.end(), begin, byEnd); table != dataRanges.end() && table->Begin < range.End; ++table) {
            if (begin < table->Begin) codeRanges.push_back({begin, table->Begin});
            begin = std::max(begin, table->End);
        }
        if (begin < range.End) codeRanges.push_back({begin, range.End});
    }
    if (codeRanges.empty()) return;
    const auto inFunction = [&](const std::size_t offset) {
        const auto range = std::upper_bound(functionRanges.begin(), functionRanges.end(), offset, byBegin);
        return range != functionRanges.begin() && offset < std::prev(range)->End;
    };

    std::vector<std::uint64_t> functionBegins;
    functionBegins.reserve(functions.size());
    for (const auto& function : functions) functionBegins.push_back(function.Begin);
    std::sort(functionBegins.begin(), functionBegins.end());

    std::vector<std::uint64_t> targetBits((segSize + 63) / 64, 0);
    const auto markTarget = [&](const std::size_t offset) {
        if (offset < segSize) targetBits[offset >> 6] |= (std::uint64_t{1} << (offset & 63));
    };
    std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
    const auto addTarget = [&](const std::size_t at, const DecodedInstructionInfo& info) {
        if (!info.HasBranchTarget || info.HasRipRelativeDisp || info.FlowKind == ControlFlowKind::Call) return;
        const auto target = static_cast<std::int64_t>(at + info.Length) + info.BranchDisp;
        if (target >= 0 && static_cast<std::size_t>(target) < segSize && inFunction(static_cast<std::size_t>(target))) {
            markTarget(static_cast<std::size_t>(target));
            edges.emplace_back(static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(at));
        }
    };
    if (codeRanges.size() == 1 && codeRanges[0].Begin == 0 && codeRanges[0].End == segSize && dataRanges.empty()) {
        scanDecoded(decoder, seg, segSize, mightBeDirectBranchOrJump, addTarget);
    } else {
        const std::vector<std::uint8_t> segBytes(seg, seg + segSize);
        std::size_t decodedTo = 0;
        std::set<std::size_t> decodedGaps;
        const auto decodeEveryOffset = [&](const std::size_t from) {
            const auto next = std::upper_bound(codeRanges.begin(), codeRanges.end(), from, byBegin);
            const auto gap = next == codeRanges.begin() ? std::size_t{0} : static_cast<std::size_t>(std::prev(next)->End);
            if (!decodedGaps.insert(gap).second) return;
            const auto gapEnd = next == codeRanges.end() ? segSize : static_cast<std::size_t>(next->Begin);
            for (auto at = gap; at < gapEnd; ++at) {
                try {
                    addTarget(at, decoder.DecodeInstruction(seg + at, segSize - at));
                } catch (const CodegenException&) {
                }
            }
        };
        MakeInstructionScanner({}, codeRanges)->VisitCodeSection(segBytes, 0, segSize, [&](const InstructionMatch& match) {
            const auto at = static_cast<std::size_t>(match.Offset);
            if (at > decodedTo) decodeEveryOffset(decodedTo);
            addTarget(at, decoder.DecodeInstruction(seg + at, match.Length));
            decodedTo = at + match.Length;
        });
        if (decodedTo < segSize) decodeEveryOffset(decodedTo);
        for (const auto& range : dataRanges) decodeEveryOffset(static_cast<std::size_t>(range.Begin));
    }
    const auto dataStart = [&](const std::size_t begin, const std::size_t end) {
        const auto table = std::upper_bound(dataRanges.begin(), dataRanges.end(), begin, byEnd);
        return table == dataRanges.end() || table->Begin >= end ? end : static_cast<std::size_t>(std::max<std::uint64_t>(table->Begin, begin));
    };
    std::sort(edges.begin(), edges.end());
    struct ExistingTaken {
        std::size_t Begin;
        std::size_t End;
        std::size_t SiteIndex;
    };
    std::vector<std::uint64_t> takenBits((segSize + 63) / 64, 0);
    std::vector<std::uint64_t> newTakenBits((segSize + 63) / 64, 0);
    std::vector<std::pair<std::size_t, std::size_t>> newTaken;
    std::vector<std::pair<std::size_t, std::size_t>> extraTaken;
    std::vector<ExistingTaken> existingTaken;
    for (std::size_t index = 0; index < existing.size(); ++index) {
        const auto& site = existing[index];
        if (site.Address < ph.MappedAddress || site.Address - ph.MappedAddress >= segSize) continue;
        const auto at = static_cast<std::size_t>(site.Address - ph.MappedAddress);
        const auto end = at + site.Length;
        existingTaken.push_back({at, end, index});
        markRangeBits(takenBits, at, end, segSize);
        if (end > segSize || end <= at) extraTaken.emplace_back(at, end);
    }
    std::sort(existingTaken.begin(), existingTaken.end(), [](const ExistingTaken& a, const ExistingTaken& b) {
        if (a.Begin != b.Begin) return a.Begin < b.Begin;
        if (a.End != b.End) return a.End < b.End;
        return a.SiteIndex < b.SiteIndex;
    });
    std::vector<std::size_t> existingPrefixMaxEnd(existingTaken.size(), 0);
    for (std::size_t i = 0; i < existingTaken.size(); ++i)
        existingPrefixMaxEnd[i] = std::max(existingTaken[i].End, i == 0 ? 0 : existingPrefixMaxEnd[i - 1]);
    const auto recordTaken = [&](const std::size_t begin, const std::size_t end) {
        markRangeBits(takenBits, begin, end, segSize);
        markRangeBits(newTakenBits, begin, end, segSize);
        newTaken.emplace_back(begin, end);
        if (end > segSize) extraTaken.emplace_back(begin, end);
    };
    const auto overlapsExisting = [&](const std::size_t begin, const std::size_t end) {
        if (anyBitInRange(takenBits, begin, end, segSize)) return true;
        return !extraTaken.empty() && std::any_of(extraTaken.begin(), extraTaken.end(), [&](const auto& range) { return begin < range.second && range.first < end; });
    };
    struct SwallowedAt {
        std::size_t Site;
        std::size_t BodyOffset;
    };
    const auto swallowedByExisting = [&](const std::size_t begin, const std::size_t end) -> std::optional<SwallowedAt> {
        const auto bound = std::lower_bound(existingTaken.begin(), existingTaken.end(), end, [](const ExistingTaken& range, const std::size_t value) { return range.Begin < value; });
        const auto count = static_cast<std::size_t>(bound - existingTaken.begin());
        std::size_t first = 0;
        std::size_t last = 0;
        bool hasRange = false;
        std::vector<std::size_t> matchingIndices;
        for (std::size_t i = count; i > 0 && existingPrefixMaxEnd[i - 1] > begin; --i) {
            const auto& candidate = existingTaken[i - 1];
            if (candidate.End <= begin) continue;
            if (!hasRange) {
                first = candidate.Begin;
                last = candidate.End;
                hasRange = true;
            } else if (candidate.Begin != first || candidate.End != last) {
                return std::nullopt;
            }
            matchingIndices.push_back(candidate.SiteIndex);
        }
        if (!hasRange || begin <= first || end > last || last > segSize) return std::nullopt;
        if (anyBitInRange(newTakenBits, begin, end, segSize) &&
            std::any_of(newTaken.begin(), newTaken.end(), [&](const auto& range) {
                return begin < range.second && range.first < end && !(range.first == first && range.second == last);
            })) return std::nullopt;
        if (!extraTaken.empty() && std::any_of(extraTaken.begin(), extraTaken.end(), [&](const auto& range) { return begin < range.second && range.first < end && !(range.first == first && range.second == last); })) return std::nullopt;
        std::sort(matchingIndices.begin(), matchingIndices.end());
        for (const auto index : matchingIndices) {
            if (index != matchingIndices.front()) break;
            const auto& site = existing[index];
            if (site.JoinBack != 0 || site.Length < kJumpBytes || site.OriginalBytes.size() != site.Length || site.Body.size() < kJumpBytes || site.ReturnBranchOffset > site.Body.size() - kJumpBytes || site.Body[site.ReturnBranchOffset] != kJumpBack[0]) continue;
            const auto tail = last - begin;
            if (site.ReturnBranchOffset < tail || !std::equal(seg + static_cast<std::ptrdiff_t>(begin), seg + static_cast<std::ptrdiff_t>(last), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset - tail))) continue;
            if (!std::equal(site.OriginalBytes.begin(), site.OriginalBytes.end(), seg + static_cast<std::ptrdiff_t>(first))) continue;
            return SwallowedAt{index, site.ReturnBranchOffset - tail};
        }
        return std::nullopt;
    };
    const auto targetInside = [&](const std::size_t begin, const std::size_t end) {
        if (begin >= end || end - begin <= 1) return false;
        return anyBitInRange(targetBits, begin + 1, end, segSize);
    };
    const auto readGuest32 = [&](const std::uint64_t address) -> std::optional<std::int32_t> {
        const auto read = [&](const Domain::ProgramHeader& segment) -> std::optional<std::int32_t> {
            if (address < segment.MappedAddress || address + 4 > segment.MappedAddress + segment.FileSize) return std::nullopt;
            const auto offset = static_cast<std::size_t>(segment.Offset + (address - segment.MappedAddress));
            if (offset + 4 > fileBytes.size()) return std::nullopt;
            std::int32_t value = 0;
            std::memcpy(&value, fileBytes.data() + offset, 4);
            return value;
        };
        if (const auto value = read(ph)) return value;
        for (const auto& segment : loadSegments)
            if (const auto value = read(segment)) return value;
        return std::nullopt;
    };
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    for (const auto& function : functions) spans.emplace_back(function.Begin, function.End);
    std::sort(spans.begin(), spans.end());
    const auto tailCallTarget = [&](const std::int64_t target) {
        const auto address = static_cast<std::uint64_t>(static_cast<std::int64_t>(ph.MappedAddress) + target);
        auto span = std::upper_bound(spans.begin(), spans.end(), std::pair{address, std::numeric_limits<std::uint64_t>::max()});
        if (span == spans.begin()) return true;
        --span;
        return address == span->first || address >= span->second;
    };
    std::vector<Insn> body;
    std::vector<std::uint8_t> code;
    InsnLookup lookup;
    for (const auto& function : functions) {
        if (function.Begin < ph.MappedAddress || function.End <= function.Begin || function.End - ph.MappedAddress > segSize) continue;
        const auto start = static_cast<std::size_t>(function.Begin - ph.MappedAddress);
        const auto fdeEnd = static_cast<std::size_t>(function.End - ph.MappedAddress);
        const auto limit = dataStart(start, fdeEnd);
        const auto nextSpan = std::upper_bound(functionBegins.begin(), functionBegins.end(), function.Begin);
        const auto nextLimit = nextSpan == functionBegins.end() ? std::numeric_limits<std::size_t>::max() : static_cast<std::size_t>(*nextSpan - ph.MappedAddress);
        ++report.Functions;
        body.clear();
        bool decoded = false;
        const auto skip = [&](const char* reason, const char* first = nullptr) {
            ++report.Skipped[reason];
            RedZoneUnframed unframed{function.Begin, function.End, reason, first != nullptr ? first : "", std::nullopt};
            if (decoded) unframed.Live = liveRedZoneSpans(seg, body, lookup, ph.MappedAddress, limit);
            report.Unframed.push_back(std::move(unframed));
        };

        const auto codeEnd = std::min<std::size_t>(segSize, limit + 15);
        code.assign(seg + static_cast<std::ptrdiff_t>(start), seg + static_cast<std::ptrdiff_t>(codeEnd));
        code.resize(code.size() + 15, 0xcc);
        bool invalid = false;
        bool collecting = true;
        for (std::size_t offset = 0; start + offset < limit;) {
            const auto address = start + offset;
            const auto* cursor = code.data() + offset;
            const auto available = code.size() - offset;
            collecting = collecting && address < limit && (code[offset] != 0xcc || !std::all_of(seg + address, seg + limit, [](const std::uint8_t b) { return b == 0xcc; }));
            DecodedInstructionInfo info{};
            try {
                if (!collecting) {
                    offset += decoder.Decode(cursor, available);
                    continue;
                }
                info = decoder.DecodeInstruction(cursor, available);
            } catch (const CodegenException& e) {
                if (std::all_of(cursor, cursor + available, [](const std::uint8_t b) { return b == 0; })) break;
                throw CodegenException(std::string("Cannot decode instruction: ") + e.what(), offset);
            }
            const bool crossing = address + info.Length > limit;
            if (crossing) {
                const bool terminator = info.FlowKind == ControlFlowKind::UnconditionalJump ||
                                        info.FlowKind == ControlFlowKind::IndirectJump ||
                                        info.FlowKind == ControlFlowKind::Return ||
                                        info.FlowKind == ControlFlowKind::Trap;
                if (!terminator || segmentAccess(info) || address + info.Length > nextLimit) {
                    invalid = true;
                    collecting = false;
                    offset += info.Length;
                    continue;
                }
            }
            body.push_back({address, info.Length, info, {}});
            body.back().Use = memoryUse(seg + address, body.back());
            offset += info.Length;
            if (crossing) collecting = false;
        }
        if (invalid) {
            skip("instruction crosses the range end");
            continue;
        }
        if (body.size() < 3) continue;
        decoded = true;
        lookup.Prepare(body);
        const ScopedInsnLookup lookupGuard{lookup, body};
        const auto at = [&](const std::size_t k) { return seg + body[k].Offset; };
        std::map<std::size_t, std::vector<std::size_t>> tables;
        const auto bodyEnd = static_cast<std::int64_t>(body.back().Offset + body.back().Length);
        const auto tableCases = [&](const std::int64_t table, std::set<std::size_t>& cases) {
            for (std::int64_t entry = 0; entry < kJumpTableEntryLimit; ++entry) {
                const auto value = readGuest32(static_cast<std::uint64_t>(static_cast<std::int64_t>(ph.MappedAddress) + table + 4 * entry));
                if (!value) break;
                const auto caseOffset = table + *value;
                if (caseOffset < static_cast<std::int64_t>(start) || caseOffset >= static_cast<std::int64_t>(limit)) break;
                if (caseOffset >= bodyEnd) return false;
                const auto found = lookup.Find(body, static_cast<std::size_t>(caseOffset));
                if (!found) break;
                cases.insert(*found);
            }
            return true;
        };
        std::vector<std::int64_t> leaTables;
        for (std::size_t k = 0; k < body.size(); ++k)
            if (const auto lea = modRmFields(at(k), body[k], 0x8d, true, false); lea && body[k].Info.HasRipRelativeDisp) {
                std::int32_t disp = 0;
                std::memcpy(&disp, at(k) + body[k].Info.RipRelativeDispOffset, 4);
                leaTables.push_back(static_cast<std::int64_t>(body[k].Offset + body[k].Length) + disp);
            }
        for (std::size_t k = 0; k < body.size(); ++k) {
            const auto dispatch = jumpTableDispatch(body, k, seg);
            if (!dispatch) continue;
            std::set<std::size_t> found;
            bool complete = true;
            if (dispatch->Table) complete = tableCases(*dispatch->Table, found);
            else for (const auto table : leaTables) complete = tableCases(table, found) && complete;
            const std::vector<std::size_t> cases(found.begin(), found.end());
            if (!complete || cases.empty()) continue;
            for (const auto c : cases) markTarget(body[c].Offset);
            tables.emplace(k, std::move(cases));
        }
        const auto enteredFromOutside = [&](const std::size_t begin, const std::size_t end) {
            auto edge = std::lower_bound(edges.begin(), edges.end(), std::pair<std::uint32_t, std::uint32_t>{static_cast<std::uint32_t>(begin), 0});
            for (; edge != edges.end() && edge->first < end; ++edge)
                if (edge->second < start || edge->second >= static_cast<std::size_t>(bodyEnd)) return true;
            return false;
        };
        const auto relocate = [&]() -> const char* {
            constexpr std::int64_t shift = kRelocatedShift;
            if (bodyEnd - static_cast<std::int64_t>(start) < static_cast<std::int64_t>(kJumpBytes)) return "leaf shorter than a jump";
            if (overlapsExisting(start, static_cast<std::size_t>(bodyEnd))) return "overlaps another stub";
            if (std::any_of(body.begin(), body.end(), [](const Insn& insn) { return segmentAccess(insn.Info); })) return "segment-relative access in a relocated leaf";
            if (enteredFromOutside(start + 1, start + kJumpBytes)) return "branch from outside into the start of a relocated leaf";
            const auto inside = [&](const std::int64_t target) -> std::optional<std::size_t> {
                if (target < static_cast<std::int64_t>(start) || target >= bodyEnd) return std::nullopt;
                return lookup.Find(body, static_cast<std::size_t>(target));
            };
            std::set<std::size_t> dispatches;
            std::set<std::size_t> cases;
            for (const auto& [k, found] : tables) {
                dispatches.insert(k);
                cases.insert(found.begin(), found.end());
            }
            std::set<std::size_t> tailJumps;
            for (std::size_t k = 0; k < body.size(); ++k) {
                if (!absoluteTableJump(at(k), body[k])) continue;
                std::set<std::size_t> found;
                std::size_t starts = 0;
                for (const auto table : leaTables)
                    for (std::int64_t entry = 0; entry < kJumpTableEntryLimit; ++entry) {
                        const auto address = static_cast<std::uint64_t>(static_cast<std::int64_t>(ph.MappedAddress) + table + 8 * entry);
                        std::optional<std::uint64_t> value;
                        if (const auto addend = relativeAddends.find(address); addend != relativeAddends.end()) value = addend->second;
                        else if (const auto low = readGuest32(address), high = readGuest32(address + 4); low && high && (*low != 0 || *high != 0))
                            value = static_cast<std::uint32_t>(*low) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(*high)) << 32);
                        if (!value) break;
                        const auto offset = static_cast<std::int64_t>(*value) - static_cast<std::int64_t>(ph.MappedAddress);
                        const auto c = offset == static_cast<std::int64_t>(start) ? std::nullopt : inside(offset);
                        if (c) found.insert(*c);
                        else if (offset >= 0 && static_cast<std::size_t>(offset) < segSize && (offset <= static_cast<std::int64_t>(start) || offset >= static_cast<std::int64_t>(limit)) && tailCallTarget(offset)) ++starts;
                        else break;
                    }
                if (found.empty() && starts > 0) tailJumps.insert(k);
                if (!found.empty() && starts > 0) return "jump table of both cases and functions";
                if (found.empty()) continue;
                dispatches.insert(k);
                cases.insert(found.begin(), found.end());
            }
            Copied out{lowerRsp(shift), {}};
            const auto raise = raiseRsp(shift);
            const auto append = [&](const std::vector<std::uint8_t>& bytes) { out.Bytes.insert(out.Bytes.end(), bytes.begin(), bytes.end()); };
            const auto appendOriginal = [&](const std::size_t k) {
                const auto& insn = body[k];
                Copied copied{std::vector<std::uint8_t>(at(k), at(k) + insn.Length), {}};
                if (insn.Info.HasRipRelativeDisp && insn.Info.RipRelativeDispOffset + 4 <= insn.Length) {
                    std::int32_t disp = 0;
                    std::memcpy(&disp, at(k) + insn.Info.RipRelativeDispOffset, 4);
                    copied.Rips.push_back({insn.Info.RipRelativeDispOffset, insn.Length, static_cast<std::int64_t>(insn.Offset + insn.Length) + disp, insn.Info.AddressSize32});
                }
                out.Append(copied);
            };
            const auto leaveTo = [&](const std::int64_t target) {
                append(raise);
                out.Append(Copied{{0xe9, 0, 0, 0, 0}, {{1, 5, target, false}}});
            };
            std::vector<std::size_t> labelAt(body.size());
            std::vector<std::pair<std::size_t, std::size_t>> internal;
            std::map<std::int64_t, std::vector<std::size_t>> outside;
            bool openJump = false;
            bool leavesIntoFunction = false;
            const auto branchTo = [&](const std::int64_t target) {
                const auto field = out.Bytes.size() - 4;
                if (const auto k = inside(target)) internal.emplace_back(field, *k);
                else {
                    outside[target].push_back(field);
                    if (target >= static_cast<std::int64_t>(start) && target < static_cast<std::int64_t>(limit)) leavesIntoFunction = true;
                }
            };
            for (std::size_t k = 0; k < body.size(); ++k) {
                labelAt[k] = out.Bytes.size();
                const auto& insn = body[k];
                const auto* code = at(k);
                const auto& info = insn.Info;
                const auto flow = info.FlowKind;
                const auto& use = insn.Use;
                const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + info.BranchDisp;
                if (flow == ControlFlowKind::ConditionalBranch) {
                    const auto op = info.Opcode;
                    const bool shortForm = !info.IsTwoByteOpcode && op >= 0x70 && op <= 0x7f;
                    const bool nearForm = info.IsTwoByteOpcode && op >= 0x80 && op <= 0x8f;
                    if (!info.HasBranchTarget || info.HasRipRelativeDisp || (!shortForm && !nearForm)) return "loop or jrcxz in a relocated leaf";
                    append({0x0f, static_cast<std::uint8_t>(0x80 | (op & 0x0f)), 0, 0, 0, 0});
                    branchTo(target);
                    continue;
                }
                if (flow == ControlFlowKind::UnconditionalJump && info.HasBranchTarget && !info.HasRipRelativeDisp) {
                    if (inside(target)) {
                        append({0xe9, 0, 0, 0, 0});
                        branchTo(target);
                    } else {
                        if (target >= static_cast<std::int64_t>(start) && target < static_cast<std::int64_t>(limit)) leavesIntoFunction = true;
                        leaveTo(target);
                    }
                    continue;
                }
                if (flow == ControlFlowKind::Return) {
                    append(raise);
                    append(std::vector<std::uint8_t>(code + info.OpcodeOffset, code + insn.Length));
                    continue;
                }
                if (flow == ControlFlowKind::IndirectJump || flow == ControlFlowKind::UnconditionalJump) {
                    if (dispatches.contains(k)) {
                        if (use.RspBased) return "jump table through an rsp operand";
                    } else {
                        append(raise);
                        bool pointer = info.HasModRm && (info.ModRmByte >> 6) != 3 && !use.RspBased;
                        if (pointer && (info.ModRmByte & 7) == 4 && info.ModRmOffset + 1 < insn.Length) pointer = ((code[info.ModRmOffset + 1] >> 3) & 7) == 4 && (info.RexPrefix & 2) == 0;
                        if (!pointer && !tailJumps.contains(k)) openJump = true;
                    }
                    appendOriginal(k);
                    continue;
                }
                if (flow != ControlFlowKind::Sequential && flow != ControlFlowKind::Trap) return "call in a relocated leaf";
                if (!info.IsTwoByteOpcode && info.Opcode == 0xc9 && code[info.OpcodeOffset] == 0xc9) {
                    append(memoryOperand(0x8d, kRegRsp, kRegRbp, static_cast<std::int32_t>(-shift)));
                    append(memoryOperand(0x8b, kRegRbp, kRegRsp, static_cast<std::int32_t>(shift)));
                    append(raiseRsp(8));
                    continue;
                }
                if (pushesOrPops(code, insn)) {
                    if (std::find(code, code + info.OpcodeOffset, 0x66) != code + info.OpcodeOffset) return "16-bit push or pop in a relocated leaf";
                    if (const auto reg = pushedRegister(code, insn)) {
                        append(memoryOperand(0x89, *reg, kRegRsp, static_cast<std::int32_t>(shift - 8)));
                        append(lowerRsp(8));
                        continue;
                    }
                    if (const auto reg = poppedRegister(code, insn)) {
                        append(memoryOperand(0x8b, *reg, kRegRsp, static_cast<std::int32_t>(shift)));
                        append(raiseRsp(8));
                        continue;
                    }
                    const auto op = info.Opcode;
                    if (!info.IsTwoByteOpcode && code[info.OpcodeOffset] == 0x5c && (info.RexPrefix & 1) == 0 && info.OpcodeOffset + 1 == insn.Length) {
                        append({0x50});
                        append(memoryOperand(0x8b, 0, kRegRsp, static_cast<std::int32_t>(8 + shift)));
                        append(memoryOperand(0x8d, 0, 0, static_cast<std::int32_t>(-shift)));
                        append(memoryOperand(0x87, 0, kRegRsp, 0));
                        append({0x5c});
                        continue;
                    }
                    if (use.RegisterRsp) return "push or pop of rsp in a relocated leaf";
                    const bool pop = info.IsTwoByteOpcode ? (op == 0xa1 || op == 0xa9) : ((op >= 0x58 && op <= 0x5f) || op == 0x9d || op == 0x8f);
                    Copied moved;
                    if (use.RspBased) {
                        const auto bytes = withDisplacement(code, insn, use, use.RspDisp + shift + (pop ? 8 : 0));
                        if (!bytes) return "rsp operand that cannot move";
                        moved.Bytes = *bytes;
                    } else {
                        const auto mark = out.Bytes.size();
                        appendOriginal(k);
                        moved.Bytes.assign(out.Bytes.begin() + static_cast<std::ptrdiff_t>(mark), out.Bytes.end());
                        for (auto rip : out.Rips)
                            if (rip.Offset >= mark) moved.Rips.push_back({rip.Offset - mark, rip.End - mark, rip.Target, rip.AddressSize32});
                        out.Bytes.resize(mark);
                        out.Rips.erase(std::remove_if(out.Rips.begin(), out.Rips.end(), [&](const CopiedRip& rip) { return rip.Offset >= mark; }), out.Rips.end());
                    }
                    if (!pop) {
                        out.Append(moved);
                        append(memoryOperand(0x8f, 0, kRegRsp, static_cast<std::int32_t>(shift - 8), false));
                        append(lowerRsp(8));
                    } else {
                        append(memoryOperand(0xff, 6, kRegRsp, static_cast<std::int32_t>(shift), false));
                        out.Append(moved);
                        append(raiseRsp(8));
                    }
                    continue;
                }
                if (use.RegisterRsp) {
                    if (rspAdjustment(code, insn)) {
                        appendOriginal(k);
                        continue;
                    }
                    const auto fromRsp = [&]() -> std::optional<std::uint8_t> {
                        if (const auto mov = modRmFields(code, insn, 0x89, true, true); mov && mov->first == kRegRsp && mov->second != kRegRsp) return mov->second;
                        if (const auto mov = modRmFields(code, insn, 0x8b, true, true); mov && mov->second == kRegRsp && mov->first != kRegRsp) return mov->first;
                        return std::nullopt;
                    };
                    const auto toRsp = [&]() -> std::optional<std::uint8_t> {
                        if (const auto mov = modRmFields(code, insn, 0x89, true, true); mov && mov->second == kRegRsp && mov->first != kRegRsp) return mov->first;
                        if (const auto mov = modRmFields(code, insn, 0x8b, true, true); mov && mov->first == kRegRsp && mov->second != kRegRsp) return mov->second;
                        return std::nullopt;
                    };
                    if (const auto reg = fromRsp()) {
                        append(memoryOperand(0x8d, *reg, kRegRsp, static_cast<std::int32_t>(shift)));
                        continue;
                    }
                    if (const auto reg = toRsp()) {
                        append(memoryOperand(0x8d, kRegRsp, *reg, static_cast<std::int32_t>(-shift)));
                        continue;
                    }
                    if (insn.Length == 4 && code[0] == 0x48 && code[1] == 0x83 && code[2] == 0xe4) {
                        const auto mask = -static_cast<std::int64_t>(static_cast<std::int8_t>(code[3]));
                        if (mask > 0 && (mask & (mask - 1)) == 0 && shift % mask == 0) {
                            appendOriginal(k);
                            continue;
                        }
                    }
                    const auto load = modRmFields(code, insn, 0x8b, true, false);
                    const auto store = modRmFields(code, insn, 0x89, true, false);
                    if (((load && load->first == kRegRsp) || (store && store->first == kRegRsp)) && !info.HasRipRelativeDisp) {
                        const auto scratch = scratchBesideOperand(code, insn);
                        if (!scratch) return "rsp load or store with no scratch register";
                        const auto operand = withRegField(code, insn, *scratch);
                        std::vector<std::uint8_t> access = operand;
                        if (use.RspBased) {
                            const auto bytes = withDisplacement(operand.data(), insn, use, use.RspDisp + shift + 8);
                            if (!bytes) return "rsp operand that cannot move";
                            access = *bytes;
                        }
                        append({static_cast<std::uint8_t>(0x50 + *scratch)});
                        if (load && load->first == kRegRsp) {
                            append(access);
                            append(memoryOperand(0x8d, *scratch, *scratch, static_cast<std::int32_t>(-shift)));
                            append(memoryOperand(0x87, *scratch, kRegRsp, 0));
                            append({0x5c});
                        } else {
                            append(memoryOperand(0x8d, *scratch, kRegRsp, static_cast<std::int32_t>(8 + shift)));
                            append(access);
                            append({static_cast<std::uint8_t>(0x58 + *scratch)});
                        }
                        continue;
                    }
                    return "other use of rsp in a relocated leaf";
                }
                if (use.RspBased) {
                    const bool evex = info.RexPrefix == 0 && code[info.OpcodeOffset] == 0x62;
                    if (evex && use.Mod == 1) return "EVEX rsp operand with a scaled displacement";
                    if (info.AddressSize32) return "32-bit rsp operand";
                    const auto bytes = withDisplacement(code, insn, use, use.RspDisp + shift, evex);
                    if (!bytes) return "rsp operand that cannot move";
                    append(*bytes);
                    continue;
                }
                appendOriginal(k);
            }
            if (const auto last = body.back().Info.FlowKind; last == ControlFlowKind::Sequential || last == ControlFlowKind::ConditionalBranch || last == ControlFlowKind::Trap) {
                leavesIntoFunction = true;
                leaveTo(bodyEnd);
            }
            const auto patch = [&](const std::size_t field, const std::size_t label) {
                const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int64_t>(label) - static_cast<std::int64_t>(field + 4)));
                for (std::size_t index = 0; index < 4; ++index) out.Bytes[field + index] = static_cast<std::uint8_t>(value >> (8 * index));
            };
            for (const auto& [target, fields] : outside) {
                const auto label = out.Bytes.size();
                leaveTo(target);
                for (const auto field : fields) patch(field, label);
            }
            for (const auto& [field, k] : internal) patch(field, labelAt[k]);
            std::vector<std::size_t> pads;
            for (const auto c : cases) pads.push_back(body[c].Offset);
            if (!pads.empty()) {
                if (enteredFromOutside(start + 1, static_cast<std::size_t>(bodyEnd))) return "branch from outside into a relocated leaf with jump tables";
                if (openJump) return "indirect jump in a relocated leaf with jump tables";
                if (leavesIntoFunction) return "relocated leaf with jump tables leaves into its own code";
                for (std::size_t index = 0; index < pads.size(); ++index) {
                    const auto begin = pads[index];
                    if (begin < start + kJumpBytes || begin + kJumpBytes > limit || (index + 1 < pads.size() && pads[index + 1] < begin + kJumpBytes)) return "jump table cases closer than a jump";
                    if (overlapsExisting(begin, begin + kJumpBytes)) return "overlaps another stub";
                }
            }
            TrampolineSite site;
            site.Offset = ph.Offset + start;
            site.Address = ph.MappedAddress + start;
            site.Length = kJumpBytes;
            site.OriginalBytes.assign(seg + static_cast<std::ptrdiff_t>(start), seg + static_cast<std::ptrdiff_t>(start + kJumpBytes));
            site.ReturnBranchOffset = out.Bytes.size();
            for (const auto& rip : out.Rips) site.Relocations.push_back({rip.Offset, rip.End, rip.Target - static_cast<std::int64_t>(start), rip.AddressSize32});
            out.Bytes.insert(out.Bytes.end(), std::begin(kJumpBack), std::end(kJumpBack));
            site.Body = std::move(out.Bytes);
            recordTaken(start, start + kJumpBytes);
            const auto main = sites.size();
            sites.push_back(std::move(site));
            for (std::size_t index = 0; index < pads.size(); ++index) {
                TrampolineSite pad;
                pad.Offset = ph.Offset + pads[index];
                pad.Address = ph.MappedAddress + pads[index];
                pad.Length = kJumpBytes;
                pad.OriginalBytes.assign(seg + static_cast<std::ptrdiff_t>(pads[index]), seg + static_cast<std::ptrdiff_t>(pads[index] + kJumpBytes));
                pad.ReturnBranchOffset = 0;
                pad.JoinBack = sites.size() - main;
                pad.JoinOffset = labelAt[*lookup.Find(body, pads[index])];
                recordTaken(pads[index], pads[index] + kJumpBytes);
                sites.push_back(std::move(pad));
            }
            ++report.Relocated;
            ++report.Framed;
            report.RelocatedCases += pads.size();
            if (openJump) ++report.RelocatedOpenJumps;
            return nullptr;
        };
        const char* firstReason = nullptr;
        for (bool asThunk = false;; asThunk = true) {
            const bool rbpPrologue = body[0].Length == 1 && at(0)[0] == 0x55 && body[1].Length == 3 && std::memcmp(at(1), "\x48\x89\xe5", 3) == 0;
            std::vector<std::uint8_t> pushed;
            std::size_t p = rbpPrologue ? 2 : 0;
            while (p < body.size())
                if (const auto reg = pushedRegister(at(p), body[p])) { pushed.push_back(*reg); ++p; } else break;
            std::int64_t allocation = 0;
            if (!rbpPrologue && p < body.size())
                if (const auto adjustment = rspAdjustment(at(p), body[p]); adjustment && *adjustment < 0) { allocation = -*adjustment; ++p; }
            std::int64_t rbpAllocation = 0;
            if (rbpPrologue && p < body.size())
                if (const auto adjustment = rspAdjustment(at(p), body[p]); adjustment && *adjustment < 0) {
                    rbpAllocation = -*adjustment;
                    const auto raisesRsp = [&](const std::size_t k) {
                        return at(k)[body[k].Info.OpcodeOffset] == 0xc9 || poppedRegister(at(k), body[k]).has_value() || body[k].Use.RegisterRsp;
                    };
                    const auto leaves = [&](const std::size_t k) {
                        const auto& insn = body[k];
                        if (insn.Info.FlowKind == ControlFlowKind::Return || insn.Info.FlowKind == ControlFlowKind::IndirectJump) return true;
                        if (insn.Info.FlowKind != ControlFlowKind::UnconditionalJump || !insn.Info.HasBranchTarget || insn.Info.HasRipRelativeDisp) return false;
                        const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
                        return target < static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(limit);
                    };
                    for (std::size_t k = p + 1; k < body.size(); ++k) {
                        if (!raisesRsp(k)) continue;
                        auto q = k;
                        while (q < body.size() && raisesRsp(q)) ++q;
                        if (q >= body.size() || !leaves(q)) { rbpAllocation = 0; break; }
                        k = q;
                    }
                }
            std::vector<std::uint8_t> expected(pushed.begin(), pushed.end());
            if (rbpPrologue) expected.insert(expected.begin(), kRegRbp);
            const auto popsBefore = [&](const std::size_t k) -> std::optional<std::size_t> {
                std::size_t q = k;
                std::vector<std::uint8_t> popped;
                while (q > p && popped.size() < expected.size())
                    if (const auto reg = poppedRegister(at(q - 1), body[q - 1])) { popped.push_back(*reg); --q; } else break;
                if (popped != expected) return std::nullopt;
                return q;
            };
            const auto leavesByTailCall = [&](const std::size_t k) {
                const auto& insn = body[k];
                if (insn.Info.FlowKind == ControlFlowKind::IndirectJump) return !tables.contains(k);
                if (insn.Info.FlowKind != ControlFlowKind::UnconditionalJump || !insn.Info.HasBranchTarget) return false;
                const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
                return (target < static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(limit)) && tailCallTarget(target);
            };
            std::set<std::size_t> frees;
            if (allocation > 0)
                for (std::size_t k = p; k < body.size(); ++k)
                    if (body[k].Info.FlowKind == ControlFlowKind::Return || leavesByTailCall(k))
                        if (const auto q = popsBefore(k); q && *q > p && rspAdjustment(at(*q - 1), body[*q - 1]) == allocation) frees.insert(*q - 1);
            const auto pointerJumpAt = [&](const std::size_t k) {
                const auto& insn = body[k];
                if (insn.Info.FlowKind != ControlFlowKind::IndirectJump || !insn.Info.HasModRm) return false;
                if ((insn.Info.ModRmByte >> 6) == 3) {
                    const auto jump = modRmFields(at(k), insn, 0xff, false, true);
                    if (!jump || k == 0) return false;
                    const auto& prior = body[k - 1];
                    const auto load = modRmFields(at(k - 1), prior, 0x8b, true, false);
                    if (!load || load->first != jump->second || prior.Use.RspBased || prior.Info.HasRipRelativeDisp) return false;
                    if ((prior.Info.ModRmByte & 7) != 4) return true;
                    if (prior.Info.ModRmOffset + 1 >= prior.Length) return false;
                    const auto sib = at(k - 1)[prior.Info.ModRmOffset + 1];
                    return ((sib >> 3) & 7) == 4 && (prior.Info.RexPrefix & 0x02) == 0;
                }
                if ((insn.Info.ModRmByte & 7) != 4) return true;
                if (insn.Info.ModRmOffset + 1 >= insn.Length) return false;
                const auto sib = at(k)[insn.Info.ModRmOffset + 1];
                return ((sib >> 3) & 7) == 4 && (insn.Info.RexPrefix & 0x02) == 0;
            };
            const auto copiedJump = [&](const std::size_t k) -> std::optional<Copied> {
                const auto& insn = body[k];
                if (insn.Info.FlowKind == ControlFlowKind::UnconditionalJump)
                    return Copied{{0xe9, 0, 0, 0, 0}, {{1, 5, static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp, false}}};
                Copied jump{std::vector<std::uint8_t>(at(k), at(k) + insn.Length), {}};
                if (insn.Info.HasRipRelativeDisp) {
                    const auto offset = insn.Info.RipRelativeDispOffset;
                    if (offset + 4 > insn.Length) return std::nullopt;
                    std::int32_t disp = 0;
                    std::memcpy(&disp, at(k) + offset, 4);
                    jump.Rips.push_back({offset, insn.Length, static_cast<std::int64_t>(insn.Offset + insn.Length) + disp, insn.Info.AddressSize32});
                }
                return jump;
            };
            const bool prologueFrame = !pushed.empty() || allocation > 0;
            const auto thunkTailCall = [&](const std::size_t k) {
                if (!leavesByTailCall(k)) return false;
                if (body[k].Info.FlowKind != ControlFlowKind::IndirectJump) return true;
                return !body[k].Use.RspBased && (pointerJumpAt(k) || prologueFrame);
            };
            bool rspArithmetic = false;
            if (!rbpPrologue)
                for (std::size_t k = 0; k < body.size(); ++k)
                    if (rspAdjustment(at(k), body[k]) && !(allocation > 0 && k + 1 == p) && !frees.contains(k)) {
                        rspArithmetic = true;
                        p = 0;
                        pushed.clear();
                        expected.clear();
                        allocation = 0;
                        frees.clear();
                        break;
                    }
            if (asThunk) {
                p = 0;
                pushed.clear();
                expected.clear();
                allocation = 0;
                frees.clear();
            }

            bool leaf = true;
            bool redZone = false;
            bool called = false;
            bool redZoneBeforeCall = false;
            const bool leaveExits = rbpPrologue && pushed.empty() && !asThunk;
            std::vector<std::size_t> leaves;
            std::size_t leaveExitCount = 0;
            std::int64_t frameBeforeCall = static_cast<std::int64_t>(8 * pushed.size());
            const char* reason = limit != fdeEnd ? "data inside the function" : nullptr;
            std::vector<ExitSite> exits;
            std::map<std::size_t, std::pair<std::size_t, std::vector<std::uint8_t>>> moves;
            std::vector<std::size_t> stubbed;
            std::vector<std::size_t> stackMoves;
            const auto functionEnd = static_cast<std::size_t>(bodyEnd);
            std::int64_t depth = 0;
            bool wholeRedZone = rbpPrologue;
            for (std::size_t k = p; k < body.size(); ++k) {
                const auto& use = body[k].Use;
                if (!use.RspBased) continue;
                if (use.RspDisp < 0) depth = std::max(depth, -use.RspDisp);
                if (use.Indexed || (use.Address && use.RspDisp < 0)) wholeRedZone = true;
            }
            auto shift = wholeRedZone ? kRedZoneBytes : std::min(kRedZoneBytes, (depth + kStackAlignment - 1) / kStackAlignment * kStackAlignment);
            const bool frameless = !rbpPrologue && p == 0;
            const char* exitReason = nullptr;
            bool sawRet = false;
            std::int64_t bodyShift = shift;
            std::vector<std::size_t> rspOperands;
            std::map<std::size_t, SwallowedAt> inStubs;
            std::vector<RedZoneSiteEdit> siteEdits;
            const auto copy = [&](const std::size_t k) -> std::optional<Copied> {
                const auto& insn = body[k];
                if (segmentAccess(insn.Info)) return std::nullopt;
                Copied out;
                if (insn.Info.FlowKind == ControlFlowKind::ConditionalBranch) {
                    if (!insn.Info.HasBranchTarget || insn.Info.HasRipRelativeDisp || insn.Info.OpcodeOffset != 0) return std::nullopt;
                    const auto op = insn.Info.Opcode;
                    const bool shortForm = !insn.Info.IsTwoByteOpcode && op >= 0x70 && op <= 0x7f;
                    const bool nearForm = insn.Info.IsTwoByteOpcode && op >= 0x80 && op <= 0x8f;
                    if (!shortForm && !nearForm) return std::nullopt;
                    out.Bytes = {0x0f, static_cast<std::uint8_t>(0x80 | (op & 0x0f)), 0, 0, 0, 0};
                    out.Rips.push_back({2, 6, static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp, false});
                    return out;
                }
                if (insn.Info.FlowKind != ControlFlowKind::Sequential) return std::nullopt;
                const auto& use = insn.Use;
                if (use.RspBased) {
                    auto bytes = withDisplacement(at(k), insn, use, use.RspDisp + bodyShift);
                    if (!bytes) return std::nullopt;
                    out.Bytes = std::move(*bytes);
                    return out;
                }
                out.Bytes.assign(at(k), at(k) + insn.Length);
                if (insn.Info.HasRipRelativeDisp) {
                    const auto offset = insn.Info.RipRelativeDispOffset;
                    if (offset + 4 > insn.Length) return std::nullopt;
                    std::int32_t disp = 0;
                    std::memcpy(&disp, at(k) + offset, 4);
                    out.Rips.push_back({offset, insn.Length, static_cast<std::int64_t>(insn.Offset + insn.Length) + disp, insn.Info.AddressSize32});
                }
                return out;
            };
            std::set<std::size_t> helperCalls;
            std::set<std::size_t> helperRets;
            for (std::size_t k = p; k < body.size(); ++k) {
                const auto& insn = body[k];
                if (insn.Info.FlowKind != ControlFlowKind::Call || !insn.Info.HasBranchTarget || insn.Info.HasRipRelativeDisp) continue;
                const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
                if (target <= static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(functionEnd)) continue;
                const auto found = lookup.Find(body, static_cast<std::size_t>(target));
                if (!found || *found == 0) continue;
                const auto prior = body[*found - 1].Info.FlowKind;
                if (prior != ControlFlowKind::UnconditionalJump && prior != ControlFlowKind::Return) continue;
                auto j = *found;
                while (j < body.size() && body[j].Info.FlowKind == ControlFlowKind::Sequential && !body[j].Use.UsesRsp && !pushesOrPops(at(j), body[j])) ++j;
                if (j >= body.size() || body[j].Info.FlowKind != ControlFlowKind::Return || body[j].Length != 1 || at(j)[0] != 0xc3) continue;
                helperCalls.insert(k);
                helperRets.insert(j);
            }
            for (std::size_t k = p; k < body.size(); ++k) {
                const auto& insn = body[k];
                const auto* code = at(k);
                const auto flow = insn.Info.FlowKind;
                if (helperCalls.contains(k) || helperRets.contains(k)) continue;
                if (flow == ControlFlowKind::Call || flow == ControlFlowKind::IndirectCall) { leaf = false; called = true; continue; }
                if (frees.contains(k)) continue;
                const auto& use = insn.Use;
                if (use.RbpBased && rbpPrologue && use.RbpDisp < -static_cast<std::int64_t>(8 * pushed.size()) - rbpAllocation) redZone = true;
                if (use.RspBased && use.RspDisp < 0) redZone = true;
                if (!called) {
                    if (insn.Length == 4 && code[0] == 0x48 && code[1] == 0x83 && code[2] == 0xe4) frameBeforeCall = std::numeric_limits<std::int64_t>::max() / 2;
                    else if (const auto adjustment = rspAdjustment(code, insn)) { if (*adjustment < 0) frameBeforeCall += -*adjustment; }
                    else if (!use.Indexed && !(!insn.Info.IsTwoByteOpcode && insn.Info.Opcode == 0x8d) && ((use.RbpBased && rbpPrologue && use.RbpDisp < -frameBeforeCall) || (use.RspBased && use.RspDisp < 0))) {
                        redZoneBeforeCall = true;
                    }
                }
                if (reason != nullptr) continue;
                if (code[insn.Info.OpcodeOffset] == 0xc9 && insn.Length == 1 && leaveExits) continue;
                if (code[insn.Info.OpcodeOffset] == 0xc9 || code[insn.Info.OpcodeOffset] == 0xc8) { reason = "leave or enter"; continue; }
                if (frameless && pushesOrPops(code, insn) && exitReason == nullptr) exitReason = "push or pop in a leaf without pushes";
                if (!rbpPrologue && pushesOrPops(code, insn)) stackMoves.push_back(k);
                if (rbpPrologue) {
                    if (use.UsesRsp) { reason = "other use of rsp"; continue; }
                } else {
                    if (use.RegisterRsp && frameless && rspAdjustment(code, insn)) {
                        if (exitReason == nullptr) exitReason = "rsp moved in a leaf without pushes";
                        continue;
                    }
                    if (use.RegisterRsp) { reason = "other use of rsp"; continue; }
                    if (use.RspBased) {
                        if (code[insn.Info.OpcodeOffset] == 0x62) { reason = "rsp operand that cannot move with rsp"; continue; }
                        if (overlapsExisting(insn.Offset, insn.Offset + insn.Length)) {
                            const auto swallowed = swallowedByExisting(insn.Offset, insn.Offset + insn.Length);
                            if (!swallowed) { reason = "overlaps another stub"; continue; }
                            inStubs.emplace(k, *swallowed);
                        }
                        rspOperands.push_back(k);
                    }
                }
                if (flow == ControlFlowKind::IndirectJump && tables.contains(k)) continue;
                const bool pointerJump = pointerJumpAt(k);
                bool tailCall = false;
                if (flow == ControlFlowKind::IndirectJump) {
                    if (!prologueFrame && !pointerJump) { reason = "indirect jump"; continue; }
                    if (use.RspBased) { reason = "indirect jump through an rsp operand"; continue; }
                    tailCall = true;
                }
                if ((flow == ControlFlowKind::UnconditionalJump || flow == ControlFlowKind::ConditionalBranch) && insn.Info.HasBranchTarget) {
                    const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
                    if (insn.Info.HasRipRelativeDisp || target < static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(functionEnd)) {
                        if (flow != ControlFlowKind::UnconditionalJump || !tailCallTarget(target)) { reason = "branch leaves the function"; continue; }
                        tailCall = true;
                    }
                }
                if (flow == ControlFlowKind::Return || tailCall) {
                    if (flow == ControlFlowKind::Return && (insn.Length != 1 || code[0] != 0xc3)) { reason = "ret with an immediate"; continue; }
                    if (flow == ControlFlowKind::Return) sawRet = true;
                    if (exitReason != nullptr) continue;
                    if (leaveExits && k > p && body[k - 1].Length == 1 && body[k - 1].Offset + 1 == insn.Offset) {
                        const auto prior = at(k - 1)[0];
                        if (prior == 0xc9) { ++leaveExitCount; continue; }
                        if (prior == 0x5d) { leaves.push_back(k - 1); ++leaveExitCount; continue; }
                    }
                    const auto pops = popsBefore(k);
                    if (!pops) { reason = !tailCall ? "exit does not pop the prologue's registers" : flow == ControlFlowKind::IndirectJump ? "indirect jump" : "branch leaves the function"; continue; }
                    auto q = *pops;
                    if (allocation > 0) {
                        if (q == p || !frees.contains(q - 1)) { reason = "exit does not free the prologue's allocation"; continue; }
                        --q;
                    }
                    if (flow == ControlFlowKind::IndirectJump && q == k && !pointerJump) { reason = "indirect jump"; continue; }
                    ExitSite exit{q, q, body[q].Offset, body[q].Offset, insn.Offset + insn.Length, {}};
                    exit.Trail.Bytes.assign(at(q), at(k));
                    if (!tailCall) exit.Trail.Bytes.push_back(0xc3);
                    else if (const auto jump = copiedJump(k)) exit.Trail.Append(*jump);
                    else { reason = "indirect jump"; continue; }
                    while (exit.End - exit.Begin < kJumpBytes && exit.First > p) {
                        const auto j = exit.First - 1;
                        const auto& prior = body[j];
                        if (prior.Offset + prior.Length != exit.Begin || (prior.Info.FlowKind != ControlFlowKind::Sequential && prior.Info.FlowKind != ControlFlowKind::ConditionalBranch) || frees.contains(j) || pushesOrPops(at(j), prior)) break;
                        const auto copied = copy(j);
                        if (!copied) break;
                        exit.Lead.Prepend(*copied);
                        if (prior.Use.RspBased) ++exit.Operands;
                        exit.Begin = prior.Offset;
                        exit.First = j;
                    }
                    const char* exitFailure = nullptr;
                    if (exit.End - exit.Begin < kJumpBytes) exitFailure = "exit shorter than a jump";
                    else if (targetInside(exit.Begin, exit.End)) exitFailure = exit.First == exit.Tail ? "branch into an exit" : "branch into the instructions before a short exit";
                    if (exitFailure != nullptr) {
                        if (frameless) exitReason = exitFailure;
                        else reason = exitFailure;
                        continue;
                    }
                    exits.push_back(std::move(exit));
                }
            }
            if (!redZone || (!leaf && !redZoneBeforeCall)) break;
            if (!asThunk) ++report.RedZoneFunctions;
            if (!leaf && !rbpPrologue) {
                skip("function with calls keeps values below rsp without a frame pointer");
                break;
            }
            struct Slot {
                bool Pushed;
                std::int64_t Bytes;
                bool operator==(const Slot&) const = default;
            };
            std::map<std::size_t, std::vector<Slot>> layoutAt{{0, {}}};
            const auto bytesOf = [](const std::vector<Slot>& layout) {
                std::int64_t total = 0;
                for (const auto& slot : layout) total += slot.Bytes;
                return total;
            };
            const auto balanced = [&] {
                std::map<std::size_t, std::size_t> index;
                for (std::size_t k = 0; k < body.size(); ++k) index[body[k].Offset] = k;
                std::vector<std::size_t> pending{0};
                const auto reach = [&](const std::size_t k, const std::vector<Slot>& layout) {
                    const auto [it, inserted] = layoutAt.emplace(k, layout);
                    if (inserted) pending.push_back(k);
                    return it->second == layout;
                };
                while (!pending.empty()) {
                    const auto k = pending.back();
                    pending.pop_back();
                    const auto& insn = body[k];
                    auto layout = layoutAt.at(k);
                    if (pushesOrPops(at(k), insn)) {
                        if (std::find(at(k), at(k) + insn.Info.OpcodeOffset, 0x66) != at(k) + insn.Info.OpcodeOffset) return false;
                        const auto op = insn.Info.Opcode;
                        const bool pop = insn.Info.IsTwoByteOpcode ? (op == 0xa1 || op == 0xa9) : ((op >= 0x58 && op <= 0x5f) || op == 0x9d || op == 0x8f);
                        if (!pop) layout.push_back({true, 8});
                        else if (layout.empty() || !layout.back().Pushed) return false;
                        else layout.pop_back();
                    } else if (const auto adjustment = rspAdjustment(at(k), insn)) {
                        if (*adjustment < 0) layout.push_back({false, -*adjustment});
                        for (auto left = *adjustment; left > 0;) {
                            if (layout.empty() || layout.back().Bytes > left) return false;
                            left -= layout.back().Bytes;
                            layout.pop_back();
                        }
                    }
                    const auto flow = insn.Info.FlowKind;
                    if (flow == ControlFlowKind::Return || thunkTailCall(k)) {
                        if (!layout.empty()) return false;
                        continue;
                    }
                    if (flow == ControlFlowKind::IndirectJump) {
                        const auto table = tables.find(k);
                        if (table == tables.end()) return false;
                        for (const auto c : table->second)
                            if (!reach(c, layout)) return false;
                        continue;
                    }
                    if ((flow == ControlFlowKind::ConditionalBranch || flow == ControlFlowKind::UnconditionalJump) && insn.Info.HasBranchTarget) {
                        const auto target = index.find(static_cast<std::size_t>(static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp));
                        if (target == index.end() || !reach(target->second, layout)) return false;
                    }
                    if (flow == ControlFlowKind::Sequential || flow == ControlFlowKind::ConditionalBranch) {
                        if (k + 1 >= body.size() || !reach(k + 1, layout)) return false;
                    } else if (flow != ControlFlowKind::UnconditionalJump) {
                        return false;
                    }
                }
                return true;
            };
            const bool thunk = frameless && reason == nullptr && exitReason != nullptr && balanced();
            if (frameless && reason == nullptr && exitReason != nullptr && !thunk) reason = rspArithmetic ? "rsp arithmetic that does not balance" : exitReason;
            if (thunk) {
                exits.clear();
                std::int64_t need = 0;
                std::int64_t deepest = 0;
                for (const auto& [k, layout] : layoutAt) deepest = std::max(deepest, bytesOf(layout));
                for (const auto k : rspOperands) {
                    const auto& use = body[k].Use;
                    if (pushesOrPops(at(k), body[k])) { reason = "push or pop with an rsp operand in a thunk"; break; }
                    const auto found = layoutAt.find(k);
                    const auto below = found != layoutAt.end() ? bytesOf(found->second) : deepest;
                    if (use.RspDisp >= below) continue;
                    if (use.RspDisp >= 0) {
                        if (found == layoutAt.end()) { reason = "rsp operand on a pushed register"; break; }
                        std::int64_t offset = 0;
                        bool pushedSlot = false;
                        for (auto slot = found->second.rbegin(); slot != found->second.rend(); ++slot) {
                            if (use.RspDisp < offset + slot->Bytes) { pushedSlot = slot->Pushed; break; }
                            offset += slot->Bytes;
                        }
                        if (pushedSlot) { reason = "rsp operand on a pushed register"; break; }
                    }
                    need = std::max(need, below - use.RspDisp);
                }
                if (wholeRedZone) need = std::max(need, kRedZoneBytes + deepest);
                shift = std::max(shift, (need + kStackAlignment - 1) / kStackAlignment * kStackAlignment);
                if (reason == nullptr && shift > kThunkGapLimit) reason = "frame too deep for a thunk";
                bodyShift = shift + 8;
                for (const auto& [k, layout] : layoutAt) {
                    if (reason != nullptr) break;
                    if (!thunkTailCall(k)) continue;
                    const auto jump = copiedJump(k);
                    if (!jump) { reason = "indirect jump"; break; }
                    ExitSite exit{k, k, body[k].Offset, body[k].Offset, body[k].Offset + body[k].Length, {}};
                    exit.Trail = *jump;
                    while (exit.End - exit.Begin < kJumpBytes && exit.First > 0) {
                        const auto j = exit.First - 1;
                        const auto& prior = body[j];
                        if (prior.Offset + prior.Length != exit.Begin || (prior.Info.FlowKind != ControlFlowKind::Sequential && prior.Info.FlowKind != ControlFlowKind::ConditionalBranch) || pushesOrPops(at(j), prior) || rspAdjustment(at(j), prior)) break;
                        const auto copied = copy(j);
                        if (!copied) break;
                        exit.Lead.Prepend(*copied);
                        if (prior.Use.RspBased) ++exit.Operands;
                        exit.Begin = prior.Offset;
                        exit.First = j;
                    }
                    if (exit.End - exit.Begin < kJumpBytes) reason = "exit shorter than a jump";
                    else if (targetInside(exit.Begin, exit.End)) reason = exit.First == exit.Tail ? "branch into an exit" : "branch into the instructions before a short exit";
                    else exits.push_back(std::move(exit));
                }
                if (reason == nullptr && !sawRet && exits.empty()) reason = "no ret exit";
            }
            for (const auto k : rspOperands) {
                const auto& use = body[k].Use;
                if (const auto inStub = inStubs.find(k); inStub != inStubs.end()) {
                    const auto [site, offset] = inStub->second;
                    if (auto moved = movedDisplacement(use, bodyShift)) {
                        siteEdits.push_back({site, offset + use.DispOffset, std::move(*moved)});
                        continue;
                    }
                    if (auto widened = withDisplacement(at(k), body[k], use, use.RspDisp + bodyShift);
                        widened && body[k].Info.FlowKind == ControlFlowKind::Sequential) {
                        RedZoneSiteEdit edit{site, offset, std::move(*widened), body[k].Length};
                        if (fitsBeforeStubLiterals(existing[site], edit)) {
                            siteEdits.push_back(std::move(edit));
                            continue;
                        }
                    }
                    if (reason == nullptr) reason = "rsp operand in another stub that cannot move";
                    continue;
                }
                if (auto moved = movedDisplacement(use, bodyShift)) {
                    if (segmentAccess(body[k].Info)) {
                        if (reason == nullptr) reason = "overlaps an FS/GS memory access";
                        continue;
                    }
                    moves.emplace(k, std::pair{body[k].Offset + use.DispOffset, std::move(*moved)});
                }
                else stubbed.push_back(k);
            }
            const auto prologueEnd = p > 0 ? body[p - 1].Offset + body[p - 1].Length : start;
            if (reason == nullptr && !thunk && std::any_of(stackMoves.begin(), stackMoves.end(), [&](const std::size_t k) { return std::none_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return exit.Begin <= body[k].Offset && body[k].Offset < exit.End; }); })) reason = "push or pop inside the body";
            if (reason == nullptr && std::any_of(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(p), [](const Insn& insn) { return segmentAccess(insn.Info); })) reason = "segment-relative access in the prologue";
            auto entryEnd = prologueEnd;
            auto entryLast = p;
            Copied entryTail;
            std::size_t entryOperands = 0;
            while (entryEnd - start < kJumpBytes && entryLast < body.size()) {
                const auto& covered = body[entryLast];
                if (covered.Offset != entryEnd || (covered.Info.FlowKind != ControlFlowKind::Sequential && covered.Info.FlowKind != ControlFlowKind::ConditionalBranch) || frees.contains(entryLast) || (!thunk && pushesOrPops(at(entryLast), covered))) break;
                if (std::any_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return covered.Offset < exit.End && exit.Begin < covered.Offset + covered.Length; })) break;
                const auto copied = copy(entryLast);
                if (!copied) break;
                entryTail.Append(*copied);
                if (covered.Use.RspBased) ++entryOperands;
                entryEnd += covered.Length;
                ++entryLast;
            }
            if (reason == nullptr && entryEnd - start < kJumpBytes) reason = "prologue shorter than a jump";
            if (reason == nullptr && targetInside(start, entryEnd)) reason = entryEnd == prologueEnd ? "branch into the prologue" : "branch into the instructions after a short prologue";
            const bool loopsToStart = std::any_of(body.begin(), body.end(), [&](const Insn& insn) {
                return insn.Info.HasBranchTarget && !insn.Info.HasRipRelativeDisp && insn.Info.FlowKind != ControlFlowKind::Call && static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp == static_cast<std::int64_t>(start);
            });
            if (reason == nullptr && entryEnd != prologueEnd && loopsToStart) reason = "branch to the start of a widened prologue";
            if (reason == nullptr && !thunk && exits.empty() && leaveExitCount == 0) reason = "no ret exit";
            if (reason == nullptr && std::any_of(leaves.begin(), leaves.end(), [&](const std::size_t k) { return body[k].Offset < entryEnd || overlapsExisting(body[k].Offset, body[k].Offset + 1); })) reason = "prologue shorter than a jump";
            if (reason == nullptr && std::any_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return exit.Begin < entryEnd; })) reason = "prologue shorter than a jump";
            if (reason == nullptr && (overlapsExisting(start, entryEnd) || std::any_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return overlapsExisting(exit.Begin, exit.End); }))) reason = "overlaps another stub";
            const auto carried = [&](const std::size_t k) {
                moves.erase(k);
                stubbed.erase(std::remove(stubbed.begin(), stubbed.end(), k), stubbed.end());
            };
            for (auto k = p; k < entryLast; ++k) carried(k);
            for (const auto& exit : exits)
                for (auto k = exit.First; k < exit.Tail; ++k) carried(k);
            std::vector<OperandStub> stubs;
            const auto overlapsSite = [&](const std::size_t begin, const std::size_t end) {
                if (begin < entryEnd && start < end) return true;
                if (std::any_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return begin < exit.End && exit.Begin < end; })) return true;
                return std::any_of(stubs.begin(), stubs.end(), [&](const OperandStub& stub) { return begin < stub.End && stub.Begin < end; });
            };
            for (const auto k : stubbed) {
                if (reason != nullptr) break;
                if (!stubs.empty() && k < stubs.back().Last) continue;
                OperandStub stub{k, k, body[k].Offset, body[k].Offset, {}};
                while (stub.Last < body.size() && stub.End - stub.Begin < kJumpBytes) {
                    const auto& covered = body[stub.Last];
                    if (covered.Offset != stub.End || covered.Info.FlowKind != ControlFlowKind::Sequential || frees.contains(stub.Last)) break;
                    const auto copied = copy(stub.Last);
                    if (!copied) break;
                    stub.Body.Append(*copied);
                    if (covered.Use.RspBased) ++stub.Operands;
                    stub.End += covered.Length;
                    ++stub.Last;
                }
                while (stub.End - stub.Begin < kJumpBytes && stub.First > p) {
                    const auto j = stub.First - 1;
                    if (!stubs.empty() && stubs.back().Last == stub.First && stubs.back().End == stub.Begin) {
                        auto joined = std::move(stubs.back());
                        stubs.pop_back();
                        joined.Body.Append(stub.Body);
                        joined.Operands += stub.Operands;
                        joined.Last = stub.Last;
                        joined.End = stub.End;
                        stub = std::move(joined);
                        break;
                    }
                    const auto& prior = body[j];
                    if (prior.Offset + prior.Length != stub.Begin || prior.Info.FlowKind != ControlFlowKind::Sequential || frees.contains(j)) break;
                    const auto copied = copy(j);
                    if (!copied) break;
                    stub.Body.Prepend(*copied);
                    if (prior.Use.RspBased) ++stub.Operands;
                    stub.Begin = prior.Offset;
                    stub.First = j;
                }
                if (stub.First > k || stub.Last <= k || stub.End - stub.Begin < kJumpBytes || targetInside(stub.Begin, stub.End) || overlapsSite(stub.Begin, stub.End) || overlapsExisting(stub.Begin, stub.End)) reason = "rsp operand that cannot move and has no room for a stub";
                else stubs.push_back(std::move(stub));
            }
            if (reason == nullptr && enteredFromOutside(start + 1, static_cast<std::size_t>(bodyEnd))) reason = "entered from outside its start";
            if (reason != nullptr) {
                if (!leaf || limit != fdeEnd) {
                    skip(reason);
                    break;
                }
                if (!asThunk && !rbpPrologue && (!pushed.empty() || allocation > 0)) {
                    firstReason = reason;
                    continue;
                }
                const auto relocation = relocate();
                if (relocation == nullptr) break;
                skip(relocation, firstReason != nullptr ? firstReason : reason);
                break;
            }
            for (const auto& stub : stubs)
                for (auto k = stub.First; k < stub.Last; ++k) moves.erase(k);

            const auto addSite = [&](const std::size_t begin, const std::size_t end, Copied code) {
                TrampolineSite site;
                site.Offset = ph.Offset + begin;
                site.Address = ph.MappedAddress + begin;
                site.Length = end - begin;
                site.OriginalBytes.assign(seg + static_cast<std::ptrdiff_t>(begin), seg + static_cast<std::ptrdiff_t>(end));
                site.ReturnBranchOffset = code.Bytes.size();
                for (const auto& rip : code.Rips) site.Relocations.push_back({rip.Offset, rip.End, rip.Target - static_cast<std::int64_t>(begin), rip.AddressSize32});
                code.Bytes.insert(code.Bytes.end(), std::begin(kJumpBack), std::end(kJumpBack));
                site.Body = std::move(code.Bytes);
                recordTaken(begin, end);
                sites.push_back(std::move(site));
            };
            const auto original = [&](const std::size_t begin, const std::size_t end) { return Copied{std::vector<std::uint8_t>(seg + static_cast<std::ptrdiff_t>(begin), seg + static_cast<std::ptrdiff_t>(end)), {}}; };
            auto entry = original(start, prologueEnd);
            entry.Append(Copied{lowerRsp(shift), {}});
            if (thunk) {
                const auto raise = raiseRsp(shift);
                const auto over = static_cast<std::uint32_t>(raise.size() + 1);
                entry.Append(Copied{{0xe8, static_cast<std::uint8_t>(over), static_cast<std::uint8_t>(over >> 8), static_cast<std::uint8_t>(over >> 16), static_cast<std::uint8_t>(over >> 24)}, {}});
                entry.Append(Copied{raise, {}});
                entry.Append(Copied{{0xc3}, {}});
                ++report.ReturnThunks;
            }
            entry.Append(entryTail);
            addSite(start, entryEnd, std::move(entry));
            for (auto& exit : exits) {
                auto code = std::move(exit.Lead);
                code.Append(Copied{raiseRsp(thunk ? shift + 8 : shift), {}});
                code.Append(exit.Trail);
                addSite(exit.Begin, exit.End, std::move(code));
            }
            for (auto& stub : stubs) addSite(stub.Begin, stub.End, std::move(stub.Body));
            for (auto& [k, move] : moves) displacements.push_back({ph.Offset + move.first, std::move(move.second)});
            for (auto& edit : siteEdits) report.SiteEdits.push_back(std::move(edit));
            report.EditedStubs += inStubs.size();
            for (const auto k : leaves) displacements.push_back({ph.Offset + body[k].Offset, {0xc9}});
            report.LeaveExits += leaveExitCount;
            ++report.Framed;
            if (!rbpPrologue) ++report.FramedWithoutFramePointer;
            report.Exits += exits.size();
            if (entryLast != p) ++report.WidenedPrologues;
            report.WidenedOperands += entryOperands;
            for (const auto& exit : exits) {
                if (exit.First != exit.Tail) ++report.WidenedExits;
                report.WidenedOperands += exit.Operands;
            }
            report.MovedOperands += moves.size();
            if (!leaf) ++report.FramedWithCalls;
            report.OperandStubs += stubs.size();
            for (const auto& stub : stubs) report.StubbedOperands += stub.Operands;
            break;
        }
    }
}

template<typename TVisit>
void walkUncovered(const std::uint8_t* code, const std::size_t size, const X64InstructionDecoder& decoder, TVisit&& visit) {
    for (std::size_t at = 0; at < size;) {
        DecodedInstructionInfo info{};
        try {
            info = decoder.DecodeInstruction(code + at, size - at);
        } catch (const std::exception&) {
            info = {};
        }
        visit(at, info);
        at += info.Length == 0 ? 1 : info.Length;
    }
}

enum class UncoveredKind { Code, Nop, Break };

UncoveredKind uncoveredKind(const std::uint8_t* code, const std::size_t at, const DecodedInstructionInfo& info) {
    if (info.Length == 0 || (info.Length == 1 && code[at] == 0xcc) || (info.Length == 2 && code[at] == 0 && code[at + 1] == 0)) return UncoveredKind::Break;
    if ((!info.IsTwoByteOpcode && info.Opcode == 0x90 && (info.RexPrefix & 1) == 0) || (info.IsTwoByteOpcode && info.Opcode == 0x1f)) return UncoveredKind::Nop;
    return UncoveredKind::Code;
}

void measureUncovered(const std::vector<std::uint8_t>& fileBytes, const Domain::ProgramHeader& ph, const std::vector<RedZoneFunction>& functions, RedZoneFrameReport& report) {
    const auto segOffset = static_cast<std::size_t>(ph.Offset);
    const auto segSize = static_cast<std::size_t>(ph.FileSize);
    if (segOffset > fileBytes.size() || segSize > fileBytes.size() - segOffset) return;
    const auto* seg = fileBytes.data() + segOffset;
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    for (const auto& function : functions) {
        if (function.End <= ph.MappedAddress || (function.Begin >= ph.MappedAddress && function.Begin - ph.MappedAddress >= segSize)) continue;
        spans.emplace_back(
            function.Begin <= ph.MappedAddress ? std::size_t{0} : static_cast<std::size_t>(function.Begin - ph.MappedAddress),
            static_cast<std::size_t>(std::min<std::uint64_t>(function.End - ph.MappedAddress, segSize))
        );
    }
    std::sort(spans.begin(), spans.end());
    const X64InstructionDecoder decoder;
    const auto gap = [&](const std::size_t begin, const std::size_t end) {
        const auto* code = seg + begin;
        const auto codeSize = end - begin;
        bool belowRsp = false;
        bool plt = false;
        std::optional<std::size_t> first;
        std::size_t last = 0;
        walkUncovered(code, codeSize, decoder, [&](const std::size_t at, const DecodedInstructionInfo& info) {
            if (uncoveredKind(code, at, info) != UncoveredKind::Code) return;
            if (!first) first = at;
            last = at + info.Length;
            const Insn insn{at, info.Length, info};
            if (info.Length == 6 && code[at] == 0xff && code[at + 1] == 0x25) plt = true;
            const auto use = memoryUse(code + at, insn);
            if (use.RspBased && use.RspDisp < 0) belowRsp = true;
        });
        if (!first) return;
        ++report.UncoveredRanges;
        report.UncoveredBytes += last - *first;
        if (plt) ++report.UncoveredPltRanges;
        if (belowRsp) {
            ++report.UncoveredBelowRsp;
            report.UncoveredBelowRspAddresses.push_back(ph.MappedAddress + begin + *first);
            report.Unframed.push_back({ph.MappedAddress + begin + *first, ph.MappedAddress + begin + last, "code outside every function's bounds that accesses memory below rsp", ""});
        }
    };
    std::size_t cursor = 0;
    for (const auto& [begin, end] : spans) {
        if (begin > cursor) gap(cursor, begin);
        cursor = std::max(cursor, end);
    }
    if (cursor < segSize) gap(cursor, segSize);
}

}

std::vector<RedZoneFunction> SplitUncoveredCode(const std::vector<std::uint8_t>& fileBytes, const std::vector<Domain::ProgramHeader>& codeSegments, const std::vector<RedZoneFunction>& functions) {
    std::vector<RedZoneFunction> pieces;
    const X64InstructionDecoder decoder;
    for (const auto& ph : codeSegments) {
        const auto segOffset = static_cast<std::size_t>(ph.Offset);
        const auto segSize = static_cast<std::size_t>(ph.FileSize);
        if (segOffset > fileBytes.size() || segSize > fileBytes.size() - segOffset) continue;
        const auto* seg = fileBytes.data() + segOffset;
        std::vector<std::uint64_t> callTargetBits((segSize + 63) / 64, 0);
        scanDecoded(decoder, seg, segSize, mightBeDirectCall, [&](const std::size_t offset, const DecodedInstructionInfo& info) {
            if (info.FlowKind != ControlFlowKind::Call || !info.HasBranchTarget || info.HasRipRelativeDisp) return;
            const auto target = static_cast<std::int64_t>(offset + info.Length) + info.BranchDisp;
            if (target >= 0 && static_cast<std::size_t>(target) < segSize) {
                const auto index = static_cast<std::size_t>(target);
                callTargetBits[index >> 6] |= (std::uint64_t{1} << (index & 63));
            }
        });
        const auto isCallTarget = [&](const std::size_t offset) {
            return offset < segSize && (callTargetBits[offset >> 6] & (std::uint64_t{1} << (offset & 63))) != 0;
        };
        std::vector<std::pair<std::size_t, std::size_t>> spans;
        for (const auto& function : functions) {
            if (function.End <= ph.MappedAddress || (function.Begin >= ph.MappedAddress && function.Begin - ph.MappedAddress >= segSize)) continue;
            spans.emplace_back(
                function.Begin <= ph.MappedAddress ? std::size_t{0} : static_cast<std::size_t>(function.Begin - ph.MappedAddress),
                static_cast<std::size_t>(std::min<std::uint64_t>(function.End - ph.MappedAddress, segSize))
            );
        }
        std::sort(spans.begin(), spans.end());
        const auto gap = [&](const std::size_t begin, const std::size_t end) {
            const auto* code = seg + begin;
            const auto codeSize = end - begin;
            std::optional<std::size_t> start;
            std::size_t last = 0;
            std::optional<std::int64_t> reach;
            bool opaque = false;
            const auto close = [&]() {
                if (start && last > *start) pieces.push_back({ph.MappedAddress + begin + *start, ph.MappedAddress + begin + last});
                start.reset();
                reach.reset();
                opaque = false;
            };
            bool afterExit = false;
            walkUncovered(code, codeSize, decoder, [&](const std::size_t at, const DecodedInstructionInfo& info) {
                const auto kind = uncoveredKind(code, at, info);
                if (kind == UncoveredKind::Break) { close(); afterExit = false; return; }
                if (kind == UncoveredKind::Nop) return;
                const bool prologue = at + 4 <= codeSize && code[at] == 0x55 && code[at + 1] == 0x48 && code[at + 2] == 0x89 && code[at + 3] == 0xe5;
                const bool unreached = !opaque && (!reach || *reach < static_cast<std::int64_t>(at));
                if (start && (isCallTarget(begin + at) || (afterExit && (prologue || unreached)))) close();
                if (!start) start = at;
                last = at + info.Length;
                if (info.FlowKind == ControlFlowKind::IndirectJump) opaque = true;
                if ((info.FlowKind == ControlFlowKind::ConditionalBranch || info.FlowKind == ControlFlowKind::UnconditionalJump) && info.HasBranchTarget && !info.HasRipRelativeDisp) {
                    const auto target = static_cast<std::int64_t>(at + info.Length) + info.BranchDisp;
                    reach = reach ? std::max(*reach, target) : target;
                }
                afterExit = info.FlowKind == ControlFlowKind::Return || info.FlowKind == ControlFlowKind::UnconditionalJump || info.FlowKind == ControlFlowKind::IndirectJump || (info.Length == 2 && code[at] == 0x0f && code[at + 1] == 0x0b);
            });
            close();
        };
        std::size_t cursor = 0;
        for (const auto& [begin, end] : spans) {
            if (begin > cursor) gap(cursor, begin);
            cursor = std::max(cursor, end);
        }
        if (cursor < segSize) gap(cursor, segSize);
    }
    return pieces;
}

void ApplyRedZoneSiteEdits(std::vector<TrampolineSite>& sites, const std::vector<RedZoneSiteEdit>& edits) {
    std::vector<const RedZoneSiteEdit*> ordered;
    ordered.reserve(edits.size());
    for (const auto& edit : edits) ordered.push_back(&edit);
    std::ranges::sort(ordered, [](const auto* lhs, const auto* rhs) {
        return std::pair{lhs->Site, lhs->BodyOffset} < std::pair{rhs->Site, rhs->BodyOffset};
    });

    std::size_t previousSite = sites.size();
    std::size_t previousEnd = 0;
    for (const auto* edit : ordered) {
        if (edit->Site >= sites.size())
            throw CodegenException("Red-zone edit names a nonexistent stub");
        const auto& site = sites[edit->Site];
        auto length = edit->Bytes.size();
        if (edit->ReplacedLength != 0) {
            if (!fitsBeforeStubLiterals(site, *edit))
                throw CodegenException("Widened red-zone edit does not fit before stub literals");
            length = edit->ReplacedLength;
        } else if (length == 0 || edit->BodyOffset > site.Body.size() ||
                   length > site.Body.size() - edit->BodyOffset || edit->BodyOffset + length > site.ReturnBranchOffset) {
            throw CodegenException("Red-zone edit of a stub lies outside its body");
        }
        if (edit->Site == previousSite && edit->BodyOffset < previousEnd)
            throw CodegenException("Red-zone edits overlap in a stub");
        previousSite = edit->Site;
        previousEnd = edit->BodyOffset + length;
    }

    for (const auto& edit : edits) {
        auto& site = sites[edit.Site];
        const auto body = site.Body.begin();
        if (edit.ReplacedLength != 0) {
            const auto branch = body + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset);
            const auto growth = edit.Bytes.size() - edit.ReplacedLength;
            std::move_backward(branch, branch + kJumpBytes, branch + kJumpBytes + growth);
            site.ReturnBranchOffset += growth;
        }
        std::copy(edit.Bytes.begin(), edit.Bytes.end(), body + static_cast<std::ptrdiff_t>(edit.BodyOffset));
    }
}

std::vector<TrampolineSite> FrameRedZoneFunctions(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<TrampolineSite>& existing,
    RedZoneFrameReport& report,
    std::vector<RedZoneDisplacement>& displacements,
    const std::vector<Domain::ProgramHeader>& loadSegments,
    const std::map<std::uint64_t, std::uint64_t>& relativeAddends,
    const std::vector<Domain::CodeRange>& data
) {
    std::vector<TrampolineSite> sites;
    for (const auto& ph : codeSegments) {
        frameSegment(fileBytes, ph, functions, data, existing, sites, displacements, report, loadSegments, relativeAddends);
        measureUncovered(fileBytes, ph, functions, report);
    }
    return sites;
}

}
