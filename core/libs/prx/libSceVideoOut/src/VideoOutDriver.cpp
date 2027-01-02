#include <atomic>
#include <bit>
#ifdef __linux__
#include <dlfcn.h>
#endif
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <exception>
#include <memory>
#include <thread>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

#include "SDL.h"
#include "SDL_vulkan.h"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceVideoOut/include/MainThread.hpp"
#include "prx/libSceVideoOut/include/PadInput.hpp"
#include "prx/libSceVideoOut/include/HostPause.hpp"
#include "prx/libSceAudioOut/include/HostPause.hpp"
#include "prx/libSceVideoOut/include/MouseInput.hpp"
#include "prx/libSceAgcDriver/Execution/include/AspectFit.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameLimit.hpp"
#include "prx/libSceVideoOut/include/KeyboardInput.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceVideoOut/include/DialogInput.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/SleepWake.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/Telemetry.hpp"
#if APS5_ENABLE_TIMING_LOG
#include "prx/libSceVideoOut/include/FrameTimingLog.hpp"
#endif
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostHdr.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "prx/libc/include/RunReportComponent.hpp"

APS5_RUN_REPORT_COMPONENT("libSceVideoOut")

namespace {

constexpr std::uint64_t FLIP_ROOM_WAIT_MICROS = 60000000;
constexpr std::uint64_t PRESENT_POLL_MICROS = 10000;
constexpr std::int64_t FRAME_LIMIT_SLICE_NANOS = 20000000;

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(std::string("VideoOut: ") + reason);
}

std::optional<AgcDriver::FramePacer>& framePacer() {
    static std::optional<AgcDriver::FramePacer> pacer = []() -> std::optional<AgcDriver::FramePacer> {
        const auto& limit = AgcDriver::ConfiguredFrameLimit();
        if (!limit) return std::nullopt;
        return AgcDriver::FramePacer(limit->milliFramesPerSecond);
    }();
    return pacer;
}

bool paceFlip(FlipRequest& req) {
    auto& pacer = framePacer();
    if (!pacer) return true;
    const auto clock = [] { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const auto sleep = [&](std::int64_t nanos) {
        PreciseSleepUs(static_cast<unsigned long long>((nanos + 999) / 1000));
        std::lock_guard lock(req.cfg->mutex);
        return !req.cfg->Closed() && !req.cfg->failure;
    };
    return pacer->Pace(clock, sleep, FRAME_LIMIT_SLICE_NANOS);
}

std::uint32_t resolutionIndex(std::uint32_t width, std::uint32_t height) {
    return (width >= 2560 && height >= 1440) ? VIDEO_OUT_RESOLUTION_2160P : VIDEO_OUT_RESOLUTION_1080P;
}

std::optional<std::uint32_t> configuredResolution() {
    const char* value = std::getenv("APS5_OUTPUT_RESOLUTION");
    if (value == nullptr || *value == '\0') return std::nullopt;
    const std::string text(value);
    const char* end = text.data() + text.size();
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    const auto widthResult = std::from_chars(text.data(), end, width);
    const bool separated = widthResult.ec == std::errc{} && widthResult.ptr != end && (*widthResult.ptr == 'x' || *widthResult.ptr == 'X');
    const auto heightResult = separated ? std::from_chars(widthResult.ptr + 1, end, height) : std::from_chars_result{end, std::errc::invalid_argument};
    if (!separated || heightResult.ec != std::errc{} || heightResult.ptr != end || width == 0 || height == 0) {
        throw std::runtime_error("VideoOut: APS5_OUTPUT_RESOLUTION must be <width>x<height> with positive integers, got \"" + text + "\"");
    }
    return resolutionIndex(width, height);
}

bool readHostClipboard(std::string& text) {
    if (SDL_HasClipboardText() != SDL_TRUE) return false;
    char* raw = SDL_GetClipboardText();
    if (raw == nullptr) return false;
    text.assign(raw);
    SDL_free(raw);
    return true;
}

void copyHostClipboard(const char* text, std::size_t size) {
    const std::string utf8(text, size);
    OnMainThread([&] {
        if (SDL_SetClipboardText(utf8.c_str()) < 0) std::fprintf(stderr, "[videoout] IME clipboard copy failed: %s\n", SDL_GetError());
    });
}

bool HeadlessMode() {
#ifdef __linux__
    static const bool headless = std::getenv("ANYPS5_HEADLESS") != nullptr;
    return headless;
#else
    return false;
#endif
}

struct HeadlessContext {
    std::atomic<std::uint32_t> width;
    std::atomic<std::uint32_t> height;
};

HeadlessContext headlessContext{VIDEO_OUT_DEFAULT_WIDTH, VIDEO_OUT_DEFAULT_HEIGHT};

const char* const headlessExtensionNames[] = {"VK_KHR_surface", "VK_EXT_headless_surface"};

std::vector<const char*> headlessExtensions() {
    return {std::begin(headlessExtensionNames), std::end(headlessExtensionNames)};
}

VkSurfaceKHR createHeadlessSurface(void*, VkInstance instance) {
#ifdef __linux__
    static void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (loader == nullptr) throw std::runtime_error("libvulkan.so.1 not available");
    auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
    if (!getProc) throw std::runtime_error("vkGetInstanceProcAddr not available");
    auto fn = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(getProc(instance, "vkCreateHeadlessSurfaceEXT"));
    if (!fn) throw std::runtime_error("vkCreateHeadlessSurfaceEXT not available");
    VkHeadlessSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const auto result = fn(instance, &info, nullptr, &surface);
    if (result != VK_SUCCESS) throw std::runtime_error("vkCreateHeadlessSurfaceEXT failed: " + std::to_string(static_cast<int>(result)));
    return surface;
#else
    static_cast<void>(instance);
    throw std::runtime_error("ANYPS5_HEADLESS is supported on Linux only");
#endif
}
void headlessDrawableSize(void* context, std::uint32_t* width, std::uint32_t* height) {
    const auto* ctx = static_cast<const HeadlessContext*>(context);
    *width = ctx->width.load();
    *height = ctx->height.load();
}

std::vector<const char*> windowExtensions(SDL_Window* window) {
    return OnMainThread([&] {
        unsigned extensionCount = 0;
        if (!SDL_Vulkan_GetInstanceExtensions(window, &extensionCount, nullptr)) throw std::runtime_error(std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());
        std::vector<const char*> extensions(extensionCount);
        if (!SDL_Vulkan_GetInstanceExtensions(window, &extensionCount, extensions.data())) throw std::runtime_error(std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());
        extensions.resize(extensionCount);
        return extensions;
    });
}

VkSurfaceKHR createWindowSurface(void* context, VkInstance instance) {
    return OnMainThread([&] {
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(context), instance, &surface)) throw std::runtime_error(std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
        return surface;
    });
}

void windowDrawableSize(void* context, std::uint32_t* width, std::uint32_t* height) {
    OnMainThread([&] {
        if ((SDL_GetWindowFlags(static_cast<SDL_Window*>(context)) & SDL_WINDOW_MINIMIZED) != 0) {
            *width = 0;
            *height = 0;
            return;
        }
        int drawableWidth = 0;
        int drawableHeight = 0;
        SDL_Vulkan_GetDrawableSize(static_cast<SDL_Window*>(context), &drawableWidth, &drawableHeight);
        *width = drawableWidth > 0 ? static_cast<std::uint32_t>(drawableWidth) : 0;
        *height = drawableHeight > 0 ? static_cast<std::uint32_t>(drawableHeight) : 0;
    });
}

void checkConfig(const VideoOutConfig& cfg) {
    cfg.Check();
}

void resolveFlipBuffer(FlipRequest& request, const VideoOutConfig& cfg) {
    if (request.index < 0) {
        request.width = cfg.width;
        request.height = cfg.height;
        return;
    }
    request.buffer = cfg.buffers[request.index];
    if (!request.buffer.Occupied()) {
        static std::array<std::atomic<bool>, VIDEO_OUT_BUFFER_NUM_MAX> reported{};
        if (!reported[request.index].exchange(true)) std::fprintf(stderr, "[videoout] GPU flip of unregistered buffer %d on handle %u presents black\n", request.index, request.outputHandle);
        request.unregistered = true;
        request.width = cfg.width;
        request.height = cfg.height;
        return;
    }
    require(request.buffer.groupIndex < VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX, "invalid buffer group");
    if (!request.groupCaptured) request.group = cfg.groups[request.buffer.groupIndex];
    require(request.group.occupied, "buffer group is not registered");
    require(request.buffer.dataAddress != 0, "null registered buffer address");
    static_cast<void>(DescribeVideoOutBuffer(request.buffer, request.group));
    request.width = request.group.attribute.width;
    request.height = request.group.attribute.height;
}

