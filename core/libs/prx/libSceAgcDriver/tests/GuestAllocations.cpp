#include "BdaTests.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include <cstring>
#include <atomic>
#include <exception>
#include <memory>
#include <span>
#include <thread>
#include <array>
#include <span>
#include <algorithm>
#include <utility>
#include <vector>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using AgcDriver::Graphics::Require;

template<typename TAction>
void reject(TAction action) {
    try { action(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("expected guest allocation ownership rejection");
}

void heapHeaderTests() {
    for (const auto [alignment, bytes] : std::array<std::pair<std::size_t, std::size_t>, 4>{{{32, 32}, {256, 32}, {32, 131072}, {32, 0}}}) {
        void* pointer = GuestHeap::GuestHeapAlign_nid_postfix(alignment, bytes);
        void* neighbor = GuestHeap::GuestHeapAlign_nid_postfix(alignment, bytes);
        auto& raw = reinterpret_cast<void**>(pointer)[-2];
        auto& blockBytes = reinterpret_cast<std::size_t*>(pointer)[-1];
        void* savedRaw = raw;
        const auto savedBytes = blockBytes;
        void* forgedRaw = static_cast<std::byte*>(pointer) - 2 * sizeof(void*);
        if (forgedRaw == savedRaw) forgedRaw = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(savedRaw) - sizeof(void*));
        raw = forgedRaw;
        reject([&] { GuestHeap::GuestHeapFree_nid_postfix(pointer); });
        reject([&] { GuestHeap::GuestHeapReallocate_nid_postfix(pointer, 64); });
        reject([&] { GuestHeap::GuestHeapRealign_nid_postfix(pointer, 64, 256); });
        reject([&] { GuestHeap::GuestHeapReallocate_nid_postfix(pointer, 0); });
        reject([&] { GuestHeap::GuestHeapRealign_nid_postfix(pointer, 0, alignment); });
        {
            const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
            Require(lease.size() == (bytes == 0 ? 0u : 2u), "rejected heap operation changed the registered allocations");
            const auto found = std::find_if(lease.begin(), lease.end(), [&](const auto& range) { return range->address == reinterpret_cast<std::uintptr_t>(pointer); });
            Require(bytes == 0 || (found != lease.end() && (*found)->bytes == bytes), "rejected free lost the original registered range");
        }
        Require(GuestHeap::GuestHeapUsableSize_nid_postfix(pointer) == bytes && GuestHeap::GuestHeapUsableSize_nid_postfix(neighbor) == bytes, "rejected free lost a registered allocation");
        void* next = GuestHeap::GuestHeapAlign_nid_postfix(alignment, bytes);
        void* nextRaw = reinterpret_cast<void**>(next)[-2];
        const auto nextBytes = reinterpret_cast<std::size_t*>(next)[-1];
        const auto start = reinterpret_cast<std::uintptr_t>(savedRaw);
        const auto nextStart = reinterpret_cast<std::uintptr_t>(nextRaw);
        Require(nextRaw != forgedRaw && (nextStart >= start + savedBytes || start >= nextStart + nextBytes), "same-class allocation received a forged overlapping block");
        GuestHeap::GuestHeapFree_nid_postfix(next);
        raw = savedRaw;
        for (const auto corruptedBytes : {std::size_t{0}, savedBytes * 2}) {
            blockBytes = corruptedBytes;
            reject([&] { GuestHeap::GuestHeapFree_nid_postfix(pointer); });
            Require(GuestHeap::GuestHeapUsableSize_nid_postfix(pointer) == bytes, "size corruption removed the allocation");
        }
        blockBytes = savedBytes;
        raw = reinterpret_cast<void**>(neighbor)[-2];
        reject([&] { GuestHeap::GuestHeapFree_nid_postfix(pointer); });
        raw = savedRaw;
        GuestHeap::GuestHeapFree_nid_postfix(pointer);
        GuestHeap::GuestHeapFree_nid_postfix(neighbor);
        Require(GuestAllocations::GuestAllocationsAcquire_nid_postfix().empty(), "restored heap allocations remain registered");
    }
    alignas(32) std::array<std::byte, 128> mapping{};
    void* pointer = mapping.data() + 32;
    reinterpret_cast<void**>(pointer)[-2] = mapping.data();
    reinterpret_cast<std::size_t*>(pointer)[-1] = mapping.size();
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(pointer, 32, true, true, false);
    }
    reject([&] { GuestHeap::GuestHeapFree_nid_postfix(pointer); });
    GuestAllocations::Mutation().Remove(pointer);
}

