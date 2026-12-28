#include "prx/libc/include/ArmingEnds.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <sys/mman.h>
#include <unistd.h>

#if !defined(__linux__)
#error The write notice tests cover the Linux write watch
#endif

using namespace GuestWriteWatch;

static thread_local bool failAllocations = false;
static thread_local bool raiseOnAllocations = false;

void* operator new(std::size_t bytes) {
    if (failAllocations) throw std::bad_alloc();
    if (raiseOnAllocations) {
        raiseOnAllocations = false;
        ::raise(SIGUSR1);
        raiseOnAllocations = true;
    }
    if (auto* memory = std::malloc(bytes == 0 ? 1 : bytes)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}

namespace {

constexpr int Skipped = 77;
constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 65536;
constexpr std::size_t NoticeLimit = 4096;

std::array<std::pair<std::uintptr_t, std::uintptr_t>, NoticeLimit> noticed{};
std::atomic<std::size_t> noticeCount{0};
std::atomic<std::uint64_t> noticeTotal{0};
std::atomic<std::uint64_t> noticeOpens{0};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Notice(std::uintptr_t begin, std::uintptr_t end) noexcept {
    noticeTotal.fetch_add(1);
    noticeOpens.store(GuestWriteWatchWriteOpens_nid_no_patch());
    if (const auto at = noticeCount.fetch_add(1); at < NoticeLimit) noticed[at] = {begin, end};
}

bool Noticed(std::uintptr_t address) {
    const auto count = std::min(noticeCount.load(), NoticeLimit);
    return std::any_of(noticed.begin(), noticed.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& range) { return range.first <= address && address < range.second; });
}

bool Take(std::uintptr_t address) {
    const bool found = Noticed(address);
    noticeCount.store(0);
    return found;
}

int Protection(std::uintptr_t address) {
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

constexpr int Open = PROT_READ | PROT_WRITE;

struct Region {
    explicit Region(std::size_t blocks, int protection = Open) : bytes(blocks * Block) {
        void* mapped = mmap(nullptr, bytes + Block, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "cannot reserve the region");
        raw = mapped;
        base = (reinterpret_cast<std::uintptr_t>(mapped) + Block - 1) & ~(Block - 1);
        Require(mmap(Pointer(), bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == Pointer(), "cannot map the region");
        if ((protection & PROT_WRITE) != 0) std::memset(Pointer(), 0x11, bytes);
        GuestWriteWatchRegister_nid_postfix(Pointer(), bytes);
        Require(GuestWriteWatchCovers_nid_postfix(base, bytes), "the region is not watched");
    }

    ~Region() {
        GuestWriteWatchUnregister_nid_postfix(Pointer(), bytes);
        munmap(raw, bytes + Block);
        noticeCount.store(0);
    }

    std::uint8_t* Pointer(std::size_t offset = 0) const {
        return reinterpret_cast<std::uint8_t*>(base + offset);
    }

    volatile std::uint8_t& At(std::size_t offset) const {
        return *static_cast<volatile std::uint8_t*>(Pointer(offset));
    }

    void* raw = nullptr;
    std::uintptr_t base = 0;
    std::size_t bytes;
};

struct Views {
    explicit Views(std::size_t blocks, std::size_t views) : bytes(blocks * Block) {
        file = memfd_create("aps5-write-notices", MFD_CLOEXEC);
        Require(file >= 0 && ftruncate(file, static_cast<off_t>(bytes)) == 0, "cannot create the shared backing");
        for (std::size_t index = 0; index < views; ++index) {
            Add();
            for (std::size_t other = 0; other < index; ++other) Require(GuestWriteWatchAlias_nid_postfix(base[index], base[other], bytes), "two views of one backing were not linked");
        }
    }

    ~Views() {
        for (auto* view : base) {
            GuestWriteWatchUnregister_nid_postfix(view, bytes);
            munmap(view, bytes);
        }
        close(file);
        noticeCount.store(0);
    }

    void Add() {
        auto* view = static_cast<std::uint8_t*>(mmap(nullptr, bytes, Open, MAP_SHARED, file, 0));
        Require(view != MAP_FAILED, "cannot map a view of the shared backing");
        base.push_back(view);
        GuestWriteWatchRegister_nid_postfix(view, bytes);
        Require(GuestWriteWatchCovers_nid_postfix(Address(base.size() - 1), bytes), "a shared view is not watched");
    }

    std::uintptr_t Address(std::size_t view, std::size_t offset = 0) const {
        return reinterpret_cast<std::uintptr_t>(base[view]) + offset;
    }

    int file = -1;
    std::size_t bytes;
    std::vector<std::uint8_t*> base;
};

bool Arm(std::uintptr_t address, std::size_t bytes) {
    return GuestWriteWatchArmWrites_nid_no_patch(address, bytes);
}

bool Armed(std::uintptr_t address, std::size_t bytes = 1) {
    return GuestWriteWatchWritesArmed_nid_no_patch(address, bytes);
}

void CheckStore() {
    Region region(3);
    Require(!Armed(region.base), "memory that was never armed reads as armed");
    Require(Arm(region.base + Page + 8, 2 * Page), "a writable range was not armed");
    Require(Armed(region.base + Page, 3 * Page) && !Armed(region.base) && !Armed(region.base + 4 * Page), "arming did not cover exactly the pages of its range");
    Require(Protection(region.base + Page) == PROT_READ && Protection(region.base) == Open && Protection(region.base + 4 * Page) == Open, "arming changed a page outside its range");
    Require(region.At(Page) == 0x11 && Armed(region.base + Page) && !Take(region.base + Page), "a read of an armed page gave a notice");
    region.At(2 * Page + 5) = 7;
    Require(region.At(2 * Page + 5) == 7, "a store into an armed page was lost");
    Require(Take(region.base + 2 * Page), "a store into an armed page gave no notice");
    Require(!Armed(region.base + Page) && Protection(region.base + Page) == Open, "a store left the armed pages of its block closed");
    region.At(2 * Page + 6) = 8;
    Require(noticeCount.load() == 0, "a store into an open page gave a notice");
    Require(Arm(region.base, region.bytes) && Armed(region.base, region.bytes), "three blocks were not armed");
    region.At(Block + 1) = 9;
    Require(Noticed(region.base + Block) && Noticed(region.base + 2 * Block - 1) && !Noticed(region.base) && !Noticed(region.base + 2 * Block), "a store did not give notice for exactly its block");
    noticeCount.store(0);
    Require(Armed(region.base, Block) && !Armed(region.base + Block) && Armed(region.base + 2 * Block, Block), "a store opened another block");
}

void CheckKernelWrites() {
    Region region(1);
    int ends[2];
    Require(pipe(ends) == 0 && write(ends[1], "abcd", 4) == 4, "cannot fill the pipe");
    Require(Arm(region.base, Block), "a block was not armed");
    errno = 0;
    Require(read(ends[0], region.Pointer(), 4) == -1 && errno == EFAULT, "a kernel write reached an armed page");
    Require(Armed(region.base), "a refused kernel write opened the page");
    Require(GuestWriteWatchBeginHostWrite_nid_postfix(region.Pointer(), 4), "a host write over an armed page was refused");
    Require(Take(region.base) && Protection(region.base) == Open && Armed(region.base + Page), "a host write did not open exactly its page with a notice");
    Require(!Arm(region.base, Page), "a page was armed during a host write");
    Require(read(ends[0], region.Pointer(), 4) == 4 && std::memcmp(region.Pointer(), "abcd", 4) == 0, "a kernel write inside a host write failed");
    GuestWriteWatchEndHostWrite_nid_postfix(region.Pointer(), 4);
    Require(Arm(region.base, Page), "a page was not armed after its host write ended");
    close(ends[0]);
    close(ends[1]);
}

void CheckMapping() {
    Region region(2);
    Require(Arm(region.base, Page), "a page was not armed");
    Require(GuestWriteWatchProtect_nid_postfix(region.Pointer(), Page, PROT_READ) == 0, "protecting an armed page failed");
    Require(Take(region.base) && !Armed(region.base), "a protection change over an armed page gave no notice");
    Require(!Arm(region.base, Page), "a read-only page was armed");
    Require(GuestWriteWatchProtect_nid_postfix(region.Pointer(), Page, Open) == 0 && Arm(region.base, Page), "a page made writable again was not armed");
    noticeCount.store(0);
    Require(mmap(region.Pointer(), Page, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == region.Pointer(), "cannot replace the armed page");
    GuestWriteWatchRegister_nid_postfix(region.Pointer(), Page);
    Require(Take(region.base) && !Armed(region.base) && Protection(region.base) == PROT_READ, "a new mapping over an armed page kept it armed or changed its protection");
    Require(Arm(region.base + Block, Block), "a block was not armed");
    GuestWriteWatchUnregister_nid_postfix(region.Pointer(Block), Block);
    Require(Take(region.base + Block) && Protection(region.base + Block) == Open, "unregistering an armed block left it closed");
    Require(!Arm(region.base + Block, Block), "unwatched memory was armed");
}

void CheckHold() {
    Region region(1);
    Require(Arm(region.base, Block), "a block was not armed");
    {
        const WritableHold hold(region.Pointer(Page), Page);
        Require(Take(region.base + Page) && Protection(region.base + Page) == Open && Armed(region.base), "a writable hold did not open exactly its page with a notice");
        Require(!Arm(region.base, Block) && !Arm(region.base + Page, Page) && Arm(region.base + 2 * Page, Page), "a writable hold did not refuse arming over its page only");
    }
    Require(Arm(region.base, Block), "a block was not armed after the hold ended");
}

void CheckReadTraps() {
    Region region(1);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t begin, std::uintptr_t end) { std::memset(reinterpret_cast<void*>(begin), 0x55, end - begin); }), "cannot set the read trap resolver");
    Require(Arm(region.base, 4 * Page), "four pages were not armed");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.base, Page), "an armed page was not read-trapped");
    Require(Take(region.base) && !Armed(region.base) && Armed(region.base + Page), "a read trap did not open exactly its page with a notice");
    Require(!Arm(region.base, Page), "a read-trapped page was armed");
    std::uint8_t seen = 0;
    std::thread reader([&] { seen = region.At(3); });
    reader.join();
    Require(seen == 0x55 && Protection(region.base) == Open, "a read of a trapped page beside armed pages did not resolve it");
    Require(Arm(region.base, Page), "a page was not armed after its read trap ended");
}

