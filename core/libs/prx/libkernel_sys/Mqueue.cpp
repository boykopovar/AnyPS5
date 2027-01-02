#include "prx/libkernel/include/LibKernelSysProviders.hpp"
#include "SceTypes.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel_sys/MqueueWait.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include <atomic>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

constexpr int GuestEnoent = 2;
constexpr int GuestEbadf = 9;
constexpr int GuestEfault = 14;
constexpr int GuestEexist = 17;
constexpr int GuestEinval = 22;
constexpr int GuestEnfile = 23;
constexpr int GuestEmfile = 24;
constexpr int GuestEagain = 35;
constexpr int GuestEmsgsize = 40;
constexpr int GuestEtimedout = 60;
constexpr int GuestEnametoolong = 63;
constexpr int GuestClockRealtime = 0;
constexpr int GuestOAccmode = 0x0003;
constexpr int GuestOWronly = 0x0001;
constexpr int GuestORdwr = 0x0002;
constexpr int GuestONonblock = 0x0004;
constexpr int GuestOCreat = 0x0200;
constexpr int GuestOExcl = 0x0800;
constexpr int GuestOExec = 0x00040000;
constexpr std::int64_t MaxMessages = 100;
constexpr std::int64_t MaxMessageSize = 16384;
constexpr std::int64_t DefaultMessages = 10;
constexpr std::int64_t DefaultMessageSize = 1024;
constexpr unsigned PriorityMax = 64;
constexpr std::size_t NameBytes = 256;
constexpr std::int64_t MaxQueues = 100;
constexpr std::size_t StackMessageBytes = 1024;
constexpr std::size_t DirectOpenLimit = 4096;

struct PooledBuffer {
    std::uint32_t capacity = 0;
    std::unique_ptr<char[]> data;
};

struct Message {
    unsigned priority = 0;
    std::uint32_t size = 0;
    std::uint32_t capacity = 0;
    std::unique_ptr<char[]> data;
};

std::atomic<std::int64_t> g_liveQueues{0};

struct Queue {
    Queue() { ++g_liveQueues; }
    ~Queue() { --g_liveQueues; }
    std::mutex lock;
    TimedWait::Condition readable;
    TimedWait::Condition writable;
    std::int64_t maxmsg = DefaultMessages;
    std::int64_t msgsize = DefaultMessageSize;
    std::vector<Message> messages;
    std::vector<PooledBuffer> freeBuffers;
    std::size_t head = 0;

    std::size_t Count() const {
        return messages.size() - head;
    }

    Message TakeEntry(std::size_t length, unsigned priority, const char* source, PooledBuffer& scratch) {
        Message entry;
        entry.priority = priority;
        entry.size = static_cast<std::uint32_t>(length);
        if (length == 0) return entry;
        if (scratch.data) {
            entry.capacity = scratch.capacity;
            entry.data = std::move(scratch.data);
            return entry;
        }
        while (!freeBuffers.empty()) {
            PooledBuffer pooled = std::move(freeBuffers.back());
            freeBuffers.pop_back();
            if (pooled.capacity >= length) {
                entry.capacity = pooled.capacity;
                entry.data = std::move(pooled.data);
                std::memcpy(entry.data.get(), source, length);
                return entry;
            }
        }
        entry.capacity = static_cast<std::uint32_t>(length);
        entry.data = std::make_unique_for_overwrite<char[]>(length);
        std::memcpy(entry.data.get(), source, length);
        return entry;
    }

    void RecycleBuffer(std::uint32_t capacity, std::unique_ptr<char[]> buffer) {
        if (!buffer || freeBuffers.size() >= static_cast<std::size_t>(maxmsg)) return;
        freeBuffers.push_back({capacity, std::move(buffer)});
    }
};

struct Open {
    std::shared_ptr<Queue> queue;
    int access = 0;
    bool nonblocking = false;
};

std::mutex g_mqueueLock;
std::vector<std::shared_ptr<Open>> g_directOpens;
std::vector<std::pair<int, std::shared_ptr<Open>>> g_overflowOpens;
std::vector<std::pair<std::string, std::shared_ptr<Queue>>> g_queues;

auto FindOverflowOpenSlot(int descriptor) {
    return std::lower_bound(g_overflowOpens.begin(), g_overflowOpens.end(), descriptor,
        [](const auto& entry, int key) { return entry.first < key; });
}

