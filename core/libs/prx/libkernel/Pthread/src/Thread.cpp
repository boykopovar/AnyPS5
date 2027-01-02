#include "prx/libc/include/GuestGs.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "../include/Pthread.hpp"
#include "../include/ThreadLifecycle.hpp"
#include "../include/WindowsThreadLocal.hpp"
#include "../include/Cancel.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/CpuTopology.hpp"
#include "prx/libc/include/general/ThreadName.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libc/include/GuestStacks.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>
#include <string>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <system_error>

#ifndef _WIN32
#include <alloca.h>
#include <cerrno>
#include <csetjmp>
#include <csignal>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#endif

#ifdef __linux__
#include <linux/futex.h>
#include <sys/syscall.h>
#elif defined(__APPLE__)
static std::atomic<std::thread::id> initialThreadId {std::this_thread::get_id()};
#else
static const auto initialThreadId = std::this_thread::get_id();
#endif

extern "C" bool IsInitialPthread_nid_no_patch() {
#ifdef __linux__
    return ::syscall(SYS_gettid) == ::getpid();
#else
    return std::this_thread::get_id() == initialThreadId;
#endif
}

static constexpr int SCE_OK = 0;
static constexpr std::size_t GUEST_THREAD_NAME_CAPACITY = 32;
static constexpr int GUEST_EINVAL = 22;

static constexpr std::size_t HOST_STACK_MARGIN = 1u << 20;
static constexpr std::size_t MIN_STACK_SIZE = 16384;
static constexpr int DETACH_DETACHED = 1;
static constexpr std::size_t THREAD_NAME_CAPACITY = 32;
static constexpr std::uint16_t GUEST_THREAD_FPU_CONTROL = 0x037f;

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#include <immintrin.h>
#endif

struct ThreadArgs {
    PthreadEntry entry;
    void* arg;
    PthreadPrivate* self;
#if defined(_WIN32) || defined(__APPLE__)
    std::uint64_t gsBase = 0;
#endif
#ifndef _WIN32
    sigset_t signalMask;
#endif
    GuestSignalSet guestSignalMask{};
};

#ifdef __APPLE__
static void KeepHostFaultSignalsUnblocked(sigset_t& mask) {
    for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) sigdelset(&mask, signal);
}
#endif

static std::atomic<thread_dtors_func_t> threadDtors{nullptr};
static std::atomic<get_thread_atexit_count_func_t> threadAtexitCount{nullptr};
static std::atomic<thread_atexit_report_func_t> threadAtexitReport{nullptr};

struct GuestThreadState {
    PthreadPrivate* current = nullptr;
    bool finishing = false;
    bool exiting = false;
    int cancelState = GUEST_CANCEL_ENABLE;
    int cancelType = GUEST_CANCEL_DEFERRED;
    CleanupHandler* cleanupHandlers = nullptr;
};
static GuestThreadState& CurrentGuestState() {
#ifdef _WIN32
    return WindowsThreadLocal<GuestThreadState>::Get();
#else
    static thread_local GuestThreadState state;
    return state;
#endif
}
static std::mutex& stackLock = *new std::mutex();
static auto& liveStacks = *new std::map<PthreadPrivate*, std::pair<std::uintptr_t, std::uintptr_t>>();
static auto& protectedStackPages = *new std::map<std::uintptr_t, std::size_t>();
#if defined(__linux__)
struct GuestStackMapping {
    std::uintptr_t mappingEnd;
    std::uintptr_t stackStart;
    std::uintptr_t stackEnd;
};
static std::mutex guestStackMappingsLock;
static auto& guestStackMappings = *new std::map<std::uintptr_t, GuestStackMapping>();

static void RegisterGuestStackMapping(PthreadPrivate* thread) {
    const auto mappingStart = reinterpret_cast<std::uintptr_t>(thread->guestStack);
    const auto stackStart = reinterpret_cast<std::uintptr_t>(thread->stackAddress);
    std::lock_guard lock(guestStackMappingsLock);
    guestStackMappings[mappingStart] = {mappingStart + thread->guestStackBytes, stackStart, stackStart + thread->stackSize};
}

static void UnregisterGuestStackMapping(void* mapping) {
    std::lock_guard lock(guestStackMappingsLock);
    guestStackMappings.erase(reinterpret_cast<std::uintptr_t>(mapping));
}

static constexpr std::uintptr_t GUEST_MAIN_STACK_TOP = 0x7eeffc000;
static constexpr int GUEST_MAP_FIXED = 0x10;
static std::atomic<std::uintptr_t> guestMainStackLow{0};
static std::atomic<std::uintptr_t> guestMainStackHigh{0};
#endif

#if defined(__linux__)
static constexpr std::size_t GUEST_STACK_GUARD = PS5_PAGE_SIZE;
static constexpr std::size_t GUEST_STACK_TOP_MARGIN = 0x10000;

struct RetiredStack {
    void* address;
    std::size_t bytes;
    int hostTid;
};

struct FinishedStack {
    void* address;
    std::size_t bytes;
};

static std::mutex retiredStacksLock;
static std::vector<RetiredStack> retiredStacks;
static std::vector<FinishedStack> spareStacks;
static std::size_t spareStackBytes = 0;

static std::size_t SpareStackLimit() {
    static const auto limit = [] {
        const auto pages = sysconf(_SC_PHYS_PAGES);
        const auto pageSize = sysconf(_SC_PAGESIZE);
        if (pages <= 0 || pageSize <= 0) return std::size_t{4u << 20};
        const auto total = static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize);
        return std::clamp<std::size_t>(static_cast<std::size_t>(total / 1024), 4u << 20, 64u << 20);
    }();
    return limit;
}

static void ReleaseFinishedStack(const FinishedStack& stack) {
    UnregisterGuestStackMapping(stack.address);
    DoMunmap(stack.address, stack.bytes);
}

static void CollectFinishedStack(void* address, std::size_t bytes) {
    UnregisterGuestStackMapping(address);
    std::vector<FinishedStack> release;
    {
        std::lock_guard lock(retiredStacksLock);
        spareStacks.push_back({address, bytes});
        spareStackBytes += bytes;
        const auto limit = SpareStackLimit();
        while (spareStackBytes > limit && !spareStacks.empty()) {
            spareStackBytes -= spareStacks.front().bytes;
            release.push_back(spareStacks.front());
            spareStacks.erase(spareStacks.begin());
        }
    }
    if (!release.empty()) {
        static std::atomic_flag logged = ATOMIC_FLAG_INIT;
        if (!logged.test_and_set(std::memory_order_relaxed))
            std::fprintf(stderr, "scePthread: spare stack cache reached its host-memory limit; releasing cached mappings\n");
        for (const auto& stack : release) ReleaseFinishedStack(stack);
    }
}

static bool TakeSpareStack(std::size_t bytes, FinishedStack* stack) {
    std::lock_guard lock(retiredStacksLock);
    const auto found = std::find_if(spareStacks.begin(), spareStacks.end(), [bytes](const FinishedStack& candidate) { return candidate.bytes == bytes; });
    if (found == spareStacks.end()) return false;
    *stack = *found;
    spareStackBytes -= found->bytes;
    spareStacks.erase(found);
    return true;
}

static void ReleaseSpareStacks() {
    std::vector<FinishedStack> release;
    {
        std::lock_guard lock(retiredStacksLock);
        release.swap(spareStacks);
        spareStackBytes = 0;
    }
    for (const auto& stack : release) ReleaseFinishedStack(stack);
}

static std::size_t GuestMainStackBytes() {
    constexpr std::size_t fallback = std::size_t{8} << 20;
    constexpr std::size_t largest = std::size_t{1} << 30;
    rlimit stack{};
    if (getrlimit(RLIMIT_STACK, &stack) != 0 || stack.rlim_cur == RLIM_INFINITY || stack.rlim_cur == 0) return fallback;
    const auto bytes = static_cast<std::size_t>(std::min<rlim_t>(stack.rlim_cur, largest));
    return (bytes + PS5_PAGE_SIZE - 1) / PS5_PAGE_SIZE * PS5_PAGE_SIZE;
}

extern "C" [[noreturn]] void APS5_VABI Aps5CallOnGuestMainStack_nid_no_patch(std::uintptr_t top, void* arguments, void (APS5_VABI* entry)(void*));

asm(".text\n"
    APS5_ASM_FUNCTION("Aps5CallOnGuestMainStack_nid_no_patch") R"(
    .cfi_startproc
    .cfi_undefined %rip
    mov %rdi, %rsp
    push $0
    push $0
    mov %rsp, %rbp
    mov %rsi, %rdi
    xor %esi, %esi
    call *%rdx
    ud2
    .cfi_endproc
)" APS5_ASM_FUNCTION_END("Aps5CallOnGuestMainStack_nid_no_patch"));

extern "C" [[noreturn]] void APS5_VABI EnterGuestMainStack_nid_no_patch(void* arguments, void (APS5_VABI* entry)(void*)) {
    if (entry == nullptr) throw std::invalid_argument("EnterGuestMainStack: null entry point");
    if (guestMainStackLow.load(std::memory_order_acquire) != 0) throw std::runtime_error("EnterGuestMainStack: the guest main stack was already entered");
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    const std::uintptr_t top = GuestArena::GuestAddressOffset + GUEST_MAIN_STACK_TOP;
    const std::size_t bytes = GuestMainStackBytes() + GUEST_STACK_GUARD;
    const std::size_t mappedBytes = bytes + GUEST_STACK_TOP_MARGIN;
    if (top - bytes < arenaBase || top > arenaBase + arenaBytes || arenaBase + arenaBytes - top < GUEST_STACK_TOP_MARGIN)
        throw std::runtime_error("EnterGuestMainStack: the guest arena does not cover the console's main stack range");
    void* mapping = reinterpret_cast<void*>(top - bytes);
    const int mapped = DoMapAnon(&mapping, mappedBytes, 3, GUEST_MAP_FIXED, PS5_PAGE_SIZE, true);
    if (mapped == SCE_KERNEL_ERROR_ENOMEM) {
        char message[160];
        std::snprintf(message, sizeof(message), "EnterGuestMainStack: the guest main stack [%#zx, %#zx) overlaps a guest mapping", static_cast<std::size_t>(top - bytes), static_cast<std::size_t>(top + GUEST_STACK_TOP_MARGIN));
        throw std::runtime_error(message);
    }
    if (mapped != 0 || reinterpret_cast<std::uintptr_t>(mapping) != top - bytes)
        throw std::runtime_error("EnterGuestMainStack: cannot map the guest main stack");
    if (DoMprotect(mapping, GUEST_STACK_GUARD, 0) != 0) throw std::runtime_error("EnterGuestMainStack: cannot protect the guest main stack guard");
    guestMainStackHigh.store(top, std::memory_order_release);
    guestMainStackLow.store(reinterpret_cast<std::uintptr_t>(mapping) + GUEST_STACK_GUARD, std::memory_order_release);
    if (auto* self = CurrentGuestState().current) {
        const auto live = LockLiveGuestThread(self);
        if (!live) throw std::runtime_error("EnterGuestMainStack: the current guest thread is not live");
        self->stackAddress = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(mapping) + GUEST_STACK_GUARD);
        self->stackSize = bytes - GUEST_STACK_GUARD;
    }
    Aps5CallOnGuestMainStack_nid_no_patch(top, arguments, entry);
}

static void AllocateGuestStack(PthreadPrivate* thread, std::size_t usableBytes) {
    const std::size_t bytes = (usableBytes + PS5_PAGE_SIZE - 1) / PS5_PAGE_SIZE * PS5_PAGE_SIZE + GUEST_STACK_GUARD + GUEST_STACK_TOP_MARGIN;
    FinishedStack spare{};
    if (TakeSpareStack(bytes, &spare)) {
        if (DoMprotect(spare.address, spare.bytes, 3) == 0 && DoMprotect(spare.address, GUEST_STACK_GUARD, 0) == 0) {
            thread->guestStack = spare.address;
            thread->guestStackBytes = spare.bytes;
            return;
        }
        UnregisterGuestStackMapping(spare.address);
        DoMunmap(spare.address, spare.bytes);
    }
    void* stack = nullptr;
    if (DoMapAnon(&stack, bytes, 3, 0) != 0) {
        ReleaseSpareStacks();
        if (DoMapAnon(&stack, bytes, 3, 0) != 0)
            throw std::runtime_error("scePthreadCreate: cannot map the guest thread stack");
    }
    if (DoMprotect(stack, GUEST_STACK_GUARD, 0) != 0) {
        DoMunmap(stack, bytes);
        throw std::runtime_error("scePthreadCreate: cannot protect the guest thread stack guard");
    }
    thread->guestStack = stack;
    thread->guestStackBytes = bytes;
}

static void FreeGuestStack(PthreadPrivate* thread) {
    if (thread->guestStack == nullptr) return;
    CollectFinishedStack(thread->guestStack, thread->guestStackBytes);
    thread->guestStack = nullptr;
    thread->guestStackBytes = 0;
}

