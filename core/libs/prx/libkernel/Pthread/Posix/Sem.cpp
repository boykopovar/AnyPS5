#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "Common.hpp"
#include "../include/Cancel.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

// The guest sem_t is at least 8 bytes; its first word holds a pointer to the host semaphore.
struct PosixSemaphore {
    std::mutex lock;
    TimedWait::Condition available;
    std::atomic<std::uint64_t> state{0};
    unsigned int sleeping = 0;
    bool destroyed = false;
    bool named = false;

    ~PosixSemaphore() {
        std::lock_guard guard(lock);
    }
};

static constexpr int GUEST_ENOENT = 2;
static constexpr int GUEST_ENOMEM = 12;
static constexpr int GUEST_EEXIST = 17;
static constexpr int GUEST_EAGAIN = 35;
static constexpr int GUEST_ENAMETOOLONG = 63;
static constexpr int GUEST_EOVERFLOW = 84;
static constexpr unsigned int GUEST_SEM_VALUE_MAX = 0x7fffffffu;
static constexpr std::uint64_t SEM_COUNT_MASK = 0xffffffffull;
static constexpr std::uint64_t SEM_WAITER_UNIT = 1ull << 32;
static constexpr int GUEST_REALTIME_CLOCK = 0;
static constexpr int GUEST_O_CREAT = 0x200;
static constexpr int GUEST_O_EXCL = 0x800;
static constexpr std::size_t GUEST_PATH_MAX = 1024;
static constexpr std::size_t GUEST_NAME_MAX = 255;
static constexpr std::string_view NAMED_SEMAPHORE_PREFIX = "/tmp/SEMD";
static constexpr std::string_view NAMED_SEMAPHORE_FILE_PREFIX = "SEMD";

static int Fail(int error) {
    errno = error;
    return -1;
}

static PosixSemaphore* Get(void* sem) {
    if (!sem) return nullptr;
    PosixSemaphore* semaphore = nullptr;
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&semaphore, sem, sizeof(semaphore));
    errno = savedErrno;
    return ok ? semaphore : nullptr;
}

static void Leave(PosixSemaphore* semaphore, std::unique_lock<std::mutex>& lock) {
    const bool last = semaphore->destroyed && semaphore->sleeping == 0;
    lock.unlock();
    if (last) delete semaphore;
}

struct RetireSemaphore {
    void operator()(PosixSemaphore* semaphore) const {
        std::unique_lock lock(semaphore->lock);
        semaphore->destroyed = true;
        Leave(semaphore, lock);
    }
};

struct NamedSemaphoreMapping {
    PosixSemaphore* semaphore;
    std::uint64_t reserved;
};

struct NamedSemaphore {
    std::unique_ptr<PosixSemaphore, RetireSemaphore> semaphore;
    std::unique_ptr<NamedSemaphoreMapping> mapping;
    int openCount = 0;
};

struct NamedSemaphores {
    std::mutex lock;
    std::map<std::string, std::shared_ptr<NamedSemaphore>> linked;
    std::map<const void*, std::shared_ptr<NamedSemaphore>> open;
};

static NamedSemaphores& Named() {
    static NamedSemaphores named;
    return named;
}

static bool IsNamed(const void* sem) {
    auto& named = Named();
    std::lock_guard lock(named.lock);
    return named.open.count(sem) != 0;
}

static int CopyNamedPath(const char* function, const char* name, int notAbsolute, std::string& copy) {
    if (!name) throw std::invalid_argument(std::string(function) + ": null name");
    char first{};
    if (!GuestCopyIn_nid_no_patch(&first, name, 1)) return PosixThread::GUEST_EFAULT;
    if (first != '/') return notAbsolute;
    const auto maximum = GUEST_PATH_MAX - NAMED_SEMAPHORE_PREFIX.size() + 1;
    const int error = CopyGuestString_nid_no_patch(name, maximum, copy);
    if (error == GUEST_ENAMETOOLONG) return GUEST_ENAMETOOLONG;
    if (error == GUEST_ENOMEM) return GUEST_ENOMEM;
    if (error != 0) return PosixThread::GUEST_EFAULT;
    return 0;
}

static int NamedFileError(const char* function, const std::string& name, bool create) {
    const std::string_view file = std::string_view(name).substr(1);
    if (file.find('/') != std::string_view::npos) {
        if (!create) return GUEST_ENOENT;
        throw std::runtime_error(std::string(function) + ": the name " + name + " would resolve below /tmp, which is not modelled");
    }
    if (NAMED_SEMAPHORE_FILE_PREFIX.size() + file.size() > GUEST_NAME_MAX) return GUEST_ENAMETOOLONG;
    return 0;
}

