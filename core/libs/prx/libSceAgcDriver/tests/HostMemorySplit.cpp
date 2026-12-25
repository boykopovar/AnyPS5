#include "prx/libSceAgcDriver/Execution/include/HostMemorySplit.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <windows.h>

namespace {

constexpr std::uint64_t MiB = 1ull << 20u;
constexpr std::size_t PageBytes = 4096;

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    ++failures;
}

void Format() {
    AgcDriver::HostMemorySplit split;
    split.privateBytes = 1000 * MiB;
    split.guest = 100 * MiB;
    split.heaps = 600 * MiB;
    split.heapSummary = 500 * MiB;
    split.big = {2, 200 * MiB};
    split.mapped = 50 * MiB;
    split.mappedGuest = 10 * MiB;
    split.image = 30 * MiB;
    split.nvidia = 20 * MiB;
    split.otherBySize = {{{5, 3 * MiB}, {4, 40 * MiB}, {2, 7 * MiB}, {1, 20 * MiB}, {1, 30 * MiB}}};
    split.otherStacks = {3, 6 * MiB};
    split.otherWriteCombined = {1, 2 * MiB};
    split.otherExecutable = {2, 9 * MiB};
    split.otherCommon[0] = {32 * MiB, 1, 30 * MiB};
    split.otherCommon[1] = {3 * MiB / 2, 3, 6 * MiB};
    split.walkMs = 12.34;
    split.heapMs = 0.56;
    split.residencyMs = 7.89;
    split.residency[static_cast<std::size_t>(AgcDriver::HostMemoryClass::Guest)] = {90 * MiB, 80 * MiB, 0};
    split.residency[static_cast<std::size_t>(AgcDriver::HostMemoryClass::Heaps)] = {550 * MiB, 0, 0};
    split.residency[static_cast<std::size_t>(AgcDriver::HostMemoryClass::Other)] = {60 * MiB, 1 * MiB, 0};
    split.residency[static_cast<std::size_t>(AgcDriver::HostMemoryClass::WriteCombined)] = {2 * MiB, 0, 0};
    split.residency[static_cast<std::size_t>(AgcDriver::HostMemoryClass::Mapped)] = {40 * MiB, 0, 40 * MiB};
    split.residency[static_cast<std::size_t>(AgcDriver::HostMemoryClass::Image)] = {25 * MiB, 0, 20 * MiB};
    AgcDriver::HostHeapUsage process;
    process.handle = 0x1f0000;
    process.process = true;
    process.runtime = true;
    process.kind = AgcDriver::HostHeapKind::Nt;
    process.compatibility = 2;
    process.committed = 500 * MiB;
    process.reserved = 520 * MiB;
    process.allocated = 450 * MiB;
    process.segments = {3, 300 * MiB};
    process.largeBlocks = {7, 210 * MiB};
    AgcDriver::HostHeapUsage other;
    other.handle = 0x2a0000;
    split.heapList = {process, other};
    const std::string expected = "[hostmem-split] private 1000 MiB: guest 100, heaps 600 (2), big regions 200 (2), other private 100; mapped 50 (guest 10), image 30 (nv* 20); walk 12.3 ms (heaps 0.6 ms); process HeapSummary commits 500; "
                                 "other private by reserve: <1 MiB 5/3, 1-4 MiB 4/40, 4-16 MiB 2/7, 16-32 MiB 1/20, 32-64 MiB 1/30; "
                                 "of it with a guard page 3/6, write-combined 1/2, no-cache 0/0, executable 2/9; most common reserves: 32.00 MiB x1/30, 1.50 MiB x3/6; "
                                 "heap 0x1f0000 process crt nt lfh: committed 500, uncommitted 20, allocated 450, segments 3/300, large blocks 7/210; "
                                 "heap 0x2a0000 ? ?: segments 0/0, large blocks 0/0; "
                                 "resident: guest 90 (locked 80, shared 0), heaps 550 (locked 0, shared 0), big regions 0 (locked 0, shared 0), other private 60 (locked 1, shared 0), of it write-combined 2 (locked 0, shared 0), "
                                 "mapped guest 0 (locked 0, shared 0), mapped other 40 (locked 0, shared 40), image 25 (locked 0, shared 20); residency walk 7.9 ms";
    const auto text = AgcDriver::FormatHostMemorySplit(split);
    if (text != expected) std::fprintf(stderr, "got      %s\nexpected %s\n", text.c_str(), expected.c_str());
    Check(text == expected, "format");
    split.otherCommon = {};
    Check(AgcDriver::FormatHostMemorySplit(split).find("most common reserves: none; heap 0x1f0000") != std::string::npos, "format without a common reserve");
    split.heapSummary.reset();
    split.heapListComplete = false;
    Check(AgcDriver::FormatHostMemorySplit(split).find("heap enumeration incomplete; process HeapSummary unavailable;") != std::string::npos, "format without a heap summary");
    split.residencyQueried = false;
    Check(AgcDriver::FormatHostMemorySplit(split).find("; resident (QueryWorkingSetEx failed for part of the walk): guest 90 (locked 80, shared 0)") != std::string::npos, "format with a failed working set query");
}

