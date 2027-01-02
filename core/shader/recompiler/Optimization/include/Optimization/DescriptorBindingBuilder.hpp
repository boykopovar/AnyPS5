#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_DESCRIPTORBINDINGBUILDER_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_DESCRIPTORBINDINGBUILDER_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/BindingAllocator.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Recompiler.hpp"
#include <cstdint>
#include <optional>

namespace ShaderRecompiler {

std::uint32_t PointFilteredSamplerWord(std::uint32_t word0, std::uint32_t filter);

constexpr std::uint32_t BorderKeepingSamplerWord(std::uint32_t word0) {
    if ((word0 & (1u << 15u)) != 0u) return word0;
    for (const auto shift : {0u, 3u}) {
        if (((word0 >> shift) & 7u) == 4u) word0 |= 2u << shift;
    }
    return word0;
}

DescriptorKind DescriptorKindForBinding(DescriptorBindingKind kind);
struct PreparedDescriptorBinding {
    DescriptorBinding descriptor;
    std::vector<std::uint32_t> resources;
    std::vector<bool> identityImageSwizzle;
    std::vector<std::uint32_t> samplerFilterElements;
    std::vector<std::uint32_t> samplerGatherElements;
    std::vector<std::uint32_t> samplerLineElements;
    std::vector<bool> inactive;
    std::vector<std::uint64_t> tableSamplerMasks;
    std::size_t writtenBuffers = 0;
    std::size_t readOnlyBuffers = 0;
};

struct PreparedImageMetadata {
    std::uint32_t resource;
    std::uint32_t offset;
    RuntimeAbi::ResourceMetadata metadata;
};

struct BufferFields {
    std::uint32_t word1 = 0;
    std::uint32_t word3 = 0;
    std::uint32_t misalignment = 0;
    std::uint32_t tail = 0;
    bool present = false;

    bool operator==(const BufferFields&) const = default;
};

bool BufferDescriptorPresent(const DescriptorValue& descriptor);
std::uint32_t BaseFormattedReadExtent(const BufferResource& buffer, std::uint32_t word3, const ResourceSnapshot& snapshot);
BufferFields BufferSpecializationFields(const DescriptorValue& descriptor);

struct DescriptorBindingPlan {
    std::vector<PreparedDescriptorBinding> bindings;
    std::vector<PreparedImageMetadata> imageMetadata;
    std::vector<PipelineSpecializationConstant> specialization;
    std::vector<std::uint32_t> runtimeState;
    std::vector<std::uint32_t> sampledImageState;
    bool storageData = false;
};

class DescriptorBindingBuilder {
public:
    DescriptorBindingPlan Prepare(const IrBindingLayout& layout, const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot, std::span<const std::uint8_t> exportMappings = {}, bool registrationModules = false, bool fragmentDescriptorSet = false, bool shaderImageMinLod = false, std::span<const std::uint64_t> storageReadFormats = {}, bool nullDescriptor = false, std::optional<std::uint8_t> quadPixelMask = std::nullopt, bool renderScaled = false) const;
    DescriptorBindingPlan Select(const DescriptorBindingPlan& plan, std::span<const std::uint32_t> bindings) const;
    void Populate(BindingAllocationResult& allocation, const CompiledBindingLayout& compiled, const DescriptorBindingPlan& plan, std::uint32_t userDataBase, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, const ResolvedImageTables* tables = nullptr) const;
    void Populate(BindingAllocationResult& allocation, const IrProgram& program, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, std::span<const std::uint8_t> exportMappings = {}) const;
    void Populate(BindingAllocationResult& allocation, const ShaderInfo& info, IrShaderStage stage, std::uint32_t userDataBase, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, std::span<const std::uint8_t> exportMappings = {}) const;

private:
    DescriptorBindingPlan prepare(const IrBindingLayout& layout, const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot, std::span<const std::uint8_t> exportMappings, bool registrationModules, bool fragmentDescriptorSet, bool shaderImageMinLod, std::span<const std::uint64_t> storageReadFormats, bool nullFields, bool nullImageModes, std::optional<std::uint8_t> quadPixelMask, bool renderScaled) const;
};

}

#endif
