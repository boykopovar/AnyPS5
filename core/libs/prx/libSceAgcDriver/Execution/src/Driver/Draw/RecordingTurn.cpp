#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/RecordingTurn.hpp"
#include "prx/libSceAgcDriver/Execution/include/HandoffSpin.hpp"
#include <algorithm>

namespace AgcDriver {

namespace {

constexpr std::chrono::microseconds SpinWindow{50};

struct ThreadTurn {
    const RecordingTurn* owner = nullptr;
    std::uint64_t turn = 0;
    unsigned depth = 0;
};

thread_local ThreadTurn threadTurn;

}

bool RecordingTurn::expire(Clock::time_point now, Clock::time_point since) {
    if (holder.load(std::memory_order_relaxed) == 0 || (now - active < (recording ? limits.longest : limits.idle) && now - since < limits.longest)) return false;
    ++counts.expired;
    release();
    return true;
}

bool RecordingTurn::heldOff(Clock::time_point now) const {
    return passing.load(std::memory_order_relaxed) && now < stretchEnd;
}

void RecordingTurn::endStretch() {
    passing.store(false, std::memory_order_release);
    changed.notify_all();
}

void RecordingTurn::release() {
    holder.store(0, std::memory_order_release);
    held = 0;
    recording = false;
    changed.notify_all();
}

void RecordingTurn::Begin() {
    if (threadTurn.owner == this && threadTurn.depth != 0) {
        ++threadTurn.depth;
        return;
    }
    std::unique_lock lock(mutex);
    const bool mine = threadTurn.owner == this && threadTurn.turn != 0 && holder.load(std::memory_order_relaxed) == threadTurn.turn;
    bool toOthers = false;
    if (mine && held >= limits.jobs) {
        ++counts.full;
        toOthers = waiting != 0;
        release();
    }
    if (!mine || held == 0) {
        const auto since = Clock::now();
        const auto letPass = since + limits.longest;
        const auto before = handedOut;
        ++waiting;
        for (;;) {
            const auto now = Clock::now();
            if (holder.load(std::memory_order_relaxed) == 0 && now >= letPass) break;
            if (holder.load(std::memory_order_relaxed) == 0 && !heldOff(now) && !(toOthers && handedOut == before)) break;
            if (!expire(now, since)) changed.wait_for(lock, std::max<std::chrono::nanoseconds>(limits.idle / 4, std::chrono::microseconds(50)));
        }
        --waiting;
        threadTurn = {this, ++handedOut, 0};
        holder.store(threadTurn.turn, std::memory_order_release);
        ++counts.turns;
    }
    threadTurn.depth = 1;
    ++held;
    ++counts.jobs;
    recording = true;
    active = Clock::now();
}

void RecordingTurn::End() {
    if (threadTurn.owner != this || threadTurn.depth == 0 || --threadTurn.depth != 0) return;
    std::lock_guard lock(mutex);
    if (holder.load(std::memory_order_relaxed) != threadTurn.turn) return;
    recording = false;
    active = Clock::now();
}

void RecordingTurn::Leave() {
    if (threadTurn.owner != this || threadTurn.turn == 0 || threadTurn.depth != 0) return;
    const auto turn = threadTurn.turn;
    threadTurn.turn = 0;
    std::lock_guard lock(mutex);
    if (holder.load(std::memory_order_relaxed) == turn) release();
}

void RecordingTurn::Await() {
    if (holder.load(std::memory_order_acquire) == 0 && !passing.load(std::memory_order_acquire)) return;
    const auto start = Clock::now();
    bool blocked = false;
    {
        std::lock_guard lock(mutex);
        if (passing.load(std::memory_order_relaxed) && start >= stretchEnd) endStretch();
        blocked = holder.load(std::memory_order_relaxed) != 0;
        if (!passing.load(std::memory_order_relaxed)) {
            if (!blocked) return;
            passing.store(true, std::memory_order_release);
            stretchEnd = start + limits.longest;
            ++counts.stretches;
        }
    }
    for (;;) {
        const bool spins = HandoffSpinWindow().count() > 0;
        if (spins) SpinUntil(SpinWindow, [&] { return holder.load(std::memory_order_acquire) == 0; });
        std::unique_lock lock(mutex);
        if (!spins && holder.load(std::memory_order_relaxed) != 0) changed.wait_for(lock, limits.idle);
        const auto now = Clock::now();
        if (holder.load(std::memory_order_relaxed) != 0 && !expire(now, start)) continue;
        if (blocked) {
            ++counts.waits;
            counts.waitedNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now - start).count());
            stretchEnd = now + limits.stretch;
        }
        ++counts.commits;
        return;
    }
}

void RecordingTurn::Finish() {
    if (!passing.load(std::memory_order_acquire)) return;
    std::lock_guard lock(mutex);
    if (passing.load(std::memory_order_relaxed)) endStretch();
}

bool RecordingTurn::Awaiting() const {
    return passing.load(std::memory_order_acquire);
}

std::size_t RecordingTurn::Waiting() const {
    std::lock_guard lock(mutex);
    return waiting;
}

RecordingTurn::Counts RecordingTurn::Totals() const {
    std::lock_guard lock(mutex);
    return counts;
}

}
