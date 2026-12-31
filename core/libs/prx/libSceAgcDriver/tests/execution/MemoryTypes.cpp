#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/MemoryTypes.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "../AllocationFailure.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace GuestMemory = AgcDriver::GuestMemory;
namespace MemoryTypes = AgcDriver::MemoryTypes;

constexpr std::size_t Page = 0x4000;
constexpr std::size_t MiB = 1024 * 1024;
constexpr std::size_t LedgerPage = 4096;
constexpr int CpuGpuReadWrite = 0x33;
constexpr int CpuReadWrite = 0x3;
constexpr int MapFixed = 0x10;
constexpr int Skipped = 77;
constexpr int TypeA = 0;
constexpr int TypeB = 3;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("memory types: " + message);
}

std::uintptr_t AddressOf(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

class Allocation {
public:
    Allocation(std::size_t size, int type) : bytes(size) {
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, Page, type, &phys) == 0, "cannot allocate direct memory of type " + std::to_string(type));
    }

    ~Allocation() {
        sceKernelReleaseDirectMemory(phys, bytes);
    }

    Allocation(const Allocation&) = delete;
    Allocation& operator=(const Allocation&) = delete;

    std::int64_t Physical() const { return phys; }

private:
    std::size_t bytes;
    std::int64_t phys = 0;
};

class Mapping {
public:
    Mapping(std::int64_t phys, std::size_t size, void* fixedAt = nullptr) : bytes(size), address(fixedAt) {
        Require(sceKernelMapDirectMemory(&address, bytes, CpuGpuReadWrite, fixedAt != nullptr ? MapFixed : 0, phys, 0) == 0, "cannot map direct memory");
        Require(fixedAt == nullptr || address == fixedAt, "a fixed mapping moved");
    }

    ~Mapping() {
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), bytes);
    }

    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    std::uintptr_t Address() const { return AddressOf(address); }
    unsigned char* Data() const { return static_cast<unsigned char*>(address); }

private:
    std::size_t bytes;
    void* address = nullptr;
};

std::uint64_t AllocatedOf(int type) {
    for (const auto& [found, bytes] : MemoryTypes::AllocatedByType()) {
        if (found == type) return bytes;
    }
    return 0;
}

std::string Describe(const std::vector<MemoryTypes::TypedPiece>& pieces) {
    std::string text = std::to_string(pieces.size()) + " pieces";
    for (const auto& piece : pieces) text += " [" + std::to_string(piece.begin) + ", " + std::to_string(piece.end) + ") phys " + std::to_string(piece.physical) + " type " + std::to_string(piece.type);
    return text;
}

void ReportsTheAllocatedTypeOfAMappedRange() {
    Allocation a(Page * 4, TypeA);
    Allocation b(Page * 2, TypeB);
    Mapping ma(a.Physical(), Page * 4);
    Mapping mb(b.Physical(), Page * 2);
    const auto pieces = MemoryTypes::Of(ma.Address() + Page, Page * 2);
    Require(pieces.size() == 1 && pieces[0].begin == ma.Address() + Page && pieces[0].end == ma.Address() + Page * 3 && pieces[0].type == TypeA && pieces[0].physical == static_cast<std::uint64_t>(a.Physical()) + Page, "type A range: " + Describe(pieces));
    const auto other = MemoryTypes::Of(mb.Address(), Page * 2);
    Require(other.size() == 1 && other[0].type == TypeB && other[0].physical == static_cast<std::uint64_t>(b.Physical()), "type B range: " + Describe(other));
}

void ReportsTheSameTypeAtBothAddressesOfAnAlias() {
    Require(sceKernelEnableDmemAliasing() == SCE_KERNEL_ERROR_EPERM, "direct memory aliasing result");
    Allocation b(Page * 2, TypeB);
    Mapping first(b.Physical(), Page * 2);
    Mapping second(b.Physical(), Page * 2);
    Require(first.Address() != second.Address(), "the alias landed on the first mapping");
    const auto one = MemoryTypes::Of(first.Address(), Page * 2);
    const auto two = MemoryTypes::Of(second.Address(), Page * 2);
    Require(one.size() == 1 && two.size() == 1, "alias: " + Describe(one) + " / " + Describe(two));
    Require(one[0].type == TypeB && two[0].type == TypeB && one[0].physical == two[0].physical && one[0].physical == static_cast<std::uint64_t>(b.Physical()), "alias: " + Describe(one) + " / " + Describe(two));
}

void SplitsARangeOverTwoTypesIntoTwoPieces() {
    Allocation a(Page * 2, TypeA);
    Allocation b(Page, TypeB);
    Mapping whole(a.Physical(), Page * 2);
    void* second = whole.Data() + Page;
    Require(sceKernelMapDirectMemory(&second, Page, CpuGpuReadWrite, MapFixed, b.Physical(), 0) == 0 && second == whole.Data() + Page, "cannot replace the second page with type B");
    const auto pieces = MemoryTypes::Of(whole.Address(), Page * 2);
    Require(pieces.size() == 2, "split: " + Describe(pieces));
    Require(pieces[0].begin == whole.Address() && pieces[0].end == whole.Address() + Page && pieces[0].type == TypeA && pieces[0].physical == static_cast<std::uint64_t>(a.Physical()), "split first: " + Describe(pieces));
    Require(pieces[1].begin == whole.Address() + Page && pieces[1].end == whole.Address() + Page * 2 && pieces[1].type == TypeB && pieces[1].physical == static_cast<std::uint64_t>(b.Physical()), "split second: " + Describe(pieces));
}

