#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceAmpr/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

namespace {
using namespace AgcDriver::GuestMemory;
constexpr std::size_t Unit = 65536;
constexpr std::size_t ChunkGuestBytes = 256ull << 20u;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class Range {
public:
    explicit Range(std::size_t bytes) : bytes(bytes) {
        data = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, ChunkGuestBytes));
        Require(data != nullptr, "cannot reserve page-state fixture");
    }

    ~Range() {
        {
            GuestAllocations::Mutation mutation;
            for (const auto offset : committed) mutation.Remove(data + offset);
        }
        GuestArena::GuestArenaReset_nid_postfix(data, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
    }

    std::byte* Commit(std::size_t offset, std::size_t length = Unit, std::size_t allocation = Unit) {
        auto* at = data + offset;
        GuestArena::GuestArenaCommit_nid_postfix(at, length, PAGE_READWRITE, allocation);
        std::memset(at, 0x5b, length);
        GuestAllocations::Mutation mutation;
        mutation.Add(at, length, true, true, true);
        committed.push_back(offset);
        return at;
    }

    std::byte* Data() const { return data; }

private:
    std::byte* data = nullptr;
    std::size_t bytes;
    std::vector<std::size_t> committed;
};

std::size_t PrivateBytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)), "cannot query page-state fixture private commit");
    return counters.PrivateUsage;
}

void CheckMetadata() {
    Range range(3 * ChunkGuestBytes);
    auto* data = range.Commit(0);
    const auto before = PrivateBytes();
    Require(Accessible(data, Unit, true), "committed fixture is inaccessible");
    const auto after = PrivateBytes();
    const auto added = after > before ? after - before : 0;
    std::printf("page-permission initialization: %zu bytes of private commit\n", added);
    Require(added < (16ull << 20u), "page permissions committed a dense arena table");
    const auto queried = PrivateBytes();
    Require(!Accessible(range.Data() + 2 * ChunkGuestBytes, Unit), "reserved fixture tail is accessible");
    Require(PrivateBytes() < queried + (4ull << 20u), "querying reserved pages allocated untouched metadata chunks");
}

