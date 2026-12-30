#include "prx/libSceVideoOut/include/DisplayWindow.hpp"
#include "prx/libSceVideoOut/include/HostInputIgnored.hpp"
#include "prx/libSceVideoOut/include/Telemetry.hpp"
#include "prx/libSceVideoOut/include/WindowTitleUpdate.hpp"
#include "prx/libSceAgcDriver/Execution/include/AspectFit.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "Decoder/Png.hpp"
#include "SDL_vulkan.h"
#include "prx/libc/include/general/LogMacros.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include "SDL_syswm.h"
#include <windows.h>
#include <commctrl.h>
#endif

namespace {

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(std::string("DisplayWindow: ") + reason);
}

bool titleReadsHostMouse() {
    return !HostInputIgnored() && MouseIsOpen_nid_no_patch();
}

int initialDisplayIndex() {
    const auto value = std::getenv("ANYPS5_DISPLAY_INDEX");
    if (value == nullptr) return 0;
    char* end = nullptr;
    const auto index = std::strtol(value, &end, 10);
    const auto count = SDL_GetNumVideoDisplays();
    require(end != value && *end == '\0' && index >= 0 && index < count, "ANYPS5_DISPLAY_INDEX is not a connected display index");
    return static_cast<int>(index);
}

bool hostPlacesWindows() {
    const char* driver = SDL_GetCurrentVideoDriver();
    return driver != nullptr && std::strcmp(driver, "wayland") == 0;
}

void applyAppIcon(SDL_Window* window) {
    if (!HasAppIcon_nid_postfix()) return;
    const auto data = GetAppIconData_nid_postfix();
    auto image = Decoder::Png::Decode(std::span<const std::uint8_t>(data.bytes, static_cast<std::size_t>(data.size)));
    require(image.has_value(), "failed to decode icon0.png");
    SDL_Surface* icon = SDL_CreateRGBSurfaceWithFormatFrom(image->pixels.data(), static_cast<int>(image->width), static_cast<int>(image->height), 32, static_cast<int>(image->width * 4), SDL_PIXELFORMAT_RGBA32);
    require(icon != nullptr, SDL_GetError());
    SDL_SetWindowIcon(window, icon);
    SDL_FreeSurface(icon);
}

class SdlHostWindow final : public IHostFullscreenWindow {
public:
    explicit SdlHostWindow(SDL_Window* window) : window(window) {}

