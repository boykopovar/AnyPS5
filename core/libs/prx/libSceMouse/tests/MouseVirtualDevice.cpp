#include "prx/libSceMouse/libSceMouse.hpp"
#include "prx/libSceMouse/include/mouse_structs.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

namespace {

constexpr int DriverParamError = static_cast<int>(0x803b0001u);
using DisconnectAllFn = int (APS5_VABI*)();
using AddDeviceFn = int (APS5_VABI*)(const void*, void*);
using DeleteDeviceFn = int (APS5_VABI*)(std::int32_t);
using GetCursorFn = int (APS5_VABI*)(std::int32_t, void*);

template <typename Function, typename Export>
Function As(Export function) {
    return reinterpret_cast<Function>(function);
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "MOUSE_VIRTUAL_DEVICE: %s\n", message);
    std::abort();
}

template <typename Call>
void ExpectDriverStep(Call call, const char* name, const char* request, const char* what) {
    bool threw = false;
    try {
        call();
    } catch (const std::exception& error) {
        threw = true;
        const std::string message = error.what();
        Require(message.find(name) != std::string::npos, what);
        Require(message.find(request) != std::string::npos, what);
        Require(message.find("/dev/hid") != std::string::npos, what);
        Require(message.find("ioctl") != std::string::npos, what);
    }
    Require(threw, what);
}

}

int main() {
    const auto disconnectAll = As<DisconnectAllFn>(&sceMouseDisconnectAll);
    const auto addDevice = As<AddDeviceFn>(&sceMouseVirtualDeviceAddDevice);
    const auto deleteDevice = As<DeleteDeviceFn>(&sceMouseVirtualDeviceDeleteDevice);
    const auto getCursor = As<GetCursorFn>(&sceMouseVirtualDeviceGetCursor);
    std::array<std::uint8_t, 8> param{};
    std::array<std::uint8_t, 0x40> out{};
    std::array<std::uint8_t, 0x40> cursor{};

    Require(disconnectAll() == MOUSE_ERROR_NOT_INITIALIZED, "DisconnectAll before init");
    Require(addDevice(param.data(), out.data()) == MOUSE_ERROR_NOT_INITIALIZED, "AddDevice before init");
    Require(addDevice(nullptr, nullptr) == MOUSE_ERROR_NOT_INITIALIZED, "AddDevice null arguments before init");
    Require(deleteDevice(0) == MOUSE_ERROR_NOT_INITIALIZED, "DeleteDevice before init");
    Require(getCursor(0, cursor.data()) == MOUSE_ERROR_NOT_INITIALIZED, "GetCursor before init");
    Require(getCursor(0, nullptr) == MOUSE_ERROR_NOT_INITIALIZED, "GetCursor null cursor before init");

    Require(sceMouseInit() == MOUSE_OK, "sceMouseInit failed");

    Require(addDevice(nullptr, out.data()) == MOUSE_ERROR_INVALID_ARG, "AddDevice null param");
    Require(addDevice(param.data(), nullptr) == MOUSE_ERROR_INVALID_ARG, "AddDevice null out");
    Require(addDevice(reinterpret_cast<const void*>(0x10), out.data()) == MOUSE_ERROR_INVALID_ARG, "AddDevice unreadable param");
    param[4] = 1;
    out.fill(0xAA);
    Require(addDevice(param.data(), out.data()) == DriverParamError, "AddDevice non-zero param byte");
    for (const std::uint8_t value : out) Require(value == 0xAA, "AddDevice wrote out on a rejected parameter");
    param[4] = 0;
    ExpectDriverStep([&] { addDevice(param.data(), out.data()); }, "sceMouseVirtualDeviceAddDevice", "0xC018482A", "AddDevice valid call");
    ExpectDriverStep([&] { deleteDevice(0); }, "sceMouseVirtualDeviceDeleteDevice", "0x80104850", "DeleteDevice valid call");
    ExpectDriverStep([&] { deleteDevice(0x7fffffff); }, "sceMouseVirtualDeviceDeleteDevice", "0x80104850", "DeleteDevice unknown id");
    Require(getCursor(0, nullptr) == MOUSE_ERROR_INVALID_ARG, "GetCursor null cursor");
    ExpectDriverStep([&] { getCursor(0, cursor.data()); }, "sceMouseVirtualDeviceGetCursor", "0xC0104879", "GetCursor valid call");
    ExpectDriverStep([&] { disconnectAll(); }, "sceMouseDisconnectAll", "0x80044873", "DisconnectAll valid call");
    std::puts("Mouse virtual device tests passed");
    return 0;
}
