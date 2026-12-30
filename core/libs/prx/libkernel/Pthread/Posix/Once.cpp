#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <new>
#include <unordered_map>

namespace {
// FreeBSD guest ABI: PTHREAD_ONCE_INIT is {0, nullptr}; completed state is 1.

static_assert(offsetof(GuestOnce, mutex) == 8 && sizeof(GuestOnce) == 16);
std::atomic<std::uint64_t> nextOwner{1};

std::uint64_t OwnerToken() {
    static thread_local const std::uint64_t token = nextOwner.fetch_add(1, std::memory_order_relaxed);
    return token;
}

std::mutex onceMutex;
std::unordered_map<GuestOnce*, std::uint64_t> runningControls;
TimedWait::Condition onceChanged;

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

void APS5_VABI ResetOnce(void* control) {
    {
        std::lock_guard lock(onceMutex);
        auto* once = static_cast<GuestOnce*>(control);
        WriteControlState(once, 0);
        runningControls.erase(once);
    }
    onceChanged.NotifyAll();
}
}

extern "C" int APS5_VABI pthread_once_nid_postfix(
    GuestOnce* control, void (APS5_VABI *initialize)()) {
    if (!control || !initialize) return 22;
    std::unique_lock lock(onceMutex);
    onceChanged.Wait(lock, [&] {
        return !runningControls.contains(control);
    });
    std::int32_t state = 0;
    if (!ReadControlState(control, state)) GuestFault_nid_no_patch(__func__);
    if (state == 1) return 0;
    if (state == 2) return 14;
    if (state != 0) return 22;
    runningControls.emplace(control, OwnerToken());
    if (!WriteControlState(control, 2)) {
        runningControls.erase(control);
        GuestFault_nid_no_patch(__func__);
    }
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
    const bool updated = WriteControlState(control, 1);
    runningControls.erase(control);
    lock.unlock();
    onceChanged.NotifyAll();
    return updated ? 0 : 14;
}

extern "C" void LockGuestOnceForFork_nid_no_patch() {
    onceMutex.lock();
}

extern "C" void UnlockGuestOnceAfterForkParent_nid_no_patch() {
    onceMutex.unlock();
}

extern "C" void ResetGuestOnceAfterForkChild_nid_no_patch() {
    const std::uint64_t owner = OwnerToken();
    new (&onceMutex) std::mutex();
    new (&onceChanged) TimedWait::Condition();
    for (auto it = runningControls.begin(); it != runningControls.end();) {
        if (it->second == owner) {
            ++it;
            continue;
        }
        WriteControlState(it->first, 0);
        it = runningControls.erase(it);
    }
}
