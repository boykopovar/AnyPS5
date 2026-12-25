#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <future>
#include <initializer_list>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

static constexpr int SCE_OK = 0;
static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_ESRCH = 3;
static constexpr int GUEST_SCHED_FIFO = 1;
static constexpr int GUEST_SCHED_OTHER = 2;
static constexpr int GUEST_SCHED_RR = 3;
static constexpr int EXPLICIT_SCHED = 0;
static constexpr int INHERIT_SCHED = 4;

static void Require(bool value) { if (!value) std::abort(); }

static thread_local bool holdSchedparamOutput = false;
static std::atomic<bool> schedparamOutputEntered{false};
static std::atomic<bool> schedparamOutputRelease{false};

static void HoldSchedparamOutput(std::uintptr_t, std::size_t bytes) {
    if (!holdSchedparamOutput || bytes != sizeof(int)) return;
    holdSchedparamOutput = false;
    schedparamOutputEntered.store(true, std::memory_order_release);
    while (!schedparamOutputRelease.load(std::memory_order_acquire))
        std::this_thread::sleep_for(std::chrono::microseconds(50));
}

static bool WaitFor(const std::atomic<bool>& value, std::chrono::steady_clock::duration timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (value.load(std::memory_order_acquire)) return true;
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    return value.load(std::memory_order_acquire);
}

struct SchedparamSnapshot {
    int result = -1;
    int policy = -1;
    KernelSchedParam param{};
};

static void RequireAttributes(Pthread thread, int policy, int priority) {
    *__error_nid_postfix() = 1234;
    Require(pthread_getprio_nid_postfix(thread) == priority);
    Require(*__error_nid_postfix() == 1234);
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    for (auto query : {scePthreadAttrGet, pthread_attr_get_np_nid_postfix}) {
        for (int previous : {GUEST_SCHED_FIFO, GUEST_SCHED_RR}) {
            Require(scePthreadAttrSetschedpolicy(&attr, previous) == SCE_OK);
            Require(query(thread, &attr) == SCE_OK);
            int current = -1;
            KernelSchedParam param{};
            Require(scePthreadAttrGetschedpolicy(&attr, &current) == SCE_OK);
            Require(scePthreadAttrGetschedparam(&attr, &param) == SCE_OK);
            Require(current == policy && param.sched_priority == priority);
        }
    }
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
}

static void RequireSched(int policy, int priority) {
    int current = -1;
    KernelSchedParam param{};
    Require(scePthreadGetschedparam(scePthreadSelf(), &current, &param) == SCE_OK);
    Require(current == policy && param.sched_priority == priority);
    current = -1;
    param.sched_priority = -1;
    Require(pthread_getschedparam_nid_postfix(scePthreadSelf(), &current, &param) == 0);
    Require(current == policy && param.sched_priority == priority);
    RequireAttributes(scePthreadSelf(), policy, priority);
}

static int SceSet(int policy, int priority) {
    const KernelSchedParam param{priority};
    return scePthreadSetschedparam(scePthreadSelf(), policy, &param);
}

static int PosixSet(int policy, int priority) {
    const KernelSchedParam param{priority};
    return pthread_setschedparam_nid_postfix(scePthreadSelf(), policy, &param);
}