void CheckBoundaries() {
    constexpr auto span = 3 * ChunkGuestBytes;
    Range range(span);
    const std::array<std::size_t, 4> offsets{0, ChunkGuestBytes - Unit, ChunkGuestBytes, 2 * ChunkGuestBytes + Unit};
    for (const auto offset : offsets) range.Commit(offset);
    auto* block = range.Data();
    std::atomic<bool> begin{false};
    std::atomic<unsigned> errors{0};
    std::vector<std::thread> readers;
    for (unsigned reader = 0; reader < 8; ++reader) {
        readers.emplace_back([&] {
            while (!begin.load(std::memory_order_acquire)) std::this_thread::yield();
            for (unsigned round = 0; round < 500; ++round) {
                if (!Accessible(block + offsets.back(), Unit, true)) errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    begin.store(true, std::memory_order_release);
    for (auto& reader : readers) reader.join();
    Require(errors.load() == 0, "concurrent page-state publication changed access");
    for (const auto offset : offsets) {
        std::array<std::byte, 16> copy{};
        Read(reinterpret_cast<std::uint64_t>(block + offset), copy);
        Require(std::all_of(copy.begin(), copy.end(), [](std::byte value) { return value == std::byte{0x5b}; }), "page cache changed guest bytes");
    }
    Require(Accessible(block + ChunkGuestBytes - Unit, 2 * Unit, true), "adjacent chunks lost their boundary pages");
    const auto described = DescribeCommitted(reinterpret_cast<std::uint64_t>(block), span, true);
    std::uint64_t total = 0;
    for (const auto& [first, last] : described.ranges) total += last - first;
    Require(!described.whole && total == offsets.size() * Unit, "reserved holes were reported committed");
    auto* changed = block + offsets[1];
    const auto protect = [&](bool writable) {
        GuestAllocations::Mutation mutation;
        mutation.Protect(changed, Unit, true, writable, true, [&] {
            const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
            DWORD previous = 0;
            Require(VirtualProtect(changed, Unit, protection, &previous) != 0, "cannot protect page-state fixture");
            GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(changed), Unit, protection);
        });
    };
    protect(false);
    Require(Accessible(changed, Unit) && !Accessible(changed, Unit, true), "protection invalidation retained writable state");
    protect(true);
    Require(Accessible(changed, Unit, true), "restored writable state was not discovered");
    GuestArena::GuestArenaReset_nid_postfix(block, Unit);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(block), Unit);
    Require(!Accessible(block, Unit), "decommitted pages remained readable");
    GuestArena::GuestArenaCommit_nid_postfix(block, Unit, PAGE_READWRITE, Unit);
    Require(Accessible(block, Unit, true), "access observer did not invalidate inaccessible state after commit");
    std::puts("page-state boundaries, publication, holes and invalidation passed");
}

void CheckRuns() {
    constexpr std::size_t page = 4096;
    constexpr std::size_t count = 1536;
    constexpr auto bytes = count * page;
    using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    Range range(3 * ChunkGuestBytes);
    auto* guest = range.Commit(ChunkGuestBytes - 512 * page, bytes);
    const auto base = reinterpret_cast<std::uint64_t>(guest);
    const auto expected = [&](std::size_t index, std::size_t length = 1) {
        Ranges result;
        if (index != 0) result.emplace_back(base, base + index * page);
        if (index + length < count) result.emplace_back(base + (index + length) * page, base + bytes);
        return result;
    };
    const auto protect = [&](std::size_t index, bool writable) {
        auto* at = guest + index * page;
        GuestAllocations::Mutation mutation;
        mutation.Protect(at, page, true, writable, true, [&] {
            const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
            DWORD previous = 0;
            Require(VirtualProtect(at, page, protection, &previous) != 0, "cannot protect run fixture page");
            GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(at), page, protection);
        });
    };
    const Ranges whole{{base, base + bytes}};
    Require(DescribeCommitted(base, bytes, true).whole, "run fixture was not fully writable");
    for (const std::size_t index : {0, 63, 64, 511, 512, 513, 700, 1023, 1024, 1535}) {
        protect(index, false);
        Require(!Accessible(guest, bytes, true) && Accessible(guest, bytes), "a protected page retained writable access in a summarized run");
        Require(CommittedRanges(base, bytes, true) == expected(index), "a block or chunk boundary retained a stale summary");
        Require(CommittedRanges(base, bytes) == whole, "readable ranges changed around a read-only page");
        Require(CommittedRanges(base + 1, bytes - 2, true) == [&] {
            auto clipped = expected(index);
            if (!clipped.empty() && clipped.front().first == base) ++clipped.front().first;
            if (!clipped.empty() && clipped.back().second == base + bytes) --clipped.back().second;
            return clipped;
        }(), "an unaligned run crossed a protected page");
        protect(index, true);
        Require(DescribeCommitted(base, bytes, true).whole, "restored run was not writable");
    }
    auto* hole = guest + 512 * page;
    GuestArena::GuestArenaReset_nid_postfix(hole, Unit);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(hole), Unit);
    Require(!Accessible(hole, page), "a decommitted page retained cached access");
    Require(CommittedRanges(base, bytes) == expected(512, Unit / page), "decommitted pages retained a block summary");
    GuestArena::GuestArenaCommit_nid_postfix(hole, Unit, PAGE_READWRITE, Unit);
    Require(DescribeCommitted(base, bytes, true).whole, "recommit did not clear inaccessible state and its summary");
    std::atomic<bool> done{false};
    std::atomic<std::size_t> epoch{0};
    std::atomic<std::size_t> changed{0};
    std::array<std::atomic<std::size_t>, 2> observed{};
    std::atomic<unsigned> errors{0};
    std::vector<std::thread> readers;
    for (std::size_t reader = 0; reader < observed.size(); ++reader) {
        readers.emplace_back([&, reader] {
            while (!done.load(std::memory_order_acquire)) {
                const auto phase = epoch.load(std::memory_order_acquire);
                if (phase > observed[reader].load(std::memory_order_relaxed)) {
                    const auto index = changed.load(std::memory_order_relaxed);
                    if (CommittedRanges(base, bytes, true) != ((phase & 1) != 0 ? expected(index) : whole)) errors.fetch_add(1, std::memory_order_relaxed);
                    observed[reader].store(phase, std::memory_order_release);
                } else static_cast<void>(DescribeCommitted(base, bytes, true));
            }
        });
    }
    const auto publish = [&](std::size_t phase, std::size_t index) {
        changed.store(index, std::memory_order_relaxed);
        epoch.store(phase, std::memory_order_release);
        for (auto& seen : observed) {
            while (seen.load(std::memory_order_acquire) < phase) std::this_thread::yield();
        }
    };
    for (std::size_t round = 0; round < 128; ++round) {
        const auto index = (round * 37 + 511) % count;
        protect(index, false);
        publish(2 * round + 1, index);
        protect(index, true);
        publish(2 * round + 2, index);
    }
    for (std::size_t round = 0; round < 2000; ++round) {
        const auto index = 448 + round % 128;
        protect(index, false);
        protect(index, true);
    }
    protect(512, false);
    publish(257, 512);
    done.store(true, std::memory_order_release);
    for (auto& reader : readers) reader.join();
    Require(errors.load() == 0 && CommittedRanges(base, bytes, true) == expected(512), "concurrent scans retained a stale block summary");
    protect(512, true);
    std::array<std::byte, 16> copy{};
    Read(base, copy);
    Require(std::all_of(copy.begin(), copy.end(), [](std::byte value) { return value == std::byte{0x5b}; }), "summary scans changed guest data");
    Range edge(2 * ChunkGuestBytes);
    constexpr std::size_t edgePages = 512;
    const auto edgeFirst = reinterpret_cast<std::uint64_t>(edge.Commit(ChunkGuestBytes - edgePages * page, edgePages * page));
    const Ranges edgeRun{{edgeFirst, edgeFirst + edgePages * page}};
    Require(CommittedRanges(edgeFirst, edgePages * page, true) == edgeRun, "the run before an unallocated chunk was not writable");
    Require(!DescribeCommitted(edgeFirst, edgePages * page + Unit, true).whole && CommittedRanges(edgeFirst, edgePages * page + Unit, true) == edgeRun, "a run into an unallocated chunk was reported past its committed pages");
    std::puts("page-state block scans across 64-page, 512-page and sparse-chunk boundaries passed");
}

