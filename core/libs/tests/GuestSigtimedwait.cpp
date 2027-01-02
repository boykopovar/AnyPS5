#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <csetjmp>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

struct GuestSiginfo {
    std::int32_t signo;
    std::int32_t error;
    std::int32_t code;
    std::int32_t pid;
    std::uint32_t uid;
    std::int32_t status;
    std::uintptr_t address;
    std::int32_t value;
    std::int32_t valueTail;
    std::int64_t band;
    std::int32_t spare[7];
    std::int32_t tail;
};
using Handler = void (APS5_VABI *)(int);
extern "C" unsigned int APS5_VABI GuestAlarm_nid_no_patch(unsigned int);
volatile int received = 0;
void APS5_VABI Callback(int value) { received = value; }
static void Require(bool value) { if (!value) std::abort(); }
static void RequireUntouched(const GuestSiginfo& info) {
    const GuestSiginfo empty{};
    Require(std::memcmp(&info, &empty, sizeof(info)) == 0);
}
struct Sender {
    Pthread target = nullptr;
    int guest = 0;
    int result = -1;
};
static void* APS5_VABI Send(void* arg) {
    auto& sender = *static_cast<Sender*>(arg);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sender.result = pthread_kill_nid_postfix(sender.target, sender.guest);
    return nullptr;
}
static void* APS5_VABI SendWithoutDelay(void* arg) {
    auto& sender = *static_cast<Sender*>(arg);
    sender.result = pthread_kill_nid_postfix(sender.target, sender.guest);
    return nullptr;
}
static Pthread StartSender(Sender& sender) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Send, &sender, nullptr) == 0);
    return thread;
}
static Pthread StartSenderWithoutDelay(Sender& sender) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SendWithoutDelay, &sender, nullptr) == 0);
    return thread;
}
static void JoinSender(Pthread thread, const Sender& sender) {
    Require(scePthreadJoin(thread, nullptr) == 0 && sender.result == 0);
}
struct TimeoutSender {
    Pthread target;
    std::atomic<bool> finished{false};
};
static void* APS5_VABI SendUnrelatedUntilTimeout(void* arg) {
    auto& sender = *static_cast<TimeoutSender*>(arg);
    for (int round = 0; round < 80 && !sender.finished.load(); ++round) {
        Require(pthread_kill_nid_postfix(sender.target, 2) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    if (!sender.finished.load()) Require(pthread_kill_nid_postfix(sender.target, 13) == 0);
    return nullptr;
}
static void CheckTimeoutWithUnrelatedSignals() {
    const GuestSignalSet blocked{{(1u << 1) | (1u << 12), 0, 0, 0}};
    const GuestSignalSet pipe{{1u << 12, 0, 0, 0}};
    const GuestSignalSet interrupt{{1u << 1, 0, 0, 0}};
    const KernelTimespec timeout{0, 200000000};
    const KernelTimespec poll{0, 0};
    GuestSignalSet previous{};
    Require(_sigprocmask_nid_postfix(1, &blocked, &previous) == 0);
    TimeoutSender sender{scePthreadSelf()};
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SendUnrelatedUntilTimeout, &sender, nullptr) == 0);
    GuestSiginfo info{};
    const auto begin = std::chrono::steady_clock::now();
    const int result = sigtimedwait_nid_postfix(&pipe, &info, &timeout);
    const int error = *__error_nid_postfix();
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    sender.finished.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(result == -1 && error == 35);
    Require(elapsed >= std::chrono::milliseconds(200));
    RequireUntouched(info);
    Require(sigtimedwait_nid_postfix(&interrupt, nullptr, &poll) == 2);
    Require(sigtimedwait_nid_postfix(&pipe, nullptr, &poll) == -1 && *__error_nid_postfix() == 35);
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
}
constexpr int RoundCount = 300;
struct RoundSender {
    Pthread target = nullptr;
    std::atomic<int> go{0};
    std::atomic<int> sent{0};
};
static void* APS5_VABI SendTwoCodes(void* arg) {
    auto& sender = *static_cast<RoundSender*>(arg);
    for (int round = 1; round <= RoundCount; ++round) {
        while (sender.go.load() != round) std::this_thread::yield();
        Require(kill_nid_postfix(getpid_nid_postfix(), 2) == 0);
        Require(pthread_kill_nid_postfix(sender.target, 2) == 0);
        sender.sent.store(round);
    }
    return nullptr;
}
static void CheckReportedCodeBelongsToConsumedSignal() {
    const GuestSignalSet interrupt{{1u << 1, 0, 0, 0}};
    const KernelTimespec patience{5, 0};
    const KernelTimespec poll{0, 0};
    GuestSignalSet previous{};
    Require(_sigprocmask_nid_postfix(1, &interrupt, &previous) == 0);
    RoundSender sender;
    sender.target = scePthreadSelf();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SendTwoCodes, &sender, nullptr) == 0);
    for (int round = 1; round <= RoundCount; ++round) {
        GuestSiginfo first{};
        GuestSiginfo second{};
        sender.go.store(round);
        Require(sigtimedwait_nid_postfix(&interrupt, &first, &patience) == 2);
        while (sender.sent.load() != round) std::this_thread::yield();
        const bool twice = sigtimedwait_nid_postfix(&interrupt, &second, &poll) == 2;
        Require(twice && first.code != second.code && (first.code == 0x10007 || first.code == 0x10001));
    }
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
}
static std::atomic<int> queuedHandlerRuns{0};
static void APS5_VABI CountQueuedRun(int) { queuedHandlerRuns.fetch_add(1); }
static void CheckEverySendIsQueued() {
    const GuestSignalSet third{{1u << 29, 0, 0, 0}};
    const KernelTimespec poll{0, 0};
    GuestSignalSet previous{};
    GuestSiginfo info{};
    Require(_sigprocmask_nid_postfix(1, &third, &previous) == 0);
    for (int index = 0; index < 5; ++index) Require(kill_nid_postfix(getpid_nid_postfix(), 30) == 0);
    for (int index = 0; index < 5; ++index) Require(sigtimedwait_nid_postfix(&third, &info, &poll) == 30 && info.code == 0x10001);
    Require(sigtimedwait_nid_postfix(&third, &info, &poll) == -1);
    Require(kill_nid_postfix(getpid_nid_postfix(), 30) == 0);
    Require(pthread_kill_nid_postfix(scePthreadSelf(), 30) == 0);
    Require(kill_nid_postfix(getpid_nid_postfix(), 30) == 0);
    Require(sigtimedwait_nid_postfix(&third, &info, &poll) == 30 && info.code == 0x10007);
    Require(sigtimedwait_nid_postfix(&third, &info, &poll) == 30 && info.code == 0x10001);
    Require(sigtimedwait_nid_postfix(&third, &info, &poll) == 30 && info.code == 0x10001);
    Require(sigtimedwait_nid_postfix(&third, &info, &poll) == -1);
    queuedHandlerRuns.store(0);
    signal_nid_postfix(30, CountQueuedRun);
    for (int index = 0; index < 3; ++index) Require(kill_nid_postfix(getpid_nid_postfix(), 30) == 0);
    Require(queuedHandlerRuns.load() == 0);
    Require(_sigprocmask_nid_postfix(2, &third, nullptr) == 0);
    Require(queuedHandlerRuns.load() == 3);
    signal_nid_postfix(30, nullptr);
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
}
static std::jmp_buf handlerExit;
static void APS5_VABI RaiseSecondFromHandler(int) { Require(raise_nid_postfix(31) == 0); }
static void APS5_VABI RaiseSecondAndLeave(int) {
    Require(raise_nid_postfix(31) == 0);
    std::longjmp(handlerExit, 1);
}
static int TakeSecondCode(const GuestSignalSet& second) {
    const KernelTimespec poll{0, 0};
    GuestSiginfo info{};
    Require(sigtimedwait_nid_postfix(&second, &info, &poll) == 31);
    const int code = info.code;
    Require(sigtimedwait_nid_postfix(&second, &info, &poll) == -1);
    return code;
}
static void CheckRaiseInsideKillHandlerIsFromThread() {
    const GuestSignalSet second{{1u << 30, 0, 0, 0}};
    GuestSignalSet previous{};
    Require(_sigprocmask_nid_postfix(1, &second, &previous) == 0);
    signal_nid_postfix(30, RaiseSecondFromHandler);
    Require(kill_nid_postfix(getpid_nid_postfix(), 30) == 0);
    Require(TakeSecondCode(second) == 0x10007);
    signal_nid_postfix(30, RaiseSecondAndLeave);
    if (setjmp(handlerExit) == 0) kill_nid_postfix(getpid_nid_postfix(), 30);
    Require(TakeSecondCode(second) == 0x10007);
    Require(raise_nid_postfix(31) == 0);
    Require(TakeSecondCode(second) == 0x10007);
    signal_nid_postfix(30, nullptr);
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
}
static void CheckShortTimeouts() {
    const GuestSignalSet pipe{{1u << 12, 0, 0, 0}};
    for (const std::int64_t nanos : {100000, 1000000}) {
        const KernelTimespec timeout{0, nanos};
        std::array<std::chrono::nanoseconds, 31> samples{};
        for (auto& sample : samples) {
            const auto before = std::chrono::steady_clock::now();
            Require(sigtimedwait_nid_postfix(&pipe, nullptr, &timeout) == -1 && *__error_nid_postfix() == 35);
            sample = std::chrono::steady_clock::now() - before;
            Require(sample >= std::chrono::nanoseconds(nanos));
        }
        std::sort(samples.begin(), samples.end());
        const auto median = samples[samples.size() / 2];
        std::fprintf(stderr, "sigtimedwait(%lld ns) median: %lld ns\n", static_cast<long long>(nanos),
                     static_cast<long long>(median.count()));
        Require(median < std::chrono::milliseconds(12));
    }
}
enum class SignalWaitApi { Wait, WaitInfo, TimedWait, Pause, Suspend, SigPause, Poll };

