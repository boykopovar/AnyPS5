#include "prx/libSceAgcDriver/Execution/include/Float32Exp2Probe.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineSpecialization.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <exception>
#include <vector>

namespace AgcDriver {
namespace {

constexpr std::uint32_t Threads = 256;
constexpr std::uint32_t InputStride = 4;
constexpr std::uint32_t OutputStride = 16;
constexpr std::uint32_t Count = 254;

alignas(256) constexpr std::array<std::uint32_t, 9> Code{
    0x34020084u, 0x34040086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0x7e144b04u, 0xe0781000u, 0x80010a02u, 0xbf810000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

struct ProbeSubmission {
    const Graphics::Context& context;
    PFN_vkDestroyShaderModule destroyModule = context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule");
    PFN_vkDestroyPipelineLayout destroyLayout = context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout");
    PFN_vkDestroyPipeline destroyPipeline = context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline");
    PFN_vkDestroyCommandPool destroyPool = context.Function<PFN_vkDestroyCommandPool>("vkDestroyCommandPool");
    PFN_vkDestroyFence destroyFence = context.Function<PFN_vkDestroyFence>("vkDestroyFence");
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;

    ~ProbeSubmission() {
        if (fence) destroyFence(context.device, fence, nullptr);
        if (pool) destroyPool(context.device, pool, nullptr);
        if (pipeline) destroyPipeline(context.device, pipeline, nullptr);
        if (layout) destroyLayout(context.device, layout, nullptr);
        if (module) destroyModule(context.device, module, nullptr);
    }
};

Graphics::Context WithProbeBufferPool(Graphics::Context context) {
    context.bufferPool = std::make_shared<Graphics::BufferPool>(context);
    return context;
}

struct ProbeResources {
    Graphics::Context context;
    Graphics::Buffer source;
    Graphics::Buffer destination;
    Graphics::DescriptorCache descriptors;
    std::vector<std::unique_ptr<Graphics::Buffer>> inlineBuffers;
    ProbeSubmission submission;

    ProbeResources(Graphics::Context probeContext, std::size_t inputBytes, std::size_t outputBytes)
        : context(WithProbeBufferPool(std::move(probeContext))),
          source(context, inputBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
          destination(context, outputBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
          descriptors(context),
          submission{context} {
        context.descriptorCache = &descriptors;
    }
};

bool DispatchProbe(VulkanDevice& device, Graphics::Context probeContext, const ShaderRecompiler::RecompileResult& shader, const std::array<std::uint32_t, 4>& input, const std::array<std::uint32_t, 4>& output, std::span<const std::byte> inputBytes, std::span<std::byte> outputBytes, std::uint64_t timeoutNanos) {
    using Graphics::Check;
    using Graphics::Require;
    using ShaderRecompiler::DescriptorRole;
    Require(shader.workgroupMemoryDwords == 0 && shader.scratchPoolSlotDwords == 0 && shader.splitStateLanes == 0, "f32 exp2 probe requires extra descriptor sets");
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
    if (!GuestMemory::GpuMutex().HeldByThisThread()) gpuLock.lock();
    auto resources = std::make_unique<ProbeResources>(std::move(probeContext), inputBytes.size(), outputBytes.size());
    const auto& context = resources->context;
    auto& source = resources->source;
    auto& destination = resources->destination;
    auto& descriptors = resources->descriptors;
    auto& inlineBuffers = resources->inlineBuffers;
    auto& submission = resources->submission;
    std::memcpy(source.Bytes().data(), inputBytes.data(), inputBytes.size());
    std::memcpy(destination.Bytes().data(), outputBytes.data(), outputBytes.size());

    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto layouts = Graphics::DescribeSetLayouts(context, shaders);
    const auto setLayout = layouts.layouts.main;
    std::vector<std::vector<VkDescriptorBufferInfo>> infos;
    std::vector<VkWriteDescriptorSet> writes;
    std::uint32_t descriptorCount = 0;
    for (const auto& binding : shader.bindings) {
        Require(binding.descriptorSet == ShaderRecompiler::RuntimeAbi::DescriptorSet && binding.count != 0, "invalid f32 exp2 probe descriptor set");
        auto& buffers = infos.emplace_back();
        if (binding.role == DescriptorRole::GuestBuffers) {
            Require(binding.guestDescriptor.size() == static_cast<std::size_t>(binding.count) * input.size(), "invalid f32 exp2 probe buffer array");
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto words = std::span(binding.guestDescriptor).subspan(element * input.size(), input.size());
                const bool isInput = std::ranges::equal(words.first(3), std::span(input).first(3));
                Require(isInput || std::ranges::equal(words.first(3), std::span(output).first(3)), "unknown f32 exp2 probe buffer");
                const auto& buffer = isInput ? source : destination;
                buffers.push_back({buffer.Handle(), 0, buffer.Size()});
            }
        } else {
            Require((binding.role == DescriptorRole::ShaderData || binding.role == DescriptorRole::FlattenedSrt) && binding.count == 1 && !binding.guestDescriptor.empty(), "unexpected f32 exp2 probe binding");
            const auto bytes = std::as_bytes(std::span(binding.guestDescriptor));
            const auto& buffer = inlineBuffers.emplace_back(std::make_unique<Graphics::Buffer>(context, bytes.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
            std::memcpy(buffer->Bytes().data(), bytes.data(), bytes.size());
            buffers.push_back({buffer->Handle(), 0, buffer->Size()});
        }
        writes.push_back({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, binding.binding, 0, binding.count, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, buffers.data(), nullptr});
        descriptorCount += binding.count;
    }
    const std::array<VkDescriptorPoolSize, 1> sizes{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, descriptorCount}}};
    const auto set = descriptors.Allocate(setLayout, sizes, layouts.mainKey.size() % 4u == 1u).set;
    for (auto& write : writes) write.dstSet = set;
    context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

    submission.module = Graphics::CreateShaderModule(context, shader.spirv.data(), shader.spirv.size() * sizeof(std::uint32_t), "vkCreateShaderModule exp2 probe");
    const auto pushStages = Graphics::PushConstantStages(shaders);
    const VkPushConstantRange push{pushStages, 0, Graphics::ComputePushConstantBytes};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout;
    layoutInfo.pushConstantRangeCount = pushStages != 0 ? 1 : 0;
    layoutInfo.pPushConstantRanges = &push;
    Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &submission.layout), "vkCreatePipelineLayout exp2 probe");
    const Graphics::PipelineSpecialization specialization(shader, 0);
    const VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT subgroup{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT, nullptr, device.computeSubgroupSize(shader)};
    VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipelineInfo.flags = device.computePipelineFlags();
    pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, subgroup.requiredSubgroupSize != 0 ? &subgroup : nullptr, device.computeStageFlags(shader), VK_SHADER_STAGE_COMPUTE_BIT, submission.module, "main", specialization.Info()};
    pipelineInfo.layout = submission.layout;
    Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &submission.pipeline), "vkCreateComputePipelines exp2 probe");

    const VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, context.queueFamily};
    Check(context.Function<PFN_vkCreateCommandPool>("vkCreateCommandPool")(context.device, &poolInfo, nullptr, &submission.pool), "vkCreateCommandPool exp2 probe");
    const VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, submission.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer commands = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocation, &commands), "vkAllocateCommandBuffers exp2 probe");
    const VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    Check(context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &fenceInfo, nullptr, &submission.fence), "vkCreateFence exp2 probe");
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    Check(context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands, &begin), "vkBeginCommandBuffer exp2 probe");
    context.BindComputePipeline(commands, submission.pipeline);
    context.Function<PFN_vkCmdBindDescriptorSets>("vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, submission.layout, 0, 1, &set, 0, nullptr);
    if (pushStages != 0) {
        const auto bytes = Graphics::AssemblePushConstants(shaders);
        context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, submission.layout, pushStages, 0, push.size, bytes.data());
    }
    context.Function<PFN_vkCmdDispatch>("vkCmdDispatch")(commands, 1, 1, 1);
    const VkMemoryBarrier toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
    Check(context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands), "vkEndCommandBuffer exp2 probe");
    const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &commands, 0, nullptr};
    Check(context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.queue, 1, &submit, submission.fence), "vkQueueSubmit exp2 probe");
    if (!WaitForFloat32Exp2Probe(context, submission.fence, timeoutNanos)) {
        // The GPU may still run the probe and write its buffers, and waiting for the queue can hang, so everything the submission uses is leaked on purpose.
        static_cast<void>(resources.release());
        return false;
    }
    std::memcpy(outputBytes.data(), destination.Bytes().data(), outputBytes.size());
    return true;
}

}

