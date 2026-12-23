#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineSpecialization.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint32_t Lanes = 64;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t HeapBytes = 16 * BlockBytes;
constexpr std::size_t ElementBytes = BlockBytes;
constexpr std::size_t CounterBytes = 4096;
constexpr std::size_t SweptBytes = 4u << 20u;
constexpr std::uint32_t Untouched = 0x5a5a5a5au;

alignas(256) constexpr std::array<std::uint32_t, 5> StoreCode{0x34020082u, 0x4a040087u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> AtomicAddCode{0x34020082u, 0x7e040281u, 0xe0c81000u, 0x80000201u, 0xbf810000u};

void Check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("integrated in place: " + what);
}

class Region {
public:
    explicit Region(std::size_t bytes) : bytes(bytes), arena(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (arena) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (arena) {
            void* raw = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Check(raw != MAP_FAILED, "cannot map the guest region");
            const auto begin = reinterpret_cast<std::uintptr_t>(raw);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(raw, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Check(data != nullptr, "cannot allocate the guest region");
        Fill(Untouched);
        GuestAllocations::Mutation().Add(data, bytes, true, true, true);
    }
    ~Region() {
        GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        if (arena) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
#else
        if (arena) {
            munmap(data, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        } else {
            std::free(data);
        }
#endif
    }
    Region(const Region&) = delete;
    Region& operator=(const Region&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::uint32_t Word(std::size_t offset) const { return std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(data + offset)).load(std::memory_order_acquire); }
    void Fill(std::uint32_t value) const {
        auto* words = reinterpret_cast<std::uint32_t*>(data);
        std::fill(words, words + bytes / 4u, value);
    }
    std::size_t bytes;

private:
    bool arena;
    std::uint8_t* data = nullptr;
};

const char* NoEnvironment(const char*) {
    return nullptr;
}

const char* NoIntegratedInPlace(const char* name) {
    return std::strcmp(name, "APS5_NO_INTEGRATED_IN_PLACE") == 0 ? "1" : nullptr;
}

const char* NoDrawInputsInPlace(const char* name) {
    return std::strcmp(name, "APS5_NO_DRAW_INPUTS_IN_PLACE") == 0 ? "1" : nullptr;
}

const char* WrittenShadow(const char* name) {
    return std::strcmp(name, "APS5_WRITTEN_SHADOW_MAX_KIB") == 0 ? "2048" : nullptr;
}

enum class Gpu { Integrated, Discrete };

struct Rig {
    Rig(const Context& base, Gpu gpu, EnvironmentLookup environment = NoEnvironment) : context(base) {
        MemoryDevice device;
        device.driver = VK_DRIVER_ID_AMD_PROPRIETARY;
        device.type = gpu == Gpu::Integrated ? VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU : VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        device.windows = true;
        device.hostPointerImport = true;
        device.memory = base.memory;
        context.memoryPolicy = ChooseMemoryPolicy(device, environment);
        context.memoryPolicy.readTrapsOverHostPointerImports = base.memoryPolicy.readTrapsOverHostPointerImports;
        recorder = std::make_unique<Recorder>(context);
        recorder->Activate();
        context.recorder = recorder.get();
    }
    ~Rig() {
        recorder->Sync();
    }
    Context context;
    std::unique_ptr<Recorder> recorder;
};

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint64_t address, std::size_t bytes) {
    std::vector<std::uint32_t> userData(8, 0u);
    userData[0] = static_cast<std::uint32_t>(address);
    userData[1] = static_cast<std::uint32_t>((address >> 32u) & 0xffffu);
    userData[2] = static_cast<std::uint32_t>(bytes);
    userData[3] = 0x31016facu;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Barrier(const Context& context, VkCommandBuffer commands) {
    const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

class Pipeline {
public:
    Pipeline(const Context& context, const ShaderRecompiler::RecompileResult& program, VkDescriptorSetLayout setLayout) : context(context) {
        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, ComputePushConstantBytes};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &setLayout;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &push;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &layout) == VK_SUCCESS, "vkCreatePipelineLayout failed");
        VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        moduleInfo.codeSize = program.spirv.size() * sizeof(std::uint32_t);
        moduleInfo.pCode = program.spirv.data();
        Check(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule")(context.device, &moduleInfo, nullptr, &module) == VK_SUCCESS, "vkCreateShaderModule failed");
        const PipelineSpecialization specialization(program, context.atomicLockTable);
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", specialization.Info()};
        info.layout = layout;
        Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline) == VK_SUCCESS, "vkCreateComputePipelines failed");
    }
    ~Pipeline() {
        context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
    }
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;
    const Context& context;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

struct Binding {
    bool inPlace = false;
    bool staged = false;
    std::size_t copied = 0;
};

Binding Observe(const ShaderResources& resources, std::uint64_t address, std::size_t bytes) {
    Binding binding;
    for (const auto& [begin, end] : resources.InPlaceReads()) binding.inPlace = binding.inPlace || (begin <= address && end >= address + bytes);
    binding.staged = resources.HasStagedCopies();
    binding.copied = resources.CopiedBytes();
    return binding;
}

void Run(Rig& rig, ShaderResources& resources, const CompiledShader& compute) {
    const Pipeline pipeline(rig.context, *compute.program, resources.Layout());
    const std::span<const CompiledShader> shaders(&compute, 1);
    auto push = AssemblePushConstants(shaders);
    resources.PatchPushConstants(push);
    const auto commands = rig.recorder->Commands();
    Barrier(rig.context, commands);
    rig.context.BindComputePipeline(commands, pipeline.pipeline);
    resources.Bind(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.layout);
    rig.context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, pipeline.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, ComputePushConstantBytes, push.data());
    rig.context.Function<PFN_vkCmdDispatch>("vkCmdDispatch")(commands, 1, 1, 1);
    Barrier(rig.context, commands);
    resources.MarkGpuWrites(*rig.recorder);
    rig.recorder->Sync();
    resources.WriteBackBuffers();
}

