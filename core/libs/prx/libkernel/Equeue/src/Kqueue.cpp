#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/HostStreams.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

#include <algorithm>
#include <memory>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include "prx/libc/include/WindowsDescriptor.hpp"
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

constexpr int GUEST_EPERM = 1;
constexpr int GUEST_ENOENT = 2;
constexpr int GUEST_EBADF = 9;
constexpr int GUEST_EFAULT = 14;
constexpr int GUEST_EEXIST = 17;
constexpr int GUEST_ENODEV = 19;
constexpr int GUEST_EINVAL = 22;
constexpr int GUEST_ENFILE = 23;
constexpr int GUEST_EMFILE = 24;
constexpr int GUEST_EPIPE = 32;

constexpr int KQ_NEVENTS = 8;
constexpr int KQ_STACK_EVENTS = 64;
constexpr int KQ_MAX_SCAN = 1024;
constexpr std::int16_t EVFILT_AIO = -3;
constexpr std::int16_t EVFILT_PROC = -5;
constexpr std::int16_t EVFILT_SIGNAL = -6;
constexpr std::int16_t EVFILT_PROCDESC = -8;
constexpr std::int16_t EVFILT_FS = -9;
constexpr std::int16_t EVFILT_LIO = -10;
constexpr std::int16_t EVFILT_SENDFILE = -12;
constexpr std::uint32_t NOTE_EXIT = 0x80000000;
constexpr std::uint32_t NOTE_FFCTRLMASK = 0xc0000000;
constexpr std::uint32_t NOTE_FFLAGSMASK = 0x00ffffff;
constexpr std::uint32_t NOTE_FFAND = 0x40000000;
constexpr std::uint32_t NOTE_FFOR = 0x80000000;
constexpr std::uint32_t NOTE_FFCOPY = 0xc0000000;
constexpr std::uint32_t NOTE_TRIGGER = 0x01000000;
constexpr std::uint32_t NOTE_LOWAT = 0x0001;
constexpr std::uint32_t NOTE_FILE_POLL = 0x0002;
constexpr std::uint32_t NOTE_SECONDS = 0x0001;
constexpr std::uint32_t NOTE_MSECONDS = 0x0002;
constexpr std::uint32_t NOTE_USECONDS = 0x0004;
constexpr std::uint32_t NOTE_NSECONDS = 0x0008;
constexpr std::uint32_t NOTE_TIMER_PRECMASK = NOTE_SECONDS | NOTE_MSECONDS | NOTE_USECONDS | NOTE_NSECONDS;
constexpr std::uint16_t KNOTE_CLEARED_FLAGS = EV_ADD | EV_DELETE | EV_ENABLE | EV_DISABLE | EV_FORCEONESHOT;
constexpr std::uint64_t ZERO_TIMER_CHANGE_INTERVAL_NS = 100'000;

struct KqueueRegistry {
    std::mutex mutex;
    std::unordered_map<int, KernelEqueueRef> queues;
};

KqueueRegistry& Kqueues() {
    static auto* registry = new KqueueRegistry();
    return *registry;
}

std::mutex g_kqueueWatchMutex;