void CheckProtection() {
    Region region(2);
    std::uintptr_t end = 0;
    Require(Arm(region.base + Page, 2 * Page), "two pages were not armed");
    Require(GuestWriteWatchProtection_nid_postfix(region.base, region.base + region.bytes, &end) == -1 && end == region.base + Page, "the run before the armed pages is wrong");
    Require(GuestWriteWatchProtection_nid_postfix(region.base + Page, region.base + region.bytes, &end) == Open && end == region.base + 3 * Page, "armed pages do not report their own protection");
    Require(GuestWriteWatchProtection_nid_postfix(region.base + 3 * Page, region.base + region.bytes, &end) == -1 && end == region.base + region.bytes, "the run after the armed pages is wrong");
    std::size_t trapped = 0;
    GuestWriteWatchReadTraps_nid_postfix(region.base, region.bytes, +[](void* context, std::uintptr_t, std::uintptr_t) { ++*static_cast<std::size_t*>(context); }, &trapped);
    Require(trapped == 0, "armed pages were listed as read-trapped");
    const auto opens = GuestWriteWatchWriteOpens_nid_no_patch();
    region.At(Page) = 1;
    Require(GuestWriteWatchWriteOpens_nid_no_patch() != opens, "opening pages kept the open serial");
    Require(GuestWriteWatchWriteOpens_nid_no_patch() != noticeOpens.load(), "the open serial read while the pages were still closed was not changed by their opening");
}

