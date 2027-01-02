#define SDL_MAIN_HANDLED
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/OpenXrSession.hpp"
#include "prx/libSceHmd2/include/Api.hpp"
#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

constexpr int SystemUser = 255;
constexpr std::size_t BufferBytes = 16u * 1024u * 1024u;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

VideoOutBufferAttribute2 Attribute(std::uint32_t width) {
    VideoOutBufferAttribute2 attribute{};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000000000000ull, 0, width, 720, 0, 0, 0);
    return attribute;
}

int Register(const VideoOutBuffers& buffer) {
    const auto attribute = Attribute(1280);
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

int Submit(std::uint32_t set) {
    const Hmd2::ReprojectionParameter parameter{};
    static std::uint64_t frame = 0;
    const int result = sceHmd2ReprojectionSetParam(set, ++frame, &parameter, 0);
    if (result != 0) return result;
    VideoOutFlipStatus status{};
    Require(sceVideoOutGetFlipStatus(VIDEO_OUT_HMD_HANDLE, &status) == 0, "the HMD2 output has no flip status");
    const auto flips = status.count;
    Require(sceVideoOutSubmitFlip(VIDEO_OUT_HMD_HANDLE, static_cast<int>(set), 1, static_cast<std::int64_t>(frame)) == 0, "the HMD2 buffer does not flip");
    for (int i = 0; i < 1000 && status.count == flips; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        sceVideoOutGetFlipStatus(VIDEO_OUT_HMD_HANDLE, &status);
    }
    Require(status.count != flips, "the flip of the HMD2 buffer does not finish");
    return result;
}

std::uint32_t ShownWidth() {
    std::uint32_t width = 0;
    AgcDriver::Hmd::Show([&](const AgcDriver::DisplayBuffer& shown) {
        width = shown.width;
        return true;
    });
    return width;
}

void TestShownBuffer(int handle, const VideoOutBuffers& buffer) {
    std::array<std::uint64_t, 2> work{};
    std::array<std::uint64_t, 2> display{};
    Hmd2::ReprojectionInitializeParameter parameter{};
    parameter.workMemory = work.data();
    parameter.displayMemory = display.data();
    Require(sceHmd2ReprojectionInitialize(&parameter, nullptr) == 0, "the reprojection session does not start");
    Require(Submit(0) == Hmd2::VideoOutInvalidIndex, "a buffer set is shown before it is registered");
    Require(Register(buffer) == 0, "an HMD2 buffer is refused");
    Require(Submit(0) == Hmd2::VideoOutInvalidIndex, "a buffer set is accepted before VR mode is enabled");
    Require(sceHmd2ReprojectionEnableVrMode(Hmd2::OutputMode119_88Hz) == 0, "VR mode is not enabled");
    Require(ShownWidth() == 0, "a buffer set is shown before it is submitted");
    Require(Submit(0) == 0 && ShownWidth() == 1280, "the registered buffer set is not shown");
    Require(Submit(1) == Hmd2::VideoOutInvalidIndex && Submit(16) == Hmd2::VideoOutInvalidIndex, "an unregistered buffer set is accepted");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto narrower = Attribute(1000);
    Require(sceVideoOutSubmitChangeBufferAttribute2(handle, 0, &narrower, nullptr) == 0, "the attributes of the HMD2 buffer do not change");
    Require(ShownWidth() == 1000, "the headset keeps the old attributes of the buffer");
    Require(sceVideoOutUnregisterBuffers(handle, 0) == 0, "the HMD2 buffer is not released");
    Require(ShownWidth() == 0 && Submit(0) == Hmd2::VideoOutInvalidIndex, "an unregistered buffer set stays in the headset");
    Require(Register(buffer) == 0 && Submit(0) == 0 && ShownWidth() == 1280, "the buffer set is not shown again");
    Require(sceHmd2ReprojectionDisableVrMode() == 0, "VR mode is not disabled");
    Require(ShownWidth() == 0 && Submit(0) == Hmd2::VideoOutInvalidIndex, "a buffer set is shown with VR mode disabled");
    Require(sceHmd2ReprojectionEnableVrMode(Hmd2::OutputMode119_88Hz) == 0 && ShownWidth() == 0, "enabling VR mode again shows the old buffer set");
    Require(Submit(0) == 0 && ShownWidth() == 1280, "the buffer set is not shown after VR mode is enabled again");
    Require(sceHmd2ReprojectionTerminate() == 0 && ShownWidth() == 0 && Submit(0) == Hmd2::VideoOutInvalidIndex, "a buffer set is shown after the reprojection session");
    Require(sceHmd2ReprojectionInitialize(&parameter, nullptr) == 0 && sceHmd2ReprojectionEnableVrMode(Hmd2::OutputMode119_88Hz) == 0 && Submit(0) == 0, "the buffer set is not accepted in a new reprojection session");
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
        TestShownBuffer(handle, buffer);
        Require(sceVideoOutClose(handle) == 0, "the HMD2 output does not close");
        Require(ShownWidth() == 0, "the headset shows a buffer of the closed HMD2 output");
    } else {
        Require(handle == VIDEO_OUT_ERROR_INVALID_VALUE, "the HMD2 output opens without a headset session");
        Require(Submit(0) == Hmd2::VideoOutInvalidIndex, "a buffer set is accepted without a headset session");
        Require(Open(VIDEO_OUT_BUS_TYPE_MAIN) > 0, "sceVideoOutOpen failed");
    }
    RequireClosed(buffer);

    std::printf("guest VideoOut HMD2 output tests passed, %s\n", session ? "with a headset session" : "without a headset session");
    LibcRunShutdown_nid_postfix();
    return 0;
} catch (const Skipped&) {
    return 77;
}
