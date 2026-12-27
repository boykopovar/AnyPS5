#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/CreationMask.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

constexpr int GuestEnoent = 2;
constexpr int GuestEfault = 14;
constexpr int GuestEbusy = 16;
constexpr int GuestEexist = 17;
constexpr int GuestEinval = 22;
constexpr int GuestEnfile = 23;
constexpr int GuestEmfile = 24;
constexpr int GuestEnospc = 28;
constexpr int GuestEagain = 35;
constexpr int GuestEtimedout = 60;
constexpr int GuestEoverflow = 84;
constexpr int GuestOCreat = 0x0200;
constexpr int GuestOExcl = 0x0800;
constexpr std::size_t GuestPathMax = 1024;
constexpr unsigned SemValueMax = 0x7fffffffu;
constexpr std::size_t SemMax = 30;

struct Ksem {
    std::mutex lock;
    TimedWait::Condition available;
    std::uint16_t mode = 0;
    std::uint32_t user = 0;
    std::uint32_t group = 0;
    KernelTimespec born{};
    KernelTimespec accessed{};
    KernelTimespec changed{};
    unsigned count = 0;
    unsigned waiters = 0;
    bool named = false;
    std::atomic<bool> dead{false};
};

std::mutex g_ksemLock;
std::map<int, std::shared_ptr<Ksem>> g_ksems;
std::map<std::string, std::shared_ptr<Ksem>> g_named;

int Fail(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

KernelTimespec Timestamp() {
    KernelTimespec now{};
    clock_gettime_nid_postfix(0, &now);
    now.tv_nsec -= now.tv_nsec % 1000;
    return now;
}

#ifdef ANYPS5_KSEM_TESTING
std::atomic<void (*)(std::intptr_t)> g_afterFind{nullptr};
#endif

std::shared_ptr<Ksem> Find(std::intptr_t id) {
    if (id < 0 || id > INT_MAX) return {};
    std::shared_ptr<Ksem> ksem;
    {
        std::lock_guard lock(g_ksemLock);
        const auto found = g_ksems.find(static_cast<int>(id));
        if (found == g_ksems.end() || found->second->dead.load()) return {};
        ksem = found->second;
    }
#ifdef ANYPS5_KSEM_TESTING
    if (const auto hook = g_afterFind.exchange(nullptr)) hook(id);
#endif
    return ksem;
}

std::shared_ptr<Ksem> FindOpen(int descriptor) {
    std::lock_guard lock(g_ksemLock);
    const auto found = g_ksems.find(descriptor);
    if (found == g_ksems.end()) return {};
    return found->second;
}

std::size_t SemaphoreCount() {
    std::set<const Ksem*> semaphores;
    for (const auto& entry : g_ksems) semaphores.insert(entry.second.get());
    for (const auto& entry : g_named) semaphores.insert(entry.second.get());
    return semaphores.size();
}

int ReserveDescriptor() {
#ifdef _WIN32
    return ::_open("NUL", _O_RDONLY | _O_BINARY);
#else
    return ::open("/dev/null", O_RDONLY | O_CLOEXEC);
#endif
}

std::shared_ptr<Ksem> Create(unsigned value, unsigned mode, bool named) {
    auto ksem = std::make_shared<Ksem>();
    ksem->count = value;
    ksem->named = named;
    ksem->mode = static_cast<std::uint16_t>(mode & ~File::GetCreationMask_nid_no_patch() & 0777);
    ksem->user = static_cast<std::uint32_t>(getuid_nid_postfix());
    ksem->group = static_cast<std::uint32_t>(getgid_nid_postfix());
    ksem->born = ksem->accessed = ksem->changed = Timestamp();
    return ksem;
}

int PublishId(std::intptr_t* idp, int descriptor) {
    const std::intptr_t id = descriptor;
    return idp != nullptr && GuestCopyOut_nid_no_patch(idp, &id, sizeof(id)) ? 0 : GuestEfault;
}

int Discard(int descriptor, int error) {
    close_nid_postfix(descriptor);
    return Fail(error);
}

void DescriptorClosed(int descriptor) {
    std::lock_guard lock(g_ksemLock);
    g_ksems.erase(descriptor);
}

const bool g_observerRegistered = [] {
    RegisterDescriptorCloseObserver_nid_no_patch(DescriptorClosed);
    return true;
}();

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
#endif
    }
};

struct KsemWaiterExit {
    std::shared_ptr<Ksem>* owner;
    bool* cleaned;
};

void ReleaseKsemWaiterOnThreadExit(void* raw) {
    auto* context = static_cast<KsemWaiterExit*>(raw);
    std::shared_ptr<Ksem> ksem = std::move(*context->owner);
    if (!ksem) return;
    *context->cleaned = true;
    TimedWait::ReleaseAbandonedWaits();
    std::lock_guard lock(ksem->lock);
    --ksem->waiters;
    if (ksem->count > 0 && ksem->waiters > 0) ksem->available.NotifyOne();
}

