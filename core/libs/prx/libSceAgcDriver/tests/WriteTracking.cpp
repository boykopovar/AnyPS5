#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#if defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <fcntl.h>
#include <sched.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace AgcDriver::GuestMemory;

constexpr std::size_t Block = 65536;
#ifdef _WIN32
constexpr wchar_t MetadataCommitMode[] = L"--metadata-commit";
constexpr wchar_t HostHoleMode[] = L"--host-hole";
constexpr wchar_t HostRegionIndexMode[] = L"--host-region-index";
constexpr wchar_t ResidentRemapMode[] = L"--resident-direct-remap";
constexpr wchar_t RewatchImportPagesMode[] = L"--rewatch-import-pages";
constexpr wchar_t RewatchedSharedMode[] = L"--rewatched-direct-shared";
constexpr wchar_t ImportAliasSharedMode[] = L"--import-alias-shared";
constexpr wchar_t SharedGenerationsMode[] = L"--compared-shared-generations";
constexpr wchar_t CpuWritePinMode[] = L"--cpu-write-pin";
constexpr wchar_t FreshViewMode[] = L"--fresh-view";
constexpr wchar_t OwnStoreImagesMode[] = L"--own-store-images";
#endif

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

#ifdef _WIN32
bool CheckMetadataCommit() {
    std::uintptr_t arena = 0;
    std::size_t bytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arena, &bytes);
    if (bytes == 0 || !GuestArena::GuestArenaWriteWatched_nid_postfix()) return false;
    PROCESS_MEMORY_COUNTERS_EX before{};
    PROCESS_MEMORY_COUNTERS_EX after{};
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&before), sizeof(before)), "cannot measure private commit before tracking");
    Require(WriteWatched(), "the arena is not write watched");
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&after), sizeof(after)), "cannot measure private commit after tracking");
    const auto committed = after.PrivateUsage > before.PrivateUsage ? after.PrivateUsage - before.PrivateUsage : 0;
    std::cout << "write-tracker initialization: " << committed / 1024 << " KiB private commit for " << (bytes >> 30u) << " GiB guest arena\n";
    Require(committed < (64u << 20u), "write tracking committed dense generation tables for untouched guest ranges");
    const auto generation = TrackerGeneration();
    for (std::uint64_t offset = 0; offset + Block <= bytes; offset += std::uint64_t{1} << 32u) {
        const bool host = GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(arena + offset, Block);
        Require(NewestStamp(arena + offset, Block) == 0, "an untouched leaf has a write stamp");
        Require(UnchangedSince(arena + offset, Block, generation) != host, host ? "an arena host region reads as unchanged" : "an untouched leaf reads as changed");
    }
    PROCESS_MEMORY_COUNTERS_EX queried{};
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&queried), sizeof(queried)), "cannot measure private commit after empty-range queries");
    Require(queried.PrivateUsage < after.PrivateUsage + (4u << 20u), "queries allocated untouched tracking leaves");
    return true;
}

void CheckSparseLeafBoundaries() {
    constexpr std::uintptr_t LeafBytes = std::uintptr_t{1} << 32;
    std::uintptr_t arena = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arena, &arenaBytes);
    const auto boundary = arena + (arenaBytes / (2 * LeafBytes)) * LeafBytes;
    constexpr std::size_t bytes = 4 * Block;
    void* memory = GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(boundary - Block, bytes, Block);
    struct Release {
        void* memory;
        ~Release() {
            GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
        }
    } release{memory};
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    Require(base == boundary - Block, "the sparse tracking fixture did not straddle its 4 GiB leaf boundary");
    GuestArena::GuestArenaCommit_nid_postfix(memory, bytes, PAGE_READWRITE, bytes);
    std::memset(memory, 0x11, bytes);
    BumpCollectEpoch();
    const auto collected = CollectWrites(base, bytes);
    Require(collected != 0, "the cross-leaf range was not collected");
    MarkWritten(boundary, 4);
    Require(UnchangedSince(base, Block, collected) && !UnchangedSince(base, bytes, collected), "a driver store across a leaf boundary did not stamp exactly its block");
    Require(UnchangedSinceCollected(boundary, Block, collected), "the cross-leaf driver store became a CPU store");
    static_cast<volatile std::uint8_t*>(memory)[0] = 0x22;
    CollectWritesUncached(base, bytes);
    Require(!UnchangedSinceCollected(base, Block, collected), "a CPU store before the leaf boundary was missed");
    Require(UnchangedSinceCollected(boundary, 3 * Block, collected), "the CPU store stamped the other leaf");
    Unwatch(base, bytes);
    const auto hint = UntrackedHint(base, bytes);
    Require(hint != 0, "the cross-leaf untracked range has no hint");
    static_cast<volatile std::uint8_t*>(memory)[0] = 0x33;
    static_cast<volatile std::uint8_t*>(memory)[3 * Block] = 0x44;
    BumpCollectEpoch();
    const auto changed = UntrackedHint(base, bytes);
    Require(changed > hint, "cross-leaf CPU stores did not change their untracked hint");
    Require(UntrackedHint(base, Block) == changed && UntrackedHint(base + 3 * Block, Block) == changed, "a cross-leaf hint store was missed");
    Require(UntrackedHint(boundary, 2 * Block) == hint, "hint stores changed untouched blocks in the other leaf");
}
#endif

void* AllocateWatched(std::size_t bytes, bool crossLeaf = false) {
#ifdef _WIN32
    static_cast<void>(crossLeaf);
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    const std::size_t alignment = crossLeaf ? std::size_t{1} << 32 : Block;
    const auto prefix = crossLeaf ? Block : 0;
    void* raw = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) throw std::runtime_error("cannot map the watched block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = ((begin + prefix + alignment - 1) & ~static_cast<std::uintptr_t>(alignment - 1)) - prefix;
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    Require(Watched(reinterpret_cast<std::uint64_t>(block), bytes), "the test block is not watched");
    return block;
}

void CheckSharedBlock() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto boundary = base + 2 * Block - 0xb800;
    const auto firstBegin = base;
    const auto secondEnd = base + 3 * Block;
    const auto sharedFirst = boundary - (base + Block);
    const auto sharedSecond = base + 2 * Block - boundary;
    std::memset(memory, 0x11, 3 * Block);

    const auto synced = CollectWrites(base, 3 * Block);
    Require(synced != 0, "the test block is not collected");

    Require(MarkWritten(firstBegin, static_cast<std::size_t>(boundary - firstBegin)) != 0, "a driver store into watched memory is not stamped");
    std::array<std::uint64_t, 2> generations{synced, synced};
    std::array<std::uint8_t, 2> changed{};
    Require(ChangedBlocks(base + Block, 2 * Block, generations, changed) && changed[0] == BlockWritten && changed[1] == BlockUnchanged, "the shared block does not read as written");
    Require(!StoredOver(boundary, static_cast<std::size_t>(sharedSecond), synced), "a store of the neighbour's bytes counts for the second surface's part of the shared block");
    Require(StoredOver(base + Block, static_cast<std::size_t>(sharedFirst), synced), "the first surface's own store is not seen over its part of the shared block");
    Require(!StoredOver(boundary, static_cast<std::size_t>(secondEnd - boundary), synced), "the second surface reads as stored over");

    const auto touched = MarkWritten(boundary + 0x100, 4);
    Require(StoredOver(boundary, static_cast<std::size_t>(sharedSecond), synced), "a store over the second surface's bytes is not seen");
    Require(!StoredOver(boundary, static_cast<std::size_t>(sharedSecond), touched), "a store older than the generation is seen");

    const auto whole = TrackerGeneration();
    MarkWritten(base + Block, Block);
    Require(StoredOver(boundary, static_cast<std::size_t>(sharedSecond), whole), "a store over the whole block is not seen");
    const auto afterWhole = TrackerGeneration();
    MarkWritten(base + Block, static_cast<std::size_t>(sharedFirst));
    Require(!StoredOver(boundary, static_cast<std::size_t>(sharedSecond), afterWhole), "a partial store after a whole-block store is taken for the whole block");

    const auto many = TrackerGeneration();
    for (int store = 0; store < 6; ++store) MarkWritten(base + Block + static_cast<std::uint64_t>(store) * 64, 4);
    Require(StoredOver(boundary, static_cast<std::size_t>(sharedSecond), many), "forgotten driver stores are taken as missing the range");

    const auto beforeCpu = CollectWrites(base, 3 * Block);
    static_cast<volatile std::uint8_t*>(memory)[Block + 8] = 0x22;
    CollectWritesUncached(base, 3 * Block);
    Require(!StoredOver(boundary, static_cast<std::size_t>(sharedSecond), beforeCpu), "a CPU store outside the shared range counts for it");

    std::array<std::uint8_t, 64> unwatched{};
    const auto outside = reinterpret_cast<std::uint64_t>(unwatched.data());
    if (!Watched(outside, unwatched.size())) Require(StoredOver(outside, unwatched.size(), TrackerGeneration()), "an unwatched range reads as not stored over");
}

void CheckDriverStoredOver() {
    void* memory = AllocateWatched(2 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 2 * Block);
    const auto synced = CollectWrites(base, 2 * Block);
    Require(synced != 0, "the driver-store fixture is not collected");
    Require(!DriverStoredOver(base + 0x100, 8, synced), "a range nothing stored over reads as stored over by the driver");
    const auto stamped = MarkWritten(base + 0x100, 8);
    Require(DriverStoredOver(base + 0x100, 8, synced), "a driver store over the range is not seen");
    Require(!DriverStoredOver(base + 0x200, 8, synced), "a driver store beside the range counts for it");
    Require(!DriverStoredOver(base + 0x100, 8, stamped), "a driver store older than the generation is seen");
    const auto beforeCpu = CollectWrites(base, 2 * Block);
    static_cast<volatile std::uint8_t*>(memory)[0x300] = 0x22;
    CollectWritesUncached(base, 2 * Block);
    Require(StoredOver(base + 0x300, 8, beforeCpu), "a collected CPU store is not seen as stored over");
    Require(!DriverStoredOver(base + 0x300, 8, beforeCpu), "a collected CPU store counts as a driver store");
    Require(DriverStoredOver(base + 0x100, 8, 0), "a zero generation reads as not stored over by the driver");
    std::array<std::uint8_t, 64> unwatched{};
    const auto outside = reinterpret_cast<std::uint64_t>(unwatched.data());
    if (!Watched(outside, unwatched.size())) Require(DriverStoredOver(outside, unwatched.size(), TrackerGeneration()), "a range outside the write watch reads as not stored over by the driver");
}

void CheckStoredOverUsesPageEvidence() {
    constexpr std::size_t Page = 4096;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(2 * Block));
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 2 * Block);
    const auto before = CollectWritesUncached(base, 2 * Block);
    Require(before != 0, "the stored-over page fixture was not collected");

    static_cast<volatile std::uint8_t*>(memory)[0] = 0x22;
    const auto after = CollectWritesUncached(base, Block);
    Require(after > before, "the page-local CPU write was not collected");
    Require(StoredOver(base, Page, before), "a collected CPU write on a page was not reported as stored over");
    Require(!StoredOver(base + Page, Page, before), "a page-local CPU write made an untouched page in the same block count as stored over");
}

#ifdef _WIN32
std::atomic<int> storeWalks{0};
std::atomic<std::uint8_t*> storeWalkWrite{nullptr};

void WriteInSecondWalk(int point) {
    if (point == 1 && storeWalks.fetch_add(1) == 1) *storeWalkWrite.load() = 0x7e;
}

void CheckStoredOverSeesWriteBesideDriverStore() {
    constexpr std::size_t Page = 4096;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(Block));
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Block);
    const auto before = CollectWrites(base, Block);
    Require(before != 0, "the stored-over beside-store fixture was not collected");

    const std::vector<std::byte> original(3 * Page, std::byte{0x11});
    auto current = original;
    current[0x10] = std::byte{0x5a};
    storeWalks = 0;
    storeWalkWrite = memory + 2 * Page + 0x20;
    struct ResetHook {
        ~ResetHook() { SetObservationHookForTest(nullptr); }
    } reset;
    SetObservationHookForTest(&WriteInSecondWalk);
    WriteChanged(base, current, original);
    SetObservationHookForTest(nullptr);
    Require(storeWalks.load() == 2 && memory[2 * Page + 0x20] == 0x7e && memory[0x10] == 0x5a, "the write-back and the write during it did not both happen");

    Require(StoredOver(base, Page, before), "a driver store was not reported as stored over");
    Require(StoredOver(base + 2 * Page, Page, before), "a CPU write made during a driver store, in a page the store did not change, was not reported as stored over");
    Require(!UnchangedSince(base + 2 * Page, Page, before), "a CPU write made during a driver store, in a page the store did not change, reads as unchanged");
    Require(!UnchangedSinceLastCollect(base + 2 * Page, Page, before), "a CPU write made during a driver store, in a page the store did not change, reads as unchanged since the last collect");
    Require(!StoredOver(base + Page, Page, before), "a page neither the store nor the write touched was reported as stored over");
}
#endif

void CheckRepeatedNeighbourStores() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto boundary = base + 2 * Block - 0x9000;
    const auto sharedFirst = boundary - (base + Block);
    const auto neighbourBytes = static_cast<std::size_t>(base + 3 * Block - boundary);
    std::memset(memory, 0x11, 3 * Block);

    const auto synced = CollectWrites(base, 3 * Block);
    Require(synced != 0, "the test block is not collected");
    for (int store = 0; store < 6; ++store) MarkWritten(boundary, neighbourBytes);
    Require(!StoredOver(base + Block, static_cast<std::size_t>(sharedFirst), synced), "repeated stores of the neighbour's bytes count for the first surface's part of the shared block");
    Require(StoredAllSince_nid_no_patch(boundary, neighbourBytes, synced), "repeated stores of the neighbour's bytes forget that they covered them");

    const auto pieces = TrackerGeneration();
    for (int store = 0; store < 3; ++store) MarkWritten(boundary + static_cast<std::uint64_t>(store) * 0x100, 4);
    MarkWritten(boundary, 0x400);
    Require(StoredOver(boundary + 0x200, 4, pieces) && !StoredOver(boundary + 0x400, 4, pieces), "a store over earlier pieces of the block answers for other bytes than its own");
    MarkWritten(boundary + 0x800, 4);
    MarkWritten(boundary + 0x900, 4);
    Require(!StoredOver(base + Block, static_cast<std::size_t>(sharedFirst), pieces), "a store over earlier pieces counts for the first surface's part of the shared block");

    void* fresh = AllocateWatched(2 * Block);
    const auto freshBase = reinterpret_cast<std::uint64_t>(fresh);
    std::memset(fresh, 0x11, 2 * Block);
    const auto freshSynced = CollectWrites(freshBase, 2 * Block);
    const auto neighbour = freshBase + Block - 0x9000;
    MarkWritten(neighbour, 0x100);
    const auto secondStored = MarkWritten(neighbour + 0x1000, 0x100);
    const auto thirdStored = MarkWritten(neighbour + 0x2000, 0x100);
    MarkWritten(neighbour + 0x3000, 0x100);
    const auto settled = TrackerGeneration();
    MarkWritten(neighbour, 0x100);
    MarkWritten(neighbour, 0x100);
    MarkWritten(neighbour + 0x5000, 0x100);
    Require(!StoredOver(freshBase, static_cast<std::size_t>(neighbour - freshBase), secondStored), "a full exact ring evicted a newer piece instead of its oldest");
    Require(StoredOver(freshBase, static_cast<std::size_t>(neighbour - freshBase), freshSynced), "a forgotten store is not taken as a store over the rest of the block");

    const auto partial = TrackerGeneration();
    MarkWritten(neighbour + 0x5080, 0x100);
    Require(StoredOver(neighbour + 0x5000, 0x10, settled) && StoredOver(neighbour + 0x5100, 0x10, partial), "a store that overlaps an earlier piece without containing it replaces it");
    Require(!StoredOver(freshBase, static_cast<std::size_t>(neighbour - freshBase), thirdStored), "a store that overlaps without containing evicted a newer piece instead of the oldest");
}

void CheckStoredAllSince() {
    constexpr std::size_t bytes = 4 * Block;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(bytes));
    struct Cleanup {
        void* memory;
        ~Cleanup() {
#ifdef _WIN32
            GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
#else
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, bytes);
            munmap(memory, bytes);
#endif
        }
    } cleanup{memory};
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, bytes);
    auto before = CollectWritesUncached(base, bytes);
    Require(before != 0, "the complete-store block is not collected");
    Require(!StoredAllSince_nid_no_patch(base, 64, before), "a range with no driver store has complete coverage");

    MarkWritten(base + Block, Block);
    Require(StoredAllSince_nid_no_patch(base + Block, Block, before), "the first whole-block driver store has no complete coverage");
    Require(StoredAllSince_nid_no_patch(base + Block + 1, Block - 2, before), "a whole-block store lost its interior coverage");
    const auto whole = TrackerGeneration();
    Require(!StoredAllSince_nid_no_patch(base + Block, Block, whole), "a whole-block store at the baseline is taken as newer");

    before = TrackerGeneration();
    static_cast<volatile std::uint8_t*>(memory)[2 * Block + 7] = 0x22;
    CollectWritesUncached(base + 2 * Block, Block);
    Require(!StoredAllSince_nid_no_patch(base + 2 * Block, Block, before), "CPU-only stores prove complete driver coverage");

    before = TrackerGeneration();
    const std::array<std::byte, 4> dword{};
    Write(base + 16, dword);
    Require(StoredAllSince_nid_no_patch(base + 16, dword.size(), before), "a tracked dword store is absent from its exact range");
    Require(!StoredAllSince_nid_no_patch(base, 64, before), "one dword store proves complete surface coverage");
    Require(!StoredAllSince_nid_no_patch(base + 15, 5, before) && !StoredAllSince_nid_no_patch(base + 16, 5, before), "a dword store covers an unstored boundary byte");
    const auto dwordStored = TrackerGeneration();
    Require(!StoredAllSince_nid_no_patch(base + 16, dword.size(), dwordStored), "a dword store at the baseline is taken as newer");
    MarkWritten(base, 64);
    Require(StoredAllSince_nid_no_patch(base, 64, before), "a complete non-block-aligned range store is absent");

    before = TrackerGeneration();
    MarkPossiblyWritten(base + 2048, 16);
    Require(StoredOver(base + 2048, 16, before), "a possible driver write did not invalidate its exact range");
    Require(!StoredOver(base + 2064, 16, before), "a possible driver write invalidated an adjacent range");
    Require(!UnchangedSince(base + 2048, 16, before), "a possible driver write left its exact range unchanged");
    Require(UnchangedSince(base + 2064, 16, before), "a possible driver write changed an adjacent range");
    Require(!StoredAllSince_nid_no_patch(base + 2048, 16, before), "a possible driver write proved complete byte coverage");
    for (unsigned repeat = 0; repeat < 6; ++repeat) MarkPossiblyWritten(base + 2048, 16);
    Require(StoredOver(base + 2048, 16, before), "repeated possible writes lost their overlap evidence");
    Require(!StoredOver(base + 2064, 16, before), "repeated possible writes invalidated an adjacent range");
    Require(!StoredAllSince_nid_no_patch(base + 2048, 16, before), "repeated possible writes proved complete byte coverage");

    before = TrackerGeneration();
    constexpr unsigned PossibleIntervals = 8;
    auto beforeNewest = before;
    for (unsigned interval = 0; interval < PossibleIntervals; ++interval) {
        beforeNewest = TrackerGeneration();
        MarkPossiblyWritten(base + 4096 + static_cast<std::uint64_t>(interval) * 32, 16);
    }
    Require(StoredOver(base + 4096, 16, before), "an evicted possible-write interval was forgotten instead of marking its block");
    Require(StoredOver(base + 4096 + 16, 16, before), "an evicted possible write did not mark the rest of its block");
    Require(StoredOver(base + 4096 + (PossibleIntervals - 1) * 32, 16, beforeNewest), "the newest possible-write interval was evicted");
    const auto beforeRecord = TrackerGeneration();
    MarkPossiblyWritten(base + 4096, 16);
    Require(StoredOver(base + 4096, 16, beforeRecord), "a possible-write interval was not retained after being re-recorded");
    Require(!StoredAllSince_nid_no_patch(base + 4096, 16, before), "possible-write eviction or re-recording proved complete byte coverage");

    before = TrackerGeneration();
    MarkWritten(base + 2560, 16);
    MarkPossiblyWritten(base, Block);
    Require(StoredAllSince_nid_no_patch(base + 2560, 16, before), "a possible whole-block range erased an exact partial-store proof");
    Require(!StoredAllSince_nid_no_patch(base, Block, before), "a possible whole-block range proved complete block coverage");

    before = TrackerGeneration();
    MarkWritten(base + 512, 16);
    MarkWritten(base + 544, 16);
    Require(!StoredAllSince_nid_no_patch(base + 512, 48, before), "split driver stores prove coverage across a hole");
    MarkWritten(base + 528, 16);
    Require(StoredAllSince_nid_no_patch(base + 512, 48, before), "out-of-order split driver stores did not form complete coverage");
    Require(!StoredAllSince_nid_no_patch(base + 512, 49, before), "split coverage includes an unstored final byte");

    before = TrackerGeneration();
    MarkWritten(base + 1024 + 8, 24);
    MarkWritten(base + 1024, 16);
    Require(StoredAllSince_nid_no_patch(base + 1024, 32, before), "overlapping driver intervals did not form complete coverage");

    before = TrackerGeneration();
    MarkWritten(base + Block - 4, 8);
    Require(StoredAllSince_nid_no_patch(base + Block - 4, 8, before), "a tracked store across a block boundary lost coverage");
    Require(!StoredAllSince_nid_no_patch(base + Block - 5, 9, before) && !StoredAllSince_nid_no_patch(base + Block - 4, 9, before), "a boundary store covers an unstored adjacent byte");

    before = TrackerGeneration();
    for (unsigned piece = 0; piece < 6; ++piece) MarkWritten(base + static_cast<std::uint64_t>(piece) * 64, 4);
    Require(!StoredAllSince_nid_no_patch(base, 4, before), "dropped driver evidence proves complete coverage");
    MarkWritten(base, Block);
    Require(StoredAllSince_nid_no_patch(base, Block, before), "a new whole-block store did not replace dropped evidence");

    before = TrackerGeneration();
    MarkWritten(base, 3 * Block);
    Require(StoredAllSince_nid_no_patch(base, 3 * Block, before), "complete multi-block stores lost coverage");
    Require(StoredAllSince_nid_no_patch(base + 1, 3 * Block - 2, before) && StoredAllSince_nid_no_patch(base + 3 * Block - 1, 1, before), "complete multi-block stores lost edge bytes");
    const auto complete = TrackerGeneration();
    Require(!StoredAllSince_nid_no_patch(base, 3 * Block, complete), "stores older than the baseline prove complete coverage");

    before = TrackerGeneration();
    MarkWritten(base + 2 * Block, Block);
    const auto driverStored = TrackerGeneration();
    static_cast<volatile std::uint8_t*>(memory)[2 * Block + 7] = 0x33;
    CollectWritesUncached(base + 2 * Block, Block);
    Require(StoredAllSince_nid_no_patch(base + 2 * Block, Block, before), "a later CPU store erased the proof that the driver stored every byte");
    Require(!UnchangedSinceCollected(base + 2 * Block, Block, driverStored), "the separate CPU-write check missed a store after complete driver coverage");

    Require(!StoredAllSince_nid_no_patch(base, 0, before) && !StoredAllSince_nid_no_patch(base, 1, 0), "empty or unknown-baseline complete coverage is accepted");
    Require(!StoredAllSince_nid_no_patch(std::numeric_limits<std::uint64_t>::max(), 2, before), "overflowing complete coverage is accepted");
    Unwatch(base + 3 * Block, Block);
    Require(MarkWritten(base + 3 * Block, Block) == 0, "an unwatched whole store acquired trusted driver coverage");
    Require(!StoredAllSince_nid_no_patch(base + 3 * Block, Block, before), "unwatched stores prove complete coverage");
    Require(!StoredAllSince_nid_no_patch(base + 3 * Block - 1, 2, before), "a range entering unwatched memory has complete coverage");
    const auto unwatched = base + 3 * Block;
    const std::vector<std::byte> original(Block, std::byte{0x11});
    auto current = original;
    current.front() = std::byte{0x22};
    current.back() = std::byte{0x33};
    before = TrackerGeneration();
    WriteChanged(unwatched, current, original);
    Require(!OverwrittenAllSince_nid_no_patch(unwatched, Block, before), "split changed stores prove coverage across an unwritten interior");
    Require(OverwrittenAllSince_nid_no_patch(unwatched, 1, before) && OverwrittenAllSince_nid_no_patch(unwatched + Block - 1, 1, before), "split changed stores lost their exact endpoint coverage");
    Require(!OverwrittenAllSince_nid_no_patch(unwatched + 1, Block - 2, before), "changed stores overwrite their unchanged interior");
    StoreOwnBytes(unwatched + 1, std::span<const std::byte>(current).subspan(1, Block - 2));
    Require(OverwrittenAllSince_nid_no_patch(unwatched, Block, before), "exact stores did not complete the unwatched block coverage");
    std::array<std::uint8_t, 16> outside{};
    const auto outsideAddress = reinterpret_cast<std::uint64_t>(outside.data());
    if (!Watched(outsideAddress, outside.size())) {
        MarkWritten(outsideAddress, outside.size());
        Require(!StoredAllSince_nid_no_patch(outsideAddress, outside.size(), before), "an outside untracked range has complete coverage");
    }
}

void CheckScatteredChangedStores() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto second = base + Block;
    const std::vector<std::byte> original(3 * Block, std::byte{0x11});
    std::memcpy(memory, original.data(), original.size());
    CollectWritesUncached(base, 3 * Block);
    auto current = original;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> expected;
    const auto change = [&](std::size_t begin, std::size_t end) {
        std::fill(current.begin() + static_cast<std::ptrdiff_t>(begin), current.begin() + static_cast<std::ptrdiff_t>(end), std::byte{0x22});
        expected.emplace_back(base + begin, base + end);
    };
    for (std::size_t offset = 1; offset + 8 < Block; offset += 3) change(offset, offset + 1);
    change(Block - 2, Block + 2);
    change(Block + 40, Block + 48);
    change(Block + 100, Block + 101);
    change(2 * Block - 8, 2 * Block - 4);
    const auto check = [&](const std::string& path, std::uint64_t before) {
        Require(std::memcmp(memory, current.data(), current.size()) == 0, path + " did not store exactly the changed bytes");
        Require(!StoredAllSince_nid_no_patch(base, Block, before) && !StoredAllSince_nid_no_patch(base + 100, 3, before), path + " proves coverage of bytes between scattered runs");
        Require(DriverStoredOver(base, Block, before) && !UnchangedSince(base, Block, before), path + " lost the scattered stores of a block");
        Require(StoredAllSince_nid_no_patch(second, 2, before) && StoredAllSince_nid_no_patch(second + 40, 8, before) && StoredAllSince_nid_no_patch(second + 100, 1, before) && StoredAllSince_nid_no_patch(second + Block - 8, 4, before), path + " lost the exact coverage of a block with four runs");
        Require(!StoredAllSince_nid_no_patch(second, 3, before) && !StoredAllSince_nid_no_patch(second + 100, 2, before) && !StoredAllSince_nid_no_patch(second + Block - 9, 5, before), path + " proves coverage of an unchanged byte beside a run");
        Require(!DriverStoredOver(second + 200, 64, before) && !DriverStoredOver(second + Block, Block, before) && UnchangedSince(second + Block, Block, before), path + " marks bytes it did not store");
    };
    auto before = TrackerGeneration();
    WriteChanged(base, current, original);
    check("a changed store", before);

    StoreOwnBytes(base, std::span<const std::byte>(original));
    before = TrackerGeneration();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
    WriteChanged(base, current, original, stored);
    check("a changed store that reports its runs", before);
    Require(stored == expected, "the reported runs are not the changed bytes");

    before = TrackerGeneration();
    StoreOwnBytes(base, std::span<const std::byte>(current).first(Block));
    Require(StoredAllSince_nid_no_patch(base, Block, before), "a whole store after scattered runs does not cover its block");
}

