#include "prx/libSceVideoOut/include/DisplayWindow.hpp"
#include "prx/libSceVideoOut/include/HostFullscreen.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <chrono>
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

static void Require(bool value, const char* reason) {
    if (!value) {
        std::fprintf(stderr, "%s\n", reason);
        std::abort();
    }
}

class FakeWindow final : public IHostFullscreenWindow {
public:
    bool fullscreen = false;
    bool restoresSize = true;
    bool failTransition = false;
    bool failCursor = false;
    HostWindowSize size{1280, 720};
    HostWindowSize desktop{1920, 1080};
    HostWindowSize beforeFullscreen{};
    bool cursorShown = true;
    int cursorCalls = 0;
    int fullscreenCalls = 0;
    int sizeCalls = 0;

    bool IsFullscreen() const override { return fullscreen; }
    void SetFullscreen(bool value) override {
        if (failTransition) throw std::runtime_error("transition refused");
        fullscreenCalls++;
        if (value) {
            beforeFullscreen = size;
            size = desktop;
        } else if (restoresSize) {
            size = beforeFullscreen;
        }
        fullscreen = value;
    }
    HostWindowSize Size() const override { return size; }
    void SetSize(HostWindowSize value) override {
        sizeCalls++;
        size = value;
    }
    void ShowCursor(bool show) override {
        cursorCalls++;
        if (failCursor) throw std::runtime_error("cursor refused");
        cursorShown = show;
    }
};

static void ToggleTest() {
    FakeWindow window;
    HostFullscreenState state(window);
    state.Adopt(HostFullscreenMode::Windowed, window.size);
    Require(window.fullscreenCalls == 0 && window.sizeCalls == 0, "adopting windowed touched the window");
    state.Toggle();
    Require(window.fullscreen && window.size == window.desktop, "toggle did not enter fullscreen");
    state.Toggle();
    Require(!window.fullscreen && window.size == HostWindowSize{1280, 720}, "toggle did not leave fullscreen at the windowed size");
    Require(window.sizeCalls == 0, "a window that restores its own size was resized again");
    window.size = {1000, 562};
    state.Toggle();
    state.Toggle();
    Require(window.size == HostWindowSize{1000, 562}, "a resize between toggles was not remembered");
}

static void RestoreSizeTest() {
    FakeWindow window;
    window.restoresSize = false;
    HostFullscreenState state(window);
    state.Adopt(HostFullscreenMode::Windowed, window.size);
    state.Toggle();
    state.Toggle();
    Require(!window.fullscreen && window.sizeCalls == 1 && window.size == HostWindowSize{1280, 720}, "a window that stays at the desktop size was not restored");
    window.size = {0, 0};
    state.Toggle();
    state.Toggle();
    Require(!window.fullscreen && window.sizeCalls == 2 && window.size == HostWindowSize{1280, 720}, "a minimized toggle overwrote the adopted windowed size");
}

static void AdoptTest() {
    FakeWindow created;
    created.fullscreen = true;
    created.size = created.desktop;
    HostFullscreenState started(created);
    started.Adopt(HostFullscreenMode::Borderless, {960, 540});
    Require(created.fullscreenCalls == 0, "adopting a window created fullscreen switched it again");
    started.Toggle();
    Require(!created.fullscreen && created.size == HostWindowSize{960, 540}, "leaving fullscreen from a fullscreen start did not give the creation size");

    FakeWindow plain;
    HostFullscreenState requested(plain);
    requested.Adopt(HostFullscreenMode::Borderless, plain.size);
    Require(plain.fullscreen && plain.fullscreenCalls == 1, "borderless mode did not enter fullscreen");
    requested.Toggle();
    Require(!plain.fullscreen && plain.size == HostWindowSize{1280, 720}, "leaving a borderless start lost the windowed size");
}