void ReportsNothingForFlexibleOrUnmappedMemory() {
    void* flexible = nullptr;
    Require(sceKernelMapFlexibleMemory(&flexible, Page * 2, CpuReadWrite, 0) == 0, "cannot map flexible memory");
    const auto pieces = MemoryTypes::Of(AddressOf(flexible), Page * 2);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), Page * 2) == 0, "cannot unmap flexible memory");
    Require(pieces.empty(), "flexible: " + Describe(pieces));
    std::uintptr_t unmapped = 0;
    {
        Allocation a(Page, TypeA);
        Mapping gone(a.Physical(), Page);
        unmapped = gone.Address();
    }
    const auto after = MemoryTypes::Of(unmapped, Page);
    Require(after.empty(), "unmapped: " + Describe(after));
    Require(MemoryTypes::Of(0, 0).empty(), "an empty range has pieces");
}

void CountsAllocatedBytesPerType() {
    const auto beforeA = AllocatedOf(TypeA);
    const auto beforeB = AllocatedOf(TypeB);
    {
        Allocation a(Page * 3, TypeA);
        Allocation b(Page * 5, TypeB);
        Require(AllocatedOf(TypeA) == beforeA + Page * 3, "type A allocated " + std::to_string(AllocatedOf(TypeA) - beforeA) + " more bytes, not " + std::to_string(Page * 3));
        Require(AllocatedOf(TypeB) == beforeB + Page * 5, "type B allocated " + std::to_string(AllocatedOf(TypeB) - beforeB) + " more bytes, not " + std::to_string(Page * 5));
    }
    Require(AllocatedOf(TypeA) == beforeA && AllocatedOf(TypeB) == beforeB, "released allocations are still counted");
}

void FindsTheNextPieceAcrossAGap() {
    void* base = nullptr;
    Require(sceKernelReserveVirtualRange(&base, Page * 3, 0, Page) == 0, "cannot reserve a virtual range");
    Allocation a(Page, TypeA);
    Allocation b(Page, TypeB);
    {
        Mapping first(a.Physical(), Page, base);
        Mapping third(b.Physical(), Page, static_cast<unsigned char*>(base) + Page * 2);
        const auto start = AddressOf(base);
        const auto both = MemoryTypes::Of(start, Page * 3);
        Require(both.size() == 2 && both[0].begin == start && both[0].end == start + Page && both[0].type == TypeA && both[1].begin == start + Page * 2 && both[1].end == start + Page * 3 && both[1].type == TypeB && both[1].physical == static_cast<std::uint64_t>(b.Physical()), "direct, gap, direct: " + Describe(both));
        const auto after = MemoryTypes::Of(start + Page, Page * 2);
        Require(after.size() == 1 && after[0].begin == start + Page * 2 && after[0].end == start + Page * 3 && after[0].type == TypeB, "gap, direct: " + Describe(after));
        const auto gap = MemoryTypes::Of(start + Page, Page);
        Require(gap.empty(), "gap alone: " + Describe(gap));
    }
    sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), Page * 3);
}

int Query() {
    ReportsTheAllocatedTypeOfAMappedRange();
    ReportsTheSameTypeAtBothAddressesOfAnAlias();
    SplitsARangeOverTwoTypesIntoTwoPieces();
    FindsTheNextPieceAcrossAGap();
    ReportsNothingForFlexibleOrUnmappedMemory();
    CountsAllocatedBytesPerType();
    std::puts("memory type query tests passed");
    return 0;
}

struct FakeRegion {
    std::uint64_t virtualBase;
    std::uint64_t bytes;
    std::uint64_t physical;
    int type;
};

constexpr std::uint64_t V1 = 0x10000000;
constexpr std::uint64_t V2 = 0x20000000;
constexpr std::uint64_t V3 = 0x30000000;
constexpr std::uint64_t V4 = 0x38000000;
constexpr std::uint64_t Outside = 0x40000000;
constexpr std::uint64_t OutsideCpu = 0x41000000;

std::vector<MemoryTypes::TypedPiece> FakeLookup(std::uint64_t address, std::size_t bytes) {
    static const std::vector<FakeRegion> regions{{V1, 8 * MiB, 0, 0}, {V2, 8 * MiB, 0, 0}, {V3, 4 * MiB, 16 * MiB, 3}, {V4, 4 * MiB, 32 * MiB, 9}};
    std::vector<MemoryTypes::TypedPiece> pieces;
    for (const auto& region : regions) {
        const auto begin = std::max(address, region.virtualBase);
        const auto end = std::min(address + bytes, region.virtualBase + region.bytes);
        if (begin < end) pieces.push_back({begin, end, region.physical + (begin - region.virtualBase), region.type});
    }
    return pieces;
}