void CheckSharedBlockProofs() {
    constexpr std::size_t page = 4096;
    void* memory = AllocateWatched(2 * Block);
    auto* guest = static_cast<volatile std::uint8_t*>(memory);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto range = base + Block + 8 * page;
    constexpr std::size_t rangeBytes = 4 * page;
    std::memset(memory, 0x11, 2 * Block);
    const auto synced = CollectWrites(base, 2 * Block);
    Require(synced != 0, "the proof blocks are not collected");

    Require(MarkWritten(base + Block, 64) != 0, "a driver store into watched memory is not stamped");
    guest[Block + 2 * page + 5] = 0x22;
    CollectWritesUncached(base, 2 * Block);
    Require(UnchangedSince(range, rangeBytes, synced), "stores beside the range in its 64 KiB block count for it");
    const std::array<UnchangedQuery, 2> beside{{{range, rangeBytes, synced}, {base + Block + 4 * page, page, synced}}};
    Require(UnchangedSinceAll(beside), "a batch over ranges beside the stores reads as changed");

    const auto beforeCpu = TrackerGeneration();
    guest[Block + 9 * page + 5] = 0x33;
    CollectWritesUncached(base, 2 * Block);
    Require(!UnchangedSince(range, rangeBytes, beforeCpu), "a CPU store inside the range is not seen");
    const std::array<UnchangedQuery, 2> mixed{{{base + Block + 4 * page, page, beforeCpu}, {range, rangeBytes, beforeCpu}}};
    Require(!UnchangedSinceAll(mixed), "a batch with a range written by the CPU reads as unchanged");

    const auto beforeDriver = TrackerGeneration();
    MarkWritten(range + 100, 4);
    Require(!UnchangedSince(range, rangeBytes, beforeDriver), "a driver store inside the range is not seen");

    const auto beforeWhole = TrackerGeneration();
    MarkWritten(base + Block, Block);
    Require(!UnchangedSince(range, rangeBytes, beforeWhole), "a store over the whole block is not seen");

    const auto beforeOwn = TrackerGeneration();
    const auto stored = base + Block + 12 * page + 0x100;
    StoreOwnBytes(stored, 64, [&] {
        std::memset(reinterpret_cast<void*>(stored), 0x55, 64);
        guest[Block + 12 * page + 0x800] = 0x66;
    });
    Require(!UnchangedSince(base + Block + 12 * page + 0x800, 16, beforeOwn), "a guest store beside a driver store in its page during the store is not seen");
    Require(UnchangedSince(base + Block + 4 * page, page, beforeOwn), "a driver store counts for another page of its block");

    const auto beforeNoRecord = TrackerGeneration();
    guest[2 * page + 5] = 0x44;
    CollectWritesUncached(base, 2 * Block);
    Require(UnchangedSince(base + 8 * page, page, beforeNoRecord), "a CPU store beside the range in a block without driver stores counts for it");

    const auto beforeFirstWhole = TrackerGeneration();
    MarkWritten(base, Block);
    Require(!UnchangedSince(base + 8 * page, page, beforeFirstWhole), "a whole-block store in a block without earlier driver stores is not seen");
    MarkWritten(base, 64);
    Require(!UnchangedSince(base + 8 * page, page, beforeFirstWhole), "a partial store after a whole-block store hides it");

    const auto beforeSpan = TrackerGeneration();
    const std::vector<std::byte> span(6 * page, std::byte{0x77});
    Write(base + 2 * page, span);
    Require(!UnchangedSince(base + 4 * page, page, beforeSpan), "a store over several pages of a block is not seen");
    Require(UnchangedSince(base + 12 * page, page, beforeSpan), "a store over several pages of a block counts for the rest of it");

    const auto beforeExact = TrackerGeneration();
    const std::vector<std::byte> nearlyWhole(Block - 512, std::byte{0x5a});
    Write(base + Block + 256, nearlyWhole);
    Require(StoredAllSince_nid_no_patch(base + Block + 256, nearlyWhole.size(), beforeExact), "an own store lost its exact coverage");
    Require(!StoredAllSince_nid_no_patch(base + Block, Block, beforeExact), "the dirty pages of an own store prove its whole block stored");
    Require(!StoredAllSince_nid_no_patch(base + Block, 256, beforeExact), "the dirty first page of an own store proves the bytes before the store stored");

    const auto beforeClear = TrackerGeneration();
    MarkWritten(base + Block + 0x100, 64);
    const std::array<std::byte, 64> label{};
    for (const std::uint64_t at : {4u, 6u, 10u}) Write(base + Block + at * page + 0x200, label);
    Require(StoredAllSince_nid_no_patch(base + Block + 0x100, 64, beforeClear), "own stores elsewhere in the block forget a driver store's complete coverage");

    const auto beforeNeighbour = TrackerGeneration();
    Write(base + Block + 14 * page + 0x100, label);
    Require(!StoredOver(base + Block + 14 * page + 0x800, 16, beforeNeighbour), "a neighbour in the page of an own store reads as stored over");
    Require(!UnchangedSince(base + Block + 14 * page + 0x800, 16, beforeNeighbour), "a range in the page an own store dirtied reads as unchanged");
}

void CheckRepeatedPossibleStores() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto boundary = base + 2 * Block - 0x9000;
    std::memset(memory, 0x11, 3 * Block);

    const auto synced = CollectWrites(base, 3 * Block);
    Require(synced != 0, "the test block is not collected");

    const auto exact = TrackerGeneration();
    MarkWritten(base + Block, 0x100);
    for (std::uint64_t store = 0; store < 5; ++store) MarkPossiblyWritten(boundary + store * 0x1000, 0x100);
    Require(StoredAllSince_nid_no_patch(base + Block, 0x100, exact), "possible writes beyond the ring forgot an exact store's coverage");

    void* fresh = AllocateWatched(2 * Block);
    const auto freshBase = reinterpret_cast<std::uint64_t>(fresh);
    std::memset(fresh, 0x11, 2 * Block);
    const auto freshSynced = CollectWrites(freshBase, 2 * Block);
    const auto neighbour = freshBase + Block - 0x9000;
    MarkPossiblyWritten(neighbour, 0x100);
    const auto secondStored = MarkPossiblyWritten(neighbour + 0x1000, 0x100);
    const auto thirdStored = MarkPossiblyWritten(neighbour + 0x2000, 0x100);
    MarkPossiblyWritten(neighbour + 0x3000, 0x100);
    const auto settled = TrackerGeneration();
    MarkPossiblyWritten(neighbour, 0x100);
    MarkPossiblyWritten(neighbour, 0x100);
    MarkPossiblyWritten(neighbour + 0x5000, 0x100);
    Require(!StoredOver(freshBase, static_cast<std::size_t>(neighbour - freshBase), secondStored), "a full possible ring evicted a newer piece instead of its oldest");
    Require(StoredOver(freshBase, static_cast<std::size_t>(neighbour - freshBase), freshSynced), "an evicted possible write is not taken as a store over the rest of the block");

    const auto partial = TrackerGeneration();
    MarkPossiblyWritten(neighbour + 0x5080, 0x100);
    Require(StoredOver(neighbour + 0x5000, 0x10, settled) && StoredOver(neighbour + 0x5100, 0x10, partial), "a possible write that overlaps an earlier piece without containing it replaced it");
    Require(!StoredOver(freshBase, static_cast<std::size_t>(neighbour - freshBase), thirdStored), "a possible write that overlaps without containing evicted a newer piece instead of the oldest");
}

void CheckOwnStore() {
    void* memory = AllocateWatched(2 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto second = base + Block;
    std::memset(memory, 0x11, 2 * Block);
    const auto synced = CollectWrites(base, 2 * Block);
    Require(synced != 0, "the own-store block is not collected");

    std::array<std::byte, 8192> bytes{};
    bytes.fill(std::byte{0x44});
    Write(second, bytes);
    const auto stored = TrackerGeneration();
    Require(!UnchangedSince(second, bytes.size(), synced), "the driver store is not stamped");
    CollectWritesUncached(base, 2 * Block);
    Require(UnchangedSince(second, Block, stored), "a walk after a driver store reports the store again as a newer write");
    Require(UnchangedSinceCollected(second, bytes.size(), synced), "the driver store's own page faults are stamped as a CPU write");

    static_cast<volatile std::uint8_t*>(memory)[Block + 3 * 4096 + 8] = 0x22;
    const std::array<std::byte, 64> label{};
    Write(second + 3 * 4096 + 64, label);
    Require(!UnchangedSinceCollected(second + 3 * 4096, 4096, stored), "a CPU write before a driver store in its page is not stamped as one");

    const auto beforeCpu = TrackerGeneration();
    static_cast<volatile std::uint8_t*>(memory)[16] = 0x33;
    CollectWritesUncached(base, 2 * Block);
    Require(!UnchangedSince(base, 64, beforeCpu), "a CPU write after the driver store is not seen");
}

#ifndef _WIN32
std::atomic<int> sameValuePhase{0};
std::thread sameValueThread;

#if defined(__linux__)
bool WriteThroughProcMem(std::uintptr_t address, const void* source, std::size_t bytes) {
    const int fd = ::open("/proc/self/mem", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const auto written = ::pwrite(fd, source, bytes, static_cast<off_t>(address));
    ::close(fd);
    return written == static_cast<ssize_t>(bytes);
}
#endif

void StoreSameValueDuringCommit(std::uint64_t address, std::size_t) {
    if (sameValuePhase.exchange(1) != 0) return;
    const auto value = *reinterpret_cast<const std::uint8_t*>(address);
    sameValueThread = std::thread([address, value] {
        sameValuePhase.store(2, std::memory_order_release);
        *reinterpret_cast<volatile std::uint8_t*>(address) = value;
        sameValuePhase.store(3, std::memory_order_release);
    });
    while (sameValuePhase.load(std::memory_order_acquire) != 2) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void CheckWriteChangedIfHeldSameValue() {
    void* memory = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Block);
    const auto synced = CollectWrites(base, Block);
    Require(synced != 0, "the same-value publication block is not collected");
    std::array<std::byte, 8> original, current;
    original.fill(std::byte{0x11});
    current.fill(std::byte{0x22});
    sameValuePhase.store(0);
#if defined(__linux__)
    GuestArena::GuestArenaSetSharedBackingWriter_nid_no_patch(&WriteThroughProcMem);
#endif
    SetWriteChangedIfHeldHookForTest(&StoreSameValueDuringCommit);
    const auto lost = WriteChangedIfHeld(base, current, original, synced);
    SetWriteChangedIfHeldHookForTest(nullptr);
#if defined(__linux__)
    GuestArena::GuestArenaSetSharedBackingWriter_nid_no_patch(nullptr);
    Require(lost == 0, "the guarded publication reported a lost write for an aliasable range");
#endif
    sameValueThread.join();
    Require(sameValuePhase.load() == 3, "the same-value guest store did not finish");
    Require(*reinterpret_cast<const std::uint8_t*>(memory) == 0x11u, "a guarded publication overwrote a same-value guest store made during its commit");
}

void CheckWriteChangedIfHeldWithoutAliasWriter() {
    void* memory = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Block);
    const auto synced = CollectWrites(base, Block);
    Require(synced != 0, "the no-alias-writer publication block is not collected");
    GuestArena::GuestArenaSetSharedBackingWriter_nid_no_patch(nullptr);
    std::array<std::byte, 8> original, current;
    original.fill(std::byte{0x11});
    current.fill(std::byte{0x22});
    const auto lost = WriteChangedIfHeld(base, current, original, synced);
    Require(lost == 0, "a guarded publication to a watched range without an alias writer was refused");
    Require(std::equal(current.begin(), current.end(), reinterpret_cast<const std::byte*>(memory)), "a guarded publication to a watched range without an alias writer did not store the new bytes");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Block);
    Require(::munmap(memory, Block) == 0, "cannot release the no-alias-writer publication block");
}
#if defined(__linux__)
void CheckPublicationKeepsPageProtection() {
    constexpr std::size_t Page = 4096;
    constexpr std::size_t Pages = 3;
    void* memory = AllocateWatched(Pages * Page);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Pages * Page);
    Require(CollectWrites(base, Pages * Page) != 0, "the protected publication block is not collected");
    auto* const readOnly = reinterpret_cast<void*>(base + Page);
    auto* const executable = reinterpret_cast<void*>(base + 2 * Page);
    Require(::mprotect(readOnly, Page, PROT_READ) == 0, "cannot make a watched page read-only");
    Require(::mprotect(executable, Page, PROT_READ | PROT_WRITE | PROT_EXEC) == 0, "cannot make a watched page executable");
    const auto generation = GuestWriteWatch::GuestWriteWatchPublicationGeneration_nid_postfix();
    Require(GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, Pages * Page), "cannot begin a publication over pages with different protections");
    GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
    Require(GuestWriteWatch::GuestWriteWatchPublicationGeneration_nid_postfix() > generation, "a completed publication did not change the permission generation");
    const auto readonly = HostMapping::Find(base + Page, "write tracking protection test");
    Require(readonly && readonly->readable && !readonly->writable, "a guarded publication made a read-only page writable");
    const auto executableMapping = HostMapping::Find(base + 2 * Page, "write tracking protection test");
    Require(executableMapping && executableMapping->writable && executableMapping->executable, "a guarded publication lost the execute permission of a page");
    const auto writable = HostMapping::Find(base, "write tracking protection test");
    Require(writable && writable->writable, "a guarded publication left a writable page read-only");
    const auto beforeStore = TrackerGeneration();
    *reinterpret_cast<volatile std::uint8_t*>(memory) = 0x22;
    CollectWritesUncached(base, Page);
    Require(!UnchangedSince(base, Page, beforeStore), "a guarded publication stopped the write watch from seeing a later store");
    Require(::mprotect(readOnly, Page, PROT_READ | PROT_WRITE) == 0, "cannot restore the read-only test page");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Pages * Page);
    Require(::munmap(memory, Pages * Page) == 0, "cannot release the protected publication block");
}

void CheckFaultAfterAnotherPublication() {
    constexpr std::size_t Page = 4096;
    void* memory = AllocateWatched(3 * Page);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 3 * Page);
    Require(CollectWrites(base, 3 * Page) != 0, "the two-publication block is not collected");
    Require(GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, Page), "cannot begin the first publication");
    GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
    Require(GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base + Page, Page), "cannot begin the second publication");
    Require(!GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(base + Page, false), "a non-write fault inside a guarded publication was retried");
    Require(GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(base, true), "a fault from the first publication was not retried after the second started");
    Require(!GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(base + 2 * Page, true), "a writable address outside every publication was retried");
    Require(!GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(base, false), "a non-write fault on a writable page was retried");
    Require(!GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(0x10, true), "an unmapped address was retried as a publication fault");
    GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, 3 * Page);
    Require(::munmap(memory, 3 * Page) == 0, "cannot release the two-publication block");
}

void CheckStoreOutlastsPublications() {
    constexpr std::size_t Page = 4096;
    constexpr auto Held = std::chrono::milliseconds(500);
    constexpr int Publications = 5;
    constexpr int Attempts = 5;
    void* memory = AllocateWatched(Page);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Page);
    Require(CollectWrites(base, Page) != 0, "the block of the consecutive publications is not collected");
    cpu_set_t allowed;
    Require(::sched_getaffinity(0, sizeof(allowed), &allowed) == 0, "cannot read the processors of the publishing thread");
    int processor = 0;
    while (!CPU_ISSET(processor, &allowed)) ++processor;
    cpu_set_t shared;
    CPU_ZERO(&shared);
    CPU_SET(processor, &shared);
    Require(::sched_setaffinity(0, sizeof(shared), &shared) == 0, "cannot put the publishing thread on one processor");
    bool followed = true;
    bool retried = true;
    int passed = 0;
    for (int attempt = 0; attempt < Attempts && followed && retried && passed < Publications; ++attempt) {
        Require(GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, Page), "cannot begin the publication a store waits for");
        std::atomic<int> current{1};
        std::thread store([&] {
            retried = GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(base, true);
            passed = current.load();
        });
        for (int publication = 2; publication <= Publications && followed; ++publication) {
            std::this_thread::sleep_for(Held);
            GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
            followed = GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, Page);
            current.store(publication);
        }
        std::this_thread::sleep_for(Held);
        if (followed) GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
        store.join();
    }
    Require(::sched_setaffinity(0, sizeof(allowed), &allowed) == 0, "cannot restore the processors of the publishing thread");
    Require(followed, "cannot begin a publication right after another");
    Require(retried, "a store was given up as a fault while short publications followed one another");
    Require(passed == Publications, "a store never waited through all of the consecutive publications");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Page);
    Require(::munmap(memory, Page) == 0, "cannot release the block of the consecutive publications");
}

void IgnorePublicationWrite(void*, std::uintptr_t, std::uintptr_t) {}

void CheckPublicationBench() {
    constexpr std::size_t Bytes = 64 * 1024;
    constexpr int Iterations = 10000;
    void* memory = AllocateWatched(Bytes);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Bytes);
    Require(CollectWrites(base, Bytes) != 0, "the publication benchmark block is not collected");
    const auto run = [&](bool collect) {
        const auto started = std::chrono::steady_clock::now();
        for (int iteration = 0; iteration < Iterations; ++iteration) {
            Require(GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, Bytes), "cannot begin a benchmark publication");
            if (collect) GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(base, Bytes, &IgnorePublicationWrite, nullptr);
            GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
        }
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count() / Iterations;
    };
    std::cout << "publication guard: " << run(false) << " ns per 64 KiB part\n";
    std::cout << "publication guard and collect: " << run(true) << " ns per 64 KiB part (" << Iterations << " iterations)\n";

    constexpr int StoreThreads = 4;
    constexpr int ContendedIterations = 2000;
    std::atomic<bool> running{true};
    std::vector<std::thread> threads;
    for (int thread = 0; thread < StoreThreads; ++thread) {
        threads.emplace_back([&, thread] {
            auto* bytes = static_cast<volatile std::uint8_t*>(memory);
            std::size_t offset = static_cast<std::size_t>(thread) * 4096 + static_cast<std::size_t>(thread);
            while (running.load(std::memory_order_acquire)) {
                bytes[offset] = static_cast<std::uint8_t>(offset);
                offset = (offset + 4096) % Bytes;
            }
        });
    }
    const auto contendedStarted = std::chrono::steady_clock::now();
    for (int iteration = 0; iteration < ContendedIterations; ++iteration) {
        Require(GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, Bytes), "cannot begin a contended benchmark publication");
        GuestWriteWatch::GuestWriteWatchEndPublication_nid_no_patch();
    }
    const auto contended = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - contendedStarted).count() / ContendedIterations;
    running.store(false, std::memory_order_release);
    for (auto& thread : threads) thread.join();
    std::cout << "publication guard with " << StoreThreads << " store threads: " << contended << " ns per 64 KiB part (" << ContendedIterations << " iterations)\n";

    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Bytes);
    Require(::munmap(memory, Bytes) == 0, "cannot release the publication benchmark block");
}
#endif
#endif

void CheckGpuWriteNotListed() {
    void* memory = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, Block);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(base, Block, std::numeric_limits<std::uint64_t>::max(), written);
    Require(since != 0 && written.empty(), "the block of the GPU write was not collected");
    Require(MarkWritten(base + 0x100, 4) > since, "the GPU write was not stamped");
    CollectWrittenBlocks(base, Block, since, written);
    Require(written.empty(), "a block only a GPU write stamped was listed as written by the CPU");
}

#if defined(__linux__)
void CheckFailedWalkStoresAreUnproven() {
    constexpr std::size_t bytes = 4 * Block;
    void* memory = AllocateWatched(bytes);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* guest = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, bytes);
    using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    Ranges written, unproven;
    const auto since = CollectWrittenBlocks(base, bytes, std::numeric_limits<std::uint64_t>::max(), written, false, &unproven);
    Require(since != 0 && written.empty() && unproven.empty(), "the blocks before the failed walk were not collected");
    Require(mmap(static_cast<std::uint8_t*>(memory) + 3 * Block, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot replace a watched page");
    guest[0x4123] = 0x6d;
    CollectWrittenBlocks(base, bytes, since, written, false, &unproven);
    Require(written.size() == 1 && written[0].first <= base + 0x4000 && written[0].second >= base + 0x5000 && written[0].second <= base + Block, "a store beside a failed walk was not listed as written, or blocks the walk never reached were");
    Require(unproven == Ranges{{base + Block, base + bytes}}, "the blocks a failed walk never reached were not listed as unproven");
    Require(CpuStoredSince(base, Block, since) && !CpuStoredSince(base + Block, bytes - Block, since), "blocks a failed walk never reached were reported as CPU stores, or the store beside them was not");
    guest[2 * Block + 0x4123] = 0x6d;
    CollectWrittenBlocks(base, bytes, since, written, false, &unproven);
    Require(std::ranges::any_of(written, [&](const auto& range) { return range.first <= base + 2 * Block + 0x4000 && range.second >= base + 2 * Block + 0x5000; }), "a store in a block an earlier walk never reached was not listed as written");
    CollectWrittenBlocks(base, bytes, since, written);
    Require(!written.empty() && written.back().second == base + bytes, "a caller that does not ask for unproven blocks did not get them as written");
}
#endif

void CheckOwnStoreImages() {
    void* memory = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* guest = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, Block);
    guest[0x4123] = 0x6d;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    auto since = CollectWrittenBlocks(base, Block, std::numeric_limits<std::uint64_t>::max(), written);
    Require(since != 0 && written.empty(), "the own-store image block was not collected");
    std::string failures;
    const auto expect = [&](const std::vector<std::pair<std::uint64_t, std::uint64_t>>& expected, const char* message) {
        since = CollectWrittenBlocks(base, Block, since, written);
        if (written != expected) failures += std::string(failures.empty() ? "" : "; ") + message;
    };
    const auto page = [&](std::uint64_t offset) { return std::vector<std::pair<std::uint64_t, std::uint64_t>>{{base + offset, base + offset + 4096}}; };
    StoreOwnBytes(base + 0xc100, 8, [&] { std::atomic_ref(*reinterpret_cast<std::uint64_t*>(base + 0xc100)).fetch_add(1); });
    expect({}, "a driver store made while no capture compares was listed");
    SetOwnStoreCompare(true);
    const std::array<std::byte, 8> eight{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}, std::byte{6}, std::byte{7}, std::byte{8}};
    Write(base + 0x100, eight);
    expect({}, "a Write no other store met in its page was listed as a CPU write");
    StoreOwnBytes(base + 0x1100, std::span<const std::byte>(eight));
    expect({}, "a store of given bytes no other store met in its page was listed as a CPU write");
    AgcDriverStoreGuestLabel_nid_postfix(reinterpret_cast<std::uint64_t*>(base + 0x2100), 7);
    expect({}, "a guest label store no other store met in its page was listed as a CPU write");
    const std::vector<std::byte> original(4096, std::byte{0x11});
    auto current = original;
    current[0x10] = std::byte{0x5a};
    WriteChanged(base + 0x4000, current, original);
    expect({}, "a write-back no other store met in its page was listed as a CPU write");
    guest[0xd020] = 0x33;
    expect(page(0xd000), "a CPU write before a keep-guest write-back was not listed");
    auto kept = original;
    kept[0x20] = std::byte{0x5b};
    kept[0x30] = std::byte{0x5c};
    WriteChangedKeepingGuest(base + 0xd000, kept, original);
    if (guest[0xd020] != 0x33 || guest[0xd030] != 0x5c) failures += std::string(failures.empty() ? "" : "; ") + "the keep-guest write-back did not keep the guest byte and store the other";
    expect({}, "a keep-guest write-back that kept a guest byte was listed as a CPU write");
    StoreOwnBytes(base + 0x5f00, 0x200, [&](std::span<std::byte> image) {
        std::memset(reinterpret_cast<void*>(base + 0x5f00), 0x44, 0x200);
        if (!image.empty()) std::memset(image.data(), 0x44, image.size());
        std::thread([&] { guest[0x5800] = 0x7e; }).join();
    });
    expect(page(0x5000), "a store another thread made beside a driver store during the store did not list exactly its page");
    StoreOwnBytes(base + 0x8100, 4, [&](std::span<std::byte> image) {
        const std::uint32_t stored = 4;
        std::memcpy(reinterpret_cast<void*>(base + 0x8100), &stored, sizeof(stored));
        if (!image.empty()) std::memcpy(image.data(), &stored, sizeof(stored));
        std::thread([&] { *reinterpret_cast<volatile std::uint32_t*>(base + 0x8100) = 9; }).join();
    });
    expect(page(0x8000), "a store another thread made over a driver store's bytes during the store was not listed");
    StoreOwnBytes(base + 0xa100, 8, [&] {
        std::atomic_ref word(*reinterpret_cast<std::uint64_t*>(base + 0xa100));
        word.fetch_add(1);
        std::thread([&] { word.fetch_sub(1); }).join();
    });
    expect(page(0xa000), "a store another thread made that undid a driver store which gives no bytes was not listed");
    expect({}, "a page listed after a driver store was listed again");
    SetOwnStoreCompare(false);
    Require(failures.empty(), failures);
}

void CheckUnwatch() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto imported = base + Block;
    std::memset(memory, 0x11, 3 * Block);
    BumpCollectEpoch();
    const auto before = CollectWrites(base, 3 * Block);
    Require(before != 0 && UnchangedSince(imported, Block, before), "the import range was not initially watched");
    Unwatch(imported, Block);
    Require(!Watched(imported, Block) && !UnchangedSince(imported, Block, before), "unwatch kept trusting import stamps");
    Require(CollectWrites(base, 3 * Block) == 0 && CollectWritesUncached(imported, Block) == 0, "unwatch did not invalidate a cached collect");
    Require(Watched(base, Block) && Watched(base + 2 * Block, Block), "unwatch disabled unrelated memory");
    const auto beforeDriverWrite = TrackerGeneration();
    Require(MarkWritten(imported, Block) == 0, "an unwatched import still produces trusted stamps");
    Require(TrackerGeneration() > beforeDriverWrite, "an unwatched driver write did not invalidate byte comparisons");
    const auto beforeOwnWrite = TrackerGeneration();
    StoreOwnBytes(imported, 1, [&] { *reinterpret_cast<std::uint8_t*>(imported) = 0x42; });
    Require(TrackerGeneration() > beforeOwnWrite, "an unwatched CPU store did not invalidate byte comparisons");
    std::array<std::uint64_t, 1> generations{before};
    std::array<std::uint8_t, 1> changed{};
    Require(!ChangedBlocks(imported, Block, generations, changed), "an unwatched import still uses block stamps");
    Unwatch(imported, Block);
    const auto adjacent = CollectWrites(base, Block);
    Require(adjacent != 0, "unwatch broke the adjacent block's collect");
    static_cast<volatile std::uint8_t*>(memory)[0] = 0x33;
    CollectWritesUncached(base, Block);
    Require(!UnchangedSince(base, Block, adjacent), "unwatch hid a CPU edit in unrelated memory");
}

void CheckCpuStoresOutliveTheWatch() {
    constexpr std::size_t page = 4096;
    const auto store = [](std::uint64_t address) { *reinterpret_cast<volatile std::uint8_t*>(address) = 0x11; };
    const auto leave = [](std::uint64_t address, std::size_t bytes, bool staysWatched) { Require(ImportWatched(address, bytes, [] { return true; }, staysWatched), "an import over a watched range failed"); };
    for (const bool staysWatched : {false, true}) {
        const std::string name = staysWatched ? " (import that stays watched)" : " (import that leaves the watch)";
        void* memory = AllocateWatched(2 * Block);
        const auto base = reinterpret_cast<std::uint64_t>(memory);
        std::memset(memory, 0x11, 2 * Block);
        CollectWritesUncached(base, 2 * Block);
        const auto since = TrackerGeneration();
        leave(base, page, false);
        store(base + 5 * page);
        leave(base, Block, staysWatched);
        Require(!Watched(base + 5 * page, page), "a block with an unwatched page stayed watched over an import" + name);
        Require(CpuStoredSince(base, Block, since) && CpuStoredSince(base + 5 * page, 1, since), "a CPU store beside an unwatched page of its block was lost with an import" + name);
        Require(!CpuStoredSince(base, 5 * page, since) && !CpuStoredSince(base + 6 * page, 2 * Block - 6 * page, since), "a CPU store was reported for other pages of its block" + name);
        Require(!CpuStoredSince(base, Block, TrackerGeneration()), "a CPU store was reported after it had been taken" + name);
    }
    void* memory = AllocateWatched(4 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 4 * Block);
    CollectWritesUncached(base, 4 * Block);
    const auto since = TrackerGeneration();
    MarkWritten(base, page);
    leave(base, Block, false);
    Require(!CpuStoredSince(base, Block, since), "a driver store was reported as a CPU store");
    leave(base + Block, page, false);
    store(base + Block + 5 * page);
    CollectWatchedParts(base + Block, Block);
    Require(CpuStoredSince(base + Block, Block, since), "a CPU store to the watched part of a block was not collected");
    const auto own = base + 2 * Block;
    leave(own, page, false);
    StoreOwnBytes(own, 2 * page, [&] { std::memset(reinterpret_cast<void*>(own), 0x11, 2 * page); });
    CollectWatchedParts(own, Block);
    Require(!CpuStoredSince(own, Block, since), "the driver's own copy over the edge of the write watch was reported as a CPU store");
    store(own + page + 128);
    StoreOwnBytes(own, page + 64, [&] { std::memset(reinterpret_cast<void*>(own), 0x11, page + 64); });
    Require(CpuStoredSince(own + page, page, since), "a CPU store in the page where the driver's own copy ends was lost");
    Require(!CpuStoredSince(own, page, since), "the driver's own copy into an unwatched page was reported as a CPU store");
    if (!RewatchSupported()) return;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> last{{{base + 3 * Block, base + 4 * Block}}};
    store(last[0].first + 5 * page);
    leave(last[0].first, Block, false);
    Rewatch(last);
    Require(Watched(last[0].first, Block), "an unwatched block did not return to the write watch");
    leave(last[0].first, Block, false);
    Require(CpuStoredSince(last[0].first, Block, since), "a return to the write watch hid an earlier CPU store");
    Require(!CpuStoredSince(last[0].first, 5 * page, since), "a return to the write watch was reported as a CPU store");
}

