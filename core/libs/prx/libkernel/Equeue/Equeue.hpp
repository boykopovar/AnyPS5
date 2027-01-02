#ifndef CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EQUEUE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EQUEUE_HPP

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

static constexpr int16_t EVFILT_READ = -1;
static constexpr int16_t EVFILT_WRITE = -2;
static constexpr int16_t EVFILT_VNODE = -4;
static constexpr int16_t EVFILT_TIMER = -7;
static constexpr int16_t EVFILT_USER = -11;
static constexpr int16_t EVFILT_VIDEO_OUT = -13;
static constexpr int16_t EVFILT_HRTIMER = -15;
static constexpr int16_t EVFILT_AMPR = -25;

static constexpr uint16_t EV_ADD = 0x0001;
static constexpr uint16_t EV_DELETE = 0x0002;
static constexpr uint16_t EV_ENABLE = 0x0004;
static constexpr uint16_t EV_DISABLE = 0x0008;
static constexpr uint16_t EV_ONESHOT = 0x0010;
static constexpr uint16_t EV_CLEAR = 0x0020;
static constexpr uint16_t EV_RECEIPT = 0x0040;
static constexpr uint16_t EV_DISPATCH = 0x0080;
static constexpr uint16_t EV_FORCEONESHOT = 0x0100;
static constexpr uint16_t EV_SYSFLAGS = 0xF000;
static constexpr uint16_t EV_ERROR = 0x4000;
static constexpr uint16_t EV_EOF = 0x8000;

static constexpr int EQUEUE_OK = 0;

namespace GuestSockets { struct WakerState; }

struct KernelEqueueEvent;
class KernelEqueuePrivate;

using EqueueTriggerFunc = void (*)(KernelEqueueEvent* event, void* triggerData);
using EqueueResetFunc = void (*)(KernelEqueueEvent* event);
using EqueueDeleteFunc = void (*)(KernelEqueue eq, KernelEqueueEvent* event);
using EqueuePollFunc = bool (*)(KernelEqueueEvent* event);

struct KernelFilter {
    void* data = nullptr;
    std::shared_ptr<void> owner;
    EqueueTriggerFunc triggerFunc = nullptr;
    EqueueResetFunc resetFunc = nullptr;
    EqueueDeleteFunc deleteEventFunc = nullptr;
    EqueuePollFunc pollFunc = nullptr;
    int waitDescriptor = -1;
    bool repoll = false;
    std::shared_ptr<KernelEqueuePrivate> watched;
};

struct KernelEqueueEvent {
    bool triggered = false;
    bool forcedOneshot = false;
    bool enabled = true;
    bool queued = false;
    bool userActiveWhileDisabled = false;
    uint64_t deadlineNs = 0;
    uint64_t intervalNs = 0;
    std::int64_t lowWater = 0;
    bool lowWaterAlwaysMet = false;
    KernelEvent event;
    KernelFilter filter;
    std::deque<KernelEvent> pendingEvents;
};

class KernelEqueuePrivate {
public:
    static constexpr std::size_t kMaxPendingEvents = 64;

    explicit KernelEqueuePrivate(KernelEqueue handle, bool reportOncePerWait = false);
    ~KernelEqueuePrivate();

    KernelEqueuePrivate(const KernelEqueuePrivate&) = delete;
    KernelEqueuePrivate& operator=(const KernelEqueuePrivate&) = delete;

    KernelEqueue Handle() const { return m_handle; }
    const std::string& GetName() const { return m_name; }
    void SetName(std::string name) { m_name = std::move(name); }
    std::uint64_t DroppedPendingEvents() const { return m_droppedPendingEvents; }

