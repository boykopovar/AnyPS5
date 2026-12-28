#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_BINDINGALLOCATOR_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_BINDINGALLOCATOR_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "Recompiler.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ShaderRecompiler {

struct CompiledBindingLayout {
    IrBindingLayout layout;
    std::uint32_t pushConstantOffsetBytes = 0;
    std::uint32_t pushConstantSizeBytes = 0;
};

struct BindingAllocationResult : CompiledBindingLayout {
    std::vector<PipelineSpecializationConstant> specialization;
    std::vector<DescriptorBinding> bindings;
    std::vector<std::byte> pushConstants;
    std::vector<std::uint32_t> shaderDataUserWords;
    std::vector<std::array<std::uint32_t, 3>> bufferBaseSlots;
};

class BindingAllocator {
public:
    [[nodiscard]] BindingAllocationResult Allocate(IrProgram& program, const BindingLayout& layout, bool registrationModules = false, bool stencilReplay = false, bool runtimeDescriptorHeaps = true, bool quadPixelMask = false, bool runtimeGraphicsImageState = true) const;
    [[nodiscard]] const IrDescriptorBinding& FindBinding(const IrBindingLayout& layout, DescriptorBindingKind kind) const;

};

std::uint32_t DriverStorageBufferCount(bool workgroupMemory, bool scratchPool, bool splitState, bool bindlessHeap);
bool FitsDescriptorLimits(const IrBindingLayout& layout, const DescriptorTargetLimits& limits, std::uint32_t driverStorageBuffers = 0u, bool bindlessHeap = false);
bool ProvidesInactiveImages(const IrBindingLayout& layout, const DescriptorTargetLimits& limits);

}

#endif
