#pragma once
#ifdef _WIN32
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace clzero {

constexpr std::size_t kInstructionSize = 3;
constexpr std::uintptr_t kLineMask = 0x3f;

inline bool Decode(const std::uint8_t* bytes, std::size_t available) {
    return available >= kInstructionSize && bytes[0] == 0x0f && bytes[1] == 0x01 && bytes[2] == 0xfc;
}

inline bool Emulate(const std::uint8_t* bytes, std::size_t available, CONTEXT& context) {
    if (!Decode(bytes, available)) return false;
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(context.Rax) & ~kLineMask), 0, kLineMask + 1);
    context.Rip += kInstructionSize;
    return true;
}

}
#endif
