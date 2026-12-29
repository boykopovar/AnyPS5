#include <codegen/x86/RedZoneFramer.hpp>
#include <codegen/CodegenException.hpp>
#include <codegen/IInstructionScanner.hpp>
#include <codegen/x86/Amd64OnlySubstitutionTable.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <tuple>

namespace Codegen {

namespace {

constexpr std::uint8_t kRegRsp = 4;
constexpr std::uint8_t kRegRbp = 5;
constexpr std::size_t kJumpBytes = 5;
constexpr std::size_t kMaxInstructionBytes = 15;
constexpr std::int64_t kWidestOperandBytes = 64;
constexpr std::int64_t kRedZoneBytes = 0x80;
constexpr std::int64_t kStackAlignment = 16;
constexpr std::int64_t kJumpTableEntryLimit = 4096;
constexpr std::uint8_t kJumpBack[] = {0xe9, 0x00, 0x00, 0x00, 0x00};

std::vector<std::uint8_t> lowerRsp(const std::int64_t shift) {
    if (shift <= -static_cast<std::int64_t>(std::numeric_limits<std::int8_t>::min())) return {0x48, 0x8d, 0x64, 0x24, static_cast<std::uint8_t>(-shift)};
    const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(-shift));
    return {0x48, 0x8d, 0xa4, 0x24, static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
}

std::vector<std::uint8_t> raiseRsp(const std::int64_t shift) {
    const auto value = static_cast<std::uint32_t>(shift);
    return {0x48, 0x8d, 0xa4, 0x24, static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
}

struct Insn {
    std::size_t Offset;
    std::size_t Length;
    DecodedInstructionInfo Info;
};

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

bool pushOpcode(const Insn& insn) {
    const auto& info = insn.Info;
    const auto reg = static_cast<std::uint8_t>((info.ModRmByte >> 3) & 7);
    if (info.IsTwoByteOpcode) return info.Opcode == 0xa0 || info.Opcode == 0xa8;
    return (info.Opcode >= 0x50 && info.Opcode <= 0x57) || info.Opcode == 0x68 || info.Opcode == 0x6a || info.Opcode == 0x9c || (info.Opcode == 0xff && info.HasModRm && reg == 6);
}

bool operandSizeOverridden(const std::uint8_t* code, const Insn& insn) {
    for (std::size_t i = 0; i < insn.Info.OpcodeOffset; ++i)
        if (code[i] == 0x66) return true;
    return false;
}

bool segmentAccess(const DecodedInstructionInfo& info) {
    return info.HasMemoryOperand && (info.SegmentPrefix == 0x64 || info.SegmentPrefix == 0x65);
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

struct MemoryUse {
    bool UsesRsp = false;
    bool RegisterRsp = false;
    bool RbpBased = false;
    std::int64_t RbpDisp = 0;
    bool RbpIndexed = false;
    bool RspBased = false;
    std::int64_t RspDisp = 0;
    std::uint8_t Mod = 0;
    std::size_t DispOffset = 0;
    bool Indexed = false;
    bool Address = false;
};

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

struct ExtendedOpcode {
    std::uint8_t Map = 0;
    std::uint8_t Pp = 0;
    std::uint8_t Op = 0;
    std::uint8_t Vvvv = 0;
    bool Vex = false;
    bool Evex = false;
};

std::optional<ExtendedOpcode> extendedOpcode(const std::uint8_t* code, const Insn& insn) {
    const auto& info = insn.Info;
    const auto at = info.OpcodeOffset;
    const auto lead = code[at];
    ExtendedOpcode ext;
    if (info.RexPrefix == 0 && (lead == 0xc4 || lead == 0xc5)) {
        if (at + (lead == 0xc5 ? 2u : 3u) >= insn.Length) return std::nullopt;
        ext.Vex = true;
        ext.Map = lead == 0xc5 ? std::uint8_t{1} : static_cast<std::uint8_t>(code[at + 1] & 0x1f);
        const auto second = code[lead == 0xc5 ? at + 1 : at + 2];
        ext.Pp = static_cast<std::uint8_t>(second & 3);
        ext.Vvvv = static_cast<std::uint8_t>((~second >> 3) & 0xf);
        ext.Op = code[lead == 0xc5 ? at + 2 : at + 3];
    } else if (info.RexPrefix == 0 && lead == 0x62) {
        if (at + 4 >= insn.Length) return std::nullopt;
        ext.Evex = true;
        ext.Map = static_cast<std::uint8_t>(code[at + 1] & 0x07);
        ext.Pp = static_cast<std::uint8_t>(code[at + 2] & 3);
        ext.Op = code[at + 4];
    } else if (info.IsTwoByteOpcode) {
        ext.Pp = legacyPp(code, insn);
        if (info.Opcode == 0x38 || info.Opcode == 0x3a) {
            if (at + 2 >= insn.Length) return std::nullopt;
            ext.Map = info.Opcode == 0x38 ? std::uint8_t{2} : std::uint8_t{3};
            ext.Op = code[at + 2];
        } else {
            ext.Map = 1;
            ext.Op = info.Opcode;
        }
    } else {
        return std::nullopt;
    }
    return ext;
}

bool twoByteScalarRegisterIsGeneral(const std::uint8_t op) {
    return op == 0x02 || op == 0x03 || (op >= 0x40 && op <= 0x4f) || op == 0xa3 || op == 0xa4 || op == 0xa5 || op == 0xab || op == 0xac || op == 0xad || op == 0xaf || op == 0xb0 || op == 0xb1 || op == 0xb3 || op == 0xb6 || op == 0xb7 || op == 0xb8 || (op >= 0xbb && op <= 0xbf) || op == 0xc0 || op == 0xc1 || op == 0xc3;
}

bool oneByteRegisterIsByte(const std::uint8_t op) {
    return (op <= 0x3f && (op & 7) <= 3 && (op & 1) == 0) || op == 0x84 || op == 0x86 || op == 0x88 || op == 0x8a;
}

bool oneByteRmIsByte(const std::uint8_t op) {
    return oneByteRegisterIsByte(op) || op == 0x80 || op == 0x82 || op == 0xc0 || op == 0xc6 || op == 0xd0 || op == 0xd2 || op == 0xf6 || op == 0xfe;
}

bool twoByteRegisterIsByte(const std::uint8_t op) {
    return op == 0xb0 || op == 0xc0;
}

bool twoByteRmIsByte(const std::uint8_t op) {
    return op == 0xb0 || op == 0xc0 || op == 0xb6 || op == 0xbe;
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

bool extendedOpcodeUsesRegister(const std::uint8_t* code, const Insn& insn, const std::uint8_t mod, const std::uint8_t reg, const std::uint8_t rm, const bool r, const bool b, const std::uint8_t target) {
    const auto& info = insn.Info;
    const auto at = info.OpcodeOffset;
    const bool regRsp = (reg | (r ? 8 : 0)) == target;
    const bool rmRsp = mod == 3 && (rm | (b ? 8 : 0)) == target;
    if (info.RexPrefix == 0 && xopPrefixed(code, insn)) {
        if (at + 3 >= insn.Length) return false;
        const auto map = static_cast<std::uint8_t>(code[at + 1] & 0x1f);
        const auto vvvv = static_cast<std::uint8_t>((~code[at + 2] >> 3) & 0xf);
        const auto op = code[at + 3];
        if (map == 9 && (op == 0x01 || op == 0x02)) return rmRsp || vvvv == target;
        if (map == 10 && op == 0x10) return regRsp || rmRsp;
        return false;
    }
    const auto ext = extendedOpcode(code, insn);
    if (!ext) return false;
    const auto [map, pp, op, vvvv, isVex, isEvex] = *ext;
    if (map == 1) {
        const bool byteWithoutRex = !isVex && !isEvex && info.RexPrefix == 0;
        return (regRsp && !(byteWithoutRex && twoByteRegisterIsByte(op)) && map1RegisterIsGeneral(op, pp, mod, isVex, isEvex)) || (rmRsp && !(byteWithoutRex && twoByteRmIsByte(op)) && map1RmIsGeneral(op, pp, reg, info.RexPrefix, isVex, isEvex));
    }
    if (map == 2) {
        if (isVex) return (op == 0xf2 || op == 0xf3 || op == 0xf5 || op == 0xf6 || op == 0xf7) && ((op != 0xf3 && regRsp) || rmRsp || vvvv == target);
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

bool namesRegister(const std::uint8_t* code, const Insn& insn, const std::uint8_t target) {
    const auto& info = insn.Info;
    const auto op = info.Opcode;
    const bool high = info.RexPrefix == 0 && target <= 3;
    if (!info.HasModRm) {
        const auto embedded = static_cast<std::uint8_t>((op & 7) | ((info.RexPrefix & 1) << 3));
        if (!info.IsTwoByteOpcode) {
            if ((op >= 0x90 && op <= 0x97) || (op >= 0xb8 && op <= 0xbf)) return embedded == target || (op <= 0x97 && target == 0);
            if (op >= 0xb0 && op <= 0xb7) return embedded == target || (high && (op & 7) == target + 4);
            if (op == 0xc8 || op == 0xc9) return target == 5;
            return false;
        }
        if (op >= 0xc8 && op <= 0xcf) return embedded == target;
        return op == 0xa2 && target <= 3;
    }
    bool r = false;
    bool x = false;
    bool b = false;
    extensionBits(code, insn, r, x, b);
    const auto mod = static_cast<std::uint8_t>(info.ModRmByte >> 6);
    const auto reg = static_cast<std::uint8_t>((info.ModRmByte >> 3) & 7);
    const auto rm = static_cast<std::uint8_t>(info.ModRmByte & 7);
    const bool vex = info.RexPrefix == 0 && (code[info.OpcodeOffset] == 0xc4 || code[info.OpcodeOffset] == 0xc5 || code[info.OpcodeOffset] == 0x62 || xopPrefixed(code, insn));
    if (vex || info.IsTwoByteOpcode) {
        if (extendedOpcodeUsesRegister(code, insn, mod, reg, rm, r, b, target)) return true;
        return !vex && (op == 0xb6 || op == 0xbe) && mod == 3 && high && rm == target + 4;
    }
    if (op >= 0xd8 && op <= 0xdf) return false;
    const bool regOperand = (op <= 0x3f && (op & 7) <= 3) || op == 0x63 || op == 0x69 || op == 0x6b || (op >= 0x84 && op <= 0x8b) || op == 0x8d;
    if (regOperand && ((reg | (r ? 8 : 0)) == target || (high && reg == target + 4))) return true;
    return mod == 3 && ((rm | (b ? 8 : 0)) == target || (high && rm == target + 4));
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
    const bool rex = info.RexPrefix != 0;
    if (!vex && !info.IsTwoByteOpcode && reg == kRegRsp && !r && (rex || !oneByteRegisterIsByte(info.Opcode))) {
        const auto op = info.Opcode;
        if ((op <= 0x3f && (op & 7) <= 3) || op == 0x63 || op == 0x69 || op == 0x6b || (op >= 0x84 && op <= 0x8b) || op == 0x8d) use.UsesRsp = use.RegisterRsp = true;
    }
    if ((vex || info.IsTwoByteOpcode) && extendedOpcodeUsesRegister(code, insn, mod, reg, rm, r, b, kRegRsp)) use.UsesRsp = use.RegisterRsp = true;
    if (mod == 3) {
        const bool generalPurpose = !vex && !info.IsTwoByteOpcode && !(info.Opcode >= 0xd8 && info.Opcode <= 0xdf);
        if (generalPurpose && rm == kRegRsp && !b && (rex || !oneByteRmIsByte(info.Opcode))) use.UsesRsp = use.RegisterRsp = true;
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
        use.RbpIndexed = indexed;
    }
    return use;
}

bool writesMemory(const std::uint8_t* code, const Insn& insn) {
    const auto& info = insn.Info;
    if (!info.HasMemoryOperand || info.FlowKind != ControlFlowKind::Sequential) return false;
    const auto reg = info.ModRmRegField;
    const auto op = info.Opcode;
    if (!info.IsTwoByteOpcode && info.HasModRm && op == 0xff && reg == 6) return false;
    if (info.RexPrefix == 0 && xopPrefixed(code, insn)) return true;
    if (const auto ext = extendedOpcode(code, insn)) {
        const auto [map, pp, eop, vvvv, vex, evex] = *ext;
        if (evex || map > 3) return true;
        if (map == 1) {
            if (eop == 0x11 || eop == 0x13 || eop == 0x17 || eop == 0x29 || eop == 0x2b || eop == 0x7f || eop == 0xd6 || eop == 0xe7 || eop == 0xf7) return true;
            if (eop == 0x7e) return pp != 2;
            if (eop == 0xae) return reg != 1 && reg != 2 && reg != 5;
            if (vex) return false;
            return eop <= 0x01 || (eop >= 0x90 && eop <= 0x9f) || eop == 0xa4 || eop == 0xa5 || eop == 0xab || eop == 0xac || eop == 0xad || eop == 0xb0 || eop == 0xb1 || eop == 0xb3 || eop == 0xbb || (eop == 0xba && reg >= 5) || eop == 0xc0 || eop == 0xc1 || eop == 0xc3 || eop == 0xc7;
        }
        if (map == 2) {
            if (vex) return eop == 0x2e || eop == 0x2f || eop == 0x8e;
            return (eop == 0xf1 && pp != 3) || eop == 0xf5 || (eop == 0xf6 && pp == 0) || eop == 0xf8 || eop == 0xf9;
        }
        if (map == 3) return (eop >= 0x14 && eop <= 0x17) || (vex && (eop == 0x19 || eop == 0x1d || eop == 0x39));
        return true;
    }
    if (info.IsTwoByteOpcode || code[info.OpcodeOffset] == 0xc4 || code[info.OpcodeOffset] == 0xc5 || code[info.OpcodeOffset] == 0x62) return true;
    if (!info.HasModRm) return op == 0x6c || op == 0x6d || op == 0xa2 || op == 0xa3 || op == 0xa4 || op == 0xa5 || op == 0xaa || op == 0xab;
    if (op <= 0x3f) return (op & 7) <= 1 && op != 0x38 && op != 0x39;
    if (op == 0x63 || op == 0x69 || op == 0x6b || op == 0x84 || op == 0x85 || op == 0x8a || op == 0x8b || op == 0x8e) return false;
    if (op >= 0x80 && op <= 0x83) return reg != 7;
    if (op == 0xf6 || op == 0xf7) return reg == 2 || reg == 3;
    return true;
}

std::uint8_t rmRegister(const DecodedInstructionInfo& info) {
    return static_cast<std::uint8_t>((info.ModRmByte & 7) | ((info.RexPrefix & 1) << 3));
}

std::uint8_t regRegister(const DecodedInstructionInfo& info) {
    return static_cast<std::uint8_t>(((info.ModRmByte >> 3) & 7) | ((info.RexPrefix & 4) << 1));
}

bool legacyOneByte(const std::uint8_t* code, const Insn& insn, const std::uint8_t op) {
    const auto& info = insn.Info;
    return !info.IsTwoByteOpcode && info.Opcode == op && code[info.OpcodeOffset] == op;
}

std::optional<std::pair<std::uint8_t, std::uint64_t>> comparedWithImmediate(const std::uint8_t* code, const Insn& insn) {
    const auto& info = insn.Info;
    if (info.IsTwoByteOpcode || info.FlowKind != ControlFlowKind::Sequential) return std::nullopt;
    const auto op = info.Opcode;
    const bool word = legacyPp(code, insn) == 1;
    const auto last = [&](const std::size_t bytes) {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < bytes; ++index) value |= static_cast<std::uint64_t>(code[insn.Length - bytes + index]) << (8 * index);
        return value;
    };
    if (legacyOneByte(code, insn, 0x3c)) return std::pair{std::uint8_t{0}, last(1)};
    if (legacyOneByte(code, insn, 0x3d)) return std::pair{std::uint8_t{0}, last(word ? 2 : 4)};
    if (!info.HasModRm || (info.ModRmByte >> 6) != 3 || ((info.ModRmByte >> 3) & 7) != 7) return std::nullopt;
    if (legacyOneByte(code, insn, 0x80)) {
        if (info.RexPrefix == 0 && (info.ModRmByte & 7) >= 4) return std::nullopt;
        return std::pair{rmRegister(info), last(1)};
    }
    if (legacyOneByte(code, insn, 0x83) && code[insn.Length - 1] < 0x80) return std::pair{rmRegister(info), last(1)};
    if (legacyOneByte(code, insn, 0x81)) {
        const auto value = last(word ? 2 : 4);
        if (!word && value >= 0x80000000u) return std::nullopt;
        return std::pair{rmRegister(info), value};
    }
    return std::nullopt;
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

std::optional<std::vector<std::uint8_t>> withDisplacement(const std::uint8_t* code, const Insn& insn, const MemoryUse& use, const std::int64_t disp) {
    if (disp < std::numeric_limits<std::int32_t>::min() || disp > std::numeric_limits<std::int32_t>::max()) return std::nullopt;
    const std::size_t oldBytes = use.Mod == 1 ? 1 : use.Mod == 2 ? 4 : 0;
    if (use.DispOffset + oldBytes > insn.Length) return std::nullopt;
    const bool narrow = disp >= std::numeric_limits<std::int8_t>::min() && disp <= std::numeric_limits<std::int8_t>::max();
    std::vector<std::uint8_t> bytes(code, code + use.DispOffset);
    bytes[insn.Info.ModRmOffset] = static_cast<std::uint8_t>((bytes[insn.Info.ModRmOffset] & 0x3f) | (narrow ? 0x40 : 0x80));
    const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(disp));
    for (std::size_t index = 0; index < (narrow ? 1u : 4u); ++index) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    bytes.insert(bytes.end(), code + use.DispOffset + oldBytes, code + insn.Length);
    return bytes;
}

bool carry(const std::uint8_t* code, const Insn& insn, const std::int64_t shift, const std::size_t siteBegin, std::vector<std::uint8_t>& out, std::vector<StubRelocation>& relocations) {
    const auto& info = insn.Info;
    if (segmentAccess(info)) return false;
    const auto position = out.size();
    const auto siteTarget = [&](const std::int64_t target) { return target - static_cast<std::int64_t>(siteBegin); };
    if (info.FlowKind == ControlFlowKind::Sequential) {
        const auto use = memoryUse(code, insn);
        const bool moves = use.RspBased && shift != 0;
        if (moves && code[info.OpcodeOffset] == 0x62) return false;
        const auto bytes = moves ? withDisplacement(code, insn, use, use.RspDisp + shift) : std::vector<std::uint8_t>(code, code + insn.Length);
        if (!bytes) return false;
        if (info.HasRipRelativeDisp) {
            std::int32_t displacement = 0;
            std::memcpy(&displacement, code + info.RipRelativeDispOffset, sizeof(displacement));
            relocations.push_back({position + info.RipRelativeDispOffset, position + bytes->size(), siteTarget(static_cast<std::int64_t>(insn.Offset + insn.Length) + displacement), info.AddressSize32});
        }
        out.insert(out.end(), bytes->begin(), bytes->end());
        return true;
    }
    if (!info.HasBranchTarget || info.TruncatesBranchTarget || info.HasRipRelativeDisp) return false;
    const auto target = siteTarget(static_cast<std::int64_t>(insn.Offset + insn.Length) + info.BranchDisp);
    if (info.FlowKind == ControlFlowKind::ConditionalBranch) {
        std::uint8_t condition = 0;
        if (!info.IsTwoByteOpcode && info.Opcode >= 0x70 && info.Opcode <= 0x7f) condition = static_cast<std::uint8_t>(info.Opcode - 0x70);
        else if (info.IsTwoByteOpcode && info.Opcode >= 0x80 && info.Opcode <= 0x8f) condition = static_cast<std::uint8_t>(info.Opcode - 0x80);
        else return false;
        out.insert(out.end(), {0x0f, static_cast<std::uint8_t>(0x80 + condition), 0, 0, 0, 0});
        relocations.push_back({position + 2, position + 6, target, false});
        return true;
    }
    if (info.FlowKind == ControlFlowKind::UnconditionalJump && !info.IsTwoByteOpcode && (info.Opcode == 0xe9 || info.Opcode == 0xeb)) {
        out.insert(out.end(), {0xe9, 0, 0, 0, 0});
        relocations.push_back({position + 1, position + 5, target, false});
        return true;
    }
    return false;
}

void shiftRelocations(std::vector<StubRelocation>& relocations, const std::size_t by) {
    for (auto& relocation : relocations) {
        relocation.DisplacementOffset += by;
        relocation.InstructionEnd += by;
    }
}

struct OperandStub {
    std::size_t First;
    std::size_t Last;
    std::size_t Begin;
    std::size_t End;
    std::vector<std::uint8_t> Body;
    std::size_t Operands = 0;
    std::vector<StubRelocation> Relocations = {};
};

struct ExitSite {
    std::size_t First;
    std::size_t Tail;
    std::size_t Begin;
    std::size_t TailBegin;
    std::size_t End;
    std::vector<std::uint8_t> Lead;
    std::size_t Operands = 0;
    std::vector<StubRelocation> Relocations = {};
    std::optional<std::int64_t> TailJump = std::nullopt;
    std::size_t TailJumpLength = 0;
};

std::vector<std::uint8_t> leaWithDisplacement(const std::uint8_t destination, const std::uint8_t base, const std::int32_t disp) {
    std::vector<std::uint8_t> bytes{static_cast<std::uint8_t>(0x48 | ((destination & 8) != 0 ? 4 : 0) | ((base & 8) != 0 ? 1 : 0)), 0x8d, static_cast<std::uint8_t>(0x80 | ((destination & 7) << 3) | (base & 7))};
    if ((base & 7) == kRegRsp) bytes.push_back(0x24);
    const auto value = static_cast<std::uint32_t>(disp);
    for (std::size_t index = 0; index < 4; ++index) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    return bytes;
}

struct RegisterMove {
    std::uint8_t Destination;
    std::uint8_t Source;
};

std::optional<RegisterMove> quadRegisterMove(const std::uint8_t* code, const Insn& insn) {
    const auto& info = insn.Info;
    if (info.IsTwoByteOpcode || !info.HasModRm || (info.RexPrefix & 8) == 0 || (info.ModRmByte >> 6) != 3) return std::nullopt;
    if (info.Opcode != 0x89 && info.Opcode != 0x8b) return std::nullopt;
    if (code[info.OpcodeOffset] != info.Opcode) return std::nullopt;
    const auto reg = static_cast<std::uint8_t>(((info.ModRmByte >> 3) & 7) | ((info.RexPrefix & 4) != 0 ? 8 : 0));
    const auto rm = static_cast<std::uint8_t>((info.ModRmByte & 7) | ((info.RexPrefix & 1) != 0 ? 8 : 0));
    return info.Opcode == 0x89 ? RegisterMove{rm, reg} : RegisterMove{reg, rm};
}

bool fitsBeforeStubLiterals(const TrampolineSite& site, const RedZoneSiteEdit& edit) {
    if (edit.ReplacedLength == 0 || edit.ReplacedLength >= edit.Bytes.size() ||
        edit.Bytes.size() > kMaxInstructionBytes ||
        edit.BodyOffset > site.ReturnBranchOffset || edit.ReplacedLength != site.ReturnBranchOffset - edit.BodyOffset ||
        site.ReturnBranchOffset > site.Body.size() || kJumpBytes > site.Body.size() - site.ReturnBranchOffset) return false;
    const auto growth = edit.Bytes.size() - edit.ReplacedLength;
    const auto padding = site.ReturnBranchOffset + kJumpBytes;
    if (std::any_of(site.Relocations.begin(), site.Relocations.end(), [&](const StubRelocation& relocation) { return relocation.InstructionEnd > edit.BodyOffset; })) return false;
    const auto branch = site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset);
    if (!std::equal(std::begin(kJumpBack), std::end(kJumpBack), branch)) return false;
    if (padding == site.Body.size()) return true;
    constexpr auto align = Amd64OnlySubstitutionTable::kStubAlignment;
    return growth <= site.Body.size() - padding &&
        growth <= (align - padding % align) % align &&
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
    if (!jumpForm || ((jump.Info.ModRmByte >> 3) & 7) != 4) return std::nullopt;
    const auto target = jumpForm->second;
    std::optional<std::uint8_t> addBase;
    bool loaded = false;
    bool sameBase = false;
    std::set<std::uint8_t> holders;
    const auto vectorOnly = [&](const std::uint8_t* code, const Insn& insn) {
        const auto pos = insn.Info.OpcodeOffset;
        const auto lead = code[pos];
        if (insn.Info.RexPrefix != 0 || (lead != 0xc4 && lead != 0xc5) || pos + 3 >= insn.Length) return false;
        const auto map = lead == 0xc5 ? std::uint8_t{1} : static_cast<std::uint8_t>(code[pos + 1] & 0x1f);
        const auto op = code[lead == 0xc5 ? pos + 2 : pos + 3];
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

bool switchDispatch(const std::vector<std::uint8_t>& seg, const std::vector<Insn>& body, const std::size_t k) {
    const auto& jump = body[k].Info;
    if (jump.IsTwoByteOpcode || jump.Opcode != 0xff || !jump.HasModRm || ((jump.ModRmByte >> 3) & 7) != 4) return false;
    const auto mod = static_cast<std::uint8_t>(jump.ModRmByte >> 6);
    if (mod != 3) return (jump.ModRmByte & 7) == 4;
    const auto target = static_cast<std::uint8_t>((jump.ModRmByte & 7) | ((jump.RexPrefix & 1) << 3));
    for (std::size_t j = k; j > 0 && k - j < 8; --j) {
        const auto& insn = body[j - 1];
        const auto& info = insn.Info;
        if (info.FlowKind != ControlFlowKind::Sequential) return false;
        if (!info.HasModRm || info.IsTwoByteOpcode || seg[insn.Offset + info.OpcodeOffset] != info.Opcode) continue;
        const auto reg = static_cast<std::uint8_t>(((info.ModRmByte >> 3) & 7) | ((info.RexPrefix & 4) << 1));
        const auto rm = static_cast<std::uint8_t>((info.ModRmByte & 7) | ((info.RexPrefix & 1) << 3));
        const bool wide = (info.RexPrefix & 8) != 0;
        const bool registers = (info.ModRmByte >> 6) == 3;
        if (wide && registers && ((info.Opcode == 0x01 && (rm == target || reg == target)) || (info.Opcode == 0x03 && (reg == target || rm == target)))) return true;
        const bool indexed = !registers && (info.ModRmByte & 7) == 4;
        if (indexed && reg == target && (info.Opcode == 0x8b || info.Opcode == 0x63)) return true;
    }
    return false;
}

std::optional<std::vector<TrampolineSite>> relocateLeaf(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<std::uint8_t>& seg,
    const Domain::ProgramHeader& ph,
    const std::vector<Domain::ProgramHeader>& tableHolders,
    const std::map<std::uint64_t, std::uint64_t>& relativeAddends,
    const std::size_t start,
    const std::size_t limit,
    const std::vector<Insn>& body,
    const std::set<std::size_t>& targets,
    const std::function<bool(std::size_t, std::size_t)>& overlapsExisting,
    const std::function<bool(std::int64_t)>& tailCallTarget,
    const char*& refusal,
    std::size_t& operands,
    std::size_t& relocatedCases
) {
    refusal = nullptr;
    operands = 0;
    relocatedCases = 0;
    if (body.empty()) {
        refusal = "empty body";
        return std::nullopt;
    }
    const auto end = body.back().Offset + body.back().Length;
    std::map<std::size_t, std::size_t> index;
    for (std::size_t k = 0; k < body.size(); ++k) index.emplace(body[k].Offset, k);
    std::set<std::size_t> internal;
    for (const auto& insn : body) {
        if (!insn.Info.HasBranchTarget || insn.Info.FlowKind == ControlFlowKind::Call || insn.Info.HasRipRelativeDisp) continue;
        const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
        if (target < static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(end)) continue;
        if (!index.contains(static_cast<std::size_t>(target))) {
            refusal = "branch into an instruction";
            return std::nullopt;
        }
        internal.insert(static_cast<std::size_t>(target));
    }
    for (auto it = targets.upper_bound(start); it != targets.end() && *it < end; ++it) {
        if (!internal.contains(*it)) {
            refusal = "branch into the function from outside";
            return std::nullopt;
        }
    }
    if (std::any_of(body.begin(), body.end(), [](const Insn& insn) { return insn.Info.SegmentPrefix != 0; })) {
        refusal = "segment-prefixed operand, which a later pass rewrites in the original code";
        return std::nullopt;
    }
    if (overlapsExisting(start, end)) {
        refusal = "overlaps another stub";
        return std::nullopt;
    }
    std::size_t entryEnd = start;
    for (const auto& insn : body) {
        if (entryEnd - start >= kJumpBytes) break;
        entryEnd = insn.Offset + insn.Length;
    }
    if (entryEnd - start < kJumpBytes) {
        refusal = "function shorter than a jump";
        return std::nullopt;
    }

    for (const auto& insn : body) {
        const auto& info = insn.Info;
        if ((info.FlowKind == ControlFlowKind::UnconditionalJump || info.FlowKind == ControlFlowKind::ConditionalBranch) && info.HasRipRelativeDisp) {
            refusal = "rip-relative indirect branch";
            return std::nullopt;
        }
    }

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
        for (const auto& segment : tableHolders)
            if (const auto value = read(segment)) return value;
        return std::nullopt;
    };
    const auto inside = [&](const std::int64_t target) -> std::optional<std::size_t> {
        if (target < static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(end)) return std::nullopt;
        const auto found = index.find(static_cast<std::size_t>(target));
        return found == index.end() ? std::nullopt : std::optional<std::size_t>{found->second};
    };
    std::vector<std::int64_t> leaTables;
    for (std::size_t k = 0; k < body.size(); ++k) {
        const auto* code = seg.data() + body[k].Offset;
        if (const auto lea = modRmFields(code, body[k], 0x8d, true, false); lea && body[k].Info.HasRipRelativeDisp && body[k].Info.RipRelativeDispOffset + 4 <= body[k].Length) {
            std::int32_t disp = 0;
            std::memcpy(&disp, code + body[k].Info.RipRelativeDispOffset, 4);
            leaTables.push_back(static_cast<std::int64_t>(body[k].Offset + body[k].Length) + disp);
        }
    }
    const auto tableCases = [&](const std::int64_t table, std::set<std::size_t>& foundCases) {
        for (std::int64_t entry = 0; entry < kJumpTableEntryLimit; ++entry) {
            const auto value = readGuest32(static_cast<std::uint64_t>(static_cast<std::int64_t>(ph.MappedAddress) + table + 4 * entry));
            if (!value) break;
            const auto caseOffset = table + *value;
            if (caseOffset < static_cast<std::int64_t>(start) || caseOffset >= static_cast<std::int64_t>(limit)) break;
            if (caseOffset >= static_cast<std::int64_t>(end)) return false;
            const auto found = inside(caseOffset);
            if (!found) break;
            foundCases.insert(*found);
        }
        return true;
    };
    std::map<std::size_t, std::vector<std::size_t>> dispatchCases;
    std::set<std::size_t> cases;
    std::set<std::size_t> tailJumps;
    for (std::size_t k = 0; k < body.size(); ++k) {
        if (body[k].Info.FlowKind != ControlFlowKind::IndirectJump) continue;
        if (const auto dispatch = jumpTableDispatch(body, k, seg.data())) {
            std::set<std::size_t> found;
            bool complete = true;
            if (dispatch->Table) complete = tableCases(*dispatch->Table, found);
            else for (const auto table : leaTables) complete = tableCases(table, found) && complete;
            if (complete && !found.empty()) {
                dispatchCases.emplace(k, std::vector<std::size_t>(found.begin(), found.end()));
                cases.insert(found.begin(), found.end());
            }
            continue;
        }
        if (!absoluteTableJump(seg.data() + body[k].Offset, body[k])) continue;
        std::set<std::size_t> found;
        std::size_t starts = 0;
        for (const auto table : leaTables) {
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
                else if (offset >= 0 && static_cast<std::size_t>(offset) < seg.size() && (offset <= static_cast<std::int64_t>(start) || offset >= static_cast<std::int64_t>(limit)) && tailCallTarget(offset)) ++starts;
                else break;
            }
        }
        if (found.empty() && starts > 0) tailJumps.insert(k);
        if (!found.empty() && starts > 0) {
            refusal = "jump table of both cases and functions";
            return std::nullopt;
        }
        if (!found.empty()) {
            dispatchCases.emplace(k, std::vector<std::size_t>(found.begin(), found.end()));
            cases.insert(found.begin(), found.end());
        }
    }

    std::int64_t deepest = 0;
    std::set<std::size_t> indirectExits;
    {
        std::vector<std::optional<std::int64_t>> depthAt(body.size());
        std::vector<std::optional<std::int64_t>> frameAt(body.size());
        std::vector<std::int64_t> pushedAt(body.size(), 0);
        std::set<std::int64_t> poppedSlots;
        std::vector<std::pair<std::int64_t, bool>> upperOperands;
        bool rspFromRegister = false;
        std::vector<std::size_t> work{0};
        depthAt[0] = 0;
        const auto reach = [&](const std::size_t k, const std::int64_t depth, const std::optional<std::int64_t> frame, const std::int64_t pushed) {
            if (!depthAt[k]) {
                depthAt[k] = depth;
                frameAt[k] = frame;
                pushedAt[k] = pushed;
                work.push_back(k);
                return true;
            }
            if (*depthAt[k] != depth || frameAt[k] != frame) return false;
            if (pushedAt[k] != pushed && pushedAt[k] != -1) {
                pushedAt[k] = -1;
                work.push_back(k);
            }
            return true;
        };
        while (!work.empty()) {
            const auto k = work.back();
            work.pop_back();
            const auto& insn = body[k];
            const auto* code = seg.data() + insn.Offset;
            const auto& info = insn.Info;
            auto depth = *depthAt[k];
            auto frame = frameAt[k];
            auto pushed = pushedAt[k];
            const auto use = memoryUse(code, insn);
            if (use.RspBased && (use.Indexed || use.RspDisp >= 0)) upperOperands.emplace_back(use.RspDisp - depth, use.Indexed);
            if (use.RbpBased && frame && (use.RbpIndexed || use.RbpDisp - *frame >= -depth)) upperOperands.emplace_back(use.RbpDisp - *frame, use.RbpIndexed);
            const auto reg = static_cast<std::uint8_t>((info.ModRmByte >> 3) & 7);
            const bool push = pushOpcode(insn);
            const bool pop = !info.IsTwoByteOpcode ? ((info.Opcode >= 0x58 && info.Opcode <= 0x5f) || info.Opcode == 0x9d || (info.Opcode == 0x8f && info.HasModRm && reg == 0)) : (info.Opcode == 0xa1 || info.Opcode == 0xa9);
            const auto move = quadRegisterMove(code, insn);
            const bool popIntoRsp = !info.IsTwoByteOpcode && (info.RexPrefix & 1) == 0 && ((info.Opcode == 0x5c && !info.HasModRm) || (info.Opcode == 0x8f && info.HasModRm && info.ModRmByte == 0xc4));
            if (popIntoRsp) {
                refusal = "pops into rsp";
                return std::nullopt;
            }
            if (pushesOrPops(code, insn) && (push || pop)) {
                if (operandSizeOverridden(code, insn)) {
                    refusal = "pushes or pops 16 bits";
                    return std::nullopt;
                }
                if (pop && depth < 8) {
                    refusal = "pops a value its caller pushed";
                    return std::nullopt;
                }
                if (pop) poppedSlots.insert(-depth);
                depth += push ? 8 : -8;
                if (pushed != -1) pushed = push ? pushed + 8 : pushed >= 8 ? pushed - 8 : -1;
            } else if (const auto adjustment = rspAdjustment(code, insn)) {
                depth -= *adjustment;
                if (depth < 0) {
                    refusal = "frees stack its caller allocated";
                    return std::nullopt;
                }
                if (pushed > depth) pushed = -1;
            } else if (move && move->Destination == kRegRbp && move->Source == kRegRsp) {
                frame = depth;
            } else if (move && move->Destination == kRegRsp && move->Source == kRegRbp) {
                if (!frame) {
                    refusal = "rsp restored from rbp without a frame";
                    return std::nullopt;
                }
                depth = *frame;
                pushed = depth == 0 ? 0 : -1;
            } else if (move && move->Destination == kRegRsp && move->Source != kRegRsp) {
                rspFromRegister = true;
            } else if (!info.IsTwoByteOpcode && info.Opcode == 0xc9 && insn.Length == 1) {
                if (!frame || *frame < 8) {
                    refusal = "leave without a frame";
                    return std::nullopt;
                }
                poppedSlots.insert(-*frame);
                depth = *frame - 8;
                frame.reset();
                pushed = depth == 0 ? 0 : -1;
            }
            deepest = std::max(deepest, depth);
            const auto flow = info.FlowKind;
            if (flow == ControlFlowKind::Return) {
                if (depth != 0) {
                    refusal = "returns at another stack depth";
                    return std::nullopt;
                }
                continue;
            }
            if (flow == ControlFlowKind::IndirectJump) {
                if (const auto found = dispatchCases.find(k); found != dispatchCases.end()) {
                    for (const auto c : found->second) {
                        if (!reach(c, depth, frame, pushed)) {
                            refusal = "inconsistent stack depth";
                            return std::nullopt;
                        }
                    }
                }
                continue;
            }
            std::optional<std::int64_t> target;
            if ((flow == ControlFlowKind::UnconditionalJump || flow == ControlFlowKind::ConditionalBranch) && info.HasBranchTarget) {
                const auto at = static_cast<std::int64_t>(insn.Offset + insn.Length) + info.BranchDisp;
                if (at >= static_cast<std::int64_t>(start) && at < static_cast<std::int64_t>(end)) target = at;
                else if (depth != 0) {
                    refusal = "leaves the function at another stack depth";
                    return std::nullopt;
                }
            }
            if (target && !reach(index.at(static_cast<std::size_t>(*target)), depth, frame, pushed)) {
                refusal = "inconsistent stack depth";
                return std::nullopt;
            }
            if (flow != ControlFlowKind::UnconditionalJump && k + 1 < body.size() && !reach(k + 1, depth, frame, pushed)) {
                refusal = "inconsistent stack depth";
                return std::nullopt;
            }
        }
        for (std::size_t k = 0; k < body.size(); ++k) {
            if (body[k].Info.FlowKind != ControlFlowKind::IndirectJump || !depthAt[k]) continue;
            if (dispatchCases.contains(k)) {
                if (memoryUse(seg.data() + body[k].Offset, body[k]).RspBased) {
                    refusal = "jump table through an rsp operand";
                    return std::nullopt;
                }
                continue;
            }
            if (!tailJumps.contains(k) && switchDispatch(seg, body, k)) {
                refusal = "switch dispatch, whose cases would run in the original code unframed";
                return std::nullopt;
            }
            const auto depth = *depthAt[k];
            const auto pushed = pushedAt[k];
            if (depth != 0 && pushed != 0 && pushed != depth) {
                refusal = "indirect jump at a stack depth of pushes and allocations";
                return std::nullopt;
            }
            indirectExits.insert(k);
        }
        if (rspFromRegister && !poppedSlots.empty()) {
            refusal = "rsp set from a register below a pushed register";
            return std::nullopt;
        }
        for (const auto& [offset, indexed] : upperOperands) {
            const auto slot = poppedSlots.upper_bound(offset);
            if ((indexed && !poppedSlots.empty()) || (slot != poppedSlots.begin() && offset < *std::prev(slot) + 8)) {
                refusal = "stack operand reaching a pushed register";
                return std::nullopt;
            }
        }
    }

    const std::int64_t shift = (kRedZoneBytes + deepest + kStackAlignment - 1) / kStackAlignment * kStackAlignment;
    std::vector<std::uint8_t> out = lowerRsp(shift);
    std::vector<StubRelocation> relocations;
    struct Fixup {
        std::size_t Field;
        std::size_t End;
        std::size_t Target;
    };
    std::vector<Fixup> fixups;
    std::map<std::size_t, std::size_t> placed;
    const auto raise = raiseRsp(shift);
    const auto shiftField = static_cast<std::uint32_t>(shift);
    const std::vector<std::uint8_t> storePushed{0xff, 0x34, 0x24, 0x8f, 0x84, 0x24, static_cast<std::uint8_t>(shiftField), static_cast<std::uint8_t>(shiftField >> 8), static_cast<std::uint8_t>(shiftField >> 16), static_cast<std::uint8_t>(shiftField >> 24)};
    const auto emitOutsideJump = [&](const std::int64_t target) {
        out.insert(out.end(), raise.begin(), raise.end());
        out.push_back(0xe9);
        const auto field = out.size();
        out.insert(out.end(), 4, 0);
        relocations.push_back({field, out.size(), target - static_cast<std::int64_t>(start), false});
    };
    static const char* traceText = std::getenv("APS5_RELINK_RELOCATE_TRACE");
    const bool trace = traceText != nullptr && std::strtoull(traceText, nullptr, 0) == ph.MappedAddress + start;
    std::size_t traced = 0;
    const auto traceStep = [&](const Insn& insn) {
        if (!trace) return;
        std::fprintf(stderr, "reloc +0x%04zx ->", insn.Offset - start);
        for (std::size_t index = 0; index < insn.Length; ++index) std::fprintf(stderr, " %02x", seg[insn.Offset + index]);
        std::fprintf(stderr, " | out +0x%04zx:", traced);
        for (std::size_t index = traced; index < out.size(); ++index) std::fprintf(stderr, " %02x", out[index]);
        std::fprintf(stderr, "\n");
    };
    for (const auto& insn : body) {
        if (trace && !placed.empty()) traceStep(body[placed.size() - 1]);
        traced = out.size();
        placed.emplace(insn.Offset, out.size());
        const auto* code = seg.data() + insn.Offset;
        const auto& info = insn.Info;
        const auto flow = info.FlowKind;
        const auto lead = code[info.OpcodeOffset];
        const bool pushes = pushesOrPops(code, insn) && pushOpcode(insn);
        if (flow == ControlFlowKind::Call || flow == ControlFlowKind::IndirectCall) {
            refusal = "call in a leaf";
            return std::nullopt;
        }
        if (info.SegmentPrefix != 0) {
            refusal = "segment-prefixed operand, which a later pass rewrites in the original code";
            return std::nullopt;
        }
        if (flow == ControlFlowKind::IndirectJump) {
            if (info.HasRipRelativeDisp) {
                refusal = "rip-relative indirect branch";
                return std::nullopt;
            }
            if (!indirectExits.contains(static_cast<std::size_t>(&insn - body.data()))) {
                out.insert(out.end(), code, code + insn.Length);
                continue;
            }
            out.insert(out.end(), raise.begin(), raise.end());
            out.insert(out.end(), code, code + insn.Length);
            continue;
        }
        if (info.AddressSize32 && info.HasRipRelativeDisp) {
            refusal = "eip-relative operand";
            return std::nullopt;
        }
        const bool assertTrap = !info.IsTwoByteOpcode && info.Opcode == 0xcd && insn.Length == 2 && code[0] == 0xcd && code[1] == 0x41;
        if ((info.IsTwoByteOpcode && (info.Opcode == 0x05 || info.Opcode == 0x34)) || (!info.IsTwoByteOpcode && ((info.Opcode == 0xcd && !assertTrap) || info.Opcode == 0xce || info.Opcode == 0xf1))) {
            refusal = "system call or interrupt";
            return std::nullopt;
        }
        if (!info.IsTwoByteOpcode && (info.Opcode == 0xc8 || (info.Opcode >= 0xe0 && info.Opcode <= 0xe3))) {
            refusal = info.Opcode == 0xc8 ? "enter" : "loop or jrcxz";
            return std::nullopt;
        }
        if (flow == ControlFlowKind::Return) {
            out.insert(out.end(), raise.begin(), raise.end());
            out.insert(out.end(), code, code + insn.Length);
            continue;
        }
        if ((flow == ControlFlowKind::UnconditionalJump || flow == ControlFlowKind::ConditionalBranch) && info.HasBranchTarget) {
            const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + info.BranchDisp;
            const bool inside = target >= static_cast<std::int64_t>(start) && target < static_cast<std::int64_t>(end);
            if (flow == ControlFlowKind::UnconditionalJump) {
                if (!inside) {
                    emitOutsideJump(target);
                    continue;
                }
                out.push_back(0xe9);
            } else {
                const auto condition = static_cast<std::uint8_t>(info.Opcode & 0x0f);
                if (!inside) {
                    out.push_back(static_cast<std::uint8_t>(0x70 | (condition ^ 1)));
                    out.push_back(static_cast<std::uint8_t>(raise.size() + 5));
                    emitOutsideJump(target);
                    continue;
                }
                out.push_back(0x0f);
                out.push_back(static_cast<std::uint8_t>(0x80 | condition));
            }
            const auto field = out.size();
            out.insert(out.end(), 4, 0);
            fixups.push_back({field, out.size(), static_cast<std::size_t>(target)});
            continue;
        }
        if (!info.IsTwoByteOpcode && info.Opcode == 0xc9 && lead == 0xc9 && insn.Length == 1) {
            const auto lea = leaWithDisplacement(kRegRsp, kRegRbp, static_cast<std::int32_t>(-shift));
            out.insert(out.end(), lea.begin(), lea.end());
            out.push_back(0x5d);
            continue;
        }
        const auto use = memoryUse(code, insn);
        if (use.RegisterRsp) {
            if (const auto move = quadRegisterMove(code, insn)) {
                if (move->Source == kRegRsp && move->Destination != kRegRsp) {
                    const auto lea = leaWithDisplacement(move->Destination, kRegRsp, static_cast<std::int32_t>(shift));
                    out.insert(out.end(), lea.begin(), lea.end());
                    continue;
                }
                if (move->Destination == kRegRsp && move->Source != kRegRsp) {
                    const auto lea = leaWithDisplacement(kRegRsp, move->Source, static_cast<std::int32_t>(-shift));
                    out.insert(out.end(), lea.begin(), lea.end());
                    continue;
                }
            }
            const bool leaIntoRsp = !info.IsTwoByteOpcode && info.Opcode == 0x8d && use.RspBased && ((info.ModRmByte >> 3) & 7) == kRegRsp && (info.RexPrefix & 4) == 0;
            if (!rspAdjustment(code, insn) && !leaIntoRsp) {
                refusal = "register use of rsp";
                return std::nullopt;
            }
            out.insert(out.end(), code, code + insn.Length);
            continue;
        }
        if (use.RspBased) {
            if (lead == 0x62) {
                refusal = "EVEX rsp operand";
                return std::nullopt;
            }
            const auto bytes = withDisplacement(code, insn, use, use.RspDisp + shift);
            if (!bytes) {
                refusal = "rsp operand that cannot move";
                return std::nullopt;
            }
            out.insert(out.end(), bytes->begin(), bytes->end());
            if (pushes) out.insert(out.end(), storePushed.begin(), storePushed.end());
            ++operands;
            continue;
        }
        if (info.HasRipRelativeDisp) {
            if (info.RipRelativeDispOffset + 4 > insn.Length) {
                refusal = "rip-relative operand outside its instruction";
                return std::nullopt;
            }
            std::int32_t disp = 0;
            std::memcpy(&disp, code + info.RipRelativeDispOffset, 4);
            const auto field = out.size() + info.RipRelativeDispOffset;
            out.insert(out.end(), code, code + insn.Length);
            relocations.push_back({field, out.size(), static_cast<std::int64_t>(insn.Offset + insn.Length) + disp - static_cast<std::int64_t>(start), false});
            if (pushes) out.insert(out.end(), storePushed.begin(), storePushed.end());
            continue;
        }
        out.insert(out.end(), code, code + insn.Length);
        if (pushes) out.insert(out.end(), storePushed.begin(), storePushed.end());
    }
    if (trace) traceStep(body.back());
    const bool endsInUd2 = body.back().Info.IsTwoByteOpcode && body.back().Info.Opcode == 0x0b;
    if (body.back().Info.FlowKind != ControlFlowKind::Return && body.back().Info.FlowKind != ControlFlowKind::UnconditionalJump && body.back().Info.FlowKind != ControlFlowKind::IndirectJump && !endsInUd2) {
        refusal = "falls off its end";
        return std::nullopt;
    }
    for (const auto& fixup : fixups) {
        const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int64_t>(placed.at(fixup.Target)) - static_cast<std::int64_t>(fixup.End)));
        for (std::size_t byte = 0; byte < 4; ++byte) out[fixup.Field + byte] = static_cast<std::uint8_t>(value >> (8 * byte));
    }
    std::vector<std::size_t> pads;
    for (const auto c : cases) pads.push_back(body[c].Offset);
    std::sort(pads.begin(), pads.end());
    if (!pads.empty()) {
        for (const auto k : indirectExits) {
            if (tailJumps.contains(k)) continue;
            const auto& info = body[k].Info;
            const auto* code = seg.data() + body[k].Offset;
            const auto use = memoryUse(code, body[k]);
            bool pointer = info.HasModRm && (info.ModRmByte >> 6) != 3 && !use.RspBased;
            if (pointer && (info.ModRmByte & 7) == 4 && info.ModRmOffset + 1 < body[k].Length)
                pointer = ((code[info.ModRmOffset + 1] >> 3) & 7) == 4 && (info.RexPrefix & 2) == 0;
            if (!pointer) {
                refusal = "indirect jump in a relocated leaf with jump tables";
                return std::nullopt;
            }
        }
        for (std::size_t i = 0; i < pads.size(); ++i) {
            const auto begin = pads[i];
            if (begin < entryEnd || begin + kJumpBytes > end || (i + 1 < pads.size() && pads[i + 1] < begin + kJumpBytes)) {
                refusal = "jump table cases closer than a jump";
                return std::nullopt;
            }
            if (overlapsExisting(begin, begin + kJumpBytes)) {
                refusal = "overlaps another stub";
                return std::nullopt;
            }
        }
    }
    TrampolineSite site;
    site.Offset = ph.Offset + start;
    site.Address = ph.MappedAddress + start;
    site.Length = entryEnd - start;
    site.OriginalBytes.assign(seg.begin() + static_cast<std::ptrdiff_t>(start), seg.begin() + static_cast<std::ptrdiff_t>(entryEnd));
    site.ReturnBranchOffset = out.size();
    out.insert(out.end(), std::begin(kJumpBack), std::end(kJumpBack));
    site.Body = std::move(out);
    site.Relocations = std::move(relocations);
    std::vector<TrampolineSite> result;
    result.reserve(1 + pads.size());
    result.push_back(std::move(site));
    for (const auto begin : pads) {
        TrampolineSite pad;
        pad.Offset = ph.Offset + begin;
        pad.Address = ph.MappedAddress + begin;
        pad.Length = kJumpBytes;
        pad.OriginalBytes.assign(seg.begin() + static_cast<std::ptrdiff_t>(begin), seg.begin() + static_cast<std::ptrdiff_t>(begin + kJumpBytes));
        pad.ReturnBranchOffset = 0;
        pad.JoinBack = result.size();
        pad.JoinOffset = placed.at(begin);
        result.push_back(std::move(pad));
    }
    relocatedCases = pads.size();
    return result;
}

void frameSegment(
    const std::vector<std::uint8_t>& fileBytes,
    const Domain::ProgramHeader& ph,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<Domain::CodeRange>& data,
    const std::vector<TrampolineSite>& existing,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<Domain::ProgramHeader>& tableSegments,
    const RedZoneStoreGuards* storeGuards,
    const std::map<std::uint64_t, std::uint64_t>& relativeAddends,
    std::vector<TrampolineSite>& sites,
    std::vector<RedZoneDisplacement>& displacements,
    RedZoneFrameReport& report,
    const bool relocateRefused
) {
    const auto segOffset = static_cast<std::size_t>(ph.Offset);
    const auto segSize = static_cast<std::size_t>(ph.FileSize);
    if (segOffset > fileBytes.size() || segSize > fileBytes.size() - segOffset) return;
    const std::vector<std::uint8_t> seg(fileBytes.begin() + static_cast<std::ptrdiff_t>(segOffset), fileBytes.begin() + static_cast<std::ptrdiff_t>(segOffset + segSize));
    const auto scanner = MakeInstructionScanner();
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

    std::vector<std::pair<std::size_t, std::size_t>> owners;
    for (const auto& function : functions)
        if (const auto range = inSegment(function.Begin, function.End)) owners.emplace_back(static_cast<std::size_t>(range->Begin), static_cast<std::size_t>(range->End));
    std::sort(owners.begin(), owners.end());
    const auto owner = [&](const std::size_t offset) -> std::size_t {
        const auto found = std::upper_bound(owners.begin(), owners.end(), std::pair{offset, std::numeric_limits<std::size_t>::max()});
        if (found == owners.begin() || offset >= std::prev(found)->second) return std::numeric_limits<std::size_t>::max();
        return std::prev(found)->first;
    };
    std::set<std::size_t> targets;
    std::set<std::size_t> foreignTargets;
    std::set<std::size_t> entries;
    for (const auto& [begin, end] : owners) entries.insert(begin);
    const auto addTarget = [&](const std::size_t at, const DecodedInstructionInfo& info) {
        if (!info.HasBranchTarget || info.HasRipRelativeDisp) return;
        const auto target = static_cast<std::int64_t>(at + info.Length) + info.BranchDisp;
        if (target < 0 || static_cast<std::size_t>(target) >= seg.size()) return;
        entries.insert(static_cast<std::size_t>(target));
        if (!inFunction(static_cast<std::size_t>(target))) return;
        const auto into = owner(static_cast<std::size_t>(target));
        const bool call = info.FlowKind == ControlFlowKind::Call;
        if (call && into == static_cast<std::size_t>(target)) return;
        targets.insert(static_cast<std::size_t>(target));
        if (into != static_cast<std::size_t>(target) && (call || into != owner(at))) foreignTargets.insert(static_cast<std::size_t>(target));
    };
    for (const auto& other : codeSegments) {
        if (other.MappedAddress == ph.MappedAddress || other.Offset > fileBytes.size() || other.FileSize > fileBytes.size() - other.Offset) continue;
        const auto* otherBytes = fileBytes.data() + other.Offset;
        for (const auto& function : functions) {
            if (function.End <= function.Begin || function.Begin < other.MappedAddress || function.End - other.MappedAddress > other.FileSize) continue;
            const auto end = static_cast<std::size_t>(function.End - other.MappedAddress);
            for (auto at = static_cast<std::size_t>(function.Begin - other.MappedAddress); at < end;) {
                const auto address = other.MappedAddress + at;
                const auto table = std::find_if(data.begin(), data.end(), [&](const Domain::CodeRange& range) { return range.Begin <= address && address < range.End; });
                if (table != data.end()) {
                    at = static_cast<std::size_t>(std::min<std::uint64_t>(table->End - other.MappedAddress, end));
                    continue;
                }
                DecodedInstructionInfo info;
                try {
                    info = decoder.DecodeInstruction(otherBytes + at, end - at);
                } catch (const CodegenException&) {
                    ++at;
                    continue;
                }
                at += info.Length;
                if (!info.HasBranchTarget || info.HasRipRelativeDisp) continue;
                const auto target = static_cast<std::int64_t>(other.MappedAddress + at) + info.BranchDisp - static_cast<std::int64_t>(ph.MappedAddress);
                if (target < 0 || static_cast<std::size_t>(target) >= seg.size()) continue;
                entries.insert(static_cast<std::size_t>(target));
                if (!inFunction(static_cast<std::size_t>(target))) continue;
                const bool entry = owner(static_cast<std::size_t>(target)) == static_cast<std::size_t>(target);
                if (info.FlowKind == ControlFlowKind::Call && entry) continue;
                targets.insert(static_cast<std::size_t>(target));
                if (!entry) foreignTargets.insert(static_cast<std::size_t>(target));
            }
        }
    }
    std::size_t decodedTo = 0;
    std::set<std::size_t> decodedGaps;
    const auto decodeEveryOffset = [&](const std::size_t from) {
        const auto next = std::upper_bound(codeRanges.begin(), codeRanges.end(), from, byBegin);
        const auto gap = next == codeRanges.begin() ? std::size_t{0} : static_cast<std::size_t>(std::prev(next)->End);
        if (!decodedGaps.insert(gap).second) return;
        const auto gapEnd = next == codeRanges.end() ? seg.size() : static_cast<std::size_t>(next->Begin);
        for (auto at = gap; at < gapEnd; ++at) {
            try {
                addTarget(at, decoder.DecodeInstruction(seg.data() + at, seg.size() - at));
            } catch (const CodegenException&) {
            }
        }
    };
    std::vector<std::pair<std::size_t, std::size_t>> reserved;
    std::vector<std::pair<std::size_t, std::size_t>> deadNops;
    bool afterExit = false;
    std::optional<std::size_t> nopRun;
    std::vector<bool> starts(seg.size());
    const auto retarget = [&](std::set<std::uint8_t>& copies, const std::size_t at, const DecodedInstructionInfo& info) {
        if (copies.empty()) return;
        const auto op = info.Opcode;
        const auto rex = info.RexPrefix;
        if (info.RexPrefix == 0 && at + info.OpcodeOffset < seg.size()) {
            const auto lead = seg[at + info.OpcodeOffset];
            if ((lead == 0xc4 || lead == 0xc5) && info.HasModRm) {
                const Insn insn{at, info.Length, info};
                const auto ext = extendedOpcode(seg.data() + at, insn);
                if (!ext || ext->Map < 1 || ext->Map > 3 || (ext->Map == 1 && ext->Op == 0x93)) {
                    copies.clear();
                    return;
                }
                bool r = false;
                bool x = false;
                bool b = false;
                extensionBits(seg.data() + at, insn, r, x, b);
                if (ext->Map == 3 && (ext->Op == 0x61 || ext->Op == 0x63)) copies.erase(1);
                const auto mod = static_cast<std::uint8_t>(info.ModRmByte >> 6);
                const auto reg = static_cast<std::uint8_t>((info.ModRmByte >> 3) & 7);
                const auto rm = static_cast<std::uint8_t>(info.ModRmByte & 7);
                for (auto it = copies.begin(); it != copies.end();) {
                    if (extendedOpcodeUsesRegister(seg.data() + at, insn, mod, reg, rm, r, b, *it)) it = copies.erase(it);
                    else ++it;
                }
                return;
            }
        }
        for (auto prefix = at; prefix <= at + info.OpcodeOffset && prefix < seg.size(); ++prefix)
            if (seg[prefix] == 0xc4 || seg[prefix] == 0xc5 || seg[prefix] == 0x62 || seg[prefix] == 0x8f) {
                copies.clear();
                return;
            }
        if (!info.HasModRm) {
            const bool keeps = !info.IsTwoByteOpcode && ((op >= 0x50 && op <= 0x57) || op == 0x68 || op == 0x6a || (op == 0x90 && (rex & 1) == 0) || op == 0xa8 || op == 0xa9 || op == 0x3c || op == 0x3d || op == 0x24 || op == 0x25);
            if (keeps) return;
            if (!info.IsTwoByteOpcode && op >= 0xb0 && op <= 0xbf) {
                copies.erase(static_cast<std::uint8_t>((op & 7) | ((rex & 1) << 3)));
                if (op <= 0xb7 && rex == 0 && (op & 7) >= 4) copies.erase(static_cast<std::uint8_t>((op & 7) - 4));
                return;
            }
            copies.clear();
            return;
        }
        const auto modrm = info.ModRmByte;
        const auto form = (modrm >> 3) & 7;
        const auto reg = static_cast<std::uint8_t>(form | ((rex & 4) << 1));
        const auto rm = static_cast<std::uint8_t>((modrm & 7) | ((rex & 1) << 3));
        const bool direct = (modrm >> 6) == 3;
        const bool narrow = legacyPp(seg.data() + at, Insn{at, info.Length, info}) == 1;
        bool known = true;
        std::optional<std::uint8_t> written;
        std::optional<std::uint8_t> source;
        if (!info.IsTwoByteOpcode) {
            if (op == 0x8b || op == 0x63) {
                written = reg;
                if (direct) source = rm;
            } else if (op == 0x8a || op == 0x8d) {
                written = reg;
            } else if (op == 0x88 || op == 0x89) {
                if (direct) written = rm;
                if (direct && op == 0x89) source = reg;
            } else if (op < 0x40 && (op & 7) < 4) {
                if ((op >> 3) == 4 || (op >> 3) == 7) {
                } else if ((op & 2) != 0) {
                    written = reg;
                } else if (direct) {
                    written = rm;
                }
            } else if (op == 0x84 || op == 0x85) {
            } else if (op == 0x80 || op == 0x81 || op == 0x83) {
                if (direct && form != 4 && form != 7) written = rm;
            } else if (op == 0xc6 || op == 0xc7) {
                if (direct) written = rm;
            } else if (op == 0xf6 || op == 0xf7) {
                if (form >= 4) {
                    copies.erase(0);
                    copies.erase(2);
                } else if (form >= 2 && direct) {
                    written = rm;
                }
            } else if (op == 0xfe || op == 0xff) {
                if (form < 2) {
                    if (direct) written = rm;
                } else if (form != 6) {
                    known = false;
                }
            } else if (op == 0xc0 || op == 0xc1 || (op >= 0xd0 && op <= 0xd3)) {
                if (direct) written = rm;
            } else {
                known = false;
            }
        } else if (op == 0xb6 || op == 0xb7 || op == 0xbe || op == 0xbf) {
            written = reg;
            if (direct && (op == 0xb7 || (op == 0xb6 && (rex != 0 || rm < 4)))) source = rm;
        } else if (op >= 0x40 && op <= 0x4f) {
            written = reg;
        } else if (op >= 0x90 && op <= 0x9f) {
            if (direct) written = rm;
        } else if (op != 0x1f) {
            known = false;
        }
        if (!known) {
            copies.clear();
            return;
        }
        if (!written) return;
        const bool byteWrite = (!info.IsTwoByteOpcode && (op == 0x8a || op == 0x88 || op == 0x80 || op == 0xc6 || op == 0xf6 || op == 0xfe || op == 0xc0 || op == 0xd0 || op == 0xd2 || (op < 0x40 && (op & 7) < 4 && (op & 1) == 0)))
            || (info.IsTwoByteOpcode && op >= 0x90 && op <= 0x9f);
        if (source && !narrow && copies.contains(*source)) {
            copies.insert(*written);
        } else {
            copies.erase(*written);
            if (byteWrite && rex == 0 && *written >= 4 && *written <= 7)
                copies.erase(static_cast<std::uint8_t>(*written - 4));
        }
    };
    std::vector<std::tuple<std::size_t, std::uint64_t, std::optional<std::uint64_t>, std::set<std::uint8_t>>> tableLoads;
    std::optional<std::uint64_t> compared;
    std::optional<std::uint8_t> comparedRegister;
    std::optional<std::uint64_t> bound;
    std::set<std::uint8_t> boundCopies;
    const auto targetsFromOtherSegments = targets;
    const auto collectTargets = [&](const bool tolerant) {
        targets = targetsFromOtherSegments;
        decodedGaps.clear();
        decodedTo = 0;
        reserved.clear();
        starts.assign(seg.size(), false);
        tableLoads.clear();
        compared.reset();
        comparedRegister.reset();
        bound.reset();
        boundCopies.clear();
        deadNops.clear();
        nopRun.reset();
        afterExit = false;
        MakeInstructionScanner({}, codeRanges, tolerant)->VisitCodeSection(seg, 0, seg.size(), [&](const InstructionMatch& match) {
        const auto at = static_cast<std::size_t>(match.Offset);
        if (at > decodedTo) decodeEveryOffset(decodedTo);
        const auto info = decoder.DecodeInstruction(seg.data() + at, match.Length);
        addTarget(at, info);
        starts[at] = true;
        const bool above = info.FlowKind == ControlFlowKind::ConditionalBranch && (info.IsTwoByteOpcode ? (info.Opcode == 0x87 || info.Opcode == 0x83) : (info.Opcode == 0x77 || info.Opcode == 0x73));
        if (above && compared && at == decodedTo) {
            bound = *compared + ((info.Opcode & 0xf) == 7 ? 1 : 0);
            boundCopies = {*comparedRegister};
        } else if (info.FlowKind != ControlFlowKind::Sequential || at != decodedTo) {
            bound.reset();
            boundCopies.clear();
        }
        if (info.HasRipRelativeDisp && !info.IsTwoByteOpcode && info.Opcode == 0x8d && info.SegmentPrefix == 0 && info.RipRelativeDispOffset + 4 <= info.Length) {
            std::int32_t displacement = 0;
            std::memcpy(&displacement, seg.data() + at + info.RipRelativeDispOffset, sizeof(displacement));
            tableLoads.emplace_back(at, ph.MappedAddress + at + info.Length + static_cast<std::uint64_t>(static_cast<std::int64_t>(displacement)), bound, boundCopies);
        }
        if (bound && info.FlowKind == ControlFlowKind::Sequential) retarget(boundCopies, at, info);
        compared.reset();
        comparedRegister.reset();
        const bool word = legacyPp(seg.data() + at, Insn{at, info.Length, info}) == 1;
        const bool register7 = info.HasModRm && (info.ModRmByte >> 6) == 3 && ((info.ModRmByte >> 3) & 7) == 7;
        const auto immediate = [&](const std::size_t bytes) {
            std::uint64_t value = 0;
            for (std::size_t index = 0; index < bytes; ++index) value |= static_cast<std::uint64_t>(seg[at + info.Length - bytes + index]) << (8 * index);
            return value;
        };
        if (!info.IsTwoByteOpcode && info.FlowKind == ControlFlowKind::Sequential) {
            if (info.Opcode == 0x3c || (info.Opcode == 0x80 && register7) || (info.Opcode == 0x83 && register7 && seg[at + info.Length - 1] < 0x80)) compared = immediate(1);
            else if (info.Opcode == 0x3d || (info.Opcode == 0x81 && register7)) compared = immediate(word ? 2 : 4);
            if (compared && info.Opcode == 0x80 && info.RexPrefix == 0 && (info.ModRmByte & 7) >= 4) compared.reset();
            if (compared) comparedRegister = info.HasModRm ? static_cast<std::uint8_t>((info.ModRmByte & 7) | ((info.RexPrefix & 1) << 3)) : std::uint8_t{0};
        }
        if (compared && *compared >= 4096) compared.reset();
        if (info.SegmentPrefix == 0x64 && info.Length < kJumpBytes) {
            auto end = at + info.Length;
            while (end - at < kJumpBytes && end < seg.size()) {
                try {
                    end += decoder.DecodeInstruction(seg.data() + end, seg.size() - end).Length;
                } catch (const CodegenException&) {
                    end = std::min(seg.size(), at + kJumpBytes);
                }
            }
            reserved.emplace_back(at, end);
        }
        const bool nop = at == decodedTo && info.FlowKind == ControlFlowKind::Sequential && info.SegmentPrefix != 0x64 && info.SegmentPrefix != 0x65 && ((!info.IsTwoByteOpcode && info.Opcode == 0x90 && (info.RexPrefix & 1) == 0 && seg[at + info.OpcodeOffset] == 0x90) || (info.IsTwoByteOpcode && info.Opcode == 0x1f && ((info.ModRmByte >> 3) & 7) == 0));
        if (nopRun && !nop) {
            if (decodedTo - *nopRun >= kJumpBytes) deadNops.emplace_back(*nopRun, decodedTo);
            nopRun.reset();
        }
        if (nop && afterExit && !nopRun) nopRun = at;
        afterExit = nopRun.has_value() || info.FlowKind == ControlFlowKind::Return || info.FlowKind == ControlFlowKind::UnconditionalJump || info.FlowKind == ControlFlowKind::IndirectJump || info.FlowKind == ControlFlowKind::Trap;
        decodedTo = at + match.Length;
        });
        if (nopRun && decodedTo - *nopRun >= kJumpBytes) deadNops.emplace_back(*nopRun, decodedTo);
        if (decodedTo < seg.size()) decodeEveryOffset(decodedTo);
        for (const auto& range : dataRanges) decodeEveryOffset(static_cast<std::size_t>(range.Begin));
    };
    try {
        collectTargets(false);
    } catch (const CodegenException& error) {
        if (static_cast<std::size_t>(error.FailureOffset) + 15 <= seg.size()) throw;
        collectTargets(true);
    }
    const auto feedsTable = [&](const std::size_t at, std::set<std::uint8_t>& copies) {
        const auto lea = decoder.DecodeInstruction(seg.data() + at, seg.size() - at);
        const auto loaded = static_cast<std::uint8_t>(((lea.ModRmByte >> 3) & 7) | ((lea.RexPrefix & 4) << 1));
        auto next = at + lea.Length;
        for (std::size_t step = 0; step < 16 && next < seg.size(); ++step) {
            DecodedInstructionInfo info;
            try {
                info = decoder.DecodeInstruction(seg.data() + next, seg.size() - next);
            } catch (const CodegenException&) {
                return false;
            }
            if (!info.IsTwoByteOpcode && info.Opcode == 0x63 && (info.RexPrefix & 8) != 0 && info.HasModRm && (info.ModRmByte >> 6) != 3 && (info.ModRmByte & 7) == 4) {
                const auto sib = seg[next + info.ModRmOffset + 1];
                if ((sib >> 6) == 2 && static_cast<std::uint8_t>((sib & 7) | ((info.RexPrefix & 1) << 3)) == loaded) {
                    if (copies.count(static_cast<std::uint8_t>(((sib >> 3) & 7) | ((info.RexPrefix & 2) << 2))) == 0) copies.clear();
                    return true;
                }
            }
            if (info.FlowKind != ControlFlowKind::Sequential && info.FlowKind != ControlFlowKind::ConditionalBranch) return false;
            retarget(copies, next, info);
            next += info.Length;
        }
        return false;
    };
    std::map<std::pair<std::size_t, std::size_t>, bool> partsReturning;
    const auto returnsInto = [&](const std::size_t part, const std::size_t function) {
        const std::pair key{part, function};
        if (const auto known = partsReturning.find(key); known != partsReturning.end()) return known->second;
        const auto bounds = [&](const std::size_t begin) {
            const auto found = std::lower_bound(owners.begin(), owners.end(), std::pair{begin, std::size_t{0}});
            return found != owners.end() && found->first == begin ? found->second : begin;
        };
        const auto partEnd = bounds(part);
        const auto functionEnd = bounds(function);
        bool returns = false;
        for (auto at = part; at < partEnd && !returns && at < seg.size();) {
            if (!starts[at]) {
                ++at;
                continue;
            }
            const auto info = decoder.DecodeInstruction(seg.data() + at, seg.size() - at);
            at += info.Length;
            if (!info.HasBranchTarget || info.HasRipRelativeDisp || info.FlowKind == ControlFlowKind::Call) continue;
            const auto target = static_cast<std::int64_t>(at) + info.BranchDisp;
            returns = target >= static_cast<std::int64_t>(function) && target < static_cast<std::int64_t>(functionEnd);
        }
        partsReturning.emplace(key, returns);
        return returns;
    };
    std::vector<Domain::ProgramHeader> tableHolders = codeSegments;
    tableHolders.insert(tableHolders.end(), tableSegments.begin(), tableSegments.end());
    for (auto [at, table, count, copies] : tableLoads) {
        if (!feedsTable(at, copies)) continue;
        if (copies.empty()) count.reset();
        const auto holder = std::find_if(tableHolders.begin(), tableHolders.end(), [&](const Domain::ProgramHeader& header) {
            return table >= header.MappedAddress && table - header.MappedAddress < header.FileSize && header.Offset <= fileBytes.size() && header.FileSize <= fileBytes.size() - header.Offset;
        });
        if (holder == tableHolders.end()) continue;
        const auto from = static_cast<std::size_t>(holder->Offset + (table - holder->MappedAddress));
        const auto available = static_cast<std::size_t>(holder->Offset + holder->FileSize) - from;
        for (std::size_t entry = 0; entry < count.value_or(4096) && (entry + 1) * 4 <= available; ++entry) {
            std::int32_t relative = 0;
            std::memcpy(&relative, fileBytes.data() + from + entry * 4, sizeof(relative));
            const auto target = static_cast<std::int64_t>(table) + relative - static_cast<std::int64_t>(ph.MappedAddress);
            if (target < 0 || static_cast<std::size_t>(target) >= seg.size() || !starts[static_cast<std::size_t>(target)] || !inFunction(static_cast<std::size_t>(target))) break;
            const auto into = owner(static_cast<std::size_t>(target));
            if (into == owner(at) || into == static_cast<std::size_t>(target)) continue;
            targets.insert(static_cast<std::size_t>(target));
            foreignTargets.insert(static_cast<std::size_t>(target));
            if (!count && !returnsInto(into, owner(at))) break;
        }
    }
    std::vector<Domain::ProgramHeader> allTableHolders = tableHolders;
    if (storeGuards != nullptr) {
        for (const auto& header : storeGuards->TableSegments) {
            if (std::none_of(allTableHolders.begin(), allTableHolders.end(), [&](const Domain::ProgramHeader& other) {
                return other.MappedAddress == header.MappedAddress && other.Offset == header.Offset && other.FileSize == header.FileSize;
            })) allTableHolders.push_back(header);
        }
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> functionSpans;
    functionSpans.reserve(functions.size());
    for (const auto& function : functions) functionSpans.emplace_back(function.Begin, function.End);
    std::sort(functionSpans.begin(), functionSpans.end());
    const auto tailCallTarget = [&](const std::int64_t target) {
        const auto address = static_cast<std::uint64_t>(static_cast<std::int64_t>(ph.MappedAddress) + target);
        auto span = std::upper_bound(functionSpans.begin(), functionSpans.end(), std::pair{address, std::numeric_limits<std::uint64_t>::max()});
        if (span == functionSpans.begin()) return true;
        --span;
        return address == span->first || address >= span->second;
    };
    const auto dataStart = [&](const std::size_t begin, const std::size_t end) {
        const auto table = std::upper_bound(dataRanges.begin(), dataRanges.end(), begin, byEnd);
        return table == dataRanges.end() || table->Begin >= end ? end : static_cast<std::size_t>(std::max<std::uint64_t>(table->Begin, begin));
    };
    struct ExistingTaken {
        std::size_t Begin;
        std::size_t End;
        std::size_t SiteIndex;
    };
    struct SwallowedAt {
        std::size_t Site;
        std::size_t BodyOffset;
    };
    std::vector<std::pair<std::size_t, std::size_t>> taken;
    std::vector<std::pair<std::size_t, std::size_t>> newTaken;
    std::vector<ExistingTaken> existingTaken;
    std::set<std::size_t> editedExistingSites;
    for (std::size_t index = 0; index < existing.size(); ++index) {
        const auto& site = existing[index];
        if (site.Address < ph.MappedAddress || site.Address - ph.MappedAddress >= segSize) continue;
        const auto at = static_cast<std::size_t>(site.Address - ph.MappedAddress);
        const auto end = at + site.Length;
        taken.emplace_back(at, end);
        existingTaken.push_back({at, end, index});
    }
    const auto overlapsExisting = [&](const std::size_t begin, const std::size_t end) {
        const auto overlaps = [&](const auto& range) { return begin < range.second && range.first < end; };
        return std::any_of(taken.begin(), taken.end(), overlaps) || std::any_of(reserved.begin(), reserved.end(), overlaps);
    };
    const auto swallowedByExisting = [&](const std::size_t begin, const std::size_t end) -> std::optional<SwallowedAt> {
        std::size_t first = 0;
        std::size_t last = 0;
        bool hasRange = false;
        std::vector<std::size_t> matchingIndices;
        for (const auto& candidate : existingTaken) {
            if (begin >= candidate.End || candidate.Begin >= end) continue;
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
        const auto overlapsOther = [&](const auto& range) {
            return begin < range.second && range.first < end && !(range.first == first && range.second == last);
        };
        if (std::any_of(newTaken.begin(), newTaken.end(), overlapsOther) || std::any_of(reserved.begin(), reserved.end(), [&](const auto& range) { return begin < range.second && range.first < end; })) return std::nullopt;
        std::sort(matchingIndices.begin(), matchingIndices.end());
        const auto index = matchingIndices.front();
        if (editedExistingSites.contains(index)) return std::nullopt;
        const auto& site = existing[index];
        if (site.JoinBack != 0 || site.Length < kJumpBytes || site.OriginalBytes.size() != site.Length || site.Body.size() < kJumpBytes || site.ReturnBranchOffset > site.Body.size() - kJumpBytes || site.Body[site.ReturnBranchOffset] != kJumpBack[0]) return std::nullopt;
        const auto tail = last - begin;
        if (site.ReturnBranchOffset < tail || !std::equal(seg.begin() + static_cast<std::ptrdiff_t>(begin), seg.begin() + static_cast<std::ptrdiff_t>(last), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset - tail))) return std::nullopt;
        if (!std::equal(site.OriginalBytes.begin(), site.OriginalBytes.end(), seg.begin() + static_cast<std::ptrdiff_t>(first))) return std::nullopt;
        return SwallowedAt{index, site.ReturnBranchOffset - tail};
    };
    const auto targetInside = [&](const std::size_t begin, const std::size_t end) {
        const auto hit = targets.upper_bound(begin);
        return hit != targets.end() && *hit < end;
    };
    std::vector<std::pair<std::size_t, std::size_t>> padding;
    {
        std::size_t gap = 0;
        const auto collect = [&](const std::size_t from, const std::size_t to) {
            for (auto at = from; at < to;) {
                if (seg[at] != 0xcc) { ++at; continue; }
                auto end = at;
                while (end < to && seg[end] == 0xcc) ++end;
                if (end - at >= kJumpBytes && dataStart(at, end) == end) padding.emplace_back(at, end);
                at = end;
            }
        };
        for (const auto& range : functionRanges) {
            collect(gap, static_cast<std::size_t>(range.Begin));
            gap = static_cast<std::size_t>(range.End);
        }
        collect(gap, seg.size());
    }
    const auto stubKeepsRsp = [&](const TrampolineSite& site) { return StubKeepsRedZone(site); };
    const auto addSite = [&](const std::size_t begin, const std::size_t end, std::vector<std::uint8_t> code, std::vector<StubRelocation> relocations = {}) {
        TrampolineSite site;
        site.Relocations = std::move(relocations);
        site.Offset = ph.Offset + begin;
        site.Address = ph.MappedAddress + begin;
        site.Length = end - begin;
        site.OriginalBytes.assign(seg.begin() + static_cast<std::ptrdiff_t>(begin), seg.begin() + static_cast<std::ptrdiff_t>(end));
        site.ReturnBranchOffset = code.size();
        code.insert(code.end(), std::begin(kJumpBack), std::end(kJumpBack));
        site.Body = std::move(code);
        taken.emplace_back(begin, end);
        newTaken.emplace_back(begin, end);
        sites.push_back(std::move(site));
    };
    for (const auto& function : functions) {
        if (function.Begin < ph.MappedAddress || function.End <= function.Begin || function.End - ph.MappedAddress > segSize) continue;
        const auto start = static_cast<std::size_t>(function.Begin - ph.MappedAddress);
        const auto fdeEnd = static_cast<std::size_t>(function.End - ph.MappedAddress);
        const auto limit = dataStart(start, fdeEnd);
        ++report.Functions;
        std::vector<Insn> body;
        const auto liveSpans = [&]() -> std::optional<std::vector<RedZoneFunction>> {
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
                const auto* code = seg.data() + insn.Offset;
                const auto flow = insn.Info.FlowKind;
                if (flow == ControlFlowKind::Call || flow == ControlFlowKind::IndirectCall || flow == ControlFlowKind::IndirectJump) return std::nullopt;
                const auto lead = code[insn.Info.OpcodeOffset];
                if (pushesOrPops(code, insn) || rspAdjustment(code, insn) || (!insn.Info.IsTwoByteOpcode && (lead == 0xc8 || lead == 0xc9))) return std::nullopt;
                const auto use = memoryUse(code, insn);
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
                        const auto found = std::lower_bound(body.begin(), body.end(), static_cast<std::size_t>(target), [](const Insn& item, const std::size_t value) { return item.Offset < value; });
                        if (found == body.end() || found->Offset != static_cast<std::size_t>(target)) return std::nullopt;
                        predecessors[static_cast<std::size_t>(found - body.begin())].push_back(k);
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
                const auto first = ph.MappedAddress + body[k].Offset;
                const auto last = first + body[k].Length;
                if (!spans.empty() && spans.back().End == first) spans.back().End = last;
                else spans.push_back({first, last});
            }
            if (static_cast<std::size_t>(end) < limit) {
                if (!spans.empty() && spans.back().End == ph.MappedAddress + static_cast<std::uint64_t>(end)) spans.back().End = ph.MappedAddress + limit;
                else spans.push_back({ph.MappedAddress + static_cast<std::uint64_t>(end), ph.MappedAddress + limit});
            }
            return spans;
        };
        const auto skip = [&](const char* reason, const char* first = nullptr, const bool decoded = true) {
            ++report.Skipped[reason];
            RedZoneUnframed unframed{function.Begin, function.End, reason, first != nullptr ? first : "", std::nullopt};
            if (decoded) unframed.Live = liveSpans();
            report.Unframed.push_back(std::move(unframed));
        };

        const std::vector<std::uint8_t> code(seg.begin() + static_cast<std::ptrdiff_t>(start), seg.begin() + static_cast<std::ptrdiff_t>(limit));
        std::vector<InstructionMatch> matches;
        try {
            matches = scanner->ScanCodeSection(code, 0, code.size());
        } catch (const CodegenException& error) {
            if (limit != segSize || start + static_cast<std::size_t>(error.FailureOffset) + 15 <= seg.size()) throw;
            skip("instruction crosses the segment end", nullptr, false);
            continue;
        }
        const auto int3 = [&](const auto& match) { return code[match.Offset] == 0xcc && match.Length == 1; };
        for (std::size_t m = 0; m < matches.size(); ++m) {
            if (int3(matches[m]) && std::all_of(matches.begin() + static_cast<std::ptrdiff_t>(m), matches.end(), int3)) break;
            body.push_back({start + static_cast<std::size_t>(matches[m].Offset), matches[m].Length, decoder.DecodeInstruction(code.data() + matches[m].Offset, matches[m].Length)});
        }
        const auto at = [&](const std::size_t k) { return seg.data() + body[k].Offset; };
        if (body.empty()) continue;
        const bool tooShort = body.size() < 3;
        const bool rbpPrologue = !tooShort && body[0].Length == 1 && at(0)[0] == 0x55 && body[1].Length == 3 && std::memcmp(at(1), "\x48\x89\xe5", 3) == 0;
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
                    return at(k)[body[k].Info.OpcodeOffset] == 0xc9 || poppedRegister(at(k), body[k]).has_value() || memoryUse(at(k), body[k]).RegisterRsp;
                };
                const auto leavesFunction = [&](const std::size_t k) {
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
                    if (q >= body.size() || !leavesFunction(q)) { rbpAllocation = 0; break; }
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
        std::set<std::size_t> frees;
        if (allocation > 0)
            for (std::size_t k = p; k < body.size(); ++k)
                if (body[k].Info.FlowKind == ControlFlowKind::Return)
                    if (const auto q = popsBefore(k); q && *q > p && rspAdjustment(at(*q - 1), body[*q - 1]) == allocation) frees.insert(*q - 1);

        enum class Outcome { NotRedZoneLeaf, Skipped, Framed };
        const auto attempt = [&](const bool callMode, const char*& reasonOut, bool& isLeafOut) -> Outcome {
            bool leaf = true;
            bool redZone = false;
            bool called = false;
            bool redZoneBeforeCall = false;
            std::int64_t frameBeforeCall = static_cast<std::int64_t>(8 * pushed.size());
            const char* reason = nullptr;
            std::vector<ExitSite> exits;
            std::map<std::size_t, std::pair<std::size_t, std::vector<std::uint8_t>>> moves;
            std::vector<std::size_t> stubbed;
            std::vector<std::size_t> stackMoves;
            std::vector<RedZoneSiteEdit> siteEdits;
            std::set<std::size_t> editedInAttempt;
            const auto functionEnd = limit;
            std::int64_t depth = 0;
            bool wholeRedZone = rbpPrologue;
            for (std::size_t k = p; k < body.size(); ++k) {
                const auto use = memoryUse(at(k), body[k]);
                if (!use.RspBased) continue;
                if (use.RspDisp < 0) depth = std::max(depth, -use.RspDisp);
                if (use.Indexed || (use.Address && use.RspDisp < 0)) wholeRedZone = true;
            }
            const auto shift = wholeRedZone ? kRedZoneBytes : std::min(kRedZoneBytes, (depth + kStackAlignment - 1) / kStackAlignment * kStackAlignment);
            const auto operandShift = callMode ? shift + 8 : shift;
            for (std::size_t k = p; k < body.size(); ++k) {
                const auto& insn = body[k];
                const auto* code = at(k);
                const auto flow = insn.Info.FlowKind;
                if (flow == ControlFlowKind::Call || flow == ControlFlowKind::IndirectCall) { leaf = false; called = true; continue; }
                if (frees.contains(k)) continue;
                const auto use = memoryUse(code, insn);
                if (use.RbpBased && rbpPrologue && use.RbpDisp < -static_cast<std::int64_t>(8 * pushed.size()) - rbpAllocation) redZone = true;
                if (use.RspBased && use.RspDisp < 0) redZone = true;
                if (!called) {
                    if (insn.Length == 4 && code[0] == 0x48 && code[1] == 0x83 && code[2] == 0xe4) frameBeforeCall = std::numeric_limits<std::int64_t>::max() / 2;
                    else if (const auto adjustment = rspAdjustment(code, insn)) { if (*adjustment < 0) frameBeforeCall += -*adjustment; }
                    else if (!use.Indexed && !use.RbpIndexed && !(!insn.Info.IsTwoByteOpcode && insn.Info.Opcode == 0x8d) && ((use.RbpBased && rbpPrologue && use.RbpDisp < -frameBeforeCall) || (use.RspBased && use.RspDisp < 0))) {
                        redZoneBeforeCall = true;
                    }
                }
                if (reason != nullptr) continue;
                if (code[insn.Info.OpcodeOffset] == 0xc9 || code[insn.Info.OpcodeOffset] == 0xc8) { reason = "leave or enter"; continue; }
                if (!rbpPrologue && pushed.empty() && allocation == 0 && pushesOrPops(code, insn)) { reason = "push or pop in a leaf without pushes"; continue; }
                if (!rbpPrologue && pushesOrPops(code, insn)) stackMoves.push_back(k);
                if (rbpPrologue) {
                    if (use.UsesRsp) { reason = "other use of rsp"; continue; }
                } else {
                    if (use.RegisterRsp) { reason = "other use of rsp"; continue; }
                    if (use.RspBased) {
                        if (code[insn.Info.OpcodeOffset] == 0x62) { reason = "rsp operand that cannot move with rsp"; continue; }
                        if (overlapsExisting(insn.Offset, insn.Offset + insn.Length)) {
                            const auto swallowed = swallowedByExisting(insn.Offset, insn.Offset + insn.Length);
                            if (!swallowed) { reason = "overlaps another stub"; continue; }
                            if (auto moved = movedDisplacement(use, operandShift)) {
                                siteEdits.push_back({swallowed->Site, swallowed->BodyOffset + use.DispOffset, std::move(*moved), 0});
                                editedInAttempt.insert(swallowed->Site);
                                continue;
                            }
                            if (auto widened = withDisplacement(code, insn, use, use.RspDisp + operandShift);
                                widened && insn.Info.FlowKind == ControlFlowKind::Sequential) {
                                RedZoneSiteEdit edit{swallowed->Site, swallowed->BodyOffset, std::move(*widened), insn.Length};
                                if (fitsBeforeStubLiterals(existing[swallowed->Site], edit)) {
                                    siteEdits.push_back(std::move(edit));
                                    editedInAttempt.insert(swallowed->Site);
                                    continue;
                                }
                            }
                            reason = "rsp operand in another stub that cannot move";
                            continue;
                        }
                        if (auto moved = movedDisplacement(use, operandShift)) {
                            if (segmentAccess(insn.Info)) { reason = "overlaps an FS/GS memory access"; continue; }
                            moves.emplace(k, std::pair{insn.Offset + use.DispOffset, std::move(*moved)});
                        } else stubbed.push_back(k);
                    }
                }
                if (flow == ControlFlowKind::IndirectJump) { reason = "indirect jump"; continue; }
                bool tailJump = false;
                if ((flow == ControlFlowKind::UnconditionalJump || flow == ControlFlowKind::ConditionalBranch) && insn.Info.HasBranchTarget) {
                    const auto target = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
                    const bool leaves = target < static_cast<std::int64_t>(start) || target >= static_cast<std::int64_t>(functionEnd);
                    tailJump = leaves && flow == ControlFlowKind::UnconditionalJump && !insn.Info.HasRipRelativeDisp && !insn.Info.TruncatesBranchTarget && !insn.Info.IsTwoByteOpcode && (insn.Info.Opcode == 0xe9 || insn.Info.Opcode == 0xeb);
                    if ((callMode || !tailJump) && (insn.Info.HasRipRelativeDisp || leaves)) { reason = "branch leaves the function"; continue; }
                }
                if (flow == ControlFlowKind::Return && (insn.Length != 1 || code[0] != 0xc3)) { reason = "ret with an immediate"; continue; }
                if (!callMode && (flow == ControlFlowKind::Return || tailJump)) {
                    const auto pops = popsBefore(k);
                    if (!pops) { reason = "exit does not pop the prologue's registers"; continue; }
                    auto q = *pops;
                    if (allocation > 0) {
                        if (q == p || !frees.contains(q - 1)) { reason = "exit does not free the prologue's allocation"; continue; }
                        --q;
                    }
                    ExitSite exit{q, q, body[q].Offset, body[q].Offset, insn.Offset + insn.Length, {}};
                    if (tailJump) {
                        exit.TailJump = static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp;
                        exit.TailJumpLength = insn.Length;
                    }
                    while (exit.End - exit.Begin < kJumpBytes && exit.First > p) {
                        const auto j = exit.First - 1;
                        const auto& prior = body[j];
                        if (prior.Offset + prior.Length != exit.Begin || frees.contains(j) || pushesOrPops(at(j), prior)) break;
                        if (prior.Info.FlowKind != ControlFlowKind::Sequential && prior.Info.FlowKind != ControlFlowKind::ConditionalBranch) break;
                        std::vector<std::uint8_t> bytes;
                        std::vector<StubRelocation> relocations;
                        if (!carry(at(j), prior, operandShift, 0, bytes, relocations)) break;
                        for (auto& relocation : exit.Relocations) {
                            relocation.DisplacementOffset += bytes.size();
                            relocation.InstructionEnd += bytes.size();
                        }
                        exit.Relocations.insert(exit.Relocations.begin(), relocations.begin(), relocations.end());
                        exit.Lead.insert(exit.Lead.begin(), bytes.begin(), bytes.end());
                        if (memoryUse(at(j), prior).RspBased) ++exit.Operands;
                        exit.Begin = prior.Offset;
                        exit.First = j;
                    }
                    if (exit.End - exit.Begin < kJumpBytes) { reason = "exit shorter than a jump"; continue; }
                    if (targetInside(exit.Begin, exit.End)) { reason = exit.First == exit.Tail ? "branch into an exit" : "branch into the instructions before a short exit"; continue; }
                    exits.push_back(std::move(exit));
                }
            }
            isLeafOut = leaf;
            if (!redZone || (!leaf && !redZoneBeforeCall)) return Outcome::NotRedZoneLeaf;
            if (!leaf && !rbpPrologue) {
                reasonOut = "function with calls keeps values below rsp without a frame pointer";
                return Outcome::Skipped;
            }
            if (reason == nullptr && limit != fdeEnd) reason = "data inside the function";
            const auto prologueEnd = p > 0 ? body[p - 1].Offset + body[p - 1].Length : start;
            if (reason == nullptr && std::any_of(stackMoves.begin(), stackMoves.end(), [&](const std::size_t k) { return std::none_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return exit.Begin <= body[k].Offset && body[k].Offset < exit.End; }); })) reason = "push or pop inside the body";
            auto entryEnd = prologueEnd;
            auto entryLast = p;
            std::vector<std::uint8_t> entryTail;
            std::vector<StubRelocation> entryRelocations;
            std::size_t entryOperands = 0;
            while (entryEnd - start < kJumpBytes && entryLast < body.size()) {
                const auto& covered = body[entryLast];
                if (covered.Offset != entryEnd || frees.contains(entryLast) || pushesOrPops(at(entryLast), covered)) break;
                if (covered.Info.FlowKind != ControlFlowKind::Sequential && covered.Info.FlowKind != ControlFlowKind::ConditionalBranch) break;
                if (std::any_of(exits.begin(), exits.end(), [&](const ExitSite& exit) { return covered.Offset < exit.End && exit.Begin < covered.Offset + covered.Length; })) break;
                if (!carry(at(entryLast), covered, operandShift, start, entryTail, entryRelocations)) break;
                if (memoryUse(at(entryLast), covered).RspBased) ++entryOperands;
                entryEnd += covered.Length;
                ++entryLast;
                if (covered.Info.FlowKind != ControlFlowKind::Sequential) break;
            }
            if (reason == nullptr && entryEnd - start < kJumpBytes) reason = "prologue shorter than a jump";
            if (reason == nullptr && targetInside(start, entryEnd)) reason = entryEnd == prologueEnd ? "branch into the prologue" : "branch into the instructions after a short prologue";
            if (reason == nullptr && entryEnd != prologueEnd && std::any_of(body.begin(), body.end(), [&](const Insn& insn) { return insn.Info.HasBranchTarget && insn.Info.FlowKind != ControlFlowKind::Call && static_cast<std::int64_t>(insn.Offset + insn.Length) + insn.Info.BranchDisp == static_cast<std::int64_t>(start); })) reason = "branch to the start of a widened prologue";
            if (reason == nullptr) {
                const auto foreign = foreignTargets.upper_bound(start);
                if (foreign != foreignTargets.end() && *foreign < fdeEnd) reason = "branch from another function into the body";
            }
            if (reason == nullptr && exits.empty() && !callMode) reason = "no ret exit";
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
                const auto grow = [&](const bool ripRelative) {
                    OperandStub stub{k, k, body[k].Offset, body[k].Offset, {}};
                    while (stub.Last < body.size() && stub.End - stub.Begin < kJumpBytes) {
                        const auto& covered = body[stub.Last];
                        if (covered.Offset != stub.End || covered.Info.FlowKind != ControlFlowKind::Sequential || (covered.Info.HasRipRelativeDisp && !ripRelative) || frees.contains(stub.Last) || segmentAccess(covered.Info)) break;
                        const auto use = memoryUse(at(stub.Last), covered);
                        const auto bytes = use.RspBased ? withDisplacement(at(stub.Last), covered, use, use.RspDisp + operandShift) : std::vector<std::uint8_t>(at(stub.Last), at(stub.Last) + covered.Length);
                        if (!bytes) break;
                        stub.Body.insert(stub.Body.end(), bytes->begin(), bytes->end());
                        if (use.RspBased) ++stub.Operands;
                        stub.End += covered.Length;
                        ++stub.Last;
                    }
                    while (stub.End - stub.Begin < kJumpBytes && stub.First > p) {
                        const auto j = stub.First - 1;
                        const auto& prior = body[j];
                        if (prior.Offset + prior.Length != stub.Begin || prior.Info.FlowKind != ControlFlowKind::Sequential || (prior.Info.HasRipRelativeDisp && !ripRelative) || frees.contains(j) || segmentAccess(prior.Info)) break;
                        const auto use = memoryUse(at(j), prior);
                        const auto bytes = use.RspBased ? withDisplacement(at(j), prior, use, use.RspDisp + operandShift) : std::vector<std::uint8_t>(at(j), at(j) + prior.Length);
                        if (!bytes) break;
                        stub.Body.insert(stub.Body.begin(), bytes->begin(), bytes->end());
                        if (use.RspBased) ++stub.Operands;
                        stub.Begin = prior.Offset;
                        stub.First = j;
                    }
                    return stub;
                };
                const auto fits = [&](const OperandStub& stub) {
                    return stub.First <= k && stub.Last > k && stub.End - stub.Begin >= kJumpBytes && !targetInside(stub.Begin, stub.End) && !overlapsSite(stub.Begin, stub.End) && !overlapsExisting(stub.Begin, stub.End);
                };
                auto stub = grow(false);
                if (!fits(stub)) stub = grow(true);
                if (!fits(stub)) {
                    reason = "rsp operand that cannot move and has no room for a stub";
                    continue;
                }
                std::size_t position = 0;
                for (auto j = stub.First; j < stub.Last; ++j) {
                    const auto& part = body[j];
                    const auto use = memoryUse(at(j), part);
                    const auto length = use.RspBased ? withDisplacement(at(j), part, use, use.RspDisp + operandShift)->size() : part.Length;
                    if (part.Info.HasRipRelativeDisp) {
                        std::int32_t displacement = 0;
                        std::memcpy(&displacement, at(j) + part.Info.RipRelativeDispOffset, sizeof(displacement));
                        const auto target = static_cast<std::int64_t>(part.Offset + part.Length) + displacement;
                        stub.Relocations.push_back({position + part.Info.RipRelativeDispOffset, position + length, target - static_cast<std::int64_t>(stub.Begin), part.Info.AddressSize32});
                    }
                    position += length;
                }
                stubs.push_back(std::move(stub));
            }
            if (reason != nullptr) { reasonOut = reason; return Outcome::Skipped; }
            for (const auto& stub : stubs)
                for (auto k = stub.First; k < stub.Last; ++k) moves.erase(k);

            const auto original = [&](const std::size_t begin, const std::size_t end) { return std::vector<std::uint8_t>(seg.begin() + static_cast<std::ptrdiff_t>(begin), seg.begin() + static_cast<std::ptrdiff_t>(end)); };
            auto entry = original(start, prologueEnd);
            const auto lower = lowerRsp(shift);
            entry.insert(entry.end(), lower.begin(), lower.end());
            if (callMode) {
                const auto raise = raiseRsp(shift);
                const auto skipped = static_cast<std::uint8_t>(raise.size() + 1);
                entry.insert(entry.end(), {0xe8, skipped, 0, 0, 0});
                entry.insert(entry.end(), raise.begin(), raise.end());
                entry.push_back(0xc3);
            }
            shiftRelocations(entryRelocations, entry.size());
            entry.insert(entry.end(), entryTail.begin(), entryTail.end());
            addSite(start, entryEnd, std::move(entry), std::move(entryRelocations));
            for (auto& exit : exits) {
                auto code = std::move(exit.Lead);
                auto relocations = std::move(exit.Relocations);
                for (auto& relocation : relocations) relocation.SiteTarget -= static_cast<std::int64_t>(exit.Begin);
                const auto raise = raiseRsp(shift);
                code.insert(code.end(), raise.begin(), raise.end());
                if (exit.TailJump) {
                    const auto jumpBegin = exit.End - exit.TailJumpLength;
                    const auto tail = original(exit.TailBegin, jumpBegin);
                    code.insert(code.end(), tail.begin(), tail.end());
                    relocations.push_back({code.size() + 1, code.size() + 5, *exit.TailJump - static_cast<std::int64_t>(exit.Begin), false});
                    code.insert(code.end(), {0xe9, 0, 0, 0, 0});
                } else {
                    const auto tail = original(exit.TailBegin, exit.End);
                    code.insert(code.end(), tail.begin(), tail.end());
                }
                addSite(exit.Begin, exit.End, std::move(code), std::move(relocations));
            }
            for (auto& stub : stubs) addSite(stub.Begin, stub.End, std::move(stub.Body), std::move(stub.Relocations));
            for (auto& [k, move] : moves) displacements.push_back({ph.Offset + move.first, std::move(move.second)});
            report.EditedStubs += siteEdits.size();
            for (auto& edit : siteEdits) report.SiteEdits.push_back(std::move(edit));
            editedExistingSites.insert(editedInAttempt.begin(), editedInAttempt.end());
            ++report.Framed;
            if (callMode) ++report.FramedByCall;
            if (!rbpPrologue) ++report.FramedWithoutFramePointer;
            if (!leaf) ++report.FramedWithCalls;
            report.Exits += exits.size();
            if (entryLast != p) ++report.WidenedPrologues;
            report.WidenedOperands += entryOperands;
            for (const auto& exit : exits) {
                if (exit.First != exit.Tail) ++report.WidenedExits;
                report.WidenedOperands += exit.Operands;
            }
            report.MovedOperands += moves.size();
            report.OperandStubs += stubs.size();
            for (const auto& stub : stubs) report.StubbedOperands += stub.Operands;

            return Outcome::Framed;
        };
        const auto startsInstruction = [&](const std::size_t offset) {
            const auto found = std::lower_bound(body.begin(), body.end(), offset, [](const Insn& insn, const std::size_t value) { return insn.Offset < value; });
            return found != body.end() && found->Offset == offset;
        };
        const auto tableTargets = [&](const std::size_t k) -> std::optional<std::vector<std::size_t>> {
            const auto& jump = body[k].Info;
            if (!legacyOneByte(at(k), body[k], 0xff) || (jump.ModRmByte >> 6) != 3 || ((jump.ModRmByte >> 3) & 7) != 4) return std::nullopt;
            const auto target = rmRegister(jump);
            const auto registerMove = [&](const std::size_t j, const bool narrow) -> std::optional<std::pair<std::uint8_t, std::uint8_t>> {
                const auto& info = body[j].Info;
                if (!info.HasModRm || (info.ModRmByte >> 6) != 3 || ((info.RexPrefix & 8) == 0 && !narrow)) return std::nullopt;
                if (legacyPp(at(j), body[j]) == 1) return std::nullopt;
                if (legacyOneByte(at(j), body[j], 0x89)) return std::pair{rmRegister(info), regRegister(info)};
                if (legacyOneByte(at(j), body[j], 0x8b)) return std::pair{regRegister(info), rmRegister(info)};
                if (narrow && info.IsTwoByteOpcode && (info.Opcode == 0xb6 || info.Opcode == 0xb7) && legacyPp(at(j), body[j]) == 0 && (info.RexPrefix != 0 || (info.ModRmByte & 7) < 4)) return std::pair{regRegister(info), rmRegister(info)};
                return std::nullopt;
            };
            std::set<std::uint8_t> added;
            const auto zeroExtendSource = [&](const std::uint8_t* code, const Insn& insn) -> std::optional<std::tuple<std::uint8_t, std::uint8_t, std::int64_t>> {
                const auto& info = insn.Info;
                if (!info.IsTwoByteOpcode || !info.HasModRm || (info.ModRmByte >> 6) != 3) return std::nullopt;
                if (legacyPp(code, insn) == 1) return std::nullopt;
                if (info.Opcode != 0xb6 && info.Opcode != 0xb7) return std::nullopt;
                if (info.Opcode == 0xb6 && info.RexPrefix == 0 && (info.ModRmByte & 7) >= 4) return std::nullopt;
                return std::tuple{regRegister(info), rmRegister(info), info.Opcode == 0xb6 ? std::int64_t{1} : std::int64_t{2}};
            };
            std::set<std::uint8_t> indices;
            std::map<std::uint8_t, std::int64_t> minCompareWidth;
            std::optional<std::uint8_t> base;
            std::optional<std::uint64_t> table;
            std::optional<std::uint64_t> count;
            for (std::size_t back = 1; back <= 24 && back <= k && !(table && count); ++back) {
                const auto j = k - back;
                const auto& insn = body[j];
                const auto& info = insn.Info;
                const auto* code = at(j);
                const bool wide = (info.RexPrefix & 8) != 0;
                const auto mod = static_cast<std::uint8_t>(info.ModRmByte >> 6);
                if (count && info.FlowKind != ControlFlowKind::Sequential) break;
                if (info.FlowKind == ControlFlowKind::ConditionalBranch) {
                    const bool above = info.IsTwoByteOpcode ? (info.Opcode == 0x87 || info.Opcode == 0x83) : (info.Opcode == 0x77 || info.Opcode == 0x73);
                    if (!base || !above || j == 0) return std::nullopt;
                    if (targets.contains(insn.Offset) || targetInside(insn.Offset + insn.Length - 1, body[k].Offset + 1)) return std::nullopt;
                    auto compared = comparedWithImmediate(at(j - 1), body[j - 1]);
                    if (compared && !indices.contains(compared->first) && j >= 2)
                        if (const auto moved = registerMove(j - 2, true); moved && indices.contains(moved->first) && moved->second == compared->first) {
                            indices.insert(moved->second);
                            if (const auto found = minCompareWidth.find(moved->first); found != minCompareWidth.end()) minCompareWidth[moved->second] = found->second;
                        }
                    const auto& cmpInfo = body[j - 1].Info;
                    const std::int64_t cmpWidth = (cmpInfo.RexPrefix & 8) != 0 ? 8 : ((cmpInfo.Opcode == 0x3c || cmpInfo.Opcode == 0x80) ? 1 : (legacyPp(at(j - 1), body[j - 1]) == 1 ? 2 : 4));
                    const auto neededWidth = compared && minCompareWidth.contains(compared->first) ? minCompareWidth[compared->first] : std::int64_t{4};
                    if (!compared || cmpWidth < neededWidth || !indices.contains(compared->first) || compared->second >= 4096) return std::nullopt;
                    count = compared->second + ((info.Opcode & 0xf) == 7 ? 1 : 0);
                    continue;
                }
                if (info.FlowKind != ControlFlowKind::Sequential) return std::nullopt;
                if (base && !count) {
                    const auto moved = registerMove(j, true);
                    const auto extended = zeroExtendSource(code, insn);
                    const bool alias = moved && indices.contains(moved->first);
                    const bool extAlias = extended && indices.contains(std::get<0>(*extended));
                    if (!alias && !extAlias && std::any_of(indices.begin(), indices.end(), [&](const std::uint8_t index) { return namesRegister(code, insn, index); })) return std::nullopt;
                    if (!info.HasModRm) {
                        const auto op = info.Opcode;
                        const bool benign = !info.IsTwoByteOpcode && ((op >= 0x50 && op <= 0x57) || op == 0x68 || op == 0x6a || (op == 0x90 && (info.RexPrefix & 1) == 0) || op == 0xa8 || op == 0xa9 || op == 0x3c || op == 0x3d || op == 0x24 || op == 0x25);
                        const bool popReg = !info.IsTwoByteOpcode && op >= 0x58 && op <= 0x5f;
                        const bool movImm = !info.IsTwoByteOpcode && op >= 0xb0 && op <= 0xbf;
                        if (popReg || movImm) {
                            const auto dst = static_cast<std::uint8_t>((op & 7) | ((info.RexPrefix & 1) << 3));
                            if (indices.contains(dst) || (!table && dst == *base)) return std::nullopt;
                            if (movImm && op <= 0xb7 && info.RexPrefix == 0 && (op & 7) >= 4) {
                                const auto low = static_cast<std::uint8_t>((op & 7) - 4);
                                if (indices.contains(low) || (!table && low == *base)) return std::nullopt;
                            }
                            continue;
                        }
                        if (!benign) return std::nullopt;
                        continue;
                    }
                }
                if (!info.HasModRm) {
                    if (!base) {
                        const auto op = info.Opcode;
                        const bool benign = !info.IsTwoByteOpcode && ((op >= 0x50 && op <= 0x57) || op == 0x68 || op == 0x6a || (op == 0x90 && (info.RexPrefix & 1) == 0) || op == 0xa8 || op == 0xa9 || op == 0x3c || op == 0x3d || op == 0x24 || op == 0x25);
                        if (!benign) return std::nullopt;
                    }
                    continue;
                }
                if (added.empty()) {
                    if (wide && mod == 3 && (legacyOneByte(code, insn, 0x01) || legacyOneByte(code, insn, 0x03))) {
                        const bool toRm = legacyOneByte(code, insn, 0x01);
                        if ((toRm ? rmRegister(info) : regRegister(info)) == target) added.insert(toRm ? regRegister(info) : rmRegister(info));
                    } else if (namesRegister(code, insn, target)) {
                        return std::nullopt;
                    }
                    continue;
                }
                if (!base) {
                    if (const auto moved = registerMove(j, false); moved && added.contains(moved->first)) {
                        if (moved->first == target) return std::nullopt;
                        added.erase(moved->first);
                        added.insert(moved->second);
                        continue;
                    }
                    if (wide && legacyOneByte(code, insn, 0x63) && (info.ModRmByte & 7) == 4 && (mod == 0 || (mod == 1 && code[info.ModRmOffset + 2] == 0))) {
                        const auto sib = code[info.ModRmOffset + 1];
                        const auto sibBase = static_cast<std::uint8_t>((sib & 7) | ((info.RexPrefix & 1) << 3));
                        const auto sibIndex = static_cast<std::uint8_t>(((sib >> 3) & 7) | ((info.RexPrefix & 2) << 2));
                        if ((sib >> 6) != 2 || sibIndex == kRegRsp || (mod == 0 && (sib & 7) == 5)) return std::nullopt;
                        const auto dst = regRegister(info);
                        if (!((dst == target && added.contains(sibBase)) || (sibBase == target && added.contains(dst)))) return std::nullopt;
                        base = sibBase;
                        indices.insert(sibIndex);
                    } else if (namesRegister(code, insn, target) || std::any_of(added.begin(), added.end(), [&](const std::uint8_t r) { return namesRegister(code, insn, r); })) {
                        return std::nullopt;
                    }
                    continue;
                }
                if (!count) {
                    if (const auto moved = registerMove(j, true); moved && indices.contains(moved->first)) {
                        const auto found = minCompareWidth.find(moved->first);
                        const auto width = found != minCompareWidth.end() ? std::optional<std::int64_t>{found->second} : std::nullopt;
                        indices.erase(moved->first);
                        if (found != minCompareWidth.end()) minCompareWidth.erase(found);
                        indices.insert(moved->second);
                        if (width) minCompareWidth[moved->second] = *width;
                    } else if (const auto extended = zeroExtendSource(code, insn); extended && indices.contains(std::get<0>(*extended))) {
                        const auto dst = std::get<0>(*extended);
                        const auto src = std::get<1>(*extended);
                        indices.erase(dst);
                        minCompareWidth.erase(dst);
                        indices.insert(src);
                        minCompareWidth[src] = std::get<2>(*extended);
                    }
                }
                if (!table && wide && mod == 0 && (info.ModRmByte & 7) == 5 && legacyOneByte(code, insn, 0x8d) && regRegister(info) == *base) {
                    if (targets.contains(insn.Offset) || targetInside(insn.Offset + insn.Length - 1, body[k].Offset + 1)) return std::nullopt;
                    std::int32_t displacement = 0;
                    std::memcpy(&displacement, code + info.ModRmOffset + 1, sizeof(displacement));
                    table = ph.MappedAddress + insn.Offset + insn.Length + static_cast<std::int64_t>(displacement);
                } else if (base && !table) {
                    const bool isPop = !info.IsTwoByteOpcode && !info.HasModRm && info.Opcode >= 0x58 && info.Opcode <= 0x5f
                        && static_cast<std::uint8_t>((info.Opcode & 7) | ((info.RexPrefix & 1) << 3)) == *base;
                    if (isPop) return std::nullopt;
                    if (namesRegister(code, insn, *base)) {
                        const bool cleanMovsxd = wide && legacyOneByte(code, insn, 0x63) && (info.ModRmByte & 7) == 4
                            && (code[info.ModRmOffset + 1] & 7) == (*base & 7) && ((info.RexPrefix & 1) << 3) == (*base & 8)
                            && regRegister(info) != *base;
                        const bool cleanAdd = wide && mod == 3
                            && ((legacyOneByte(code, insn, 0x01) && regRegister(info) == *base && rmRegister(info) != *base)
                                || (legacyOneByte(code, insn, 0x03) && rmRegister(info) == *base && regRegister(info) != *base));
                        const bool isCmp = !info.IsTwoByteOpcode
                            && (info.Opcode == 0x39 || info.Opcode == 0x3b || info.Opcode == 0x84 || info.Opcode == 0x85
                                || ((info.Opcode == 0x80 || info.Opcode == 0x81 || info.Opcode == 0x83) && ((info.ModRmByte >> 3) & 7) == 7));
                        if (!cleanMovsxd && !cleanAdd && !isCmp) return std::nullopt;
                    }
                }
            }
            if (!table && base && count && *base != 0 && *base != 1 && *base != 2 && *base != kRegRsp && *base != 6 && *base != 7) {
                const auto foreign = foreignTargets.upper_bound(start);
                if (foreign != foreignTargets.end() && *foreign < fdeEnd) return std::nullopt;
                std::optional<std::size_t> definition;
                for (std::size_t j = 0; j < body.size(); ++j) {
                    const auto& info = body[j].Info;
                    const bool lea = (info.RexPrefix & 8) != 0 && info.HasModRm && (info.ModRmByte >> 6) == 0 && (info.ModRmByte & 7) == 5 && legacyOneByte(at(j), body[j], 0x8d) && regRegister(info) == *base;
                    if (lea) {
                        if (definition) return std::nullopt;
                        definition = j;
                        continue;
                    }
                    if (pushesOrPops(at(j), body[j])) continue;
                    if (info.HasModRm && (info.ModRmByte >> 6) == 3) {
                        const bool fromReg = legacyOneByte(at(j), body[j], 0x01) || legacyOneByte(at(j), body[j], 0x89);
                        const bool fromRm = legacyOneByte(at(j), body[j], 0x03) || legacyOneByte(at(j), body[j], 0x8b);
                        if ((fromReg && regRegister(info) == *base && rmRegister(info) != *base) || (fromRm && rmRegister(info) == *base && regRegister(info) != *base)) continue;
                    }
                    if (namesRegister(at(j), body[j], *base)) return std::nullopt;
                }
                if (!definition) return std::nullopt;
                std::int32_t displacement = 0;
                std::memcpy(&displacement, at(*definition) + body[*definition].Info.ModRmOffset + 1, sizeof(displacement));
                table = ph.MappedAddress + body[*definition].Offset + body[*definition].Length + static_cast<std::int64_t>(displacement);
            }
            if (!table || !count || *count == 0) return std::nullopt;
            const auto readable = std::find_if(storeGuards->TableSegments.begin(), storeGuards->TableSegments.end(), [&](const Domain::ProgramHeader& header) {
                return *table >= header.MappedAddress && *table - header.MappedAddress <= header.FileSize && *count * 4 <= header.FileSize - (*table - header.MappedAddress) && header.Offset <= fileBytes.size() && header.FileSize <= fileBytes.size() - header.Offset;
            });
            if (readable == storeGuards->TableSegments.end()) return std::nullopt;
            const auto from = static_cast<std::size_t>(readable->Offset + (*table - readable->MappedAddress));
            std::vector<std::size_t> entries;
            for (std::uint64_t entry = 0; entry < *count; ++entry) {
                std::int32_t relative = 0;
                std::memcpy(&relative, fileBytes.data() + from + entry * 4, sizeof(relative));
                const auto address = static_cast<std::int64_t>(*table) + relative;
                if (address < static_cast<std::int64_t>(ph.MappedAddress + start) || address >= static_cast<std::int64_t>(ph.MappedAddress + fdeEnd)) return std::nullopt;
                const auto offset = static_cast<std::size_t>(address - static_cast<std::int64_t>(ph.MappedAddress));
                if (!startsInstruction(offset)) return std::nullopt;
                entries.push_back(offset);
            }
            return entries;
        };
        const auto guard = [&](const char*& reasonOut) -> bool {
            if (limit != fdeEnd) { reasonOut = "data inside the function"; return false; }
            std::set<std::size_t> cases;
            std::size_t resolved = 0;
            bool tables = false;
            bool opaque = false;
            bool leaves = false;
            std::set<std::size_t> open;
            std::set<std::uint8_t> dispatchRegisters;
            const auto relativeDispatch = [&](const std::size_t k) {
                const auto& jump = body[k].Info;
                if (!legacyOneByte(at(k), body[k], 0xff) || (jump.ModRmByte >> 6) != 3 || ((jump.ModRmByte >> 3) & 7) != 4) return false;
                const auto target = rmRegister(jump);
                for (std::size_t j = k; j > 0 && k - j < 4; --j) {
                    const auto& info = body[j - 1].Info;
                    const bool wide = (info.RexPrefix & 8) != 0 && info.HasModRm && (info.ModRmByte >> 6) == 3;
                    const bool added = wide && ((legacyOneByte(at(j - 1), body[j - 1], 0x01) && rmRegister(info) == target) || (legacyOneByte(at(j - 1), body[j - 1], 0x03) && regRegister(info) == target));
                    if (added) {
                        dispatchRegisters.insert(rmRegister(info));
                        dispatchRegisters.insert(regRegister(info));
                        return true;
                    }
                    if (namesRegister(at(j - 1), body[j - 1], target)) return false;
                }
                return false;
            };
            for (std::size_t k = 0; k < body.size(); ++k) {
                const auto& jump = body[k].Info;
                const bool ripIndirectJump = legacyOneByte(at(k), body[k], 0xff) && ((jump.ModRmByte >> 3) & 7) == 4 && jump.HasRipRelativeDisp;
                if (jump.FlowKind != ControlFlowKind::IndirectJump && !ripIndirectJump) continue;
                const auto entries = tableTargets(k);
                if (entries) {
                    cases.insert(entries->begin(), entries->end());
                    ++resolved;
                    continue;
                }
                const auto pops = popsBefore(k);
                if (!expected.empty() && pops && !(allocation > 0 && (*pops == p || !frees.contains(*pops - 1))) && !switchDispatch(seg, body, k)) {
                    leaves = true;
                    continue;
                }
                tables = true;
                if (!relativeDispatch(k)) opaque = true;
                else open.insert(k);
            }
            if (tables && !opaque) {
                bool referenced = false;
                bool unbounded = false;
                std::set<std::size_t> owned;
                const auto baseOf = [&](const std::size_t k) -> std::optional<std::pair<std::size_t, std::uint8_t>> {
                    const auto target = rmRegister(body[k].Info);
                    for (std::size_t j = k; j > 0 && k - j < 6; --j) {
                        const auto& info = body[j - 1].Info;
                        if ((info.RexPrefix & 8) != 0 && info.HasModRm && (info.ModRmByte >> 6) == 3) {
                            if (legacyOneByte(at(j - 1), body[j - 1], 0x01) && rmRegister(info) == target) return std::pair{j - 1, regRegister(info)};
                            if (legacyOneByte(at(j - 1), body[j - 1], 0x03) && regRegister(info) == target) return std::pair{j - 1, rmRegister(info)};
                        }
                        if (namesRegister(at(j - 1), body[j - 1], target)) return std::nullopt;
                    }
                    return std::nullopt;
                };
                const auto dispatchLoadOf = [&](const std::size_t k) -> std::optional<std::size_t> {
                    const auto& jump = body[k].Info;
                    if (!legacyOneByte(at(k), body[k], 0xff) || (jump.ModRmByte >> 6) != 3 || ((jump.ModRmByte >> 3) & 7) != 4) return std::nullopt;
                    const auto target = rmRegister(jump);
                    std::set<std::uint8_t> added;
                    std::optional<std::size_t> pendingLoad;
                    std::optional<std::uint8_t> neededBase;
                    for (std::size_t j = k; j > 0 && k - j < 6; --j) {
                        const auto idx = j - 1;
                        const auto& info = body[idx].Info;
                        const auto* code = at(idx);
                        const bool wide = (info.RexPrefix & 8) != 0;
                        const auto mod = static_cast<std::uint8_t>(info.ModRmByte >> 6);
                        if (added.empty()) {
                            if (wide && info.HasModRm && mod == 3 && (legacyOneByte(code, body[idx], 0x01) || legacyOneByte(code, body[idx], 0x03))) {
                                const bool toRm = legacyOneByte(code, body[idx], 0x01);
                                if ((toRm ? rmRegister(info) : regRegister(info)) == target) {
                                    added.insert(toRm ? regRegister(info) : rmRegister(info));
                                    continue;
                                }
                            }
                            if (namesRegister(code, body[idx], target)) return std::nullopt;
                            continue;
                        }
                        if (wide && info.HasModRm && mod == 3 && (legacyOneByte(code, body[idx], 0x89) || legacyOneByte(code, body[idx], 0x8b))) {
                            const bool toRm = legacyOneByte(code, body[idx], 0x89);
                            const auto dst = toRm ? rmRegister(info) : regRegister(info);
                            const auto src = toRm ? regRegister(info) : rmRegister(info);
                            if (pendingLoad && added.contains(dst) && src == *neededBase)
                                return *pendingLoad;
                            if (added.contains(dst)) {
                                added.insert(src);
                                continue;
                            }
                        }
                        if (!pendingLoad && wide && info.HasModRm && legacyOneByte(code, body[idx], 0x63) && (info.ModRmByte & 7) == 4 && (mod == 0 || (mod == 1 && code[info.ModRmOffset + 2] == 0))) {
                            const auto sib = code[info.ModRmOffset + 1];
                            const auto sibBase = static_cast<std::uint8_t>((sib & 7) | ((info.RexPrefix & 1) << 3));
                            const auto sibIndex = static_cast<std::uint8_t>(((sib >> 3) & 7) | ((info.RexPrefix & 2) << 2));
                            if ((sib >> 6) == 2 && sibIndex != kRegRsp && !(mod == 0 && (sib & 7) == 5)) {
                                const auto dst = regRegister(info);
                                if ((dst == target && added.contains(sibBase)) || (sibBase == target && added.contains(dst)))
                                    return idx;
                                if (dst == target) {
                                    pendingLoad = idx;
                                    neededBase = sibBase;
                                    continue;
                                }
                            }
                        }
                        if (pendingLoad) {
                            if (std::any_of(added.begin(), added.end(), [&](const std::uint8_t r) { return namesRegister(code, body[idx], r); }))
                                return std::nullopt;
                            continue;
                        }
                        if (namesRegister(code, body[idx], target) || std::any_of(added.begin(), added.end(), [&](const std::uint8_t r) { return namesRegister(code, body[idx], r); }))
                            return std::nullopt;
                    }
                    return std::nullopt;
                };
                const auto writeWidthOf = [&](const std::uint8_t* code, const Insn& insn) -> std::int64_t {
                    const auto& info = insn.Info;
                    if (!info.IsTwoByteOpcode && info.HasModRm) {
                        const auto op = info.Opcode;
                        if (op == 0x88 || op == 0xc6) return 1;
                        if (op == 0x89 || op == 0xc7) {
                            if ((info.RexPrefix & 8) != 0) return 8;
                            return legacyPp(code, insn) == 1 ? 2 : 4;
                        }
                    }
                    return 64;
                };
                const auto overlapsSpill = [&](const std::uint8_t* code, const Insn& insn, const MemoryUse& mem, const std::int64_t disp, const std::int64_t width) {
                    if (!mem.RspBased || mem.Indexed) return true;
                    const auto bytes = writeWidthOf(code, insn);
                    return mem.RspDisp < disp + width && mem.RspDisp + bytes > disp;
                };
                const auto isAnd = [&](const std::size_t idx) {
                    const auto& info = body[idx].Info;
                    if (info.IsTwoByteOpcode) return false;
                    const auto op = info.Opcode;
                    if (op >= 0x20 && op <= 0x25) return true;
                    return (op == 0x80 || op == 0x81 || op == 0x83) && info.HasModRm && ((info.ModRmByte >> 3) & 7) == 4;
                };
                const auto zeroExtendSource = [&](const std::uint8_t* code, const Insn& insn) -> std::optional<std::tuple<std::uint8_t, std::uint8_t, std::int64_t>> {
                    const auto& info = insn.Info;
                    if (!info.IsTwoByteOpcode || !info.HasModRm || (info.ModRmByte >> 6) != 3) return std::nullopt;
                    if (legacyPp(code, insn) == 1) return std::nullopt;
                    if (info.Opcode != 0xb6 && info.Opcode != 0xb7) return std::nullopt;
                    if (info.Opcode == 0xb6 && info.RexPrefix == 0 && (info.ModRmByte & 7) >= 4) return std::nullopt;
                    return std::tuple{regRegister(info), rmRegister(info), info.Opcode == 0xb6 ? std::int64_t{1} : std::int64_t{2}};
                };
                std::vector<std::tuple<std::size_t, std::size_t, std::uint64_t>> bounds;
                for (std::size_t k = 0; k < body.size(); ++k) {
                    if (body[k].Info.FlowKind != ControlFlowKind::IndirectJump) continue;
                    const auto loadIdx = dispatchLoadOf(k);
                    if (!loadIdx) continue;
                    for (std::size_t j = k; j > 1; --j) {
                        const auto& info = body[j - 1].Info;
                        if (info.FlowKind == ControlFlowKind::Sequential) continue;
                        const bool above = info.FlowKind == ControlFlowKind::ConditionalBranch && (info.IsTwoByteOpcode ? (info.Opcode == 0x87 || info.Opcode == 0x83) : (info.Opcode == 0x77 || info.Opcode == 0x73));
                        if (!above || targets.contains(body[j - 1].Offset) || targetInside(body[j - 1].Offset + body[j - 1].Length - 1, body[k].Offset + 1)) break;
                        const auto compared = comparedWithImmediate(at(j - 2), body[j - 2]);
                        if (!compared || compared->second >= 4096) break;
                        const auto& cmpInfo = body[j - 2].Info;
                        const std::int64_t cmpWidth = (cmpInfo.RexPrefix & 8) != 0 ? 8 : ((cmpInfo.Opcode == 0x3c || cmpInfo.Opcode == 0x80) ? 1 : (legacyPp(at(j - 2), body[j - 2]) == 1 ? 2 : 4));
                        std::set<std::uint8_t> copies;
                        std::optional<std::pair<std::uint8_t, std::int64_t>> narrow;
                        if (cmpWidth >= 4) copies.insert(compared->first);
                        else narrow = {compared->first, cmpWidth};
                        std::optional<std::int64_t> spilledDisp;
                        std::int64_t spillWidth = 0;
                        if (cmpWidth >= 4) {
                            for (std::size_t s = j - 2; s > 0 && (j - 2) - s <= 6; --s) {
                                const auto prev = s - 1;
                                const auto& prevInsn = body[prev];
                                if (prevInsn.Offset + prevInsn.Length != body[s].Offset || targets.contains(body[s].Offset) || prevInsn.Info.FlowKind != ControlFlowKind::Sequential) break;
                                if (pushesOrPops(at(prev), prevInsn)) break;
                                const auto prevUse = memoryUse(at(prev), prevInsn);
                                if (prevUse.RegisterRsp) break;
                                if (prevUse.RspBased && !prevUse.Indexed && legacyOneByte(at(prev), prevInsn, 0x89) && regRegister(prevInsn.Info) == compared->first) {
                                    const auto storeWidth = writeWidthOf(at(prev), prevInsn);
                                    const auto candidateWidth = std::min(storeWidth, cmpWidth);
                                    std::set<std::uint8_t> tracked{compared->first};
                                    bool preserved = true;
                                    for (std::size_t m = prev + 1; m < j - 2 && preserved; ++m) {
                                        if (isAnd(m) || namesRegister(at(m), body[m], compared->first)) { preserved = false; break; }
                                        const auto midMem = memoryUse(at(m), body[m]);
                                        if (writesMemory(at(m), body[m]) && overlapsSpill(at(m), body[m], midMem, prevUse.RspDisp, candidateWidth)) {
                                            preserved = false;
                                            break;
                                        }
                                        retarget(tracked, body[m].Offset, body[m].Info);
                                        preserved = tracked.contains(compared->first);
                                    }
                                    if (preserved) {
                                        spilledDisp = prevUse.RspDisp;
                                        spillWidth = candidateWidth;
                                    }
                                    break;
                                }
                                if (writesMemory(at(prev), prevInsn)) break;
                            }
                        }
                        for (auto i = j; i < k && (!copies.empty() || spilledDisp || narrow); ++i) {
                            const auto& use = body[i].Info;
                            if (i == *loadIdx) {
                                if ((use.RexPrefix & 8) != 0 && use.HasModRm && (use.ModRmByte >> 6) != 3 && (use.ModRmByte & 7) == 4 && legacyOneByte(at(i), body[i], 0x63)) {
                                    const auto sib = at(i)[use.ModRmOffset + 1];
                                    if ((sib >> 6) == 2 && copies.contains(static_cast<std::uint8_t>(((sib >> 3) & 7) | ((use.RexPrefix & 2) << 2)))) bounds.emplace_back(j - 1, k, compared->second + ((info.Opcode & 0xf) == 7 ? 1 : 0));
                                }
                                break;
                            }
                            if (narrow) {
                                if (const auto extended = zeroExtendSource(at(i), body[i]); extended && std::get<1>(*extended) == narrow->first && std::get<2>(*extended) <= narrow->second) {
                                    copies.insert(std::get<0>(*extended));
                                    narrow.reset();
                                    continue;
                                }
                                if (namesRegister(at(i), body[i], narrow->first)) narrow.reset();
                            }
                            if (spilledDisp) {
                                const auto mem = memoryUse(at(i), body[i]);
                                if (pushesOrPops(at(i), body[i]) || mem.RegisterRsp) {
                                    spilledDisp.reset();
                                } else if (legacyOneByte(at(i), body[i], 0x8b) && mem.RspBased && !mem.Indexed && mem.RspDisp == *spilledDisp) {
                                    const std::int64_t reloadWidth = (use.RexPrefix & 8) != 0 ? 8 : (legacyPp(at(i), body[i]) == 1 ? 2 : 4);
                                    if (reloadWidth <= spillWidth) {
                                        if (reloadWidth < 4) copies.erase(regRegister(use));
                                        else copies.insert(regRegister(use));
                                        continue;
                                    }
                                    spilledDisp.reset();
                                } else if (writesMemory(at(i), body[i]) && overlapsSpill(at(i), body[i], mem, *spilledDisp, spillWidth)) {
                                    spilledDisp.reset();
                                }
                            }
                            retarget(copies, body[i].Offset, use);
                        }
                        break;
                    }
                }
                const auto leaAddressOf = [&](const std::size_t idx) -> std::optional<std::pair<std::uint8_t, std::int64_t>> {
                    const auto& info = body[idx].Info;
                    if (!info.HasModRm || (info.ModRmByte >> 6) != 0 || (info.ModRmByte & 7) != 5 || !legacyOneByte(at(idx), body[idx], 0x8d)) return std::nullopt;
                    std::int32_t displacement = 0;
                    std::memcpy(&displacement, at(idx) + info.ModRmOffset + 1, sizeof(displacement));
                    return std::pair{regRegister(info), static_cast<std::int64_t>(ph.MappedAddress + body[idx].Offset + body[idx].Length) + displacement};
                };
                std::vector<std::vector<std::size_t>> preds(body.size());
                for (std::size_t i = 0; i < body.size(); ++i) {
                    const auto& info = body[i].Info;
                    if ((info.FlowKind == ControlFlowKind::Sequential || info.FlowKind == ControlFlowKind::ConditionalBranch) && i + 1 < body.size() && body[i + 1].Offset == body[i].Offset + body[i].Length)
                        preds[i + 1].push_back(i);
                    if ((info.FlowKind == ControlFlowKind::ConditionalBranch || info.FlowKind == ControlFlowKind::UnconditionalJump) && info.HasBranchTarget && !info.TruncatesBranchTarget && !info.HasRipRelativeDisp) {
                        const auto targetOffset = static_cast<std::int64_t>(body[i].Offset + body[i].Length) + info.BranchDisp;
                        if (targetOffset >= static_cast<std::int64_t>(start) && targetOffset < static_cast<std::int64_t>(fdeEnd)) {
                            const auto found = std::lower_bound(body.begin(), body.end(), static_cast<std::size_t>(targetOffset), [](const Insn& insn, const std::size_t value) { return insn.Offset < value; });
                            if (found != body.end() && found->Offset == static_cast<std::size_t>(targetOffset))
                                preds[static_cast<std::size_t>(found - body.begin())].push_back(i);
                        }
                    }
                }
                const auto isCleanReadOf = [&](const std::size_t i, const std::uint8_t reg) {
                    const auto& use = body[i].Info;
                    if (!use.IsTwoByteOpcode && !use.HasModRm && use.Opcode >= 0x58 && use.Opcode <= 0x5f
                        && static_cast<std::uint8_t>((use.Opcode & 7) | ((use.RexPrefix & 1) << 3)) == reg) return false;
                    if (!namesRegister(at(i), body[i], reg)) return true;
                    if ((use.RexPrefix & 8) != 0 && use.HasModRm) {
                        if (legacyOneByte(at(i), body[i], 0x63) && (use.ModRmByte & 7) == 4 && (at(i)[use.ModRmOffset + 1] & 7) == (reg & 7) && ((use.RexPrefix & 1) << 3) == (reg & 8) && regRegister(use) != reg) return true;
                        if (legacyOneByte(at(i), body[i], 0x01) && (use.ModRmByte >> 6) == 3 && regRegister(use) == reg && rmRegister(use) != reg) return true;
                        if (legacyOneByte(at(i), body[i], 0x03) && (use.ModRmByte >> 6) == 3 && rmRegister(use) == reg && regRegister(use) != reg) return true;
                    }
                    return false;
                };
                std::map<std::size_t, std::vector<std::pair<std::size_t, std::uint64_t>>> leaCaps;
                std::map<std::size_t, std::size_t> openNeeds;
                std::map<std::size_t, std::size_t> openMatched;
                const auto runBackwardCfg = [&] {
                    leaCaps.clear();
                    openNeeds.clear();
                    openMatched.clear();
                    for (const auto k : open) {
                        const auto added = baseOf(k);
                        if (!added) continue;
                        std::optional<std::uint64_t> boundCount;
                        for (const auto& bound : bounds)
                            if (std::get<1>(bound) == k) boundCount = boundCount ? std::max(*boundCount, std::get<2>(bound)) : std::get<2>(bound);
                        if (!boundCount) continue;
                        const auto tableReg = added->second;
                        std::vector<std::size_t> work;
                        std::set<std::size_t> seen;
                        std::set<std::size_t> defs;
                        bool sound = true;
                        for (const auto p : preds[added->first]) {
                            if (seen.insert(p).second) work.push_back(p);
                        }
                        if (work.empty()) sound = false;
                        while (!work.empty() && sound) {
                            const auto cur = work.back();
                            work.pop_back();
                            if (const auto leaDef = leaAddressOf(cur); leaDef && leaDef->first == tableReg) {
                                defs.insert(cur);
                                continue;
                            }
                            if (!isCleanReadOf(cur, tableReg)) {
                                sound = false;
                                break;
                            }
                            if (preds[cur].empty()) {
                                if (cur == 0) {
                                    sound = false;
                                    break;
                                }
                                continue;
                            }
                            for (const auto p : preds[cur]) {
                                if (seen.insert(p).second) work.push_back(p);
                            }
                        }
                        if (sound && defs.empty()) {
                            for (std::size_t j = 0; j < added->first; ++j) {
                                const auto leaDef = leaAddressOf(j);
                                if (!leaDef || leaDef->first != tableReg) continue;
                                bool clean = true;
                                for (auto i = j + 1; i < added->first && clean; ++i)
                                    clean = isCleanReadOf(i, tableReg);
                                if (clean) defs.insert(j);
                            }
                        }
                        if (!sound || defs.empty()) continue;
                        for (const auto defIdx : defs) {
                            leaCaps[defIdx].emplace_back(k, *boundCount);
                            ++openNeeds[k];
                        }
                    }
                };
                runBackwardCfg();
                const auto reachesBaseCleanly = [&](const std::size_t leaIdx, const std::size_t k) {
                    const auto added = baseOf(k);
                    if (!added) return false;
                    std::set<std::uint8_t> aliases{regRegister(body[leaIdx].Info)};
                    for (auto m = leaIdx + 1; m < added->first; ++m) {
                        const auto& info = body[m].Info;
                        if (info.FlowKind != ControlFlowKind::Sequential) return false;
                        const auto* code = at(m);
                        if ((info.RexPrefix & 8) != 0 && info.HasModRm && (info.ModRmByte >> 6) == 3
                            && (legacyOneByte(code, body[m], 0x89) || legacyOneByte(code, body[m], 0x8b))) {
                            const bool toRm = legacyOneByte(code, body[m], 0x89);
                            const auto dst = toRm ? rmRegister(info) : regRegister(info);
                            const auto src = toRm ? regRegister(info) : rmRegister(info);
                            if (aliases.contains(src)) aliases.insert(dst);
                            else aliases.erase(dst);
                            continue;
                        }
                        for (auto it = aliases.begin(); it != aliases.end();) {
                            if (isCleanReadOf(m, *it)) ++it;
                            else it = aliases.erase(it);
                        }
                        if (aliases.empty()) return false;
                    }
                    return aliases.contains(added->second);
                };
                for (std::size_t j = 0; j < body.size(); ++j) {
                    const auto& info = body[j].Info;
                    if (!info.HasModRm || (info.ModRmByte >> 6) != 0 || (info.ModRmByte & 7) != 5 || !legacyOneByte(at(j), body[j], 0x8d)) continue;
                    std::int32_t displacement = 0;
                    std::memcpy(&displacement, at(j) + info.ModRmOffset + 1, sizeof(displacement));
                    const auto address = static_cast<std::int64_t>(ph.MappedAddress + body[j].Offset + body[j].Length) + displacement;
                    const auto boundary = [&](const std::int64_t value) {
                        if (value < static_cast<std::int64_t>(ph.MappedAddress + start) || value >= static_cast<std::int64_t>(ph.MappedAddress + fdeEnd)) return false;
                        const auto offset = static_cast<std::size_t>(value - static_cast<std::int64_t>(ph.MappedAddress));
                        return startsInstruction(offset);
                    };
                    if (boundary(address)) {
                        cases.insert(static_cast<std::size_t>(address - static_cast<std::int64_t>(ph.MappedAddress)));
                        continue;
                    }
                    if (address >= static_cast<std::int64_t>(ph.MappedAddress + start) && address < static_cast<std::int64_t>(ph.MappedAddress + fdeEnd)) { referenced = false; break; }
                    const bool dispatched = dispatchRegisters.contains(regRegister(info));
                    const auto own = std::find_if(bounds.begin(), bounds.end(), [&](const auto& bound) { return std::get<0>(bound) < j && j < std::get<1>(bound) && reachesBaseCleanly(j, std::get<1>(bound)); });
                    const auto readable = std::find_if(storeGuards->TableSegments.begin(), storeGuards->TableSegments.end(), [&](const Domain::ProgramHeader& header) {
                        return address >= static_cast<std::int64_t>(header.MappedAddress) && static_cast<std::uint64_t>(address) - header.MappedAddress < header.FileSize && header.Offset <= fileBytes.size() && header.FileSize <= fileBytes.size() - header.Offset;
                    });
                    if (readable == storeGuards->TableSegments.end()) continue;
                    const auto from = static_cast<std::size_t>(readable->Offset + (static_cast<std::uint64_t>(address) - readable->MappedAddress));
                    const auto available = static_cast<std::size_t>(readable->Offset + readable->FileSize) - from;
                    std::optional<std::uint64_t> boundCap;
                    if (own != bounds.end()) boundCap = std::get<2>(*own);
                    const auto foundCap = leaCaps.find(j);
                    if (foundCap != leaCaps.end())
                        for (const auto& [k, count] : foundCap->second)
                            boundCap = boundCap ? std::max(*boundCap, count) : count;
                    const auto limitEntries = boundCap ? std::min<std::size_t>(*boundCap, 4096) : std::size_t{4096};
                    std::size_t entry = 0;
                    for (; entry < limitEntries && (entry + 1) * 4 <= available; ++entry) {
                        std::int32_t relative = 0;
                        std::memcpy(&relative, fileBytes.data() + from + entry * 4, sizeof(relative));
                        const auto target = address + relative;
                        if (!boundary(target)) {
                            const bool outside = target < static_cast<std::int64_t>(ph.MappedAddress + start) || target >= static_cast<std::int64_t>(ph.MappedAddress + fdeEnd);
                            if (outside && !boundCap && target >= static_cast<std::int64_t>(ph.MappedAddress) && target < static_cast<std::int64_t>(ph.MappedAddress + ph.FileSize)) unbounded = true;
                            break;
                        }
                        cases.insert(static_cast<std::size_t>(target - static_cast<std::int64_t>(ph.MappedAddress)));
                        if (dispatched) referenced = true;
                    }
                    if (own != bounds.end() && entry >= std::get<2>(*own)) owned.insert(std::get<1>(*own));
                    if (foundCap != leaCaps.end()) {
                        for (const auto& [k, count] : foundCap->second) {
                            if (entry >= count && ++openMatched[k] == openNeeds[k]) owned.insert(k);
                        }
                    }
                }
                tables = !referenced || unbounded || !std::includes(owned.begin(), owned.end(), open.begin(), open.end());
            }
            const auto entered = foreignTargets.upper_bound(start);
            tables = tables || leaves || (entered != foreignTargets.end() && *entered < fdeEnd);
            const auto store = [&](const std::size_t k) { return writesMemory(at(k), body[k]) && !memoryUse(at(k), body[k]).RspBased; };
            const auto lowered = [&](const std::size_t k) {
                const auto& insn = body[k];
                if (insn.Info.FlowKind != ControlFlowKind::Sequential || pushesOrPops(at(k), insn) || segmentAccess(insn.Info)) return false;
                if (!insn.Info.IsTwoByteOpcode && insn.Info.RexPrefix == 0 && (at(k)[insn.Info.OpcodeOffset] == 0xc8 || at(k)[insn.Info.OpcodeOffset] == 0xc9)) return false;
                const auto use = memoryUse(at(k), insn);
                const auto op = insn.Info.Opcode;
                const bool highByte = !insn.Info.IsTwoByteOpcode && insn.Info.RexPrefix == 0 && insn.Info.HasModRm && (insn.Info.ModRmByte >> 6) != 3 && ((op <= 0x3a && (op & 7) <= 2 && (op & 1) == 0) || op == 0x84 || op == 0x86 || op == 0x88 || op == 0x8a);
                return (!use.RegisterRsp || highByte) && !(use.RspBased && at(k)[insn.Info.OpcodeOffset] == 0x62);
            };
            const auto plain = [&](const std::size_t k) { return body[k].Info.FlowKind == ControlFlowKind::Sequential && !segmentAccess(body[k].Info) && !store(k); };
            const auto terminal = [&](const std::size_t k) {
                const auto& info = body[k].Info;
                if (info.FlowKind == ControlFlowKind::Return) return body[k].Length == 1 && at(k)[0] == 0xc3;
                const bool jump = info.FlowKind == ControlFlowKind::UnconditionalJump && !info.IsTwoByteOpcode && (info.Opcode == 0xe9 || info.Opcode == 0xeb);
                return (info.FlowKind == ControlFlowKind::ConditionalBranch || jump) && info.HasBranchTarget && !info.HasRipRelativeDisp && !info.TruncatesBranchTarget;
            };
            struct Guard {
                std::size_t First;
                std::size_t CoreFirst;
                std::size_t CoreLast;
                std::size_t Last;
                std::size_t Begin;
                std::size_t End;
                std::optional<std::size_t> Island = std::nullopt;
                std::optional<std::pair<std::size_t, std::size_t>> Moved = std::nullopt;
            };
            std::vector<Guard> guards;
            std::set<Domain::VirtualAddress> lowers;
            std::vector<std::pair<std::size_t, std::size_t>> claimed;
            std::vector<std::pair<std::size_t, std::size_t>> spare;
            const auto caseInside = [&](const std::size_t begin, const std::size_t end) {
                const auto hit = cases.lower_bound(begin);
                return hit != cases.end() && *hit < end;
            };
            if (!tables)
                for (const auto& [from, to] : deadNops)
                    if (from >= start && to <= fdeEnd && !targets.contains(from) && !cases.contains(from) && !targetInside(from, to) && !caseInside(from, to) && entries.lower_bound(from) == entries.lower_bound(to)) spare.emplace_back(from, to);
            spare.insert(spare.end(), padding.begin(), padding.end());
            std::size_t stores = 0;
            const auto reached = [&](const std::size_t offset) { return targets.contains(offset) || cases.contains(offset); };
            const auto free = [&](const std::size_t begin, const std::size_t end) {
                return !overlapsExisting(begin, end) && std::none_of(claimed.begin(), claimed.end(), [&](const auto& range) { return begin < range.second && range.first < end; }) && std::none_of(guards.begin(), guards.end(), [&](const auto& other) { return begin < other.End && other.Begin < end; });
            };
            const auto joins = [&](const std::size_t k, const std::size_t end) { return k < body.size() && body[k].Offset == end && !reached(end) && free(end, end + body[k].Length); };
            for (std::size_t k = 0; k < body.size(); ++k) {
                if (!store(k)) continue;
                ++stores;
                if (!guards.empty() && k < guards.back().Last) continue;
                if (!lowered(k)) { reasonOut = "store that cannot run with rsp lowered"; return false; }
                if (overlapsExisting(body[k].Offset, body[k].Offset + body[k].Length)) {
                    const auto address = ph.MappedAddress + body[k].Offset;
                    const auto site = std::find_if(existing.begin(), existing.end(), [&](const TrampolineSite& candidate) { return candidate.Address <= address && address - candidate.Address < candidate.Length; });
                    if (site == existing.end() || !stubKeepsRsp(*site)) { reasonOut = "store inside another stub"; return false; }
                    lowers.insert(site->Address);
                    continue;
                }
                Guard g{k, k, k + 1, k + 1, body[k].Offset, body[k].Offset + body[k].Length};
                if (!tables) {
                    while (joins(g.CoreLast, g.End) && lowered(g.CoreLast)) {
                        if (g.End - g.Begin >= kJumpBytes) {
                            auto next = g.CoreLast;
                            auto end = g.End;
                            while (next < g.CoreLast + 4 && joins(next, end) && lowered(next) && !store(next)) end += body[next++].Length;
                            if (!joins(next, end) || !lowered(next) || !store(next)) break;
                            g.CoreLast = next + 1;
                            g.End = end + body[next].Length;
                            continue;
                        }
                        g.End += body[g.CoreLast].Length;
                        ++g.CoreLast;
                    }
                    g.Last = g.CoreLast;
                    while (g.End - g.Begin < kJumpBytes && joins(g.Last, g.End) && (plain(g.Last) || terminal(g.Last))) {
                        const bool ends = terminal(g.Last);
                        g.End += body[g.Last].Length;
                        ++g.Last;
                        if (ends) break;
                    }
                    while (g.End - g.Begin < kJumpBytes && g.First > 0) {
                        const auto j = g.First - 1;
                        const auto& prior = body[j];
                        const bool branch = prior.Info.FlowKind == ControlFlowKind::ConditionalBranch && terminal(j);
                        if (prior.Offset + prior.Length != g.Begin || reached(g.Begin) || !(plain(j) || branch) || overlapsExisting(prior.Offset, g.Begin)) break;
                        if (!guards.empty() && prior.Offset < guards.back().End) break;
                        g.Begin = prior.Offset;
                        g.First = j;
                        g.CoreFirst = std::max(g.CoreFirst, g.First);
                    }
                }
                if (g.End - g.Begin < kJumpBytes) {
                    g = Guard{k, k, k + 1, k + 1, body[k].Offset, body[k].Offset + body[k].Length};
                    std::optional<std::size_t> slot;
                    if (body[k].Length >= 2) {
                        const auto from = body[k].Offset + 2;
                        const auto low = from > 128 ? from - 128 : std::size_t{0};
                        for (const auto& [begin, end] : spare) {
                            if (end < low + kJumpBytes || begin > from + 127) continue;
                            for (auto candidate = std::max(begin, low); candidate + kJumpBytes <= end && candidate <= from + 127 && !slot; ++candidate)
                                if (!overlapsExisting(candidate, candidate + kJumpBytes) && !targets.contains(candidate) && !targetInside(candidate, candidate + kJumpBytes) && !caseInside(candidate, candidate + kJumpBytes) && entries.lower_bound(candidate) == entries.lower_bound(candidate + kJumpBytes) && std::none_of(claimed.begin(), claimed.end(), [&](const auto& range) { return candidate < range.second && range.first < candidate + kJumpBytes; }))
                                    slot = candidate;
                            if (slot) break;
                        }
                    }
                    if (!slot && !tables && body[k].Length >= 2) {
                        const auto from = body[k].Offset + 2;
                        for (std::size_t a = 0; a < body.size() && !slot; ++a) {
                            const auto island = body[a].Offset + kJumpBytes;
                            if (island + 128 < from || island > from + 127) continue;
                            auto t = a;
                            while (t < body.size() && (plain(t) || (body[t].Info.FlowKind == ControlFlowKind::ConditionalBranch && terminal(t))) && (t == a || (body[t].Offset == body[t - 1].Offset + body[t - 1].Length && !reached(body[t].Offset)))) ++t;
                            if (t == body.size() || !terminal(t) || body[t].Info.FlowKind == ControlFlowKind::ConditionalBranch) continue;
                            if (t != a && (body[t].Offset != body[t - 1].Offset + body[t - 1].Length || reached(body[t].Offset))) continue;
                            const auto blockEnd = body[t].Offset + body[t].Length;
                            if (blockEnd - body[a].Offset < 2 * kJumpBytes || !free(body[a].Offset, blockEnd) || (body[k].Offset < blockEnd && body[a].Offset < body[k].Offset + body[k].Length)) continue;
                            slot = island;
                            g.Moved = std::pair{a, t + 1};
                        }
                    }
                    if (!slot) { reasonOut = "store with no room for a guard"; return false; }
                    g.Island = slot;
                    claimed.emplace_back(*slot, *slot + kJumpBytes);
                    if (g.Moved) claimed.emplace_back(body[g.Moved->first].Offset, body[g.Moved->second - 1].Offset + body[g.Moved->second - 1].Length);
                }
                const auto inside = cases.upper_bound(g.Begin);
                if (targetInside(g.Begin, g.End) || (inside != cases.end() && *inside < g.End)) { reasonOut = "branch into a guarded store"; return false; }
                guards.push_back(g);
            }
            std::vector<std::pair<Guard, std::pair<std::vector<std::uint8_t>, std::vector<StubRelocation>>>> built;
            std::vector<std::pair<std::size_t, std::pair<std::vector<std::uint8_t>, std::vector<StubRelocation>>>> moved;
            for (const auto& g : guards) {
                std::vector<std::uint8_t> code;
                std::vector<StubRelocation> relocations;
                bool carried = true;
                if (g.Island) {
                    code = lowerRsp(kRedZoneBytes);
                    carried = carry(at(g.First), body[g.First], kRedZoneBytes, *g.Island, code, relocations);
                    const auto raise = raiseRsp(kRedZoneBytes);
                    code.insert(code.end(), raise.begin(), raise.end());
                    relocations.push_back({code.size() + 1, code.size() + 5, static_cast<std::int64_t>(g.End) - static_cast<std::int64_t>(*g.Island), false});
                    code.insert(code.end(), {0xe9, 0, 0, 0, 0});
                    if (!carried) { reasonOut = "store with no room for a guard"; return false; }
                    if (g.Moved) {
                        const auto blockBegin = body[g.Moved->first].Offset;
                        std::vector<std::uint8_t> block;
                        std::vector<StubRelocation> blockRelocations;
                        for (auto j = g.Moved->first; j < g.Moved->second; ++j) {
                            if (body[j].Info.FlowKind == ControlFlowKind::Return) block.push_back(0xc3);
                            else if (!carry(at(j), body[j], 0, blockBegin, block, blockRelocations)) { reasonOut = "store with no room for a guard"; return false; }
                        }
                        moved.push_back({blockBegin, {std::move(block), std::move(blockRelocations)}});
                    }
                    built.push_back({g, {std::move(code), std::move(relocations)}});
                    continue;
                }
                for (auto j = g.First; j < g.CoreFirst; ++j) carried = carried && carry(at(j), body[j], 0, g.Begin, code, relocations);
                const auto lower = lowerRsp(kRedZoneBytes);
                code.insert(code.end(), lower.begin(), lower.end());
                for (auto j = g.CoreFirst; j < g.CoreLast; ++j) carried = carried && carry(at(j), body[j], kRedZoneBytes, g.Begin, code, relocations);
                const auto raise = raiseRsp(kRedZoneBytes);
                code.insert(code.end(), raise.begin(), raise.end());
                for (auto j = g.CoreLast; j < g.Last; ++j) {
                    if (body[j].Info.FlowKind == ControlFlowKind::Return) code.push_back(0xc3);
                    else carried = carried && carry(at(j), body[j], 0, g.Begin, code, relocations);
                }
                if (!carried) { reasonOut = "store with no room for a guard"; return false; }
                built.push_back({g, {std::move(code), std::move(relocations)}});
            }
            for (auto& [g, stub] : built) {
                if (!g.Island) {
                    addSite(g.Begin, g.End, std::move(stub.first), std::move(stub.second));
                    continue;
                }
                addSite(*g.Island, *g.Island + kJumpBytes, std::move(stub.first), std::move(stub.second));
                if (g.Moved) taken.emplace_back(body[g.Moved->first].Offset, body[g.Moved->second - 1].Offset + body[g.Moved->second - 1].Length);
                taken.emplace_back(g.Begin, g.End);
                displacements.push_back({ph.Offset + g.Begin, {0xeb, static_cast<std::uint8_t>(static_cast<std::int8_t>(static_cast<std::int64_t>(*g.Island) - static_cast<std::int64_t>(g.Begin + 2)))}});
                ++report.IslandStubs;
            }
            for (auto& [begin, block] : moved) {
                addSite(begin, begin + kJumpBytes, std::move(block.first), std::move(block.second));
                ++report.MovedBlocks;
            }
            for (const auto address : lowers)
                if (std::find(report.LoweredSites.begin(), report.LoweredSites.end(), address) == report.LoweredSites.end()) report.LoweredSites.push_back(address);
            ++report.Guarded;
            report.ResolvedJumpTables += resolved;
            report.GuardStubs += guards.size();
            report.GuardedStores += stores;
            return true;
        };
        if (tooShort) {
            const auto calls = std::any_of(body.begin(), body.end(), [](const Insn& insn) { return insn.Info.FlowKind == ControlFlowKind::Call || insn.Info.FlowKind == ControlFlowKind::IndirectCall; });
            const auto belowRsp = std::any_of(body.begin(), body.end(), [&](const Insn& insn) { const auto use = memoryUse(seg.data() + insn.Offset, insn); return use.RspBased && use.RspDisp < 0; });
            if (calls || !belowRsp) continue;
            ++report.RedZoneFunctions;
            const char* guardReason = "leaf too short to frame";
            if (storeGuards != nullptr && guard(guardReason)) continue;
            skip(guardReason);
            continue;
        }
        const char* reason = nullptr;
        bool isLeaf = true;
        const auto outcome = attempt(false, reason, isLeaf);
        if (outcome == Outcome::NotRedZoneLeaf) continue;
        ++report.RedZoneFunctions;
        if (outcome == Outcome::Framed) continue;
        if (!isLeaf) {
            skip(reason);
            continue;
        }
        const char* callReason = nullptr;
        bool callLeaf = true;
        const auto& last = body.back();
        const bool terminated = last.Info.FlowKind == ControlFlowKind::Return || last.Info.FlowKind == ControlFlowKind::UnconditionalJump || last.Info.FlowKind == ControlFlowKind::Trap;
        if (p == 0 && terminated && attempt(true, callReason, callLeaf) == Outcome::Framed) continue;
        static const bool describe = std::getenv("APS5_RELINK_REDZONE_SKIPS") != nullptr;
        if (describe) std::fprintf(stderr, "red-zone skip 0x%llx-0x%llx: %s\n", static_cast<unsigned long long>(ph.MappedAddress + start), static_cast<unsigned long long>(ph.MappedAddress + limit), reason);
        const auto fallBack = [&](const char* why) {
            if (storeGuards == nullptr) { skip(why, why); return; }
            const char* guardReason = nullptr;
            if (!guard(guardReason)) skip(guardReason, why);
        };
        if (!relocateRefused) {
            fallBack(reason);
            continue;
        }
        static const char* rangeText = std::getenv("APS5_RELINK_RELOCATE_RANGE");
        const auto ordinal = report.Relocated + [&] { std::size_t count = 0; for (const auto& [why, n] : report.NotRelocated) count += n; return count; }() + report.OutOfRange;
        if (rangeText != nullptr) {
            char* split = nullptr;
            const auto low = std::strtoull(rangeText, &split, 0);
            const auto high = split != nullptr && *split == ':' ? std::strtoull(split + 1, nullptr, 0) : ~0ull;
            if (ordinal < low || ordinal >= high) {
                ++report.OutOfRange;
                fallBack(reason);
                continue;
            }
        }
        const char* refusal = limit != fdeEnd ? "data inside the function, whose code after the data would run unframed" : nullptr;
        if (const auto foreign = foreignTargets.upper_bound(start); refusal == nullptr && foreign != foreignTargets.end() && *foreign < fdeEnd) refusal = "branch or call from elsewhere into the body";
        std::size_t operands = 0;
        std::size_t relocatedCases = 0;
        if (refusal == nullptr) {
            if (auto relocatedSites = relocateLeaf(fileBytes, seg, ph, allTableHolders, relativeAddends, start, limit, body, targets, overlapsExisting, tailCallTarget, refusal, operands, relocatedCases)) {
                for (auto& site : *relocatedSites) {
                    const auto siteOffset = static_cast<std::size_t>(site.Address - ph.MappedAddress);
                    taken.emplace_back(siteOffset, siteOffset + site.Length);
                    newTaken.emplace_back(siteOffset, siteOffset + site.Length);
                    sites.push_back(std::move(site));
                }
                ++report.Relocated;
                report.RelocatedCases += relocatedCases;
                report.RelocatedOperands += operands;
                continue;
            }
        }
        ++report.NotRelocated[refusal];
        if (describe) std::fprintf(stderr, "red-zone not relocated 0x%llx-0x%llx (%zu instructions): %s\n", static_cast<unsigned long long>(ph.MappedAddress + start), static_cast<unsigned long long>(ph.MappedAddress + limit), body.size(), refusal);
        fallBack(reason);
    }
}

}

