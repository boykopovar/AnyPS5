#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/ThinDraw.hpp"
#include "prx/libSceAgcDriver/Execution/include/HandoffSpin.hpp"
#include "prx/libc/include/HostThread.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

namespace {

struct Scalars {
    std::uint64_t indexBase = 0;
    std::uint64_t drawIndirectBase = 0;
    std::uint64_t dispatchIndirectBase = 0;
    std::optional<std::uint32_t> indexBufferSize;
    std::uint32_t indexType = 0;
    std::uint32_t instanceCount = 1;
};

Scalars captureScalars(const QueueState& queue) {
    return {queue.indexBase, queue.drawIndirectBase, queue.dispatchIndirectBase, queue.indexBufferSize, queue.indexType, queue.instanceCount};
}

void applyScalars(QueueState& queue, const Scalars& scalars) {
    queue.indexBase = scalars.indexBase;
    queue.drawIndirectBase = scalars.drawIndirectBase;
    queue.dispatchIndirectBase = scalars.dispatchIndirectBase;
    queue.indexBufferSize = scalars.indexBufferSize;
    queue.indexType = scalars.indexType;
    queue.instanceCount = scalars.instanceCount;
}

struct InFlight {
    std::shared_ptr<ThinTask> task;
    ThinResult result;
    std::atomic<bool> ready{false};
    std::size_t undoPosition = 0;
    std::vector<std::uint32_t> packet;
    std::size_t packetOffset = 0;
    Scalars scalars;
    std::unique_ptr<QueueState> copy;
};

bool verifyRunAhead() {
    static const bool enabled = std::getenv("APS5_VERIFY_RUNAHEAD") != nullptr;
    return enabled;
}

std::size_t capacity() {
    static const std::size_t value = [] {
        const char* text = std::getenv("APS5_RUNAHEAD_DEPTH");
        const auto parsed = text != nullptr ? std::strtoul(text, nullptr, 10) : 16ul;
        return static_cast<std::size_t>(parsed == 0 ? 1ul : parsed);
    }();
    return value;
}

std::chrono::nanoseconds runAheadSpinWindow() {
    static const auto window = [] {
        const char* text = std::getenv("APS5_RUNAHEAD_SPIN_US");
        if (text != nullptr) return std::chrono::nanoseconds(std::chrono::microseconds(std::clamp<long long>(std::strtoll(text, nullptr, 10), 0, 10000)));
        return std::min(HandoffSpinWindow(), std::chrono::nanoseconds(std::chrono::microseconds{50}));
    }();
    return window;
}

class HelperPool {
public:
    static HelperPool& Get() {
        static auto* pool = new HelperPool();
        return *pool;
    }

    void Submit(InFlight* item) {
        bool notify = false;
        {
            std::lock_guard lock(mutex);
            work.push_back(item);
            notify = sleeping != 0;
        }
        queued.fetch_add(1, std::memory_order_release);
        if (notify) wake.notify_one();
    }

private:
    HelperPool() {
        const char* text = std::getenv("APS5_RUNAHEAD_HELPERS");
        const auto count = text != nullptr ? std::strtoul(text, nullptr, 10) : 2ul;
        for (unsigned long index = 0; index < (count == 0 ? 1ul : count); ++index) {
            try {
                Libc::StartHostThread([this] { run(); }).detach();
            } catch (...) {
                if (index == 0) throw;
                break;
            }
        }
    }

    void run() {
        for (;;) {
            InFlight* item = nullptr;
            SpinUntil(runAheadSpinWindow(), [&] { return queued.load(std::memory_order_acquire) != 0; });
            {
                std::unique_lock lock(mutex);
                if (work.empty()) {
                    ++sleeping;
                    wake.wait(lock, [&] { return !work.empty(); });
                    --sleeping;
                }
                item = work.front();
                work.pop_front();
                queued.fetch_sub(1, std::memory_order_acq_rel);
            }
            try {
                item->result = ThinRun(*item->task, false);
            } catch (...) {
                item->result = ThinResult{};
            }
            item->ready.store(true, std::memory_order_release);
        }
    }