static bool HostThreadGone(int hostTid) {
    if (hostTid == 0) return false;
    char path[48];
    std::snprintf(path, sizeof(path), "/proc/self/task/%d", hostTid);
    return access(path, F_OK) != 0;
}

static void ReapRetiredStacks() {
    std::vector<RetiredStack> ready;
    {
        std::lock_guard lock(retiredStacksLock);
        for (auto it = retiredStacks.begin(); it != retiredStacks.end();) {
            if (HostThreadGone(it->hostTid)) {
                ready.push_back(*it);
                it = retiredStacks.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto& stack : ready) CollectFinishedStack(stack.address, stack.bytes);
}

static void RetireGuestStack(PthreadPrivate* thread) {
    if (thread->guestStack == nullptr) return;
    {
        std::lock_guard lock(retiredStacksLock);
        retiredStacks.push_back({thread->guestStack, thread->guestStackBytes, thread->hostTid});
    }
    thread->guestStack = nullptr;
    thread->guestStackBytes = 0;
}
#else
static void FreeGuestStack(PthreadPrivate*) {}
static void RetireGuestStack(PthreadPrivate*) {}
#endif

#ifdef _WIN32
static bool CommittedReadWrite(std::uintptr_t begin, std::uintptr_t end) {
    for (auto cursor = begin; cursor < end;) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory) || memory.RegionSize == 0)
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Querying the host thread stack");
        if (memory.State != MEM_COMMIT || memory.Protect != PAGE_READWRITE) return false;
        cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
    }
    return true;
}

static std::uintptr_t PrecommittedStackStart(std::uintptr_t low, std::uintptr_t high) {
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::uintptr_t start = low + system.dwAllocationGranularity;
    return start < high && CommittedReadWrite(start, high) ? start : low;
}
#endif

static bool HostStackLimits(std::uintptr_t* low, std::uintptr_t* high) {
#if defined(__linux__)
    const auto mainLow = guestMainStackLow.load(std::memory_order_acquire);
    const auto mainHigh = guestMainStackHigh.load(std::memory_order_acquire);
    const auto frame = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
    if (mainLow != 0 && frame >= mainLow && frame < mainHigh) {
        *low = mainLow;
        *high = mainHigh;
        return true;
    }
#endif
#ifdef _WIN32
    ULONG_PTR lowLimit = 0;
    ULONG_PTR highLimit = 0;
    GetCurrentThreadStackLimits(&lowLimit, &highLimit);
    *low = PrecommittedStackStart(lowLimit, highLimit);
    *high = highLimit;
#elif defined(__APPLE__)
    const pthread_t self = pthread_self();
    auto* top = static_cast<std::byte*>(pthread_get_stackaddr_np(self));
    const std::size_t size = pthread_get_stacksize_np(self);
    if (top == nullptr || size == 0) return false;
    *low = reinterpret_cast<std::uintptr_t>(top - size);
    *high = reinterpret_cast<std::uintptr_t>(top);
#else
    static thread_local std::uintptr_t stackLow = 0;
    static thread_local std::uintptr_t stackHigh = 0;
    if (stackHigh == 0) {
        pthread_attr_t attr;
        if (pthread_getattr_np(pthread_self(), &attr) != 0)
            return false;
        void* address = nullptr;
        std::size_t size = 0;
        const bool queried = pthread_attr_getstack(&attr, &address, &size) == 0;
        pthread_attr_destroy(&attr);
        if (!queried || size == 0)
            return false;
        stackLow = reinterpret_cast<std::uintptr_t>(address);
        stackHigh = stackLow + size;
    }
    *low = stackLow;
    *high = stackHigh;
#endif
    return *high > *low;
}

static void SetStackFromHost(PthreadPrivate* thread) {
    std::uintptr_t low = 0;
    std::uintptr_t high = 0;
    if (!HostStackLimits(&low, &high)) throw std::runtime_error("Cannot query the host thread stack");
    const auto start = (low + PS5_PAGE_SIZE - 1) & ~std::uintptr_t{PS5_PAGE_SIZE - 1};
    if (start >= high) throw std::runtime_error("The host thread stack holds no whole guest page");
    thread->stackAddress = reinterpret_cast<void*>(start);
    thread->stackSize = static_cast<std::size_t>(high - start);
}

static bool CurrentStack(std::uintptr_t* low, std::uintptr_t* high) {
    if (CurrentGuestState().current && CurrentGuestState().current->stackAddress) {
        *low = reinterpret_cast<std::uintptr_t>(CurrentGuestState().current->stackAddress);
        *high = *low + CurrentGuestState().current->stackSize;
        return true;
    }
    return HostStackLimits(low, high);
}

static void RegisterStack(PthreadPrivate* self) {
    std::uintptr_t low = 0;
    std::uintptr_t high = 0;
    if (!CurrentStack(&low, &high))
        throw std::runtime_error("Cannot query guest thread stack");
    std::lock_guard lock(stackLock);
    liveStacks[self] = {low, high};
}

static void RestoreStackPages(std::uintptr_t start, std::size_t bytes) noexcept {
#ifdef _WIN32
    DWORD previous = 0;
    const bool restored = VirtualAlloc(reinterpret_cast<void*>(start), bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr &&
        VirtualProtect(reinterpret_cast<void*>(start), bytes, PAGE_READWRITE, &previous) != 0;
#else
    const bool restored = ::mprotect(reinterpret_cast<void*>(start), bytes, PROT_READ | PROT_WRITE) == 0;
#endif
    if (!restored) std::fprintf(stderr, "[thread] cannot restore the protection of guest stack pages 0x%llx+0x%zx at thread exit\n", static_cast<unsigned long long>(start), bytes);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(start, bytes);
}

static void ReplaceStackProtection(std::map<std::uintptr_t, std::size_t>& ranges, std::uintptr_t start, std::size_t bytes, bool readWrite) {
    const auto end = start + bytes;
    auto it = ranges.upper_bound(start);
    if (it != ranges.begin() && std::prev(it)->first + std::prev(it)->second > start) --it;
    while (it != ranges.end() && it->first < end) {
        const auto previousStart = it->first;
        const auto previousEnd = previousStart + it->second;
        it = ranges.erase(it);
        if (previousStart < start) ranges.emplace(previousStart, start - previousStart);
        if (previousEnd > end) {
            ranges.emplace(end, previousEnd - end);
            break;
        }
    }
    if (!readWrite) ranges[start] = bytes;
}

void NoteGuestStackProtection(std::uintptr_t start, std::size_t bytes, bool readWrite) {
    std::lock_guard lock(stackLock);
    auto replacement = protectedStackPages;
    ReplaceStackProtection(replacement, start, bytes, readWrite);
    protectedStackPages.swap(replacement);
}

#ifdef _WIN32
bool ReplaceGuestThreadStack(std::uintptr_t start, std::size_t bytes, bool readWrite, const std::function<bool()>& replace) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - start) return false;
    std::uintptr_t low = 0;
    std::uintptr_t high = 0;
    const bool current = CurrentStack(&low, &high) && start >= low && start + bytes <= high;
    constexpr std::uintptr_t HostFrameReserve = 64 * 1024;
    const auto frame = reinterpret_cast<std::uintptr_t>(&low);
    if (current && (frame < HostFrameReserve || start + bytes > frame - HostFrameReserve)) return false;
    std::lock_guard lock(stackLock);
    if (!current && std::none_of(liveStacks.begin(), liveStacks.end(), [&](const auto& entry) {
            return start >= entry.second.first && start + bytes <= entry.second.second;
        })) return false;
    auto replacement = protectedStackPages;
    ReplaceStackProtection(replacement, start, bytes, readWrite);
    auto failure = protectedStackPages;
    ReplaceStackProtection(failure, start, bytes, false);
    try {
        if (!replace()) return false;
    } catch (...) {
        protectedStackPages.swap(failure);
        throw;
    }
    protectedStackPages.swap(replacement);
    return true;
}
#endif

static void UnregisterStack(PthreadPrivate* self) {
    std::lock_guard lock(stackLock);
    if (const auto found = liveStacks.find(self); found != liveStacks.end()) {
        const auto [low, high] = found->second;
        for (auto it = protectedStackPages.begin(); it != protectedStackPages.end();) {
            if (it->first < high && it->first + it->second > low) {
                RestoreStackPages(it->first, it->second);
                it = protectedStackPages.erase(it);
            } else {
                ++it;
            }
        }
    }
    liveStacks.erase(self);
}

bool GuestThreadStack(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end) {
    std::uintptr_t low = 0;
    std::uintptr_t high = 0;
    if (CurrentStack(&low, &high) && address >= low && address < high) {
        *start = low;
        *end = high;
        return true;
    }
    std::lock_guard lock(stackLock);
    for (const auto& [thread, range] : liveStacks) {
        if (address >= range.first && address < range.second) {
            *start = range.first;
            *end = range.second;
            return true;
        }
    }
    return false;
}

std::vector<std::pair<std::uintptr_t, std::uintptr_t>> GuestThreadStackHostRanges(std::uintptr_t start, std::uintptr_t end) {
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> ranges;
#if defined(__linux__)
    std::lock_guard lock(guestStackMappingsLock);
    auto it = guestStackMappings.upper_bound(start);
    if (it != guestStackMappings.begin()) --it;
    for (; it != guestStackMappings.end() && it->first < end; ++it) {
        const auto& stack = it->second;
        for (const auto& [low, high] : {std::pair{it->first, stack.stackStart}, std::pair{stack.stackEnd, stack.mappingEnd}})
            if (start < high && end > low) ranges.emplace_back(std::max(start, low), std::min(end, high));
    }
#else
    (void)start;
    (void)end;
#endif
    return ranges;
}

bool GuestThreadStackHostRangeOverlaps(std::uintptr_t start, std::uintptr_t end) {
    return !GuestThreadStackHostRanges(start, end).empty();
}

struct CpuClockRegistry {
    std::mutex lock;
    std::map<int, PthreadPrivate*> threads;
    int nextThread = 100000;
    KernelCpumask processAffinity = DEFAULT_THREAD_AFFINITY;
    std::uint64_t retiredUserNanos = 0;
    std::uint64_t retiredSystemNanos = 0;
};

static CpuClockRegistry& CpuClocks() {
    static auto* registry = new CpuClockRegistry();
    return *registry;
}

static bool GuestThreadEnded(const PthreadPrivate* thread) {
    if (thread->_finished.load(std::memory_order_acquire)) return true;
#ifdef _WIN32
    return thread->started.load(std::memory_order_acquire) && thread->hostAdopted && WaitForSingleObject(static_cast<HANDLE>(thread->nativeHandle), 0) == WAIT_OBJECT_0;
#else
    return false;
#endif
}

