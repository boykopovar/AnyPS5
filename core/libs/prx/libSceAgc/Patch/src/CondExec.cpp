#include "prx/libSceAgc/Patch/include/CondExec.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include "SceTypes.hpp"

namespace {

constexpr int InvalidPacket = static_cast<int>(0x8a6c000cu);

bool ReadCondExecPacket(const std::uint32_t* cmd, std::array<std::uint32_t, 5>& words, const char* function) {
    if (cmd == nullptr) {
        return false;
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(words.data(), cmd, sizeof(words));
    std::uint32_t header = 0;
    const bool headerReadable = copied || GuestCopyIn_nid_no_patch(&header, cmd, sizeof(header));
    errno = savedErrno;
    if (!headerReadable) GuestFault_nid_no_patch(function);
    return copied && ((words[0] >> 8u) & 0xffu) == 0x22u;
}

bool WriteCondExecWords(std::uint32_t* cmd, std::size_t wordOffset, const std::uint32_t* words, std::size_t wordCount) {
    const int savedErrno = errno;
    const auto first = reinterpret_cast<std::uintptr_t>(cmd);
    if ((first >> 12u) == ((first + sizeof(std::uint32_t) * 5 - 1) >> 12u)) {
        const bool copied = GuestCopyOut_nid_no_patch(cmd + wordOffset, words, wordCount * sizeof(std::uint32_t));
        errno = savedErrno;
        return copied;
    }
    const GuestArena::HostWrite guard(cmd, sizeof(std::uint32_t) * 5);
    const bool writable = guard.Open() && GuestWritable_nid_no_patch(cmd, sizeof(std::uint32_t) * 5);
    const bool copied = writable && GuestCopyOut_nid_no_patch(cmd + wordOffset, words, wordCount * sizeof(std::uint32_t));
    errno = savedErrno;
    return copied;
}

int SetCommandAddress(std::uint32_t* cmd, const volatile std::uint32_t* command, const char* function) {
    std::array<std::uint32_t, 5> words{};
    if (!ReadCondExecPacket(cmd, words, function)) {
        return InvalidPacket;
    }
    const auto address = reinterpret_cast<std::uintptr_t>(command);
    const std::array<std::uint32_t, 2> patched{
        (words[1] & 3u) | (static_cast<std::uint32_t>(address) & ~3u),
        static_cast<std::uint32_t>(address >> 32u),
    };
    return WriteCondExecWords(cmd, 1, patched.data(), patched.size()) ? 0 : InvalidPacket;
}

int SetEnd(std::uint32_t* cmd, const volatile std::uint32_t* buffer, const char* function) {
    std::array<std::uint32_t, 5> words{};
    if (!ReadCondExecPacket(cmd, words, function)) {
        return InvalidPacket;
    }
    const std::uint32_t byteDelta = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(buffer) - reinterpret_cast<std::uintptr_t>(cmd));
    const std::uint32_t numDwords = ((byteDelta >> 2u) - 5u) & 0x3fffu;
    const std::uint32_t patched = (words[4] & ~0x3fffu) | numDwords;
    return WriteCondExecWords(cmd, 4, &patched, 1) ? 0 : InvalidPacket;
}

}

extern "C" {

int APS5_VABI sceAgcCondExecPatchSetCommandAddress(uint32_t* cmd, const volatile uint32_t* command) {
    return SetCommandAddress(cmd, command, __func__);
}

int APS5_VABI sceAgcCondExecPatchSetEnd(uint32_t* cmd, const volatile uint32_t* buffer) {
    return SetEnd(cmd, buffer, __func__);
}

int APS5_VABI sceAgcAsyncCondExecPatchSetCommandAddress(std::uint32_t* cmd, const volatile std::uint32_t* command) {
    return SetCommandAddress(cmd, command, __func__);
}

int APS5_VABI sceAgcAsyncCondExecPatchSetEnd(std::uint32_t* cmd, const volatile std::uint32_t* buffer) {
    return SetEnd(cmd, buffer, __func__);
}

}
