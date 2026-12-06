#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_MONITORXEMULATION_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_MONITORXEMULATION_HPP

#include <cstddef>
#include <cstdint>

#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace monitorx {

enum class Op : std::uint8_t { Monitorx, Mwaitx };

constexpr std::size_t kMaxInstructionSize = 15;

inline bool IsAllowedLegacyPrefix(std::uint8_t byte) {
    return byte == 0x26 || byte == 0x2e || byte == 0x36 || byte == 0x3e || byte == 0x64 || byte == 0x65 || byte == 0x67;
}

inline std::size_t Decode(const std::uint8_t* bytes, std::size_t available, Op* op = nullptr) {
    if (bytes == nullptr || available < 3) return 0;
    const std::size_t limit = available < kMaxInstructionSize ? available : kMaxInstructionSize;
    std::size_t index = 0;
    while (index < limit && IsAllowedLegacyPrefix(bytes[index])) ++index;
    if (index < limit && (bytes[index] & 0xf0) == 0x40) ++index;
    if (index + 3 > limit) return 0;
    if (bytes[index] != 0x0f || bytes[index + 1] != 0x01) return 0;
    Op matched{};
    if (bytes[index + 2] == 0xfa) matched = Op::Monitorx;
    else if (bytes[index + 2] == 0xfb) matched = Op::Mwaitx;
    else return 0;
    if (op != nullptr) *op = matched;
    return index + 3;
}

inline void Pause() {
#if defined(__x86_64__)
    asm volatile("pause");
#elif defined(_M_X64)
    _mm_pause();
#endif
}

inline bool EmulateRip(const std::uint8_t* bytes, std::size_t available, std::uint64_t& rip, Op* outOp = nullptr) {
    Op op{};
    const std::size_t length = Decode(bytes, available, &op);
    if (length == 0) return false;
    if (op == Op::Mwaitx) Pause();
    rip += length;
    if (outOp != nullptr) *outOp = op;
    return true;
}

}

#endif
