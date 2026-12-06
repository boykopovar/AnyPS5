#include "prx/libSceVideoOut/include/Output.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

static constexpr int SYSTEM_USER = 255;
static constexpr int MAIN_BUS = 0;
static constexpr int NEVER_OPENED_HANDLE = 2;
static constexpr int VIDEO_OUT_ERROR_INVALID_VALUE = static_cast<int>(0x80290001u);

static void Require(bool value) { if (!value) std::abort(); }

static bool RejectsHandle(int handle, int rate) {
    try {
        sceVideoOutSetFlipRate(handle, rate);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static int GuestMain(int, char**) {
    VideoOutTestEnvironment environment;

    Require(RejectsHandle(0, 0));
    Require(RejectsHandle(-1, 0));
    Require(RejectsHandle(NEVER_OPENED_HANDLE, 0));
    Require(RejectsHandle(0, -1));
    Require(RejectsHandle(-1, -1));
    Require(RejectsHandle(NEVER_OPENED_HANDLE, 3));

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SYSTEM_USER, MAIN_BUS, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    Require(handle > 0);

    Require(sceVideoOutSetFlipRate(handle, 0) == 0);
    Require(sceVideoOutSetFlipRate(handle, 1) == 0);
    Require(sceVideoOutSetFlipRate(handle, 2) == 0);
    Require(sceVideoOutSetFlipRate(handle, 1) == 0);
    Require(sceVideoOutSetFlipRate(handle, 0) == 0);

#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "");
#else
    unsetenv("APS5_FLIP_RATE");
#endif
    Require(ConfiguredFlipRate(0) == 0);
    Require(ConfiguredFlipRate(1) == 1);
    Require(ConfiguredFlipRate(2) == 2);
#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "0");
#else
    setenv("APS5_FLIP_RATE", "0", 1);
#endif
    Require(ConfiguredFlipRate(0) == 0);
    Require(ConfiguredFlipRate(1) == 0);
    Require(ConfiguredFlipRate(2) == 0);
#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "1");
#else
    setenv("APS5_FLIP_RATE", "1", 1);
#endif
    Require(ConfiguredFlipRate(0) == 1);
    Require(ConfiguredFlipRate(2) == 1);
#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "2");
#else
    setenv("APS5_FLIP_RATE", "2", 1);
#endif
    Require(ConfiguredFlipRate(0) == 2);
    Require(ConfiguredFlipRate(1) == 2);
    Require(sceVideoOutSetFlipRate(handle, 2) == 0);
#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "3");
#else
    setenv("APS5_FLIP_RATE", "3", 1);
#endif
    {
        bool threw = false;
        try {
            ConfiguredFlipRate(0);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
    }
#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "abc");
#else
    setenv("APS5_FLIP_RATE", "abc", 1);
#endif
    {
        bool threw = false;
        try {
            sceVideoOutSetFlipRate(handle, 0);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
    }
#ifdef _WIN32
    _putenv_s("APS5_FLIP_RATE", "");
#else
    unsetenv("APS5_FLIP_RATE");
#endif

    Require(sceVideoOutSetFlipRate(handle, -1) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, -2) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, -100) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, 3) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, 4) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, 60) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, 120) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, 1000) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, 0x7FFFFFFF) == VIDEO_OUT_ERROR_INVALID_VALUE);
    Require(sceVideoOutSetFlipRate(handle, static_cast<int>(0x80000000u)) == VIDEO_OUT_ERROR_INVALID_VALUE);

    Require(sceVideoOutClose(handle) == 0);
    Require(RejectsHandle(handle, 0));
    Require(RejectsHandle(handle, 1));
    Require(RejectsHandle(handle, -1));
    Require(RejectsHandle(handle, 3));

    LibcRunShutdown_nid_postfix();
    return 0;
}

int main(int argc, char** argv) { return RunAsGuest(argc, argv, GuestMain); }