static bool GuestThreadCpuTimes(const PthreadPrivate* thread, std::uint64_t* userNanos, std::uint64_t* systemNanos) {
    *userNanos = 0;
    *systemNanos = 0;
#ifdef _WIN32
    if (thread->nativeHandle == nullptr) return true;
    FILETIME creation{}, exitTime{}, kernel{}, user{};
    if (!GetThreadTimes(static_cast<HANDLE>(thread->nativeHandle), &creation, &exitTime, &kernel, &user)) return false;
    const auto ticks = [](const FILETIME& time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    *userNanos = ticks(user) * 100ULL;
    *systemNanos = ticks(kernel) * 100ULL;
    return true;
#elif defined(__APPLE__)
    if (!thread->hostCpuClockBound) return true;
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(thread->hostMachThread, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS) return false;
    *userNanos = (static_cast<std::uint64_t>(info.user_time.seconds) * 1000000ULL + static_cast<std::uint64_t>(info.user_time.microseconds)) * 1000ULL;
    *systemNanos = (static_cast<std::uint64_t>(info.system_time.seconds) * 1000000ULL + static_cast<std::uint64_t>(info.system_time.microseconds)) * 1000ULL;
    return true;
#else
    if (!thread->hostCpuClockBound || thread->hostTid == 0) return true;
    char path[48];
    std::snprintf(path, sizeof(path), "/proc/self/task/%d/stat", thread->hostTid);
    FILE* file = std::fopen(path, "r");
    if (file == nullptr) return false;
    char stat[2048]{};
    const bool read = std::fgets(stat, sizeof(stat), file) != nullptr;
    std::fclose(file);
    if (!read) return false;
    char* field = std::strrchr(stat, ')');
    if (field == nullptr) return false;
    ++field;
    const auto skipField = [&field] {
        while (*field == ' ') ++field;
        if (*field == '\0') return false;
        while (*field != '\0' && *field != ' ') ++field;
        return true;
    };
    for (int index = 3; index < 14; ++index) if (!skipField()) return false;
    while (*field == ' ') ++field;
    char* end = nullptr;
    errno = 0;
    const auto userTicks = std::strtoull(field, &end, 10);
    if (end == field || errno != 0) return false;
    field = end;
    while (*field == ' ') ++field;
    errno = 0;
    const auto systemTicks = std::strtoull(field, &end, 10);
    if (end == field || errno != 0) return false;
    const long rate = sysconf(_SC_CLK_TCK);
    if (rate <= 0) return false;
    const auto toNanos = [rate](std::uint64_t value) {
        const auto frequency = static_cast<std::uint64_t>(rate);
        return value / frequency * 1000000000ULL + value % frequency * 1000000000ULL / frequency;
    };
    *userNanos = toNanos(userTicks);
    *systemNanos = toNanos(systemTicks);
    return true;
#endif
}

static void RetireGuestThreadCpu(CpuClockRegistry& registry, PthreadPrivate* thread) {
    if (thread->cpuClockRetired) return;
    std::uint64_t userNanos = 0, systemNanos = 0;
    if (!GuestThreadCpuTimes(thread, &userNanos, &systemNanos)) return;
    registry.retiredUserNanos += userNanos;
    registry.retiredSystemNanos += systemNanos;
    thread->cpuClockRetired = true;
}

PthreadPrivate::PthreadPrivate(const PthreadAttrPrivate* attr) : _finished(false), _retval(nullptr), _detached(false), _adopted(false), _handleStorage(nullptr), _joined(false) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    const auto* parent = CurrentGuestState().current;
    if (attr && attr->_affinityExplicit) {
        const KernelCpumask clipped = attr->_affinity & registry.processAffinity;
        if (clipped == 0)
            throw std::invalid_argument("Invalid explicit thread affinity");
        affinity.store(clipped, std::memory_order_relaxed);
    } else {
        const KernelCpumask inherited = parent ? parent->affinity.load(std::memory_order_relaxed) : registry.processAffinity;
        const KernelCpumask clamped = inherited & registry.processAffinity;
        affinity.store(clamped != 0 ? clamped : registry.processAffinity, std::memory_order_relaxed);
    }
    const bool isExplicit = (attr && attr->_affinityExplicit) || (parent && parent->explicitAffinity.load(std::memory_order_relaxed));
    explicitAffinity.store(isExplicit, std::memory_order_relaxed);
    constexpr int ExplicitSched = 0;
    const bool explicitSched = attr && attr->_inheritsched == ExplicitSched;
    if (attr) inheritSched = attr->_inheritsched;
    const int inheritedPolicy = parent ? parent->schedPolicy.load(std::memory_order_relaxed) : schedPolicy.load(std::memory_order_relaxed);
    schedPolicy.store(explicitSched ? attr->_schedpolicy : inheritedPolicy, std::memory_order_relaxed);
    const int attrPriority = attr ? attr->_schedpriority : DEFAULT_THREAD_PRIORITY;
    priority.store(explicitSched || !parent ? attrPriority : parent->priority.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (registry.nextThread > static_cast<int>(CPU_CLOCK_ID_MASK))
        throw std::runtime_error("Guest thread CPU clock identifiers are exhausted");
    if (attr) guardSize = attr->stackAddress ? 0 : attr->_guardsize;
    cpuClockThread = registry.nextThread++;
    registry.threads.emplace(cpuClockThread, this);
}

std::unique_lock<std::mutex> LockMainGuestThread_nid_no_patch(PthreadPrivate*& thread) {
    auto& registry = CpuClocks();
    std::unique_lock lock(registry.lock);
    for (const auto& [id, candidate] : registry.threads) {
        if (!candidate->initialThread.load(std::memory_order_acquire) || GuestThreadEnded(candidate)) continue;
        thread = candidate;
        return lock;
    }
    return {};
}

#ifdef __APPLE__
extern "C" void MarkInitialPthread_nid_no_patch() {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    initialThreadId.store(std::this_thread::get_id(), std::memory_order_release);
    for (const auto& [id, candidate] : registry.threads) candidate->initialThread.store(false, std::memory_order_release);
}
#endif

PthreadPrivate::~PthreadPrivate() {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    RetireGuestThreadCpu(registry, this);
    registry.threads.erase(cpuClockThread);
}

void* PthreadPrivate::operator new(std::size_t bytes) {
    return GuestHeap::GuestHeapAlign_nid_postfix(alignof(PthreadPrivate), bytes);
}

void PthreadPrivate::operator delete(void* pointer) noexcept {
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
}

static void BindHostCpuClock(PthreadPrivate* self) {
#ifdef _WIN32
    (void)self;
#elif defined(__APPLE__)
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    self->hostMachThread = pthread_mach_thread_np(pthread_self());
    self->hostCpuClockBound = true;
#else
    clockid_t clock{};
    const int error = pthread_getcpuclockid(pthread_self(), &clock);
    if (error != 0)
        throw std::system_error(error, std::generic_category(), "Querying the guest thread CPU clock");
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    self->hostCpuClock = clock;
    self->hostCpuClockBound = true;
#endif
}

int GuestThreadCpuClockId(const PthreadPrivate* thread) {
    return static_cast<int>(CPU_CLOCK_BIT | static_cast<std::uint32_t>(thread->cpuClockThread));
}

bool SetLiveGuestThreadsAffinity(KernelCpumask mask) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    const KernelCpumask clipped = mask & registry.processAffinity;
    if (clipped == 0) return false;
    for (const auto& [id, thread] : registry.threads) {
        if (!GuestThreadEnded(thread)) {
            thread->affinity.store(clipped, std::memory_order_relaxed);
            thread->explicitAffinity.store(true, std::memory_order_relaxed);
        }
    }
    return true;
}

bool SetLiveGuestProcessCpuset(KernelCpumask mask) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (GuestThreadEnded(thread)) continue;
        if (thread->explicitAffinity.load(std::memory_order_relaxed)) {
            if ((thread->affinity.load(std::memory_order_relaxed) & mask) == 0) return false;
        }
    }
    registry.processAffinity = mask;
    for (const auto& [id, thread] : registry.threads) {
        if (GuestThreadEnded(thread)) continue;
        if (thread->explicitAffinity.load(std::memory_order_relaxed)) {
            thread->affinity.store(thread->affinity.load(std::memory_order_relaxed) & mask, std::memory_order_relaxed);
        } else {
            thread->affinity.store(mask, std::memory_order_relaxed);
        }
    }
    return true;
}

KernelCpumask LiveGuestThreadsAffinity() {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    KernelCpumask mask = 0;
    for (const auto& [id, thread] : registry.threads) {
        if (!GuestThreadEnded(thread)) mask |= thread->affinity.load(std::memory_order_relaxed);
    }
    return mask;
}

KernelCpumask GuestProcessCpusetAffinity() {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    return registry.processAffinity;
}

std::unique_lock<std::mutex> LockLiveGuestThread(const PthreadPrivate* thread) {
    auto& registry = CpuClocks();
    std::unique_lock lock(registry.lock);
    for (const auto& [id, live] : registry.threads) {
        if (live != thread || GuestThreadEnded(live)) continue;
        return lock;
    }
    return {};
}

std::unique_lock<std::mutex> LockRegisteredGuestThread(const PthreadPrivate* thread) {
    auto& registry = CpuClocks();
    std::unique_lock lock(registry.lock);
    for (const auto& [id, registered] : registry.threads) {
        if (registered == thread) return lock;
    }
    return {};
}

bool GuestThreadIsLive(const PthreadPrivate* thread) {
    return LockLiveGuestThread(thread).owns_lock();
}

static void WaitParkWord(std::atomic<std::uint32_t>& word, std::uint32_t observed) {
#ifdef __linux__
    ::syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word), FUTEX_WAIT_PRIVATE, observed, nullptr, nullptr, 0);
#else
    word.wait(observed, std::memory_order_acquire);
#endif
}

static void WakeParkWord(std::atomic<std::uint32_t>& word) {
#ifdef __linux__
    ::syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word), FUTEX_WAKE_PRIVATE, INT32_MAX, nullptr, nullptr, 0);
#else
    word.notify_all();
#endif
}

static std::atomic<PthreadPrivate*> suspendAllHolder{nullptr};

bool HoldsSuspendAllSlot(const PthreadPrivate* thread) {
    return thread != nullptr && suspendAllHolder.load(std::memory_order_seq_cst) == thread;
}

static void AcquireSuspendAllSlot(PthreadPrivate* self) {
    constexpr std::uint64_t PollNanos = 1000000;
    for (PthreadPrivate* expected = nullptr; !suspendAllHolder.compare_exchange_strong(expected, self, std::memory_order_seq_cst); expected = nullptr) {
        TimedWait::SleepNanos(PollNanos);
        ParkCurrentGuestThread_nid_no_patch();
    }
}

struct SuspendAllSlot {
    explicit SuspendAllSlot(PthreadPrivate* self) { AcquireSuspendAllSlot(self); }
    ~SuspendAllSlot() { suspendAllHolder.store(nullptr, std::memory_order_seq_cst); }
    SuspendAllSlot(const SuspendAllSlot&) = delete;
    SuspendAllSlot& operator=(const SuspendAllSlot&) = delete;
};

static void ReleaseParkedThread(PthreadPrivate* thread) {
    thread->suspended.store(false, std::memory_order_seq_cst);
    thread->parkEpoch.fetch_add(1, std::memory_order_acq_rel);
    WakeParkWord(thread->parkEpoch);
    ReleaseGuestThreadPark(thread);
}

extern "C" void ParkCurrentGuestThread_nid_no_patch() {
    PthreadPrivate* self = CurrentGuestState().current;
    if (self == nullptr || HoldsSuspendAllSlot(self)) return;
    for (;;) {
        const std::uint32_t epoch = self->parkEpoch.load(std::memory_order_acquire);
        if (!self->suspended.load(std::memory_order_seq_cst)) break;
        self->parked.store(1, std::memory_order_release);
        WakeParkWord(self->parked);
        WaitParkWord(self->parkEpoch, epoch);
        self->parked.store(0, std::memory_order_seq_cst);
    }
}

extern "C" int ResumeGuestThread_nid_no_patch(PthreadPrivate* thread) {
    constexpr int GuestEsrch = 3;
    const auto live = LockLiveGuestThread(thread);
    if (!live.owns_lock()) return GuestEsrch;
    ReleaseParkedThread(thread);
    return 0;
}

extern "C" void ResumeAllGuestThreads_nid_no_patch() {
    PthreadPrivate* self = scePthreadSelf();
    const SuspendAllSlot slot(self);
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (thread == self) continue;
        ReleaseParkedThread(thread);
    }
}

bool GetLiveGuestThreadAffinity_nid_no_patch(std::int64_t tid, KernelCpumask& mask) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (thread->tid != tid || GuestThreadEnded(thread)) continue;
        mask = thread->affinity.load(std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool GetLiveGuestThreadSched_nid_no_patch(std::int64_t tid, int& policy, int& priority) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (thread->tid != tid || GuestThreadEnded(thread)) continue;
        policy = thread->schedPolicy.load(std::memory_order_relaxed);
        priority = thread->priority.load(std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool SetLiveGuestThreadSched_nid_no_patch(std::int64_t tid, int policy, int priority) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (thread->tid != tid || GuestThreadEnded(thread)) continue;
        thread->schedPolicy.store(policy, std::memory_order_relaxed);
        thread->priority.store(priority, std::memory_order_relaxed);
        ApplyHostThreadPriority(thread, priority);
        return true;
    }
    return false;
}

int SetLiveGuestThreadAffinity_nid_no_patch(std::int64_t tid, KernelCpumask mask) {
    constexpr int GuestEsrch = 3, GuestEdeadlk = 11;
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (thread->tid != tid || GuestThreadEnded(thread)) continue;
        const KernelCpumask clipped = mask & registry.processAffinity;
        if (clipped == 0) return GuestEdeadlk;
        thread->affinity.store(clipped, std::memory_order_relaxed);
        thread->explicitAffinity.store(true, std::memory_order_relaxed);
        return 0;
    }
    return GuestEsrch;
}

bool LiveGuestThreadExists(std::int64_t tid) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (!GuestThreadEnded(thread) && thread->tid == tid) return true;
    }
    return false;
}

extern "C" bool LiveGuestThreadName_nid_no_patch(std::int64_t tid, char* name, std::size_t capacity) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& [id, thread] : registry.threads) {
        if (GuestThreadEnded(thread) || thread->tid != tid) continue;
        if (capacity == 0) return true;
        std::lock_guard nameGuard(thread->nameLock);
        const std::size_t length = std::min(thread->name.size(), capacity - 1);
        std::memcpy(name, thread->name.data(), length);
        name[length] = '\0';
        return true;
    }
    return false;
}

std::vector<LiveGuestThreadName> LiveGuestThreadNames() {
    scePthreadSelf();
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    std::vector<LiveGuestThreadName> threads;
    for (const auto& [id, thread] : registry.threads) {
        if (GuestThreadEnded(thread)) continue;
        std::lock_guard nameLock(thread->nameLock);
        threads.push_back({thread->tid, thread->name});
    }
    return threads;
}

