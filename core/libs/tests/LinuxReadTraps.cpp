#include "prx/libc/include/GuestWriteWatch.hpp"
#include <atomic>
#include <barrier>
#include <chrono>
#include <csetjmp>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#include <sched.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <unistd.h>

#if !defined(__linux__)
#error The read trap tests cover the Linux write watch
#endif

using namespace GuestWriteWatch;

namespace {

constexpr int Skipped = 77;
constexpr std::uint8_t Stored = 0xab;

std::atomic<unsigned> resolved{0};
std::atomic<std::intptr_t> aliasOffset{0};
std::vector<std::pair<std::uintptr_t, std::size_t>> invalidatedPublications;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Resolve(std::uintptr_t begin, std::uintptr_t end) {
    std::memset(reinterpret_cast<void*>(begin + aliasOffset.load(std::memory_order_acquire)), Stored, end - begin);
    resolved.fetch_add(1, std::memory_order_acq_rel);
}

int Protection(const void* page) {
    const auto address = reinterpret_cast<std::uintptr_t>(page);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        char* parsed = nullptr;
        const auto first = static_cast<std::uintptr_t>(std::strtoull(line.c_str(), &parsed, 16));
        if (parsed == nullptr || *parsed != '-') continue;
        const auto last = static_cast<std::uintptr_t>(std::strtoull(parsed + 1, &parsed, 16));
        if (address < first || address >= last || parsed == nullptr || std::strlen(parsed) < 4) continue;
        return (parsed[1] == 'r' ? PROT_READ : 0) | (parsed[2] == 'w' ? PROT_WRITE : 0);
    }
    throw std::runtime_error("the page is not mapped");
}

struct Region {
    explicit Region(std::size_t pageCount, int protection = PROT_READ | PROT_WRITE) : page(static_cast<std::size_t>(::getpagesize())), bytes(pageCount * page) {
        void* mapped = mmap(nullptr, bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "cannot map the region");
        base = static_cast<std::uint8_t*>(mapped);
        if ((protection & PROT_WRITE) != 0) std::memset(base, 0x11, bytes);
        GuestWriteWatchRegister_nid_postfix(base, bytes);
        Require(GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes), "the region is not watched");
    }

    ~Region() {
        GuestWriteWatchUnregister_nid_postfix(base, bytes);
        munmap(base, bytes);
    }

    std::uintptr_t Address(std::size_t pageIndex = 0) const {
        return reinterpret_cast<std::uintptr_t>(base) + pageIndex * page;
    }

    std::uint8_t ReadFromThread(std::size_t offset) const {
        std::uint8_t value = 0;
        std::thread reader([&] { value = static_cast<volatile std::uint8_t*>(base)[offset]; });
        reader.join();
        return value;
    }

    std::size_t page;
    std::size_t bytes;
    std::uint8_t* base = nullptr;
};

void CheckTrap() {
    Region region(4);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 2 * region.page), "a read-write range was not trapped");
    Require(Protection(region.base) == PROT_NONE && Protection(region.base + region.page) == PROT_NONE, "a trapped page stayed accessible");
    Require(Protection(region.base + 2 * region.page) == (PROT_READ | PROT_WRITE), "a trap took a page outside its range");
    Require(region.ReadFromThread(region.page + 5) == Stored, "a read of a trapped page did not see the resolver's store");
    Require(resolved.load() == 1, "the resolver did not run exactly once");
    Require(Protection(region.base) == (PROT_READ | PROT_WRITE) && Protection(region.base + region.page) == (PROT_READ | PROT_WRITE), "a resolved trap did not give back its pages");
    Require(region.base[0] == Stored, "the resolver did not store the whole range");
    region.base[0] = 0x22;
    Require(region.base[0] == 0x22, "a resolved page is not writable");
}

void CheckRelease() {
    Region region(2);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), region.page);
    Require(Protection(region.base) == (PROT_READ | PROT_WRITE), "a released trap kept its page");
    Require(region.base[3] == 0x11 && resolved.load() == 0, "releasing a trap ran the resolver");
}

void CheckProtect() {
    Region region(2);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    Require(GuestWriteWatchProtect_nid_postfix(region.base, region.page, PROT_READ) == 0, "protecting a trapped page failed");
    Require(resolved.load() == 1 && Protection(region.base) == PROT_READ, "protecting a trapped page did not resolve it first");
    Require(region.base[0] == Stored, "the protected page lost the resolver's store");
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-only page was trapped");
    Require(GuestWriteWatchProtect_nid_postfix(region.base, region.page, PROT_READ | PROT_WRITE) == 0, "making the page writable again failed");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page made read-write again was not trapped");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), region.page);
}

void CheckHostWrite() {
    Region region(2);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    GuestWriteWatchBeginHostWrite_nid_postfix(region.base, 16);
    Require(resolved.load() == 1 && Protection(region.base) == (PROT_READ | PROT_WRITE), "a host write over a trapped page did not resolve it first");
    region.base[0] = 0x33;
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page under a host write was trapped");
    GuestWriteWatchEndHostWrite_nid_postfix(region.base, 16);
    Require(region.base[0] == 0x33, "the host write was lost");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page was not trapped after its host write ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), region.page);
}

void CheckHostWriteFirst() {
    Region region(2);
    for (unsigned write = 0; write < 100; ++write) GuestWriteWatchBeginHostWrite_nid_postfix(region.base + write, 16);
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page under host writes that began before any trap was trapped");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), region.page), "a page beside the host writes was not trapped");
    for (unsigned write = 0; write < 99; ++write) GuestWriteWatchEndHostWrite_nid_postfix(region.base + write, 16);
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page was trapped before its last host write ended");
    GuestWriteWatchEndHostWrite_nid_postfix(region.base + 99, 16);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page was not trapped after its host writes ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), region.page);
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(1), region.page);
    Require(resolved.load() == 0, "a host write beside a trap ran the resolver");
}

