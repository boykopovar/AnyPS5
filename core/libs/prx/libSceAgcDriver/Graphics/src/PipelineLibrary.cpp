#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <thread>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>

namespace AgcDriver::Graphics {

namespace {

constexpr std::array<VkDynamicState, 15> dynamicStates{
    VK_DYNAMIC_STATE_VIEWPORT,
    VK_DYNAMIC_STATE_SCISSOR,
    VK_DYNAMIC_STATE_DEPTH_BIAS,
    VK_DYNAMIC_STATE_DEPTH_BOUNDS,
    VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
    VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
    VK_DYNAMIC_STATE_STENCIL_REFERENCE,
    VK_DYNAMIC_STATE_CULL_MODE_EXT,
    VK_DYNAMIC_STATE_FRONT_FACE_EXT,
    VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE_EXT,
    VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT,
    VK_DYNAMIC_STATE_DEPTH_COMPARE_OP_EXT,
    VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE_EXT,
    VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE_EXT,
    VK_DYNAMIC_STATE_STENCIL_OP_EXT,
};

using Key = std::vector<std::byte>;

struct DeviceLibraries {
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    PFN_vkDestroyPipeline destroyPipeline = nullptr;
    PFN_vkDestroyPipelineLayout destroyLayout = nullptr;
    PFN_vkDestroyShaderModule destroyModule = nullptr;
    std::vector<VkShaderModule> modules;
    std::map<Key, VkPipelineLayout> layouts;
    std::array<std::map<Key, VkPipeline>, 4> parts;
    std::array<std::set<Key>, 4> building;
    PipelineLibraryCounters counters;
};

struct LibraryStore {
    std::mutex mutex;
    std::map<VkDevice, DeviceLibraries> devices;
    std::condition_variable idle;
    std::condition_variable work;
    std::deque<std::pair<VkDevice, std::function<void()>>> jobs;
    std::map<VkDevice, std::size_t> pending;
    std::map<VkDevice, std::size_t> activeBuilds;
    std::thread worker;
    bool stopping = false;
};

std::atomic<unsigned> runningWorkers{0};

LibraryStore& Libraries() {
    static auto* store = new LibraryStore();
    return *store;
}

void runJobs(LibraryStore& store) {
    std::unique_lock lock(store.mutex);
    for (;;) {
        store.work.wait(lock, [&] { return !store.jobs.empty() || store.stopping; });
        if (store.stopping) break;
        auto [device, job] = std::move(store.jobs.front());
        store.jobs.pop_front();
        lock.unlock();
        job();
        lock.lock();
        if (--store.pending[device] == 0) store.idle.notify_all();
    }
    runningWorkers.fetch_sub(1, std::memory_order_acq_rel);
}

void enqueue(LibraryStore& store, VkDevice device, std::function<void()> job) {
    if (store.stopping) return;
    if (!store.worker.joinable()) {
        store.worker = Libc::StartHostThread(runJobs, std::ref(store));
        runningWorkers.fetch_add(1, std::memory_order_acq_rel);
    }
    auto& pending = store.pending[device];
    store.jobs.emplace_back(device, std::move(job));
    ++pending;
    store.work.notify_one();
}

Key Combined(const Key& part, const Key& context) {
    Key key;
    const auto append = [&](const Key& value) {
        const auto size = value.size();
        const auto bytes = std::as_bytes(std::span(&size, 1));
        key.insert(key.end(), bytes.begin(), bytes.end());
        key.insert(key.end(), value.begin(), value.end());
    };
    append(part);
    append(context);
    return key;
}

}

std::string_view PipelineLibraryPathName(PipelineLibraryPath path) {
    constexpr std::array<std::string_view, static_cast<std::size_t>(PipelineLibraryPath::Count)> names{
        "library",
        "unsupported",
        "rasterizer-discard",
        "executable-info",
        "tessellation-without-cache",
        "depth-bias-per-face",
        "rect-list",
        "line-primitives",
        "barycentric-patches",
        "alternate-alpha",
        "function-lds-buffer",
        "mesh-window",
        "interlock-epilog",
        "geometry-stage",
        "empty-identity",
    };
    const auto index = static_cast<std::size_t>(path);
    Require(index < names.size(), "unknown pipeline library path");
    return names[index];
}

void CountPipelineLibraryPath(VkDevice device, PipelineLibraryPath path) {
    const auto index = static_cast<std::size_t>(path);
    Require(index < static_cast<std::size_t>(PipelineLibraryPath::Count), "unknown pipeline library path");
    auto& store = Libraries();
    std::lock_guard lock(store.mutex);
    ++store.devices[device].counters.paths[index];
}

std::span<const VkDynamicState> PipelineLibraryDynamicStates() {
    return dynamicStates;
}

VkPipeline LinkPipelineFromLibraries(const Context& context, const VkGraphicsPipelineCreateInfo& info, const VkPipelineRenderingCreateInfoKHR& rendering, const VkPipelineLayoutCreateInfo& layout, const PipelineLibraryKeys& keys, PipelineLibraryShaderBytes shaderBytes, std::shared_ptr<OptimizedPipeline>* optimized, bool partsOnly, std::span<VkShaderModule> modules) {
    Require(info.renderPass == VK_NULL_HANDLE && info.pDynamicState != nullptr, "pipeline library parts need dynamic rendering and the library dynamic states");
    const bool split = (layout.flags & VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT) != 0;
    const auto librarySets = keys.preRasterizationSets | keys.fragmentSets;
    Require(!split || (layout.setLayoutCount >= 2u && layout.setLayoutCount < 32u && layout.pSetLayouts != nullptr && librarySets == (1u << layout.setLayoutCount) - 1u), "split pipeline library layout requires at least two descriptor set slots, each declared by a library");
    auto& store = Libraries();
    std::unique_lock lock(store.mutex);
    ++store.activeBuilds[context.device];
    struct ActiveBuild {
        LibraryStore& store;
        VkDevice device;
        std::unique_lock<std::mutex>& lock;
        ~ActiveBuild() {
            if (!lock.owns_lock()) lock.lock();
            if (--store.activeBuilds[device] == 0) store.idle.notify_all();
        }
    } activeBuild{store, context.device, lock};
    auto& device = store.devices[context.device];
    if (device.destroyPipeline == nullptr) {
        device.destroyPipeline = context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline");
        device.destroyLayout = context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout");
        device.destroyModule = context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule");
    }
    const auto layoutFor = [&](const Key& key, std::optional<std::uint32_t> mask) {
        auto found = device.layouts.find(key);
        if (found != device.layouts.end()) return found->second;
        auto info = layout;
        std::vector<VkDescriptorSetLayout> sets;
        if (mask.has_value()) {
            sets.assign(info.setLayoutCount, VK_NULL_HANDLE);
            for (std::uint32_t set = 0; set < info.setLayoutCount; ++set) {
                if ((*mask & (1u << set)) != 0u) sets[set] = layout.pSetLayouts[set];
            }
            info.pSetLayouts = sets.data();
        }
        VkPipelineLayout handle = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &info, nullptr, &handle), "vkCreatePipelineLayout library");
        return device.layouts.emplace(key, handle).first->second;
    };
    const auto fullLayout = layoutFor(keys.layout, std::nullopt);
    const std::array<VkPipelineLayout, 4> partLayouts{VK_NULL_HANDLE, split ? layoutFor(keys.preRasterizationLayout, keys.preRasterizationSets) : fullLayout, split ? layoutFor(keys.fragmentLayout, keys.fragmentSets) : fullLayout, VK_NULL_HANDLE};
    std::vector<VkPipelineShaderStageCreateInfo> preRasterization;
    const VkPipelineShaderStageCreateInfo* fragment = nullptr;
    bool mesh = false;
    for (std::uint32_t index = 0; index < info.stageCount; ++index) {
        const auto& stage = info.pStages[index];
        if (stage.stage == VK_SHADER_STAGE_FRAGMENT_BIT) fragment = &stage;
        else preRasterization.push_back(stage);
        mesh |= stage.stage == VK_SHADER_STAGE_MESH_BIT_EXT;
    }
    Require(fragment != nullptr && !preRasterization.empty(), "a pipeline built from libraries needs a fragment and a pre-rasterization stage");
    constexpr std::array<VkGraphicsPipelineLibraryFlagsEXT, 4> flags{
        VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT,
    };
    const std::array<const Key*, 4> partKeys{&keys.vertexInput, &keys.preRasterization, &keys.fragmentShader, &keys.fragmentOutput};
    const std::array<std::uint64_t, 4> partBytes{0, shaderBytes.preRasterization, shaderBytes.fragment, 0};
    const Key none;
    VkPipelineRenderingCreateInfoKHR shaderRendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    shaderRendering.viewMask = rendering.viewMask;
    shaderRendering.depthAttachmentFormat = keys.narrow ? VK_FORMAT_UNDEFINED : rendering.depthAttachmentFormat;
    shaderRendering.stencilAttachmentFormat = keys.narrow ? VK_FORMAT_UNDEFINED : rendering.stencilAttachmentFormat;
    const std::array<std::uint32_t, 3> attachments{shaderRendering.viewMask, static_cast<std::uint32_t>(shaderRendering.depthAttachmentFormat), static_cast<std::uint32_t>(shaderRendering.stencilAttachmentFormat)};
    const auto attachmentBytes = std::as_bytes(std::span(attachments));
    const Key attachmentKey(attachmentBytes.begin(), attachmentBytes.end());
    const auto preRasterizationContext = Combined(keys.preRasterizationLayout, attachmentKey);
    const auto fragmentContext = Combined(keys.fragmentLayout, attachmentKey);
    const std::array<const Key*, 4> contextKeys{&none, &preRasterizationContext, &fragmentContext, &keys.renderPass};
    VkPipelineDepthStencilStateCreateInfo dynamicDepth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    static const bool backgroundLinking = std::getenv("APS5_NO_PIPELINE_LTO") == nullptr;
    const bool optimize = backgroundLinking && context.pipelineLinkTimeOptimization;
    std::vector<VkDynamicState> nonRasterDynamicStates;
    std::optional<VkPipelineDynamicStateCreateInfo> nonRasterDynamic;
    std::vector<VkPipeline> libraries;
    for (std::size_t part = 0; part < flags.size(); ++part) {
        if (part == 0 && mesh) continue;
        auto key = Combined(*partKeys[part], *contextKeys[part]);
        key.push_back(static_cast<std::byte>(optimize));
        auto& cache = device.parts[part];
        auto& building = device.building[part];
        store.idle.wait(lock, [&] { return !building.contains(key); });
        if (const auto found = cache.find(key); found != cache.end()) {
            libraries.push_back(found->second);
            continue;
        }
        building.insert(key);
        struct PartBuild {
            std::set<Key>& building;
            const Key& key;
            std::unique_lock<std::mutex>& lock;
            std::condition_variable& idle;
            ~PartBuild() {
                if (!lock.owns_lock()) lock.lock();
                building.erase(key);
                idle.notify_all();
            }
        } partBuild{building, key, lock, store.idle};
        PerformanceTimer timing("Vulkan.GraphicsPipelineLibrary");
        VkGraphicsPipelineLibraryCreateInfoEXT library{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, flags[part] == VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT ? &rendering : &shaderRendering};
        library.flags = flags[part];
        VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &library};
        create.flags = optimize ? VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT : VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
        create.pDynamicState = info.pDynamicState;
        if (flags[part] != VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT) {
            if (!nonRasterDynamic) {
                nonRasterDynamic = *info.pDynamicState;
                const std::span states(info.pDynamicState->pDynamicStates, info.pDynamicState->dynamicStateCount);
                if (std::ranges::find(states, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE) != states.end()) {
                    nonRasterDynamicStates.assign(states.begin(), states.end());
                    std::erase(nonRasterDynamicStates, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE);
                    nonRasterDynamic->dynamicStateCount = static_cast<std::uint32_t>(nonRasterDynamicStates.size());
                    nonRasterDynamic->pDynamicStates = nonRasterDynamicStates.data();
                }
            }
            create.pDynamicState = &*nonRasterDynamic;
        }
        create.layout = partLayouts[part];
        switch (flags[part]) {
        case VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT:
            create.pVertexInputState = info.pVertexInputState;
            create.pInputAssemblyState = info.pInputAssemblyState;
            create.layout = VK_NULL_HANDLE;
            break;
        case VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT:
            create.stageCount = static_cast<std::uint32_t>(preRasterization.size());
            create.pStages = preRasterization.data();
            create.pViewportState = info.pViewportState;
            create.pRasterizationState = info.pRasterizationState;
            create.pTessellationState = info.pTessellationState;
            break;
        case VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT:
            create.stageCount = 1;
            create.pStages = fragment;
            create.pMultisampleState = keys.narrow && !keys.fragmentPerSample ? nullptr : info.pMultisampleState;
            create.pDepthStencilState = info.pDepthStencilState != nullptr ? info.pDepthStencilState : &dynamicDepth;
            break;
        default:
            create.pMultisampleState = info.pMultisampleState;
            create.pColorBlendState = info.pColorBlendState;
            create.layout = VK_NULL_HANDLE;
            break;
        }
        VkPipeline handle = VK_NULL_HANDLE;
        lock.unlock();
        const VkResult created = PipelineCompileMemory(context.compileMemory).Compile(partBytes[part], "vkCreateGraphicsPipelines library", [&] {
            auto pipelineCacheLock = context.LockPipelineCacheForUse();
            return context.Function<PFN_vkCreateGraphicsPipelines>("vkCreateGraphicsPipelines")(context.device, context.pipelineCache, 1, &create, nullptr, &handle);
        });
        lock.lock();
        Check(created, "vkCreateGraphicsPipelines library");
        cache.emplace(key, handle);
        if (optimize) {
            for (std::uint32_t stage = 0; stage < create.stageCount; ++stage) {
                for (auto& module : modules) {
                    if (module == VK_NULL_HANDLE || module != create.pStages[stage].module) continue;
                    device.modules.push_back(module);
                    module = VK_NULL_HANDLE;
                }
            }
        }
        ++device.counters.built[part];
        if (GuestMemory::GpuMutex().HeldByThisThread()) ++device.counters.builtLocked[part];
        libraries.push_back(handle);
    }
    if (partsOnly) return VK_NULL_HANDLE;
    PerformanceTimer timing("Vulkan.GraphicsPipelineLink");
    std::optional<std::pair<std::vector<VkSampleCountFlagBits>, VkSampleCountFlagBits>> sampleCounts;
    for (auto* next = static_cast<const VkBaseInStructure*>(rendering.pNext); next != nullptr; next = next->pNext) {
        if (next->sType != VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV) continue;
        const auto& counts = *reinterpret_cast<const VkAttachmentSampleCountInfoNV*>(next);
        std::vector<VkSampleCountFlagBits> colors;
        if (counts.colorAttachmentCount != 0) colors.assign(counts.pColorAttachmentSamples, counts.pColorAttachmentSamples + counts.colorAttachmentCount);
        sampleCounts.emplace(std::move(colors), counts.depthStencilAttachmentSamples);
    }
    const auto attachmentSamples = [](const std::pair<std::vector<VkSampleCountFlagBits>, VkSampleCountFlagBits>& counts) {
        return VkAttachmentSampleCountInfoNV{VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV, nullptr, static_cast<std::uint32_t>(counts.first.size()), counts.first.empty() ? nullptr : counts.first.data(), counts.second};
    };
    auto linkedSamples = sampleCounts ? attachmentSamples(*sampleCounts) : VkAttachmentSampleCountInfoNV{};
    VkPipelineLibraryCreateInfoKHR linked{VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR};
    linked.libraryCount = static_cast<std::uint32_t>(libraries.size());
    linked.pLibraries = libraries.data();
    VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &linked};
    if (sampleCounts) {
        linkedSamples.pNext = create.pNext;
        create.pNext = &linkedSamples;
    }
    create.layout = info.layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    lock.unlock();
    Check(PipelineCompileMemory(context.compileMemory).Compile(0, "vkCreateGraphicsPipelines link", [&] {
        auto pipelineCacheLock = context.LockPipelineCacheForUse();
        return context.Function<PFN_vkCreateGraphicsPipelines>("vkCreateGraphicsPipelines")(context.device, context.pipelineCache, 1, &create, nullptr, &pipeline);
    }), "vkCreateGraphicsPipelines link");
    lock.lock();
    ++device.counters.linked;
    if (GuestMemory::GpuMutex().HeldByThisThread()) ++device.counters.linkedLocked;
    if (optimize && optimized != nullptr) {
        auto slot = std::make_shared<OptimizedPipeline>();
        slot->device = context.device;
        slot->destroy = device.destroyPipeline;
        *optimized = slot;
        const auto createPipelines = context.Function<PFN_vkCreateGraphicsPipelines>("vkCreateGraphicsPipelines");
        const auto cache = context.pipelineCache;
        const auto cacheSynchronization = context.pipelineCacheSynchronization;
        const auto libraryLayout = fullLayout;
        const auto relinkBytes = shaderBytes.preRasterization + shaderBytes.fragment;
        std::function<void()> relink = [slot, createPipelines, cache, cacheSynchronization, libraryLayout, libraries, sampleCounts, attachmentSamples, relinkBytes, compileMemory = context.compileMemory, &store, devicePointer = &device, deviceAlive = device.alive] {
            if (slot->released.load() || !deviceAlive->load(std::memory_order_acquire)) return;
            const CompileMemory::Background admission(PipelineCompileMemory(compileMemory), relinkBytes, slot->stop.get_token());
            if (!admission.Admitted() || slot->released.load()) return;
            auto linkedSamples = sampleCounts ? attachmentSamples(*sampleCounts) : VkAttachmentSampleCountInfoNV{};
            VkPipelineLibraryCreateInfoKHR linked{VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR};
            linked.libraryCount = static_cast<std::uint32_t>(libraries.size());
            linked.pLibraries = libraries.data();
            VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &linked};
            if (sampleCounts) {
                linkedSamples.pNext = create.pNext;
                create.pNext = &linkedSamples;
            }
            create.flags = VK_PIPELINE_CREATE_LINK_TIME_OPTIMIZATION_BIT_EXT;
            create.layout = libraryLayout;
            VkPipeline result = VK_NULL_HANDLE;
            const auto pipelineCreationResult = [&] {
                auto pipelineCacheLock = cacheSynchronization != nullptr ? cacheSynchronization->LockForPipelineUse() : PipelineCacheSynchronization::PipelineUseLock{};
                return createPipelines(slot->device, cache, 1, &create, nullptr, &result);
            }();
            if (pipelineCreationResult != VK_SUCCESS) return;
            slot->handle.store(result);
            if (slot->released.load()) {
                if (const auto handle = slot->handle.exchange(VK_NULL_HANDLE)) slot->destroy(slot->device, handle, nullptr);
            }
            std::lock_guard lock(store.mutex);
            ++devicePointer->counters.optimized;
        };
        if (PipelineJournalReplaying()) {
            slot->relink = std::move(relink);
            slot->deferred.store(true, std::memory_order_release);
        } else {
            enqueue(store, context.device, std::move(relink));
        }
    }
    return pipeline;
}