    bool IsFullscreen() const override {
        return (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    }

    void SetFullscreen(bool fullscreen) override {
        require(SDL_SetWindowFullscreen(window, fullscreen ? static_cast<Uint32>(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0u) == 0, SDL_GetError());
    }

    HostWindowSize Size() const override {
        HostWindowSize size;
        SDL_GetWindowSize(window, &size.width, &size.height);
        return size;
    }

    void SetSize(HostWindowSize size) override {
        SDL_SetWindowSize(window, size.width, size.height);
    }

    void ShowCursor(bool show) override {
        require(SDL_ShowCursor(show ? SDL_ENABLE : SDL_DISABLE) >= 0, SDL_GetError());
    }

private:
    SDL_Window* window;
};

#ifdef _WIN32
constexpr UINT_PTR DisplayWindowSubclassId = 0x41505335u;
#endif

}

DisplayWindow::~DisplayWindow() {
    Destroy();
}

void DisplayWindow::Ensure(std::uint32_t sourceWidth, std::uint32_t sourceHeight) {
    require(sourceWidth != 0 && sourceHeight != 0, "source extent must be non-zero");
    if (window == nullptr) {
        create(sourceWidth, sourceHeight);
        frame_watchdog::StartFromEnvironment();
    }
    updateAspectRatio(sourceWidth, sourceHeight);
}

void DisplayWindow::create(std::uint32_t sourceWidth, std::uint32_t sourceHeight) {
    SDL_Rect usable{};
    const auto displayIndex = initialDisplayIndex();
    require(SDL_GetDisplayUsableBounds(displayIndex, &usable) == 0, SDL_GetError());
    require(DisplayWindowInitialSizePercent > 0 && DisplayWindowInitialSizePercent <= 100, "initial window size percent must be between 1 and 100");
    require(usable.w > 0 && usable.h > 0, "usable display extent must be positive");
    const auto boundsWidth = static_cast<std::uint32_t>(static_cast<std::uint64_t>(usable.w) * DisplayWindowInitialSizePercent / 100);
    const auto boundsHeight = static_cast<std::uint32_t>(static_cast<std::uint64_t>(usable.h) * DisplayWindowInitialSizePercent / 100);
    auto initialSize = AgcDriver::ComputeContainSize_nid_postfix(sourceWidth, sourceHeight, boundsWidth, boundsHeight, true);
    const char* sizeSetting = std::getenv("ANYPS5_WINDOW_SIZE");
    if (sizeSetting != nullptr && *sizeSetting != '\0') {
        if (const auto size = ParseHostWindowSize(sizeSetting)) {
            initialSize.width = std::max(static_cast<std::uint32_t>(size->width), DisplayWindowMinimumWidth);
            initialSize.height = std::max(static_cast<std::uint32_t>(size->height), DisplayWindowMinimumHeight);
        } else {
            std::fprintf(stderr, "DisplayWindow: ANYPS5_WINDOW_SIZE is not <width>x<height> with each side from 1 to %d; the window keeps its default size\n", HostWindowSizeMaximum);
        }
    }
    require(initialSize.width >= DisplayWindowMinimumWidth && initialSize.height >= DisplayWindowMinimumHeight, "initial window extent is smaller than the minimum");
    const char* fullscreenSetting = std::getenv("ANYPS5_FULLSCREEN");
    bool unrecognizedFullscreen = false;
    const auto fullscreenMode = ParseHostFullscreenMode(fullscreenSetting, &unrecognizedFullscreen);
    if (unrecognizedFullscreen) std::fprintf(stderr, "%s\n", HostFullscreenWarning(fullscreenSetting).c_str());
    const auto title = GetAppTitle_nid_postfix();
    AgcDriverLockVulkanLoader_nid_postfix();
    const auto fullscreenFlag = fullscreenMode == HostFullscreenMode::Borderless ? static_cast<Uint32>(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0u;
    auto vulkanFlag = static_cast<Uint32>(SDL_WINDOW_VULKAN);
#ifdef __linux__
    if (std::getenv("ANYPS5_HEADLESS") != nullptr) vulkanFlag = 0;
#endif
    window = SDL_CreateWindow(title.value, SDL_WINDOWPOS_CENTERED_DISPLAY(displayIndex), SDL_WINDOWPOS_CENTERED_DISPLAY(displayIndex), static_cast<int>(initialSize.width), static_cast<int>(initialSize.height), SDL_WINDOW_SHOWN | vulkanFlag | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | fullscreenFlag);
    AgcDriverUnlockVulkanLoader_nid_postfix();
    require(window != nullptr, SDL_GetError());
    SDL_SetWindowMinimumSize(window, static_cast<int>(DisplayWindowMinimumWidth), static_cast<int>(DisplayWindowMinimumHeight));
    applyAppIcon(window);
    installSubclass();
    hostWindow = std::make_unique<SdlHostWindow>(window);
    fullscreen = std::make_unique<HostFullscreenState>(*hostWindow);
    fullscreen->Adopt(fullscreenMode, HostWindowSize{static_cast<int>(initialSize.width), static_cast<int>(initialSize.height)});
    if (fullscreenMode == HostFullscreenMode::Windowed && WindowModeStartsBorderless(std::getenv("ANYPS5_WINDOW_MODE"))) enterBorderless();
}

void DisplayWindow::updateAspectRatio(std::uint32_t sourceWidth, std::uint32_t sourceHeight) {
    aspectWidth = sourceWidth;
    aspectHeight = sourceHeight;
}

void DisplayWindow::Destroy() noexcept {
    frame_watchdog::Stop();
    if (window == nullptr) return;
    if (fullscreen) fullscreen->Release();
    fullscreen.reset();
    hostWindow.reset();
    removeSubclass();
    SDL_DestroyWindow(window);
    window = nullptr;
    shownTitle = {};
    shaderStatus = nullptr;
    compilingShaders = false;
    borderless = false;
}

SDL_Window* DisplayWindow::Handle() const {
    return window;
}

void DisplayWindow::ToggleFullscreen() {
    require(window != nullptr && fullscreen != nullptr, "window must exist before toggling fullscreen");
    if (borderless && hostPlacesWindows() && hostWindow->IsFullscreen()) {
        borderless = false;
    } else {
        if (borderless) leaveBorderless();
        fullscreen->Toggle();
    }
    fullscreen->Refresh(titleReadsHostMouse());
}

void DisplayWindow::ToggleBorderless() {
    require(window != nullptr && fullscreen != nullptr, "window must exist before toggling borderless");
    const bool endedByHost = hostPlacesWindows() && !hostWindow->IsFullscreen();
    if (borderless && !endedByHost) {
        leaveBorderless();
    } else {
        if (hostWindow->IsFullscreen() && !hostPlacesWindows()) fullscreen->Toggle();
        enterBorderless();
    }
    fullscreen->Refresh(titleReadsHostMouse());
}

void DisplayWindow::enterBorderless() {
    if (hostPlacesWindows()) {
        if (!hostWindow->IsFullscreen()) fullscreen->Toggle();
        borderless = true;
        return;
    }
    const auto displayIndex = SDL_GetWindowDisplayIndex(window);
    require(displayIndex >= 0, SDL_GetError());
    SDL_Rect bounds{};
    require(SDL_GetDisplayBounds(displayIndex, &bounds) == 0, SDL_GetError());
    const auto cover = BorderlessCoverRect(HostWindowRect{bounds.x, bounds.y, bounds.w, bounds.h});
    require(cover.has_value(), "display extent must be positive");
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    SDL_GetWindowPosition(window, &x, &y);
    SDL_GetWindowSize(window, &width, &height);
    windowedRect = HostWindowRect{x, y, width, height};
    SDL_SetWindowBordered(window, SDL_FALSE);
    SDL_SetWindowPosition(window, cover->x, cover->y);
    SDL_SetWindowSize(window, cover->width, cover->height);
    borderless = true;
}

void DisplayWindow::leaveBorderless() {
    if (hostPlacesWindows()) {
        if (hostWindow->IsFullscreen()) fullscreen->Toggle();
        borderless = false;
        return;
    }
    SDL_SetWindowBordered(window, SDL_TRUE);
    if (windowedRect.width > 0 && windowedRect.height > 0) {
        SDL_SetWindowSize(window, windowedRect.width, windowedRect.height);
        SDL_SetWindowPosition(window, windowedRect.x, windowedRect.y);
    }
    borderless = false;
}

void DisplayWindow::DrawableSize(std::uint32_t& width, std::uint32_t& height) const {
    if (window == nullptr) {
        width = 0;
        height = 0;
        return;
    }
    int drawableWidth = 0;
    int drawableHeight = 0;
    SDL_Vulkan_GetDrawableSize(window, &drawableWidth, &drawableHeight);
    width = drawableWidth > 0 ? static_cast<std::uint32_t>(drawableWidth) : 0;
    height = drawableHeight > 0 ? static_cast<std::uint32_t>(drawableHeight) : 0;
}

namespace frame_watchdog {

namespace {

std::atomic<std::int64_t> g_lastFrameNanoseconds{0};

}

namespace {

std::mutex g_watchMutex;
std::condition_variable g_watchWake;
std::thread g_watchThread;
bool g_watchStopping = false;

std::int64_t NowNanoseconds() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Watch(std::uint32_t seconds) {
    const auto threshold = static_cast<std::int64_t>(seconds) * 1000000000;
    HangState state;
    std::unique_lock lock(g_watchMutex);
    while (!g_watchStopping) {
        g_watchWake.wait_for(lock, std::chrono::milliseconds(100), [] { return g_watchStopping; });
        if (g_watchStopping) break;
        if (HangReportDue(state, g_lastFrameNanoseconds.load(std::memory_order_relaxed), NowNanoseconds(), threshold)) {
            APS5_LOG_ERR("no frame for %llu s; last stage: frame presented to the window; shader compilation can take seconds, so this line is a warning and not a hang report", static_cast<unsigned long long>(seconds));
        }
    }
}

}

void Start(std::uint32_t seconds) {
    if (seconds == 0 || g_watchThread.joinable()) return;
    Beat();
    {
        std::lock_guard lock(g_watchMutex);
        g_watchStopping = false;
    }
    g_watchThread = std::thread(Watch, seconds);
}

void Stop() noexcept {
    {
        std::lock_guard lock(g_watchMutex);
        g_watchStopping = true;
    }
    g_watchWake.notify_all();
    if (g_watchThread.joinable()) g_watchThread.join();
}

void StartFromEnvironment() {
    std::uint32_t seconds = 0;
    std::string error;
    if (!ParseHangSeconds(std::getenv("ANYPS5_HANG_SECONDS"), seconds, error)) {
        APS5_LOG_ERR("%s; the watchdog stays off", error.c_str());
        return;
    }
    Start(seconds);
}

bool HangReportDue(HangState& state, std::int64_t beat, std::int64_t now, std::int64_t thresholdNanoseconds) {
    if (beat != state.beat) {
        state.beat = beat;
        state.reported = false;
        return false;
    }
    if (state.reported || now - beat < thresholdNanoseconds) return false;
    state.reported = true;
    return true;
}

bool ParseHangSeconds(const char* text, std::uint32_t& seconds, std::string& error) {
    constexpr std::uint32_t Largest = 86400;
    seconds = 0;
    error.clear();
    if (text == nullptr || *text == '\0') return true;
    std::uint32_t parsed = 0;
    for (const char* digit = text; *digit != '\0'; ++digit) {
        if (*digit < '0' || *digit > '9' || parsed > Largest) {
            error = "ANYPS5_HANG_SECONDS: \"" + std::string(text) + "\" is not a number of seconds between 0 and 86400";
            return false;
        }
        parsed = parsed * 10 + static_cast<std::uint32_t>(*digit - '0');
    }
    if (parsed > Largest) {
        error = "ANYPS5_HANG_SECONDS: \"" + std::string(text) + "\" is not a number of seconds between 0 and 86400";
        return false;
    }
    seconds = parsed;
    return true;
}

void Beat() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    g_lastFrameNanoseconds.store(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count(), std::memory_order_relaxed);
}

}

void DisplayWindow::UpdateTitle(WindowTitleUpdate::Clock::time_point now) {
    require(window != nullptr, "window must exist before updating title");
    frame_watchdog::Beat();
    frameNum++;
    if (titleUpdate.Flip(frameNum, now)) pushTitle();
    if (fullscreen) fullscreen->Refresh(titleReadsHostMouse());
    if (auto* telemetry = VideoOutTelemetry::Instance(); telemetry != nullptr && VideoOutTelemetry::SamplePresent(frameNum)) telemetry->EmitPresent(frameNum, titleUpdate.Fps());
}

void DisplayWindow::RefreshTitle(WindowTitleUpdate::Clock::time_point now) {
    if (window != nullptr && titleUpdate.Refresh(now)) pushTitle();
}

void DisplayWindow::pushTitle() {
    static const AppTitle title = GetAppTitle_nid_postfix();
    if (shaderStatus != nullptr && titleUpdate.FpsUpdated()) {
        bool pending;
        if (shaderStatus(pending)) compilingShaders = pending;
    }
    WindowTitleUpdate::Pipelines pipelines;
    AgcDriverPipelineBuildProgress_nid_no_patch(&pipelines.building, &pipelines.built, &pipelines.replayDone, &pipelines.replayTotal);
    char suffix[96];
    WindowTitleUpdate::FormatPipelineSuffix(pipelines, suffix, sizeof(suffix));
    std::array<char, 256> text{};
    std::snprintf(text.data(), text.size(), "%s | FPS: %.2f (%llu)%s%s", title.value, titleUpdate.Fps(), static_cast<unsigned long long>(frameNum), suffix, compilingShaders ? " | Compiling shaders" : "");
    if (text == shownTitle) return;
    shownTitle = text;
    SDL_SetWindowTitle(window, text.data());
}

void DisplayWindow::installSubclass() {
#ifdef _WIN32
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    require(SDL_GetWindowWMInfo(window, &info) == SDL_TRUE, SDL_GetError());
    require(info.subsystem == SDL_SYSWM_WINDOWS, "unsupported window subsystem");
    const auto attached = SetWindowSubclass(info.info.win.window, reinterpret_cast<SUBCLASSPROC>(&DisplayWindow::windowProc), DisplayWindowSubclassId, reinterpret_cast<DWORD_PTR>(this));
    require(attached != FALSE, "SetWindowSubclass failed");
#endif
}

void DisplayWindow::removeSubclass() noexcept {
#ifdef _WIN32
    if (window == nullptr) return;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window, &info) != SDL_TRUE) return;
    if (info.subsystem != SDL_SYSWM_WINDOWS) return;
    RemoveWindowSubclass(info.info.win.window, reinterpret_cast<SUBCLASSPROC>(&DisplayWindow::windowProc), DisplayWindowSubclassId);