void leaseSnapshotTests() {
    std::array<std::byte, 128> memory{};
    const auto address = reinterpret_cast<std::uintptr_t>(memory.data());
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory.data(), 64, true, true, true);
    }
    std::weak_ptr<const GuestAllocations::Range> held;
    {
        const auto first = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        const auto second = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(!first.empty() && first.size() == second.size() && &first[0] == &second[0], "two leases taken without a registry change do not share one snapshot");
        const auto found = std::find_if(first.begin(), first.end(), [&](const auto& range) { return range->address == address; });
        Require(found != first.end(), "the shared snapshot misses a registered range");
        held = *found;
        Require(held.use_count() == 2, "the shared snapshot of two leases holds a range more than once");
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(memory.data() + 64, 64, true, true, true);
        }
        const auto third = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(&third[0] != &first[0] && std::any_of(third.begin(), third.end(), [&](const auto& range) { return range->address == address + 64; }), "a lease taken after a registry change still shares the old snapshot");
    }
    const auto* kept = &GuestAllocations::GuestAllocationsAcquire_nid_postfix()[0];
    Require(&GuestAllocations::GuestAllocationsAcquire_nid_postfix()[0] == kept, "a lease taken after the others ended, without a registry change, rebuilt the snapshot");
    Require(held.use_count() == 2, "the kept snapshot does not hold the range once");
    {
        GuestAllocations::Mutation mutation;
    }
    Require(held.use_count() == 1, "a snapshot outlived a registry change");
    std::weak_ptr<const GuestAllocations::Range> readable;
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        const auto found = std::find_if(lease.begin(), lease.end(), [&](const auto& range) { return range->address == address + 64; });
        Require(found != lease.end(), "the snapshot misses a readable range");
        readable = *found;
        Require(!GuestAllocations::GuestAllocationsAcquireAll_nid_postfix().empty(), "the snapshot of all ranges is empty");
    }
    Require(readable.use_count() == 3, "the kept snapshots do not hold a readable range once each");
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(memory.data() + 64, 64, false, false, false, [] {});
    }
    Require(readable.expired(), "a kept snapshot holds a range that a protection change replaced");
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(std::none_of(lease.begin(), lease.end(), [&](const auto& range) { return range->address == address + 64; }), "a lease taken after a range turned unreadable returned the old snapshot");
        const auto all = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& range) { return range->address == address + 64; });
        Require(found != all.end() && !(*found)->readable && !(*found)->writable && !(*found)->gpu, "a lease of all ranges taken after a range turned unreadable returned the old snapshot");
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(memory.data() + 64, 64, false, false, true, true, [] {});
    }
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(std::any_of(lease.begin(), lease.end(), [&](const auto& range) { return range->address == address + 64 && !range->readable && !range->writable && range->gpu && range->gpuWritable; }), "a lease taken after a range turned gpu-only missed it");
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(memory.data() + 64, 64, true, true, true, [] {});
    }
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(std::any_of(lease.begin(), lease.end(), [&](const auto& range) { return range->address == address + 64 && range->readable; }), "a lease taken after a range turned readable again returned the old snapshot");
    }
    GuestAllocations::Mutation mutation;
    mutation.Remove(memory.data());
    mutation.Remove(memory.data() + 64);
}

}