bool GuestThreadCpuNanos(int cpuClockThread, std::uint64_t* nanos) {
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    const auto found = registry.threads.find(cpuClockThread);
    if (found == registry.threads.end())
        return false;
    PthreadPrivate* thread = found->second;
    if (GuestThreadEnded(thread))
        return false;
#ifdef _WIN32
    if (thread->nativeHandle == nullptr) {
        *nanos = 0;
        return true;
    }
    if (WaitForSingleObject(thread->nativeHandle, 0) == WAIT_OBJECT_0)
        return false;
    if (!HostThreadCpuNanos_nid_no_patch(thread->nativeHandle, nanos))
        throw std::system_error(GetLastError(), std::system_category(), "Querying guest thread CPU time");
#else
    if (!thread->hostCpuClockBound) {
        *nanos = 0;
        return true;
    }
#ifdef __APPLE__
    if (!HostMachThreadCpuNanos_nid_no_patch(thread->hostMachThread, nanos))
        return false;
#else
    struct timespec time{};
    if (clock_gettime(thread->hostCpuClock, &time) != 0)
        throw std::system_error(errno, std::generic_category(), "Querying guest thread CPU time");
    *nanos = static_cast<std::uint64_t>(time.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(time.tv_nsec);
#endif
#endif
    return true;
}

bool GuestProcessCpuTimes_nid_no_patch(std::uint64_t* userNanos, std::uint64_t* systemNanos) {
    if (userNanos == nullptr || systemNanos == nullptr) return false;
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    for (const auto& entry : registry.threads) {
        auto* thread = entry.second;
        if (!thread->cpuClockRetired && GuestThreadEnded(thread)) {
            RetireGuestThreadCpu(registry, thread);
            if (!thread->cpuClockRetired) return false;
        }
    }
    std::uint64_t user = registry.retiredUserNanos;
    std::uint64_t system = registry.retiredSystemNanos;
    for (const auto& entry : registry.threads) {
        auto* thread = entry.second;
        if (thread->cpuClockRetired || GuestThreadEnded(thread)) continue;
        std::uint64_t threadUser = 0, threadSystem = 0;
        if (!GuestThreadCpuTimes(thread, &threadUser, &threadSystem)) return false;
        user += threadUser;
        system += threadSystem;
    }
    *userNanos = user;
    *systemNanos = system;
    return true;
}
#ifndef _WIN32
static thread_local std::unique_ptr<PthreadPrivate> adoptedThread;
// pthread_exit force-unwinds through guest frames, whose personality resolves to
// libc.prx's __gxx_personality_v0; that routine cannot read libgcc's unwind context
// and aborts. scePthreadExit instead jumps back to the thread start routine, which,
// like _endthreadex on Windows, skips the guest frames without unwinding them.
static thread_local std::jmp_buf* threadExitJump = nullptr;

static void* MeasureStackReserve(void* reserve) {
    std::uintptr_t low = 0;
    std::uintptr_t high = 0;
    if (HostStackLimits(&low, &high))
        *static_cast<std::size_t*>(reserve) = high - reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
    return nullptr;
}

static std::size_t HostStackReserve() {
    static const std::size_t reserve = [] {
        std::size_t measured = 0;
        pthread_t probe{};
        if (const int result = pthread_create(&probe, nullptr, MeasureStackReserve, &measured); result != 0)
            throw std::system_error(result, std::generic_category(), "Measuring the host thread stack reserve");
        if (const int result = pthread_join(probe, nullptr); result != 0)
            throw std::system_error(result, std::generic_category(), "Measuring the host thread stack reserve");
        if (measured == 0)
            throw std::runtime_error("Cannot measure the host thread stack reserve");
        return measured;
    }();
    return reserve;
}
#endif

void ThreadLifecycle::SetThreadDtors(thread_dtors_func_t callback) {
    if (!callback)
        throw std::runtime_error("Thread destructor callback is null");
    thread_dtors_func_t expected = nullptr;
    if (!threadDtors.compare_exchange_strong(expected, callback))
        throw std::runtime_error("Thread destructor callback is already registered");
}

void ThreadLifecycle::SetThreadAtexitCount(get_thread_atexit_count_func_t callback) {
    if (!callback)
        throw std::runtime_error("Thread atexit count callback is null");
    get_thread_atexit_count_func_t expected = nullptr;
    if (!threadAtexitCount.compare_exchange_strong(expected, callback))
        throw std::runtime_error("Thread atexit count callback is already registered");
}

void ThreadLifecycle::SetThreadAtexitReport(thread_atexit_report_func_t callback) {
    if (!callback)
        throw std::runtime_error("Thread atexit report callback is null");
    thread_atexit_report_func_t expected = nullptr;
    if (!threadAtexitReport.compare_exchange_strong(expected, callback))
        throw std::runtime_error("Thread atexit report callback is already registered");
}

static void finishThread(PthreadPrivate* self, void* retval) {
    if (!self || self != CurrentGuestState().current)
        throw std::runtime_error("Finishing an unregistered guest thread");
    if (CurrentGuestState().finishing)
        throw std::runtime_error("Guest thread is already finishing");
    CurrentGuestState().finishing = true;
    CurrentGuestState().exiting = true;
    ThreadCancel::RetireIoStack(std::numeric_limits<std::uintptr_t>::max());
    UnregisterStack(self);
    if (const auto callback = threadDtors.load())
        callback();
    ThreadLifecycle::RunKeyDtors();
    ThreadLifecycle::ReleaseRobustUmutexes();
    {
        auto& registry = CpuClocks();
        std::lock_guard lock(registry.lock);
        RetireGuestThreadCpu(registry, self);
    }
    {
        std::unique_lock<std::mutex> lk(self->_join_mtx);
        self->_retval = retval;
        self->_finished.store(true, std::memory_order_release);
    }
    self->_join_cv.NotifyAll();
#ifdef _WIN32
    TimedWait::ReapDeliveryDrain();
#endif
}

#ifdef _WIN32
static void ReleaseThread(PthreadPrivate* thread);

static void HoldStackUntilCollected(PthreadPrivate* self) {
    std::unique_lock<std::mutex> lk(self->_join_mtx);
    self->_collected_cv.wait(lk, [self] { return self->_detached.load(std::memory_order_acquire) || self->_joined.load(std::memory_order_acquire); });
}

struct EndedStack {
    void* guestStart;
    std::size_t guestBytes;
    void* allocation = nullptr;
};

static constexpr std::size_t ENDED_STACK_LIMIT = 64u << 20;
static TimedWait::QueueLock endedStacksLock;
static std::array<EndedStack, ENDED_STACK_LIMIT / MIN_STACK_SIZE + 1> endedStacks{};
static std::size_t oldestEndedStack = 0;
static std::size_t endedStackCount = 0;
static std::size_t endedStackBytes = 0;

static void ReportEndedStackFailure(const char* call, const void* stack, DWORD error) {
    std::fprintf(stderr, "[thread] %s failed for the stack of an ended thread at %p, error %lu\n", call, stack, error);
}

static void ReleaseEndedStacks(std::unique_lock<TimedWait::QueueLock>& lock, std::size_t keptBytes) {
    while (endedStackBytes > keptBytes) {
        const auto stack = endedStacks[oldestEndedStack];
        const bool released = VirtualFree(stack.allocation, 0, MEM_RELEASE);
        const auto error = GetLastError();
        endedStackBytes -= stack.guestBytes;
        oldestEndedStack = (oldestEndedStack + 1) % endedStacks.size();
        --endedStackCount;
        if (released) continue;
        lock.unlock();
        ReportEndedStackFailure("VirtualFree", stack.allocation, error);
        lock.lock();
    }
}

static void ReleaseAllEndedStacks() {
    std::unique_lock lock(endedStacksLock);
    ReleaseEndedStacks(lock, 0);
}

static void KeepEndedStack(EndedStack stack) {
    MEMORY_BASIC_INFORMATION memory{};
    if (VirtualQuery(stack.guestStart, &memory, sizeof(memory)) != sizeof(memory)) {
        ReportEndedStackFailure("VirtualQuery", stack.guestStart, GetLastError());
        return;
    }
    stack.allocation = memory.AllocationBase;
    const auto margin = reinterpret_cast<std::uintptr_t>(stack.guestStart) - reinterpret_cast<std::uintptr_t>(stack.allocation);
    const auto unusedBytes = margin / PS5_PAGE_SIZE * PS5_PAGE_SIZE;
    if (unusedBytes != 0 && !VirtualFree(stack.allocation, unusedBytes, MEM_DECOMMIT)) ReportEndedStackFailure("VirtualFree", stack.allocation, GetLastError());
    std::unique_lock lock(endedStacksLock);
    endedStacks[(oldestEndedStack + endedStackCount) % endedStacks.size()] = stack;
    endedStackBytes += stack.guestBytes;
    ++endedStackCount;
    ReleaseEndedStacks(lock, ENDED_STACK_LIMIT);
}

static void APS5_VABI EndHostThread(void* opaque) {
    const auto& stack = *static_cast<const EndedStack*>(opaque);
    if (!GuestArena::GuestArenaContains_nid_postfix(stack.guestStart, stack.guestBytes)) KeepEndedStack(stack);
    _endthreadex(0);
}

static void* AllocateExitStack() {
    return VirtualAlloc(nullptr, HOST_STACK_MARGIN, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

[[noreturn]] static void LeaveHostThread(PthreadPrivate* self) {
    EndedStack stack{self->stackAddress, self->stackSize};
    void* exitStack = AllocateExitStack();
    if (exitStack == nullptr) {
        ReleaseAllEndedStacks();
        exitStack = AllocateExitStack();
    }
    ReleaseThread(self);
    if (exitStack != nullptr) GuestStacks::EnterHostStack_nid_no_patch(exitStack, HOST_STACK_MARGIN, &stack, &EndHostThread);
    _endthreadex(0);
}
#endif

bool ThreadCancel::Requested() {
    return CurrentGuestState().current && !CurrentGuestState().exiting && CurrentGuestState().cancelState == GUEST_CANCEL_ENABLE && CurrentGuestState().current->cancelPending.load();
}

void ThreadCancel::Check() {
    if (Requested()) scePthreadExit(GUEST_CANCELED);
}

void* ThreadCancel::CleanupMark() {
    return CurrentGuestState().cleanupHandlers;
}

void ThreadCancel::CleanupRestore(void* mark) {
    CurrentGuestState().cleanupHandlers = static_cast<CleanupHandler*>(mark);
}

static ThreadCancel::Registration ReplaceCancelWait(Pthread thread, const ThreadCancel::Registration& wait) {
#ifndef _WIN32
    TimedWait::DeliveryDeferral deferral;
#endif
    std::lock_guard lock(thread->cancelLock);
    return {std::exchange(thread->cancelWait, wait.condition), std::exchange(thread->cancelWaitInactive, wait.inactive)};
}

ThreadCancel::Registration ThreadCancel::BeginWait(TimedWait::Condition* condition) {
    const auto& state = CurrentGuestState();
    if (!state.current) return {};
    return ReplaceCancelWait(state.current, {condition, state.exiting || state.cancelState != GUEST_CANCEL_ENABLE});
}

void ThreadCancel::EndWait(const Registration& outer) {
    if (!CurrentGuestState().current) return;
    ReplaceCancelWait(CurrentGuestState().current, outer);
    if (outer.condition && !outer.inactive && CurrentGuestState().current->cancelPending.load()) outer.condition->NotifyAll();
#ifndef _WIN32
    TimedWait::DeliverDeferred();
#endif
}

static thread_local unsigned ioPoints = 0;

ThreadCancel::IoPoint::IoPoint(IoRestart& restart) {
#ifdef _WIN32
    delivery.emplace();
#endif
    BeginIoSignals(CurrentGuestState().current, restart, delivery);
    ++ioPoints;
}

ThreadCancel::IoPoint::~IoPoint() noexcept(false) {
    --ioPoints;
    EndIoSignals(delivery);
}

bool ThreadCancel::IoActive() { return ioPoints != 0; }

bool ThreadCancel::IoRestartError() { return *__error_nid_postfix() == 4; }

bool ThreadCancel::IoEnabled() {
    return ioPoints != 0 && CurrentGuestState().current && !CurrentGuestState().exiting &&
        CurrentGuestState().cancelState == GUEST_CANCEL_ENABLE;
}

ThreadCancel::IoWait::IoWait(Interrupt interrupt, void* argument)
    : interrupt(interrupt), argument(argument), descriptorWake(interrupt, argument) {
    BeginSignal();
    if (!IoEnabled()) return;
    thread = CurrentGuestState().current;
    try {
        std::lock_guard lock(thread->cancelLock);
        previous = thread->cancelIo;
        thread->cancelIo = this;
    } catch (...) {
        EndSignal();
        throw;
    }
}

ThreadCancel::IoWait::~IoWait() {
    if (thread) {
        std::lock_guard lock(thread->cancelLock);
        thread->cancelIo = previous;
    }
    EndSignal();
}

extern "C" void* APS5_VABI Aps5CallGuestEntry_nid_no_patch(PthreadEntry entry, void* arg);

asm(".text\n"
    APS5_ASM_FUNCTION("Aps5CallGuestEntry_nid_no_patch") R"(
    .cfi_startproc
    push %rbp
    .cfi_adjust_cfa_offset 8
    .cfi_rel_offset %rbp, 0
    push $0
    .cfi_adjust_cfa_offset 8
    push $0
    .cfi_adjust_cfa_offset 8
    mov %rsp, %rbp
    sub $16, %rsp
    .cfi_adjust_cfa_offset 16
    movl $0x9fc0, (%rsp)
    ldmxcsr (%rsp)
    mov %rdi, %rax
    mov %rsi, %rdi
    call *%rax
    add $32, %rsp
    .cfi_adjust_cfa_offset -32
    pop %rbp
    .cfi_adjust_cfa_offset -8
    .cfi_restore %rbp
    ret
    .cfi_endproc
)" APS5_ASM_FUNCTION_END("Aps5CallGuestEntry_nid_no_patch"));

static void RunThread(std::unique_ptr<ThreadArgs> args) {
    APS5_LOG_OUT("RunThread entry=0x%llx arg=%p self=%p", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(args->entry)), args->arg, static_cast<void*>(args->self));
    const auto entry = args->entry;
    void* arg = args->arg;
    PthreadPrivate* self = args->self;
    BindHostCpuClock(self);
    TimedWait::BindThreadWaitState(&self->waitCount);
    CurrentGuestState().current = self;
    asm volatile("fldcw %0" : : "m"(GUEST_THREAD_FPU_CONTROL));
    RegisterStack(self);
    sigprocmask_nid_postfix(3, &args->guestSignalMask, nullptr);
#ifndef _WIN32
    const sigset_t signalMask = args->signalMask;
#endif
#if defined(_WIN32) || defined(__APPLE__)
    GuestGsSet_nid_no_patch(args->gsBase);
#endif
    args.reset();
    self->started.store(true, std::memory_order_seq_cst);
    ParkCurrentGuestThread_nid_no_patch();
#ifdef _WIN32
    DeliverPendingException_nid_no_patch(self);
#else
#ifdef __APPLE__
    sigset_t hostMask = signalMask;
    KeepHostFaultSignalsUnblocked(hostMask);
    pthread_sigmask(SIG_SETMASK, &hostMask, nullptr);
#else
    pthread_sigmask(SIG_SETMASK, &signalMask, nullptr);
    UnblockGuestThreadPark();
#endif
#endif
    finishThread(self, Aps5CallGuestEntry_nid_no_patch(entry, arg));
    asm volatile("ldmxcsr %0" : : "m"(self->hostMxcsr));
    CurrentGuestState().current = nullptr;
}

using FinalThreadReleaseTestHook = void (*)(Pthread);
static std::atomic<PthreadPrivate*> finalThreadReleaseTestTarget{nullptr};
static std::atomic<FinalThreadReleaseTestHook> finalThreadReleaseTestHook{nullptr};
using JoinWindowTestHook = void (*)(Pthread);
static std::atomic<JoinWindowTestHook> joinWindowTestHook{nullptr};

static void ReleaseThread(PthreadPrivate* thread) {
    if (thread->_adopted)
        return;
    if (thread->references.fetch_sub(1, std::memory_order_acq_rel) != 1)
        return;
    auto* expected = thread;
    if (finalThreadReleaseTestTarget.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel)) {
        if (const auto hook = finalThreadReleaseTestHook.exchange(nullptr, std::memory_order_acq_rel))
            hook(reinterpret_cast<Pthread>(thread));
    }
#ifdef _WIN32
    HANDLE nativeToClose = nullptr;
    {
        auto& registry = CpuClocks();
        std::lock_guard lock(registry.lock);
        RetireGuestThreadCpu(registry, thread);
        nativeToClose = static_cast<HANDLE>(thread->nativeHandle);
        thread->nativeHandle = nullptr;
    }
    if (thread->wakeEvent)
        CloseHandle(static_cast<HANDLE>(thread->wakeEvent));
    if (nativeToClose && !CloseHandle(nativeToClose))
        throw std::system_error(GetLastError(), std::system_category(), "Closing guest thread handle");
#endif
    delete thread;
}

struct SuspendMark {
    bool referenced = false;
    bool started = false;
    bool request = false;
    std::uint32_t epoch = 0;
};

static bool HostAdoptedThread(const PthreadPrivate* thread) {
#ifdef _WIN32
    return thread->hostAdopted;
#else
    return thread->_adopted;
#endif
}

static void NoteGuestThreadStarted(PthreadPrivate* thread, SuspendMark& mark) {
    mark.started = true;
    auto references = thread->references.load(std::memory_order_relaxed);
    while (!thread->_adopted && !mark.referenced && references != 0)
        mark.referenced = thread->references.compare_exchange_weak(references, references + 1, std::memory_order_acq_rel, std::memory_order_relaxed);
    mark.request = mark.referenced || thread->_adopted;
}

static bool MarkGuestThreadSuspended(PthreadPrivate* thread, SuspendMark& mark) {
    mark.epoch = thread->parkEpoch.load(std::memory_order_acquire);
    thread->suspended.store(true, std::memory_order_seq_cst);
    if (thread->parked.load(std::memory_order_seq_cst) != 0) return false;
    if (thread->started.load(std::memory_order_seq_cst)) NoteGuestThreadStarted(thread, mark);
    return true;
}

static bool WaitGuestThreadParked(PthreadPrivate* thread, SuspendMark mark) {
    constexpr std::uint64_t PollNanos = 1000000;
    std::unique_ptr<PthreadPrivate, decltype(&ReleaseThread)> reference(mark.referenced ? thread : nullptr, &ReleaseThread);
    for (;;) {
        if (mark.request) {
            mark.request = false;
            try {
                if (!RequestGuestThreadPark(thread)) return false;
            } catch (...) {
                const auto live = LockLiveGuestThread(thread);
                if (live.owns_lock() && thread->parkEpoch.load(std::memory_order_acquire) == mark.epoch) ReleaseParkedThread(thread);
                throw;
            }
        }
        {
            const auto live = LockLiveGuestThread(thread);
            if (!live.owns_lock()) return false;
            if (thread->parked.load(std::memory_order_acquire) != 0 || !thread->suspended.load(std::memory_order_acquire)) return true;
            if (!mark.started && thread->started.load(std::memory_order_seq_cst) && HostAdoptedThread(thread)) {
                NoteGuestThreadStarted(thread, mark);
                if (mark.referenced) reference.reset(thread);
            }
        }
        if (mark.request) continue;
        TimedWait::SleepNanos(PollNanos);
        ParkCurrentGuestThread_nid_no_patch();
    }
}

extern "C" int SuspendGuestThread_nid_no_patch(PthreadPrivate* thread) {
    constexpr int GuestEsrch = 3;
    constexpr int GuestEdeadlk = 11;
    if (thread == CurrentGuestState().current) return GuestEdeadlk;
    SuspendMark mark;
    {
        const auto live = LockLiveGuestThread(thread);
        if (!live.owns_lock()) return GuestEsrch;
        if (!MarkGuestThreadSuspended(thread, mark)) return 0;
    }
    static_cast<void>(WaitGuestThreadParked(thread, mark));
    return 0;
}

extern "C" void SuspendAllGuestThreads_nid_no_patch() {
    PthreadPrivate* self = scePthreadSelf();
    const SuspendAllSlot slot(self);
    auto& registry = CpuClocks();
    {
        std::lock_guard lock(registry.lock);
        for (const auto& [id, thread] : registry.threads) {
            if (thread != self && !thread->_finished.load(std::memory_order_acquire)) thread->suspended.store(true, std::memory_order_seq_cst);
        }
    }
    std::vector<int> exited;
    for (;;) {
        PthreadPrivate* pending = nullptr;
        int pendingId = 0;
        SuspendMark mark;
        {
            std::lock_guard lock(registry.lock);
            for (const auto& [id, thread] : registry.threads) {
                if (thread == self || thread->_finished.load(std::memory_order_acquire)) continue;
                if (std::find(exited.begin(), exited.end(), id) != exited.end()) continue;
                if (MarkGuestThreadSuspended(thread, mark)) {
                    pending = thread;
                    pendingId = id;
                    break;
                }
            }
        }
        if (pending == nullptr) return;
        if (!WaitGuestThreadParked(pending, mark)) exited.push_back(pendingId);
    }
}

class GuestThreadReference {
public:
    GuestThreadReference() = default;
    bool Retain(PthreadPrivate* value) {
        auto references = value->references.load(std::memory_order_relaxed);
        while (references != 0) {
            if (value->references.compare_exchange_weak(references, references + 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                thread = value;
                return true;
            }
        }
        return false;
    }
    PthreadPrivate* Detach() { return std::exchange(thread, nullptr); }
    void Reset() {
        if (!thread) return;
        auto* retained = thread;
        thread = nullptr;
        ReleaseThread(retained);
    }
    ~GuestThreadReference() { Reset(); }
    GuestThreadReference(const GuestThreadReference&) = delete;
    GuestThreadReference& operator=(const GuestThreadReference&) = delete;

private:
    PthreadPrivate* thread = nullptr;
};

#ifdef _WIN32
std::shared_ptr<PthreadPrivate> RetainLiveGuestThread(PthreadPrivate* thread) {
    auto live = LockLiveGuestThread(thread);
    if (!live.owns_lock()) return nullptr;
    GuestThreadReference reference;
    if (!reference.Retain(thread)) return nullptr;
    live.unlock();
    return std::shared_ptr<PthreadPrivate>(reference.Detach(), ReleaseThread);
}
#endif

extern "C" void APS5_Test_SetFinalThreadReleaseHook(Pthread thread, FinalThreadReleaseTestHook hook) {
    finalThreadReleaseTestHook.store(hook, std::memory_order_relaxed);
    finalThreadReleaseTestTarget.store(static_cast<PthreadPrivate*>(thread), std::memory_order_release);
}

static constexpr std::size_t MAX_RETAINED_JOINED_THREADS = 100;

struct RetainedJoinedThread {
    PthreadPrivate* thread;
    std::list<Pthread*>::iterator order;
};

extern "C" void APS5_Test_SetJoinWindowHook(Pthread thread, JoinWindowTestHook hook) {
    joinWindowTestHook.store(hook, std::memory_order_relaxed);
}

static std::mutex joinedLock;
static std::list<Pthread*> joinedOrder;
static std::map<Pthread*, RetainedJoinedThread> joinedThreads;

static PthreadPrivate* ForgetJoinedThread(std::map<Pthread*, RetainedJoinedThread>::iterator found) {
    PthreadPrivate* const joined = found->second.thread;
    joinedOrder.erase(found->second.order);
    joinedThreads.erase(found);
    return joined;
}

static void RetainJoinedThread(PthreadPrivate* thread) {
    std::lock_guard lock(joinedLock);
    Pthread* const storage = thread->_handleStorage;
    if (const auto found = joinedThreads.find(storage); found != joinedThreads.end()) {
        PthreadPrivate* const previous = ForgetJoinedThread(found);
        if (previous != thread) ReleaseThread(previous);
    }
    joinedOrder.push_back(storage);
    joinedThreads.emplace(storage, RetainedJoinedThread{thread, std::prev(joinedOrder.end())});
    if (joinedThreads.size() > MAX_RETAINED_JOINED_THREADS)
        ReleaseThread(ForgetJoinedThread(joinedThreads.find(joinedOrder.front())));
}

static void RecycleJoinedThread(Pthread* storage) {
    std::lock_guard lock(joinedLock);
    const auto found = joinedThreads.find(storage);
    if (found == joinedThreads.end()) return;
    ReleaseThread(ForgetJoinedThread(found));
}

#ifdef _WIN32
// The title's job workers ("BPE JobWorkerThread CPU0".."CPU12") spin at full load on one core each.
// Pinning them to the efficiency cores of a hybrid CPU (APS5_JOB_AFFINITY=1, with the driver's
// worker pinning) measured 0 to -9 % at the video stage, so the default leaves them free;
// APS5_JOB_AFFINITY_MASK=<hex> picks the cores.
static constexpr const char* JOB_WORKER_PREFIX = "BPE JobWorkerThread";

static std::uint64_t JobWorkerMask() {
    static const std::uint64_t mask = [] {
        if (std::getenv("APS5_NO_JOB_AFFINITY") != nullptr) return std::uint64_t{0};
        const auto requested = CpuTopology::MaskFromEnvironment("APS5_JOB_AFFINITY_MASK");
        if (requested != 0) return requested;
        if (std::getenv("APS5_JOB_AFFINITY") == nullptr) return std::uint64_t{0};
        const auto& layout = CpuTopology::Get();
        return layout.hybrid ? layout.efficient : std::uint64_t{0};
    }();
    return mask;
}

static void ApplyJobAffinity(PthreadPrivate& thread, void* handle) {
    if (thread.name.compare(0, std::strlen(JOB_WORKER_PREFIX), JOB_WORKER_PREFIX) != 0) return;
    const auto mask = JobWorkerMask();
    if (mask == 0) return;
    static std::once_flag summary;
    std::call_once(summary, [mask] {
        const auto& layout = CpuTopology::Get();
        std::fprintf(stderr, "[affinity] job worker threads -> 0x%llx (hybrid=%d efficient=0x%llx performant=0x%llx process=0x%llx)\n", static_cast<unsigned long long>(mask), layout.hybrid ? 1 : 0, static_cast<unsigned long long>(layout.efficient), static_cast<unsigned long long>(layout.performant), static_cast<unsigned long long>(layout.process));
    });
    CpuTopology::PinTraced(thread.name.c_str(), handle, mask);
}
#endif

static std::uint64_t GuestThreadMask() {
    static const std::uint64_t mask = [] {
        const auto requested = CpuTopology::MaskFromEnvironment("APS5_GUEST_AFFINITY_MASK");
        if (requested != 0) return requested;
        if (std::getenv("APS5_GUEST_AFFINITY") == nullptr) return std::uint64_t{0};
        const auto& layout = CpuTopology::Get();
        return layout.hybrid ? layout.efficient : std::uint64_t{0};
    }();
    return mask;
}

static void ApplyGuestAffinity(const PthreadPrivate& thread) {
    const auto mask = GuestThreadMask();
    if (mask == 0) return;
    static std::once_flag summary;
    std::call_once(summary, [mask] {
        const auto& layout = CpuTopology::Get();
        std::fprintf(stderr, "[affinity] guest threads -> 0x%llx (hybrid=%d efficient=0x%llx performant=0x%llx process=0x%llx)\n", static_cast<unsigned long long>(mask), layout.hybrid ? 1 : 0, static_cast<unsigned long long>(layout.efficient), static_cast<unsigned long long>(layout.performant), static_cast<unsigned long long>(layout.process));
    });
    CpuTopology::PinTraced(thread.name.empty() ? "guest thread" : thread.name.c_str(), nullptr, mask);
}

struct NativeThreadArgs {
    std::unique_ptr<ThreadArgs> guest;
    std::future<bool> start;
    std::promise<void> initialized;
};

#ifdef _WIN32
static std::wstring ThreadDescription(const std::string& name) {
    if (name.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, name.data(), static_cast<int>(name.size()), nullptr, 0);
    std::wstring description(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, name.data(), static_cast<int>(name.size()), description.data(), length);
    return description;
}

static unsigned __stdcall StartNativeThread(void* opaque) {
    std::uint32_t incomingMxcsr = 0;
    asm volatile("stmxcsr %0" : "=m"(incomingMxcsr));
    std::unique_ptr<NativeThreadArgs> args(static_cast<NativeThreadArgs*>(opaque));
    auto* self = args->guest->self;
    self->hostMxcsr = incomingMxcsr;
    try {
        ULONG_PTR low = 0;
        ULONG_PTR high = 0;
        GetCurrentThreadStackLimits(&low, &high);
        if (high <= low || high - low < self->stackSize)
            throw std::runtime_error("Cannot query guest thread stack");
        self->stackAddress = reinterpret_cast<void*>(high - self->stackSize);
        if (!CommittedReadWrite(high - self->stackSize, high))
            throw std::runtime_error("Guest thread stack is not fully committed");
        self->threadId = std::this_thread::get_id();
        CurrentGuestState().current = self;
        ApplyGuestAffinity(*self);
        if (!self->name.empty()) {
            SetThreadDescription(GetCurrentThread(), ThreadDescription(self->name).c_str());
            ApplyJobAffinity(*self, nullptr);
        }
        args->initialized.set_value();
    } catch (...) {
        args->initialized.set_exception(std::current_exception());
        return 0;
    }
    if (!args->start.get())
        return 0;
    auto guest = std::move(args->guest);
    args.reset();
    RunThread(std::move(guest));
    HoldStackUntilCollected(self);
    CurrentGuestState().current = nullptr;
    asm volatile("ldmxcsr %0" : : "m"(self->hostMxcsr));
    LeaveHostThread(self);
}
#else
static void* StartNativeThread(void* opaque) {
    std::uint32_t incomingMxcsr = 0;
    asm volatile("stmxcsr %0" : "=m"(incomingMxcsr));
    std::unique_ptr<NativeThreadArgs> args(static_cast<NativeThreadArgs*>(opaque));
    auto* self = args->guest->self;
    self->hostMxcsr = incomingMxcsr;
    try {
        std::uintptr_t low = 0;
        std::uintptr_t high = 0;
        const auto reserve = HostStackReserve();
        if (!HostStackLimits(&low, &high) || high - low < reserve + self->stackSize + PS5_PAGE_SIZE - 1)
            throw std::runtime_error("Cannot query guest thread stack");
        self->stackAddress = reinterpret_cast<void*>((high - reserve - self->stackSize) & ~std::uintptr_t{PS5_PAGE_SIZE - 1});
        self->threadId = std::this_thread::get_id();
#if defined(__linux__)
        self->hostTid = static_cast<int>(gettid());
        RegisterGuestStackMapping(self);
        if (!self->name.empty()) static_cast<void>(ThreadName::SetCurrent(self->name.c_str()));
#endif
        ApplyGuestAffinity(*self);
        args->initialized.set_value();
    } catch (...) {
        args->initialized.set_exception(std::current_exception());
        return nullptr;
    }
    if (!args->start.get())
        return nullptr;
    auto* guest = args->guest.release();
    args.reset();
    struct ThreadGuard {
        PthreadPrivate* self;
        ~ThreadGuard() {
            CurrentGuestState().current = nullptr;
            ReleaseThread(self);
        }
    } guard{self};
    const auto stackEnd = reinterpret_cast<std::uintptr_t>(self->stackAddress) + self->stackSize;
    if (const auto frame = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)); frame > stackEnd)
        static_cast<volatile unsigned char*>(alloca(frame - stackEnd))[0] = 0;
    std::jmp_buf exitJump;
    if (_setjmp(exitJump) == 0) {
        threadExitJump = &exitJump;
        RunThread(std::unique_ptr<ThreadArgs>(guest));
    }
    threadExitJump = nullptr;
    asm volatile("ldmxcsr %0" : : "m"(self->hostMxcsr));
    return nullptr;
}
#endif

