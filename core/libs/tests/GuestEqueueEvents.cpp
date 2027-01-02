#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "SceTypes.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

static constexpr int SCE_OK = 0;

static void Require(bool value) { if (!value) std::abort(); }

template <typename Callable>
bool Faults(const char* function, Callable&& callable) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t length = std::strlen(function);
        return std::strncmp(message, function, length) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

template <typename TResult>
static bool RejectsNull(TResult (APS5_VABI *accessor)(const KernelEvent*)) {
    try {
        accessor(nullptr);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void SleepAtLeast(std::chrono::steady_clock::duration duration) {
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < duration) {
        std::this_thread::sleep_for(duration);
    }
}

static void VerifyPeriodicTimer() {
    using namespace std::chrono_literals;
    int first = 0;
    int second = 0;
    Require(sceKernelAddTimerEvent(0, 10, 1000, &first) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelDeleteTimerEvent(0, 10) == SCE_KERNEL_ERROR_EBADF);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "timer") == SCE_OK);
    Require(sceKernelDeleteTimerEvent(eq, 10) == SCE_KERNEL_ERROR_ENOENT);

    KernelEvent events[2]{};
    int count = 0;
    const KernelUseconds poll = 0;
    const KernelUseconds wait = 1000000;
    Require(sceKernelAddTimerEvent(eq, 10, 1000, &first) == SCE_OK);
    SleepAtLeast(5ms);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK);
    Require(count == 1);
    Require(sceKernelGetEventId(&events[0]) == 10);
    Require(sceKernelGetEventFilter(&events[0]) == EVFILT_TIMER);
    Require(sceKernelGetEventData(&events[0]) >= 5);
    Require(sceKernelGetEventUserData(&events[0]) == &first);
    Require(sceKernelGetEventError(&events[0]) == 0);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &wait) == SCE_OK);
    Require(count == 1 && sceKernelGetEventData(&events[0]) >= 1);

    SleepAtLeast(5ms);
    Require(sceKernelAddTimerEvent(eq, 10, 3000000000u, &second) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK);
    Require(count == 1);
    Require(sceKernelGetEventData(&events[0]) >= 5);
    Require(sceKernelGetEventUserData(&events[0]) == &second);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelDeleteTimerEvent(eq, 10) == SCE_OK);
    Require(sceKernelDeleteTimerEvent(eq, 10) == SCE_KERNEL_ERROR_ENOENT);

    Require(sceKernelAddTimerEvent(eq, 13, 3000000000u, &first) == SCE_OK);
    const auto readded = std::chrono::steady_clock::now();
    Require(sceKernelAddTimerEvent(eq, 13, 200000, &first) == SCE_OK);
    SleepAtLeast(250ms);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK);
    Require(count == 1 && sceKernelGetEventData(&events[0]) >= 1);
    const intptr_t expirations = sceKernelGetEventData(&events[0]);
    const int again = sceKernelWaitEqueue(eq, events, 2, &count, &poll);
    if (std::chrono::steady_clock::now() - readded < 400ms) {
        Require(expirations == 1 && again == SCE_KERNEL_ERROR_ETIMEDOUT);
    }
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &wait) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 13);
    Require(sceKernelDeleteTimerEvent(eq, 13) == SCE_OK);

    Require(sceKernelAddTimerEvent(eq, 14, 1000, &first) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, nullptr) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 14 && sceKernelGetEventData(&events[0]) >= 1);
    Require(sceKernelDeleteTimerEvent(eq, 14) == SCE_OK);
    const KernelTimespec soon{0, 1000000};
    Require(sceKernelAddHRTimerEvent(eq, 15, reinterpret_cast<const KernelTimespec*>(1), &second) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelAddHRTimerEvent(eq, 15, &soon, &second) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, nullptr) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 15 && sceKernelGetEventFilter(&events[0]) == EVFILT_HRTIMER);

    Require(sceKernelAddTimerEvent(eq, 11, 0, &first) == SCE_OK);
    Require(sceKernelAddTimerEvent(eq, 11, 0, &first) == SCE_OK);
    for (int i = 0; i < 2; ++i) {
        Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK);
        Require(count == 1 && sceKernelGetEventData(&events[0]) == 1);
    }
    Require(sceKernelDeleteTimerEvent(eq, 11) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);

    const KernelTimespec delay{0, 1000000};
    Require(sceKernelAddHRTimerEvent(eq, 12, &delay, &first) == SCE_OK);
    Require(sceKernelDeleteTimerEvent(eq, 12) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyHRTimerDelete() {
    using namespace std::chrono_literals;
    int udata = 0;
    KernelEvent events[2]{};
    int count = 0;
    const KernelUseconds poll = 0;
    const KernelTimespec far{3600, 0};
    const KernelTimespec soon{0, 1000000};
    Require(sceKernelDeleteHRTimerEvent(0, 12) == SCE_KERNEL_ERROR_EBADF);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "hrtimer delete") == SCE_OK);
    Require(sceKernelDeleteHRTimerEvent(eq, 12) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelAddHRTimerEvent(eq, 12, &far, &udata) == SCE_OK);
    Require(sceKernelAddTimerEvent(eq, 12, 3000000000u, &udata) == SCE_OK);
    Require(sceKernelDeleteHRTimerEvent(eq, 12) == SCE_OK);
    Require(sceKernelDeleteHRTimerEvent(eq, 12) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelDeleteTimerEvent(eq, 12) == SCE_OK);

    Require(sceKernelAddHRTimerEvent(eq, 13, &soon, &udata) == SCE_OK);
    SleepAtLeast(5ms);
    Require(sceKernelDeleteHRTimerEvent(eq, 13) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyUserEventReportedOncePerWait() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "user") == SCE_OK);
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    int payload = 0;

    Require(sceKernelAddUserEvent(eq, 5) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelTriggerUserEvent(eq, 5, &payload) == SCE_OK);
    for (int i = 0; i < 2; ++i) {
        count = 0;
        Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_OK);
        Require(count == 1 && sceKernelGetEventId(&events[0]) == 5);
    }
    Require(sceKernelDeleteUserEvent(eq, 5) == SCE_OK);

    Require(sceKernelAddUserEventEdge(eq, 6) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 6, &payload) == SCE_OK);
    Require(sceKernelAddUserEvent(eq, 8) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 8, &payload) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_OK);
    Require(count == 2);
    Require(sceKernelGetEventId(&events[0]) + sceKernelGetEventId(&events[1]) == 14);
    Require(sceKernelGetEventId(&events[0]) != sceKernelGetEventId(&events[1]));
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 8);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyBlockingWaitReportsLevelEventOnce() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "blocking") == SCE_OK);
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds wait = 1000000;
    int payload = 0;

    Require(sceKernelAddUserEvent(eq, 5) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 5, &payload) == SCE_OK);
    for (int i = 0; i < 2; ++i) {
        count = 0;
        Require(sceKernelWaitEqueue(eq, events, 4, &count, &wait) == SCE_OK);
        Require(count == 1 && sceKernelGetEventId(&events[0]) == 5);
        Require(sceKernelGetEventUserData(&events[0]) == &payload);
    }
    Require(sceKernelDeleteUserEvent(eq, 5) == SCE_OK);

    Require(sceKernelAddUserEvent(eq, 6) == SCE_OK);
    std::thread trigger([eq, &payload] {
        SleepAtLeast(std::chrono::milliseconds(10));
        Require(sceKernelTriggerUserEvent(eq, 6, &payload) == SCE_OK);
    });
    count = 0;
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &wait) == SCE_OK);
    trigger.join();
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 6);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyEdgeUserEventReportedOnce() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "edge") == SCE_OK);
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    const KernelUseconds wait = 1000000;
    int payload = 0;

    Require(sceKernelAddUserEventEdge(eq, 6) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 6, &payload) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &wait) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 6);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelTriggerUserEvent(eq, 6, &payload) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 6);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