static void* APS5_VABI Run(void*) {
    int policy = -1;
    KernelSchedParam param{};
    Require(scePthreadGetschedparam(scePthreadSelf(), &policy, &param) == SCE_OK);
    Require(policy == GUEST_SCHED_FIFO);

    for (int priority : {256, 767, 896, 959}) {
        Require(SceSet(GUEST_SCHED_FIFO, priority) == SCE_OK);
        RequireSched(GUEST_SCHED_FIFO, priority);
#ifdef _WIN32
        const int expectedHost = priority < 700 ? THREAD_PRIORITY_ABOVE_NORMAL
                               : priority > 767 ? THREAD_PRIORITY_LOWEST
                               : priority > 700 ? THREAD_PRIORITY_BELOW_NORMAL
                                                : THREAD_PRIORITY_NORMAL;
        Require(GetThreadPriority(GetCurrentThread()) == expectedHost);
#endif
    }
    for (int priority : {-1, 0, 255, 768, 895, 960, 1023, 4096}) {
        Require(SceSet(GUEST_SCHED_FIFO, priority) == SCE_KERNEL_ERROR_EINVAL);
        Require(PosixSet(GUEST_SCHED_FIFO, priority) == GUEST_EINVAL);
        RequireSched(GUEST_SCHED_FIFO, 959);
    }

    Require(SceSet(GUEST_SCHED_RR, 300) == SCE_OK);
    RequireSched(GUEST_SCHED_RR, 300);
    for (int other : {-1, 0, GUEST_SCHED_OTHER, 4}) {
        Require(SceSet(other, 700) == SCE_KERNEL_ERROR_EINVAL);
        Require(PosixSet(other, 700) == GUEST_EINVAL);
        RequireSched(GUEST_SCHED_RR, 300);
    }
    Require(PosixSet(GUEST_SCHED_FIFO, 700) == 0);
    RequireSched(GUEST_SCHED_FIFO, 700);
#ifdef _WIN32
    Require(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_NORMAL);
#endif
    Require(scePthreadSetschedparam(scePthreadSelf(), GUEST_SCHED_FIFO, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadSetschedparam(scePthreadSelf(), GUEST_SCHED_RR, reinterpret_cast<const KernelSchedParam*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    RequireSched(GUEST_SCHED_FIFO, 700);
    Require(scePthreadGetschedparam(scePthreadSelf(), reinterpret_cast<int*>(0x10), &param) == SCE_KERNEL_ERROR_EFAULT);
    Require(scePthreadGetschedparam(scePthreadSelf(), &policy, reinterpret_cast<KernelSchedParam*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    return nullptr;
}

struct PolicyRequest {
    std::promise<int> ready;
    std::future<void> released;
};

static void* APS5_VABI ReportPolicy(void* arg) {
    auto& request = *static_cast<PolicyRequest*>(arg);
    int policy = -1;
    KernelSchedParam param{};
    Require(scePthreadGetschedparam(scePthreadSelf(), &policy, &param) == SCE_OK);
    RequireAttributes(scePthreadSelf(), policy, param.sched_priority);
    request.ready.set_value(policy);
    request.released.wait();
    return nullptr;
}

static int CreatedPolicy(int inheritSched, int policy) {
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    Require(scePthreadAttrSetinheritsched(&attr, inheritSched) == SCE_OK);
    Require(scePthreadAttrSetschedpolicy(&attr, policy) == SCE_OK);
    std::promise<void> release;
    PolicyRequest request{{}, release.get_future()};
    auto ready = request.ready.get_future();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, &attr, ReportPolicy, &request, "policy") == SCE_OK);
    const int reported = ready.get();
    int current = -1;
    KernelSchedParam param{};
    Require(scePthreadGetschedparam(thread, &current, &param) == SCE_OK);
    Require(current == reported);
    RequireAttributes(thread, reported, param.sched_priority);
    const KernelSchedParam fifo{300};
    const KernelSchedParam rr{700};
    Require(scePthreadSetschedparam(thread, GUEST_SCHED_FIFO, &fifo) == SCE_OK);
    auto writer = std::async(std::launch::async, [&] {
        for (int i = 0; i < 2000; ++i) {
            Require(scePthreadSetschedparam(thread, GUEST_SCHED_RR, &rr) == SCE_OK);
            Require(scePthreadSetschedparam(thread, GUEST_SCHED_FIFO, &fifo) == SCE_OK);
        }
    });
    for (int i = 0; i < 2000; ++i) {
        Require(scePthreadGetschedparam(thread, &current, &param) == SCE_OK);
        Require((current == GUEST_SCHED_FIFO && param.sched_priority == fifo.sched_priority) ||
            (current == GUEST_SCHED_RR && param.sched_priority == rr.sched_priority));
    }
    writer.get();
    for (int updated : {GUEST_SCHED_RR, GUEST_SCHED_FIFO}) {
        const KernelSchedParam requested{450};
        Require(scePthreadSetschedparam(thread, updated, &requested) == SCE_OK);
        RequireAttributes(thread, updated, requested.sched_priority);
    }
    release.set_value();
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    Require(scePthreadAttrSetschedpolicy(&attr, GUEST_SCHED_RR) == SCE_OK);
    Require(scePthreadAttrGet(thread, &attr) == SCE_KERNEL_ERROR_ESRCH);
    current = -1;
    Require(scePthreadAttrGetschedpolicy(&attr, &current) == SCE_OK && current == GUEST_SCHED_RR);
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
    return reported;
}

static void* APS5_VABI ReportPriority(void* arg) {
    int policy = -1;
    KernelSchedParam param{};
    Require(scePthreadGetschedparam(scePthreadSelf(), &policy, &param) == SCE_OK);
    *static_cast<int*>(arg) = param.sched_priority;
    return nullptr;
}

static int CreatedPriority(const PthreadAttr* attr) {
    int reported = -1;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, attr, ReportPriority, &reported, "priority") == SCE_OK);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    return reported;
}

static int CreatedPriority(int inheritSched, const KernelSchedParam* param) {
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    Require(scePthreadAttrSetinheritsched(&attr, inheritSched) == SCE_OK);
    Require(scePthreadAttrSetschedpolicy(&attr, GUEST_SCHED_RR) == SCE_OK);
    if (param) Require(scePthreadAttrSetschedparam(&attr, param) == SCE_OK);
    const int reported = CreatedPriority(&attr);
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
    return reported;
}

static void* APS5_VABI Spawn(void*) {
    const KernelSchedParam param{300};
    for (int priority : {450, 600}) {
        Require(SceSet(GUEST_SCHED_FIFO, priority) == SCE_OK);
        Require(CreatedPriority(INHERIT_SCHED, &param) == priority);
        Require(CreatedPriority(INHERIT_SCHED, nullptr) == priority);
        Require(CreatedPriority(nullptr) == priority);
        Require(CreatedPriority(EXPLICIT_SCHED, &param) == 300);
        Require(CreatedPriority(EXPLICIT_SCHED, nullptr) == 700);
    }
    Require(SceSet(GUEST_SCHED_RR, 300) == SCE_OK);
    Require(CreatedPolicy(INHERIT_SCHED, GUEST_SCHED_FIFO) == GUEST_SCHED_RR);
    return nullptr;
}

struct Alternation {
    Pthread target = nullptr;
    std::atomic<bool> done{false};
};

static void* APS5_VABI Alternate(void* arg) {
    auto& alternation = *static_cast<Alternation*>(arg);
    for (int round = 0; round < 20000; ++round) {
        const KernelSchedParam requested{round % 2 == 0 ? 700 : 300};
        Require(scePthreadSetschedparam(alternation.target, round % 2 == 0 ? GUEST_SCHED_RR : GUEST_SCHED_FIFO, &requested) == SCE_OK);
    }
    alternation.done.store(true);
    return nullptr;
}

static void RequireSchedparamPairs() {
    const KernelSchedParam initial{300};
    Require(scePthreadSetschedparam(scePthreadSelf(), GUEST_SCHED_FIFO, &initial) == SCE_OK);
    Alternation alternation;
    alternation.target = scePthreadSelf();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Alternate, &alternation, "alternate") == SCE_OK);
    while (!alternation.done.load()) {
        int policy = -1;
        KernelSchedParam param{};
        Require(scePthreadGetschedparam(scePthreadSelf(), &policy, &param) == SCE_OK);
        Require((policy == GUEST_SCHED_FIFO && param.sched_priority == 300) || (policy == GUEST_SCHED_RR && param.sched_priority == 700));
    }
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
}