void SetOpenSlot(int descriptor, std::shared_ptr<Open> open) {
    if (descriptor >= 0 && static_cast<std::size_t>(descriptor) < DirectOpenLimit) {
        const auto index = static_cast<std::size_t>(descriptor);
        if (index >= g_directOpens.size()) g_directOpens.resize(index + 1);
        g_directOpens[index] = std::move(open);
        return;
    }
    const auto slot = FindOverflowOpenSlot(descriptor);
    if (slot != g_overflowOpens.end() && slot->first == descriptor) slot->second = std::move(open);
    else g_overflowOpens.emplace(slot, descriptor, std::move(open));
}

auto FindQueueSlot(std::string_view name) {
    return std::lower_bound(g_queues.begin(), g_queues.end(), name,
        [](const auto& entry, std::string_view key) { return entry.first < key; });
}

int Fail(int error) {
    *__error_nid_no_patch() = error;
    return -1;
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool ReadDeadline(const GuestTimespec* abstime, GuestTimespec& deadline) {
    return abstime == nullptr || CopyIn(&deadline, abstime, sizeof(deadline));
}

std::shared_ptr<Open> Find(int descriptor) {
    if (descriptor < 0) return {};
    std::lock_guard lock(g_mqueueLock);
    const auto index = static_cast<std::size_t>(descriptor);
    if (index < g_directOpens.size()) return g_directOpens[index];
    const auto found = FindOverflowOpenSlot(descriptor);
    return found != g_overflowOpens.end() && found->first == descriptor ? found->second : std::shared_ptr<Open>{};
}

int ReserveDescriptor() {
#ifdef _WIN32
    return ::_open("NUL", _O_RDONLY | _O_BINARY);
#else
    return ::open("/dev/null", O_RDONLY | O_CLOEXEC);
#endif
}

void DescriptorClosed(int descriptor) {
    if (descriptor < 0) return;
    std::lock_guard lock(g_mqueueLock);
    const auto index = static_cast<std::size_t>(descriptor);
    if (index < g_directOpens.size()) {
        g_directOpens[index].reset();
        return;
    }
    const auto found = FindOverflowOpenSlot(descriptor);
    if (found != g_overflowOpens.end() && found->first == descriptor) g_overflowOpens.erase(found);
}

const bool g_observerRegistered = [] {
    RegisterDescriptorCloseObserver_nid_no_patch(DescriptorClosed);
    return true;
}();

int CheckName(const char* path, std::string& name) {
    const int savedErrno = errno;
    const int error = CopyGuestString_nid_no_patch(path, NameBytes, name);
    errno = savedErrno;
    if (error != 0) return error;
    const std::string_view view = name;
    if (view.size() < 2 || view[0] != '/' || view.find('/', 1) != std::string_view::npos) return GuestEinval;
    return 0;
}

std::uint64_t MonotonicDeadline(const GuestTimespec* abstime) {
    KernelTimespec realtime{};
    clock_gettime_nid_no_patch(GuestClockRealtime, &realtime);
    return MqueueWait::MonotonicDeadline(abstime->seconds, abstime->nanoseconds, realtime.tv_sec, realtime.tv_nsec,
                                         TimedWait::NowNanos());
}

struct OpenWaitCleanup {
    std::shared_ptr<Open>* open;
    PooledBuffer* scratch;
};

static const auto ReleaseOpenOnThreadExit = [](void* argument) APS5_VABI {
    auto* context = static_cast<OpenWaitCleanup*>(argument);
    context->open->reset();
    if (context->scratch) context->scratch->data.reset();
};

class OpenWaitGuard {
public:
    explicit OpenWaitGuard(std::shared_ptr<Open>& open, PooledBuffer* scratch = nullptr) : context{&open, scratch} {
        __pthread_cleanup_push_imp_nid_no_patch(ReleaseOpenOnThreadExit, &context, &handler);
    }
    ~OpenWaitGuard() { __pthread_cleanup_pop_imp_nid_no_patch(0); }
    OpenWaitGuard(const OpenWaitGuard&) = delete;
    OpenWaitGuard& operator=(const OpenWaitGuard&) = delete;

private:
    OpenWaitCleanup context;
    CleanupHandler handler{};
};

template <typename Ready>
int WaitFor(std::shared_ptr<Open>& open, std::unique_lock<std::mutex>& lock, TimedWait::Condition& signal, const GuestTimespec* abstime, Ready ready, PooledBuffer* scratch = nullptr) {
    if (ready()) return 0;
    if (open->nonblocking) return GuestEagain;
    OpenWaitGuard guard(open, scratch);
    if (abstime == nullptr) {
        signal.Wait(lock, ready);
        return 0;
    }
    if (abstime->nanoseconds < 0 || abstime->nanoseconds >= 1000000000) return GuestEinval;
    const std::uint64_t deadline = MonotonicDeadline(abstime);
    return MqueueWait::WaitUntilMonotonic(
               deadline, ready, [] { return TimedWait::NowNanos(); },
               [&](std::uint64_t waitDeadline, const auto& predicate) {
                   return signal.WaitUntil(lock, waitDeadline, predicate);
               })
               ? 0
               : GuestEtimedout;
}

}

