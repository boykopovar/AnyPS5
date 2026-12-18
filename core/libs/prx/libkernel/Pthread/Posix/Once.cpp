#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
// FreeBSD guest ABI: PTHREAD_ONCE_INIT is {0, nullptr}; completed state is 1.

static_assert(offsetof(GuestOnce, mutex) == 8 && sizeof(GuestOnce) == 16);
constexpr std::size_t ReaderShardCount = 64;

struct alignas(64) ReaderShard {
    std::mutex mutex;
};

class DistributedReadWriteSync {
public:
    std::unique_lock<std::mutex> LockRead() {
        return std::unique_lock(shards[ThreadSlot()].mutex);
    }

    std::array<std::unique_lock<std::mutex>, ReaderShardCount> LockWrite() {
        std::array<std::unique_lock<std::mutex>, ReaderShardCount> locks;
        for (std::size_t i = 0; i < ReaderShardCount; ++i)
            locks[i] = std::unique_lock(shards[i].mutex);
        return locks;
    }

private:
    static std::size_t ThreadSlot() {
#ifdef _WIN32
        std::size_t id = static_cast<std::size_t>(GetCurrentThreadId());
        id ^= id >> 16;
        id *= 0x45d9f3bu;
        id ^= id >> 16;
        return id % ReaderShardCount;
#else
        static std::atomic<std::size_t> nextSlot{0};
        thread_local const std::size_t slot = nextSlot.fetch_add(1, std::memory_order_relaxed) % ReaderShardCount;
        return slot;
#endif
    }

    std::array<ReaderShard, ReaderShardCount> shards;
};

DistributedReadWriteSync onceReadWrite;
std::mutex onceMutex;
TimedWait::Condition onceChanged;
std::vector<const GuestOnce*> inProgress;

bool IsInProgress(const GuestOnce* control) {
    return std::find(inProgress.begin(), inProgress.end(), control) != inProgress.end();
}

void RemoveInProgress(const GuestOnce* control) {
    auto it = std::find(inProgress.begin(), inProgress.end(), control);
    if (it != inProgress.end()) inProgress.erase(it);
}

bool ReadControlState(const GuestOnce* control, std::int32_t& state) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(
        &state, reinterpret_cast<const std::uint8_t*>(control) + offsetof(GuestOnce, state), sizeof(state));
    errno = savedErrno;
    return copied;
}

bool WriteControlState(GuestOnce* control, std::int32_t state) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(
        reinterpret_cast<std::uint8_t*>(control) + offsetof(GuestOnce, state), &state, sizeof(state));
    errno = savedErrno;
    return copied;
}

bool WriteControlStateLocked(GuestOnce* control, std::int32_t state) {
    const auto writeLocks = onceReadWrite.LockWrite();
    return WriteControlState(control, state);
}

void APS5_VABI ResetOnce(void* control) {
    struct NotifyGuard {
        ~NotifyGuard() { onceChanged.NotifyAll(); }
    } notifyGuard;
    const auto* target = static_cast<const GuestOnce*>(control);
    std::lock_guard lock(onceMutex);
    struct ProgressGuard {
        const GuestOnce* control;
        ~ProgressGuard() { RemoveInProgress(control); }
    } progressGuard{target};
    WriteControlStateLocked(static_cast<GuestOnce*>(control), 0);
}
}

extern "C" int APS5_VABI pthread_once_nid_postfix(
    GuestOnce* control, void (APS5_VABI *initialize)()) {
    if (!control || !initialize) return 22;
    {
        const auto readLock = onceReadWrite.LockRead();
        std::int32_t fastState = 0;
        if (!ReadControlState(control, fastState)) return 14;
        if (fastState == 1) return 0;
    }
    std::unique_lock lock(onceMutex);
    std::int32_t state = 0;
    bool readable = true;
    onceChanged.Wait(lock, [&] {
        readable = ReadControlState(control, state);
        return !readable || state != 2 || !IsInProgress(control);
    });
    if (!readable) return 14;
    if (state == 1) return 0;
    if (state == 2) return 14;
    if (state != 0) return 22;
    inProgress.reserve(inProgress.size() + 1);
    if (!WriteControlStateLocked(control, 2)) return 14;
    inProgress.push_back(control);
    lock.unlock();
    // Initializers may initialize other once controls. Never run guest code
    // under the shared lock. The lock publishes all initializer writes.
    CleanupHandler reset{};
    void* const mark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(ResetOnce, control, &reset);

    try {
        initialize();
    } catch (...) {
        ThreadCancel::CleanupRestore(mark);
        ResetOnce(control);
        throw;
    }
    ThreadCancel::CleanupRestore(mark);
    lock.lock();
    bool updated = false;
    try {
        updated = WriteControlStateLocked(control, 1);
    } catch (...) {
        RemoveInProgress(control);
        lock.unlock();
        onceChanged.NotifyAll();
        throw;
    }
    RemoveInProgress(control);
    lock.unlock();
    onceChanged.NotifyAll();
    return updated ? 0 : 14;
}