extern "C" {

int APS5_VABI scePthreadCreate(Pthread* thread, const PthreadAttr* attr, PthreadEntry entry, void* arg, const char* name) {
    if (!thread) GuestFault_nid_no_patch(__func__);
    if (!entry) throw std::runtime_error("scePthreadCreate: null arg");
    Pthread previous = nullptr;
    if (!GuestCopyIn_nid_no_patch(&previous, thread, sizeof(previous)) || !GuestCopyOut_nid_no_patch(thread, &previous, sizeof(previous)))
        return SCE_KERNEL_ERROR_EFAULT;
    PthreadAttr attributes = nullptr;
    if (attr && !GuestCopyIn_nid_no_patch(&attributes, attr, sizeof(attributes)))
        return SCE_KERNEL_ERROR_EFAULT;
    std::string nameCopy;
    if (name) {
        const int error = CopyGuestString_nid_no_patch(name, GUEST_THREAD_NAME_CAPACITY, nameCopy);
        if (error != 0) {
            *thread = nullptr;
            if (error == 63) {
                *__error_nid_postfix() = error;
                return SCE_KERNEL_ERROR_ENAMETOOLONG;
            }
            if (error == 12) return SCE_KERNEL_ERROR_ENOMEM;
            return SCE_KERNEL_ERROR_EFAULT;
        }
    }
    std::unique_ptr<PthreadPrivate> p;
    try {
        p = std::make_unique<PthreadPrivate>(attributes);
    } catch (const std::invalid_argument&) {
        return SCE_KERNEL_ERROR_EINVAL;
    }
    bool detached = false;
    if (attributes) detached = (attributes->_detachstate == DETACH_DETACHED);
    p->_detached = detached;
    p->stackSize = attributes ? attributes->_stacksize : GetDefaultStackSize_nid_no_patch();
    if (attributes) {
        if (attributes->_inheritsched != GUEST_INHERIT_SCHED)
            p->scope = attributes->_scope;
        else if (CurrentGuestState().current)
            p->scope = CurrentGuestState().current->scope;
    } else if (CurrentGuestState().current) {
        p->scope = CurrentGuestState().current->scope;
    }
    if (name) p->name = std::move(nameCopy);
    p->createdSuspended = attributes && attributes->_createSuspended;
    if (p->createdSuspended) p->suspended.store(true, std::memory_order_seq_cst);
    p->pendingException.store(0, std::memory_order_relaxed);
    std::promise<bool> start;
    auto args = std::make_unique<ThreadArgs>(ThreadArgs{entry, arg, p.get()});
    sigprocmask_nid_postfix(1, nullptr, &args->guestSignalMask);
#if defined(_WIN32) || defined(__APPLE__)
    args->gsBase = GuestGsGet_nid_no_patch();
#endif
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    if (p->stackSize < MIN_STACK_SIZE || p->stackSize > std::numeric_limits<unsigned>::max() - HOST_STACK_MARGIN - system.dwPageSize)
        throw std::runtime_error("scePthreadCreate: invalid Windows stack size");
    const std::size_t nativeStack = (p->stackSize + HOST_STACK_MARGIN + system.dwPageSize - 1) / system.dwPageSize * system.dwPageSize;
    auto native = std::make_unique<NativeThreadArgs>(NativeThreadArgs{std::move(args), start.get_future(), {}});
    auto initialized = native->initialized.get_future();
    auto handle = _beginthreadex(nullptr, static_cast<unsigned>(nativeStack), StartNativeThread, native.get(), 0, nullptr);
    if (handle == 0) {
        ReleaseAllEndedStacks();
        handle = _beginthreadex(nullptr, static_cast<unsigned>(nativeStack), StartNativeThread, native.get(), 0, nullptr);
    }
    if (handle == 0)
        throw std::system_error(errno, std::generic_category(), "Creating guest thread");
    {
        std::lock_guard lock(CpuClocks().lock);
        p->nativeHandle = reinterpret_cast<void*>(handle);
        ApplyHostThreadPriority(p.get(), p->priority.load(std::memory_order_relaxed));
    }
    native.release();
    try {
        initialized.get();
    } catch (...) {
        start.set_value(false);
        WaitForSingleObject(p->nativeHandle, INFINITE);
        CloseHandle(p->nativeHandle);
        throw;
    }
    auto* published = p.release();
    published->_handleStorage = thread;
    *thread = published;
    start.set_value(true);
    RecycleJoinedThread(thread);
    if (detached)
        ReleaseThread(published);
#else
    const auto reserve = HostStackReserve();
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    if (p->stackSize < MIN_STACK_SIZE || p->stackSize > std::numeric_limits<std::size_t>::max() - reserve - HOST_STACK_MARGIN - page)
        throw std::runtime_error("scePthreadCreate: invalid stack size");
    const std::size_t nativeStack = (p->stackSize + reserve + HOST_STACK_MARGIN + page - 1) / page * page;
    sigset_t creatorMask;
    pthread_sigmask(SIG_SETMASK, nullptr, &creatorMask);
    args->signalMask = creatorMask;
#if defined(__linux__)
    ReapRetiredStacks();
    AllocateGuestStack(p.get(), nativeStack);
#endif
    auto native = std::make_unique<NativeThreadArgs>(NativeThreadArgs{std::move(args), start.get_future(), {}});
    auto initialized = native->initialized.get_future();
    pthread_attr_t nativeAttr;
    if (const int result = pthread_attr_init(&nativeAttr); result != 0) {
        FreeGuestStack(p.get());
        throw std::system_error(result, std::generic_category(), "Creating guest thread");
    }
#if defined(__linux__)
    int created = pthread_attr_setstack(&nativeAttr, static_cast<char*>(p->guestStack) + GUEST_STACK_GUARD, p->guestStackBytes - GUEST_STACK_GUARD - GUEST_STACK_TOP_MARGIN);
#else
    int created = pthread_attr_setstacksize(&nativeAttr, nativeStack);
#endif
    if (created == 0) {
        sigset_t allSignals;
        sigfillset(&allSignals);
#ifdef __APPLE__
        KeepHostFaultSignalsUnblocked(allSignals);
#endif
        pthread_sigmask(SIG_BLOCK, &allSignals, nullptr);
        created = pthread_create(&p->hostThread, &nativeAttr, StartNativeThread, native.get());
        pthread_sigmask(SIG_SETMASK, &creatorMask, nullptr);
    }
    pthread_attr_destroy(&nativeAttr);
    if (created != 0) {
        FreeGuestStack(p.get());
        throw std::system_error(created, std::generic_category(), "Creating guest thread");
    }
    native.release();
    try {
        initialized.get();
        if (detached) {
            if (const int result = pthread_detach(p->hostThread); result != 0)
                throw std::system_error(result, std::generic_category(), "Detaching guest thread");
            RetireGuestStack(p.get());
        }
    } catch (...) {
        start.set_value(false);
        pthread_join(p->hostThread, nullptr);
        FreeGuestStack(p.get());
        throw;
    }
    auto* published = p.release();
    published->_handleStorage = thread;
    *thread = published;
    start.set_value(true);
    RecycleJoinedThread(thread);
    if (detached)
        ReleaseThread(published);
#endif
    return SCE_OK;
}

struct JoinWaitExit {
    Pthread thread;
    std::unique_lock<std::mutex>* lock;
};

static void ReleaseJoinWaitOnThreadExit(void* raw) {
    auto* context = static_cast<JoinWaitExit*>(raw);
    if (context->lock->owns_lock()) context->lock->unlock();
    const std::lock_guard lock(context->thread->_join_mtx);
    context->thread->_joining = false;
}

static const auto ReleaseJoinTargetOnThreadExit = [](void* argument) APS5_VABI {
    static_cast<GuestThreadReference*>(argument)->Reset();
};

class JoinTargetGuard {
public:
    explicit JoinTargetGuard(GuestThreadReference& target) : target(target) {
        __pthread_cleanup_push_imp_nid_postfix(ReleaseJoinTargetOnThreadExit, &target, &handler);
    }
    ~JoinTargetGuard() { __pthread_cleanup_pop_imp_nid_postfix(0); }
    JoinTargetGuard(const JoinTargetGuard&) = delete;
    JoinTargetGuard& operator=(const JoinTargetGuard&) = delete;

private:
    GuestThreadReference& target;
    CleanupHandler handler{};
};

int APS5_VABI JoinThread_nid_no_patch(Pthread thread, void** retval, const KernelTimespec* abstime) {
    if (!thread) return SCE_KERNEL_ERROR_EINVAL;
    GuestThreadReference reference;
    auto registered = LockRegisteredGuestThread(thread);
    if (!registered) return SCE_KERNEL_ERROR_ESRCH;
    if (!reference.Retain(thread)) return SCE_KERNEL_ERROR_ESRCH;
    JoinTargetGuard targetGuard(reference);
    if (thread == CurrentGuestState().current) return SCE_KERNEL_ERROR_EDEADLK;
    if (thread->_detached) return SCE_KERNEL_ERROR_EINVAL;
    if (thread->_joined.load(std::memory_order_acquire)) return SCE_KERNEL_ERROR_ESRCH;
    registered.unlock();
    if (const auto hook = joinWindowTestHook.exchange(nullptr, std::memory_order_relaxed)) hook(thread);
    if (ThreadCancel::Requested()) {
        reference.Reset();
        ThreadCancel::Check();
    }
    registered = LockRegisteredGuestThread(thread);
    if (!registered) return SCE_KERNEL_ERROR_ESRCH;
    std::optional<TimedWait::DeliveryDeferral> joinDelivery;
    {
        std::unique_lock lock(thread->_join_mtx);
        if (thread->_detached) return SCE_KERNEL_ERROR_EINVAL;
        if (thread->_joined.load(std::memory_order_acquire)) return SCE_KERNEL_ERROR_ESRCH;
        if (thread->_joining) return SCE_KERNEL_ERROR_EOPNOTSUPP;
        thread->_joining = true;
        registered.unlock();
        JoinWaitExit exitContext{thread, &lock};
        TimedWait::ThreadExitCleanup exitCleanup;
        exitCleanup.Register(ReleaseJoinWaitOnThreadExit, &exitContext);
        while (!thread->_finished.load()) {
            std::optional<std::uint64_t> deadline;
            if (abstime != nullptr) {
                KernelTimespec now{};
                if (clock_gettime_nid_postfix(0, &now) != 0) {
                    thread->_joining = false;
                    throw std::runtime_error("Joining guest thread: realtime clock unavailable");
                }
                if (abstime->tv_sec < now.tv_sec || (abstime->tv_sec == now.tv_sec && abstime->tv_nsec <= now.tv_nsec)) {
                    thread->_joining = false;
                    return SCE_KERNEL_ERROR_ETIMEDOUT;
                }
                const auto seconds = static_cast<std::uint64_t>(abstime->tv_sec) - static_cast<std::uint64_t>(now.tv_sec);
                const auto nanos = seconds > 1 ? std::int64_t{1000000000} : static_cast<std::int64_t>(seconds) * 1000000000 + abstime->tv_nsec - now.tv_nsec;
                deadline = TimedWait::DeadlineNanos(static_cast<std::uint64_t>((nanos + 999) / 1000));
            }
            ThreadCancel::Wait(thread->_join_cv, lock, deadline);
            if (ThreadCancel::Requested()) {
                thread->_joining = false;
                exitCleanup.Unregister();
                lock.unlock();
                reference.Reset();
                ThreadCancel::Check();
                lock.lock();
                thread->_joining = true;
                exitCleanup.Register(ReleaseJoinWaitOnThreadExit, &exitContext);
            }
        }
        thread->_joining = false;
        joinDelivery.emplace();
        if (thread->_joined.exchange(true, std::memory_order_acq_rel)) {
            joinDelivery.reset();
            TimedWait::DeliverDeferred();
            return SCE_KERNEL_ERROR_ESRCH;
        }
    }
#ifdef _WIN32
    thread->_collected_cv.notify_all();
    if (WaitForSingleObject(thread->nativeHandle, INFINITE) != WAIT_OBJECT_0)
        throw std::system_error(GetLastError(), std::system_category(), "Joining guest thread");
#else
    if (const int result = pthread_join(thread->hostThread, nullptr); result != 0)
        throw std::system_error(result, std::generic_category(), "Joining guest thread");
    FreeGuestStack(thread);
#endif
    void* const returned = thread->_retval;
    const bool stored = !retval || GuestCopyOut_nid_no_patch(retval, &returned, sizeof(returned));
    RetainJoinedThread(thread);
    joinDelivery.reset();
    TimedWait::DeliverDeferred();
    return stored ? SCE_OK : SCE_KERNEL_ERROR_EFAULT;
}

int APS5_VABI scePthreadJoin(Pthread thread, void** retval) {
    return JoinThread_nid_no_patch(thread, retval, nullptr);
}

int APS5_VABI scePthreadDetach(Pthread thread) {
    if (!thread) return SCE_KERNEL_ERROR_EINVAL;
    GuestThreadReference reference;
    auto registered = LockRegisteredGuestThread(thread);
    if (!registered) return SCE_KERNEL_ERROR_ESRCH;
    if (!reference.Retain(thread)) return SCE_KERNEL_ERROR_ESRCH;
    {
        std::lock_guard lock(thread->_join_mtx);
        if (thread->_joined.load(std::memory_order_acquire)) return SCE_KERNEL_ERROR_ESRCH;
        if (thread->_detached || thread->_joining) return SCE_KERNEL_ERROR_EINVAL;
        thread->_detached = true;
    }
    registered.unlock();
#ifdef _WIN32
    thread->_collected_cv.notify_all();
    ReleaseThread(thread);
#else
    if (const int result = pthread_detach(thread->hostThread); result != 0)
        throw std::system_error(result, std::generic_category(), "Detaching guest thread");
    RetireGuestStack(thread);
    ReleaseThread(thread);
#endif
    return SCE_OK;
}

void APS5_VABI scePthreadExit(void* retval) {
    if (!CurrentGuestState().current)
        throw std::runtime_error("scePthreadExit: current thread is not registered");
    auto* self = CurrentGuestState().current;
    CurrentGuestState().exiting = true;
    ThreadCancel::RetireIoStack(std::numeric_limits<std::uintptr_t>::max());
#ifndef _WIN32
    {
        TimedWait::DeliveryDeferral deferral;
        TimedWait::RunThreadExitCleanup();
        ThreadCancel::EndWait();
        TimedWait::ReleaseAbandonedWaits();
    }
    TimedWait::DeliverDeferred();
#else
    TimedWait::RunThreadExitCleanup();
    ThreadCancel::EndWait();
    TimedWait::ReleaseAbandonedWaits();
#endif
    while (CurrentGuestState().cleanupHandlers) __pthread_cleanup_pop_imp_nid_postfix(1);
    finishThread(self, retval);
    CurrentGuestState().current = nullptr;
    asm volatile("ldmxcsr %0" : : "m"(self->hostMxcsr));
#ifdef _WIN32
    HoldStackUntilCollected(self);
    LeaveHostThread(self);
#else
    if (threadExitJump)
        _longjmp(*threadExitJump, 1);
    pthread_exit(retval);
#endif
    throw std::runtime_error("Native thread exit returned");
}

Pthread APS5_VABI scePthreadSelf() {
#ifdef _WIN32
    if (!CurrentGuestState().current) {
        auto adopted = std::make_unique<PthreadPrivate>();
        std::uint32_t currentMxcsr = 0x1f80;
        asm volatile("stmxcsr %0" : "=m"(currentMxcsr));
        adopted->hostMxcsr = currentMxcsr;
        HANDLE handle = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &handle, 0, FALSE, DUPLICATE_SAME_ACCESS))
            throw std::system_error(GetLastError(), std::system_category(), "Adopting guest thread");
        adopted->nativeHandle = handle;
        adopted->hostAdopted = true;
        adopted->initialThread.store(IsInitialPthread_nid_no_patch(), std::memory_order_release);
        adopted->threadId = std::this_thread::get_id();
        adopted->_detached = true;
        adopted->references.store(1, std::memory_order_relaxed);
        TimedWait::BindThreadWaitState(&adopted->waitCount);
        SetStackFromHost(adopted.get());
        auto* published = adopted.release();
        CurrentGuestState().current = published;
        published->started.store(true, std::memory_order_seq_cst);
    }