void CheckRetry() {
    Region region(2);
    Require(!GuestWriteWatchRetryStore_nid_no_patch(region.base), "a fault was retried before any page was armed");
    Require(Arm(region.base, Page), "a page was not armed");
    Require(GuestWriteWatchRetryStore_nid_no_patch(region.base + 5) && Take(region.base) && Protection(region.base) == Open, "a retried store did not open its armed page with a notice");
    Require(GuestWriteWatchRetryStore_nid_no_patch(region.base), "a store that lost the race with an opening was not retried");
    Require(!GuestWriteWatchRetryStore_nid_no_patch(region.base + Block), "a fault in a block that was never opened was retried");
    unsigned retries = 0;
    while (retries < 100000 && GuestWriteWatchRetryStore_nid_no_patch(region.base)) ++retries;
    Require(retries < 100000, "a fault that no opening explains was retried without an end");
}

void CheckMapLimit() {
    constexpr std::size_t Filler = 200000;
    Region region(1);
    Region readOnly(1);
    Require(Arm(region.base + Page, 3 * Page) && Arm(readOnly.base + Page, 3 * Page), "three pages were not armed");
    auto* filler = static_cast<std::uint8_t*>(mmap(nullptr, Filler * Page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    Require(filler != MAP_FAILED, "cannot reserve the filler");
    std::size_t split = 1;
    while (split < Filler && mprotect(filler + split * Page, Page, PROT_READ) == 0) split += 2;
    const bool full = split < Filler;
    bool closed = false;
    bool hostWrite = false;
    bool protectedOver = false;
    int protection = 0;
    if (full) {
        hostWrite = GuestWriteWatchBeginHostWrite_nid_postfix(region.Pointer(2 * Page), Page);
        GuestWriteWatchEndHostWrite_nid_postfix(region.Pointer(2 * Page), Page);
        protectedOver = GuestWriteWatchProtect_nid_postfix(readOnly.Pointer(2 * Page), Page, PROT_READ) == 0 && !Armed(readOnly.base + 2 * Page) && Armed(readOnly.base + Page) && Armed(readOnly.base + 3 * Page);
        const WritableHold hold(region.Pointer(2 * Page), Page);
        closed = Armed(region.base + 2 * Page);
    }
    munmap(filler, Filler * Page);
    if (!full) {
        std::puts("the mapping limit was not reached");
        std::exit(Skipped);
    }
    Require(!hostWrite, "a host write was granted over a page that could not be opened");
    Require(protectedOver, "a page the guest made read-only stayed armed because it could not be opened first");
    protection = Protection(region.base + 2 * Page);
    Require(closed && protection == PROT_READ, "a page that could not be opened was not kept as armed");
    noticeCount.store(0);
    region.At(2 * Page) = 6;
    Require(region.At(2 * Page) == 6 && Take(region.base + 2 * Page), "a store into a page that could not be opened before was lost or gave no notice");
}

void CheckAliases() {
    Views views(2, 3);
    Require(Arm(views.Address(1, Block), 2 * Page), "a view with aliases was not armed");
    for (std::size_t view = 0; view < 3; ++view) Require(Armed(views.Address(view, Block), 2 * Page) && !Armed(views.Address(view)), "arming one view did not arm the others");
    static_cast<volatile std::uint8_t*>(views.base[2])[Block + 3] = 0x77;
    Require(views.base[0][Block + 3] == 0x77, "a store through a view was lost");
    for (std::size_t view = 0; view < 3; ++view) Require(Noticed(views.Address(view, Block)) && !Armed(views.Address(view, Block)) && Protection(views.Address(view, Block)) == Open, "a store through one view did not open and report the others");
    noticeCount.store(0);
    Require(Arm(views.Address(0, Page), Page), "a view was not armed again");
    views.Add();
    Require(GuestWriteWatchAlias_nid_postfix(views.base[3], views.base[0], views.bytes), "a new view was not linked");
    Require(Take(views.Address(0, Page)) && !Armed(views.Address(0, Page)) && !Armed(views.Address(1, Page)) && Protection(views.Address(1, Page)) == Open, "a new view of armed memory left it armed");
    Require(GuestWriteWatchProtect_nid_postfix(views.base[1], Page, PROT_READ) == 0 && !Arm(views.Address(0), Page), "memory with a read-only view was armed");
    Require(Arm(views.Address(0, Block), Page), "a view was not armed before its alias was removed");
    noticeCount.store(0);
    GuestWriteWatchUnregister_nid_postfix(views.base[2], views.bytes);
    Require(Take(views.Address(0, Block)) && !Armed(views.Address(0, Block)), "removing a view left the others armed");
}

void CheckThreads() {
    constexpr unsigned Rounds = 4000;
    constexpr unsigned Writers = 8;
    Region region(1);
    std::atomic<unsigned> round{0};
    std::atomic<unsigned> stored{0};
    std::vector<std::thread> writers;
    for (unsigned writer = 0; writer < Writers; ++writer) {
        writers.emplace_back([&, writer] {
            for (unsigned at = 1; at <= Rounds; ++at) {
                while (round.load() < at) std::this_thread::yield();
                reinterpret_cast<std::atomic<unsigned>*>(region.Pointer(writer * 4))->store(at);
                stored.fetch_add(1);
            }
        });
    }
    unsigned missed = 0;
    for (unsigned at = 1; at <= Rounds; ++at) {
        const auto before = noticeTotal.load();
        if (!Arm(region.base, Block)) ++missed;
        round.store(at);
        while (stored.load() < at * Writers) std::this_thread::yield();
        if (noticeTotal.load() == before || Armed(region.base)) ++missed;
    }
    for (auto& writer : writers) writer.join();
    Require(missed == 0, "concurrent stores into an armed page missed a notice");
    for (unsigned writer = 0; writer < Writers; ++writer) Require(reinterpret_cast<std::atomic<unsigned>*>(region.Pointer(writer * 4))->load() == Rounds, "a concurrent store was lost");
}

void CheckArmingEnds() {
    static std::array<std::pair<std::uintptr_t, std::uintptr_t>, NoticeLimit> ends;
    static std::atomic<std::size_t> ended;
    GuestArena::ArmingEnds::SetSink(+[](std::uintptr_t begin, std::uintptr_t end) noexcept {
        if (const auto at = ended.fetch_add(1); at < NoticeLimit) ends[at] = {begin, end};
    });
    const auto endedAt = [&](std::uintptr_t address) {
        const auto count = std::min(ended.load(), NoticeLimit);
        return std::any_of(ends.begin(), ends.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& range) { return range.first <= address && address < range.second; });
    };
    const auto used = [](std::uintptr_t address) {
        bool inUse = false;
        Require(GuestWriteWatchWritesPostponed_nid_no_patch(address, Page, inUse), "memory that can be armed later is reported as never armable");
        return inUse;
    };
    Views views(2, 2);
    Require(Arm(views.Address(0, Block), Page), "a page was not armed before its uses");
    { const WritableHold unawaited(views.base[0], Page); }
    Require(ended.load() == 0, "the end of a use was reported although nothing waits for one");
    GuestArena::ArmingEnds::Await(1);
    {
        const WritableHold hold(views.base[0], Page);
        Require(used(views.Address(0)) && used(views.Address(1)) && !used(views.Address(0, Page)), "a writable hold is not a use of exactly its page in both views");
        Require(!endedAt(views.Address(0)), "a writable hold was reported as ended while it lasts");
    }
    Require(endedAt(views.Address(0)) && endedAt(views.Address(1)) && !endedAt(views.Address(0, Page)) && !used(views.Address(1)), "the end of a writable hold was not reported for exactly its page in both views");
    ended.store(0);
    Require(GuestWriteWatchBeginHostWrite_nid_postfix(views.base[1], Page), "a host write did not begin");
    Require(used(views.Address(0)) && !endedAt(views.Address(0)), "a host write through one view is not a use of the other");
    GuestWriteWatchEndHostWrite_nid_postfix(views.base[1], Page);
    Require(endedAt(views.Address(0)) && endedAt(views.Address(1)), "the end of a host write was not reported in both views");
    ended.store(0);
    Region region(1);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t begin, std::uintptr_t end) { std::memset(reinterpret_cast<void*>(begin), 0x55, end - begin); }), "cannot set the read trap resolver");
    for (const bool read : {true, false}) {
        ended.store(0);
        Require(GuestWriteWatchTrapReads_nid_postfix(region.base, Page) && used(region.base) && !endedAt(region.base), "a read trap is not a use of its page");
        std::uint8_t seen = 0x55;
        if (read) std::thread([&] { seen = region.At(3); }).join();
        else GuestWriteWatchReleaseReads_nid_postfix(region.base, Page);
        Require(seen == 0x55, "a read of a trapped page did not resolve it");
        for (int wait = 0; wait < 1000 && !endedAt(region.base); ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(endedAt(region.base) && !endedAt(region.base + 2 * Page) && !used(region.base), read ? "the end of a resolved read trap was not reported" : "the end of a released read trap was not reported");
    }
    GuestArena::ArmingEnds::Await(-1);
    GuestArena::ArmingEnds::SetSink(nullptr);
}

