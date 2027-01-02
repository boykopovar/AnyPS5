#include "prx/libSceAgcDriver/Execution/include/KeyboardOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelLedger.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/MemoryTypes.hpp"
#include "prx/libSceAgcDriver/Execution/include/NanSpeculationCounters.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include <algorithm>
#include "prx/libSceAgcDriver/Execution/include/TracyZone.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderOverride.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <shared_mutex>
#include <stdexcept>

namespace AgcDriver::DriverDetail {

std::uint32_t Driver::ReserveEopFlip(const FlipInfo& info) {
    std::lock_guard lock(mutex);
    require(nextEopToken <= EopFlipTokenLimit, "EOP flip token space exhausted");
    return reserveEopFlip(info, nextEopToken);
}

std::uint32_t Driver::ReserveEopFlipAt(const FlipInfo& info, std::uint32_t token) {
    std::lock_guard lock(mutex);
    return reserveEopFlip(info, token);
}

std::uint32_t Driver::reserveEopFlip(const FlipInfo& info, std::uint32_t token) {
    rethrowFailure();
    checkStopping();
    require(token >= EopFlipTokenBase && token <= EopFlipTokenLimit, "EOP flip token is out of range");
    const auto output = outputs.find(info.handle);
    require(output != outputs.end(), "EOP flip references an unregistered video output");
    if (const auto found = eopFlips.find(token); found != eopFlips.end()) {
        const auto& reserved = found->second.info;
        require(reserved.handle == info.handle && reserved.index == info.index && reserved.mode == info.mode && reserved.argument == info.argument, "EOP flip token is reserved for a different flip");
        throw EopFlipAlreadyReserved{};
    }
    auto request = output->second->TryReserve(info);
    if (!request) {
        if (LabelLedgerEnabled()) LedgerFlip("eop flip refused by the video output (no room) handle %u index %d", info.handle, info.index);
        return 0;
    }
    if (LabelLedgerEnabled()) LedgerFlip("eop flip reserved token 0x%x handle %u index %d mode %u", token, info.handle, info.index, info.mode);
    eopFlips.emplace(token, EopFlip{info, std::move(request)});
    nextEopToken = std::max(nextEopToken, token + 1);
    return token;
}

std::vector<std::uint32_t> Driver::PendingEopFlipTokens() {
    std::lock_guard lock(mutex);
    std::vector<std::uint32_t> tokens;
    for (const auto& [token, flip] : eopFlips) tokens.push_back(token);
    return tokens;
}

void Driver::RegisterVideoOutput(std::uint32_t handle, const std::shared_ptr<IVideoOutput>& output) {
    require(output != nullptr, "null video output");
    std::lock_guard lock(mutex);
    rethrowFailure();
    checkStopping();
    require(outputs.emplace(handle, output).second, "video output already registered");
}

void Driver::UnregisterVideoOutput(std::uint32_t handle, const std::shared_ptr<IVideoOutput>& output) {
    std::lock_guard lock(mutex);
    const auto it = outputs.find(handle);
    require(it != outputs.end() && it->second == output, "video output registration mismatch");
    std::erase_if(eopFlips, [handle](const auto& entry) { return entry.second.info.handle == handle; });
    outputs.erase(it);
}

bool Driver::HmdBlit(const DisplayBuffer& buffer, std::span<const VkImage> eyes, std::span<const VkExtent2D> extents) {
    CheckFailure();
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Present);
    std::lock_guard lock(GuestMemory::GpuMutex());
    const auto current = device.Load();
    return current != nullptr && current->HmdBlit(buffer, eyes, extents);
}

bool Driver::VideoOutputRegistered(std::uint32_t handle) {
    std::lock_guard lock(mutex);
    return outputs.contains(handle);
}