void CheckNewestStamp() {
    void* memory = AllocateWatched(4 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto first = base + Block;
    const auto second = base + 2 * Block;
    std::memset(memory, 0x11, 4 * Block);
    BumpCollectEpoch();
    CollectWrites(base, 4 * Block);
    Unwatch(first, 2 * Block);
    const auto firstBefore = NewestStamp(first, Block);
    const auto secondBefore = NewestStamp(second, Block);
    MarkWritten(second + 16, 4);
    Require(NewestStamp(second, Block) > secondBefore, "a driver store into unwatched memory did not advance its stamp");
    Require(NewestStamp(first, Block) == firstBefore, "a driver store advanced the stamp of other unwatched memory");
    const auto generation = TrackerGeneration();
    static_cast<volatile std::uint8_t*>(memory)[0] = 0x22;
    CollectWritesUncached(base, Block);
    Require(TrackerGeneration() > generation && NewestStamp(first, Block) == firstBefore, "a CPU store into watched memory advanced the stamp of unwatched memory");
    StoreOwnBytes(first, 1, [&] { *reinterpret_cast<std::uint8_t*>(first) = 0x42; });
    Require(NewestStamp(first, Block) > firstBefore, "an own store into unwatched memory did not advance its stamp");
    const auto partial = NewestStamp(base + 3 * Block - 8, Block + 8);
    static_cast<volatile std::uint8_t*>(memory)[3 * Block] = 0x33;
    CollectWritesUncached(base + 3 * Block, Block);
    Require(NewestStamp(base + 3 * Block - 8, Block + 8) > partial, "a CPU store into the watched part of a partly watched range did not advance its stamp");
}

void CheckPartlyWatchedStore() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto stored = base + Block;
    const auto unwatched = base + 2 * Block;
    std::memset(memory, 0x11, 3 * Block);
    BumpCollectEpoch();
    Unwatch(unwatched, Block);
    const auto before = CollectWrites(base, 2 * Block);
    Require(before != 0 && UnchangedSince(base, 2 * Block, before), "the watched blocks were not collected");
    Require(MarkWritten(unwatched - 64, 128) == 0, "a driver store into partly watched memory is trusted");
    Require(!UnchangedSince(stored, Block, before), "a driver store into partly watched memory left its watched block unchanged");
    Require(StoredOver(unwatched - 64, 64, before), "a driver store into partly watched memory is not seen over its watched bytes");
    Require(!StoredOver(stored, Block - 64, before), "a driver store into partly watched memory is seen over watched bytes it did not store");
    Require(UnchangedSince(base, Block, before), "a driver store into partly watched memory stamped a block it did not store into");
    const auto beforeOwn = TrackerGeneration();
    Require(StoreOwnBytes(unwatched - 64, 128, [&] { std::memset(reinterpret_cast<void*>(unwatched - 64), 0x22, 128); }) == 0, "an own store into partly watched memory is trusted");
    Require(!UnchangedSince(stored, Block, beforeOwn), "an own store into partly watched memory left its watched block unchanged");
    Require(UnchangedSince(base, Block, beforeOwn), "an own store into partly watched memory stamped a block it did not store into");
#ifndef _WIN32
    void* split = AllocateWatched(Block);
    const auto splitBase = reinterpret_cast<std::uint64_t>(split);
    const auto watchedHalf = splitBase + Block / 2;
    std::memset(split, 0x11, Block);
    Unwatch(splitBase, Block / 2);
    const auto beforeSplit = CollectWrites(watchedHalf, Block / 2);
    Require(beforeSplit != 0 && UnchangedSince(watchedHalf, Block / 2, beforeSplit), "the watched half of a split block was not collected");
    Require(MarkWritten(splitBase + 64, 128) == 0 && UnchangedSince(watchedHalf, Block / 2, beforeSplit), "a driver store into the unwatched half of a split block stamped its watched half");
    Require(MarkWritten(watchedHalf - 64, 128) == 0, "a driver store across the halves of a split block is trusted");
    Require(!UnchangedSince(watchedHalf, Block / 2, beforeSplit), "a driver store across the halves of a split block left its watched half unchanged");
#endif
}

#ifndef _WIN32
void CheckWatchOverlaps() {
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* memory = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, page), "cannot unwatch the block's first page");
    Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<void*>(base + 3 * page), Block - 3 * page), "cannot unwatch the block's last pages");
    Require(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(base, Block), "a block with unwatched pages is covered");
    Require(GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(base, Block), "a block with watched pages inside does not overlap the watch");
    Require(GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(base + page - 1, 2), "a range ending in a watched page does not overlap the watch");
    Require(GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(base + 3 * page - 1, 2), "a range starting in a watched page does not overlap the watch");
    Require(!GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(base, page), "an unwatched page before the watched ones overlaps the watch");
    Require(!GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(base + 3 * page, Block - 3 * page), "unwatched pages after the watched ones overlap the watch");
    Require(!GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(base + page, 0), "an empty range overlaps the watch");
}

void CheckWatchedMiddleStore() {
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* memory = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto middle = base + page;
    std::memset(memory, 0x11, Block);
    Unwatch(base, page);
    Unwatch(base + 3 * page, Block - 3 * page);
    const auto before = CollectWrites(middle, 2 * page);
    Require(before != 0 && UnchangedSince(middle, 2 * page, before), "the watched middle of a block was not collected");
    Require(MarkWritten(base + 3 * page + 64, 128) == 0 && UnchangedSince(middle, 2 * page, before), "a driver store into an unwatched end of a block stamped its watched middle");
    Require(MarkWritten(base + page / 2, 3 * page) == 0, "a driver store around the watched middle of a block is trusted");
    Require(!UnchangedSince(middle, 2 * page, before), "a driver store around the watched middle of a block left it unchanged");
    Require(StoredOver(middle, 2 * page, before), "a driver store around the watched middle of a block is not seen over it");
    const auto beforeOwn = TrackerGeneration();
    Require(StoreOwnBytes(base + page / 2, 3 * page, [&] { std::memset(reinterpret_cast<void*>(base + page / 2), 0x22, 3 * page); }) == 0, "an own store around the watched middle of a block is trusted");
    Require(!UnchangedSince(middle, 2 * page, beforeOwn), "an own store around the watched middle of a block left it unchanged");
}
#endif

void CheckCoarseRuns() {
    constexpr std::size_t bytes = 192 * Block;
    void* memory = AllocateWatched(bytes);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, bytes);
    BumpCollectEpoch();
    const auto collected = CollectWrites(base, bytes);
    Require(collected != 0 && UnchangedSince(base, bytes, collected), "a range nothing wrote after its collect reports a change");
    const auto stored = MarkWritten(base + bytes / 2, 4);
    Require(stored > collected && !UnchangedSince(base, bytes, collected), "a driver store inside whole 4 MiB runs of the range is not seen");
    Require(UnchangedSince(base, bytes / 2, collected), "a driver store after a range made it changed");
    Require(UnchangedSince(base, bytes, stored), "a range checked at its newest stamp reports a change");
    static_cast<volatile std::uint8_t*>(memory)[bytes - 1] = 0x22;
    CollectWritesUncached(base + bytes - Block, Block);
    Require(!UnchangedSince(base, bytes, stored), "a CPU store into the last block of the range is not seen");
}

#ifdef _WIN32
void CheckDeferredSharedImports() {
    constexpr std::size_t bytes = 4 * Block;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, bytes, nullptr);
    Require(section != nullptr, "cannot create shared import backing");
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
    Require(memory != nullptr, "cannot allocate shared import address");
    GuestArena::GuestArenaMap_nid_postfix(memory, bytes, section, 0, PAGE_READWRITE);
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    const auto protection = [&](std::size_t offset) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(memory + offset, &info, sizeof(info)) == sizeof(info), "cannot query shared import protection");
        return info.Protect;
    };
    Require(ImportWatched(base, bytes, [] { return true; }), "fresh shared import failed");
    Require(protection(0) == PAGE_READWRITE && protection(bytes - 1) == PAGE_READWRITE, "fresh import armed shared pages");
    const auto gpu = MarkWritten(base + 4096, 4);
    Require(gpu != 0 && protection(0) == PAGE_READONLY && protection(Block) == PAGE_READWRITE, "GPU write did not activate only its block");
    CollectWritesUncached(base, Block);
    Require(!WrittenSince(base + 4096, 4, gpu) && !StoredOver(base + 4096, 4, gpu), "first collect overwrote a GPU generation");
    static_cast<volatile std::uint8_t*>(memory)[4096] = 0x44;
    CollectWritesUncached(base, Block);
    Require(WrittenSince(base + 4096, 4, gpu) && StoredOver(base + 4096, 4, gpu), "CPU store after GPU write was missed");

    const auto second = base + Block;
    const auto before = CollectWritesUncached(second, 4096);
    Require(MarkWritten(second, 4) != 0, "GPU write next to fresh pages failed");
    Require(UnchangedSinceCollected(second, 4, before), "fresh neighbors were stamped as new CPU writes over a collected page");
    Require(StoredOver(second + 8 * 4096, 4096, before), "fresh neighbor history was lost");
    Require(!CpuStoredSince(second, Block, before), "fresh neighbors of a GPU write were reported as CPU stores");
    const std::array<std::uint64_t, 1> generations{before};
    std::array<std::uint8_t, 1> changed{};
    std::array<std::uint8_t, 1> cpu{};
    Require(ChangedBlocks(second, Block, generations, changed, cpu) && changed[0] == BlockWritten && cpu[0] == 0, "fresh collection set the block's CPU stamp");
    const auto generation = TrackerGeneration();
    Require(MarkWritten(second, 4) == generation + 1, "an already collected GPU block advanced twice");

    const auto third = base + 2 * Block;
    const auto cached = CollectWritesUncached(third, Block);
    Require(ImportWatched(third, Block, [&] {
        static_cast<volatile std::uint8_t*>(memory)[2 * Block] = 0x55;
        return true;
    }), "tracked import window failed");
    Require(!UnchangedSince(third, Block, cached) && WrittenSince(third, Block, cached), "a store of new bytes within a tracked import window was missed");
    const auto afterImport = CollectWritesUncached(third, Block);
    static_cast<volatile std::uint8_t*>(memory)[2 * Block] = 0x66;
    Require(ImportWatched(third, Block, [] { return true; }) && WrittenSince(third, Block, afterImport), "pre-import CPU store was not collected");

    GuestArena::GuestArenaReset_nid_postfix(memory + 3 * Block, 16384);
    const auto edge = base + 3 * Block + 16384;
    Require(ImportWatched(edge, Block - 16384, [] { return true; }), "unaligned shared import failed");
    const auto edgeGpu = MarkWritten(edge, 4);
    Require(edgeGpu != 0, "fresh collection rejected an unmapped block neighbor");
    CollectWritesUncached(edge, Block - 16384);
    Require(!WrittenSince(edge, 4, edgeGpu), "edge block collection overwrote GPU results");
    GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
    CloseHandle(section);
}


void CheckFreshViewPagesListed() {
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Block, nullptr);
    Require(section != nullptr, "cannot create the fresh view backing");
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(memory != nullptr, "cannot allocate the fresh view address");
    GuestArena::GuestArenaMap_nid_postfix(memory, Block, section, 0, PAGE_READWRITE);
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    Require(ImportWatched(base, Block, [] { return true; }), "the fresh view import failed");
    const auto before = CollectWritesUncached(base, 4096);
    Require(before != 0, "the first page of the fresh view was not collected");
    Require(MarkWritten(base, 4) != 0, "the GPU write next to the fresh pages was not stamped");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    CollectWrittenBlocks(base, Block, before, written);
    Require(written.size() == 1 && written.front() == std::pair<std::uint64_t, std::uint64_t>{base + 4096, base + Block}, "pages only a fresh collect took were not listed");
    GuestArena::GuestArenaReset_nid_postfix(memory, Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, Block);
    CloseHandle(section);
}

void CheckPrivateMappingReuse() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 3 * Block);
    BumpCollectEpoch();
    const auto before = CollectWrites(base, 3 * Block);
    Require(before != 0, "the original backing was not collected");
    Unwatch(base + Block, Block);
    Require(!Watched(base + Block, Block), "the imported block stayed watched");
    GuestArena::GuestArenaCommit_nid_postfix(memory, 3 * Block, PAGE_READWRITE, 3 * Block);
    Require(!Watched(base + Block, Block), "a protection-only commit restored an imported block");
    const auto neighbour = CollectWrites(base, Block);
    Require(neighbour != 0, "the neighbouring block was not collected before remapping");
    GuestArena::GuestArenaReset_nid_postfix(memory, 3 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 3 * Block);
    auto* replacement = GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(base, 3 * Block, Block);
    Require(replacement == memory, "the released arena address was not reused");
    GuestArena::GuestArenaCommit_nid_postfix(replacement, 3 * Block, PAGE_READWRITE, 3 * Block);
    Require(Watched(base, 3 * Block), "fresh backing at an excluded address is not watched");
    Require(!UnchangedSince(base + Block, Block, before), "fresh backing reused an old import generation");
    Require(!UnchangedSince(base, Block, neighbour), "fresh backing reused an adjacent block's old generation");
    const auto after = CollectWrites(base, 3 * Block);
    Require(after > before && UnchangedSince(base, 3 * Block, after), "fresh backing was not collected");
    static_cast<volatile std::uint8_t*>(replacement)[Block + 8] = 0x22;
    CollectWritesUncached(base, 3 * Block);
    Require(!UnchangedSince(base + Block, Block, after), "a CPU edit in fresh backing was missed");
    Unwatch(base + Block, Block);
    Require(!Watched(base + Block, Block) && CollectWrites(base + Block, Block) == 0, "a second import of fresh backing stayed watched");
    GuestArena::GuestArenaReset_nid_postfix(replacement, 3 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(replacement, 3 * Block);
}

void CheckRewatch() {
    void* memory = GuestArena::GuestArenaAllocate_nid_postfix(4 * Block, Block);
    GuestArena::GuestArenaCommit_nid_postfix(memory, 4 * Block, PAGE_READWRITE, 16384);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    Require(Watched(base, 4 * Block), "the rewatch test block is not watched");
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    const auto imported = base + Block;
    std::memset(memory, 0x11, 4 * Block);
    BumpCollectEpoch();
    const auto before = CollectWrites(base, 4 * Block);
    Require(before != 0, "the test range was not collected");
    GuestAllocations::Mutation allocation;
    allocation.Add(memory, 4 * Block, true, true, true);
    Unwatch(imported, 2 * Block);
    const auto unwatched = UnwatchSerial();
    Require(!Watched(imported, Block) && UntrackedHint(imported, Block) != 0, "the unwatched block does not read as untracked");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> explicitSpan{{{imported, imported + Block}}};
    RewatchSettled(explicitSpan);
    Require(!Watched(imported, Block), "a settled rewatch over an explicitly unwatched block returned it to the write watch");
    allocation.Remove(memory);
    bytes[Block + 8] = 0x22;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> unaligned{{{imported + 1, imported + Block}}};
    Rewatch(unaligned);
    Require(!Watched(imported + 4096, Block - 4096) && UnwatchSerial() == unwatched, "a range that is not whole pages returned to the write watch");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> partial{{{imported + 4096, imported + Block}}};
    Rewatch(partial);
    Require(Watched(imported + 4096, Block - 4096) && !Watched(imported, 4096) && !Watched(imported, Block), "rewatching part of a block did not return exactly its pages to the write watch");
    const auto partly = UnwatchSerial();
    Require(partly != unwatched, "rewatching part of a block did not invalidate what was cached while it was unwatched");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> first{{{imported, imported + Block}}};
    Rewatch(first);
    Require(Watched(imported, Block) && !Watched(imported + Block, Block), "rewatching did not return exactly its block to the write watch");
    Require(UnwatchSerial() != partly, "rewatching did not invalidate what was cached while the block was unwatched");
    Require(UntrackedHint(imported, Block) == 0, "a rewatched block still reads as untracked");
    Require(!UnchangedSince(imported, Block, before) && StoredOver(imported, Block, before), "a block returned to the write watch reads as unchanged since before it left");
    Require(!UnchangedSinceCollected(imported, Block, before), "a CPU store made while the block was unwatched reads as no CPU store");
    Require(UnchangedSince(base, Block, before) && UnchangedSince(base + 3 * Block, Block, before), "rewatching stamped the blocks around it");
    BumpCollectEpoch();
    const auto after = CollectWrites(imported, Block);
    Require(after != 0 && UnchangedSince(imported, Block, after), "a rewatched block is not collected");
    bytes[Block + 16] = 0x33;
    CollectWritesUncached(imported, Block);
    Require(!UnchangedSince(imported, Block, after), "a CPU store after rewatching was missed");
    const auto serial = UnwatchSerial();
    Rewatch(first);
    Require(UnwatchSerial() == serial, "rewatching a watched block changed what it covers");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> uncommitted{{{base + 2 * Block, base + 3 * Block}}};
    GuestArena::GuestArenaReset_nid_postfix(static_cast<std::uint8_t*>(memory) + 2 * Block, 16384);
    Rewatch(uncommitted);
    Require(!Watched(base + 2 * Block, Block), "a block with uncommitted pages returned to the write watch");
    GuestArena::GuestArenaReset_nid_postfix(memory, 4 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 4 * Block);
}

enum class LostDriverStore { Piece, PossiblePiece, Whole, PossibleWhole };

void CheckRewatchKeepsDriverStores(LostDriverStore kind) {
    constexpr std::size_t Page = 4096;
    constexpr std::size_t Bytes = 2 * Block;
    void* memory = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, PAGE_READWRITE, 16384);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    Require(Watched(base, Bytes), "the rewatched driver store fixture is not watched");
    std::memset(memory, 0x11, Bytes);
    BumpCollectEpoch();
    const auto taken = CollectWritesUncached(base, Bytes);
    Require(taken != 0, "the rewatched driver store fixture was not collected");
    const auto stored = base + 2 * Page;
    const auto rewatched = base + 9 * Page;
    switch (kind) {
        case LostDriverStore::Piece: Require(MarkWritten(stored + 8, 16) != 0, "the driver store was not stamped"); break;
        case LostDriverStore::PossiblePiece: Require(MarkPossiblyWritten(stored + 8, 16) != 0, "the possible driver store was not stamped"); break;
        case LostDriverStore::Whole: Require(MarkWritten(base, Block) != 0, "the whole-block driver store was not stamped"); break;
        case LostDriverStore::PossibleWhole: Require(MarkPossiblyWritten(base, Block) != 0, "the possible whole-block driver store was not stamped"); break;
    }
    Require(!UnchangedSince(stored, Page, taken) && StoredOver(stored, Page, taken), "the driver store does not read as a store before the rewatch");
    Unwatch(rewatched, Page);
    Require(!Watched(rewatched, Page), "the rewatched page did not leave the write watch");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{rewatched, rewatched + Page}}};
    Rewatch(span);
    Require(Watched(base, Bytes), "the page did not return to the write watch");
    Require(!UnchangedSince(stored, Page, taken), "rewatching another page of the block made a driver store read as unchanged");
    Require(StoredOver(stored, Page, taken), "rewatching another page of the block made a driver store read as not stored over");
    GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
}

void CheckRewatchMarkerLifetime() {
    constexpr std::uint64_t page = 4096;
    void* memory = GuestArena::GuestArenaAllocate_nid_postfix(4 * Block, Block);
    GuestArena::GuestArenaCommit_nid_postfix(memory, 4 * Block, PAGE_READWRITE, 16384);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    Require(Watched(base, 4 * Block), "the marker lifetime test range is not watched");
    std::memset(memory, 0x44, 4 * Block);
    BumpCollectEpoch();
    const auto before = CollectWrites(base, 4 * Block);
    Require(before != 0, "the marker lifetime test range was not collected");
    using Span = std::array<std::pair<std::uint64_t, std::uint64_t>, 1>;
    const Span first{{{base, base + page}}};
    const Span mixed{{{base + 1, base + 2 * page - 1}}};

    void* unrelated = GuestArena::GuestArenaAllocate_nid_postfix(4 * Block, Block);
    GuestArena::GuestArenaCommit_nid_postfix(unrelated, Block, PAGE_READWRITE, Block);
    {
        GuestAllocations::Mutation target;
        target.Add(memory, 4 * Block, true, true, true);
    }
    Unwatch(base, page);
    Require(!Watched(base, page), "the explicit-unwatch marker was not established");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(unrelated, Block, true, true, true);
    }
    RewatchSettled(first);
    Require(!Watched(base, page), "an unrelated allocation mutation discarded explicit-unwatch intent");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(unrelated), Block);
    RewatchSettled(first);
    Require(!Watched(base, page), "an unrelated invalidation discarded explicit-unwatch intent");

    Unwatch(base + page, page);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(base + page, page);
    RewatchSettled(mixed);
    Require(!Watched(base, page) && Watched(base + page, page), "a mixed settled rewatch did not restore only the unmarked page");

    Rewatch(first);
    Require(Watched(base, page), "a public rewatch did not clear the explicit-unwatch marker");
    Unwatch(base, page);
    {
        GuestAllocations::Mutation remap;
        remap.Protect(memory, page, true, true, true, [] {});
    }
    RewatchSettled(first);
    Require(Watched(base, page), "a remapped explicitly unwatched page kept its marker");

    Unwatch(base, page);
    {
        GuestAllocations::Mutation removal;
        removal.Remove(memory);
    }
    {
        GuestAllocations::Mutation addition;
        addition.Add(memory, 4 * Block, true, true, true);
    }
    RewatchSettled(first);
    Require(Watched(base, page), "a freed and reused address kept an explicit-unwatch marker");

    UnwatchImportBookkeeping(base, page);
    Require(!Watched(base, page), "bookkeeping unwatch did not remove the watch");
    RewatchSettled(first);
    Require(Watched(base, page), "bookkeeping unwatch created an explicit-unwatch marker");

    GuestArena::GuestArenaReset_nid_postfix(unrelated, Block);
    GuestArena::GuestArenaRelease_nid_postfix(unrelated, 4 * Block);
    GuestArena::GuestArenaReset_nid_postfix(memory, 4 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 4 * Block);
}

using RewatchSpan = std::array<std::pair<std::uint64_t, std::uint64_t>, 1>;

RewatchSpan BlockSpan(std::uint64_t address, std::size_t bytes) {
    return {{{address & ~std::uint64_t{Block - 1}, (address + bytes + Block - 1) & ~std::uint64_t{Block - 1}}}};
}

RewatchSpan PageSpan(std::uint64_t address, std::size_t bytes) {
    return {{{address & ~std::uint64_t{4095}, (address + bytes + 4095) & ~std::uint64_t{4095}}}};
}

void PrintPageState(const char* page, const void* address) {
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "cannot query a page next to an import");
    std::cout << page << ": State 0x" << std::hex << info.State << " Type 0x" << info.Type << " Protect 0x" << info.Protect << std::dec << '\n';
}

struct ImportFixture {
    std::uint8_t* memory;
    std::size_t reserved;
    ImportFixture(std::size_t reservedBytes, std::size_t committed) : memory(static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(reservedBytes, Block))), reserved(reservedBytes) {
        Require(memory != nullptr, "cannot reserve an import fixture");
        GuestArena::GuestArenaCommit_nid_postfix(memory, committed, PAGE_READWRITE, committed);
        std::memset(memory, 0x11, committed);
        BumpCollectEpoch();
        Require(CollectWrites(Base(), committed) != 0, "an import fixture was not collected");
    }
    ImportFixture(const ImportFixture&) = delete;
    ImportFixture& operator=(const ImportFixture&) = delete;
    ~ImportFixture() {
        GuestArena::GuestArenaReset_nid_postfix(memory, reserved);
        GuestArena::GuestArenaRelease_nid_postfix(memory, reserved);
    }
    std::uint64_t Base() const {
        return reinterpret_cast<std::uint64_t>(memory);
    }
};

void UnwatchImport(std::uint64_t address, std::size_t bytes) {
    Require(ImportWatched(address, bytes, [] { return true; }, false) && !Watched(address, bytes), "an import that leaves the watch stayed watched");
}

void RequireRewatchedStores(std::uint64_t address, std::size_t bytes) {
    BumpCollectEpoch();
    const auto collected = CollectWrites(address, bytes);
    Require(collected != 0 && UnchangedSince(address, bytes, collected), "a rewatched import is not collected");
    *reinterpret_cast<volatile std::uint8_t*>(address + bytes - 1) = 0x22;
    CollectWritesUncached(address, bytes);
    Require(!UnchangedSince(address + bytes - 1, 1, collected), "a CPU store into a rewatched import's last page was missed");
}

void CheckRewatchWholeBlockImport() {
    constexpr std::size_t bytes = 4 * Block;
    ImportFixture fixture(6 * Block, 6 * Block);
    const auto import = fixture.Base() + Block;
    const auto before = CollectWrites(fixture.Base(), 6 * Block);
    UnwatchImport(import, bytes);
    Require(PageSpan(import, bytes) == BlockSpan(import, bytes), "a whole-block import has a page span unlike its block span");
    Rewatch(PageSpan(import, bytes));
    Require(Watched(import, bytes), "a settled whole-block import did not return to the write watch");
    Require(!UnchangedSince(import, bytes, before) && UnchangedSince(fixture.Base(), Block, before) && UnchangedSince(import + bytes, Block, before), "rewatching a whole-block import did not stamp exactly its blocks");
    RequireRewatchedStores(import, bytes);
}

void CheckRewatchImportTail() {
    constexpr std::size_t bytes = 0xc4000;
    ImportFixture fixture(13 * Block, bytes);
    const auto import = fixture.Base();
    const bool pastWatched = Watched(import + bytes, 4096);
    UnwatchImport(import, bytes);
    Require(Watched(import + bytes, 4096) == pastWatched, "unwatching an import ending inside a block changed the page past it");
    PrintPageState("page past a 0xc4000-byte import", fixture.memory + bytes);
    const auto unwatched = UnwatchSerial();
    Rewatch(BlockSpan(import, bytes));
    Require(!Watched(import, bytes) && UnwatchSerial() == unwatched, "the 64 KiB span past the import's committed pages returned to the write watch");
    Rewatch(PageSpan(import, bytes));
    Require(Watched(import, bytes), "a settled import whose size is not a whole block did not return to the write watch");
    Require(Watched(import + 12 * Block, bytes - 12 * Block) && Watched(import + bytes, 4096) == pastWatched && Watched(import, bytes + 1) == pastWatched, "rewatching an import ending inside a block changed the page past it");
    Require(UnwatchSerial() != unwatched && UntrackedHint(import, bytes) == 0, "a rewatched import still reads as unwatched");
    RequireRewatchedStores(import, bytes);
}

void CheckRewatchUnalignedImport() {
    constexpr std::size_t offset = 0x1000;
    constexpr std::size_t bytes = 0xc4000;
    constexpr std::size_t committed = 0xc8000;
    ImportFixture fixture(13 * Block, committed);
    const auto import = fixture.Base() + offset;
    const bool beforeWatched = Watched(fixture.Base(), offset);
    const bool pastWatched = Watched(import + bytes, 4096);
    UnwatchImport(import, bytes);
    Require(Watched(fixture.Base(), offset) == beforeWatched && Watched(import + bytes, 4096) == pastWatched, "unwatching an import inside its blocks changed the pages around it");
    PrintPageState("page past an import at block offset 0x1000", fixture.memory + committed);
    Rewatch(BlockSpan(import, bytes));
    Require(!Watched(import, bytes), "the 64 KiB span past the committed pages around an import returned to the write watch");
    Rewatch(PageSpan(import, bytes));
    Require(Watched(import, bytes), "a settled import that does not start on a block did not return to the write watch");
    Require(Watched(fixture.Base(), offset) == beforeWatched && Watched(import + bytes, 4096) == pastWatched, "rewatching an import changed the pages around it");
    RequireRewatchedStores(import, bytes);
}

void CheckRewatchImportBesideUnwatchedImport() {
    constexpr std::size_t bytes = 0xc4000;
    constexpr std::size_t otherBytes = 0x1c000;
    ImportFixture fixture(14 * Block, 14 * Block);
    const auto import = fixture.Base();
    const auto other = import + bytes;
    UnwatchImport(import, bytes);
    UnwatchImport(other, otherBytes);
    Rewatch(PageSpan(import, bytes));
    Require(Watched(import, bytes), "an import sharing its last block with another unwatched import did not return to the write watch");
    Require(!Watched(other, 4096) && !Watched(import + 13 * Block - 4096, 4096) && !Watched(other + otherBytes - 4096, 4096), "rewatching an import returned another unwatched import's pages in its last block");
    Require(UntrackedHint(other, otherBytes) != 0, "an unwatched import beside a rewatched one does not read as untracked");
    RequireRewatchedStores(import, bytes);
    Rewatch(PageSpan(other, otherBytes));
    Require(Watched(import, bytes + otherBytes), "rewatching the second import did not return both to the write watch");
}

void CheckRewatchIsNotListedAsAStore() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, Block / 2);
    *reinterpret_cast<volatile std::uint8_t*>(import + Block - 1) = 0x22;
    Rewatch(PageSpan(import, Block / 2));
    const std::vector<std::pair<std::uint64_t, std::uint64_t>> watchedStore{{import + Block - 4096, import + Block}};
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written == watchedStore, "only the page stored to while watched was expected beside a rewatch");
    CollectWrittenBlocks(import, Block, since, written);
    Require(written.size() == 2 && written[0] == std::pair(import, import + Block / 2) && written[1] == watchedStore[0], "a caller that keeps rewatched pages did not get them");
    *reinterpret_cast<volatile std::uint8_t*>(import + 4096) = 0x33;
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.size() == 2 && written[0] == std::pair(import + 4096, import + 8192) && written[1] == watchedStore[0], "a CPU store after the rewatch was not listed");
}

void CheckRewatchesOfOneBlockAreNotListed() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, 4096);
    UnwatchImport(import + 8192, 4096);
    Rewatch(PageSpan(import, 4096));
    Rewatch(PageSpan(import + 8192, 4096));
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.empty(), "two rewatches of one block were listed as CPU stores");
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x22;
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.size() == 1 && written[0] == std::pair(import, import + 4096), "a CPU store after two rewatches of its block was not listed alone");
}

void CheckRewatchBeforeSecondUnwatchIsListed() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, 4096);
    Rewatch(PageSpan(import, 4096));
    UnwatchImport(import, 4096);
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.size() == 1 && written[0] == std::pair(import, import + 4096), "a rewatch before a second unwatch was not listed as a CPU store");
}

void CheckUnwatchKeepsRewatchOfOtherPages() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, 4096);
    UnwatchImport(import + 8192, 4096);
    Rewatch(PageSpan(import, 4096));
    Rewatch(PageSpan(import + 8192, 4096));
    UnwatchImport(import, 4096);
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.size() == 1 && written[0] == std::pair(import, import + 4096), "a rewatched page was listed as a CPU store after another page of its block left the watch");
}