std::array<std::pair<std::uintptr_t, std::uintptr_t>, NoticeLimit> endings{};
std::atomic<std::size_t> endingCount{0};
std::atomic<bool> endingBlocked{false};
std::atomic<std::uintptr_t> endingProbed{0};
std::atomic<bool> endingFree{false};

void NoteEnding(std::uintptr_t begin, std::uintptr_t end) noexcept {
    for (int wait = 0; wait < 2000 && endingBlocked.load(); ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (const auto at = endingCount.fetch_add(1); at < NoticeLimit) endings[at] = {begin, end};
    if (const auto probed = endingProbed.load(); begin <= probed && probed < end) {
        bool used = false;
        endingFree.store(GuestWriteWatchWritesPostponed_nid_no_patch(probed, Page, used) && !used);
    }
}

bool EndingAt(std::uintptr_t address) {
    const auto count = std::min(endingCount.load(), NoticeLimit);
    return std::any_of(endings.begin(), endings.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& range) { return range.first <= address && address < range.second; });
}

void CheckLostViews() {
    GuestArena::ArmingEnds::SetSink(&NoteEnding);
    GuestArena::ArmingEnds::Await(1);
    for (const bool partly : {false, true}) {
        Views views(2, 2);
        Require(Arm(views.Address(0, Block), Page), "a page was not armed before its uses");
        if (partly) GuestWriteWatchUnregister_nid_postfix(views.base[1], Block);
        Require(GuestWriteWatchBeginHostWrite_nid_postfix(views.base[1] + Block, Page), "a host write did not begin");
        bool used = false;
        Require(GuestWriteWatchWritesPostponed_nid_no_patch(views.Address(0, Block), Page, used) && used, "a host write through one view is not a use of the other");
        endingCount.store(0);
        endingProbed.store(views.Address(0, Block));
        endingFree.store(false);
        GuestWriteWatchUnregister_nid_postfix(views.base[1], views.bytes);
        endingProbed.store(0);
        Require(GuestWriteWatchWritesPostponed_nid_no_patch(views.Address(0, Block), Page, used = false) && !used, "a view that is gone still uses the other");
        Require(endingFree.load(), "the loss of a view was last reported while the other was still in use");
        Require(EndingAt(views.Address(0, Block)), partly ? "the loss of a partly watched view was not reported in the other" : "the loss of a view was not reported in the other");
        GuestWriteWatchEndHostWrite_nid_postfix(views.base[1] + Block, Page);
    }
    Region alone(1);
    endingCount.store(0);
    { const WritableHold hold(alone.Pointer(), Page); }
    Require(endingCount.load() == 1, "the end of a use of memory with one view was reported more than once");
    GuestArena::ArmingEnds::Await(-1);
    GuestArena::ArmingEnds::SetSink(nullptr);
}