template <typename TTrigger>
static void RequireBothWaitersWake(KernelEqueue eq, uintptr_t ident, TTrigger trigger) {
    std::chrono::steady_clock::duration waited[2]{};
    auto wait = [eq, ident, &waited](int index) {
        const KernelUseconds limit = 5000000;
        KernelEvent event{};
        int count = 0;
        const auto start = std::chrono::steady_clock::now();
        Require(sceKernelWaitEqueue(eq, &event, 1, &count, &limit) == SCE_OK && count == 1 && sceKernelGetEventId(&event) == ident);
        waited[index] = std::chrono::steady_clock::now() - start;
    };
    std::thread first(wait, 0);
    std::thread second(wait, 1);
    SleepAtLeast(std::chrono::milliseconds(50));
    trigger();
    first.join();
    second.join();
    Require(waited[0] < std::chrono::seconds(2) && waited[1] < std::chrono::seconds(2));
}

static void VerifyEventWakesEveryWaiter() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "waiters") == SCE_OK);
    Require(sceKernelAddUserEvent(eq, 4) == SCE_OK);
    RequireBothWaitersWake(eq, 4, [eq] { Require(sceKernelTriggerUserEvent(eq, 4, nullptr) == SCE_OK); });
    Require(sceKernelDeleteUserEvent(eq, 4) == SCE_OK);
    RequireBothWaitersWake(eq, 9, [eq] { Require(sceKernelAddTimerEvent(eq, 9, 50000, nullptr) == SCE_OK); });
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyRepeatedAmprCompletionsAreNotLost() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "ampr") == SCE_OK);
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    int udata = 0;
    auto data = [](std::uintptr_t value) { return reinterpret_cast<void*>(value); };

    Require(sceKernelAddAmprEvent(eq, 3, &udata) == SCE_OK);
    Require(EqueueTriggerEvent_nid_postfix(eq, 3, EVFILT_AMPR, data(0x11)) == SCE_OK);
    Require(EqueueTriggerEvent_nid_postfix(eq, 3, EVFILT_AMPR, data(0x22)) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_OK);
    Require(count == 2);
    Require(sceKernelGetEventFilter(&events[0]) == EVFILT_AMPR && sceKernelGetEventFilter(&events[1]) == EVFILT_AMPR);
    Require(sceKernelGetEventId(&events[0]) == 3 && sceKernelGetEventId(&events[1]) == 3);
    Require(sceKernelGetEventData(&events[0]) == 0x11 && sceKernelGetEventData(&events[1]) == 0x22);
    Require(sceKernelGetEventUserData(&events[0]) == &udata && sceKernelGetEventUserData(&events[1]) == &udata);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);

    Require(EqueueTriggerEvent_nid_postfix(eq, 3, EVFILT_AMPR, data(0x33)) == SCE_OK);
    Require(EqueueTriggerEvent_nid_postfix(eq, 3, EVFILT_AMPR, data(0x44)) == SCE_OK);
    Require(EqueueTriggerEvent_nid_postfix(eq, 3, EVFILT_AMPR, data(0x55)) == SCE_OK);
    for (const intptr_t expected : {0x33, 0x44, 0x55}) {
        Require(sceKernelWaitEqueue(eq, events, 1, &count, &poll) == SCE_OK);
        Require(count == 1 && sceKernelGetEventData(&events[0]) == expected);
    }
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelDeleteAmprEvent(eq, 3) == SCE_OK);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    Require(sceKernelAddAmprEvent(eq, 3, &udata) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelAddAmprEvent(0, 3, &udata) == SCE_KERNEL_ERROR_EBADF);
}