void CheckStoreWhileUnwatchedIsListed(bool privateWalk) {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, Block / 2);
    *reinterpret_cast<volatile std::uint8_t*>(import + 4096) = 0x22;
    if (privateWalk) Require(RewatchPrivate(import, Block / 2), "a private range did not return to the write watch");
    else Rewatch(PageSpan(import, Block / 2));
    Require(Watched(import, Block), "the rewatched range is not watched");
    Require(!OnlyRewatchedSince(import, Block, since), "a CPU store made while unwatched read as only a rewatch");
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.size() == 1 && written[0] == std::pair(import + 4096, import + 8192), "a CPU store made while unwatched was hidden by the rewatch");
}

void CheckStoreWhileUnwatchedIsListedAfterRewatch() {
    CheckStoreWhileUnwatchedIsListed(false);
}

void CheckStoreWhileUnwatchedIsListedAfterPrivateRewatch() {
    CheckStoreWhileUnwatchedIsListed(true);
}

void CheckStoreBesideWatchedPageIsListedAfterRewatch() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, 4096);
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x22;
    Rewatch(PageSpan(import, 8192));
    Require(Watched(import, Block), "the rewatched range is not watched");
    CollectWrittenBlocks(import, Block, since, written, true);
    Require(written.size() == 1 && written[0] == std::pair(import, import + 4096), "a CPU store made while unwatched was hidden by a rewatch that also walked a watched page behind it");
}

void CheckStoredBlockStaysComparable(bool privateWalk) {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    const auto since = CollectWrittenBlocks(import, Block, std::numeric_limits<std::uint64_t>::max(), written);
    UnwatchImport(import, Block);
    *reinterpret_cast<volatile std::uint8_t*>(import + 4096) = 0x22;
    if (privateWalk) Require(RewatchPrivate(import, Block), "a private block did not return to the write watch");
    else Rewatch(PageSpan(import, Block));
    Require(Watched(import, Block), "the rewatched block is not watched");
    Require(!OnlyRewatchedSince(import, Block, since), "a CPU store made while unwatched read as only a rewatch");
    Require(Rewatched(import, Block), "a block whose CPU store the rewatch collected does not read as rewatched");
    const std::array<std::uint64_t, 1> ungenerated{0};
    const std::array<std::uint64_t, 1> generated{since};
    std::array<std::uint8_t, 1> rewatched{};
    RewatchedBlocks(import, Block, ungenerated, rewatched);
    Require(rewatched[0] == 1, "a block whose CPU store the rewatch collected is not offered for comparison to a copy made while it was out of the watch");
    RewatchedBlocks(import, Block, generated, rewatched);
    if (privateWalk) Require(rewatched[0] == 0, "a block whose CPU store the private rewatch collected reads as only rewatched since a generation");
    else Require(rewatched[0] == 1, "a block stored to only outside the watch is not offered for comparison after a rewatch");
}

void CheckStoredBlockStaysComparableAfterRewatch() {
    CheckStoredBlockStaysComparable(false);
}

void CheckStoredBlockStaysComparableAfterPrivateRewatch() {
    CheckStoredBlockStaysComparable(true);
}

void CheckPrivateRewatchProvesOnlyWatchedStores() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    const auto since = TrackerGeneration();
    UnwatchImport(import, 4096);
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x22;
    *reinterpret_cast<volatile std::uint8_t*>(import + 8192) = 0x22;
    Require(RewatchPrivate(import, Block), "a partly watched private block did not return to the write watch");
    Require(!UnchangedSince(import, 4096, since), "a store made outside the watch was lost by a private rewatch");
    Require(CpuStoredSince(import + 8192, 4096, since), "a CPU store to a watched page was not reported after a private rewatch");
    Require(!CpuStoredSince(import, 4096, since), "a store made outside the watch was reported as a CPU store after a private rewatch");
}

void ReleaseToPlaceholder(void* granule, std::size_t bytes) {
    Require(VirtualFree(granule, bytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER) != 0, "cannot return a granule to a placeholder");
}

void CommitPlaceholder(void* granule, std::size_t bytes, ULONG watch) {
    using Allocate = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    static const auto allocate = reinterpret_cast<Allocate>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "VirtualAlloc2"));
    Require(allocate != nullptr && allocate(GetCurrentProcess(), granule, bytes, MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER | watch, PAGE_READWRITE, nullptr, 0) != nullptr, "cannot commit a granule over its placeholder");
}

void CheckFailedPrivateRewatchKeepsStore(bool throws) {
    constexpr std::size_t Granule = 16384;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(memory != nullptr, "cannot reserve the failed private rewatch fixture");
    GuestArena::GuestArenaCommit_nid_postfix(memory, 2 * Block, PAGE_READWRITE, Granule);
    const auto covered = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 2 * Block);
    BumpCollectEpoch();
    const auto before = CollectWrites(covered, 2 * Block);
    Require(before != 0, "the failed private rewatch fixture was not collected");
    UnwatchImportBookkeeping(covered + Block, Block);
    memory[8] = 0x22;
    auto* failing = memory + Block;
    ReleaseToPlaceholder(failing, Granule);
    if (throws) CommitPlaceholder(failing, Granule, 0);
    const bool rewatched = RewatchPrivate(covered, 2 * Block);
    if (throws) ReleaseToPlaceholder(failing, Granule);
    CommitPlaceholder(failing, Granule, MEM_WRITE_WATCH);
    Require(!rewatched, "a private rewatch whose walk failed succeeded");
    Require(!UnchangedSince(covered, Block, before), "a CPU store consumed by a failed private rewatch read as unchanged");
    RewatchSettled(PageSpan(covered, 2 * Block));
    Require(Watched(covered, 2 * Block), "a private rewatch whose walk failed marked its range as explicitly unwatched");
    GuestArena::GuestArenaReset_nid_postfix(memory, 2 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * Block);
}

void CheckPrivateRewatchHonorsExplicitUnwatch() {
    constexpr std::size_t Page = 4096;
    constexpr std::size_t Commit = 16384;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(memory != nullptr, "cannot reserve the explicit unwatch fixture");
    GuestArena::GuestArenaCommit_nid_postfix(memory, 2 * Block, PAGE_READWRITE, Commit);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x33, 2 * Block);
    BumpCollectEpoch();
    Require(Watched(base, 2 * Block) && CollectWrites(base, 2 * Block) != 0, "the explicit unwatch fixture was not collected");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> marked{{{base + Page, base + 2 * Page}}};

    Unwatch(base + Page, Page);
    UnwatchImportBookkeeping(base + 2 * Page, Page);
    const auto serial = UnwatchSerial();
    const auto generation = TrackerGeneration();
    Require(!RewatchPrivate(base + Page, Page) && !Watched(base + Page, Page), "a private rewatch returned an explicitly unwatched page to the write watch");
    Require(!RewatchPrivate(base, 4 * Page) && !Watched(base + Page, Page) && !Watched(base + 2 * Page, Page), "a private rewatch over an explicitly unwatched page restored part of its range");
    Require(Watched(base, Page) && Watched(base + 3 * Page, Page), "a private rewatch refused for an explicitly unwatched page took watched pages out of the write watch");
    Require(UnwatchSerial() == serial && TrackerGeneration() == generation, "a private rewatch refused for an explicitly unwatched page moved the tracker");
    RewatchSettled(marked);
    Require(!Watched(base + Page, Page), "a refused private rewatch dropped the explicit unwatch mark");
    Require(RewatchPrivate(base + 2 * Page, Page) && Watched(base + 2 * Page, Page), "an explicitly unwatched neighbour kept a private range out of the write watch");

    Rewatch(marked);
    UnwatchImportBookkeeping(base + Page, Page);
    Require(RewatchPrivate(base + Page, Page) && Watched(base + Page, Page), "a page returned by a public rewatch still reads as explicitly unwatched");

    for (const bool covered : {true, false}) {
        Unwatch(base + Block, Commit);
        GuestArena::GuestArenaReset_nid_postfix(memory + Block, Commit);
        GuestArena::GuestArenaCommit_nid_postfix(memory + Block, Commit, PAGE_READWRITE, Commit);
        Require(Watched(base + Block, Commit), "memory committed again did not return to the write watch");
        if (covered) {
            Require(!RewatchPrivate(base + Block, Commit), "a private rewatch of watched memory reported a change");
        } else {
            UnwatchImportBookkeeping(base + Block + Commit, Page);
            Require(RewatchPrivate(base + Block, Commit + Page), "a stale explicit unwatch mark on watched pages refused a private rewatch");
        }
        UnwatchImportBookkeeping(base + Block, Commit);
        Require(RewatchPrivate(base + Block, Commit) && Watched(base + Block, Commit), "a private rewatch left a stale explicit unwatch mark on watched pages");
    }
    GuestArena::GuestArenaReset_nid_postfix(memory, 2 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * Block);
}

void CheckRefusedPrivateRewatchKeepsStore() {
    CheckFailedPrivateRewatchKeepsStore(false);
}

void CheckThrowingPrivateRewatchKeepsStore() {
    CheckFailedPrivateRewatchKeepsStore(true);
}

void CheckUnwatchKeepsRewatchProofOfOtherPages() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    const auto kept = import + 8192;
    CollectWrites(import, Block);
    const auto since = TrackerGeneration();
    UnwatchImport(import, 4096);
    UnwatchImport(kept, 4096);
    Rewatch(PageSpan(import, 4096));
    Rewatch(PageSpan(kept, 4096));
    Require(OnlyRewatchedSince(kept, 4096, since) && Rewatched(kept, 4096), "a rewatched page does not read as only rewatched");
    UnwatchImport(import, 4096);
    Require(!OnlyRewatchedSince(import, 4096, since) && !Rewatched(import, 4096), "a page out of the watch reads as only rewatched");
    Require(OnlyRewatchedSince(kept, 4096, since) && Rewatched(kept, 4096), "a page no longer reads as only rewatched after another page of its block left the watch");
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x22;
    Rewatch(PageSpan(import, 4096));
    *reinterpret_cast<volatile std::uint8_t*>(kept) = 0x33;
    CollectWrites(import, Block);
    Require(!OnlyRewatchedSince(kept, 4096, since), "a page stored to after its rewatch still reads as only rewatched");
    UnwatchImport(import, 4096);
    UnwatchImport(kept, 4096);
    Rewatch(PageSpan(kept, 4096));
    Require(OnlyRewatchedSince(kept, 4096, TrackerGeneration() - 1), "a page rewatched after its whole block left the watch does not read as only rewatched");
}

void CheckUnwatchedStoreIsToldFromWatchedStore() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    CollectWrites(import, Block);
    auto since = TrackerGeneration();
    UnwatchImport(import, 4096);
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x22;
    Rewatch(PageSpan(import, 4096));
    Require(!OnlyRewatchedSince(import, 4096, since), "a page stored to outside the watch reads as only rewatched");
    Require(StoredOnlyUnwatchedSince(import, 4096, since), "a page stored to outside the watch does not read as stored only there");
    {
        const std::array<std::uint64_t, 1> generated{since};
        std::array<std::uint8_t, 1> rewatched{};
        RewatchedBlocks(import, Block, generated, rewatched);
        Require(rewatched[0] == 1, "a block stored to only outside the watch is not offered for comparison after a rewatch");
    }
    since = TrackerGeneration();
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x33;
    BumpCollectEpoch();
    Require(CollectWrites(import, Block) != 0, "a store to a watched page was not collected");
    Require(!StoredOnlyUnwatchedSince(import, 4096, since), "a store to a watched page reads as stored only outside the watch");
    UnwatchImport(import, 4096);
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x44;
    Rewatch(PageSpan(import, 4096));
    Require(!StoredOnlyUnwatchedSince(import, 4096, since), "a store outside the watch hides an earlier one to the watched page");
}

void CheckRewatchKeepsStoreToWatchedPageBeside() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    CollectWrites(import, Block);
    const auto since = TrackerGeneration();
    UnwatchImport(import, 4096);
    *reinterpret_cast<volatile std::uint8_t*>(import) = 0x11;
    *reinterpret_cast<volatile std::uint8_t*>(import + 4096) = 0x22;
    Rewatch(PageSpan(import, 8192));
    Require(!StoredOnlyUnwatchedSince(import, 8192, since), "a store to a watched page reads as stored only outside the watch once a page beside it is watched again in the same range");
}

void CheckRewatchKeepsDriverStore() {
    ImportFixture fixture(2 * Block, 2 * Block);
    const auto import = fixture.Base();
    for (const bool unwatchedFirst : {false, true}) {
        CollectWrites(import, Block);
        const auto since = TrackerGeneration();
        if (unwatchedFirst) UnwatchImport(import + 8192, 4096);
        MarkWritten(import, 4096);
        if (!unwatchedFirst) UnwatchImport(import + 8192, 4096);
        Rewatch(PageSpan(import + 8192, 4096));
        Require(!OnlyRewatchedSince(import, 4096, since), "a page the driver stored to reads as only rewatched once another page of its block is watched again");
        Require(!StoredOnlyUnwatchedSince(import, 4096, since), "a page the driver stored to reads as stored only outside the watch once another page of its block is watched again");
    }
}

void CheckRewatchShowsDriverStore(bool possible, bool privateWalk) {
    constexpr std::size_t Page = 4096;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(memory != nullptr, "cannot reserve the driver store fixture");
    GuestArena::GuestArenaCommit_nid_postfix(memory, 2 * Block, PAGE_READWRITE, 16384);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 2 * Block);
    BumpCollectEpoch();
    const auto taken = CollectWritesUncached(base, 2 * Block);
    Require(taken != 0, "the driver store fixture was not collected");
    const auto stored = base + 2 * Page;
    const auto rewatched = base + 9 * Page;
    const auto generation = possible ? MarkPossiblyWritten(stored + 8, 16) : MarkWritten(stored + 8, 16);
    Require(generation != 0, "the driver store was not stamped");
    UnwatchImportBookkeeping(rewatched, Page);
    if (privateWalk) Require(RewatchPrivate(rewatched, Page), "the page beside a driver store did not return to the write watch");
    else Rewatch(PageSpan(rewatched, Page));
    Require(Watched(base, Block), "the block of the driver store is not watched");
    Require(!OnlyRewatchedSince(stored, Page, taken), "a driver store before a rewatch of its block read as only a rewatch");
    Require(OnlyRewatchedSince(stored, Page, generation), "a rewatch after a driver store read as another store");
    const auto settled = TrackerGeneration();
    for (std::size_t piece = 0; piece < 12; ++piece) Require(MarkWritten(base + piece * Page + 512, 16) != 0, "a scattered driver store was not stamped");
    UnwatchImportBookkeeping(rewatched, Page);
    Rewatch(PageSpan(rewatched, Page));
    for (std::size_t piece = 0; piece < 12; ++piece) Require(!OnlyRewatchedSince(base + piece * Page, Page, settled), "a driver store dropped from the block's pieces read as only a rewatch");
    GuestArena::GuestArenaReset_nid_postfix(memory, 2 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * Block);
}

void CheckRewatchShowsDriverStores() {
    for (const bool possible : {false, true}) CheckRewatchShowsDriverStore(possible, false);
}

void CheckPrivateRewatchShowsDriverStores() {
    for (const bool possible : {false, true}) CheckRewatchShowsDriverStore(possible, true);
}

void CheckRewatchImportPages() {
    CheckRewatchKeepsStoreToWatchedPageBeside();
    CheckRewatchKeepsDriverStore();
    CheckRewatchWholeBlockImport();
    CheckRewatchImportTail();
    CheckRewatchUnalignedImport();
    CheckRewatchImportBesideUnwatchedImport();
    CheckRewatchIsNotListedAsAStore();
    std::string failures;
    for (const auto check : {&CheckRewatchesOfOneBlockAreNotListed, &CheckRewatchBeforeSecondUnwatchIsListed, &CheckUnwatchKeepsRewatchOfOtherPages, &CheckUnwatchKeepsRewatchProofOfOtherPages, &CheckUnwatchedStoreIsToldFromWatchedStore, &CheckStoreWhileUnwatchedIsListedAfterRewatch, &CheckStoreBesideWatchedPageIsListedAfterRewatch, &CheckStoreWhileUnwatchedIsListedAfterPrivateRewatch, &CheckStoredBlockStaysComparableAfterRewatch, &CheckStoredBlockStaysComparableAfterPrivateRewatch, &CheckPrivateRewatchProvesOnlyWatchedStores, &CheckRefusedPrivateRewatchKeepsStore, &CheckThrowingPrivateRewatchKeepsStore, &CheckPrivateRewatchHonorsExplicitUnwatch, &CheckRewatchShowsDriverStores, &CheckPrivateRewatchShowsDriverStores}) {
        try {
            check();
        } catch (const std::exception& error) {
            failures += std::string(failures.empty() ? "" : "; ") + error.what();
        }
    }
    Require(failures.empty(), failures);
}

void CheckRewatchedDirectMemoryComparedWhenShared() {
    constexpr std::size_t bytes = 2 * Block;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * bytes, Block));
    Require(memory != nullptr, "cannot reserve the compared sharing fixture");
    struct Cleanup {
        std::uint8_t* memory;
        HANDLE section = nullptr;
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(memory, 2 * bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * bytes);
            if (section == nullptr) return;
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
    } cleanup{memory};
    cleanup.section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(cleanup.section != nullptr, "cannot create the compared sharing backing");
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto native = [](const std::uint8_t* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "cannot query the compared sharing fixture");
        return info;
    };
    GuestArena::GuestArenaMapDirect_nid_postfix(memory, bytes, cleanup.section, 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_PRIVATE && Watched(base, bytes), "the direct memory is not resident and watched");
    Unwatch(base, Block);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> imported{{{base, base + Block}}};
    Rewatch(imported);
    Require(Watched(base, Block), "the rewatched direct memory is not watched");
    BumpCollectEpoch();
    Require(CollectWritesUncached(base, Block) != 0, "rewatched resident direct memory is not collected");
    GuestArena::GuestArenaMapDirect_nid_postfix(memory + bytes, bytes, cleanup.section, 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_MAPPED && native(memory + bytes).Type == MEM_MAPPED, "a second mapping kept the direct memory resident");
    BumpCollectEpoch();
    Require(CollectWritesUncached(base, Block) == 0 && CollectWritesUncached(base + bytes, Block) == 0, "rewatched direct memory was collected once shared");
    Require(native(memory).Protect == PAGE_READWRITE && native(memory + bytes).Protect == PAGE_READWRITE, "rewatched direct memory was armed once shared");
    memory[8] = 0x5a;
    Require(memory[bytes + 8] == 0x5a, "the second mapping does not see a store into the first");
    Require(CollectWritesUncached(base + Block, Block) != 0, "shared direct memory that never left the watch stopped being collected");
    std::cout << "rewatched direct memory: compared once shared, not armed; other shared direct memory still collected\n";
}

void CheckPrivateRewatchRefusesSharedDirectMemory() {
    constexpr std::size_t bytes = 2 * Block;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * bytes, Block));
    Require(memory != nullptr, "cannot reserve the shared private rewatch fixture");
    struct Cleanup {
        std::uint8_t* memory;
        HANDLE section = nullptr;
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(memory, 2 * bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * bytes);
            if (section == nullptr) return;
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
    } cleanup{memory};
    cleanup.section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(cleanup.section != nullptr, "cannot create the shared private rewatch backing");
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto native = [](const std::uint8_t* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "cannot query the shared private rewatch fixture");
        return info;
    };
    GuestArena::GuestArenaMapDirect_nid_postfix(memory, bytes, cleanup.section, 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_PRIVATE && Watched(base, bytes), "the direct memory is not resident and watched");
    UnwatchImportBookkeeping(base, Block);
    Require(RewatchPrivate(base, Block) && Watched(base, Block), "resident direct memory did not return to the write watch through a private rewatch");
    GuestArena::GuestArenaMapDirect_nid_postfix(memory + bytes, bytes, cleanup.section, 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_MAPPED && native(memory + bytes).Type == MEM_MAPPED, "a second mapping kept the direct memory resident");
    UnwatchImportBookkeeping(base, Block);
    Require(!RewatchPrivate(base, Block), "a private rewatch restored tracking over a shared view");
    Require(!Watched(base, Block), "a refused private rewatch left a shared view watched");
    std::cout << "private rewatch: resident direct memory restored, shared direct memory refused\n";
}

struct ComparedSharing {
    static constexpr std::size_t bytes = 2 * Block;
    std::uint8_t* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * bytes, Block));
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    std::uint64_t base = reinterpret_cast<std::uint64_t>(memory);

    ComparedSharing() {
        Require(memory != nullptr && section != nullptr, "cannot create the compared sharing generation fixture");
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        GuestArena::GuestArenaMapDirect_nid_postfix(memory, bytes, section, 0, PAGE_READWRITE);
        Require(Watched(base, bytes), "the compared sharing generation fixture is not watched");
        Unwatch(base, Block);
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> imported{{{base, base + Block}}};
        Rewatch(imported);
        Require(Watched(base, Block), "the rewatched direct memory of the generation fixture is not watched");
        BumpCollectEpoch();
        Require(CollectWritesUncached(base, Block) != 0, "rewatched resident direct memory of the generation fixture is not collected");
    }
    ~ComparedSharing() {
        GuestArena::GuestArenaReset_nid_postfix(memory, 2 * bytes);
        GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * bytes);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }
    ComparedSharing(const ComparedSharing&) = delete;
    ComparedSharing& operator=(const ComparedSharing&) = delete;

    void Share() {
        GuestArena::GuestArenaMapDirect_nid_postfix(memory + bytes, bytes, section, 0, PAGE_READWRITE);
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(memory, &info, sizeof(info)) == sizeof(info) && info.Type == MEM_MAPPED, "a second mapping kept the generation fixture resident");
    }
    std::uint64_t Collect(std::uint64_t address) {
        BumpCollectEpoch();
        return CollectWrites(address, Block);
    }
};

void CheckComparedSharingGenerations() {
    {
        ComparedSharing fixture;
        fixture.Share();
        const auto neighbour = fixture.base + Block;
        Require(Watched(fixture.base, ComparedSharing::bytes), "the compared block and its neighbour are not both covered");
        Require(fixture.Collect(fixture.base) == 0 && fixture.Collect(neighbour) != 0, "only the neighbour of shared compared memory should be collected");
        const auto since = TrackerGeneration();
        fixture.memory[Block + 8] = 0x5a;
        Require(fixture.memory[ComparedSharing::bytes + Block + 8] == 0x5a, "the second mapping does not see the store beside compared memory");
        std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
        const std::vector<std::pair<std::uint64_t, std::uint64_t>> stored{{neighbour, neighbour + 4096}};
        const auto next = CollectWrittenBlocks(fixture.base, ComparedSharing::bytes, since, written);
        Require(written == stored, "a query over shared compared memory and its neighbour did not list exactly the neighbour's store");
        CollectWrittenBlocks(fixture.base, ComparedSharing::bytes, next, written);
        Require(written.empty(), "a query over shared compared memory and its neighbour listed a store already collected");
    }
    {
        ComparedSharing fixture;
        const auto g0 = TrackerGeneration();
        Require(UnchangedSince(fixture.base, Block, g0) && !WrittenSince(fixture.base, Block, g0), "rewatched resident direct memory reads as written before any store");
        fixture.memory[16] = 0x21;
        Require(fixture.Collect(fixture.base) != 0 && !UnchangedSince(fixture.base, Block, g0) && WrittenSince(fixture.base, Block, g0), "a store into rewatched resident direct memory was missed before it was shared");
        const auto cached = TrackerGeneration();
        Require(UnchangedSince(fixture.base, Block, cached), "rewatched resident direct memory reads as changed after its collect");
        fixture.Share();
        fixture.memory[8] = 0x5a;
        Require(fixture.memory[ComparedSharing::bytes + 8] == 0x5a, "the second mapping does not see the store into the generation fixture");
        Require(fixture.Collect(fixture.base) == 0, "rewatched direct memory was collected once shared");
        Require(!UnchangedSince(fixture.base, Block, cached), "a store into rewatched direct memory once shared reads as unchanged since a generation before the sharing");
        Require(WrittenSince(fixture.base, Block, cached), "a store into rewatched direct memory once shared reads as not written since a generation before the sharing");
    }
    {
        ComparedSharing fixture;
        const auto g0 = TrackerGeneration();
        fixture.Share();
        Require(fixture.Collect(fixture.base) == 0, "rewatched direct memory was collected once shared, before any store");
        Require(!UnchangedSince(fixture.base, Block, g0) && WrittenSince(fixture.base, Block, g0), "sharing rewatched direct memory did not report it written once");
        const auto g1 = TrackerGeneration();
        Require(fixture.Collect(fixture.base) == 0 && fixture.Collect(fixture.base) == 0, "rewatched direct memory was collected again once shared");
        std::array<std::uint64_t, 1> generations{g1};
        std::array<std::uint8_t, 1> changed{};
        std::array<std::uint8_t, 1> cpu{};
        Require(!WrittenSince(fixture.base, Block, g1) && ChangedBlocks(fixture.base, Block, generations, changed, cpu) && changed[0] == BlockUnchanged && cpu[0] == 0, "refused collects of shared compared memory reported it written again without a store");
        Require(!UnchangedSince(fixture.base, Block, g1), "shared compared memory read as unchanged since a generation taken after a refused collect");
        const auto neighbour = fixture.Collect(fixture.base + Block);
        const auto spanned = std::max(fixture.Collect(fixture.base), neighbour);
        Require(spanned != 0 && UnchangedSince(fixture.base + Block, Block, spanned), "shared direct memory that never left the watch is not collected beside compared memory");
        fixture.memory[24] = 0x3c;
        Require(fixture.Collect(fixture.base) == 0, "rewatched direct memory was collected once shared, after a store");
        Require(!UnchangedSince(fixture.base, Block, g1), "a store into shared compared memory reads as unchanged since a generation taken after a refused collect");
        Require(!UnchangedSince(fixture.base, Block, spanned), "a store into shared compared memory reads as unchanged since the newest generation of a collect over several ranges");
        Require(fixture.Collect(fixture.base + Block) != 0 && UnchangedSince(fixture.base + Block, Block, spanned), "a refused collect of compared memory made its never-compared neighbour read as changed");
        const std::array<UnchangedQuery, 2> queries{{{fixture.base + Block, Block, spanned}, {fixture.base, Block, spanned}}};
        Require(!UnchangedSinceAll(queries), "a batch of queries over shared compared memory read as unchanged");
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> committed{{{fixture.base, fixture.base + Block}}};
        Require(!UnchangedCommittedSince(committed, spanned), "committed ranges over shared compared memory read as unchanged");
    }
    {
        ComparedSharing fixture;
        fixture.Share();
        const auto neighbour = fixture.Collect(fixture.base + Block);
        Require(neighbour != 0, "shared direct memory that never left the watch was not collected");
        fixture.memory[Block + 8] = 0x47;
        BumpCollectEpoch();
        Require(CollectWrites(fixture.base, 2 * Block) == 0, "a collect over compared memory and its neighbour was not refused");
        const std::array<std::uint64_t, 2> generations{neighbour, neighbour};
        std::array<std::uint8_t, 2> changed{};
        std::array<std::uint8_t, 2> cpu{};
        Require(WrittenSince(fixture.base + Block, Block, neighbour) && ChangedBlocks(fixture.base, 2 * Block, generations, changed, cpu) && changed[1] == BlockWritten && cpu[1] == 1, "a refused collect over compared memory hid a CPU write in its never-compared neighbour");
    }
    std::cout << "shared compared memory: reported written once at the sharing, never unchanged since an older generation, its neighbour still trusted\n";
}

void CheckImportedDirectMemoryComparedWhenShared() {
    constexpr std::size_t bytes = 2 * Block;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * bytes, Block));
    Require(memory != nullptr, "cannot reserve the imported sharing fixture");
    struct Cleanup {
        std::uint8_t* memory;
        HANDLE section = nullptr;
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(memory, 2 * bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, 2 * bytes);
            if (section == nullptr) return;
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
    } cleanup{memory};
    cleanup.section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(cleanup.section != nullptr, "cannot create the imported sharing backing");
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto native = [](const std::uint8_t* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "cannot query the imported sharing fixture");
        return info;
    };
    GuestArena::GuestArenaMapDirect_nid_postfix(memory, bytes, cleanup.section, 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_PRIVATE && Watched(base, bytes), "the imported direct memory is not resident and watched");
    Require(ImportWatched(base, Block, [] { return true; }), "the watched import of resident direct memory failed");
    Require(Watched(base, Block), "a watched import of resident direct memory left the write watch");
    BumpCollectEpoch();
    Require(CollectWritesUncached(base, Block) != 0, "imported resident direct memory is not collected");
    GuestArena::GuestArenaMapDirect_nid_postfix(memory + bytes, bytes, cleanup.section, 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_MAPPED && native(memory + bytes).Type == MEM_MAPPED, "a second mapping kept the imported direct memory resident");
    BumpCollectEpoch();
    Require(CollectWritesUncached(base, Block) == 0 && CollectWritesUncached(base + bytes, Block) == 0, "imported direct memory was collected once shared");
    Require(native(memory).Protect == PAGE_READWRITE && native(memory + bytes).Protect == PAGE_READWRITE, "imported direct memory was armed once shared");
    memory[8] = 0x5a;
    Require(memory[bytes + 8] == 0x5a, "the second mapping does not see a store into the imported first");
    Require(CollectWritesUncached(base + Block, Block) != 0, "shared direct memory that was never imported stopped being collected");
    std::cout << "imported direct memory: compared once shared, not armed; unimported shared direct memory still collected\n";
}