static void CheckSchedparamSnapshot() {
    const Pthread thread = scePthreadSelf();
    int originalPolicy = -1;
    KernelSchedParam originalParam{};
    Require(scePthreadGetschedparam(thread, &originalPolicy, &originalParam) == SCE_OK);
    const KernelSchedParam before{450};
    const KernelSchedParam after{600};
    Require(scePthreadSetschedparam(thread, GUEST_SCHED_FIFO, &before) == SCE_OK);

    schedparamOutputEntered.store(false, std::memory_order_release);
    schedparamOutputRelease.store(false, std::memory_order_release);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(HoldSchedparamOutput);
    SchedparamSnapshot snapshot;
    std::thread reader([&] {
        holdSchedparamOutput = true;
        snapshot.result = scePthreadGetschedparam(thread, &snapshot.policy, &snapshot.param);
    });
    const bool entered = WaitFor(schedparamOutputEntered, std::chrono::seconds(5));
    std::atomic<bool> setterFinished{false};
    int setterResult = -1;
    std::thread setter;
    if (entered) {
        setter = std::thread([&] {
            setterResult = scePthreadSetschedparam(thread, GUEST_SCHED_RR, &after);
            setterFinished.store(true, std::memory_order_release);
        });
    }
    const bool finished = entered && WaitFor(setterFinished, std::chrono::seconds(2));
    schedparamOutputRelease.store(true, std::memory_order_release);
    reader.join();
    if (setter.joinable()) setter.join();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(entered && finished && setterResult == SCE_OK && snapshot.result == SCE_OK);
    if (snapshot.policy != GUEST_SCHED_FIFO || snapshot.param.sched_priority != before.sched_priority)
        std::fprintf(stderr, "schedparam snapshot was torn: policy=%d priority=%d\n",
                     snapshot.policy, snapshot.param.sched_priority);
    Require(snapshot.policy == GUEST_SCHED_FIFO && snapshot.param.sched_priority == before.sched_priority);
    Require(scePthreadSetschedparam(thread, originalPolicy, &originalParam) == SCE_OK);
}

struct SchedparamWorker {
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
};

static void* APS5_VABI WaitForSchedparamRelease(void* opaque) {
    auto& worker = *static_cast<SchedparamWorker*>(opaque);
    worker.started.store(true, std::memory_order_release);
    while (!worker.release.load(std::memory_order_acquire)) std::this_thread::yield();
    return nullptr;
}