namespace {

template <typename Visit>
bool visitStub(const TrampolineSite& site, Visit&& visit) {
    if (site.ReturnBranchOffset > site.Body.size()) return false;
    const X64InstructionDecoder decoder;
    for (std::size_t at = 0; at < site.ReturnBranchOffset;) {
        DecodedInstructionInfo info;
        try {
            info = decoder.DecodeInstruction(site.Body.data() + at, site.ReturnBranchOffset - at);
        } catch (const CodegenException&) {
            return false;
        }
        if (!visit(Insn{at, info.Length, info})) return false;
        at += info.Length;
    }
    return true;
}

std::optional<std::size_t> internalRipTarget(const TrampolineSite& site, const Insn& insn) {
    if (!insn.Info.HasRipRelativeDisp) return std::nullopt;
    const auto field = insn.Offset + insn.Info.RipRelativeDispOffset;
    if (std::any_of(site.Relocations.begin(), site.Relocations.end(), [&](const StubRelocation& relocation) { return relocation.DisplacementOffset == field; })) return std::nullopt;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site.Body.data() + field, sizeof(displacement));
    return static_cast<std::size_t>(static_cast<std::int64_t>(insn.Offset + insn.Length) + displacement);
}

}

bool StubKeepsRedZone(const TrampolineSite& site) {
    std::int64_t depth = 0;
    const bool decoded = visitStub(site, [&](const Insn& insn) {
        const auto* code = site.Body.data() + insn.Offset;
        const auto& info = insn.Info;
        if (info.FlowKind != ControlFlowKind::Sequential || pushesOrPops(code, insn)) return false;
        if (!info.IsTwoByteOpcode && info.RexPrefix == 0 && (code[info.OpcodeOffset] == 0xc8 || code[info.OpcodeOffset] == 0xc9)) return false;
        if (const auto adjustment = rspAdjustment(code, insn)) {
            depth += *adjustment;
            return depth <= 0;
        }
        if (const auto target = internalRipTarget(site, insn); target && *target > site.Body.size()) return false;
        const auto use = memoryUse(code, insn);
        return !use.RegisterRsp && (!use.RspBased || (!use.Address && !use.Indexed && depth < 0 && use.RspDisp >= 0 && use.RspDisp + kWidestOperandBytes <= -depth));
    });
    return decoded && depth == 0;
}

