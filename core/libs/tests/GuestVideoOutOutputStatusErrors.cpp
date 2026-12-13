#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr int SystemUser = 255;
constexpr int MainBus = 0;
constexpr int InvalidHandle = static_cast<int>(0x8029000Bu);
constexpr int InvalidAddress = static_cast<int>(0x80290002u);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

int Status(int handle, VideoOutOutputStatus* status, const char* what) {
    try {
        return sceVideoOutGetOutputStatus(handle, status);
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "FAIL: %s threw: %s (the console returns an error code for this call, not an exception)\n", what, error.what());
        std::abort();
    }
}

}

static int GuestMain(int, char**) {
    VideoOutTestEnvironment environment;

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device for the open-port rows: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");

    VideoOutOutputStatus status{};
    Require(Status(handle, &status, "an open handle") == 0, "an open handle is refused");
    Require(Status(handle, nullptr, "a null buffer on an open handle") == InvalidAddress, "a null buffer on an open handle is not refused with the address error");
    Require(Status(0x7ffffff0, &status, "an unknown handle") == InvalidHandle, "an unknown handle is not refused with the handle error");
    Require(Status(-1, &status, "handle -1") == InvalidHandle, "handle -1 is not refused with the handle error");

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    Require(Status(handle, &status, "a closed handle") == InvalidHandle, "a closed handle is not refused with the handle error");

    std::printf("guest VideoOut output status error tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}

int main(int argc, char** argv) { return RunAsGuest(argc, argv, GuestMain); }
