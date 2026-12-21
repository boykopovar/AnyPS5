#include "prx/libSceMouse/include/InventoryExports.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>

extern "C" {

int APS5_VABI sceMouseDisconnectAll() {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("sceMouseDisconnectAll /dev/hid ioctl 0x80044873");
}

int APS5_VABI sceMouseVirtualDeviceAddDevice(const void* param, void* out) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    if (param == nullptr) return MOUSE_ERROR_INVALID_ARG;
    if (out == nullptr) return MOUSE_ERROR_INVALID_ARG;
    std::uint8_t kind = 0;
    if (!GuestCopyIn_nid_no_patch(&kind, static_cast<const std::uint8_t*>(param) + 4, sizeof(kind))) return MOUSE_ERROR_INVALID_ARG;
    if (kind != 0) return static_cast<int>(0x803b0001u);
    NotImplemented_nid_no_patch("sceMouseVirtualDeviceAddDevice /dev/hid ioctl 0xC018482A");
}

int APS5_VABI sceMouseVirtualDeviceDeleteDevice(std::int32_t id) {
    static_cast<void>(id);
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("sceMouseVirtualDeviceDeleteDevice /dev/hid ioctl 0x80104850");
}

int APS5_VABI sceMouseVirtualDeviceGetCursor(std::int32_t id, void* cursor) {
    static_cast<void>(id);
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    if (cursor == nullptr) return MOUSE_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("sceMouseVirtualDeviceGetCursor /dev/hid ioctl 0xC0104879");
}

}
