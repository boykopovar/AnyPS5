#include "prx/libc/include/GuestWriteWatch.hpp"
#include <atomic>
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

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected trap, release, protect, host, unknown, unregister, threads, holder, trapped, generation, untrapped, rearm, fault-fallback, publication-invalidator or remap");
        if (!GuestWriteWatchAvailable_nid_postfix()) {
            std::puts("the userfaultfd write watch is not available");
            return Skipped;
        }
        const std::string mode = argv[1];
        if (mode == "holder") {
            CheckHolder();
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