constexpr std::uint64_t AmmPage = 0x4000;
constexpr std::int32_t AmmRead = 0x01;
constexpr std::int32_t AmmReadWrite = 0x03;

struct AmmCommands {
    alignas(8) std::array<std::uint8_t, 4096> memory{};
    Apr::CommandBufferObject buffer{};
    std::uint64_t gatherState = 0;
    std::uint64_t scatterState = 0;

    AmmCommands() {
        Require(sceAmprCommandBufferConstructor(&buffer) == 0 && sceAmprAprCommandBufferConstructor(&buffer, &gatherState, &scatterState) == 0 && sceAmprCommandBufferSetBuffer(&buffer, memory.data(), static_cast<std::uint32_t>(memory.size())) == 0, "cannot construct an AMM command buffer");
    }

    void Submit() {
        std::uint32_t id = 0;
        Require(sceAmprAmmSubmitCommandBuffer3(memory.data(), sceAmprCommandBufferGetCurrentOffset(&buffer), 0, &id) == 0 && sceAmprAmmWaitCommandBufferCompletion(id) == 0, "an AMM submission failed");
    }
};

bool CachedAccess(std::uint64_t address, std::uint64_t bytes, bool writable) {
    const bool accessible = Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes), writable);
    Require(!accessible || PageStateCachedForTest(address, bytes), "accessible AMM window pages were not cached");
    const bool again = Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes), writable);
    Require(accessible == again, "two checks of the same AMM window pages disagree");
    return accessible;
}

void RequireUnreadable(std::uint64_t address) {
    std::array<std::byte, 16> copy{};
    bool refused = false;
    try {
        Read(address, copy);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "a read of unmapped AMM window pages was not refused");
}