void Driver::AttachWindow(const PresentationWindow& window) {
    CheckFailure();
    std::unique_lock replacing(deviceReplacement);
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Present);
    PerformanceTimer timing("Driver.AttachWindow");
    std::lock_guard lock(GuestMemory::GpuMutex());
    timing.Mark("gpu_mutex_wait");
    if (device) {
        require(device->Window() == nullptr, "a window is already attached to the device");
        device->PrepareForReplacement();
        replacedDevices.push_back(device);
        timing.Mark("device_replacement");
    }
    device = std::make_shared<VulkanDevice>(&window);
    timing.Mark("vulkan_device_create");
}

void Driver::TracePresent(std::uint32_t width, std::uint32_t height) {
    MemoryTypes::ReportPeriodically();
    if (PerformanceTrace::Configured()) PerformanceTrace::Present(width, height, device.Load().get());
}

void Driver::Present(const PresentationWindow& window, const DisplayBuffer* buffer, const DisplayBuffer* plane, bool opaque, void (*gpuReady)(void*), void* context) {
    MemoryTypes::ReportPeriodically();
    PerformanceContext timingContext(window.timing.get());
    PerformanceTimer timing("Driver.Present");
    static thread_local bool pinned = false;
    if (!pinned) {
        pinned = true;
        PinWorkerThread("presenter");
        NameDriverThread("presenter");
        GuestMemory::MarkPresenterThread();
    }
    CheckFailure();
    require(gpuReady != nullptr && context != nullptr, "missing GPU completion callback");
    require(window.getDrawableSize != nullptr, "missing window drawable size query");

    static const bool syncFlip = std::getenv("APS5_SYNC_FLIP") != nullptr;
    static const std::size_t inFlight = VulkanDevice::FlipInFlight();
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    std::shared_ptr<VulkanDevice> presenting;
    std::uint32_t traceWidth = 0;
    std::uint32_t traceHeight = 0;
    std::uint64_t traceSerial = 0;
    timing.Mark("validate");
    try {
        std::shared_lock use(deviceReplacement);
        if (PerformanceTrace::TraceFailed()) throw std::runtime_error("a trace session failed earlier in this run; its measurements are incomplete");
        if (const auto bindless = device.Load(); bindless != nullptr && bindless->Window() == window.context && bindless->TextureServiceRunning()) {
            bindless->BindlessPresentWait();
            timing.Mark("bindless_wait");
        }
        bool submitted = false;
        bool presentable = false;
        bool trailing = false;
        bool queueUnlocked = false;
        bool finished = false;
        double waitedMs = 0;
        {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Present);
            std::lock_guard lock(GuestMemory::GpuMutex());
            timing.Mark("gpu_mutex_wait");
            require(device != nullptr && device->Window() == window.context, "presentation window is not attached to the device");
            presenting = device;
            presenting->TakePresentTrace(traceWidth, traceHeight, traceSerial);
            checkShaderHotReload();
            timing.Mark("device_setup");
            std::uint32_t drawableWidth = 0;
            std::uint32_t drawableHeight = 0;
            window.getDrawableSize(window.context, &drawableWidth, &drawableHeight);
            presenting->Resize(drawableWidth, drawableHeight);
            presenting->SelectDynamicRange(buffer);
            timing.Mark("resize");
            presentable = presenting->Presentable();
            if (buffer != nullptr) require(buffer->width == window.width && buffer->height == window.height, "display buffer extent differs from output");
        }
        use.unlock();

        if (presentable && buffer != nullptr) presenting->PrepareDisplayRead(*buffer);
        if (presentable && !syncFlip) {
            if (inFlight != 0) {

                waitedMs = presenting->RetirePresents(presenting->PresentWaitsForSlots(buffer) ? 0 : inFlight);
                timing.Mark("inflight_wait");
            }
            presentable = presenting->AcquireImage();
            timing.Mark("acquire_image");
        }
        if (presentable) {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Present);
            std::lock_guard lock(GuestMemory::GpuMutex());
            timing.Mark("gpu_mutex_wait");
            if (buffer != nullptr) {
                if (syncFlip) {
                    presenting->WaitIdle();
                    timing.Mark("device_idle_wait");
                }
                submitted = presenting->PresentDisplayBuffer(*buffer, plane);
                timing.Mark("present_display_buffer");
            } else {
                submitted = presenting->PresentClear(window.width, window.height, opaque, plane);
                timing.Mark("present_clear");
            }
            if (submitted && syncFlip) {
                waitedMs = presenting->FinishPresent();
                finished = true;
                timing.Mark("render_fence_wait");
            }
            if (submitted && (syncFlip || inFlight != 0)) {

                if (presenting->PresentsOnOwnQueue()) {
                    queueUnlocked = true;
                } else {
                    presenting->QueuePresent();
                    timing.Mark("queue_present");
                }
                trailing = !syncFlip;
                submitted = false;
            }
        }
        if (queueUnlocked) {
            presenting->QueuePresent();
            timing.Mark("queue_present");
        }
        if (trailing) {
            waitedMs += presenting->FinishPresent();
            finished = true;
            timing.Mark("render_fence_wait");
        }
        if (submitted) {
            waitedMs = presenting->FinishPresent();
            finished = true;
            timing.Mark("render_fence_wait");

            if (presenting->PresentsOnOwnQueue()) {
                presenting->QueuePresent();
            } else {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Present);
                std::lock_guard lock(GuestMemory::GpuMutex());
                presenting->QueuePresent();
            }
            timing.Mark("queue_present");
        }
        if (!finished) {
            std::uint64_t workSerial = 0;
            {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Present);
                std::lock_guard lock(GuestMemory::GpuMutex());
                workSerial = presenting->SubmitAndEpoch();
            }
            waitRecordedWork(presenting, workSerial);
            timing.Mark("dropped_frame_wait");
        }
        const auto frame = finished ? DialogFrame::Presented : DialogFrame::Dropped;
        CommitDialogLayout(presenting->Presentable() ? frame : DialogFrame::Invalid);
        gpuReady(context);
        timing.Mark("release_and_callback");
        if (PerformanceTrace::Configured() && presenting->TakePresentTrace(traceWidth, traceHeight, traceSerial)) {
            try {
                PerformanceTrace::Present(traceWidth, traceHeight, presenting.get(), traceSerial);
            } catch (...) {
                if (!PerformanceTrace::SessionStarted()) throw;
            }
        }
        TracyZone::MarkFrame();
        if (profile) reportPresents(waitedMs, inFlight);
        CheckFailure();
    } catch (const ProcessShutdown&) {
        throw;
    } catch (...) {
        ReportFailure(std::current_exception());
        throw;
    }
}

