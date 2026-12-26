#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>

using namespace AgcDriver::Graphics;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

constexpr std::uint32_t HostType = 0;
constexpr std::uint32_t DeviceType = 1;
constexpr std::uint32_t SecondHostType = 2;
constexpr std::uint32_t SecondDeviceType = 2;
constexpr std::uint64_t MiB = 1ull << 20u;

std::uint64_t reportedBudget = 0;
std::uint64_t reportedUsage = 0;
std::uint64_t reportedHostBudget = 0;
std::uint64_t reportedHostUsage = 0;
std::uint64_t reportedSecondBudget = 0;
std::uint64_t reportedSecondUsage = 0;
std::uint64_t memoryProperties2Calls = 0;
bool invalidateDuringMemoryProperties2 = false;

VKAPI_ATTR void VKAPI_CALL mockMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    ++memoryProperties2Calls;
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    reported->heapBudget[0] = reportedBudget;
    reported->heapUsage[0] = reportedUsage;
    reported->heapBudget[1] = reportedHostBudget;
    reported->heapUsage[1] = reportedHostUsage;
    reported->heapBudget[2] = reportedSecondBudget;
    reported->heapUsage[2] = reportedSecondUsage;
    if (invalidateDuringMemoryProperties2) {
        invalidateDuringMemoryProperties2 = false;
        OverBudgetReclaimScope::Invalidate();
    }
}

VKAPI_ATTR void VKAPI_CALL mockFreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*) {}