bool CheckMapperWindow() {
    std::uintptr_t windowBase = 0;
    std::size_t windowBytes = 0;
    int windowError = 0;
    GuestArena::GuestArenaMapperWindow_nid_no_patch(&windowBase, &windowBytes, &windowError);
    if (windowBase == 0) {
        std::puts("no AMM window: skipped");
        return false;
    }
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t multimapStart = 0;
    std::uint64_t multimapEnd = 0;
    Require(sceAmprAmmGetVirtualAddressRanges(&start, &end, &multimapStart, &multimapEnd) == 0 && start >= windowBase && multimapEnd <= windowBase + windowBytes, "the AMM ranges are outside the AMM window");
    std::int64_t pool = -1;
    std::int64_t direct = -1;
    const auto directMemory = static_cast<std::int64_t>(sceKernelGetDirectMemorySize());
    Require(sceAmprAmmGiveDirectMemory(0, directMemory, 4 * AmmPage, AmmPage, 1, &pool) == 0 && sceAmprAmmGiveDirectMemory(0, directMemory, AmmPage, AmmPage, 0, &direct) == 0, "cannot give the AMM direct memory");
    const auto mapped = start + 64 * AmmPage;
    const auto moved = start + 80 * AmmPage;
    const auto prt = start + 96 * AmmPage;
    const auto alias = multimapStart + 64 * AmmPage;
    Require(!CachedAccess(mapped, 2 * AmmPage, false) && !CachedAccess(moved, AmmPage, false) && !CachedAccess(prt, 2 * AmmPage, false) && !CachedAccess(alias, AmmPage, false), "reserved AMM pages read as accessible");

    AmmCommands map;
    Require(sceAmprAmmCommandBufferMap(&map.buffer, mapped, 2 * AmmPage, 0, AmmReadWrite) == 0, "cannot record an AMM map");
    map.Submit();
    Require(CachedAccess(mapped, 2 * AmmPage, true), "an AMM map left its pages inaccessible");

    AmmCommands protect;
    Require(sceAmprAmmCommandBufferModifyProtect(&protect.buffer, mapped, AmmPage, AmmRead, 0x02) == 0, "cannot record an AMM protection change");
    protect.Submit();
    Require(CachedAccess(mapped, AmmPage, false) && !CachedAccess(mapped, AmmPage, true), "an AMM protection change kept a stale writable state");
    Require(CachedAccess(mapped + AmmPage, AmmPage, true), "an AMM protection change forgot pages outside its range");

    AmmCommands unmap;
    Require(sceAmprAmmCommandBufferUnmap(&unmap.buffer, mapped, AmmPage) == 0, "cannot record an AMM unmap");
    unmap.Submit();
    Require(!CachedAccess(mapped, AmmPage, false), "an unmapped AMM page reads as accessible");
    RequireUnreadable(mapped);
    Require(CachedAccess(mapped + AmmPage, AmmPage, true), "an AMM unmap forgot pages outside its range");

    AmmCommands mapDirect;
    Require(sceAmprAmmCommandBufferMapDirect(&mapDirect.buffer, mapped, static_cast<std::uint64_t>(direct), AmmPage, 0, AmmReadWrite) == 0, "cannot record an AMM direct map");
    mapDirect.Submit();
    Require(CachedAccess(mapped, AmmPage, true), "an AMM direct map after an unmap reads as inaccessible");
    *reinterpret_cast<volatile std::uint64_t*>(mapped) = 0x5a5a;

    AmmCommands remap;
    Require(sceAmprAmmCommandBufferRemap(&remap.buffer, moved, mapped, AmmPage, AmmRead) == 0, "cannot record an AMM remap");
    remap.Submit();
    Require(!CachedAccess(mapped, AmmPage, false), "the source of an AMM remap reads as accessible");
    Require(CachedAccess(moved, AmmPage, false) && !CachedAccess(moved, AmmPage, true), "the target of an AMM remap does not read as read-only");
    Require(*reinterpret_cast<volatile std::uint64_t*>(moved) == 0x5a5a, "an AMM remap lost the page contents");

    AmmCommands multimap;
    Require(sceAmprAmmCommandBufferMultiMap(&multimap.buffer, alias, moved, AmmPage, AmmReadWrite) == 0, "cannot record an AMM alias map");
    multimap.Submit();
    Require(CachedAccess(alias, AmmPage, true) && *reinterpret_cast<volatile std::uint64_t*>(alias) == 0x5a5a, "an AMM alias view reads as inaccessible");
    Require(CachedAccess(moved, AmmPage, false) && !CachedAccess(moved, AmmPage, true), "an AMM alias map changed the state of its source");
    AmmCommands unmapAlias;
    Require(sceAmprAmmCommandBufferUnmap(&unmapAlias.buffer, alias, AmmPage) == 0, "cannot record an AMM alias unmap");
    unmapAlias.Submit();
    Require(!CachedAccess(alias, AmmPage, false) && CachedAccess(moved, AmmPage, false), "an AMM alias unmap kept the alias or lost its source");

    AmmCommands reserve;
    Require(sceAmprAmmCommandBufferMapAsPrt(&reserve.buffer, prt, 2 * AmmPage) == 0, "cannot record an AMM PRT map");
    reserve.Submit();
    Require(CachedAccess(prt, 2 * AmmPage, false) && !CachedAccess(prt, 2 * AmmPage, true), "AMM PRT zero pages do not read as read-only");
    AmmCommands back;
    Require(sceAmprAmmCommandBufferAllocatePaForPrt(&back.buffer, prt, AmmPage, 0, AmmReadWrite) == 0, "cannot record an AMM PRT backing");
    back.Submit();
    Require(CachedAccess(prt, AmmPage, true) && !CachedAccess(prt + AmmPage, AmmPage, true), "backing AMM PRT pages kept their zero-page state");
    AmmCommands unback;
    Require(sceAmprAmmCommandBufferUnmapToPrt(&unback.buffer, prt, AmmPage) == 0, "cannot record an AMM PRT unbacking");
    unback.Submit();
    Require(CachedAccess(prt, AmmPage, false) && !CachedAccess(prt, AmmPage, true), "unbacking AMM PRT pages kept their writable state");
    AmmCommands release;
    Require(sceAmprAmmCommandBufferUnmap(&release.buffer, prt, 2 * AmmPage) == 0 && sceAmprAmmCommandBufferUnmap(&release.buffer, moved, AmmPage) == 0 && sceAmprAmmCommandBufferUnmap(&release.buffer, mapped + AmmPage, AmmPage) == 0, "cannot record the AMM releases");
    release.Submit();
    Require(!CachedAccess(prt, 2 * AmmPage, false) && !CachedAccess(moved, AmmPage, false) && !CachedAccess(mapped + AmmPage, AmmPage, false), "released AMM pages read as accessible");
    RequireUnreadable(moved);
    std::puts("AMM window page states: cached, and forgotten by map, protect, unmap, direct map, remap, alias map and unmap, PRT map, backing and unbacking");
    return true;
}

