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

inline bool LineWritable(std::uintptr_t line) {
    MEMORY_BASIC_INFORMATION info;
    if (VirtualQuery(reinterpret_cast<const void*>(line), &info, sizeof(info)) == 0) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & PAGE_GUARD) != 0) return false;
    const DWORD protection = info.Protect & 0xff;
    return protection == PAGE_READWRITE || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_WRITECOPY;
}

inline bool Emulate(const std::uint8_t* bytes, std::size_t available, CONTEXT& context) {
    if (!Decode(bytes, available)) return false;
    const auto line = static_cast<std::uintptr_t>(context.Rax) & ~kLineMask;
    if (!LineWritable(line)) return false;
    std::memset(reinterpret_cast<void*>(line), 0, kLineMask + 1);
    context.Rip += kInstructionSize;
    return true;
}

}
#endif