static void VerifyAmprDeleteReportsErrors() {
    int udata = 0;
    Require(sceKernelDeleteAmprEvent(0, 1) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelDeleteAmprSystemEvent(0, 1) == SCE_KERNEL_ERROR_EBADF);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "ampr-delete") == SCE_OK);
    Require(sceKernelDeleteAmprEvent(eq, 1) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelAddAmprEvent(eq, 1, &udata) == SCE_OK);
    Require(sceKernelDeleteAmprEvent(eq, 1) == SCE_OK);
    Require(sceKernelDeleteAmprEvent(eq, 1) == SCE_KERNEL_ERROR_ENOENT);

    Require(sceKernelAddAmprEvent(eq, 2, &udata) == SCE_OK);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    Require(sceKernelDeleteAmprEvent(eq, 2) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelDeleteAmprSystemEvent(eq, 2) == SCE_KERNEL_ERROR_EBADF);

    for (const KernelEqueue hostile : {static_cast<KernelEqueue>(-1), static_cast<KernelEqueue>(0x100000000LL),
             static_cast<KernelEqueue>(INT64_MAX)}) {
        Require(sceKernelDeleteAmprEvent(hostile, 2) == SCE_KERNEL_ERROR_EBADF);
    }
}

static void VerifyAmprDeleteLeavesOtherFilters() {
    int udata = 0;
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "ampr-filter") == SCE_OK);
    Require(sceKernelAddUserEvent(eq, 5) == SCE_OK);
    Require(sceKernelDeleteAmprEvent(eq, 5) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelTriggerUserEvent(eq, 5, &udata) == SCE_OK);
    KernelEvent events[2]{};
    int count = 0;
    const KernelUseconds poll = 0;
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK);
    Require(count == 1 && sceKernelGetEventFilter(&events[0]) == EVFILT_USER);
    Require(sceKernelDeleteUserEvent(eq, 5) == SCE_OK);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyUndrainedTriggersStayBounded() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "pending-bound") == SCE_OK);
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    int udata = 0;
    auto data = [](std::uintptr_t value) { return reinterpret_cast<void*>(value); };
    Require(sceKernelAddAmprEvent(eq, 9, &udata) == SCE_OK);
    constexpr int kFlood = 100000;
    for (int i = 1; i <= kFlood; ++i) {
        Require(EqueueTriggerEvent_nid_postfix(eq, 9, EVFILT_AMPR, data(static_cast<std::uintptr_t>(i))) == SCE_OK);
    }
    const std::uint64_t expectedDropped = static_cast<std::uint64_t>(kFlood) - (1 + KernelEqueuePrivate::kMaxPendingEvents);
    KernelEqueueRef bounded = EqueuePin_nid_postfix(eq);
    Require(bounded && bounded->DroppedPendingEvents() == expectedDropped);
    const int kBound = static_cast<int>(1 + KernelEqueuePrivate::kMaxPendingEvents);
    int total = 0;
    intptr_t last = 0;
    for (;;) {
        const int rc = sceKernelWaitEqueue(eq, events, 4, &count, &poll);
        if (rc == SCE_KERNEL_ERROR_ETIMEDOUT) {
            break;
        }
        Require(rc == SCE_OK);
        for (int i = 0; i < count; ++i) {
            ++total;
            last = sceKernelGetEventData(&events[i]);
        }
        Require(total <= kBound);
    }
    Require(total == kBound);
    Require(last == kFlood);
    Require(sceKernelDeleteAmprEvent(eq, 9) == SCE_OK);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyAddEventTruncatesPending() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "add-bound") == SCE_OK);
    int udata = 0;
    KernelEqueueEvent seeded{};
    seeded.enabled = true;
    seeded.triggered = true;
    seeded.event.ident = 21;
    seeded.event.filter = EVFILT_AMPR;
    seeded.event.flags = EV_ADD | EV_CLEAR;
    seeded.event.udata = &udata;
    seeded.event.data = 1;
    seeded.filter.triggerFunc = [](KernelEqueueEvent* e, void* data) {
        KernelEvent triggered = e->event;
        triggered.data = static_cast<intptr_t>(reinterpret_cast<uintptr_t>(data));
        if (e->triggered) {
            e->pendingEvents.push_back(triggered);
        } else {
            e->event = triggered;
            e->triggered = true;
        }
    };
    seeded.filter.resetFunc = [](KernelEqueueEvent* e) {
        if ((e->event.flags & EV_CLEAR) != 0) {
            e->triggered = false;
            e->event.fflags = 0;
            e->event.data = 0;
        }
    };
    constexpr int kQueued = 20000;
    for (int i = 2; i <= kQueued + 1; ++i) {
        KernelEvent queued{};
        queued.ident = 21;
        queued.filter = EVFILT_AMPR;
        queued.flags = EV_ADD | EV_CLEAR;
        queued.data = i;
        queued.udata = &udata;
        seeded.pendingEvents.push_back(queued);
    }
    Require(EqueueAddEvent_nid_postfix(eq, seeded) == SCE_OK);
    const int kBound = static_cast<int>(1 + KernelEqueuePrivate::kMaxPendingEvents);
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    int total = 0;
    intptr_t last = 0;
    for (;;) {
        const int rc = sceKernelWaitEqueue(eq, events, 4, &count, &poll);
        if (rc == SCE_KERNEL_ERROR_ETIMEDOUT) {
            break;
        }
        Require(rc == SCE_OK);
        for (int i = 0; i < count; ++i) {
            ++total;
            last = sceKernelGetEventData(&events[i]);
        }
        Require(total <= kBound);
    }
    Require(total == kBound);
    Require(last == kQueued + 1);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void RequireReported(KernelEqueue eq, int num, std::initializer_list<uintptr_t> expected) {
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    Require(sceKernelWaitEqueue(eq, events, num, &count, &poll) == SCE_OK);
    Require(count == static_cast<int>(expected.size()));
    int index = 0;
    for (const uintptr_t id : expected) {
        Require(sceKernelGetEventId(&events[index++]) == id);
    }
}