int CheckHostRegion() {
    constexpr std::size_t page = 4096;
    auto* block = static_cast<std::byte*>(HeapAlloc(GetProcessHeap(), 0, 4 * page));
    Require(block != nullptr, "cannot allocate a host-region fixture");
    auto* readable = reinterpret_cast<std::byte*>((reinterpret_cast<std::uintptr_t>(block) + page - 1) & ~static_cast<std::uintptr_t>(page - 1));
    auto* reserved = readable + page;
    if (!GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(reinterpret_cast<std::uintptr_t>(readable), 2 * page)) {
        HeapFree(GetProcessHeap(), 0, block);
        std::puts("the process heap is outside the guest arena's host regions");
        return 77;
    }
    Require(VirtualFree(reserved, page, MEM_DECOMMIT) != FALSE, "cannot decommit the host-region fixture");
    const bool accessible = Accessible(readable, page, true);
    const bool decommitted = !Accessible(reserved, page);
    Require(VirtualAlloc(reserved, page, MEM_COMMIT, PAGE_READWRITE) == reserved, "cannot commit the host-region fixture");
    const bool committed = Accessible(reserved, page, true);
    DWORD original = 0;
    Require(VirtualProtect(readable, page, PAGE_NOACCESS, &original) != FALSE, "cannot protect the host-region fixture");
    const bool hidden = !Accessible(readable, page);
    Require(VirtualProtect(readable, page, original, &original) != FALSE, "cannot restore the host-region fixture");
    HeapFree(GetProcessHeap(), 0, block);
    Require(accessible, "a committed host-region page was inaccessible");
    Require(decommitted, "a decommitted host-region page was accessible");
    Require(committed, "a host-region page committed again kept its inaccessible state");
    Require(hidden, "a host-region page made no-access kept its accessible state");
    std::puts("page states of host regions in the guest arena follow protection changes");
    return 0;
}
}

