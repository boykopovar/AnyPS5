#pragma once
#ifdef _WIN32
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace clzero {

constexpr std::size_t kInstructionSize = 3;
constexpr std::uintptr_t kLineMask = 0x3f;

constexpr std::size_t kMaxInstructionSize = 4;

inline std::size_t Decode(const std::uint8_t* bytes, std::size_t available) {
    const std::size_t prefix = available >= 1 && bytes[0] == 0x67 ? 1 : 0;
    if (available < prefix + kInstructionSize) return 0;
    if (bytes[prefix] != 0x0f || bytes[prefix + 1] != 0x01 || bytes[prefix + 2] != 0xfc) return 0;
    return prefix + kInstructionSize;
}

inline bool LineWritable(std::uintptr_t line) {
    MEMORY_BASIC_INFORMATION info;
    if (VirtualQuery(reinterpret_cast<const void*>(line), &info, sizeof(info)) == 0) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & PAGE_GUARD) != 0) return false;
    const DWORD protection = info.Protect & 0xff;
    return protection == PAGE_READWRITE || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_WRITECOPY;
}

inline std::uintptr_t Line(const std::uint8_t* bytes, std::size_t available, const CONTEXT& context) {
    const std::size_t length = Decode(bytes, available);
    if (length == 0) return 0;
    const auto address = length == kMaxInstructionSize ? static_cast<std::uintptr_t>(static_cast<std::uint32_t>(context.Rax)) : static_cast<std::uintptr_t>(context.Rax);
    return address & ~kLineMask;
}

inline bool Emulate(const std::uint8_t* bytes, std::size_t available, CONTEXT& context) {
    const std::size_t length = Decode(bytes, available);
    if (length == 0) return false;
    const auto line = Line(bytes, available, context);
    if (!LineWritable(line)) return false;
    std::memset(reinterpret_cast<void*>(line), 0, kLineMask + 1);
    context.Rip += length;
    return true;
}

}
#endif