static void VerifyUserEventsReportInTriggerOrder() {
    KernelEqueue eq = 0;
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    int payload = 0;
    Require(sceKernelCreateEqueue(&eq, "fire order") == SCE_OK);
    for (const int id : {1, 2, 3}) Require(sceKernelAddUserEvent(eq, id) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    for (const int id : {2, 1, 3}) Require(sceKernelTriggerUserEvent(eq, id, &payload) == SCE_OK);
    RequireReported(eq, 3, {2, 1, 3});
    RequireReported(eq, 3, {2, 1, 3});
    for (const int id : {1, 1}) Require(sceKernelTriggerUserEvent(eq, id, &payload) == SCE_OK);
    RequireReported(eq, 3, {2, 1, 3});
    for (const int id : {3, 2}) Require(sceKernelTriggerUserEvent(eq, id, &payload) == SCE_OK);
    RequireReported(eq, 1, {2});
    RequireReported(eq, 1, {1});
    RequireReported(eq, 3, {3, 2, 1});
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyReportedEventsMoveBehindWaitingOnes() {
    KernelEqueue eq = 0;
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;
    int payload = 0;
    Require(sceKernelCreateEqueue(&eq, "rotate") == SCE_OK);
    for (const int id : {1, 2}) {
        Require(sceKernelAddUserEvent(eq, id) == SCE_OK);
        Require(sceKernelTriggerUserEvent(eq, id, &payload) == SCE_OK);
    }
    RequireReported(eq, 1, {1});
    RequireReported(eq, 1, {2});
    RequireReported(eq, 1, {1});
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);

    Require(sceKernelCreateEqueue(&eq, "rotate three") == SCE_OK);
    for (const int id : {1, 2, 3}) {
        Require(sceKernelAddUserEvent(eq, id) == SCE_OK);
        Require(sceKernelTriggerUserEvent(eq, id, &payload) == SCE_OK);
    }
    RequireReported(eq, 2, {1, 2});
    RequireReported(eq, 2, {3, 1});
    RequireReported(eq, 2, {2, 3});
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);

    Require(sceKernelCreateEqueue(&eq, "rotate edge") == SCE_OK);
    for (const int id : {7, 8}) {
        Require(sceKernelAddUserEventEdge(eq, id) == SCE_OK);
        Require(sceKernelTriggerUserEvent(eq, id, &payload) == SCE_OK);
    }
    RequireReported(eq, 1, {7});
    Require(sceKernelTriggerUserEvent(eq, 7, &payload) == SCE_OK);
    RequireReported(eq, 1, {8});
    RequireReported(eq, 1, {7});
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyInvalidQueueAttributes() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(nullptr, "invalid") == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateEqueue(&eq, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateEqueue(nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    KernelEqueue untouched = 0x1234;
    Require(sceKernelCreateEqueue(&untouched, "0123456789012345678901234567890123456789") == static_cast<int>(0x8002003fu) && untouched == 0x1234);
    Require(sceKernelCreateEqueue(&untouched, "01234567890123456789012345678901") == static_cast<int>(0x8002003fu) && untouched == 0x1234);
    Require(sceKernelCreateEqueue(&untouched, "0123456789012345678901234567890") == SCE_OK && untouched != 0x1234);
    Require(sceKernelDeleteEqueue(untouched) == SCE_OK);

    Require(sceKernelCreateEqueue(&eq, reinterpret_cast<const char*>(1)) == SCE_KERNEL_ERROR_EFAULT && eq == 0);
    Require(sceKernelCreateEqueue(reinterpret_cast<KernelEqueue*>(1), "bad output") == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelCreateEqueue(&eq, "bounds") == SCE_OK);
    Require(static_cast<std::uint32_t>(eq) == static_cast<std::uint32_t>(untouched));
    KernelEvent event{};
    int count = -1;
    const KernelUseconds timeout = 0;
    Require(sceKernelWaitEqueue(eq, &event, 0, &count, &timeout) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWaitEqueue(eq, &event, -1, &count, &timeout) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWaitEqueue(eq, &event, 0, nullptr, &timeout) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWaitEqueue(0, &event, 1, nullptr, &timeout) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelWaitEqueue(eq, nullptr, 1, nullptr, &timeout) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelWaitEqueue(eq, reinterpret_cast<KernelEvent*>(1), 1, nullptr, &timeout) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelWaitEqueue(eq, &event, 1, nullptr, reinterpret_cast<const KernelUseconds*>(1)) == SCE_KERNEL_ERROR_EFAULT);
    KernelEvent sentinel;
    std::memset(&sentinel, 0x5a, sizeof(sentinel));
    std::memset(&event, 0x5a, sizeof(event));
    Require(Faults("sceKernelWaitEqueue", [&] { sceKernelWaitEqueue(eq, &event, 1, nullptr, &timeout); }));
    Require(std::memcmp(&event, &sentinel, sizeof(event)) == 0);
    Require(sceKernelWaitEqueue(eq, nullptr, 1, &count, &timeout) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyFailedWaitClearsCount() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "failed_wait") == SCE_OK);
    KernelEvent events[2]{};
    const KernelUseconds poll = 0;
    const KernelUseconds wait = 1000000;
    int count = -1;
    Require(sceKernelWaitEqueue(eq, events, 0, &count, &poll) == SCE_KERNEL_ERROR_EINVAL && count == 0);
    count = -1;
    Require(sceKernelWaitEqueue(eq, events, -1, &count, &poll) == SCE_KERNEL_ERROR_EINVAL && count == 0);
    count = -1;
    Require(sceKernelWaitEqueue(eq, nullptr, 2, &count, &poll) == SCE_KERNEL_ERROR_EFAULT && count == 0);
    count = -1;
    events[0].ident = UINTPTR_MAX;
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT && count == 0);
    Require(events[0].ident == UINTPTR_MAX);
    count = -1;
    Require(sceKernelWaitEqueue(eq, events, 2, &count, reinterpret_cast<const KernelUseconds*>(1)) == SCE_KERNEL_ERROR_EFAULT && count == 0);
    Require(sceKernelWaitEqueue(eq, events, 2, reinterpret_cast<int*>(1), &poll) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelAddUserEvent(eq, 1) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 1, nullptr) == SCE_OK);
    count = -1;
    Require(sceKernelWaitEqueue(eq, events, 0x7fffffff, &count, &poll) == SCE_OK && count == 1 && events[0].ident == 1);
    Require(sceKernelTriggerUserEvent(eq, 1, nullptr) == SCE_OK);
    count = -1;
    Require(sceKernelWaitEqueue(eq, reinterpret_cast<KernelEvent*>(1), 2, &count, &poll) == SCE_KERNEL_ERROR_EFAULT && count == 0);
    Require(sceKernelDeleteUserEvent(eq, 1) == SCE_OK);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    count = -1;
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_KERNEL_ERROR_EBADF && count == 0);
    count = -1;
    Require(sceKernelWaitEqueue(eq, events, 0, &count, &poll) == SCE_KERNEL_ERROR_EINVAL && count == 0);

    Require(sceKernelCreateEqueue(&eq, "closed_while_waiting") == SCE_OK);
    std::thread close([eq] {
        SleepAtLeast(std::chrono::milliseconds(10));
        Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    });
    count = -1;
    const int result = sceKernelWaitEqueue(eq, events, 2, &count, &wait);
    close.join();
    Require(result == SCE_KERNEL_ERROR_EBADF && count == 0);
}