void LowerRspAroundStub(TrampolineSite& site) {
    const auto lower = lowerRsp(kRedZoneBytes);
    const auto raise = raiseRsp(kRedZoneBytes);
    auto original = site.Body;
    visitStub(site, [&](const Insn& insn) {
        const auto target = internalRipTarget(site, insn);
        if (target && *target >= site.ReturnBranchOffset) {
            const auto field = insn.Offset + insn.Info.RipRelativeDispOffset;
            std::int32_t displacement = 0;
            std::memcpy(&displacement, original.data() + field, sizeof(displacement));
            displacement += static_cast<std::int32_t>(raise.size());
            std::memcpy(original.data() + field, &displacement, sizeof(displacement));
        }
        return true;
    });
    site.Body = std::move(original);
    std::vector<std::uint8_t> body(lower.begin(), lower.end());
    body.insert(body.end(), site.Body.begin(), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset));
    body.insert(body.end(), raise.begin(), raise.end());
    body.insert(body.end(), site.Body.begin() + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset), site.Body.end());
    shiftRelocations(site.Relocations, lower.size());
    site.ReturnBranchOffset += lower.size() + raise.size();
    site.Body = std::move(body);
}

namespace {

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

void measureUncovered(const std::vector<std::uint8_t>& fileBytes, const Domain::ProgramHeader& ph, const std::vector<RedZoneFunction>& functions, const std::vector<Domain::CodeRange>& data, RedZoneFrameReport& report) {
    const auto segOffset = static_cast<std::size_t>(ph.Offset);
    const auto segSize = static_cast<std::size_t>(ph.FileSize);
    if (segOffset > fileBytes.size() || segSize > fileBytes.size() - segOffset) return;
    const auto* seg = fileBytes.data() + segOffset;
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    const auto addSpan = [&](const std::uint64_t begin, const std::uint64_t end) {
        if (end <= begin || end <= ph.MappedAddress || (begin >= ph.MappedAddress && begin - ph.MappedAddress >= segSize)) return;
        spans.emplace_back(
            begin <= ph.MappedAddress ? std::size_t{0} : static_cast<std::size_t>(begin - ph.MappedAddress),
            static_cast<std::size_t>(std::min<std::uint64_t>(end - ph.MappedAddress, segSize))
        );
    };
    for (const auto& function : functions) addSpan(function.Begin, function.End);
    for (const auto& range : data) addSpan(range.Begin, range.End);
    std::sort(spans.begin(), spans.end());
    const X64InstructionDecoder decoder;
    const auto gap = [&](const std::size_t begin, const std::size_t end) {
        const auto* code = seg + begin;
        const auto codeSize = end - begin;
        bool belowRsp = false;
        bool plt = false;
        bool sawPushRbp = false;
        bool rbpFrame = false;
        std::int64_t rbpFrameBytes = 0;
        std::optional<std::size_t> first;
        std::size_t last = 0;
        walkUncovered(code, codeSize, decoder, [&](const std::size_t at, const DecodedInstructionInfo& info) {
            const auto kind = uncoveredKind(code, at, info);
            if (kind == UncoveredKind::Break) {
                sawPushRbp = false;
                rbpFrame = false;
                rbpFrameBytes = 0;
                return;
            }
            if (kind != UncoveredKind::Code) return;
            if (!first) first = at;
            last = at + info.Length;
            const Insn insn{at, info.Length, info};
            if (info.Length == 6 && code[at] == 0xff && code[at + 1] == 0x25) plt = true;
            const auto use = memoryUse(code + at, insn);
            if (use.RspBased && use.RspDisp < 0) belowRsp = true;
            if (sawPushRbp && info.Length == 3 && std::memcmp(code + at, "\x48\x89\xe5", 3) == 0) {
                rbpFrame = true;
                rbpFrameBytes = 0;
                sawPushRbp = false;
                return;
            }
            sawPushRbp = info.Length == 1 && code[at] == 0x55;
            if (sawPushRbp) {
                rbpFrame = false;
                rbpFrameBytes = 0;
                return;
            }
            if (rbpFrame) {
                if (info.FlowKind == ControlFlowKind::Return || info.FlowKind == ControlFlowKind::IndirectJump || info.FlowKind == ControlFlowKind::UnconditionalJump || (!info.IsTwoByteOpcode && (code[at + info.OpcodeOffset] == 0xc9 || code[at + info.OpcodeOffset] == 0xc8))) {
                    rbpFrame = false;
                    rbpFrameBytes = 0;
                } else if (pushedRegister(code + at, insn)) {
                    rbpFrameBytes += 8;
                } else if (info.Length == 4 && code[at] == 0x48 && code[at + 1] == 0x83 && code[at + 2] == 0xe4) {
                    rbpFrameBytes = std::numeric_limits<std::int64_t>::max() / 2;
                } else if (const auto adjustment = rspAdjustment(code + at, insn)) {
                    if (*adjustment < 0) rbpFrameBytes += -*adjustment;
                } else if (use.RbpBased && !use.RbpIndexed && !(!info.IsTwoByteOpcode && info.Opcode == 0x8d) && use.RbpDisp < -rbpFrameBytes) {
                    belowRsp = true;
                }
            }
        });
        if (!first) return;
        ++report.UncoveredRanges;
        report.UncoveredBytes += last - *first;
        if (plt) ++report.UncoveredPltRanges;
        if (belowRsp) {
            ++report.UncoveredBelowRsp;
            report.UncoveredBelowRspAddresses.push_back(ph.MappedAddress + begin + *first);
            report.Unframed.push_back({ph.MappedAddress + begin + *first, ph.MappedAddress + begin + last, "code outside every function's bounds that accesses memory below rsp", "", std::nullopt});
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

std::vector<RedZoneFunction> SplitUncoveredCode(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<Domain::CodeRange>& data
) {
    std::vector<RedZoneFunction> pieces;
    const X64InstructionDecoder decoder;
    for (const auto& ph : codeSegments) {
        const auto segOffset = static_cast<std::size_t>(ph.Offset);
        const auto segSize = static_cast<std::size_t>(ph.FileSize);
        if (segOffset > fileBytes.size() || segSize > fileBytes.size() - segOffset) continue;
        const auto* seg = fileBytes.data() + segOffset;
        std::vector<std::pair<std::size_t, std::size_t>> dataSpans;
        const auto addTo = [&](std::vector<std::pair<std::size_t, std::size_t>>& out, const std::uint64_t begin, const std::uint64_t end) {
            if (end <= begin || end <= ph.MappedAddress || (begin >= ph.MappedAddress && begin - ph.MappedAddress >= segSize)) return;
            out.emplace_back(
                begin <= ph.MappedAddress ? std::size_t{0} : static_cast<std::size_t>(begin - ph.MappedAddress),
                static_cast<std::size_t>(std::min<std::uint64_t>(end - ph.MappedAddress, segSize))
            );
        };
        for (const auto& range : data) addTo(dataSpans, range.Begin, range.End);
        std::sort(dataSpans.begin(), dataSpans.end());
        std::vector<std::uint64_t> callTargetBits((segSize + 63) / 64, 0);
        const auto scanCalls = [&](const std::size_t begin, const std::size_t end) {
            walkUncovered(seg + begin, end - begin, decoder, [&](const std::size_t at, const DecodedInstructionInfo& info) {
                if (info.Length == 0 || info.FlowKind != ControlFlowKind::Call || !info.HasBranchTarget || info.HasRipRelativeDisp) return;
                const auto target = static_cast<std::int64_t>(begin + at + info.Length) + info.BranchDisp;
                if (target >= 0 && static_cast<std::size_t>(target) < segSize) {
                    const auto index = static_cast<std::size_t>(target);
                    callTargetBits[index >> 6] |= (std::uint64_t{1} << (index & 63));
                }
            });
        };
        {
            std::size_t cursor = 0;
            for (const auto& [begin, end] : dataSpans) {
                if (begin > cursor) scanCalls(cursor, begin);
                cursor = std::max(cursor, end);
            }
            if (cursor < segSize) scanCalls(cursor, segSize);
        }
        const auto isCallTarget = [&](const std::size_t offset) {
            return offset < segSize && (callTargetBits[offset >> 6] & (std::uint64_t{1} << (offset & 63))) != 0;
        };
        std::vector<std::pair<std::size_t, std::size_t>> spans = dataSpans;
        for (const auto& function : functions) addTo(spans, function.Begin, function.End);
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
    std::sort(ordered.begin(), ordered.end(), [](const auto* lhs, const auto* rhs) {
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

    for (const auto* edit : ordered) {
        auto& site = sites[edit->Site];
        if (edit->ReplacedLength != 0) {
            const auto growth = edit->Bytes.size() - edit->ReplacedLength;
            if (site.ReturnBranchOffset + kJumpBytes == site.Body.size())
                site.Body.resize(site.Body.size() + growth, 0);
            const auto body = site.Body.begin();
            const auto branch = body + static_cast<std::ptrdiff_t>(site.ReturnBranchOffset);
            std::move_backward(branch, branch + kJumpBytes, branch + kJumpBytes + growth);
            site.ReturnBranchOffset += growth;
        }
        std::copy(edit->Bytes.begin(), edit->Bytes.end(), site.Body.begin() + static_cast<std::ptrdiff_t>(edit->BodyOffset));
    }
}

std::vector<TrampolineSite> FrameRedZoneFunctions(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<TrampolineSite>& existing,
    RedZoneFrameReport& report,
    std::vector<RedZoneDisplacement>& displacements,
    const std::vector<Domain::CodeRange>& data,
    const bool relocateRefused,
    const std::vector<Domain::ProgramHeader>& tableSegments,
    const RedZoneStoreGuards* storeGuards,
    const std::map<std::uint64_t, std::uint64_t>& relativeAddends
) {
    std::vector<TrampolineSite> sites;
    for (const auto& ph : codeSegments) {
        frameSegment(fileBytes, ph, functions, data, existing, codeSegments, tableSegments, storeGuards, relativeAddends, sites, displacements, report, relocateRefused);
        measureUncovered(fileBytes, ph, functions, data, report);
    }
    return sites;
}

}