void CheckHostWriteThreads() {
    constexpr unsigned Writers = 4;
    constexpr unsigned Rounds = 20000;
    Region region(Writers);
    std::atomic<bool> stop{false};
    std::atomic<unsigned> closed{0};
    std::vector<std::thread> writers;
    for (unsigned writer = 0; writer < Writers; ++writer) {
        writers.emplace_back([&, writer] {
            auto* target = region.base + writer * region.page;
            while (!stop.load(std::memory_order_relaxed)) {
                GuestWriteWatchBeginHostWrite_nid_postfix(target, 16);
                for (unsigned store = 0; store < 32; ++store) static_cast<volatile std::uint8_t*>(target)[store % 16] = static_cast<std::uint8_t>(store);
                if (GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(target), region.page)) closed.fetch_add(1);
                GuestWriteWatchEndHostWrite_nid_postfix(target, 16);
                std::this_thread::yield();
            }
        });
    }
    unsigned trapped = 0;
    for (unsigned round = 0; round < Rounds; ++round) {
        const auto address = region.Address(round % Writers);
        if (!GuestWriteWatchTrapReads_nid_postfix(address, region.page)) continue;
        ++trapped;
        GuestWriteWatchReleaseReads_nid_postfix(address, region.page);
    }
    stop.store(true);
    for (auto& writer : writers) writer.join();
    Require(closed.load() == 0, "a page was trapped while a host write to it was open");
    Require(trapped != 0, "no trap was set between the host writes");
    for (unsigned writer = 0; writer < Writers; ++writer) {
        Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(writer), region.page), "a host write stayed registered after it ended");
        GuestWriteWatchReleaseReads_nid_postfix(region.Address(writer), region.page);
    }
}

void CheckHostWriteEqual() {
    constexpr unsigned Rounds = 100000;
    const auto page = static_cast<std::size_t>(::getpagesize());
    constexpr std::size_t Block = 65536;
    Region region(2 * Block / page);
    const auto block = (region.Address() + Block - 1) & ~std::uintptr_t{Block - 1};
    auto* target = reinterpret_cast<std::uint8_t*>(block);
    const auto beside = block + Block / 2;
    std::barrier meet(3);
    std::atomic<bool> running{true};
    unsigned kept = 0;
    std::thread first([&] {
        for (unsigned round = 0;; ++round) {
            meet.arrive_and_wait();
            if (!running.load()) return;
            GuestWriteWatchBeginHostWrite_nid_postfix(target, 16);
            meet.arrive_and_wait();
            meet.arrive_and_wait();
            for (unsigned spin = round % 61; spin > 0; --spin) std::atomic_signal_fence(std::memory_order_seq_cst);
            GuestWriteWatchEndHostWrite_nid_postfix(target, 16);
            meet.arrive_and_wait();
        }
    });
    std::thread second([&] {
        for (unsigned round = 0;; ++round) {
            meet.arrive_and_wait();
            if (!running.load()) return;
            meet.arrive_and_wait();
            meet.arrive_and_wait();
            for (unsigned spin = round % 53; spin > 0; --spin) std::atomic_signal_fence(std::memory_order_seq_cst);
            GuestWriteWatchBeginHostWrite_nid_postfix(target, 16);
            GuestWriteWatchEndHostWrite_nid_postfix(target, 16);
            meet.arrive_and_wait();
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (unsigned round = 0;; ++round) {
        GuestWriteWatchTrapReads_nid_postfix(beside, page);
        running.store(round < Rounds && std::chrono::steady_clock::now() < deadline);
        meet.arrive_and_wait();
        if (!running.load()) break;
        meet.arrive_and_wait();
        GuestWriteWatchReleaseReads_nid_postfix(beside, page);
        meet.arrive_and_wait();
        for (unsigned spin = round % 47; spin > 0; --spin) std::atomic_signal_fence(std::memory_order_seq_cst);
        GuestWriteWatchTrapReads_nid_postfix(beside, page);
        meet.arrive_and_wait();
        GuestWriteWatchReleaseReads_nid_postfix(beside, page);
        if (!GuestWriteWatchTrapReads_nid_postfix(block, page)) ++kept;
        GuestWriteWatchReleaseReads_nid_postfix(block, page);
    }
    GuestWriteWatchReleaseReads_nid_postfix(beside, page);
    first.join();
    second.join();
    Require(kept == 0, "a host write stayed registered after equal writes on two threads ended");
}

void RequireHostWriteResolves(const Region& region, const char* message) {
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    GuestWriteWatchBeginHostWrite_nid_postfix(region.base, 16);
    Require(Protection(region.base) == (PROT_READ | PROT_WRITE), message);
    GuestWriteWatchEndHostWrite_nid_postfix(region.base, 16);
}

void CheckHostWriteAgain() {
    Region region(2);
    RequireHostWriteResolves(region, "a host write did not resolve the first trap");
    RequireHostWriteResolves(region, "a host write did not resolve a trap set after a resolved one");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), region.page);
    RequireHostWriteResolves(region, "a host write did not resolve a trap set after a released one");
    GuestWriteWatchBeginHostWrite_nid_postfix(region.base, 16);
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a page under a host write was trapped");
    GuestWriteWatchEndHostWrite_nid_postfix(region.base, 16);
    RequireHostWriteResolves(region, "a host write did not resolve a trap set after a refused one");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    void* remapped = mmap(region.base, region.page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    Require(remapped == region.base, "cannot map a new page over the trapped one");
    GuestWriteWatchRegister_nid_postfix(region.base, region.page);
    RequireHostWriteResolves(region, "a host write did not resolve a trap set after a new mapping");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    GuestWriteWatchUnregister_nid_postfix(region.base, region.bytes);
    GuestWriteWatchRegister_nid_postfix(region.base, region.bytes);
    RequireHostWriteResolves(region, "a host write did not resolve a trap set after the region was unregistered");
}

void CheckHostWriteBlocks() {
    constexpr std::size_t Block = 65536;
    const auto page = static_cast<std::size_t>(::getpagesize());
    const auto pages = 4 * Block / page;
    Region region(pages);
    const auto last = pages - 1;
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(last), page), "a read-write page was not trapped");
    GuestWriteWatchBeginHostWrite_nid_postfix(region.base, region.bytes);
    Require(Protection(region.base + last * page) == (PROT_READ | PROT_WRITE), "a long host write did not resolve a trap near its end");
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(last), page), "a page near the end of a long host write was trapped");
    GuestWriteWatchEndHostWrite_nid_postfix(region.base, region.bytes);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.bytes), "a read-write range was not trapped");
    GuestWriteWatchBeginHostWrite_nid_postfix(region.base + last * page, 16);
    Require(Protection(region.base + last * page) == (PROT_READ | PROT_WRITE), "a host write near the end of a long trap did not resolve it");
    GuestWriteWatchEndHostWrite_nid_postfix(region.base + last * page, 16);
}