int Wait(std::intptr_t id, bool once, const KernelTimespec* abstime) {
#ifndef _WIN32
    struct DeliverAfterReturn {
        ~DeliverAfterReturn() { TimedWait::DeliverDeferred(); }
    } deliverAfterReturn;
#endif
    auto ksem = Find(id);
    if (!ksem) return Fail(GuestEinval);
    WaitStateLock stateLock{ksem->lock};
    std::unique_lock lock(stateLock);
    if (ksem->dead.load()) return Fail(GuestEinval);
    ksem->accessed = Timestamp();
    if (ksem->count == 0) {
        if (once) return Fail(GuestEagain);
        ++ksem->waiters;
        bool cleanedUp = false;
        struct WaiterGuard {
            Ksem* ksem;
            bool* cleaned;
            ~WaiterGuard() {
                if (*cleaned) return;
                --ksem->waiters;
            }
        } waiterGuard{ksem.get(), &cleanedUp};
        KsemWaiterExit exitContext{&ksem, &cleanedUp};
        TimedWait::ThreadExitCleanup exitCleanup;
        exitCleanup.Register(ReleaseKsemWaiterOnThreadExit, &exitContext);
        bool ready = true;
        if (abstime == nullptr) {
            ksem->available.Wait(lock, [&] { return ksem->count > 0; });
        } else {
            const auto deadline = *abstime;
            while (ksem->count == 0) {
                KernelTimespec now{};
                clock_gettime_nid_postfix(0, &now);
                if (deadline.tv_sec < now.tv_sec || (deadline.tv_sec == now.tv_sec && deadline.tv_nsec <= now.tv_nsec)) {
                    ready = false;
                    break;
                }
                const auto seconds = static_cast<std::uint64_t>(deadline.tv_sec) - static_cast<std::uint64_t>(now.tv_sec);
                constexpr KernelUseconds maximum = std::numeric_limits<KernelUseconds>::max();
                KernelUseconds usec = maximum;
                if (seconds <= maximum / 1000000ULL + 1) {
                    const auto nanos = static_cast<std::int64_t>(seconds) * 1000000000 + deadline.tv_nsec - now.tv_nsec;
                    usec = static_cast<KernelUseconds>(std::min<std::int64_t>((nanos + 999) / 1000, maximum));
                }
                ksem->available.WaitUntil(lock, TimedWait::DeadlineNanos(usec));
            }
        }
        exitCleanup.Unregister();
        if (!ready) return Fail(GuestEtimedout);
    }
    --ksem->count;
    return 0;
}

}

bool IsKsemDescriptor(int descriptor) {
    std::lock_guard lock(g_ksemLock);
    return g_ksems.count(descriptor) != 0;
}

void DuplicateKsemDescriptor(int from, int to) {
    std::lock_guard lock(g_ksemLock);
    const auto found = g_ksems.find(from);
    if (found != g_ksems.end()) g_ksems[to] = found->second;
}

extern "C" bool IsKsemDescriptor_nid_no_patch(int descriptor) {
    std::lock_guard lock(g_ksemLock);
    return g_ksems.count(descriptor) != 0;
}

bool KsemStat(int descriptor, FileStat& status) {
    const auto ksem = FindOpen(descriptor);
    if (!ksem) return false;
    std::lock_guard lock(ksem->lock);
    status = {};
    status.st_mode = static_cast<std::uint16_t>(0100000 | ksem->mode);
    status.st_uid = ksem->user;
    status.st_gid = ksem->group;
    status.st_atim = ksem->accessed;
    status.st_mtim = ksem->born;
    status.st_ctim = ksem->changed;
    status.st_birthtim = ksem->born;
    return true;
}

bool KsemChangeMode(int descriptor, std::uint16_t mode) {
    const auto ksem = FindOpen(descriptor);
    if (!ksem) return false;
    std::lock_guard lock(ksem->lock);
    ksem->mode = static_cast<std::uint16_t>(mode & 0777);
    return true;
}

#ifdef ANYPS5_KSEM_TESTING
extern "C" unsigned KsemWaiterCountForTests_nid_no_patch(std::intptr_t id) {
    const auto ksem = Find(id);
    if (!ksem) return 0;
    std::lock_guard lock(ksem->lock);
    return ksem->waiters;
}

extern "C" void KsemAfterFindForTests_nid_no_patch(void (*hook)(std::intptr_t id)) {
    g_afterFind.store(hook);
}
#endif

