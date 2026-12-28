#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "SceTypes.hpp"
#ifdef __linux__
#include "prx/libc/include/GuestAllocations.hpp"
#include <cerrno>
#include <atomic>
#include <cstdio>
#include <chrono>
#include <thread>
#include <string>
#include <vector>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#include "prx/libc/include/HostThreadLocal.hpp"
#include <atomic>
#include <chrono>
#include <thread>
#include <windows.h>
#include <psapi.h>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdlib>

extern "C" {

#ifdef __linux__

#endif
}

static constexpr int SCE_OK = 0;
static constexpr std::size_t FRAME_SIZE = 4096;
static constexpr std::size_t FRAME_MARGIN = 2 * FRAME_SIZE;
#if defined(__APPLE__) || defined(ANYPS5_ENABLE_ASAN)
static constexpr std::size_t LOCAL_SLACK = 2 * FRAME_SIZE;
#else
static constexpr std::size_t LOCAL_SLACK = FRAME_SIZE;
#endif
static constexpr std::size_t HOST_CALL_STACK = 256 * 1024;
static constexpr std::size_t STACK_SIZES[] = {16384, 65536, 1u << 20, 16u << 20};
#ifdef __linux__
static void* lastGuestStack = nullptr;
static std::size_t lastGuestStackSize = 0;
#endif

#ifdef __linux__
extern bool GuestThreadStackHostRangeOverlaps(std::uintptr_t start, std::uintptr_t end);
static std::atomic<unsigned> observedUnmaps{0};

static void ObserveUnmap(std::uintptr_t address, std::size_t bytes) {
    if (GuestThreadStackHostRangeOverlaps(address, address + bytes)) std::abort();
    observedUnmaps.fetch_add(1, std::memory_order_relaxed);
}
#endif

thread_local unsigned char threadLocalBlock[512 * 1024];

static void Require(bool value) { if (!value) std::abort(); }

static std::uintptr_t Descend(std::uintptr_t floor);
static std::uintptr_t (*volatile descend)(std::uintptr_t) = Descend;

static std::uintptr_t Descend(std::uintptr_t floor) {
    volatile unsigned char frame[FRAME_SIZE];
    frame[0] = 0x5a;
    frame[FRAME_SIZE - 1] = 0xa5;
    const auto here = reinterpret_cast<std::uintptr_t>(&frame[0]);
    const auto deepest = here < floor + FRAME_MARGIN ? here : descend(floor);
    Require(frame[0] == 0x5a && frame[FRAME_SIZE - 1] == 0xa5);
    return deepest;
}

static void* APS5_VABI Worker(void* arg) {
    const auto requested = *static_cast<const std::size_t*>(arg);
    threadLocalBlock[0] = 1;
    threadLocalBlock[sizeof(threadLocalBlock) - 1] = 2;

    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    Require(scePthreadAttrGet(scePthreadSelf(), &attr) == SCE_OK);
    void* address = nullptr;
    std::size_t size = 0;
    Require(scePthreadAttrGetstack(&attr, &address, &size) == SCE_OK);
#ifdef __linux__
    lastGuestStack = address;
    lastGuestStackSize = size;
#endif
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
    Require(size == requested);

    const auto begin = reinterpret_cast<std::uintptr_t>(address);
    const auto local = reinterpret_cast<std::uintptr_t>(&size);
    Require(local > begin && local < begin + size);
    Require(local - begin + LOCAL_SLACK >= requested);
    const auto deepest = Descend(begin);
    Require(deepest >= begin && deepest < begin + FRAME_MARGIN);
    const auto hostDeepest = descend(begin - HOST_CALL_STACK);
    Require(hostDeepest < begin - HOST_CALL_STACK + FRAME_MARGIN);

    Require(threadLocalBlock[0] == 1 && threadLocalBlock[sizeof(threadLocalBlock) - 1] == 2);
    return arg;
}

#ifdef __linux__
struct StackProbe {
    std::size_t requested = 0;
    std::uintptr_t stack = 0;
    std::uintptr_t markerAddress = 0;
    std::uintptr_t marker = 0;
    std::atomic<bool> done{false};
    int hostTid = 0;
};