void RunGuestLeaseWaitTests() {
    std::array<std::byte, 128> memory{};
    const auto address = reinterpret_cast<std::uintptr_t>(memory.data());
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory.data(), 64, true, true, true);
        mutation.Add(memory.data() + 64, 64, true, true, true);
    }
    GuestAllocations::Lease::Ranges lease;
    for (const auto& range : GuestAllocations::GuestAllocationsAcquire_nid_postfix()) {
        if (range->address == address) lease.push_back(range);
    }
    std::atomic<bool> mutationEntered = false;
    std::atomic<bool> lookupFinished = false;
    std::exception_ptr failure;
    bool unmapped = false;
    std::jthread mutator([&] {
        try {
            GuestAllocations::Mutation mutation;
            mutationEntered.store(true);
            mutationEntered.notify_one();
            mutation.Unmap(memory.data(), 64, [&](const void*, std::size_t, const void*, bool) {
                Require(lookupFinished.load(), "the allocation was unmapped before its lease holder finished");
                unmapped = true;
            });
        } catch (...) { failure = std::current_exception(); }
    });
    mutationEntered.wait(false);
    GuestAllocations::Lease::Ranges other;
    for (const auto& range : GuestAllocations::GuestAllocationsAcquire_nid_postfix()) {
        if (range->address == address + 64) other.push_back(range);
    }
    const bool found = other.size() == 1 && other.front()->address == address + 64;
    lookupFinished.store(true);
    lease.clear();
    mutator.join();
    other.clear();
    {
        GuestAllocations::Mutation mutation;
        if (!unmapped) mutation.Remove(memory.data());
        mutation.Remove(memory.data() + 64);
    }
    Require(found, "a lease holder could not query another allocation during an unmap wait");
    if (failure) std::rethrow_exception(failure);
    Require(unmapped, "waiting unmap did not resume after the lease was released");
}

void RunGuestAllocationTests() {
    leaseSnapshotTests();
    void* pointer = GuestHeap::GuestHeapAllocate_nid_postfix(32);
    Require(reinterpret_cast<std::uintptr_t>(pointer) % alignof(std::max_align_t) == 0, "guest malloc is not suitably aligned");
    std::memset(pointer, 0x55, 32);
    {
        auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(lease.size() == 1 && lease.front()->address == reinterpret_cast<std::uintptr_t>(pointer), "guest heap registration is missing");
        reject([&] { GuestHeap::GuestHeapFree_nid_postfix(pointer); });
        reject([&] { GuestHeap::GuestHeapReallocate_nid_postfix(pointer, 64); });
        GuestAllocations::Mutation mutation;
        bool applied = false;
        reject([&] { mutation.Protect(pointer, 32, true, false, true, [&] { applied = true; }); });
        Require(!applied, "pinned guest protection changed");
    }
    pointer = GuestHeap::GuestHeapReallocate_nid_postfix(pointer, 64);
    for (std::size_t i = 0; i < 32; ++i) Require(static_cast<unsigned char*>(pointer)[i] == 0x55, "guest realloc lost data");
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
    pointer = GuestHeap::GuestHeapAlign_nid_postfix(4, 32);
    Require(reinterpret_cast<std::uintptr_t>(pointer) % 4 == 0, "small guest alignment was not respected");
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
    pointer = GuestHeap::GuestHeapAlign_nid_postfix(256, 32);
    Require(reinterpret_cast<std::uintptr_t>(pointer) % 256 == 0, "guest aligned allocation lost alignment");
    std::memset(pointer, 0x66, 32);
    pointer = GuestHeap::GuestHeapReallocate_nid_postfix(pointer, 64);
    Require(static_cast<unsigned char*>(pointer)[31] == 0x66, "aligned guest realloc lost data");
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
    Require(GuestAllocations::GuestAllocationsAcquire_nid_postfix().empty(), "freed guest allocations remain registered");
    heapHeaderTests();
    std::array<std::byte, 128> mapping{};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(mapping.data(), mapping.size(), true, true, true);
        reject([&] { mutation.RequireAvailable(mapping.data() + 32, 16); });
        mutation.Protect(mapping.data() + 32, 32, true, false, true, [] {});
    }
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(lease.size() == 3 && lease[0]->bytes == 32 && !lease[1]->writable && lease[2]->bytes == 64, "partial protection did not split the mapping");
        GuestAllocations::Mutation mutation;
        reject([&] { mutation.Unmap(mapping.data() + 32, 32, [](const void*, std::size_t, const void*, bool) {}); });
    }
    {
        GuestAllocations::Mutation mutation;
        bool applied = false;
        mutation.Unmap(mapping.data() + 32, 32, [&](const void*, std::size_t, const void* allocation, bool last) {
            Require(allocation == mapping.data() && !last, "partial unmap released the allocation");
            applied = true;
        });
        Require(applied, "partial unmap callback was not called");
        reject([&] { mutation.Protect(mapping.data(), mapping.size(), true, true, true, [] {}); });
        mutation.Unmap(mapping.data(), 32, [&](const void*, std::size_t, const void* allocation, bool last) {
            Require(allocation == mapping.data() && !last, "first fragment released remaining mapping");
        });
        mutation.Unmap(mapping.data() + 64, 64, [&](const void*, std::size_t, const void* allocation, bool last) {
            Require(allocation == mapping.data() && last, "last fragment did not release the original allocation");
        });
    }
    Require(GuestAllocations::GuestAllocationsAcquire_nid_postfix().empty(), "unmapped fragments remain registered");