void CheckTrapEnds() {
    GuestArena::ArmingEnds::SetSink(&NoteEnding);
    GuestArena::ArmingEnds::Await(1);
    Region region(1);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t begin, std::uintptr_t end) { std::memset(reinterpret_cast<void*>(begin), 0x55, end - begin); }), "cannot set the read trap resolver");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.base, Page), "a page was not trapped");
    endingCount.store(0);
    endingBlocked.store(true);
    std::atomic<bool> read{false};
    std::thread reader([&] {
        static_cast<void>(region.At(3) == 0x55);
        read.store(true);
    });
    for (int wait = 0; wait < 1000 && !read.load(); ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool early = read.load();
    endingBlocked.store(false);
    reader.join();
    Require(early, "a resolved read waited until the end of its trap was reported");
    for (int wait = 0; wait < 1000 && !EndingAt(region.base); ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(EndingAt(region.base), "the end of a resolved read trap was not reported");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.base + Page, 3 * Page), "three pages were not trapped");
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return true; });
    static_cast<void>(region.At(2 * Page) == 0);
    GuestWriteWatchSetReadTrapBypass_nid_postfix(nullptr);
    Require(Protection(region.base + 2 * Page) == Open && Protection(region.base + Page) == PROT_NONE, "exactly the page read around its trap was not opened");
    Require(munmap(region.Pointer(2 * Page), Page) == 0, "cannot unmap the opened page");
    endingCount.store(0);
    failAllocations = true;
    bool thrown = false;
    try {
        GuestWriteWatchRearmReadTraps_nid_postfix();
    } catch (const std::bad_alloc&) {
        thrown = true;
    }
    failAllocations = false;
    Require(Protection(region.base + Page) == Open && Protection(region.base + 3 * Page) == Open, "a trap that was dropped without memory for its notice left its pages closed");
    Require(!thrown && EndingAt(region.base + Page), "the end of a trap that was dropped was not reported when memory ran out");
    GuestArena::ArmingEnds::Await(-1);
    GuestArena::ArmingEnds::SetSink(nullptr);
}