Binding Dispatch(Rig& rig, AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint64_t address, std::size_t bytes) {
    const auto program = Compile(device, code, address, bytes);
    const CompiledShader compute{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    ShaderResources resources(rig.context, compute);
    const auto binding = Observe(resources, address, bytes);
    Run(rig, resources, compute);
    return binding;
}

void CheckStored(const Region& region, std::size_t offset, const std::string& what) {
    for (std::size_t at = 0; at < region.bytes; at += 4) {
        const bool written = at >= offset && at < offset + Lanes * 4u;
        const auto expected = written ? static_cast<std::uint32_t>((at - offset) / 4u) + 7u : Untouched;
        const auto value = region.Word(at);
        Check(value == expected, what + ": the word at " + std::to_string(at) + " is " + std::to_string(value) + ", expected " + std::to_string(expected));
    }
}

void CheckCounted(const Region& region, std::uint32_t expected, const std::string& what) {
    for (std::size_t at = 0; at < region.bytes; at += 4) {
        const auto want = at < Lanes * 4u ? Untouched + expected : Untouched;
        const auto value = region.Word(at);
        Check(value == want, what + ": the counter at " + std::to_string(at) + " is " + std::to_string(value) + ", expected " + std::to_string(want));
    }
}

void CheckInPlace(const Binding& binding, const std::string& what) {
    Check(binding.inPlace, what + " was not bound in place");
    Check(!binding.staged && binding.copied == 0, what + " recorded a staging copy or a host copy");
}

void WrittenAndAtomic(AgcDriver::VulkanDevice& device, const Context& base) {
    for (const auto gpu : {Gpu::Integrated, Gpu::Discrete}) {
        const bool integrated = gpu == Gpu::Integrated;
        const std::string name = integrated ? "integrated" : "discrete";
        Rig rig(base, gpu);
        Region written(ElementBytes);
        Region counter(CounterBytes);
        const auto stored = Dispatch(rig, device, StoreCode, written.Address(), written.bytes);
        CheckStored(written, 0, name + " written element");
        const auto first = Dispatch(rig, device, AtomicAddCode, counter.Address(), counter.bytes);
        const auto second = Dispatch(rig, device, AtomicAddCode, counter.Address(), counter.bytes);
        CheckCounted(counter, 2, name + " atomic element");
        if (integrated) {
            CheckInPlace(stored, "a written element on an integrated GPU");
            CheckInPlace(first, "an atomic element on an integrated GPU");
            CheckInPlace(second, "a reused atomic element on an integrated GPU");
        } else {
            Check(stored.staged && first.staged && second.staged, "a written or atomic element was not staged on a discrete GPU");
        }
    }
}

void Misaligned(AgcDriver::VulkanDevice& device, const Context& base) {
    if (base.limits.minStorageBufferOffsetAlignment <= 4) {
        std::puts("integrated in place: every 4-byte offset is bindable on this device: misaligned elements not tested");
        return;
    }
    Rig rig(base, Gpu::Integrated);
    Region region(ElementBytes);
    const auto binding = Dispatch(rig, device, StoreCode, region.Address() + 4, ElementBytes - 4);
    CheckStored(region, 4, "misaligned element");
    Check(!binding.inPlace && binding.staged, "a misaligned element did not keep its staging shadow on an integrated GPU");
}

void RefusedImport(AgcDriver::VulkanDevice& device, const Context& base) {
    struct RestoreBudget {
        ~RestoreBudget() { SetHostImportBudget(0); }
    } restore;
    Rig rig(base, Gpu::Integrated);
    Region written(ElementBytes);
    Region counter(CounterBytes);
    SetHostImportBudget(CounterBytes / 2);
    const auto stored = Dispatch(rig, device, StoreCode, written.Address(), written.bytes);
    const auto counted = Dispatch(rig, device, AtomicAddCode, counter.Address(), counter.bytes);
    CheckStored(written, 0, "written element with a refused import");
    CheckCounted(counter, 1, "atomic element with a refused import");
    Check(!stored.inPlace && !stored.staged && stored.copied >= written.bytes, "a written element with a refused import did not take the host copy");
    Check(!counted.inPlace && !counted.staged && counted.copied >= counter.bytes, "an atomic element with a refused import did not take the host copy");
}

void ImportChangedBetweenStages(AgcDriver::VulkanDevice& device, const Context& base) {
    struct RestoreBudget {
        ~RestoreBudget() { SetHostImportBudget(0); }
    } restore;
    for (const std::size_t offset : {std::size_t{0}, std::size_t{4}}) {
        if (offset != 0 && offset % base.limits.minStorageBufferOffsetAlignment == 0) continue;
        for (const bool importedBefore : {true, false}) {
            SetHostImportBudget(0);
            Rig rig(base, Gpu::Integrated);
            Region region(ElementBytes);
            const auto address = region.Address() + offset;
            const auto bytes = region.bytes - offset;
            if (importedBefore) Check(HostImportFor(rig.context, region.Address(), region.bytes) != nullptr, "cannot import the guest region");
            const auto program = Compile(device, StoreCode, address, bytes);
            const CompiledShader compute{ShaderRecompiler::ShaderStage::Compute, &program, 0};
            ShaderResources resources(rig.context, compute, {}, true);
            if (importedBefore) {
                ClearHostImports(rig.context.device);
                SetHostImportBudget(CounterBytes / 2);
            }
            resources.Complete();
            const auto binding = Observe(resources, address, bytes);
            Run(rig, resources, compute);
            const auto what = std::string(offset == 0 ? "aligned" : "misaligned") + (importedBefore ? " element whose import went between the upload stages" : " element imported between the upload stages");
            CheckStored(region, offset, what);
            if (importedBefore) Check(!binding.inPlace && !binding.staged && binding.copied >= bytes, what + " did not take the host copy");
            else if (offset == 0) CheckInPlace(binding, what);
            else Check(!binding.inPlace && binding.staged, what + " did not keep its staging shadow");
        }
    }
}

struct FilledElement {
    Binding binding;
    bool heapInPlace = false;
    std::size_t bindings = 0;
};

FilledElement Fill(Rig& rig, GuestBufferMemory& memory, std::uint64_t element, std::size_t bytes, std::uint32_t value, bool addressable) {
    memory.Upload(addressable);
    FilledElement result;
    for (const auto& [begin, end] : memory.InPlaceReads()) {
        result.binding.inPlace = result.binding.inPlace || (begin <= element && end >= element + bytes);
        if (begin < element + bytes && element < end) ++result.bindings;
    }
    result.binding.staged = memory.HasStagedCopies();
    result.binding.copied = memory.CopiedBytes();
    std::uint32_t adjustment = 0;
    const auto view = memory.Descriptor(element, bytes, adjustment);
    Check(adjustment == 0, "an aligned element was bound with an adjustment");
    const auto commands = rig.recorder->Commands();
    Barrier(rig.context, commands);
    rig.context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, view.buffer, view.offset, bytes, value);
    Barrier(rig.context, commands);
    memory.RecordCopyBacks(*rig.recorder);
    memory.MarkDirectWrites(*rig.recorder);
    rig.recorder->Sync();
    memory.WriteBack();
    return result;
}

