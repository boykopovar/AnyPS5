#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

constexpr int SystemUser = 255;
constexpr int MainBus = 0;
constexpr int UnknownHandle = 0x7ffffff0;
constexpr int InvalidHandle = static_cast<int>(0x8029000Bu);
constexpr int InvalidAddress = static_cast<int>(0x80290002u);
constexpr std::size_t StatusSize = sizeof(VideoOutFlipStatus);
constexpr std::size_t BufferSize = 192;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

int Flip(int handle, void* output, const char* what) {
    try {
        return sceVideoOutGetFlipStatus(handle, static_cast<VideoOutFlipStatus*>(output));
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "FAIL: %s threw: %s (the console returns an error code for this call, not an exception)\n", what, error.what());
        std::abort();
    }
}

int Pending(int handle, const char* what) {
    try {
        return sceVideoOutIsFlipPending(handle);
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "FAIL: %s threw: %s (the console returns an error code for this call, not an exception)\n", what, error.what());
        std::abort();
    }
}

bool Untouched(const std::array<std::uint8_t, BufferSize>& buffer, std::size_t from) {
    for (std::size_t i = from; i < buffer.size(); ++i) {
        if (buffer[i] != 0xAB) return false;
    }
    return true;
}

}

static int GuestMain(int, char**) {
    VideoOutTestEnvironment environment;
    static_assert(StatusSize == 128, "the flip status is 128 bytes");

    Require(Flip(-1, nullptr, "a null output with handle -1") == InvalidAddress, "a null output with handle -1 is not refused with the address error");
    Require(Flip(UnknownHandle, nullptr, "a null output with an unknown handle") == InvalidAddress, "a null output with an unknown handle is not refused with the address error");

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device for the open-port rows: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");

    std::array<std::uint8_t, BufferSize> buffer{};
    buffer.fill(0xAB);
    Require(Flip(handle, buffer.data(), "an open handle") == 0, "an open handle is refused");
    VideoOutFlipStatus status{};
    std::memcpy(&status, buffer.data(), StatusSize);
    Require(status.flipArg == -1 && status.currentBuffer == -1, "the status of a port without buffers is not flipArg and currentBuffer -1");
    Require(Untouched(buffer, StatusSize), "an open handle wrote past the 128 byte status");
    Require(Pending(handle, "IsFlipPending on an open handle") == 0, "IsFlipPending on an open handle is not 0");

    buffer.fill(0xAB);
    Require(Flip(-1, buffer.data(), "handle -1 with an output") == InvalidHandle, "handle -1 with an output is not refused with the handle error");
    Require(Untouched(buffer, 0), "handle -1 wrote the output");
    Require(Pending(-1, "IsFlipPending on handle -1") == InvalidHandle, "IsFlipPending on handle -1 is not refused with the handle error");

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    buffer.fill(0xAB);
    Require(Flip(handle, buffer.data(), "a closed handle with an output") == InvalidHandle, "a closed handle with an output is not refused with the handle error");
    Require(Untouched(buffer, 0), "a closed handle wrote the output");
    Require(Pending(handle, "IsFlipPending on a closed handle") == InvalidHandle, "IsFlipPending on a closed handle is not refused with the handle error");

    Require(Flip(handle, nullptr, "a null output with a closed handle") == InvalidAddress, "a null output with a closed handle is not refused with the address error");
    const int second = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    Require(second > 0, "the second sceVideoOutOpen failed");
    Require(Flip(second, nullptr, "a null output with an open handle") == InvalidAddress, "a null output with an open handle is not refused with the address error");

    Require(sceVideoOutClose(second) == 0, "sceVideoOutClose of the second handle failed");
    std::printf("guest VideoOut flip status error tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}

int main(int argc, char** argv) { return RunAsGuest(argc, argv, GuestMain); }