std::vector<std::pair<int, std::uint64_t>> FakeAllocated() {
    return {{0, 8 * MiB}, {3, 4 * MiB}, {5, 2 * MiB}};
}

const MemoryTypes::TypeTotal& TotalOf(const MemoryTypes::Summary& summary, int type) {
    for (const auto& total : summary.types) {
        if (total.type == type) return total;
    }
    throw std::runtime_error("memory types: no total for type " + std::to_string(type));
}

std::string Bytes(const MemoryTypes::TypeTotal& total) {
    return "cpu " + std::to_string(total.cpu) + " gpu " + std::to_string(total.gpu) + " both " + std::to_string(total.both);
}

int Ledger() {
    MemoryTypes::Forget();
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V1, 2 * MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V2 + MiB, 2 * MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V1 + 6 * MiB - 2 * LedgerPage, 4 * LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V1 + 2 * MiB, 2 * MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V1 + 3 * MiB + MiB / 2, LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V3 + 0x10, MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V3 + 2 * MiB, LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V3 + 2 * MiB + 8, 16);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V3 + 4 * MiB - 2 * LedgerPage, 4 * LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V4, MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, Outside, MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, OutsideCpu, 2 * MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V3 + 3 * MiB, 0);
    const auto summary = MemoryTypes::Summarize(&FakeLookup, &FakeAllocated);
    Require(summary.types.size() == 4, std::to_string(summary.types.size()) + " types, not 4");
    const auto& a = TotalOf(summary, 0);
    Require(a.allocated == 8 * MiB, "type 0 allocated " + std::to_string(a.allocated));
    Require(a.cpu == 3 * MiB + 5 * LedgerPage, "type 0 " + Bytes(a) + ": cpu is not 3 MiB + 20 KiB (an alias counted twice, or a write across a block edge lost)");
    Require(a.gpu == 2 * MiB && a.both == MiB + LedgerPage, "type 0 " + Bytes(a) + ": not gpu 2 MiB, both 1 MiB + 4 KiB");
    Require(a.cpuAfterGpu == LedgerPage, "type 0 cpu after gpu " + std::to_string(a.cpuAfterGpu) + ", not the one page the CPU wrote after the GPU");
    const auto& b = TotalOf(summary, 3);
    Require(b.cpuAfterGpu == 0, "type 3 cpu after gpu " + std::to_string(b.cpuAfterGpu) + ": a CPU write before the GPU write counted as after it");
    Require(b.cpu == LedgerPage && b.gpu == MiB + 4 * LedgerPage && b.both == LedgerPage, "type 3 " + Bytes(b) + ": not cpu 4 KiB, gpu 1 MiB + 16 KiB, both 4 KiB (a partial page counts whole, a page written by both counts once in each)");
    const auto& c = TotalOf(summary, 5);
    Require(c.allocated == 2 * MiB && c.cpu == 0 && c.gpu == 0 && c.both == 0, "type 5 was written: " + Bytes(c));
    const auto& d = TotalOf(summary, 9);
    Require(d.allocated == 0 && d.cpu == MiB && d.gpu == 0, "type 9 without an allocation: allocated " + std::to_string(d.allocated) + " " + Bytes(d));
    Require(summary.outsideCpu == 2 * MiB && summary.outsideGpu == MiB + 2 * LedgerPage, "outside cpu " + std::to_string(summary.outsideCpu) + " gpu " + std::to_string(summary.outsideGpu) + ": not 2 MiB and 1 MiB + 8 KiB");
    const std::string expected = "[memtype] type 0: allocated 8.0 MiB, cpu wrote 3.0 (37.7 %), gpu wrote 2.0 (25.0 %), both 1.0 (12.5 %), cpu after gpu 0.0 (0.0 %), cpu unproven 0.0 (0.0 %), gpu only 1.0 (12.5 %); type 3: allocated 4.0 MiB, cpu wrote 0.0 (0.1 %), gpu wrote 1.0 (25.4 %), both 0.0 (0.1 %), cpu after gpu 0.0 (0.0 %), cpu unproven 0.0 (0.0 %), gpu only 1.0 (25.3 %); type 5: allocated 2.0 MiB, cpu wrote 0.0 (0.0 %), gpu wrote 0.0 (0.0 %), both 0.0 (0.0 %), cpu after gpu 0.0 (0.0 %), cpu unproven 0.0 (0.0 %), gpu only 0.0 (0.0 %); type 9: allocated 0.0 MiB, cpu wrote 1.0 (0.0 %), gpu wrote 0.0 (0.0 %), both 0.0 (0.0 %), cpu after gpu 0.0 (0.0 %), cpu unproven 0.0 (0.0 %), gpu only 0.0 (0.0 %); outside direct memory: cpu 2.0 MiB, gpu 1.0 MiB, cpu unproven 0.0 MiB";
    const auto text = MemoryTypes::Format(summary);
    Require(text == expected, "formatted as\n" + text + "\ninstead of\n" + expected);
    const auto blank = MemoryTypes::Format(MemoryTypes::Summary{});
    Require(blank == "[memtype] outside direct memory: cpu 0.0 MiB, gpu 0.0 MiB, cpu unproven 0.0 MiB", "an empty summary formatted as " + blank);
    MemoryTypes::Forget();
    const auto empty = MemoryTypes::Summarize(&FakeLookup, &FakeAllocated);
    Require(empty.outsideCpu == 0 && empty.outsideGpu == 0 && TotalOf(empty, 0).cpu == 0 && TotalOf(empty, 0).gpu == 0, "Forget kept noted pages");
    MemoryTypes::Note(GuestMemory::WriterSource::Unproven, V1, 2 * MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V2 + MiB, MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V1 + MiB, 2 * MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Unproven, V3, LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Gpu, V3, 3 * LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Unproven, Outside, MiB);
    MemoryTypes::Note(GuestMemory::WriterSource::Unproven, OutsideCpu, 2 * LedgerPage);
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, OutsideCpu, LedgerPage);
    const auto doubted = MemoryTypes::Summarize(&FakeLookup, &FakeAllocated);
    const auto& e = TotalOf(doubted, 0);
    Require(e.cpu == MiB && e.gpu == 2 * MiB && e.unproven == MiB && e.gpuOnly == MiB && e.cpuAfterGpu == 0, "type 0 " + Bytes(e) + " unproven " + std::to_string(e.unproven) + " gpu only " + std::to_string(e.gpuOnly) + ": a page one alias proves written is still unproven, or an unproven page counts as gpu only");
    const auto& f = TotalOf(doubted, 3);
    Require(f.cpu == 0 && f.unproven == LedgerPage && f.gpuOnly == 2 * LedgerPage && f.cpuAfterGpu == 0, "type 3 " + Bytes(f) + " unproven " + std::to_string(f.unproven) + " gpu only " + std::to_string(f.gpuOnly));
    Require(doubted.outsideCpu == LedgerPage && doubted.outsideUnproven == MiB + LedgerPage, "outside cpu " + std::to_string(doubted.outsideCpu) + " unproven " + std::to_string(doubted.outsideUnproven));
    const auto columns = MemoryTypes::Format(doubted);
    const std::string expectedColumns = "[memtype] type 0: allocated 8.0 MiB, cpu wrote 1.0 (12.5 %), gpu wrote 2.0 (25.0 %), both 1.0 (12.5 %), cpu after gpu 0.0 (0.0 %), cpu unproven 1.0 (12.5 %), gpu only 1.0 (12.5 %); type 3: allocated 4.0 MiB, cpu wrote 0.0 (0.0 %), gpu wrote 0.0 (0.3 %), both 0.0 (0.0 %), cpu after gpu 0.0 (0.0 %), cpu unproven 0.0 (0.1 %), gpu only 0.0 (0.2 %); type 5: allocated 2.0 MiB, cpu wrote 0.0 (0.0 %), gpu wrote 0.0 (0.0 %), both 0.0 (0.0 %), cpu after gpu 0.0 (0.0 %), cpu unproven 0.0 (0.0 %), gpu only 0.0 (0.0 %); outside direct memory: cpu 0.0 MiB, gpu 0.0 MiB, cpu unproven 1.0 MiB";
    Require(columns == expectedColumns, "formatted as\n" + columns + "\ninstead of\n" + expectedColumns);
    MemoryTypes::Forget();
    AgcDriver::Tests::SetAllocationFailureCountdown(0);
    try {
        MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V1, LedgerPage);
    } catch (const std::bad_alloc&) {
        AgcDriver::Tests::SetAllocationFailureCountdown(-1);
        Require(false, "a ledger allocation failure escaped Note");
    }
    AgcDriver::Tests::SetAllocationFailureCountdown(-1);
    const auto partial = MemoryTypes::Format(MemoryTypes::Summarize(&FakeLookup, &FakeAllocated));
    Require(partial.ends_with("; incomplete: out of memory while recording writes"), "a report over an unrecorded write formatted as " + partial);
    MemoryTypes::Forget();
    Require(!MemoryTypes::Summarize(&FakeLookup, &FakeAllocated).incomplete, "Forget kept the report marked incomplete");
    MemoryTypes::Note(GuestMemory::WriterSource::Cpu, V1, LedgerPage);
    const MemoryTypes::Lookup failing = [](std::uint64_t, std::size_t) -> std::vector<MemoryTypes::TypedPiece> { throw std::bad_alloc(); };
    Require(!MemoryTypes::Report(failing, &FakeAllocated), "a report that could not be built was reported as printed");
    Require(MemoryTypes::Report(&FakeLookup, &FakeAllocated), "a report that could be built was skipped");
    MemoryTypes::Forget();
    std::puts("memory type ledger tests passed");
    return 0;
}