void CheckImportAliasDemotedComparedWhenShared() {
    constexpr std::size_t page = 0x4000;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(5 * Block, Block));
    Require(memory != nullptr, "cannot reserve the import alias fixture");
    struct Cleanup {
        std::uint8_t* memory;
        std::array<HANDLE, 3> sections{};
        std::array<void*, 3> aliases{};
        ~Cleanup() {
            for (const auto alias : aliases) GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
            GuestArena::GuestArenaReset_nid_postfix(memory, 5 * Block);
            GuestArena::GuestArenaRelease_nid_postfix(memory, 5 * Block);
            for (const auto section : sections) {
                if (section == nullptr) continue;
                GuestArena::GuestArenaForgetSection_nid_postfix(section);
                CloseHandle(section);
            }
        }
    } cleanup{memory};
    for (auto& section : cleanup.sections) {
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, Block, nullptr);
        Require(section != nullptr, "cannot create the import alias backing");
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
    }
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto native = [](const std::uint8_t* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "cannot query the import alias fixture");
        return info;
    };
    const auto clearingCollect = [](std::uint64_t address) {
        std::array<void*, 4> pages{};
        std::size_t count = pages.size();
        return GuestArena::GuestArenaCollectWrites_nid_postfix(static_cast<std::uintptr_t>(address), page, pages.data(), &count, true);
    };
    GuestArena::GuestArenaMapDirect_nid_postfix(memory, page, cleanup.sections[0], 0, PAGE_READWRITE);
    Require(native(memory).Type == MEM_PRIVATE && Watched(base, page), "the aliased direct memory is not resident and watched");
    BumpCollectEpoch();
    Require(CollectWritesUncached(base, page) != 0, "resident direct memory is not collected before its import");
    cleanup.aliases[0] = GuestArena::GuestArenaMapAlias_nid_postfix(static_cast<std::uintptr_t>(base), page);
    Require(cleanup.aliases[0] != nullptr && native(memory).Type == MEM_MAPPED, "the import alias did not demote the resident run");
    Require(ImportWatched(base, page, [] { return true; }) && Watched(base, page), "the import of aliased direct memory did not stay watched");
    Require(native(memory).Protect == PAGE_READWRITE, "memory an import's alias demoted was armed by the import");
    Require(!clearingCollect(base), "a clearing collect over memory an import's alias demoted was not refused");
    Require(native(memory).Protect == PAGE_READWRITE, "memory an import's alias demoted was armed by a clearing collect");
    BumpCollectEpoch();
    Require(CollectWritesUncached(base, page) == 0, "memory an import's alias demoted was collected once shared");
    memory[8] = 0x5a;
    Require(static_cast<const std::uint8_t*>(cleanup.aliases[0])[8] == 0x5a, "the import alias does not see a store into the guest view");

    GuestArena::GuestArenaMapDirect_nid_postfix(memory + Block, page, cleanup.sections[1], 0, PAGE_READWRITE);
    GuestArena::GuestArenaMapDirect_nid_postfix(memory + 2 * Block, page, cleanup.sections[1], 0, PAGE_READWRITE);
    Require(native(memory + Block).Type == MEM_MAPPED && native(memory + 2 * Block).Type == MEM_MAPPED, "a second mapping kept the control direct memory resident");
    cleanup.aliases[1] = GuestArena::GuestArenaMapAlias_nid_postfix(static_cast<std::uintptr_t>(base + Block), page);
    Require(cleanup.aliases[1] != nullptr, "the control import alias was refused");
    Require(ImportWatched(base + Block, page, [] { return true; }) && Watched(base + Block, page), "the control import did not stay watched");
    Require(clearingCollect(base + Block), "memory shared by a second mapping before its import alias stopped being collected");
    Require(native(memory + Block).Protect == PAGE_READONLY && native(memory + 2 * Block).Protect == PAGE_READONLY, "memory shared by a second mapping before its import alias was not armed");

    GuestArena::GuestArenaMapDirect_nid_postfix(memory + 3 * Block, page, cleanup.sections[2], 0, PAGE_READWRITE);
    auto* failed = GuestArena::GuestArenaMapAlias_nid_postfix(static_cast<std::uintptr_t>(base + 3 * Block), page);
    Require(failed != nullptr && native(memory + 3 * Block).Type == MEM_MAPPED, "the alias of a failed import did not demote the resident run");
    GuestArena::GuestArenaUnmapAlias_nid_postfix(failed);
    GuestArena::GuestArenaMapDirect_nid_postfix(memory + 4 * Block, page, cleanup.sections[2], 0, PAGE_READWRITE);
    cleanup.aliases[2] = GuestArena::GuestArenaMapAlias_nid_postfix(static_cast<std::uintptr_t>(base + 3 * Block), page);
    Require(cleanup.aliases[2] != nullptr, "the import alias after a second mapping was refused");
    Require(ImportWatched(base + 3 * Block, page, [] { return true; }) && Watched(base + 3 * Block, page), "the import after a second mapping did not stay watched");
    Require(clearingCollect(base + 3 * Block), "memory a second mapping shared after an earlier alias demoted it stopped being collected");
    Require(native(memory + 3 * Block).Protect == PAGE_READONLY && native(memory + 4 * Block).Protect == PAGE_READONLY, "memory a second mapping shared after an earlier alias demoted it was not armed");
    std::cout << "direct memory an import's alias demoted: compared once shared, not armed; memory shared before the alias still collected\n";
}

void CheckResidentDirectMappingReuse() {
    constexpr std::size_t bytes = 5 * Block;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
    Require(memory != nullptr, "cannot reserve the resident remap fixture");
    struct Cleanup {
        std::uint8_t* memory;
        std::array<HANDLE, 3> sections{};
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
            for (const auto section : sections) {
                if (section == nullptr) continue;
                GuestArena::GuestArenaForgetSection_nid_postfix(section);
                CloseHandle(section);
            }
        }
    } cleanup{memory};
    GuestArena::GuestArenaCommit_nid_postfix(memory, 3 * Block, PAGE_READWRITE, 3 * Block);
    GuestArena::GuestArenaCommit_nid_postfix(memory + 3 * Block, 2 * Block, PAGE_READWRITE, 2 * Block);
    Require(Watched(reinterpret_cast<std::uint64_t>(memory), bytes), "the resident remap fixture is not watched");
    for (auto& section : cleanup.sections) {
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, 3 * Block, nullptr);
        Require(section != nullptr, "cannot create the resident remap backing");
    }
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto nativeType = [&](std::size_t offset) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(memory + offset, &info, sizeof(info)) == sizeof(info), "cannot query the resident remap backing");
        return info.Type;
    };
    for (std::size_t use = 0; use < 2; ++use) {
        BumpCollectEpoch();
        const auto before = CollectWrites(base, 3 * Block);
        Require(before != 0, "the backing before a resident remap was not collected");
        Unwatch(base + Block, Block);
        Require(!Watched(base + Block, Block), "the resident remap exclusion was not established");
        const auto outside = CollectWrites(base + 3 * Block, 2 * Block);
        const auto mapping = GuestArena::GuestArenaCommitGeneration_nid_postfix();
        GuestArena::GuestArenaMapDirect_nid_postfix(memory, 3 * Block, cleanup.sections[use], 0, PAGE_READWRITE);
        Require(nativeType(0) == MEM_PRIVATE && nativeType(2 * Block) == MEM_PRIVATE, "the resident remap did not create private memory");
        Require(Watched(base, 3 * Block), "a resident direct remap retained an old import exclusion");
        Require(GuestArena::GuestArenaCommitGeneration_nid_postfix() > mapping, "a resident direct remap reused the mapping generation");
        Require(!UnchangedSince(base, Block, before) && !UnchangedSince(base + 2 * Block, Block, before), "a resident direct remap reused old neighbour stamps");
        Require(UnchangedSince(base + 3 * Block, 2 * Block, outside), "a resident direct remap invalidated memory outside its range");
        const auto after = CollectWritesUncached(base, 3 * Block);
        Require(after > before && UnchangedSince(base, 3 * Block, after), "the resident remap could not establish a current generation");
        memory[Block + 9] = static_cast<std::uint8_t>(0x51 + use);
        CollectWritesUncached(base, 3 * Block);
        Require(!UnchangedSince(base + Block, Block, after), "a CPU store after a resident direct remap was missed");
        std::cout << "resident direct remap " << use << ": private, watched, new mapping generation, CPU store collected\n";
    }
    Unwatch(base, 3 * Block);
    GuestArena::GuestArenaMap_nid_postfix(memory, 3 * Block, cleanup.sections[0], 0, PAGE_READWRITE);
    Require(nativeType(0) == MEM_MAPPED, "the shared remap did not create mapped memory");
    for (std::size_t block = 0; block < 3; ++block) Require(!Watched(base + block * Block, Block), "an ordinary shared remap restored a private import exclusion");
    GuestArena::GuestArenaMapDirect_nid_postfix(memory + 3 * Block, 2 * Block, cleanup.sections[2], 0, PAGE_READWRITE);
    GuestArena::GuestArenaMapDirect_nid_postfix(memory, 3 * Block, cleanup.sections[2], 0, PAGE_READWRITE);
    Require(nativeType(0) == MEM_MAPPED && nativeType(Block) == MEM_MAPPED && nativeType(2 * Block) == MEM_PRIVATE, "the mixed direct remap did not establish shared and private spans");
    Require(!Watched(base, Block) && !Watched(base + Block, Block) && Watched(base + 2 * Block, Block), "the mixed direct remap restored an exclusion outside its new private span");
    std::cout << "resident direct remap controls: shared exclusions retained, only the new private span restored\n";
    Unwatch(base, 3 * Block);
    bool refused = false;
    try {
        GuestArena::GuestArenaMapDirect_nid_postfix(memory, 3 * Block, cleanup.sections[1], 0, 0);
    } catch (const std::system_error& error) {
        Require(error.code().value() == ERROR_INVALID_PARAMETER, "the failed resident remap reported an unexpected error");
        refused = true;
    }
    std::uintptr_t createdBegin = 0;
    std::uintptr_t createdEnd = 0;
    Require(refused && GuestArena::GuestArenaResidentSpan_nid_postfix(base, 1, &createdBegin, &createdEnd), "the failing protection change did not leave a new private span");
    Require(createdBegin == base && createdEnd <= base + 3 * Block && Watched(base, createdEnd - base), "a failed resident remap did not report its completed private span");
    for (auto block = createdEnd; block < base + 3 * Block; block += Block) Require(!Watched(block, Block), "a failed resident remap restored an uncreated span");
    std::cout << "resident direct remap failure: completed private span watched, original mapping error retained\n";
}

void CheckUntrackedHint() {
    constexpr std::size_t bytes = 4 * Block;
    auto* memory = static_cast<volatile std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
    GuestArena::GuestArenaCommit_nid_postfix(const_cast<std::uint8_t*>(memory), bytes, PAGE_READWRITE, 16384);
    struct Cleanup {
        void* memory;
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
        }
    } cleanup{const_cast<std::uint8_t*>(memory)};
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto hinted = base + Block;
    constexpr std::size_t hintedBytes = 2 * Block;
    for (std::size_t offset = 0; offset < bytes; offset += 4096) memory[offset] = 0x11;
    BumpCollectEpoch();
    Require(CollectWrites(base, bytes) != 0 && UntrackedHint(base, bytes) == 0, "watched memory has an untracked hint");
    Unwatch(hinted, hintedBytes);
    const auto stamp = NewestStamp(hinted, hintedBytes);
    const auto first = UntrackedHint(hinted, hintedBytes);
    Require(first != 0, "memory that left the watch has no untracked hint");
    Require(UntrackedHint(base, bytes) == 0 && UntrackedHint(hinted - 4096, 8192) == 0, "a range with watched blocks has an untracked hint");
    std::array<std::uint8_t, 64> host{};
    Require(UntrackedHint(reinterpret_cast<std::uint64_t>(host.data()), host.size()) == 0, "memory outside the arena has an untracked hint");
    Require(!Watched(hinted, hintedBytes) && CollectWrites(hinted, hintedBytes) == 0 && !UnchangedSince(hinted, hintedBytes, TrackerGeneration()), "a hinted range reads as tracked");
    std::array<std::uint64_t, 2> generations{first, first};
    std::array<std::uint8_t, 2> changed{};
    Require(!ChangedBlocks(hinted, hintedBytes, generations, changed), "a hinted range uses block stamps");
    for (unsigned epoch = 0; epoch < 8; ++epoch) {
        BumpCollectEpoch();
        Require(UntrackedHint(hinted, hintedBytes) == first, "an untracked hint moved without a store");
    }
    memory[Block + 3 * 16384 + 8] ^= 1;
    Require(UntrackedHint(hinted, hintedBytes) == first, "an untracked hint was walked twice in one epoch");
    BumpCollectEpoch();
    const auto stored = UntrackedHint(hinted, hintedBytes);
    Require(stored > first, "a CPU store into a hinted range did not move its hint");
    Require(UntrackedHint(hinted + Block, Block) == first, "a CPU store moved the hint of another block");
    BumpCollectEpoch();
    Require(UntrackedHint(hinted, hintedBytes) == stored, "an untracked hint moved again without a store");
    memory[Block + 8] = memory[Block + 8];
    BumpCollectEpoch();
    const auto rewritten = UntrackedHint(hinted, hintedBytes);
    Require(rewritten > stored, "a store of the bytes already there did not move the hint");
    std::thread([&] { memory[2 * Block + 5 * 4096] ^= 1; }).join();
    BumpCollectEpoch();
    const auto threaded = UntrackedHint(hinted, hintedBytes);
    Require(threaded > rewritten, "a store from another thread did not move the hint");
    Require(UntrackedHint(hinted + Block, Block) == threaded && UntrackedHint(hinted, Block) == rewritten, "a walk stamped a store into the wrong block");
    Require(NewestStamp(hinted, hintedBytes) == stamp, "untracked hint walks advanced the block stamps");
    Unwatch(hinted, hintedBytes);
    BumpCollectEpoch();
    Require(UntrackedHint(hinted, hintedBytes) == threaded, "unwatching a hinted range again moved its hint");
    Unwatch(base, Block);
    const auto own = UntrackedHint(base, Block);
    Require(own > threaded && UntrackedHint(hinted, hintedBytes) == threaded, "a range leaving the watch did not start a hint of its own");
    GuestArena::GuestArenaReset_nid_postfix(const_cast<std::uint8_t*>(memory) + Block, hintedBytes);
    GuestArena::GuestArenaCommit_nid_postfix(const_cast<std::uint8_t*>(memory) + Block, hintedBytes, PAGE_READWRITE, 16384);
    BumpCollectEpoch();
    const auto fresh = CollectWrites(hinted, hintedBytes);
    Require(Watched(hinted, hintedBytes) && fresh != 0 && UnchangedSince(hinted, hintedBytes, fresh), "fresh backing of a hinted range is not watched");
    memory[Block + 8] = 0x5a;
    BumpCollectEpoch();
    Require(UntrackedHint(hinted, hintedBytes) == 0, "watched fresh backing has an untracked hint");
    CollectWritesUncached(hinted, hintedBytes);
    Require(!UnchangedSince(hinted, Block, fresh), "an untracked hint walk took a CPU store from watched memory");
    Unwatch(hinted, hintedBytes);
    Require(UntrackedHint(hinted, hintedBytes) > own, "fresh backing leaving the watch did not start a new hint");
}

std::uint64_t ChildHostHole() {
    std::uintptr_t arena = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arena, &arenaBytes);
    return (arena + arenaBytes / 2) & ~(std::uint64_t{Block} - 1);
}

std::uint64_t ProbedHostHole() {
    std::uintptr_t arena = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arena, &arenaBytes);
    return arena + ((arenaBytes / 2) & ~((std::uint64_t{1} << 32u) - 1));
}

void CheckHostHoleInChild(const wchar_t* mode, std::uint64_t hole) {
    std::array<wchar_t, 32768> executable{};
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    Require(length != 0 && length < executable.size(), "cannot name the test executable");
    const std::wstring command = L"\"" + std::wstring(executable.data(), length) + L"\" " + mode;
    std::vector<wchar_t> commandLine(command.begin(), command.end());
    commandLine.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    Require(CreateProcessW(executable.data(), commandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &process) != 0, "cannot create the host-hole child");
    const bool reserved = VirtualAllocEx(process.hProcess, reinterpret_cast<void*>(hole), Block, MEM_RESERVE, PAGE_NOACCESS) != nullptr;
    const bool resumed = reserved && ResumeThread(process.hThread) != static_cast<DWORD>(-1);
    const bool exited = resumed && WaitForSingleObject(process.hProcess, 60000) == WAIT_OBJECT_0;
    if (!exited) {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, INFINITE);
    }
    DWORD exitCode = 1;
    const bool reported = GetExitCodeProcess(process.hProcess, &exitCode) != 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Require(reserved, "cannot reserve a host range in the child's arena interval");
    Require(resumed, "cannot resume the host-hole child");
    Require(exited, "the host-hole child did not exit");
    Require(reported && exitCode == 0, "the host-hole child failed");
}

bool ScanHostRegions(const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& regions, std::uintptr_t start, std::size_t bytes) {
    for (const auto& [regionStart, regionEnd] : regions) {
        if (regionStart < start + bytes && start < regionEnd) return true;
    }
    return false;
}

void CheckHostRegionIndex(bool needRegions) {
    const bool expectIndex = std::getenv("APS5_NO_HOST_REGION_INDEX") == nullptr;
    Require(GuestArena::GuestArenaHostRegionIndexActive_nid_no_patch() == expectIndex, "the host region index does not follow its switch");
    const auto count = GuestArena::GuestArenaHostRegions_nid_no_patch(nullptr, 0);
    std::vector<std::uintptr_t> flat(2 * count);
    Require(GuestArena::GuestArenaHostRegions_nid_no_patch(flat.data(), count) == count, "the host region list changed while it was read");
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> regions;
    for (std::size_t index = 0; index < count; ++index) regions.emplace_back(flat[2 * index], flat[2 * index + 1]);
    Require(!needRegions || !regions.empty(), "the arena has no host region to check");
    std::size_t touching = 0;
    for (std::size_t first = 0; first < regions.size(); ++first) {
        for (std::size_t second = 0; second < regions.size(); ++second) touching += regions[first].second == regions[second].first;
    }
    const auto compare = [&](std::uintptr_t start, std::size_t bytes) {
        Require(GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(start, bytes) == ScanHostRegions(regions, start, bytes), "the host region test differs from a scan of the region list");
    };
    std::vector<std::uintptr_t> edges;
    for (const auto& [regionStart, regionEnd] : regions) {
        for (const std::uintptr_t offset : {std::uintptr_t{0}, std::uintptr_t{1}, std::uintptr_t{2}}) {
            for (const auto edge : {regionStart, regionEnd}) {
                edges.push_back(edge + offset);
                edges.push_back(edge - offset);
            }
        }
        edges.push_back(regionStart + (regionEnd - regionStart) / 2);
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    const auto stride = edges.size() / 500 + 1;
    const std::array<std::size_t, 9> sizes{0, 1, 2, 4096, Block, std::size_t{1} << 20, std::size_t{1} << 32, std::size_t{1} << 40, std::numeric_limits<std::size_t>::max()};
    for (std::size_t index = 0; index < edges.size(); index += stride) {
        for (const auto bytes : sizes) {
            compare(edges[index], bytes);
            compare(edges[index] - bytes, bytes);
            compare(edges[index] - bytes, bytes + 1);
        }
        for (std::size_t other = 0; other < edges.size(); other += stride) compare(edges[index], static_cast<std::size_t>(edges[other] - edges[index]));
    }
    std::mt19937_64 random(0x4e6f);
    for (unsigned query = 0; query < 200000; ++query) {
        std::uintptr_t start = random() % (std::uintptr_t{1} << 47);
        if (!edges.empty() && random() % 2 == 0) start = edges[random() % edges.size()] + random() % 5 - 2;
        const std::size_t bytes = random() % 8 == 0 ? random() : (std::size_t{1} << (random() % 41)) + random() % 3;
        compare(start, bytes);
    }
    std::cout << "host region index: " << regions.size() << " regions, " << touching << " touching pairs, index " << (expectIndex ? "on" : "off") << "\n";
}

void CheckHostHole() {
    CheckHostRegionIndex(true);
    constexpr std::size_t bytes = 64;
    const auto hole = ChildHostHole();
    Require(GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(hole, bytes), "the range reserved before the arena is not an arena host region");
    const auto before = TrackerGeneration();
    Require(!Watched(hole, bytes), "an arena host hole reads as watched");
    Require(CollectWrites(hole, bytes) == 0 && CollectWritesUncached(hole, bytes) == 0, "an arena host hole was collected");
    auto* watched = static_cast<std::uint8_t*>(AllocateWatched(Block, true));
    struct Cleanup {
        void* memory;
        ~Cleanup() { GuestArena::GuestArenaRelease_nid_postfix(memory, Block); }
    } cleanup{watched};
    const auto base = reinterpret_cast<std::uint64_t>(watched);
    for (unsigned epoch = 0; epoch < 2; ++epoch) {
        BumpCollectEpoch();
        watched[7] ^= 1;
        Require(CollectWrites(base + 7, 1) != 0, "a warm host-hole check could not collect its watched range");
        for (unsigned repeat = 0; repeat < 3; ++repeat) {
            Require(CollectWrites(base + 7, 1) != 0, "a warm host-hole check lost its watched range");
            Require(CollectWrites(hole, bytes) == 0, "a repeated host-hole query hit a collect memo");
            Require(CollectWrites(hole + 7, 1) == 0, "a page-rounded host-hole query hit a collect memo");
        }
    }
    Require(StoredOver(hole, bytes, before), "an arena host hole reads as not stored over");
    Require(!UnchangedSince(hole, bytes, before), "an arena host hole reads as unchanged");
    const std::array queries{UnchangedQuery{hole, bytes, before}};
    Require(!UnchangedSinceAll(queries), "an arena host hole reads as unchanged in a batch");
    Require(!UnchangedSinceCollected(hole, bytes, before), "an arena host hole reads as unchanged since a collect");
    Require(MarkWritten(hole, bytes) == 0, "a driver store into an arena host hole is stamped");
    Require(StoreOwnBytes(hole, bytes, [] {}) == 0, "an own store into an arena host hole is stamped");
    Require(!WrittenSince(hole, bytes, before), "an arena host hole reads its stamps as written");
    std::array<std::uint64_t, 1> generations{before};
    std::array<std::uint8_t, 1> changed{};
    std::array<std::uint8_t, 1> cpu{};
    Require(!ChangedBlocks(hole, bytes, generations, changed, cpu) && changed[0] == BlockWritten && cpu[0] == 1, "an arena host hole uses block stamps");
    bool imported = false;
    Require(ImportWatched(hole, bytes, [&] {
        imported = true;
        return true;
    }) && imported, "an import into an arena host hole did not run");
    Require(!Watched(hole, bytes), "an import made an arena host hole watched");
}

std::uint64_t failedCollectBegin = 0;
std::uint64_t failedCollectEnd = 0;
std::uint64_t unwatchHookBegin = 0;
std::uint64_t unwatchHookEnd = 0;
bool unwatchHookProven = true;

void RecordUnwatch(std::uint64_t address, std::size_t bytes) {
    unwatchHookBegin = address;
    unwatchHookEnd = address + bytes;
    unwatchHookProven = UnwatchWritesProven();
}

bool FailFreshCollect(std::uintptr_t address, std::size_t bytes, void (*)(void*, std::uintptr_t, std::uintptr_t), void*) {
    failedCollectBegin = address;
    failedCollectEnd = address + bytes;
    return false;
}

#ifdef _WIN32
std::uint64_t failedCollectInterleavingAddress = 0;
std::uint64_t failedCollectInterleavingOrder = 0;
std::uint64_t failedCollectInterleavingProof = 0;
bool failedCollectInterleavingCalled = false;
bool failedCollectInterleavingFailed = false;

void MarkDuringFailedCollectUnwatch(std::uint64_t address, std::size_t bytes) {
    failedCollectInterleavingCalled = true;
    SetUnwatchHook(nullptr);
    try {
        Unwatch(address, bytes);
        failedCollectInterleavingProof = MarkPossiblyWritten(failedCollectInterleavingAddress, 4, failedCollectInterleavingOrder);
    } catch (...) {
        failedCollectInterleavingFailed = true;
    }
}
#endif

void CheckFailedCollectUnwatch() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 3 * Block);
    Require(Watched(base + Block, Block), "the probe block was not watched");
    SetFreshCollectHook(&FailFreshCollect);
    SetUnwatchHook(&RecordUnwatch);
    const auto stored = MarkWritten(base + Block + 0x8000, 4);
    SetFreshCollectHook(nullptr);
    SetUnwatchHook(nullptr);
    Require(stored == 0, "a failed fresh collect produced trusted stamps");
    Require(!Watched(base + Block, Block), "a failed collect left its block watched");
    Require(Watched(base, Block) && Watched(base + 2 * Block, Block), "a failed collect unwatched unrelated blocks");
    Require(failedCollectBegin == base + Block && failedCollectEnd == base + 2 * Block, "the failed fresh collect did not cover its block");
    Require(unwatchHookBegin <= base + Block && unwatchHookEnd >= base + 2 * Block, "a failed collect did not run the unwatch hook over its block");
    Require(!unwatchHookProven, "a failed collect ran the unwatch hook as if the CPU writes to its block were proven");
}

struct CpuWritePinProbe;
CpuWritePinProbe* cpuWritePinProbe = nullptr;

struct CpuWritePinProbe {
    std::uint64_t address;
    std::uint64_t unrelated;
    std::atomic<bool> entered{false};
    std::atomic<bool> waited{false};
    std::atomic<bool> passed{false};
    std::atomic<bool> unrelatedPassed{false};
    std::atomic<bool> failed{false};
    std::thread mutation;
    std::thread other;

    void Join() {
        if (mutation.joinable()) mutation.join();
        if (other.joinable()) other.join();
    }

    ~CpuWritePinProbe() {
        Join();
        GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
        cpuWritePinProbe = nullptr;
    }
};

bool ObserveCpuWritePin(std::uintptr_t address, std::size_t bytes) {
    auto& probe = *cpuWritePinProbe;
    if (address <= probe.address && probe.address < address + bytes) probe.waited.store(true);
    std::this_thread::yield();
    return false;
}

void CheckCpuWritePinDuringStore(std::uint64_t address, std::size_t bytes) {
    auto& probe = *cpuWritePinProbe;
    if (address != probe.address || bytes != 4 || probe.entered.exchange(true)) return;
    const auto attempt = [&](std::uint64_t target, std::atomic<bool>& passed) {
        try {
            GuestAllocations::Mutation mutation;
            mutation.RequireUnpinned(reinterpret_cast<const void*>(target), 4);
            passed.store(true);
        } catch (const std::exception&) {
            probe.failed.store(true);
        }
    };
    probe.mutation = std::thread(attempt, probe.address, std::ref(probe.passed));
    probe.other = std::thread(attempt, probe.unrelated, std::ref(probe.unrelatedPassed));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((!probe.unrelatedPassed.load() || (!probe.waited.load() && !probe.passed.load())) && !probe.failed.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(!probe.failed.load(), "the CPU store mutation probe threw");
    Require(probe.unrelatedPassed.load(), "a CPU store pinned an unrelated registered range");
    Require(probe.waited.load() && !probe.passed.load(), "a mapping mutation passed its unmap gate during an executing CPU store");
}

void CheckCpuWritePin() {
    auto* memory = static_cast<std::byte*>(AllocateWatched(4 * Block));
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    struct Cleanup {
        std::byte* memory;
        ~Cleanup() {
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(memory);
                mutation.Remove(memory + Block);
                mutation.Remove(memory + 3 * Block);
            }
            GuestArena::GuestArenaReset_nid_postfix(memory, 4 * Block);
            GuestArena::GuestArenaRelease_nid_postfix(memory, 4 * Block);
        }
    } cleanup{memory};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(memory, Block, true, true, true);
        mutation.Add(memory + Block, Block, true, true, true);
        mutation.Add(memory + 3 * Block, Block, true, true, true);
    }
    const auto check = [&](std::uint64_t begin, std::size_t bytes, std::uint64_t target, std::uint64_t unrelated, bool throws) {
        CpuWritePinProbe probe{target, unrelated};
        cpuWritePinProbe = &probe;
        GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&ObserveCpuWritePin);
        const std::vector<std::byte> value(bytes, std::byte{0x6a});
        bool threw = false;
        try {
            StoreOwnBytes(begin, bytes, [&] {
                CheckCpuWritePinDuringStore(probe.address, 4);
                if (throws) throw std::logic_error("synthetic CPU store refusal");
                std::memcpy(reinterpret_cast<void*>(begin), value.data(), bytes);
            });
        } catch (const std::logic_error&) {
            threw = true;
        }
        probe.Join();
        Require(threw == throws, "the CPU store changed its callback exception");
        Require(probe.entered.load() && probe.waited.load() && probe.passed.load() && probe.unrelatedPassed.load() && !probe.failed.load(), "the CPU store did not release exactly its mapping after the write");
        if (!throws) Require(std::memcmp(reinterpret_cast<const void*>(begin), value.data(), bytes) == 0, "the pinned CPU store did not reach guest memory");
    };
    check(base + 32, 4, base + 32, base + Block, false);
    check(base, Block, base + 32, base + Block, false);
    check(base, 3 * Block, base + 32, base + 3 * Block, false);
    check(base, 3 * Block, base + Block + 32, base + 3 * Block, false);
    check(base + 32, 4, base + 32, base + Block, true);
    const std::array<std::byte, 4> value{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    Write(base, value, 4);
    const std::array<std::byte, 4> original{};
    WriteChanged(base + Block, value, original);
    constexpr std::uint64_t label = 0x123456789abcdef0;
    AgcDriverStoreGuestLabel_nid_postfix(reinterpret_cast<std::uint64_t*>(memory + 16), label);
    Require(*reinterpret_cast<const std::uint64_t*>(memory + 16) == label, "a pinned host label store did not reach guest memory");
    bool refused = false;
    try {
        Write(base + 1, value, 4);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "a misaligned CPU write was accepted");
    {
        GuestAllocations::Mutation mutation;
        mutation.RequireUnpinned(memory, 4 * Block);
    }
    Require(std::memcmp(memory, value.data(), value.size()) == 0 && std::memcmp(memory + Block, value.data(), value.size()) == 0, "a checked CPU write did not reach guest memory");
    std::cout << "CPU stores pin both intersecting mappings, exclude adjacent ranges and release pins after success or refusal\n";
}
#endif