extern "C" {

int APS5_VABI kmq_open_nid_postfix(const char* path, int flags, unsigned int mode, const GuestMqAttr* attr) {
    (void)mode;
    if ((flags & GuestOAccmode) == GuestOAccmode || (flags & GuestOExec) != 0) return Fail(GuestEinval);
    const bool create = (flags & GuestOCreat) != 0;
    GuestMqAttr localAttr{};
    if (create && attr != nullptr) {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&localAttr, attr, sizeof(localAttr));
        errno = savedErrno;
        if (!copied) return Fail(GuestEfault);
        if (localAttr.maxmsg <= 0 || localAttr.maxmsg > MaxMessages) return Fail(GuestEinval);
        if (localAttr.msgsize <= 0 || localAttr.msgsize > MaxMessageSize) return Fail(GuestEinval);
    }
    std::string name;
    if (const int error = CheckName(path, name)) return Fail(error);
    std::lock_guard lock(g_mqueueLock);
    std::shared_ptr<Queue> queue;
    const auto found = FindQueueSlot(name);
    const bool exists = found != g_queues.end() && found->first == name;
    if (!exists) {
        if (!create) return Fail(GuestEnoent);
        if (g_liveQueues.load() >= MaxQueues) return Fail(GuestEnfile);
        queue = std::make_shared<Queue>();
        if (attr != nullptr) {
            queue->maxmsg = localAttr.maxmsg;
            queue->msgsize = localAttr.msgsize;
        }
    } else {
        if ((flags & (GuestOCreat | GuestOExcl)) == (GuestOCreat | GuestOExcl)) return Fail(GuestEexist);
        queue = found->second;
    }
    const int descriptor = ReserveDescriptor();
    if (descriptor < 0) return Fail(errno == ENFILE ? GuestEnfile : GuestEmfile);
    RecordMessageQueueDescriptor_nid_no_patch(descriptor);
    if (!exists) g_queues.emplace(found, std::string(name), queue);
    auto open = std::make_shared<Open>();
    open->queue = std::move(queue);
    open->access = flags & GuestOAccmode;
    open->nonblocking = (flags & GuestONonblock) != 0;
    SetOpenSlot(descriptor, std::move(open));
    return descriptor;
}

int APS5_VABI kmq_unlink_nid_postfix(const char* path) {
    std::string name;
    if (const int error = CheckName(path, name)) return Fail(error);
    std::lock_guard lock(g_mqueueLock);
    const auto found = FindQueueSlot(name);
    if (found == g_queues.end() || found->first != name) return Fail(GuestEnoent);
    g_queues.erase(found);
    return 0;
}

int APS5_VABI kmq_setattr_nid_postfix(int descriptor, const GuestMqAttr* attr, GuestMqAttr* oattr) {
    GuestMqAttr localAttr{};
    if (attr != nullptr) {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&localAttr, attr, sizeof(localAttr));
        errno = savedErrno;
        if (!copied) return Fail(GuestEfault);
        if ((localAttr.flags & ~static_cast<std::int64_t>(GuestONonblock)) != 0) return Fail(GuestEinval);
    }
    const auto open = Find(descriptor);
    if (!open) return Fail(GuestEbadf);
    std::lock_guard lock(open->queue->lock);
    if (oattr != nullptr) {
        const GuestMqAttr previous{open->nonblocking ? GuestONonblock : 0, open->queue->maxmsg, open->queue->msgsize,
                                   static_cast<std::int64_t>(open->queue->Count()), {}};
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(oattr, &previous, sizeof(previous));
        errno = savedErrno;
        if (!copied) return Fail(GuestEfault);
    }
    if (attr != nullptr) open->nonblocking = (localAttr.flags & GuestONonblock) != 0;
    return 0;
}