void CheckHostWriteRace() {
    constexpr unsigned Rounds = 200000;
    constexpr unsigned Offsets = 2048;
    constexpr unsigned SpinsBeforeYield = 4096;
    Region region(1);
    std::atomic<unsigned> started{0};
    std::atomic<unsigned> opened{0};
    std::atomic<bool> stop{false};
    const auto await = [&](const std::atomic<unsigned>& reached, unsigned round) {
        for (unsigned spin = 0; reached.load() != round && !stop.load(); ++spin)
            if (spin >= SpinsBeforeYield) std::this_thread::yield();
    };
    std::thread writer([&] {
        for (unsigned round = 1;; ++round) {
            await(started, round);
            if (stop.load()) return;
            for (unsigned spin = round * 7 % Offsets; spin > 0; --spin) std::atomic_signal_fence(std::memory_order_seq_cst);
            GuestWriteWatchBeginHostWrite_nid_postfix(region.base, 16);
            opened.store(round);
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool trapped = false;
    for (unsigned round = 1; round <= Rounds && !trapped && std::chrono::steady_clock::now() < deadline; ++round) {
        started.store(round);
        GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page);
        await(opened, round);
        trapped = GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page);
        GuestWriteWatchEndHostWrite_nid_postfix(region.base, 16);
        GuestWriteWatchReleaseReads_nid_postfix(region.Address(), region.page);
    }
    stop.store(true);
    writer.join();
    Require(!trapped, "a page stayed trapped under a host write that began at the same time");
}

std::atomic<bool> resolverEntered{false};
std::atomic<bool> resolverAllowed{false};
std::atomic<bool> resolverStored{false};

void ResolveWhenAllowed(std::uintptr_t begin, std::uintptr_t end) {
    resolverEntered.store(true);
    while (!resolverAllowed.load()) std::this_thread::yield();
    Resolve(begin, end);
    resolverStored.store(true);
}

void CheckHostWriteResolving() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveWhenAllowed), "cannot set the read trap resolver");
    Region region(1);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    std::thread reader([&] { static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[1]); });
    while (!resolverEntered.load()) std::this_thread::yield();
    std::atomic<bool> beginning{false};
    bool early = false;
    std::thread writer([&] {
        beginning.store(true);
        GuestWriteWatchBeginHostWrite_nid_postfix(region.base, 16);
        early = !resolverStored.load();
        region.base[0] = 0x33;
        GuestWriteWatchEndHostWrite_nid_postfix(region.base, 16);
    });
    while (!beginning.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    resolverAllowed.store(true);
    writer.join();
    reader.join();
    Require(!early, "a host write began while a resolver was still storing its page");
    Require(region.base[0] == 0x33, "the resolver overwrote a host write");
}

std::mutex holderLock;
std::atomic<bool> resolving{false};
thread_local bool holding = false;

void ResolveHeld(std::uintptr_t begin, std::uintptr_t end) {
    resolving.store(true, std::memory_order_release);
    const std::lock_guard held(holderLock);
    Resolve(begin, end);
}

void CheckHolder() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveHeld), "cannot set the read trap resolver");
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return holding; });
    Region region(1);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    std::unique_lock gate(holderLock);
    holding = true;
    std::uint8_t seen = 0;
    std::thread reader([&] { seen = static_cast<volatile std::uint8_t*>(region.base)[0]; });
    while (!resolving.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(static_cast<volatile std::uint8_t*>(region.base)[1] == 0x11, "a read by the holder of the resolver's lock saw bytes the resolver had not stored");
    holding = false;
    gate.unlock();
    reader.join();
    Require(seen == Stored, "a read of a trapped page did not wait for the resolver");
    Require(resolved.load() == 1, "the trap was not resolved exactly once");
}

constexpr std::size_t AlternateStackBytes = 64 * 1024;
alignas(16) unsigned char alternateStack[AlternateStackBytes];
volatile std::sig_atomic_t handledOnAlternateStack = 0;
volatile std::sig_atomic_t handledWithSignalOpen = 0;
volatile std::sig_atomic_t faultHandled = 0;

bool OnAlternateStack(std::uintptr_t stack) {
    const auto first = reinterpret_cast<std::uintptr_t>(alternateStack);
    return stack >= first && stack < first + AlternateStackBytes;
}

bool HasAlternateStack() {
    stack_t current{};
    return sigaltstack(nullptr, &current) == 0 && current.ss_sp == alternateStack && current.ss_flags == 0 && current.ss_size == AlternateStackBytes;
}

