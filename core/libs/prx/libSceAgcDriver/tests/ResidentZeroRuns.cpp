#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentMirror.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace AgcDriver::Graphics;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

constexpr std::uint64_t Block = ResidentBuffer::BlockBytes;
constexpr std::uint64_t Base = std::uint64_t{0x200000000};

struct Bind {
    VkDeviceSize resourceOffset;
    VkDeviceSize size;
    VkDeviceMemory memory;
    VkDeviceSize memoryOffset;
};

struct MockDevice {
    std::uintptr_t next = 0x1000;
    std::map<VkBuffer, VkDeviceSize> sizes;
    std::set<VkFence> fences;
    std::vector<VkDeviceMemory> allocations;
    std::map<VkBuffer, std::vector<std::vector<Bind>>> submissions;
    VkResult bindResult = VK_SUCCESS;
};

MockDevice mock;

VKAPI_ATTR VkResult VKAPI_CALL mockCreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*, VkBuffer* buffer) {
    *buffer = reinterpret_cast<VkBuffer>(mock.next++);
    mock.sizes[*buffer] = info->size;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
    mock.sizes.erase(buffer);
}

VKAPI_ATTR void VKAPI_CALL mockGetBufferMemoryRequirements(VkDevice, VkBuffer buffer, VkMemoryRequirements* requirements) {
    requirements->size = mock.sizes.at(buffer);
    requirements->alignment = Block;
    requirements->memoryTypeBits = 1u;
}

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateMemory(VkDevice, const VkMemoryAllocateInfo*, const VkAllocationCallbacks*, VkDeviceMemory* memory) {
    *memory = reinterpret_cast<VkDeviceMemory>(mock.next++);
    mock.allocations.push_back(*memory);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockFreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*) {
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateFence(VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence* fence) {
    *fence = reinterpret_cast<VkFence>(mock.next++);
    mock.fences.insert(*fence);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    mock.fences.erase(fence);
}

VKAPI_ATTR VkResult VKAPI_CALL mockWaitForFences(VkDevice, std::uint32_t, const VkFence*, VkBool32, std::uint64_t) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockQueueBindSparse(VkQueue, std::uint32_t count, const VkBindSparseInfo* infos, VkFence) {
    if (mock.bindResult != VK_SUCCESS) return mock.bindResult;
    for (std::uint32_t i = 0; i < count; ++i) {
        for (std::uint32_t b = 0; b < infos[i].bufferBindCount; ++b) {
            const auto& buffer = infos[i].pBufferBinds[b];
            auto& submitted = mock.submissions[buffer.buffer].emplace_back();
            for (std::uint32_t m = 0; m < buffer.bindCount; ++m) submitted.push_back({buffer.pBinds[m].resourceOffset, buffer.pBinds[m].size, buffer.pBinds[m].memory, buffer.pBinds[m].memoryOffset});
        }
    }
    return VK_SUCCESS;
}

VKAPI_ATTR VkDeviceAddress VKAPI_CALL mockGetBufferDeviceAddress(VkDevice, const VkBufferDeviceAddressInfo*) {
    return Base;
}

PFN_vkVoidFunction VKAPI_CALL mockProc(VkDevice, const char* name) {
    static const std::map<std::string_view, PFN_vkVoidFunction> table{
        {"vkCreateBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCreateBuffer)},
        {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyBuffer)},
        {"vkGetBufferMemoryRequirements", reinterpret_cast<PFN_vkVoidFunction>(mockGetBufferMemoryRequirements)},
        {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(mockAllocateMemory)},
        {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(mockFreeMemory)},
        {"vkCreateFence", reinterpret_cast<PFN_vkVoidFunction>(mockCreateFence)},
        {"vkDestroyFence", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyFence)},
        {"vkWaitForFences", reinterpret_cast<PFN_vkVoidFunction>(mockWaitForFences)},
        {"vkQueueBindSparse", reinterpret_cast<PFN_vkVoidFunction>(mockQueueBindSparse)},
        {"vkGetBufferDeviceAddressKHR", reinterpret_cast<PFN_vkVoidFunction>(mockGetBufferDeviceAddress)},
    };
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

Context mockContext() {
    Context context{};
    context.device = reinterpret_cast<VkDevice>(mock.next++);
    context.queue = reinterpret_cast<VkQueue>(mock.next++);
    context.deviceProc = mockProc;
    context.sparseBinding = true;
    context.sparseResidencyBuffer = true;
    context.sparseResidencyAliased = true;
    context.limits.sparseAddressSpaceSize = std::uint64_t{1} << 40u;
    context.memory.memoryTypeCount = 1;
    context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    context.memory.memoryTypes[0].heapIndex = 0;
    context.memory.memoryHeapCount = 1;
    context.memory.memoryHeaps[0].size = std::uint64_t{1} << 36u;
    context.memory.memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    return context;
}

struct Mapping {
    std::uint64_t end;
    std::uint32_t depth;
};

std::uint32_t Map(std::map<std::uint64_t, Mapping>& mappings, std::uint64_t begin, std::uint64_t end) {
    std::uint32_t deepest = 0;
    auto at = mappings.upper_bound(begin);
    if (at != mappings.begin()) --at;
    while (at != mappings.end() && at->first < end) {
        if (at->second.end <= begin) {
            ++at;
            continue;
        }
        const auto first = at->first;
        const auto held = at->second;
        at = mappings.erase(at);
        const bool split = first < begin || held.end > end;
        const auto depth = split ? held.depth + 1 : held.depth;
        if (first < begin) mappings[first] = {begin, depth};
        if (held.end > end) at = mappings.emplace(end, Mapping{held.end, depth}).first;
        if (split) deepest = std::max(deepest, depth);
    }
    mappings[begin] = {end, 0};
    return deepest;
}

void ZeroRunTests() {
    constexpr std::uint64_t Blocks = 512;
    const auto context = mockContext();
    const std::vector<std::pair<std::uint64_t, std::uint64_t>> backed{{Base + 3 * Block, Base + 4 * Block}, {Base + 300 * Block, Base + 302 * Block}};
    auto resident = ResidentBuffer::Create(context, Base, Blocks * Block, backed);
    Expect(resident != nullptr, "a resident buffer is created on a sparse-capable device");
    if (resident == nullptr) return;
    Expect(!mock.allocations.empty(), "the zero block is allocated");
    if (mock.allocations.empty()) return;
    const auto zero = mock.allocations.front();
    const auto& submissions = mock.submissions[resident->Handle()];
    Expect(submissions.size() == 1, "creation binds the whole buffer in one submission");
    if (submissions.size() != 1) return;

    std::map<std::uint64_t, Mapping> mappings;
    std::uint64_t covered = 0;
    std::uint64_t zeroBinds = 0;
    auto created = submissions.front();
    std::sort(created.begin(), created.end(), [](const Bind& left, const Bind& right) { return left.resourceOffset < right.resourceOffset; });
    for (const auto& bind : created) {
        Expect(bind.resourceOffset == covered, "creation binds tile the buffer without gaps or overlaps");
        covered = bind.resourceOffset + bind.size;
        if (bind.memory == zero) {
            ++zeroBinds;
            Expect(bind.size <= ResidentBuffer::ZeroRunBlocks * Block, "a zero bind of " + std::to_string(bind.size / Block) + " blocks exceeds the cap of " + std::to_string(ResidentBuffer::ZeroRunBlocks));
            Expect(bind.memoryOffset == 0, "a zero bind maps the start of the zero block");
        } else {
            Expect(bind.size == Block, "a backed block is bound one block at a time");
        }
        Map(mappings, bind.resourceOffset, bind.resourceOffset + bind.size);
    }
    Expect(covered == Blocks * Block, "creation binds cover the whole buffer");
    Expect(zeroBinds >= (Blocks - 3) / ResidentBuffer::ZeroRunBlocks, "the unbacked blocks are split into capped zero runs");

    std::uint32_t deepest = 0;
    for (std::uint64_t block = 0; block < Blocks; ++block) resident->Bind({{Base + block * Block, Base + (block + 1) * Block}});
    for (std::size_t index = 1; index < submissions.size(); ++index) {
        for (const auto& bind : submissions[index]) {
            Expect(bind.memory != zero, "a later bind maps slab memory, not the zero block");
            Expect(bind.size == Block, "a later bind maps one block");
            deepest = std::max(deepest, Map(mappings, bind.resourceOffset, bind.resourceOffset + bind.size));
        }
    }
    Expect(resident->BoundBytes() == Blocks * Block, "every block is bound to slab memory after binding the whole range");
    Expect(deepest < ResidentBuffer::ZeroRunBlocks, "binding block by block splits one mapping " + std::to_string(deepest) + " times, at most " + std::to_string(ResidentBuffer::ZeroRunBlocks - 1) + " expected");
}

void LostBindTest() {
    const auto context = mockContext();
    auto resident = ResidentBuffer::Create(context, Base, 4 * Block, {});
    Expect(resident != nullptr, "a resident buffer is created before the device is lost");
    if (resident == nullptr) return;
    int reports = 0;
    SetDeviceLostHook([&reports] { ++reports; });
    mock.bindResult = VK_ERROR_DEVICE_LOST;
    bool failed = false;
    try {
        resident->Bind({{Base, Base + Block}});
    } catch (const std::exception& error) {
        failed = std::string_view(error.what()).find("vkQueueBindSparse") != std::string_view::npos;
    }
    mock.bindResult = VK_SUCCESS;
    SetDeviceLostHook({});
    Expect(failed, "a sparse bind on a lost device did not fail");
    Expect(reports == 1, "a device loss seen by a sparse bind was not reported");
}

}

int main() {
    try {
        ZeroRunTests();
        LostBindTest();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        ++failures;
    }
    if (failures != 0) return 1;
    std::puts("Resident zero run tests passed");
    return 0;
}