static void FailureTest() {
    FakeWindow window;
    window.restoresSize = false;
    HostFullscreenState state(window);
    state.Adopt(HostFullscreenMode::Windowed, window.size);
    window.size = {800, 600};
    window.failTransition = true;
    bool thrown = false;
    try {
        state.Toggle();
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown && !window.fullscreen, "a refused transition was swallowed");
    window.failTransition = false;
    window.size = {0, 0};
    state.Toggle();
    Require(window.fullscreen, "toggle did not work after a refused transition");
    state.Toggle();
    Require(!window.fullscreen && window.size == HostWindowSize{1280, 720}, "a refused transition overwrote the saved windowed size");
}

static void CursorTest() {
    FakeWindow window;
    HostFullscreenState state(window);
    state.Adopt(HostFullscreenMode::Windowed, window.size);
    state.Refresh(false);
    state.Refresh(true);
    Require(window.cursorCalls == 0 && window.cursorShown, "a windowed run touched the cursor");
    state.Toggle();
    state.Refresh(true);
    Require(window.cursorCalls == 0 && window.cursorShown, "the cursor was hidden for a title that reads the mouse");
    state.Refresh(false);
    Require(window.cursorCalls == 1 && !window.cursorShown, "the cursor stayed visible in fullscreen with no mouse in use");
    state.Refresh(false);
    Require(window.cursorCalls == 1, "an unchanged policy touched the cursor again");
    state.Refresh(true);
    Require(window.cursorCalls == 2 && window.cursorShown, "the cursor stayed hidden after the title opened the mouse");
    state.Refresh(false);
    Require(!window.cursorShown, "the cursor was not hidden again");
    state.Toggle();
    state.Refresh(false);
    Require(window.cursorShown, "the cursor stayed hidden after leaving fullscreen");
    const int calls = window.cursorCalls;
    state.Refresh(false);
    state.Release();
    Require(window.cursorCalls == calls, "Release touched a cursor that was already shown");
    state.Toggle();
    state.Refresh(false);
    Require(!window.cursorShown, "the cursor was not hidden on the second fullscreen");
    state.Release();
    Require(window.cursorShown, "Release did not show the cursor it hid");
    state.Release();
    Require(window.cursorCalls == calls + 2, "a second Release touched the cursor");
}

static void ReleaseFailureTest() {
    FakeWindow window;
    HostFullscreenState state(window);
    state.Adopt(HostFullscreenMode::Windowed, window.size);
    state.Toggle();
    state.Refresh(false);
    Require(!window.cursorShown, "the cursor was not hidden before the failing release");
    window.failCursor = true;
    const int calls = window.cursorCalls;
    state.Release();
    Require(window.cursorCalls == calls + 1, "Release did not try to show the cursor");
    state.Release();
    Require(window.cursorCalls == calls + 1, "Release kept retrying after a refused cursor");
    window.failCursor = false;
    state.Refresh(false);
    Require(!window.cursorShown && window.cursorCalls == calls + 2, "the cursor policy did not recover after a refused release");
}