void OpenPage(const siginfo_t* info) {
    const auto page = static_cast<std::uintptr_t>(::getpagesize());
    if (mprotect(reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(info->si_addr) & ~(page - 1)), page, PROT_READ | PROT_WRITE) != 0) _exit(2);
}

void RecordFault(int signal, siginfo_t* info, void*) {
    faultHandled = 1;
    handledOnAlternateStack = OnAlternateStack(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)));
    sigset_t blocked;
    pthread_sigmask(SIG_SETMASK, nullptr, &blocked);
    handledWithSignalOpen = sigismember(&blocked, signal) == 0;
    OpenPage(info);
}

struct sigaction Action(void (*handler)(int, siginfo_t*, void*), int flags) {
    struct sigaction action{};
    action.sa_sigaction = handler;
    action.sa_flags = SA_SIGINFO | flags;
    sigemptyset(&action.sa_mask);
    return action;
}

void InstallEarlierHandler(void (*handler)(int, siginfo_t*, void*)) {
    const stack_t alternate{alternateStack, 0, AlternateStackBytes};
    Require(sigaltstack(&alternate, nullptr) == 0, "cannot set the alternate signal stack");
    const auto action = Action(handler, SA_ONSTACK | SA_NODEFER);
    Require(sigaction(SIGSEGV, &action, nullptr) == 0, "cannot install the earlier fault handler");
}

void ReadClosedPage() {
    const auto page = static_cast<std::size_t>(::getpagesize());
    void* closed = mmap(nullptr, page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(closed != MAP_FAILED, "cannot map the closed page");
    Require(*static_cast<volatile std::uint8_t*>(closed) == 0, "the earlier handler did not open the page");
    munmap(closed, page);
}

void CheckReplacedHandler() {
    InstallEarlierHandler(RecordFault);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
    ReadClosedPage();
    Require(handledOnAlternateStack != 0, "the read traps took the alternate signal stack from the earlier fault handler");
    Require(handledWithSignalOpen != 0, "the read traps block the signal while the earlier SA_NODEFER fault handler runs");
}

std::atomic<bool> installAfterRead{false};

void CheckInstalledMeanwhile() {
    InstallEarlierHandler([](int, siginfo_t* info, void*) { OpenPage(info); });
    installAfterRead.store(true);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
    ReadClosedPage();
    Require(faultHandled != 0, "the read traps dropped a fault handler installed while they started");
    Require(handledOnAlternateStack == 0, "a fault handler installed without SA_ONSTACK while the read traps started ran on the alternate signal stack");
}

std::atomic<bool> raiseHandled{false};
std::uint8_t* closedPage = nullptr;
volatile std::sig_atomic_t raisedOnAlternateStack = 0;
constexpr std::uint64_t GeneralKey = 0x5ca1ab1e0ddba115u;
constexpr std::uint64_t VectorKey = 0x7e57ab1efacade55u;
std::uintptr_t readerStack = 0;
volatile std::sig_atomic_t generalOnStack = 0;
volatile std::sig_atomic_t vectorOnStack = 0;
volatile std::sig_atomic_t alternateStackKept = 0;
volatile std::sig_atomic_t dumpedOnAlternateStack = 0;
bool registersKept = false;
bool leaveWait = false;
sigjmp_buf beforeRead;

std::uint8_t ReadHoldingMarkers(const std::uint8_t* address) {
    std::uint32_t seen = 0;
    std::uint64_t general = 0;
    std::uint64_t vector = 0;
    const std::uint32_t wide = __builtin_cpu_supports("avx") ? 1 : 0;
    __asm__ __volatile__(
        "movq %%rsp, %[stack]\n\t"
        "movq %[vectorKey], %%r8\n\tnotq %%r8\n\tmovq %%r8, %%xmm7\n\t"
        "testl %[wide], %[wide]\n\tjz 1f\n\tvperm2f128 $8, %%ymm7, %%ymm7, %%ymm7\n"
        "1:\n\tmovq %[generalKey], %%r8\n\tnotq %%r8\n\t"
        "movzbl (%[address]), %[seen]\n\t"
        "testl %[wide], %[wide]\n\tjz 2f\n\tvextractf128 $1, %%ymm7, %%xmm7\n"
        "2:\n\tmovq %%xmm7, %[vector]\n\tmovq %%r8, %[general]\n\t"
        "xorl %%r8d, %%r8d\n\tpxor %%xmm7, %%xmm7"
        : [seen] "=&r"(seen), [general] "=&r"(general), [vector] "=&r"(vector), [stack] "=m"(readerStack)
        : [address] "r"(address), [generalKey] "r"(GeneralKey), [vectorKey] "r"(VectorKey), [wide] "r"(wide)
        : "r8", "xmm7", "cc", "memory");
    registersKept = general == ~GeneralKey && vector == ~VectorKey;
    return static_cast<std::uint8_t>(seen);
}

void DumpOverAlternateStack(int, siginfo_t*, void*) {
    unsigned char used[AlternateStackBytes / 2];
    std::memset(used, 0xff, sizeof(used));
    __asm__ __volatile__("" : : "r"(used) : "memory");
    dumpedOnAlternateStack = OnAlternateStack(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)));
}

void ResolveAfterRaise(std::uintptr_t begin, std::uintptr_t end) {
    resolving.store(true, std::memory_order_release);
    while (!raiseHandled.load(std::memory_order_acquire)) std::this_thread::yield();
    Resolve(begin, end);
}

