#ifndef CORE_LIBS_PRX_LIBKERNEL_PTHREAD_PTHREAD_HPP
#define CORE_LIBS_PRX_LIBKERNEL_PTHREAD_PTHREAD_HPP

#include <sched.h>
#include "SceTypes.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <pthread.h>
#endif

#ifndef _WIN32
#include <pthread.h>
#endif

enum class MutexType : std::uint32_t {
    ErrorCheck = 1,
    Recursive = 2,
    Normal = 3,
    Adaptive = 4,
};

struct PthreadMutexattrPrivate {
    MutexType type;
    int protocol = 0;
    int ceiling = 0;
    int pshared = 0;
    int generation = 0;
};

constexpr int ADAPTIVE_MUTEX_SPINS = 2000;

struct PthreadMutexPrivate {
    std::recursive_timed_mutex _rmtx;
    std::timed_mutex _mtx;
    MutexType _type;
    std::atomic<std::thread::id> _owner;
    int _count;
    std::atomic<int> _spinloops = 0;
    std::atomic<int> _yieldloops = 0;
    int _protocol = 0;
    std::atomic<int> _ceiling{0};
    std::string _name;
    bool _named = false;

    PthreadMutexPrivate() : _type(MutexType::ErrorCheck), _owner(std::thread::id{}), _count(0) {}

    void SetType(MutexType type) {
        _type = type;
        _spinloops = type == MutexType::Adaptive ? ADAPTIVE_MUTEX_SPINS : 0;
    }
};

struct PthreadRwlockattrPrivate {
    int type;
};

inline PthreadRwlockattr const DESTROYED_RWLOCKATTR = reinterpret_cast<PthreadRwlockattr>(std::uintptr_t{1});

struct alignas(64) PthreadRwlockPrivate {
    static constexpr std::uint64_t WRITER_BIT = 1ULL << 0;
    static constexpr std::uint64_t RBIAS_BIT = 1ULL << 1;
    static constexpr std::uint64_t REVOKING_BIT = 1ULL << 2;
    static constexpr unsigned READER_SHIFT = 3;
    static constexpr std::uint64_t READER_ONE = 1ULL << READER_SHIFT;
    static constexpr std::uint64_t READER_MASK = ((1ULL << 22) - 1ULL) << READER_SHIFT;
    static constexpr unsigned WWAIT_SHIFT = 25;
    static constexpr std::uint64_t WWAIT_ONE = 1ULL << WWAIT_SHIFT;
    static constexpr std::uint64_t WWAIT_MASK = ((1ULL << 14) - 1ULL) << WWAIT_SHIFT;
    static constexpr unsigned RWAIT_SHIFT = 39;
    static constexpr std::uint64_t RWAIT_ONE = 1ULL << RWAIT_SHIFT;
    static constexpr std::uint64_t RWAIT_MASK = ((1ULL << 14) - 1ULL) << RWAIT_SHIFT;
    static constexpr unsigned WAKER_SHIFT = 53;
    static constexpr std::uint64_t WAKER_ONE = 1ULL << WAKER_SHIFT;
    static constexpr std::uint64_t WAKER_MASK = ((1ULL << 10) - 1ULL) << WAKER_SHIFT;
    static constexpr std::uint64_t DRAINING_BIT = 1ULL << 63;

    std::atomic<std::uint64_t> _state{0};
    std::atomic<std::uint64_t> _writer{0};
    std::atomic<std::uint32_t> _biasCooldown{4};
#ifdef __linux__
    std::atomic<std::uint32_t> _writerWake{0};
    std::atomic<std::uint32_t> _readerWake{0};
#else
    std::mutex _waitMutex;
    TimedWait::Condition _writerChanged;
    TimedWait::Condition _readerChanged;
#endif
    std::atomic_flag _nameLock{};
    bool _named = false;
    std::string _name;
};

struct PthreadCondattrPrivate {
    int _clockid;
    int _pshared = 0;
};

