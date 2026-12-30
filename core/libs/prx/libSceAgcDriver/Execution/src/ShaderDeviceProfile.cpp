#include "prx/libSceAgcDriver/Execution/include/ShaderDeviceProfile.hpp"
#include "BdaAbi.hpp"
#include "CacheKey.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>

namespace AgcDriver {
namespace {

template<typename TFeatures>
const TFeatures* findFeatures(const void* chain, VkStructureType type) {
    auto* current = static_cast<const VkBaseInStructure*>(chain);
    while (current != nullptr) {
        if (current->sType == type) return reinterpret_cast<const TFeatures*>(current);
        current = current->pNext;
    }
    return nullptr;
}

}

const char* ShaderDeviceProfile::ComputeDerivativeExtension(std::span<const VkExtensionProperties> extensions) {
    for (const auto* name : {VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME, VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME}) {
        if (std::ranges::any_of(extensions, [&](const auto& extension) { return std::string_view(extension.extensionName) == name; })) return name;
    }
    return nullptr;
}

ShaderDeviceProfile::ShaderDeviceProfile(const ShaderRecompiler::SpirvTarget& target, const VkDeviceCreateInfo& deviceInfo, const VkPhysicalDeviceLimits& limits) : target(target), limits(limits), capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end()) {
    using Graphics::Require;
    Require(deviceInfo.pEnabledFeatures != nullptr, "shader device profile requires enabled core features");
    const auto& core = *deviceInfo.pEnabledFeatures;
    const auto* robustness = findFeatures<VkPhysicalDeviceRobustness2FeaturesEXT>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT);
    nullDescriptors = robustness != nullptr && robustness->nullDescriptor == VK_TRUE;
    const auto* bda = findFeatures<VkPhysicalDeviceBufferDeviceAddressFeatures>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES);
    const auto* bytes = findFeatures<VkPhysicalDevice8BitStorageFeatures>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES);
    const auto* storage16 = findFeatures<VkPhysicalDevice16BitStorageFeatures>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES);
    const auto* indexing = findFeatures<VkPhysicalDeviceDescriptorIndexingFeatures>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES);
    const auto* barycentric = findFeatures<VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR);
    const auto* mesh = findFeatures<VkPhysicalDeviceMeshShaderFeaturesEXT>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT);
    const auto* clock = findFeatures<VkPhysicalDeviceShaderClockFeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR);
    const auto* derivatives = findFeatures<VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR);
    const auto* drawParameters = findFeatures<VkPhysicalDeviceShaderDrawParametersFeatures>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES);
    const auto* terminate = findFeatures<VkPhysicalDeviceShaderTerminateInvocationFeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES_KHR);
    const auto* maintenance8 = findFeatures<VkPhysicalDeviceMaintenance8FeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR);
    const auto* atomicInt64 = findFeatures<VkPhysicalDeviceShaderAtomicInt64FeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES_KHR);
    const auto* explicitLayout = findFeatures<VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR>(deviceInfo.pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR);
    Require(target.bdaAbiVersion == ShaderRecompiler::BdaAbi::Version, "shader device profile has an incompatible BDA ABI");
    Require(bda != nullptr && bda->bufferDeviceAddress == VK_TRUE && core.shaderInt64 == VK_TRUE, "shader runtime requires enabled bufferDeviceAddress and shaderInt64");
    Require(core.vertexPipelineStoresAndAtomics == VK_TRUE && core.fragmentStoresAndAtomics == VK_TRUE, "shader runtime requires enabled graphics stores and atomics");
    Require(limits.maxPushConstantsSize >= ShaderRecompiler::RuntimeAbi::PushConstantDwords * sizeof(std::uint32_t) && limits.maxBoundDescriptorSets > ShaderRecompiler::RuntimeAbi::DescriptorSet, "shader runtime ABI exceeds device limits");
    Require(limits.maxStorageBufferRange >= sizeof(ShaderRecompiler::RuntimeAbi::ShaderData), "shader runtime ShaderData exceeds device limits");
    std::ranges::sort(capabilities);
    capabilities.erase(std::unique(capabilities.begin(), capabilities.end()), capabilities.end());
    const auto hasCapability = [&](spv::Capability capability) { return std::ranges::binary_search(capabilities, static_cast<std::uint32_t>(capability)); };
    Require(hasCapability(spv::CapabilityShader) && hasCapability(spv::CapabilityInt64) && hasCapability(spv::CapabilityPhysicalStorageBufferAddresses), "shader device profile is missing runtime capabilities");
    const auto checkFeature = [&](spv::Capability capability, bool enabled, const char* name) {
        Require(!hasCapability(capability) || enabled, std::string("shader device profile advertises a disabled feature: ") + name);
    };
    checkFeature(spv::CapabilityStorageBuffer8BitAccess, bytes != nullptr && bytes->storageBuffer8BitAccess == VK_TRUE, "storageBuffer8BitAccess");
    checkFeature(spv::CapabilityFloat64, core.shaderFloat64 == VK_TRUE, "shaderFloat64");
    checkFeature(spv::CapabilityInt16, core.shaderInt16 == VK_TRUE, "shaderInt16");
    checkFeature(spv::CapabilityStorageBuffer16BitAccess, storage16 != nullptr && storage16->storageBuffer16BitAccess == VK_TRUE, "storageBuffer16BitAccess");
    checkFeature(spv::CapabilityGeometry, core.geometryShader == VK_TRUE, "geometryShader");
    checkFeature(spv::CapabilityTessellation, core.tessellationShader == VK_TRUE, "tessellationShader");
    checkFeature(spv::CapabilityImageGatherExtended, core.shaderImageGatherExtended == VK_TRUE, "shaderImageGatherExtended");
    checkFeature(spv::CapabilityClipDistance, core.shaderClipDistance == VK_TRUE, "shaderClipDistance");
    checkFeature(spv::CapabilityMinLod, core.shaderResourceMinLod == VK_TRUE, "shaderResourceMinLod");
    checkFeature(spv::CapabilityInterpolationFunction, core.sampleRateShading == VK_TRUE, "sampleRateShading");
    checkFeature(spv::CapabilityStorageImageMultisample, core.shaderStorageImageMultisample == VK_TRUE, "shaderStorageImageMultisample");
    checkFeature(spv::CapabilityStorageImageReadWithoutFormat, core.shaderStorageImageReadWithoutFormat == VK_TRUE, "shaderStorageImageReadWithoutFormat");
    checkFeature(spv::CapabilityStorageImageWriteWithoutFormat, core.shaderStorageImageWriteWithoutFormat == VK_TRUE, "shaderStorageImageWriteWithoutFormat");
    checkFeature(spv::CapabilitySampledImageArrayDynamicIndexing, core.shaderSampledImageArrayDynamicIndexing == VK_TRUE, "shaderSampledImageArrayDynamicIndexing");
    checkFeature(spv::CapabilityStorageImageArrayDynamicIndexing, core.shaderStorageImageArrayDynamicIndexing == VK_TRUE, "shaderStorageImageArrayDynamicIndexing");
    const bool sampledNonUniform = indexing != nullptr && indexing->shaderSampledImageArrayNonUniformIndexing == VK_TRUE;
    const bool storageNonUniform = indexing != nullptr && indexing->shaderStorageImageArrayNonUniformIndexing == VK_TRUE;
    checkFeature(spv::CapabilitySampledImageArrayNonUniformIndexing, sampledNonUniform, "shaderSampledImageArrayNonUniformIndexing");
    checkFeature(spv::CapabilityStorageImageArrayNonUniformIndexing, storageNonUniform, "shaderStorageImageArrayNonUniformIndexing");
    checkFeature(spv::CapabilityShaderNonUniform, sampledNonUniform || storageNonUniform, "descriptor indexing");
    checkFeature(spv::CapabilityRuntimeDescriptorArray, indexing != nullptr && indexing->runtimeDescriptorArray == VK_TRUE, "runtimeDescriptorArray");
    const bool barycentricEnabled = barycentric != nullptr && barycentric->fragmentShaderBarycentric == VK_TRUE;
    const bool meshEnabled = mesh != nullptr && mesh->meshShader == VK_TRUE;
    checkFeature(spv::CapabilityFragmentBarycentricKHR, barycentricEnabled, "fragmentShaderBarycentric");
    checkFeature(spv::CapabilityMeshShadingEXT, meshEnabled, "meshShader");
    checkFeature(spv::CapabilityDrawParameters, drawParameters != nullptr && drawParameters->shaderDrawParameters == VK_TRUE, "shaderDrawParameters");
    checkFeature(spv::CapabilityShaderClockKHR, clock != nullptr && clock->shaderSubgroupClock == VK_TRUE && clock->shaderDeviceClock == VK_TRUE, "shader clock");
    const auto enabledExtension = [&](std::string_view name) {
        for (std::uint32_t index = 0; deviceInfo.ppEnabledExtensionNames != nullptr && index < deviceInfo.enabledExtensionCount; ++index) {
            const auto* enabled = deviceInfo.ppEnabledExtensionNames[index];
            if (enabled != nullptr && name == enabled) return true;
        }
        return false;
    };
    const bool khrDerivatives = enabledExtension(VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
    const bool nvDerivatives = enabledExtension(VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
    const bool linearDerivatives = derivatives != nullptr && derivatives->computeDerivativeGroupLinear == VK_TRUE && (khrDerivatives || nvDerivatives);
    checkFeature(spv::CapabilityComputeDerivativeGroupLinearKHR, linearDerivatives, "computeDerivativeGroupLinear");
    checkFeature(spv::CapabilityWorkgroupMemoryExplicitLayoutKHR, explicitLayout != nullptr && explicitLayout->workgroupMemoryExplicitLayout == VK_TRUE, "workgroupMemoryExplicitLayout");
    Require(!target.fragmentShaderBarycentricEnabled || barycentricEnabled, "shader device profile exposes disabled barycentrics");
    Require(!target.fragmentBarycentricBuiltins || barycentricEnabled, "shader device profile exposes disabled barycentric built-ins");
    Require(!target.mesh || meshEnabled, "shader device profile exposes disabled mesh shaders");
    Require(!target.nonConstantImageOffsets || (maintenance8 != nullptr && maintenance8->maintenance8 == VK_TRUE), "shader device profile exposes disabled maintenance8");
    Require(!target.tessellation || core.tessellationShader == VK_TRUE, "shader device profile exposes disabled tessellation");
    Require(!target.shaderImageMinLod || core.shaderResourceMinLod == VK_TRUE, "shader device profile exposes a disabled shaderResourceMinLod");
    Require(!target.sharedInt64Atomics || (atomicInt64 != nullptr && atomicInt64->shaderSharedInt64Atomics == VK_TRUE && explicitLayout != nullptr && explicitLayout->workgroupMemoryExplicitLayout == VK_TRUE), "shader device profile exposes disabled shared int64 atomics");
    for (const auto extension : target.supportedExtensions) extensions.emplace_back(extension);
    std::ranges::sort(extensions);
    extensions.erase(std::unique(extensions.begin(), extensions.end()), extensions.end());
    for (const auto& extension : extensions) extensionViews.emplace_back(extension);
    Require(std::ranges::find(extensionViews, "SPV_KHR_physical_storage_buffer") != extensionViews.end(), "shader device profile is missing runtime extensions");
    Require(!hasCapability(spv::CapabilityStorageBuffer8BitAccess) || std::ranges::find(extensionViews, "SPV_KHR_8bit_storage") != extensionViews.end(), "shader device profile is missing runtime extensions");
    Require(!hasCapability(spv::CapabilityStorageBuffer16BitAccess) || std::ranges::find(extensionViews, "SPV_KHR_16bit_storage") != extensionViews.end(), "shader device profile is missing runtime extensions");
    Require(std::ranges::find(extensionViews, "SPV_KHR_terminate_invocation") == extensionViews.end() || (terminate != nullptr && terminate->shaderTerminateInvocation == VK_TRUE), "shader device profile advertises a disabled feature: shaderTerminateInvocation");
    Require(std::ranges::find(extensionViews, "SPV_KHR_compute_shader_derivatives") == extensionViews.end() || (linearDerivatives && khrDerivatives), "shader device profile requires enabled computeDerivativeGroupLinear and VK_KHR_compute_shader_derivatives");
    Require(std::ranges::find(extensionViews, "SPV_NV_compute_shader_derivatives") == extensionViews.end() || (linearDerivatives && nvDerivatives), "shader device profile requires enabled computeDerivativeGroupLinear and VK_NV_compute_shader_derivatives");
    this->target.supportedCapabilities = capabilities;
    this->target.supportedExtensions = extensionViews;
    this->target.nullDescriptor = nullDescriptors;
    ShaderRecompiler::RecompileCacheKey::SealFeatureDigest(this->target);
}

}
