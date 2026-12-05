#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Cover_vert_spv.h"
#include "DrawCommitter_frag_spv.h"
#include <algorithm>
#include <atomic>
#include <thread>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>
#include <stdexcept>
#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace {

using namespace AgcDriver::Graphics;

struct Counts {
    std::uint64_t creates = 0;
    std::uint64_t destroys = 0;
    std::uint64_t binds = 0;
    std::uint64_t memory = 0;
    std::uint64_t updates = 0;
    std::uint64_t writes = 0;
    std::uint64_t descriptors = 0;
    std::uint64_t sets = 0;
} counts;

std::array<VkDeviceSize, 12> expectedRanges{};
PFN_vkGetDeviceProcAddr realProc;
PFN_vkCreateBuffer createBuffer;
PFN_vkDestroyBuffer destroyBuffer;
PFN_vkBindBufferMemory bindBuffer;
PFN_vkAllocateMemory allocateMemory;
PFN_vkUpdateDescriptorSets updateSets;
PFN_vkAllocateDescriptorSets allocateSets;

VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice device, const VkBufferCreateInfo* info, const VkAllocationCallbacks* callbacks, VkBuffer* result) {
    ++counts.creates;
    return createBuffer(device, info, callbacks, result);
}

VKAPI_ATTR void VKAPI_CALL Destroy(VkDevice device, VkBuffer buffer, const VkAllocationCallbacks* callbacks) {
    ++counts.destroys;
    destroyBuffer(device, buffer, callbacks);
}

VKAPI_ATTR VkResult VKAPI_CALL Bind(VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset) {
    ++counts.binds;
    return bindBuffer(device, buffer, memory, offset);
}

VKAPI_ATTR VkResult VKAPI_CALL Allocate(VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* callbacks, VkDeviceMemory* result) {
    ++counts.memory;
    return allocateMemory(device, info, callbacks, result);
}

VKAPI_ATTR void VKAPI_CALL Update(VkDevice device, std::uint32_t count, const VkWriteDescriptorSet* writes, std::uint32_t copies, const VkCopyDescriptorSet* copy) {
    ++counts.updates;
    counts.writes += count;
    for (std::uint32_t i = 0; i < count; ++i) {
        counts.descriptors += writes[i].descriptorCount;
        if (count != 13 || writes[i].descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) continue;
        for (std::uint32_t j = 0; j < writes[i].descriptorCount; ++j) {
            const auto& info = writes[i].pBufferInfo[j];
            Require(info.range != VK_WHOLE_SIZE, "draw buffer descriptor exposes the pool capacity");
            if (writes[i].dstBinding < expectedRanges.size()) Require(info.range == expectedRanges[writes[i].dstBinding], "draw data descriptor changed its requested bounds");
        }
    }
    updateSets(device, count, writes, copies, copy);
}