void CheckForgetStamps() {
    constexpr std::size_t bytes = 4 * Unit;
    auto* block = static_cast<std::byte*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(block != nullptr, "cannot allocate forget-stamp fixture");
    const auto address = reinterpret_cast<std::uint64_t>(block);
    const auto first = ForgetSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(block, Unit, true, true, false);
    }
    Require(ForgetStamp(address, Unit) > first, "a registry change after the first forget serial was read did not stamp its range");
    Require(ForgetStamp(address + 2 * Unit, Unit) <= first, "a registry change stamped a range it did not touch");
    const auto renewed = ForgetSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.RequireUnpinned(block, Unit);
    }
    Require(ForgetStamp(address, Unit) > renewed, "a mutation that renewed the backing of a range did not stamp it");
    Require(ForgetStamp(address + 2 * Unit, Unit) <= renewed, "renewing the backing of a range stamped another");
    const auto image = reinterpret_cast<std::uint64_t>(GetModuleHandleW(nullptr));
    const auto registered = ForgetSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterMainImage();
    }
    Require(ForgetStamp(image, Unit) > registered, "registering the main image did not stamp it");
    const auto again = ForgetSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterMainImage();
    }
    Require(ForgetStamp(image, Unit) <= again, "registering an image that was already registered stamped it again");
    HMODULE other = nullptr;
    Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&GetTickCount), &other) != 0 && other != nullptr, "cannot locate a second image");
    const auto otherImage = reinterpret_cast<std::uint64_t>(other);
    const auto loaded = ForgetSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterImage(other);
    }
    Require(ForgetStamp(otherImage, Unit) > loaded, "registering an image did not stamp it");
    const auto loadedAgain = ForgetSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterImage(other);
    }
    Require(ForgetStamp(otherImage, Unit) <= loadedAgain, "registering an image that was already registered stamped it again");
    {
        GuestAllocations::Mutation mutation;
        mutation.UnregisterImage(other);
    }
    {
        constexpr std::size_t Writers = 4u;
        constexpr std::size_t Iterations = 4000u;
        constexpr std::uint64_t Total = Writers * Iterations;
        const auto baseline = ForgetSerial();
        Require((baseline & 1u) == 0, "forget serial was odd before concurrent invalidations");
        std::atomic<std::uint64_t> completed{0};
        std::atomic<bool> failed{false};
        {
            std::vector<std::jthread> writers;
            writers.reserve(Writers);
            for (std::size_t worker = 0; worker < Writers; ++worker) {
                writers.emplace_back([&] {
                    for (std::size_t i = 0; i < Iterations; ++i) {
                        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, Unit);
                        completed.fetch_add(1, std::memory_order_release);
                    }
                });
            }
            auto prevEven = baseline;
            for (;;) {
                const auto s1 = ForgetSerial();
                const auto doneBefore = completed.load(std::memory_order_acquire);
                if (doneBefore + Writers + 1u > Total) break;
                if ((s1 & 1u) != 0) {
                    std::this_thread::yield();
                    continue;
                }
                if (s1 < prevEven) {
                    failed.store(true, std::memory_order_relaxed);
                    break;
                }
                prevEven = s1;
                const auto target = doneBefore + Writers + 1u;
                while (completed.load(std::memory_order_acquire) < target) std::this_thread::yield();
                if (ForgetStamp(address, Unit) <= s1) {
                    failed.store(true, std::memory_order_relaxed);
                    break;
                }
            }
        }
        Require(!failed.load(std::memory_order_relaxed), "concurrent ForgetPages produced a backwards even serial or failed to advance ForgetStamp");
        const auto afterConcurrent = ForgetSerial();
        Require((afterConcurrent & 1u) == 0, "forget serial stayed odd after concurrent invalidations finished");
        Require(afterConcurrent >= baseline + 2u * Total, "concurrent ForgetPages lost a serial advance");
        Require(ForgetStamp(address, Unit) > baseline && ForgetStamp(address, Unit) <= afterConcurrent, "concurrent ForgetPages left ForgetStamp out of bounds");
        Require(ForgetStamp(address + 2 * Unit, Unit) <= baseline, "concurrent ForgetPages stamped an unrelated range");
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(block);
    }
    Require(VirtualFree(block, 0, MEM_RELEASE) != 0, "cannot release forget-stamp fixture");
}

