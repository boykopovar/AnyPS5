#include "prx/libSceVideoOut/include/Output.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static constexpr int SYSTEM_USER = 255;
static constexpr int MAIN_BUS = 0;

static VideoOutColorSpaceConversionSettings* AllocateSettings() {
#ifdef _WIN32
    void* memory = VirtualAlloc(nullptr, sizeof(VideoOutColorSpaceConversionSettings), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return static_cast<VideoOutColorSpaceConversionSettings*>(memory);
#else
    void* memory = mmap(nullptr, sizeof(VideoOutColorSpaceConversionSettings), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<VideoOutColorSpaceConversionSettings*>(memory);
#endif
}

static void Require(bool value) {
    if (!value) std::abort();
}

static void ExpectFailure(auto&& action) {
    bool failed = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Require(failed);
}

static int GuestMain(int, char**) {
    VideoOutTestEnvironment environment;
    VideoOutColorSpaceConversionSettings* settingsPage = AllocateSettings();
    Require(settingsPage != nullptr);
    VideoOutColorSpaceConversionSettings& settings = *settingsPage;
    std::memset(&settings, 0x5A, sizeof(settings));

    ExpectFailure([] { sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion(nullptr); });
    errno = 71;
    ExpectFailure([] { sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion(reinterpret_cast<VideoOutColorSpaceConversionSettings*>(0x10)); });
    Require(errno == 71);
    Require(sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion(&settings) == 0);
    for (std::size_t index = 0; index < 8; ++index) {
        Require(settings.internalData[index] == 0);
    }

    ExpectFailure([] { sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(nullptr, 1.0f, 0); });
    errno = 71;
    ExpectFailure([] { sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(reinterpret_cast<VideoOutColorSpaceConversionSettings*>(0x10), 1.0f, 0); });
    Require(errno == 71);
    Require(sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(&settings, 1.0f, 0) == 0);

    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion(0, nullptr); });
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion(-1, &settings); });
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion(0, &settings); });
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion(1, &settings); });

    ExpectFailure([&] { sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion_(&settings, sizeof(settings) - 1); });
    Require(sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion_(&settings, sizeof(settings)) == 0);

    ExpectFailure([&] { sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion_(&settings, 1.0f, 0, sizeof(settings) - 1); });
    Require(sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion_(&settings, 1.0f, 0, sizeof(settings)) == 0);

    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion_(1, &settings, sizeof(settings) - 1); });
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion_(1, &settings, sizeof(settings)); });


    VideoOutColorSettings colorSettings{};
    ExpectFailure([] { sceVideoOutColorSettingsSetGamma(nullptr, 1.0f); });
    ExpectFailure([&] { sceVideoOutColorSettingsSetGamma(&colorSettings, 0.05f); });
    ExpectFailure([&] { sceVideoOutColorSettingsSetGamma(&colorSettings, 2.5f); });
    errno = 71;
    ExpectFailure([] { sceVideoOutColorSettingsSetGamma(reinterpret_cast<VideoOutColorSettings*>(0x10), 1.0f); });
    Require(errno == 71);
    Require(sceVideoOutColorSettingsSetGamma(&colorSettings, 1.2f) == 0);
    Require(colorSettings.gamma == 1.2f);

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SYSTEM_USER, MAIN_BUS, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    Require(handle > 0);

    Require(sceVideoOutSetGlobalBlendSpace(-1, 0, 0) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutSetGlobalBlendSpace(0, 0, 0) == static_cast<int>(0x8029000Bu));
    Require(sceVideoOutSetGlobalBlendSpace(handle + 1, 0, 0) == static_cast<int>(0x8029000Bu));

    VideoOutOutputStatus colorOut{};
    Require(sceVideoOutGetOutputStatus(handle, &colorOut) == 0);
    Require(colorOut.refreshRate == 3 || colorOut.refreshRate == 13);
    Require(colorOut.resolution == 1 || colorOut.resolution == 2);
    Require(colorOut.dynamicRange == 1 || colorOut.dynamicRange == 2);

    Require(sceVideoOutAdjustColorSpaceConversion(handle, &settings) == 0);
    errno = 71;
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion(handle, reinterpret_cast<const VideoOutColorSpaceConversionSettings*>(0x10)); });
    Require(errno == 71);
    errno = 71;
    ExpectFailure([&] { sceVideoOutAdjustColor(handle, reinterpret_cast<const VideoOutColorSettings*>(0x10)); });
    Require(errno == 71);
    Require(sceVideoOutAdjustColorSpaceConversion_(handle, &settings, sizeof(settings)) == 0);
    Require(sceVideoOutSetGlobalBlendSpace(handle, 0, 0) == 0);

    Require(sceVideoOutClose(handle) == 0);
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion(handle, &settings); });
    ExpectFailure([&] { sceVideoOutAdjustColorSpaceConversion_(handle, &settings, sizeof(settings)); });
    Require(sceVideoOutSetGlobalBlendSpace(handle, 0, 0) == static_cast<int>(0x8029000Bu));

    LibcRunShutdown_nid_postfix();
    return 0;
}

int main(int argc, char** argv) { return RunAsGuest(argc, argv, GuestMain); }