void CheckVersionRanges() {
    constexpr std::size_t count = 80;
    constexpr auto bytes = count * Block;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(bytes, true));
    struct Cleanup {
        void* memory;
        ~Cleanup() {
#ifdef _WIN32
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
#else
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, bytes);
            munmap(memory, bytes);
#endif
        }
    } cleanup{memory};
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    Require(UnchangedSince(base, bytes, TrackerGeneration()), "a new range has newer version stamps");
    std::memset(memory, 17, bytes);
    const auto initial = CollectWritesUncached(base, bytes);
    Require(initial != 0, "version ranges could not be collected");
    struct Write { std::size_t block; std::uint64_t generation; std::size_t begin; std::size_t end; };
    std::vector<Write> history;
    std::vector<std::uint64_t> checkpoints{initial};
    std::uint32_t random = 0x61387a29;
    const auto next = [&] { random = random * 1664525u + 1013904223u; return random; };
    const auto blocksUnchanged = [&](const UnchangedQuery& query) {
        for (const auto& write : history) {
            const auto begin = base + write.block * Block;
            if (write.generation > query.generation && begin < query.address + query.bytes && query.address < begin + Block) return false;
        }
        return true;
    };
    const auto bytesUnchanged = [&](const UnchangedQuery& query) {
        for (const auto& write : history) {
            const auto begin = base + write.block * Block + write.begin;
            const auto end = base + write.block * Block + write.end;
            if (write.generation > query.generation && begin < query.address + query.bytes && query.address < end) return false;
        }
        return true;
    };
    for (unsigned step = 0; step < 512; ++step) {
        const auto block = step < 3 ? step : next() % count;
        std::uint64_t generation;
        Write write{block, 0, 13, 17};
        if (step % 3 == 0) {
            memory[block * Block + 9] ^= 1;
            generation = CollectWritesUncached(base + block * Block, Block);
            write.begin = 0;
            write.end = 4096;
        } else if (step % 7 == 1) {
            generation = MarkWritten(base + block * Block, Block);
            write.begin = 0;
            write.end = Block;
        } else generation = MarkWritten(base + block * Block + 13, 4);
        Require(generation > checkpoints.back(), "version range write did not advance the tracker");
        write.generation = generation;
        history.push_back(write);
        checkpoints.push_back(generation);
        for (unsigned check = 0; check < 16; ++check) {
            std::array<UnchangedQuery, 3> queries;
            bool all = true;
            for (auto& query : queries) {
                const auto offset = next() % bytes;
                query = {base + offset, 1 + next() % (bytes - offset), checkpoints[next() % checkpoints.size()]};
                const auto same = UnchangedSince(query.address, query.bytes, query.generation);
                Require(!same || bytesUnchanged(query), "version range reads as unchanged over a newer write in it");
                Require(same || !blocksUnchanged(query), "version range reads as changed while its blocks are unchanged");
                all = all && same;
            }
            Require(UnchangedSinceAll(queries) == all, "batched version ranges disagree with the single ranges");
        }
    }
    Require(!UnchangedSince(base, bytes, 0), "an unknown generation was accepted");
    Require(UnchangedSince(base, bytes, checkpoints.back()), "the latest checkpoint was rejected");
}

void CheckCollectBoundaries() {
    constexpr std::size_t bytes = 3 * Block;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(bytes));
    struct Cleanup {
        void* memory;
        ~Cleanup() {
#ifdef _WIN32
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
#else
            Unwatch(reinterpret_cast<std::uint64_t>(memory), bytes);
            munmap(memory, bytes);
#endif
        }
    } cleanup{memory};
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 17, bytes);
    bool unboundedObserved = false;
    std::thread observer([&] {
        const auto before = CollectWrites(base + 7, 1);
        memory[7] = 19;
        const auto after = CollectWrites(base + 7, 1);
        unboundedObserved = before != 0 && after > before && !UnchangedSince(base + 7, 1, before);
    });
    observer.join();
    Require(unboundedObserved, "a thread without collect epochs reused a stale observation");
    for (const auto offset : {7u, 4096u + 3u, static_cast<unsigned>(Block - 8), static_cast<unsigned>(Block + 3)}) {
        BumpCollectEpoch();
        const auto before = CollectWrites(base + offset, 16);
        Require(before != 0, "an epoch lost watched coverage");
        memory[offset] ^= 1;
        BumpCollectEpoch();
        Require(CollectWrites(base + offset, 16) > before && !UnchangedSince(base + offset, 16, before), "a new epoch missed a CPU write");
        const auto observed = TrackerGeneration();
        memory[offset + 1] ^= 1;
        Require(CollectWritesUncached(base + offset, 16) > observed && !UnchangedSince(base + offset, 16, observed), "an uncached observation reused an epoch result");
        const auto stored = MarkWritten(base + offset + 2, 1);
        Require(CollectWrites(base + offset, 16) >= stored && !UnchangedSince(base + offset, 16, observed), "a memoized observation hid a driver write");
    }
#ifndef _WIN32
    BumpCollectEpoch();
    Require(CollectWrites(base, 1) != 0, "initial partial-block observation failed");
    Unwatch(base + 4096, 4096);
    Require(CollectWrites(base + 4096, 1) == 0, "an unwatched neighbor retained an epoch observation");
    BumpCollectEpoch();
    const auto before = CollectWrites(base, 16);
    Require(before != 0, "an unwatched neighbor prevented collecting a watched prefix");
    memory[0] ^= 1;
    BumpCollectEpoch();
    Require(CollectWrites(base, 16) > before && !UnchangedSince(base, 16, before), "partial-block collection missed a CPU write");
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory + 4096, 4096);
    Require(CollectWrites(base + 4096, 1) != 0, "a re-registered neighbor stayed unwatched");
#endif
}
}

#ifdef _WIN32
void CheckFailedCollectKeepsTheWritesItReset() {
    constexpr std::size_t bytes = 2 * Block;
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
    Require(memory != nullptr, "cannot allocate the failed collect test memory");
    struct Cleanup {
        std::uint8_t* memory;
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
        }
    } cleanup{memory};
    GuestArena::GuestArenaCommit_nid_postfix(memory, bytes, PAGE_READWRITE, Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 17, bytes);
    BumpCollectEpoch();
    const auto before = CollectWrites(base, Block);
    Require(before != 0, "a collect over the first private allocation failed");
    static_cast<volatile std::uint8_t*>(memory)[3 * 4096 + 8] = 19;
    Require(VirtualFree(memory + Block, Block, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER) != 0, "cannot release the second private allocation behind the mappings");
    BumpCollectEpoch();
    Require(CollectWrites(base, bytes) == 0, "a collect over a private allocation released behind the mappings succeeded");
    Require(WrittenSince(base, Block, before) && !UnchangedSince(base, Block, before), "a collect that failed after resetting a CPU write hid that write");
}

void CheckWidenedCollectBesideUncommittedPages() {
    constexpr std::size_t reserved = std::size_t{1} << 30;
    constexpr std::size_t committed = Block - 4 * 4096;
    void* range = GuestArena::GuestArenaAllocate_nid_postfix(reserved, Block);
    struct Cleanup {
        void* range;
        ~Cleanup() {
            GuestArena::GuestArenaReset_nid_postfix(range, reserved);
            GuestArena::GuestArenaRelease_nid_postfix(range, reserved);
        }
    } cleanup{range};
    void* memory = static_cast<std::uint8_t*>(range) + reserved - Block;
    MEMORY_BASIC_INFORMATION tail{};
    Require(VirtualQuery(static_cast<std::uint8_t*>(memory) + committed, &tail, sizeof(tail)) == sizeof(tail) && tail.State == MEM_RESERVE, "the test block's tail is not a placeholder");
    GuestArena::GuestArenaCommit_nid_postfix(memory, committed, PAGE_READWRITE, committed);
    Require(VirtualQuery(static_cast<std::uint8_t*>(memory) + committed, &tail, sizeof(tail)) == sizeof(tail) && tail.State == MEM_RESERVE, "committing the test block's head committed its tail");
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 17, committed);
    BumpCollectEpoch();
    const auto before = CollectWrites(base + 4096, 64);
    Require(before != 0, "a collect beside uncommitted pages of its block failed");
    bytes[4096 + 8] = 19;
    BumpCollectEpoch();
    const auto after = CollectWrites(base + 4096, 64);
    Require(after > before && !UnchangedSince(base + 4096, 64, before), "a collect beside uncommitted pages missed a CPU write");
    bytes[4096 + 8] = 23;
    BumpCollectEpoch();
    Require(CollectWrites(base, Block) == 0, "a collect over uncommitted pages was not refused");
    const std::array<std::uint64_t, 1> generations{after};
    std::array<std::uint8_t, 1> changed{};
    std::array<std::uint8_t, 1> cpu{};
    Require(!UnchangedSince(base, Block, after) && WrittenSince(base, Block, after), "a refused collect hid a CPU write beside the uncommitted pages it could not walk");
    Require(ChangedBlocks(base, Block, generations, changed, cpu) && changed[0] == BlockWritten && cpu[0] == 1, "a refused collect left a CPU-written block reading as unchanged");
}

void CheckRefusedCollectBesideInaccessibleView() {
    constexpr std::size_t bytes = 4 * Block;
    constexpr std::size_t viewBytes = 16384;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr, "cannot create the inaccessible view backing");
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
    Require(memory != nullptr, "cannot allocate the inaccessible view address");
    struct Cleanup {
        std::uint8_t* memory;
        HANDLE section;
        ~Cleanup() {
            GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(memory) + Block, viewBytes, PAGE_READWRITE);
            GuestArena::GuestArenaReset_nid_postfix(memory, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, bytes);
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
    } cleanup{memory, section};
    GuestArena::GuestArenaMap_nid_postfix(memory, bytes, section, 0, PAGE_READWRITE);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* view = static_cast<volatile std::uint8_t*>(memory);
    BumpCollectEpoch();
    const auto before = CollectWritesUncached(base, bytes);
    Require(before != 0, "the shared views were not collected");
    view[8] = 1;
    view[Block + 8] = 2;
    view[2 * Block + 8] = 3;
    GuestArena::GuestArenaSetProtection_nid_postfix(base + Block, viewBytes, PAGE_NOACCESS);
    BumpCollectEpoch();
    Require(CollectWrites(base, bytes) == 0, "a collect over an inaccessible view was not refused");
    Require(WrittenSince(base, Block, before) && WrittenSince(base + 2 * Block, Block, before), "a refused collect hid CPU writes on either side of an inaccessible view");
    Require(WrittenSince(base + Block, Block, before), "a refused collect hid the CPU write and protection change of a view that became inaccessible");
    Require(UnchangedSince(base + 3 * Block, Block, before), "a refused collect stamped a block nothing wrote");
    const auto settled = TrackerGeneration();
    BumpCollectEpoch();
    Require(CollectWrites(base, bytes) == 0 && UnchangedSince(base, 3 * Block, settled), "a second refused collect stamped blocks the first had already collected");
}
#endif

void CheckImportWindow() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, 3 * Block);
    const auto synced = CollectWritesUncached(base, 3 * Block);
    Require(synced != 0, "the import window block is not collected");
    Require(ImportWatched(base, 3 * Block, [&] {
        bytes[0x100] = 0x11;
        bytes[Block + 0x2000] = 0x22;
        return true;
    }, true, false), "the import window import failed");
    Require(Watched(base, 3 * Block), "an import window left its range unwatched");
    const std::array<std::uint64_t, 3> generations{synced, synced, synced};
    std::array<std::uint8_t, 3> changed{};
    std::array<std::uint8_t, 3> cpu{};
    Require(ChangedBlocks(base, 3 * Block, generations, changed, cpu), "the import window block is not tracked");
    Require(changed[0] == BlockUnchanged && UnchangedSince(base, Block, synced), "a page an import window resolved without changing its bytes reads as written");
    Require(changed[1] == BlockWritten && WrittenSince(base + Block, Block, synced) && cpu[1] == 1, "a store of new bytes within an import window was missed");
    Require(changed[2] == BlockUnchanged && cpu[2] == 0, "a block the import window did not touch reads as written");
    Require(cpu[0] == 1, "a page an import window resolved no longer counts as possibly touched by the CPU");
    bytes[0x2010] = 0x44;
    static_cast<void>(CollectWritesUncached(base, 3 * Block));
    Require(!StoredOver(base, 4096, synced), "a neighbouring store made an unchanged import-window page read as stored");
    Require(StoredOver(base + 0x2000, 4096, synced), "a store beside an unchanged import-window page was missed");
    Require(!UnchangedSinceLastCollect(base, 4096, synced), "an unchanged import-window page lost its possible CPU touch");
    bytes[0x200] = 0x11;
    static_cast<void>(CollectWritesUncached(base, 3 * Block));
    Require(StoredOver(base, 4096, synced), "a same-value CPU store after an import-window touch was missed");
    const auto after = CollectWritesUncached(base, 3 * Block);
    bytes[0x100] = 0x33;
    static_cast<void>(CollectWritesUncached(base, 3 * Block));
    Require(!UnchangedSince(base, Block, after), "a store after the import window was missed");
}

void CheckImportWindowTouchIsNotAStore() {
    void* memory = AllocateWatched(2 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, 2 * Block);
    const auto synced = CollectWritesUncached(base, 2 * Block);
    Require(synced != 0, "the import window touch block is not collected");
    Require(ImportWatched(base, 2 * Block, [&] {
        bytes[0x100] = 0x11;
        bytes[Block + 0x100] = 0x22;
        return true;
    }, true, false), "the import window touch import failed");
    static_cast<void>(CollectWritesUncached(base, 2 * Block));
    Require(!UnchangedSinceLastCollect(base, 4096, synced), "a page an import window resolved no longer counts as possibly touched by the CPU");
    Require(StoreUnchangedSinceLastCollect(base, 4096, synced) && StoreUnchangedSinceLastCollect(base + 0x100, 1, synced), "a page an import window resolved without changing its bytes reads as stored");
    Require(StoreUnchangedSinceLastCollect(base + 4096, Block - 4096, synced), "pages the import window did not touch read as stored");
    Require(!StoreUnchangedSinceLastCollect(base + Block, 4096, synced), "a store of new bytes within an import window reads as unstored");
    bytes[0x2010] = 0x44;
    static_cast<void>(CollectWritesUncached(base, 2 * Block));
    Require(StoreUnchangedSinceLastCollect(base, 4096, synced) && StoreUnchangedSinceLastCollect(base + 0x100, 1, synced), "a store to another page of its block made an import window touch read as stored");
    Require(!StoreUnchangedSinceLastCollect(base + 0x2000, 4096, synced) && !StoreUnchangedSinceLastCollect(base + 0x2010, 1, synced), "a store beside an import window touch reads as unstored");
    bytes[0x200] = 0x11;
    static_cast<void>(CollectWritesUncached(base, 2 * Block));
    Require(!StoreUnchangedSinceLastCollect(base, 4096, synced) && !StoreUnchangedSinceLastCollect(base + 0x100, 1, synced), "a same-value store after an import window touch reads as unstored");
    Require(StoreUnchangedSinceLastCollect(base + 4096, 4096, synced) && StoreUnchangedSinceLastCollect(base + 0x3000, Block - 0x3000, synced), "a store after the import window marked other pages as stored");
}

#if defined(__APPLE__) || defined(__linux__)
void ResolveUnderGpuMutex(std::uintptr_t begin, std::uintptr_t end) {
    const std::lock_guard held(GpuMutex());
    std::memset(reinterpret_cast<void*>(begin), 0x33, end - begin);
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(begin, end - begin);
}

std::size_t TrappedBytes(std::uint64_t address, std::size_t bytes) {
    std::size_t trapped = 0;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(address), bytes, +[](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += end - begin; }, &trapped);
    return trapped;
}

void CheckImportOverReadTraps() {
    ::alarm(20);
    constexpr std::size_t bytes = 256 * Block;
    void* memory = AllocateWatched(bytes);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, bytes);
    const auto synced = CollectWritesUncached(base, bytes);
    Require(synced != 0, "the read-trapped import range is not collected");
    Require(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveUnderGpuMutex), "cannot set the read trap resolver");
    {
        const std::lock_guard held(GpuMutex());
        Require(ImportWatched(base, bytes, [&] {
            std::memset(memory, 0x22, bytes);
            return GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(base, bytes);
        }, true, false), "the import under the GPU mutex failed");
        Require(TrappedBytes(base, bytes) == bytes, "the import took read traps off its range");
    }
    Require(Watched(base, bytes), "the import under the GPU mutex left its range unwatched");
    Require(WrittenSince(base, bytes, synced), "the stores within the import were missed");
    std::uint8_t seen = 0;
    std::thread reader([&] { seen = *static_cast<const volatile std::uint8_t*>(memory); });
    reader.join();
    Require(seen == 0x33, "a read after the import did not see the bytes its trap stores");
}

#if defined(__linux__)
void CheckImportKeepsReadTraps() {
    ::alarm(20);
    constexpr std::size_t bytes = 4 * Block;
    void* memory = AllocateWatched(bytes);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, bytes);
    Require(CollectWritesUncached(base, bytes) != 0, "the read-trapped import range is not collected");
    Require(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveUnderGpuMutex), "cannot set the read trap resolver");
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(base, bytes), "cannot set a read trap on the import range");
    std::size_t trappedInside = 0;
    Require(ImportWatched(base, bytes, [&] {
        trappedInside = TrappedBytes(base, bytes);
        return true;
    }, false), "the import over a read-trapped range failed");
    Require(trappedInside == bytes, "an import took the read traps off its range");
    Require(!GuestWriteWatch::GuestWriteWatchBeginPublication_nid_no_patch(base, bytes), "a guarded publication started over a read-trapped range");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(base, bytes);
    Require(static_cast<const volatile std::uint8_t*>(memory)[0] == 0x11, "an import ran the read trap resolver on the importing thread, which holds the write tracker lock the resolver's store takes");
}
#endif
#endif

void CheckImportTouchIsNotListedAsAStore() {
    using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    constexpr std::size_t size = 2 * Block;
    void* memory = AllocateWatched(size);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, size);
    Ranges written;
    const auto since = CollectWrittenBlocks(base, size, std::numeric_limits<std::uint64_t>::max(), written);
    Require(since != 0, "the block of the import touch is not collected");
    bytes[0x9000] = 0x5a;
    Require(ImportWatched(base, size, [&] {
        std::thread touch([&] {
            for (std::size_t page = 0; page < size; page += 4096) bytes[page] = bytes[page];
            bytes[Block + 0x3000] = 0x77;
        });
        touch.join();
        return true;
    }, true, false), "the import that touches every page failed");
    CollectWrittenBlocks(base, size, since, written);
    Require(written == Ranges{{base, base + size}}, "a caller that keeps import touches did not get them");
    const Ranges stores{{base + 0x9000, base + 0xa000}, {base + Block + 0x3000, base + Block + 0x4000}};
    CollectWrittenBlocks(base, size, since, written, true);
    Require(written == stores, "pages an import touched without changing them were listed as CPU stores, or a CPU store beside them was not");
    bytes[0x100] = 0x33;
    CollectWrittenBlocks(base, size, since, written, true);
    Require(written.size() == 3 && written.front() == std::pair(base, base + 4096), "a CPU store after the import was not listed");
}

void CheckImportWindowOtherThread() {
    void* memory = AllocateWatched(2 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, 2 * Block);
    const auto synced = CollectWritesUncached(base, 2 * Block);
    Require(synced != 0, "the other-thread import window block is not collected");
    Require(ImportWatched(base, 2 * Block, [&] {
        std::thread store([&] {
            bytes[0x100] = 0x11;
            bytes[Block + 0x100] = 0x77;
        });
        store.join();
        return true;
    }, true, false), "the other-thread import window import failed");
    const std::array<std::uint64_t, 2> generations{synced, synced};
    std::array<std::uint8_t, 2> changed{};
    std::array<std::uint8_t, 2> cpu{};
    Require(ChangedBlocks(base, 2 * Block, generations, changed, cpu), "the other-thread import window block is not tracked");
    Require(changed[0] == BlockUnchanged && cpu[0] == 1, "a same-value store from another thread within an import window lost its possible CPU touch");
    Require(changed[1] == BlockWritten && WrittenSince(base + Block, Block, synced) && cpu[1] == 1, "a store of new bytes from another thread within an import window was missed");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    CollectWrittenBlocks(base, Block, synced, written);
    Require(written.size() == 1 && written.front() == std::pair<std::uint64_t, std::uint64_t>{base, base + 4096}, "a page only an import window stamped as a possible CPU touch was not listed");
}

void CheckImportWindowZeroPages() {
    void* memory = AllocateWatched(5 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    auto* plain = static_cast<std::uint8_t*>(memory);
    std::memset(plain, 0x11, Block);
    std::memset(plain + Block, 0, 2 * Block);
    std::memset(plain + 3 * Block, 0x44, Block);
    std::memset(plain + 4 * Block, 0x66, Block);
    const auto synced = CollectWritesUncached(base, 5 * Block);
    Require(synced != 0, "the zero page import window block is not collected");
    Require(ImportWatched(base, 5 * Block, [&] {
        bytes[0x100] = 0x11;
        bytes[Block + 0x100] = 0;
        bytes[2 * Block + 0x2000] = 0x22;
        bytes[3 * Block + 0x3000] = 0x44;
        bytes[4 * Block + 0x100] = 0x55;
        return true;
    }), "the zero page import window import failed");
    const std::array<std::uint64_t, 5> generations{synced, synced, synced, synced, synced};
    std::array<std::uint8_t, 5> changed{};
    std::array<std::uint8_t, 5> cpu{};
    Require(ChangedBlocks(base, 5 * Block, generations, changed, cpu), "the zero page import window block is not tracked");
    Require(changed[0] == BlockUnchanged && cpu[0] == 1, "a page before the zero pages of an import window reads as written");
    Require(changed[1] == BlockUnchanged && UnchangedSince(base + Block, Block, synced), "a zero page an import window resolved without changing its bytes reads as written");
    Require(changed[2] == BlockWritten && WrittenSince(base + 2 * Block, Block, synced), "a store of new bytes to a zero page within an import window was missed");
    Require(changed[3] == BlockUnchanged && UnchangedSince(base + 3 * Block, Block, synced), "a page after the zero pages of an import window was compared with other bytes");
    Require(changed[4] == BlockWritten && WrittenSince(base + 4 * Block, Block, synced), "a store of new bytes after the zero pages of an import window was missed");
}

void CheckImportWindowOverUnwatchedBlock() {
    void* memory = AllocateWatched(4 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, 4 * Block);
    Unwatch(base + Block, Block);
    const auto synced = CollectWritesUncached(base + 2 * Block, 2 * Block);
    const auto syncedFirst = CollectWritesUncached(base, Block);
    Require(synced != 0 && syncedFirst != 0, "the watched blocks around the unwatched one are not collected");
    bytes[0x500] = 0x44;
    Require(ImportWatched(base, 4 * Block, [&] {
        bytes[0x100] = 0x11;
        bytes[2 * Block + 0x100] = 0x11;
        bytes[3 * Block + 0x2000] = 0x22;
        return true;
    }), "the import over an unwatched block failed");
    Require(!Watched(base + Block, Block), "an import window made an unwatched block watched");
    Require(Watched(base, Block) && Watched(base + 2 * Block, 2 * Block), "an import window over an unwatched block took the watched blocks out of the write watch");
    const std::array<std::uint64_t, 2> generations{synced, synced};
    std::array<std::uint8_t, 2> changed{};
    std::array<std::uint8_t, 2> cpu{};
    Require(ChangedBlocks(base + 2 * Block, 2 * Block, generations, changed, cpu), "the watched blocks after an unwatched block are not tracked");
    Require(changed[0] == BlockUnchanged && UnchangedSince(base + 2 * Block, Block, synced), "a page an import window over an unwatched block resolved without changing its bytes reads as written");
    Require(changed[1] == BlockWritten && WrittenSince(base + 3 * Block, Block, synced), "a store of new bytes within an import window over an unwatched block was missed");
    Require(WrittenSince(base, Block, syncedFirst), "a store before an import window over an unwatched block was missed");
    const auto after = CollectWritesUncached(base, Block);
    bytes[0x100] = 0x33;
    static_cast<void>(CollectWritesUncached(base, Block));
    Require(after != 0 && !UnchangedSince(base, Block, after), "a store after an import window over an unwatched block was missed");
}

void CheckImportWindowAcrossThreads() {
    constexpr std::size_t blocks = 264;
    constexpr std::size_t gap = 130;
    constexpr std::size_t pageBytes = 4096;
    void* memory = AllocateWatched(blocks * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    auto* plain = static_cast<std::uint8_t*>(memory);
    std::memset(plain, 0x11, blocks * Block);
    for (std::size_t page = 0; page < blocks * Block / pageBytes; ++page) {
        const std::uint64_t mark = (page + 1) * 0x9E3779B97F4A7C15ull;
        std::memcpy(plain + page * pageBytes, &mark, sizeof(mark));
    }
    Unwatch(base + gap * Block, Block);
    const auto synced = CollectWritesUncached(base, gap * Block);
    const auto syncedAfter = CollectWritesUncached(base + (gap + 1) * Block, (blocks - gap - 1) * Block);
    Require(synced != 0 && syncedAfter != 0, "the blocks of a large import window are not collected");
    constexpr std::array<std::size_t, 4> written{3, 70, 140, 250};
    Require(ImportWatched(base, blocks * Block, [&] {
        for (std::size_t page = 0; page < blocks * Block / pageBytes; ++page) {
            if (page * pageBytes / Block != gap) bytes[page * pageBytes + 0x100] = 0x11;
        }
        for (const auto block : written) bytes[block * Block + 0x3100] = 0x22;
        return true;
    }), "the large import window import failed");
    Require(Watched(base, gap * Block) && Watched(base + (gap + 1) * Block, (blocks - gap - 1) * Block) && !Watched(base + gap * Block, Block), "a large import window changed which blocks are watched");
    const auto since = [&](std::size_t block) { return block < gap ? synced : syncedAfter; };
    for (std::size_t block = 0; block < blocks; ++block) {
        if (block == gap) continue;
        const bool stored = std::find(written.begin(), written.end(), block) != written.end();
        if (stored) Require(WrittenSince(base + block * Block, Block, since(block)), "a store of new bytes within a large import window was missed in block " + std::to_string(block));
        else Require(UnchangedSince(base + block * Block, Block, since(block)), "a page a large import window resolved without changing its bytes reads as written in block " + std::to_string(block));
    }
}

#if defined(__linux__)
void CheckImportWindowOverAlias() {
    const int file = memfd_create("aps5-import-window-alias", 0);
    Require(file >= 0 && ftruncate(file, Block) == 0, "cannot create the aliased import window backing");
    void* raw = mmap(nullptr, 3 * Block, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot reserve the aliased import window");
    const auto low = (reinterpret_cast<std::uintptr_t>(raw) + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    const auto high = low + Block;
    for (const auto view : {low, high}) {
        Require(mmap(reinterpret_cast<void*>(view), Block, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, file, 0) != MAP_FAILED, "cannot map an import window alias");
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<void*>(view), Block);
    }
    if (GuestWriteWatch::GuestWriteWatchAlias_nid_postfix(reinterpret_cast<void*>(low), reinterpret_cast<void*>(high), Block)) {
        auto* bytes = reinterpret_cast<volatile std::uint8_t*>(low);
        std::memset(reinterpret_cast<void*>(low), 0x11, Block);
        const auto synced = CollectWritesUncached(low, 2 * Block);
        Require(synced != 0, "the aliased import window is not collected");
        Require(ImportWatched(high, Block, [&] {
            bytes[0x100] = 0x11;
            return true;
        }, true, false), "the aliased import window touch import failed");
        Require(!WrittenSince(high, Block, synced) && !WrittenSince(low, Block, synced), "a page an import window resolved without changing its bytes reads as stored at one of its views");
        Require(ImportWatched(high, Block, [&] {
            reinterpret_cast<volatile std::uint8_t*>(high)[0x100] = 0x11;
            return mprotect(reinterpret_cast<void*>(low), Block, PROT_NONE) == 0;
        }, true, false), "the import window touch import beside an unreadable view failed");
        Require(mprotect(reinterpret_cast<void*>(low), Block, PROT_READ | PROT_WRITE) == 0, "cannot make the import window alias readable again");
        Require(!WrittenSince(high, Block, synced) && !WrittenSince(low, Block, synced), "a page an import window resolved reads as stored while its other view is unreadable");
        Require(ImportWatched(high, Block, [&] {
            bytes[0x100] = 0x22;
            return true;
        }, true, false), "the aliased import window import failed");
        Require(Watched(low, 2 * Block), "an import window over an alias left a view unwatched");
        Require(WrittenSince(high, Block, synced) && WrittenSince(low, Block, synced), "a store through an alias during an import window was missed at one of its views");
    } else {
        std::cout << "write watch aliases unavailable: import window over an alias skipped\n";
    }
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<void*>(low), 2 * Block);
    munmap(raw, 3 * Block);
    close(file);
}

struct WriteInReportWindow {
    std::uintptr_t page;
    bool wrote = false;
    bool seenAfterWrite = false;
};

void WriteAfterFirstReport(void* context, std::uintptr_t begin, std::uintptr_t end) {
    auto& probe = *static_cast<WriteInReportWindow*>(context);
    if (probe.wrote) {
        probe.seenAfterWrite = probe.seenAfterWrite || (begin <= probe.page && probe.page < end);
        return;
    }
    probe.wrote = true;
    *reinterpret_cast<volatile std::uint8_t*>(probe.page) = 0x5a;
}

void CheckWriteAfterFreshReport() {
    void* memory = mmap(nullptr, Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED, "cannot map the fresh report block");
    std::memset(memory, 0, Block);
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, Block);
    WriteInReportWindow probe{base + 0x1000};
    for (int pass = 0; pass < 2; ++pass) {
        Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(base, Block, &WriteAfterFirstReport, &probe), "cannot collect the fresh report block");
    }
    Require(probe.wrote, "the fresh range was not reported");
    Require(probe.seenAfterWrite, "a store made after a fresh range was reported was never reported");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Block);
    munmap(memory, Block);
}