static void* APS5_VABI RetainedStackWorker(void* opaque) {
    auto& probe = *static_cast<StackProbe*>(opaque);
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    Require(scePthreadAttrGet(scePthreadSelf(), &attr) == SCE_OK);
    void* address = nullptr;
    std::size_t size = 0;
    Require(scePthreadAttrGetstack(&attr, &address, &size) == SCE_OK);
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
    Require(size == probe.requested);
    probe.stack = reinterpret_cast<std::uintptr_t>(address);
    probe.markerAddress = probe.stack + size / 2;
    *reinterpret_cast<std::uintptr_t*>(probe.markerAddress) = probe.marker;
    Require(*reinterpret_cast<const std::uintptr_t*>(probe.markerAddress) == probe.marker);
    probe.hostTid = static_cast<int>(syscall(SYS_gettid));
    probe.done.store(true, std::memory_order_release);
    return nullptr;
}

static void WaitForProbe(StackProbe& probe) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!probe.done.load(std::memory_order_acquire)) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto task = "/proc/self/task/" + std::to_string(probe.hostTid);
    while (access(task.c_str(), F_OK) == 0) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void RequireCachedStackDiscarded(const StackProbe& probe) {
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(probe.markerAddress, false);
    Require(range != nullptr && range->readable && range->writable);
    Require(*reinterpret_cast<const std::uintptr_t*>(probe.markerAddress) == 0);
}

static bool ReusesOneOf(const StackProbe& probe, const StackProbe* previous, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) if (probe.stack == previous[i].stack) return true;
    return false;
}
#endif

#ifdef _WIN32
enum class ThreadEnd { Return, Exit, Cancel };

constexpr int THREAD_ENDS = 3;

struct EndedStack {
    ThreadEnd end = ThreadEnd::Return;
    std::uintptr_t start = 0;
    std::size_t size = 0;
    std::uintptr_t marker = 0;
    DWORD hostThread = 0;
    std::atomic<bool> done{false};
};

static std::atomic<int> threadObjectsDestroyed{0};
static std::atomic<DWORD> lastDestroyedOn{0};

struct ThreadObject {
    bool used = false;
    ~ThreadObject() {
        volatile char used[100000];
        for (std::size_t i = 0; i < sizeof(used); i += 4096) used[i] = 1;
        lastDestroyedOn.store(GetCurrentThreadId());
        threadObjectsDestroyed.fetch_add(1);
    }
};

static void* APS5_VABI EndedStackWorker(void* opaque) {
    auto& ended = *static_cast<EndedStack*>(opaque);
    PthreadAttr attr = nullptr;
    void* address = nullptr;
    HostThreadLocal<ThreadObject, ThreadObject>().used = true;
    ended.hostThread = GetCurrentThreadId();
    Require(scePthreadAttrInit(&attr) == SCE_OK && scePthreadAttrGet(scePthreadSelf(), &attr) == SCE_OK);
    Require(scePthreadAttrGetstack(&attr, &address, &ended.size) == SCE_OK && scePthreadAttrDestroy(&attr) == SCE_OK);
    ended.start = reinterpret_cast<std::uintptr_t>(address);
    *reinterpret_cast<std::uintptr_t*>(ended.start + ended.size / 2) = ended.marker;
    ended.done.store(true, std::memory_order_release);
    if (ended.end == ThreadEnd::Exit) scePthreadExit(nullptr);
    while (ended.end == ThreadEnd::Cancel) {
        scePthreadTestcancel();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return nullptr;
}

static Pthread StartEndedStack(EndedStack& ended, std::size_t stackSize) {
    PthreadAttr attr = nullptr;
    Pthread thread = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK && scePthreadAttrSetstacksize(&attr, stackSize) == SCE_OK);
    Require(scePthreadCreate(&thread, &attr, EndedStackWorker, &ended, nullptr) == SCE_OK && scePthreadAttrDestroy(&attr) == SCE_OK);
    if (ended.end == ThreadEnd::Cancel) {
        while (!ended.done.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(scePthreadCancel(thread) == SCE_OK);
    }
    return thread;
}

static bool StillReadable(const EndedStack& ended) {
    for (auto cursor = ended.start; cursor < ended.start + ended.size;) {
        MEMORY_BASIC_INFORMATION memory{};
        Require(VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) == sizeof(memory));
        if (memory.State != MEM_COMMIT || memory.Protect != PAGE_READWRITE) return false;
        cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
    }
    return *reinterpret_cast<const std::uintptr_t*>(ended.start + ended.size / 2) == ended.marker;
}

