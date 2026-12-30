#include "prx/libSceAgcDriver/Graphics/include/MemoryBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using namespace AgcDriver::Graphics;

namespace {

constexpr std::uint64_t MiB = 1ull << 20u;
constexpr std::uint64_t GiB = 1ull << 30u;
constexpr std::uint64_t Largest = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint64_t SmallCardBudget = 7110 * MiB;
constexpr VkMemoryPropertyFlags Coherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct DriverReport {
    VkDeviceSize budget[VK_MAX_MEMORY_HEAPS]{};
    VkDeviceSize usage[VK_MAX_MEMORY_HEAPS]{};
    unsigned queries = 0;
};

DriverReport driver;

VKAPI_ATTR void VKAPI_CALL ReportDriver(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    ++driver.queries;
    for (auto* next = static_cast<VkBaseOutStructure*>(properties->pNext); next != nullptr; next = next->pNext) {
        if (next->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT) continue;
        auto* reported = reinterpret_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(next);
        for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
            reported->heapBudget[heap] = driver.budget[heap];
            reported->heapUsage[heap] = driver.usage[heap];
        }
    }
}

VkPhysicalDeviceMemoryBudgetPropertiesEXT RawReport() {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported.heapBudget[heap] = driver.budget[heap];
        reported.heapUsage[heap] = driver.usage[heap];
    }
    return reported;
}

VkPhysicalDeviceMemoryBudgetPropertiesEXT Capped(const VkPhysicalDeviceMemoryProperties& memory, VkPhysicalDeviceMemoryBudgetPropertiesEXT reported, std::uint64_t cap) {
    CapDeviceLocalBudget(memory, reported, cap);
    return reported;
}

bool SameReport(const VkPhysicalDeviceMemoryBudgetPropertiesEXT& left, const VkPhysicalDeviceMemoryBudgetPropertiesEXT& right) {
    return std::memcmp(left.heapBudget, right.heapBudget, sizeof(left.heapBudget)) == 0 && std::memcmp(left.heapUsage, right.heapUsage, sizeof(left.heapUsage)) == 0;
}

bool SameMemory(const VkPhysicalDeviceMemoryProperties& left, const VkPhysicalDeviceMemoryProperties& right) {
    return std::memcmp(&left, &right, sizeof(left)) == 0;
}