extern "C" {

int APS5_VABI ksem_init_nid_postfix(std::intptr_t* idp, unsigned int value) {
    if (value > SemValueMax) return Fail(GuestEinval);
    const int descriptor = ReserveDescriptor();
    if (descriptor < 0) return Fail(GuestEnospc);
    if (const int error = PublishId(idp, descriptor)) return Discard(descriptor, error);
    auto ksem = Create(value, 0770, false);
    {
        std::lock_guard lock(g_ksemLock);
        if (SemaphoreCount() < SemMax) {
            g_ksems[descriptor] = std::move(ksem);
            return 0;
        }
    }
    return Discard(descriptor, GuestEnospc);
}

int APS5_VABI ksem_post_nid_postfix(std::intptr_t id) {
    const auto ksem = Find(id);
    if (!ksem) return Fail(GuestEinval);
    std::lock_guard lock(ksem->lock);
    if (ksem->dead.load()) return Fail(GuestEinval);
    if (ksem->count == SemValueMax) return Fail(GuestEoverflow);
    ++ksem->count;
    ksem->available.NotifyOne();
    ksem->changed = Timestamp();
    return 0;
}

int APS5_VABI ksem_wait_nid_postfix(std::intptr_t id) {
    return Wait(id, false, nullptr);
}

int APS5_VABI ksem_trywait_nid_postfix(std::intptr_t id) {
    return Wait(id, true, nullptr);
}

int APS5_VABI ksem_timedwait_nid_postfix(std::intptr_t id, const KernelTimespec* abstime) {
    KernelTimespec deadline{};
    if (abstime != nullptr) {
        if (!GuestCopyIn_nid_no_patch(&deadline, abstime, sizeof(deadline))) return Fail(GuestEfault);
        if (deadline.tv_nsec < 0 || deadline.tv_nsec >= 1000000000) return Fail(GuestEinval);
    }
    return Wait(id, false, abstime != nullptr ? &deadline : nullptr);
}

int APS5_VABI ksem_getvalue_nid_postfix(std::intptr_t id, int* value) {
    const auto ksem = Find(id);
    if (!ksem) return Fail(GuestEinval);
    int count = 0;
    {
        std::lock_guard lock(ksem->lock);
        if (ksem->dead.load()) return Fail(GuestEinval);
        count = static_cast<int>(ksem->count);
        ksem->accessed = Timestamp();
    }
    if (!GuestCopyOut_nid_no_patch(value, &count, sizeof(count))) return Fail(GuestEfault);
    return 0;
}

int APS5_VABI ksem_destroy_nid_postfix(std::intptr_t id) {
    const auto ksem = Find(id);
    if (!ksem || ksem->named) return Fail(GuestEinval);
    {
        std::lock_guard lock(ksem->lock);
        if (ksem->dead.load()) return Fail(GuestEinval);
        if (ksem->waiters != 0) return Fail(GuestEbusy);
        ksem->dead = true;
    }
    return close_nid_postfix(static_cast<int>(id));
}

int APS5_VABI ksem_open_nid_postfix(std::intptr_t* idp, const char* name, int oflag, std::uint16_t mode, unsigned int value) {
    if ((oflag & ~(GuestOCreat | GuestOExcl)) != 0) return Fail(GuestEinval);
    if (value > SemValueMax) return Fail(GuestEinval);
    const bool named = name != nullptr;
    const int descriptor = ReserveDescriptor();
    if (descriptor < 0) {
        if (!named) return Fail(GuestEnospc);
        return Fail(errno == ENFILE ? GuestEnfile : GuestEmfile);
    }
    if (const int error = PublishId(idp, descriptor)) return Discard(descriptor, error);
    std::string path;
    if (named) {
        if (const int error = CopyGuestString_nid_no_patch(name, GuestPathMax, path)) return Discard(descriptor, error);
        if (path.empty() || path.front() != '/') return Discard(descriptor, GuestEinval);
    }
    const int error = [&] {
        std::lock_guard lock(g_ksemLock);
        std::shared_ptr<Ksem> ksem;
        const auto found = named ? g_named.find(path) : g_named.end();
        if (found != g_named.end()) {
            if ((oflag & (GuestOCreat | GuestOExcl)) == (GuestOCreat | GuestOExcl)) return GuestEexist;
            ksem = found->second;
        } else {
            if (named && (oflag & GuestOCreat) == 0) return GuestEnoent;
            if (SemaphoreCount() >= SemMax) return named ? GuestEnfile : GuestEnospc;
            ksem = Create(value, mode, named);
            if (named) g_named.emplace(path, ksem);
        }
        g_ksems[descriptor] = std::move(ksem);
        return 0;
    }();
    return error == 0 ? 0 : Discard(descriptor, error);
}

int APS5_VABI ksem_close_nid_postfix(std::intptr_t id) {
    const auto ksem = Find(id);
    if (!ksem || !ksem->named) return Fail(GuestEinval);
    {
        std::lock_guard lock(g_ksemLock);
        const auto found = g_ksems.find(static_cast<int>(id));
        if (found == g_ksems.end() || found->second != ksem) return Fail(GuestEinval);
        g_ksems.erase(found);
    }
    return close_nid_postfix(static_cast<int>(id));
}

int APS5_VABI ksem_unlink_nid_postfix(const char* name) {
    std::string path;
    if (const int error = CopyGuestString_nid_no_patch(name, GuestPathMax, path)) return Fail(error);
    std::lock_guard lock(g_ksemLock);
    return g_named.erase(path) != 0 ? 0 : Fail(GuestEnoent);
}

}
