#include "prx/libSceAgc/Patch/include/Nop.hpp"

#include "prx/libSceAgc/Command/include/Packet.hpp"
#include <cstdint>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI sceAgcSetNop(std::uint32_t* cmd) {
    Agc::Command::CheckAddress(reinterpret_cast<std::uintptr_t>(cmd), alignof(std::uint32_t), __func__);
    std::uint32_t header = 0;
    Agc::Command::Require(GuestCopyIn_nid_no_patch(&header, cmd, sizeof(header)), __func__, "packet is not readable");
    Agc::Command::Require((header >> 30u) == 3u, __func__, "packet is not a type-3 packet");
    const auto predicate = header & Agc::Command::PredicatedHeaderFlag;
    const auto dwords = (header & ~Agc::Command::PredicatedHeaderFlag) == 0xffff1000u ? 1u : ((header >> 16u) & 0x3fffu) + 2u;
    Agc::Command::Require(dwords <= 0x4000u, __func__, "NOP count collides with header-only NOP");
    const auto nop = (dwords == 1u ? 0xffff1000u : Agc::Command::Header(0x10u, dwords)) | predicate;
    Agc::Command::Require(GuestCopyOut_nid_no_patch(cmd, &nop, sizeof(nop)), __func__, "packet is not writable");
    return 0;
}

}