struct FlipModeMismatch final : std::runtime_error {
    FlipModeMismatch() : std::runtime_error("flip mode does not match the port's flip master") {}
};

// Wakes flip-room waiters under the queue lock. A submitter that found the queue full under that lock
// is then either before its next check, and sees the released slot, or already waiting.
void notifyFlipRoom(FlipQueue& queue) {
    std::lock_guard lock(queue.mutex);
    queue.changed.NotifyAll();
}

class RenderingWait final : public AgcDriver::IRenderingWait {
    std::shared_ptr<VideoOutConfig> _config;
    std::uint32_t _index;
    std::uint64_t _ticket;
public:
    RenderingWait(std::shared_ptr<VideoOutConfig> config, std::uint32_t index, std::uint64_t ticket)
        : _config(std::move(config)), _index(index), _ticket(ticket) {}
    void Wait() override {
        std::unique_lock lock(_config->mutex);
        _config->vblankCond.wait(lock, _config->shutdownToken, [&] {
            return _config->failure || _config->Closed() ||
                _config->bufferReuse[_index].IsComplete(_ticket);
        });
        _config->CheckAlive();
    }
};

class ReachedFlipsWait final : public AgcDriver::IRenderingWait {
    std::shared_ptr<VideoOutConfig> _config;
    std::uint32_t _index;
public:
    ReachedFlipsWait(std::shared_ptr<VideoOutConfig> config, std::uint32_t index) : _config(std::move(config)), _index(index) {}
    void Wait() override {
        std::unique_lock lock(_config->mutex);
        const auto& reuse = _config->bufferReuse[_index];
        const auto flips = reuse.Reached();
        _config->vblankCond.wait(lock, _config->shutdownToken, [&] { return _config->failure || _config->Closed() || reuse.AreComplete(flips); });
        _config->CheckAlive();
    }
};

class VideoOutput final : public AgcDriver::IVideoOutput {
public:
    VideoOutput(std::shared_ptr<VideoOutConfig> config, std::shared_ptr<FlipQueue> requests) : cfg(std::move(config)), queue(std::move(requests)) {}

    std::shared_ptr<AgcDriver::IRenderingWait> CaptureRenderingWait(std::uint32_t index) override {
        std::lock_guard lock(cfg->mutex);
        checkConfig(*cfg);
        require(index < VIDEO_OUT_BUFFER_NUM_MAX && cfg->buffers[index].Occupied(), "wait buffer is not registered");
        return std::make_shared<RenderingWait>(cfg, index, cfg->bufferReuse[index].Capture());
    }

    std::shared_ptr<AgcDriver::IRenderingWait> CaptureReachedFlipsWait(std::uint32_t index) override {
        return ReachedFlipsWait_nid_no_patch(cfg, index);
    }

    void WaitForFlipRoom() override {
        std::unique_lock queueLock(queue->mutex);
        bool room = false;
        for (;;) {
            const auto holdEpoch = queue->hold.Epoch();
            room = queue->changed.WaitUntil(queueLock, TimedWait::DeadlineNanos(FLIP_ROOM_WAIT_MICROS), [&] {
                return queue->failure || queue->stopping || cfg->shutdownToken.stop_requested() || queue->reservations.load() < VIDEO_OUT_FLIP_QUEUE_CAPACITY;
            });
            if (queue->failure) std::rethrow_exception(queue->failure);
            if (queue->stopping || cfg->shutdownToken.stop_requested()) throw ProcessShutdown{};
            if (room || !queue->hold.Overlapped(holdEpoch)) break;
        }
        require(room, "flip queue stayed full for 60 s: the presenter is not completing flips");
    }

    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo& info) override { return Reserve(info, false); }
    std::shared_ptr<AgcDriver::IFlipRequest> TryReserve(const AgcDriver::FlipInfo& info) override { return Reserve(info, true); }

    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo& info, bool limited) {
        // All flip modes are presented at the next vsync.
        require(ValidVideoOutFlipMode(info.mode), "unsupported flip mode");
        require(info.index >= VIDEO_OUT_BUFFER_INDEX_BLACK && info.index < VIDEO_OUT_BUFFER_NUM_MAX, "invalid flip index");
        auto request = std::make_shared<FlipRequest>();
        request->cfg = cfg;
        request->queue = queue;
        request->index = info.index;
        request->outputHandle = info.handle;
        request->flipMode = static_cast<int>(info.mode);
        request->flipArg = info.argument;
        request->submitTsc = sceKernelReadTsc();
        request->submitter = VideoOutThreadToken();
        std::vector<std::shared_ptr<FlipRequest>> held;
        std::lock_guard queueLock(queue->mutex);
        if (queue->failure) std::rethrow_exception(queue->failure);
        if (queue->stopping || cfg->shutdownToken.stop_requested()) throw ProcessShutdown{};
        if (limited && queue->reservations.load() >= VIDEO_OUT_FLIP_QUEUE_CAPACITY) return {};
        std::lock_guard lock(cfg->mutex);
        checkConfig(*cfg);
        if (!cfg->FlipModeMatchesLink(static_cast<int>(info.mode))) throw FlipModeMismatch{};
        request->generation = cfg->generation;
        request->flipRate = cfg->flipRate;
        if (info.index >= 0) {
            if (limited) require(cfg->buffers[info.index].Occupied(), "EOP flip buffer is not registered");
            else request->ReserveReuseLocked();
        }
        ++queue->reservations;
        ++cfg->flipStatus.flipPendingNum;
        if (info.index >= 0) ++cfg->bufferPending[info.index];
        if (info.index >= 0 && cfg->buffers[info.index].Occupied() && cfg->buffers[info.index].groupIndex < VIDEO_OUT_BUFFER_ATTRIBUTE_NUM_MAX && cfg->groups[cfg->buffers[info.index].groupIndex].occupied) {
            request->group = cfg->groups[cfg->buffers[info.index].groupIndex];
            request->groupCaptured = true;
        }
        request->reserved = true;
        request->id = ++queue->nextFlipId;
        if (cfg->flipMaster) {
            request->master = cfg->flipMaster;
            for (auto it = queue->uncapturedSlaveFlips.begin(); it != queue->uncapturedSlaveFlips.end();) {
                auto earlier = it->lock();
                if (earlier && earlier->cfg != cfg) {
                    held.push_back(std::move(earlier));
                    ++it;
                    continue;
                }
                if (earlier) {
                    earlier->replaced = true;
                    earlier->ReleaseLocked();
                    queue->parkedSlaveFlips.remove(earlier);
                    queue->requests.remove(earlier);
                    held.push_back(std::move(earlier));
                }
                it = queue->uncapturedSlaveFlips.erase(it);
            }
            queue->uncapturedSlaveFlips.push_back(request);
        }
        if (cfg->flipSlaves != 0) {
            for (auto it = queue->uncapturedSlaveFlips.begin(); it != queue->uncapturedSlaveFlips.end();) {
                auto slave = it->lock();
                if (slave && slave->master != cfg) {
                    held.push_back(std::move(slave));
                    ++it;
                    continue;
                }
                if (slave) {
                    if (!request->capture) request->capture = std::make_shared<FlipCapture>();
                    slave->captor = request->capture;
                    slave->captured = true;
                    held.push_back(std::move(slave));
                }
                it = queue->uncapturedSlaveFlips.erase(it);
            }
        }
        return request;
    }

    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
        {
            std::lock_guard lock(queue->mutex);
            if (!queue->failure) queue->failure = error;
            queue->changed.NotifyAll();
        }
        {
            std::lock_guard lock(cfg->mutex);
            if (!cfg->failure) cfg->failure = error;
            cfg->vblankCond.notify_all();
        }
    }

private:
    std::shared_ptr<VideoOutConfig> cfg;
    std::shared_ptr<FlipQueue> queue;
};

}

std::uint64_t VideoOutThreadToken() {
    static std::atomic<std::uint64_t> issued{0};
    static thread_local const std::uint64_t token = ++issued;
    return token;
}