struct Seen {
    std::uint64_t cpu = 0;
    std::uint64_t gpu = 0;
    std::uint64_t cpuAfterGpu = 0;
    std::uint64_t unproven = 0;
};

Seen SeenOver(std::uintptr_t address, std::size_t bytes) {
    const auto lookup = [address, bytes](std::uint64_t at, std::size_t length) {
        std::vector<MemoryTypes::TypedPiece> pieces;
        const auto begin = std::max<std::uint64_t>(at, address);
        const auto end = std::min<std::uint64_t>(at + length, address + bytes);
        if (begin < end) pieces.push_back({begin, end, begin, TypeB});
        return pieces;
    };
    const auto summary = MemoryTypes::Summarize(lookup, [] { return std::vector<std::pair<int, std::uint64_t>>{}; });
    for (const auto& total : summary.types) {
        if (total.type == TypeB) return {total.cpu, total.gpu, total.cpuAfterGpu, total.unproven};
    }
    return {};
}

std::string Describe(const Seen& seen) {
    return "cpu " + std::to_string(seen.cpu) + " gpu " + std::to_string(seen.gpu) + " unproven " + std::to_string(seen.unproven);
}

void Collect(std::uintptr_t address, std::size_t bytes) {
    GuestMemory::BumpCollectEpoch();
    static_cast<void>(GuestMemory::CollectWrites(address, bytes));
}

