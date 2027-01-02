#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr auto Settle = std::chrono::milliseconds(100);

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

enum class WaitKind {
    Sema,
    EventFlag,
    SyncOnAddress,
    RwReader,
    RwWriter,
};

struct Worker {
    Pthread thread = nullptr;
    WaitKind kind = WaitKind::Sema;
    KernelSema sema = nullptr;
    int need = 1;
    KernelEventFlag flag = nullptr;
    std::uint64_t bitPattern = 1;
    std::uint32_t waitMode = 2;
    std::uint64_t* address = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> woke{false};
};

static std::atomic<bool> handlerEntered{false};
static std::atomic<bool> handlerMayExit{false};
static std::uint64_t syncWord = 0;

static constexpr int UmtxRwRdlock = 12;
static constexpr int UmtxRwWrlock = 13;
static constexpr int UmtxRwUnlock = 14;

struct Urwlock {
    std::uint32_t state;
    std::uint32_t flags;
    std::uint32_t blockedReaders;
    std::uint32_t blockedWriters;
    std::uint32_t spare[4];
};

static Urwlock rwlock{};

static void RwlockOp(int operation) {
    Check(_umtx_op_nid_postfix(&rwlock, operation, 0, nullptr, nullptr) == 0, "rwlock operation");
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
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

static void* APS5_VABI Waiter(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    if (worker.kind == WaitKind::Sema) {
        Check(sceKernelWaitSema(worker.sema, worker.need, nullptr) == 0, "semaphore wait");
    } else if (worker.kind == WaitKind::EventFlag) {
        Check(sceKernelWaitEventFlag(worker.flag, worker.bitPattern, worker.waitMode, nullptr, nullptr) == 0, "event flag wait");
    } else if (worker.kind == WaitKind::RwReader || worker.kind == WaitKind::RwWriter) {
        RwlockOp(worker.kind == WaitKind::RwReader ? UmtxRwRdlock : UmtxRwWrlock);
        RwlockOp(UmtxRwUnlock);
    } else {
        const int result = sceKernelSyncOnAddressWait(worker.address, 0, nullptr, nullptr);
        Check(result == 0 || result == SCE_KERNEL_ERROR_EAGAIN, "sync-on-address wait");
    }
    worker.woke.store(true);
    return nullptr;
}

static void Start(Worker& worker) {
    Check(scePthreadCreate(&worker.thread, nullptr, Waiter, &worker, "waiter") == 0, "create");
    Await(worker.started, "the waiter did not start");
}

static void EnterHandler(Worker& worker) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "the handler did not run in the wait");
    Check(!worker.woke.load(), "the wait ended before the handler ran");
}