VKAPI_ATTR VkResult VKAPI_CALL Sets(VkDevice device, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* result) {
    counts.sets += info->descriptorSetCount;
    return allocateSets(device, info, result);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Proc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkDestroyBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Destroy);
    if (std::strcmp(name, "vkCreateBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Create);
    if (std::strcmp(name, "vkBindBufferMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Bind);
    if (std::strcmp(name, "vkAllocateMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Allocate);
    if (std::strcmp(name, "vkUpdateDescriptorSets") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Update);
    if (std::strcmp(name, "vkAllocateDescriptorSets") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Sets);
    return realProc(device, name);
}

}

void RunDrawLayoutPlanTests(const AgcDriver::Graphics::Context& context);

void RunDrawCommitterTests(const AgcDriver::Graphics::Context& base, AgcDriver::Graphics::Recorder& outer, bool benchmark, std::size_t period) {
    using namespace AgcDriver::Graphics;
    auto context = base;
    realProc = context.deviceProc;
    createBuffer = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer");
    destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
    bindBuffer = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory");
    allocateMemory = context.Function<PFN_vkAllocateMemory>("vkAllocateMemory");
    updateSets = context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets");
    allocateSets = context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets");
    context.deviceProc = Proc;
    DeviceFunctions functions;
    FillDeviceFunctions(context, functions);
    context.functions = &functions;
    GetBufferPool(context);
    std::printf("pool max_memory_allocations=%u period=%zu\n", context.limits.maxMemoryAllocationCount, period);
    DescriptorCache descriptors(context);
    context.descriptorCache = &descriptors;
    Recorder recorder(context);
    context.recorder = &recorder;
    recorder.Activate();
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    std::vector<std::byte> targetStorage(2 * 65536);
    const auto targetBase = (reinterpret_cast<std::uintptr_t>(targetStorage.data()) + 65535u) & ~std::uintptr_t{65535u};
    const std::span<std::byte> target(reinterpret_cast<std::byte*>(targetBase), 65536);
    alignas(256) static std::array<std::uint32_t, 4096> guest{};
    for (std::size_t index = 0; index < 8; ++index) guest[index * 128] = static_cast<std::uint32_t>(index + 1);
    const auto address = reinterpret_cast<std::uint64_t>(target.data());
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(target.data(), target.size(), true, true, true);
        mutation.Add(guest.data(), sizeof(guest), true, true, true);
    }
    struct Cleanup {
        const Context& context;
        Recorder& recorder;
        Recorder& outer;
        void* target;
        void* guest;
        ~Cleanup() {
            recorder.Sync();
            WaitForOptimizedPipelines(context.device);
            SharedResourceCache().Clear();
            ClearCachedTextures(context.device);
            recorder.Sync();
            ClearCachedPipelines(context.device);
            GuestAllocations::Mutation mutation;
            mutation.Remove(target);
            mutation.Remove(guest);
            outer.Activate();
        }
    } cleanup{context, recorder, outer, target.data(), guest.data()};
    ShaderRecompiler::RecompileResult vertex, fragment;
    vertex.spirv = std::vector<std::uint32_t>(std::begin(COVER_VERT_SPV), std::end(COVER_VERT_SPV));
    fragment.spirv = std::vector<std::uint32_t>(std::begin(DRAW_COMMITTER_FRAG_SPV), std::end(DRAW_COMMITTER_FRAG_SPV));
    vertex.variantId = 0xc011;
    fragment.variantId = 0xc012;
    fragment.pushConstants.resize(16);
    fragment.memoryOffsetDword = 2;
    for (std::uint32_t i = 0; i < 12; ++i) {
        ShaderRecompiler::DescriptorBinding binding{};
        binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
        binding.role = ShaderRecompiler::DescriptorRole::FlattenedSrt;
        binding.binding = i;
        binding.count = 1;
        binding.guestDescriptor.reserve(65 + period);
        fragment.bindings.push_back(binding);
    }
    ShaderRecompiler::DescriptorBinding buffers{};
    buffers.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
    buffers.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
    buffers.binding = 12;
    buffers.count = 4;
    buffers.guestDescriptor.resize(16);
    buffers.bufferWritten = {false, false, false, false};
    buffers.bufferRead = {true, true, true, true};
    fragment.bindings.push_back(buffers);
    const std::array shaders{CompiledShader{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, CompiledShader{ShaderRecompiler::ShaderStage::Fragment, &fragment, 0}};
    State state{};
    state.stages.path = ShaderPath::Vertex;
    state.color = {address, {64, 64}, VK_FORMAT_R8G8B8A8_UNORM, target.size(), 0xe4u, ColorTileMode::RenderTarget, 4};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {64, 64};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, 64, 64, -64, 0, 1};
    state.scissor = {{0, 0}, {64, 64}};
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters triangle{0, 3, 0, 1, 0, false};
    const auto draw = [&](std::size_t i) {
        for (std::size_t j = 0; j < 12; ++j) {
            fragment.bindings[j].guestDescriptor.assign(65 + (i + j) % period, static_cast<std::uint32_t>(i + j));
            expectedRanges[j] = fragment.bindings[j].guestDescriptor.size() * sizeof(std::uint32_t);
        }
        std::uint32_t guestSum = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            const auto selected = i != 0 && i % 17 == 0 && j == 1 ? i : i + j;
            guestSum += static_cast<std::uint32_t>(selected % 8 + 1);
            const auto buffer = reinterpret_cast<std::uint64_t>(guest.data() + (selected % 8) * 128);
            auto& words = fragment.bindings[12].guestDescriptor;
            words[j * 4] = static_cast<std::uint32_t>(buffer);
            words[j * 4 + 1] = static_cast<std::uint32_t>(buffer >> 32u);
            words[j * 4 + 2] = static_cast<std::uint32_t>(260 + selected % period * 4);
            words[j * 4 + 3] = 0;
        }
        const float value = static_cast<float>(i % 4 + 1) / 4.0f;
        const auto expected = static_cast<std::uint32_t>(12 * i + 66) + guestSum;
        std::memcpy(fragment.pushConstants.data(), &expected, sizeof(expected));
        std::memcpy(fragment.pushConstants.data() + sizeof(expected), &value, sizeof(value));
        Draw(context, state, triangle, shaders);
    };
    const auto warmDraws = (8 * period + 63) / 64 * 64;
    for (std::size_t i = 0; i < warmDraws; ++i) {
        draw(i);
        if ((i + 1) % 64 == 0) {
            recorder.Sync();
            recorder.FlushDeferredReleases();
        }
    }
    WaitForOptimizedPipelines(context.device);
    counts = {};
    const auto before = descriptors.Counters();
    const auto submissionsBefore = recorder.Submissions();
    const std::size_t draws = benchmark ? 3072 : 256;
    std::uint64_t (*heapBegin)() = nullptr;
    std::uint64_t (*heapEnd)() = nullptr;
#ifndef _WIN32
    heapBegin = reinterpret_cast<std::uint64_t (*)()>(dlsym(RTLD_DEFAULT, "bo2_allocation_begin"));
    heapEnd = reinterpret_cast<std::uint64_t (*)()>(dlsym(RTLD_DEFAULT, "bo2_allocation_end"));
#endif
    if (heapBegin != nullptr && heapEnd != nullptr) heapBegin();
    const auto start = std::chrono::steady_clock::now();
    auto segment = start;
    double recordingNs = 0;
    std::uint64_t heapAllocations = 0;
    for (std::size_t i = 0; i < draws; ++i) {
        draw(i);
        if ((i + 1) % 64 == 0) {
            recordingNs += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - segment).count();
            if (heapBegin != nullptr && heapEnd != nullptr) heapAllocations += heapEnd();
            recorder.Sync();
            recorder.FlushDeferredReleases();
            if (heapBegin != nullptr && heapEnd != nullptr) heapBegin();
            segment = std::chrono::steady_clock::now();
        }
    }
    const auto elapsed = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
    if (heapBegin != nullptr && heapEnd != nullptr) heapAllocations += heapEnd();
    const auto measured = counts;
    const auto after = descriptors.Counters();
    std::printf("committer draws=%zu ns_per_draw=%.3f vkCreateBuffer=%llu vkBindBufferMemory=%llu vkAllocateMemory=%llu descriptor_calls=%llu descriptor_writes=%llu descriptors=%llu descriptor_allocations=%llu layout_hits=%llu layout_misses=%llu\n", draws, elapsed / draws, static_cast<unsigned long long>(measured.creates), static_cast<unsigned long long>(measured.binds), static_cast<unsigned long long>(measured.memory), static_cast<unsigned long long>(measured.updates), static_cast<unsigned long long>(measured.writes), static_cast<unsigned long long>(measured.descriptors), static_cast<unsigned long long>(measured.sets), static_cast<unsigned long long>(after.layoutHits - before.layoutHits), static_cast<unsigned long long>(after.layoutMisses - before.layoutMisses));
    std::printf("committer recording_ns_per_draw=%.3f\n", recordingNs / draws);
    std::printf("committer vkDestroyBuffer=%llu submits=%llu pool_refs=%ld\n", static_cast<unsigned long long>(measured.destroys), static_cast<unsigned long long>(recorder.Submissions() - submissionsBefore), static_cast<long>(context.bufferPool.use_count()));
    std::printf("committer heap_counted=%d heap_allocations=%llu heap_scope=recording\n", heapBegin != nullptr && heapEnd != nullptr, static_cast<unsigned long long>(heapAllocations));
    std::vector<std::byte> texels(64 * 64 * 4);
    ReadColorTarget(state.color, texels);
    Require(std::all_of(texels.begin(), texels.end(), [](std::byte value) { return value == std::byte{255}; }), "committer draws lost the final push data or color output");
    if (!benchmark) {
        fragment.bindings.back().binding = 0;
        bool refused = false;
        try {
            ShaderResources invalid(context, shaders, state.color, 1, 0, 0);
        } catch (const std::runtime_error& error) {
            refused = std::strstr(error.what(), "duplicate shader binding") != nullptr;
        }
        fragment.bindings.back().binding = 12;
        Require(refused, "a cached binding plan accepted a duplicate binding number");
        Require(measured.creates <= 64 && measured.binds <= 64, "varying descriptor ranges recreate and rebind pooled buffers per draw");
        Require(measured.memory <= 4, "warmed committer draws allocate device memory per draw");
        Require(after.layoutMisses == before.layoutMisses, "committer draws rebuild identical descriptor layouts");
        Require(after.layoutHits == before.layoutHits, "committer draws rebuild identical descriptor layout plans");
        RunDrawLayoutPlanTests(context);
    }
}

void RunDrawLayoutPlanTests(const AgcDriver::Graphics::Context& context) {
    using namespace AgcDriver::Graphics;
    DescriptorCache cache(context);
    std::array<DescriptorCache::LayoutBinding, 13> schema{};
    for (std::uint32_t i = 0; i < schema.size(); ++i) schema[i] = {{i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, i == 12 ? 4u : 1u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}, 0, 0};
    std::shared_ptr<const DescriptorCache::LayoutPlan> retained;
    std::thread creator([&] { retained = cache.PrepareLayouts(schema, false, false); });
    creator.join();
    const auto key = retained->keys[0];
    const auto layout = retained->layouts[0];
    Require(cache.PrepareLayouts(schema, false, false) == retained, "an unchanged descriptor schema lost its shared plan");
    auto changed = schema;
    changed[0].layout.binding = 32;
    Require(cache.PrepareLayouts(changed, false, false) != retained, "changed descriptor binding reused a stale layout plan");
    Require(retained->keys[0] == key && retained->layouts[0] == layout, "a retained layout plan changed after its creator thread exited");
    changed = schema;
    changed.back().layout.descriptorCount = 3;
    Require(cache.PrepareLayouts(changed, false, false)->keys[0] != key, "changed descriptor count reused a stale layout plan");
    changed = schema;
    changed[0].layout.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    Require(cache.PrepareLayouts(changed, false, false)->keys[0] != key, "changed descriptor stages reused a stale layout plan");
    std::array<DescriptorCache::LayoutBinding, 2> split{{{{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}, 0, 0}, {{1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}, 0, 1}}};
    const auto divided = cache.PrepareLayouts(split, true, false);
    Require(divided->split && divided->layouts[0] != VK_NULL_HANDLE && divided->layouts[1] != VK_NULL_HANDLE && divided->keys[0].size() == 4 && divided->keys[1].size() == 4, "split descriptor layout plans lost a stage");
    const auto empty = cache.PrepareLayouts({}, false, false);
    Require(cache.PrepareLayouts({}, false, false) == empty && empty->keys[0].empty(), "empty descriptor layout plans are not reusable");
    for (const std::size_t callers : {1u, 8u}) {
        const auto plan = cache.PrepareLayouts(schema, false, false);
        const auto before = cache.Counters();
        std::atomic<std::size_t> ready{0};
        std::atomic<bool> start{false};
        std::atomic<bool> failed{false};
        std::vector<std::thread> threads;
        constexpr std::size_t iterations = 10000;
        for (std::size_t i = 0; i < callers; ++i) threads.emplace_back([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (std::size_t call = 0; call < iterations; ++call) if (cache.PrepareLayouts(schema, false, false) != plan) failed.store(true, std::memory_order_relaxed);
        });
        while (ready.load(std::memory_order_acquire) != callers) std::this_thread::yield();
        const auto begin = std::chrono::steady_clock::now();
        start.store(true, std::memory_order_release);
        for (auto& thread : threads) thread.join();
        const auto ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - begin).count();
        const auto after = cache.Counters();
        Require(!failed.load(std::memory_order_relaxed) && before.layoutHits == after.layoutHits && before.layoutMisses == after.layoutMisses, "concurrent descriptor plan reuse rebuilt layouts");
        std::printf("layout_plan callers=%zu calls=%zu amortized_ns_per_call=%.3f\n", callers, callers * iterations, ns / (callers * iterations));
    }
}