#ifdef _WIN32
    static std::byte imageProbe{};
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterMainImage();
        mutation.RegisterMainImage();
    }
    const auto imageAddress = reinterpret_cast<std::uintptr_t>(&imageProbe);
    std::uint64_t allocationAddress = 0;
    std::size_t imageRangeCount = 0;
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        imageRangeCount = lease.size();
        const auto found = std::find_if(lease.begin(), lease.end(), [&](const auto& range) { return imageAddress >= range->address && imageAddress - range->address < range->bytes; });
        Require(found != lease.end() && (*found)->writable && !(*found)->releasable, "main image registration is missing or releasable");
        Require(std::none_of(lease.begin(), lease.end(), [](const auto& range) { return !range->releasable && range->gpu; }), "main image registered as GPU-mapped");
        allocationAddress = (*found)->allocationAddress;
        GuestAllocations::Mutation mutation;
        bool applied = false;
        reject([&] { mutation.Protect(&imageProbe, 1, true, false, true, [&] { applied = true; }); });
        Require(!applied, "pinned image protection changed");
    }
    {
        GuestAllocations::Mutation mutation;
        reject([&] { mutation.Find(reinterpret_cast<void*>(allocationAddress)); });
        reject([&] { mutation.Remove(reinterpret_cast<void*>(allocationAddress)); });
        bool applied = false;
        reject([&] { mutation.Unmap(&imageProbe, 1, [&](const void*, std::size_t, const void*, bool) { applied = true; }); });
        Require(!applied, "image memory was unmapped");
        reject([&] { mutation.Protect(&imageProbe, 1, true, false, true, [] { throw std::runtime_error("host protection failure"); }); });
    }
    Require(GuestAllocations::GuestAllocationsAcquire_nid_postfix().size() == imageRangeCount, "failed image protection changed registry ranges");
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(&imageProbe, 1, true, true, true, [] {});
        bool applied = false;
        reject([&] { mutation.Unmap(&imageProbe, 1, [&](const void*, std::size_t, const void*, bool) { applied = true; }); });
        Require(!applied, "split image memory became releasable");
    }
#endif
}

