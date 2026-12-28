#include "prx/libSceAgcVsh/include/Api.hpp"

#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace {

CommandBuffer LoadCommandBuffer(const CommandBuffer* buffer, const char* function) {
    CommandBuffer copy{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&copy, buffer, sizeof(copy));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return copy;
}

void StoreCursorUp(CommandBuffer* buffer, std::uint32_t* cursorUp, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(
        reinterpret_cast<std::uint8_t*>(buffer) + offsetof(CommandBuffer, cursor_up), &cursorUp, sizeof(cursorUp));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

std::uint32_t StreamAvailable(const CommandBuffer& buffer) {
    const auto dwords = static_cast<std::uint64_t>(
        reinterpret_cast<const std::byte*>(buffer.cursor_down) - reinterpret_cast<const std::byte*>(buffer.cursor_up)) /
        sizeof(std::uint32_t);
    return dwords > buffer.reserved_dw ? static_cast<std::uint32_t>(dwords - buffer.reserved_dw) : 0;
}

bool StreamEnsure(CommandBuffer* buffer, std::uint32_t need, const char* function) {
    auto local = LoadCommandBuffer(buffer, function);
    if (StreamAvailable(local) >= need) return true;
    if (local.callback == nullptr || !local.callback(buffer, local.reserved_dw + need, local.user_data)) return false;
    local = LoadCommandBuffer(buffer, function);
    return StreamAvailable(local) >= need;
}

std::uint32_t* StreamTake(CommandBuffer* buffer, std::uint32_t count, const char* function) {
    const auto local = LoadCommandBuffer(buffer, function);
    auto* packet = reinterpret_cast<std::uint32_t*>(
        (reinterpret_cast<std::uintptr_t>(local.cursor_up) + 3u) & ~static_cast<std::uintptr_t>(3u));
    StoreCursorUp(buffer, packet + count, function);
    if (packet == nullptr) return nullptr;
    AgcDriverPrepareCommandWrite_nid_no_patch(reinterpret_cast<std::uint64_t>(packet), count * sizeof(std::uint32_t));
    return packet;
}

}

extern "C" {

int APS5_VABI sceAgcSuspendPointAndCheckStatus_nid_no_patch(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
APS5_EXPORT("b+fis+WZ3Ig", sceAgcSuspendPointAndCheckStatus_nid_no_patch);

APS5_EXPORT("Aozdh0bCcO0", sceAgcVshUnknown_Aozdh0bCcO0);
std::uint32_t* APS5_VABI sceAgcVshUnknown_Aozdh0bCcO0(CommandBuffer* buffer) {
    if (buffer == nullptr) return nullptr;
    const char* function = __func__;
    auto emit = [buffer, function](std::uint32_t need, std::initializer_list<std::uint32_t> dwords) {
        if (!StreamEnsure(buffer, need, function)) return;
        auto* packet = StreamTake(buffer, static_cast<std::uint32_t>(dwords.size()), function);
        if (packet != nullptr) std::copy(dwords.begin(), dwords.end(), packet);
    };
    if (!StreamEnsure(buffer, 0x27, function)) return nullptr;
    auto* first = StreamTake(buffer, 5, function);
    if (first != nullptr) {
        first[0] = 0xc0032200u;
        first[1] = 0xf8110000u;
        first[2] = 0x0000000fu;
        first[3] = 0x00000000u;
        first[4] = 0x22000000u;
    }
    emit(2, {0xc0001200u, 0x00000002u});
    emit(5, {0xc0033700u, 0x038f048eu, 0x070cc102u, 0x00000008u, 0x00000000u});
    emit(6, {0xc0044000u, 0x038f048eu, 0x0c02b303u, 0x0c410807u, 0x00001006u, 0x0000000fu});
    emit(6, {0xc0044000u, 0x100e4100u, 0x0d430286u, 0x07834d06u, 0x058d068cu, 0x0000000fu});
    emit(6, {0xc0044000u, 0x0000002cu, 0x00000624u, 0xffff0458u, 0x000002ccu, 0x0000000fu});
    emit(9, {0xc0071e00u, 0x100e4100u, 0x0d430286u, 0x07834d06u, 0x058d068cu, 0x038f048eu, 0x0c02a803u, 0x0c410807u, 0x00001006u});
    return first;
}

}