Context mockContext(bool budgetExtension) {
    Context context{};
    context.physical = reinterpret_cast<VkPhysicalDevice>(static_cast<std::uintptr_t>(1));
    context.memoryProperties2 = budgetExtension ? mockMemoryProperties2 : nullptr;
    context.memory.memoryHeapCount = 2;
    context.memory.memoryHeaps[0] = {4096 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    context.memory.memoryHeaps[1] = {16384 * MiB, 0};
    context.memory.memoryTypeCount = 2;
    context.memory.memoryTypes[HostType] = {0, 1};
    context.memory.memoryTypes[DeviceType] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    return context;
}

void Choose(const char* what, bool budgetExtension, std::uint64_t budget, std::uint64_t usage, std::uint32_t mask, std::uint32_t expected) {
    reportedBudget = budget;
    reportedUsage = usage;
    const auto type = mockContext(budgetExtension).DeviceMemoryType(mask, 64 * MiB, "test");
    Expect(type == expected, std::string(what) + ": chose memory type " + std::to_string(type) + ", expected " + std::to_string(expected));
}

void HostHeapTests() {
    const std::uint32_t both = (1u << HostType) | (1u << DeviceType);
    reportedHostBudget = 8000 * MiB;
    reportedHostUsage = 2000 * MiB;
    Choose("host heap has room", true, 4096 * MiB, 4096 * MiB, both, HostType);
    reportedHostUsage = 8000 * MiB - 64 * MiB;
    Choose("allocation fills the host heap exactly", true, 4096 * MiB, 4096 * MiB, both, HostType);
    reportedHostUsage = 8000 * MiB - 32 * MiB;
    Choose("host heap nearly full keeps the device-local type", true, 4096 * MiB, 4096 * MiB, both, DeviceType);
    reportedHostUsage = 9000 * MiB;
    Choose("host heap over its budget keeps the device-local type", true, 4096 * MiB, 4096 * MiB, both, DeviceType);
    reportedHostBudget = 0;
    reportedHostUsage = 0;
    Choose("unreported host budget is not assumed free", true, 4096 * MiB, 4096 * MiB, both, DeviceType);
}

void SecondHostHeapTests() {
    auto context = mockContext(true);
    context.memory.memoryHeapCount = 3;
    context.memory.memoryHeaps[2] = {16384 * MiB, 0};
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[SecondHostType] = {0, 2};
    reportedBudget = 4096 * MiB;
    reportedUsage = 4096 * MiB;
    reportedHostBudget = 8000 * MiB;
    reportedHostUsage = 8000 * MiB - 32 * MiB;
    reportedSecondBudget = 8000 * MiB;
    reportedSecondUsage = 2000 * MiB;
    const auto all = (1u << HostType) | (1u << DeviceType) | (1u << SecondHostType);
    const auto type = context.DeviceMemoryType(all, 64 * MiB, "test");
    Expect(type == SecondHostType, "a full first host heap stopped the search for a host heap with room: chose memory type " + std::to_string(type));
    const auto masked = context.DeviceMemoryType((1u << HostType) | (1u << DeviceType), 64 * MiB, "test");
    Expect(masked == DeviceType, "with the only allowed host heap full, memory type " + std::to_string(masked) + " was chosen instead of the device-local type");
    reportedSecondUsage = 9000 * MiB;
    const auto bothFull = context.DeviceMemoryType(all, 64 * MiB, "test");
    Expect(bothFull == DeviceType, "with every host heap full, a host type was chosen: memory type " + std::to_string(bothFull));
    reportedSecondBudget = 0;
    reportedSecondUsage = 0;
    reportedHostUsage = 2000 * MiB;
}

VkDeviceSize reclaimAsked = 0;
VkDeviceSize reclaimReturns = 0;
VkDeviceSize reclaimUsageAfter = 0;
bool reclaimNewImage = false;
std::uint64_t reclaimCalls = 0;
std::chrono::steady_clock::time_point reclaimReturned;
bool reclaimMarkSkipped = false;

VkDeviceSize mockReclaim(VkDeviceSize bytes, bool newImage) {
    ++reclaimCalls;
    reclaimAsked = bytes;
    reclaimNewImage = newImage;
    reportedUsage = reclaimUsageAfter;
    reclaimReturned = std::chrono::steady_clock::now();
    if (reclaimMarkSkipped) OverBudgetReclaimScope::MarkSkipped();
    return reclaimReturns;
}

void ReclaimTests() {
    const std::uint32_t both = (1u << HostType) | (1u << DeviceType);
    Context context = mockContext(true);
    context.cacheReclaim = mockReclaim;
    const auto choose = [&](const char* what, std::uint64_t budget, std::uint64_t usage, VkDeviceSize returns, std::uint64_t usageAfter, std::uint32_t expected, VkDeviceSize asked) {
        reportedBudget = budget;
        reportedUsage = usage;
        reclaimAsked = 0;
        reclaimReturns = returns;
        reclaimUsageAfter = usageAfter;
        const auto type = context.DeviceMemoryType(both, 64 * MiB, "test");
        Expect(type == expected, std::string(what) + ": chose memory type " + std::to_string(type) + ", expected " + std::to_string(expected));
        Expect(reclaimAsked == asked, std::string(what) + ": asked the caches for " + std::to_string(reclaimAsked) + " bytes, expected " + std::to_string(asked));
    };
    choose("room in the budget leaves the caches alone", 3000 * MiB, 2000 * MiB, 0, 2000 * MiB, DeviceType, 0);
    choose("caches release the whole allocation", 3000 * MiB, 2937 * MiB, 64 * MiB, 2937 * MiB, DeviceType, 64 * MiB);
    Expect(reclaimNewImage, "the budget reclaim did not ask for a new image's room");
    choose("caches release the allocation and the overage", 2952 * MiB, 3633 * MiB, 745 * MiB, 3633 * MiB, DeviceType, 745 * MiB);
    choose("a partial release that the budget then shows", 3000 * MiB, 2990 * MiB, 32 * MiB, 2900 * MiB, DeviceType, 64 * MiB);
    choose("a partial release the budget does not show", 3000 * MiB, 2990 * MiB, 32 * MiB, 2990 * MiB, HostType, 64 * MiB);
    choose("caches release nothing", 3000 * MiB, 2990 * MiB, 0, 2990 * MiB, HostType, 64 * MiB);
}

void FruitlessReclaimPauseTests() {
    const std::uint32_t both = (1u << HostType) | (1u << DeviceType);
    const auto choose = [&](Context& context, const char* what, VkDeviceSize returns, std::uint32_t expected, int calls) {
        reportedBudget = 3000 * MiB;
        reportedUsage = 2990 * MiB;
        reclaimReturns = returns;
        reclaimUsageAfter = 2990 * MiB;
        reclaimCalls = 0;
        const auto type = context.DeviceMemoryType(both, 64 * MiB, "test");
        Expect(type == expected, std::string(what) + ": chose memory type " + std::to_string(type) + ", expected " + std::to_string(expected));
        Expect(reclaimCalls == static_cast<std::uint64_t>(calls), std::string(what) + ": asked the caches " + std::to_string(reclaimCalls) + " times, expected " + std::to_string(calls));
    };
    Context paused = mockContext(true);
    paused.cacheReclaim = mockReclaim;
    choose(paused, "a fruitless reclaim", 0, HostType, 1);
    Expect(paused.reclaimPausedUntil->load() >= (reclaimReturned + Context::FruitlessReclaimPause).time_since_epoch().count(), "the cooldown started before the reclaim returned");
    paused.reclaimPausedUntil->store(std::chrono::steady_clock::duration::max().count());
    choose(paused, "an allocation during the cooldown", 0, HostType, 0);
    Context other = mockContext(true);
    other.cacheReclaim = mockReclaim;
    choose(other, "another context after a fruitless reclaim elsewhere", 0, HostType, 1);
    paused.reclaimPausedUntil->store(std::chrono::steady_clock::duration::min().count());
    choose(paused, "an allocation after the pause", 64 * MiB, DeviceType, 1);
    choose(paused, "an allocation after a reclaim that freed enough", 64 * MiB, DeviceType, 1);
    choose(paused, "an allocation after a partial release", 32 * MiB, HostType, 1);
    choose(paused, "an allocation after a partial release, again", 0, HostType, 1);
}

void RefusedFallbackTests() {
    const auto context = mockContext(true);
    const std::uint32_t both = (1u << HostType) | (1u << DeviceType);
    const auto refused = context.RefusedDeviceMemoryFallback(both, DeviceType);
    Expect(refused.has_value() && *refused == HostType, "a device-local type out of device memory did not fall back to the host type");
    Expect(!context.RefusedDeviceMemoryFallback(both, HostType).has_value(), "a host type out of memory was given a fallback");
    Expect(!context.RefusedDeviceMemoryFallback(1u << DeviceType, DeviceType).has_value(), "a fallback was chosen outside the allowed type mask");
    Expect(!context.RefusedDeviceMemoryFallback(both, 7).has_value(), "an unknown memory type was given a fallback");
}

void BufferPlacementTests() {
    constexpr auto coherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    Context context = mockContext(true);
    context.memory.memoryTypeCount = 4;
    context.memory.memoryTypes[0] = {coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    context.memory.memoryTypes[1] = {coherent, 1};
    context.memory.memoryTypes[2] = {coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0};
    context.memory.memoryTypes[3] = {VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, 1};
    reportedBudget = 3000 * MiB;
    reportedUsage = 2936 * MiB;
    reportedHostBudget = 8000 * MiB;
    reportedHostUsage = 2000 * MiB;
    const auto choose = [&](const char* what, std::uint32_t mask, VkMemoryPropertyFlags flags, std::uint32_t expected) {
        const auto type = context.BufferMemoryType(mask, flags, 64 * MiB);
        Expect(type == expected, std::string(what) + ": chose " + std::to_string(type) + ", expected " + std::to_string(expected));
    };
    choose("coherent buffer fits exactly in preferred cached heap", 15, coherent, 0);
    ++reportedUsage;
    choose("coherent buffer moves before allocating from a full heap", 15, coherent, 1);
    choose("buffer respects its allowed type mask", 5, coherent, 0);
    choose("another type on the same full heap is not an alternative", 7, coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0);
    choose("noncoherent alternative is not eligible", 9, coherent, 0);
    choose("explicit device-local requirement is preserved", 15, coherent | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    choose("uncached-only coherent buffer preserves its type", 2, coherent, 1);
    reportedHostUsage = reportedHostBudget - 64 * MiB + 1;
    choose("alternative must have enough reported room", 15, coherent, 0);
    reportedHostBudget = 0;
    choose("unreported alternative budget is not assumed free", 15, coherent, 0);
    reportedHostBudget = 8000 * MiB;
    reportedHostUsage = 2000 * MiB;
    reportedBudget = 0;
    choose("unreported preferred budget retains cached preference", 15, coherent, 0);
    reportedBudget = 3000 * MiB;
    context.memoryProperties2 = nullptr;
    choose("no budget query retains cached preference", 15, coherent, 0);
    context.memoryProperties2 = mockMemoryProperties2;
    context.physical = VK_NULL_HANDLE;
    choose("no physical device retains cached preference", 15, coherent, 0);
}

void HeadroomTests() {
    Context context = mockContext(true);
    const auto check = [&](const char* what, std::uint32_t type, std::uint64_t budget, std::uint64_t usage, std::uint64_t bytes, bool expected) {
        reportedBudget = budget;
        reportedUsage = usage;
        Expect(context.DeviceLocalHeadroom(type, bytes) == expected, std::string(what) + ": expected " + (expected ? "room" : "no room"));
    };
    check("room below seven eighths of the budget", DeviceType, 4096 * MiB, 3000 * MiB, 64 * MiB, true);
    check("allocation ends at seven eighths exactly", DeviceType, 4096 * MiB, 3520 * MiB, 64 * MiB, true);
    check("allocation crosses seven eighths", DeviceType, 4096 * MiB, 3521 * MiB, 64 * MiB, false);
    check("usage already past seven eighths", DeviceType, 4096 * MiB, 3700 * MiB, 1 * MiB, false);
    check("budget not reported", DeviceType, 0, 4000 * MiB, 64 * MiB, true);
    check("a host memory type is not held to the device-local budget", HostType, 4096 * MiB, 4000 * MiB, 64 * MiB, true);
    check("unknown memory type", 7, 4096 * MiB, 4000 * MiB, 64 * MiB, true);
    context.memoryProperties2 = nullptr;
    check("no VK_EXT_memory_budget", DeviceType, 4096 * MiB, 4000 * MiB, 64 * MiB, true);
    context.memoryProperties2 = mockMemoryProperties2;
    context.memory.memoryHeaps[0].flags = 0;
    check("no device-local heap", DeviceType, 4096 * MiB, 4000 * MiB, 64 * MiB, true);
}

void SecondHeapHeadroomTests() {
    Context context = mockContext(true);
    context.memory.memoryHeapCount = 3;
    context.memory.memoryHeaps[2] = {4096 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[SecondDeviceType] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 2};
    reportedBudget = 4096 * MiB;
    reportedSecondBudget = 4096 * MiB;
    const auto check = [&](const char* what, std::uint32_t mask, std::uint64_t firstUsage, std::uint64_t secondUsage, std::uint32_t expectedType, bool expected) {
        reportedUsage = firstUsage;
        reportedSecondUsage = secondUsage;
        const auto type = context.BufferMemoryType(mask, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 64 * MiB);
        Expect(type == expectedType, std::string(what) + ": chose memory type " + std::to_string(type) + ", expected " + std::to_string(expectedType));
        Expect(context.DeviceLocalHeadroom(type, 64 * MiB) == expected, std::string(what) + ": expected " + (expected ? "room" : "no room"));
    };
    const std::uint32_t secondOnly = (1u << HostType) | (1u << SecondDeviceType);
    const std::uint32_t all = secondOnly | (1u << DeviceType);
    check("mask excludes the first device-local type, first heap under pressure", secondOnly, 3700 * MiB, 1000 * MiB, SecondDeviceType, true);
    check("mask excludes the first device-local type, second heap under pressure", secondOnly, 1000 * MiB, 3700 * MiB, SecondDeviceType, false);
    check("mask allows both device-local types, first heap under pressure", all, 3700 * MiB, 1000 * MiB, DeviceType, false);
    check("mask allows both device-local types, second heap under pressure", all, 1000 * MiB, 3700 * MiB, DeviceType, true);
    reportedSecondBudget = 0;
    reportedSecondUsage = 0;
}

void OverBudgetReclaimScopeTests() {
    const std::uint32_t both = (1u << HostType) | (1u << DeviceType);
    Context context = mockContext(true);
    context.memory.memoryHeapCount = 3;
    context.memory.memoryHeaps[2] = {4096 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[SecondDeviceType] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 2};
    context.cacheReclaim = mockReclaim;
    reclaimReturns = 0;
    reclaimMarkSkipped = false;

    const auto resetCounters = [&] {
        memoryProperties2Calls = 0;
        reclaimCalls = 0;
        context.reclaimPausedUntil->store(std::chrono::steady_clock::duration::min().count(), std::memory_order_relaxed);
    };

    {
        const OverBudgetReclaimScope scope;
        reportedBudget = 3000 * MiB;
        reportedUsage = 3100 * MiB;
        reclaimUsageAfter = 3100 * MiB;
        resetCounters();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "over-budget allocation inside scope should fall back to host");
        Expect(memoryProperties2Calls == 1 && reclaimCalls == 1, "first over-budget allocation inside scope should query and reclaim once");
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "subsequent over-budget allocation inside scope should fall back to host");
        Expect(memoryProperties2Calls == 1 && reclaimCalls == 1, "exhausted scope should skip repeated heap queries and cache reclaims");

        const std::uint32_t secondOnly = (1u << HostType) | (1u << SecondDeviceType);
        reportedSecondBudget = 4096 * MiB;
        reportedSecondUsage = 1000 * MiB;
        Expect(context.DeviceMemoryType(secondOnly, 64 * MiB, "test") == SecondDeviceType, "heap 0 exhaustion must not affect heap 2");
        Expect(memoryProperties2Calls == 2 && reclaimCalls == 1, "distinct heap should still query its own budget");

        context.reclaimPausedUntil->store(std::chrono::steady_clock::duration::min().count(), std::memory_order_relaxed);
        OverBudgetReclaimScope::Invalidate();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "invalidated scope should still fall back when still over budget");
        Expect(memoryProperties2Calls == 3 && reclaimCalls == 2, "same-thread Invalidate must re-query and retry reclaim");

        context.reclaimPausedUntil->store(std::chrono::steady_clock::duration::min().count(), std::memory_order_relaxed);
        std::thread([] { OverBudgetReclaimScope::Invalidate(); }).join();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "cross-thread invalidated scope should still fall back when still over budget");
        Expect(memoryProperties2Calls == 4 && reclaimCalls == 3, "cross-thread Invalidate must re-query and retry reclaim");

        reportedUsage = 2000 * MiB;
        MemoryAccounting::Free(&mockFreeMemory, reinterpret_cast<VkDevice>(static_cast<std::uintptr_t>(1)), reinterpret_cast<VkDeviceMemory>(static_cast<std::uintptr_t>(1)));
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == DeviceType, "device memory release must invalidate exhausted scope even during reclaim pause");
        Expect(memoryProperties2Calls == 5 && reclaimCalls == 3, "device memory release must re-query heap and use newly available device memory");
    }

    {
        const OverBudgetReclaimScope scope;
        reportedBudget = 3000 * MiB;
        reportedUsage = 3100 * MiB;
        reclaimUsageAfter = 3100 * MiB;
        resetCounters();
        invalidateDuringMemoryProperties2 = true;
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "invalidation during heap query should still fall back when reclaim releases nothing");
        reportedUsage = 2000 * MiB;
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == DeviceType, "invalidation between generation read and reclaim must not latch stale exhaustion");
        Expect(memoryProperties2Calls == 2 && reclaimCalls == 1, "unlatched call after concurrent invalidation should re-query heap");
    }

    {
        const OverBudgetReclaimScope scope;
        reportedBudget = 3000 * MiB;
        reportedUsage = 3100 * MiB;
        reclaimUsageAfter = 3100 * MiB;
        resetCounters();
        context.reclaimPausedUntil->store(std::chrono::steady_clock::duration::max().count(), std::memory_order_relaxed);
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "paused over-budget allocation inside scope should fall back");
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "second paused over-budget allocation inside scope should hit exhausted latch");
        Expect(memoryProperties2Calls == 1 && reclaimCalls == 0, "paused reclaim inside scope should latch exhausted and skip repeated heap queries");
    }

    {
        const OverBudgetReclaimScope scope;
        reportedBudget = 3000 * MiB;
        reportedUsage = 2990 * MiB;
        reclaimUsageAfter = 2990 * MiB;
        resetCounters();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "64 MiB exceeding 10 MiB headroom should fall back");
        Expect(memoryProperties2Calls == 1 && reclaimCalls == 1, "first shortfall inside scope should query and reclaim once");
        Expect(context.DeviceMemoryType(both, 32 * MiB, "test") == HostType, "32 MiB exceeding recorded 10 MiB headroom should fast-path to host");
        Expect(memoryProperties2Calls == 1 && reclaimCalls == 1, "32 MiB shortfall should skip repeated queries and reclaims");
        Expect(context.DeviceMemoryType(both, 4 * MiB, "test") == DeviceType, "4 MiB fitting in remaining 10 MiB headroom must not be spilled by exhausted latch");
        Expect(memoryProperties2Calls == 2 && reclaimCalls == 1, "4 MiB within headroom should query the heap without reclaiming");
    }

    {
        const OverBudgetReclaimScope scope;
        reportedBudget = 3000 * MiB;
        reportedUsage = 3100 * MiB;
        reclaimUsageAfter = 3100 * MiB;
        reclaimMarkSkipped = true;
        resetCounters();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "skipped reclaim should still fall back");
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "skipped reclaim must not latch exhausted");
        Expect(memoryProperties2Calls == 2 && reclaimCalls == 2, "skipped reclaim should allow subsequent queries and reclaims");
        reclaimMarkSkipped = false;
    }

    {
        const OverBudgetReclaimScope outer;
        reportedBudget = 3000 * MiB;
        reportedUsage = 3100 * MiB;
        reclaimUsageAfter = 3100 * MiB;
        resetCounters();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "outer scope first allocation");
        context.reclaimPausedUntil->store(std::chrono::steady_clock::duration::min().count(), std::memory_order_relaxed);
        {
            const OverBudgetReclaimScope inner;
            Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "inner scope should start fresh");
            Expect(memoryProperties2Calls == 2 && reclaimCalls == 2, "inner scope should query and reclaim independently");
        }
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "outer scope should restore its exhausted state on inner exit");
        Expect(memoryProperties2Calls == 2 && reclaimCalls == 2, "restored outer scope should keep exhausted latch");
    }

    {
        const OverBudgetReclaimScope scope;
        reportedBudget = 3000 * MiB;
        reportedUsage = 3100 * MiB;
        reclaimUsageAfter = 3100 * MiB;
        reportedHostBudget = 8000 * MiB;
        reportedHostUsage = 8000 * MiB - 96 * MiB;
        resetCounters();
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "first over-budget allocation should use host heap with room");
        Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == DeviceType, "exhausted scope must keep device-local once cached host heap room is spent");
        Expect(memoryProperties2Calls == 1 && reclaimCalls == 1, "host-room exhaustion inside scope should not re-query or reclaim");
        reportedHostUsage = 2000 * MiB;
    }

    resetCounters();
    reportedBudget = 3000 * MiB;
    reportedUsage = 3100 * MiB;
    reclaimUsageAfter = 3100 * MiB;
    Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "unscoped first over-budget call");
    context.reclaimPausedUntil->store(std::chrono::steady_clock::duration::min().count(), std::memory_order_relaxed);
    Expect(context.DeviceMemoryType(both, 64 * MiB, "test") == HostType, "unscoped second over-budget call");
    Expect(memoryProperties2Calls == 2 && reclaimCalls == 2, "calls outside OverBudgetReclaimScope must always query and reclaim");
    reportedSecondBudget = 0;
    reportedSecondUsage = 0;
}

}