    int AddEvent(const KernelEqueueEvent& event, bool onlyNew = false);
    int TriggerEvent(uintptr_t ident, int16_t filter, void* triggerData);
    int DeleteEvent(uintptr_t ident, int16_t filter, const std::function<bool(const KernelEqueueEvent&)>& matches = {});
    bool HasEvent(uintptr_t ident, int16_t filter);
    int EditEvent(uintptr_t ident, int16_t filter, const std::function<void(KernelEqueueEvent&)>& edit);
    int GetTriggeredEvents(KernelEvent* ev, int num);
    bool HasTriggeredEvents();
    std::size_t CountTriggeredEvents();
    struct TriggeredSnapshot {
        std::size_t count = 0;
        std::uint64_t activations = 0;
    };
    TriggeredSnapshot SnapshotTriggered();
    static bool AnyWatched();
    bool Watched() const { return m_watched.load(); }
    void MarkWatched();
    void QueueReadyNotes(std::uintptr_t ident);
    std::vector<std::shared_ptr<KernelEqueuePrivate>> WatchedQueues();
    int WaitForEvents(KernelEvent* ev, int num, uint32_t micros);
    int WaitForEventsUntil(KernelEvent* ev, int num, std::uint64_t deadlineNanos);
    void RemoveDescriptorEvents(uintptr_t ident);
    void WakeReadWaiters(uintptr_t ident);
    void Close();
    static uint64_t MonotonicNs();

private:
    struct WaitSet;
    void TriggerExpiredTimers(uint64_t nowNs);
    bool NextTimerWaitMicros(uint64_t nowNs, uint32_t* out) const;
    int CollectTriggered(KernelEvent* ev, int num);
    int CollectOncePerWait(KernelEvent* ev, int num);
    bool PollEvents(std::optional<std::uintptr_t> only = std::nullopt);
    void NoteActivated(KernelEqueueEvent& event);
    static bool ReportsOnceQueued(KernelEqueueEvent& event);
    static void KeepQueuedAfterReport(KernelEqueueEvent& event);
    void NoteDroppedPendingEvents(std::size_t dropped, const KernelEqueueEvent& ev);
    void MeasureFiles(std::unique_lock<std::mutex>& lock, std::optional<std::uintptr_t> only = std::nullopt);
    void WakePollers();
    void WaitForDescriptors(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineNanos);
    void GatherInterests(WaitSet& wait, GuestSockets::WakerState* waker, bool nested);
    static void GatherWatched(WaitSet& wait, const std::shared_ptr<KernelEqueuePrivate>& queue, GuestSockets::WakerState* waker);
    static void ReleaseWatched(WaitSet& wait, GuestSockets::WakerState* waker);

    std::list<KernelEqueueEvent> m_events;
    std::vector<std::weak_ptr<GuestSockets::WakerState>> m_pollers;
    std::vector<int> m_measuring;
    std::mutex m_mutex;
    std::condition_variable m_measured;
    TimedWait::Condition m_cond;
    std::string m_name;
    KernelEqueue m_handle;
    bool m_reportOncePerWait;
    bool m_closed = false;
    std::atomic<bool> m_watched{false};
    std::uint64_t m_activations = 0;
    std::uint64_t m_droppedPendingEvents = 0;
};

using KernelEqueueRef = std::shared_ptr<KernelEqueuePrivate>;
void EqueueDescriptorClosed(int descriptor);
void KqueueDescriptorClosed(int descriptor);
void EqueueDescriptorReadShut(int descriptor);
void KqueueDescriptorReadShut(int descriptor);
void KqueueSignalSent(int guest);
extern "C" bool IsKqueueDescriptor_nid_no_patch(int descriptor);
int ReserveKqueueDescriptor();
void RegisterKqueueDescriptor(int descriptor, KernelEqueueRef queue);
void DuplicateKqueueDescriptor(int from, int to);
KernelEqueueRef FindKqueueDescriptor(int descriptor);
extern "C" void RegisterDescriptorCloseObserver_nid_no_patch(void (*observer)(int descriptor));
extern "C" void RecordMessageQueueDescriptor_nid_no_patch(int descriptor);
extern "C" bool IsMessageQueueDescriptor_nid_no_patch(int descriptor);
void DuplicateMessageQueueDescriptor(int from, int to);
std::optional<bool> KqueueReadable(int descriptor);
void QueueReadyNotesOfWatchedKqueues(std::uintptr_t ident);
KernelEqueueEvent EqueueDescriptorEvent(int descriptor, int16_t filter, uint16_t flags, void* udata);
bool EqueueRegularFile(int descriptor);
KernelEqueueEvent EqueueFileEvent(int descriptor, int16_t filter, uint16_t flags, void* udata);
void RequireVnodeNotes(uint32_t fflags);
void SetVnodeNotes(KernelEqueueEvent& event, uint32_t fflags);
int AddVnodeEvent(const KernelEqueueRef& queue, int descriptor, uint32_t fflags, uint16_t flags, void* udata, bool enabled = true);
extern "C" {

KernelEqueueRef EqueuePin_nid_postfix(KernelEqueue eq);
int APS5_VABI EqueueAddEvent_nid_postfix(KernelEqueue eq, const KernelEqueueEvent& event);
int APS5_VABI EqueueTriggerEvent_nid_postfix(KernelEqueue eq, uintptr_t ident, int16_t filter, void* triggerData);
int APS5_VABI EqueueDeleteEvent_nid_postfix(KernelEqueue eq, uintptr_t ident, int16_t filter);

}

#endif