void RunUnmappedGapTests() {
#if defined(__linux__)
    namespace GuestMemory = AgcDriver::GuestMemory;
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* block = static_cast<std::byte*>(mmap(nullptr, 3 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(block != MAP_FAILED, "cannot map the gap test pages");
    Require(munmap(block + page, page) == 0, "cannot unmap the gap test's middle page");
    const auto base = reinterpret_cast<std::uint64_t>(block);
    const auto ranges = GuestMemory::CommittedRanges(base, 3 * page);
    const std::vector<std::pair<std::uint64_t, std::uint64_t>> expected{{base, base + page}, {base + 2 * page, base + 3 * page}};
    Require(ranges == expected, "the pages after an unmapped gap in host memory were not described");
    Require(GuestMemory::CommittedRanges(base + page, 2 * page) == std::vector<std::pair<std::uint64_t, std::uint64_t>>{{base + 2 * page, base + 3 * page}}, "the pages after a query that starts in a gap were not described");
    Require(!GuestMemory::Accessible(block, 3 * page) && GuestMemory::Accessible(block + 2 * page, page, true), "an unmapped gap in host memory is misreported");
    Require(!GuestMemory::Accessible(reinterpret_cast<const void*>(std::uintptr_t{0x18}), 4), "a near-null address counts as accessible");
    std::vector<std::byte> expectedBytes(3 * page, std::byte{0x5a});
    std::memset(block, 0x5a, page);
    std::memset(block + 2 * page, 0x5a, page);
    Require(GuestMemory::CompareMapped(base, std::span<const std::byte>(expectedBytes.data(), page)) == GuestMemory::Compare::Equal, "equal host bytes do not compare equal");
    Require(GuestMemory::CompareMapped(base, std::span<const std::byte>(expectedBytes.data(), 3 * page)) == GuestMemory::Compare::Unmapped, "a comparison across an unmapped gap in host memory is not reported unmapped");
    expectedBytes[page - 1] = std::byte{0};
    Require(GuestMemory::CompareMapped(base + page - 8, std::span<const std::byte>(expectedBytes.data() + page - 8, 8)) == GuestMemory::Compare::Differs, "differing host bytes do not compare different");
    Require(GuestMemory::CompareMapped(base, std::span<const std::byte>(expectedBytes.data(), 3 * page)) == GuestMemory::Compare::Differs, "a difference before an unmapped gap in host memory is not reported");
    std::vector<std::byte> hostBytes(40000, std::byte{0x33});
    std::vector<std::byte> hostCopy(hostBytes);
    Require(GuestMemory::CompareMapped(reinterpret_cast<std::uint64_t>(hostBytes.data()), hostCopy) == GuestMemory::Compare::Equal, "equal host bytes longer than one piece do not compare equal");
    hostCopy[30000] = std::byte{0x34};
    Require(GuestMemory::CompareMapped(reinterpret_cast<std::uint64_t>(hostBytes.data()), hostCopy) == GuestMemory::Compare::Differs, "a difference in a later piece of host bytes is not reported");
    munmap(block, page);
    munmap(block + 2 * page, page);
    alignas(4096) static std::array<std::byte, 4096> imagePage{};
    const auto imageAddress = reinterpret_cast<std::uintptr_t>(imagePage.data());
    Require(GuestMemory::Accessible(imagePage.data(), page, true), "a main image data page is not writable");
    Require(mprotect(imagePage.data(), page, PROT_READ) == 0, "cannot protect the main image test page behind the registry");
    Require(GuestMemory::Accessible(imagePage.data(), page, true), "a checked main image page was queried again instead of read from the page table");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(imageAddress, page);
    Require(!GuestMemory::Accessible(imagePage.data(), page, true) && GuestMemory::Accessible(imagePage.data(), page), "an invalidated main image page kept its old access");
    Require(mprotect(imagePage.data(), page, PROT_READ | PROT_WRITE) == 0, "cannot restore the main image test page");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(imageAddress, page);
    Require(GuestMemory::Accessible(imagePage.data(), page, true), "a restored main image page is not writable");
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) return;
    auto* guest = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * page, page));
    Require(mmap(guest, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == guest, "cannot map the arena page test pages");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(guest, 2 * page, true, true, true);
    }
    Require(GuestMemory::Accessible(guest, page, true), "a mapped arena page is not writable");
    Require(mprotect(guest, page, PROT_NONE) == 0, "cannot revoke the arena test page behind the registry");
    Require(GuestMemory::Accessible(guest, page, true), "a checked arena page was queried again instead of read from the page table");
    Require(mprotect(guest, page, PROT_READ | PROT_WRITE) == 0, "cannot restore the arena test page behind the registry");
    Require(mprotect(guest + page, page, PROT_READ) == 0, "cannot protect the arena test's second page");
    Require(!GuestMemory::Accessible(guest + page, page, true), "a check stored arena pages outside its range");
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(guest + page, page, true, true, true, [&] { Require(mprotect(guest + page, page, PROT_READ | PROT_WRITE) == 0, "cannot restore the arena test's second page"); });
    }
    Require(GuestMemory::Accessible(guest, 2 * page, true), "mapped arena pages are not writable");
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(guest, page, true, false, true, [&] { Require(mprotect(guest, page, PROT_READ) == 0, "cannot protect the arena test page"); });
    }
    Require(!GuestMemory::Accessible(guest, page, true) && GuestMemory::Accessible(guest, page) && GuestMemory::Accessible(guest + page, page, true), "an arena page protected through the registry kept its old access");
    {
        GuestAllocations::Mutation mutation;
        const auto release = [](const void* pointer, std::size_t bytes, const void*, bool) { Require(munmap(const_cast<void*>(pointer), bytes) == 0, "cannot unmap an arena test page"); };
        mutation.Unmap(guest, page, release);
        mutation.Unmap(guest + page, page, release);
    }
    Require(!GuestMemory::Accessible(guest, page) && !GuestMemory::Accessible(guest + page, page), "unmapped arena pages are still accessible");
    Require(mmap(guest, page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == guest, "cannot reserve the arena test page");
    Require(!GuestMemory::Accessible(guest, page), "a reserved arena page is accessible");
    Require(mprotect(guest, page, PROT_READ | PROT_WRITE) == 0, "cannot open the reserved arena test page behind the registry");
    Require(!GuestMemory::Accessible(guest, page), "a checked inaccessible arena page was queried again instead of read from the page table");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(guest, page, true, true, true);
    }
    Require(GuestMemory::Accessible(guest, page, true), "an arena page added through the registry kept its inaccessible state");
    {
        GuestAllocations::Mutation mutation;
        mutation.Unmap(guest, page, [](const void* pointer, std::size_t bytes, const void*, bool) { Require(munmap(const_cast<void*>(pointer), bytes) == 0, "cannot unmap the arena test page"); });
    }
    GuestArena::GuestArenaRelease_nid_postfix(guest, 2 * page);
    constexpr std::uint32_t ReadWriteProtection = 0x04;
    auto* spare = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(page, page));
    const auto spareAddress = reinterpret_cast<std::uintptr_t>(spare);
    Require(!GuestMemory::Accessible(spare, page), "a reserved arena page is accessible");
    GuestArena::GuestArenaCommit_nid_postfix(spare, page, ReadWriteProtection, page);
    Require(GuestMemory::Accessible(spare, page, true), "an arena page committed outside the registry kept its inaccessible state");
    GuestArena::GuestArenaReset_nid_postfix(spare, page);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(spareAddress, page);
    Require(!GuestMemory::Accessible(spare, page), "a reset arena page is still accessible");
    GuestArena::GuestArenaSetProtection_nid_postfix(spareAddress, page, ReadWriteProtection);
    Require(GuestMemory::Accessible(spare, page, true), "an arena page opened outside the registry kept its inaccessible state");
    GuestArena::GuestArenaReset_nid_postfix(spare, page);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(spareAddress, page);
    GuestArena::GuestArenaRelease_nid_postfix(spare, page);
