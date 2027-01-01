#include "SceTypes.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr KernelUseconds InnerWait = 1000;

static PthreadSem outer = nullptr;
static PthreadSem inner = nullptr;
static std::atomic<bool> handled{false};
static bool disabledInside = false;
static bool cancelledInside = false;

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

template <typename Condition>
static void Await(Condition condition, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!condition()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void APS5_VABI Handler(int, void*) {
    if (disabledInside) Check(scePthreadSetcancelstate(GUEST_CANCEL_DISABLE, nullptr) == 0, "disabling cancellation in the handler");
    if (cancelledInside) Check(scePthreadSemWait(&inner) == 0, "waiting in the handler");
    else Check(scePthreadSemTimedwait(&inner, InnerWait) == SCE_KERNEL_ERROR_ETIMEDOUT, "the wait of the handler did not time out");
    if (disabledInside) Check(scePthreadSetcancelstate(GUEST_CANCEL_ENABLE, nullptr) == 0, "enabling cancellation in the handler");
    handled.store(true);
}

static void* APS5_VABI Waiter(void*) {
    scePthreadSemWait(&outer);
    Check(false, "nobody posts the semaphore of the thread");
    return nullptr;
}

static void AwaitWait(Pthread thread, PthreadSem semaphore, const char* what) {
    Await([&] {
        std::lock_guard semaphoreLock(semaphore->_mutex);
        std::lock_guard lock(thread->cancelLock);
        return thread->cancelWait == &semaphore->_cv;
    }, what);
}

int main(int argc, char** argv) {
    Check(argc == 2, "arguments: enabled, disabled or cancelled_inside");
    cancelledInside = std::string_view(argv[1]) == "cancelled_inside";
    disabledInside = cancelledInside || std::string_view(argv[1]) == "disabled";
    Check(scePthreadSemInit(&outer, 0, 0, nullptr) == 0 && scePthreadSemInit(&inner, 0, 0, nullptr) == 0, "creating the semaphores");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "installing the handler");
    Pthread thread = nullptr;
    Check(scePthreadCreate(&thread, nullptr, Waiter, nullptr, "waiter") == 0, "creating the thread");
    AwaitWait(thread, outer, "the thread did not wait");
    Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raising");
    if (cancelledInside) {
        AwaitWait(thread, inner, "the handler did not wait");
        Check(scePthreadCancel(thread) == 0, "cancelling during the wait of the handler");
        Check(scePthreadSemPost(&inner) == 0, "posting the semaphore of the handler");
    }
    Await([] { return handled.load(); }, "the handler did not end");
    if (!cancelledInside) Check(scePthreadCancel(thread) == 0, "cancelling");
    Await([&] { return thread->_finished.load(); }, cancelledInside ? "a cancel during the wait of a handler does not reach the wait around it" : "a wait cannot be cancelled after a handler waited inside it");
    void* result = nullptr;
    Check(scePthreadJoin(thread, &result) == 0 && result == GUEST_CANCELED, "the result of the cancelled thread");
}
