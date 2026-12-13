#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libSceVideoOut/include/LaterExports.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr int SystemUser = 255;
constexpr int MainBus = 0;
constexpr int InvalidAddress = static_cast<int>(0x80290002u);
constexpr int InvalidHandle = static_cast<int>(0x8029000Bu);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

void RequireChecks(int handle, bool open) {
    std::array<std::uint8_t, 0x80> status{};
    Require(sceVideoOutGetFlipStatusNative(handle, nullptr) == InvalidAddress, "GetFlipStatusNative did not refuse a null status before the handle");
    Require(sceVideoOutGetOutputStatusEx(handle, nullptr) == InvalidAddress, "GetOutputStatusEx did not refuse a null status before the handle");
    if (open) return;
    Require(sceVideoOutGetFlipStatusNative(handle, status.data()) == InvalidHandle, "GetFlipStatusNative on a handle that is not open");
    Require(sceVideoOutGetOutputStatusEx(handle, status.data()) == InvalidHandle, "GetOutputStatusEx on a handle that is not open");
}

}

static int GuestMain(int, char**) {
    VideoOutTestEnvironment environment;
    for (const int unknown : {-1, 0, 0x7fffffff}) {
        Require(sceVideoOutGetFlipStatusNative(unknown, nullptr) == InvalidAddress, "GetFlipStatusNative did not refuse a null status before opening any port");
        Require(sceVideoOutGetOutputStatusEx(unknown, nullptr) == InvalidAddress, "GetOutputStatusEx did not refuse a null status before opening any port");
    }

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device for the open-port rows: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");

    for (const int unknown : {-1, 0, handle + 1, 0x7fffffff}) RequireChecks(unknown, false);
    RequireChecks(handle, true);

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    RequireChecks(handle, false);
    std::printf("guest VideoOut native flip status and output status ex tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}

int main(int argc, char** argv) { return RunAsGuest(argc, argv, GuestMain); }
