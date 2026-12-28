#include "prx/libSceVideoOut/include/Output.hpp"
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

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

template <typename Call>
int Code(Call call, const char* what) {
    try {
        return call();
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "FAIL: %s threw: %s (the console returns an error code for this call, not an exception)\n", what, error.what());
        std::abort();
    }
}

}

int main() {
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

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    Require(Code([&] { return sceVideoOutClose(handle); }, "sceVideoOutClose") == InvalidHandle, "closing a closed handle is not refused with the handle error");

    const int reopened = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    Require(reopened > 0, "sceVideoOutOpen failed after the refused close");
    Require(sceVideoOutClose(reopened) == 0, "sceVideoOutClose of the reopened port failed");

    std::printf("guest VideoOut close tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}