std::span<const std::byte> BytesOf(const std::vector<unsigned char>& bytes) {
    return std::span<const std::byte>(reinterpret_cast<const std::byte*>(bytes.data()), bytes.size());
}

constexpr std::size_t Block = 0x10000;

Seen DirectSeen() {
    for (const auto& total : MemoryTypes::Summarize().types) {
        if (total.type == TypeB) return {total.cpu, total.gpu, total.cpuAfterGpu, total.unproven};
    }
    return {};
}

void LeavesAnUntouchedFirstCollectUncounted(std::uintptr_t collected) {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    GuestMemory::BumpCollectEpoch();
    const auto before = GuestMemory::CollectWrites(collected, Page);
    Collect(mapping.Address(), Block);
    Require(!GuestMemory::UnchangedSince(mapping.Address(), Block, before), "a first collect no longer reports its range changed");
    const auto seen = SeenOver(mapping.Address(), Block);
    Require(seen.cpu == 0 && seen.gpu == 0 && seen.unproven == 0, "a first collect of pages nobody stored to: " + Describe(seen));
}

void LeavesAReadBeforeTheFirstCollectUnproven() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    volatile const unsigned char* data = mapping.Data();
    Require(data[LedgerPage] == 0, "a new mapping is not blank");
    Collect(mapping.Address(), Block);
    const auto seen = SeenOver(mapping.Address(), Block);
    Require(seen.cpu == 0 && seen.unproven == LedgerPage, "a first collect of a page that was only read: " + Describe(seen));
}

void CountsAStoreBeforeTheFirstCollect() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    mapping.Data()[Page + LedgerPage + 1] = 1;
    Collect(mapping.Address(), Block);
    const auto seen = SeenOver(mapping.Address(), Block);
    const auto page = SeenOver(mapping.Address() + Page + LedgerPage, LedgerPage);
    Require(seen.cpu == LedgerPage && page.cpu == LedgerPage, "one store before the first collect: " + Describe(seen));
}

void LeavesAMarkOverNeverCollectedPagesToTheGpu() {
    Allocation a(Block * 3, TypeB);
    Mapping mapping(a.Physical(), Block * 3);
    const auto block = (mapping.Address() + Block - 1) & ~(Block - 1);
    MemoryTypes::Forget();
    GuestMemory::MarkWritten(block + Page, Page);
    const auto untouched = SeenOver(block, Block);
    Require(untouched.cpu == 0 && untouched.gpu == Page, "a mark over never-collected pages: " + Describe(untouched));
    auto* const next = mapping.Data() + (block + Block - mapping.Address());
    MemoryTypes::Forget();
    next[0] = 1;
    GuestMemory::MarkWritten(block + Block + Page, Page);
    const auto stored = SeenOver(block + Block, Block);
    const auto page = SeenOver(block + Block, LedgerPage);
    Require(stored.gpu == Page && stored.cpu == LedgerPage && page.cpu == LedgerPage, "a mark beside a stored page: " + Describe(stored));
}

void LeavesADriverStoreOverNeverCollectedPagesToTheGpu() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    const unsigned char value = 7;
    GuestMemory::StoreOwnBytes(mapping.Address() + Page, std::span<const std::byte>(reinterpret_cast<const std::byte*>(&value), 1));
    Collect(mapping.Address(), Block);
    const auto seen = SeenOver(mapping.Address(), Block);
    Require(seen.cpu == 0 && seen.gpu == LedgerPage, "a driver store into never-collected pages: " + Describe(seen));
}

void CountsAStoreAfterTheFirstCollect() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    Collect(mapping.Address(), Block);
    GuestMemory::MarkWritten(mapping.Address(), LedgerPage);
    mapping.Data()[1] = 1;
    Collect(mapping.Address(), Block);
    const auto seen = SeenOver(mapping.Address(), Block);
    Require(seen.cpu == LedgerPage && seen.cpuAfterGpu == LedgerPage, "a store after a first collect and a GPU write: " + Describe(seen) + " cpu after gpu " + std::to_string(seen.cpuAfterGpu));
}

