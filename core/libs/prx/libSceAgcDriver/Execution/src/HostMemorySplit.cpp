#ifdef _WIN32

#include "prx/libSceAgcDriver/Execution/include/HostMemorySplit.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <malloc.h>
#include <map>
#include <unordered_map>
#include <windows.h>
#include <psapi.h>

namespace AgcDriver {

namespace {

constexpr std::uint64_t MiB = 1ull << 20u;
constexpr std::uint64_t BigRegion = 64 * MiB;
constexpr std::uint32_t NtSegmentSignature = 0xffeeffeeu;
constexpr std::uint32_t SegmentHeapSignature = 0xddeeddeeu;
constexpr std::uintptr_t HeapHeaderBytes = 0x1000;
constexpr std::uintptr_t LargeTreeScanBytes = 0x400;
constexpr std::size_t NoHeap = ~std::size_t{0};
constexpr DWORD ExecutableProtect = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

struct SegmentHeader {
    std::uint8_t entry[16];
    std::uint32_t signature;
    std::uint32_t flags;
    std::uintptr_t links[2];
    std::uintptr_t heap;
};

struct LargeNode {
    std::uintptr_t children[2];
    std::uintptr_t parent;
    std::uintptr_t address;
    std::uint64_t pages;
};

struct Allocation {
    std::uintptr_t base = 0;
    std::uint64_t span = 0;
    std::uint64_t committed = 0;
    std::uintptr_t first = 0;
    DWORD protect = 0;
    std::size_t heap = NoHeap;
    bool large = false;
};

struct Committed {
    std::uintptr_t start = 0;
    std::uint64_t bytes = 0;
    std::size_t allocation = NoHeap;
    HostMemoryClass kind = HostMemoryClass::Count;
};

constexpr std::uint8_t WriteCombinedFlag = 0x80;
constexpr std::size_t ResidencyBatch = 65536;

enum class TreeEncoding : std::uint8_t { Plain, ByNode, ByField };

template <typename T> bool Read(std::uintptr_t address, T& value) {
    SIZE_T done = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), &value, sizeof(value), &done) && done == sizeof(value);
}

bool Readable(const MEMORY_BASIC_INFORMATION& memory) {
    constexpr DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return memory.State == MEM_COMMIT && (memory.Protect & readable) != 0 && (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0;
}

bool ListLinks(std::uintptr_t start, std::uintptr_t& next) {
    std::uintptr_t links[2]{};
    std::uintptr_t back = 0;
    std::uintptr_t forward = 0;
    if (!Read(start, links) || links[0] == 0 || links[1] == 0 || links[0] == start) return false;
    if (!Read(links[0] + sizeof(std::uintptr_t), back) || back != start) return false;
    if (!Read(links[1], forward) || forward != start) return false;
    next = links[0];
    return true;
}

std::vector<std::size_t> LargeTree(std::uintptr_t root, TreeEncoding encoding, const std::vector<Allocation>& allocations, const std::unordered_map<std::uintptr_t, std::size_t>& byBase) {
    std::vector<std::size_t> found;
    std::vector<bool> seen(allocations.size(), false);
    std::vector<std::uintptr_t> stack{root};
    while (!stack.empty()) {
        const auto at = stack.back();
        stack.pop_back();
        LargeNode node{};
        if (at == 0 || at % alignof(std::uintptr_t) != 0 || !Read(at, node)) return {};
        const auto entry = byBase.find(node.address & ~std::uintptr_t{0xffff});
        if (entry == byBase.end() || seen[entry->second]) return {};
        const auto& allocation = allocations[entry->second];
        const auto bytes = (node.pages >> 12u) * 4096u;
        if (allocation.heap != NoHeap || bytes == 0 || bytes > allocation.span) return {};
        seen[entry->second] = true;
        found.push_back(entry->second);
        for (std::size_t side = 0; side < 2; ++side) {
            const auto child = node.children[side];
            if (child == 0) continue;
            stack.push_back(encoding == TreeEncoding::Plain ? child : encoding == TreeEncoding::ByNode ? child ^ at : child ^ (at + side * sizeof(std::uintptr_t)));
        }
    }
    return found;
}

std::vector<std::size_t> LargeAllocations(std::uintptr_t heap, const std::vector<Allocation>& allocations, const std::unordered_map<std::uintptr_t, std::size_t>& byBase) {
    std::vector<std::size_t> best;
    for (std::uintptr_t slot = heap; slot < heap + LargeTreeScanBytes; slot += sizeof(std::uintptr_t)) {
        std::uintptr_t value = 0;
        if (!Read(slot, value) || value == 0) continue;
        for (const auto encoding : {TreeEncoding::Plain, TreeEncoding::ByNode, TreeEncoding::ByField}) {
            auto found = LargeTree(encoding == TreeEncoding::Plain ? value : value ^ slot, encoding, allocations, byBase);
            if (found.size() > best.size()) best = std::move(found);
        }
    }
    return best;
}

std::size_t BucketOf(std::uint64_t reserve) {
    if (reserve < MiB) return 0;
    if (reserve < 4 * MiB) return 1;
    if (reserve < 16 * MiB) return 2;
    return reserve < 32 * MiB ? 3 : 4;
}

const char* CompatibilityName(unsigned long compatibility) {
    switch (compatibility) {
    case 0: return "std";
    case 1: return "lal";
    case 2: return "lfh";
    default: return "?";
    }
}

const char* KindName(HostHeapKind kind) {
    switch (kind) {
    case HostHeapKind::Nt: return "nt";
    case HostHeapKind::Segment: return "segment";
    default: return "?";
    }
}

}