static void ExitFromHandler(Worker& worker) {
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!worker.thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "the thread did not exit from the handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void Join(Worker& worker) { Check(scePthreadJoin(worker.thread, nullptr) == 0, "join"); }

static void StartRwlockWaiter(Worker& worker, WaitKind kind, std::uint32_t count = 1) {
    worker.kind = kind;
    Start(worker);
    std::atomic_ref<std::uint32_t> blocked(kind == WaitKind::RwWriter ? rwlock.blockedWriters : rwlock.blockedReaders);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (blocked.load() != count) {
        Check(std::chrono::steady_clock::now() < deadline, "the thread did not wait for the rwlock");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void RwlockWriterExit() {
    Worker exiting, reader;
    RwlockOp(UmtxRwRdlock);
    StartRwlockWaiter(exiting, WaitKind::RwWriter);
    StartRwlockWaiter(reader, WaitKind::RwReader);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Await(reader.woke, "a reader kept waiting behind the exited writer");
    Join(reader);
    Join(exiting);
    RwlockOp(UmtxRwUnlock);
    Check(rwlock.state == 0 && rwlock.blockedWriters == 0 && rwlock.blockedReaders == 0, "rwlock not idle");
}

static void RwlockWokenWriterExit() {
    Worker exiting, writer;
    RwlockOp(UmtxRwRdlock);
    StartRwlockWaiter(exiting, WaitKind::RwWriter);
    StartRwlockWaiter(writer, WaitKind::RwWriter, 2);
    EnterHandler(exiting);
    RwlockOp(UmtxRwUnlock);
    ExitFromHandler(exiting);
    Await(writer.woke, "the wake did not pass to the remaining writer");
    Join(writer);
    Join(exiting);
    Check(rwlock.state == 0 && rwlock.blockedWriters == 0, "the exited writer still counts as waiting");
}

static void RwlockReaderExit() {
    Worker exiting;
    RwlockOp(UmtxRwWrlock);
    StartRwlockWaiter(exiting, WaitKind::RwReader);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    Check(rwlock.blockedReaders == 0, "the exited reader still counts as waiting");
    RwlockOp(UmtxRwUnlock);
}

static void SemaQueued() {
    KernelSema sem = nullptr;
    Check(sceKernelCreateSema(&sem, "sema", 0, 0, 1, nullptr) == 0, "create semaphore");
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::Sema;
    exiting.sema = waiting.sema = sem;
    Start(exiting);
    Start(waiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Check(sceKernelSignalSema(sem, 1) == 0, "signal semaphore");
    Await(waiting.woke, "the semaphore signal did not reach the live waiter");
    Join(waiting);
    Join(exiting);
    Check(sceKernelDeleteSema(sem) == 0, "delete semaphore");
}

static void EventFlagQueued() {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::EventFlag;
    exiting.flag = waiting.flag = flag;
    Start(exiting);
    Start(waiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Check(sceKernelSetEventFlag(flag, 1) == 0, "set event flag");
    Await(waiting.woke, "the event flag set did not reach the live waiter");
    Join(waiting);
    Join(exiting);
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

extern "C" std::size_t APS5_Test_GetAddressWaiterCount(void* address);

static void AwaitAddressWaiters(std::size_t expected) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (APS5_Test_GetAddressWaiterCount(&syncWord) != expected) {
        Check(std::chrono::steady_clock::now() < deadline, "the thread did not wait on the address");
        std::this_thread::yield();
    }
}

static void SyncOnAddressQueued() {
    syncWord = 0;
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::SyncOnAddress;
    exiting.address = waiting.address = &syncWord;
    Start(exiting);
    Start(waiting);
    AwaitAddressWaiters(2);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    std::atomic_ref<std::uint64_t>(syncWord).store(1);
    Check(sceKernelSyncOnAddressWake(&syncWord, 1) == 1, "wake sync-on-address");
    Await(waiting.woke, "the sync-on-address wake did not reach the live waiter");
    Join(waiting);
    Join(exiting);
}

static void SemaSignaled() {
    KernelSema sem = nullptr;
    Check(sceKernelCreateSema(&sem, "sema", 0, 0, 1, nullptr) == 0, "create semaphore");
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::Sema;
    exiting.sema = waiting.sema = sem;
    Start(exiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Check(sceKernelSignalSema(sem, 1) == 0, "signal semaphore");
    Start(waiting);
    std::this_thread::sleep_for(Settle);
    ExitFromHandler(exiting);
    Await(waiting.woke, "the signal taken by the exiting waiter was lost");
    Join(waiting);
    Join(exiting);
    Check(sceKernelDeleteSema(sem) == 0, "delete semaphore");
}

extern "C" int APS5_Test_GetEventFlagWaiterCount(KernelEventFlag handle);

static void AwaitFlagWaiters(KernelEventFlag flag, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (APS5_Test_GetEventFlagWaiterCount(flag) != expected) {
        Check(std::chrono::steady_clock::now() < deadline, "the thread did not wait for the event flag");
        std::this_thread::yield();
    }
}

static void CheckEventFlagHandoff(bool partialClear) {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::EventFlag;
    exiting.flag = waiting.flag = flag;
    exiting.waitMode = waiting.waitMode = 0x22;
    Start(exiting);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(exiting);
    Check(sceKernelSetEventFlag(flag, 1) == 0, "set event flag");
    if (partialClear) Check(sceKernelClearEventFlag(flag, 1) == 0, "keep the granted bit");
    Start(waiting);
    AwaitFlagWaiters(flag, 2);
    ExitFromHandler(exiting);
    Await(waiting.woke, "the event flag bits taken by the exiting waiter were lost");
    Join(waiting);
    Join(exiting);
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void EventFlagSignaled() {
    CheckEventFlagHandoff(false);
    CheckEventFlagHandoff(true);
}

static void SemaHeadExitWakesNext() {
    KernelSema sem = nullptr;
    Check(sceKernelCreateSema(&sem, "sema", 0, 0, 2, nullptr) == 0, "create semaphore");
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::Sema;
    exiting.sema = waiting.sema = sem;
    exiting.need = 2;
    waiting.need = 1;
    Start(exiting);
    Start(waiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Check(sceKernelSignalSema(sem, 1) == 0, "signal semaphore");
    ExitFromHandler(exiting);
    Await(waiting.woke, "the token behind an exited head waiter was not handed on");
    Join(waiting);
    Join(exiting);
    Check(sceKernelDeleteSema(sem) == 0, "delete semaphore");
}

static void SemaCanceled() {
    KernelSema sem = nullptr;
    Check(sceKernelCreateSema(&sem, "sema", 0, 0, 2, nullptr) == 0, "create semaphore");
    Worker exiting;
    exiting.kind = WaitKind::Sema;
    exiting.sema = sem;
    Start(exiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Check(sceKernelSignalSema(sem, 1) == 0, "signal semaphore");
    Check(sceKernelCancelSema(sem, 1, nullptr) == 0, "cancel semaphore");
    ExitFromHandler(exiting);
    Join(exiting);
    Check(sceKernelPollSema(sem, 2) == SCE_KERNEL_ERROR_EBUSY, "a canceled semaphore gained a grant from the old waiter");
    Check(sceKernelPollSema(sem, 1) == 0, "the replacement count is available");
    Check(sceKernelDeleteSema(sem) == 0, "delete semaphore");
}

static void EventFlagCanceled() {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting;
    exiting.kind = WaitKind::EventFlag;
    exiting.flag = flag;
    exiting.waitMode = 0x22;
    Start(exiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Check(sceKernelSetEventFlag(flag, 1) == 0, "set event flag");
    Check(sceKernelCancelEventFlag(flag, 0, nullptr) == 0, "cancel event flag");
    ExitFromHandler(exiting);
    Join(exiting);
    std::uint64_t remaining = 0;
    Check(sceKernelPollEventFlag(flag, 1, 2, &remaining) == SCE_KERNEL_ERROR_EBUSY, "a canceled event flag regained bits from the old waiter");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void EventFlagClearedBeforeGrant() {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::EventFlag;
    exiting.flag = waiting.flag = flag;
    exiting.waitMode = waiting.waitMode = 0x22;
    Start(exiting);
    Start(waiting);
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Check(sceKernelClearEventFlag(flag, 0) == 0, "clear event flag before the grant");
    Check(sceKernelSetEventFlag(flag, 1) == 0, "set event flag");
    ExitFromHandler(exiting);
    Await(waiting.woke, "a clear before the grant took the handoff of the event flag bits");
    Join(waiting);
    Join(exiting);
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void CheckEventFlagClear(std::uint32_t mode, std::uint64_t pattern, std::uint64_t mask, std::uint64_t expected) {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting;
    exiting.kind = WaitKind::EventFlag;
    exiting.flag = flag;
    exiting.waitMode = mode;
    Start(exiting);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(exiting);
    Check(sceKernelSetEventFlag(flag, pattern) == 0, "set event flag");
    Check(sceKernelClearEventFlag(flag, mask) == 0, "clear event flag");
    ExitFromHandler(exiting);
    Join(exiting);
    std::uint64_t remaining = 0;
    const auto result = sceKernelPollEventFlag(flag, pattern, 2, &remaining);
    Check(result == (expected ? 0 : SCE_KERNEL_ERROR_EBUSY) && remaining == expected, "unexpected bits after a clear");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void EventFlagCleared() {
    CheckEventFlagClear(0x22, 1, 0, 0);
    CheckEventFlagClear(0x12, 3, 2, 2);
    CheckEventFlagClear(0x22, 1, UINT64_MAX, 1);
}

static void CheckEventFlagPollConsume(std::uint64_t waitBits, std::uint32_t waitMode, std::uint64_t grantBits, std::uint64_t resetBits, std::uint64_t pollBits, std::uint32_t pollMode, std::uint64_t expected) {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting;
    exiting.kind = WaitKind::EventFlag;
    exiting.flag = flag;
    exiting.bitPattern = waitBits;
    exiting.waitMode = waitMode;
    Start(exiting);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(exiting);
    Check(sceKernelSetEventFlag(flag, grantBits) == 0, "set event flag");
    Check(sceKernelSetEventFlag(flag, resetBits) == 0, "set event flag again");
    std::uint64_t polled = 0;
    Check(sceKernelPollEventFlag(flag, pollBits, pollMode, &polled) == 0 && polled == resetBits, "poll event flag");
    ExitFromHandler(exiting);
    Join(exiting);
    std::uint64_t remaining = 0;
    const auto result = sceKernelPollEventFlag(flag, grantBits | resetBits, 2, &remaining);
    Check(result == (expected ? 0 : SCE_KERNEL_ERROR_EBUSY) && remaining == expected, "unexpected bits after a consuming poll");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void CheckEventFlagConsumeFault(bool fastWait) {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting;
    exiting.kind = WaitKind::EventFlag;
    exiting.flag = flag;
    exiting.bitPattern = 2;
    exiting.waitMode = 0x22;
    Start(exiting);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(exiting);
    Check(sceKernelSetEventFlag(flag, 2) == 0, "set event flag");
    Check(sceKernelSetEventFlag(flag, 1) == 0, "set event flag again");
    auto* badResult = reinterpret_cast<std::uint64_t*>(0x10);
    const int consumeResult = fastWait
        ? sceKernelWaitEventFlag(flag, 1, 0x12, badResult, nullptr)
        : sceKernelPollEventFlag(flag, 1, 0x12, badResult);
    Check(consumeResult == SCE_KERNEL_ERROR_EFAULT, "consume with unwritable result did not fail");
    ExitFromHandler(exiting);
    Join(exiting);
    std::uint64_t remaining = 0;
    Check(sceKernelPollEventFlag(flag, 3, 2, &remaining) == 0 && remaining == 3, "failed consume masked exiting grant");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void PauseAnotherInHandler(Worker& worker) {
    handlerEntered.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise on second waiter");
    Await(handlerEntered, "second handler did not run in the wait");
    Check(!worker.woke.load(), "second wait ended before its handler ran");
}

static void CheckEventFlagMultipleGrantsMaskedByPoll() {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker first, second;
    first.kind = second.kind = WaitKind::EventFlag;
    first.flag = second.flag = flag;
    first.bitPattern = 3;
    first.waitMode = 0x21;
    second.bitPattern = 5;
    second.waitMode = 0x21;
    Start(first);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(first);
    Check(sceKernelSetEventFlag(flag, 3) == 0, "set event flag for first waiter");
    Start(second);
    AwaitFlagWaiters(flag, 2);
    PauseAnotherInHandler(second);
    Check(sceKernelSetEventFlag(flag, 5) == 0, "set event flag for second waiter");
    Check(sceKernelSetEventFlag(flag, 1) == 0, "set shared event bit");
    std::uint64_t polled = 0;
    Check(sceKernelPollEventFlag(flag, 1, 0x22, &polled) == 0 && polled == 1, "poll shared event bit");
    handlerMayExit.store(true);
    Join(second);
    Join(first);
    std::uint64_t remaining = 0;
    Check(sceKernelPollEventFlag(flag, 7, 2, &remaining) == 0 && remaining == 6, "unexpected bits after masking multiple grants");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void EventFlagConsumedByPoll() {
    CheckEventFlagPollConsume(3, 0x11, 3, 1, 1, 0x12, 0);
    CheckEventFlagPollConsume(3, 0x21, 3, 1, 1, 0x12, 0);
    CheckEventFlagPollConsume(3, 0x11, 3, 1, 1, 0x22, 2);
    CheckEventFlagPollConsume(3, 0x21, 3, 1, 1, 0x22, 2);
    CheckEventFlagPollConsume(1, 0x22, 1, 1, 1, 0x22, 0);
    CheckEventFlagPollConsume(3, 0x21, 3, 1, 3, 0x22, 0);
    CheckEventFlagPollConsume(1, 0x22, 1, 2, 2, 0x02, 3);
    CheckEventFlagConsumeFault(false);
    CheckEventFlagMultipleGrantsMaskedByPoll();
}

static void CheckEventFlagFastWaitConsume(std::uint64_t waitBits, std::uint32_t waitMode, std::uint64_t grantBits, std::uint64_t resetBits, std::uint64_t consumerBits, std::uint32_t consumerMode, std::uint64_t expected) {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker exiting;
    exiting.kind = WaitKind::EventFlag;
    exiting.flag = flag;
    exiting.bitPattern = waitBits;
    exiting.waitMode = waitMode;
    Start(exiting);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(exiting);
    Check(sceKernelSetEventFlag(flag, grantBits) == 0, "set event flag");
    Check(sceKernelSetEventFlag(flag, resetBits) == 0, "set event flag again");
    std::uint64_t received = 0;
    Check(sceKernelWaitEventFlag(flag, consumerBits, consumerMode, &received, nullptr) == 0 && received == resetBits, "fast wait event flag");
    ExitFromHandler(exiting);
    Join(exiting);
    std::uint64_t remaining = 0;
    const auto result = sceKernelPollEventFlag(flag, grantBits | resetBits, 2, &remaining);
    Check(result == (expected ? 0 : SCE_KERNEL_ERROR_EBUSY) && remaining == expected, "unexpected bits after a fast consuming wait");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void CheckEventFlagQueuedDualExitPreservesBits() {
    KernelEventFlag flag = nullptr;
    Check(sceKernelCreateEventFlag(&flag, "flag", 0x20, 0, nullptr) == 0, "create event flag");
    Worker first, second, third;
    first.kind = second.kind = third.kind = WaitKind::EventFlag;
    first.flag = second.flag = third.flag = flag;
    first.bitPattern = 1;
    first.waitMode = 0x22;
    second.bitPattern = 2;
    second.waitMode = 0x12;
    third.bitPattern = 1;
    third.waitMode = 0x22;
    Start(first);
    AwaitFlagWaiters(flag, 1);
    EnterHandler(first);
    Start(second);
    AwaitFlagWaiters(flag, 2);
    PauseAnotherInHandler(second);
    Check(sceKernelSetEventFlag(flag, 3) == 0, "set event flag for queued waiters");
    Start(third);
    AwaitFlagWaiters(flag, 3);
    handlerMayExit.store(true);
    Await(third.woke, "queued grant lost an earlier exiting waiter's bit");
    Join(third);
    Join(second);
    Join(first);
    std::uint64_t remaining = 0;
    Check(sceKernelPollEventFlag(flag, 2, 2, &remaining) == 0 && remaining == 2, "second exiting waiter lost its bit");
    Check(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

static void EventFlagConsumedByWait() {
    CheckEventFlagFastWaitConsume(3, 0x11, 3, 1, 1, 0x12, 0);
    CheckEventFlagFastWaitConsume(3, 0x21, 3, 1, 1, 0x12, 0);
    CheckEventFlagFastWaitConsume(3, 0x11, 3, 1, 1, 0x22, 2);
    CheckEventFlagFastWaitConsume(3, 0x21, 3, 1, 1, 0x22, 2);
    CheckEventFlagFastWaitConsume(3, 0x21, 3, 1, 3, 0x22, 0);
    CheckEventFlagFastWaitConsume(1, 0x22, 1, 2, 2, 0x02, 3);
    CheckEventFlagConsumeFault(true);
    CheckEventFlagQueuedDualExitPreservesBits();
}

static void SyncOnAddressWoken() {
    syncWord = 0;
    Worker exiting, waiting;
    exiting.kind = waiting.kind = WaitKind::SyncOnAddress;
    exiting.address = waiting.address = &syncWord;
    Start(exiting);
    AwaitAddressWaiters(1);
    EnterHandler(exiting);
    Start(waiting);
    AwaitAddressWaiters(2);
    Check(sceKernelSyncOnAddressWake(&syncWord, 1) == 1, "wake sync-on-address");
    ExitFromHandler(exiting);
    Await(waiting.woke, "the wake taken by the exiting waiter was lost");
    Join(waiting);
    Join(exiting);
}

static void SyncOnAddressLateWaiter(int wakeCount) {
    syncWord = 0;
    Worker exiting, waiting, late;
    exiting.kind = waiting.kind = late.kind = WaitKind::SyncOnAddress;
    exiting.address = waiting.address = late.address = &syncWord;
    Start(exiting);
    AwaitAddressWaiters(1);
    EnterHandler(exiting);
    Start(waiting);
    AwaitAddressWaiters(2);
    Check(sceKernelSyncOnAddressWake(&syncWord, wakeCount) == wakeCount, "wake original waiters");
    Start(late);
    AwaitAddressWaiters(3 - wakeCount);
    if (wakeCount == 1) Check(sceKernelSyncOnAddressWake(&syncWord, 1) == 1, "wake second original waiter");
    Await(waiting.woke, "the original waiter did not wake");
    Join(waiting);
    ExitFromHandler(exiting);
    Join(exiting);
    Check(sceKernelSyncOnAddressWake(&syncWord, 1) == 1, "an earlier wake reached a late waiter");
    Join(late);
}

int main(int argc, char** argv) {
    Check(argc == 2, "one case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install the handler");
    const std::string_view name = argv[1];
    if (name == "sema_queued") SemaQueued();
    else if (name == "evf_queued") EventFlagQueued();
    else if (name == "rw_writer") RwlockWriterExit();
    else if (name == "rw_woken_writer") RwlockWokenWriterExit();
    else if (name == "rw_reader") RwlockReaderExit();
    else if (name == "sync_queued") SyncOnAddressQueued();
    else if (name == "sema_signaled") SemaSignaled();
    else if (name == "sema_head_exit") SemaHeadExitWakesNext();
    else if (name == "sema_canceled") SemaCanceled();
    else if (name == "evf_canceled") EventFlagCanceled();
    else if (name == "evf_cleared_before_grant") EventFlagClearedBeforeGrant();
    else if (name == "evf_cleared") EventFlagCleared();
    else if (name == "evf_consumed_by_poll") EventFlagConsumedByPoll();
    else if (name == "evf_consumed_by_wait") EventFlagConsumedByWait();
    else if (name == "evf_signaled") EventFlagSignaled();
    else if (name == "sync_woken") SyncOnAddressWoken();
    else if (name == "sync_late") SyncOnAddressLateWaiter(1);
    else if (name == "sync_late_after_wake_all") SyncOnAddressLateWaiter(2);
    else Check(false, "a known case name");
    return 0;
}