struct PthreadCondPrivate {
    std::shared_ptr<TimedWait::Condition> _cv = std::make_shared<TimedWait::Condition>();
    int _clockid = 0;
    std::string _name;
    bool _named = false;
};

struct PthreadSemPrivate {
    std::mutex _mutex;
    TimedWait::Condition _cv;
    int _count = 0;
    int _waiters = 0;
    bool _destroyed = false;

    explicit PthreadSemPrivate(unsigned int value) : _count(static_cast<int>(value)) {}
};

static constexpr KernelCpumask DEFAULT_THREAD_AFFINITY = 0x1FFF;
static constexpr int DEFAULT_THREAD_PRIORITY = 700;
static constexpr std::uint32_t CPU_CLOCK_BIT = 0x80000000u;
static constexpr std::uint32_t CPU_CLOCK_PROCESS_BIT = 0x40000000u;
static constexpr std::uint32_t CPU_CLOCK_ID_MASK = ~(CPU_CLOCK_BIT | CPU_CLOCK_PROCESS_BIT);
static constexpr int GUEST_EXPLICIT_SCHED = 0;
static constexpr int GUEST_INHERIT_SCHED = 4;
static constexpr int GUEST_SCOPE_PROCESS = 0;
static constexpr int GUEST_SCOPE_SYSTEM = 2;
static constexpr std::size_t GUEST_DEFAULT_GUARD_SIZE = 0x4000;

inline int GuestCpuFromHost(unsigned hostCpu, KernelCpumask threadAffinity) {
    KernelCpumask mask = threadAffinity & DEFAULT_THREAD_AFFINITY;
    if (mask == 0) mask = DEFAULT_THREAD_AFFINITY;
    for (auto skip = hostCpu % static_cast<unsigned>(std::popcount(mask)); skip != 0; --skip) mask &= mask - 1;
    return std::countr_zero(mask);
}

struct PthreadAttrPrivate {
    void* stackAddress = nullptr;
    std::size_t _stacksize;
    int _detachstate;
    int _schedpriority;
    int _schedpolicy;
    int _inheritsched;
    bool _createSuspended = false;
    KernelCpumask _affinity = ~KernelCpumask{0};
    bool _affinityExplicit = false;
    std::size_t _guardsize = GUEST_DEFAULT_GUARD_SIZE;
    int _solosched = 0;
    int _scope = GUEST_SCOPE_SYSTEM;
};

inline std::atomic<std::int64_t> nextThreadId{100000};

struct PthreadPrivate {
    std::int64_t tid = nextThreadId.fetch_add(1, std::memory_order_relaxed);
#ifdef _WIN32
    void* nativeHandle = nullptr;
    bool hostAdopted = false;
#else
    pthread_t hostThread{};
#endif
    std::thread::id threadId;
    std::atomic<unsigned> references{2};
    std::atomic<bool> inWait{false};
    std::atomic<int> pendingException{0};
    std::atomic<bool> suspended{false};
    bool createdSuspended = false;
    std::atomic<int> schedPolicy{1};
    int inheritSched = 4;
    void* wakeEvent = nullptr;
    void* stackAddress = nullptr;
    std::size_t stackSize = 0;
    std::atomic<int> waitCount{0};
    std::atomic<KernelCpumask> affinity{DEFAULT_THREAD_AFFINITY};
    std::atomic<bool> explicitAffinity{false};
    std::atomic<int> priority{DEFAULT_THREAD_PRIORITY};
    int scope = GUEST_SCOPE_SYSTEM;
    std::size_t guardSize = GUEST_DEFAULT_GUARD_SIZE;
    int cpuClockThread = 0;
    bool cpuClockRetired = false;
    std::atomic<bool> initialThread{false};
#ifndef _WIN32
#ifdef __APPLE__
    unsigned hostMachThread = 0;
#else
    clockid_t hostCpuClock{};
#endif
    bool hostCpuClockBound = false;
    void* guestStack = nullptr;
    std::size_t guestStackBytes = 0;
    int hostTid = 0;
#endif
    std::mutex nameLock;
    std::string name;
    std::atomic<bool> _finished;
    void* _retval;
    std::atomic<bool> _detached;
    bool _adopted;
    Pthread* _handleStorage;
    std::atomic<bool> _joined;
        bool _joining = false;
    std::mutex _join_mtx;
    TimedWait::Condition _join_cv;
#ifdef _WIN32
    std::condition_variable _collected_cv;
#endif
    std::atomic<bool> cancelPending{false};
    std::mutex cancelLock;
    TimedWait::Condition* cancelWait = nullptr;
    bool cancelWaitExiting = false;
    std::uint32_t hostMxcsr = 0x1f80;

