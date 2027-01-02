#include "prx/libSceAgcDriver/Graphics/include/LabelDemand.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics::LabelDemand {

#ifdef _WIN32

namespace {

constexpr std::uint64_t PageBytes = 4096;
constexpr std::uint32_t IdleBatchLimit = 64;

struct Traps {
    std::mutex mutex;
    std::vector<std::uint64_t> pages;
    std::vector<std::uint64_t> imagePages;
    std::atomic<std::size_t> armed{0};
    std::atomic<std::uint32_t> idleBatches{0};
    std::atomic<void (*)()> resolveHook{nullptr};
};

Traps& State() {
    static auto* traps = new Traps;
    return *traps;
}

void Count(const char* scope) {
    PerformanceTrace::Amount(scope, 1);
}

std::size_t ClosedBytes(std::uint64_t page) {
    std::size_t closed = 0;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(page), PageBytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += static_cast<std::size_t>(end - begin); }, &closed);
    return closed;
}

}

bool Enabled() {
    static const bool enabled = std::getenv("APS5_LABEL_DEMAND_TRAP") != nullptr;
    return enabled;
}

bool Arm(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (!Enabled() || bytes == 0) return false;
    const auto page = address & ~(PageBytes - 1);
    if (((address + bytes - 1) & ~(PageBytes - 1)) != page) {
        Count("Graphics.LabelDemand.refused.crosses_page");
        return false;
    }
    auto& state = State();
    {
        std::lock_guard lock(state.mutex);
        if (std::find(state.pages.begin(), state.pages.end(), page) != state.pages.end()) {
            Count("Graphics.LabelDemand.shared");
            return true;
        }
    }
    if (state.idleBatches.load(std::memory_order_relaxed) >= IdleBatchLimit) {
        Count("Graphics.LabelDemand.refused.idle");
        return false;
    }
    if (!LabelReadTrapsReady()) {
        Count("Graphics.LabelDemand.refused.no_resolver");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, address, bytes, PageBytes)) {
        Count("Graphics.LabelDemand.refused.import");
        return false;
    }
    if (ClosedBytes(page) != 0) {
        Count("Graphics.LabelDemand.refused.trapped");
        return false;
    }
    if (!GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(static_cast<std::uintptr_t>(page), PageBytes)) {
        Count("Graphics.LabelDemand.refused.trap");
        return false;
    }
    std::lock_guard lock(state.mutex);
    state.pages.push_back(page);
    state.armed.store(state.pages.size(), std::memory_order_release);
    Count("Graphics.LabelDemand.arm");
    return true;
}

bool Owns(std::uintptr_t begin, std::uintptr_t end) {
    if (end - begin != PageBytes || (begin & (PageBytes - 1)) != 0) return false;
    auto& state = State();
    if (state.armed.load(std::memory_order_acquire) == 0) return false;
    std::lock_guard lock(state.mutex);
    return std::find(state.pages.begin(), state.pages.end(), static_cast<std::uint64_t>(begin)) != state.pages.end();
}

void ConfirmCovered(std::uint64_t address) {
    const auto page = static_cast<std::uintptr_t>(address & ~(PageBytes - 1));
    if (!Owns(page, page + PageBytes)) Recorder::UncoverPendingLabels();
}

namespace {

void SubmitOpenBatch(std::uintptr_t begin, std::uintptr_t end) {
    auto& mutex = GuestMemory::GpuMutex();
    if (mutex.HeldByThisThread()) {
        Count("Graphics.LabelDemand.read_under_lock");
        return;
    }
    std::unique_lock lock(mutex, std::defer_lock);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
    while (!lock.try_lock()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            Count("Graphics.LabelDemand.read_lock_busy");
            return;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(20));
    }
    auto* recorder = Recorder::Active();
    if (recorder != nullptr && Owns(begin, end)) {
        const PerformanceTrace::SubmitCauseScope cause(SubmitCause::LabelRead);
        recorder->Submit();
        Count("Graphics.LabelDemand.read_submit");
    }
}

bool HoldsImage(std::uintptr_t page) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    return std::find(state.imagePages.begin(), state.imagePages.end(), static_cast<std::uint64_t>(page)) != state.imagePages.end();
}

}

bool NoteImage(std::uintptr_t begin, std::uintptr_t end) {
    auto& state = State();
    if (state.armed.load(std::memory_order_acquire) == 0) return false;
    std::lock_guard lock(state.mutex);
    bool overlapped = false;
    for (const auto page : state.pages) {
        if (page >= end || begin >= page + PageBytes) continue;
        overlapped = true;
        if (std::find(state.imagePages.begin(), state.imagePages.end(), page) == state.imagePages.end()) state.imagePages.push_back(page);
    }
    return overlapped;
}