static void CheckDetachedSchedparamSnapshot() {
    SchedparamWorker worker;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, WaitForSchedparamRelease, &worker, "schedparam_detach") == SCE_OK);
    Require(WaitFor(worker.started, std::chrono::seconds(5)));
    const KernelSchedParam before{500};
    Require(scePthreadSetschedparam(thread, GUEST_SCHED_RR, &before) == SCE_OK);
    Require(scePthreadDetach(thread) == SCE_OK);

    schedparamOutputEntered.store(false, std::memory_order_release);
    schedparamOutputRelease.store(false, std::memory_order_release);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(HoldSchedparamOutput);
    SchedparamSnapshot snapshot;
    std::thread reader([&] {
        holdSchedparamOutput = true;
        snapshot.result = scePthreadGetschedparam(thread, &snapshot.policy, &snapshot.param);
    });
    const bool entered = WaitFor(schedparamOutputEntered, std::chrono::seconds(5));
    worker.release.store(true, std::memory_order_release);
    bool retired = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    KernelCpumask affinity = 0;
    while (entered && std::chrono::steady_clock::now() < deadline) {
        if (scePthreadGetaffinity(thread, &affinity) == SCE_KERNEL_ERROR_ESRCH) {
            retired = true;
            break;
        }
        std::this_thread::yield();
    }
    schedparamOutputRelease.store(true, std::memory_order_release);
    reader.join();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(entered && retired && snapshot.result == SCE_OK);
    Require(snapshot.policy == GUEST_SCHED_RR && snapshot.param.sched_priority == before.sched_priority);
}

int main() {
    *__error_nid_postfix() = 1234;
    Require(pthread_getprio_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == GUEST_EINVAL);
    Require(pthread_getprio_nid_postfix(reinterpret_cast<Pthread>(std::uintptr_t{1})) == -1 && *__error_nid_postfix() == GUEST_ESRCH);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Run, nullptr, "schedparam") == SCE_OK);
    const Pthread retired = thread;
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    *__error_nid_postfix() = 1234;
    Require(pthread_getprio_nid_postfix(retired) == -1 && *__error_nid_postfix() == GUEST_ESRCH);
    const KernelSchedParam validParam{700};
    int retiredPolicy = -1;
    KernelSchedParam retiredParam{};
    *__error_nid_postfix() = 1234;
    Require(scePthreadGetschedparam(nullptr, &retiredPolicy, &retiredParam) == SCE_KERNEL_ERROR_ESRCH);
    Require(scePthreadGetschedparam(retired, &retiredPolicy, &retiredParam) == SCE_KERNEL_ERROR_ESRCH);
    Require(scePthreadSetschedparam(nullptr, GUEST_SCHED_FIFO, &validParam) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadSetschedparam(retired, GUEST_SCHED_FIFO, &validParam) == SCE_KERNEL_ERROR_ESRCH);
    Require(*__error_nid_postfix() == 1234);
    *__error_nid_postfix() = 1234;
    Require(pthread_setprio_nid_postfix(scePthreadSelf(), 100) == GUEST_EINVAL && *__error_nid_postfix() == GUEST_EINVAL);
    *__error_nid_postfix() = 1234;
    Require(pthread_setprio_nid_postfix(nullptr, 700) == GUEST_EINVAL && *__error_nid_postfix() == 1234);
    Require(pthread_setprio_nid_postfix(retired, 700) == GUEST_ESRCH && *__error_nid_postfix() == 1234);
    Require(pthread_setprio_nid_postfix(retired, 100) == GUEST_ESRCH && *__error_nid_postfix() == 1234);
    Require(scePthreadSetprio(retired, 768) == SCE_KERNEL_ERROR_ESRCH && *__error_nid_postfix() == 1234);
    Require(scePthreadSetprio(scePthreadSelf(), 100) == SCE_KERNEL_ERROR_EINVAL && *__error_nid_postfix() == GUEST_EINVAL);
    *__error_nid_postfix() = 1234;
    Require(pthread_setprio_nid_postfix(scePthreadSelf(), pthread_getprio_nid_postfix(scePthreadSelf())) == 0 && *__error_nid_postfix() == 1234);
    Require(CreatedPolicy(EXPLICIT_SCHED, GUEST_SCHED_RR) == GUEST_SCHED_RR);
    Require(CreatedPolicy(EXPLICIT_SCHED, GUEST_SCHED_FIFO) == GUEST_SCHED_FIFO);
    Require(CreatedPolicy(INHERIT_SCHED, GUEST_SCHED_RR) == GUEST_SCHED_FIFO);
    Require(scePthreadCreate(&thread, nullptr, Spawn, nullptr, "spawn") == SCE_OK);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    RequireSchedparamPairs();
    CheckSchedparamSnapshot();
    CheckDetachedSchedparamSnapshot();
}
