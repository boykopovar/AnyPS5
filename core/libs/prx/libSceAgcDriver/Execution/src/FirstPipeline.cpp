#include "prx/libSceAgcDriver/Execution/include/FirstPipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/shaders/FirstPipeline_spv.h"
#include <array>

namespace AgcDriver {

VkResult BuildFirstPipelineAlone(VkDevice device, PFN_vkGetDeviceProcAddr deviceProc, std::uint64_t unique) noexcept {
    const auto createModule = reinterpret_cast<PFN_vkCreateShaderModule>(deviceProc(device, "vkCreateShaderModule"));
    const auto destroyModule = reinterpret_cast<PFN_vkDestroyShaderModule>(deviceProc(device, "vkDestroyShaderModule"));
    const auto createLayout = reinterpret_cast<PFN_vkCreatePipelineLayout>(deviceProc(device, "vkCreatePipelineLayout"));
    const auto destroyLayout = reinterpret_cast<PFN_vkDestroyPipelineLayout>(deviceProc(device, "vkDestroyPipelineLayout"));
    const auto createPipelines = reinterpret_cast<PFN_vkCreateComputePipelines>(deviceProc(device, "vkCreateComputePipelines"));
    const auto destroyPipeline = reinterpret_cast<PFN_vkDestroyPipeline>(deviceProc(device, "vkDestroyPipeline"));
    if (!createModule || !destroyModule || !createLayout || !destroyLayout || !createPipelines || !destroyPipeline) return VK_ERROR_INITIALIZATION_FAILED;
    VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    moduleInfo.codeSize = sizeof(FIRST_PIPELINE_SPV);
    moduleInfo.pCode = FIRST_PIPELINE_SPV;
    VkShaderModule module = VK_NULL_HANDLE;
    if (const auto result = createModule(device, &moduleInfo, nullptr, &module); result != VK_SUCCESS) return result;
    const VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout layout = VK_NULL_HANDLE;
    auto result = createLayout(device, &layoutInfo, nullptr, &layout);
    if (result == VK_SUCCESS) {
        const std::array values{static_cast<std::uint32_t>(unique), static_cast<std::uint32_t>(unique >> 32u)};
        const std::array<VkSpecializationMapEntry, 2> entries{{{0, 0, sizeof(std::uint32_t)}, {1, sizeof(std::uint32_t), sizeof(std::uint32_t)}}};
        const VkSpecializationInfo specialization{static_cast<std::uint32_t>(entries.size()), entries.data(), sizeof(values), values.data()};
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = module;
        info.stage.pName = "main";
        info.stage.pSpecializationInfo = &specialization;
        info.layout = layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        result = createPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        if (pipeline != VK_NULL_HANDLE) destroyPipeline(device, pipeline, nullptr);
        destroyLayout(device, layout, nullptr);
    }
    destroyModule(device, module, nullptr);
    return result;
}

}