void RecordRaise(int, siginfo_t*, void* context) {
    raisedOnAlternateStack = OnAlternateStack(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0))) || OnAlternateStack(static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(context)->uc_mcontext.gregs[REG_RSP]));
    alternateStackKept = HasAlternateStack();
    if (raisedOnAlternateStack == 0) {
        for (auto at = static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(context)->uc_mcontext.gregs[REG_RSP]) & ~std::uintptr_t{7}; at < readerStack; at += sizeof(std::uint64_t)) {
            const auto word = *reinterpret_cast<const volatile std::uint64_t*>(at);
            if (word == ~GeneralKey) generalOnStack = 1;
            if (word == ~VectorKey) vectorOnStack = 1;
        }
    }
    *static_cast<volatile std::uint8_t*>(closedPage) = 1;
    pthread_kill(pthread_self(), SIGUSR2);
    raiseHandled.store(true, std::memory_order_release);
    if (leaveWait) siglongjmp(beforeRead, 1);
}

void CheckRaised() {
    InstallEarlierHandler(RecordFault);
    const auto raise = Action(RecordRaise, 0);
    const auto dump = Action(DumpOverAlternateStack, SA_ONSTACK);
    Require(sigaction(SIGUSR1, &raise, nullptr) == 0 && sigaction(SIGUSR2, &dump, nullptr) == 0, "cannot install the raise handlers");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveAfterRaise), "cannot set the read trap resolver");
    Region region(1);
    void* closed = mmap(nullptr, region.page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(closed != MAP_FAILED, "cannot map the closed page");
    closedPage = static_cast<std::uint8_t*>(closed);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    const auto reader = pthread_self();
    std::thread raiser([&] {
        while (!resolving.load(std::memory_order_acquire)) std::this_thread::yield();
        pthread_kill(reader, SIGUSR1);
    });
    const bool left = sigsetjmp(beforeRead, 1) != 0;
    const bool keptAfterLeaving = HasAlternateStack();
    while (left && resolved.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    const auto seen = left ? static_cast<volatile std::uint8_t*>(region.base)[0] : ReadHoldingMarkers(region.base);
    raiser.join();
    munmap(closed, region.page);
    Require(seen == Stored, "a read of a trapped page did not wait for the resolver");
    Require(raisedOnAlternateStack == 0, "a signal raised while a thread waits for a trapped page ran on the alternate signal stack");
    Require(left == leaveWait, "the raise handler did not leave the wait for a trapped page");
    Require(keptAfterLeaving && HasAlternateStack(), "the wait for a trapped page left the thread without its alternate signal stack");
    Require(alternateStackKept != 0 && dumpedOnAlternateStack != 0, "a thread that waits for a trapped page has no alternate signal stack");
    Require(registersKept != leaveWait, "the wait for a trapped page changed the registers of the thread");
    Require(generalOnStack != 0, "a signal raised while a thread waits for a trapped page does not find the thread's general registers on its stack");
    Require(vectorOnStack != 0, "a signal raised while a thread waits for a trapped page does not find the thread's vector registers on its stack");
}

thread_local bool requestsResolver = false;
thread_local bool leftRequest = false;

void LeaveRequest(int) {
    leftRequest = true;
    siglongjmp(beforeRead, 1);
}

void CheckLeftRequest() {
    struct sigaction leave{};
    leave.sa_handler = LeaveRequest;
    Require(sigaction(SIGABRT, &leave, nullptr) == 0, "cannot install the raise handler");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
    Region region(1);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    requestsResolver = true;
    if (sigsetjmp(beforeRead, 1) == 0) static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[0]);
    Require(leftRequest, "the raise handler did not run during a read of a trapped page");
    Require(!requestsResolver, "a signal handler left a read of a trapped page while it asked for the resolver");
    Require(static_cast<volatile std::uint8_t*>(region.base)[0] == Stored, "a read of a trapped page did not see the resolver's store");
}

void LeaveWaitAtOnce(int) {
    raiseHandled.store(true, std::memory_order_release);
    siglongjmp(beforeRead, 1);
}

constexpr auto ResolverDeadline = std::chrono::seconds(10);

bool LeavesWait(const Region& region, std::size_t page) {
    resolving.store(false, std::memory_order_release);
    raiseHandled.store(false, std::memory_order_release);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(page), region.page), "a read-write page was not trapped");
    const auto reader = pthread_self();
    std::thread raiser([reader] {
        const auto deadline = std::chrono::steady_clock::now() + ResolverDeadline;
        while (!resolving.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline) {
                std::fputs("a read of a trapped page never reached the resolver after signal handlers had left earlier waits\n", stderr);
                std::_Exit(1);
            }
            std::this_thread::yield();
        }
        pthread_kill(reader, SIGUSR1);
    });
    const bool left = sigsetjmp(beforeRead, 1) != 0;
    if (!left) static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[page * region.page]);
    raiser.join();
    while (resolved.load(std::memory_order_acquire) <= page) std::this_thread::yield();
    return left;
}

void CheckLeftRepeatedly() {
    constexpr std::size_t LeftWaits = 64;
    struct sigaction leave{};
    leave.sa_handler = LeaveWaitAtOnce;
    Require(sigaction(SIGUSR1, &leave, nullptr) == 0, "cannot install the raise handler");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveAfterRaise), "cannot set the read trap resolver");
    Region region(LeftWaits + 1);
    for (std::size_t page = 0; page < LeftWaits; ++page) Require(LeavesWait(region, page), "the raise handler did not leave the wait for a trapped page");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(LeftWaits), region.page), "a read-write page was not trapped");
    Require(region.ReadFromThread(LeftWaits * region.page) == Stored, "a read of a trapped page did not wait for the resolver");
}

std::atomic<std::size_t> requests{0};
std::atomic<bool> looksForSlot{false};
thread_local bool readsLast = false;