static void VerifyNameLengthBoundary() {
    char name31[32]{};
    for (int i = 0; i < 31; ++i) name31[i] = 'a';
    char name32[33]{};
    for (int i = 0; i < 32; ++i) name32[i] = 'b';

    KernelEqueue eq = static_cast<KernelEqueue>(-1);
    Require(sceKernelCreateEqueue(&eq, "") == SCE_OK && eq != static_cast<KernelEqueue>(-1));
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    eq = static_cast<KernelEqueue>(-1);
    Require(sceKernelCreateEqueue(&eq, "ninechars") == SCE_OK && eq != static_cast<KernelEqueue>(-1));
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    eq = static_cast<KernelEqueue>(-1);
    Require(sceKernelCreateEqueue(&eq, name31) == SCE_OK && eq != static_cast<KernelEqueue>(-1));
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    eq = static_cast<KernelEqueue>(-1);
    Require(sceKernelCreateEqueue(&eq, name32) == SCE_KERNEL_ERROR_ENAMETOOLONG && eq == static_cast<KernelEqueue>(-1));
}

static void VerifyStaleHandleRefusedAfterDescriptorReuse() {
    KernelEqueue stale = 0;
    Require(sceKernelCreateEqueue(&stale, "stale") == SCE_OK);
    Require(sceKernelDeleteEqueue(stale) == SCE_OK);

    KernelEqueue fresh = 0;
    Require(sceKernelCreateEqueue(&fresh, "recycled") == SCE_OK);
    Require(fresh != stale);
    Require(static_cast<std::uint32_t>(fresh) == static_cast<std::uint32_t>(stale));

    KernelEvent events[2]{};
    int count = 0;
    int payload = 0;
    const KernelUseconds poll = 0;
    Require(sceKernelAddUserEvent(stale, 7) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelTriggerUserEvent(stale, 7, &payload) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelDeleteUserEvent(stale, 7) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelWaitEqueue(stale, events, 2, &count, &poll) == SCE_KERNEL_ERROR_EBADF && count == 0);
    Require(sceKernelDeleteEqueue(stale) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelAddFileEvent(stale, 0, 0, &payload) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelDeleteFileEvent(stale, 0) == SCE_KERNEL_ERROR_EBADF);

    Require(sceKernelAddUserEvent(fresh, 7) == SCE_OK);
    Require(sceKernelTriggerUserEvent(fresh, 7, &payload) == SCE_OK);
    Require(sceKernelWaitEqueue(fresh, events, 2, &count, &poll) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 7);
    Require(sceKernelDeleteUserEvent(fresh, 7) == SCE_OK);
    Require(sceKernelDeleteEqueue(fresh) == SCE_OK);
}

