#include "prx/libSceMouse/include/InventoryExports.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libSceMouse/include/mouse_structs.h"
#include "prx/libc/include/General.hpp"

#include <cstdint>

namespace {

constexpr int ErrorVirtualDeviceParameter = static_cast<int>(0x803B0001u);

}

extern "C" {

int APS5_VABI sceMouseDisconnectAll() {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMouseVirtualDeviceAddDevice(const void* param, void* out) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    if (param == nullptr || out == nullptr) return MOUSE_ERROR_INVALID_ARG;
    const auto* bytes = static_cast<const std::uint8_t*>(param);
    std::uint8_t reserved = 0;
    if (!GuestCopyIn_nid_no_patch(&reserved, bytes + 4, sizeof(reserved))) GuestFault_nid_no_patch(__func__);
    if (reserved != 0) return ErrorVirtualDeviceParameter;
    std::uint32_t identifier = 0;
    if (!GuestCopyIn_nid_no_patch(&identifier, bytes, sizeof(identifier))) GuestFault_nid_no_patch(__func__);
    static_cast<void>(identifier);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMouseVirtualDeviceDeleteDevice(std::int32_t id) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    static_cast<void>(id);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMouseVirtualDeviceGetCursor(std::int32_t id, void* cursor) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    if (cursor == nullptr) return MOUSE_ERROR_INVALID_ARG;
    static_cast<void>(id);
    NotImplemented_nid_no_patch(__func__);
}

}
