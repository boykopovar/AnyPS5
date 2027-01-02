#include "prx/libSceAgcVsh/include/Api.hpp"

#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace {

bool LoadBuffer(const CommandBuffer* buffer, CommandBuffer& local) {
    return GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local));
}

std::uint32_t StreamAvailable(const CommandBuffer& buffer) {
    const auto dwords = static_cast<std::uint64_t>(
        reinterpret_cast<const std::byte*>(buffer.cursor_down) - reinterpret_cast<const std::byte*>(buffer.cursor_up)) /
        sizeof(std::uint32_t);
    return dwords > buffer.reserved_dw ? static_cast<std::uint32_t>(dwords - buffer.reserved_dw) : 0;
}

bool StreamEnsure(CommandBuffer* buffer, CommandBuffer& local, std::uint32_t need, const char* function) {
    if (!LoadBuffer(buffer, local)) GuestFault_nid_no_patch(function);
    if (StreamAvailable(local) >= need) return true;
    if (local.callback == nullptr || !local.callback(buffer, local.reserved_dw + need, local.user_data)) return false;
    if (!LoadBuffer(buffer, local)) GuestFault_nid_no_patch(function);
    return StreamAvailable(local) >= need;
}

std::uint32_t* StreamTake(CommandBuffer* buffer, CommandBuffer& local, const std::uint32_t* words, std::uint32_t count,
                          const char* function) {
    if (!LoadBuffer(buffer, local)) GuestFault_nid_no_patch(function);
    auto* packet = reinterpret_cast<std::uint32_t*>(
        (reinterpret_cast<std::uintptr_t>(local.cursor_up) + 3u) & ~static_cast<std::uintptr_t>(3u));
    auto* next = packet + count;
    if (packet == nullptr) GuestFault_nid_no_patch(function);
    AgcDriverPrepareCommandWrite_nid_no_patch(reinterpret_cast<std::uint64_t>(packet), count * sizeof(std::uint32_t));
    if (!GuestCopyOut_nid_no_patch(packet, words, count * sizeof(std::uint32_t))) GuestFault_nid_no_patch(function);
    if (!GuestCopyOut_nid_no_patch(&buffer->cursor_up, &next, sizeof(next))) GuestFault_nid_no_patch(function);
    local.cursor_up = next;
    return packet;
}

}

extern "C" {

int APS5_VABI sceAgcSuspendPointAndCheckStatus_nid_no_patch(void) {
    GuestFault_nid_no_patch("sceAgcSuspendPointAndCheckStatus");
    return 0;
}
APS5_EXPORT("b+fis+WZ3Ig", sceAgcSuspendPointAndCheckStatus_nid_no_patch);

APS5_EXPORT("Aozdh0bCcO0", sceAgcVshUnknown_Aozdh0bCcO0);
std::uint32_t* APS5_VABI sceAgcVshUnknown_Aozdh0bCcO0(CommandBuffer* buffer) {
    if (buffer == nullptr) return nullptr;
    const char* const function = __func__;
    CommandBuffer local{};
    auto emit = [buffer, function, &local](std::uint32_t need, std::initializer_list<std::uint32_t> dwords) {
        if (!StreamEnsure(buffer, local, need, function)) return;
        StreamTake(buffer, local, dwords.begin(), static_cast<std::uint32_t>(dwords.size()), function);
    };
    if (!StreamEnsure(buffer, local, 0x27, function)) return nullptr;
    constexpr std::uint32_t firstWords[] = {0xc0032200u, 0xf8110000u, 0x0000000fu, 0x00000000u, 0x22000000u};
    auto* first = StreamTake(buffer, local, firstWords, 5, function);
    emit(2, {0xc0001200u, 0x00000002u});
    emit(5, {0xc0033700u, 0x038f048eu, 0x070cc102u, 0x00000008u, 0x00000000u});
    emit(6, {0xc0044000u, 0x038f048eu, 0x0c02b303u, 0x0c410807u, 0x00001006u, 0x0000000fu});
    emit(6, {0xc0044000u, 0x100e4100u, 0x0d430286u, 0x07834d06u, 0x058d068cu, 0x0000000fu});
    emit(6, {0xc0044000u, 0x0000002cu, 0x00000624u, 0xffff0458u, 0x000002ccu, 0x0000000fu});
    emit(9, {0xc0071e00u, 0x100e4100u, 0x0d430286u, 0x07834d06u, 0x058d068cu, 0x038f048eu, 0x0c02a803u, 0x0c410807u, 0x00001006u});
    return first;
}

}
