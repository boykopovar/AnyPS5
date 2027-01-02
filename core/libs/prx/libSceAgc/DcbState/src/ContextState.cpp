#include "prx/libSceAgc/DcbState/include/ContextState.hpp"

#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "prx/libSceAgc/Command/include/RegisterDefaults.hpp"
#include <cstdint>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

uint32_t* APS5_VABI sceAgcDcbContextStateOp(CommandBuffer* buf, uint32_t operation) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    if (operation == 3) {
        Agc::Command::Require(buf != nullptr, __func__, "null command buffer");
        const Agc::Command::CommandBufferAllocationScope allocation(buf);
        auto* first = Agc::Command::TryAllocate(buf, 3, __func__);
        if (first == nullptr) return nullptr;
        first[0] = Agc::Command::Header(0x28u, 3);
        first[1] = 0;
        first[2] = 0x80018001u;
        auto* second = Agc::Command::TryAllocate(buf, 2, __func__);
        if (second == nullptr) return nullptr;
        second[0] = Agc::Command::Header(0x12u, 2);
        second[1] = 1;
        return sceAgcDcbContextStateOp_0100(buf, 0) == nullptr ? nullptr : first;
    }
    if (operation > 3) {
        Agc::Command::Reserve(buf, 2, __func__);
        Agc::Command::Emit(buf, 0x12u, {operation & 3u}, __func__);
        return nullptr;
    }
    if (operation != 1) {
        return sceAgcDcbContextStateOp_0100(buf, operation);
    }
    Agc::Command::Reserve(buf, 5, __func__);
    auto* first = Agc::Command::Emit(buf, 0x28u, {0u, 0x80018001u}, __func__);
    Agc::Command::Emit(buf, 0x12u, {operation}, __func__);
    return first;
#endif
}

uint64_t APS5_VABI sceAgcDcbContextStateOpGetSize(uint32_t operation) {
    if (operation > 3) {
        return 0;
    }
    if (operation == 0) {
        return 5 * sizeof(std::uint32_t);
    }
    if (operation == 3) {
        return 32 * sizeof(std::uint32_t);
    }
    return 27 * sizeof(std::uint32_t);
}

uint32_t* APS5_VABI sceAgcDcbContextStateOp_0100(CommandBuffer* buf, uint32_t operation) {
    Agc::Command::Require(buf != nullptr, __func__, "null command buffer");
    if (operation > 3) {
        return nullptr;
    }
    const auto* function = __func__;
    std::uint32_t* first = nullptr;
    const auto append = [&](std::uint32_t count) {
        auto* packet = Agc::Command::WriteNop(buf, count, function);
        if (first == nullptr) {
            first = packet;
            packet[0] = Agc::Command::Header(0x10u, count, 0x68u);
            packet[1] = operation;
        }
    };
    if (operation == 0) {
        const auto registers = Agc::Command::GetCurrentDefaultCxRegisters();
        auto* packet = Agc::Command::TryAllocate(buf, 5, function);
        if (packet == nullptr) return nullptr;
        const auto pointer = reinterpret_cast<std::uintptr_t>(registers.data());
        packet[0] = Agc::Command::Header(0x9fu, 5);
        packet[1] = static_cast<std::uint32_t>(pointer) & ~3u;
        packet[2] = static_cast<std::uint32_t>(pointer >> 32u);
        packet[3] = 0x80000000u;
        packet[4] = static_cast<std::uint32_t>(registers.size()) & 0x3fffu;
        return packet;
    }
    if (operation == 2) {
        append(3);
    }
    Agc::Command::Reserve(buf, 22, function);
    append(5);
    append(8);
    append(9);
    if (operation != 2) {
        append(3);
    }
    append(2);
    if (operation == 3) {
        append(5);
    }
    return first;
}

std::uint32_t APS5_VABI sceAgcDcbSetBaseDispatchIndirectArgsGetSize() {
    return 16;
}

std::uint32_t APS5_VABI sceAgcDcbSetBaseDrawIndirectArgsGetSize() {
    return 16;
}

std::uint32_t APS5_VABI sceAgcDcbQueueEndOfShaderActionGetSize() {
    return 32;
}

std::uint32_t APS5_VABI sceAgcDcbGetLodStatsGetSize() {
    return 20;
}

}
