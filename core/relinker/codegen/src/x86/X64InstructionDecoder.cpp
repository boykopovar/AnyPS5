#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/x86/X64OpcodeConstants.hpp>
#include <codegen/CodegenException.hpp>
#include <array>
#include <cstring>

namespace Codegen {

namespace {

using namespace X64OpcodeConstants;

constexpr std::size_t kMaxInstructionLength = 15;

enum PrefixKind : std::uint8_t {
    PrefixNone = 0,
    PrefixRex = 1,
    PrefixOther = 2,
    PrefixOpSize = 3,
    PrefixAddrSize = 4,
    PrefixRepneKind = 5,
    PrefixRepKind = 6,
    PrefixFsGs = 7,
};

enum ImmKind : std::uint16_t {
    ImmNone = 0,
    Imm8 = 1,
    Imm16 = 2,
    ImmEnter = 3,
    ImmOpSize = 4,
    ImmMoffs = 5,
    ImmMovReg = 6,
    ImmGrp3Byte = 7,
    ImmGrp3Word = 8,
};

constexpr std::uint16_t kImmMask = 0x0Fu;
constexpr std::uint16_t kFlagHasModRm = 1u << 4;
constexpr std::uint16_t kFlagRelBranch = 1u << 5;
constexpr std::uint16_t kFlagRel32 = 1u << 6;
constexpr std::uint16_t kFlagCall = 1u << 7;
constexpr std::uint16_t kFlagJmp = 1u << 8;
constexpr std::uint16_t kFlagReturn = 1u << 9;
constexpr std::uint16_t kFlagImplicitMem = 1u << 10;
constexpr std::uint16_t kFlagClearSeg = 1u << 11;
constexpr std::uint16_t kFlagNoMem = 1u << 12;
constexpr std::uint16_t kFlagSpecialEscape = 1u << 13;
constexpr std::uint16_t kFlagGrp5 = 1u << 14;

constexpr std::uint16_t kTwoFlagHasModRm = 1u << 4;
constexpr std::uint16_t kTwoFlagSse4aPrefix = 1u << 5;
constexpr std::uint16_t kTwoFlagRegOnlyModRm = 1u << 6;
constexpr std::uint16_t kTwoFlagRelBranch = 1u << 7;
constexpr std::uint16_t kTwoFlagTrap = 1u << 8;
constexpr std::uint16_t kTwoFlagNoMem = 1u << 9;
constexpr std::uint16_t kTwoFlagSpecialMem = 1u << 10;
constexpr std::uint16_t kTwoFlagThreeByte = 1u << 11;

constexpr std::uint8_t kModRmSibBit = 1u << 0;
constexpr std::uint8_t kModRmSibBase5Disp32Bit = 1u << 1;
constexpr std::uint8_t kModRmMemBit = 1u << 2;
constexpr std::uint8_t kModRmRipRelBit = 1u << 3;
constexpr std::uint8_t kModRmDispShift = 4;

constexpr std::array<std::uint8_t, 16> kFastBaseImm{
    0, 1, 2, 3, 4, 8, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

consteval std::array<std::uint8_t, 256> _makePrefixTable() {
    std::array<std::uint8_t, 256> table{};
    for (unsigned b = RexMin; b <= RexMax; ++b)
        table[b] = PrefixRex;
    table[PrefixLock] = PrefixOther;
    table[PrefixSegCs] = PrefixOther;
    table[PrefixSegSs] = PrefixOther;
    table[PrefixSegDs] = PrefixOther;
    table[PrefixSegEs] = PrefixOther;
    table[PrefixOperandSize] = PrefixOpSize;
    table[PrefixAddressSize] = PrefixAddrSize;
    table[PrefixRepne] = PrefixRepneKind;
    table[PrefixRep] = PrefixRepKind;
    table[PrefixSegFs] = PrefixFsGs;
    table[PrefixSegGs] = PrefixFsGs;
    return table;
}

consteval std::array<std::uint8_t, 256> _makeModRmTable() {
    std::array<std::uint8_t, 256> table{};
    for (unsigned m = 0; m < 256; ++m) {
        const unsigned mod = (m >> ModRmModShift) & ModRmModMask;
        const unsigned rm = m & ModRmRmMask;
        std::uint8_t v = 0;
        if (mod != ModRmModRegister) {
            v |= kModRmMemBit;
            if (rm == ModRmRmSibPresent) {
                v |= kModRmSibBit;
                if (mod == ModRmModIndirect)
                    v |= kModRmSibBase5Disp32Bit;
            }
        }
        std::uint8_t disp = 0;
        if (mod == ModRmModDisp8) {
            disp = Disp8Size;
        } else if (mod == ModRmModDisp32) {
            disp = Disp32Size;
        } else if (mod == ModRmModIndirect && rm == ModRmRmRipRelative) {
            disp = Disp32Size;
            v |= kModRmRipRelBit;
        }
        v |= static_cast<std::uint8_t>(disp << kModRmDispShift);
        table[m] = v;
    }
    return table;
}

consteval std::array<std::uint16_t, 256> _makeOneByteTable() {
    std::array<std::uint16_t, 256> table{};
    for (unsigned op = 0; op < 256; ++op) {
        std::uint16_t entry = 0;
        if ((op >= OneByteModRmRangeAMin && op <= OneByteModRmRangeAMax) ||
            (op >= OneByteModRmRangeBMin && op <= OneByteModRmRangeBMax) ||
            (op >= OneByteModRmRangeCMin && op <= OneByteModRmRangeCMax) ||
            (op >= OneByteModRmRangeDMin && op <= OneByteModRmRangeDMax) ||
            (op >= OneByteModRmRangeEMin && op <= OneByteModRmRangeEMax) ||
            (op >= OneByteModRmRangeFMin && op <= OneByteModRmRangeFMax) ||
            (op >= OneByteModRmRangeGMin && op <= OneByteModRmRangeGMax) ||
            (op >= OneByteModRmRangeHMin && op <= OneByteModRmRangeHMax) ||
            op == OneByteArpl || op == OneByteMovsxd ||
            (op >= OneByteModRmRangeIMin && op <= OneByteModRmRangeIMax) ||
            op == OneByteGrp2Rm8Imm8 || op == OneByteGrp2RmImm8 ||
            op == OneByteMovImm8 || op == OneByteMovImm32 ||
            op == OneByteImm32AluCmp || op == OneByteImm8Grp1 ||
            op == OneByteImm8AluCmp ||
            op == OneByteImulRm32Imm32 || op == OneByteImulRm32Imm8 ||
            op == OneByteShiftRm8By1 || op == OneByteShiftRmBy1 ||
            op == OneByteShiftRm8ByCl || op == OneByteShiftRmByCl ||
            op == OneByteTestGrp3Rm8 || op == OneByteTestGrp3Rm ||
            op == OneByteIncDecRm8 || op == OneByteGrp5Rm ||
            (op >= OneByteModRmRangeJMin && op <= OneByteModRmRangeJMax) ||
            (op >= OneByteX87Min && op <= OneByteX87Max)) {
            entry |= kFlagHasModRm;
        }

        std::uint16_t imm = ImmNone;
        if (op == OneByteImm8AluOrGrp3 || op == OneByteImm8AluCmp ||
            op == OneByteImm8AddAl || op == OneByteImm8OrAl ||
            op == OneByteImm8AdcAl || op == OneByteImm8SbbAl ||
            op == OneByteImm8AndAl || op == OneByteImm8SubAl ||
            op == OneByteImm8XorAl || op == OneByteImm8CmpAl ||
            op == OneByteGrp2Rm8Imm8 || op == OneByteGrp2RmImm8 ||
            (op >= OneByteMovImm8RegMin && op <= OneByteMovImm8RegMax) ||
            op == OneBytePushImm8 ||
            op == OneByteTestAlImm8 ||
            op == OneByteImm8Grp1 || op == OneByteImulRm32Imm8) {
            imm = Imm8;
        } else if (op == OneByteImm32AluCmp || op == OneByteMovImm32 ||
                   op == OneByteImulRm32Imm32 ||
                   op == OneByteImm32AddEax || op == OneByteImm32OrEax ||
                   op == OneByteImm32AdcEax || op == OneByteImm32SbbEax ||
                   op == OneByteImm32AndEax || op == OneByteImm32SubEax ||
                   op == OneByteImm32XorEax || op == OneByteImm32CmpEax ||
                   op == OneBytePushImm32 ||
                   op == OneByteTestEaxImm32) {
            imm = ImmOpSize;
        } else if (op >= OneByteMovImm32RegMin && op <= OneByteMovImm32RegMax) {
            imm = ImmMovReg;
        }

        if (op >= OneByteJccRel8Min && op <= OneByteJccRel8Max) {
            imm = Imm8;
            entry |= kFlagRelBranch;
        }
        if (op == OneByteCallRel32) {
            imm = ImmOpSize;
            entry |= kFlagRelBranch | kFlagRel32 | kFlagCall;
        }
        if (op == OneByteJmpRel32) {
            imm = ImmOpSize;
            entry |= kFlagRelBranch | kFlagRel32 | kFlagJmp;
        }
        if (op == OneByteJmpRel8) {
            imm = Imm8;
            entry |= kFlagRelBranch | kFlagJmp;
        }
        if (op == OneByteJrcxz || (op >= OneByteLoop && op <= OneByteLoopMax)) {
            imm = Imm8;
            entry |= kFlagRelBranch;
        }
        if ((op >= OneByteInOutImm8Min && op <= OneByteInOutImm8Max) || op == OneByteInt) {
            imm = Imm8;
        }
        if (op == OneByteRetImm16 || op == OneByteRetFarImm16) {
            imm = Imm16;
            entry |= kFlagReturn;
        }
        if (op == 0xC3 || op == 0xCB) {
            entry |= kFlagReturn;
        }
        if (op == OneByteEnter) {
            imm = ImmEnter;
        }
        if (op >= OneByteMovMoffsMin && op <= OneByteMovMoffsMax) {
            imm = ImmMoffs;
        }
        if (op == OneByteTestGrp3Rm8) {
            imm = ImmGrp3Byte;
        } else if (op == OneByteTestGrp3Rm) {
            imm = ImmGrp3Word;
        }

        if ((op >= 0x6C && op <= 0x6F) || (op >= 0xA0 && op <= 0xA7) ||
            (op >= 0xAA && op <= 0xAF) || op == 0xD7) {
            entry |= kFlagImplicitMem;
        }
        if (op == 0x6C || op == 0x6D || op == 0xAA || op == 0xAB || op == 0xAE || op == 0xAF) {
            entry |= kFlagClearSeg;
        }
        if (op == OneByteLea) {
            entry |= kFlagNoMem;
        }
        if (op == OneByteGrp5Rm) {
            entry |= kFlagGrp5;
        }
        if (op == TwoByteOpcodeEscape || op == OneByteVex2 || op == OneByteVex3 ||
            op == EvexPrefix || op == XopPrefix) {
            entry |= kFlagSpecialEscape;
        }

        table[op] = static_cast<std::uint16_t>(entry | imm);
    }
    return table;
}

consteval std::array<std::uint16_t, 256> _makeTwoByteTable() {
    std::array<std::uint16_t, 256> table{};
    for (unsigned op = 0; op < 256; ++op) {
        std::uint16_t entry = 0;
        std::uint16_t imm = ImmNone;

        if (op == ThreeByteEscape38 || op == ThreeByteEscape3A) {
            entry |= kTwoFlagThreeByte | kTwoFlagHasModRm;
            if (op == ThreeByteEscape3A)
                imm = Imm8;
        } else if (op == TwoByteExtrqInsertqImm8Imm8) {
            entry |= kTwoFlagHasModRm | kTwoFlagSse4aPrefix;
            imm = Imm16;
        } else if (op == TwoByteExtrqInsertqModRm) {
            entry |= kTwoFlagHasModRm | kTwoFlagSse4aPrefix;
        } else if (op >= TwoByteJccRel32Min && op <= TwoByteJccRel32Max) {
            imm = ImmOpSize;
            entry |= kTwoFlagRelBranch;
        } else if (op == TwoByteMovImm8ModRm || op == TwoByte3DNow) {
            entry |= kTwoFlagHasModRm;
            imm = Imm8;
        } else if (op >= TwoByteShiftImm8Min && op <= TwoByteShiftImm8Max) {
            entry |= kTwoFlagHasModRm;
            imm = Imm8;
        } else if (op == TwoByteShldImm8 || op == TwoByteShrdImm8 ||
                   op == TwoByteShufpsImm8 || op == TwoByteShufpdImm8 ||
                   op == TwoBytePextrw || op == TwoBytePinsrw) {
            entry |= kTwoFlagHasModRm;
            imm = Imm8;
        } else if (op == TwoByteShldCl || op == TwoByteShrdCl ||
                   op == TwoBytePopcnt || op == TwoByteUd1 || op == TwoByteUd0 || op == TwoByteBtc ||
                   op == TwoBytePrefetchw || op == TwoByteXaddRm8 ||
                   op == TwoByteMovnti || op == TwoByteGrp6 ||
                   op == TwoByteLar || op == TwoByteLsl ||
                   (op >= TwoByteMovCrDrMin && op <= TwoByteMovCrDrMax)) {
            entry |= kTwoFlagHasModRm;
        } else if ((op >= TwoByteCmovRangeMin && op <= TwoByteCmovRangeMax) ||
                   (op >= TwoByteModRmRangeAMin && op <= TwoByteModRmRangeAMax) ||
                   op == TwoByteBts ||
                   (op >= TwoByteModRmRangeBMin && op <= TwoByteModRmRangeBMax) ||
                   (op >= TwoByteModRmRangeCMin && op <= TwoByteModRmRangeCMax) ||
                   (op >= TwoByteModRmRangeDMin && op <= TwoByteModRmRangeDMax) ||
                   (op >= TwoByteModRmRangeEMin && op <= TwoByteModRmRangeEMax) ||
                   (op >= TwoByteModRmRangeGMin && op <= TwoByteModRmRangeGMax && op != TwoByteEmms) ||
                   (op >= TwoByteModRmRangeHMin && op <= TwoByteModRmRangeHMax) ||
                   (op >= TwoByteModRmRangeIMin && op <= TwoByteModRmRangeIMax) ||
                   (op >= TwoBytePrefetchGrpMin && op <= TwoBytePrefetchGrpMax) ||
                   (op >= TwoByteSetccMin && op <= TwoByteSetccMax) ||
                   op == TwoByteImulRmModRm ||
                   op == TwoByteGrp7 ||
                   op == TwoByteGrp15 ||
                   op == TwoByteXadd ||
                   op == TwoByteGrp9 ||
                   op == TwoByteNopModRm || op == TwoByteEndbr) {
            entry |= kTwoFlagHasModRm;
        }

        if (op >= TwoByteMovCrDrMin && op <= TwoByteMovCrDrMax)
            entry |= kTwoFlagRegOnlyModRm;
        if (op == 0x0B || op == TwoByteUd1 || op == TwoByteUd0)
            entry |= kTwoFlagTrap;
        if (op == TwoByteNopModRm)
            entry |= kTwoFlagNoMem;
        if (op == TwoByteMaskmov || op == TwoByteGrp7 || op == TwoByteGrp15)
            entry |= kTwoFlagSpecialMem;

        table[op] = static_cast<std::uint16_t>(entry | imm);
    }
    return table;
}

constexpr auto kPrefixTable = _makePrefixTable();
constexpr auto kModRmTable = _makeModRmTable();
constexpr auto kOneByteTable = _makeOneByteTable();
constexpr auto kTwoByteTable = _makeTwoByteTable();

inline std::size_t _fastOneByteImm(const std::uint16_t immKind, const bool rexW, const std::uint8_t modrm) {
    std::size_t imm = kFastBaseImm[immKind];
    if (immKind >= ImmMovReg) [[unlikely]] {
        if (immKind == ImmMovReg) {
            imm = rexW ? ImmSize64 : ImmSize32;
        } else {
            const std::uint8_t reg = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
            if (reg <= Grp3RegTestMax)
                imm = immKind == ImmGrp3Byte ? ImmSize8 : ImmSize32;
        }
    }
    return imm;
}

inline std::size_t _slowOneByteImm(const std::uint16_t immKind, const std::size_t opImm, const bool rexW, const bool addr32, const std::uint8_t modrmReg) {
    switch (immKind) {
    case ImmNone: return ImmSizeNone;
    case Imm8: return ImmSize8;
    case Imm16: return ImmSize16;
    case ImmEnter: return ImmSizeEnter;
    case ImmOpSize: return opImm;
    case ImmMoffs: return addr32 ? ImmSize32 : ImmSize64;
    case ImmMovReg: return rexW ? ImmSize64 : opImm;
    case ImmGrp3Byte: return modrmReg <= Grp3RegTestMax ? ImmSize8 : ImmSizeNone;
    case ImmGrp3Word: return modrmReg <= Grp3RegTestMax ? opImm : ImmSizeNone;
    default: return ImmSizeNone;
    }
}

inline std::size_t _modRmTailUnchecked(const std::uint8_t* data, const std::size_t modrmPos) {
    const std::uint8_t m = kModRmTable[data[modrmPos]];
    const std::size_t hasSib = m & kModRmSibBit;
    const std::size_t sibDisp = ((m & kModRmSibBase5Disp32Bit) != 0 && (data[modrmPos + 1] & SibBaseMask) == SibBaseDisp32) ? Disp32Size : 0;
    return 1 + hasSib + sibDisp + (m >> kModRmDispShift);
}

inline std::size_t _modRmTailChecked(const std::uint8_t* data, const std::size_t available, const std::size_t modrmPos) {
    if (modrmPos >= available)
        throw CodegenException("Instruction truncated before ModRM byte");
    const std::uint8_t m = kModRmTable[data[modrmPos]];
    std::size_t tail = 1 + (m >> kModRmDispShift);
    if ((m & kModRmSibBit) != 0) {
        if (modrmPos + 1 >= available)
            throw CodegenException("Instruction truncated before SIB byte");
        tail += 1;
        if ((m & kModRmSibBase5Disp32Bit) != 0 && (data[modrmPos + 1] & SibBaseMask) == SibBaseDisp32)
            tail += Disp32Size;
    }
    return tail;
}

std::size_t _decodeSlow(const std::uint8_t* data, std::size_t available) {
    std::size_t pos = 0;
    std::uint8_t rex = 0;
    bool operandSizeOverride = false;
    bool addressSizeOverride = false;
    bool repnePrefix = false;

    while (pos < available) {
        if (pos == kMaxInstructionLength)
            throw CodegenException("Instruction exceeds 15 bytes");
        const std::uint8_t b = data[pos];
        const std::uint8_t kind = kPrefixTable[b];
        if (kind == PrefixNone)
            break;
        if (kind == PrefixRex) {
            rex = b;
            ++pos;
            continue;
        }
        if (kind == PrefixOpSize) operandSizeOverride = true;
        else if (kind == PrefixAddrSize) addressSizeOverride = true;
        else if (kind == PrefixRepneKind) repnePrefix = true;
        rex = 0;
        ++pos;
    }

    if (pos >= available)
        throw CodegenException("Instruction truncated after prefixes");

    const bool rexW = (rex & RexWBit) != 0;
    const std::size_t opImm = operandSizeOverride && !rexW ? ImmSize16 : ImmSize32;
    const std::uint8_t opcode = data[pos++];
    const std::uint16_t desc = kOneByteTable[opcode];

    if ((desc & kFlagSpecialEscape) == 0) {
        const std::uint16_t immKind = desc & kImmMask;
        if ((desc & kFlagHasModRm) == 0) {
            const std::size_t total = pos + _slowOneByteImm(immKind, opImm, rexW, addressSizeOverride, 0);
            if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
            if (total > available) throw CodegenException("Instruction truncated in immediate operand");
            return total;
        }
        const std::size_t tail = _modRmTailChecked(data, available, pos);
        const std::uint8_t reg = static_cast<std::uint8_t>((data[pos] >> ModRmRegShift) & ModRmRegMask);
        const std::size_t total = pos + tail + _slowOneByteImm(immKind, opImm, rexW, addressSizeOverride, reg);
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");
        return total;
    }

    if (opcode == TwoByteOpcodeEscape) {
        if (pos >= available)
            throw CodegenException("Instruction truncated after two-byte opcode escape");
        const std::uint8_t op2 = data[pos++];
        const std::uint16_t desc2 = kTwoByteTable[op2];
        if ((desc2 & kTwoFlagThreeByte) != 0) {
            if (pos >= available)
                throw CodegenException("Instruction truncated after three-byte opcode escape");
            ++pos;
        } else if ((desc2 & kTwoFlagSse4aPrefix) != 0 && !operandSizeOverride && !repnePrefix) {
            throw CodegenException(op2 == TwoByteExtrqInsertqImm8Imm8
                ? "Unsupported 0F 78 opcode without SSE4A prefix"
                : "Unsupported 0F 79 opcode without SSE4A prefix");
        }
        const std::uint16_t immKind = desc2 & kImmMask;
        const std::size_t imm = immKind == ImmOpSize ? opImm : immKind;
        if ((desc2 & kTwoFlagHasModRm) == 0) {
            const std::size_t total = pos + imm;
            if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
            if (total > available) throw CodegenException("Instruction truncated in immediate operand");
            return total;
        }
        const std::size_t tail = (desc2 & kTwoFlagRegOnlyModRm) != 0
            ? (pos < available ? std::size_t{1} : throw CodegenException("Instruction truncated before ModRM byte"))
            : _modRmTailChecked(data, available, pos);
        const std::size_t total = pos + tail + imm;
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");
        return total;
    }

    if (opcode == XopPrefix && (pos >= available || (data[pos] & Vex3MapMask) < XopMapMin)) {
        const std::size_t total = pos + _modRmTailChecked(data, available, pos);
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");
        return total;
    }

    bool vexPresent = false;
    bool evexPresent = false;
    std::uint8_t vexMap = 0;
    std::uint8_t xopMap = 0;
    if (opcode == OneByteVex2) {
        if (pos >= available) throw CodegenException("Instruction truncated after VEX2 prefix");
        vexPresent = true;
        vexMap = 1;
        pos += 1;
    } else if (opcode == OneByteVex3) {
        if (pos + 1 >= available) throw CodegenException("Instruction truncated after VEX3 prefix");
        vexPresent = true;
        vexMap = static_cast<std::uint8_t>(data[pos] & Vex3MapMask);
        pos += 2;
    } else if (opcode == XopPrefix) {
        if (pos + 1 >= available) throw CodegenException("Instruction truncated after XOP prefix");
        xopMap = static_cast<std::uint8_t>(data[pos] & Vex3MapMask);
        pos += 2;
    } else {
        if (pos + 2 >= available) throw CodegenException("Instruction truncated after EVEX prefix");
        evexPresent = true;
        vexMap = static_cast<std::uint8_t>(data[pos] & EvexMapMask);
        pos += 3;
    }

    if (pos >= available)
        throw CodegenException("Instruction truncated after VEX prefix");
    const std::uint8_t vectorOpcode = data[pos++];
    const bool vectorImm = vexMap == 1 && ((vectorOpcode >= 0x70 && vectorOpcode <= 0x73) ||
        vectorOpcode == 0xC2 || vectorOpcode == 0xC4 || vectorOpcode == 0xC5 || vectorOpcode == 0xC6);

    bool hasModRm = true;
    std::size_t imm = ImmSizeNone;
    if (xopMap != 0) {
        if (xopMap == XopMap8) imm = ImmSize8;
        else if (xopMap == XopMapA) imm = ImmSize32;
    } else if (vexPresent) {
        if (vexMap == 1 && vectorOpcode >= VexNoModRmMin && vectorOpcode <= VexNoModRmMax)
            hasModRm = false;
        else if (vexMap == Vex3Map0F3A || vectorImm)
            imm = ImmSize8;
    } else if (evexPresent) {
        if (vexMap == EvexMap0F3A || vectorImm)
            imm = ImmSize8;
    }

    if (!hasModRm) {
        const std::size_t total = pos + imm;
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in immediate operand");
        return total;
    }

    const std::size_t total = pos + _modRmTailChecked(data, available, pos) + imm;
    if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
    if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");
    return total;
}

DecodedInstructionInfo _decodeInfoSlow(const std::uint8_t* data, std::size_t available) {
    DecodedInstructionInfo info{};
    std::size_t pos = 0;
    std::uint8_t rex = 0;
    bool operandSizeOverride = false;
    bool addressSizeOverride = false;
    bool repnePrefix = false;
    bool repPrefix = false;

    while (pos < available) {
        if (pos == kMaxInstructionLength)
            throw CodegenException("Instruction exceeds 15 bytes");
        const std::uint8_t b = data[pos];
        const std::uint8_t kind = kPrefixTable[b];
        if (kind == PrefixNone)
            break;
        if (kind == PrefixRex) {
            rex = b;
            ++pos;
            continue;
        }
        if (kind == PrefixOpSize) operandSizeOverride = true;
        else if (kind == PrefixAddrSize) { addressSizeOverride = true; info.AddressSize32 = true; }
        else if (kind == PrefixRepneKind) repnePrefix = true;
        else if (kind == PrefixRepKind) repPrefix = true;
        else if (kind == PrefixFsGs) info.SegmentPrefix = b;
        rex = 0;
        ++pos;
    }

    if (pos >= available)
        throw CodegenException("Instruction truncated after prefixes");

    info.RexPrefix = rex;
    info.OpcodeOffset = pos;
    const bool rexW = (rex & RexWBit) != 0;
    const std::size_t opImm = operandSizeOverride && !rexW ? ImmSize16 : ImmSize32;
    const std::uint8_t opcode = data[pos++];
    const std::uint16_t desc = kOneByteTable[opcode];

    if ((desc & kFlagSpecialEscape) == 0) {
        const std::uint16_t immKind = desc & kImmMask;
        info.Opcode = opcode;
        if ((desc & kFlagHasModRm) == 0) {
            const std::size_t total = pos + _slowOneByteImm(immKind, opImm, rexW, addressSizeOverride, 0);
            if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
            if (total > available) throw CodegenException("Instruction truncated in immediate operand");
            info.Length = total;
            if ((desc & kFlagRelBranch) != 0) {
                if (operandSizeOverride && !rexW) {
                    info.TruncatesBranchTarget = true;
                    info.FlowKind = (desc & kFlagCall) != 0
                        ? ControlFlowKind::Call
                        : ((desc & kFlagJmp) != 0 ? ControlFlowKind::UnconditionalJump : ControlFlowKind::ConditionalBranch);
                    return info;
                }
                info.HasBranchTarget = true;
                if ((desc & kFlagRel32) != 0) {
                    std::int32_t disp = 0;
                    std::memcpy(&disp, data + pos, 4);
                    info.BranchDisp = disp;
                    info.FlowKind = (desc & kFlagCall) != 0 ? ControlFlowKind::Call : ControlFlowKind::UnconditionalJump;
                } else {
                    info.BranchDisp = static_cast<std::int8_t>(data[pos]);
                    info.FlowKind = (desc & kFlagJmp) != 0 ? ControlFlowKind::UnconditionalJump : ControlFlowKind::ConditionalBranch;
                }
                return info;
            }
            if ((desc & kFlagReturn) != 0) {
                info.FlowKind = ControlFlowKind::Return;
                return info;
            }
            if ((desc & kFlagImplicitMem) != 0) info.HasMemoryOperand = true;
            if ((desc & kFlagClearSeg) != 0) info.SegmentPrefix = 0;
            info.FlowKind = ControlFlowKind::Sequential;
            return info;
        }

        const std::size_t tail = _modRmTailChecked(data, available, pos);
        const std::uint8_t modrm = data[pos];
        const std::uint8_t reg = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
        const std::size_t total = pos + tail + _slowOneByteImm(immKind, opImm, rexW, addressSizeOverride, reg);
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");

        info.Length = total;
        info.HasModRm = true;
        info.ModRmByte = modrm;
        info.ModRmOffset = pos;
        info.ModRmRegField = reg;
        const std::uint8_t m = kModRmTable[modrm];
        const bool isMem = (m & kModRmMemBit) != 0;
        const bool isRipRel = (m & kModRmRipRelBit) != 0;
        if (isRipRel) {
            info.HasRipRelativeDisp = true;
            info.RipRelativeDispOffset = pos + 1;
        }
        if ((desc & kFlagGrp5) != 0 && reg >= 2 && reg <= 5) {
            info.HasMemoryOperand = isMem;
            if (reg == 2) {
                info.FlowKind = isRipRel ? ControlFlowKind::Call : ControlFlowKind::IndirectCall;
            } else if (reg == 4) {
                if (isRipRel) {
                    std::int32_t disp = 0;
                    std::memcpy(&disp, data + pos + 1, 4);
                    info.FlowKind = ControlFlowKind::UnconditionalJump;
                    info.HasBranchTarget = true;
                    info.BranchDisp = disp;
                } else {
                    info.FlowKind = ControlFlowKind::IndirectJump;
                }
            } else {
                info.FlowKind = reg == 3 ? ControlFlowKind::IndirectCall : ControlFlowKind::IndirectJump;
            }
            return info;
        }
        if (isMem && (desc & kFlagNoMem) == 0) info.HasMemoryOperand = true;
        info.FlowKind = ControlFlowKind::Sequential;
        return info;
    }

    if (opcode == TwoByteOpcodeEscape) {
        if (pos >= available)
            throw CodegenException("Instruction truncated after two-byte opcode escape");
        const std::uint8_t op2 = data[pos++];
        const std::uint16_t desc2 = kTwoByteTable[op2];
        if ((desc2 & kTwoFlagThreeByte) != 0) {
            if (pos >= available)
                throw CodegenException("Instruction truncated after three-byte opcode escape");
            ++pos;
        } else if ((desc2 & kTwoFlagSse4aPrefix) != 0 && !operandSizeOverride && !repnePrefix) {
            throw CodegenException(op2 == TwoByteExtrqInsertqImm8Imm8
                ? "Unsupported 0F 78 opcode without SSE4A prefix"
                : "Unsupported 0F 79 opcode without SSE4A prefix");
        }
        const std::uint16_t immKind = desc2 & kImmMask;
        const std::size_t imm = immKind == ImmOpSize ? opImm : immKind;
        info.Opcode = op2;
        info.IsTwoByteOpcode = true;

        if ((desc2 & kTwoFlagHasModRm) == 0) {
            const std::size_t total = pos + imm;
            if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
            if (total > available) throw CodegenException("Instruction truncated in immediate operand");
            info.Length = total;
            if ((desc2 & kTwoFlagRelBranch) != 0) {
                if (operandSizeOverride && !rexW) {
                    info.TruncatesBranchTarget = true;
                    info.FlowKind = ControlFlowKind::ConditionalBranch;
                    return info;
                }
                std::int32_t disp = 0;
                std::memcpy(&disp, data + pos, 4);
                info.FlowKind = ControlFlowKind::ConditionalBranch;
                info.HasBranchTarget = true;
                info.BranchDisp = disp;
                return info;
            }
            if ((desc2 & kTwoFlagTrap) != 0) {
                info.FlowKind = ControlFlowKind::Trap;
                return info;
            }
            info.FlowKind = ControlFlowKind::Sequential;
            return info;
        }

        const bool regOnly = (desc2 & kTwoFlagRegOnlyModRm) != 0;
        const std::size_t tail = regOnly
            ? (pos < available ? std::size_t{1} : throw CodegenException("Instruction truncated before ModRM byte"))
            : _modRmTailChecked(data, available, pos);
        const std::size_t total = pos + tail + imm;
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");

        const std::uint8_t modrm = data[pos];
        const std::uint8_t reg = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
        const std::uint8_t m = regOnly ? 0 : kModRmTable[modrm];
        info.Length = total;
        info.HasModRm = true;
        info.ModRmByte = modrm;
        info.ModRmOffset = pos;
        info.ModRmRegField = reg;
        if ((m & kModRmMemBit) != 0 && (desc2 & kTwoFlagNoMem) == 0) info.HasMemoryOperand = true;
        if ((m & kModRmRipRelBit) != 0) {
            info.HasRipRelativeDisp = true;
            info.RipRelativeDispOffset = pos + 1;
        }
        if ((desc2 & kTwoFlagTrap) != 0) {
            info.FlowKind = ControlFlowKind::Trap;
            return info;
        }
        if ((desc2 & kTwoFlagSpecialMem) != 0) {
            const std::uint8_t rawMod = static_cast<std::uint8_t>((modrm >> ModRmModShift) & ModRmModMask);
            if (op2 == TwoByteMaskmov && rawMod == ModRmModRegister)
                info.HasMemoryOperand = true;
            else if (op2 == TwoByteGrp7 && (modrm == 0xC8 || modrm == 0xFA || modrm == 0xFC))
                info.HasMemoryOperand = true;
            else if (op2 == TwoByteGrp15 && repPrefix && reg == 6 && rawMod == ModRmModRegister)
                info.HasMemoryOperand = true;
        }
        info.FlowKind = ControlFlowKind::Sequential;
        return info;
    }

    if (opcode == XopPrefix && (pos >= available || (data[pos] & Vex3MapMask) < XopMapMin)) {
        const std::size_t tail = _modRmTailChecked(data, available, pos);
        const std::size_t total = pos + tail;
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");
        const std::uint8_t modrm = data[pos];
        const std::uint8_t m = kModRmTable[modrm];
        info.Length = total;
        info.Opcode = opcode;
        info.HasModRm = true;
        info.ModRmByte = modrm;
        info.ModRmOffset = pos;
        info.ModRmRegField = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
        if ((m & kModRmMemBit) != 0) info.HasMemoryOperand = true;
        if ((m & kModRmRipRelBit) != 0) {
            info.HasRipRelativeDisp = true;
            info.RipRelativeDispOffset = pos + 1;
        }
        info.FlowKind = ControlFlowKind::Sequential;
        return info;
    }

    bool vexPresent = false;
    bool evexPresent = false;
    std::uint8_t vexMap = 0;
    std::uint8_t xopMap = 0;
    if (opcode == OneByteVex2) {
        if (pos >= available) throw CodegenException("Instruction truncated after VEX2 prefix");
        vexPresent = true;
        vexMap = 1;
        pos += 1;
    } else if (opcode == OneByteVex3) {
        if (pos + 1 >= available) throw CodegenException("Instruction truncated after VEX3 prefix");
        vexPresent = true;
        vexMap = static_cast<std::uint8_t>(data[pos] & Vex3MapMask);
        pos += 2;
    } else if (opcode == XopPrefix) {
        if (pos + 1 >= available) throw CodegenException("Instruction truncated after XOP prefix");
        xopMap = static_cast<std::uint8_t>(data[pos] & Vex3MapMask);
        pos += 2;
    } else {
        if (pos + 2 >= available) throw CodegenException("Instruction truncated after EVEX prefix");
        evexPresent = true;
        vexMap = static_cast<std::uint8_t>(data[pos] & EvexMapMask);
        pos += 3;
    }

    if (pos >= available)
        throw CodegenException("Instruction truncated after VEX prefix");
    const std::uint8_t vectorOpcode = data[pos++];
    const bool vectorImm = vexMap == 1 && ((vectorOpcode >= 0x70 && vectorOpcode <= 0x73) ||
        vectorOpcode == 0xC2 || vectorOpcode == 0xC4 || vectorOpcode == 0xC5 || vectorOpcode == 0xC6);

    bool hasModRm = true;
    std::size_t imm = ImmSizeNone;
    if (xopMap != 0) {
        if (xopMap == XopMap8) imm = ImmSize8;
        else if (xopMap == XopMapA) imm = ImmSize32;
    } else if (vexPresent) {
        if (vexMap == 1 && vectorOpcode >= VexNoModRmMin && vectorOpcode <= VexNoModRmMax)
            hasModRm = false;
        else if (vexMap == Vex3Map0F3A || vectorImm)
            imm = ImmSize8;
    } else if (evexPresent) {
        if (vexMap == EvexMap0F3A || vectorImm)
            imm = ImmSize8;
    }

    if (!hasModRm) {
        const std::size_t total = pos + imm;
        if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
        if (total > available) throw CodegenException("Instruction truncated in immediate operand");
        info.Length = total;
        info.FlowKind = ControlFlowKind::Sequential;
        return info;
    }

    const std::size_t tail = _modRmTailChecked(data, available, pos);
    const std::size_t total = pos + tail + imm;
    if (total > kMaxInstructionLength) throw CodegenException("Instruction exceeds 15 bytes");
    if (total > available) throw CodegenException("Instruction truncated in displacement or immediate operand");

    const std::uint8_t modrm = data[pos];
    const std::uint8_t m = kModRmTable[modrm];
    info.Length = total;
    info.HasModRm = true;
    info.ModRmByte = modrm;
    info.ModRmOffset = pos;
    info.ModRmRegField = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
    if ((m & kModRmMemBit) != 0) info.HasMemoryOperand = true;
    if ((m & kModRmRipRelBit) != 0) {
        info.HasRipRelativeDisp = true;
        info.RipRelativeDispOffset = pos + 1;
    }
    if (vexPresent && vexMap == 1 && vectorOpcode == TwoByteMaskmov && (m & kModRmMemBit) == 0)
        info.HasMemoryOperand = true;
    info.FlowKind = ControlFlowKind::Sequential;
    return info;
}

}

std::size_t X64InstructionDecoder::Decode(const std::uint8_t* data, std::size_t available) const {
    if (available >= kMaxInstructionLength) [[likely]] {
        const std::uint8_t b0 = data[0];
        const std::size_t hasRex = (b0 & 0xF0u) == 0x40u ? 1u : 0u;
        const std::uint8_t opcode = data[hasRex];
        if (kPrefixTable[opcode] == PrefixNone) [[likely]] {
            const std::uint16_t desc = kOneByteTable[opcode];
            if ((desc & kFlagSpecialEscape) == 0) [[likely]] {
                const std::size_t pos = hasRex + 1;
                const std::uint16_t immKind = desc & kImmMask;
                const bool rexW = hasRex != 0 && (b0 & RexWBit) != 0;
                const std::size_t tail = _modRmTailUnchecked(data, pos);
                const std::size_t modRmBytes = (desc & kFlagHasModRm) != 0 ? tail : 0;
                return pos + modRmBytes + _fastOneByteImm(immKind, rexW, data[pos]);
            }
            if (opcode == TwoByteOpcodeEscape) {
                const std::uint8_t op2 = data[hasRex + 1];
                const std::uint16_t desc2 = kTwoByteTable[op2];
                if ((desc2 & (kTwoFlagSse4aPrefix | kTwoFlagRegOnlyModRm)) == 0) [[likely]] {
                    const std::size_t pos = hasRex + 2 + ((desc2 & kTwoFlagThreeByte) != 0 ? 1u : 0u);
                    const std::size_t tail = _modRmTailUnchecked(data, pos);
                    const std::size_t modRmBytes = (desc2 & kTwoFlagHasModRm) != 0 ? tail : 0;
                    return pos + modRmBytes + kFastBaseImm[desc2 & kImmMask];
                }
            }
        }
    }
    return _decodeSlow(data, available);
}

DecodedInstructionInfo X64InstructionDecoder::DecodeInstruction(const std::uint8_t* data, std::size_t available) const {
    if (available >= kMaxInstructionLength) [[likely]] {
        const std::uint8_t b0 = data[0];
        const std::size_t hasRex = (b0 & 0xF0u) == 0x40u ? 1u : 0u;
        const std::uint8_t opcode = data[hasRex];
        if (kPrefixTable[opcode] == PrefixNone) [[likely]] {
            const std::uint16_t desc = kOneByteTable[opcode];
            if ((desc & kFlagSpecialEscape) == 0) [[likely]] {
                DecodedInstructionInfo info{};
                const std::size_t pos = hasRex + 1;
                const std::uint8_t rex = hasRex != 0 ? b0 : 0;
                const bool rexW = (rex & RexWBit) != 0;
                const std::uint16_t immKind = desc & kImmMask;
                const std::uint8_t modrm = data[pos];
                const std::uint8_t m = kModRmTable[modrm];
                const std::size_t tail = _modRmTailUnchecked(data, pos);
                const bool hasModRm = (desc & kFlagHasModRm) != 0;
                const std::size_t imm = _fastOneByteImm(immKind, rexW, modrm);
                info.Length = pos + (hasModRm ? tail : 0) + imm;
                info.OpcodeOffset = hasRex;
                info.Opcode = opcode;
                info.RexPrefix = rex;

                if ((desc & (kFlagRelBranch | kFlagReturn | kFlagGrp5)) == 0) [[likely]] {
                    const std::uint8_t reg = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
                    const bool isMem = (m & kModRmMemBit) != 0;
                    const bool isRipRel = hasModRm && (m & kModRmRipRelBit) != 0;
                    info.HasModRm = hasModRm;
                    info.ModRmByte = hasModRm ? modrm : 0;
                    info.ModRmOffset = hasModRm ? pos : 0;
                    info.ModRmRegField = hasModRm ? reg : 0;
                    info.HasMemoryOperand = hasModRm ? (isMem && (desc & kFlagNoMem) == 0) : ((desc & kFlagImplicitMem) != 0);
                    info.HasRipRelativeDisp = isRipRel;
                    info.RipRelativeDispOffset = isRipRel ? (pos + 1) : 0;
                    info.FlowKind = ControlFlowKind::Sequential;
                    return info;
                }
                if (hasModRm) {
                    const std::uint8_t reg = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
                    const bool isMem = (m & kModRmMemBit) != 0;
                    const bool isRipRel = (m & kModRmRipRelBit) != 0;
                    info.HasModRm = true;
                    info.ModRmByte = modrm;
                    info.ModRmOffset = pos;
                    info.ModRmRegField = reg;
                    info.HasMemoryOperand = isMem;
                    info.HasRipRelativeDisp = isRipRel;
                    info.RipRelativeDispOffset = isRipRel ? (pos + 1) : 0;
                    if (reg == 2) {
                        info.FlowKind = isRipRel ? ControlFlowKind::Call : ControlFlowKind::IndirectCall;
                    } else if (reg == 4) {
                        if (isRipRel) {
                            std::int32_t disp = 0;
                            std::memcpy(&disp, data + pos + 1, 4);
                            info.FlowKind = ControlFlowKind::UnconditionalJump;
                            info.HasBranchTarget = true;
                            info.BranchDisp = disp;
                        } else {
                            info.FlowKind = ControlFlowKind::IndirectJump;
                        }
                    } else if (reg == 3) {
                        info.FlowKind = ControlFlowKind::IndirectCall;
                    } else if (reg == 5) {
                        info.FlowKind = ControlFlowKind::IndirectJump;
                    } else {
                        info.FlowKind = ControlFlowKind::Sequential;
                    }
                    return info;
                }
                if ((desc & kFlagRelBranch) != 0) {
                    info.HasBranchTarget = true;
                    if ((desc & kFlagRel32) != 0) {
                        std::int32_t disp = 0;
                        std::memcpy(&disp, data + pos, 4);
                        info.BranchDisp = disp;
                        info.FlowKind = (desc & kFlagCall) != 0 ? ControlFlowKind::Call : ControlFlowKind::UnconditionalJump;
                    } else {
                        info.BranchDisp = static_cast<std::int8_t>(data[pos]);
                        info.FlowKind = (desc & kFlagJmp) != 0 ? ControlFlowKind::UnconditionalJump : ControlFlowKind::ConditionalBranch;
                    }
                    return info;
                }
                info.FlowKind = ControlFlowKind::Return;
                return info;
            }
            if (opcode == TwoByteOpcodeEscape) {
                const std::uint8_t op2 = data[hasRex + 1];
                const std::uint16_t desc2 = kTwoByteTable[op2];
                if ((desc2 & (kTwoFlagSse4aPrefix | kTwoFlagRegOnlyModRm | kTwoFlagSpecialMem)) == 0) [[likely]] {
                    DecodedInstructionInfo info{};
                    const std::size_t pos = hasRex + 2 + ((desc2 & kTwoFlagThreeByte) != 0 ? 1u : 0u);
                    const std::uint8_t modrm = data[pos];
                    const bool hasModRm = (desc2 & kTwoFlagHasModRm) != 0;
                    const std::size_t tail = _modRmTailUnchecked(data, pos);
                    info.Length = pos + (hasModRm ? tail : 0) + kFastBaseImm[desc2 & kImmMask];
                    info.OpcodeOffset = hasRex;
                    info.Opcode = op2;
                    info.IsTwoByteOpcode = true;
                    info.RexPrefix = hasRex != 0 ? b0 : 0;

                    if (hasModRm) {
                        const std::uint8_t m = kModRmTable[modrm];
                        const bool isRipRel = (m & kModRmRipRelBit) != 0;
                        info.HasModRm = true;
                        info.ModRmByte = modrm;
                        info.ModRmOffset = pos;
                        info.ModRmRegField = static_cast<std::uint8_t>((modrm >> ModRmRegShift) & ModRmRegMask);
                        info.HasMemoryOperand = (m & kModRmMemBit) != 0 && (desc2 & kTwoFlagNoMem) == 0;
                        info.HasRipRelativeDisp = isRipRel;
                        info.RipRelativeDispOffset = isRipRel ? (pos + 1) : 0;
                        info.FlowKind = (desc2 & kTwoFlagTrap) != 0 ? ControlFlowKind::Trap : ControlFlowKind::Sequential;
                        return info;
                    }

                    if ((desc2 & kTwoFlagRelBranch) != 0) {
                        std::int32_t disp = 0;
                        std::memcpy(&disp, data + pos, 4);
                        info.FlowKind = ControlFlowKind::ConditionalBranch;
                        info.HasBranchTarget = true;
                        info.BranchDisp = disp;
                        return info;
                    }
                    info.FlowKind = (desc2 & kTwoFlagTrap) != 0 ? ControlFlowKind::Trap : ControlFlowKind::Sequential;
                    return info;
                }
            }
        }
    }
    return _decodeInfoSlow(data, available);
}

}