void CheckFilled(const Region& region, std::size_t offset, std::size_t bytes, std::uint32_t value, const std::string& what) {
    for (std::size_t at = 0; at < region.bytes; at += 4) {
        const auto want = at >= offset && at < offset + bytes ? value : Untouched;
        const auto got = region.Word(at);
        Check(got == want, what + ": the word at " + std::to_string(at) + " is " + std::to_string(got) + ", expected " + std::to_string(want));
    }
}

void Swept(const Context& base) {
    const struct {
        Gpu gpu;
        EnvironmentLookup environment;
        bool inPlace;
        const char* name;
    } cases[]{
        {Gpu::Integrated, NoEnvironment, true, "swept element on an integrated GPU"},
        {Gpu::Integrated, NoIntegratedInPlace, false, "swept element with APS5_NO_INTEGRATED_IN_PLACE"},
        {Gpu::Discrete, NoEnvironment, false, "swept element on a discrete GPU"},
    };
    for (const auto& item : cases) {
        Rig rig(base, item.gpu, item.environment);
        Region region(SweptBytes);
        GuestBufferMemory memory(rig.context);
        memory.AllowDeviceStaging();
        memory.AddWritable(region.Address(), region.bytes, false, true);
        const auto result = Fill(rig, memory, region.Address(), region.bytes, 0x11223344u, false);
        CheckFilled(region, 0, region.bytes, 0x11223344u, item.name);
        if (item.inPlace) CheckInPlace(result.binding, item.name);
        else Check(result.binding.staged, std::string(item.name) + " was not staged");
    }
}