static void ParseTest() {
    Require(ParseHostFullscreenMode(nullptr) == HostFullscreenMode::Windowed, "unset did not stay windowed");
    Require(ParseHostFullscreenMode("") == HostFullscreenMode::Windowed, "empty did not stay windowed");
    Require(ParseHostFullscreenMode("0") == HostFullscreenMode::Windowed, "0 was not windowed");
    Require(ParseHostFullscreenMode("windowed") == HostFullscreenMode::Windowed, "windowed was not windowed");
    Require(ParseHostFullscreenMode("1") == HostFullscreenMode::Borderless, "1 was not borderless");
    Require(ParseHostFullscreenMode("borderless") == HostFullscreenMode::Borderless, "borderless was not borderless");
    for (const char* legacy : {"2", "true", "false", "yes", "on", "off", "exclusive", "Borderless", "00", " 1", "1 ", "-1"}) {
        bool unrecognized = false;
        Require(ParseHostFullscreenMode(legacy, &unrecognized) == HostFullscreenMode::Borderless, (std::string("a documented non-empty value stopped meaning fullscreen: ") + legacy).c_str());
        Require(unrecognized, (std::string("a legacy value was not flagged: ") + legacy).c_str());
    }
    for (const char* known : {"", "0", "windowed", "1", "borderless"}) {
        bool unrecognized = true;
        ParseHostFullscreenMode(known, &unrecognized);
        Require(!unrecognized, (std::string("a recognised value was flagged: ") + known).c_str());
    }
    bool unrecognized = true;
    ParseHostFullscreenMode(nullptr, &unrecognized);
    Require(!unrecognized, "unset was flagged");
    const std::string warning = HostFullscreenWarning("yes please");
    Require(warning.find("ANYPS5_FULLSCREEN") != std::string::npos && warning.find("'yes please'") != std::string::npos, "the warning did not name the variable and the value");
    Require(warning.find('\n') == std::string::npos, "the warning was not one line");
    const std::string nullWarning = HostFullscreenWarning(nullptr);
    Require(nullWarning.find("ANYPS5_FULLSCREEN=''") != std::string::npos, "a null warning did not sanitize to empty");
    Require(nullWarning.find('\r') == std::string::npos && nullWarning.find('\n') == std::string::npos, "a null warning was not one line");
    const std::string multilineWarning = HostFullscreenWarning("1\r\nborderless");
    Require(multilineWarning.find("ANYPS5_FULLSCREEN='1\\r\\nborderless'") != std::string::npos, "the warning did not escape control characters");
    Require(multilineWarning.find('\r') == std::string::npos && multilineWarning.find('\n') == std::string::npos, "the warning contained raw line breaks");
}

static void WindowSizeParseTest() {
    Require(ParseHostWindowSize("1920x1080") == HostWindowSize{1920, 1080}, "1920x1080 was not parsed");
    Require(ParseHostWindowSize("1x1") == HostWindowSize{1, 1}, "1x1 was not parsed");
    Require(ParseHostWindowSize("16384x16384") == HostWindowSize{16384, 16384}, "the largest size was refused");
    for (const char* invalid : {"", "1920", "x1080", "1920x", "0x1080", "1920x0", "1920X1080", " 1920x1080", "1920x1080 ", "+1920x1080", "-1x5", "16385x100", "1920x1080x1", "99999999999x1", "1920,1080"}) {
        Require(!ParseHostWindowSize(invalid).has_value(), (std::string("an invalid window size was accepted: ") + invalid).c_str());
    }
    Require(!ParseHostWindowSize(nullptr).has_value(), "unset was accepted as a window size");
}

static bool Borderless(const DisplayWindow& window) {
    return (SDL_GetWindowFlags(window.Handle()) & SDL_WINDOW_BORDERLESS) != 0;
}

static void BorderlessCoverTest() {
    const auto cover = BorderlessCoverRect(HostWindowRect{1920, 0, 2560, 1440});
    Require(cover.has_value() && *cover == HostWindowRect{1920, 0, 2560, 1440}, "a borderless window does not cover its whole display");
    Require(!BorderlessCoverRect(HostWindowRect{0, 0, 0, 1080}).has_value(), "a display with no width was covered");
    Require(!BorderlessCoverRect(HostWindowRect{0, 0, 1920, 0}).has_value(), "a display with no height was covered");
    Require(!BorderlessCoverRect(HostWindowRect{0, 0, -1, 1080}).has_value(), "a negative display width was covered");
}

static bool Fullscreen(const DisplayWindow& window) {
    return (SDL_GetWindowFlags(window.Handle()) & SDL_WINDOW_FULLSCREEN) != 0;
}

static bool DisplayRequired() {
    return std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr;
}

static bool SkipsWithoutDisplay(const std::string& reason, bool required) {
    const bool missingVulkanLoader =
        reason.starts_with("DisplayWindow: Failed loading ") &&
        (reason.find("vulkan-1.dll") != std::string::npos ||
         reason.find("libvulkan.1.dylib") != std::string::npos ||
         reason.find("libvulkan.so.1") != std::string::npos);
    return !required && (reason.find("Vulkan support") != std::string::npos ||
                         reason.find("doesn't implement the VK_KHR_surface extension") != std::string::npos ||
                         missingVulkanLoader);
}