#else
    if (!CurrentGuestState().current) {
        adoptedThread = std::make_unique<PthreadPrivate>();
        std::uint32_t currentMxcsr = 0x1f80;
        asm volatile("stmxcsr %0" : "=m"(currentMxcsr));
        adoptedThread->hostMxcsr = currentMxcsr;
        adoptedThread->_detached = true;
        adoptedThread->_adopted = true;
        adoptedThread->initialThread.store(IsInitialPthread_nid_no_patch(), std::memory_order_release);
        BindHostCpuClock(adoptedThread.get());
        adoptedThread->threadId = std::this_thread::get_id();
        adoptedThread->hostThread = pthread_self();
#ifdef __linux__
        adoptedThread->hostTid = static_cast<int>(gettid());
#endif
        SetStackFromHost(adoptedThread.get());
        CurrentGuestState().current = adoptedThread.get();
#ifdef __linux__
        UnblockGuestThreadPark();
#endif
        adoptedThread->started.store(true, std::memory_order_seq_cst);
    }
#endif
    return CurrentGuestState().current;
}

void APS5_VABI scePthreadYield() {
#ifdef _WIN32
    thread_local unsigned int spins = 0;
    thread_local std::uint64_t lastTsc = 0;
    const auto now = __rdtsc();
    if (now - lastTsc > 10000) {
        spins = 0;
    }
    lastTsc = now;
    if (SwitchToThread()) {
        spins = 0;
        return;
    }
    if (++spins < 512) {
        _mm_pause();
        return;
    }
    spins = 0;
    Sleep(1);
    lastTsc = __rdtsc();
#else
    std::this_thread::yield();
#endif
}

