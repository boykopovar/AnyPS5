#include "prx/libSceMouse/include/InventoryExports.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI sceMouseDisconnectAll() {
    return Mouse::DisconnectAll();
}

int APS5_VABI sceMouseVirtualDeviceAddDevice(const void* param, void* out) {
    return Mouse::VirtualDeviceAddDevice(param, out);
}

int APS5_VABI sceMouseVirtualDeviceDeleteDevice(std::int32_t id) {
    return Mouse::VirtualDeviceDeleteDevice(id);
}

int APS5_VABI sceMouseVirtualDeviceGetCursor(std::int32_t id, void* cursor) {
    return Mouse::VirtualDeviceGetCursor(id, cursor);
}

}