VkPhysicalDeviceMemoryProperties DiscreteCard(VkDeviceSize deviceLocal) {
    VkPhysicalDeviceMemoryProperties memory{};
    memory.memoryHeapCount = 3;
    memory.memoryHeaps[0] = {deviceLocal, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    memory.memoryHeaps[1] = {64 * GiB, 0};
    memory.memoryHeaps[2] = {256 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    memory.memoryHeaps[5] = {4 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    memory.memoryTypeCount = 4;
    memory.memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    memory.memoryTypes[1] = {Coherent, 1};
    memory.memoryTypes[2] = {Coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 1};
    memory.memoryTypes[3] = {Coherent | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 2};
    return memory;
}

VkPhysicalDeviceMemoryProperties ResizableBarCard() {
    VkPhysicalDeviceMemoryProperties memory{};
    memory.memoryHeapCount = 2;
    memory.memoryHeaps[0] = {24 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    memory.memoryHeaps[1] = {64 * GiB, 0};
    memory.memoryTypeCount = 3;
    memory.memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    memory.memoryTypes[1] = {Coherent | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    memory.memoryTypes[2] = {Coherent, 1};
    return memory;
}

VkPhysicalDeviceMemoryProperties UnifiedCard() {
    VkPhysicalDeviceMemoryProperties memory{};
    memory.memoryHeapCount = 1;
    memory.memoryHeaps[0] = {16 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    memory.memoryTypeCount = 2;
    memory.memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    memory.memoryTypes[1] = {Coherent | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    return memory;
}

void SetDriver(std::initializer_list<std::pair<VkDeviceSize, VkDeviceSize>> heaps) {
    driver = {};
    std::uint32_t heap = 0;
    for (const auto& [budget, usage] : heaps) {
        driver.budget[heap] = budget;
        driver.usage[heap] = usage;
        ++heap;
    }
    driver.budget[5] = 5 * GiB;
    driver.usage[5] = 1 * GiB;
}

void parse() {
    struct Case {
        const char* text;
        std::uint64_t bytes;
        bool invalid;
    };
    const Case cases[] = {
        {nullptr, 0, false},
        {"", 0, false},
        {"0", 0, false},
        {"000", 0, false},
        {"1", MiB, false},
        {"7110", 7110 * MiB, false},
        {"0007110", 7110 * MiB, false},
        {"17592186044415", (Largest >> 20u) << 20u, false},
        {"17592186044416", Largest, false},
        {"18446744073709551615", Largest, false},
        {"99999999999999999999999999", Largest, false},
        {"abc", 0, true},
        {"7110MiB", 0, true},
        {" 7110", 0, true},
        {"7110 ", 0, true},
        {"-1", 0, true},
        {"+7110", 0, true},
        {"7.5", 0, true},
        {"0x100", 0, true},
        {"99999999999999999999999999x", 0, true},
    };
    for (const auto& item : cases) {
        const auto parsed = ParseDeviceLocalBudgetCap(item.text);
        const std::string shown = item.text != nullptr ? std::string("'") + item.text + "'" : std::string("unset");
        Require(parsed.bytes == item.bytes, "APS5_DEVICE_LOCAL_BUDGET_MIB=" + shown + " parsed to the wrong cap");
        Require(parsed.invalid == item.invalid, "APS5_DEVICE_LOCAL_BUDGET_MIB=" + shown + " was not judged as expected for a whole number of MiB");
    }
    std::puts("device-local budget cap parse tests passed");
}

void budgetCap() {
    const auto card = DiscreteCard(24 * GiB);
    SetDriver({{22 * GiB, 3 * GiB}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
    const auto raw = RawReport();
    const auto small = Capped(card, raw, SmallCardBudget);
    Require(small.heapBudget[0] == SmallCardBudget, "the 22 GiB budget of the 24 GiB device-local heap was not capped at 7110 MiB");
    Require(small.heapBudget[1] == 60 * GiB, "the cap changed the budget of a heap without VK_MEMORY_HEAP_DEVICE_LOCAL_BIT");
    Require(small.heapBudget[2] == 240 * MiB, "a device-local heap whose budget is below the cap did not keep its budget");
    Require(small.heapBudget[5] == 5 * GiB, "the cap changed a budget past memoryHeapCount");
    Require(std::memcmp(small.heapUsage, raw.heapUsage, sizeof(raw.heapUsage)) == 0, "the cap changed a heap usage");
    Require(SameReport(Capped(card, raw, 0), raw), "a zero cap changed the report");
    Require(SameReport(Capped(card, raw, 22 * GiB), raw), "a cap equal to the largest budget changed the report");
    Require(SameReport(Capped(card, raw, 32 * GiB), raw), "a cap above every budget changed the report");
    Require(SameReport(Capped(card, raw, Largest), raw), "the largest cap changed the report");
    const auto tiny = Capped(card, raw, 100 * MiB);
    Require(tiny.heapBudget[0] == 100 * MiB && tiny.heapBudget[2] == 100 * MiB && tiny.heapBudget[1] == 60 * GiB, "a cap below both device-local heaps was not applied to each of them alone");
    auto unreported = raw;
    unreported.heapBudget[0] = 0;
    Require(Capped(card, unreported, SmallCardBudget).heapBudget[0] == SmallCardBudget, "a device-local heap with no budget did not read the cap");
    Require(Capped(card, unreported, 24 * GiB).heapBudget[0] == 0 && Capped(card, unreported, 32 * GiB).heapBudget[0] == 0, "a cap at or above the size of a device-local heap with no budget gave it one");
    Require(Capped(card, unreported, 0).heapBudget[0] == 0, "a zero cap gave a heap with no budget one");
    const auto unified = UnifiedCard();
    SetDriver({{12 * GiB, 3 * GiB}});
    const auto shared = Capped(unified, RawReport(), SmallCardBudget);
    Require(shared.heapBudget[0] == SmallCardBudget && shared.heapUsage[0] == 3 * GiB, "the device-local heap of a unified-memory device was not capped");
    std::puts("device-local budget cap report tests passed");
}

void heapCap() {
    const auto card = DiscreteCard(24 * GiB);
    const auto capped = CappedDeviceLocalHeaps(card, SmallCardBudget);
    Require(capped.memoryHeaps[0].size == SmallCardBudget, "the 24 GiB device-local heap was not capped at 7110 MiB");
    Require(capped.memoryHeaps[1].size == 64 * GiB, "the cap changed the size of a heap without VK_MEMORY_HEAP_DEVICE_LOCAL_BIT");
    Require(capped.memoryHeaps[2].size == 256 * MiB, "a device-local heap below the cap changed its size");
    Require(capped.memoryHeaps[5].size == 4 * GiB, "the cap changed a heap past memoryHeapCount");
    Require(capped.memoryHeapCount == card.memoryHeapCount && capped.memoryTypeCount == card.memoryTypeCount && std::memcmp(capped.memoryTypes, card.memoryTypes, sizeof(card.memoryTypes)) == 0, "the cap changed the memory types");
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) Require(capped.memoryHeaps[heap].flags == card.memoryHeaps[heap].flags, "the cap changed heap flags");
    Require(SameMemory(CappedDeviceLocalHeaps(card, 0), card), "a zero cap changed the heaps");
    Require(SameMemory(CappedDeviceLocalHeaps(card, 24 * GiB), card), "a cap equal to the heap changed the heaps");
    Require(SameMemory(CappedDeviceLocalHeaps(card, Largest), card), "the largest cap changed the heaps");
    const auto tiny = CappedDeviceLocalHeaps(card, 100 * MiB);
    Require(tiny.memoryHeaps[0].size == 100 * MiB && tiny.memoryHeaps[2].size == 100 * MiB && tiny.memoryHeaps[1].size == 64 * GiB, "a cap below both device-local heaps was not applied to each of them alone");
    Require(LargestDeviceLocalHeap(tiny) == 0u, "device-local heaps capped to one size did not keep the uncapped largest one, the first, as the largest");
    Require(LargestDeviceLocalHeap(capped) == LargestDeviceLocalHeap(card), "a cap above the second device-local heap changed which heap is the largest");
    std::puts("device-local heap size cap tests passed");
}

void heapCapTie() {
    const auto card = DiscreteCard(24 * GiB);
    auto later = card;
    std::swap(later.memoryHeaps[0], later.memoryHeaps[2]);
    later.memoryTypes[0].heapIndex = 2;
    later.memoryTypes[3].heapIndex = 0;
    Require(LargestDeviceLocalHeap(later) == 2u, "the 24 GiB device-local heap after the 256 MiB one is not the largest");
    for (const auto heapSize : {256 * MiB, 8 * GiB, 24 * GiB}) {
        auto equalFirst = later;
        equalFirst.memoryHeaps[0].size = heapSize;
        for (const auto cap : {100 * MiB, 256 * MiB, SmallCardBudget, 8 * GiB}) {
            const auto capped = CappedDeviceLocalHeaps(equalFirst, cap);
            const auto expected = LargestDeviceLocalHeap(equalFirst);
            const std::string what = "an earlier device-local heap of " + std::to_string(heapSize >> 20u) + " MiB with a cap of " + std::to_string(cap >> 20u) + " MiB";
            Require(LargestDeviceLocalHeap(capped) == expected, what + " took the budget from another heap than the uncapped largest one, which the overlay shows");
            Require(capped.memoryHeaps[*expected].size == std::min<VkDeviceSize>(equalFirst.memoryHeaps[*expected].size, cap), what + ": the largest heap was not capped at the cap");
            Require(capped.memoryHeaps[1].size == 64 * GiB, what + ": the cap changed a heap without VK_MEMORY_HEAP_DEVICE_LOCAL_BIT");
            for (std::uint32_t heap = 0; heap < equalFirst.memoryHeapCount; ++heap) Require(capped.memoryHeaps[heap].size <= std::min<VkDeviceSize>(equalFirst.memoryHeaps[heap].size, cap) || heap == 1u, what + ": a device-local heap read more than its size or the cap");
            if (heapSize < 24 * GiB && heapSize >= cap) Require(capped.memoryHeaps[0].size == cap - 1u, what + ": the earlier heap, as large as the cap, was not held one byte below the largest");
            if (heapSize < cap) Require(capped.memoryHeaps[0].size == heapSize, what + ": an earlier heap below the cap changed its size");
        }
    }
    auto reordered = later;
    reordered.memoryHeaps[0].size = 8 * GiB;
    auto ordered = card;
    ordered.memoryHeaps[2].size = 8 * GiB;
    const auto cappedReordered = CappedDeviceLocalHeaps(reordered, SmallCardBudget);
    const auto cappedOrdered = CappedDeviceLocalHeaps(ordered, SmallCardBudget);
    Require(TextureCacheBudget(cappedReordered) == TextureCacheBudget(cappedOrdered), "a capped tie took the texture cache budget from another heap when the largest heap comes second");
    Require(BufferPool::DeviceBudget(cappedReordered) == BufferPool::DeviceBudget(cappedOrdered), "a capped tie took the device buffer budget from another heap when the largest heap comes second");
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reportedReordered{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    reportedReordered.heapBudget[0] = 256 * MiB;
    reportedReordered.heapBudget[2] = 4 * GiB;
    auto reportedOrdered = reportedReordered;
    std::swap(reportedOrdered.heapBudget[0], reportedOrdered.heapBudget[2]);
    Require(UnitShadowBudget(cappedOrdered, &reportedOrdered) == 512 * MiB, "the unit shadow budget did not come from the largest heap's reported budget");
    Require(UnitShadowBudget(cappedReordered, &reportedReordered) == UnitShadowBudget(cappedOrdered, &reportedOrdered), "a capped tie took the unit shadow budget from another heap when the largest heap comes second");
    std::puts("device-local heap cap tie tests passed");
}

void readBudget() {
    const auto card = DiscreteCard(24 * GiB);
    SetDriver({{22 * GiB, 3 * GiB}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
    const auto physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{0x10});
    const auto capped = ReadMemoryBudget(ReportDriver, physical, card, SmallCardBudget);
    Require(driver.queries == 1, "reading the budget did not query the driver exactly once");
    Require(capped.sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT, "the budget read has the wrong structure type");
    Require(SameReport(capped, Capped(card, RawReport(), SmallCardBudget)), "the budget read was not the driver's report with the cap applied");
    Require(SameReport(ReadMemoryBudget(ReportDriver, physical, card, 0), RawReport()), "the budget read without a cap was not the driver's report");
    Require(driver.queries == 2, "reading the budget twice did not query the driver twice");
    std::puts("device-local budget read tests passed");
}

void sameWall() {
    const auto large = DiscreteCard(24 * GiB);
    const auto small = DiscreteCard(8 * GiB);
    const auto cappedLarge = CappedDeviceLocalHeaps(large, SmallCardBudget);
    Require(TextureCacheBudget(cappedLarge) == TextureCacheBudget(small) && TextureCacheBudget(small) == 2 * GiB, "the capped 24 GiB card does not reserve the 2 GiB an 8 GiB card reserves for its texture caches");
    std::uint64_t compared = 0;
    for (std::uint64_t other = 0; other <= SmallCardBudget + GiB; other += 256 * MiB) {
        for (std::uint64_t sampled = 0; sampled <= 4 * GiB; sampled += 512 * MiB) {
            for (std::uint64_t storage = 0; storage <= 4 * GiB; storage += 512 * MiB) {
                SetDriver({{22 * GiB, other + sampled + storage}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
                const auto largeReport = RawReport();
                const auto cappedReport = Capped(large, largeReport, SmallCardBudget);
                SetDriver({{SmallCardBudget, other + sampled + storage}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
                const auto smallReport = RawReport();
                for (const bool demand : {false, true}) {
                    Require(StorageTextureBudget(cappedLarge, &cappedReport, sampled, storage, demand) == StorageTextureBudget(small, &smallReport, sampled, storage, demand), "the capped 24 GiB card and the 8 GiB card give the storage image cache different budgets");
                    Require(SampledTextureBudget(cappedLarge, &cappedReport, sampled + storage, storage, demand) == SampledTextureBudget(small, &smallReport, sampled + storage, storage, demand), "the capped 24 GiB card and the 8 GiB card give the sampled texture cache different budgets");
                    ++compared;
                }
                Require(StorageTextureCeiling(cappedLarge, &cappedReport) == StorageTextureCeiling(small, &smallReport), "the capped 24 GiB card and the 8 GiB card have different storage image cache ceilings");
                Require(BufferPool::DeviceBudget(cappedLarge, &cappedReport) == BufferPool::DeviceBudget(small, &smallReport), "the capped 24 GiB card and the 8 GiB card size the device staging pool differently");
                Require(UnitShadowBudget(cappedLarge, &cappedReport) == UnitShadowBudget(small, &smallReport), "the capped 24 GiB card and the 8 GiB card give the unit shadow different budgets");
                Require(HostImportBudgetFor(cappedLarge, &cappedReport, 8 * GiB, 0) == HostImportBudgetFor(large, &largeReport, 8 * GiB, 0), "the cap changed the host import budget of a discrete card");
            }
        }
    }
    Require(compared > 1000, "the comparison sweep ran too few cases");
    SetDriver({{22 * GiB, 1 * GiB}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
    const auto lightLarge = Capped(large, RawReport(), SmallCardBudget);
    SetDriver({{SmallCardBudget, 1 * GiB}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
    const auto lightSmall = RawReport();
    Require(SampledTextureBudget(large, &lightLarge, 0, 0) < SampledTextureBudget(small, &lightSmall, 0, 0), "a capped budget read with the uncapped 24 GiB heap size no longer leaves the sampled cache less than the 8 GiB card");
    Require(SampledTextureBudget(large, &lightLarge, 0, 0) == 2 * GiB, "a capped budget read with the uncapped 24 GiB heap size does not hold the sampled cache at its 2 GiB floor");
    std::puts("capped card budget comparison tests passed");
}

void bounds() {
    const auto card = DiscreteCard(24 * GiB);
    for (const auto cap : {MiB, 512 * MiB, 4 * GiB, SmallCardBudget, 16 * GiB, 23 * GiB, 24 * GiB, 64 * GiB, Largest}) {
        const auto cappedMemory = CappedDeviceLocalHeaps(card, cap);
        for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) Require(cappedMemory.memoryHeaps[heap].size <= card.memoryHeaps[heap].size, "a cap raised a heap size");
        for (std::uint64_t usage = 0; usage <= 24 * GiB; usage += GiB) {
            SetDriver({{22 * GiB, usage}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
            const auto raw = RawReport();
            const auto capped = Capped(card, raw, cap);
            for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) Require(capped.heapBudget[heap] <= raw.heapBudget[heap], "a cap raised a reported budget");
            const auto budget = capped.heapBudget[0];
            Require(StorageTextureBudget(cappedMemory, &capped, 0, usage / 4u) <= std::max<std::uint64_t>(512 * MiB, budget / 2u), "the storage image cache budget exceeds half of the capped budget above its floor");
            Require(SampledTextureBudget(cappedMemory, &capped, usage / 4u, 0) <= std::max<std::uint64_t>(2 * GiB, budget), "the sampled texture cache budget exceeds the capped budget above its floor");
            Require(BufferPool::DeviceBudget(cappedMemory, &capped) <= std::max<std::uint64_t>(512 * MiB, budget / 8u), "the device staging pool exceeds an eighth of the capped budget above its floor");
            Require(UnitShadowBudget(cappedMemory, &capped) <= std::max<std::uint64_t>(128 * MiB, budget / 8u), "the unit shadow budget exceeds an eighth of the capped budget above its floor");
            if (cap >= 24 * GiB) {
                Require(SameReport(capped, raw) && SameMemory(cappedMemory, card), "a cap at or above every device-local heap changed what the budget code reads");
                Require(StorageTextureBudget(cappedMemory, &capped, 0, 0) == StorageTextureBudget(card, &raw, 0, 0) && SampledTextureBudget(cappedMemory, &capped, 0, 0) == SampledTextureBudget(card, &raw, 0, 0), "a cap at or above every device-local heap changed a texture cache budget");
            }
        }
    }
    SetDriver({{22 * GiB, 3 * GiB}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
    const auto between = CappedDeviceLocalHeaps(card, 23 * GiB);
    Require(SameReport(Capped(card, RawReport(), 23 * GiB), RawReport()), "a cap between the driver's budget and the heap size changed the budget");
    Require(between.memoryHeaps[0].size == 23 * GiB && TextureCacheBudget(between) == 23 * GiB / 4u, "a cap between the driver's budget and the heap size did not lower the heap size the texture caches read");
    std::puts("device-local budget cap bound tests passed");
}

void unifiedMemory() {
    const auto unified = UnifiedCard();
    SetDriver({{12 * GiB, 3 * GiB}});
    const auto capped = Capped(unified, RawReport(), SmallCardBudget);
    auto equivalent = RawReport();
    equivalent.heapBudget[0] = SmallCardBudget;
    const auto raw = RawReport();
    Require(HostImportBudgetFor(unified, &capped, 8 * GiB, 0) == HostImportBudgetFor(unified, &equivalent, 8 * GiB, 0), "host imports on a unified-memory device did not read the capped budget of its one heap");
    Require(HostImportBudgetFor(unified, &capped, 8 * GiB, 0) < HostImportBudgetFor(unified, &raw, 8 * GiB, 0), "the 7110 MiB cap did not lower the host import budget of a unified-memory device with a 12 GiB budget");
    const auto cappedMemory = CappedDeviceLocalHeaps(unified, SmallCardBudget);
    Require(cappedMemory.memoryHeaps[0].size == SmallCardBudget, "the one heap of a unified-memory device was not capped");
    std::puts("unified-memory device-local budget cap tests passed");
}

std::uint64_t ExpectedCap(std::string_view text) {
    if (text == "off") return 0;
    if (text == "max") return Largest;
    const auto parsed = ParseDeviceLocalBudgetCap(std::string(text).c_str());
    Require(!parsed.invalid && parsed.bytes != 0, "the expected cap argument is not off, max or a whole number of MiB");
    return parsed.bytes;
}

Context CardContext(const VkPhysicalDeviceMemoryProperties& memory, std::uintptr_t physical, bool budgetExtension) {
    Context context{};
    context.memory = memory;
    context.physical = reinterpret_cast<VkPhysicalDevice>(physical);
    context.memoryProperties2 = budgetExtension ? ReportDriver : nullptr;
    return context;
}

void environment(std::string_view expectedText) {
    const auto cap = ExpectedCap(expectedText);
    Require(DeviceLocalBudgetCapBytes() == cap, "APS5_DEVICE_LOCAL_BUDGET_MIB did not give the expected cap");
    Require(ParseDeviceLocalBudgetCap(std::getenv("APS5_DEVICE_LOCAL_BUDGET_MIB")).bytes == cap, "the cap read once differs from the environment");
    const auto card = ResizableBarCard();
    SetDriver({{22 * GiB, 6 * GiB}, {60 * GiB, 2 * GiB}});
    const auto raw = RawReport();
    const auto want = Capped(card, raw, cap);
    const auto wantMemory = CappedDeviceLocalHeaps(card, cap);
    const auto context = CardContext(card, 0x1001, true);
    Require(SameReport(context.ReportedBudget(), want), "Context::ReportedBudget is not the driver's report with the cap applied");
    Require(SameMemory(context.BudgetMemory(), wantMemory), "Context::BudgetMemory does not hold the capped heap sizes");
    Require(SameMemory(context.memory, card), "the context's own memory properties changed");
    const auto heap = context.ReportedHeap(0);
    Require(heap.budget == want.heapBudget[0] && heap.usage == 6 * GiB, "Context::ReportedHeap does not read the capped budget and the driver's usage");
    const bool fits = 6 * GiB + GiB <= want.heapBudget[0];
    Require(context.DeviceLocalFits(1u << 0u, GiB) == fits, "Context::DeviceLocalFits does not read the capped budget");
    Require(context.DeviceMemoryType((1u << 0u) | (1u << 2u), GiB, "device-local budget cap test") == (fits ? 0u : 2u), "Context::DeviceMemoryType does not place an allocation past the capped budget in host memory");
    const auto limit = want.heapBudget[0] - want.heapBudget[0] / 8u;
    Require(context.DeviceLocalHeadroom(0, 256 * MiB) == (6 * GiB < limit && 256 * MiB <= limit - 6 * GiB), "Context::DeviceLocalHeadroom does not read the capped budget");
    const bool coherentFits = 6 * GiB + 2 * GiB <= want.heapBudget[0];
    Require(context.BufferMemoryType((1u << 1u) | (1u << 2u), Coherent, 2 * GiB) == (coherentFits ? 1u : 2u), "Context::BufferMemoryType does not move a coherent buffer past the capped budget of a resizable BAR heap to the host heap");
    const auto vram = AgcDriver::ReadVramBudget(context);
    Require(vram.has_value() && vram->budget == want.heapBudget[0] && vram->used == 6 * GiB, "the performance overlay does not show the capped budget with the driver's usage");
    SetDriver({{22 * GiB, 1 * GiB}, {60 * GiB, 2 * GiB}});
    const auto light = Capped(card, RawReport(), cap);
    const auto lightContext = CardContext(card, 0x1003, true);
    const auto storage = StorageTextureCacheBudget(lightContext);
    const auto sampled = SampledTextureCacheBudget(lightContext);
    Require(storage == StorageTextureBudget(wantMemory, &light, 0, 0), "the storage image cache does not read the capped budget and heap size");
    Require(sampled == SampledTextureBudget(wantMemory, &light, 0, 0), "the sampled texture cache does not read the capped budget and heap size");
    Require(DepthPlaneCopyBudget(lightContext) == std::max<std::uint64_t>(256 * MiB, light.heapBudget[0] / 16u), "the depth plane copies do not keep a sixteenth of the capped budget");
    if (cap == SmallCardBudget) {
        const auto small = DiscreteCard(8 * GiB);
        SetDriver({{SmallCardBudget, 1 * GiB}, {60 * GiB, 2 * GiB}, {240 * MiB, 16 * MiB}});
        const auto smallReport = RawReport();
        Require(storage == StorageTextureBudget(small, &smallReport, 0, 0), "the capped card's storage image cache budget differs from an 8 GiB card's");
        Require(sampled == SampledTextureBudget(small, &smallReport, 0, 0), "the capped card's sampled texture cache budget differs from an 8 GiB card's");
        Require(sampled > SampledTextureBudget(card, &light, 0, 0), "the sampled texture cache budget does not depend on the capped heap size");
        Require(want.heapBudget[0] == SmallCardBudget && context.BudgetMemory().memoryHeaps[0].size == SmallCardBudget, "the 7110 MiB cap was not applied to the budget and the heap size");
    }
    if (cap == 0 || cap >= 24 * GiB) {
        Require(SameReport(want, raw) && SameMemory(wantMemory, card), "a cap that is off or above the heap changed what the budget code reads");
    }
    const auto fallback = CardContext(card, 0x1002, false);
    Require(StorageTextureCacheBudget(fallback) == TextureCacheBudget(wantMemory), "without VK_EXT_memory_budget the storage image cache does not read the capped heap size");
    Require(SampledTextureCacheBudget(fallback) == TextureCacheBudget(wantMemory), "without VK_EXT_memory_budget the sampled texture cache does not read the capped heap size");
    Require(StorageTextureCacheBudget(fallback) == (cap != 0 && cap < 24 * GiB ? std::max<std::uint64_t>(2 * GiB, cap / 4u) : 6 * GiB), "without VK_EXT_memory_budget the texture caches do not keep a quarter of the capped heap");
    Require(DepthPlaneCopyBudget(fallback) == std::max<std::uint64_t>(256 * MiB, wantMemory.memoryHeaps[0].size / 16u), "without VK_EXT_memory_budget the depth plane copies do not keep a sixteenth of the capped heap");
    const auto none = fallback.ReportedHeap(0);
    Require(none.budget == 0 && none.usage == 0 && !AgcDriver::ReadVramBudget(fallback).has_value(), "without VK_EXT_memory_budget a budget was reported");
    std::printf("device-local budget cap environment tests passed for %s\n", std::string(expectedText).c_str());
}

}

int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--environment") {
            environment(argv[2]);
        } else if (argc == 1) {
            parse();
            budgetCap();
            heapCap();
            heapCapTie();
            readBudget();
            sameWall();
            bounds();
            unifiedMemory();
        } else {
            throw std::invalid_argument("usage: agc_memory_budget_tests [--environment off|max|<MiB>]");
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAILED: %s\n", error.what());
        return 1;
    }
    std::puts("device-local budget cap tests passed");
    return 0;
}