const AgcDriver::HostHeapUsage* Find(const AgcDriver::HostMemorySplit& split, HANDLE heap) {
    for (const auto& usage : split.heapList)
        if (usage.handle == reinterpret_cast<std::uintptr_t>(heap)) return &usage;
    return nullptr;
}

std::uint64_t OutsideHeaps(const AgcDriver::HostMemorySplit& split) {
    auto bytes = split.big.bytes;
    for (const auto& bucket : split.otherBySize) bytes += bucket.bytes;
    return bytes;
}

void Partition(const AgcDriver::HostMemorySplit& split, const char* what) {
    Check(split.privateBytes == split.guest + split.heaps + OutsideHeaps(split), what);
}

void Attribution() {
    const auto first = AgcDriver::MeasureHostMemorySplit({}, 0);
    HANDLE heap = HeapCreate(0, 0, 0);
    Check(heap != nullptr, "HeapCreate");
    void* large = HeapAlloc(heap, 0, 8 * MiB);
    Check(large != nullptr, "HeapAlloc of 8 MiB");
    for (int index = 0; index < 1000; ++index) HeapAlloc(heap, 0, 256);
    const auto before = AgcDriver::MeasureHostMemorySplit({}, 0);
    void* region = VirtualAlloc(nullptr, 4 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Check(region != nullptr, "VirtualAlloc of 4 MiB");
    const auto after = AgcDriver::MeasureHostMemorySplit({}, 0);
    const auto* own = Find(after, heap);
    Check(own != nullptr, "the created heap is listed");
    if (own != nullptr) {
        Check(!own->process && !own->runtime && !own->committed && !own->compatibility, "the private heap is listed without live heap API counters");
        Check(own->kind == AgcDriver::HostHeapKind::Nt, "the created heap is an NT heap");
        Check(own->segments.count >= 1 && own->segments.bytes >= 64 * 1024, "the created heap's segment is found");
        Check(own->largeBlocks.count == 1 && own->largeBlocks.bytes >= 8 * MiB && own->largeBlocks.bytes < 9 * MiB, "the 8 MiB block is the created heap's large block");
    }
    const auto* process = Find(after, GetProcessHeap());
    Check(process != nullptr && process->process && process->runtime, "the process heap is listed as the process and runtime heap");
    Check(after.otherBySize[2].count >= before.otherBySize[2].count + 1 && after.otherBySize[2].bytes >= before.otherBySize[2].bytes + 4 * MiB, "the 4 MiB region is counted in the 4-16 MiB bucket");
    Check(after.otherBySize[2].bytes < before.otherBySize[2].bytes + 8 * MiB, "the heap's 8 MiB block is not counted outside heaps");
    Check(before.heaps >= first.heaps + 8 * MiB && OutsideHeaps(before) < OutsideHeaps(first) + 4 * MiB, "the created heap's memory is counted as heap memory");
    Partition(after, "the classes sum to the private bytes with an NT heap");
    std::printf("%s\n", AgcDriver::FormatHostMemorySplit(after).c_str());
    VirtualFree(region, 0, MEM_RELEASE);
    HeapDestroy(heap);
}

HANDLE CreateSegmentHeap() {
    constexpr ULONG growable = 0x2;
    constexpr ULONG segmentHeap = 0x100;
    using Create = void*(__stdcall*)(ULONG, void*, SIZE_T, SIZE_T, void*, void*);
    const auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlCreateHeap")));
    return create != nullptr ? create(growable | segmentHeap, nullptr, 0, 0, nullptr, nullptr) : nullptr;
}

struct Region {
    std::uintptr_t base = 0;
    std::uint64_t committed = 0;
};

Region RegionOf(const void* pointer) {
    MEMORY_BASIC_INFORMATION memory{};
    Region region;
    if (VirtualQuery(pointer, &memory, sizeof(memory)) != sizeof(memory)) return region;
    region.base = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
    for (auto cursor = region.base; VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) == sizeof(memory) && reinterpret_cast<std::uintptr_t>(memory.AllocationBase) == region.base; cursor += memory.RegionSize)
        if (memory.State == MEM_COMMIT) region.committed += memory.RegionSize;
    return region;
}

