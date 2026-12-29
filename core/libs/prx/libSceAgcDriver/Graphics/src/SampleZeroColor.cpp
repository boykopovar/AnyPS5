#include "prx/libSceAgcDriver/Graphics/include/SampleZeroColor.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/shaders/SampleZeroColorR16_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/SampleZeroColorR32_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/SampleZeroColorR8_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/SampleZeroColorRG32_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/SampleZeroColorRGBA32_spv.h"
#include <algorithm>
#include <array>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <vector>

namespace AgcDriver::Graphics {
namespace {

constexpr VkAccessFlags anyWrite = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
constexpr VkAccessFlags anyAccess = anyWrite | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
constexpr VkAccessFlags shaderAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
constexpr VkAccessFlags attachmentAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
constexpr std::uint32_t groupSize = 8;
constexpr std::array elementFormats{VK_FORMAT_R8_UINT, VK_FORMAT_R16_UINT, VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32A32_UINT};

struct CopyPush {
    std::uint32_t extent[2];
    std::uint32_t store;
};

std::span<const std::uint32_t> shaderCode(std::size_t index) {
    const std::array<std::span<const std::uint32_t>, elementFormats.size()> code{SAMPLE_ZERO_COLOR_R8_SPV, SAMPLE_ZERO_COLOR_R16_SPV, SAMPLE_ZERO_COLOR_R32_SPV, SAMPLE_ZERO_COLOR_RG32_SPV, SAMPLE_ZERO_COLOR_RGBA32_SPV};
    return code.at(index);
}

class CopyPipelines {
public:
    explicit CopyPipelines(const Context& context) : context(context) {}
    ~CopyPipelines() {
        for (const auto pipeline : pipelines) {
            if (pipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        }
        if (layout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
        if (setLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, setLayout, nullptr);
    }
    CopyPipelines(const CopyPipelines&) = delete;
    CopyPipelines& operator=(const CopyPipelines&) = delete;

    VkDescriptorSetLayout SetLayout() {
        if (setLayout) return setLayout;
        const std::array<VkDescriptorSetLayoutBinding, 2> bindings{{{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}}};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        info.pBindings = bindings.data();
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &info, nullptr, &setLayout), "vkCreateDescriptorSetLayout sample zero color");
        return setLayout;
    }

    VkPipelineLayout Layout() {
        if (layout) return layout;
        const auto set = SetLayout();
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CopyPush)};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &set;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &range;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &info, nullptr, &layout), "vkCreatePipelineLayout sample zero color");
        return layout;
    }

    VkPipeline For(VkFormat elementFormat) {
        const auto found = std::ranges::find(elementFormats, elementFormat);
        Require(found != elementFormats.end(), "copying sample 0 of a color target through a storage view of this format is not implemented");
        const auto index = static_cast<std::size_t>(found - elementFormats.begin());
        if (pipelines[index]) return pipelines[index];
        const auto code = shaderCode(index);
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.layout = Layout();
        const auto shader = CreateShaderModule(context, code.data(), code.size_bytes(), "vkCreateShaderModule sample zero color");
        info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = shader;
        info.stage.pName = "main";
        VkResult created;
        {
            auto pipelineCacheLock = context.LockPipelineCacheForUse();
            created = context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &info, nullptr, &pipelines[index]);
        }
        context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, shader, nullptr);
        Check(created, "vkCreateComputePipelines sample zero color");
        return pipelines[index];
    }

    Context context;

private:
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::array<VkPipeline, elementFormats.size()> pipelines{};
};

std::mutex& copiesMutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<std::unique_ptr<CopyPipelines>>& copies() {
    static std::vector<std::unique_ptr<CopyPipelines>> list;
    return list;
}

CopyPipelines& copiesFor(const Context& context) {
    for (const auto& entry : copies()) {
        if (entry->context.device == context.device) return *entry;
    }
    copies().push_back(std::make_unique<CopyPipelines>(context));
    return *copies().back();
}

VkImageMemoryBarrier discardBarrier(VkImage image) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = shaderAccess;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return barrier;
}

}

