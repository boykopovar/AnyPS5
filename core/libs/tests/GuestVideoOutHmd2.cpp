#define SDL_MAIN_HANDLED
#include "prx/libSceAgcDriver/Execution/include/OpenXrSession.hpp"
#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>

namespace {

constexpr int SystemUser = 255;
constexpr std::size_t BufferBytes = 16u * 1024u * 1024u;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

int Register(const VideoOutBuffers& buffer) {
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, 1280, 720, 0, 0, 0);
    return sceVideoOutRegisterBuffers2(VIDEO_OUT_HMD_HANDLE, 0, 0, &buffer, 1, &attribute, VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_HMD2, nullptr);
}

struct Skipped {};

int Open(int busType) {
    try {
        return sceVideoOutOpen(SystemUser, busType, 0, nullptr);
    } catch (const std::runtime_error& error) {
        const std::string_view message = error.what();
        const bool noDisplay = message.starts_with("SDL_InitSubSystem(VIDEO) failed");
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr || (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr && !noDisplay) || message.starts_with("sceVideoOutOpen") || message.find("APS5_") != std::string_view::npos) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        throw Skipped{};
    }
}

void RequireClosed(const VideoOutBuffers& buffer) {
    Require(Register(buffer) == VIDEO_OUT_ERROR_INVALID_HANDLE, "sceVideoOutRegisterBuffers2 does not refuse the unopened HMD2 handle");
    Require(sceVideoOutUnregisterBuffers(VIDEO_OUT_HMD_HANDLE, 0) == VIDEO_OUT_ERROR_INVALID_HANDLE, "sceVideoOutUnregisterBuffers does not refuse the unopened HMD2 handle");
}

}

int main() try {
    VideoOutTestEnvironment environment;

    void* memory = nullptr;
    Require(sceKernelMapFlexibleMemory(&memory, BufferBytes, 3, 0) == 0, "no memory for the eye buffer");
    std::array<std::uint64_t, 2> eyes{reinterpret_cast<std::uint64_t>(memory) << 24u, 0};
    std::array<std::uint64_t, 2> pair{reinterpret_cast<std::uint64_t>(eyes.data()), 2};
    const VideoOutBuffers buffer{pair.data(), nullptr, {nullptr, nullptr}};

    const int handle = Open(VIDEO_OUT_BUS_TYPE_HMD2_MAIN);
    const bool session = AgcDriverOpenXrSessionActive_nid_no_patch();
    if (session) {
        Require(handle == VIDEO_OUT_HMD_HANDLE, "the HMD2 output does not open as the first output");
        Require(Register(buffer) == 0, "an HMD2 buffer is refused");
        Require(sceVideoOutUnregisterBuffers(handle, 0) == 0, "the HMD2 buffer is not released");
        Require(sceVideoOutClose(handle) == 0, "the HMD2 output does not close");
    } else {
        Require(handle == VIDEO_OUT_ERROR_INVALID_VALUE, "the HMD2 output opens without a headset session");
        Require(Open(VIDEO_OUT_BUS_TYPE_MAIN) > 0, "sceVideoOutOpen failed");
    }
    RequireClosed(buffer);

    std::printf("guest VideoOut HMD2 output tests passed, %s\n", session ? "with a headset session" : "without a headset session");
    LibcRunShutdown_nid_postfix();
    return 0;
} catch (const Skipped&) {
    return 77;
}