std::uint64_t Sum(const std::map<std::uintptr_t, std::uint64_t>& regions) {
    std::uint64_t bytes = 0;
    for (const auto& region : regions) bytes += region.second;
    return bytes;
}

void ManyHeaps() {
    std::array<HANDLE, 260> heaps{};
    for (auto& heap : heaps) heap = HeapCreate(0, 0, 0);
    const auto split = AgcDriver::MeasureHostMemorySplit({}, 0);
    Check(split.heapListComplete, "the heap list is complete");
    Check(std::ranges::all_of(heaps, [&](HANDLE heap) { return heap != nullptr && Find(split, heap) != nullptr; }), "the heap list includes more than 256 heaps");
    for (auto heap : heaps) {
        if (heap != nullptr) HeapDestroy(heap);
    }
}

void SegmentHeap() {
    HANDLE heap = CreateSegmentHeap();
    HANDLE second = CreateSegmentHeap();
    Check(heap != nullptr && second != nullptr, "RtlCreateHeap of two segment heaps");
    if (heap == nullptr || second == nullptr) return;
    std::vector<void*> blocks;
    std::map<std::uintptr_t, std::uint64_t> large;
    for (int index = 0; index < 4000; ++index) blocks.push_back(HeapAlloc(heap, 0, 256));
    const std::size_t sizes[] = {300 * 1024, 300 * 1024, 1 * MiB, 4 * MiB, 20 * MiB, 24 * MiB, 40 * MiB};
    for (const auto size : sizes) {
        void* block = HeapAlloc(heap, 0, size);
        Check(block != nullptr, "HeapAlloc from the segment heap");
        if (block == nullptr) return;
        std::memset(block, 1, size);
        blocks.push_back(block);
        if (size >= 20 * MiB) {
            const auto region = RegionOf(block);
            Check(region.committed >= size, "the large allocation commits its full requested size");
            Check(large.emplace(region.base, region.committed).second, "large blocks have distinct reservations");
        }
    }
    const auto own = RegionOf(heap);
    const auto secondRegion = RegionOf(second);
    const bool shared = secondRegion.base == own.base;
    std::map<std::uintptr_t, std::uintptr_t> owners;
    owners.try_emplace(own.base, 0);
    owners.try_emplace(secondRegion.base, 0);
    for (void* block : blocks) {
        if (block == nullptr) continue;
        const auto region = RegionOf(block);
        if (!large.contains(region.base)) owners.try_emplace(region.base, 0);
    }
    Check(large.size() >= 3 && Sum(large) >= 84 * MiB, "the blocks of 20 MiB and more each have their own allocation");
    const auto heapAddress = reinterpret_cast<std::uintptr_t>(heap);
    std::vector<HANDLE> handles(GetProcessHeaps(0, nullptr));
    const DWORD count = GetProcessHeaps(static_cast<DWORD>(handles.size()), handles.data());
    Check(count != 0 && count <= handles.size(), "Windows lists the live heaps for the ownership check");
    for (const auto handle : std::span(handles).first(std::min<std::size_t>(count, handles.size()))) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(handle, &memory, sizeof(memory)) != sizeof(memory)) continue;
        const auto base = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
        const auto address = reinterpret_cast<std::uintptr_t>(handle);
        const auto owner = owners.find(base);
        if (owner != owners.end() && (owner->second == 0 || address < owner->second)) owner->second = address;
    }

    std::vector<AgcDriver::HostHeapAllocation> allocations;
    const auto after = AgcDriver::MeasureHostMemorySplit({}, 0, &allocations);
    const auto findAllocation = [&](std::uintptr_t base) {
        const auto atBase = [=](const auto& allocation) { return allocation.base == base; };
        Check(std::ranges::count_if(allocations, atBase) == 1, "the reservation is counted once as heap memory");
        return std::ranges::find_if(allocations, atBase);
    };
    for (const auto& [base, owner] : owners) {
        const auto found = findAllocation(base);
        const auto expected = owner != 0 ? owner : heapAddress;
        Check(found != allocations.end() && found->heap == expected && !found->large && found->committed != 0,
              "the reservation is attributed once as a segment to the expected heap");
    }
    for (const auto& [base, bytes] : large) {
        const auto found = findAllocation(base);
        Check(found != allocations.end() && found->heap == heapAddress && found->large && found->committed == bytes,
              "the large allocation is attributed to the allocating heap with its committed size");
    }
    const auto* usage = Find(after, heap);
    Check(usage != nullptr, "the segment heap is listed");
    if (usage != nullptr) {
        Check(usage->kind == AgcDriver::HostHeapKind::Segment, "the created heap is a segment heap");
        Check(usage->largeBlocks.count == large.size() && usage->largeBlocks.bytes == Sum(large), "the segment heap's large allocations are its large blocks");
    }
    const auto* other = Find(after, second);
    const bool secondEmpty = other != nullptr && other->kind == AgcDriver::HostHeapKind::Segment && other->largeBlocks.count == 0;
    if (!secondEmpty) {
        const char* kind = "not listed";
        if (other != nullptr) {
            switch (other->kind) {
            case AgcDriver::HostHeapKind::Nt: kind = "nt"; break;
            case AgcDriver::HostHeapKind::Segment: kind = "segment"; break;
            case AgcDriver::HostHeapKind::Unknown: kind = "unknown"; break;
            }
        }
        std::fprintf(stderr, "second heap: handle=%p kind=%s reservation=0x%llx large blocks=%zu\n", second, kind,
                     static_cast<unsigned long long>(secondRegion.base), other != nullptr ? other->largeBlocks.count : 0);
        for (const auto& allocation : allocations) {
            if (allocation.heap != reinterpret_cast<std::uintptr_t>(second) || !allocation.large) continue;
            std::fprintf(stderr, "  large allocation base=0x%llx committed=%llu bytes\n",
                         static_cast<unsigned long long>(allocation.base), static_cast<unsigned long long>(allocation.committed));
        }
    }
    Check(secondEmpty, "the second segment heap has no large allocations");
    std::uint64_t attributed = 0;
    std::map<std::uintptr_t, AgcDriver::HostMemoryCount> segmentTotals;
    for (const auto& allocation : allocations) {
        attributed += allocation.committed;
        if (allocation.large) continue;
        auto& total = segmentTotals[allocation.heap];
        ++total.count;
        total.bytes += allocation.committed;
    }
    Check(after.heaps == attributed, "the heap total matches the attributed reservations");
    for (const auto& entry : after.heapList) {
        const auto expected = segmentTotals[entry.handle];
        Check(entry.segments.count == expected.count && entry.segments.bytes == expected.bytes,
              "each heap's segment totals match its attributed reservations");
    }
    Partition(after, "the classes sum to the private bytes with a segment heap");
    std::printf("segment heaps %s one allocation; %zu segments, %zu large blocks\n", shared ? "share" : "do not share", owners.size(), large.size());
    std::printf("%s\n", AgcDriver::FormatHostMemorySplit(after).c_str());
    HeapDestroy(second);
    HeapDestroy(heap);
}

