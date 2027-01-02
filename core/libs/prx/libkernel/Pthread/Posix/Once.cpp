#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_set>

namespace {
// FreeBSD guest ABI: PTHREAD_ONCE_INIT is {0, nullptr}; completed state is 1.

static_assert(offsetof(GuestOnce, mutex) == 8 && sizeof(GuestOnce) == 16);
std::mutex onceMutex;
std::unordered_set<GuestOnce*> runningControls;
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

struct WaitStateLock {
    std::mutex& mutex;
#ifndef _WIN32
    std::optional<TimedWait::DeliveryDeferral> deferral{};
#endif

    void lock() {
#ifndef _WIN32
        deferral.emplace();
#endif
        mutex.lock();
    }

    void unlock() {
        mutex.unlock();
#ifndef _WIN32
        deferral.reset();
        TimedWait::DeliverDeferred();
#endif
    }
};

struct RunningControl {
    GuestOnce* control;

    ~RunningControl() {
        {
            WaitStateLock stateLock{onceMutex};
            std::lock_guard lock(stateLock);
            runningControls.erase(control);
        }
        onceChanged.NotifyAll();
    }
};

bool FinishControl(GuestOnce* control, std::int32_t state) {
#ifndef _WIN32
    std::optional<TimedWait::DeliveryDeferral> deferral;
    deferral.emplace();
#endif
    bool written = false;
    {
        const RunningControl running{control};
        WaitStateLock stateLock{onceMutex};
        std::lock_guard lock(stateLock);
        written = WriteControlState(control, state);
    }
#ifndef _WIN32
    deferral.reset();
    TimedWait::DeliverDeferred();
#endif
    return written;
}

void APS5_VABI ResetOnce(void* control) {
    FinishControl(static_cast<GuestOnce*>(control), 0);
}
}

extern "C" int APS5_VABI pthread_once_nid_postfix(
    GuestOnce* control, void (APS5_VABI *initialize)()) {
    if (!control || !initialize) return 22;
    WaitStateLock stateLock{onceMutex};
    std::unique_lock lock(stateLock);
    onceChanged.Wait(lock, [&] {
        return !runningControls.contains(control);
    });
    std::int32_t state = 0;
    if (!ReadControlState(control, state)) GuestFault_nid_no_patch(__func__);
    if (state == 1) return 0;
    if (state == 2) return 14;
    if (state != 0) return 22;
    runningControls.insert(control);
    bool started = false;
    try {
        started = WriteControlState(control, 2);
    } catch (...) {
        runningControls.erase(control);
        throw;
    }
    if (!started) {
        runningControls.erase(control);
        GuestFault_nid_no_patch(__func__);
    }
    CleanupHandler reset{};
    void* const mark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(ResetOnce, control, &reset);
    lock.unlock();
    // Initializers may initialize other once controls. Never run guest code
    // under the shared lock. The lock publishes all initializer writes.

    try {
        initialize();
    } catch (...) {
        ThreadCancel::CleanupRestore(mark);
        ResetOnce(control);
        throw;
    }
    ThreadCancel::CleanupRestore(mark);
    return FinishControl(control, 1) ? 0 : 14;
}