int main() {
    try {
        const std::uint32_t both = (1u << HostType) | (1u << DeviceType);
        reportedHostBudget = 8000 * MiB;
        reportedHostUsage = 2000 * MiB;
        Choose("no VK_EXT_memory_budget", false, 0, 0, both, DeviceType);
        Choose("budget not reported", true, 0, 4000 * MiB, both, DeviceType);
        Choose("room in the device-local budget", true, 3000 * MiB, 2000 * MiB, both, DeviceType);
        Choose("allocation fills the budget exactly", true, 3000 * MiB, 2936 * MiB, both, DeviceType);
        Choose("allocation exceeds the budget", true, 3000 * MiB, 2937 * MiB, both, HostType);
        Choose("usage already over the budget", true, 2952 * MiB, 3633 * MiB, both, HostType);
        Choose("no host type allowed", true, 3000 * MiB, 3000 * MiB, 1u << DeviceType, DeviceType);
        HostHeapTests();
        SecondHostHeapTests();
        BufferPlacementTests();
        RefusedFallbackTests();
        ReclaimTests();
        FruitlessReclaimPauseTests();
        HeadroomTests();
        SecondHeapHeadroomTests();
        OverBudgetReclaimScopeTests();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
    if (failures != 0) return 1;
    std::puts("device memory placement tests passed");
    return 0;
}