void CheckLeftWithoutSlot() {
    constexpr std::size_t Slots = 32;
    struct sigaction leave{};
    leave.sa_handler = LeaveWaitAtOnce;
    Require(sigaction(SIGUSR1, &leave, nullptr) == 0, "cannot install the raise handler");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveHeld), "cannot set the read trap resolver");
    Region region(Slots + 1);
    for (std::size_t page = 0; page <= Slots; ++page) Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(page), region.page), "a read-write page was not trapped");
    const auto read = [&region](std::size_t page) { static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[page * region.page]); };
    std::unique_lock gate(holderLock);
    std::vector<std::thread> readers;
    for (std::size_t page = 0; page < Slots; ++page) readers.emplace_back(read, page);
    while (requests.load(std::memory_order_acquire) < Slots) std::this_thread::yield();
    std::thread last([&read] {
        readsLast = true;
        if (sigsetjmp(beforeRead, 1) == 0) read(Slots);
    });
    while (!looksForSlot.load(std::memory_order_acquire)) std::this_thread::yield();
    pthread_kill(last.native_handle(), SIGUSR1);
    for (const auto deadline = std::chrono::steady_clock::now() + ResolverDeadline; !raiseHandled.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline;) std::this_thread::yield();
    const bool left = raiseHandled.load(std::memory_order_acquire);
    gate.unlock();
    for (auto& reader : readers) reader.join();
    last.join();
    Require(left, "a signal raised while a read of a trapped page looked for a free slot was held back until one was free");
    Require(region.ReadFromThread(Slots * region.page) == Stored, "a read of a trapped page did not see the resolver's store");
}

std::atomic<bool> raisesInLock{false};
std::atomic<bool> inLock{false};
std::atomic<bool> handledInLock{false};

void CheckRaisedInLock() {
    struct sigaction record{};
    record.sa_handler = [](int) {
        handledInLock.store(inLock.load());
        raiseHandled.store(true);
    };
    Require(sigaction(SIGUSR1, &record, nullptr) == 0, "cannot install the raise handler");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
    Region region(1);
    raisesInLock.store(true);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    Require(raiseHandled.load() && !handledInLock.load(), "a signal handler ran while its thread held the lock of the read traps");
    Require(region.ReadFromThread(0) == Stored, "a read of a trapped page did not see the resolver's store");
}

void CheckRearm() {
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return holding; });
    constexpr int ReadWrite = PROT_READ | PROT_WRITE;
    Region region(6);
    const auto open = [](const Region& target, const std::vector<std::size_t>& pages) {
        std::thread holder([&] {
            holding = true;
            for (const auto page : pages) static_cast<void>(static_cast<volatile std::uint8_t*>(target.base)[page * target.page + 3]);
        });
        holder.join();
    };
    const auto require = [&](const std::vector<int>& expected, const char* message) {
        for (std::size_t page = 0; page < expected.size(); ++page) Require(Protection(region.base + page * region.page) == expected[page], message);
    };
    const std::vector<int> closed{PROT_NONE, PROT_NONE, PROT_NONE, PROT_NONE, PROT_NONE, ReadWrite};
    const std::vector<int> opened{ReadWrite, ReadWrite, PROT_NONE, ReadWrite, PROT_NONE, ReadWrite};
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 5 * region.page), "a read-write range was not trapped");
    GuestWriteWatchRearmReadTraps_nid_postfix();
    require(closed, "closing the traps again with nothing open changed a page");
    for (unsigned round = 0; round < 2; ++round) {
        open(region, {0, 1, 3});
        require(opened, "a bypassing thread did not open exactly the pages it read");
        const auto generation = GuestWriteWatchReadTrapGeneration_nid_postfix();
        GuestWriteWatchRearmReadTraps_nid_postfix();
        require(closed, "the pages a bypass opened were not closed again");
        Require(GuestWriteWatchReadTrapGeneration_nid_postfix() == generation, "closing the traps again changed the generation");
    }
    Require(resolved.load() == 0, "closing the traps again ran the resolver");
    Require(region.ReadFromThread(region.page + 3) == Stored, "a read after the trap was closed again did not see the resolver's store");
    Require(resolved.load() == 1, "the trap was not resolved exactly once");
    GuestWriteWatchRearmReadTraps_nid_postfix();
    require({ReadWrite, ReadWrite, ReadWrite, ReadWrite, ReadWrite, ReadWrite}, "closing the traps again closed a resolved trap");

    Region failing(3);
    Require(GuestWriteWatchTrapReads_nid_postfix(failing.Address(), 3 * failing.page), "a read-write range was not trapped");
    open(failing, {0, 1});
    Require(munmap(failing.base, failing.page) == 0, "cannot unmap the opened page");
    const auto generation = GuestWriteWatchReadTrapGeneration_nid_postfix();
    GuestWriteWatchRearmReadTraps_nid_postfix();
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != generation, "a failed close kept the generation");
    Require(Protection(failing.base + failing.page) == ReadWrite && Protection(failing.base + 2 * failing.page) == ReadWrite, "a trap that could not be closed again kept a page closed");
    Require(!GuestWriteWatchTrapReads_nid_postfix(failing.Address(), 3 * failing.page), "a trap that could not be closed again was still held");

    Region hole(3);
    Require(GuestWriteWatchTrapReads_nid_postfix(hole.Address(), 3 * hole.page), "a read-write range was not trapped");
    open(hole, {0});
    Require(munmap(hole.base, 2 * hole.page) == 0, "cannot unmap the opened page and the closed one after it");
    GuestWriteWatchRearmReadTraps_nid_postfix();
    Require(Protection(hole.base + 2 * hole.page) == ReadWrite, "a page behind an unmapped one stayed closed without a trap");
}