void Driver::reportPresents(double waitedMs, std::size_t inFlight) {
    static auto& waits = *new std::vector<double>;
    static VulkanDevice::PresentStatistics previous{};
    static std::uint64_t previousFlips = 0, windowSerial = 0, previousUnsignaled = 0;
    static auto lastReport = std::chrono::steady_clock::now();
    waits.push_back(waitedMs);
    if (waits.size() == 1) windowSerial = flipSerial.load();
    const auto now = std::chrono::steady_clock::now();
    if (now - lastReport < std::chrono::seconds(10)) return;
    lastReport = now;
    ReportNanSpeculationCounters("boot");
    std::sort(waits.begin(), waits.end());
    const auto percentile = [&](double fraction) { return waits.empty() ? 0.0 : waits[std::min(waits.size() - 1, static_cast<std::size_t>(fraction * static_cast<double>(waits.size())))]; };
    const auto counts = VulkanDevice::PresentCounts();
    const auto presents = counts.presents - previous.presents;
    const double perPresent = presents != 0 ? 1.0 / static_cast<double>(presents) : 0.0;
    const auto dropped = counts.acquireDrops - previous.acquireDrops;
    const double perFrame = presents + dropped != 0 ? 1.0 / static_cast<double>(presents + dropped) : 0.0;
    const auto flips = flipsCounted.load() - previousFlips;
    const double perFlip = flips != 0 ? 1.0 / static_cast<double>(flips) : 0.0;
    const auto serial = flipSerial.load();
    AgcDriver::ProfilePrint_nid_no_patch( "[present] %llu presents over 10 s (%llu dropped: no free swapchain image; %zu may trail on the GPU); %s p50 %.2f ms, p90 %.2f ms, max %.2f ms over %zu; per frame, presented or dropped: GPU busy %.1f ms, idle gaps %.1f ms (%llu batches without a completion record); per flip: %.1f batches recorded (%.1f unsignaled at the flip); per present: %.1f batches ahead of the blit, %.1f after it; after the flip packet: last submit %.1f ms, blit submit %.1f ms; in-place reads overwritten before execution: %llu of %llu checked; waits for the display keys' writer outside the GPU mutex: %llu, %.1f ms\n", static_cast<unsigned long long>(presents), static_cast<unsigned long long>(dropped), inFlight, inFlight != 0 ? "inflight_wait" : "render_fence_wait", percentile(0.5), percentile(0.9), waits.empty() ? 0.0 : waits.back(), waits.size(), (counts.gpuBusyMs - previous.gpuBusyMs) * perFrame, (counts.gpuGapMs - previous.gpuGapMs) * perFrame, static_cast<unsigned long long>(counts.gpuUnread - previous.gpuUnread), static_cast<double>(serial - windowSerial) * perFlip, static_cast<double>(flipBatchesUnsignaled.load() - previousUnsignaled) * perFlip, static_cast<double>(counts.batchesAheadOfBlit - previous.batchesAheadOfBlit) * perPresent, static_cast<double>(counts.batchesAfterFlip - previous.batchesAfterFlip) * perPresent, (counts.lastSubmitAfterFlipMs - previous.lastSubmitAfterFlipMs) * perPresent, (counts.blitSubmitAfterFlipMs - previous.blitSubmitAfterFlipMs) * perPresent, static_cast<unsigned long long>(counts.readsOverwritten - previous.readsOverwritten), static_cast<unsigned long long>(counts.readsChecked - previous.readsChecked), static_cast<unsigned long long>(counts.keyWriterWaits - previous.keyWriterWaits), counts.keyWriterWaitMs - previous.keyWriterWaitMs);
    previous = counts;
    previousFlips = flipsCounted.load();
    previousUnsignaled = flipBatchesUnsignaled.load();
    waits.clear();
}

void Driver::ReleaseWindow(void* window) {
    if (const auto current = device.Load(); current != nullptr && current->Window() == window) current->EndHeadsetSession();
    std::lock_guard lock(GuestMemory::GpuMutex());
    if (!device || device->Window() != window) return;
    device->CloseHandoverRequests();
    AwaitLibraryPrebuilds();
    device.Reset();
}

void Driver::checkShaderHotReload() {
    if (!Graphics::RenderOverrideEnabled()) return;
    static std::uint32_t frameCounter = 0;
    if (++frameCounter % 30 != 0) return;
    const std::filesystem::path trigger("hotreload/reload_shaders");
    std::error_code error;
    bool shouldReload = Graphics::ConsumeShaderReload();
    if (std::filesystem::exists(trigger, error)) {
        std::filesystem::remove(trigger, error);
        shouldReload = true;
    }
    if (Graphics::PollRenderOverride() || shouldReload) HotReloadShaders();
}

void Driver::HotReloadShaders() {
    const std::shared_ptr<VulkanDevice> currentDevice = device.Load();
    if (currentDevice != nullptr) {
        currentDevice->DropGraphicsPipelines();
    }
    std::fprintf(stderr, "[HOT-RELOAD] Pipeline cache cleared.\n");
}

}