struct SignalWaitCancellation {
    SignalWaitApi api;
    std::atomic<bool> enter;
    std::atomic<bool> entered{false};
};

static void* APS5_VABI WaitForCancellation(void* arg) {
    auto& test = *static_cast<SignalWaitCancellation*>(arg);
    const GuestSignalSet interrupt{{1u << 1, 0, 0, 0}};
    const KernelTimespec timeout{10, 0};
    test.enter.wait(false);
    test.entered.store(true);
    switch (test.api) {
        case SignalWaitApi::Wait: {
            int taken = -1;
            sigwait_nid_postfix(&interrupt, &taken);
            break;
        }
        case SignalWaitApi::WaitInfo:
            sigwaitinfo_nid_postfix(&interrupt, nullptr);
            break;
        case SignalWaitApi::TimedWait:
            sigtimedwait_nid_postfix(&interrupt, nullptr, &timeout);
            break;
        case SignalWaitApi::Pause:
            pause_nid_postfix();
            break;
        case SignalWaitApi::Suspend: {
            const GuestSignalSet none{};
            sigsuspend_nid_postfix(&none);
            break;
        }
        case SignalWaitApi::SigPause:
            sigpause_nid_postfix(0);
            break;
        case SignalWaitApi::Poll:
            poll_nid_postfix(nullptr, 0, -1);
            break;
    }
    return nullptr;
}