void CheckTrapped() {
    Region region(4);
    std::size_t trapped = 0;
    const auto count = [&] {
        trapped = 0;
        GuestWriteWatchReadTraps_nid_postfix(region.Address(), region.bytes, +[](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += end - begin; }, &trapped);
        return trapped;
    };
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), 2 * region.page), "a read-write range was not trapped");
    Require(count() == 2 * region.page, "the trapped range was not reported");
    Require(region.ReadFromThread(region.page) == Stored, "a read of a trapped page did not see the resolver's store");
    Require(count() == 0, "a resolved range was still reported as trapped");
}

void CheckGeneration() {
    Region region(4);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), region.page), "a read-write page was not trapped");
    const auto held = GuestWriteWatchReadTrapGeneration_nid_postfix();
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), region.page) && GuestWriteWatchReadTrapGeneration_nid_postfix() == held, "setting a held trap again changed the generation");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(3), region.page) && GuestWriteWatchReadTrapGeneration_nid_postfix() == held, "setting another trap changed the generation");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(3), region.page);
    const auto released = GuestWriteWatchReadTrapGeneration_nid_postfix();
    Require(released != held, "releasing a trap kept the generation");
    Require(region.ReadFromThread(region.page) == Stored, "a read of a trapped page did not see the resolver's store");
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != released, "resolving a trap kept the generation");
}

void CheckUntrapped() {
    Region region(4);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), region.page), "a read-write page was not trapped");
    Require(!GuestWriteWatchBeginUntrappedAccess_nid_postfix(region.base, 2 * region.page), "an untrapped access was granted over a trapped page");
    Require(resolved.load() == 0 && Protection(region.base + region.page) == PROT_NONE, "a refused untrapped access resolved the trap");
    Require(GuestWriteWatchBeginUntrappedAccess_nid_postfix(region.base + 2 * region.page, 2 * region.page), "an untrapped access was refused over pages no trap covers");
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(3), region.page), "a page under an untrapped access was trapped");
    GuestWriteWatchEndUntrappedAccess_nid_postfix(region.base + 2 * region.page, 2 * region.page);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(3), region.page), "a page was not trapped after its untrapped access ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(3), region.page);
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(1), region.page);
    Require(GuestWriteWatchBeginUntrappedAccess_nid_postfix(region.base, 2 * region.page), "an untrapped access was refused after the trap was released");
    GuestWriteWatchEndUntrappedAccess_nid_postfix(region.base, 2 * region.page);
    Require(resolved.load() == 0, "untrapped accesses ran the resolver");
}

void CheckFaultFallback() {
    Region region(2);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    const auto before = resolved.load();
    Require(GuestWriteWatchHandleFault_nid_postfix(region.Address() + 1, false), "a non-write fault on a read-trapped page was not handled by the read trap");
    Require(resolved.load() == before + 1, "the read trap fallback did not run the resolver exactly once");
    Require(Protection(region.base) == (PROT_READ | PROT_WRITE) && region.base[1] == Stored, "the read trap fallback did not restore the page with the resolver's bytes");
}

void NoteInvalidatedPublication(std::uintptr_t address, std::size_t bytes) {
    invalidatedPublications.emplace_back(address, bytes);
}

void CheckPublicationInvalidator() {
    Region region(2);
    GuestWriteWatchSetPublicationInvalidator_nid_postfix(&NoteInvalidatedPublication);
    const auto base = region.Address();
    Require(GuestWriteWatchBeginPublication_nid_no_patch(base, region.page), "cannot begin a guarded publication");
    GuestWriteWatchEndPublication_nid_no_patch();
    std::uintptr_t covered = base;
    for (const auto& [begin, bytes] : invalidatedPublications) {
        Require(begin == covered && bytes != 0, "a restored publication run was not reported in order");
        covered += bytes;
    }
    Require(covered == base + region.page, "a restored publication did not report exactly its restored range");
}

void CheckRemap() {
    Region region(2);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-write page was not trapped");
    Require(Protection(region.base) == PROT_NONE, "the trapped page stayed accessible");
    void* remapped = mmap(region.base, region.page, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    Require(remapped == region.base, "cannot map a read-only page over the trapped one");
    GuestWriteWatchRegister_nid_postfix(region.base, region.page);
    Require(Protection(region.base) == PROT_READ, "registering a new read-only mapping over a trapped page changed its protection");
    Require(region.ReadFromThread(5) == 0, "a read of the new mapping did not see its bytes");
    Require(resolved.load() == 0, "registering a new mapping over a trapped page ran the resolver");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), region.page), "the page next to the new mapping was not trapped");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(1), region.page);
}

void CheckUnknown() {
    Region region(2, PROT_READ);
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), region.page), "a read-only mapping was trapped");
    Require(Protection(region.base) == PROT_READ, "a refused trap changed the page");
}

void CheckUnregister() {
    const auto page = static_cast<std::size_t>(::getpagesize());
    void* mapped = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "cannot map the region");
    std::memset(mapped, 0x44, 2 * page);
    GuestWriteWatchRegister_nid_postfix(mapped, 2 * page);
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page), "a read-write page was not trapped");
    GuestWriteWatchUnregister_nid_postfix(mapped, 2 * page);
    Require(Protection(mapped) == (PROT_READ | PROT_WRITE), "unregistering a trapped page did not give it back");
    Require(static_cast<std::uint8_t*>(mapped)[0] == 0x44 && resolved.load() == 0, "unregistering a trapped page ran the resolver");
    munmap(mapped, 2 * page);
}

