#include "prx/libSceMouse/include/InventoryExports.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <limits>

namespace {
constexpr std::uintptr_t VirtualDeviceOptionOffset = 4;
constexpr int VirtualDeviceInvalidOption = static_cast<int>(0x803b0001u);
}

extern "C" {

int APS5_VABI sceMouseDisconnectAll() {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMouseVirtualDeviceAddDevice(const void* param, void* output) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    if (param == nullptr || output == nullptr) return MOUSE_ERROR_INVALID_ARG;
    const auto address = reinterpret_cast<std::uintptr_t>(param);
    if (address > std::numeric_limits<std::uintptr_t>::max() - VirtualDeviceOptionOffset) return MOUSE_ERROR_INVALID_ARG;
    std::uint8_t option = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&option, reinterpret_cast<const void*>(address + VirtualDeviceOptionOffset), sizeof(option));
    errno = savedErrno;
    if (!copied) return MOUSE_ERROR_INVALID_ARG;
    if (option != 0) return VirtualDeviceInvalidOption;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMouseVirtualDeviceDeleteDevice(std::int32_t) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMouseVirtualDeviceGetCursor(std::int32_t, void* cursor) {
    if (!Mouse::IsInitialized()) return MOUSE_ERROR_NOT_INITIALIZED;
    if (cursor == nullptr) return MOUSE_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch(__func__);
}

}
