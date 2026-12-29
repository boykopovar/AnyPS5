#include "prx/libSceVideoOut/include/Buffer.hpp"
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
constexpr int UnknownHandle = 0x7ffffff0;
constexpr int InvalidHandle = static_cast<int>(0x8029000Bu);
constexpr int InvalidValue = static_cast<int>(0x80290001u);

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

void RequireInvalid(int handle, const char* which) {
    Require(Code([&] { return sceVideoOutAllowOutputResolutionWqhdDetection(handle); }, "sceVideoOutAllowOutputResolutionWqhdDetection") == InvalidHandle, which);
    Require(Code([&] { return sceVideoOutSetFlipRate(handle, 0); }, "sceVideoOutSetFlipRate") == InvalidHandle, which);
    Require(Code([&] { return sceVideoOutSetGlobalBlendSpace(handle, 0, 0); }, "sceVideoOutSetGlobalBlendSpace") == InvalidHandle, which);
    Require(Code([&] { return sceVideoOutWaitVblank(handle); }, "sceVideoOutWaitVblank") == InvalidHandle, which);
    for (const int set : {-1, 0}) Require(Code([&] { return sceVideoOutUnregisterBuffers(handle, set); }, "sceVideoOutUnregisterBuffers") == InvalidHandle, which);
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

    for (const int set : {-1, 0, 1, 7, 8, 15, 16, 31, 32, 100, 0x7fffffff}) {
        Require(Code([&] { return sceVideoOutUnregisterBuffers(handle, set); }, "sceVideoOutUnregisterBuffers on a set without buffers") == InvalidValue, "a set without buffers is not refused with the value error");
    }
    RequireInvalid(2, "a handle that was never opened is not refused with the handle error");
    RequireInvalid(-1, "handle -1 is not refused with the handle error");
    RequireInvalid(UnknownHandle, "an unknown handle is not refused with the handle error");
    Require(sceVideoOutAllowOutputResolutionWqhdDetection(handle) == 0, "an open handle is refused by sceVideoOutAllowOutputResolutionWqhdDetection");

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    RequireInvalid(handle, "a closed handle is not refused with the handle error");

    std::printf("guest VideoOut handle code tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}