static void SkipPolicyTest() {
    const std::string noVulkan = "DisplayWindow: Vulkan support is either not configured in SDL or not available in current SDL video driver (offscreen) or platform";
    Require(SkipsWithoutDisplay(noVulkan, false), "a missing Vulkan window did not skip");
    Require(!SkipsWithoutDisplay(noVulkan, true), "a missing Vulkan window skipped although a display was required");
    const std::string noSurface = "DisplayWindow: Installed Vulkan doesn't implement the VK_KHR_surface extension";
    Require(SkipsWithoutDisplay(noSurface, false), "a Vulkan driver without surface support did not skip");
    Require(!SkipsWithoutDisplay(noSurface, true), "a Vulkan driver without surface support skipped although a display was required");

    for (const char* missingLoader : {
             "DisplayWindow: Failed loading vulkan-1.dll: The specified module could not be found.",
             "DisplayWindow: Failed loading libvulkan.1.dylib: image not found",
             "DisplayWindow: Failed loading libvulkan.so.1: cannot open shared object file"}) {
        Require(SkipsWithoutDisplay(missingLoader, false), "a missing Vulkan loader did not skip");
        Require(!SkipsWithoutDisplay(missingLoader, true), "a missing Vulkan loader skipped although a display was required");
    }
    for (const char* unexpected : {"DisplayWindow: failed to decode icon0.png", "DisplayWindow: initial window extent is smaller than the minimum", "SetWindowSubclass failed", "unrelated error mentioning vulkan-1.dll", ""}) {
        Require(!SkipsWithoutDisplay(unexpected, false), (std::string("an unexpected failure was skipped: ") + unexpected).c_str());
    }
}
static std::filesystem::path OwnDirectory() {
    const auto base = std::filesystem::temp_directory_path();
    for (int attempt = 0; attempt < 100; ++attempt) {
        const auto directory = base / ("anyps5_host_fullscreen_" + std::to_string(static_cast<long long>(::getpid())) + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(attempt));
        if (std::filesystem::create_directory(directory)) return directory;
    }
    Require(false, "could not create a private test directory");
    return {};
}

class OwnedDirectory {
public:
    OwnedDirectory() : directory(OwnDirectory()), previous(std::filesystem::current_path()) {
        std::filesystem::create_directories(directory / "app0" / "sce_sys");
        std::ofstream(directory / "app0" / "sce_sys" / "param.json") << R"({"titleId":"PPSA00000","localizedParameters":{"defaultLanguage":"en-US","en-US":{"titleName":"Fullscreen Test"}}})";
        std::filesystem::current_path(directory);
    }
    ~OwnedDirectory() {
        std::error_code ignored;
        std::filesystem::current_path(previous, ignored);
        std::filesystem::remove_all(directory, ignored);
    }
    OwnedDirectory(const OwnedDirectory&) = delete;
    OwnedDirectory& operator=(const OwnedDirectory&) = delete;
    const std::filesystem::path& Path() const { return directory; }

private:
    std::filesystem::path directory;
    std::filesystem::path previous;
};

static bool VideoAvailable() {
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) == 0) return true;
    Require(!DisplayRequired(), (std::string("a display was required but SDL video failed: ") + SDL_GetError()).c_str());
    std::printf("skipped, no display or Vulkan device: SDL video driver: %s\n", SDL_GetError());
    return false;
}

static bool Open(DisplayWindow& window) {
    try {
        window.Ensure(640, 360);
    } catch (const std::exception& error) {
        Require(SkipsWithoutDisplay(error.what(), DisplayRequired()), (std::string("window creation failed: ") + error.what()).c_str());
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return false;
    }
    return true;
}