static void EndedStacksStayMapped() {
    constexpr std::size_t SmallStack = 81920;
    constexpr std::size_t LargeStack = 1u << 20;
    constexpr int LargeThreads = 80;
    constexpr int KeptThreads = 64;
    constexpr auto ExitTime = std::chrono::milliseconds(300);
    static EndedStack joined[THREAD_ENDS];
    static EndedStack detached[THREAD_ENDS];
    static EndedStack large[LargeThreads];
    for (int i = 0; i < THREAD_ENDS; ++i) {
        joined[i].end = detached[i].end = static_cast<ThreadEnd>(i);
        joined[i].marker = 0x77010000u + static_cast<unsigned>(i);
        detached[i].marker = 0x77020000u + static_cast<unsigned>(i);
    }
    for (auto& ended : joined) {
        const int before = threadObjectsDestroyed.load();
        Require(scePthreadJoin(StartEndedStack(ended, SmallStack), nullptr) == SCE_OK);
        Require(threadObjectsDestroyed.load() == before + 1 && lastDestroyedOn.load() == ended.hostThread);
    }
    const int before = threadObjectsDestroyed.load();
    for (auto& ended : detached) Require(scePthreadDetach(StartEndedStack(ended, SmallStack)) == SCE_OK);
    while (threadObjectsDestroyed.load() < before + THREAD_ENDS) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(ExitTime);
    Require(threadObjectsDestroyed.load() == before + THREAD_ENDS);
    for (const auto& ended : joined) Require(StillReadable(ended));
    for (const auto& ended : detached) Require(StillReadable(ended));
    for (int i = 0; i < LargeThreads; ++i) {
        large[i].marker = 0x77030000u + static_cast<unsigned>(i);
        Require(scePthreadJoin(StartEndedStack(large[i], LargeStack), nullptr) == SCE_OK);
    }
    int kept = 0;
    for (const auto& ended : large) kept += StillReadable(ended);
    Require(kept == KeptThreads);
    Require(!StillReadable(large[0]) && StillReadable(large[LargeThreads - 1]));
}

static void OversizedStackIsFreed() {
    constexpr std::size_t OversizedStack = 80u << 20;
    static EndedStack oversized;
    oversized.marker = 0x77050000u;
    Require(scePthreadJoin(StartEndedStack(oversized, OversizedStack), nullptr) == SCE_OK);
    Require(!StillReadable(oversized));
}

static void FailedThreadCreationFreesEndedStacks() {
    constexpr std::size_t SmallStack = 1u << 20;
    constexpr std::size_t LargeStack = 16u << 20;
    constexpr std::size_t CommitLeft = 8u << 20;
    constexpr int SmallThreads = 32;
    static EndedStack ended[SmallThreads];
    static EndedStack last;
    for (int i = 0; i < SmallThreads; ++i) {
        ended[i].marker = 0x77060000u + static_cast<unsigned>(i);
        Require(scePthreadJoin(StartEndedStack(ended[i], SmallStack), nullptr) == SCE_OK);
    }
    for (const auto& stack : ended) Require(StillReadable(stack));
    PROCESS_MEMORY_COUNTERS memory{};
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = memory.PagefileUsage + CommitLeft;
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    Require(job != nullptr && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)));
    Require(AssignProcessToJobObject(job, GetCurrentProcess()));
    last.marker = 0x7706ffffu;
    Require(scePthreadJoin(StartEndedStack(last, LargeStack), nullptr) == SCE_OK);
    for (const auto& stack : ended) Require(!StillReadable(stack));
    Require(StillReadable(last));
}
#endif

int main() {
#ifdef __linux__
    GuestAllocations::GuestAllocationsSetUnmapObserver_nid_postfix(&ObserveUnmap);
#endif
    for (auto stackSize : STACK_SIZES) {
        PthreadAttr attr = nullptr;
        Require(scePthreadAttrInit(&attr) == SCE_OK);
        Require(scePthreadAttrSetstacksize(&attr, stackSize) == SCE_OK);
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, &attr, Worker, &stackSize, nullptr) == SCE_OK);
        Require(scePthreadAttrDestroy(&attr) == SCE_OK);
        void* result = nullptr;
        Require(scePthreadJoin(thread, &result) == SCE_OK);
        Require(result == &stackSize);
#ifdef __linux__
        if (stackSize == STACK_SIZES[sizeof(STACK_SIZES) / sizeof(STACK_SIZES[0]) - 1]) {
            const auto pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
            const auto stackAddress = reinterpret_cast<std::uintptr_t>(lastGuestStack);
            const auto firstPageAddress = stackAddress - stackAddress % pageSize;
            const auto leadingBytes = stackAddress - firstPageAddress;
            const auto pageCount = (leadingBytes + lastGuestStackSize + pageSize - 1) / pageSize;
            std::vector<unsigned char> residency(pageCount);
            if (mincore(reinterpret_cast<void*>(firstPageAddress), pageCount * pageSize, residency.data()) == 0) {
                for (std::size_t page = 0; page < pageCount; ++page)
                    Require((residency[page] & 1u) == 0);
            } else {
                Require(errno == ENOMEM);
            }
        }