#endif
}

void DisplayWindow::applyAspectRatio(void* hwnd, std::uintptr_t edge, void* rect) const {
#ifdef _WIN32
    if (AgcDriver::PresentationStretches_nid_postfix()) return;
    require(aspectWidth != 0 && aspectHeight != 0, "source extent must be non-zero during resize");
    RECT windowBounds{};
    RECT clientBounds{};
    require(GetWindowRect(static_cast<HWND>(hwnd), &windowBounds) != FALSE, "GetWindowRect failed");
    require(GetClientRect(static_cast<HWND>(hwnd), &clientBounds) != FALSE, "GetClientRect failed");
    const auto frameWidth = (windowBounds.right - windowBounds.left) - (clientBounds.right - clientBounds.left);
    const auto frameHeight = (windowBounds.bottom - windowBounds.top) - (clientBounds.bottom - clientBounds.top);
    require(frameWidth >= 0 && frameHeight >= 0, "invalid window frame extent");
    auto* bounds = static_cast<RECT*>(rect);
    const auto clientWidth = bounds->right - bounds->left - frameWidth;
    const auto clientHeight = bounds->bottom - bounds->top - frameHeight;
    require(clientWidth > 0 && clientHeight > 0, "resized client extent must be positive");
    if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM) {
        const auto width = AgcDriver::ComputeWidthForHeight_nid_postfix(aspectWidth, aspectHeight, static_cast<std::uint32_t>(clientHeight));
        bounds->right = bounds->left + static_cast<LONG>(width) + frameWidth;
        return;
    }
    const auto height = AgcDriver::ComputeHeightForWidth_nid_postfix(aspectWidth, aspectHeight, static_cast<std::uint32_t>(clientWidth));
    if (edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) bounds->top = bounds->bottom - static_cast<LONG>(height) - frameHeight;
    else bounds->bottom = bounds->top + static_cast<LONG>(height) + frameHeight;
#else
    static_cast<void>(hwnd);
    static_cast<void>(edge);
    static_cast<void>(rect);
#endif
}

std::intptr_t DisplayWindow::windowProc(void* hwnd, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam, std::uintptr_t subclassId, std::uintptr_t referenceData) {
#ifdef _WIN32
    static_cast<void>(subclassId);
    if (message == WM_SIZING) {
        reinterpret_cast<const DisplayWindow*>(referenceData)->applyAspectRatio(hwnd, wParam, reinterpret_cast<void*>(lParam));
        return TRUE;
    }
    return DefSubclassProc(static_cast<HWND>(hwnd), message, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam));
#else
    static_cast<void>(hwnd);
    static_cast<void>(message);
    static_cast<void>(wParam);
    static_cast<void>(lParam);
    static_cast<void>(subclassId);
    static_cast<void>(referenceData);
    return 0;
#endif
}