int APS5_VABI scePthreadCancel(Pthread thread) {
    if (!thread) return SCE_KERNEL_ERROR_EINVAL;
    GuestThreadReference reference;
    auto registered = LockRegisteredGuestThread(thread);
    if (!registered) return SCE_KERNEL_ERROR_ESRCH;
    if (!reference.Retain(thread)) return SCE_KERNEL_ERROR_ESRCH;
    registered.unlock();
    thread->cancelPending.store(true);
#ifdef _WIN32
    for (;;) {
        {
            std::lock_guard lock(thread->cancelLock);
            if (thread->_finished.load(std::memory_order_acquire) || thread->cancelWaitInactive) return SCE_OK;
            if (thread->cancelIo) thread->cancelIo->Wake();
            else if (!thread->cancelWait) return SCE_OK;
            if (thread->cancelWait) thread->cancelWait->NotifyAll();
            if (thread == CurrentGuestState().current || thread->parked.load(std::memory_order_seq_cst) != 0) return SCE_OK;
        }
        scePthreadYield();
    }
#else
    for (;;) {
        bool done = false;
        {
            TimedWait::DeliveryDeferral deferral;
            std::lock_guard lock(thread->cancelLock);
            if (thread->_finished.load(std::memory_order_acquire) || thread->cancelWaitInactive) done = true;
            else {
                if (thread->cancelIo) thread->cancelIo->Wake();
                else if (!thread->cancelWait) done = true;
                if (thread->cancelWait) thread->cancelWait->NotifyAll();
            }
        }
        TimedWait::DeliverDeferred();
        if (done || thread == CurrentGuestState().current) return SCE_OK;
        scePthreadYield();
    }
#endif
}

