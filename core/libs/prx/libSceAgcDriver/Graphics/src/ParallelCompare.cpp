#include "prx/libSceAgcDriver/Graphics/include/ParallelCompare.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/HostThread.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {
namespace {

std::atomic<unsigned> runningHelpers{0};
thread_local bool servingGpuHolder = false;

class ComparePool {
public:
    explicit ComparePool(unsigned count) {
        stopping = count == 0;
        for (unsigned i = 0; i < count; ++i) {
            workers.push_back(Libc::StartHostThread([this] { work(); }));
            runningHelpers.fetch_add(1, std::memory_order_acq_rel);
        }
    }

    bool Run(std::span<const CompareSpan> spans, std::span<std::uint8_t> equal) {
        return Start(spans, equal, nullptr, spans.size());
    }

    bool RunTasks(std::size_t count, const std::function<void(std::size_t)>& task) {
        return Start({}, {}, &task, count);
    }

    void Stop() {
        std::vector<std::thread> joined;
        {
            std::lock_guard caller(callers);
            std::lock_guard lock(mutex);
            stopping = true;
            joined.swap(workers);
        }
        wake.notify_all();
        for (auto& worker : joined) {
            if (worker.get_id() == std::this_thread::get_id()) worker.detach();
            else worker.join();
        }
    }

private:
    bool Start(std::span<const CompareSpan> spans, std::span<std::uint8_t> equal, const std::function<void(std::size_t)>* task, std::size_t count) {
        std::unique_lock caller(callers, std::try_to_lock);
        if (!caller.owns_lock()) return false;
        const bool gpuHolder = GuestMemory::GpuMutex().HeldByThisThread();
        {
            std::unique_lock lock(mutex);
            if (stopping) return false;
            finished.wait(lock, [&] { return working == 0; });
            jobSpans = spans;
            jobEqual = equal;
            jobTask = task;
            jobCount = count;
            jobGpuHolder = gpuHolder;
            next.store(0, std::memory_order_relaxed);
            done.store(0, std::memory_order_relaxed);
            ++generation;
        }
        wake.notify_all();
        drain(spans, equal, task, count);
        std::unique_lock lock(mutex);
        finished.wait(lock, [&] { return working == 0 && done.load(std::memory_order_acquire) == count; });
        jobSpans = {};
        jobEqual = {};
        jobTask = nullptr;
        jobCount = 0;
        jobGpuHolder = false;
        return true;
    }

    void drain(std::span<const CompareSpan> spans, std::span<std::uint8_t> equal, const std::function<void(std::size_t)>* task, std::size_t count) {
        std::size_t compared = 0;
        for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < count; index = next.fetch_add(1, std::memory_order_relaxed)) {
            if (task != nullptr) {
                (*task)(index);
            } else {
                const auto& span = spans[index];
                equal[index] = std::memcmp(span.first, span.second, span.bytes) == 0 ? 1 : 0;
            }
            ++compared;
        }
        if (compared != 0) done.fetch_add(compared, std::memory_order_acq_rel);
    }

    void work() {
        std::uint64_t seen = 0;
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock, [&] { return generation != seen || stopping; });
            if (stopping) break;
            seen = generation;
            const auto spans = jobSpans;
            const auto equal = jobEqual;
            const auto* const task = jobTask;
            const auto count = jobCount;
            const bool gpuHolder = jobGpuHolder;
            ++working;
            lock.unlock();
            {
                const CompareHelperScope scope(gpuHolder);
                drain(spans, equal, task, count);
            }
            lock.lock();
            --working;
            if (working == 0) finished.notify_all();
        }
        runningHelpers.fetch_sub(1, std::memory_order_acq_rel);
    }

    std::mutex callers;
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable finished;
    std::uint64_t generation = 0;
    unsigned working = 0;
    std::span<const CompareSpan> jobSpans;
    std::span<std::uint8_t> jobEqual;
    const std::function<void(std::size_t)>* jobTask = nullptr;
    std::size_t jobCount = 0;
    bool jobGpuHolder = false;
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> done{0};
    std::vector<std::thread> workers;
    bool stopping = false;
};

std::mutex& poolLifecycle() {
    static std::mutex lifecycle;
    return lifecycle;
}

bool& poolStopped() {
    static bool stopped = false;
    return stopped;
}

std::atomic<ComparePool*>& createdPool() {
    static std::atomic<ComparePool*> created{nullptr};
    return created;
}

ComparePool* sharedPool() {
    static ComparePool* const pool = [] {
        std::lock_guard lifecycle(poolLifecycle());
        auto* created = new ComparePool(poolStopped() ? 0u : CompareHelpers());
        createdPool().store(created, std::memory_order_release);
        return created;
    }();
    return pool;
}

}

bool ParallelRun(std::size_t count, const std::function<void(std::size_t)>& task) {
    if (count == 0) return true;
    return sharedPool()->RunTasks(count, task);
}

unsigned CompareHelpers() {
    static const unsigned helpers = [] {
        const auto automatic = std::clamp(std::thread::hardware_concurrency() / 8u, 1u, 4u);
        const char* text = std::getenv("APS5_COMPARE_HELPERS");
        if (text == nullptr) return automatic;
        const auto requested = std::strtoul(text, nullptr, 10);
        return requested == 0 ? automatic : static_cast<unsigned>(std::min<unsigned long>(requested, 32));
    }();
    return helpers;
}

void CompareSpansFrom(std::span<const CompareSpan> spans, std::span<std::uint8_t> equal, std::size_t parallelBytes) {
    std::size_t total = 0;
    for (const auto& span : spans) total += span.bytes;
    if (spans.size() > 1 && total >= parallelBytes) {
        if (sharedPool()->Run(spans, equal)) return;
    }
    for (std::size_t index = 0; index < spans.size(); ++index) equal[index] = std::memcmp(spans[index].first, spans[index].second, spans[index].bytes) == 0 ? 1 : 0;
}

void StopCompareHelpers() {
    ComparePool* pool = nullptr;
    {
        std::lock_guard lifecycle(poolLifecycle());
        poolStopped() = true;
        pool = createdPool().load(std::memory_order_acquire);
    }
    if (pool != nullptr) pool->Stop();
}

bool CompareHelperServesGpuHolder() {
    return servingGpuHolder;
}

CompareHelperScope::CompareHelperScope(bool gpuHolder) {
    servingGpuHolder = gpuHolder;
}

CompareHelperScope::~CompareHelperScope() {
    servingGpuHolder = false;
}

unsigned CompareHelpersRunning() {
    return runningHelpers.load(std::memory_order_acquire);
}

void CompareSpans(std::span<const CompareSpan> spans, std::span<std::uint8_t> equal) {
    CompareSpansFrom(spans, equal, std::size_t{1} << 20u);
}

}
