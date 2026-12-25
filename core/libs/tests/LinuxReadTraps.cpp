#include "prx/libc/include/GuestWriteWatch.hpp"
#include <atomic>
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

void RecordFault(int signal, siginfo_t* info, void*) {
    const auto stack = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
    const auto first = reinterpret_cast<std::uintptr_t>(alternateStack);
    handledOnAlternateStack = stack >= first && stack < first + AlternateStackBytes;
    sigset_t blocked;
    pthread_sigmask(SIG_SETMASK, nullptr, &blocked);
    handledWithSignalOpen = sigismember(&blocked, signal) == 0;
    const auto page = static_cast<std::uintptr_t>(::getpagesize());
    if (mprotect(reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(info->si_addr) & ~(page - 1)), page, PROT_READ | PROT_WRITE) != 0) _exit(2);
}

void CheckReplacedHandler() {
    const stack_t alternate{alternateStack, 0, AlternateStackBytes};
    Require(sigaltstack(&alternate, nullptr) == 0, "cannot set the alternate signal stack");
    struct sigaction action{};
    action.sa_sigaction = RecordFault;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&action.sa_mask);
    Require(sigaction(SIGSEGV, &action, nullptr) == 0, "cannot install the earlier fault handler");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
    const auto page = static_cast<std::size_t>(::getpagesize());
    void* closed = mmap(nullptr, page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(closed != MAP_FAILED, "cannot map the closed page");
    Require(*static_cast<volatile std::uint8_t*>(closed) == 0, "the earlier handler did not open the page");
    munmap(closed, page);
    Require(handledOnAlternateStack != 0, "the read traps took the alternate signal stack from the earlier fault handler");
    Require(handledWithSignalOpen != 0, "the read traps block the signal while the earlier SA_NODEFER fault handler runs");
}

std::atomic<bool> raiseHandled{false};
std::uint8_t* closedPage = nullptr;
volatile std::sig_atomic_t raisedOnAlternateStack = 0;
constexpr std::uint64_t GeneralKey = 0x5ca1ab1e0ddba115u;
constexpr std::uint64_t VectorKey = 0x7e57ab1efacade55u;
std::uintptr_t readerStack = 0;
volatile std::sig_atomic_t generalOnStack = 0;
volatile std::sig_atomic_t vectorOnStack = 0;

std::uint8_t ReadHoldingMarkers(const std::uint8_t* address) {
    std::uint32_t seen = 0;
    __asm__ __volatile__(
        "movq %%rsp, %[stack]\n\t"
        "movq %[vector], %%r8\n\tnotq %%r8\n\tmovq %%r8, %%xmm7\n\t"
        "movq %[general], %%r8\n\tnotq %%r8\n\t"
        "movzbl (%[address]), %[seen]\n\t"
        "xorl %%r8d, %%r8d\n\tpxor %%xmm7, %%xmm7"
        : [seen] "=&r"(seen), [stack] "=m"(readerStack)
        : [address] "r"(address), [general] "r"(GeneralKey), [vector] "r"(VectorKey)
        : "r8", "xmm7", "cc", "memory");
    return static_cast<std::uint8_t>(seen);
}

void ResolveAfterRaise(std::uintptr_t begin, std::uintptr_t end) {
    resolving.store(true, std::memory_order_release);
    while (!raiseHandled.load(std::memory_order_acquire)) std::this_thread::yield();
    Resolve(begin, end);
}

void RecordRaise(int, siginfo_t*, void* context) {
    const auto first = reinterpret_cast<std::uintptr_t>(alternateStack);
    const auto onAlternate = [&](std::uintptr_t stack) { return stack >= first && stack < first + AlternateStackBytes; };
    raisedOnAlternateStack = onAlternate(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0))) || onAlternate(static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(context)->uc_mcontext.gregs[REG_RSP]));
    if (raisedOnAlternateStack == 0) {
        for (auto at = static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(context)->uc_mcontext.gregs[REG_RSP]) & ~std::uintptr_t{7}; at < readerStack; at += sizeof(std::uint64_t)) {
            const auto word = *reinterpret_cast<const volatile std::uint64_t*>(at);
            if (word == ~GeneralKey) generalOnStack = 1;
            if (word == ~VectorKey) vectorOnStack = 1;
        }
    }
    *static_cast<volatile std::uint8_t*>(closedPage) = 1;
    raiseHandled.store(true, std::memory_order_release);
}

void CheckRaised() {
    const stack_t alternate{alternateStack, 0, AlternateStackBytes};
    Require(sigaltstack(&alternate, nullptr) == 0, "cannot set the alternate signal stack");
    struct sigaction action{};
    action.sa_sigaction = RecordFault;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&action.sa_mask);
    Require(sigaction(SIGSEGV, &action, nullptr) == 0, "cannot install the earlier fault handler");
    action.sa_sigaction = RecordRaise;
    action.sa_flags = SA_SIGINFO;
    Require(sigaction(SIGUSR1, &action, nullptr) == 0, "cannot install the raise handler");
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
    const auto seen = ReadHoldingMarkers(region.base);
    raiser.join();
    munmap(closed, region.page);
    Require(seen == Stored, "a read of a trapped page did not wait for the resolver");
    Require(raisedOnAlternateStack == 0, "a signal raised while a thread waits for a trapped page ran on the alternate signal stack");
    Require(generalOnStack != 0, "a signal raised while a thread waits for a trapped page does not find the thread's general registers on its stack");
    Require(vectorOnStack != 0, "a signal raised while a thread waits for a trapped page does not find the thread's vector registers on its stack");
    stack_t after{};
    Require(sigaltstack(nullptr, &after) == 0 && after.ss_sp == alternateStack && after.ss_flags == 0 && after.ss_size == AlternateStackBytes, "the wait for a trapped page left the thread without its alternate signal stack");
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

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected trap, release, protect, host, unknown, unregister, threads, holder, replaced, raised, trapped, generation, untrapped or remap");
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
        if (mode == "raised") {
            CheckRaised();
            return 0;
        }
        Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
        if (mode == "trap") CheckTrap();
        else if (mode == "release") CheckRelease();
        else if (mode == "protect") CheckProtect();
        else if (mode == "host") CheckHostWrite();
        else if (mode == "unknown") CheckUnknown();
        else if (mode == "unregister") CheckUnregister();
        else if (mode == "threads") CheckThreads();
        else if (mode == "trapped") CheckTrapped();
        else if (mode == "generation") CheckGeneration();
        else if (mode == "untrapped") CheckUntrapped();
        else if (mode == "remap") CheckRemap();
        else throw std::runtime_error("unknown mode");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
