#include "prx/libSceAgcDriver/Execution/include/FirstPipeline.hpp"
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

struct Calls {
    int live = 0;
    int pipelines = 0;
    std::uint64_t unique = 0;
    std::string failing;
    std::string missing;
} calls;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<typename THandle>
VkResult Create(const char* name, THandle* handle, std::uintptr_t value) {
    if (calls.failing == name) return VK_ERROR_OUT_OF_HOST_MEMORY;
    *handle = reinterpret_cast<THandle>(value);
    ++calls.live;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateModule(VkDevice, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks*, VkShaderModule* module) {
    Require(info->codeSize > 20 && info->pCode[0] == 0x07230203u, "the shader module has no SPIR-V");
    return Create("vkCreateShaderModule", module, 1);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateLayout(VkDevice, const VkPipelineLayoutCreateInfo*, const VkAllocationCallbacks*, VkPipelineLayout* layout) {
    return Create("vkCreatePipelineLayout", layout, 2);
}

VKAPI_ATTR VkResult VKAPI_CALL CreatePipelines(VkDevice, VkPipelineCache cache, std::uint32_t count, const VkComputePipelineCreateInfo* info, const VkAllocationCallbacks*, VkPipeline* pipeline) {
    Require(cache == VK_NULL_HANDLE, "the pipeline went into a pipeline cache");
    Require(count == 1 && info->stage.pSpecializationInfo != nullptr, "the pipeline has no constants");
    const auto& constants = *info->stage.pSpecializationInfo;
    Require(constants.mapEntryCount == 2 && constants.dataSize == sizeof(calls.unique), "the pipeline does not carry the whole value");
    std::memcpy(&calls.unique, constants.pData, sizeof(calls.unique));
    ++calls.pipelines;
    return Create("vkCreateComputePipelines", pipeline, 3);
}

VKAPI_ATTR void VKAPI_CALL DestroyModule(VkDevice, VkShaderModule, const VkAllocationCallbacks*) { --calls.live; }
VKAPI_ATTR void VKAPI_CALL DestroyLayout(VkDevice, VkPipelineLayout, const VkAllocationCallbacks*) { --calls.live; }
VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice, VkPipeline, const VkAllocationCallbacks*) { --calls.live; }

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice, const char* name) {
    if (calls.missing == name) return nullptr;
    if (std::strcmp(name, "vkCreateShaderModule") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreateModule);
    if (std::strcmp(name, "vkCreatePipelineLayout") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreateLayout);
    if (std::strcmp(name, "vkCreateComputePipelines") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreatePipelines);
    if (std::strcmp(name, "vkDestroyShaderModule") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyModule);
    if (std::strcmp(name, "vkDestroyPipelineLayout") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyLayout);
    if (std::strcmp(name, "vkDestroyPipeline") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyPipeline);
    return nullptr;
}

}

int main() {
    try {
        constexpr std::uint64_t unique = 0x1234567890abcdefull;
        Require(AgcDriver::BuildFirstPipelineAlone(VK_NULL_HANDLE, Resolve, unique) == VK_SUCCESS, "the pipeline was not built");
        Require(calls.pipelines == 1 && calls.unique == unique, "the pipeline was built with another value");
        Require(calls.live == 0, "a Vulkan object was left behind");
        for (const char* name : {"vkCreateShaderModule", "vkCreatePipelineLayout", "vkCreateComputePipelines"}) {
            calls = {};
            calls.failing = name;
            Require(AgcDriver::BuildFirstPipelineAlone(VK_NULL_HANDLE, Resolve, unique) == VK_ERROR_OUT_OF_HOST_MEMORY, "a failure was not returned");
            Require(calls.live == 0, "a Vulkan object was left behind after a failure");
        }
        calls = {};
        calls.missing = "vkCreateComputePipelines";
        Require(AgcDriver::BuildFirstPipelineAlone(VK_NULL_HANDLE, Resolve, unique) == VK_ERROR_INITIALIZATION_FAILED, "a missing function was not returned as a failure");
        Require(calls.live == 0, "a Vulkan object was left behind without vkCreateComputePipelines");
        std::cout << "first pipeline tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
