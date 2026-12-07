#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_CLWBEMULATION_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_CLWBEMULATION_HPP

#include <cstddef>
#include <cstdint>

namespace clwb {

inline constexpr std::size_t kMaxInstructionSize = 15;

inline std::size_t InstructionLength(const std::uint8_t* bytes, std::size_t available) {
    if (bytes == nullptr || available < 4) return 0;
    std::size_t cursor = 0;
    bool hasOperandSize = false;
    while (cursor < available && cursor < kMaxInstructionSize) {
        const std::uint8_t byte = bytes[cursor];
        if (byte == 0x66u) {
            hasOperandSize = true;
            ++cursor;
        } else if (byte == 0x26u || byte == 0x2eu || byte == 0x36u || byte == 0x3eu || byte == 0x64u || byte == 0x65u || byte == 0x67u) {
            ++cursor;
        } else if (byte == 0xf0u || byte == 0xf2u || byte == 0xf3u) {
            return 0;
        } else {
            break;
        }
    }
    if (!hasOperandSize) return 0;
    if (cursor < available && (bytes[cursor] & 0xf0u) == 0x40u) ++cursor;
    if (cursor + 3 > available || bytes[cursor] != 0x0fu || bytes[cursor + 1] != 0xaeu) return 0;
    const std::uint8_t modrm = bytes[cursor + 2];
    cursor += 3;
    const unsigned mod = (modrm >> 6u) & 3u;
    const unsigned reg = (modrm >> 3u) & 7u;
    const unsigned rm = modrm & 7u;
    if (mod == 3u || reg != 6u) return 0;
    std::size_t disp = 0;
    if (rm == 4u) {
        if (cursor >= available) return 0;
        const std::uint8_t sib = bytes[cursor++];
        const unsigned base = sib & 7u;
        disp = mod == 0u ? (base == 5u ? 4u : 0u) : mod == 1u ? 1u : 4u;
    } else {
        disp = mod == 0u ? (rm == 5u ? 4u : 0u) : mod == 1u ? 1u : 4u;
    }
    const std::size_t length = cursor + disp;
    return length <= available && length <= kMaxInstructionSize ? length : 0;
}

inline bool EmulateRip(const std::uint8_t* bytes, std::size_t available, std::uint64_t& rip, std::size_t* decodedSize = nullptr) {
    const std::size_t size = InstructionLength(bytes, available);
    if (size == 0) return false;
    rip += size;
    if (decodedSize != nullptr) *decodedSize = size;
    return true;
}

}

#endif