static void VerifyEqueueDeleteEvent() {
    for (const KernelEqueue bad : {
             static_cast<KernelEqueue>(0),
             static_cast<KernelEqueue>(-1),
             static_cast<KernelEqueue>(0x100000000LL),
             static_cast<KernelEqueue>(INT64_MAX),
         }) {
        Require(EqueueDeleteEvent_nid_postfix(bad, 1, EVFILT_USER) == SCE_KERNEL_ERROR_EBADF);
    }

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "delete-event") == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 42, EVFILT_USER) == SCE_KERNEL_ERROR_ENOENT);

    int payload = 0;
    KernelEvent events[4]{};
    int count = 0;
    const KernelUseconds poll = 0;

    Require(sceKernelAddUserEvent(eq, 42) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 42, &payload) == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 42, EVFILT_TIMER) == SCE_KERNEL_ERROR_ENOENT);
    Require(EqueueDeleteEvent_nid_postfix(eq, 43, EVFILT_USER) == SCE_KERNEL_ERROR_ENOENT);
    Require(EqueueDeleteEvent_nid_postfix(eq, 42, EVFILT_USER) == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 42, EVFILT_USER) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);

    Require(sceKernelAddUserEvent(eq, 55) == SCE_OK);
    Require(sceKernelAddAmprEvent(eq, 55, &payload) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 55, &payload) == SCE_OK);
    Require(EqueueTriggerEvent_nid_postfix(eq, 55, EVFILT_AMPR, reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x77))) == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 55, EVFILT_USER) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_OK);
    Require(count == 1 && sceKernelGetEventId(&events[0]) == 55 && sceKernelGetEventFilter(&events[0]) == EVFILT_AMPR);
    Require(EqueueDeleteEvent_nid_postfix(eq, 55, EVFILT_AMPR) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &poll) == SCE_KERNEL_ERROR_ETIMEDOUT);

    struct DeleteCallbackState {
        int calls = 0;
        KernelEqueue eq = 0;
        uintptr_t ident = 0;
        int16_t filter = 0;
        bool ownerAliveInCallback = false;
        std::weak_ptr<DeleteCallbackState> selfWeak;
    };
    auto state = std::make_shared<DeleteCallbackState>();
    std::weak_ptr<DeleteCallbackState> weakState = state;
    DeleteCallbackState snapshot{};
    snapshot.selfWeak = state;
    KernelEqueueEvent custom{};
    custom.enabled = true;
    custom.event.ident = UINTPTR_MAX;
    custom.event.filter = INT16_MIN;
    custom.event.flags = EV_ADD;
    custom.filter.owner = state;
    custom.filter.data = &snapshot;
    custom.filter.deleteEventFunc = [](KernelEqueue cbEq, KernelEqueueEvent* ev) {
        auto* out = static_cast<DeleteCallbackState*>(ev->filter.data);
        ev->filter.owner.reset();
        out->calls += 1;
        out->eq = cbEq;
        out->ident = ev->event.ident;
        out->filter = ev->event.filter;
        out->ownerAliveInCallback = !out->selfWeak.expired();
    };
    Require(EqueueAddEvent_nid_postfix(eq, custom) == SCE_OK);
    custom.filter.owner.reset();
    state.reset();
    Require(!weakState.expired());

    KernelEqueueEvent zeroBoundary{};
    zeroBoundary.enabled = true;
    zeroBoundary.event.ident = 0;
    zeroBoundary.event.filter = INT16_MAX;
    zeroBoundary.event.flags = EV_ADD;
    Require(EqueueAddEvent_nid_postfix(eq, zeroBoundary) == SCE_OK);

    Require(EqueueDeleteEvent_nid_postfix(eq, UINTPTR_MAX, INT16_MIN) == SCE_OK);
    Require(snapshot.calls == 1 && snapshot.eq == eq && snapshot.ident == UINTPTR_MAX && snapshot.filter == INT16_MIN && snapshot.ownerAliveInCallback);
    Require(weakState.expired());

    Require(EqueueDeleteEvent_nid_postfix(eq, 0, INT16_MAX) == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 0, INT16_MAX) == SCE_KERNEL_ERROR_ENOENT);

    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 42, EVFILT_USER) == SCE_KERNEL_ERROR_EBADF);

    KernelEqueue fresh = 0;
    Require(sceKernelCreateEqueue(&fresh, "delete-event-reused") == SCE_OK);
    Require(fresh != eq);
    Require(static_cast<std::uint32_t>(fresh) == static_cast<std::uint32_t>(eq));
    Require(sceKernelAddUserEvent(fresh, 7) == SCE_OK);
    Require(EqueueDeleteEvent_nid_postfix(eq, 7, EVFILT_USER) == SCE_KERNEL_ERROR_EBADF);
    Require(EqueueDeleteEvent_nid_postfix(fresh, 7, EVFILT_USER) == SCE_OK);
    Require(sceKernelDeleteEqueue(fresh) == SCE_OK);
}