void CountsAStoreAnArmedCollectTookBeforeTheFirstCollect() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    mapping.Data()[LedgerPage] = 1;
    Require(GuestMemory::ImportWatched(mapping.Address(), Block, [] { return true; }), "cannot import a never-collected mapping");
    const auto taken = SeenOver(mapping.Address(), Block);
    Require(taken.cpu == LedgerPage && taken.unproven == 0, "a store an import's armed collect took: " + Describe(taken));
    Collect(mapping.Address(), Block);
    const auto after = SeenOver(mapping.Address(), Block);
    Require(after.cpu == LedgerPage, "the first collect after an import: " + Describe(after));
}

void CountsAliasedPagesOnlyOnAStore() {
    Require(sceKernelEnableDmemAliasing() == SCE_KERNEL_ERROR_EPERM, "direct memory aliasing result");
    Allocation a(Page * 2, TypeB);
    Mapping first(a.Physical(), Page * 2);
    Mapping second(a.Physical(), Page * 2);
    MemoryTypes::Forget();
    Collect(first.Address(), Page * 2);
    Collect(second.Address(), Page * 2);
    const auto quiet = DirectSeen();
    Require(quiet.cpu == 0 && quiet.unproven == Page * 2, "a first collect of aliased pages: " + Describe(quiet));
    Mapping third(a.Physical(), Page * 2);
    Collect(first.Address(), Page * 2);
    Collect(second.Address(), Page * 2);
    Collect(third.Address(), Page * 2);
    const auto added = DirectSeen();
    Require(added.cpu == 0, "a further alias: " + Describe(added));
    second.Data()[LedgerPage] = 1;
    Collect(first.Address(), Page * 2);
    const auto stored = DirectSeen();
    Require(stored.cpu == LedgerPage && stored.unproven == Page * 2 - LedgerPage, "a store into an aliased page: " + Describe(stored));
}

void CountsAStoreMadeDuringAnImport() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    Require(GuestMemory::ImportWatched(mapping.Address(), Block, [&] {
        mapping.Data()[LedgerPage] = 1;
        return true;
    }), "cannot import a never-collected mapping");
    Collect(mapping.Address(), Block);
    const auto seen = SeenOver(mapping.Address(), Block);
    const auto page = SeenOver(mapping.Address() + LedgerPage, LedgerPage);
    Require(seen.cpu == LedgerPage && page.cpu == LedgerPage && seen.unproven == 0, "a store during an import: " + Describe(seen));
}

void LeavesAStoreDuringAnUnwatchingImportUnproven() {
    Allocation a(Block, TypeB);
    Mapping mapping(a.Physical(), Block);
    MemoryTypes::Forget();
    Require(GuestMemory::ImportWatched(mapping.Address(), Block, [&] {
        mapping.Data()[LedgerPage] = 1;
        return true;
    }, false), "cannot import a never-collected mapping without watching it");
    const auto seen = SeenOver(mapping.Address(), Block);
    const auto page = SeenOver(mapping.Address() + LedgerPage, LedgerPage);
    Require(seen.cpu == 0 && seen.unproven == LedgerPage && page.unproven == LedgerPage, "a store during an unwatching import: " + Describe(seen));
}

void LeavesADriverStoreThroughOneAliasToTheGpu() {
    Require(sceKernelEnableDmemAliasing() == SCE_KERNEL_ERROR_EPERM, "direct memory aliasing result");
    Allocation a(Page, TypeB);
    Mapping first(a.Physical(), Page);
    Mapping second(a.Physical(), Page);
    Collect(first.Address(), Page);
    Collect(second.Address(), Page);
    MemoryTypes::Forget();
    const unsigned char value = 7;
    GuestMemory::StoreOwnBytes(first.Address(), std::span<const std::byte>(reinterpret_cast<const std::byte*>(&value), 1));
    Collect(second.Address(), Page);
    const auto seen = DirectSeen();
    Require(seen.cpu == 0 && seen.gpu == LedgerPage, "a driver store through one alias: " + Describe(seen));
}

void LeavesADemotedMappingUncounted() {
    Require(sceKernelEnableDmemAliasing() == SCE_KERNEL_ERROR_EPERM, "direct memory aliasing result");
    Allocation a(Page * 2, TypeB);
    Mapping first(a.Physical(), Page * 2);
    MemoryTypes::Forget();
    Collect(first.Address(), Page * 2);
    Mapping second(a.Physical(), Page * 2);
    Collect(first.Address(), Page * 2);
    const auto seen = DirectSeen();
    Require(seen.cpu == 0 && seen.unproven == Page * 2, "a collect after a demotion: " + Describe(seen));
}