void HeapElement(const Context& base) {
    for (const auto gpu : {Gpu::Integrated, Gpu::Discrete}) {
        const bool integrated = gpu == Gpu::Integrated;
        const std::string name = integrated ? "heap element on an integrated GPU" : "heap element on a discrete GPU";
        Rig rig(base, gpu);
        Region heap(HeapBytes);
        const auto element = heap.Address() + BlockBytes;
        GuestBufferMemory memory(rig.context);
        memory.AcquireRegistered();
        memory.AllowDeviceStaging();
        memory.AddWritable(element, ElementBytes);
        const auto result = Fill(rig, memory, element, ElementBytes, 0x55667788u, true);
        CheckFilled(heap, BlockBytes, ElementBytes, 0x55667788u, name);
        if (integrated) {
            CheckInPlace(result.binding, name);
            Check(result.bindings == 1, name + " got an overlay of its own");
        } else {
            Check(result.binding.staged, name + " got no overlay");
        }
    }
}

void Overrides(AgcDriver::VulkanDevice& device, const Context& base) {
    for (const auto environment : {NoIntegratedInPlace, WrittenShadow}) {
        Rig rig(base, Gpu::Integrated, environment);
        Region region(ElementBytes);
        const auto binding = Dispatch(rig, device, StoreCode, region.Address(), region.bytes);
        CheckStored(region, 0, "written element under an override");
        Check(!binding.inPlace && binding.staged, std::string(environment == WrittenShadow ? "APS5_WRITTEN_SHADOW_MAX_KIB" : "APS5_NO_INTEGRATED_IN_PLACE") + " did not stage a written element on an integrated GPU");
    }
}