SampleZeroColor::SampleZeroColor(const Context& context, VkFormat format, VkFormat elementFormat, VkExtent2D extent, std::uint32_t samples, VkImageView target) : context(context), elementFormat(elementFormat), extent(extent) {
    try {
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = format;
        imageInfo.extent = {extent.width, extent.height, 1};
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = static_cast<VkSampleCountFlagBits>(samples);
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage sample zero color");
        allocation = AllocateImageMemory(context, image, imageInfo, "vkAllocateMemory sample zero color");
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, allocation.Memory(), allocation.Offset()), "vkBindImageMemory sample zero color");
        const auto createView = [&](VkFormat viewFormat, VkImageUsageFlags usage) {
            VkImageViewUsageCreateInfo usageInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
            usageInfo.usage = usage;
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.pNext = &usageInfo;
            viewInfo.image = image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = viewFormat;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageView created = VK_NULL_HANDLE;
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &created), "vkCreateImageView sample zero color");
            return created;
        };
        view = createView(format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        elementView = createView(elementFormat, VK_IMAGE_USAGE_STORAGE_BIT);
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &size;
        Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool sample zero color");
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        {
            std::lock_guard lock(copiesMutex());
            layout = copiesFor(context).SetLayout();
        }
        VkDescriptorSetAllocateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        setInfo.descriptorPool = pool;
        setInfo.descriptorSetCount = 1;
        setInfo.pSetLayouts = &layout;
        Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &setInfo, &set), "vkAllocateDescriptorSets sample zero color");
        const std::array<VkDescriptorImageInfo, 2> images{{{VK_NULL_HANDLE, elementView, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, target, VK_IMAGE_LAYOUT_GENERAL}}};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        std::array<VkWriteDescriptorSet, 2> writes{write, write};
        for (std::uint32_t binding = 0; binding < writes.size(); ++binding) {
            writes[binding].dstBinding = binding;
            writes[binding].pImageInfo = &images[binding];
        }
        context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    } catch (...) {
        release();
        throw;
    }
}

SampleZeroColor::~SampleZeroColor() {
    release();
}

void SampleZeroColor::release() noexcept {
    if (pool) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    if (elementView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, elementView, nullptr);
    if (view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
    if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
    allocation.Reset();
}

void SampleZeroColor::dispatch(VkCommandBuffer commands, bool store) const {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    {
        std::lock_guard lock(copiesMutex());
        auto& shared = copiesFor(context);
        pipeline = shared.For(elementFormat);
        layout = shared.Layout();
    }
    const CopyPush push{{extent.width, extent.height}, store ? 1u : 0u};
    context.BindComputePipeline(commands, pipeline);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, (extent.width + groupSize - 1u) / groupSize, (extent.height + groupSize - 1u) / groupSize, 1);
}

void SampleZeroColor::RecordLoad(VkCommandBuffer commands) const {
    const VkMemoryBarrier written{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, anyWrite, shaderAccess};
    const auto discard = discardBarrier(image);
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &written, 0, nullptr, 1, &discard);
    dispatch(commands, false);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_SHADER_WRITE_BIT, attachmentAccess);
    if (Recorder::Active() != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
}

void SampleZeroColor::RecordStore(VkCommandBuffer commands) const {
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, anyWrite, shaderAccess);
    dispatch(commands, true);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT, anyAccess);
    if (Recorder::Active() != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
}

bool DrawsSampleZeroColor(const Context& context, const State& state) {
    return state.truncatedCoverage && (context.truncatedCoverageSampleCounts & state.samples) == 0;
}

void RefuseSampleZeroColor(const std::string& reason) {
    throw std::runtime_error("AGC graphics: one-sample color targets beside a multisampled depth target require VK_AMD_mixed_attachment_samples, VK_NV_framebuffer_mixed_samples with truncated coverage reduction or a multisampled copy of the target (" + reason + ")");
}

std::string SampleZeroColorRefusal(const Context& context, const State& state) {
    for (const auto& color : state.colors) {
        if (SampleOrderStorageFormat(context, color.format, color.elementBytes, state.samples) == VK_FORMAT_UNDEFINED) return "color format " + std::to_string(color.format) + " has no storage view at " + std::to_string(state.samples) + " samples";
    }
    return {};
}

void ClearSampleZeroColors(VkDevice device) {
    std::lock_guard lock(copiesMutex());
    std::erase_if(copies(), [&](const auto& entry) { return entry->context.device == device; });
}

}