void APS5_VABI __pthread_cleanup_push_imp_nid_postfix(void (APS5_VABI* routine)(void*), void* argument, void* info) {
    auto* handler = static_cast<CleanupHandler*>(info);
    handler->routine = routine;
    handler->argument = argument;
    handler->onHeap = 0;
    handler->previous = CurrentGuestState().cleanupHandlers;
    CurrentGuestState().cleanupHandlers = handler;
}

void APS5_VABI __pthread_cleanup_pop_imp_nid_postfix(int execute) {
    auto* handler = CurrentGuestState().cleanupHandlers;
    if (!handler) return;
    CurrentGuestState().cleanupHandlers = handler->previous;
    if (execute) handler->routine(handler->argument);
    if (handler->onHeap) delete handler;
}

void APS5_VABI pthread_cleanup_push_nid_postfix(void (APS5_VABI* routine)(void*), void* argument) {
    auto* handler = new CleanupHandler{CurrentGuestState().cleanupHandlers, routine, argument, 1};
    CurrentGuestState().cleanupHandlers = handler;
}

void APS5_VABI pthread_cleanup_pop_nid_postfix(int execute) {
    __pthread_cleanup_pop_imp_nid_postfix(execute);

}

int APS5_VABI scePthreadEqual(Pthread thread1, Pthread thread2) {
    return thread1 == thread2 ? 1 : 0;
}

KernelCpumask APS5_VABI sceKernelGetAvailableCpumask(void) {
    return DEFAULT_THREAD_AFFINITY;
}

int APS5_VABI scePthreadGetaffinity(Pthread thread, KernelCpumask* mask) {
    if (!thread || !mask) return SCE_KERNEL_ERROR_EINVAL;
    KernelCpumask affinity;
    {
        auto registered = LockRegisteredGuestThread(thread);
        if (!registered) return SCE_KERNEL_ERROR_ESRCH;
        affinity = thread->affinity.load(std::memory_order_relaxed);
    }
    if (!GuestCopyOut_nid_no_patch(mask, &affinity, sizeof(affinity))) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_OK;
}

static int ThreadNameFault() {
    *__error_nid_postfix() = 14;
    return SCE_KERNEL_ERROR_EFAULT;
}

int APS5_VABI scePthreadGetname(Pthread thread, char* name) {
    if (!thread) return SCE_KERNEL_ERROR_ESRCH;
    if (!name) return ThreadNameFault();
    char copy[THREAD_NAME_CAPACITY];
    std::size_t length = 0;
    {
        auto registered = LockRegisteredGuestThread(thread);
        if (!registered) return SCE_KERNEL_ERROR_ESRCH;
        std::lock_guard lock(thread->nameLock);
        length = std::min<std::size_t>(thread->name.size(), THREAD_NAME_CAPACITY - 1);
        std::memcpy(copy, thread->name.data(), length);
        copy[length] = '\0';
    }
    if (!GuestCopyOut_nid_no_patch(name, copy, length + 1)) return ThreadNameFault();
    return SCE_OK;
}

int APS5_VABI scePthreadGetprio(Pthread thread, int* prio) {
    if (!prio) return SCE_KERNEL_ERROR_EINVAL;
    int priority;
    {
        const auto live = LockLiveGuestThread(thread);
        if (!live) return SCE_KERNEL_ERROR_ESRCH;
        priority = thread->priority.load(std::memory_order_relaxed);
    }
    if (!GuestCopyOut_nid_no_patch(prio, &priority, sizeof(priority))) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_OK;
}

int APS5_VABI scePthreadGetthreadid(void) {
    return static_cast<int>(scePthreadSelf()->tid);
}

int APS5_VABI scePthreadRename(Pthread thread, const char* name) {
    if (!LockRegisteredGuestThread(thread)) return SCE_KERNEL_ERROR_ESRCH;
    std::string copy;
    if (name) {
        if (const int error = CopyGuestString_nid_no_patch(name, GUEST_THREAD_NAME_CAPACITY, copy)) {
            if (error != 14 && error != 63) return SCE_KERNEL_ERROR_ENOMEM;
            *__error_nid_postfix() = error;
            return error == 14 ? SCE_KERNEL_ERROR_EFAULT : SCE_KERNEL_ERROR_ENAMETOOLONG;
        }
    }
    auto registered = LockRegisteredGuestThread(thread);
    if (!registered) return SCE_KERNEL_ERROR_ESRCH;
    std::lock_guard lock(thread->nameLock);
    thread->name = std::move(copy);
#ifdef _WIN32
    SetThreadDescription(static_cast<HANDLE>(thread->nativeHandle), ThreadDescription(thread->name).c_str());
    ApplyJobAffinity(*thread, thread->nativeHandle);
#elif defined(__linux__)
    if (thread == CurrentGuestState().current) static_cast<void>(ThreadName::SetCurrent(thread->name.c_str()));
    else static_cast<void>(ThreadName::SetTask(thread->hostTid, thread->name.c_str()));
#endif
    return SCE_OK;
}

int APS5_VABI scePthreadSetaffinity(Pthread thread, KernelCpumask mask) {
    if (!thread || mask == 0) return SCE_KERNEL_ERROR_EINVAL;
    auto& registry = CpuClocks();
    std::lock_guard lock(registry.lock);
    bool found = false;
    for (const auto& [id, registered] : registry.threads) {
        if (registered == thread) {
            found = true;
            break;
        }
    }
    if (!found) return SCE_KERNEL_ERROR_ESRCH;
    const KernelCpumask clipped = mask & registry.processAffinity;
    if (clipped == 0) return SCE_KERNEL_ERROR_EINVAL;
    thread->affinity.store(clipped, std::memory_order_relaxed);
    thread->explicitAffinity.store(true, std::memory_order_relaxed);
    return SCE_OK;
}

int APS5_VABI scePthreadSetcancelstate(int state, int* old_state) {
    if (state != GUEST_CANCEL_ENABLE && state != GUEST_CANCEL_DISABLE) return SCE_KERNEL_ERROR_EINVAL;
    const int previous = CurrentGuestState().cancelState;
    CurrentGuestState().cancelState = state;
    if (old_state) {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(old_state, &previous, sizeof(previous));
        errno = savedErrno;
        if (!copied) GuestFault_nid_no_patch(__func__);
    }
    if (CurrentGuestState().cancelType == GUEST_CANCEL_ASYNCHRONOUS) ThreadCancel::Check();
    return SCE_OK;
}

int APS5_VABI scePthreadSetcanceltype(int type, int* old_type) {
    if (type != GUEST_CANCEL_DEFERRED && type != GUEST_CANCEL_ASYNCHRONOUS) return SCE_KERNEL_ERROR_EINVAL;
    if (old_type) {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(old_type, &CurrentGuestState().cancelType, sizeof(int));
        errno = savedErrno;
        if (!copied) return SCE_KERNEL_ERROR_EFAULT;
    }
    CurrentGuestState().cancelType = type;
    if (CurrentGuestState().cancelType == GUEST_CANCEL_ASYNCHRONOUS) ThreadCancel::Check();
    return SCE_OK;
}

void APS5_VABI scePthreadTestcancel() {
    ThreadCancel::Check();
}

int APS5_VABI scePthreadSetprio(Pthread thread, int prio) {
    if (!thread) return SCE_KERNEL_ERROR_EINVAL;
    const auto live = LockLiveGuestThread(thread);
    if (!live) return SCE_KERNEL_ERROR_ESRCH;
    const auto level = static_cast<std::uint32_t>(prio) & 0xffffu;
    if (!((level >= 256 && level <= 767) || (level >= 896 && level <= 959))) {
        *__error_nid_postfix() = GUEST_EINVAL;
        return SCE_KERNEL_ERROR_EINVAL;
    }
    thread->priority.store(prio, std::memory_order_relaxed);
    ApplyHostThreadPriority(thread, prio);
    return SCE_OK;
}

static std::mutex sceOnceMutex;
static TimedWait::Condition sceOnceChanged;
static std::unordered_set<int32_t*> sceOnceRunning;

struct OnceWaitStateLock {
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
        TimedWait::DeliverDeferred();
#endif
    }
};

static bool ReadSceOnceState(const int32_t* once, int32_t& state) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&state, once, sizeof(state));
    errno = savedErrno;
    return copied;
}

static bool WriteSceOnceState(int32_t* once, int32_t state) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(once, &state, sizeof(state));
    errno = savedErrno;
    return copied;
}

static void APS5_VABI ResetOnce(void* once) {
    auto* const control = static_cast<int32_t*>(once);
#ifndef _WIN32
    {
        TimedWait::DeliveryDeferral deferral;
        {
            std::lock_guard lock(sceOnceMutex);
            WriteSceOnceState(control, 0);
            sceOnceRunning.erase(control);
        }
        sceOnceChanged.NotifyAll();
    }
    TimedWait::DeliverDeferred();
#else
    {
        std::lock_guard lock(sceOnceMutex);
        WriteSceOnceState(control, 0);
        sceOnceRunning.erase(control);
    }
    sceOnceChanged.NotifyAll();
#endif
}

int APS5_VABI scePthreadOnce(int32_t* once, void (APS5_VABI* init)(void)) {
    if (!once || !init) return SCE_KERNEL_ERROR_EINVAL;
    constexpr int32_t Never = 0;
    constexpr int32_t Done = 1;
    constexpr int32_t Running = 2;
    OnceWaitStateLock stateLock{sceOnceMutex};
    std::unique_lock<OnceWaitStateLock> lock(stateLock);
    sceOnceChanged.Wait(lock, [&] {
        return !sceOnceRunning.contains(once);
    });
    int32_t state = Never;
    if (!ReadSceOnceState(once, state)) return SCE_KERNEL_ERROR_EFAULT;
    if (state == Running) return SCE_KERNEL_ERROR_EFAULT;
    if (state != Never) return SCE_OK;
    sceOnceRunning.insert(once);
    if (!WriteSceOnceState(once, Running)) {
#ifndef _WIN32
        {
            TimedWait::DeliveryDeferral deferral;
            sceOnceRunning.erase(once);
            lock.unlock();
            sceOnceChanged.NotifyAll();
        }
        TimedWait::DeliverDeferred();
#else
        sceOnceRunning.erase(once);
        lock.unlock();
        sceOnceChanged.NotifyAll();
#endif
        return SCE_KERNEL_ERROR_EFAULT;
    }
    CleanupHandler reset{};
    void* const mark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(ResetOnce, once, &reset);
    lock.unlock();

    try {
        init();
    } catch (...) {
#ifndef _WIN32
        {
            TimedWait::DeliveryDeferral deferral;
            ThreadCancel::CleanupRestore(mark);
            ResetOnce(once);
        }
        TimedWait::DeliverDeferred();
#else
        ThreadCancel::CleanupRestore(mark);
        ResetOnce(once);
#endif
        throw;
    }
#ifndef _WIN32
    bool updated = false;
    {
        TimedWait::DeliveryDeferral deferral;
        ThreadCancel::CleanupRestore(mark);
        lock.lock();
        updated = WriteSceOnceState(once, Done);
        sceOnceRunning.erase(once);
        lock.unlock();
        sceOnceChanged.NotifyAll();
    }
    TimedWait::DeliverDeferred();
#else
    ThreadCancel::CleanupRestore(mark);
    lock.lock();
    const bool updated = WriteSceOnceState(once, Done);
    sceOnceRunning.erase(once);
    lock.unlock();
    sceOnceChanged.NotifyAll();
#endif
    return updated ? SCE_OK : SCE_KERNEL_ERROR_EFAULT;
}

}

void ApplyHostThreadPriority(PthreadPrivate* thread, int priority) {
#ifdef _WIN32
    if (!thread || !thread->nativeHandle) return;
    const auto level = static_cast<std::uint32_t>(priority) & 0xffffu;
    int hostPriority = THREAD_PRIORITY_NORMAL;
    if (level < static_cast<std::uint32_t>(DEFAULT_THREAD_PRIORITY)) {
        hostPriority = THREAD_PRIORITY_ABOVE_NORMAL;
    } else if (level > 767u) {
        hostPriority = THREAD_PRIORITY_LOWEST;
    } else if (level > static_cast<std::uint32_t>(DEFAULT_THREAD_PRIORITY)) {
        hostPriority = THREAD_PRIORITY_BELOW_NORMAL;
    }
    SetThreadPriority(static_cast<HANDLE>(thread->nativeHandle), hostPriority);
#else
    (void)thread;
    (void)priority;
#endif
}

extern "C" {

void APS5_VABI __pthread_cxa_finalize_nid_postfix(void* argument) {
    CxaFinalize_nid_no_patch(argument);
}

}