FlipRequest::~FlipRequest() {
    if (!reserved) return;
    bool released = false;
    {
        std::lock_guard lock(cfg->mutex);
        released = ReleaseLocked();
    }
    if (released) {
        std::lock_guard queueLock(queue->mutex);
        queue->changed.NotifyAll();
    }
}

void FlipRequest::Submitted() {
    std::lock_guard lock(cfg->mutex);
    if (!terminal) ReserveReuseLocked();
}

void FlipRequest::ReserveReuseLocked() {
    if (index >= 0 && reuseTicket == 0) reuseTicket = cfg->bufferReuse[index].Reserve();
}

void FlipRequest::CompleteReuseLocked() noexcept {
    if (reuseTicket != 0) cfg->bufferReuse[index].Complete(reuseTicket);
}

bool FlipRequest::ReleaseLocked() noexcept {
    if (!reserved || terminal) return false;
    --cfg->flipStatus.flipPendingNum;
    --queue->reservations;
    cfg->unreadLinearFlips.erase(vblank);
    if (index >= 0) {
        --cfg->bufferPending[index];
        CompleteReuseLocked();
    }
    terminal = true;
    if (capture) {
        int pending = FlipCapture::Pending;
        capture->state.compare_exchange_strong(pending, FlipCapture::NotShown);
    }
    cfg->vblankCond.notify_all();
    return true;
}

std::shared_ptr<AgcDriver::IRenderingWait> ReachedFlipsWait_nid_no_patch(std::shared_ptr<VideoOutConfig> cfg, std::uint32_t index) {
    {
        std::lock_guard lock(cfg->mutex);
        checkConfig(*cfg);
        require(index < VIDEO_OUT_BUFFER_NUM_MAX && cfg->buffersEverRegistered.test(index), "wait buffer was never registered");
    }
    return std::make_shared<ReachedFlipsWait>(std::move(cfg), index);
}

void FlipRequest::Cancel() noexcept {
    bool released = false;
    {
        std::lock_guard lock(cfg->mutex);
        released = ReleaseLocked();
    }
    if (released) {
        std::lock_guard queueLock(queue->mutex);
        queue->changed.NotifyAll();
    }
}

void FlipRequest::GpuReached() {
    std::lock_guard lock(cfg->mutex);
    if (reserved && !terminal && index >= 0) cfg->bufferReuse[index].Reach(reuseTicket);
}

void FlipRequest::GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>& frameTiming) {
    require(frameTiming != nullptr, "missing frame timing");
    timing = frameTiming;
    {
        AgcDriver::PerformanceContext timingContext(timing.get());
        AgcDriver::PerformanceTimer readiness("VideoOut.Readiness");
        std::lock_guard queueLock(queue->mutex);
        if (queue->failure) std::rethrow_exception(queue->failure);
        if (queue->stopping || cfg->shutdownToken.stop_requested()) throw ProcessShutdown{};
        std::lock_guard lock(cfg->mutex);
        cfg->CheckAlive();
        if (cfg->Closed()) {
            if (ReleaseLocked()) queue->changed.NotifyAll();
            return;
        }
        if (replaced) return;
        require(reserved && !ready && !terminal && cfg->generation == generation, "invalid flip readiness transition");
        resolveFlipBuffer(*this, *cfg);
        if (master == nullptr) {
            const auto interval = static_cast<uint64_t>(flipRate + 1);
            require(cfg->lastFlipVblank <= std::numeric_limits<uint64_t>::max() - interval, "flip interval overflow");
            vblank = std::max(cfg->lastFlipVblank + interval, cfg->vblankStatus.count);
            cfg->lastFlipVblank = vblank;
            const bool readsLinear = index >= 0 && !unregistered && DescribeVideoOutBuffer(buffer, group).tilingMode == AgcDriver::DisplayTilingLinear;
            const bool hidesOverlay = index < 0 && cfg->busType == VIDEO_OUT_BUS_TYPE_OVERLAY;
            if (readsLinear || hidesOverlay) cfg->unreadLinearFlips.emplace(vblank, submitter);
        }
        readiness.Mark("locks_validate");
        queuedAt = AgcDriver::FrameTiming::Clock::now();
        if (index >= 0) cfg->bufferReuse[index].Reach(reuseTicket);
        queue->requests.push_back(shared_from_this());
        readyClockNanos = KernelGuestClockNanos_nid_no_patch();
        ready = true;
    }
    queue->changed.NotifyAll();
    // The worker is done once the request is queued: hardware does not stall the command processor
    // on a flip, and the title observes completion through flipPendingNum, which processFlip drops
    // once the frame's GPU work and its presentation have completed (see Driver::Present). A
    // presentation failure reaches the worker through ReportFailure at its next packet. Debug aid:
    // APS5_SYNC_FLIP=1 parks the worker until the presenter is done, as before.
    static const bool syncFlip = std::getenv("APS5_SYNC_FLIP") != nullptr;
    if (!syncFlip || master != nullptr) return;
    std::unique_lock lock(cfg->mutex);
    cfg->vblankCond.wait(lock, cfg->shutdownToken, [&] { return gpuComplete || cfg->failure || cfg->closing; });
    checkConfig(*cfg);
    require(gpuComplete, "flip preparation did not complete on GPU");
}

void FlipRequest::Fail(std::exception_ptr error) noexcept {
    if (!error) std::terminate();
    {
        std::lock_guard lock(cfg->mutex);
        if (!cfg->failure) cfg->failure = error;
        ReleaseLocked();
    }
    std::lock_guard queueLock(queue->mutex);
    queue->changed.NotifyAll();
}

namespace {

std::atomic<VideoOutDriver*> RunningDriver{nullptr};

}

VideoOutDriver& VideoOutDriver::Get() {
    static VideoOutDriver instance;
    RunningDriver.store(&instance, std::memory_order_release);
    return instance;
}

bool VideoOutBufferRegistered_nid_postfix(int handle, int index) {
    auto* driver = RunningDriver.load(std::memory_order_acquire);
    if (!driver) return false;
    const auto config = driver->FindConfig(handle);
    if (!config) return false;
    std::lock_guard lock(config->mutex);
    if (config->Closed()) return false;
    if (index == VIDEO_OUT_BUFFER_INDEX_BLACK || index == VIDEO_OUT_BUFFER_INDEX_BLANK) return true;
    if (index < 0 || index >= VIDEO_OUT_BUFFER_NUM_MAX) return false;
    return config->buffers[index].Occupied();
}

VideoOutDriver::VideoOutDriver() {
    OnMainThread([] {
        SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
        SDL_SetHint(SDL_HINT_IME_SUPPORT_EXTENDED_TEXT, "1");
#ifdef _WIN32
        SDL_SetHintWithPriority(SDL_HINT_DIRECTINPUT_ENABLED, "0", SDL_HINT_DEFAULT);
        if (std::getenv("APS5_NO_WGI") != nullptr) SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_WGI, "0", SDL_HINT_DEFAULT);
#endif
#ifdef __linux__
        if (HeadlessMode()) SDL_setenv("SDL_VIDEODRIVER", "offscreen", 1);
        else SDL_SetHint(SDL_HINT_VIDEODRIVER, "wayland,x11");
#endif
        if (const char* keepAwake = std::getenv("ANYPS5_KEEP_AWAKE"); keepAwake != nullptr && std::strcmp(keepAwake, "0") == 0) SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0) {
            throw std::runtime_error(std::string("SDL_InitSubSystem(VIDEO) failed: ") + SDL_GetError());
        }
    });
    try {
        AgcDriverWaitIdle_nid_postfix();
        std::promise<void> started;
        auto attached = started.get_future();
        presentThread = Libc::StartHostJThread([this, &started](std::stop_token token) {
            try {
                AgcDriverRaiseWorkerThreadPriority_nid_postfix("presenter");
            } catch (...) {
                started.set_exception(std::current_exception());
                return;
            }
            presentLoop(token, started);
        });
        attached.get();
        vblankThread = Libc::StartHostJThread([this](std::stop_token token) { vblankLoop(token); });
        LibcRegisterShutdown_nid_postfix([] { VideoOutDriver::Get().Shutdown(); });
    } catch (...) {
        if (vblankThread.joinable()) {
            vblankThread.request_stop();
            flipQueue->changed.NotifyAll();
            vblankThread.join();
        }
        if (presentThread.joinable()) {
            presentThread.request_stop();
            flipQueue->changed.NotifyAll();
            presentThread.join();
        }
        OnMainThread([] { SDL_QuitSubSystem(SDL_INIT_VIDEO); });
        throw;
    }
}