void CheckReadOnlyRuns() {
    constexpr std::size_t page = 4096;
    Range range(ChunkGuestBytes);
    auto* block = range.Commit(0, 4 * Unit, 4 * Unit);
    auto* readOnly = block + Unit;
    GuestAllocations::Mutation().Protect(readOnly, 3 * Unit, true, false, true, [&] {
        DWORD previous = 0;
        Require(VirtualProtect(readOnly, 3 * Unit, PAGE_READONLY, &previous) != 0, "cannot make the page-state fixture read-only");
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(readOnly), 3 * Unit, PAGE_READONLY);
    });
    Require(!PageStateCachedForTest(reinterpret_cast<std::uintptr_t>(readOnly), page), "the read-only range was described before its first query");
    Require(Accessible(readOnly, page) && PageStateCachedForTest(reinterpret_cast<std::uintptr_t>(readOnly), 3 * Unit), "with no private block armed, one query did not describe a whole read-only private range");
    Require(!Accessible(readOnly, page, true), "a read-only private range is writable");

    GuestArena::GuestArenaSetArmGate_nid_no_patch(+[] { return true; });
    const auto pagesBefore = GuestArena::GuestArenaWriteNoticePages_nid_no_patch();
    const bool armed = GuestArena::GuestArenaArmWriteNotices_nid_no_patch(reinterpret_cast<std::uintptr_t>(block), Unit);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    Require(armed && GuestArena::GuestArenaWriteNoticePages_nid_no_patch() - pagesBefore == Unit / page, "arming one private block did not count its pages");
    const auto query = [&](bool blockFirst, const std::string& when) {
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(block), 4 * Unit);
        const auto checkBlock = [&] { Require(Accessible(block, page, true), (when + ": a private block armed for write notices is not writable for the guest").c_str()); };
        const auto checkReadOnly = [&] { Require(Accessible(readOnly, page) && !Accessible(readOnly, page, true), (when + ": a read-only range beside an armed private block took the protection of the block").c_str()); };
        if (blockFirst) checkBlock();
        checkReadOnly();
        checkBlock();
        checkReadOnly();
    };
    query(true, "armed, the block queried first");
    query(false, "armed, the read-only range queried first");
    static_cast<volatile std::uint8_t*>(static_cast<void*>(block))[0] = 1;
    Require(!GuestArena::GuestArenaWriteNoticesArmed_nid_no_patch(reinterpret_cast<std::uintptr_t>(block), Unit), "a store left its private block armed for write notices");
    query(true, "after a store, the block queried first");
    query(false, "after a store, the read-only range queried first");
    std::puts("read-only private ranges are described whole until a private block is armed");
}

int main(int argc, char** argv) {
    try {
        Require(GuestArena::GuestArenaAvailable_nid_postfix(), "page-state fixture needs the guest arena");
        if (argc == 2 && std::string_view(argv[1]) == "--host-region") return CheckHostRegion();
        if (argc == 2 && std::string_view(argv[1]) == "--metadata") CheckMetadata();
        else if (argc == 2 && std::string_view(argv[1]) == "--runs") CheckRuns();
        else if (argc == 2 && std::string_view(argv[1]) == "--read-only-runs") CheckReadOnlyRuns();
        else if (argc == 2 && std::string_view(argv[1]) == "--forget-stamps") CheckForgetStamps();
        else if (argc == 2 && std::string_view(argv[1]) == "--mapper-window") return CheckMapperWindow() ? 0 : 77;
        else CheckBoundaries();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