void OptimizedPipeline::Release() noexcept {
    released.store(true);
    stop.request_stop();
    if (const auto pipeline = handle.exchange(VK_NULL_HANDLE)) destroy(device, pipeline, nullptr);
}

void OptimizedPipeline::Schedule() {
    if (!deferred.load(std::memory_order_acquire)) return;
    auto& store = Libraries();
    std::lock_guard lock(store.mutex);
    if (!deferred.exchange(false, std::memory_order_acq_rel)) return;
    if (relink && !released.load()) enqueue(store, device, std::move(relink));
    relink = nullptr;
}

void WaitForOptimizedPipelines(VkDevice device) {
    auto& store = Libraries();
    std::unique_lock lock(store.mutex);
    store.idle.wait(lock, [&] { return store.pending[device] == 0; });
}

void ClearPipelineLibraries(VkDevice device) {
    auto& store = Libraries();
    std::unique_lock lock(store.mutex);
    store.idle.wait(lock, [&] { return store.pending[device] == 0 && store.activeBuilds[device] == 0; });
    const auto found = store.devices.find(device);
    if (found == store.devices.end()) return;
    auto& libraries = found->second;
    libraries.alive->store(false, std::memory_order_release);
    for (auto& part : libraries.parts) {
        for (const auto& [key, handle] : part) libraries.destroyPipeline(device, handle, nullptr);
    }
    for (const auto& [key, handle] : libraries.layouts) libraries.destroyLayout(device, handle, nullptr);
    for (const auto module : libraries.modules) libraries.destroyModule(device, module, nullptr);
    store.devices.erase(found);
}