VideoOutDriver::~VideoOutDriver() {
    if (!stopped) Shutdown();
}

void VideoOutDriver::Shutdown() {
    require(std::this_thread::get_id() != presentThread.get_id(), "presentation thread cannot stop itself");
    std::lock_guard shutdownLock(shutdownMutex);
    if (stopped) return;
    LibcRequestShutdown_nid_postfix();
    {
        std::lock_guard queueLock(flipQueue->mutex);
        flipQueue->stopping = true;
    }
    presentThread.request_stop();
    vblankThread.request_stop();
    flipQueue->changed.NotifyAll();
    presentThread.join();
    vblankThread.join();
    {
        std::lock_guard lock(mutex);
        for (int handle = 1; handle < VIDEO_OUT_NUM_MAX; ++handle) {
            if (outputs[handle]) close(handle);
        }
    }
    OnMainThread([] { SDL_QuitSubSystem(SDL_INIT_VIDEO); });
    stopped = true;
    std::lock_guard lock(flipQueue->mutex);
    if (flipQueue->failure) std::rethrow_exception(flipQueue->failure);
}

int VideoOutDriver::Open(int busType) {
    std::unique_lock lock(mutex);
    const int handle = busType == VIDEO_OUT_BUS_TYPE_HMD2_MAIN ? VIDEO_OUT_HMD_HANDLE : busType + 1;
    std::shared_ptr<VideoOutConfig> previous;
    for (std::shared_ptr<VideoOutConfig> settled;; settled = previous) {
        {
            std::lock_guard queueLock(flipQueue->mutex);
            if (flipQueue->failure) std::rethrow_exception(flipQueue->failure);
            if (flipQueue->stopping || LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
        }
        require(handle > 0 && handle < VIDEO_OUT_NUM_MAX, "invalid output bus");
        previous = contexts[handle];
        if (!previous) break;
        {
            std::lock_guard cfgLock(previous->mutex);
            if (previous->opened) return -1;
        }
        if (previous == settled) break;
        lock.unlock();
        AgcDriverWaitForVideoOutReopen_nid_no_patch(static_cast<std::uint32_t>(handle), reinterpret_cast<std::uint64_t>(previous->bufferLabels.data()), sizeof(previous->bufferLabels));
        lock.lock();
    }
    uint64_t generation = 1;
    if (previous) {
        std::lock_guard cfgLock(previous->mutex);
        require(previous->generation != std::numeric_limits<uint64_t>::max(), "port generation overflow");
        generation = previous->generation + 1;
    }
    auto cfg = std::make_shared<VideoOutConfig>();
    cfg->handle = handle;
    cfg->generation = generation;
    cfg->busType = busType;
    cfg->opened = true;
    cfg->flipRate = ConfiguredFlipRate(0);
    cfg->flipStatus.flipArg = -1;
    cfg->flipStatus.currentBuffer = -1;
    auto output = std::make_shared<VideoOutput>(cfg, flipQueue);
    AgcDriverRegisterVideoOutput_nid_postfix(static_cast<uint32_t>(handle), output);
    contexts[handle] = std::move(cfg);
    outputs[handle] = std::move(output);
    return handle;
}

bool VideoOutDriver::Close(int handle) {
    std::lock_guard lock(mutex);
    if (LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
    if (handle > 0 && handle < VIDEO_OUT_NUM_MAX && contexts[handle] != nullptr) {
        if (outputs[handle] == nullptr) return false;
        std::lock_guard cfgLock(contexts[handle]->mutex);
        if (contexts[handle]->flipSlaves != 0) NotImplemented_nid_no_patch("sceVideoOutClose");
    }
    return close(handle);
}

bool VideoOutDriver::close(int handle) {
    require(handle > 0 && handle < VIDEO_OUT_NUM_MAX && outputs[handle] != nullptr, "invalid close handle");
    AgcDriverUnregisterVideoOutput_nid_postfix(static_cast<uint32_t>(handle), outputs[handle]);
    outputs[handle].reset();
    auto cfg = contexts[handle];
    std::list<std::shared_ptr<FlipRequest>> dropped;
    std::shared_ptr<VideoOutConfig> master;
    {
        std::lock_guard cfgLock(cfg->mutex);
        cfg->opened = false;
        cfg->closing = true;
        if (handle == VIDEO_OUT_HMD_HANDLE) {
            for (std::uint32_t index = 0; index < cfg->buffers.size(); ++index) AgcDriverHmdUnregisterBuffer_nid_no_patch(index);
        }
        master = std::move(cfg->flipMaster);
        const auto removeEvents = [handle](const auto& events, int kind) {
            for (const auto& event : events) {
                const auto result = EqueueDeleteEvent_nid_postfix(event.eq, VideoOutEventIdent(kind, handle), EVFILT_VIDEO_OUT);
                require(result == EQUEUE_OK || result == SCE_KERNEL_ERROR_EBADF || result == SCE_KERNEL_ERROR_ENOENT, "event removal during close failed");
            }
        };
        removeEvents(cfg->flipEvents, VIDEO_OUT_EVENT_FLIP);
        removeEvents(cfg->vblankEvents, VIDEO_OUT_EVENT_VBLANK);
        removeEvents(cfg->preVblankEvents, VIDEO_OUT_EVENT_PRE_VBLANK_START);
        removeEvents(cfg->outputModeEvents, VIDEO_OUT_EVENT_SET_MODE);
        removeEvents(cfg->vrrStatusEvents, VIDEO_OUT_EVENT_VRR_STATUS);
        cfg->flipEvents.clear();
        cfg->vblankEvents.clear();
        cfg->preVblankEvents.clear();
        cfg->outputModeEvents.clear();
        cfg->vrrStatusEvents.clear();
        cfg->vblankCond.notify_all();
    }
    {
        std::lock_guard queueLock(flipQueue->mutex);
        for (auto it = flipQueue->parkedSlaveFlips.begin(); it != flipQueue->parkedSlaveFlips.end();) {
            if ((*it)->cfg == cfg) dropped.splice(dropped.end(), flipQueue->parkedSlaveFlips, it++);
            else ++it;
        }
        flipQueue->uncapturedSlaveFlips.remove_if([&](const std::weak_ptr<FlipRequest>& weak) {
            const auto request = weak.lock();
            return request == nullptr || request->cfg == cfg;
        });
    }
    if (!dropped.empty()) {
        std::lock_guard cfgLock(cfg->mutex);
        for (const auto& request : dropped) request->ReleaseLocked();
    }
    if (master) {
        std::lock_guard masterLock(master->mutex);
        --master->flipSlaves;
    }
    notifyFlipRoom(*flipQueue);
    return true;
}

std::shared_ptr<VideoOutConfig> VideoOutDriver::FindConfig(int handle) {
    std::lock_guard lock(mutex);
    if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX) return nullptr;
    return contexts[handle];
}

std::shared_ptr<VideoOutConfig> VideoOutDriver::GetConfig(int handle) {
    {
        std::lock_guard lock(flipQueue->mutex);
        if (flipQueue->failure) std::rethrow_exception(flipQueue->failure);
        if (flipQueue->stopping || LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
    }
    std::lock_guard lock(mutex);
    require(handle > 0 && handle < VIDEO_OUT_NUM_MAX && contexts[handle] != nullptr, "invalid output handle");
    auto cfg = contexts[handle];
    std::lock_guard cfgLock(cfg->mutex);
    checkConfig(*cfg);
    return cfg;
}

bool VideoOutDriver::IsOpen(int handle) {
    return GetConfig(handle) != nullptr;
}

bool VideoOutDriver::HasConfig(int handle) {
    std::shared_ptr<VideoOutConfig> cfg;
    {
        std::lock_guard lock(mutex);
        if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX || contexts[handle] == nullptr) return false;
        cfg = contexts[handle];
    }
    std::lock_guard cfgLock(cfg->mutex);
    return cfg->opened && !cfg->closing;
}

int VideoOutDriver::GetBusType(int handle) {
    std::shared_ptr<VideoOutConfig> cfg;
    {
        std::lock_guard lock(mutex);
        if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX || contexts[handle] == nullptr) return -1;
        cfg = contexts[handle];
    }
    std::lock_guard cfgLock(cfg->mutex);
    return cfg->opened && !cfg->closing ? cfg->busType : -1;
}