void Resolve(std::uintptr_t begin, std::uintptr_t end) {
    if (PerformanceTrace::Configured()) PerformanceTrace::BindThread("read traps");
    PerformanceTimer timing("LabelDemand.Resolve");
    if (const auto hook = State().resolveHook.load(std::memory_order_acquire)) hook();
    SubmitOpenBatch(begin, end);
    if (HoldsImage(begin)) {
        GuestMemory::FlushGpuWrites(begin, static_cast<std::size_t>(end - begin));
        Count("Graphics.LabelDemand.read_image_flush");
    }
    Resolved(begin, end);
}

void Resolved(std::uintptr_t begin, std::uintptr_t end) {
    static_cast<void>(end);
    auto& state = State();
    bool held = false;
    bool leftPending = false;
    {
        std::lock_guard lock(state.mutex);
        const auto found = std::find(state.pages.begin(), state.pages.end(), static_cast<std::uint64_t>(begin));
        if (found != state.pages.end()) {
            state.pages.erase(found);
            std::erase(state.imagePages, static_cast<std::uint64_t>(begin));
            state.armed.store(state.pages.size(), std::memory_order_release);
            held = true;
            leftPending = Recorder::UncoverPendingLabels();
        }
    }
    if (!held) return;
    Count("Graphics.LabelDemand.read");
    if (leftPending) Count("Graphics.LabelDemand.read_left_pending");
}

namespace {

void Release(const std::vector<std::uint64_t>& pages) {
    for (const auto page : pages) {
        if (ClosedBytes(page) != PageBytes) Count("Graphics.LabelDemand.opened");
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(page), PageBytes);
        Count("Graphics.LabelDemand.release");
    }
}

}

void ReleaseSubmitted(const Recorder& recorder) {
    auto& state = State();
    if (state.armed.load(std::memory_order_acquire) == 0) return;
    state.idleBatches.fetch_add(1, std::memory_order_relaxed);
    std::vector<std::uint64_t> pages;
    {
        std::lock_guard lock(state.mutex);
        std::erase_if(state.imagePages, [&](std::uint64_t page) { return !recorder.PendingWriteOverlaps(page, PageBytes); });
        std::erase_if(state.pages, [&](std::uint64_t page) {
            if (std::find(state.imagePages.begin(), state.imagePages.end(), page) != state.imagePages.end()) return false;
            pages.push_back(page);
            return true;
        });
        state.armed.store(state.pages.size(), std::memory_order_release);
    }
    Release(pages);
}

void ReleaseAll() {
    auto& state = State();
    if (state.armed.load(std::memory_order_acquire) == 0) return;
    std::vector<std::uint64_t> pages;
    {
        std::lock_guard lock(state.mutex);
        pages.swap(state.pages);
        state.imagePages.clear();
        state.armed.store(0, std::memory_order_release);
    }
    Release(pages);
}

std::size_t Armed() {
    return State().armed.load(std::memory_order_acquire);
}

void SetResolveHookForTest(void (*hook)()) {
    State().resolveHook.store(hook, std::memory_order_release);
}

void NoteDeadline() {
    if (!Enabled()) return;
    auto& idle = State().idleBatches;
    if (idle.load(std::memory_order_relaxed) == 0) return;
    if (idle.exchange(0, std::memory_order_relaxed) >= IdleBatchLimit) Count("Graphics.LabelDemand.rearm");
}

bool StillClosed() {
    auto& state = State();
    if (state.armed.load(std::memory_order_acquire) == 0) return true;
    static std::atomic<std::int64_t> lastCheck{0};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto interval = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::microseconds(250)).count();
    auto last = lastCheck.load(std::memory_order_relaxed);
    if (now - last < interval || !lastCheck.compare_exchange_strong(last, now, std::memory_order_acq_rel)) return true;
    std::vector<std::uint64_t> pages;
    {
        std::lock_guard lock(state.mutex);
        pages = state.pages;
    }
    for (const auto page : pages) {
        if (ClosedBytes(page) == PageBytes) continue;
        Count("Graphics.LabelDemand.opened_pending");
        return false;
    }
    return true;
}

#else

bool Enabled() {
    return false;
}

bool Arm(const Context&, std::uint64_t, std::size_t) {
    return false;
}

bool Owns(std::uintptr_t, std::uintptr_t) {
    return false;
}

bool NoteImage(std::uintptr_t, std::uintptr_t) {
    return false;
}

void ConfirmCovered(std::uint64_t) {
}

void Resolved(std::uintptr_t, std::uintptr_t) {
}

void Resolve(std::uintptr_t, std::uintptr_t) {
}

void ReleaseSubmitted(const Recorder&) {
}

void ReleaseAll() {
}

std::size_t Armed() {
    return 0;
}

void SetResolveHookForTest(void (*)()) {
}

void NoteDeadline() {
}

bool StillClosed() {
    return true;
}

#endif

}
