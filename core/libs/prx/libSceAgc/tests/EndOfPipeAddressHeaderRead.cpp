#include "prx/libSceAgc/Patch/include/QueueEndOfPipeAction.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>

namespace {

std::uint32_t* rewritten = nullptr;
std::uint32_t replacement = 0;
int headerReads = 0;

template <std::size_t Count>
int patchRewrittenPacket(std::uint32_t opcode, std::size_t addressWord, const char* name) {
    alignas(8) static Label label{};
    std::array<std::uint32_t, Count> packet{};
    packet[0] = Agc::Command::Header(opcode, Count);
    rewritten = packet.data();
    replacement = Agc::Command::Header(0x10u, Count);
    headerReads = 0;
    int result = -1;
    try {
        result = sceAgcQueueEndOfPipeActionPatchAddress(packet.data(), &label);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", name, error.what());
        return 1;
    }
    rewritten = nullptr;
    const auto address = reinterpret_cast<std::uintptr_t>(&label);
    if (result != 0 || headerReads != 1 || packet[addressWord] != static_cast<std::uint32_t>(address)) {
        std::fprintf(stderr, "%s: result 0x%x, %d header reads, address word 0x%x\n", name, static_cast<unsigned>(result), headerReads, packet[addressWord]);
        return 1;
    }
    return 0;
}

}

extern "C" bool GuestCopyIn_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    if (source == nullptr) return false;
    std::memcpy(destination, source, bytes);
    if (source == rewritten && ++headerReads == 1) *rewritten = replacement;
    return true;
}

extern "C" bool GuestCopyOut_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    if (destination == nullptr) return false;
    std::memcpy(destination, source, bytes);
    return true;
}

int main() {
    const int failures = patchRewrittenPacket<8>(0x49u, 3, "RELEASE_MEM rewritten after its header was read") + patchRewrittenPacket<6>(0x47u, 2, "EVENT_WRITE_EOP rewritten after its header was read");
    if (failures != 0) return 1;
    std::puts("AGC end-of-pipe address patch header read tests passed");
    return 0;
}