bool DrawInputs(const Context& base) {
    if (!AgcDriver::GuestMemory::WriteWatched()) {
        std::puts("integrated in place: guest memory is not write-watched: draw inputs not tested");
        return false;
    }
    const struct {
        Gpu gpu;
        EnvironmentLookup environment;
        bool bound;
        bool mirrored;
        const char* name;
    } cases[]{
        {Gpu::Integrated, NoEnvironment, true, false, "integrated GPU"},
        {Gpu::Integrated, NoIntegratedInPlace, true, true, "integrated GPU with APS5_NO_INTEGRATED_IN_PLACE"},
        {Gpu::Integrated, NoDrawInputsInPlace, false, true, "integrated GPU with APS5_NO_DRAW_INPUTS_IN_PLACE"},
        {Gpu::Discrete, NoEnvironment, false, true, "discrete GPU"},
    };
    constexpr std::size_t held = 4096;
    for (const auto& item : cases) {
        Rig rig(base, item.gpu, item.environment);
        Region imported(BlockBytes);
        Region region(BlockBytes);
        const auto address = region.Address();
        Check((InPlaceDrawInput(rig.context, imported.Address(), held, 4) != nullptr) == item.bound, std::string("a draw input on a ") + item.name + (item.bound ? " was not bound in place" : " was bound in place"));
        const auto first = CopyDrawInput(rig.context, rig.recorder.get(), address, held, 4, Recorder::SnapshotUse::Vertex);
        Check(!first.reused && first.generation != 0, std::string("the first copy of a draw input on a ") + item.name + " was not a tracked copy");
        KeepDrawInput(rig.recorder.get(), address, first, Recorder::SnapshotUse::Vertex, 0);
        const auto again = CopyDrawInput(rig.context, rig.recorder.get(), address, held, 4, Recorder::SnapshotUse::Vertex);
        Check(again.reused && again.buffer != nullptr, std::string("a draw input on a ") + item.name + " was not reused");
        const bool mirrors = item.mirrored && Recorder::DrawInputMirrors() && rig.context.HostMemoryType(~0u);
        Check(again.buffer->Mapped() != mirrors, std::string("a reused draw input on a ") + item.name + (mirrors ? " got no device-local mirror" : " was mirrored"));
        if (!mirrors) Check(std::memcmp(again.buffer->Bytes().data(), reinterpret_cast<const void*>(address), held) == 0, std::string("a reused draw input on a ") + item.name + " lost its bytes");
    }
    return true;
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        {
            const auto base = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            if (base.hostImportAlignment == 0) {
                std::puts("skipped, host imports are unavailable: integrated in-place binding not tested");
                return VulkanTestSkipped;
            }
            WrittenAndAtomic(*device, base);
            std::puts("integrated in place: written and atomic elements bound in place on an integrated GPU and were staged on a discrete one");
            Swept(base);
            std::puts("integrated in place: a swept element bound in place on an integrated GPU");
            HeapElement(base);
            std::puts("integrated in place: a written element inside a heap got no overlay on an integrated GPU");
            Misaligned(*device, base);
            RefusedImport(*device, base);
            std::puts("integrated in place: refused imports took the host copy");
            ImportChangedBetweenStages(*device, base);
            std::puts("integrated in place: imports that changed between the upload stages kept the guest bytes right");
            Overrides(*device, base);
            std::puts("integrated in place: the overrides staged a written element");
            if (DrawInputs(base)) std::puts("integrated in place: draw inputs were not mirrored on an integrated GPU");
        }
        device.reset();
        std::puts("integrated in place tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