constexpr std::size_t RaisedPages = 64;
std::atomic<std::uintptr_t> raisedAt{0};
std::atomic<std::size_t> raisedReads{0};
std::atomic<std::size_t> raisedWrong{0};

void CheckRaisedInWatchLock() {
    Region region(4);
    Region registered(1);
    GuestWriteWatchUnregister_nid_postfix(registered.Pointer(0), Block);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t begin, std::uintptr_t end) { std::memset(reinterpret_cast<void*>(begin), 0x55, end - begin); }), "cannot set the read trap resolver");
    for (std::size_t page = 0; page < RaisedPages; ++page) Require(GuestWriteWatchTrapReads_nid_postfix(region.base + page * Page, Page), "a page was not trapped");
    raisedAt.store(region.base);
    struct sigaction record{};
    record.sa_handler = [](int) {
        for (int read = 0; read < 4; ++read) {
            const auto page = raisedReads.load();
            if (page == RaisedPages) return;
            if (*reinterpret_cast<const volatile std::uint8_t*>(raisedAt.load() + page * Page) != 0x55) raisedWrong.fetch_add(1);
            raisedReads.store(page + 1);
        }
    };
    Require(sigaction(SIGUSR1, &record, nullptr) == 0, "cannot install the raise handler");
    GuestArena::ArmingEnds::SetSink(&NoteEnding);
    GuestArena::ArmingEnds::Await(1);
    raiseOnAllocations = true;
    GuestWriteWatchRegister_nid_postfix(registered.Pointer(0), Block);
    raiseOnAllocations = false;
    Require(raisedReads.load() >= 4 && raisedReads.load() < RaisedPages, "no read of a trapped page was raised by every allocation of a registration");
    Require(raisedWrong.load() == 0, "a raised read of a trapped page did not see the resolver's store");
    GuestArena::ArmingEnds::Await(-1);
    GuestArena::ArmingEnds::SetSink(nullptr);
}