#endif
}

void RunVanishedPageReadTests() {
#ifdef _WIN32
    namespace GuestMemory = AgcDriver::GuestMemory;
    Require(GuestArena::GuestArenaAvailable_nid_postfix(), "released-page read fixture needs the guest arena");
    constexpr std::size_t page = 4096;
    constexpr std::uint32_t ReadWriteProtection = 0x04;
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * page, page));
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    GuestArena::GuestArenaCommit_nid_postfix(block, page, ReadWriteProtection, page);
    GuestArena::GuestArenaCommit_nid_postfix(block + page, page, ReadWriteProtection, page);
    std::memset(block, 0x5a, 2 * page);
    Require(GuestMemory::Accessible(block, 2 * page), "committed arena test pages are not readable");
    GuestArena::GuestArenaReset_nid_postfix(block + page, page);
    std::array<std::byte, 2 * page> read{};
    read.fill(std::byte{0xff});
    GuestMemory::ReadCommitted(address, read);
    const auto filled = [](std::span<const std::byte> bytes, std::byte value) { return std::all_of(bytes.begin(), bytes.end(), [&](std::byte byte) { return byte == value; }); };
    Require(filled(std::span(read).first(page), std::byte{0x5a}) && filled(std::span(read).subspan(page), std::byte{0}), "a committed read of a page released after it was checked did not read it as uncommitted");
    std::array<std::byte, 2 * page> expected{};
    std::fill(expected.begin(), expected.begin() + page, std::byte{0x5a});
    std::fill(expected.begin() + page, expected.end(), std::byte{0x77});
    Require(GuestMemory::EqualsCommitted(address, expected), "a committed compare of a page released after it was checked did not skip it");
    expected[page - 1] = std::byte{0};
    Require(!GuestMemory::EqualsCommitted(address, expected), "a committed compare missed a difference before a page released after it was checked");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, 2 * page);
    GuestArena::GuestArenaReset_nid_postfix(block, page);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, 2 * page);
    GuestArena::GuestArenaRelease_nid_postfix(block, 2 * page);