bool WaitForFloat32Exp2Probe(const Graphics::Context& context, VkFence fence, std::uint64_t timeoutNanos) {
    const auto waited = context.Function<PFN_vkWaitForFences>("vkWaitForFences")(context.device, 1, &fence, VK_TRUE, timeoutNanos);
    if (waited == VK_TIMEOUT) {
        std::fprintf(stderr, "[float-controls] warning: f32 exp2 probe fence not signaled after %llu ns, using range-reduced exp2 and leaking the probe resources\n", static_cast<unsigned long long>(timeoutNanos));
        return false;
    }
    if (waited != VK_SUCCESS && waited != VK_ERROR_DEVICE_LOST) {
        const auto drained = context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue);
        if (drained != VK_SUCCESS && drained != VK_ERROR_DEVICE_LOST) std::terminate();
    }
    Graphics::Check(waited, "vkWaitForFences exp2 probe");
    return true;
}

Float32Exp2ProbeResult ProbeFloat32HostExp2(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& deviceTarget, bool host, std::uint64_t timeoutNanos) {
    Float32Exp2ProbeResult result;
    alignas(256) std::array<std::uint32_t, Threads * InputStride> Input{};
    alignas(256) std::array<std::uint32_t, Threads * OutputStride> Output;
    for (std::uint32_t index = 0; index < Count; ++index) Input[index * InputStride] = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<int>(index) - 126));
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Code.data()), std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    auto target = deviceTarget;
    target.float32HostExp2 = host;
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Code.data()), Code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto shader = ShaderRecompiler::Recompile(request);
    if (!DispatchProbe(device, device.float32Exp2ProbeContext(), shader, input, output, std::as_bytes(std::span(Input)), std::as_writable_bytes(std::span(Output)), timeoutNanos)) {
        result.timedOut = true;
        return result;
    }
    for (std::uint32_t index = 0; index < Count; ++index) {
        ++result.compared;
        if (Output[index * OutputStride] != ((index + 1u) << 23u)) ++result.mismatches;
    }
    return result;
}

}