int PosixFailure(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

int GuestErrno(int sceError) {
    return sceError & 0xffff;
}

KernelEqueueRef FindKqueue(int descriptor) {
    std::lock_guard lock(Kqueues().mutex);
    const auto found = Kqueues().queues.find(descriptor);
    return found != Kqueues().queues.end() ? found->second : KernelEqueueRef{};
}

int ReserveDescriptor() {
#ifdef _WIN32
    return ::_open("NUL", _O_RDONLY | _O_BINARY);
#else
    return ::open("/dev/null", O_RDONLY | O_CLOEXEC);
#endif
}

std::optional<std::uint64_t> TimerPeriodNanos(std::int64_t data, std::uint32_t fflags) {
    std::uint64_t unit = 0;
    switch (fflags & NOTE_TIMER_PRECMASK) {
    case NOTE_SECONDS:
        unit = 1000000000ULL;
        break;
    case NOTE_MSECONDS:
    case 0:
        unit = 1000000ULL;
        break;
    case NOTE_USECONDS:
        unit = 1000ULL;
        break;
    case NOTE_NSECONDS:
        unit = 1;
        break;
    default:
        return std::nullopt;
    }
    const auto value = static_cast<std::uint64_t>(data);
    if (value > std::numeric_limits<std::uint64_t>::max() / unit) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return value * unit;
}

int DescriptorFilterError(int kqueueDescriptor, std::uintptr_t ident) {
    if (ident > static_cast<std::uintptr_t>(INT_MAX)) {
        return GUEST_EBADF;
    }
    const int descriptor = static_cast<int>(ident);
    if (GuestSockets::IsOpen(descriptor)) {
        return 0;
    }
    if (!DescriptorIsOpen_nid_no_patch(descriptor)) {
        return GUEST_EBADF;
    }
    return descriptor == kqueueDescriptor ? GUEST_EINVAL : 0;
}

bool MeasuredProcdescDescriptor(int descriptor) {
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    if (GuestSockets::IsOpen(descriptor) || KernelLookupSocketNative_nid_no_patch(descriptor, &owner, &native) || FindKqueue(descriptor)) {
        return true;
    }
    if (descriptor < 3 || File::IsRandomDevice(descriptor)) {
        return false;
    }
    if (File::IsArchivedFile(descriptor) || File::DirectoryDescriptorPath(descriptor)) {
        return true;
    }
#ifdef _WIN32
    const DWORD type = ::GetFileType(WindowsDescriptorHandle_nid_no_patch(descriptor));
    return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
#else
    struct stat status{};
    return ::fstat(descriptor, &status) == 0 && (S_ISREG(status.st_mode) || S_ISDIR(status.st_mode) || S_ISFIFO(status.st_mode) || S_ISSOCK(status.st_mode));
#endif
}

std::int64_t DescriptorLowWater(const KernelEvent& change) {
    if ((change.fflags & NOTE_LOWAT) == 0 || !GuestSockets::IsSocket(static_cast<int>(change.ident))) {
        return 0;
    }
    if (change.data > 1 && GuestSockets::Type(static_cast<int>(change.ident)) != 1) {
        NotImplemented_nid_no_patch("kevent: NOTE_LOWAT above 1 on a socket that is not a stream");
    }
    return change.data;
}

void RejectEdgeWriteMark(const KernelEvent& change, std::int64_t lowWater) {
    if (change.filter != EVFILT_WRITE || lowWater <= 1) {
        return;
    }
    const int family = GuestSockets::Family(static_cast<int>(change.ident));
    if ((family == 2 || family == 28) && GuestSockets::Type(static_cast<int>(change.ident)) == 1) {
        NotImplemented_nid_no_patch("kevent: EV_CLEAR EVFILT_WRITE with NOTE_LOWAT above 1 on a TCP socket");
    }
}

bool LowWaterAlwaysMet(const KernelEvent& change) {
    return (change.fflags & NOTE_LOWAT) != 0 && change.data < 1 && GuestSockets::IsSocket(static_cast<int>(change.ident));
}

int AddKnote(const KernelEqueueRef& queue, KernelEqueueEvent& event, const KernelEvent& change) {
    event.enabled = (change.flags & EV_DISABLE) == 0;
    return GuestErrno(queue->AddEvent(event, true));
}

int AddStandardInputKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    KernelEqueueEvent event{};
    event.event = change;
    event.event.flags = flags;
    event.event.fflags = 0;
    event.event.data = 0;
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

bool PollEdge(KernelEqueueEvent* e) {
    auto& watch = *static_cast<EdgeWatch::Watch*>(e->filter.data);
    const auto edge = watch.TakeEdge();
    if (!edge) {
        return false;
    }
    if (*edge) {
        watch.armed = true;
    }
    if (!watch.armed) {
        return false;
    }
    std::int64_t data = 0;
    bool eof = false;
    bool ready = GuestSockets::Ready(static_cast<int>(e->event.ident), e->event.filter == EVFILT_WRITE, &data, &eof);
    if (!*edge && watch.TakeEdge() == true) {
        ready = GuestSockets::Ready(static_cast<int>(e->event.ident), e->event.filter == EVFILT_WRITE, &data, &eof);
    }
    if (!ready) {
        if (!e->lowWaterAlwaysMet || GuestSockets::Listening(static_cast<int>(e->event.ident)) || (e->event.filter == EVFILT_WRITE && !GuestSockets::Sendable(static_cast<int>(e->event.ident)))) {
            watch.armed = false;
            return false;
        }
        data = 0;
        eof = false;
    }
    if (!eof && data < e->lowWater && !GuestSockets::Listening(static_cast<int>(e->event.ident))) {
        watch.armed = false;
        return false;
    }
    e->event.data = static_cast<intptr_t>(data);
    e->event.flags = static_cast<std::uint16_t>(eof ? (e->event.flags | EV_EOF) : (e->event.flags & ~EV_EOF));
    return true;
}

void ResetEdge(KernelEqueueEvent* e) {
    static_cast<EdgeWatch::Watch*>(e->filter.data)->armed = false;
    e->triggered = false;
}

bool WatchEdges(KernelEqueueEvent& event, bool socket) {
    const int descriptor = static_cast<int>(event.event.ident);
    auto watch = EdgeWatch::Watch::Open(socket ? GuestSockets::NativeDescriptor(descriptor) : descriptor, descriptor, event.event.filter == EVFILT_WRITE);
    if (!watch) {
        return false;
    }
    event.filter.data = watch.get();
    event.filter.waitDescriptor = watch->Descriptor();
    event.filter.owner = std::move(watch);
    event.filter.pollFunc = PollEdge;
    event.filter.resetFunc = ResetEdge;
    return true;
}

bool PollKqueue(KernelEqueueEvent* e) {
    const auto pending = e->filter.watched->CountTriggeredEvents();
    if (pending != 0) {
        e->event.data = static_cast<std::intptr_t>(pending);
    }
    return pending != 0;
}

struct ClearedKqueueNote {
    std::uint64_t seen = 0;
    bool active = false;
};

bool PollClearedKqueue(KernelEqueueEvent* e) {
    auto& note = *static_cast<ClearedKqueueNote*>(e->filter.data);
    const auto snapshot = e->filter.watched->SnapshotTriggered();
    if (snapshot.activations != note.seen) {
        note.seen = snapshot.activations;
        note.active = true;
    }
    if (snapshot.count == 0) {
        note.active = false;
    } else if (note.active) {
        e->event.data = static_cast<std::intptr_t>(snapshot.count);
    }
    return note.active;
}

void ResetClearedKqueue(KernelEqueueEvent* e) {
    static_cast<ClearedKqueueNote*>(e->filter.data)->active = false;
    e->triggered = false;
    e->event.fflags = 0;
    e->event.data = 0;
}

bool KqueueReaches(const KernelEqueueRef& from, const KernelEqueuePrivate* target, std::vector<const KernelEqueuePrivate*>& visited) {
    if (from.get() == target) {
        return true;
    }
    if (std::find(visited.begin(), visited.end(), from.get()) != visited.end()) {
        return false;
    }
    visited.push_back(from.get());
    for (const auto& next : from->WatchedQueues()) {
        if (KqueueReaches(next, target, visited)) {
            return true;
        }
    }
    return false;
}

int AddKqueueKnote(const KernelEqueueRef& queue, const KernelEqueueRef& watched, KernelEvent& change, std::uint16_t flags) {
    std::lock_guard lock(g_kqueueWatchMutex);
    std::vector<const KernelEqueuePrivate*> visited;
    if (KqueueReaches(watched, queue.get(), visited)) {
        NotImplemented_nid_no_patch("kevent: EVFILT_READ on a kqueue that watches the kqueue being registered on");
    }
    watched->MarkWatched();
    KernelEqueueEvent event{};
    event.event = change;
    event.event.flags = flags;
    event.event.fflags = 0;
    event.event.data = 0;
    event.filter.pollFunc = PollKqueue;
    event.filter.watched = watched;
    if ((flags & EV_CLEAR) != 0) {
        auto note = std::make_shared<ClearedKqueueNote>();
        const auto snapshot = watched->SnapshotTriggered();
        note->seen = snapshot.activations;
        note->active = snapshot.count != 0;
        event.event.data = static_cast<std::intptr_t>(snapshot.count);
        event.filter.data = note.get();
        event.filter.owner = std::move(note);
        event.filter.pollFunc = PollClearedKqueue;
        event.filter.resetFunc = ResetClearedKqueue;
    }
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

bool PollsFile(const KernelEvent& change) {
    return change.filter == EVFILT_READ && (change.fflags & NOTE_FILE_POLL) != 0;
}

int AddFileKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    if ((flags & EV_CLEAR) != 0) {
        NotImplemented_nid_no_patch(change.filter == EVFILT_READ ? "kevent: EV_CLEAR EVFILT_READ on a regular file" : "kevent: EV_CLEAR EVFILT_WRITE on a regular file");
    }
    auto event = EqueueFileEvent(static_cast<int>(change.ident), change.filter, flags, change.udata);
    event.lowWaterAlwaysMet = PollsFile(change);
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

int AddDescriptorKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    const int descriptor = static_cast<int>(change.ident);
    if (IsKsemDescriptor(descriptor) || File::IsSharedMemoryDescriptor_nid_no_patch(descriptor)) {
        change.fflags = 0;
        change.data = 0;
        return GUEST_EINVAL;
    }
    if (const auto watched = FindKqueue(descriptor)) {
        if (change.filter != EVFILT_READ) {
            return GUEST_EINVAL;
        }
        return AddKqueueKnote(queue, watched, change, flags);
    }
    if (File::IsRandomDevice(descriptor) || File::IsNullDevice(descriptor)) {
        change.fflags = 0;
        change.data = 0;
        return GUEST_ENODEV;
    }
    if (descriptor == 0 && change.filter == EVFILT_READ && File::IsHostStream(descriptor)) {
        return AddStandardInputKnote(queue, change, flags);
    }
    const bool socket = GuestSockets::IsSocket(descriptor);
    std::int64_t data = 0;
    bool eof = false;
    bool writable = false;
    const bool pipe = !socket && (change.filter == EVFILT_READ ? GuestSockets::PipeReadState(descriptor, &data, &eof) : GuestSockets::PipeWriteState(descriptor, &data, &eof, &writable));
    if (!socket && !pipe) {
        if (EqueueRegularFile(descriptor) && !IsJitSharedMemory(descriptor)) {
            return AddFileKnote(queue, change, flags);
        }
        NotImplemented_nid_no_patch(change.filter == EVFILT_READ ? "kevent: EVFILT_READ on a descriptor that is neither a socket, the read end of a pipe nor a regular file" : "kevent: EVFILT_WRITE on a descriptor that is neither a socket, the write end of a pipe nor a regular file");
    }
    if (pipe && change.filter == EVFILT_WRITE && eof) {
        return GUEST_EPIPE;
    }
    const auto lowWater = DescriptorLowWater(change);
    if ((flags & EV_CLEAR) != 0) {
#ifdef _WIN32
        if (socket && !GuestSockets::IsOpen(descriptor)) {
            NotImplemented_nid_no_patch("kevent: EV_CLEAR on a libSceNet socket on Windows");
        }
#endif
        RejectEdgeWriteMark(change, lowWater);
    }
    auto event = EqueueDescriptorEvent(descriptor, change.filter, flags, change.udata);
    event.lowWater = lowWater;
    event.lowWaterAlwaysMet = LowWaterAlwaysMet(change);
    if ((flags & EV_CLEAR) != 0 && !WatchEdges(event, socket)) {
        return GUEST_EBADF;
    }
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

int AddTimerKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    std::int64_t period = change.data;
    if (period < 0) {
        return GUEST_EINVAL;
    }
    if (period == 0 && (flags & EV_ONESHOT) == 0) {
        period = 1;
    }
    if ((change.fflags & ~NOTE_TIMER_PRECMASK) != 0) {
        return GUEST_EINVAL;
    }
    const auto periodNs = TimerPeriodNanos(period, change.fflags);
    if (!periodNs) {
        return GUEST_EINVAL;
    }
    const std::uint64_t now = KernelEqueuePrivate::MonotonicNs();
    KernelEqueueEvent event{};
    const bool periodOverflows = *periodNs == std::numeric_limits<std::uint64_t>::max();
    event.deadlineNs = periodOverflows && (flags & EV_ONESHOT) != 0 ? now : *periodNs <= std::numeric_limits<std::uint64_t>::max() - now ? now + *periodNs : std::numeric_limits<std::uint64_t>::max();
    event.intervalNs = (flags & EV_ONESHOT) != 0 ? 0 : *periodNs;
    event.event = change;
    event.event.flags = static_cast<std::uint16_t>(flags | EV_CLEAR);
    event.event.fflags = 0;
    event.event.data = 0;
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

int AddFsKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    KernelEqueueEvent event{};
    event.event = change;
    event.event.flags = static_cast<std::uint16_t>(flags | EV_CLEAR);
    event.event.fflags = 0;
    event.event.data = 0;
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

bool DefinedProcessChange(const KernelEqueueRef& queue, const KernelEvent& change) {
    if (queue->HasEvent(change.ident, change.filter)) {
        return (change.flags & EV_DELETE) != 0 || (change.fflags & ~NOTE_EXIT) == 0;
    }
    if ((change.flags & EV_ADD) == 0) {
        return true;
    }
    return change.ident == static_cast<std::uintptr_t>(getpid_nid_postfix()) && (change.fflags & ~NOTE_EXIT) == 0;
}

int AddProcessKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    KernelEqueueEvent event{};
    event.event = change;
    event.event.flags = static_cast<std::uint16_t>(flags | EV_CLEAR);
    event.event.fflags = 0;
    event.event.data = 0;
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

int AddSignalKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    KernelEqueueEvent event{};
    event.event = change;
    event.event.flags = static_cast<std::uint16_t>(flags | EV_CLEAR);
    event.event.fflags = 0;
    event.event.data = 0;
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

int AddUserKnote(const KernelEqueueRef& queue, KernelEvent& change, std::uint16_t flags) {
    KernelEqueueEvent event{};
    event.event = change;
    event.event.flags = flags;
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        if ((e->event.flags & EV_CLEAR) != 0) {
            e->triggered = false;
        }
    };
    change.fflags = 0;
    change.data = 0;
    return AddKnote(queue, event, change);
}

void TouchUserKnote(KernelEqueueEvent& event, KernelEvent& change) {
    if ((change.fflags & NOTE_TRIGGER) != 0) {
        event.triggered = true;
    }
    const std::uint32_t control = change.fflags & NOTE_FFCTRLMASK;
    change.fflags &= NOTE_FFLAGSMASK;
    if (control == NOTE_FFAND) {
        event.event.fflags &= change.fflags;
    } else if (control == NOTE_FFOR) {
        event.event.fflags |= change.fflags;
    } else if (control == NOTE_FFCOPY) {
        event.event.fflags = change.fflags;
    }
    event.event.data = change.data;
    if ((change.flags & EV_CLEAR) != 0) {
        event.triggered = event.forcedOneshot;
    }
}

int ModifyKnote(const KernelEqueueRef& queue, KernelEvent& change, bool setDefaultTimerPeriod = false);

int ModifyTimerKnote(const KernelEqueueRef& queue, KernelEvent& change) {
    const bool receipt = change.flags == (EV_ADD | EV_RECEIPT) && change.data > 0;
    if (!receipt && (change.flags & ~(EV_ADD | EV_ONESHOT | EV_ENABLE | EV_DISABLE)) != 0) {
        NotImplemented_nid_no_patch("kevent: unsupported flags for an EVFILT_TIMER change");
    }
    auto periodNs = TimerPeriodNanos(change.data, change.fflags);
    if (change.data < 0 || (change.fflags & ~NOTE_TIMER_PRECMASK) != 0 || !periodNs) {
        NotImplemented_nid_no_patch("kevent: re-adding an EVFILT_TIMER with a negative period or an unknown unit");
    }
    if (*periodNs == 0) {
        periodNs = ZERO_TIMER_CHANGE_INTERVAL_NS;
    }
    bool oneShot = false;
    bool overflow = false;
    const bool oneShotChange = (change.flags & EV_ONESHOT) != 0;
    const int error = GuestErrno(queue->EditEvent(change.ident, change.filter, [&change, &oneShot, &overflow, oneShotChange, periodNs, receipt](KernelEqueueEvent& event) {
        if (event.intervalNs == 0) {
            oneShot = !oneShotChange;
            return;
        }
        if ((event.enabled || receipt) && *periodNs > std::numeric_limits<std::uint64_t>::max() - event.deadlineNs) {
            overflow = true;
            return;
        }
        event.intervalNs = *periodNs;
        event.event.udata = change.udata;
    }));
    if (oneShot) {
        NotImplemented_nid_no_patch("kevent: re-adding a one-shot EVFILT_TIMER");
    }
    if (overflow) {
        NotImplemented_nid_no_patch("kevent: re-adding an EVFILT_TIMER with a period that overflows the armed expiry");
    }
    if (receipt) return error;
    change.fflags = 0;
    change.data = 0;
    if (error != 0 || (change.flags & (EV_ENABLE | EV_DISABLE)) == 0) {
        return error;
    }
    KernelEvent toggle = change;
    toggle.flags = static_cast<std::uint16_t>(change.flags & (EV_ENABLE | EV_DISABLE));
    return ModifyKnote(queue, toggle);
}

struct AioNote {
    std::uint64_t token = 0;
    std::int64_t error = 0;
};

void RetriggerAioKnote(KernelEqueueEvent& event) {
    if (!event.enabled || (event.event.flags & EV_EOF) == 0) {
        return;
    }
    event.event.data = static_cast<std::intptr_t>(static_cast<const AioNote*>(event.filter.data)->error);
    event.triggered = true;
}

int ModifyKnote(const KernelEqueueRef& queue, KernelEvent& change, bool setDefaultTimerPeriod) {
    if (change.filter == EVFILT_TIMER && ((change.flags & EV_ADD) != 0 || change.data != 0 || change.fflags != 0)) {
        NotImplemented_nid_no_patch("kevent: changing an existing EVFILT_TIMER");
    }
    const bool descriptor = change.filter == EVFILT_READ || change.filter == EVFILT_WRITE;
    const auto lowWater = descriptor ? DescriptorLowWater(change) : 0;
    const bool alwaysMet = descriptor && LowWaterAlwaysMet(change);
    if (change.filter == EVFILT_VNODE) {
        RequireVnodeNotes(change.fflags);
    }
    return GuestErrno(queue->EditEvent(change.ident, change.filter, [&change, descriptor, lowWater, alwaysMet, setDefaultTimerPeriod](KernelEqueueEvent& event) {
        if (event.filter.pollFunc == PollEdge) {
            RejectEdgeWriteMark(change, lowWater);
        }
        event.event.udata = change.udata;
        if (setDefaultTimerPeriod && event.intervalNs != 0) {
            event.intervalNs = ZERO_TIMER_CHANGE_INTERVAL_NS;
        }
        if (descriptor) {
            event.lowWater = lowWater;
            event.lowWaterAlwaysMet = event.filter.repoll ? PollsFile(change) : alwaysMet;
        }
        if ((change.flags & EV_ENABLE) != 0) {
            event.enabled = true;
        }
        if ((change.flags & EV_DISABLE) != 0) {
            event.enabled = false;
        }
        if ((change.flags & EV_FORCEONESHOT) != 0) {
            event.event.flags = static_cast<std::uint16_t>(event.event.flags | EV_ONESHOT);
            event.triggered = true;
            event.forcedOneshot = true;
        }
        if (event.enabled && event.filter.pollFunc == PollEdge) {
            static_cast<EdgeWatch::Watch*>(event.filter.data)->armed = true;
        }
        if (event.enabled && event.filter.pollFunc == PollClearedKqueue) {
            static_cast<ClearedKqueueNote*>(event.filter.data)->active = true;
        }
        if (change.filter == EVFILT_USER) {
            TouchUserKnote(event, change);
        } else if (change.filter == EVFILT_AIO) {
            RetriggerAioKnote(event);
        } else if (change.filter == EVFILT_VNODE) {
            SetVnodeNotes(event, change.fflags);
        }
    }));
}

#ifdef _WIN32
void DropReplacedWatch(const KernelEqueueRef& queue, const KernelEvent& change) {
    queue->DeleteEvent(change.ident, change.filter, [](const KernelEqueueEvent& event) {
        return event.filter.pollFunc == PollEdge && static_cast<const EdgeWatch::Watch*>(event.filter.data)->Replaced();
    });
}
#endif

int Register(const KernelEqueueRef& queue, int kqueueDescriptor, KernelEvent& change) {
    if ((change.flags & (EV_ENABLE | EV_DISABLE)) == (EV_ENABLE | EV_DISABLE)) {
        return GUEST_EINVAL;
    }
    if (change.filter > 0) {
        return GUEST_EINVAL;
    }
    const bool aioKnote = change.filter == EVFILT_AIO && queue->HasEvent(change.ident, EVFILT_AIO);
    if ((change.filter == EVFILT_AIO && !aioKnote) || change.filter == EVFILT_LIO || change.filter == EVFILT_SENDFILE) {
        if ((change.flags & EV_ADD) == 0) {
            return GUEST_ENOENT;
        }
        change.fflags = 0;
        change.data = 0;
        return GUEST_EPERM;
    }
    if (change.filter == EVFILT_PROCDESC) {
        if (const int error = DescriptorFilterError(kqueueDescriptor, change.ident)) {
            return error;
        }
        if ((change.flags & EV_ADD) == 0) {
            return GUEST_ENOENT;
        }
        if (File::IsRandomDevice(static_cast<int>(change.ident)) || File::IsNullDevice(static_cast<int>(change.ident))) {
            change.fflags = 0;
            change.data = 0;
            return GUEST_ENODEV;
        }
        if (!MeasuredProcdescDescriptor(static_cast<int>(change.ident))) {
            NotImplemented_nid_no_patch("kevent: EVFILT_PROCDESC on a kind of descriptor that was not measured");
        }
        change.fflags = 0;
        change.data = 0;
        return GUEST_EINVAL;
    }
    if (change.filter == EVFILT_PROC) {
        if (!DefinedProcessChange(queue, change)) {
            NotImplemented_nid_no_patch("kevent: EVFILT_PROC on another process or with notes other than NOTE_EXIT");
        }
    } else if (change.filter != EVFILT_READ && change.filter != EVFILT_WRITE && change.filter != EVFILT_VNODE && change.filter != EVFILT_TIMER && change.filter != EVFILT_USER && change.filter != EVFILT_FS && change.filter != EVFILT_SIGNAL && !aioKnote) {
        NotImplemented_nid_no_patch(("kevent: filter " + std::to_string(change.filter)).c_str());
    }
    if (change.filter == EVFILT_READ || change.filter == EVFILT_WRITE || change.filter == EVFILT_VNODE) {
        if (const int error = DescriptorFilterError(kqueueDescriptor, change.ident)) {
            return error;
        }
    }
#ifdef _WIN32
    if ((change.flags & EV_ADD) != 0 && (change.filter == EVFILT_READ || change.filter == EVFILT_WRITE)) {
        DropReplacedWatch(queue, change);
    }
#endif
    const KernelEvent requested = change;
    while (!queue->HasEvent(change.ident, change.filter)) {
        if ((change.flags & EV_ADD) == 0) {
            return GUEST_ENOENT;
        }
        const auto flags = static_cast<std::uint16_t>(change.flags & ~KNOTE_CLEARED_FLAGS);
        int error;
        if (change.filter == EVFILT_TIMER) {
            error = AddTimerKnote(queue, change, flags);
        } else if (change.filter == EVFILT_USER) {
            error = AddUserKnote(queue, change, flags);
        } else if (change.filter == EVFILT_FS) {
            error = AddFsKnote(queue, change, flags);
        } else if (change.filter == EVFILT_SIGNAL) {
            error = AddSignalKnote(queue, change, flags);
        } else if (change.filter == EVFILT_PROC) {
            error = AddProcessKnote(queue, change, flags);
        } else if (change.filter == EVFILT_VNODE) {
            const std::uint32_t notes = change.fflags;
            change.fflags = 0;
            change.data = 0;
            error = AddVnodeEvent(queue, static_cast<int>(change.ident), notes, flags, change.udata, (change.flags & EV_DISABLE) == 0);
        } else {
            error = AddDescriptorKnote(queue, change, flags);
        }
        if (error != GUEST_EEXIST) {
            return error;
        }
        change = requested;
    }
    if ((change.flags & EV_DELETE) != 0) {
        return GuestErrno(queue->DeleteEvent(change.ident, change.filter));
    }
    if (change.filter == EVFILT_TIMER && ((change.flags & EV_ADD) != 0 || change.data != 0 || change.fflags != 0)) {
        return ModifyTimerKnote(queue, change);
    }
    const bool setDefaultTimerPeriod = change.filter == EVFILT_TIMER && (change.flags & (EV_ENABLE | EV_DISABLE)) != 0;
    return ModifyKnote(queue, change, setDefaultTimerPeriod);
}

std::optional<std::uint64_t> ScanDeadline(const KernelTimespec& timeout) {
    if (timeout.tv_sec > INT32_MAX) {
        return std::nullopt;
    }
    const std::uint64_t span = static_cast<std::uint64_t>(timeout.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(timeout.tv_nsec);
    return TimedWait::NowNanos() + span;
}

}

bool IsKqueueDescriptor_nid_no_patch(int descriptor) {
    return static_cast<bool>(FindKqueue(descriptor));
}

int ReserveKqueueDescriptor() {
    return ReserveDescriptor();
}

void RegisterKqueueDescriptor(int descriptor, KernelEqueueRef queue) {
    std::lock_guard lock(Kqueues().mutex);
    Kqueues().queues[descriptor] = std::move(queue);
}

KernelEqueueRef FindKqueueDescriptor(int descriptor) {
    return FindKqueue(descriptor);
}

std::optional<bool> KqueueReadable(int descriptor) {
    const auto queue = FindKqueue(descriptor);
    if (!queue) return std::nullopt;
    return queue->HasTriggeredEvents();
}

void KqueueDescriptorClosed(int descriptor) {
    struct Snapshot {
        KernelEqueueRef closed;
        std::vector<KernelEqueueRef> queues;
        TimedWait::ThreadExitCleanup exitCleanup;
        static void ReleaseOnThreadExit(void* raw) {
            auto* self = static_cast<Snapshot*>(raw);
            TimedWait::ReleaseAbandonedWaits();
            self->closed.reset();
            std::vector<KernelEqueueRef>().swap(self->queues);
        }
    } snapshot;
    {
#ifndef _WIN32
        struct DeliverAfterUnlock {
            ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
        } deliverAfterUnlock;
        TimedWait::DeliveryDeferral deferral;
#endif
        std::lock_guard lock(Kqueues().mutex);
        const auto found = Kqueues().queues.find(descriptor);
        if (found != Kqueues().queues.end()) {
            snapshot.closed = std::move(found->second);
            Kqueues().queues.erase(found);
        }
        snapshot.queues.reserve(Kqueues().queues.size());
        for (const auto& [kqueueDescriptor, queue] : Kqueues().queues) {
            snapshot.queues.push_back(queue);
        }
        snapshot.exitCleanup.Register(&Snapshot::ReleaseOnThreadExit, &snapshot);
    }
    if (snapshot.closed) {
#ifndef _WIN32
        struct DeliverAfterClose {
            ~DeliverAfterClose() { TimedWait::DeliverDeferred(); }
        } deliverAfterClose;
        TimedWait::DeliveryDeferral deferral;
#endif
        snapshot.closed->Close();
        snapshot.closed.reset();
    }
    for (const auto& queue : snapshot.queues) {
        queue->RemoveDescriptorEvents(static_cast<std::uintptr_t>(descriptor));
    }
}

void KqueueSignalSent(int guest) {
    std::vector<KernelEqueueRef> queues;
    {
        std::lock_guard lock(Kqueues().mutex);
        for (const auto& [kqueueDescriptor, queue] : Kqueues().queues) {
            queues.push_back(queue);
        }
    }
    for (const auto& queue : queues) {
        queue->EditEvent(static_cast<std::uintptr_t>(guest), EVFILT_SIGNAL, [](KernelEqueueEvent& event) {
            ++event.event.data;
            event.triggered = true;
        });
    }
}

static std::vector<KernelEqueueRef> AllKqueues() {
    std::vector<KernelEqueueRef> queues;
    std::lock_guard lock(Kqueues().mutex);
    for (const auto& [kqueueDescriptor, queue] : Kqueues().queues) {
        queues.push_back(queue);
    }
    return queues;
}

static bool AioKnoteOf(const KernelEqueueEvent& event, std::uint64_t token) {
    return static_cast<const AioNote*>(event.filter.data)->token == token;
}

void QueueReadyNotesOfWatchedKqueues(std::uintptr_t ident) {
    if (!KernelEqueuePrivate::AnyWatched()) {
        return;
    }
    const int guestErrno = *__error_nid_postfix();
    const int hostErrno = errno;
    for (const auto& queue : AllKqueues()) {
        if (queue->Watched()) {
            queue->QueueReadyNotes(ident);
        }
    }
    errno = hostErrno;
    *__error_nid_postfix() = guestErrno;
}

int KqueueAddAio_nid_no_patch(int descriptor, std::uintptr_t ident, std::uint16_t flags, void* udata, std::uint64_t token) {
    const auto queue = FindKqueue(descriptor);
    if (!queue) {
        return GUEST_EBADF;
    }
    queue->DeleteEvent(ident, EVFILT_AIO);
    KernelEqueueEvent event{};
    event.event.ident = ident;
    event.event.filter = EVFILT_AIO;
    event.event.flags = flags;
    event.event.udata = udata;
    auto note = std::make_shared<AioNote>();
    note->token = token;
    event.filter.data = note.get();
    event.filter.owner = std::move(note);
    return GuestErrno(queue->AddEvent(event));
}

void KqueueAioDone_nid_no_patch(std::uintptr_t ident, std::uint64_t token, std::int64_t error) {
    for (const auto& queue : AllKqueues()) {
        queue->EditEvent(ident, EVFILT_AIO, [token, error](KernelEqueueEvent& event) {
            if (!AioKnoteOf(event, token)) {
                return;
            }
            static_cast<AioNote*>(event.filter.data)->error = error;
            event.event.data = static_cast<std::intptr_t>(error);
            event.event.flags = static_cast<std::uint16_t>(event.event.flags | EV_EOF);
            event.triggered = true;
        });
    }
}

void KqueueAioFree_nid_no_patch(std::uintptr_t ident, std::uint64_t token) {
    for (const auto& queue : AllKqueues()) {
        bool bound = false;
        queue->EditEvent(ident, EVFILT_AIO, [token, &bound](KernelEqueueEvent& event) { bound = AioKnoteOf(event, token); });
        if (bound) {
            queue->DeleteEvent(ident, EVFILT_AIO);
        }
    }
}

void KqueueDescriptorReadShut(int descriptor) {
    std::vector<KernelEqueueRef> queues;
    {
        std::lock_guard lock(Kqueues().mutex);
        for (const auto& [kqueueDescriptor, queue] : Kqueues().queues) {
            queues.push_back(queue);
        }
    }
    for (const auto& queue : queues) {
        queue->WakeReadWaiters(static_cast<std::uintptr_t>(descriptor));
    }
}

extern "C" {

int APS5_VABI kqueue_nid_postfix() {
    const int descriptor = ReserveDescriptor();
    if (descriptor < 0) {
        if (errno == EMFILE) return PosixFailure(GUEST_EMFILE);
        if (errno == ENFILE) return PosixFailure(GUEST_ENFILE);
        throw std::runtime_error(std::string(__func__) + ": reserving a descriptor failed, errno=" + std::to_string(errno));
    }
    auto queue = std::make_shared<KernelEqueuePrivate>(static_cast<KernelEqueue>(descriptor), true);
    queue->SetName("kqueue");
    std::lock_guard lock(Kqueues().mutex);
    Kqueues().queues[descriptor] = std::move(queue);
    return descriptor;
}

int APS5_VABI kevent_nid_postfix(int descriptor, const KernelEvent* changelist, int nchanges, KernelEvent* eventlist, int nevents, const KernelTimespec* timeout) {
    KernelTimespec limit{};
    if (timeout != nullptr) {
        if (!GuestCopyIn_nid_no_patch(&limit, timeout, sizeof(limit))) {
            return PosixFailure(GUEST_EFAULT);
        }
    }
    const auto queue = FindKqueue(descriptor);
    if (!queue) {
        return PosixFailure(GUEST_EBADF);
    }
    if (nevents < 0) {
        return PosixFailure(GUEST_EINVAL);
    }
    if (nchanges > 0 && changelist == nullptr) {
        return PosixFailure(GUEST_EFAULT);
    }
    QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(descriptor));
    int errors = 0;
    KernelEvent changes[KQ_NEVENTS];
    for (int copied = 0; copied < nchanges;) {
        const int batch = std::min(nchanges - copied, KQ_NEVENTS);
        if (!GuestCopyIn_nid_no_patch(changes, changelist + copied, static_cast<std::size_t>(batch) * sizeof(KernelEvent))) {
            return PosixFailure(GUEST_EFAULT);
        }
        copied += batch;
        for (int i = 0; i < batch; ++i) {
            KernelEvent& change = changes[i];
            if (change.filter == 0) {
                continue;
            }
            change.flags = static_cast<std::uint16_t>(change.flags & ~EV_SYSFLAGS);
            QueueReadyNotesOfWatchedKqueues(change.ident);
            const int error = Register(queue, descriptor, change);
            if (error == 0 && (change.flags & EV_RECEIPT) == 0) {
                continue;
            }
            if (nevents == 0) {
                return error == 0 ? 0 : PosixFailure(error);
            }
            change.flags = EV_ERROR;
            change.data = error;
            if (GuestCopyOut_nid_no_patch(eventlist, &change, sizeof(change))) {
                ++eventlist;
            }
            --nevents;
            ++errors;
        }
    }
    if (errors != 0) {
        return errors;
    }
    if (nevents == 0) {
        return 0;
    }
    std::optional<std::uint64_t> deadline;
    bool poll = false;
    if (timeout != nullptr) {
        if (limit.tv_sec < 0 || limit.tv_nsec < 0 || limit.tv_nsec >= 1000000000LL) {
            return PosixFailure(GUEST_EINVAL);
        }
        poll = limit.tv_sec == 0 && limit.tv_nsec == 0;
        if (!poll) {
            deadline = ScanDeadline(limit);
        }
    }
    KernelEvent scratch[KQ_STACK_EVENTS];
    std::unique_ptr<KernelEvent[]> heap;
    const int capacity = std::min(nevents, eventlist != nullptr ? KQ_MAX_SCAN : KQ_NEVENTS);
    KernelEvent* target = scratch;
    if (capacity > KQ_STACK_EVENTS) {
        heap.reset(new KernelEvent[static_cast<std::size_t>(capacity)]);
        target = heap.get();
    }
    const int count = poll ? queue->GetTriggeredEvents(target, capacity) : queue->WaitForEventsUntil(target, capacity, deadline.value_or(0));
    if (count < 0) {
        return PosixFailure(GuestErrno(count));
    }
    if (count > 0 && (eventlist == nullptr || !GuestCopyOut_nid_no_patch(eventlist, target, static_cast<std::size_t>(count) * sizeof(KernelEvent)))) {
        return PosixFailure(GUEST_EFAULT);
    }
    return count;
}

}