static void CheckSignalWaitCancellation() {
    const GuestSignalSet interrupt{{1u << 1, 0, 0, 0}};
    const KernelTimespec poll{};
    GuestSignalSet previous{};
    Require(_sigprocmask_nid_postfix(1, &interrupt, &previous) == 0);
    for (const auto api : {SignalWaitApi::Wait, SignalWaitApi::WaitInfo, SignalWaitApi::TimedWait,
                           SignalWaitApi::Pause, SignalWaitApi::Suspend, SignalWaitApi::SigPause, SignalWaitApi::Poll}) {
        for (const bool pending : {false, true}) {
            SignalWaitCancellation test{api, !pending};
            Pthread waiter = nullptr;
            Require(scePthreadCreate(&waiter, nullptr, WaitForCancellation, &test, nullptr) == 0);
            if (pending) {
                Require(raise_nid_postfix(2) == 0);
            } else {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (!test.entered.load()) {
                    Require(std::chrono::steady_clock::now() < deadline);
                    std::this_thread::yield();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            Require(scePthreadCancel(waiter) == 0);
            test.enter.store(true);
            test.enter.notify_one();
            KernelTimespec joinDeadline{};
            Require(clock_gettime_nid_postfix(0, &joinDeadline) == 0);
            joinDeadline.tv_sec += 2;
            void* returned = nullptr;
            const int joined = pthread_timedjoin_np_nid_postfix(waiter, &returned, &joinDeadline);
            if (joined != 0 || returned != GUEST_CANCELED) {
                std::fprintf(stderr, "signal wait %d stayed active or returned normally after cancellation (pending at entry=%d, join=%d)\n",
                             static_cast<int>(api), pending, joined);
                std::abort();
            }
            if (pending) Require(sigtimedwait_nid_postfix(&interrupt, nullptr, &poll) == 2);
        }
    }
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
}

struct SuspendedCancellation {
    bool cancelFromHandler;
    std::atomic<bool> entered{false};
    int cleanups = 0;
    GuestSignalSet cleanupMask{};
};

static void APS5_VABI CancelSelf(int value) {
    received = value;
    Require(scePthreadCancel(scePthreadSelf()) == 0);
}

static void APS5_VABI RecordCleanupMask(void* arg) {
    auto& test = *static_cast<SuspendedCancellation*>(arg);
    ++test.cleanups;
    Require(_sigprocmask_nid_postfix(1, nullptr, &test.cleanupMask) == 0);
}

static void* APS5_VABI SuspendUntilCancelled(void* arg) {
    auto& test = *static_cast<SuspendedCancellation*>(arg);
    const GuestSignalSet terminate{{1u << 14, 0, 0, 0}};
    const GuestSignalSet none{};
    Require(_sigprocmask_nid_postfix(3, &terminate, nullptr) == 0);
    pthread_cleanup_push_nid_postfix(RecordCleanupMask, &test);
    if (test.cancelFromHandler) Require(raise_nid_postfix(15) == 0);
    test.entered.store(true);
    sigsuspend_nid_postfix(&none);
    return nullptr;
}

static void CheckSuspendCancellationRestoresMask() {
    Require(signal_nid_postfix(15, CancelSelf) == nullptr);
    for (const bool cancelFromHandler : {false, true}) {
        SuspendedCancellation test{cancelFromHandler};
        received = 0;
        Pthread waiter = nullptr;
        Require(scePthreadCreate(&waiter, nullptr, SuspendUntilCancelled, &test, nullptr) == 0);
        if (!cancelFromHandler) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!test.entered.load()) {
                Require(std::chrono::steady_clock::now() < deadline);
                std::this_thread::yield();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            Require(scePthreadCancel(waiter) == 0);
        }
        KernelTimespec joinDeadline{};
        Require(clock_gettime_nid_postfix(0, &joinDeadline) == 0);
        joinDeadline.tv_sec += 2;
        void* returned = nullptr;
        Require(pthread_timedjoin_np_nid_postfix(waiter, &returned, &joinDeadline) == 0);
        Require(returned == GUEST_CANCELED && test.cleanups == 1);
        Require(received == (cancelFromHandler ? 15 : 0));
        Require(test.cleanupMask.bits[0] == 1u << 14);
    }
    Require(signal_nid_postfix(15, nullptr) == CancelSelf);
}

static std::atomic<bool> cancelledInHandler{false};

static void APS5_VABI CancelSelfFromException(int, void*) {
    Require(scePthreadCancel(scePthreadSelf()) == 0);
    cancelledInHandler.store(true);
}

static void CheckCancellationFromExceptionHandler() {
    Require(sceKernelInstallExceptionHandler(30, reinterpret_cast<void*>(CancelSelfFromException)) == 0);
    for (const auto api : {SignalWaitApi::Wait, SignalWaitApi::Pause, SignalWaitApi::Suspend}) {
        SignalWaitCancellation test{api, true};
        cancelledInHandler.store(false);
        Pthread waiter = nullptr;
        Require(scePthreadCreate(&waiter, nullptr, WaitForCancellation, &test, nullptr) == 0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!test.entered.load()) {
            Require(std::chrono::steady_clock::now() < deadline);
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Require(sceKernelRaiseException(waiter, 30) == 0);
        KernelTimespec joinDeadline{};
        Require(clock_gettime_nid_postfix(0, &joinDeadline) == 0);
        joinDeadline.tv_sec += 2;
        void* returned = nullptr;
        const int joined = pthread_timedjoin_np_nid_postfix(waiter, &returned, &joinDeadline);
        if (joined != 0 || returned != GUEST_CANCELED || !cancelledInHandler.load()) {
            std::fprintf(stderr, "signal wait %d did not end after its exception handler cancelled the thread (cancel returned=%d, join=%d)\n",
                         static_cast<int>(api), cancelledInHandler.load(), joined);
            std::abort();
        }
    }
    Require(sceKernelRemoveExceptionHandler(30) == 0);
}
int main() {
    const GuestSignalSet empty{{0, 0, 0, 0}};
    const GuestSignalSet pipe{{1u << 12, 0, 0, 0}};
    const GuestSignalSet interrupt{{1u << 1, 0, 0, 0}};
    const KernelTimespec poll{0, 0};
    const KernelTimespec expired{0, 1000000000};
    GuestSiginfo info{};
    int taken = -1;
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(nullptr, &info, &poll) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&empty, &info, &poll) == -1 && *__error_nid_postfix() == 35);
    RequireUntouched(info);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&empty, &info, &expired) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    const KernelTimespec brief{0, 20000000};
    const auto emptyStart = std::chrono::steady_clock::now();
    Require(sigtimedwait_nid_postfix(&empty, &info, &brief) == -1 && *__error_nid_postfix() == 35);
    Require(std::chrono::steady_clock::now() - emptyStart >= std::chrono::milliseconds(20));
    RequireUntouched(info);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&empty, &info, nullptr) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&empty, &info, reinterpret_cast<const KernelTimespec*>(0x10)) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(sigwaitinfo_nid_postfix(nullptr, &info) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(sigwaitinfo_nid_postfix(&empty, &info) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 71;
    Require(sigwait_nid_postfix(nullptr, &taken) == 22 && *__error_nid_postfix() == 71 && taken == -1);
    *__error_nid_postfix() = 72;
    Require(sigwait_nid_postfix(&empty, &taken) == 22 && *__error_nid_postfix() == 72 && taken == -1);
    *__error_nid_postfix() = 73;
    Require(sigwait_nid_postfix(&interrupt, nullptr) == 22 && *__error_nid_postfix() == 73);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(reinterpret_cast<const GuestSignalSet*>(0x10), &info, &poll) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&interrupt, &info, reinterpret_cast<const KernelTimespec*>(0x10)) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(sigwaitinfo_nid_postfix(reinterpret_cast<const GuestSignalSet*>(0x10), &info) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 74;
    Require(sigwait_nid_postfix(reinterpret_cast<const GuestSignalSet*>(0x10), &taken) == 14 && *__error_nid_postfix() == 74);
    RequireUntouched(info);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&interrupt, &info, &poll) == -1 && *__error_nid_postfix() == 35);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&interrupt, &info, &expired) == -1 && *__error_nid_postfix() == 22);
    RequireUntouched(info);

    GuestSignalSet previous{};
    Require(signal_nid_postfix(2, Callback) != reinterpret_cast<Handler>(static_cast<std::uintptr_t>(-1)));
    Require(_sigprocmask_nid_postfix(1, &interrupt, &previous) == 0);
    received = 0;
    Require(raise_nid_postfix(2) == 0 && received == 0);
    Require(sigwait_nid_postfix(&interrupt, &taken) == 0 && taken == 2 && received == 0);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    Require(sigtimedwait_nid_postfix(&interrupt, &info, &poll) == 2 && received == 0);
    Require(info.signo == 2 && info.error == 0 && info.code == 0x10007 && info.pid == getpid_nid_postfix() && info.uid == 0);
    Require(info.status == 0 && info.address == 0 && info.value == 0 && info.band == 0);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    Require(sigwaitinfo_nid_postfix(&interrupt, &info) == 2 && received == 0);
    Require(info.signo == 2 && info.code == 0x10007 && info.pid == getpid_nid_postfix());
    Require(kill_nid_postfix(getpid_nid_postfix(), 2) == 0 && received == 0);
    Require(sigwaitinfo_nid_postfix(&interrupt, &info) == 2 && received == 0);
    Require(info.signo == 2 && info.code == 0x10001 && info.pid == getpid_nid_postfix() && info.uid == 0);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    Require(sigwaitinfo_nid_postfix(&interrupt, nullptr) == 2 && received == 0);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    Require(sigtimedwait_nid_postfix(&interrupt, nullptr, nullptr) == 2 && received == 0);
    const GuestSignalSet alarmSet{{1u << 13, 0, 0, 0}};
    const KernelTimespec alarmWait{3, 0};
    GuestSignalSet beforeAlarm{};
    Require(_sigprocmask_nid_postfix(1, &alarmSet, &beforeAlarm) == 0);
    Require(GuestAlarm_nid_no_patch(1) == 0);
    Require(sigtimedwait_nid_postfix(&alarmSet, &info, &alarmWait) == 14);
    Require(info.signo == 14 && info.code == 0x10006 && info.pid == 0 && info.uid == 0);
    Require(_sigprocmask_nid_postfix(3, &beforeAlarm, nullptr) == 0);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    *__error_nid_postfix() = 75;
    Require(sigwait_nid_postfix(&interrupt, reinterpret_cast<int*>(0x10)) == 14 && *__error_nid_postfix() == 75);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    *__error_nid_postfix() = 0;
    Require(sigtimedwait_nid_postfix(&interrupt, reinterpret_cast<void*>(0x10), &poll) == -1 && *__error_nid_postfix() == 14);
    Require(raise_nid_postfix(2) == 0 && received == 0);
    *__error_nid_postfix() = 0;
    Require(sigwaitinfo_nid_postfix(&interrupt, reinterpret_cast<void*>(0x10)) == -1 && *__error_nid_postfix() == 14);
    GuestSignalSet current{};
    Require(_sigprocmask_nid_postfix(1, nullptr, &current) == 0 && current.bits[0] == (previous.bits[0] | interrupt.bits[0]));
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
    received = 0;
    Require(raise_nid_postfix(2) == 0 && received == 2);

    Require(_sigprocmask_nid_postfix(1, &pipe, &previous) == 0);
    received = 0;
    Require(raise_nid_postfix(13) == 0 && received == 0);
    Require(sigwaitinfo_nid_postfix(&pipe, &info) == 13 && info.signo == 13 && info.pid == getpid_nid_postfix());
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);

    const Pthread self = scePthreadSelf();
    *__error_nid_postfix() = 0;
    Require(pthread_kill_nid_postfix(nullptr, 13) == 22 && *__error_nid_postfix() == 0);
    Require(pthread_kill_nid_postfix(self, 129) == 22);
    Sender sender{self, 13, -1};
    Pthread senderThread = StartSender(sender);
    Require(sigwaitinfo_nid_postfix(&pipe, &info) == 13);
    JoinSender(senderThread, sender);
    Require(info.signo == 13 && info.code == 0x10007 && info.pid == getpid_nid_postfix());
    senderThread = StartSender(sender);
    Require(sigtimedwait_nid_postfix(&pipe, nullptr, nullptr) == 13);
    JoinSender(senderThread, sender);
    senderThread = StartSender(sender);
    const KernelTimespec patience{1, 0};
    Require(sigtimedwait_nid_postfix(&pipe, &info, &patience) == 13 && info.signo == 13);
    JoinSender(senderThread, sender);
    Require(signal_nid_postfix(15, Callback) != reinterpret_cast<Handler>(static_cast<std::uintptr_t>(-1)));
    senderThread = StartSender(sender = Sender{self, 15, -1});
    received = 0;
    *__error_nid_postfix() = 0;
    Require(pause_nid_postfix() == -1 && *__error_nid_postfix() == 4 && received == 15);
    JoinSender(senderThread, sender);
    Require(signal_nid_postfix(15, nullptr) == Callback);

    // The senders above sleep 50 ms first, so the signal always arrives while the wait is
    // already blocked. A raise landing between the check of the pending set and the wait
    // used to be lost, and the wait then never returned, so raise with no delay instead,
    // many times.
    Require(_sigprocmask_nid_postfix(1, &interrupt, &previous) == 0);
    for (int round = 0; round < 500; ++round) {
        Sender tight{self, 2, -1};
        const Pthread senderThread = StartSenderWithoutDelay(tight);
        Require(sigwait_nid_postfix(&interrupt, &taken) == 0 && taken == 2);
        JoinSender(senderThread, tight);
    }
    Require(_sigprocmask_nid_postfix(3, &previous, nullptr) == 0);
    CheckTimeoutWithUnrelatedSignals();
    CheckReportedCodeBelongsToConsumedSignal();
    CheckRaiseInsideKillHandlerIsFromThread();
    CheckEverySendIsQueued();
    CheckShortTimeouts();
    CheckSignalWaitCancellation();
    CheckSuspendCancellationRestoresMask();
    CheckCancellationFromExceptionHandler();
}