    std::mutex mutex;
    std::condition_variable wake;
    std::deque<InFlight*> work;
    alignas(64) std::atomic<std::int64_t> queued{0};
    std::uint32_t sleeping = 0;
};

struct RunAheadState {
    std::deque<std::unique_ptr<InFlight>> items;
    RegisterUndoLog log;
    std::uint64_t dispatched = 0, drains = 0, rollbacks = 0, drainedItems = 0;
    bool replaying = false;
};

RunAheadState& state() {
    static thread_local RunAheadState* value = nullptr;
    if (value == nullptr) value = new RunAheadState();
    return *value;
}

}

bool Driver::RunAheadEnabled() {
    static const bool enabled = std::getenv("APS5_NO_THIN_RUNAHEAD") == nullptr;
    return enabled;
}

bool Driver::RunAheadSafePacket(std::uint32_t opcode) {
    switch (opcode) {
        case 0x68: case 0x69: case 0x76: case 0x79: case 0x9b: case 0x7a: case 0x64: case 0x63: case 0x9f:
        case 0x2f: case 0x26: case 0x2a: case 0x13:
        case 0x35: case 0x2d: case 0x27:
            return true;
        default:
            return false;
    }
}

bool Driver::runAheadPendingState() const {
    return RunAheadEnabled() && !state().replaying && !state().items.empty();
}

bool Driver::runAheadDispatch(QueueState& queue, const Submission& submission, std::span<const std::uint32_t> packet, std::size_t packetOffset, std::shared_ptr<ThinTask> task) {
    auto& run = state();
    runAheadRetire(queue, submission, false);
    if (run.replaying || run.items.size() >= capacity()) return false;
    if (RegisterUndoLog::Active() != nullptr && RegisterUndoLog::Active() != &run.log) return false;
    if (run.items.empty()) {
        runAheadUsed.store(true, std::memory_order_relaxed);
        run.log.Clear();
        run.log.Track(&queue.shader, &queue.context, &queue.userConfig);
        RegisterUndoLog::SetActive(&run.log);
    }
    if (run.log.WholeChanged()) return false;
    auto& pool = HelperPool::Get();
    auto item = std::make_unique<InFlight>();
    item->task = std::move(task);
    item->undoPosition = run.log.Position();
    item->packet.assign(packet.begin(), packet.end());
    item->packetOffset = packetOffset;
    item->scalars = captureScalars(queue);
    if (verifyRunAhead()) {
        item->copy = std::make_unique<QueueState>();
        item->copy->shader = queue.shader;
        item->copy->context = queue.context;
        item->copy->userConfig = queue.userConfig;
    }
    auto* raw = item.get();
    run.items.push_back(std::move(item));
    try {
        pool.Submit(raw);
    } catch (...) {
        run.items.pop_back();
        if (run.items.empty()) {
            run.log.Clear();
            RegisterUndoLog::SetActive(nullptr);
        }
        throw;
    }
    ++run.dispatched;
    return true;
}

void Driver::runAheadDiscard() {
    auto& run = state();
    for (auto& item : run.items) {
        while (!item->ready.load(std::memory_order_acquire)) std::this_thread::yield();
    }
    run.items.clear();
    run.log.Clear();
    RegisterUndoLog::SetActive(nullptr);
}

void Driver::runAheadDrain(QueueState& queue, const Submission& submission) {
    runAheadRetire(queue, submission, true);
}

