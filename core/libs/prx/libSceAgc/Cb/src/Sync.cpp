#include "prx/libSceAgc/Cb/include/Sync.hpp"

#include "prx/libSceAgc/Command/include/Packet.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

std::uint32_t* APS5_VABI sceAgcCbNop_nid_postfix(CommandBuffer* buf, std::uint32_t sizeInDwords) {
    if (buf != nullptr && sizeInDwords == 0) return nullptr;
    return Agc::Command::WriteNop(buf, sizeInDwords, __func__);
}

uint32_t APS5_VABI sceAgcCbNopGetSize(uint32_t size_in_dwords) {
    return size_in_dwords * 4u;
}

std::uint32_t APS5_VABI sceAgcCbQueueEndOfPipeActionGetSize() {
    return 32;
}

std::uint32_t* APS5_VABI sceAgcCbReleaseMem(CommandBuffer* buf, std::uint8_t action, std::uint16_t gcrControl, std::uint8_t dst, std::uint8_t cachePolicy, const volatile Label* address, std::uint8_t dataSelect, std::uint64_t data, std::uint16_t gdsOffset, std::uint16_t gdsSize, std::uint8_t interrupt, std::uint32_t interruptContextId) {
    const auto eventIndex = action >= 0x2fu ? 6u : 5u;
    action &= 0x3fu;
    dataSelect &= 7u;
    interrupt &= 7u;
    interruptContextId &= 0x7ffffffu;
    auto guestAddress = reinterpret_cast<std::uintptr_t>(address);
    auto value = data;
    if (interrupt == 4) {
        guestAddress = 0;
        value = 0;
    } else if (dataSelect == 5) {
        value = gdsOffset | (static_cast<std::uint64_t>(gdsSize) << 16u);
    }
    if (guestAddress != 0) {
        const auto alignment = dataSelect == 2 || dataSelect == 3 ? 8u : 4u;
        guestAddress &= ~(static_cast<std::uintptr_t>(alignment) - 1u);
    }
    std::uint32_t control = gcrControl & 0xfffu;
    if ((control & 0x300u) == 0x100u) {
        control |= 0x200u;
    }
    auto* packet = Agc::Command::Emit(buf, 0x49u, {action | (eventIndex << 8u) | (control << 12u) | ((static_cast<std::uint32_t>(cachePolicy) & 3u) << 25u), ((static_cast<std::uint32_t>(dst) & 3u) << 16u) | (static_cast<std::uint32_t>(interrupt) << 24u) | (static_cast<std::uint32_t>(dataSelect) << 29u), static_cast<std::uint32_t>(guestAddress), static_cast<std::uint32_t>(guestAddress >> 32u), static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u), interruptContextId}, __func__);
    static const std::uint64_t traced = [] { const char* value = std::getenv("APS5_TRACE_LABEL"); return value ? std::strtoull(value, nullptr, 16) : 0ull; }();
    if (traced != 0 && guestAddress == traced) std::fprintf(stderr, "[agc] RELEASE_MEM for 0x%llx recorded at %p"  "\n", static_cast<unsigned long long>(guestAddress), static_cast<void*>(packet));
    return packet;
}

std::uint32_t* APS5_VABI sceAgcCbMemSemaphore(CommandBuffer* buf, const volatile void* address, std::uint32_t waitForMailbox, std::uint32_t signalType, std::uint32_t operation) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    const auto guestAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address));
    const auto control = ((waitForMailbox & 1u) << 16u) | ((signalType & 1u) << 20u) | (operation << 29u);
    return Agc::Command::Emit(buf, 0x39u, {static_cast<std::uint32_t>(guestAddress) & ~7u, static_cast<std::uint32_t>(guestAddress >> 32u), control}, __func__);
#endif
}

}