int APS5_VABI kmq_timedsend_nid_postfix(int descriptor, const char* message, std::size_t length, unsigned int priority, const GuestTimespec* abstime) {
    auto open = Find(descriptor);
    if (!open || (open->access != GuestOWronly && open->access != GuestORdwr)) return Fail(GuestEbadf);
    GuestTimespec deadline{};
    if (!ReadDeadline(abstime, deadline)) return Fail(GuestEfault);
    auto& queue = *open->queue;
    if (priority >= PriorityMax) return Fail(GuestEinval);
    if (length > static_cast<std::size_t>(queue.msgsize)) return Fail(GuestEmsgsize);
    std::array<char, StackMessageBytes> stackBuffer;
    PooledBuffer heapScratch{};
    const char* copiedSource = stackBuffer.data();
    if (length > 0) {
        char* copyDest = stackBuffer.data();
        if (length > StackMessageBytes) {
            heapScratch.capacity = static_cast<std::uint32_t>(length);
            heapScratch.data = std::make_unique_for_overwrite<char[]>(length);
            copyDest = heapScratch.data.get();
            copiedSource = copyDest;
        }
        if (!CopyIn(copyDest, message, length)) return Fail(GuestEfault);
    }
    std::unique_lock lock(queue.lock);
    const auto space = [&] { return static_cast<std::int64_t>(queue.Count()) < queue.maxmsg; };
    if (const int error = WaitFor(open, lock, queue.writable, abstime != nullptr ? &deadline : nullptr, space, &heapScratch)) return Fail(error);
    if (queue.head == queue.messages.size()) {
        queue.messages.clear();
        queue.head = 0;
    } else if (queue.head > 0 && queue.messages.size() >= static_cast<std::size_t>(queue.maxmsg)) {
        queue.messages.erase(queue.messages.begin(), queue.messages.begin() + static_cast<std::ptrdiff_t>(queue.head));
        queue.head = 0;
    }
    Message entry = queue.TakeEntry(length, priority, copiedSource, heapScratch);
    if (queue.head == queue.messages.size() || queue.messages.back().priority >= priority) {
        queue.messages.push_back(std::move(entry));
    } else {
        const auto first = queue.messages.begin() + static_cast<std::ptrdiff_t>(queue.head);
        const auto position = std::upper_bound(first, queue.messages.end(), priority,
            [](unsigned key, const Message& queued) { return key > queued.priority; });
        queue.messages.insert(position, std::move(entry));
    }
    queue.readable.NotifyOne();
    return 0;
}

std::int64_t APS5_VABI kmq_timedreceive_nid_postfix(int descriptor, char* buffer, std::size_t length, unsigned int* priority, const GuestTimespec* abstime) {
    auto open = Find(descriptor);
    if (!open || open->access == GuestOWronly) return Fail(GuestEbadf);
    GuestTimespec deadline{};
    if (!ReadDeadline(abstime, deadline)) return Fail(GuestEfault);
    auto& queue = *open->queue;
    if (length < static_cast<std::size_t>(queue.msgsize)) return Fail(GuestEmsgsize);
    if (buffer == nullptr) return Fail(GuestEfault);
    std::unique_lock lock(queue.lock);
    const auto available = [&] { return queue.Count() > 0; };
    if (const int error = WaitFor(open, lock, queue.readable, abstime != nullptr ? &deadline : nullptr, available)) return Fail(error);
    Message entry = std::move(queue.messages[queue.head++]);
    if (queue.head == queue.messages.size()) {
        queue.messages.clear();
        queue.head = 0;
    }
    std::array<char, StackMessageBytes> stackBuffer;
    const char* copySource = entry.data.get();
    if (entry.size > 0 && entry.size <= StackMessageBytes) {
        std::memcpy(stackBuffer.data(), entry.data.get(), entry.size);
        copySource = stackBuffer.data();
        queue.RecycleBuffer(entry.capacity, std::move(entry.data));
    }
    queue.writable.NotifyOne();
    lock.unlock();
    if (entry.size > 0 && !GuestCopyOut_nid_no_patch(buffer, copySource, entry.size)) return Fail(GuestEfault);
    if (priority != nullptr && !GuestCopyOut_nid_no_patch(priority, &entry.priority, sizeof(entry.priority))) return Fail(GuestEfault);
    return static_cast<std::int64_t>(entry.size);
}

std::size_t MqueueLiveQueuesForTest_nid_no_patch() {
    return static_cast<std::size_t>(g_liveQueues.load());
}

}