void LeavesARealImportOfUntouchedMemoryUncounted() {
    const auto device = OpenVulkanTestDevice();
    if (!device) return;
    using namespace AgcDriver::Graphics;
    auto context = device->graphicsContext();
    Allocation a(MiB * 4, TypeB);
    Mapping mapping(a.Physical(), MiB * 4);
    MemoryTypes::Forget();
    for (const auto& [offset, bytes] : {std::pair{std::size_t{0}, MiB * 2}, std::pair{MiB, MiB * 2}, std::pair{std::size_t{0}, MiB * 4}}) {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        Require(HostImportFor(context, mapping.Address() + offset, bytes, ImportRequester::Access) != nullptr, "cannot import untouched direct memory");
    }
    Collect(mapping.Address(), MiB * 4);
    const auto seen = SeenOver(mapping.Address(), MiB * 4);
    Require(seen.cpu == 0, "a real import of memory nobody touched: " + Describe(seen));
}

void CountsFirstCollectsByTheirStores(std::uintptr_t collected) {
    LeavesAnUntouchedFirstCollectUncounted(collected);
    LeavesAReadBeforeTheFirstCollectUnproven();
    CountsAStoreBeforeTheFirstCollect();
    LeavesAMarkOverNeverCollectedPagesToTheGpu();
    LeavesADriverStoreOverNeverCollectedPagesToTheGpu();
    CountsAStoreAfterTheFirstCollect();
    CountsAStoreAnArmedCollectTookBeforeTheFirstCollect();
    CountsAStoreMadeDuringAnImport();
    LeavesAStoreDuringAnUnwatchingImportUnproven();
    CountsAliasedPagesOnlyOnAStore();
    LeavesADemotedMappingUncounted();
    LeavesADriverStoreThroughOneAliasToTheGpu();
}

int Hooks() {
    if (!GuestMemory::WriteWatched()) {
        std::puts("skipped, the guest arena is not write-watched");
        return Skipped;
    }
    GuestMemory::SetCollectPrefetch(false);
    Allocation b(Page * 6, TypeB);
    Mapping mapping(b.Physical(), Page * 6);
    const auto base = mapping.Address();
    Collect(base, Page * 6);
    MemoryTypes::Forget();
    GuestMemory::SetWriterHook(nullptr);
    mapping.Data()[0] = 1;
    Collect(base, Page);
    GuestMemory::MarkWritten(base + Page, Page);
    const auto unhooked = SeenOver(base, Page * 6);
    Require(unhooked.cpu == 0 && unhooked.gpu == 0, "recorded writes without a hook: " + Describe(unhooked));
    GuestMemory::SetWriterHook(&MemoryTypes::Note);
    Collect(base, Page);
    const auto quiet = SeenOver(base, Page);
    Require(quiet.cpu == 0 && quiet.gpu == 0, "a collect over a page nobody stored to: " + Describe(quiet));
    mapping.Data()[5] = 2;
    Collect(base, Page);
    const auto cpu = SeenOver(base, Page);
    Require(cpu.cpu == LedgerPage && cpu.gpu == 0, "a CPU store seen through a collect: " + Describe(cpu));
    GuestMemory::MarkWritten(base + Page, Page);
    const auto marked = SeenOver(base + Page, Page);
    Require(marked.gpu == Page && marked.cpu == 0, "a GPU write marked written: " + Describe(marked));
    Allocation c(Page, TypeB);
    Mapping uncollected(c.Physical(), Page);
    GuestMemory::MarkWritten(uncollected.Address(), Page);
    const auto first = SeenOver(uncollected.Address(), Page);
    Require(first.gpu == Page && first.cpuAfterGpu == 0, "a GPU write marked before the first collect: " + Describe(first) + " cpu after gpu " + std::to_string(first.cpuAfterGpu));
    const unsigned char value = 7;
    GuestMemory::StoreOwnBytes(base + Page * 2, std::span<const std::byte>(reinterpret_cast<const std::byte*>(&value), 1));
    Collect(base + Page * 2, Page);
    const auto stored = SeenOver(base + Page * 2, Page);
    Require(stored.gpu == LedgerPage && stored.cpu == 0, "a driver store: " + Describe(stored));
    GuestMemory::NoteGpuPending(base + Page * 3, Page);
    const auto invalidated = SeenOver(base + Page * 3, Page);
    Require(invalidated.gpu == 0 && invalidated.cpu == 0, "a pending invalidation without a GPU write: " + Describe(invalidated));
    GuestMemory::NoteGpuWrite(base + Page * 3, Page);
    const auto pending = SeenOver(base + Page * 3, Page);
    Require(pending.gpu == Page && pending.cpu == 0, "a pending GPU result: " + Describe(pending));
    const std::vector<unsigned char> original(Page, 0);
    GuestMemory::WriteChanged(base + Page * 4, BytesOf(original), BytesOf(original));
    const auto unchanged = SeenOver(base + Page * 4, Page);
    Require(unchanged.gpu == 0 && unchanged.cpu == 0, "a write-back that changes nothing: " + Describe(unchanged));
    auto changed = original;
    changed[LedgerPage + 3] = 9;
    GuestMemory::WriteChanged(base + Page * 5, BytesOf(changed), BytesOf(original));
    const auto one = SeenOver(base + Page * 5, Page);
    Require(one.gpu == LedgerPage && one.cpu == 0, "a write-back that changes one byte: " + Describe(one));
    MemoryTypes::Forget();
    const std::vector<unsigned char> before(LedgerPage * 3, 0);
    auto ends = before;
    ends[0] = 1;
    ends[LedgerPage * 2] = 2;
    Require(GuestMemory::WriteChangedIfHeld(base + Page * 4, BytesOf(ends), BytesOf(before), 0) == 0, "a held write-back lost bytes");
    const auto held = SeenOver(base + Page * 4, LedgerPage * 3);
    Require(held.gpu == LedgerPage * 2 && held.cpu == 0, "a held write-back that changes the first and third page: " + Describe(held));
    MemoryTypes::Forget();
    mapping.Data()[Page * 5 + LedgerPage * 2] = 3;
    Require(GuestMemory::WriteChangedIfHeld(base + Page * 5, BytesOf(ends), BytesOf(before), 0) == 1, "a held write-back over a changed byte did not report it lost");
    const auto lost = SeenOver(base + Page * 5, LedgerPage * 3);
    Require(lost.gpu == LedgerPage, "a held write-back that loses the third page: " + Describe(lost));
    MemoryTypes::Forget();
    AgcDriver::Tests::SetAllocationFailureCountdown(0);
    std::size_t refused = 0;
    try {
        refused = GuestMemory::WriteChangedIfHeld(base + Page, BytesOf(ends), BytesOf(before), 0);
    } catch (const std::bad_alloc&) {
        AgcDriver::Tests::SetAllocationFailureCountdown(-1);
        Require(false, "a ledger allocation failure escaped a held write-back");
    }
    AgcDriver::Tests::SetAllocationFailureCountdown(-1);
    Require(refused == 0 && mapping.Data()[Page] == 1 && mapping.Data()[Page + LedgerPage * 2] == 2, "a ledger allocation failure interrupted a held write-back");
    Require(MemoryTypes::Summarize().incomplete, "a write the ledger could not record did not mark the report incomplete");
    CountsFirstCollectsByTheirStores(base);
    LeavesARealImportOfUntouchedMemoryUncounted();
    GuestMemory::SetWriterHook(nullptr);
    MemoryTypes::Forget();
    std::puts("memory type hook tests passed");
    return 0;
}