static int FailedCreateTest() {
    OwnedDirectory owned;
    std::ofstream(owned.Path() / "app0" / "sce_sys" / "icon0.png", std::ios::binary) << "\x89PNG\r\n\x1a\n not an image";
    if (!VideoAvailable()) return 77;
    {
        DisplayWindow window;
        bool thrown = false;
        try {
            window.Ensure(640, 360);
        } catch (const std::exception& error) {
            thrown = std::strstr(error.what(), "icon0.png") != nullptr;
            if (!thrown) {
                Require(SkipsWithoutDisplay(error.what(), DisplayRequired()), (std::string("window creation failed: ") + error.what()).c_str());
                std::printf("skipped, no display or Vulkan device: %s\n", error.what());
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
                return 77;
            }
        }
        Require(thrown, "a corrupt icon did not stop window creation");
        Require(window.Handle() != nullptr, "the SDL window did not exist when creation failed");
        window.Destroy();
        Require(window.Handle() == nullptr, "Destroy did not release a window whose creation failed");
        window.Destroy();
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}

static void SetWindowModeSetting(const char* value) {
#ifdef _WIN32
    _putenv_s("ANYPS5_WINDOW_MODE", value);
#else
    SDL_setenv("ANYPS5_WINDOW_MODE", value, 1);
#endif
}

static void SetFullscreenSetting(const char* value) {
#ifdef _WIN32
    // SDL_setenv on Windows only changes the process block, which std::getenv does not read.
    _putenv_s("ANYPS5_FULLSCREEN", value);
#else
    SDL_setenv("ANYPS5_FULLSCREEN", value, 1);
#endif
    const char* seen = std::getenv("ANYPS5_FULLSCREEN");
    Require(seen != nullptr && std::strcmp(seen, value) == 0, "the fullscreen setting did not reach the environment that production reads");
}

static int WindowTest() {
    OwnedDirectory owned;
    if (!VideoAvailable()) return 77;
    SetFullscreenSetting("windowed");
    HostWindowSize windowed;
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        Require(!Fullscreen(window), "windowed mode opened fullscreen");
        SDL_GetWindowSize(window.Handle(), &windowed.width, &windowed.height);
        window.ToggleFullscreen();
        Require(Fullscreen(window), "F11 did not enter fullscreen");
        Require(SDL_ShowCursor(SDL_QUERY) == SDL_DISABLE, "the cursor stayed visible in fullscreen with no mouse open");
        window.UpdateTitle();
        window.ToggleFullscreen();
        Require(!Fullscreen(window), "F11 did not leave fullscreen");
        Require(SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE, "the cursor stayed hidden after leaving fullscreen");
        HostWindowSize back;
        SDL_GetWindowSize(window.Handle(), &back.width, &back.height);
        Require(back == windowed, "leaving fullscreen did not restore the windowed size");
    }
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        HostWindowSize before;
        SDL_GetWindowSize(window.Handle(), &before.width, &before.height);
        window.ToggleBorderless();
        Require(Borderless(window) && !Fullscreen(window), "ToggleBorderless did not remove the decorations without fullscreen");
        SDL_Rect display{};
        Require(SDL_GetDisplayBounds(SDL_GetWindowDisplayIndex(window.Handle()), &display) == 0, "the display bounds were not readable");
        int x = 0;
        int y = 0;
        HostWindowSize covered;
        SDL_GetWindowPosition(window.Handle(), &x, &y);
        SDL_GetWindowSize(window.Handle(), &covered.width, &covered.height);
        Require(x == display.x && y == display.y && covered.width == display.w && covered.height == display.h, "the borderless window does not cover its display");
        window.ToggleBorderless();
        HostWindowSize back;
        SDL_GetWindowSize(window.Handle(), &back.width, &back.height);
        Require(!Borderless(window) && back == before, "leaving borderless did not restore the windowed size");
        window.ToggleBorderless();
        window.ToggleFullscreen();
        Require(Fullscreen(window) && !Borderless(window), "F11 while borderless did not leave borderless before entering fullscreen");
        window.ToggleFullscreen();
        Require(!Fullscreen(window) && !Borderless(window), "F11 did not leave fullscreen");
    }
    SetFullscreenSetting("borderless");
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        Require(Fullscreen(window), "borderless mode did not open fullscreen");
        window.ToggleFullscreen();
        HostWindowSize back;
        SDL_GetWindowSize(window.Handle(), &back.width, &back.height);
        Require(!Fullscreen(window) && back == windowed, "leaving a fullscreen start did not give the creation size");
    }
    SetFullscreenSetting("windowed");
    SetWindowModeSetting("borderless");
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        Require(Borderless(window) && !Fullscreen(window), "ANYPS5_WINDOW_MODE=borderless did not start borderless");
        window.ToggleBorderless();
        Require(!Borderless(window) && !Fullscreen(window), "F2 did not leave a borderless start");
    }
    SetFullscreenSetting("borderless");
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        Require(Fullscreen(window) && !Borderless(window), "a fullscreen start did not take precedence over a borderless window mode");
    }
    SetFullscreenSetting("windowed");
    SetWindowModeSetting("yes");
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        Require(!Borderless(window) && !Fullscreen(window), "a window mode other than borderless started borderless");
    }
    SetFullscreenSetting("yes");
    {
        DisplayWindow window;
        if (!Open(window)) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return 77;
        }
        Require(Fullscreen(window), "a legacy non-empty value did not open fullscreen");
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}