HostMemorySplit MeasureHostMemorySplit(std::span<const HostMemoryRange> guestRanges, std::uintptr_t guestModule) {
    HostMemorySplit split;
    const auto start = std::chrono::steady_clock::now();
    std::array<HANDLE, 256> handles{};
    const auto heapCount = std::min<DWORD>(GetProcessHeaps(static_cast<DWORD>(handles.size()), handles.data()), static_cast<DWORD>(handles.size()));
    const auto processHeap = reinterpret_cast<std::uintptr_t>(GetProcessHeap());
    const auto runtimeHeap = static_cast<std::uintptr_t>(_get_heap_handle());
    split.heapList.resize(heapCount);
    for (DWORD index = 0; index < heapCount; ++index) {
        auto& heap = split.heapList[index];
        heap.handle = reinterpret_cast<std::uintptr_t>(handles[index]);
        heap.process = heap.handle == processHeap;
        heap.runtime = heap.handle == runtimeHeap;
        std::uint32_t signature = 0;
        if (Read(heap.handle + offsetof(SegmentHeader, signature), signature)) heap.kind = signature == NtSegmentSignature ? HostHeapKind::Nt : signature == SegmentHeapSignature ? HostHeapKind::Segment : HostHeapKind::Unknown;
        ULONG compatibility = 0;
        if (HeapQueryInformation(handles[index], HeapCompatibilityInformation, &compatibility, sizeof(compatibility), nullptr)) heap.compatibility = compatibility;
        HEAP_SUMMARY summary{};
        summary.cb = sizeof(summary);
        if (HeapSummary(handles[index], 0, &summary)) {
            heap.committed = summary.cbCommitted;
            heap.reserved = summary.cbReserved;
            heap.allocated = summary.cbAllocated;
            split.heapSummary += summary.cbCommitted;
        }
    }
    const auto heapDone = std::chrono::steady_clock::now();
    const auto heapIndex = [&](std::uintptr_t handle) -> std::size_t {
        for (std::size_t index = 0; index < split.heapList.size(); ++index)
            if (split.heapList[index].handle == handle) return index;
        return NoHeap;
    };
    const auto heapHolding = [&](std::uintptr_t address) -> std::size_t {
        for (std::size_t index = 0; index < split.heapList.size(); ++index)
            if (address >= split.heapList[index].handle && address - split.heapList[index].handle < HeapHeaderBytes) return index;
        return NoHeap;
    };
    const auto inside = [&](std::uintptr_t address, std::uintptr_t base) {
        if (guestModule != 0 && base == guestModule) return true;
        for (const auto& range : guestRanges)
            if (range.bytes != 0 && address >= range.base && address - range.base < range.bytes) return true;
        return false;
    };
    std::vector<Allocation> allocations;
    std::vector<Committed> committedRanges;
    std::uintptr_t imageBase = 0;
    bool imageNvidia = false;
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    auto cursor = reinterpret_cast<std::uintptr_t>(system.lpMinimumApplicationAddress);
    const auto last = reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress);
    MEMORY_BASIC_INFORMATION memory{};
    while (cursor < last && VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) == sizeof(memory) && memory.RegionSize != 0) {
        const auto region = reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
        const auto base = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
        const std::uint64_t bytes = memory.RegionSize;
        cursor = region + memory.RegionSize;
        if (memory.State == MEM_FREE) continue;
        const bool committed = memory.State == MEM_COMMIT;
        if (memory.Type == MEM_PRIVATE) {
            if (committed) split.privateBytes += bytes;
            if (inside(region, base)) {
                if (committed) {
                    split.guest += bytes;
                    committedRanges.push_back({region, bytes, NoHeap, HostMemoryClass::Guest});
                }
                continue;
            }
            if (allocations.empty() || allocations.back().base != base) allocations.push_back({base});
            auto& allocation = allocations.back();
            allocation.span += bytes;
            if (!committed) continue;
            committedRanges.push_back({region, bytes, allocations.size() - 1});
            allocation.committed += bytes;
            allocation.protect |= memory.Protect;
            if (allocation.first == 0 && Readable(memory)) allocation.first = region;
            continue;
        }
        if (!committed) continue;
        if (memory.Type == MEM_MAPPED) {
            split.mapped += bytes;
            const bool guest = inside(region, base);
            if (guest) split.mappedGuest += bytes;
            committedRanges.push_back({region, bytes, NoHeap, guest ? HostMemoryClass::MappedGuest : HostMemoryClass::Mapped});
        } else if (memory.Type == MEM_IMAGE) {
            split.image += bytes;
            committedRanges.push_back({region, bytes, NoHeap, HostMemoryClass::Image});
            if (base != imageBase) {
                imageBase = base;
                char name[MAX_PATH]{};
                imageNvidia = K32GetModuleBaseNameA(GetCurrentProcess(), reinterpret_cast<HMODULE>(base), name, sizeof(name)) >= 2 && (name[0] | 0x20) == 'n' && (name[1] | 0x20) == 'v';
            }
            if (imageNvidia) split.nvidia += bytes;
        }
    }
    std::unordered_map<std::uintptr_t, std::size_t> byBase;
    std::unordered_map<std::uintptr_t, std::size_t> byFirst;
    for (std::size_t index = 0; index < allocations.size(); ++index) {
        byBase.emplace(allocations[index].base, index);
        if (allocations[index].first != 0) byFirst.emplace(allocations[index].first, index);
    }
    std::unordered_map<std::uintptr_t, std::uintptr_t> links;
    for (auto& allocation : allocations) {
        std::uintptr_t lowest = 0;
        for (std::size_t index = 0; index < split.heapList.size(); ++index) {
            const auto handle = split.heapList[index].handle;
            if (split.heapList[index].kind != HostHeapKind::Segment || handle < allocation.base || handle - allocation.base >= allocation.span) continue;
            if (allocation.heap != NoHeap && handle >= lowest) continue;
            allocation.heap = index;
            lowest = handle;
        }
        if (allocation.heap != NoHeap || allocation.first == 0) continue;
        SegmentHeader header{};
        if (Read(allocation.first, header) && header.signature == NtSegmentSignature) {
            allocation.heap = heapIndex(header.heap);
            if (allocation.heap != NoHeap) continue;
        }
        std::uintptr_t next = 0;
        if (ListLinks(allocation.first, next)) links.emplace(allocation.first, next);
    }
    std::unordered_map<std::uintptr_t, std::size_t> owners;
    std::vector<std::uintptr_t> chain;
    for (const auto& link : links) {
        chain.clear();
        auto at = link.first;
        auto owner = NoHeap;
        while (true) {
            if (const auto known = owners.find(at); known != owners.end()) {
                owner = known->second;
                break;
            }
            const auto found = links.find(at);
            if (found == links.end() || chain.size() > links.size()) {
                owner = heapHolding(at);
                break;
            }
            chain.push_back(at);
            at = found->second;
        }
        for (const auto member : chain) owners[member] = owner;
    }
    for (const auto& [address, owner] : owners) {
        if (owner == NoHeap) continue;
        auto& allocation = allocations[byFirst.at(address)];
        allocation.heap = owner;
        allocation.large = split.heapList[owner].kind != HostHeapKind::Segment;
    }
    for (std::size_t index = 0; index < split.heapList.size(); ++index) {
        if (split.heapList[index].kind != HostHeapKind::Segment) continue;
        for (const auto found : LargeAllocations(split.heapList[index].handle, allocations, byBase)) {
            allocations[found].heap = index;
            allocations[found].large = true;
        }
    }
    std::map<std::uint64_t, HostMemoryCount> reserves;
    std::vector<std::uint8_t> classOf(allocations.size(), static_cast<std::uint8_t>(HostMemoryClass::Other));
    for (std::size_t index = 0; index < allocations.size(); ++index) {
        const auto& allocation = allocations[index];
        if (allocation.heap != NoHeap) {
            auto& heap = split.heapList[allocation.heap];
            auto& count = allocation.large ? heap.largeBlocks : heap.segments;
            ++count.count;
            count.bytes += allocation.committed;
            split.heaps += allocation.committed;
            classOf[index] = static_cast<std::uint8_t>(HostMemoryClass::Heaps);
            continue;
        }
        const auto add = [&](HostMemoryCount& count) {
            ++count.count;
            count.bytes += allocation.committed;
        };
        if (allocation.span >= BigRegion) {
            add(split.big);
            classOf[index] = static_cast<std::uint8_t>(HostMemoryClass::Big);
            continue;
        }
        add(split.otherBySize[BucketOf(allocation.span)]);
        add(reserves[allocation.span]);
        if ((allocation.protect & PAGE_GUARD) != 0) add(split.otherStacks);
        if ((allocation.protect & PAGE_WRITECOMBINE) != 0) {
            add(split.otherWriteCombined);
            classOf[index] |= WriteCombinedFlag;
        }
        if ((allocation.protect & PAGE_NOCACHE) != 0) add(split.otherNoCache);
        if ((allocation.protect & ExecutableProtect) != 0) add(split.otherExecutable);
    }
    std::vector<HostMemoryReserve> common;
    for (const auto& [reserve, count] : reserves) common.push_back({reserve, count.count, count.bytes});
    const auto kept = std::min(common.size(), split.otherCommon.size());
    std::partial_sort(common.begin(), common.begin() + static_cast<std::ptrdiff_t>(kept), common.end(), [](const HostMemoryReserve& a, const HostMemoryReserve& b) { return a.bytes != b.bytes ? a.bytes > b.bytes : a.reserve < b.reserve; });
    std::copy_n(common.begin(), kept, split.otherCommon.begin());
    const auto residencyStart = std::chrono::steady_clock::now();
    std::vector<PSAPI_WORKING_SET_EX_INFORMATION> pages;
    std::vector<std::uint8_t> kinds;
    pages.reserve(ResidencyBatch);
    kinds.reserve(ResidencyBatch);
    const std::uint64_t pageBytes = system.dwPageSize;
    const auto tally = [&](HostMemoryResidency& residency, const PSAPI_WORKING_SET_EX_BLOCK& page) {
        residency.resident += pageBytes;
        if (page.Locked) residency.locked += pageBytes;
        if (page.Shared) residency.shared += pageBytes;
    };
    const auto flush = [&] {
        if (pages.empty()) return;
        if (K32QueryWorkingSetEx(GetCurrentProcess(), pages.data(), static_cast<DWORD>(pages.size() * sizeof(pages[0]))) == 0) split.residencyQueried = false;
        else
            for (std::size_t index = 0; index < pages.size(); ++index) {
                const auto& page = pages[index].VirtualAttributes;
                if (!page.Valid) continue;
                tally(split.residency[static_cast<std::uint8_t>(kinds[index] & ~WriteCombinedFlag)], page);
                if ((kinds[index] & WriteCombinedFlag) != 0) tally(split.residency[static_cast<std::size_t>(HostMemoryClass::WriteCombined)], page);
            }
        pages.clear();
        kinds.clear();
    };
    for (const auto& range : committedRanges) {
        const auto kind = range.allocation != NoHeap ? classOf[range.allocation] : static_cast<std::uint8_t>(range.kind);
        for (std::uint64_t offset = 0; offset < range.bytes; offset += pageBytes) {
            PSAPI_WORKING_SET_EX_INFORMATION page{};
            page.VirtualAddress = reinterpret_cast<void*>(range.start + offset);
            pages.push_back(page);
            kinds.push_back(kind);
            if (pages.size() == ResidencyBatch) flush();
        }
    }
    flush();
    const auto done = std::chrono::steady_clock::now();
    split.heapMs = std::chrono::duration<double, std::milli>(heapDone - start).count();
    split.residencyMs = std::chrono::duration<double, std::milli>(done - residencyStart).count();
    split.walkMs = std::chrono::duration<double, std::milli>(done - start).count();
    return split;
}

