#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <array>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "SceTypes.hpp"
#include "../include/ThreadLifecycle.hpp"
#include "../include/Cancel.hpp"
#include "prx/libc/include/General.hpp"
#include "../include/Pthread.hpp"
#include "Common.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include <atomic>
#include <mutex>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>

extern "C" {

int APS5_VABI JoinThread_nid_no_patch(Pthread thread, void** retval, const KernelTimespec* abstime);
bool IsInitialPthread_nid_no_patch();

}

static constexpr int GUEST_SCHED_FIFO = 1;
static constexpr int GUEST_SCHED_RR = 3;

namespace {
std::atomic<int> guestConcurrency{0};
}

static bool AcceptsSchedParam(int policy, int priority) {
    if (policy != GUEST_SCHED_FIFO && policy != GUEST_SCHED_RR) return false;
    return (priority >= 256 && priority <= 767) || (priority >= 896 && priority <= 959);
}
static constexpr std::size_t GUEST_CPUSET_BYTES = 32;
static constexpr int GUEST_ERANGE = 34;

extern "C" {

int APS5_VABI cpuset_getaffinity_nid_no_patch(int level, int which, std::int64_t id, std::size_t size, void* mask) {
    constexpr int LevelRoot = 1, LevelCpuset = 2, LevelWhich = 3;
    constexpr int WhichThread = 1, WhichProcess = 2, WhichCpuset = 3, WhichIrq = 4, WhichJail = 5, WhichDomain = 6;
    constexpr int GuestEsrch = 3, GuestEfault = 14, GuestEinval = 22, GuestErange = 34;
    constexpr std::size_t MaximumSize = 256 / 8;
    constexpr KernelCpumask RootCpumask = 0xffff;
    const auto fail = [](int error) {
        *__error_nid_postfix() = error;
        return -1;
    };
    if (size < sizeof(KernelCpumask) || size > 16) return fail(GuestErange);
    auto* self = scePthreadSelf();
    KernelCpumask affinity = 0;
    auto cpuset = GuestCpusetTarget::Process;
    const auto cpusetAffinity = [&]() -> KernelCpumask {
        if (cpuset == GuestCpusetTarget::Root) return RootCpumask;
        if (cpuset == GuestCpusetTarget::Other) NotImplemented_nid_no_patch("cpuset_getaffinity of a set the process is not in");
        return GuestProcessCpusetAffinity();
    };
    switch (which) {
    case WhichThread: {
        const auto tid = id == -1 ? self->tid : id;
        if (!GetLiveGuestThreadAffinity_nid_no_patch(tid, affinity)) return fail(GuestEsrch);
        break;
    }
    case WhichProcess:
        if (id != -1 && id != getpid_nid_postfix()) return fail(GuestEsrch);
        break;
    case WhichCpuset:
        cpuset = FindGuestCpuset(id);
        if (cpuset == GuestCpusetTarget::Missing) return fail(GuestEsrch);
        break;
    case WhichJail:
        return fail(GuestEsrch);
    case WhichIrq:
    case WhichDomain:
        break;
    default:
        return fail(GuestEinval);
    }
    switch (level) {
    case LevelRoot:
        if (which == WhichIrq || which == WhichDomain) return fail(GuestEinval);
        affinity = RootCpumask;
        break;
    case LevelCpuset:
        if (which == WhichIrq || which == WhichDomain) return fail(GuestEinval);
        affinity = cpusetAffinity();
        break;
    case LevelWhich:
        if (which == WhichIrq) NotImplemented_nid_no_patch("cpuset_getaffinity of an interrupt");
        if (which == WhichDomain) NotImplemented_nid_no_patch("cpuset_getaffinity of a memory domain");
        if (which == WhichProcess) affinity = LiveGuestThreadsAffinity();
        else if (which == WhichCpuset) affinity = cpusetAffinity();
        break;
    default:
        return fail(GuestEinval);
    }
    if (!mask) return fail(GuestEfault);
    std::array<std::uint8_t, MaximumSize> buffer{};
    std::memcpy(buffer.data(), &affinity, sizeof(affinity));
    if (!GuestCopyOut_nid_no_patch(mask, buffer.data(), size)) return fail(GuestEfault);
    return 0;
}
int APS5_VABI cpuset_getaffinity_nid_postfix(int level, int which, std::int64_t id, std::size_t size, void* mask) {
    return cpuset_getaffinity_nid_no_patch(level, which, id, size, mask);
}


int APS5_VABI cpuset_setaffinity_nid_no_patch(int level, int which, std::int64_t id, std::size_t size, const void* mask) {
    constexpr int LevelRoot = 1, LevelCpuset = 2, LevelWhich = 3;
    constexpr int WhichThread = 1, WhichProcess = 2, WhichCpuset = 3, WhichIrq = 4, WhichJail = 5, WhichDomain = 6;
    constexpr int WhichInterruptHandler = 7, WhichInterruptThread = 8;
    constexpr int GuestEperm = 1, GuestEsrch = 3, GuestEdeadlk = 11, GuestEfault = 14, GuestEinval = 22, GuestErange = 34;
    constexpr std::size_t MaximumSize = 256 / 8;
    const auto fail = [](int error) {
        *__error_nid_postfix() = error;
        return -1;
    };
    if (size < sizeof(KernelCpumask) || size > 16) return fail(GuestErange);
    if (!mask) return fail(GuestEfault);
    std::array<std::uint8_t, MaximumSize> buffer{};
    if (!GuestCopyIn_nid_no_patch(buffer.data(), mask, size)) return fail(GuestEfault);
    for (std::size_t index = sizeof(KernelCpumask); index < size; ++index) {
        if (buffer[index] != 0) return fail(GuestEinval);
    }
    auto* self = scePthreadSelf();
    const auto threadExists = [&] { return id == -1 || id == self->tid || LiveGuestThreadExists(id); };
    auto cpuset = GuestCpusetTarget::Process;
    switch (level) {
    case LevelRoot:
    case LevelCpuset:
        switch (which) {
        case WhichThread:
            if (!threadExists()) return fail(GuestEsrch);
            break;
        case WhichProcess:
            if (id != -1 && id != getpid_nid_postfix()) return fail(GuestEsrch);
            break;
        case WhichCpuset:
            cpuset = FindGuestCpuset(id);
            if (cpuset == GuestCpusetTarget::Missing) return fail(GuestEsrch);
            break;
        case WhichJail:
            return fail(GuestEsrch);
        case WhichIrq:
        case WhichDomain:
        default:
            return fail(GuestEinval);
        }
        if (level == LevelRoot || cpuset == GuestCpusetTarget::Root) return fail(GuestEperm);
        if (cpuset == GuestCpusetTarget::Other) NotImplemented_nid_no_patch("cpuset_setaffinity of a set the process is not in");
        break;
    case LevelWhich:
        switch (which) {
        case WhichThread:
            if (!threadExists()) return fail(GuestEsrch);
            break;
        case WhichProcess:
            if (id != -1 && id != getpid_nid_postfix()) return fail(GuestEsrch);
            break;
        case WhichCpuset:
            cpuset = FindGuestCpuset(id);
            if (cpuset == GuestCpusetTarget::Missing) return fail(GuestEsrch);
            if (cpuset == GuestCpusetTarget::Root) return fail(GuestEperm);
            if (cpuset == GuestCpusetTarget::Other) NotImplemented_nid_no_patch("cpuset_setaffinity of a set the process is not in");
            break;
        case WhichJail:
            return fail(GuestEsrch);
        case WhichIrq:
        case WhichInterruptHandler:
        case WhichInterruptThread:
            NotImplemented_nid_no_patch("cpuset_setaffinity of an interrupt");
            break;
        default:
            return fail(GuestEinval);
        }
        break;
    default:
        return fail(GuestEinval);
    }
    KernelCpumask requested = 0;
    std::memcpy(&requested, buffer.data(), sizeof(requested));
    const KernelCpumask affinity = requested & sceKernelGetAvailableCpumask();
    if (affinity == 0) return fail(GuestEdeadlk);
    if (level == LevelCpuset || which == WhichCpuset) {
        if (!SetLiveGuestProcessCpuset(affinity)) return fail(GuestEdeadlk);
    } else if (which == WhichProcess) {
        if (!SetLiveGuestThreadsAffinity(affinity)) return fail(GuestEdeadlk);
    } else {
        const auto tid = id == -1 ? self->tid : id;
        const int error = SetLiveGuestThreadAffinity_nid_no_patch(tid, affinity);
        if (error != 0) return fail(error);
    }
    return 0;
}
int APS5_VABI cpuset_setaffinity_nid_postfix(int level, int which, std::int64_t id, std::size_t size, const void* mask) {
    return cpuset_setaffinity_nid_no_patch(level, which, id, size, mask);
}


int APS5_VABI rtprio_thread_nid_no_patch(int function, int lwpid, GuestRtPrio* priority) {
    constexpr int Lookup = 0, Set = 1;
    constexpr int GuestEsrch = 3, GuestEfault = 14, GuestEinval = 22;
    constexpr int GuestSchedFifo = 1, GuestSchedRr = 3;
    constexpr std::uint16_t Realtime = 2, Normal = 3, Idle = 4, Fifo = 10, FifoBit = 8;
    const auto fail = [](int error) {
        *__error_nid_postfix() = error;
        return -1;
    };
    if (function != Lookup && function != Set) return fail(function == 2 ? GuestEsrch : GuestEinval);
    auto* self = scePthreadSelf();
    const std::int64_t targetTid = lwpid == 0 ? static_cast<std::int64_t>(self->tid) : lwpid;
    int policy = 0;
    int schedPriority = 0;
    if (!GetLiveGuestThreadSched_nid_no_patch(targetTid, policy, schedPriority)) return fail(GuestEsrch);
    if (priority == nullptr) return fail(GuestEfault);
    GuestRtPrio requested{};
    if (function == Set && !GuestCopyIn_nid_no_patch(&requested, priority, sizeof(requested))) return fail(GuestEfault);
    const bool realTime = policy == GuestSchedFifo || policy == GuestSchedRr;
    if (function == Lookup) {
        GuestRtPrio current{};
        current.type = realTime ? (policy == GuestSchedFifo ? Fifo : Realtime) : Normal;
        current.prio = realTime ? static_cast<std::uint16_t>(schedPriority) : 0;
        if (!GuestCopyOut_nid_no_patch(priority, &current, sizeof(current))) return fail(GuestEfault);
        return 0;
    }
    const auto requestedClass = static_cast<std::uint16_t>(requested.type & ~FifoBit);
    const std::uint16_t value = requested.prio;
    if (requestedClass == Idle) {
        if (value != 960) return fail(GuestEinval);
        NotImplemented_nid_no_patch("rtprio_thread: an idle-class set");
    }
    if (requestedClass == Normal) {
        if (requested.type == Normal || value < 615 || value > 895) return fail(GuestEinval);
        NotImplemented_nid_no_patch("rtprio_thread: a normal-class set with the FIFO bit");
    }
    if (requestedClass != Realtime || value < 256 || value > 767) return fail(GuestEinval);
    const int newPolicy = requested.type == Fifo ? GuestSchedFifo : GuestSchedRr;
    const int newPriority = static_cast<int>(value);
    if (!SetLiveGuestThreadSched_nid_no_patch(targetTid, newPolicy, newPriority)) return fail(GuestEsrch);
    return 0;
}
int APS5_VABI rtprio_thread_nid_postfix(int function, int lwpid, GuestRtPrio* priority) {
    return rtprio_thread_nid_no_patch(function, lwpid, priority);
}


int APS5_VABI pthread_setconcurrency_nid_no_patch(int newLevel) {
    constexpr int GuestEinval = 22;
    if (newLevel < 0) return GuestEinval;
    guestConcurrency.store(newLevel, std::memory_order_relaxed);
    return 0;
}
int APS5_VABI pthread_setconcurrency_nid_postfix(int newLevel) {
    return pthread_setconcurrency_nid_no_patch(newLevel);
}


int APS5_VABI pthread_getconcurrency_nid_no_patch() {
    return guestConcurrency.load(std::memory_order_relaxed);
}
int APS5_VABI pthread_getconcurrency_nid_postfix(void) {
    return pthread_getconcurrency_nid_no_patch();
}


int APS5_VABI pthread_create_nid_no_patch(Pthread* thread, const PthreadAttr* attr, PthreadEntry entry, void* arg) {
    return PosixThread::ToErrno(scePthreadCreate(thread, attr, entry, arg, nullptr));
}
int APS5_VABI pthread_create_nid_postfix(Pthread* thread, const PthreadAttr* attr, PthreadEntry entry, void* arg) {
    return pthread_create_nid_no_patch(thread, attr, entry, arg);
}


int APS5_VABI pthread_create_name_np_nid_no_patch(Pthread* thread, const PthreadAttr* attr, PthreadEntry entry, void* arg, const char* name) {
    return PosixThread::ToErrno(scePthreadCreate(thread, attr, entry, arg, name));
}
int APS5_VABI pthread_create_name_np_nid_postfix(Pthread* thread, const PthreadAttr* attr, PthreadEntry entry, void* arg, const char* name) {
    return pthread_create_name_np_nid_no_patch(thread, attr, entry, arg, name);
}


int APS5_VABI pthread_detach_nid_no_patch(Pthread thread) {
    return PosixThread::ToErrno(scePthreadDetach(thread));
}
int APS5_VABI pthread_detach_nid_postfix(Pthread thread) {
    return pthread_detach_nid_no_patch(thread);
}


void APS5_VABI pthread_exit_nid_no_patch(void* value) {
    scePthreadExit(value);

}
void APS5_VABI pthread_exit_nid_postfix(void* value) {
    pthread_exit_nid_no_patch(value);
}


int APS5_VABI scePthreadGetschedparam(Pthread thread, int* policy, KernelSchedParam* param) {
    if (!policy || !param) return SCE_KERNEL_ERROR_EINVAL;
    int currentPolicy = 0;
    KernelSchedParam current{};
    {
        const auto live = LockLiveGuestThread(thread);
        if (!live) return SCE_KERNEL_ERROR_ESRCH;
        currentPolicy = thread->schedPolicy.load(std::memory_order_relaxed);
        current.sched_priority = thread->priority.load(std::memory_order_relaxed);
    }
    if (!GuestCopyOut_nid_no_patch(param, &current, sizeof(current)) ||
        !GuestCopyOut_nid_no_patch(policy, &currentPolicy, sizeof(currentPolicy)))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI scePthreadSetschedparam(Pthread thread, int policy, const KernelSchedParam* param) {
    if (!param) return SCE_KERNEL_ERROR_EINVAL;
    KernelSchedParam requested{};
    if (!GuestCopyIn_nid_no_patch(&requested, param, sizeof(requested))) return SCE_KERNEL_ERROR_EFAULT;
    if (!AcceptsSchedParam(policy, requested.sched_priority)) return SCE_KERNEL_ERROR_EINVAL;
    if (!thread) return SCE_KERNEL_ERROR_EINVAL;
    const auto live = LockLiveGuestThread(thread);
    if (!live) return SCE_KERNEL_ERROR_ESRCH;
    thread->schedPolicy.store(policy, std::memory_order_relaxed);
    thread->priority.store(requested.sched_priority, std::memory_order_relaxed);
    ApplyHostThreadPriority(thread, requested.sched_priority);
    return 0;
}

int APS5_VABI pthread_getschedparam_nid_no_patch(Pthread thread, int* policy, KernelSchedParam* param) {
    if (!thread || !policy || !param) return PosixThread::GUEST_EINVAL;
    int currentPolicy = 0;
    KernelSchedParam currentParam{};
    if (const int error = PosixThread::ToErrno(scePthreadGetschedparam(thread, &currentPolicy, &currentParam))) return error;
    if (!GuestCopyOut_nid_no_patch(policy, &currentPolicy, sizeof(currentPolicy)) ||
        !GuestCopyOut_nid_no_patch(param, &currentParam, sizeof(currentParam)))
        GuestFault_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI pthread_getschedparam_nid_postfix(Pthread thread, int* policy, KernelSchedParam* param) {
    return pthread_getschedparam_nid_no_patch(thread, policy, param);
}


static std::unique_lock<std::mutex> SchedTarget(int pid, Pthread& thread, const char* function) {
    if (pid == 0) {
        thread = scePthreadSelf();
        return LockLiveGuestThread(thread);
    }
    if (pid != getpid_nid_postfix()) return {};
    if (IsInitialPthread_nid_no_patch()) {
        thread = scePthreadSelf();
        return LockLiveGuestThread(thread);
    }
    auto lock = LockMainGuestThread_nid_no_patch(thread);
    if (lock.owns_lock()) return lock;
    throw std::runtime_error(std::string(function) + ": the own pid selects the main thread, which has not called scePthreadSelf or has exited");
}

static int SchedFailure(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

static bool InSchedRange(int policy, int priority) {
    return priority >= sched_get_priority_min_nid_postfix(policy) && priority <= sched_get_priority_max_nid_postfix(policy);
}

int APS5_VABI sched_getparam_nid_no_patch(int pid, KernelSchedParam* param) {
    KernelSchedParam current{};
    {
        Pthread thread = nullptr;
        const auto live = SchedTarget(pid, thread, "sched_getparam");
        if (!live.owns_lock()) return SchedFailure(PosixThread::GUEST_ESRCH);
        current.sched_priority = thread->priority.load(std::memory_order_relaxed);
    }
    if (!param || !GuestCopyOut_nid_no_patch(param, &current, sizeof(current))) return SchedFailure(PosixThread::GUEST_EFAULT);
    return 0;
}
int APS5_VABI sched_getparam_nid_postfix(int pid, KernelSchedParam* param) {
    return sched_getparam_nid_no_patch(pid, param);
}


int APS5_VABI sched_getscheduler_nid_no_patch(int pid) {
    Pthread thread = nullptr;
    const auto live = SchedTarget(pid, thread, "sched_getscheduler");
    if (!live.owns_lock()) return SchedFailure(PosixThread::GUEST_ESRCH);
    return thread->schedPolicy.load(std::memory_order_relaxed);
}
int APS5_VABI sched_getscheduler_nid_postfix(int pid) {
    return sched_getscheduler_nid_no_patch(pid);
}


int APS5_VABI sched_setparam_nid_no_patch(int pid, const KernelSchedParam* param) {
    if (!param) return SchedFailure(PosixThread::GUEST_EFAULT);
    KernelSchedParam requested{};
    if (!GuestCopyIn_nid_no_patch(&requested, param, sizeof(requested))) return SchedFailure(PosixThread::GUEST_EFAULT);
    Pthread thread = nullptr;
    const auto live = SchedTarget(pid, thread, "sched_setparam");
    if (!live.owns_lock()) return SchedFailure(PosixThread::GUEST_ESRCH);
    const int policy = thread->schedPolicy.load(std::memory_order_relaxed);
    if (policy != GUEST_SCHED_FIFO && policy != GUEST_SCHED_RR)
        throw std::runtime_error("sched_setparam: the thread's policy " + std::to_string(policy) + " is neither SCHED_FIFO nor SCHED_RR, for which the answer of a PS5 is unmeasured");
    if (!InSchedRange(policy, requested.sched_priority)) return SchedFailure(PosixThread::GUEST_EPERM);
    thread->priority.store(requested.sched_priority, std::memory_order_relaxed);
    ApplyHostThreadPriority(thread, requested.sched_priority);
    return 0;
}
int APS5_VABI sched_setparam_nid_postfix(int pid, const KernelSchedParam* param) {
    return sched_setparam_nid_no_patch(pid, param);
}


int APS5_VABI pthread_getprio_nid_no_patch(Pthread thread) {
    if (!thread) {
        *__error_nid_postfix() = PosixThread::GUEST_EINVAL;
        return -1;
    }
    const auto lock = LockLiveGuestThread(thread);
    if (!lock.owns_lock()) {
        *__error_nid_postfix() = PosixThread::GUEST_ESRCH;
        return -1;
    }
    return thread->priority.load(std::memory_order_relaxed);
}
int APS5_VABI pthread_getprio_nid_postfix(Pthread thread) {
    return pthread_getprio_nid_no_patch(thread);
}


int APS5_VABI pthread_getaffinity_np_nid_no_patch(Pthread thread, std::size_t cpusetSize, void* cpuset) {
    if (!thread) return PosixThread::GUEST_EINVAL;
    if (cpusetSize < sizeof(KernelCpumask) || cpusetSize > 16) return GUEST_ERANGE;
    if (!cpuset) return PosixThread::GUEST_EFAULT;
    KernelCpumask mask = 0;
    const int result = scePthreadGetaffinity(thread, &mask);
    if (result != 0) return PosixThread::ToErrno(result);
    std::array<std::uint8_t, GUEST_CPUSET_BYTES> buffer{};
    std::memcpy(buffer.data(), &mask, sizeof(mask));
    if (!GuestCopyOut_nid_no_patch(cpuset, buffer.data(), cpusetSize)) return PosixThread::GUEST_EFAULT;
    return 0;
}
int APS5_VABI pthread_getaffinity_np_nid_postfix(Pthread thread, std::size_t cpusetSize, void* cpuset) {
    return pthread_getaffinity_np_nid_no_patch(thread, cpusetSize, cpuset);
}


int APS5_VABI pthread_setaffinity_np_nid_no_patch(Pthread thread, std::size_t cpusetSize, const void* cpuset) {
    constexpr int GuestEdeadlk = 11;
    if (thread != scePthreadSelf()) {
        if (!thread) return PosixThread::GUEST_EINVAL;
        if (!GuestThreadIsLive(thread)) return PosixThread::GUEST_ESRCH;
    }
    if (cpusetSize < sizeof(KernelCpumask) || cpusetSize > 16) return GUEST_ERANGE;
    if (!cpuset) return PosixThread::GUEST_EFAULT;
    std::array<std::uint8_t, 16> buffer{};
    if (!GuestCopyIn_nid_no_patch(buffer.data(), cpuset, cpusetSize)) return PosixThread::GUEST_EFAULT;
    for (std::size_t index = sizeof(KernelCpumask); index < cpusetSize; ++index) {
        if (buffer[index] != 0) return PosixThread::GUEST_EINVAL;
    }
    KernelCpumask requested = 0;
    std::memcpy(&requested, buffer.data(), sizeof(requested));
    const KernelCpumask affinity = requested & sceKernelGetAvailableCpumask();
    if (affinity == 0) return GuestEdeadlk;
    return PosixThread::ToErrno(scePthreadSetaffinity(thread, affinity));
}
int APS5_VABI pthread_setaffinity_np_nid_postfix(Pthread thread, std::size_t cpusetSize, const void* cpuset) {
    return pthread_setaffinity_np_nid_no_patch(thread, cpusetSize, cpuset);
}


int APS5_VABI pthread_join_nid_no_patch(Pthread thread, void** value) {
    return PosixThread::ToErrno(scePthreadJoin(thread, value));
}
int APS5_VABI pthread_join_nid_postfix(Pthread thread, void** value) {
    return pthread_join_nid_no_patch(thread, value);
}


int APS5_VABI pthread_timedjoin_np_nid_no_patch(Pthread thread, void** value, const KernelTimespec* abstime) {
    if (abstime == nullptr) return PosixThread::GUEST_EINVAL;
    KernelTimespec deadline{};
    if (!GuestCopyIn_nid_no_patch(&deadline, abstime, sizeof(deadline))) GuestFault_nid_no_patch(__func__);
    if (deadline.tv_sec < 0 || deadline.tv_nsec < 0 || deadline.tv_nsec >= 1000000000)
        return PosixThread::GUEST_EINVAL;
    return PosixThread::ToErrno(JoinThread_nid_no_patch(thread, value, &deadline));
}
int APS5_VABI pthread_timedjoin_np_nid_postfix(Pthread thread, void** value, const KernelTimespec* abstime) {
    return pthread_timedjoin_np_nid_no_patch(thread, value, abstime);
}


namespace {
struct RegisterPthreadOnLoad {
    RegisterPthreadOnLoad() {
        RegisterPthreadCreate_nid_no_patch(reinterpret_cast<PthreadCreateFn_nid_no_patch>(scePthreadCreate));
        RegisterPthreadJoin_nid_no_patch(reinterpret_cast<PthreadJoinFn_nid_no_patch>(pthread_join_nid_postfix));
        RegisterPthreadDetach_nid_no_patch(reinterpret_cast<PthreadDetachFn_nid_no_patch>(pthread_detach_nid_postfix));
        RegisterProcessorCount_nid_no_patch(static_cast<unsigned>(std::popcount(DEFAULT_THREAD_AFFINITY)));
        static const ThreadForwards_nid_no_patch forwards{
            reinterpret_cast<decltype(forwards.once)>(scePthreadOnce),
            reinterpret_cast<decltype(forwards.keyCreate)>(scePthreadKeyCreate),
            scePthreadKeyDelete,
            scePthreadGetspecific,
            scePthreadSetspecific,
            reinterpret_cast<decltype(forwards.equal)>(scePthreadEqual),
            reinterpret_cast<decltype(forwards.self)>(scePthreadSelf),
            scePthreadExit,
            reinterpret_cast<decltype(forwards.attrDetachState)>(scePthreadAttrGetdetachstate),
        };
        RegisterThreadForwards_nid_no_patch(&forwards);
        static const PthreadSyncForwards_nid_no_patch sync{
            reinterpret_cast<decltype(sync.mutexattrInit)>(scePthreadMutexattrInit),
            reinterpret_cast<decltype(sync.mutexattrSettype)>(scePthreadMutexattrSettype),
            reinterpret_cast<decltype(sync.mutexattrDestroy)>(scePthreadMutexattrDestroy),
            reinterpret_cast<decltype(sync.mutexInit)>(scePthreadMutexInit),
            reinterpret_cast<decltype(sync.mutexDestroy)>(scePthreadMutexDestroy),
            reinterpret_cast<decltype(sync.mutexLock)>(scePthreadMutexLock),
            reinterpret_cast<decltype(sync.mutexTrylock)>(scePthreadMutexTrylock),
            reinterpret_cast<decltype(sync.mutexUnlock)>(scePthreadMutexUnlock),
            reinterpret_cast<decltype(sync.condInit)>(scePthreadCondInit),
            reinterpret_cast<decltype(sync.condDestroy)>(scePthreadCondDestroy),
            reinterpret_cast<decltype(sync.condWait)>(scePthreadCondWait),
            reinterpret_cast<decltype(sync.condSignal)>(scePthreadCondSignal),
            reinterpret_cast<decltype(sync.condBroadcast)>(scePthreadCondBroadcast),
            reinterpret_cast<decltype(sync.rwlockInit)>(scePthreadRwlockInit),
            reinterpret_cast<decltype(sync.rwlockDestroy)>(scePthreadRwlockDestroy),
            reinterpret_cast<decltype(sync.rwlockRdlock)>(scePthreadRwlockRdlock),
            reinterpret_cast<decltype(sync.rwlockWrlock)>(scePthreadRwlockWrlock),
            reinterpret_cast<decltype(sync.rwlockTryrdlock)>(scePthreadRwlockTryrdlock),
            reinterpret_cast<decltype(sync.rwlockTrywrlock)>(scePthreadRwlockTrywrlock),
            reinterpret_cast<decltype(sync.rwlockTimedrdlock)>(scePthreadRwlockTimedrdlock),
            reinterpret_cast<decltype(sync.rwlockTimedwrlock)>(scePthreadRwlockTimedwrlock),
            reinterpret_cast<decltype(sync.rwlockUnlock)>(scePthreadRwlockUnlock),
            reinterpret_cast<decltype(sync.detach)>(scePthreadDetach),
            reinterpret_cast<decltype(sync.join)>(scePthreadJoin),
            scePthreadYield,
            reinterpret_cast<decltype(sync.mutexTimedlock)>(scePthreadMutexTimedlock),
            reinterpret_cast<decltype(sync.condTimedwait)>(scePthreadCondTimedwait),
            __pthread_cleanup_push_imp_nid_postfix,
            __pthread_cleanup_pop_imp_nid_postfix,
        };
        RegisterPthreadSyncForwards_nid_no_patch(&sync);
    }
};
const RegisterPthreadOnLoad gRegisterPthread;
}

int APS5_VABI pthread_rename_np_nid_no_patch(Pthread thread, const char* name) {
    return PosixThread::ToErrno(scePthreadRename(thread, name));
}
int APS5_VABI pthread_rename_np_nid_postfix(Pthread thread, const char* name) {
    return pthread_rename_np_nid_no_patch(thread, name);
}


int APS5_VABI pthread_getname_np_nid_no_patch(Pthread thread, char* name) {
    if (!thread) return PosixThread::GUEST_ESRCH;
    if (!name) return PosixThread::GUEST_EFAULT;
    auto registered = LockRegisteredGuestThread(thread);
    if (!registered) return PosixThread::GUEST_ESRCH;
    // A joined thread answers ESRCH on the console (PS5 firmware 13.60); the object is retained
    // after scePthreadJoin, so _joined tells it apart from a live thread.
    if (thread->_joined.load(std::memory_order_acquire)) return PosixThread::GUEST_ESRCH;
    registered.unlock();
    return PosixThread::ToErrno(scePthreadGetname(thread, name));
}
int APS5_VABI pthread_getname_np_nid_postfix(Pthread thread, char* name) {
    return pthread_getname_np_nid_no_patch(thread, name);
}


void APS5_VABI pthread_set_name_np_nid_no_patch(Pthread thread, const char* name) {
    const int result = scePthreadRename(thread, name != nullptr ? name : "");
    if (result != 0) *__error_nid_postfix() = PosixThread::ToErrno(result);
}
void APS5_VABI pthread_set_name_np_nid_postfix(Pthread thread, const char* name) {
    pthread_set_name_np_nid_no_patch(thread, name);
}


Pthread APS5_VABI pthread_self_nid_no_patch(void) {
    return scePthreadSelf();
}
Pthread APS5_VABI pthread_self_nid_postfix(void) {
    return pthread_self_nid_no_patch();
}


int APS5_VABI pthread_getthreadid_np_nid_no_patch(void) {
    return scePthreadGetthreadid();
}
int APS5_VABI pthread_getthreadid_np_nid_postfix(void) {
    return pthread_getthreadid_np_nid_no_patch();
}


int APS5_VABI pthread_equal_nid_no_patch(Pthread first, Pthread second) {
    return first == second;
}
int APS5_VABI pthread_equal_nid_postfix(Pthread first, Pthread second) {
    return pthread_equal_nid_no_patch(first, second);
}


int APS5_VABI pthread_getcpuclockid_nid_no_patch(Pthread thread, int* clockId) {
    constexpr int guestFault = 14;
    if (!thread) return PosixThread::GUEST_EINVAL;
    if (!clockId) return guestFault;
    const auto registered = LockRegisteredGuestThread(thread);
    if (!registered) return PosixThread::GUEST_ESRCH;
    const int id = GuestThreadCpuClockId(thread);
    if (!GuestCopyOut_nid_no_patch(clockId, &id, sizeof(id))) return guestFault;
    return 0;
}
int APS5_VABI pthread_getcpuclockid_nid_postfix(Pthread thread, int* clockId) {
    return pthread_getcpuclockid_nid_no_patch(thread, clockId);
}


int APS5_VABI sched_yield_nid_no_patch(void) {
    scePthreadYield();

    return 0;
}
int APS5_VABI sched_yield_nid_postfix(void) {
    return sched_yield_nid_no_patch();
}


int APS5_VABI pthread_cancel_nid_no_patch(Pthread thread) {
    return PosixThread::ToErrno(scePthreadCancel(thread));
}
int APS5_VABI pthread_cancel_nid_postfix(Pthread thread) {
    return pthread_cancel_nid_no_patch(thread);
}


int APS5_VABI pthread_setcancelstate_nid_no_patch(int state, int* old_state) {
    return PosixThread::ToErrno(scePthreadSetcancelstate(state, old_state));
}
int APS5_VABI pthread_setcancelstate_nid_postfix(int state, int* oldState) {
    return pthread_setcancelstate_nid_no_patch(state, oldState);
}


int APS5_VABI pthread_setcanceltype_nid_no_patch(int type, int* old_type) {
    return PosixThread::ToErrno(scePthreadSetcanceltype(type, old_type));
}
int APS5_VABI pthread_setcanceltype_nid_postfix(int type, int* oldType) {
    return pthread_setcanceltype_nid_no_patch(type, oldType);
}


int APS5_VABI pthread_setprio_nid_no_patch(Pthread thread, int prio) {
    return PosixThread::ToErrno(scePthreadSetprio(thread, prio));
}
int APS5_VABI pthread_setprio_nid_postfix(Pthread thread, int prio) {
    return pthread_setprio_nid_no_patch(thread, prio);
}


int APS5_VABI pthread_setschedparam_nid_no_patch(Pthread thread, int policy, const KernelSchedParam* param) {
    if (!thread) return PosixThread::GUEST_EINVAL;
    KernelSchedParam requested{};
    if (!GuestCopyIn_nid_no_patch(&requested, param, sizeof(requested))) {
        if (!LockLiveGuestThread(thread)) return PosixThread::GUEST_ESRCH;
        GuestFault_nid_no_patch(__func__);
    }
    return PosixThread::ToErrno(scePthreadSetschedparam(thread, policy, &requested));
}
int APS5_VABI pthread_setschedparam_nid_postfix(Pthread thread, int policy, const KernelSchedParam* param) {
    return pthread_setschedparam_nid_no_patch(thread, policy, param);
}


void APS5_VABI pthread_testcancel_nid_no_patch(void) {
    scePthreadTestcancel();

}
void APS5_VABI pthread_testcancel_nid_postfix(void) {
    pthread_testcancel_nid_no_patch();
}


void APS5_VABI pthread_yield_nid_no_patch(void) {
    scePthreadYield();

}
void APS5_VABI pthread_yield_nid_postfix(void) {
    pthread_yield_nid_no_patch();
}


unsigned int APS5_VABI sleep_nid_no_patch(unsigned int seconds) {
    ThreadCancel::Check();
    {
        const auto deadline = TimedWait::DeadlineNanos(static_cast<std::uint64_t>(seconds) * 1000000ULL);
        std::mutex mutex;
        TimedWait::Condition condition;
        std::unique_lock lock(mutex);
        while (!ThreadCancel::Requested()) {
            if (!ThreadCancel::Wait(condition, lock, deadline)) break;
        }
    }
    ThreadCancel::Check();
    return 0;
}
unsigned int APS5_VABI sleep_nid_postfix(unsigned int seconds) {
    return sleep_nid_no_patch(seconds);
}


}