struct LinkInCollectWindow {
    std::uintptr_t low;
    std::uintptr_t high;
    bool linked = false;
    bool aliased = false;
    bool throughHigh = false;
};

void LinkAndWriteAfterFirstReport(void* context, std::uintptr_t begin, std::uintptr_t end) {
    auto& probe = *static_cast<LinkInCollectWindow*>(context);
    if (!probe.linked) {
        probe.linked = true;
        probe.aliased = GuestWriteWatch::GuestWriteWatchAlias_nid_postfix(reinterpret_cast<void*>(probe.low), reinterpret_cast<void*>(probe.high), Block);
        *reinterpret_cast<volatile std::uint8_t*>(probe.low + 0x1100) = 0x22;
        return;
    }
    probe.throughHigh = probe.throughHigh || (begin <= probe.high + 0x1100 && probe.high + 0x1100 < end);
}

void IgnoreReport(void*, std::uintptr_t, std::uintptr_t) {
}

void CheckLinkDuringCollect() {
    const int file = memfd_create("aps5-link-during-collect", 0);
    Require(file >= 0 && ftruncate(file, Block) == 0, "cannot create the link window backing");
    void* raw = mmap(nullptr, 3 * Block, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot reserve the link window");
    const auto low = (reinterpret_cast<std::uintptr_t>(raw) + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    const auto high = low + Block;
    for (const auto view : {low, high}) {
        Require(mmap(reinterpret_cast<void*>(view), Block, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, file, 0) != MAP_FAILED, "cannot map a link window view");
        std::memset(reinterpret_cast<void*>(view), 0, Block);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<void*>(view), Block);
    }
    Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(high, Block, &IgnoreReport, nullptr), "cannot arm the second view");
    LinkInCollectWindow probe{low, high};
    Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(low, Block, &LinkAndWriteAfterFirstReport, &probe), "cannot collect the first view");
    Require(probe.linked && probe.aliased, "the views were not linked during the collect");
    Require(probe.throughHigh, "a store through a view linked during a collect was not reported at its alias");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<void*>(low), 2 * Block);
    munmap(raw, 3 * Block);
    close(file);
}
#endif

void CheckImportWindowFootprint() {
#ifdef __GLIBC__
    constexpr std::size_t bytes = std::size_t{64} << 20;
    void* memory = AllocateWatched(bytes);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x5a, bytes);
    Require(CollectWritesUncached(base, bytes) != 0, "the footprint import window block is not collected");
    const auto heapBytes = [] {
        const auto info = mallinfo2();
        return info.uordblks + info.hblkhd;
    };
    const auto before = heapBytes();
    std::size_t during = 0;
    Require(ImportWatched(base, bytes, [&] {
        during = heapBytes();
        return true;
    }), "the footprint import window import failed");
    Require(Watched(base, bytes), "the footprint import window left its range unwatched");
    const auto held = during > before ? during - before : 0;
    Require(held <= bytes / 64, "an import window over " + std::to_string(bytes >> 20) + " MiB held " + std::to_string(held >> 20) + " MiB of host memory during the import: it copies the range instead of hashing its pages");
    auto* plain = static_cast<volatile std::uint8_t*>(memory);
    const auto synced = CollectWritesUncached(base, bytes);
    Require(ImportWatched(base, bytes, [&] {
        plain[0x100] = 0x5a;
        plain[Block + 0x100] = 0x5b;
        return true;
    }), "the footprint import window re-import failed");
    Require(UnchangedSince(base, Block, synced), "a page a hashed import window resolved without changing its bytes reads as written");
    Require(WrittenSince(base + Block, Block, synced), "a store of new bytes within a hashed import window was missed");
#endif
}

void ProtectPage(std::uint64_t address, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(reinterpret_cast<void*>(address), 4096, readable ? PAGE_READWRITE : PAGE_NOACCESS, &previous) != 0, "cannot change the protection of a test page");
#else
    Require(mprotect(reinterpret_cast<void*>(address), 4096, readable ? PROT_READ | PROT_WRITE : PROT_NONE) == 0, "cannot change the protection of a test page");
#endif
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(address), 4096);
}

void CheckStoreAcrossImports() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto boundary = base + 2 * Block;
    std::memset(memory, 0x11, 3 * Block);
    Require(ImportWatched(base, 2 * Block, [] { return true; }) && Watched(base, 2 * Block), "an import that stays watched left the watch");
    Require(ImportWatched(boundary, Block, [] { return true; }, false) && !Watched(boundary, Block), "an import that leaves the watch stayed watched");
    const auto before = CollectWrites(base, 2 * Block);
    Require(before != 0 && UnchangedSince(base, 2 * Block, before), "the watched import was not collected");
    Require(MarkWritten(boundary - 64, 128) == 0, "a GPU write across a watched import and an unwatched one is trusted");
    Require(!UnchangedSince(base + Block, Block, before), "a GPU write across a watched import and an unwatched one left the watched import's last block unchanged");
    Require(StoredOver(boundary - 64, 64, before) && !StoredOver(base + Block, Block - 64, before), "a GPU write across a watched import and an unwatched one is not seen over exactly its watched bytes");
    Require(UnchangedSince(base, Block, before), "a GPU write across a watched import and an unwatched one stamped a block it did not write");
    const auto beforeOwn = TrackerGeneration();
    Require(StoreOwnBytes(boundary - 64, 128, [&] { std::memset(reinterpret_cast<void*>(boundary - 64), 0x22, 128); }) == 0, "an own store across a watched import and an unwatched one is trusted");
    Require(!UnchangedSince(base + Block, Block, beforeOwn) && UnchangedSince(base, Block, beforeOwn), "an own store across a watched import and an unwatched one did not stamp exactly the watched block it wrote");
}

void CheckUnwatchedImport() {
    void* memory = AllocateWatched(3 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, 3 * Block);
    const auto synced = CollectWritesUncached(base, 3 * Block);
    Require(synced != 0, "the unwatched import block is not collected");
    const auto imported = base + Block / 2;
    const std::size_t importedBytes = Block + Block / 2;
    const auto unreadable = base + Block + 0x3000;
    ProtectPage(unreadable, false);
    bool threw = false;
    bool ran = false;
    try {
        static_cast<void>(ImportWatched(imported, importedBytes, [&] {
            ran = true;
            return true;
        }));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && !ran, "an import that stays watched did not read its range before the import");
    threw = false;
    try {
        Require(ImportWatched(imported, importedBytes, [&] {
            bytes[Block / 2 + 0x100] = 0x22;
            ran = true;
            return true;
        }, false), "an import that leaves the watch failed");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(!threw && ran, "an import that leaves the watch read its range");
    ProtectPage(unreadable, true);
    Require(!Watched(imported, importedBytes) && !Watched(imported, 4096) && !Watched(base + Block, Block), "an import that leaves the watch is still watched");
    Require(Watched(base + 2 * Block, Block), "an import that leaves the watch unwatched a block outside its range");
    Require(UnchangedSince(base + 2 * Block, Block, synced), "an import that leaves the watch stamped a block outside its range");
#ifndef _WIN32
    Require(Watched(base, Block / 2), "an import that leaves the watch unwatched the pages before its range");
    const std::array<std::uint64_t, 1> generations{synced};
    std::array<std::uint8_t, 1> changed{};
    std::array<std::uint8_t, 1> cpu{};
    Require(ChangedBlocks(base, Block / 2, generations, changed, cpu), "the pages before an import that leaves the watch are not tracked");
    Require(changed[0] == BlockUnchanged && UnchangedSince(base, Block / 2, synced) && !WrittenSince(base, Block / 2, synced), "a store to a page that left the watch reads as a store to the watched pages of its block");
    Require(cpu[0] == 1, "a page resolved while an import left the watch no longer counts as possibly touched by the CPU");
    const auto after = CollectWritesUncached(base, Block / 2);
    bytes[0x100] = 0x33;
    static_cast<void>(CollectWritesUncached(base, Block / 2));
    Require(after != 0 && !UnchangedSince(base, Block / 2, after), "a store beside an import that left the watch was missed");
#endif
}

struct ImportHookCall {
    std::uint64_t begin;
    std::uint64_t end;
    bool watched;
    bool proven;
};

std::vector<ImportHookCall> importHookCalls;
std::uint64_t importHookProbe = 0;

void RecordImportHook(std::uint64_t address, std::size_t bytes) {
    importHookCalls.push_back({address, address + bytes, Watched(importHookProbe, Block), UnwatchWritesProven()});
}

void CheckImportWalkUnwatchHooks() {
    void* memory = AllocateWatched(4 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 4 * Block);
    Require(CollectWritesUncached(base, 4 * Block) != 0, "the import walk block is not collected");
    struct Reset {
        ~Reset() {
            SetImportWalkFailureForTest(0);
            SetUnwatchHook(nullptr);
        }
    } reset;
    SetUnwatchHook(&RecordImportHook);
    for (const int walk : {1, 2}) {
        const std::string what = walk == 1 ? "an import that stays watched whose page walk failed before the import" : "an import that stays watched whose page walk failed after the import";
        const auto imported = base + static_cast<std::uint64_t>(walk - 1) * 2 * Block;
        Require(Watched(imported, Block), what + ": its block was not watched before the import");
        importHookCalls.clear();
        importHookProbe = imported;
        bool hookedBeforeImport = false;
        SetImportWalkFailureForTest(walk);
        Require(ImportWatched(imported, Block, [&] {
            hookedBeforeImport = !importHookCalls.empty();
            return true;
        }), what + ": the import failed");
        SetImportWalkFailureForTest(0);
        Require(importHookCalls.size() == 1, what + " did not run the unwatch hook once");
        const auto& call = importHookCalls.front();
        Require(call.begin <= imported && imported + Block <= call.end, what + " gave the unwatch hook a range that misses its block");
        Require(call.watched, what + " ran the unwatch hook after its block left the write watch");
        Require(!call.proven, what + " ran the unwatch hook as if the CPU writes to its block were proven");
        Require(hookedBeforeImport == (walk == 1), what + (walk == 1 ? " ran the unwatch hook after the import" : " ran the unwatch hook before the import"));
        Require(!Watched(imported, Block), what + " left its block watched");
    }
    importHookCalls.clear();
    importHookProbe = base + 3 * Block;
    Unwatch(base + 3 * Block, Block);
    Require(importHookCalls.size() == 1 && importHookCalls.front().watched && importHookCalls.front().proven, "Unwatch did not run the unwatch hook once, while watched, with its CPU writes proven");
}

std::uint64_t collectDuringHookAddress = 0;
std::size_t collectDuringHookBytes = 0;
std::size_t collectDuringHookCalls = 0;

void CollectDuringHook(std::uint64_t, std::size_t) {
    if (collectDuringHookCalls++ == 0) static_cast<void>(CollectWritesUncached(collectDuringHookAddress, collectDuringHookBytes));
}

void CheckImportWalkHookKeepsLaterWindows() {
    void* memory = AllocateWatched(4 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    auto* bytes = static_cast<volatile std::uint8_t*>(memory);
    std::memset(memory, 0x11, 4 * Block);
    Unwatch(base + Block, Block);
    const auto synced = CollectWritesUncached(base + 2 * Block, 2 * Block);
    Require(synced != 0 && CollectWritesUncached(base, Block) != 0, "the blocks around the unwatched one are not collected");
    struct Reset {
        ~Reset() {
            SetImportWalkFailureForTest(0);
            SetUnwatchHook(nullptr);
        }
    } reset;
    collectDuringHookAddress = base + 2 * Block;
    collectDuringHookBytes = 2 * Block;
    collectDuringHookCalls = 0;
    SetUnwatchHook(&CollectDuringHook);
    SetImportWalkFailureForTest(2, base);
    Require(ImportWatched(base, 4 * Block, [&] {
        bytes[0x100] = 0x11;
        bytes[2 * Block + 0x100] = 0x11;
        bytes[3 * Block + 0x2000] = 0x22;
        return true;
    }), "the import whose first span failed its page walk failed");
    SetImportWalkFailureForTest(0);
    SetUnwatchHook(nullptr);
    Require(collectDuringHookCalls == 1, "the span whose page walk failed after the import did not run the unwatch hook once");
    Require(!Watched(base, Block), "the span whose page walk failed after the import stayed watched");
    Require(Watched(base + 2 * Block, 2 * Block), "the span whose page walk succeeded left the write watch");
    const std::array<std::uint64_t, 2> generations{synced, synced};
    std::array<std::uint8_t, 2> changed{};
    std::array<std::uint8_t, 2> cpu{};
    Require(ChangedBlocks(base + 2 * Block, 2 * Block, generations, changed, cpu), "the span after the failed one is not tracked");
    Require(changed[0] == BlockUnchanged && UnchangedSince(base + 2 * Block, Block, synced), "a collect run by the unwatch hook of an earlier span counted a page the import touched without changing it as a CPU write");
    Require(cpu[0] == 1, "a page the import touched lost its import window walk to the unwatch hook of an earlier span");
    Require(changed[1] == BlockWritten && WrittenSince(base + 3 * Block, Block, synced), "a store of new bytes within the import was missed after the unwatch hook of an earlier span");
}

struct HookCall {
    std::uint64_t address;
    std::size_t bytes;
    bool watched;
};

std::vector<HookCall> hookCalls;
std::uint64_t hookProbe = 0;
std::size_t hookProbeBytes = 0;

void RecordHook(std::uint64_t address, std::size_t bytes) {
    hookCalls.push_back({address, bytes, Watched(hookProbe, hookProbeBytes)});
}

struct RecordedHook {
    RecordedHook() {
        hookCalls.clear();
        SetUnwatchHook(&RecordHook);
    }
    ~RecordedHook() { SetUnwatchHook(nullptr); }
    RecordedHook(const RecordedHook&) = delete;
    RecordedHook& operator=(const RecordedHook&) = delete;
};

void RequireHookOver(std::uint64_t address, std::size_t bytes, const std::string& path) {
    Require(hookCalls.size() == 1, path + " did not run the unwatch hook once");
    const auto& call = hookCalls.front();
    Require(call.address <= address && address + bytes <= call.address + call.bytes, path + " gave the unwatch hook a range that misses its own");
    Require(call.watched, path + " ran the unwatch hook after its range left the write watch");
}

void CheckUnwatchHooks() {
    void* memory = AllocateWatched(8 * Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 8 * Block);
    Require(CollectWritesUncached(base, 8 * Block) != 0, "the hooked block is not collected");
    const RecordedHook recorded;
    hookProbe = base;
    hookProbeBytes = Block;
    Unwatch(base, Block);
    RequireHookOver(base, Block, "Unwatch");
    Require(!Watched(base, Block), "Unwatch left its range watched");

    hookCalls.clear();
    hookProbe = base + Block;
    bool hookedBeforeImport = false;
    Require(ImportWatched(base + Block, Block, [&] {
        hookedBeforeImport = hookCalls.size() == 1;
        return true;
    }, false), "an import that does not stay watched failed");
    RequireHookOver(base + Block, Block, "an import that does not stay watched");
    Require(hookedBeforeImport, "an import that does not stay watched ran the unwatch hook after the import");
    Require(!Watched(base + Block, Block), "an import that does not stay watched left its range watched");

    hookCalls.clear();
    Require(ImportWatched(base + 2 * Block, Block, [] { return true; }), "an import that stays watched failed");
    Require(hookCalls.empty() && Watched(base + 2 * Block, Block), "an import whose page walk vouched for its pages ran the unwatch hook or gave up its range");

#ifndef _WIN32
    hookCalls.clear();
    const auto late = base + 4 * Block;
    hookProbe = late;
    bool hookedBeforeLoss = false;
    Require(ImportWatched(late, 3 * Block, [&] {
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<const void*>(late + 2 * Block), Block);
        hookedBeforeLoss = !hookCalls.empty();
        return true;
    }), "an import whose range lost a block during the import failed");
    RequireHookOver(late, 3 * Block, "an import whose page walk failed after the import");
    Require(!hookedBeforeLoss, "an import whose page walk failed after the import ran the unwatch hook before it");
    Require(!Watched(late, Block), "an import whose page walk failed after the import left its range watched");
#endif
}

class PartlyCommitted {
public:
    static constexpr std::size_t Bytes = 4 * Block;

    PartlyCommitted() {
#ifdef _WIN32
        memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(GuestArena::GuestArenaHighestFree_nid_no_patch(Bytes, Block), Bytes, Block));
#else
        void* raw = mmap(nullptr, Bytes + Block, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        Require(raw != MAP_FAILED, "cannot reserve the partly committed range");
        const auto begin = reinterpret_cast<std::uintptr_t>(raw);
        const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
        if (aligned != begin) munmap(raw, aligned - begin);
        if (aligned + Bytes != begin + Bytes + Block) munmap(reinterpret_cast<void*>(aligned + Bytes), begin + Block - aligned);
        memory = reinterpret_cast<std::uint8_t*>(aligned);
#endif
        Require(memory != nullptr, "cannot reserve the partly committed range");
    }

    ~PartlyCommitted() {
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(), Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Bytes);
        munmap(memory, Bytes);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(), Bytes);
#endif
    }

    PartlyCommitted(const PartlyCommitted&) = delete;
    PartlyCommitted& operator=(const PartlyCommitted&) = delete;

    void Commit(std::size_t block) {
#ifdef _WIN32
        GuestArena::GuestArenaCommit_nid_postfix(memory + block * Block, Block, PAGE_READWRITE, Block);
#else
        Require(mmap(memory + block * Block, Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot commit a block of the partly committed range");
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory + block * Block, Block);
#endif
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(block), Block);
    }

    void Decommit(std::size_t block) {
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(memory + block * Block, Block);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory + block * Block, Block);
        Require(mmap(memory + block * Block, Block, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot decommit a block of the partly committed range");
#endif
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(block), Block);
    }

    std::uint8_t* Data() const { return memory; }
    std::uint64_t Address(std::size_t block = 0) const { return reinterpret_cast<std::uint64_t>(memory) + block * Block; }

private:
    std::uint8_t* memory = nullptr;
};

using Runs = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

std::uint64_t CollectCommitted(const PartlyCommitted& range, Runs& runs) {
    BumpCollectEpoch();
    return CollectCommittedWrites(range.Address(), PartlyCommitted::Bytes, runs);
}

void CheckCommittedRanges() {
    PartlyCommitted range;
    const auto base = range.Address();
    range.Commit(0);
    std::memset(range.Data(), 0x11, Block);
    Require(CollectWrites(base, PartlyCommitted::Bytes) == 0, "a partly committed range was collected as a whole");
    Runs runs;
    const Runs first{{base, base + Block}};
    const auto synced = CollectCommitted(range, runs);
    Require(synced != 0 && runs == first, "the committed part of a partly committed range was not collected");
    Require(UnchangedCommittedSince(runs, synced), "a collected committed part reads as changed");

    range.Data()[8] = 0x22;
    const auto written = CollectCommitted(range, runs);
    Require(written > synced && runs == first && !UnchangedCommittedSince(runs, synced) && UnchangedCommittedSince(runs, written), "a CPU write to the committed part was missed");
    Require(MarkWritten(base + 16, 4) != 0 && !UnchangedCommittedSince(first, written), "a driver store into the committed part was missed");
    Require(UnchangedCommittedSince(first, CollectCommitted(range, runs)), "a collect after a driver store reads the committed part as changed");

    const auto beforeCommit = CollectCommitted(range, runs);
    range.Commit(2);
    const Runs both{{base, base + Block}, {range.Address(2), range.Address(3)}};
    const auto grown = CollectCommitted(range, runs);
    Require(grown != 0 && runs == both, "a block committed inside the range is not described");
    Require(!UnchangedCommittedSince(runs, beforeCommit), "a block committed inside the range reads as unchanged since before the commit");
    Require(UnchangedCommittedSince(runs, grown), "the committed parts read as changed after their collect");

    range.Decommit(2);
    range.Commit(2);
    const auto recommitted = CollectCommitted(range, runs);
    Require(recommitted != 0 && runs == both && !UnchangedCommittedSince(runs, grown), "a block decommitted and committed again reads as unchanged");

    range.Decommit(2);
    Require(CollectCommitted(range, runs) != 0 && runs == first, "a decommitted block is still described as committed");

#ifdef _WIN32
    HANDLE firstSection = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Block, nullptr);
    HANDLE secondSection = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Block, nullptr);
    struct Sections {
        HANDLE first;
        HANDLE second;
        ~Sections() {
            if (first != nullptr) CloseHandle(first);
            if (second != nullptr) CloseHandle(second);
        }
    } sections{firstSection, secondSection};
    Require(firstSection != nullptr && secondSection != nullptr, "cannot create the shared backings of the partly committed range");
    const auto beforeMap = CollectCommitted(range, runs);
    GuestArena::GuestArenaMap_nid_postfix(range.Data() + 3 * Block, Block, firstSection, 0, PAGE_READWRITE);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(range.Address(3), Block);
    const Runs viewed{{base, base + Block}, {range.Address(3), range.Address(4)}};
    const auto mapped = CollectCommitted(range, runs);
    Require(mapped != 0 && runs == viewed, "a view mapped inside the range is not described");
    Require(!UnchangedCommittedSince(runs, beforeMap), "a view mapped inside the range reads as unchanged since before the mapping");
    Require(UnchangedCommittedSince(runs, mapped), "a collected view reads as changed");
    GuestArena::GuestArenaReset_nid_postfix(range.Data() + 3 * Block, Block);
    GuestArena::GuestArenaMap_nid_postfix(range.Data() + 3 * Block, Block, secondSection, 0, PAGE_READWRITE);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(range.Address(3), Block);
    Require(CollectCommitted(range, runs) != 0 && runs == viewed && !UnchangedCommittedSince(runs, mapped), "a view replaced inside the range reads as unchanged");
    GuestArena::GuestArenaReset_nid_postfix(range.Data() + 3 * Block, Block);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(range.Address(3), Block);
    Require(CollectCommitted(range, runs) != 0 && runs == first, "an unmapped view is still described as committed");
#endif

    range.Decommit(0);
    Require(CollectCommitted(range, runs) != 0 && runs.empty() && UnchangedCommittedSince(runs, TrackerGeneration()), "a range with no committed page did not collect as empty");
    Require(!UnchangedCommittedSince(first, 0), "an unknown generation was accepted for the committed parts");
}

void CheckAdoptLatestEpoch() {
    std::uint64_t bumped = 0;
    std::thread([&] {
        BumpCollectEpoch();
        bumped = CollectEpoch();
    }).join();
    Require(bumped != 0, "a bumped thread has no collect epoch");
    std::uint64_t before = 1;
    std::uint64_t adopted = 0;
    bool keptOwn = false;
    std::thread([&] {
        before = CollectEpoch();
        AdoptLatestCollectEpoch();
        adopted = CollectEpoch();
        BumpCollectEpoch();
        const auto own = CollectEpoch();
        AdoptLatestCollectEpoch();
        keptOwn = CollectEpoch() == own;
    }).join();
    Require(before == 0, "a thread that never bumped had a collect epoch");
    Require(adopted == bumped, "a thread that never bumped did not take the newest bumped collect epoch");
    Require(keptOwn, "adopting the newest collect epoch moved a thread off its own");
}

void CheckBlocksUnchangedSince() {
    constexpr std::size_t bytes = 3 * Block;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(bytes));
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x33, bytes);
    BumpCollectEpoch();
    const auto gen0 = CollectWritesUncached(base, bytes);
    Require(gen0 != 0, "the block-unchanged fixture was not collected");

    std::array<std::uint64_t, 3> gens{gen0, gen0, gen0};
    std::array<std::uint8_t, 3> changed{};
    std::array<std::uint8_t, 3> cpu{};
    std::uint64_t observed = 0;
    Require(ChangedBlocks(base, bytes, gens, changed, cpu, &observed), "ChangedBlocks with observedGeneration failed");
    Require(observed >= gen0, "observedGeneration was older than the collected generation");
    Require(changed[0] == BlockUnchanged && changed[1] == BlockUnchanged && changed[2] == BlockUnchanged, "clean blocks reported written");

    std::array<UnchangedQuery, 3> queries{{{base, Block, observed}, {base + Block, Block, observed}, {base + 2 * Block, Block, observed}}};
    std::array<std::uint8_t, 3> unchanged{};
    BlocksUnchangedSince(queries, unchanged);
    Require(unchanged[0] == 1 && unchanged[1] == 1 && unchanged[2] == 1, "clean blocks did not report unchanged");

    const auto drvGen = MarkWritten(base + Block + 16, 4);
    Require(drvGen > observed, "driver write did not advance generation");
    BlocksUnchangedSince(queries, unchanged);
    Require(unchanged[0] == 1 && unchanged[1] == 0 && unchanged[2] == 1, "driver write did not invalidate only its own block");

    static_cast<volatile std::uint8_t*>(memory)[2 * Block + 8] = 0x44;
    const auto cpuGen = CollectWritesUncached(base + 2 * Block, Block);
    Require(cpuGen > drvGen, "CPU collect did not advance generation");
    BlocksUnchangedSince(queries, unchanged);
    Require(unchanged[0] == 1 && unchanged[1] == 0 && unchanged[2] == 0, "CPU write did not invalidate its block");

    gens = {gen0, drvGen, cpuGen};
    std::uint64_t observedAfter = 0;
    Require(ChangedBlocks(base, bytes, gens, changed, cpu, &observedAfter), "ChangedBlocks after writes failed");
    Require(observedAfter >= cpuGen && changed[0] == BlockUnchanged && changed[1] == BlockUnchanged && changed[2] == BlockUnchanged, "updated generations were not clean");
    const std::array<UnchangedQuery, 2> afterQueries{{{base, bytes, observedAfter}, {base, Block, 0}}};
    std::array<std::uint8_t, 2> afterUnchanged{};
    BlocksUnchangedSince(afterQueries, afterUnchanged);
    Require(afterUnchanged[0] == 1 && afterUnchanged[1] == 0, "verified generation query or zero-generation query misbehaved");

    Unwatch(base, Block);
    std::uint64_t unwatchedObserved = 1;
    Require(!ChangedBlocks(base, Block, std::span(gens).subspan(0, 1), std::span(changed).subspan(0, 1), std::span(cpu).subspan(0, 1), &unwatchedObserved), "unwatched ChangedBlocks succeeded");
    Require(unwatchedObserved == 0, "unwatched ChangedBlocks left non-zero observedGeneration");
    BlocksUnchangedSince(std::span(afterQueries).subspan(0, 1), std::span(afterUnchanged).subspan(0, 1));
    Require(afterUnchanged[0] == 0, "unwatched range reported unchanged");
}

void CheckGenerationWrap() {
    constexpr std::uint64_t Wrap = std::uint64_t{1} << 32u;
    constexpr std::size_t bytes = 192 * Block;
    void* memory = AllocateWatched(bytes);
    void* scratch = AllocateWatched(Block);
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    const auto other = reinterpret_cast<std::uint64_t>(scratch);
    std::memset(memory, 0x11, bytes);
    std::memset(scratch, 0x11, Block);
    BumpCollectEpoch();
    Require(CollectWrites(base, bytes) != 0 && CollectWrites(other, Block) != 0, "the wrap fixture was not collected");
    AdvanceTrackerGenerationForTest(Wrap - 4);
    BumpCollectEpoch();
    const auto before = CollectWritesUncached(base, bytes);
    Require(before >= Wrap - 4 && before < Wrap, "the stamp before the crossing was not taken just below 2^32");
    Require(UnchangedSince(base, bytes, before), "a range nothing wrote after its collect reports a change");
    for (int store = 0; store < 8; ++store) MarkWritten(other, 4);
    Require(TrackerGeneration() > Wrap, "the tracker generation did not cross 2^32");
    const auto middle = base + bytes / 2;
    const auto stored = MarkWritten(middle, 4);
    Require(stored > Wrap && stored > before, "a driver store after 2^32 returned a stamp not newer than one taken before");
    Require(!UnchangedSince(base, bytes, before), "a driver store after 2^32 was reported unchanged over whole coarse runs");
    Require(!UnchangedSince(middle, Block, before), "a driver store after 2^32 was reported unchanged in its block");
    Require(WrittenSince(base, bytes, before) && StoredOver(middle, 4, before), "a driver store after 2^32 was not seen as written since the earlier stamp");
    Require(NewestStamp(middle, Block) > before, "the newest stamp after 2^32 is not newer than the earlier stamp");
    Require(!StoredAllSince_nid_no_patch(middle, 4, stored) && StoredAllSince_nid_no_patch(middle, 4, before), "the driver piece of a store after 2^32 lost its generation");
    Require(UnchangedSince(base, bytes / 2, before) && UnchangedSince(base, bytes, stored), "a store after 2^32 changed other blocks or a later stamp");
    static_cast<volatile std::uint8_t*>(memory)[bytes - 1] = 0x22;
    const auto last = base + bytes - Block;
    Require(CollectWritesUncached(last, Block) > Wrap, "a collect after 2^32 returned a wrapped generation");
    Require(!UnchangedSince(last, Block, before) && !UnchangedSinceCollected(last, Block, before), "a CPU store after 2^32 was reported unchanged");
    std::array<std::uint64_t, 3> generations{before, before, before};
    std::array<std::uint8_t, 3> changed{};
    std::array<std::uint8_t, 3> cpu{};
    Require(ChangedBlocks(base + bytes - 3 * Block, 3 * Block, generations, changed, cpu), "the changed-block query over the wrap fixture failed");
    Require(changed[0] == BlockUnchanged && changed[2] == BlockWritten && cpu[0] == 0 && cpu[2] == 1, "per-block changes after 2^32 were misreported");
}