std::string FormatHostMemorySplit(const HostMemorySplit& split) {
    const auto mib = [](std::uint64_t bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); };
    const auto other = static_cast<double>(static_cast<std::int64_t>(split.privateBytes) - static_cast<std::int64_t>(split.guest + split.big.bytes + split.heaps)) / (1024.0 * 1024.0);
    char buffer[512];
    std::snprintf(buffer, sizeof(buffer), "[hostmem-split] private %.0f MiB: guest %.0f, heaps %.0f (%zu), big regions %.0f (%zu), other private %.0f; mapped %.0f (guest %.0f), image %.0f (nv* %.0f); walk %.1f ms (heaps %.1f ms); HeapSummary commits %.0f; ", mib(split.privateBytes), mib(split.guest), mib(split.heaps), split.heapList.size(), mib(split.big.bytes), split.big.count, other, mib(split.mapped), mib(split.mappedGuest), mib(split.image), mib(split.nvidia), split.walkMs, split.heapMs, mib(split.heapSummary));
    std::string text = buffer;
    std::snprintf(buffer, sizeof(buffer), "other private by reserve: <1 MiB %zu/%.0f, 1-4 MiB %zu/%.0f, 4-16 MiB %zu/%.0f, 16-32 MiB %zu/%.0f, 32-64 MiB %zu/%.0f; ", split.otherBySize[0].count, mib(split.otherBySize[0].bytes), split.otherBySize[1].count, mib(split.otherBySize[1].bytes), split.otherBySize[2].count, mib(split.otherBySize[2].bytes), split.otherBySize[3].count, mib(split.otherBySize[3].bytes), split.otherBySize[4].count, mib(split.otherBySize[4].bytes));
    text += buffer;
    std::snprintf(buffer, sizeof(buffer), "of it with a guard page %zu/%.0f, write-combined %zu/%.0f, no-cache %zu/%.0f, executable %zu/%.0f; most common reserves:", split.otherStacks.count, mib(split.otherStacks.bytes), split.otherWriteCombined.count, mib(split.otherWriteCombined.bytes), split.otherNoCache.count, mib(split.otherNoCache.bytes), split.otherExecutable.count, mib(split.otherExecutable.bytes));
    text += buffer;
    bool any = false;
    for (const auto& reserve : split.otherCommon) {
        if (reserve.count == 0) continue;
        std::snprintf(buffer, sizeof(buffer), "%s %.2f MiB x%zu/%.0f", any ? "," : "", mib(reserve.reserve), reserve.count, mib(reserve.bytes));
        text += buffer;
        any = true;
    }
    if (!any) text += " none";
    for (const auto& heap : split.heapList) {
        std::snprintf(buffer, sizeof(buffer), "; heap 0x%llx%s%s %s %s: committed %.0f, uncommitted %.0f, allocated %.0f, segments %zu/%.0f, large blocks %zu/%.0f", static_cast<unsigned long long>(heap.handle), heap.process ? " process" : "", heap.runtime ? " crt" : "", KindName(heap.kind), CompatibilityName(heap.compatibility), mib(heap.committed), mib(heap.reserved > heap.committed ? heap.reserved - heap.committed : 0), mib(heap.allocated), heap.segments.count, mib(heap.segments.bytes), heap.largeBlocks.count, mib(heap.largeBlocks.bytes));
        text += buffer;
    }
    constexpr const char* names[] = {"guest", "heaps", "big regions", "other private", "of it write-combined", "mapped guest", "mapped other", "image"};
    static_assert(std::size(names) == static_cast<std::size_t>(HostMemoryClass::Count));
    text += split.residencyQueried ? "; resident:" : "; resident (QueryWorkingSetEx failed for part of the walk):";
    for (std::size_t index = 0; index < split.residency.size(); ++index) {
        const auto& residency = split.residency[index];
        std::snprintf(buffer, sizeof(buffer), "%s %s %.0f (locked %.0f, shared %.0f)", index == 0 ? "" : ",", names[index], mib(residency.resident), mib(residency.locked), mib(residency.shared));
        text += buffer;
    }
    std::snprintf(buffer, sizeof(buffer), "; residency walk %.1f ms", split.residencyMs);
    text += buffer;
    return text;
}

}

#endif