void CheckRearm() {
    constexpr unsigned Stores = 20000;
    Region region(1);
    std::atomic<bool> done{false};
    std::vector<std::thread> writers;
    for (unsigned writer = 0; writer < 4; ++writer) {
        writers.emplace_back([&, writer] {
            auto& word = *reinterpret_cast<std::atomic<unsigned>*>(region.Pointer(writer * 4));
            for (unsigned at = 1; at <= Stores; ++at) word.store(at);
        });
    }
    std::thread armer([&] {
        while (!done.load()) static_cast<void>(Arm(region.base, Block));
    });
    for (auto& writer : writers) writer.join();
    done.store(true);
    armer.join();
    for (unsigned writer = 0; writer < 4; ++writer) Require(reinterpret_cast<std::atomic<unsigned>*>(region.Pointer(writer * 4))->load() == Stores, "a store racing with arming was lost");
}

}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected store, kernel, mapping, hold, read-trap, protection, aliases, map-limit, retry, threads, rearm, arming-ends, lost-views, trap-ends or raised-in-watch-lock");
        if (!GuestWriteWatchAvailable_nid_postfix()) {
            std::puts("the userfaultfd write watch is not available");
            return Skipped;
        }
        GuestWriteWatchSetWriteSink_nid_no_patch(&Notice);
        const std::string mode = argv[1];
        if (mode == "store") CheckStore();
        else if (mode == "kernel") CheckKernelWrites();
        else if (mode == "mapping") CheckMapping();
        else if (mode == "hold") CheckHold();
        else if (mode == "read-trap") CheckReadTraps();
        else if (mode == "protection") CheckProtection();
        else if (mode == "aliases") CheckAliases();
        else if (mode == "map-limit") CheckMapLimit();
        else if (mode == "retry") CheckRetry();
        else if (mode == "threads") CheckThreads();
        else if (mode == "rearm") CheckRearm();
        else if (mode == "arming-ends") CheckArmingEnds();
        else if (mode == "lost-views") CheckLostViews();
        else if (mode == "trap-ends") CheckTrapEnds();
        else if (mode == "raised-in-watch-lock") CheckRaisedInWatchLock();
        else throw std::runtime_error("unknown mode");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
