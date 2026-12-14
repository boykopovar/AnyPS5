#ifndef CODEGEN_X86_DECODEDINSTRUCTION_HPP
#define CODEGEN_X86_DECODEDINSTRUCTION_HPP

#include <codegen/x86/X64OpcodeConstants.hpp>
#include <array>
#include <cstdint>
#include <cstddef>

namespace Codegen {

namespace Detail {

inline constexpr std::uint8_t kPrefixOther = 1 << 0;
inline constexpr std::uint8_t kPrefixOperandSize = 1 << 1;
inline constexpr std::uint8_t kPrefixRepne = 1 << 2;
inline constexpr std::uint8_t kPrefixRep = 1 << 3;
inline constexpr std::uint8_t kPrefixModeMask = kPrefixOperandSize | kPrefixRepne | kPrefixRep;

inline constexpr std::array<std::uint8_t, 256> kPrefixFlags = [] {
    using namespace X64OpcodeConstants;
    std::array<std::uint8_t, 256> table{};
    for (std::uint16_t b = RexMin; b <= RexMax; ++b) table[b] = kPrefixOther;
    table[PrefixLock] = kPrefixOther;
    table[PrefixSegCs] = kPrefixOther;
    table[PrefixSegSs] = kPrefixOther;
    table[PrefixSegDs] = kPrefixOther;
    table[PrefixSegEs] = kPrefixOther;
    table[PrefixSegFs] = kPrefixOther;
    table[PrefixSegGs] = kPrefixOther;
    table[PrefixAddressSize] = kPrefixOther;
    table[PrefixOperandSize] = kPrefixOperandSize;
    table[PrefixRepne] = kPrefixRepne;
    table[PrefixRep] = kPrefixRep;
    return table;
}();

}

struct DecodedInstruction {
    const std::uint8_t* Data;
    std::size_t Length;

    [[nodiscard]] std::size_t OpcodeOffset() const {
        std::size_t pos = 0;
        while (pos < Length && Detail::kPrefixFlags[Data[pos]] != 0) ++pos;
        return pos;
    }

    [[nodiscard]] bool IsShaNi() const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != 0 || pos + 2 >= Length || Data[pos] != X64OpcodeConstants::TwoByteOpcodeEscape) return false;
        const std::uint8_t second = Data[pos + 1];
        const std::uint8_t opcode = Data[pos + 2];
        if (second == X64OpcodeConstants::ThreeByteEscape38) return opcode >= 0xC8 && opcode <= 0xCD;
        return second == X64OpcodeConstants::ThreeByteEscape3A && opcode == 0xCC;
    }

    [[nodiscard]] bool IsSha256() const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != 0 || pos + 2 >= Length) return false;
        if (Data[pos] != X64OpcodeConstants::TwoByteOpcodeEscape || Data[pos + 1] != X64OpcodeConstants::ThreeByteEscape38) return false;
        const std::uint8_t opcode = Data[pos + 2];
        return opcode == 0xCB || opcode == 0xCC || opcode == 0xCD;
    }

    [[nodiscard]] bool IsSha1() const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != 0 || pos + 2 >= Length || Data[pos] != X64OpcodeConstants::TwoByteOpcodeEscape) return false;
        const std::uint8_t second = Data[pos + 1];
        const std::uint8_t opcode = Data[pos + 2];
        if (second == X64OpcodeConstants::ThreeByteEscape38) return opcode == 0xC8 || opcode == 0xC9 || opcode == 0xCA;
        return second == X64OpcodeConstants::ThreeByteEscape3A && opcode == 0xCC;
    }

    [[nodiscard]] bool IsExtrq() const {
        return _isTwoByteModMaskMatch(Detail::kPrefixOperandSize, X64OpcodeConstants::TwoByteExtrqInsertqImm8Imm8, X64OpcodeConstants::TwoByteExtrqInsertqModRm);
    }

    [[nodiscard]] bool IsInsertq() const {
        return _isTwoByteModMaskMatch(Detail::kPrefixRepne, X64OpcodeConstants::TwoByteExtrqInsertqImm8Imm8, X64OpcodeConstants::TwoByteExtrqInsertqModRm);
    }

    [[nodiscard]] bool IsMonitorx() const { return _isTwoByteGrp7(0, 0xFA); }
    [[nodiscard]] bool IsMwaitx() const { return _isTwoByteGrp7(0, 0xFB); }
    [[nodiscard]] bool IsClzero() const { return _isTwoByteGrp7(0, 0xFC); }
    [[nodiscard]] bool IsRdpru() const { return _isTwoByteGrp7(0, 0xFD); }
    [[nodiscard]] bool IsMcommit() const { return _isTwoByteGrp7(Detail::kPrefixRep, 0xFA); }

    [[nodiscard]] bool IsMovntss() const {
        return _isTwoByteExact(Detail::kPrefixRep, X64OpcodeConstants::TwoByteMovnts);
    }

    [[nodiscard]] bool IsMovntsd() const {
        return _isTwoByteExact(Detail::kPrefixRepne, X64OpcodeConstants::TwoByteMovnts);
    }

    [[nodiscard]] bool IsRdseed() const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & (Detail::kPrefixRepne | Detail::kPrefixRep)) != 0 || pos + 2 >= Length) return false;
        const auto modrm = Data[pos + 2];
        return Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && Data[pos + 1] == X64OpcodeConstants::TwoByteGrp9 &&
               ((modrm >> X64OpcodeConstants::ModRmModShift) & X64OpcodeConstants::ModRmModMask) == X64OpcodeConstants::ModRmModRegister &&
               ((modrm >> X64OpcodeConstants::ModRmRegShift) & X64OpcodeConstants::ModRmRegMask) == 7;
    }

    [[nodiscard]] bool IsRdpid() const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != Detail::kPrefixRep || pos + 2 >= Length) return false;
        const auto modrm = Data[pos + 2];
        return Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && Data[pos + 1] == X64OpcodeConstants::TwoByteGrp9 &&
               ((modrm >> X64OpcodeConstants::ModRmModShift) & X64OpcodeConstants::ModRmModMask) == X64OpcodeConstants::ModRmModRegister &&
               ((modrm >> X64OpcodeConstants::ModRmRegShift) & X64OpcodeConstants::ModRmRegMask) == 7;
    }

    [[nodiscard]] bool IsRdtscp() const { return _isTwoByteGrp7(0, 0xF9); }
    [[nodiscard]] bool IsClwb() const { return _isTwoByteGrp15(Detail::kPrefixOperandSize, 6); }
    [[nodiscard]] bool IsClflush() const { return _isTwoByteGrp15(0, 7); }
    [[nodiscard]] bool IsClflushopt() const { return _isTwoByteGrp15(Detail::kPrefixOperandSize, 7); }
    [[nodiscard]] bool IsXsaveopt() const { return _isTwoByteGrp15(0, 6); }

