#include "prx/libSceAgc/Patch/include/Nop.hpp"

#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() {
        errno = saved;
    }
};

void WritePatchWords(std::uint32_t* destination, const std::uint32_t* words, std::size_t bytes, const char* function) {
    const auto first = reinterpret_cast<std::uintptr_t>(destination);
    if ((first >> 12u) == ((first + bytes - 1u) >> 12u)) {
        Agc::Command::Require(GuestCopyOut_nid_no_patch(destination, words, bytes), function, "packet is not writable");
        return;
    }
    const GuestArena::HostWrite write(destination, bytes);
    Agc::Command::Require(write.Open() && GuestWritable_nid_no_patch(destination, bytes), function, "packet is not writable");
    Agc::Command::Require(GuestCopyOut_nid_no_patch(destination, words, bytes), function, "packet is not writable");
}

}

extern "C" {

int APS5_VABI sceAgcSetNop(std::uint32_t* cmd) {
    ErrnoGuard errnoGuard;
    const auto cmdAddress = reinterpret_cast<std::uintptr_t>(cmd);
    Agc::Command::CheckAddress(cmdAddress, alignof(std::uint32_t), __func__);
    std::uint32_t header = 0;
    Agc::Command::Require(GuestCopyIn_nid_no_patch(&header, cmd, sizeof(header)), __func__, "packet is not readable");
    Agc::Command::Require((header >> 30u) == 3u, __func__, "packet is not a type-3 packet");
    const auto predicate = header & Agc::Command::PredicatedHeaderFlag;
    const auto dwords = (header & ~Agc::Command::PredicatedHeaderFlag) == 0xffff1000u ? 1u : ((header >> 16u) & 0x3fffu) + 2u;
    Agc::Command::Require(dwords <= 0x4000u, __func__, "NOP count collides with header-only NOP");
    const std::size_t writeBytes = (dwords == 1u ? 1u : 2u) * sizeof(std::uint32_t);
    Agc::Command::Require(cmdAddress <= std::numeric_limits<std::uintptr_t>::max() - writeBytes, __func__, "packet address wraps");
    const std::array<std::uint32_t, 2> patched{(dwords == 1u ? 0xffff1000u : Agc::Command::Header(0x10u, dwords)) | predicate, 0u};
    WritePatchWords(cmd, patched.data(), writeBytes, __func__);
    return 0;
}

}