static void VerifyFaultedWaitKeepsEvents() {
    KernelEqueue eq = 0;
    KernelEvent events[2]{};
    int count = -1;
    const KernelUseconds poll = 0;
    Require(sceKernelCreateEqueue(&eq, "faulted wait") == SCE_OK);
    Require(sceKernelAddUserEventEdge(eq, 9) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 9, nullptr) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, events, 2, reinterpret_cast<int*>(1), &poll) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK && count == 1 && sceKernelGetEventId(&events[0]) == 9);
    Require(sceKernelTriggerUserEvent(eq, 9, nullptr) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, reinterpret_cast<KernelEvent*>(1), 2, &count, &poll) == SCE_KERNEL_ERROR_EFAULT && count == 0);
    Require(sceKernelWaitEqueue(eq, events, 2, &count, &poll) == SCE_OK && count == 1 && sceKernelGetEventId(&events[0]) == 9);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyNullResultFaultReportsEvent() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "null result fault") == SCE_OK);
    int payload = 0;
    Require(sceKernelAddUserEventEdge(eq, 9) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 9, &payload) == SCE_OK);
    KernelEvent events[2];
    std::memset(events, 0x5a, sizeof(events));
    const KernelUseconds poll = 0;
    Require(Faults("sceKernelWaitEqueue", [&] { sceKernelWaitEqueue(eq, events, 2, nullptr, &poll); }));
    Require(sceKernelGetEventId(&events[0]) == 9);
    Require(sceKernelGetEventFilter(&events[0]) == EVFILT_USER);
    Require(sceKernelGetEventData(&events[0]) == reinterpret_cast<intptr_t>(&payload));
    Require(sceKernelGetEventUserData(&events[0]) == &payload);
    KernelEvent sentinel;
    std::memset(&sentinel, 0x5a, sizeof(sentinel));
    Require(std::memcmp(&events[1], &sentinel, sizeof(sentinel)) == 0);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
}

static void VerifyCreateNameErrno() {
    const int saved = *__error_nid_postfix();
    struct Case { const char* call; const char* name; int result; int error; };
    const std::string longest(31, 'q');
    const std::string tooLong(32, 'q');
    const std::string longer(40, 'q');
    const Case cases[] = {
        {"empty name", "", SCE_OK, 77},
        {"31-byte name", longest.c_str(), SCE_OK, 77},
        {"32-byte name", tooLong.c_str(), SCE_KERNEL_ERROR_ENAMETOOLONG, 63},
        {"40-byte name", longer.c_str(), SCE_KERNEL_ERROR_ENAMETOOLONG, 63},
        {"null name", nullptr, SCE_KERNEL_ERROR_EINVAL, 77},
        {"unreadable name", reinterpret_cast<const char*>(0x10), SCE_KERNEL_ERROR_EFAULT, 77},
    };
    for (const auto& entry : cases) {
        KernelEqueue eq = 0;
        *__error_nid_postfix() = 77;
        const int result = sceKernelCreateEqueue(&eq, entry.name);
        const int error = *__error_nid_postfix();
        if (result != entry.result || error != entry.error) {
            std::fprintf(stderr, "sceKernelCreateEqueue, %s: result 0x%x errno %d; expected 0x%x errno %d\n", entry.call, static_cast<unsigned>(result), error, static_cast<unsigned>(entry.result), entry.error);
            std::abort();
        }
        Require((eq != 0) == (result == SCE_OK));
        if (eq != 0) Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    }
    *__error_nid_postfix() = saved;
}