int VideoOutDriver::SubmitFlip(int handle, int index, int flipMode, int64_t flipArg) {
    if (LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
    if (flipQueue->reservations.load() >= VIDEO_OUT_FLIP_QUEUE_CAPACITY) {
        std::unique_lock lock(flipQueue->mutex);
        const bool room = flipQueue->changed.WaitUntil(lock, TimedWait::DeadlineNanos(FLIP_ROOM_WAIT_MICROS), [&] {
            return flipQueue->failure || flipQueue->stopping || LibcShutdownToken_nid_postfix().stop_requested() || flipQueue->reservations.load() < VIDEO_OUT_FLIP_QUEUE_CAPACITY;
        });
        if (flipQueue->failure) std::rethrow_exception(flipQueue->failure);
        if (flipQueue->stopping || LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
        if (!room) return VIDEO_OUT_ERROR_FLIP_QUEUE_FULL;
    }
    try {
        AgcDriverSubmitFlip_nid_postfix(AgcDriver::FlipInfo{static_cast<std::uint32_t>(handle), index, static_cast<std::uint32_t>(flipMode), flipArg});
    } catch (const FlipModeMismatch&) {
        return VIDEO_OUT_ERROR_INVALID_FLIP_MODE;
    }
    return 0;
}

int VideoOutDriver::SubmitEopFlip(int handle, int index, int flipMode, int64_t flipArg, std::uint32_t* token) {
    std::lock_guard lock(mutex);
    if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX || !outputs[handle]) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (!ValidVideoOutFlipMode(flipMode)) return VIDEO_OUT_ERROR_INVALID_VALUE;
    if (index < VIDEO_OUT_BUFFER_INDEX_BLACK || index >= VIDEO_OUT_BUFFER_NUM_MAX) return VIDEO_OUT_ERROR_INVALID_INDEX;
    const auto cfg = contexts[handle];
    {
        std::lock_guard cfgLock(cfg->mutex);
        checkConfig(*cfg);
        if (!cfg->FlipModeMatchesLink(flipMode)) return VIDEO_OUT_ERROR_INVALID_FLIP_MODE;
        if (index >= 0 && !cfg->buffers[index].Occupied()) return VIDEO_OUT_ERROR_INVALID_INDEX;
    }
    const AgcDriver::FlipInfo info{static_cast<std::uint32_t>(handle), index, static_cast<std::uint32_t>(flipMode), flipArg};
    const auto tokenAddress = reinterpret_cast<std::uintptr_t>(token);
    if (tokenAddress == 0 || sizeof(std::uint32_t) > UINTPTR_MAX - tokenAddress) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    {
        const GuestArena::HostWrite write(token, sizeof(std::uint32_t));
        if (!write.Open() || !GuestWritable_nid_no_patch(token, sizeof(std::uint32_t))) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    }
    const auto reserved = AgcDriverReserveEopFlip_nid_postfix(info);
    if (reserved == 0) return VIDEO_OUT_ERROR_FLIP_QUEUE_FULL;
    if (!GuestCopyOut_nid_no_patch(token, &reserved, sizeof(reserved))) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
}

void VideoOutDriver::triggerEvents(VideoOutConfig& cfg, int eventKind, void* triggerData) {
    std::vector<EventRegistration>* events = nullptr;
    if (eventKind == VIDEO_OUT_EVENT_FLIP) events = &cfg.flipEvents;
    else if (eventKind == VIDEO_OUT_EVENT_VBLANK) events = &cfg.vblankEvents;
    else if (eventKind == VIDEO_OUT_EVENT_PRE_VBLANK_START) events = &cfg.preVblankEvents;
    else if (eventKind == VIDEO_OUT_EVENT_SET_MODE) events = &cfg.outputModeEvents;
    else throw std::runtime_error("VideoOut: unknown event kind");
    for (auto it = events->begin(); it != events->end();) {
        require(it->generation == cfg.generation, "stale event registration");
        const auto result = EqueueTriggerEvent_nid_postfix(it->eq, VideoOutEventIdent(eventKind, cfg.handle), EVFILT_VIDEO_OUT, triggerData);
        if (result == SCE_KERNEL_ERROR_EBADF || result == SCE_KERNEL_ERROR_ENOENT) it = events->erase(it);
        else {
            require(result == EQUEUE_OK, "event delivery failed");
            ++it;
        }
    }
}

bool VideoOutDriver::SupportsHighFrameRate() {
    return GetDisplayRefreshRate() >= VIDEO_OUT_HIGH_FRAME_RATE_DISPLAY_HZ;
}

int VideoOutDriver::GetDisplayRefreshRate() {
    return displayRefreshRate.load();
}

std::uint32_t VideoOutDriver::GetDisplayResolution() {
    if (const auto configured = configuredResolution()) return *configured;
    return displayResolution.load();
}

HostDisplayMode KeepHostDisplayMode(const std::optional<HostDisplayMode>& known, const std::optional<HostDisplayMode>& measured, const std::string& failure) {
    if (measured) return *measured;
    if (known) return *known;
    throw std::runtime_error(failure);
}

void VideoOutDriver::updateDisplayRefreshRate() {
    std::optional<HostDisplayMode> measured;
    std::string failure;
    const int display = SDL_GetWindowDisplayIndex(window.Handle());
    SDL_DisplayMode mode{};
    if (display < 0) {
        failure = std::string("SDL_GetWindowDisplayIndex failed: ") + SDL_GetError();
    } else if (SDL_GetCurrentDisplayMode(display, &mode) != 0) {
        failure = std::string("SDL_GetCurrentDisplayMode failed: ") + SDL_GetError();
    } else {
        measured = HostDisplayMode{mode.refresh_rate, resolutionIndex(mode.w, mode.h)};
    }
    const auto kept = KeepHostDisplayMode(knownDisplayMode, measured, failure);
    knownDisplayMode = kept;
    displayRefreshRate.store(kept.refreshRate);
    displayResolution.store(kept.resolution);
}

void VideoOutDriver::pollHostHdr() {
    hdrProbe.Poll(window.Handle());
    const auto generation = AgcDriver::CurrentHostHdr().generation;
    if (generation == hdrGeneration) return;
    hdrGeneration = generation;
    std::lock_guard lock(mutex);
    for (const auto& cfg : contexts) {
        if (!cfg) continue;
        std::lock_guard cfgLock(cfg->mutex);
        if (!cfg->opened || cfg->closing || cfg->failure) continue;
        triggerEvents(*cfg, VIDEO_OUT_EVENT_SET_MODE, reinterpret_cast<void*>(cfg->outputMode));
    }
}

void CountVblank_nid_no_patch(VideoOutConfig& cfg, std::uint64_t dueNanos) {
    require(cfg.vblankStatus.count != std::numeric_limits<uint64_t>::max(), "vblank counter overflow");
    cfg.vblankClockNanos = std::max(cfg.vblankClockNanos, dueNanos);
    KernelGuestInstant instant;
    KernelGuestInstantAt_nid_no_patch(cfg.vblankClockNanos, &instant);
    ++cfg.preVblankStatus.count;
    cfg.preVblankStatus.processTime = instant.processTime;
    cfg.preVblankStatus.processTimeCounter = instant.processTimeCounter;
    ++cfg.vblankStatus.count;
    cfg.vblankStatus.processTime = instant.processTime;
    cfg.vblankStatus.processTimeCounter = instant.processTimeCounter;
    cfg.vblankStatus.reserved = instant.tsc;
}

void StampFlip_nid_no_patch(VideoOutConfig& cfg, std::uint64_t readyNanos, std::uint64_t vblankNanos, std::uint64_t nowNanos) {
    const auto shownNanos = readyNanos <= vblankNanos ? vblankNanos : nowNanos;
    cfg.flipClockNanos = shownNanos > cfg.flipClockNanos ? shownNanos : std::max(cfg.flipClockNanos, nowNanos);
}

void TakeVblankForFlip_nid_no_patch(VideoOutConfig& cfg, std::uint64_t readyNanos, std::uint64_t nowNanos) {
    cfg.lastFlipVblank = std::max(cfg.lastFlipVblank, cfg.vblankStatus.count);
    StampFlip_nid_no_patch(cfg, readyNanos, cfg.vblankClockNanos, nowNanos);
}

void VideoOutDriver::vblankEnd(std::uint64_t tick, std::chrono::steady_clock::time_point due) {
    const auto dueNanos = KernelGuestClockNanosAt_nid_no_patch(std::chrono::duration_cast<std::chrono::nanoseconds>(due.time_since_epoch()).count());
    std::lock_guard lock(mutex);
    for (const auto& cfg : contexts) {
        if (!cfg) continue;
        std::lock_guard cfgLock(cfg->mutex);
        if (!cfg->opened || cfg->failure) continue;
        if (cfg->outputMode != VIDEO_OUT_OUTPUT_MODE_119_88HZ && tick % 2 != 0) continue;
        CountVblank_nid_no_patch(*cfg, dueNanos);
        triggerEvents(*cfg, VIDEO_OUT_EVENT_PRE_VBLANK_START, reinterpret_cast<void*>(cfg->preVblankStatus.count));
        triggerEvents(*cfg, VIDEO_OUT_EVENT_VBLANK, reinterpret_cast<void*>(cfg->vblankStatus.count));
        cfg->vblankCond.notify_all();
    }
}

void VideoOutDriver::processFlip(FlipRequest& req) {
    AgcDriver::PerformanceContext timingContext(req.timing.get());
    AgcDriver::PerformanceTimer timing("VideoOut.Flip");
    {
        std::unique_lock lock(req.cfg->mutex);
        timing.Mark("config_mutex_wait");
        req.cfg->CheckAlive();
        if (req.cfg->Closed()) {
            req.ReleaseLocked();
            return;
        }
        if (req.cfg->outputMode == VIDEO_OUT_OUTPUT_MODE_119_88HZ && !SupportsHighFrameRate()) {
            req.cfg->outputMode = VIDEO_OUT_OUTPUT_MODE_DEFAULT;
            triggerEvents(*req.cfg, VIDEO_OUT_EVENT_SET_MODE, reinterpret_cast<void*>(req.cfg->outputMode));
            std::fprintf(stderr, "[videoout] display no longer supports 119.88 Hz; fell back to 59.94 Hz\n");
        }
        require(req.ready && !req.terminal && req.generation == req.cfg->generation, "stale or incomplete flip request");
        timing.Mark("validate");
        req.cfg->vblankCond.wait(lock, req.cfg->shutdownToken, [&] { return req.cfg->vblankStatus.count >= req.vblank || req.cfg->failure || req.cfg->closing; });
        timing.Mark("vblank_wait");
        req.cfg->CheckAlive();
        if (req.cfg->Closed()) {
            req.ReleaseLocked();
            return;
        }
        TakeVblankForFlip_nid_no_patch(*req.cfg, req.readyClockNanos, KernelGuestClockNanos_nid_no_patch());
    }
    require(req.width != 0 && req.height != 0 && req.width <= static_cast<uint32_t>(std::numeric_limits<int>::max()) && req.height <= static_cast<uint32_t>(std::numeric_limits<int>::max()), "invalid window dimensions");
    if (req.cfg->busType == VIDEO_OUT_BUS_TYPE_OVERLAY) {
        std::lock_guard lock(req.cfg->mutex);
        req.cfg->CheckAlive();
        if (!req.cfg->Closed()) {
            require(!req.terminal && !req.gpuComplete, "invalid GPU completion transition");
            req.gpuComplete = true;
        }
    } else {
        if (!paceFlip(req)) {
            std::lock_guard lock(req.cfg->mutex);
            req.cfg->CheckAlive();
            if (req.cfg->Closed()) {
                req.ReleaseLocked();
                return;
            }
        }
        timing.Mark("frame_limit");
        OnMainThread([&] { window.Ensure(req.width, req.height); });
        headlessContext.width.store(req.width);
        headlessContext.height.store(req.height);
        const auto extensions = HeadlessMode() ? headlessExtensions() : windowExtensions(window.Handle());
        const auto bufferRead = [](void* context) {
            auto& request = *static_cast<FlipRequest*>(context);
            std::lock_guard lock(request.cfg->mutex);
            if (request.cfg->unreadLinearFlips.erase(request.vblank) != 0) request.cfg->vblankCond.notify_all();
        };
        const AgcDriver::PresentationWindow target = HeadlessMode()
            ? AgcDriver::PresentationWindow{&headlessContext, extensions, &createHeadlessSurface, &headlessDrawableSize, req.width, req.height, req.timing, bufferRead}
            : AgcDriver::PresentationWindow{window.Handle(), extensions, &createWindowSurface, &windowDrawableSize, req.width, req.height, req.timing, bufferRead};
        timing.Mark("window_prepare");
        const auto gpuReady = [](void* context) {
            auto& request = *static_cast<FlipRequest*>(context);
            std::lock_guard lock(request.cfg->mutex);
            request.cfg->CheckAlive();
            if (request.cfg->Closed()) return;
            require(!request.terminal && !request.gpuComplete, "invalid GPU completion transition");
            request.gpuComplete = true;
            request.cfg->vblankCond.notify_all();
        };
        const auto plane = overlayPlane();
        VideoOutTelemetry::PresentExtent scanout;
        if (req.index >= 0 && !req.unregistered) {
            const auto display = DescribeVideoOutBuffer(req.buffer, req.group);
            scanout = {display.width, display.height};
            AgcDriverPresentBuffer_nid_postfix(target, display, plane ? &*plane : nullptr, gpuReady, &req);
        } else {
            AgcDriverPresentClear_nid_postfix(target, req.unregistered || req.index == VIDEO_OUT_BUFFER_INDEX_BLACK, plane ? &*plane : nullptr, gpuReady, &req);
        }
        timing.Mark("present");
        OnMainThread([&] {
            window.UpdateTitle();
            const auto frame = window.FrameNumber();
            if (auto* telemetry = VideoOutTelemetry::Instance(); telemetry != nullptr && VideoOutTelemetry::SamplePresent(frame)) {
                VideoOutTelemetry::PresentExtent output;
                windowDrawableSize(window.Handle(), &output.width, &output.height);
                telemetry->EmitDisplayExtents(frame, scanout, output);
            }
        });
        timing.Mark("window_title");
    }
    std::unique_lock lock(req.cfg->mutex);
    timing.Mark("completion_mutex_wait");
    req.cfg->CheckAlive();
    if (req.cfg->Closed()) {
        req.ReleaseLocked();
        return;
    }
    require(!req.terminal && req.cfg->generation == req.generation, "flip cancelled during presentation");
    require(req.gpuComplete, "flip submitted before GPU completion");
    finishFlipLocked(req);
    const auto sequence = req.cfg->flipStatus.count;
    const auto processTimeUs = sceKernelGetProcessTime();
    timing.Mark("notify_game");
    const bool mainOutput = req.cfg->busType == VIDEO_OUT_BUS_TYPE_MAIN;
    lock.unlock();
    if (mainOutput) {
        if (auto* telemetry = VideoOutTelemetry::Instance()) {
            telemetry->EmitCompletedFlip(req.generation, sequence, processTimeUs);
        }
    }
}

void VideoOutDriver::finishFlipLocked(FlipRequest& req) {
    require(req.cfg->flipStatus.count != std::numeric_limits<uint64_t>::max(), "flip counter overflow");
    if (req.cfg->busType == VIDEO_OUT_BUS_TYPE_HMD2_MAIN) AgcDriverHmdFlip_nid_no_patch(req.index, static_cast<std::uint64_t>(req.flipArg));
    triggerEvents(*req.cfg, VIDEO_OUT_EVENT_FLIP, reinterpret_cast<void*>(req.flipArg));
    ++req.cfg->flipStatus.count;
    KernelGuestInstant instant;
    KernelGuestInstantAt_nid_no_patch(req.cfg->flipClockNanos, &instant);
    req.cfg->flipStatus.processTime = instant.processTime;
    req.cfg->flipStatus.processTimeCounter = instant.processTimeCounter;
    req.cfg->flipStatus.tsc = instant.tsc;
    req.cfg->flipStatus.flipArg = req.flipArg;
    req.cfg->flipStatus.submitTsc = req.submitTsc;
    const auto previous = req.cfg->flipStatus.currentBuffer;
    if (previous >= 0) {
        auto& label = req.cfg->bufferLabels[previous];
        AgcDriverStoreGuestLabel_nid_postfix(&label, 0);
    }
    req.cfg->flipStatus.currentBuffer = req.index;
    req.cfg->shownBufferUnregistered = false;
    req.cfg->width = req.width;
    req.cfg->height = req.height;
    --req.cfg->flipStatus.flipPendingNum;
    req.cfg->unreadLinearFlips.erase(req.vblank);
    --req.queue->reservations;
    if (req.index >= 0) {
        --req.cfg->bufferPending[req.index];
        req.CompleteReuseLocked();
    }
    req.terminal = true;
    req.flipped = true;
    req.cfg->vblankCond.notify_all();
    KernelWakeSleepers_nid_no_patch();
}

void VideoOutDriver::completeSlaveFlip(FlipRequest& req, bool shown) {
    std::lock_guard lock(req.cfg->mutex);
    req.cfg->CheckAlive();
    if (!shown || req.cfg->Closed() || req.terminal) {
        req.ReleaseLocked();
        return;
    }
    require(req.ready && req.generation == req.cfg->generation, "stale or incomplete slave flip request");
    StampFlip_nid_no_patch(*req.cfg, req.readyClockNanos, req.captor->shownClockNanos, KernelGuestClockNanos_nid_no_patch());
    finishFlipLocked(req);
}

void VideoOutDriver::parkSlaveFlip(std::shared_ptr<FlipRequest> req) {
    bool shown = false;
    {
        std::lock_guard queueLock(flipQueue->mutex);
        if (req->replaced) return;
        bool closed = false;
        {
            std::lock_guard lock(req->cfg->mutex);
            closed = req->cfg->Closed();
            if (closed) req->ReleaseLocked();
        }
        if (closed) {
            flipQueue->changed.NotifyAll();
            return;
        }
        const int state = req->captured ? req->captor->state.load() : FlipCapture::Pending;
        if (state == FlipCapture::Pending) {
            flipQueue->parkedSlaveFlips.push_back(std::move(req));
            return;
        }
        shown = state == FlipCapture::Shown;
    }
    completeSlaveFlip(*req, shown);
    notifyFlipRoom(*flipQueue);
}

void VideoOutDriver::settleCapturedFlips(FlipRequest& captor) {
    if (!captor.capture) return;
    bool shown = false;
    {
        std::lock_guard lock(captor.cfg->mutex);
        shown = captor.flipped;
        captor.capture->shownClockNanos = captor.cfg->flipClockNanos;
    }
    int pending = FlipCapture::Pending;
    captor.capture->state.compare_exchange_strong(pending, shown ? FlipCapture::Shown : FlipCapture::NotShown);
    settleParkedFlips();
}

void VideoOutDriver::settleParkedFlips() {
    std::list<std::shared_ptr<FlipRequest>> settled;
    {
        std::lock_guard queueLock(flipQueue->mutex);
        for (auto it = flipQueue->parkedSlaveFlips.begin(); it != flipQueue->parkedSlaveFlips.end();) {
            if ((*it)->captured && (*it)->captor->state.load() != FlipCapture::Pending) settled.splice(settled.end(), flipQueue->parkedSlaveFlips, it++);
            else ++it;
        }
    }
    for (const auto& req : settled) completeSlaveFlip(*req, req->captor->state.load() == FlipCapture::Shown);
    if (!settled.empty()) notifyFlipRoom(*flipQueue);
}

int VideoOutDriver::SetFlipMaster(int handle, int masterHandle) {
    std::lock_guard lock(mutex);
    if (LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
    const auto port = [&](int value) -> std::shared_ptr<VideoOutConfig> {
        if (value <= 0 || value >= VIDEO_OUT_NUM_MAX) return nullptr;
        return contexts[value];
    };
    const auto slave = port(handle);
    const auto master = port(masterHandle);
    if (slave == nullptr || master == nullptr || slave == master) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    std::scoped_lock cfgLock(slave->mutex, master->mutex);
    slave->CheckAlive();
    master->CheckAlive();
    if (slave->Closed() || master->Closed()) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (slave->flipMaster != nullptr || slave->flipSlaves != 0 || master->flipMaster != nullptr) return VIDEO_OUT_ERROR_UNSUPPORTED_OPERATION;
    if (slave->flipStatus.flipPendingNum != 0 || master->flipStatus.flipPendingNum != 0) return VIDEO_OUT_ERROR_RESOURCE_BUSY;
    slave->flipMaster = master;
    ++master->flipSlaves;
    return 0;
}

int VideoOutDriver::ClearFlipMaster(int handle) {
    std::lock_guard lock(mutex);
    if (LibcShutdownToken_nid_postfix().stop_requested()) throw ProcessShutdown{};
    if (handle <= 0 || handle >= VIDEO_OUT_NUM_MAX || contexts[handle] == nullptr) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    const auto slave = contexts[handle];
    const auto master = slave->flipMaster;
    if (master == nullptr) {
        std::lock_guard cfgLock(slave->mutex);
        slave->CheckAlive();
        return slave->Closed() ? VIDEO_OUT_ERROR_INVALID_HANDLE : VIDEO_OUT_ERROR_UNSUPPORTED_OPERATION;
    }
    std::scoped_lock cfgLock(slave->mutex, master->mutex);
    slave->CheckAlive();
    if (slave->Closed()) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (slave->flipStatus.flipPendingNum != 0) NotImplemented_nid_no_patch("sceVideoOutClearFlipMaster");
    slave->flipMaster.reset();
    --master->flipSlaves;
    return 0;
}

std::optional<AgcDriver::DisplayBuffer> VideoOutDriver::overlayPlane() {
    std::shared_ptr<VideoOutConfig> overlay;
    {
        std::lock_guard lock(mutex);
        overlay = contexts[VIDEO_OUT_BUS_TYPE_OVERLAY + 1];
    }
    if (!overlay) return std::nullopt;
    std::lock_guard lock(overlay->mutex);
    const auto index = overlay->flipStatus.currentBuffer;
    if (overlay->Closed() || overlay->shownBufferUnregistered || index < 0 || index >= VIDEO_OUT_BUFFER_NUM_MAX || !overlay->buffers[index].Occupied()) return std::nullopt;
    const auto& buffer = overlay->buffers[index];
    return DescribeVideoOutBuffer(buffer, overlay->groups[buffer.groupIndex]);
}

void VideoOutDriver::presentLoop(std::stop_token token, std::promise<void>& started) {
    std::optional<HostPause> hostPause;
    try {
        const auto pauseSettings = ReadHostPauseSettings(std::getenv("ANYPS5_PAUSE_KEY"), std::getenv("ANYPS5_PAUSE_ON_FOCUS_LOSS"));
        if (pauseSettings.Enabled()) hostPause.emplace(pauseSettings);
        OnMainThread([&] {
            window.Ensure(VIDEO_OUT_DEFAULT_WIDTH, VIDEO_OUT_DEFAULT_HEIGHT);
            if (!HeadlessMode() && LibcRunReportEnabled_nid_no_patch()) window.SetShaderStatusSource(AgcDriverShaderPreparationPending_nid_no_patch);
            updateDisplayRefreshRate();
        });
        hdrProbe.Poll(window.Handle());
        const auto extensions = HeadlessMode() ? headlessExtensions() : windowExtensions(window.Handle());
        if (HeadlessMode()) AgcDriverAttachWindow_nid_postfix({&headlessContext, extensions, &createHeadlessSurface, &headlessDrawableSize, VIDEO_OUT_DEFAULT_WIDTH, VIDEO_OUT_DEFAULT_HEIGHT, nullptr});
        else AgcDriverAttachWindow_nid_postfix({window.Handle(), extensions, &createWindowSurface, &windowDrawableSize, VIDEO_OUT_DEFAULT_WIDTH, VIDEO_OUT_DEFAULT_HEIGHT, nullptr});
        hdrGeneration = AgcDriver::CurrentHostHdr().generation;
    } catch (...) {
        hdrProbe.Release();
        OnMainThread([&] { window.Destroy(); });
        started.set_exception(std::current_exception());
        return;
    }
    started.set_value();
    struct DialogPresenter {
        ~DialogPresenter() { ModalDialogSetPresenter_nid_postfix(false); }
    } dialogPresenter;
    struct ClipboardSink {
        ~ClipboardSink() { ImeSetHostClipboardSink_nid_no_patch(nullptr); }
    } clipboardSink;
    std::shared_ptr<FlipRequest> current;
    std::optional<PadInput> padInput;
    std::optional<MouseInput> mouseInput;
    std::optional<KeyboardInput> keyboardInput;
    std::optional<DialogInput> dialogInput;
#if APS5_ENABLE_TIMING_LOG
    std::unique_ptr<FrameTimingLog> timingLog;
#endif
    try {
#if APS5_ENABLE_TIMING_LOG
        timingLog = std::make_unique<FrameTimingLog>();
#endif
        OnMainThread([&] {
            padInput.emplace();
            mouseInput.emplace();
            keyboardInput.emplace();
            dialogInput.emplace(&readHostClipboard);
            ImeSetHostClipboardSink_nid_no_patch(&copyHostClipboard);
        });
        bool windowCloseSeen = false;
        while (!token.stop_requested()) {
            {
                std::unique_lock lock(flipQueue->mutex);
                flipQueue->changed.WaitUntil(lock, TimedWait::DeadlineNanos(PRESENT_POLL_MICROS), [&] { return token.stop_requested() || flipQueue->failure || (!flipQueue->requests.empty() && !flipQueue->hold.Held()); });
                if (flipQueue->failure) std::rethrow_exception(flipQueue->failure);
                if (token.stop_requested()) break;
                if (!flipQueue->requests.empty() && !flipQueue->hold.Held()) {
                    current = std::move(flipQueue->requests.front());
                    flipQueue->requests.pop_front();
                }
            }
            if (current && current->master) parkSlaveFlip(std::move(current));
            settleParkedFlips();

            std::vector<HostPause::Change> pauseChanges;
            const bool quit = OnMainThread([&] {
                if (window.Handle() != nullptr) {
                    keyboardInput->UpdateCapture();
                    mouseInput->UpdateDialogCapture();
                }
                SDL_Event event;
                while (SDL_PollEvent(&event)) {
                    const std::unique_ptr<char, decltype(&SDL_free)> extendedText(event.type == SDL_TEXTEDITING_EXT ? event.editExt.text : nullptr, SDL_free);
                    if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE) windowCloseSeen = true;
                    if (event.type == SDL_QUIT) return true;
                    const bool padOwnedMouse = padInput->MouseModeEnabled();
                    padInput->HandleEvent(event, window);
                    if (window.Handle() != nullptr) {
                        mouseInput->SetPadOwnsMouse(padOwnedMouse || padInput->MouseModeEnabled());
                        mouseInput->HandleEvent(event, SDL_GetWindowID(window.Handle()));
                        mouseInput->SetPadOwnsMouse(padInput->MouseModeEnabled());
                        keyboardInput->HandleEvent(event, SDL_GetWindowID(window.Handle()));
                        dialogInput->HandleEvent(event, SDL_GetWindowID(window.Handle()));
                        if (hostPause) {
                            const auto change = hostPause->HandleEvent(event, SDL_GetWindowID(window.Handle()));
                            if (change.changed) pauseChanges.push_back(change);
                        }
                    }
                }
                padInput->Update(window);
                updateDisplayRefreshRate();
                window.RefreshTitle();
                return false;
            });
            if (quit) {
                LibcRunReportQuitRequested_nid_no_patch(windowCloseSeen);
                LibcRequestExit_nid_postfix(0);
                throw ProcessShutdown{};
            }
            ModalDialogSetPresenter_nid_postfix(window.Handle() != nullptr);
            for (const auto& change : pauseChanges) {
                if (change.paused) std::fprintf(stderr, "[videoout] host pause: paused\n");
                else std::fprintf(stderr, "[videoout] host pause: resumed after %.1f s\n", std::chrono::duration<double>(change.pausedFor).count());
            }
            if (hostPause && flipQueue->hold.Set(hostPause->Paused())) {
                AudioOutSetHostPause_nid_no_patch(hostPause->Paused());
                flipQueue->changed.NotifyAll();
            }
            pollHostHdr();
            OnMainThread([&] {
                const auto handle = window.Handle();
                const bool windowFocused = handle != nullptr && (SDL_GetWindowFlags(handle) & SDL_WINDOW_INPUT_FOCUS) != 0;
                mouseInput->UpdateCapture(!padInput->MouseModeEnabled(), windowFocused);
            });
            if (current) {
                require(current->timing != nullptr, "missing presentation timing");
                const auto dequeued = AgcDriver::FrameTiming::Clock::now();
                current->timing->Add(current->timing->Get("VideoOut", "queue"), dequeued - current->queuedAt);
                ImeKeyboardView keyboardView;
                const bool keyboardShown = ImeReadKeyboardView_nid_postfix(keyboardView);
                AgcDriverSetSystemOverlay_nid_postfix(keyboardShown ? &keyboardView : nullptr);
                ModalDialogView dialogView;
                const bool dialogShown = !keyboardShown && ModalDialogReadView_nid_postfix(dialogView);
                AgcDriverSetSystemDialog_nid_postfix(dialogShown ? &dialogView : nullptr);
                processFlip(*current);
                settleCapturedFlips(*current);
                int windowWidth = 0;
                int windowHeight = 0;
                if (window.Handle() != nullptr) OnMainThread([&] { SDL_GetWindowSize(window.Handle(), &windowWidth, &windowHeight); });
                if (windowWidth > 0 && windowHeight > 0) {
                    const auto presented = AgcDriver::ComputePresentationSize_nid_postfix(current->width, current->height, static_cast<std::uint32_t>(windowWidth), static_cast<std::uint32_t>(windowHeight));
                    mouseInput->SetPresentation(current->width, current->height, presented.width, presented.height);
                }
                const auto finished = AgcDriver::FrameTiming::Clock::now();
                AgcDriver::FrameTiming::Clock::duration interval{};
                {
                    std::lock_guard lock(current->cfg->mutex);
                    const auto previous = current->cfg->lastTimingFlip;
                    if (previous != AgcDriver::FrameTiming::Clock::time_point{}) interval = finished - previous;
                    current->cfg->lastTimingFlip = finished;
                }
#if APS5_ENABLE_TIMING_LOG
                timingLog->Enqueue(current->timing->Capture(current->outputHandle, current->index, current->flipArg, finished, interval));
#endif
            }
            if (current) {
                current.reset();
                std::lock_guard lock(flipQueue->mutex);
                flipQueue->changed.NotifyAll();
            }
        }
    } catch (const ProcessShutdown&) {
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[videoout] presentation failed: %s\n", error.what());
        std::fflush(stderr);
        std::terminate();
    } catch (...) {
        std::fprintf(stderr, "[videoout] presentation failed with a non-standard exception\n");
        std::fflush(stderr);
        std::terminate();
    }
#if APS5_ENABLE_TIMING_LOG
    try {
        timingLog->Finish();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[videoout] frame timing log failed: %s\n", error.what());
        std::fflush(stderr);
        std::terminate();
    }
#endif
    current.reset();
    if (hostPause) {
        flipQueue->hold.Set(false);
        AudioOutSetHostPause_nid_no_patch(false);
    }
    {
        std::list<std::shared_ptr<FlipRequest>> cancelled;
        std::list<std::shared_ptr<FlipRequest>> parked;
        {
            std::lock_guard lock(flipQueue->mutex);
            cancelled.swap(flipQueue->requests);
            parked.swap(flipQueue->parkedSlaveFlips);
        }
    }
    try {
        AgcDriverShutdown_nid_postfix();
    } catch (...) {
        std::lock_guard lock(flipQueue->mutex);
        if (!flipQueue->failure) flipQueue->failure = std::current_exception();
        flipQueue->changed.NotifyAll();
    }
    hdrProbe.Release();
    OnMainThread([&] {
        padInput.reset();
        mouseInput.reset();
        keyboardInput.reset();
        dialogInput.reset();
        window.Destroy();
    });
}

void VideoOutDriver::vblankLoop(std::stop_token token) {
    using Frame = std::chrono::duration<int64_t, std::ratio<1001, 120000>>;
    const auto start = std::chrono::steady_clock::now();
    try {
        for (int64_t frame = 1; !token.stop_requested(); ++frame) {
            const auto next = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(Frame(frame));
            const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(next - std::chrono::steady_clock::now()).count();
            if (remaining > 0) PreciseSleepUs(static_cast<unsigned long long>(remaining));
            {
                std::lock_guard lock(flipQueue->mutex);
                if (token.stop_requested() || flipQueue->failure) return;
            }
            vblankEnd(static_cast<std::uint64_t>(frame), next);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[videoout] vblank failed: %s\n", error.what());
        std::fflush(stderr);
        std::terminate();
    } catch (...) {
        std::fprintf(stderr, "[videoout] vblank failed with a non-standard exception\n");
        std::fflush(stderr);
        std::terminate();
    }
}