#endif
    }
#ifdef __linux__
    constexpr std::size_t JoinedStackSize = 81920;
    StackProbe joined[6];
    for (std::size_t i = 0; i < 6; ++i) {
        joined[i].requested = JoinedStackSize;
        joined[i].marker = 0x77000000u + i;
        PthreadAttr attr = nullptr;
        Require(scePthreadAttrInit(&attr) == SCE_OK);
        Require(scePthreadAttrSetstacksize(&attr, JoinedStackSize) == SCE_OK);
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, &attr, RetainedStackWorker, &joined[i], nullptr) == SCE_OK);
        Require(scePthreadAttrDestroy(&attr) == SCE_OK);
        Require(scePthreadJoin(thread, nullptr) == SCE_OK);
        RequireCachedStackDiscarded(joined[i]);
    }
    StackProbe joinedReuse;
    joinedReuse.requested = JoinedStackSize;
    joinedReuse.marker = 0x7700ffffu;
    PthreadAttr joinedAttr = nullptr;
    Require(scePthreadAttrInit(&joinedAttr) == SCE_OK);
    Require(scePthreadAttrSetstacksize(&joinedAttr, JoinedStackSize) == SCE_OK);
    Pthread joinedThread = nullptr;
    Require(scePthreadCreate(&joinedThread, &joinedAttr, RetainedStackWorker, &joinedReuse, nullptr) == SCE_OK);
    Require(scePthreadAttrDestroy(&joinedAttr) == SCE_OK);
    Require(scePthreadJoin(joinedThread, nullptr) == SCE_OK);
    Require(ReusesOneOf(joinedReuse, joined, 6));
    RequireCachedStackDiscarded(joinedReuse);

    constexpr std::size_t DetachedStackSize = 114688;
    StackProbe detached[5];
    for (std::size_t i = 0; i < 5; ++i) {
        detached[i].requested = DetachedStackSize;
        detached[i].marker = 0x77300000u + i;
        PthreadAttr attr = nullptr;
        Require(scePthreadAttrInit(&attr) == SCE_OK);
        Require(scePthreadAttrSetstacksize(&attr, DetachedStackSize) == SCE_OK);
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, &attr, RetainedStackWorker, &detached[i], nullptr) == SCE_OK);
        Require(scePthreadAttrDestroy(&attr) == SCE_OK);
        Require(scePthreadDetach(thread) == SCE_OK);
        WaitForProbe(detached[i]);
    }
    StackProbe detachedReuse;
    detachedReuse.requested = DetachedStackSize;
    detachedReuse.marker = 0x7730ffffu;
    PthreadAttr detachedAttr = nullptr;
    Require(scePthreadAttrInit(&detachedAttr) == SCE_OK);
    Require(scePthreadAttrSetstacksize(&detachedAttr, DetachedStackSize) == SCE_OK);
    Pthread detachedThread = nullptr;
    Require(scePthreadCreate(&detachedThread, &detachedAttr, RetainedStackWorker, &detachedReuse, nullptr) == SCE_OK);
    Require(scePthreadAttrDestroy(&detachedAttr) == SCE_OK);
    Require(scePthreadJoin(detachedThread, nullptr) == SCE_OK);
    for (const auto& probe : detached) RequireCachedStackDiscarded(probe);
    Require(ReusesOneOf(detachedReuse, detached, 5));
    RequireCachedStackDiscarded(detachedReuse);

    for (std::size_t stackSize = 4u << 20; stackSize <= 20u << 20; stackSize += 1u << 20) {
        PthreadAttr attr = nullptr;
        Require(scePthreadAttrInit(&attr) == SCE_OK);
        Require(scePthreadAttrSetstacksize(&attr, stackSize) == SCE_OK);
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, &attr, Worker, &stackSize, nullptr) == SCE_OK);
        Require(scePthreadAttrDestroy(&attr) == SCE_OK);
        void* result = nullptr;
        Require(scePthreadJoin(thread, &result) == SCE_OK);
        Require(result == &stackSize);
    }
    Require(observedUnmaps.load(std::memory_order_relaxed) != 0);
    GuestAllocations::GuestAllocationsSetUnmapObserver_nid_postfix(nullptr);
#endif
#ifdef _WIN32
    EndedStacksStayMapped();
    OversizedStackIsFreed();
    FailedThreadCreationFreesEndedStacks();
#endif
}