#undef main

#ifdef __linux__
static int MinimumWindowSizeTest() {
    OwnedDirectory owned;
    Require(VideoAvailable(), "the SDL dummy video driver did not start");
    SDL_Rect usable{};
    Require(SDL_GetDisplayUsableBounds(0, &usable) == 0, "could not read the usable display bounds");
    Require(usable.w == 480 && usable.h == 800, "unexpected usable display bounds");
    {
        DisplayWindow window;
        window.Ensure(640, 360);
        Require(!Fullscreen(window), "windowed mode opened fullscreen");
        HostWindowSize size;
        SDL_GetWindowSize(window.Handle(), &size.width, &size.height);
        Require(size == HostWindowSize{320, 180}, "initial window size was not 320x180");
        window.ToggleFullscreen();
        Require(Fullscreen(window), "F11 did not enter fullscreen");
        window.ToggleFullscreen();
        Require(!Fullscreen(window), "F11 did not leave fullscreen");
        SDL_GetWindowSize(window.Handle(), &size.width, &size.height);
        Require(size == HostWindowSize{320, 180}, "F11 did not restore the 320x180 window");
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}

static int WaylandWindowTest(bool expectTimeout) {
    const int initialized = SDL_InitSubSystem(SDL_INIT_VIDEO);
    Require(initialized == 0, SDL_GetError());
    SDL_Window* window = SDL_CreateWindow("Wayland test", 0, 0, 640, 360, SDL_WINDOW_SHOWN);
    if (expectTimeout) {
        Require(window == nullptr, "SDL accepted a window that was never configured");
        Require(std::strstr(SDL_GetError(), "Timed out waiting for Wayland xdg-shell initial configure") != nullptr, SDL_GetError());
    } else {
        Require(window != nullptr, SDL_GetError());
        Require((SDL_GetWindowFlags(window) & SDL_WINDOW_SHOWN) != 0, "SDL did not show the configured window");
        SDL_DestroyWindow(window);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}

static bool ReachesSize(const DisplayWindow& window, HostWindowSize wanted) {
    constexpr auto AnswerTime = std::chrono::seconds(5);
    const auto deadline = std::chrono::steady_clock::now() + AnswerTime;
    for (;;) {
        SDL_PumpEvents();
        HostWindowSize size;
        SDL_GetWindowSize(window.Handle(), &size.width, &size.height);
        if (size == wanted) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        SDL_Delay(1);
    }
}

static int WaylandBorderlessTest() {
    OwnedDirectory owned;
    Require(SDL_InitSubSystem(SDL_INIT_VIDEO) == 0, SDL_GetError());
    {
        DisplayWindow window;
        window.Ensure(640, 360);
        HostWindowSize before;
        SDL_GetWindowSize(window.Handle(), &before.width, &before.height);
        SDL_Rect display{};
        Require(SDL_GetDisplayBounds(SDL_GetWindowDisplayIndex(window.Handle()), &display) == 0, SDL_GetError());
        window.ToggleBorderless();
        Require(Fullscreen(window), "F2 did not ask the compositor for a fullscreen window");
        Require(ReachesSize(window, HostWindowSize{display.w, display.h}), "F2 did not size the window to its display");
        window.ToggleBorderless();
        Require(!Fullscreen(window), "leaving borderless kept the window fullscreen");
        Require(ReachesSize(window, before), "leaving borderless did not restore the windowed size");
        window.ToggleBorderless();
        Require(ReachesSize(window, HostWindowSize{display.w, display.h}), "a second F2 did not size the window to its display");
        SDL_SetWindowTitle(window.Handle(), "leave fullscreen");
        Require(ReachesSize(window, before) && !Fullscreen(window), "the compositor did not end the fullscreen window");
        window.ToggleBorderless();
        Require(Fullscreen(window), "F2 did nothing after the compositor had ended the fullscreen window");
        window.ToggleBorderless();
        Require(!Fullscreen(window), "leaving borderless after the compositor had ended it once kept the window fullscreen");
        Require(ReachesSize(window, before), "leaving borderless after the compositor had ended it once did not restore the windowed size");
        window.ToggleBorderless();
        Require(ReachesSize(window, HostWindowSize{display.w, display.h}), "F2 before F11 did not size the window to its display");
        SDL_SetWindowTitle(window.Handle(), "answer late");
        window.ToggleFullscreen();
        Require(Fullscreen(window), "F11 in borderless did not go to fullscreen");
        Require(ReachesSize(window, HostWindowSize{display.w, display.h}), "F11 in borderless did not keep the window at the size of its display");
        window.ToggleFullscreen();
        Require(!Fullscreen(window), "a second F11 did not leave fullscreen");
        Require(ReachesSize(window, before), "F2, F11 and F11 did not bring the window back to its size");
        window.ToggleFullscreen();
        Require(ReachesSize(window, HostWindowSize{display.w, display.h}), "F11 did not size the window to its display");
        window.ToggleBorderless();
        Require(Fullscreen(window), "F2 in fullscreen did not keep the display covered");
        window.ToggleBorderless();
        Require(!Fullscreen(window) && ReachesSize(window, before), "F11, F2 and F2 did not bring the window back to its size");
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "window") == 0) return WindowTest();
    if (argc > 1 && std::strcmp(argv[1], "failedcreate") == 0) return FailedCreateTest();
#ifdef __linux__
    if (argc > 1 && std::strcmp(argv[1], "minimum-size") == 0) return MinimumWindowSizeTest();
    if (argc > 1 && std::strcmp(argv[1], "server-decoration") == 0) return WaylandWindowTest(false);
    if (argc > 1 && std::strcmp(argv[1], "configure-timeout") == 0) return WaylandWindowTest(true);
    if (argc > 1 && std::strcmp(argv[1], "borderless") == 0) return WaylandBorderlessTest();
    if (argc > 1 && std::strcmp(argv[1], "libdecor-configure") == 0) return WaylandWindowTest(false);
    if (argc > 1 && std::strcmp(argv[1], "libdecor-retry") == 0) return WaylandWindowTest(false);
#endif
    ParseTest();
    WindowSizeParseTest();
    Require(WindowModeStartsBorderless("borderless") && !WindowModeStartsBorderless(nullptr), "ANYPS5_WINDOW_MODE=borderless was not recognised");
    for (const char* other : {"", "windowed", "1", "0", "Borderless", "borderless ", "yes"}) {
        Require(!WindowModeStartsBorderless(other), (std::string("a window mode other than borderless started borderless: ") + other).c_str());
    }
    SkipPolicyTest();
    ToggleTest();
    RestoreSizeTest();
    AdoptTest();
    FailureTest();
    CursorTest();
    ReleaseFailureTest();
    BorderlessCoverTest();
    return 0;
}
