#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

static constexpr int SYSTEM_USER = 255;
static constexpr int MAIN_BUS = 0;
static constexpr int NEVER_OPENED_HANDLE = 2;
static constexpr int NO_BUFFERS_REGISTERED = static_cast<int>(0x8029001Cu);
static constexpr std::uint64_t TILING_MODE_LINEAR = 0;
static constexpr std::uint64_t PIXEL_FORMAT = 0x8000000022000000ull;

static void Require(bool value) { if (!value) std::abort(); }

static void SetOutputResolution(const char* value) {
#ifdef _WIN32
    Require(_putenv_s("APS5_OUTPUT_RESOLUTION", value) == 0);
#else
    Require(setenv("APS5_OUTPUT_RESOLUTION", value, 1) == 0);
#endif
}

static void RequireSize(int handle, std::uint32_t width, std::uint32_t height, std::uint32_t resolution) {
    VideoOutResolutionStatus status;
    std::memset(&status, 0xff, sizeof(status));
    Require(sceVideoOutGetResolutionStatus(handle, &status) == 0);
    Require(status.fullWidth == width && status.fullHeight == height);
    Require(status.paneWidth == width && status.paneHeight == height);
    VideoOutOutputStatus output{};
    Require(sceVideoOutGetOutputStatus(handle, &output) == 0);
    Require(output.resolution == resolution);
}

static int RunTests() {
    VideoOutTestEnvironment environment;
    SetOutputResolution("1920x1080");
    int handle = 0;
    try {
        handle = sceVideoOutOpen(SYSTEM_USER, MAIN_BUS, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    Require(handle > 0);
    RequireSize(handle, 1920, 1080, 1);
    SetOutputResolution("3840x2160");
    RequireSize(handle, 3840, 2160, 2);
    SetOutputResolution("2560x1440");
    RequireSize(handle, 3840, 2160, 2);
    SetOutputResolution("2560x1600");
    RequireSize(handle, 3840, 2160, 2);
    SetOutputResolution("3440x1440");
    RequireSize(handle, 3840, 2160, 2);
    SetOutputResolution("1920x1200");
    RequireSize(handle, 1920, 1080, 1);
    SetOutputResolution("2560x1080");
    RequireSize(handle, 1920, 1080, 1);
    SetOutputResolution("3840x1080");
    RequireSize(handle, 1920, 1080, 1);
    SetOutputResolution("1280x720");
    RequireSize(handle, 1920, 1080, 1);
    SetOutputResolution("1920x1080");

    std::array<std::byte, 96> fresh;
    fresh.fill(std::byte{0xff});
    Require(sceVideoOutGetOutputStatusWithVrr(handle, fresh.data()) == NO_BUFFERS_REGISTERED);
    for (const auto byte : fresh) Require(byte == std::byte{0xff});
    std::vector<std::byte> allocation(40u * 1024u * 1024u);
    const auto aligned = (reinterpret_cast<std::uintptr_t>(allocation.data()) + 65535u) & ~static_cast<std::uintptr_t>(65535u);
    VideoOutBuffers buffers{reinterpret_cast<void*>(aligned), nullptr, {nullptr, nullptr}};
    VideoOutBufferAttribute2 attribute{};
    attribute.width = 3840;
    attribute.height = 2160;
    attribute.pixel_format = PIXEL_FORMAT;
    attribute.tiling_mode = TILING_MODE_LINEAR;
    Require(sceVideoOutRegisterBuffers2(handle, 0, 0, &buffers, 1, &attribute, 0, nullptr) == 0);
    RequireSize(handle, 1920, 1080, 1);
    SetOutputResolution("3840x2160");
    RequireSize(handle, 3840, 2160, 2);
    SetOutputResolution("1920x1080");

    VideoOutResolutionStatus status;
    std::memset(&status, 0xff, sizeof(status));
    Require(sceVideoOutGetResolutionStatus(handle, &status) == 0);
    Require(status.fullWidth == 1920 && status.fullHeight == 1080);
    Require(status.paneWidth == status.fullWidth && status.paneHeight == status.fullHeight);
    Require(status.screenSizeInInch == 0.0f && status.flags == 0 && status.reserved0 == 0);
    Require(status.reserved1[0] == 0 && status.reserved1[1] == 0 && status.reserved1[2] == 0);

    VideoOutOutputStatus output{};
    Require(sceVideoOutGetOutputStatus(handle, &output) == 0);
    Require(status.refreshRate == output.refreshRate);
    Require(status.refreshRate == 3 || status.refreshRate == 13);
    Require(output.refreshRate == 3 || output.refreshRate == 13);
    Require(output.resolution == 1 || output.resolution == 2);
    Require(output.dynamicRange == 1 || output.dynamicRange == 2);
    Require(output.flags == 0);
    Require(output.reserved[0] == 0 && output.reserved[1] == 0 && output.reserved[2] == 0);

    Require(sceVideoOutConfigureOutput(handle, 1, nullptr, nullptr, 0) == 0);
    Require(sceVideoOutGetResolutionStatus(handle, &status) == 0);
    Require(status.fullWidth == 1920 && status.fullHeight == 1080);
    Require(status.paneWidth == status.fullWidth && status.paneHeight == status.fullHeight);
    Require(status.refreshRate == 3);
    Require(sceVideoOutGetOutputStatus(handle, &output) == 0);
    Require(output.refreshRate == 3);

    std::array<std::byte, 96> vrr;
    vrr.fill(std::byte{0xff});
    Require(sceVideoOutGetOutputStatusWithVrr(handle, vrr.data()) == 0);
    Require(std::memcmp(vrr.data(), &output, sizeof(output)) == 0);
    for (std::size_t offset = sizeof(output); offset < 80; ++offset) Require(vrr[offset] == std::byte{0});
    for (std::size_t offset = 80; offset < vrr.size(); ++offset) Require(vrr[offset] == std::byte{0xff});
    vrr.fill(std::byte{0xff});
    Require(sceVideoOutGetOutputStatusWithVrr(handle, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatusWithVrr(NEVER_OPENED_HANDLE, vrr.data()) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(-1, vrr.data()) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(0, vrr.data()) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(999, vrr.data()) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(0x7fffffff, vrr.data()) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(-1, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatusWithVrr(0, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatusWithVrr(NEVER_OPENED_HANDLE, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatusWithVrr(999, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatusWithVrr(0x7fffffff, nullptr) == static_cast<int>(0x80290002u));
    for (const auto byte : vrr) Require(byte == std::byte{0xff});

    Require(sceVideoOutGetResolutionStatus(handle, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetResolutionStatus(-1, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetResolutionStatus(0x7ffffff0, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetResolutionStatus(0, &status) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetResolutionStatus(-1, &status) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetResolutionStatus(NEVER_OPENED_HANDLE, &status) == static_cast<int>(0x8029000Bu));

    Require(sceVideoOutGetOutputStatus(handle, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatus(-1, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatus(0, &output) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatus(-1, &output) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatus(NEVER_OPENED_HANDLE, &output) == static_cast<int>(0x8029000Bu));

    Require(sceVideoOutClose(handle) == 0);
    Require(sceVideoOutGetResolutionStatus(handle, &status) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetResolutionStatus(handle, nullptr) == static_cast<int>(0x80290002u));
    Require(sceVideoOutGetOutputStatus(handle, &output) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(handle, vrr.data()) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutGetOutputStatusWithVrr(handle, nullptr) == static_cast<int>(0x80290002u));
    LibcRunShutdown_nid_postfix();
    return 0;
}

int main() {
    return RunVideoOutTest<RunTests>();
}