    explicit PthreadPrivate(const PthreadAttrPrivate* attr = nullptr);
    ~PthreadPrivate();
    static void* operator new(std::size_t bytes);
    static void operator delete(void* pointer) noexcept;
    PthreadPrivate(const PthreadPrivate&) = delete;
    PthreadPrivate& operator=(const PthreadPrivate&) = delete;
};

bool GuestThreadStack(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end);
bool GuestThreadStackHostRangeOverlaps(std::uintptr_t start, std::uintptr_t end);
void NoteGuestStackProtection(std::uintptr_t start, std::size_t bytes, bool readWrite);
#ifdef _WIN32
bool ReplaceGuestThreadStack(std::uintptr_t start, std::size_t bytes, bool readWrite, const std::function<bool()>& replace);
#endif
int GuestThreadCpuClockId(const PthreadPrivate* thread);
bool GuestThreadCpuNanos(int cpuClockThread, std::uint64_t* nanos);
bool GuestProcessCpuTimes_nid_no_patch(std::uint64_t* userNanos, std::uint64_t* systemNanos);
bool SetLiveGuestThreadsAffinity(KernelCpumask mask);
KernelCpumask LiveGuestThreadsAffinity();
KernelCpumask GuestProcessCpusetAffinity();
bool SetLiveGuestProcessCpuset(KernelCpumask mask);
enum class GuestCpusetTarget { Missing, Root, Process, Other };
GuestCpusetTarget FindGuestCpuset(std::int64_t id);
bool GuestThreadIsLive(const PthreadPrivate* thread);
std::unique_lock<std::mutex> LockMainGuestThread_nid_no_patch(PthreadPrivate*& thread);
std::unique_lock<std::mutex> LockLiveGuestThread(const PthreadPrivate* thread);
std::unique_lock<std::mutex> LockRegisteredGuestThread(const PthreadPrivate* thread);
extern "C" int ResumeGuestThread_nid_no_patch(PthreadPrivate* thread);
#ifdef _WIN32
extern "C" void DeliverPendingException_nid_no_patch(PthreadPrivate* thread);
#endif
extern "C" void ResumeAllGuestThreads_nid_no_patch();
bool LiveGuestThreadExists(std::int64_t tid);
extern "C" bool LiveGuestThreadName_nid_no_patch(std::int64_t tid, char* name, std::size_t capacity);
struct LiveGuestThreadName {
    std::int64_t tid;
    std::string name;
};
std::vector<LiveGuestThreadName> LiveGuestThreadNames();
bool GetLiveGuestThreadAffinity_nid_no_patch(std::int64_t tid, KernelCpumask& mask);
bool GetLiveGuestThreadSched_nid_no_patch(std::int64_t tid, int& policy, int& priority);
bool SetLiveGuestThreadSched_nid_no_patch(std::int64_t tid, int policy, int priority);
int SetLiveGuestThreadAffinity_nid_no_patch(std::int64_t tid, KernelCpumask mask);
void ApplyHostThreadPriority(PthreadPrivate* thread, int priority);
extern "C" std::size_t GetDefaultStackSize_nid_no_patch();
extern "C" bool SetDefaultStackSize_nid_no_patch(std::size_t size);
#if defined(__linux__)
extern "C" [[noreturn]] void APS5_VABI EnterGuestMainStack_nid_no_patch(void* arguments, void (APS5_VABI* entry)(void*));
#endif

#endif
