#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTMEMORYSPLIT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTMEMORYSPLIT_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct HostMemoryRange {
    std::uintptr_t base = 0;
    std::size_t bytes = 0;
};

struct HostMemoryCount {
    std::size_t count = 0;
    std::uint64_t bytes = 0;
};

struct HostMemoryReserve {
    std::uint64_t reserve = 0;
    std::size_t count = 0;
    std::uint64_t bytes = 0;
};

enum class HostHeapKind : std::uint8_t { Unknown, Nt, Segment };

enum class HostMemoryClass : std::uint8_t { Guest, Heaps, Big, Other, WriteCombined, MappedGuest, Mapped, Image, Count };

struct HostMemoryResidency {
    std::uint64_t resident = 0;
    std::uint64_t locked = 0;
    std::uint64_t shared = 0;
};

struct HostHeapUsage {
    std::uintptr_t handle = 0;
    bool process = false;
    bool runtime = false;
    HostHeapKind kind = HostHeapKind::Unknown;
    std::optional<unsigned long> compatibility;
    std::optional<std::uint64_t> committed;
    std::uint64_t reserved = 0;
    std::uint64_t allocated = 0;
    HostMemoryCount segments;
    HostMemoryCount largeBlocks;
};

struct HostHeapAllocation {
    std::uintptr_t base;
    std::uintptr_t heap;
    std::uint64_t committed;
    bool large;
};

struct HostMemorySplit {
    std::uint64_t privateBytes = 0;
    std::uint64_t guest = 0;
    std::uint64_t heaps = 0;
    std::optional<std::uint64_t> heapSummary;
    HostMemoryCount big;
    std::uint64_t mapped = 0;
    std::uint64_t mappedGuest = 0;
    std::uint64_t image = 0;
    std::uint64_t nvidia = 0;
    std::array<HostMemoryCount, 5> otherBySize{};
    HostMemoryCount otherStacks;
    HostMemoryCount otherWriteCombined;
    HostMemoryCount otherNoCache;
    HostMemoryCount otherExecutable;
    std::array<HostMemoryReserve, 4> otherCommon{};
    std::vector<HostHeapUsage> heapList;
    bool heapListComplete = true;
    std::array<HostMemoryResidency, static_cast<std::size_t>(HostMemoryClass::Count)> residency{};
    bool residencyQueried = true;
    double walkMs = 0;
    double heapMs = 0;
    double residencyMs = 0;
};

HostMemorySplit MeasureHostMemorySplit(std::span<const HostMemoryRange> guestRanges, std::uintptr_t guestModule, std::vector<HostHeapAllocation>* heapAllocations = nullptr);
std::string FormatHostMemorySplit(const HostMemorySplit& split);

}

#endif