void CheckThreads() {
    constexpr unsigned Rounds = 200;
    constexpr unsigned Readers = 8;
    const auto page = static_cast<std::size_t>(::getpagesize());
    const auto bytes = Readers * page;
    const int file = memfd_create("aps5-read-trap-threads", MFD_CLOEXEC);
    Require(file >= 0 && ftruncate(file, static_cast<off_t>(bytes)) == 0, "cannot create the shared backing");
    auto* base = static_cast<std::uint8_t*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0));
    auto* alias = static_cast<std::uint8_t*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0));
    close(file);
    Require(base != MAP_FAILED && alias != MAP_FAILED, "cannot map the two views of the shared backing");
    aliasOffset.store(alias - base, std::memory_order_release);
    GuestWriteWatchRegister_nid_postfix(base, bytes);
    Require(GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes), "the region is not watched");
    for (unsigned round = 0; round < Rounds; ++round) {
        std::memset(base, 0x11, bytes);
        Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes), "a read-write range was not trapped");
        std::atomic<bool> start{false};
        std::atomic<unsigned> stale{0};
        std::vector<std::thread> readers;
        for (unsigned reader = 0; reader < Readers; ++reader) {
            readers.emplace_back([&, reader] {
                while (!start.load()) std::this_thread::yield();
                const auto* view = static_cast<volatile std::uint8_t*>(base);
                if (view[reader * page + reader] != Stored) stale.fetch_add(1);
            });
        }
        start.store(true);
        for (auto& reader : readers) reader.join();
        Require(stale.load() == 0, "a concurrent read of a trapped range did not see the resolver's store");
    }
    Require(resolved.load() == Rounds, "concurrent reads did not resolve each trap exactly once");
    aliasOffset.store(0, std::memory_order_release);
    GuestWriteWatchUnregister_nid_postfix(base, bytes);
    munmap(alias, bytes);
    munmap(base, bytes);
}

}

extern "C" int sigaction(int signal, const struct sigaction* action, struct sigaction* previous) noexcept {
    static const auto next = reinterpret_cast<decltype(&sigaction)>(dlsym(RTLD_NEXT, "sigaction"));
    const int result = next(signal, action, previous);
    if (signal == SIGSEGV && action == nullptr && installAfterRead.exchange(false)) {
        const auto meanwhile = Action(RecordFault, SA_NODEFER);
        next(signal, &meanwhile, nullptr);
    }
    return result;
}

extern "C" int sem_post(sem_t* semaphore) noexcept {
    static const auto next = reinterpret_cast<decltype(&sem_post)>(dlsym(RTLD_NEXT, "sem_post"));
    if (requestsResolver) {
        pthread_kill(pthread_self(), SIGABRT);
        requestsResolver = false;
    }
    requests.fetch_add(1, std::memory_order_release);
    return next(semaphore);
}

extern "C" int mprotect(void* address, std::size_t bytes, int protection) noexcept {
    static const auto next = reinterpret_cast<decltype(&mprotect)>(dlsym(RTLD_NEXT, "mprotect"));
    if (raisesInLock.exchange(false)) {
        inLock.store(true);
        pthread_kill(pthread_self(), SIGUSR1);
        inLock.store(false);
    }
    return next(address, bytes, protection);
}

extern "C" int sched_yield() noexcept {
    static const auto next = reinterpret_cast<decltype(&sched_yield)>(dlsym(RTLD_NEXT, "sched_yield"));
    if (readsLast) looksForSlot.store(true, std::memory_order_release);
    return next();
}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected trap, release, protect, host, host-first, host-threads, host-equal, host-again, host-blocks, host-race, host-resolving, unknown, unregister, threads, holder, replaced, installed, raised, left, left_repeatedly, left_request, left_without_slot, raised_in_lock, trapped, generation, untrapped, rearm, fault-fallback, publication-invalidator or remap");
        if (!GuestWriteWatchAvailable_nid_postfix()) {
            std::puts("the userfaultfd write watch is not available");
            return Skipped;
        }
        const std::string mode = argv[1];
        if (mode == "holder") {
            CheckHolder();
            return 0;
        }
        if (mode == "replaced") {
            CheckReplacedHandler();
            return 0;
        }
        if (mode == "installed") {
            CheckInstalledMeanwhile();
            return 0;
        }
        if (mode == "raised" || mode == "left") {
            leaveWait = mode == "left";
            CheckRaised();
            return 0;
        }
        if (mode == "left_request") {
            CheckLeftRequest();
            return 0;
        }
        if (mode == "left_without_slot") {
            CheckLeftWithoutSlot();
            return 0;
        }
        if (mode == "raised_in_lock") {
            CheckRaisedInLock();
            return 0;
        }
        if (mode == "left_repeatedly") {
            CheckLeftRepeatedly();
            return 0;
        }
        Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
        if (mode == "trap") CheckTrap();
        else if (mode == "release") CheckRelease();
        else if (mode == "protect") CheckProtect();
        else if (mode == "host") CheckHostWrite();
        else if (mode == "host-first") CheckHostWriteFirst();
        else if (mode == "host-threads") CheckHostWriteThreads();
        else if (mode == "host-equal") CheckHostWriteEqual();
        else if (mode == "host-again") CheckHostWriteAgain();
        else if (mode == "host-blocks") CheckHostWriteBlocks();
        else if (mode == "host-race") CheckHostWriteRace();
        else if (mode == "host-resolving") CheckHostWriteResolving();
        else if (mode == "unknown") CheckUnknown();
        else if (mode == "unregister") CheckUnregister();
        else if (mode == "threads") CheckThreads();
        else if (mode == "trapped") CheckTrapped();
        else if (mode == "generation") CheckGeneration();
        else if (mode == "untrapped") CheckUntrapped();
        else if (mode == "rearm") CheckRearm();
        else if (mode == "fault-fallback") CheckFaultFallback();
        else if (mode == "publication-invalidator") CheckPublicationInvalidator();
        else if (mode == "remap") CheckRemap();
        else throw std::runtime_error("unknown mode");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