#endif
}

void RunPageBlockTests() {
#if defined(__linux__) || defined(__APPLE__)
    namespace GuestMemory = AgcDriver::GuestMemory;
    using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) return;
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    if (page != 4096) return;
    constexpr std::size_t count = 1536;
    const auto bytes = count * page;
    auto* guest = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 512 * page));
    Require(guest != nullptr && mmap(guest, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == guest, "cannot map the page block test pages");
    const auto base = reinterpret_cast<std::uint64_t>(guest);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(guest, bytes, true, true, true);
    }
    const auto protect = [&](std::size_t index, bool writable) {
        GuestAllocations::Mutation mutation;
        mutation.Protect(guest + index * page, page, true, writable, true, [&] { Require(mprotect(guest + index * page, page, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0, "cannot change a page block test page"); });
    };
    Require(GuestMemory::Accessible(guest, bytes, true), "mapped arena pages are not writable");
    Require(mprotect(guest + 700 * page, page, PROT_READ) == 0, "cannot protect a page block test page behind the registry");
    Require(GuestMemory::Accessible(guest, bytes, true), "a long run of checked arena pages was queried again instead of read from the page table");
    Require(mprotect(guest + 700 * page, page, PROT_READ | PROT_WRITE) == 0, "cannot restore a page block test page behind the registry");
    for (const std::size_t index : {std::size_t{700}, std::size_t{512}, std::size_t{1535}}) {
        protect(index, false);
        Require(!GuestMemory::Accessible(guest, bytes, true) && GuestMemory::Accessible(guest, bytes), "a page protected inside a long run of cached pages kept its old access");
        Ranges expected{{base, base + index * page}};
        if (index + 1 < count) expected.emplace_back(base + (index + 1) * page, base + bytes);
        Require(GuestMemory::CommittedRanges(base, bytes, true) == expected, "the writable pages around a protected page inside a long run were misdescribed");
        Require(GuestMemory::CommittedRanges(base, bytes) == Ranges{{base, base + bytes}}, "the readable pages of a long run with one read-only page were misdescribed");
        protect(index, true);
        Require(GuestMemory::DescribeCommitted(base, bytes, true).whole, "a long run of pages made writable again was not described whole");
    }
    for (std::size_t index = 1; index < count; index += 2) protect(index, false);
    Ranges alternating;
    for (std::size_t index = 0; index < count; index += 2) alternating.emplace_back(base + index * page, base + (index + 1) * page);
    Require(GuestMemory::Accessible(guest, bytes) && !GuestMemory::Accessible(guest, bytes, true), "alternating read-only pages are not readable but not writable");
    Require(GuestMemory::Accessible(guest, page, true) && !GuestMemory::Accessible(guest + page, page, true) && GuestMemory::Accessible(guest + 2 * page, 5 * page) && !GuestMemory::Accessible(guest + 2 * page, 5 * page, true), "the first alternating pages are misreported");
    Require(GuestMemory::CommittedRanges(base, bytes) == Ranges{{base, base + bytes}} && GuestMemory::DescribeCommitted(base, bytes).whole, "the readable pages of alternating read-only pages were misdescribed");
    Require(GuestMemory::CommittedRanges(base, bytes, true) == alternating && !GuestMemory::DescribeCommitted(base, bytes, true).whole, "the writable pages of alternating read-only pages were misdescribed");
    std::vector<std::byte> copy(bytes);
    Require(GuestMemory::CopyMapped(base, copy) == GuestMemory::Compare::Equal && GuestMemory::CompareMapped(base, copy) == GuestMemory::Compare::Equal, "alternating read-only pages were not copied and compared whole");
    copy[700 * page + 5] = std::byte{1};
    Require(GuestMemory::CompareMapped(base, copy) == GuestMemory::Compare::Differs, "a byte that differs inside alternating read-only pages was missed");
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(guest + 900 * page, page, false, false, true, [&] { Require(mprotect(guest + 900 * page, page, PROT_NONE) == 0, "cannot revoke a page block test page"); });
    }
    Require(!GuestMemory::Accessible(guest, bytes) && GuestMemory::Accessible(guest, 900 * page) && GuestMemory::Accessible(guest + 901 * page, bytes - 901 * page), "a page without access among alternating read-only pages kept its access");
    Require(GuestMemory::CommittedRanges(base, bytes) == Ranges{{base, base + 900 * page}, {base + 901 * page, base + bytes}}, "the readable pages around a page without access were misdescribed");
    Require(GuestMemory::CompareMapped(base, copy) == GuestMemory::Compare::Differs && GuestMemory::CompareMapped(base + 800 * page, std::span(copy).subspan(800 * page)) == GuestMemory::Compare::Unmapped && GuestMemory::CopyMapped(base + 800 * page, std::span(copy).subspan(800 * page)) == GuestMemory::Compare::Unmapped, "a page without access among alternating read-only pages was compared or copied");
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(guest + 900 * page, page, true, true, true, [&] { Require(mprotect(guest + 900 * page, page, PROT_READ | PROT_WRITE) == 0, "cannot restore a page block test page"); });
    }
    for (std::size_t index = 1; index < count; index += 2) protect(index, true);
    Require(GuestMemory::DescribeCommitted(base, bytes, true).whole, "alternating pages made writable again were not described whole");
    std::atomic<bool> done{false};
    std::atomic<std::size_t> described{0};
    std::vector<std::thread> readers;
    for (int reader = 0; reader < 2; ++reader) {
        readers.emplace_back([&] {
            while (!done.load(std::memory_order_relaxed)) {
                static_cast<void>(GuestMemory::DescribeCommitted(base, bytes, true));
                described.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (std::size_t round = 0; round < 2000 || described.load(std::memory_order_relaxed) < 2000; ++round) {
        const auto index = 640 + round % 128;
        protect(index, false);
        protect(index, true);
    }
    protect(700, false);
    done = true;
    for (auto& reader : readers) reader.join();
    Require(GuestMemory::CommittedRanges(base, bytes, true) == Ranges{{base, base + 700 * page}, {base + 701 * page, base + bytes}}, "a page protected while other threads described its run is still reported writable");
    protect(700, true);
    for (std::size_t round = 0; round < 256; ++round) {
        const auto index = (1 + round % 22) * 64 + (round * 37) % 64;
        Require(GuestMemory::DescribeCommitted(base, bytes, true).whole, "the pages of a block were not described whole before one of them flipped");
        std::atomic<bool> stop{false};
        std::array<std::atomic<std::size_t>, 2> scans{};
        std::vector<std::thread> scanners;
        for (auto& scanned : scans) {
            scanners.emplace_back([&] {
                while (!stop.load(std::memory_order_relaxed)) {
                    static_cast<void>(GuestMemory::DescribeCommitted(base, bytes, true));
                    scanned.fetch_add(1, std::memory_order_release);
                }
            });
        }
        for (const auto& scanned : scans) {
            while (scanned.load(std::memory_order_acquire) == 0) std::this_thread::yield();
        }
        protect(index, false);
        for (const auto& scanned : scans) {
            const auto flipped = scanned.load(std::memory_order_acquire);
            while (scanned.load(std::memory_order_acquire) < flipped + 2) std::this_thread::yield();
        }
        stop = true;
        for (auto& scanner : scanners) scanner.join();
        Require(GuestMemory::CommittedRanges(base, bytes, true) == Ranges{{base, base + index * page}, {base + (index + 1) * page, base + bytes}}, "a page flipped in a marked block while other threads ran over the block is still reported writable");
        protect(index, true);
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Unmap(guest, bytes, [](const void* pointer, std::size_t length, const void*, bool) { Require(munmap(const_cast<void*>(pointer), length) == 0, "cannot unmap the page block test pages"); });
    }
    Require(!GuestMemory::Accessible(guest, page) && GuestMemory::CommittedRanges(base, bytes).empty(), "unmapped pages of a long run are still accessible");
    GuestArena::GuestArenaRelease_nid_postfix(guest, bytes);
#endif
}