void Driver::runAheadRetire(QueueState& queue, const Submission& submission, bool all) {
    auto& run = state();
    if (run.items.empty() || run.replaying) return;
    if (!all && !run.items.front()->ready.load(std::memory_order_acquire)) return;
    RegisterUndoLog::SetActive(nullptr);
    if (all) ++run.drains;
    std::exception_ptr failure;
    while (!run.items.empty()) {
        if (!all && failure == nullptr && !run.items.front()->ready.load(std::memory_order_acquire)) break;
        auto item = std::move(run.items.front());
        run.items.pop_front();
        ++run.drainedItems;
        if (!SpinUntil(runAheadSpinWindow(), [&] { return item->ready.load(std::memory_order_acquire); })) {
            while (!item->ready.load(std::memory_order_acquire)) std::this_thread::yield();
        }
        if (failure != nullptr) continue;
        std::shared_ptr<const ThinDrawWordsJob> job;
        if (thinFinish(*item->task, item->result, job)) continue;
        ++run.rollbacks;
        if (run.log.WholeChanged()) {
            std::fprintf(stderr, "[run-ahead] a whole register set changed while draws were in flight%c", 10);
            std::abort();
        }
        const auto current = captureScalars(queue);
        run.log.Undo(item->undoPosition);
        applyScalars(queue, item->scalars);
        if (item->copy != nullptr && (!(queue.shader == item->copy->shader) || !(queue.context == item->copy->context) || !(queue.userConfig == item->copy->userConfig))) {
            std::fprintf(stderr, "[run-ahead] rollback did not restore the registers of the draw at offset %zu (log from %zu, %zu entries)%c", item->packetOffset, item->undoPosition, run.log.Position(), 10);
            const auto report = [](const char* name, const Registers& now, const Registers& saved) {
                int shown = 0;
                for (const auto [offset, value] : now) {
                    if ((!saved.contains(offset) || saved.at(offset) != value) && shown++ < 6) std::fprintf(stderr, "  %s 0x%x now %x saved %s%x%c", name, offset, value, saved.contains(offset) ? "" : "absent ", saved.contains(offset) ? saved.at(offset) : 0u, 10);
                }
                for (const auto [offset, value] : saved) {
                    if (!now.contains(offset) && shown++ < 12) std::fprintf(stderr, "  %s 0x%x absent now, saved %x%c", name, offset, value, 10);
                }
            };
            report("shader", queue.shader, item->copy->shader);
            report("context", queue.context, item->copy->context);
            report("uconfig", queue.userConfig, item->copy->userConfig);
            std::abort();
        }
        forcedThin = ForcedThin{item->result.thinKey, item->task->thinShape, std::move(job)};
        run.replaying = true;
        try {
            std::string rejected;
            DrawSplit split;
            auto verdict = draw(queue, item->packet, submission, item->packetOffset, rejected, split);
            if (verdict == DrawVerdict::Split) verdict = drawLateTestMergeSplit(queue, item->packet, submission, item->packetOffset, split, rejected);
            if (verdict == DrawVerdict::Rejected) {
                if (!SkipRefusedDraws()) throw std::runtime_error(rejected);
                ReportRejectedDraw(rejected);
            }
        } catch (const DrawCompilePending&) {
        } catch (const RefusedDraw& refused) {
            ReportRefusedDraw(refused);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[run-ahead] rolled-back draw at offset %zu (status %d, key %llx) threw: %s%c", item->packetOffset, static_cast<int>(item->result.status), static_cast<unsigned long long>(item->result.thinKey), error.what(), 10);
            failure = std::current_exception();
        } catch (...) {
            failure = std::current_exception();
        }
        run.replaying = false;
        forcedThin.reset();
        run.log.Redo(item->undoPosition);
        applyScalars(queue, current);
    }
    if (run.items.empty()) run.log.Clear();
    else RegisterUndoLog::SetActive(&run.log);
    if (all && (run.drains & 0xffffu) == 0) std::fprintf(stderr, "[run-ahead] %llu draws dispatched, %llu drains (%.1f draws each), %llu rolled back%c", static_cast<unsigned long long>(run.dispatched), static_cast<unsigned long long>(run.drains), static_cast<double>(run.drainedItems) / static_cast<double>(run.drains), static_cast<unsigned long long>(run.rollbacks), 10);
    if (failure != nullptr) std::rethrow_exception(failure);
}

}