int main() {
    VerifyCreateNameErrno();
    VerifyInvalidQueueAttributes();
    VerifyFailedWaitClearsCount();
    VerifyFaultedWaitKeepsEvents();
    VerifyNullResultFaultReportsEvent();
    VerifyStaleHandleRefusedAfterDescriptorReuse();
    VerifyEqueueDeleteEvent();
    VerifyPeriodicTimer();
    VerifyHRTimerDelete();
    VerifyUserEventReportedOncePerWait();
    VerifyBlockingWaitReportsLevelEventOnce();
    VerifyEdgeUserEventReportedOnce();
    VerifyEventWakesEveryWaiter();
    VerifyRepeatedAmprCompletionsAreNotLost();
    VerifyAmprDeleteReportsErrors();
    VerifyAmprDeleteLeavesOtherFilters();
    VerifyUndrainedTriggersStayBounded();
    VerifyAddEventTruncatesPending();
    VerifyReportedEventsMoveBehindWaitingOnes();
    VerifyUserEventsReportInTriggerOrder();
    VerifyNameLengthBoundary();

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "events") == SCE_OK);
    const KernelUseconds timeout = 1000000;
    int payload = 0;
    int count = 0;

    KernelEvent userEvent{};
    Require(sceKernelAddUserEvent(eq, 7) == SCE_OK);
    Require(sceKernelTriggerUserEvent(eq, 7, &payload) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, &userEvent, 1, &count, &timeout) == SCE_OK);
    Require(count == 1);
    Require(sceKernelGetEventId(&userEvent) == 7);
    Require(sceKernelGetEventFilter(&userEvent) == EVFILT_USER);
    Require(sceKernelGetEventData(&userEvent) == reinterpret_cast<intptr_t>(&payload));
    Require(sceKernelGetEventUserData(&userEvent) == &payload);
    Require(sceKernelGetEventFflags(&userEvent) == 0);
    Require(sceKernelDeleteUserEvent(eq, 7) == SCE_OK);

    KernelEvent timerEvent{};
    const KernelTimespec delay{0, 1000000};
    Require(sceKernelAddHRTimerEvent(eq, 9, &delay, &payload) == SCE_OK);
    Require(sceKernelWaitEqueue(eq, &timerEvent, 1, &count, &timeout) == SCE_OK);
    Require(count == 1);
    Require(sceKernelGetEventId(&timerEvent) == 9);
    Require(sceKernelGetEventFilter(&timerEvent) == EVFILT_HRTIMER);
    Require(sceKernelGetEventUserData(&timerEvent) == &payload);
    const KernelTimespec later{60, 0};
    Require(sceKernelAddHRTimerEvent(eq, 16, &later, &payload) == SCE_OK);
    Require(sceKernelDeleteTimerEvent(eq, 16) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelDeleteHRTimerEvent(eq, 16) == SCE_OK);
    Require(sceKernelDeleteHRTimerEvent(eq, 16) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);

    KernelEvent rawEvent{};
    rawEvent.ident = UINTPTR_MAX;
    rawEvent.filter = INT16_MIN;
    rawEvent.fflags = 0x80000001u;
    rawEvent.data = -5;
    Require(sceKernelGetEventId(&rawEvent) == UINTPTR_MAX);
    Require(sceKernelGetEventFilter(&rawEvent) == INT16_MIN);
    Require(sceKernelGetEventFflags(&rawEvent) == static_cast<intptr_t>(0x80000001LL));
    Require(sceKernelGetEventData(&rawEvent) == -5);
    Require(sceKernelGetEventUserData(&rawEvent) == nullptr);
    Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(0x00020001));
    const std::uint32_t wide[][2] = {
        {0x00010000u, 0x80030000u}, {0x00020000u, 0x80040000u}, {0x7fff0001u, 0x00010001u},
        {0x80020005u, 0x00040005u}, {0x8000ffffu, 0x0002ffffu}, {0xffffffffu, 0x8001ffffu},
    };
    for (const auto& [fflags, error] : wide) {
        rawEvent.fflags = fflags;
        Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(error));
    }
    rawEvent.fflags = 0;
    rawEvent.flags = EV_ERROR;
    rawEvent.data = 22;
    Require(sceKernelGetEventError(&rawEvent) == 0);
    rawEvent.data = -1;
    Require(sceKernelGetEventError(&rawEvent) == 0);
    rawEvent.data = 0x80020016;
    Require(sceKernelGetEventError(&rawEvent) == 0);
    rawEvent.fflags = 5;
    rawEvent.data = 0;
    Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(0x80020005));
    rawEvent.data = 22;
    Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(0x80020005));
    rawEvent.flags = 0;
    rawEvent.fflags = 7;
    Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(0x80020007));
    rawEvent.flags = EV_EOF;
    rawEvent.fflags = 3;
    rawEvent.data = 9;
    Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(0x80020003));
    rawEvent.flags = static_cast<std::uint16_t>(~EV_ERROR);
    rawEvent.fflags = 0xFFFF;
    Require(sceKernelGetEventError(&rawEvent) == static_cast<int>(0x8002FFFF));

    Require(RejectsNull(sceKernelGetEventData));
    Require(RejectsNull(sceKernelGetEventError));
    Require(RejectsNull(sceKernelGetEventFflags));
    Require(RejectsNull(sceKernelGetEventFilter));
    Require(RejectsNull(sceKernelGetEventId));
    Require(RejectsNull(sceKernelGetEventUserData));

    KernelEqueue closedEq = 0;
    Require(sceKernelCreateEqueue(&closedEq, "closed") == SCE_OK);
    Require(sceKernelDeleteEqueue(closedEq) == SCE_OK);
    Require(sceKernelAddUserEvent(closedEq, 7) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelAddUserEvent(0, 7) == SCE_KERNEL_ERROR_EBADF);

    KernelEqueue amprEq = 0;
    Require(sceKernelCreateEqueue(&amprEq, "ampr-system") == SCE_OK);
    int amprUdata = 0;
    Require(sceKernelAddAmprSystemEvent(amprEq, 4, &amprUdata) == SCE_OK);
    KernelEvent amprEvents[2]{};
    int amprCount = 0;
    const KernelUseconds amprPoll = 0;
    Require(EqueueTriggerEvent_nid_postfix(amprEq, 4, EVFILT_AMPR, reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x66))) == SCE_OK);
    Require(sceKernelWaitEqueue(amprEq, amprEvents, 2, &amprCount, &amprPoll) == SCE_OK);
    Require(amprCount == 1 && sceKernelGetEventFilter(&amprEvents[0]) == EVFILT_AMPR && sceKernelGetEventId(&amprEvents[0]) == 4 &&
        sceKernelGetEventData(&amprEvents[0]) == 0x66 && sceKernelGetEventUserData(&amprEvents[0]) == &amprUdata);
    Require(sceKernelDeleteEqueue(amprEq) == SCE_OK);
    Require(sceKernelAddAmprSystemEvent(amprEq, 4, &amprUdata) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelAddAmprSystemEvent(0, 4, &amprUdata) == SCE_KERNEL_ERROR_EBADF);
}