void OtherPrivate() {
    constexpr std::uint64_t reserve = 23 * MiB;
    const auto before = AgcDriver::MeasureHostMemorySplit({}, 0);
    void* regions[3]{};
    for (auto& region : regions) region = VirtualAlloc(nullptr, reserve, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    void* combined = VirtualAlloc(nullptr, 2 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | PAGE_WRITECOMBINE);
    void* stack = VirtualAlloc(nullptr, 2 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Check(regions[0] != nullptr && regions[1] != nullptr && regions[2] != nullptr && combined != nullptr && stack != nullptr, "VirtualAlloc of the classified regions");
    DWORD old = 0;
    Check(VirtualProtect(stack, 4096, PAGE_READWRITE | PAGE_GUARD, &old) != 0, "VirtualProtect of a guard page");
    const auto after = AgcDriver::MeasureHostMemorySplit({}, 0);
    Check(after.otherBySize[3].count == before.otherBySize[3].count + 3 && after.otherBySize[3].bytes == before.otherBySize[3].bytes + 3 * reserve, "the three 23 MiB regions are counted in the 16-32 MiB bucket");
    Check(after.otherCommon[0].reserve == reserve && after.otherCommon[0].count == 3 && after.otherCommon[0].bytes == 3 * reserve, "the three 23 MiB regions are the most common reserve");
    Check(after.otherWriteCombined.count == before.otherWriteCombined.count + 1 && after.otherWriteCombined.bytes == before.otherWriteCombined.bytes + 2 * MiB, "the write-combined region is counted");
    Check(after.otherStacks.count == before.otherStacks.count + 1 && after.otherStacks.bytes == before.otherStacks.bytes + 2 * MiB, "the region with a guard page is counted");
    Partition(after, "the classes sum to the private bytes with the classified regions");
    for (void* region : regions) VirtualFree(region, 0, MEM_RELEASE);
    VirtualFree(combined, 0, MEM_RELEASE);
    VirtualFree(stack, 0, MEM_RELEASE);
}

AgcDriver::HostMemoryResidency ResidencyOf(const AgcDriver::HostMemorySplit& split, AgcDriver::HostMemoryClass kind) {
    return split.residency[static_cast<std::size_t>(kind)];
}

void Touch(void* start, std::size_t pages) {
    for (std::size_t index = 0; index < pages; ++index) static_cast<volatile std::uint8_t*>(start)[index * PageBytes] = 1;
}

void Residency() {
    using AgcDriver::HostMemoryClass;
    constexpr std::size_t touched = 1024;
    constexpr std::size_t locked = 256;
    constexpr std::size_t combinedTouched = 256;
    constexpr std::size_t viewTouched = 256;
    Check(SetProcessWorkingSetSize(GetCurrentProcess(), 64 * MiB, 256 * MiB) != 0, "SetProcessWorkingSetSize");
    const auto before = AgcDriver::MeasureHostMemorySplit({}, 0);
    void* region = VirtualAlloc(nullptr, 16 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    void* combined = VirtualAlloc(nullptr, 2 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | PAGE_WRITECOMBINE);
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4 * MiB, nullptr);
    void* view = section != nullptr ? MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 4 * MiB) : nullptr;
    Check(region != nullptr && combined != nullptr && view != nullptr, "VirtualAlloc and MapViewOfFile of the sampled regions");
    if (region == nullptr || combined == nullptr || view == nullptr) {
        if (view != nullptr) UnmapViewOfFile(view);
        if (section != nullptr) CloseHandle(section);
        if (combined != nullptr) VirtualFree(combined, 0, MEM_RELEASE);
        if (region != nullptr) VirtualFree(region, 0, MEM_RELEASE);
        return;
    }
    Touch(region, touched);
    Touch(combined, combinedTouched);
    Touch(view, viewTouched);
    Check(VirtualLock(region, locked * PageBytes) != 0, "VirtualLock of the first touched pages");
    const auto after = AgcDriver::MeasureHostMemorySplit({}, 0);
    const auto again = AgcDriver::MeasureHostMemorySplit({}, 0);
    const auto grew = [&](const AgcDriver::HostMemorySplit& split, HostMemoryClass kind) { return ResidencyOf(split, kind).resident - ResidencyOf(before, kind).resident; };
    const std::uint64_t touchedPrivate = (touched + combinedTouched) * PageBytes;
    Check(after.residencyQueried, "the working set query succeeds");
    Check(grew(after, HostMemoryClass::Other) >= touchedPrivate, "the touched private pages are resident");
    Check(grew(after, HostMemoryClass::Other) < touchedPrivate + 2 * MiB, "the untouched private pages are not resident");
    Check(grew(again, HostMemoryClass::Other) < touchedPrivate + 2 * MiB, "the walk does not fault the untouched pages in");
    Check(ResidencyOf(after, HostMemoryClass::Other).locked - ResidencyOf(before, HostMemoryClass::Other).locked == locked * PageBytes, "the locked pages are counted as locked");
    Check(grew(after, HostMemoryClass::WriteCombined) >= combinedTouched * PageBytes && grew(after, HostMemoryClass::WriteCombined) < 2 * MiB, "the touched write-combined pages are resident and the rest are not");
    Check(grew(after, HostMemoryClass::Mapped) >= viewTouched * PageBytes && grew(after, HostMemoryClass::Mapped) < 4 * MiB, "the touched pages of the view are resident and the rest are not");
    Check(ResidencyOf(after, HostMemoryClass::Mapped).shared >= ResidencyOf(before, HostMemoryClass::Mapped).shared + viewTouched * PageBytes, "the view's resident pages are shared");
    Check(ResidencyOf(after, HostMemoryClass::Image).resident != 0, "the image's resident pages are counted");
    std::printf("%s\n", AgcDriver::FormatHostMemorySplit(after).c_str());
    VirtualUnlock(region, locked * PageBytes);
    UnmapViewOfFile(view);
    CloseHandle(section);
    VirtualFree(combined, 0, MEM_RELEASE);
    VirtualFree(region, 0, MEM_RELEASE);
}

void ColdResidency() {
    using AgcDriver::HostMemoryClass;
    const auto before = AgcDriver::MeasureHostMemorySplit({}, 0);
    void* region = VirtualAlloc(nullptr, 2 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | PAGE_WRITECOMBINE);
    Check(region != nullptr, "VirtualAlloc of untouched write-combined pages");
    if (region == nullptr) return;
    const auto after = AgcDriver::MeasureHostMemorySplit({}, 0);
    Check(after.residencyQueried && ResidencyOf(after, HostMemoryClass::WriteCombined).resident == ResidencyOf(before, HostMemoryClass::WriteCombined).resident, "heap discovery does not count the untouched write-combined header page as resident");
    VirtualFree(region, 0, MEM_RELEASE);
}

void GuestRange() {
    void* region = VirtualAlloc(nullptr, 2 * MiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Check(region != nullptr, "VirtualAlloc of the guest range");
    if (region == nullptr) return;
    const AgcDriver::HostMemoryRange guest[] = {{reinterpret_cast<std::uintptr_t>(region), 2 * MiB}};
    Touch(region, MiB / PageBytes);
    const auto outside = AgcDriver::MeasureHostMemorySplit({}, 0);
    const auto inside = AgcDriver::MeasureHostMemorySplit(guest, 0);
    Check(inside.guest >= outside.guest + 2 * MiB, "a guest range counts as guest");
    Check(inside.otherBySize[1].bytes + 2 * MiB <= outside.otherBySize[1].bytes, "a guest range is not counted outside heaps");
    const auto guestResident = ResidencyOf(inside, AgcDriver::HostMemoryClass::Guest).resident - ResidencyOf(outside, AgcDriver::HostMemoryClass::Guest).resident;
    Check(guestResident >= MiB && guestResident < 2 * MiB, "a guest range's touched pages are resident guest pages");
    VirtualFree(region, 0, MEM_RELEASE);
}

}

int main() {
    Format();
    Attribution();
    SegmentHeap();
    ManyHeaps();
    OtherPrivate();
    Residency();
    ColdResidency();
    GuestRange();
    if (failures != 0) return EXIT_FAILURE;
    std::printf("host memory split: ok\n");
    return EXIT_SUCCESS;
}
