#include "SceTypes.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

extern "C" void GuestSocketWaitEnteredForTests_nid_no_patch(void (*hook)());

static constexpr int SigUsr1 = 30;
static constexpr auto Limit = std::chrono::seconds(5);

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Worker {
    Pthread thread = nullptr;
    std::atomic<bool> started{false};
};

static std::atomic<bool> handlerEntered{false};
static std::atomic<bool> handlerMayExit{false};
static std::atomic<bool> waitEntered{false};

static void WaitEntered() {
    waitEntered.store(true);
}

static void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) scePthreadYield();
    scePthreadExit(nullptr);
}

static KernelEqueue equeue = 0;
static int outerKqueue = -1;
static constexpr std::uint32_t NoteTrigger = 0x01000000;

static void* APS5_VABI EqueueWaiter(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    KernelEvent events[2]{};
    int count = 0;
    worker.started.store(true);
    sceKernelWaitEqueue(equeue, events, 2, &count, nullptr);
    return nullptr;
}

static void* APS5_VABI KqueueWaiter(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    KernelEvent events[2]{};
    worker.started.store(true);
    kevent_nid_postfix(outerKqueue, nullptr, 0, events, 2, nullptr);
    return nullptr;
}

static void TestNestedKqueueExit() {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    waitEntered.store(false);

    int pipes[2]{};
    Check(pipe_nid_postfix(pipes) == 0, "create nested pipe");
    const int inner = kqueue_nid_postfix();
    outerKqueue = kqueue_nid_postfix();
    Check(inner >= 0 && outerKqueue >= 0, "create nested kqueues");

    KernelEvent changes[2]{};
    changes[0].ident = static_cast<std::uintptr_t>(pipes[0]);
    changes[0].filter = EVFILT_READ;
    changes[0].flags = EV_ADD;
    changes[1].ident = 11;
    changes[1].filter = EVFILT_USER;
    changes[1].flags = EV_ADD;
    Check(kevent_nid_postfix(inner, changes, 2, nullptr, 0, nullptr) == 0, "register inner events");

    KernelEvent watch{};
    watch.ident = static_cast<std::uintptr_t>(inner);
    watch.filter = EVFILT_READ;
    watch.flags = EV_ADD;
    Check(kevent_nid_postfix(outerKqueue, &watch, 1, nullptr, 0, nullptr) == 0, "watch inner kqueue");

    GuestSocketWaitEnteredForTests_nid_no_patch(&WaitEntered);
    Worker worker;
    Check(scePthreadCreate(&worker.thread, nullptr, KqueueWaiter, &worker, "kqueue waiter") == 0, "create nested waiter");
    Await(worker.started, "the nested waiter did not start");
    Await(waitEntered, "the nested waiter did not enter the poll wait");
    GuestSocketWaitEnteredForTests_nid_no_patch(nullptr);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise in nested wait");
    Await(handlerEntered, "the handler did not run in the nested kqueue wait");
    handlerMayExit.store(true);
    Check(scePthreadJoin(worker.thread, nullptr) == 0, "join nested waiter");

    KernelEvent trigger{};
    trigger.ident = 11;
    trigger.filter = EVFILT_USER;
    trigger.fflags = NoteTrigger;
    Check(kevent_nid_postfix(inner, &trigger, 1, nullptr, 0, nullptr) == 0, "trigger inner user event");

    KernelEvent events[2]{};
    const KernelTimespec zero{0, 0};
    Check(kevent_nid_postfix(outerKqueue, nullptr, 0, events, 2, &zero) == 1 &&
        events[0].ident == static_cast<std::uintptr_t>(inner) &&
        events[0].filter == EVFILT_READ &&
        events[0].data == 1, "outer kqueue lost the inner readiness after waiter exited");
    Check(kevent_nid_postfix(inner, nullptr, 0, events, 2, &zero) == 1 &&
        events[0].ident == 11 &&
        events[0].filter == EVFILT_USER, "inner kqueue lost its user event after waiter exited");

    Check(close_nid_postfix(outerKqueue) == 0, "close outer kqueue");
    outerKqueue = -1;
    Check(close_nid_postfix(inner) == 0, "close inner kqueue");
    Check(close_nid_postfix(pipes[0]) == 0 && close_nid_postfix(pipes[1]) == 0, "close nested pipe");
}

int main() {
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install handler");
    int pipes[2]{};
    Check(pipe_nid_postfix(pipes) == 0, "create pipe");
    Check(sceKernelCreateEqueue(&equeue, "exit waiter") == 0, "create equeue");
    Check(sceKernelAddReadEvent(equeue, pipes[0], 1, nullptr) == 0, "add read event");
    Check(sceKernelAddUserEvent(equeue, 7) == 0, "add user event");
    GuestSocketWaitEnteredForTests_nid_no_patch(&WaitEntered);
    Worker worker;
    Check(scePthreadCreate(&worker.thread, nullptr, EqueueWaiter, &worker, "equeue waiter") == 0, "create waiter");
    Await(worker.started, "the waiter did not start");
    Await(waitEntered, "the waiter did not enter the poll wait");
    GuestSocketWaitEnteredForTests_nid_no_patch(nullptr);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "the handler did not run in the equeue wait");
    handlerMayExit.store(true);
    Check(scePthreadJoin(worker.thread, nullptr) == 0, "join waiter");
    Check(sceKernelTriggerUserEvent(equeue, 7, nullptr) == 0, "trigger user event after the waiter exited");
    KernelEvent events[2]{};
    int count = 0;
    KernelUseconds timeout = 0;
    Check(sceKernelWaitEqueue(equeue, events, 2, &count, &timeout) == 0 && count == 1 && sceKernelGetEventId(&events[0]) == 7, "the queued user event was lost");
    Check(sceKernelDeleteEqueue(equeue) == 0, "delete equeue");
    Check(close_nid_postfix(pipes[0]) == 0 && close_nid_postfix(pipes[1]) == 0, "close pipe");
    TestNestedKqueueExit();
    Check(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    return 0;
}