void CheckMarkPossiblyWrittenOrder() {
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(2 * Block));
    const auto base = reinterpret_cast<std::uint64_t>(memory);
    std::memset(memory, 0x11, 2 * Block);
    Require(CollectWrites(base, 2 * Block) != 0, "the mark-order fixture was not collected");

    std::uint64_t emptyOrder = 1;
    Require(MarkPossiblyWritten(base, 0, emptyOrder) == 0 && emptyOrder == 0, "an empty possible write returned a tracker order");
    std::uint64_t trackedOrder = 0;
    const auto trackedProof = MarkPossiblyWritten(base + 8, 4, trackedOrder);
    Require(trackedProof != 0 && trackedOrder == trackedProof, "a tracked possible write did not return its stamped order");
    const auto later = MarkWritten(base + Block + 8, 4);
    Require(later > trackedOrder && trackedOrder == trackedProof, "a later generation increment changed the captured mark order");

    Unwatch(base, Block);
    Require(MarkPossiblyWritten(base + 16, 4) == 0, "the two-argument possible write trusted an untracked range");
    const auto beforeUntracked = TrackerGeneration();
    std::uint64_t untrackedOrder = 0;
    Require(MarkPossiblyWritten(base + 16, 4, untrackedOrder) == 0, "the ordered possible write trusted an untracked range");
    Require(untrackedOrder > beforeUntracked && untrackedOrder == TrackerGeneration(), "an untracked possible write did not return its atomic tracker order");

    constexpr std::size_t MarkCount = 128;
    std::array<std::uint64_t, MarkCount> proofs{};
    std::array<std::uint64_t, MarkCount> orders{};
    std::atomic<bool> start{false};
    std::thread marker([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (std::size_t i = 0; i < MarkCount; ++i) proofs[i] = MarkPossiblyWritten(base + Block + 16, 4, orders[i]);
    });
    std::thread advancing([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (std::size_t i = 0; i < MarkCount; ++i) MarkWritten(base + Block + 64, 4);
    });
    start.store(true, std::memory_order_release);
    marker.join();
    advancing.join();
    for (std::size_t i = 0; i < MarkCount; ++i) Require(proofs[i] != 0 && proofs[i] == orders[i], "a concurrent generation increment changed a possible-write order");

#ifdef _WIN32
    std::array<std::uint8_t, 4> interleavingBuffer{};
    failedCollectInterleavingAddress = reinterpret_cast<std::uint64_t>(interleavingBuffer.data());
    failedCollectInterleavingOrder = 0;
    failedCollectInterleavingProof = 1;
    failedCollectInterleavingCalled = false;
    failedCollectInterleavingFailed = false;
    SetFreshCollectHook(&FailFreshCollect);
    SetUnwatchHook(&MarkDuringFailedCollectUnwatch);
    std::uint64_t failedCollectOrder = 0;
    const auto failedCollectProof = MarkPossiblyWritten(base + Block + 8, 4, failedCollectOrder);
    SetFreshCollectHook(nullptr);
    SetUnwatchHook(nullptr);
    Require(failedCollectProof == 0 && failedCollectBegin == base + Block && failedCollectEnd == base + 2 * Block, "the failed fresh collect did not reach the intended watched block");
    Require(failedCollectInterleavingCalled && !failedCollectInterleavingFailed, "the failed fresh collect did not allow the intervening mark to complete");
    Require(failedCollectInterleavingProof == 0, "the intervening mark unexpectedly produced a proof");
    Require(failedCollectOrder > failedCollectInterleavingOrder, "a failed fresh collect reused the intervening writer's mark order");
#endif
}

#if defined(__linux__)
std::vector<std::pair<std::uintptr_t, std::uintptr_t>> CollectViewRuns(std::uintptr_t view) {
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
    Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(view, Block, [](void* found, std::uintptr_t begin, std::uintptr_t end) { static_cast<std::vector<std::pair<std::uintptr_t, std::uintptr_t>>*>(found)->emplace_back(begin, end); }, &runs), "cannot collect a shared view");
    return runs;
}

bool RunsReport(const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& runs, std::uintptr_t address) {
    return std::any_of(runs.begin(), runs.end(), [&](const auto& run) { return run.first <= address && address < run.second; });
}

void CheckAliasAfterConsumedWrite(bool throughFirst) {
    const int file = memfd_create("aps5-alias-after-consume", 0);
    Require(file >= 0 && ftruncate(file, Block) == 0, "cannot create the shared views' backing");
    void* raw = mmap(nullptr, 3 * Block, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot reserve the shared views");
    const auto first = (reinterpret_cast<std::uintptr_t>(raw) + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    const std::array<std::uintptr_t, 2> views{first, first + Block};
    for (const auto view : views) {
        Require(mmap(reinterpret_cast<void*>(view), Block, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, file, 0) != MAP_FAILED, "cannot map a shared view");
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<void*>(view), Block);
        static_cast<void>(CollectViewRuns(view));
    }
    const auto writer = views[throughFirst ? 0 : 1];
    const auto other = views[throughFirst ? 1 : 0];
    reinterpret_cast<volatile std::uint8_t*>(writer)[0x80] = 0x6b;
    const bool reportedAtWriter = RunsReport(CollectViewRuns(writer), writer + 0x80);
    const bool aliased = GuestWriteWatch::GuestWriteWatchAlias_nid_postfix(reinterpret_cast<void*>(views[0]), reinterpret_cast<void*>(views[1]), Block);
    const bool reportedAtOther = aliased && RunsReport(CollectViewRuns(other), other + 0x80);
    const bool quietAfter = aliased && CollectViewRuns(other).empty() && CollectViewRuns(writer).empty();
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<void*>(first), 2 * Block);
    munmap(raw, 3 * Block);
    close(file);
    Require(reportedAtWriter, "a write through an unaliased view was not reported at that view");
    Require(aliased, "the shared views could not be aliased");
    Require(reportedAtOther, "a write consumed at one view before an alias was never reported at the other view");
    Require(quietAfter, "the views of a new alias are reported again after their first collect");
}
#endif

#ifdef _WIN32
struct MapperWindow {
    std::uintptr_t base = 0;
    std::size_t size = 0;

    MapperWindow() {
        int error = 0;
        GuestArena::GuestArenaMapperWindow_nid_no_patch(&base, &size, &error);
        Require(size != 0, "the AMM window is not reserved: " + std::system_category().message(error));
    }

    std::uint64_t End() const { return base + size; }
};

class WindowRange {
public:
    static constexpr std::size_t Bytes = 4 * Block;

    explicit WindowRange(std::uint64_t at) : address(at) { Commit(); }
    ~WindowRange() { Reset(); }
    WindowRange(const WindowRange&) = delete;
    WindowRange& operator=(const WindowRange&) = delete;

    std::uint64_t Address() const { return address; }
    volatile std::uint8_t& operator[](std::size_t offset) const { return reinterpret_cast<volatile std::uint8_t*>(address)[offset]; }

    void Commit() const {
        GuestArena::GuestArenaCommit_nid_postfix(reinterpret_cast<void*>(address), Bytes, PAGE_READWRITE, Bytes);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, Bytes);
    }

    void Reset() const {
        GuestArena::GuestArenaReset_nid_postfix(reinterpret_cast<void*>(address), Bytes);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, Bytes);
    }

private:
    std::uint64_t address;
};

std::uint64_t CollectNow(std::uint64_t address, std::size_t bytes) {
    BumpCollectEpoch();
    return CollectWrites(address, bytes);
}

void CheckWindowStores() {
    const MapperWindow window;
    for (const auto base : {std::uint64_t{window.base}, window.base + window.size / 2, window.End() - WindowRange::Bytes}) {
        const WindowRange range(base);
        const auto fresh = CollectNow(base, WindowRange::Bytes);
        Require(fresh != 0 && Watched(base, WindowRange::Bytes), "committed AMM window memory is not collected");
        Require(UnchangedSince(base, WindowRange::Bytes, fresh), "AMM window memory nothing wrote reads as changed");
        const auto stamp = NewestStamp(base, WindowRange::Bytes);
        Require(stamp != 0 && stamp <= fresh, "committed AMM window memory has no stamp");

        range[Block + 7] = 0x21;
        const auto written = CollectNow(base, WindowRange::Bytes);
        Require(written > fresh && CpuWroteSince(base + Block, Block, fresh), "a CPU store into the AMM window was missed");
        Require(UnchangedSince(base, Block, fresh) && !UnchangedSince(base + Block, Block, fresh) && UnchangedSince(base + 2 * Block, 2 * Block, fresh), "a CPU store into the AMM window did not stamp exactly its block");
        Require(NewestStamp(base, WindowRange::Bytes) > fresh && NewestStamp(base, Block) == stamp, "a CPU store into the AMM window did not advance exactly its stamp");

        Runs runs;
        const auto committed = CollectCommittedWrites(base, WindowRange::Bytes, runs);
        Require(committed != 0 && runs == Runs{{base, base + WindowRange::Bytes}} && UnchangedCommittedSince(runs, committed), "committed AMM window memory reads as changed after its collect");
        range[3 * Block] = 0x22;
        Require(CollectNow(base, WindowRange::Bytes) != 0 && !UnchangedCommittedSince(runs, committed), "a CPU store into committed AMM window memory was missed");

        const auto stored = MarkWritten(base + 2 * Block, Block);
        Require(stored != 0 && StoredAllSince_nid_no_patch(base + 2 * Block, Block, stored - 1), "a driver store into the AMM window is not stamped");
        Require(!UnchangedSince(base + 2 * Block, Block, stored - 1) && NewestStamp(base, WindowRange::Bytes) == stored, "a driver store into the AMM window did not advance its stamp");

        const auto beforeImport = CollectNow(base, WindowRange::Bytes);
        Require(ImportWatched(base, WindowRange::Bytes, [&] {
            range[3 * Block + 4096] = 0x23;
            return true;
        }) && Watched(base, WindowRange::Bytes), "an import removed AMM window memory from the write watch");
        Require(CollectNow(base, WindowRange::Bytes) != 0 && !UnchangedSince(base + 3 * Block, Block, beforeImport), "a CPU store during an AMM window import was missed");

        Unwatch(base + Block, Block);
        Require(!Watched(base + Block, 4096) && Watched(base, Block) && Watched(base + 2 * Block, 2 * Block), "an unwatched AMM window block did not leave the write watch alone");
        Require(CollectNow(base, WindowRange::Bytes) == 0, "an unwatched AMM window block is collected");
        const auto beside = CollectNow(base, Block);
        const auto driver = TrackerGeneration();
        Require(MarkWritten(base + Block - 64, 128) == 0 && !UnchangedSince(base, Block, beside), "a driver store across an unwatched AMM window block left its watched neighbour unchanged");
        Require(NewestStamp(base, Block) > driver, "a driver store across an unwatched AMM window block did not advance its neighbour's stamp");
        Rewatch(PageSpan(base + Block, Block));
        Require(Watched(base, WindowRange::Bytes), "a settled AMM window import did not return to the write watch");
        const auto rewatched = CollectNow(base, WindowRange::Bytes);
        range[Block] = 0x24;
        Require(rewatched != 0 && CollectNow(base, WindowRange::Bytes) != 0 && !UnchangedSince(base + Block, Block, rewatched), "a CPU store into rewatched AMM window memory was missed");
    }
}

thread_local unsigned windowWalks = 0;

void CountWalk(int point) {
    if (point == 1) ++windowWalks;
}

void CheckWindowLastBlock() {
    const MapperWindow window;
    const WindowRange range(window.End() - WindowRange::Bytes);
    const auto last = window.End() - Block;
    SetObservationHookForTest(&CountWalk);
    BumpCollectEpoch();
    const auto collected = CollectWrites(last, Block);
    Require(collected != 0 && windowWalks == 1, "the last block of the AMM window is not collected");
    Require(CollectWrites(last, Block) != 0 && windowWalks == 1, "the collect of the last AMM window block was not published");
    Require(CollectWrites(range.Address(), WindowRange::Bytes) != 0 && windowWalks == 2, "the blocks before the last AMM window block were not collected once");
    Require(CollectWrites(range.Address(), WindowRange::Bytes) != 0 && windowWalks == 2, "a collect that ends at the AMM window end was not published");
    SetObservationHookForTest(nullptr);
    range[WindowRange::Bytes - 1] = 0x31;
    Require(CollectNow(range.Address(), WindowRange::Bytes) != 0 && !UnchangedSince(last, Block, collected), "a CPU store into the last byte of the AMM window was missed");
    Require(UnchangedSince(range.Address(), 3 * Block, collected), "a CPU store into the last AMM window block stamped the blocks before it");
    const auto stored = MarkWritten(window.End() - 4, 4);
    Require(stored != 0 && NewestStamp(last, Block) == stored && NewestStamp(last, 2 * Block) == stored, "a driver store into the last AMM window bytes did not advance the stamp");
    Require(MarkWritten(window.End() - 64, 128) == 0 && !UnchangedSince(last, Block, stored), "a driver store across the AMM window end left its last block unchanged");
    const auto crossed = TrackerGeneration();
    range[WindowRange::Bytes - 1] = 0x32;
    Runs written;
    Require(CollectWrittenBlocks(last, Block, crossed, written) != 0 && written == Runs{{window.End() - 4096, window.End()}}, "a CPU store into the last page of the AMM window is not listed as that page");
}

void CheckWindowUnmap() {
    const MapperWindow window;
    const WindowRange range(window.base);
    const auto base = range.Address();
    Runs runs;
    const auto collected = CollectNow(base, WindowRange::Bytes);
    const auto committed = CollectCommittedWrites(base, WindowRange::Bytes, runs);
    Require(collected != 0 && committed != 0 && UnchangedCommittedSince(runs, committed), "committed AMM window memory is not collected");
    range.Reset();
    Require(CollectWrites(base, WindowRange::Bytes) == 0 && CollectWritesUncached(base, WindowRange::Bytes) == 0, "AMM window memory unmapped while watched is still collected");
    range.Commit();
    Require(CollectNow(base, WindowRange::Bytes) != 0 && !UnchangedSince(base, WindowRange::Bytes, collected) && !UnchangedCommittedSince(runs, committed), "AMM window memory mapped again reads as unchanged");
    Unwatch(base, WindowRange::Bytes);
    Require(!Watched(base, Block), "AMM window memory did not leave the write watch");
    range.Reset();
    range.Commit();
    Require(Watched(base, WindowRange::Bytes), "AMM window memory mapped again kept an old exclusion");
}

void CheckWindowConcurrentWriter() {
    const MapperWindow window;
    const WindowRange range(window.End() - WindowRange::Bytes);
    const auto base = range.Address();
    std::atomic_ref<std::uint32_t> counter(*reinterpret_cast<std::uint32_t*>(base + 2 * Block + 4096));
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        while (!stop.load(std::memory_order_acquire)) counter.fetch_add(1, std::memory_order_release);
    });
    struct Join {
        std::atomic<bool>& stop;
        std::thread& writer;
        ~Join() {
            stop.store(true, std::memory_order_release);
            if (writer.joinable()) writer.join();
        }
    } join{stop, writer};
    for (unsigned round = 0; round < 500; ++round) {
        const auto collected = CollectNow(base, WindowRange::Bytes);
        Require(collected != 0, "AMM window memory is not collected beside its writer");
        const auto seen = counter.load(std::memory_order_acquire);
        while (counter.load(std::memory_order_acquire) == seen) std::this_thread::yield();
        Require(CollectNow(base, WindowRange::Bytes) != 0 && !UnchangedSince(base + 2 * Block, Block, collected), "a store of a concurrent AMM window writer was missed");
        Require(UnchangedSince(base, 2 * Block, collected) && UnchangedSince(base + 3 * Block, Block, collected), "a concurrent AMM window writer changed blocks it did not store into");
    }
    stop.store(true, std::memory_order_release);
    writer.join();
    const auto settled = CollectNow(base, WindowRange::Bytes);
    Require(CollectNow(base, WindowRange::Bytes) != 0 && UnchangedSince(base, WindowRange::Bytes, settled), "AMM window memory reads as changed after its writer stopped");
}

void CheckWindowDirectViews() {
    const MapperWindow window;
    const std::uint64_t first = window.base;
    const auto second = first + 64 * Block;
    struct Views {
        std::array<std::uint64_t, 2> addresses;
        HANDLE section;
        ~Views() {
            for (const auto address : addresses) GuestArena::GuestArenaReset_nid_postfix(reinterpret_cast<void*>(address), WindowRange::Bytes);
            if (section == nullptr) return;
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
    } views{{first, second}, CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, WindowRange::Bytes, nullptr)};
    Require(views.section != nullptr, "cannot create the AMM window backing");
    const auto map = [&](std::uint64_t address) {
        GuestArena::GuestArenaMapDirect_nid_postfix(reinterpret_cast<void*>(address), WindowRange::Bytes, views.section, 0, PAGE_READWRITE);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, WindowRange::Bytes);
        Require(Watched(address, WindowRange::Bytes), "a direct memory view in the AMM window is not watched");
    };
    map(first);
    const auto alone = CollectNow(first, WindowRange::Bytes);
    *reinterpret_cast<volatile std::uint8_t*>(first + 3 * Block) = 0x61;
    Require(alone != 0 && CollectNow(first, WindowRange::Bytes) != 0 && !UnchangedSince(first + 3 * Block, Block, alone) && UnchangedSince(first, 3 * Block, alone), "a CPU store into a direct memory view in the AMM window did not stamp exactly its block");
    map(second);
    const auto shared = CollectNow(second, WindowRange::Bytes);
    Require(shared != 0 && UnchangedSince(second, WindowRange::Bytes, shared), "a second AMM window view of direct memory is not collected");
    *reinterpret_cast<volatile std::uint8_t*>(first + 0x5000) = 0x62;
    Require(CollectNow(second, WindowRange::Bytes) != 0 && !UnchangedSince(second, Block, shared), "a CPU store through one AMM window view of direct memory was missed at the other");
}

const WindowRange* resetOnCompare = nullptr;

void ResetCompared(std::uint64_t, std::size_t) {
    if (resetOnCompare != nullptr) resetOnCompare->Reset();
    resetOnCompare = nullptr;
}

void CheckWindowCompare() {
    const MapperWindow window;
    const WindowRange range(window.base);
    std::vector<std::byte> expected(2 * Block, std::byte{0x40});
    const auto at = range.Address() + Block;
    std::memset(reinterpret_cast<void*>(range.Address()), 0x40, WindowRange::Bytes);
    Require(CompareMapped(at, expected) == Compare::Equal, "equal AMM window bytes compare unequal");
    range[2 * Block + 5] = 0x41;
    Require(CompareMapped(at, expected) == Compare::Differs, "a compare missed an AMM window store");
    range[2 * Block + 5] = 0x40;
    resetOnCompare = &range;
    SetCompareMappedHook(&ResetCompared);
    const auto raced = CompareMapped(at, expected);
    SetCompareMappedHook(nullptr);
    Require(resetOnCompare == nullptr && raced == Compare::Unmapped, "AMM window memory unmapped during its compare was not reported unmapped");
}

void CheckWindowBesideArena() {
    constexpr std::uint64_t LeafBytes = std::uint64_t{1} << 32;
    const MapperWindow window;
    std::uintptr_t arena = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arena, &arenaBytes);
    const auto arenaEnd = std::uint64_t{arena} + arenaBytes;
    Require((arenaBytes - 1) / LeafBytes < (window.base - arena) / LeafBytes, "the arena and the AMM window share a tracking leaf");
    Runs written;
    for (const auto outside : {arenaEnd, arenaEnd + (((window.base - arenaEnd) / 2) & ~(std::uint64_t{Block} - 1)), std::uint64_t{window.base} - Block, window.End()}) {
        const auto before = NewestStamp(outside, Block);
        Rewatch(PageSpan(outside, Block));
        Require(!Watched(outside, 1) && CollectWritesUncached(outside, Block) == 0 && CollectWrittenBlocks(outside, Block, 1, written) == 0, "memory outside the arena and the AMM window is tracked");
        Require(MarkWritten(outside, Block) == 0 && NewestStamp(outside, Block) > before, "a driver store outside the arena and the AMM window is not noted");
    }
    for (const auto edge : {arenaEnd, std::uint64_t{window.base}, window.End()}) Require(!Watched(edge - 4096, 8192) && CollectWrittenBlocks(edge - 4096, 8192, 1, written) == 0, "a range across an end of the arena or the AMM window is tracked");
    Require(!Watched(arenaEnd - 4096, window.base - arenaEnd + 8192), "a range from the arena into the AMM window is watched");

    const WindowRange range(window.base);
    const auto top = GuestArena::GuestArenaHighestFree_nid_no_patch(Block, Block);
    auto* memory = static_cast<volatile std::uint8_t*>(GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(top, Block, Block));
    Require(memory != nullptr, "cannot reserve the last free arena block");
    const auto below = reinterpret_cast<std::uint64_t>(memory);
    GuestArena::GuestArenaCommit_nid_postfix(reinterpret_cast<void*>(below), Block, PAGE_READWRITE, Block);
    const auto collectBoth = [&] {
        BumpCollectEpoch();
        const auto first = CollectWrites(below, Block);
        const auto second = CollectWrites(range.Address(), Block);
        Require(first != 0 && second != 0, "the arena and the AMM window are not collected beside each other");
        return second;
    };
    const auto collected = collectBoth();
    range[0] = 0x51;
    const auto stored = collectBoth();
    Require(!UnchangedSince(range.Address(), Block, collected) && UnchangedSince(below, Block, collected), "a store into the first AMM window block did not stamp exactly it");
    memory[Block - 1] = 0x52;
    collectBoth();
    Require(!UnchangedSince(below, Block, stored) && UnchangedSince(range.Address(), Block, stored), "a store into the last free arena block did not stamp exactly it");
    GuestArena::GuestArenaReset_nid_postfix(reinterpret_cast<void*>(below), Block);
    GuestArena::GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(below), Block);
}

void CheckMapperWindow(std::string_view part) {
    SetCollectPrefetch(false);
    if (part == "stores") CheckWindowStores();
    else if (part == "last-block") CheckWindowLastBlock();
    else if (part == "unmap") CheckWindowUnmap();
    else if (part == "concurrent-writer") CheckWindowConcurrentWriter();
    else if (part == "direct-views") CheckWindowDirectViews();
    else if (part == "compare") CheckWindowCompare();
    else if (part == "beside-arena") CheckWindowBesideArena();
    else Require(false, "unknown AMM window check");
}
#endif

int main(int argc, char** argv) {
    try {
#ifdef _WIN32
        if (std::wstring_view(GetCommandLineW()).ends_with(MetadataCommitMode)) {
            return CheckMetadataCommit() ? 0 : 77;
        }
#endif
        if (!WriteWatched()) {
            std::cout << "no write watching: skipped\n";
            return 77;
        }
#ifdef _WIN32
        if (argc == 3 && std::string_view(argv[1]) == "--mapper-window") {
            CheckMapperWindow(argv[2]);
            std::cout << "AMM window " << argv[2] << " test passed\n";
            return 0;
        }
#endif
        if (argc == 2 && std::string_view(argv[1]) == "--alias-after-consume") {
#if defined(__linux__)
            if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
                std::cout << "no Linux write watch: alias test skipped\n";
                return 77;
            }
            CheckAliasAfterConsumedWrite(true);
            CheckAliasAfterConsumedWrite(false);
            std::cout << "alias after consume tests passed\n";
            return 0;
#else
            std::cout << "write watch aliases are Linux only: skipped\n";
            return 77;
#endif
        }
        if (argc == 2 && std::string_view(argv[1]) == "--generation-wrap") {
            CheckGenerationWrap();
            std::cout << "generation wrap test passed\n";
            return 0;
        }
#if defined(__linux__)
        if (argc == 2 && std::string_view(argv[1]) == "--publication-bench") {
            CheckStoreOutlastsPublications();
            CheckPublicationBench();
            return 0;
        }
#endif
#if defined(__APPLE__) || defined(__linux__)
        if (argc == 2 && std::string_view(argv[1]) == "--import-over-read-traps") {
            CheckImportOverReadTraps();
            std::cout << "import over read traps test passed\n";
            return 0;
        }
#if defined(__linux__)
        if (argc == 2 && std::string_view(argv[1]) == "--import-keeps-read-traps") {
            CheckImportKeepsReadTraps();
            std::cout << "import keeps read traps test passed\n";
            return 0;
        }
#endif
#endif
        if (argc == 2 && std::string_view(argv[1]) == "--mark-order") {
            CheckMarkPossiblyWrittenOrder();
            std::cout << "mark order test passed\n";
            return 0;
        }
#ifdef _WIN32
        if (std::wstring_view(GetCommandLineW()).ends_with(HostHoleMode)) {
            CheckHostHole();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(HostRegionIndexMode)) {
            CheckHostRegionIndex(false);
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(ResidentRemapMode)) {
            CheckResidentDirectMappingReuse();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(RewatchImportPagesMode)) {
            CheckRewatchImportPages();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(RewatchedSharedMode)) {
            CheckRewatchedDirectMemoryComparedWhenShared();
            CheckImportedDirectMemoryComparedWhenShared();
            CheckPrivateRewatchRefusesSharedDirectMemory();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(ImportAliasSharedMode)) {
            CheckImportAliasDemotedComparedWhenShared();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(SharedGenerationsMode)) {
            CheckComparedSharingGenerations();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(CpuWritePinMode)) {
            CheckCpuWritePin();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(FreshViewMode)) {
            CheckFreshViewPagesListed();
            return 0;
        }
        if (std::wstring_view(GetCommandLineW()).ends_with(OwnStoreImagesMode)) {
            CheckOwnStoreImages();
            return 0;
        }
#endif
        CheckSharedBlock();
        CheckStoredOverUsesPageEvidence();
        CheckDriverStoredOver();
#ifdef _WIN32
        CheckStoredOverSeesWriteBesideDriverStore();
#endif
        CheckRepeatedNeighbourStores();
        CheckStoredAllSince();
        CheckScatteredChangedStores();
        CheckSharedBlockProofs();
        CheckRepeatedPossibleStores();
        CheckOwnStore();
        CheckGpuWriteNotListed();
        CheckUnwatch();
        CheckCpuStoresOutliveTheWatch();
        CheckNewestStamp();
        CheckPartlyWatchedStore();
#ifndef _WIN32
        CheckWatchOverlaps();
        CheckWatchedMiddleStore();
#endif
        CheckCoarseRuns();
#ifdef _WIN32
        CheckSparseLeafBoundaries();
        CheckDeferredSharedImports();
        CheckPrivateMappingReuse();
        CheckRewatch();
        for (const auto kind : {LostDriverStore::Piece, LostDriverStore::PossiblePiece, LostDriverStore::Whole, LostDriverStore::PossibleWhole}) CheckRewatchKeepsDriverStores(kind);
        CheckRewatchMarkerLifetime();
        CheckUntrackedHint();
        CheckHostHoleInChild(HostHoleMode, ChildHostHole());
        CheckHostHoleInChild(MetadataCommitMode, ProbedHostHole());
        CheckFailedCollectUnwatch();
#endif
        CheckVersionRanges();
        CheckCollectBoundaries();
#ifdef _WIN32
        CheckWidenedCollectBesideUncommittedPages();
        CheckRefusedCollectBesideInaccessibleView();
        CheckFailedCollectKeepsTheWritesItReset();
#endif
        CheckImportWindow();
        CheckImportWindowTouchIsNotAStore();
        CheckImportWindowZeroPages();
        CheckImportTouchIsNotListedAsAStore();
        CheckImportWindowOtherThread();
        CheckImportWindowOverUnwatchedBlock();
        CheckImportWindowAcrossThreads();
#if defined(__linux__)
        CheckImportWindowOverAlias();
        CheckWriteAfterFreshReport();
        CheckLinkDuringCollect();
        CheckFailedWalkStoresAreUnproven();
#endif
        CheckStoreAcrossImports();
        CheckImportWindowFootprint();
        CheckUnwatchedImport();
        CheckImportWalkUnwatchHooks();
        CheckImportWalkHookKeepsLaterWindows();
        CheckUnwatchHooks();
        CheckCommittedRanges();
        CheckAdoptLatestEpoch();
        CheckBlocksUnchangedSince();
#ifndef _WIN32
        CheckOwnStoreImages();
#endif
#if defined(__linux__)
        CheckFaultAfterAnotherPublication();
        CheckWriteChangedIfHeldSameValue();
        CheckWriteChangedIfHeldWithoutAliasWriter();
        CheckPublicationKeepsPageProtection();
#elif defined(_WIN32)
        std::cout << "same-value publication regression skipped: the ordering fix needs an alias for a host write to a read-only guest page, which this platform does not provide (docs/dev/debt/changes/agc-same-value-publication-windows.md)\n";
#else
        std::cout << "same-value publication regression skipped: this change orders the store on Linux only\n";
#endif
    } catch (const std::exception& error) {
        std::cerr << "write tracking test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "write tracking tests passed\n";
    return 0;
}