static bool TryAcquire(PosixSemaphore* semaphore) {
    std::uint64_t current = semaphore->state.load(std::memory_order_acquire);
    while ((current & SEM_COUNT_MASK) != 0) {
        if (semaphore->state.compare_exchange_weak(
                current, current - 1, std::memory_order_acquire, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

static int WaitUntil(PosixSemaphore* semaphore, std::optional<std::uint64_t> deadlineNanos) {
    ThreadCancel::Check();
    if (TryAcquire(semaphore)) return 0;
    std::unique_lock lock(semaphore->lock);
    struct WaiterGuard {
        PosixSemaphore* semaphore;
        bool registered = false;

        explicit WaiterGuard(PosixSemaphore* sem) : semaphore(sem) {
            Register();
        }

        void Register() {
            if (!registered) {
                semaphore->state.fetch_add(SEM_WAITER_UNIT, std::memory_order_acq_rel);
                registered = true;
            }
        }

        void Retire() {
            if (registered) {
                semaphore->state.fetch_sub(SEM_WAITER_UNIT, std::memory_order_acq_rel);
                registered = false;
            }
        }

        ~WaiterGuard() {
            Retire();
        }

        WaiterGuard(const WaiterGuard&) = delete;
        WaiterGuard& operator=(const WaiterGuard&) = delete;
    } guard(semaphore);
    for (;;) {
        if (TryAcquire(semaphore)) {
            guard.Retire();
            Leave(semaphore, lock);
            return 0;
        }
        ++semaphore->sleeping;
        const bool signaled = ThreadCancel::Wait(semaphore->available, lock, deadlineNanos);
        --semaphore->sleeping;
        if (ThreadCancel::Requested()) {
            guard.Retire();
            semaphore->available.NotifyOne();
            Leave(semaphore, lock);
            ThreadCancel::Check();
            return 0;
        }
        if (!signaled) {
            const bool acquired = TryAcquire(semaphore);
            guard.Retire();
            Leave(semaphore, lock);
            return acquired ? 0 : Fail(PosixThread::GUEST_ETIMEDOUT);
        }
    }
}

extern "C" {

int APS5_VABI sem_init_nid_postfix(void* sem, int pshared, unsigned int value) {
    (void)pshared;
    if (!sem || value > GUEST_SEM_VALUE_MAX) return Fail(PosixThread::GUEST_EINVAL);
    auto semaphore = std::make_unique<PosixSemaphore>();
    semaphore->state.store(value, std::memory_order_relaxed);
    PosixSemaphore* raw = semaphore.get();
    if (!GuestCopyOut_nid_no_patch(sem, &raw, sizeof(raw))) return Fail(PosixThread::GUEST_EINVAL);
    semaphore.release();
    return 0;
}

int APS5_VABI sem_destroy_nid_postfix(void* sem) {
    auto* semaphore = Get(sem);
    if (!semaphore || IsNamed(sem)) return Fail(PosixThread::GUEST_EINVAL);
    PosixSemaphore* cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(sem, &cleared, sizeof(cleared))) return Fail(PosixThread::GUEST_EINVAL);
    RetireSemaphore{}(semaphore);
    return 0;
}

int APS5_VABI sem_wait_nid_postfix(void* sem) {
    auto* semaphore = Get(sem);
    if (!semaphore) return Fail(PosixThread::GUEST_EINVAL);
    return WaitUntil(semaphore, std::nullopt);
}

int APS5_VABI sem_trywait_nid_postfix(void* sem) {
    auto* semaphore = Get(sem);
    if (!semaphore) return Fail(PosixThread::GUEST_EINVAL);
    if (TryAcquire(semaphore)) return 0;
    return Fail(GUEST_EAGAIN);
}

int APS5_VABI sem_timedwait_nid_postfix(void* sem, const KernelTimespec* abstime) {
    auto* semaphore = Get(sem);
    if (!semaphore) return Fail(PosixThread::GUEST_EINVAL);
    ThreadCancel::Check();
    if (TryAcquire(semaphore)) return 0;
    if (!abstime) return WaitUntil(semaphore, std::nullopt);
    std::uint64_t deadlineNanos = 0;
    if (!PosixThread::AbsoluteDeadlineNanos(GUEST_REALTIME_CLOCK, abstime, &deadlineNanos)) return Fail(PosixThread::GUEST_EINVAL);
    return WaitUntil(semaphore, deadlineNanos);
}

int APS5_VABI sem_reltimedwait_np_nid_postfix(void* sem, uint32_t usec) {
    auto* semaphore = Get(sem);
    if (!semaphore) return Fail(PosixThread::GUEST_EINVAL);
    return WaitUntil(semaphore, TimedWait::DeadlineNanos(usec));
}

int APS5_VABI sem_post_nid_postfix(void* sem) {
    auto* semaphore = Get(sem);
    if (!semaphore) return Fail(PosixThread::GUEST_EINVAL);
    std::uint64_t current = semaphore->state.load(std::memory_order_relaxed);
    for (;;) {
        if ((current & SEM_COUNT_MASK) == GUEST_SEM_VALUE_MAX) return Fail(GUEST_EOVERFLOW);
        if ((current >> 32) != 0) break;
        if (semaphore->state.compare_exchange_weak(
                current, current + 1, std::memory_order_release, std::memory_order_relaxed)) {
            return 0;
        }
    }
    std::lock_guard lock(semaphore->lock);
    current = semaphore->state.load(std::memory_order_relaxed);
    for (;;) {
        if ((current & SEM_COUNT_MASK) == GUEST_SEM_VALUE_MAX) return Fail(GUEST_EOVERFLOW);
        if (semaphore->state.compare_exchange_weak(
                current, current + 1, std::memory_order_release, std::memory_order_relaxed)) {
            break;
        }
    }
    if ((current >> 32) != 0) semaphore->available.NotifyOne();
    return 0;
}

int APS5_VABI sem_getvalue_nid_postfix(void* sem, int* value) {
    auto* semaphore = Get(sem);
    if (!semaphore || !value) return Fail(PosixThread::GUEST_EINVAL);
    const int current = static_cast<int>(semaphore->state.load(std::memory_order_acquire) & SEM_COUNT_MASK);
    if (!GuestCopyOut_nid_no_patch(value, &current, sizeof(current))) return Fail(PosixThread::GUEST_EINVAL);
    return 0;
}

int APS5_VABI sem_setname_nid_postfix(void* sem, const char* name) {
    if (!sem) GuestFault_nid_no_patch(__func__);
    auto* semaphore = Get(sem);
    if (!semaphore) return Fail(GUEST_EAGAIN);
    std::lock_guard lock(semaphore->lock);
    if (semaphore->named) return Fail(GUEST_EAGAIN);
    if (!name) return Fail(PosixThread::GUEST_EINVAL);
    std::string copied;
    const int copyError = CopyGuestString_nid_no_patch(name, 32, copied);
    if (copyError == 63) return Fail(63);
    if (copyError != 0) return Fail(PosixThread::GUEST_EINVAL);
    semaphore->named = true;
    return 0;
}

void* APS5_VABI sem_open_nid_postfix(const char* name, int flags, ...) {
    std::string nameCopy;
    if (const int error = CopyNamedPath("sem_open", name, PosixThread::GUEST_EINVAL, nameCopy)) {
        Fail(error);
        return nullptr;
    }
    if ((flags & ~(GUEST_O_CREAT | GUEST_O_EXCL)) != 0) {
        Fail(PosixThread::GUEST_EINVAL);
        return nullptr;
    }
    unsigned int value = 0;
    if ((flags & GUEST_O_CREAT) != 0) {
#ifdef _WIN32
        __builtin_sysv_va_list arguments;
        __builtin_sysv_va_start(arguments, flags);
        static_cast<void>(__builtin_va_arg(arguments, int));
        value = static_cast<unsigned int>(__builtin_va_arg(arguments, int));
        __builtin_sysv_va_end(arguments);
#else
        std::va_list arguments;
        va_start(arguments, flags);
        static_cast<void>(va_arg(arguments, int));
        value = static_cast<unsigned int>(va_arg(arguments, int));
        va_end(arguments);
#endif
    }
    if (const int error = NamedFileError("sem_open", nameCopy, (flags & GUEST_O_CREAT) != 0)) {
        Fail(error);
        return nullptr;
    }
    auto& named = Named();
    std::lock_guard lock(named.lock);
    const std::string file(nameCopy.substr(1));
    std::shared_ptr<NamedSemaphore> object;
    if (const auto found = named.linked.find(file); found != named.linked.end()) {
        if ((flags & (GUEST_O_CREAT | GUEST_O_EXCL)) == (GUEST_O_CREAT | GUEST_O_EXCL)) {
            Fail(GUEST_EEXIST);
            return nullptr;
        }
        object = found->second;
    } else {
        if ((flags & GUEST_O_CREAT) == 0) {
            Fail(GUEST_ENOENT);
            return nullptr;
        }
        object = std::make_shared<NamedSemaphore>();
        object->semaphore.reset(new PosixSemaphore);
        object->semaphore->state.store(value & GUEST_SEM_VALUE_MAX, std::memory_order_relaxed);
        named.linked.emplace(file, object);
    }
    if (!object->mapping) {
        object->mapping = std::make_unique<NamedSemaphoreMapping>(NamedSemaphoreMapping{object->semaphore.get(), 0});
        named.open.emplace(object->mapping.get(), object);
    }
    ++object->openCount;
    return object->mapping.get();
}

int APS5_VABI sem_close_nid_postfix(void* sem) {
    if (!sem) throw std::invalid_argument("sem_close: null semaphore");
    auto& named = Named();
    std::lock_guard lock(named.lock);
    const auto found = named.open.find(sem);
    if (found == named.open.end()) return Fail(PosixThread::GUEST_EINVAL);
    const auto object = found->second;
    if (--object->openCount == 0) {
        named.open.erase(found);
        object->mapping.reset();
    }
    return 0;
}

int APS5_VABI sem_unlink_nid_postfix(const char* name) {
    std::string nameCopy;
    if (const int error = CopyNamedPath("sem_unlink", name, GUEST_ENOENT, nameCopy)) return Fail(error);
    if (const int error = NamedFileError("sem_unlink", nameCopy, false)) return Fail(error);
    auto& named = Named();
    std::lock_guard lock(named.lock);
    if (named.linked.erase(nameCopy.substr(1)) == 0) return Fail(GUEST_ENOENT);
    return 0;
}

}
