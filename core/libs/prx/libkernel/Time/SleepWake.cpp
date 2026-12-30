#include "prx/libkernel/Time/include/SleepWake.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/Pthread/include/WindowsThreadLocal.hpp"

#include <atomic>
#include <cstdlib>
#include <utility>

namespace SleepWake {

namespace {

struct ThreadState {
    unsigned earlyWakes = 0;
    std::uint64_t lastSleepEndNanos = 0;
    std::uint64_t seenCompletions = 0;
    bool submitted = false;
    bool sleeping = false;
};

ThreadState& State() {
#ifdef _WIN32
    return WindowsThreadLocal<ThreadState>::Get();
#else
    static thread_local ThreadState state;
    return state;
#endif
}

std::atomic<std::uint64_t> completions{0};

bool Enabled() {
    static const bool enabled = std::getenv("APS5_NO_SLEEP_WAKE") == nullptr;
    return enabled;
}

}

void Sleep(std::uint64_t nanos) {
    Request request{nanos};
    Sleep(nanos, request);
}

bool Sleep(std::uint64_t nanos, Request& request) {
    ThreadState& state = State();
    bool woken = false;
    bool early = false;
    if (nanos != 0 && request.nanos <= MAX_WAKEABLE_NANOS && !state.sleeping && Enabled()) {
        if (!request.observed) {
            const bool run = TimedWait::NowNanos() - state.lastSleepEndNanos < nanos;
            if (!run) state.earlyWakes = 0;
            const bool submitted = std::exchange(state.submitted, false);
            request.observed = run || submitted ? state.seenCompletions : completions.load(std::memory_order_seq_cst);
        }
        if (state.earlyWakes < EARLY_WAKES_PER_RUN) {
            state.sleeping = true;
            early = TimedWait::SleepNanosUnlessChanged(nanos, completions, *request.observed, request.nanos);
            state.sleeping = false;
            if (early) ++state.earlyWakes;
            woken = true;
        }
    }
    if (!woken) TimedWait::SleepNanos(nanos);
    state.lastSleepEndNanos = TimedWait::NowNanos();
    state.seenCompletions = completions.load(std::memory_order_seq_cst);
    return early;
}

}

extern "C" {

void KernelWakeSleepers_nid_no_patch() {
    SleepWake::completions.fetch_add(1, std::memory_order_seq_cst);
    TimedWait::WakeChangeSleepers();
}

void KernelNoteGpuSubmit_nid_no_patch() {
    auto& state = SleepWake::State();
    state.earlyWakes = 0;
    state.seenCompletions = SleepWake::completions.load(std::memory_order_seq_cst);
    state.submitted = true;
}

}