int Slice() {
    if (!GuestMemory::WriteWatched()) {
        std::puts("skipped, the guest arena is not write-watched");
        return Skipped;
    }
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    using namespace AgcDriver::Graphics;
    constexpr std::size_t LayerBytes = 65536;
    GuestTextureResource resource{};
    resource.width = resource.height = 128;
    resource.depthOrLastArray = 1;
    resource.mipCount = resource.allocatedMipCount = 1;
    resource.tileMode = TextureTileMode::kLinear;
    resource.dimension = TextureDimension::k2DArray;
    resource.format = 20;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    const auto geometry = DescribeSurface(resource);
    Require(geometry.layers == 2 && geometry.guestBytes == LayerBytes * 2 && geometry.GuestLayerOffset(1) == LayerBytes, "the slice fixture does not have two separate 64 KiB layers");
    Allocation b(LayerBytes * 2, TypeB);
    Mapping mapping(b.Physical(), LayerBytes * 2);
    resource.baseAddress = mapping.Address();
    Collect(mapping.Address(), LayerBytes * 2);
    auto context = device->graphicsContext();
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    std::shared_ptr<StorageTexture> texture;
    struct Cleanup {
        Recorder& recorder;
        std::shared_ptr<StorageTexture>& texture;
        ~Cleanup() {
            GuestMemory::SetWriterHook(nullptr);
            MemoryTypes::Forget();
            std::lock_guard gpu(GuestMemory::GpuMutex());
            recorder.Sync();
            if (texture) texture->Flush("memory type slice cleanup");
            recorder.Sync();
            texture.reset();
        }
    } cleanup{recorder, texture};
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        texture = StorageTexture::Create(context, detiler, resource, 0);
        recorder.Sync();
    }
    MemoryTypes::Forget();
    GuestMemory::SetWriterHook(&MemoryTypes::Note);
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        texture->MarkSliceDirty(0);
    }
    const auto written = SeenOver(mapping.Address(), LayerBytes);
    const auto untouched = SeenOver(mapping.Address() + LayerBytes, LayerBytes);
    Require(written.gpu == LayerBytes && written.cpu == 0, "the pending layer: " + Describe(written));
    Require(untouched.gpu == 0 && untouched.cpu == 0, "the layer that is not pending: " + Describe(untouched));
    std::puts("memory type slice test passed");
    return 0;
}

}

int main(int argc, char** argv) {
    try {
#ifndef _WIN32
        std::puts("skipped, the memory type report is built for Windows only");
        return Skipped;
#endif
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if (mode == "hooks") return Hooks();
        if (mode == "slice") return Slice();
        if (mode == "query") return Query();
        if (mode == "ledger") return Ledger();
        if (!mode.empty()) {
            std::cerr << "usage: agc_driver_memory_types_tests [query|ledger|hooks|slice]\n";
            return 2;
        }
        if (const int result = Query(); result != 0) return result;
        return Ledger();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