private:
    struct PrefixScan {
        std::size_t Offset;
        std::uint8_t Flags;
    };

    [[nodiscard]] PrefixScan _scanPrefixes() const {
        std::size_t pos = 0;
        std::uint8_t flags = 0;
        while (pos < Length) {
            const std::uint8_t flag = Detail::kPrefixFlags[Data[pos]];
            if (flag == 0) break;
            flags |= flag;
            ++pos;
        }
        return {pos, flags};
    }

    [[nodiscard]] bool _isTwoByteExact(std::uint8_t expectedMode, std::uint8_t secondByte) const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != expectedMode || pos + 1 >= Length) return false;
        return Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && Data[pos + 1] == secondByte;
    }

    [[nodiscard]] bool _isTwoByteModMaskMatch(std::uint8_t expectedMode, std::uint8_t optionA, std::uint8_t optionB) const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != expectedMode || pos + 1 >= Length) return false;
        return Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && (Data[pos + 1] == optionA || Data[pos + 1] == optionB);
    }

    [[nodiscard]] bool _isTwoByteGrp7(std::uint8_t expectedMode, std::uint8_t thirdByte) const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != expectedMode || pos + 2 >= Length) return false;
        return Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && Data[pos + 1] == X64OpcodeConstants::TwoByteGrp7 && Data[pos + 2] == thirdByte;
    }

    [[nodiscard]] bool _isTwoByteGrp15(std::uint8_t expectedMode, std::uint8_t expectedReg) const {
        const auto [pos, flags] = _scanPrefixes();
        if ((flags & Detail::kPrefixModeMask) != expectedMode || pos + 2 >= Length) return false;
        const auto modrm = Data[pos + 2];
        return Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && Data[pos + 1] == X64OpcodeConstants::TwoByteGrp15 &&
               ((modrm >> X64OpcodeConstants::ModRmModShift) & X64OpcodeConstants::ModRmModMask) != X64OpcodeConstants::ModRmModRegister &&
               ((modrm >> X64OpcodeConstants::ModRmRegShift) & X64OpcodeConstants::ModRmRegMask) == expectedReg;
    }

    [[nodiscard]] std::size_t _skipPrefixesAndRex(bool* outHasOperandSizePrefix, bool* outHasRepnePrefix, bool* outHasRepPrefix) const;
};

}

#endif