void StopPipelineLibraryWorker() {
    auto& store = Libraries();
    std::thread worker;
    {
        std::lock_guard lock(store.mutex);
        store.stopping = true;
        for (const auto& [device, job] : store.jobs) --store.pending[device];
        store.jobs.clear();
        worker = std::move(store.worker);
    }
    store.idle.notify_all();
    store.work.notify_all();
    if (!worker.joinable()) return;
    if (worker.get_id() == std::this_thread::get_id()) worker.detach();
    else worker.join();
}

unsigned PipelineLibraryWorkers() {
    return runningWorkers.load(std::memory_order_acquire);
}

PipelineLibraryCounters PipelineLibraryCountersOf(VkDevice device) {
    auto& store = Libraries();
    std::lock_guard lock(store.mutex);
    const auto found = store.devices.find(device);
    return found == store.devices.end() ? PipelineLibraryCounters{} : found->second.counters;
}

std::array<std::uint64_t, 5> GraphicsPipelineLibraryLockedTotals() {
    auto& store = Libraries();
    std::lock_guard lock(store.mutex);
    std::array<std::uint64_t, 5> totals{};
    for (const auto& entry : store.devices) {
        for (std::size_t part = 0; part < 4; ++part) totals[part] += entry.second.counters.builtLocked[part];
        totals[4] += entry.second.counters.linkedLocked;
    }
    return totals;
}

}
