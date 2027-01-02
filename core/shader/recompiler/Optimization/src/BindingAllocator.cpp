#include "Optimization/BindingAllocator.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "PipelineSpecialization.hpp"
#include "SplitStateAbi.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>

namespace ShaderRecompiler {
namespace {

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error(message);
}

std::vector<std::uint32_t> collectUserData(const IrProgram& program) {
    std::array<bool, NumScalarRegs> registers {};
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() != IrOpcode::GetUserData || !inst->HasUses()) {
                continue;
            }
            const IrValue* operand = inst->Argument(0);
            if (operand->Type() != IrType::ScalarReg) {
                fail("shader binding layout failed: typed shader contains an invalid user-data register");
            }
            const std::uint32_t index = operand->Register().index;
            if (index >= NumScalarRegs) {
                fail("shader binding layout failed: typed shader contains an invalid user-data register");
            }
            registers[index] = true;
        }
    }
    std::vector<std::uint32_t> result;
    for (std::uint32_t index = 0; index < registers.size(); index++) {
        if (registers[index]) {
            result.push_back(index);
        }
    }
    return result;
}

void addBinding(IrBindingLayout& layout, DescriptorBindingKind kind, std::vector<std::uint32_t> resources = {}) {
    layout.descriptors.push_back(IrDescriptorBinding {kind, std::move(resources)});
}

bool usesGds(const IrProgram& program) {
    const std::vector<MemoryInfo>& memoryInfo = program.Resources().memoryInfo;
    bool result = false;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (SharedAccessOf(inst->Opcode()) == SharedAccess::None) {
                continue;
            }
            const std::uint32_t index = inst->Flags<MemoryFlags>().index;
            if (index >= memoryInfo.size()) {
                fail("shader binding layout failed: typed shader contains invalid shared-memory metadata");
            }
            const ResourceKind kind = memoryInfo[index].kind;
            if (kind != ResourceKind::Lds && kind != ResourceKind::Gds) {
                fail("shader binding layout failed: typed shader contains invalid shared-memory metadata");
            }
            result |= kind == ResourceKind::Gds;
        }
    }
    return result;
}

}

BindingAllocationResult BindingAllocator::Allocate(IrProgram& program, const BindingLayout& layout, bool registrationModules, bool stencilReplay, bool runtimeDescriptorHeaps, bool quadPixelMask, bool runtimeGraphicsImageState, bool bindlessTables, bool objectPrimitiveId) const {
    IrProgramMetadata& metadata = program.Metadata();
    if (!metadata.shaderInfoComplete || metadata.bindingLayoutComplete) {
        fail(metadata.shaderInfoComplete ? "shader binding layout failed: binding layout already allocated"
                                          : "shader binding layout failed: shader info is not ready");
    }
    if (layout.descriptorSet != RuntimeAbi::DescriptorSet) {
        fail("shader binding layout failed: descriptor set must be 0");
    }
    if (layout.firstBinding != 0u) {
        fail("shader binding layout failed: first binding must be 0");
    }
    if (layout.pushConstantOffsetBytes % 4u != 0u) {
        fail("shader binding layout failed: push constant offset is not dword-aligned");
    }
    if (layout.pushConstantSizeBytes % 4u != 0u) {
        fail("shader binding layout failed: push constant size is not dword-aligned");
    }
    if (layout.pushConstantOffsetBytes + layout.pushConstantSizeBytes > NativePushConstantSize) {
        fail("shader binding layout failed: push constant range exceeds the native push constant size");
    }
    if (layout.pushConstantSizeBytes != 0u && layout.pushConstantOffsetBytes / NativePushSlotSize != (layout.pushConstantOffsetBytes + layout.pushConstantSizeBytes - 1u) / NativePushSlotSize) {
        fail("shader binding layout failed: push constant range crosses a stage slot");
    }

    const ShaderInfo& info = program.Resources().info;

    IrBindingLayout next;
    next.userDataRegisters = collectUserData(program);
    next.memoryOffsetDword = static_cast<std::uint32_t>(next.userDataRegisters.size());
    next.memoryOffsetCount = static_cast<std::uint32_t>(info.buffers.size());
    next.dispatchThreadLimit = info.dispatchThreadLimit;
    if (info.buffers.size() > RuntimeAbi::BufferCapacity || info.images.size() > RuntimeAbi::ImageCapacity) fail("shader binding layout exceeds runtime metadata capacity");
    if (std::ranges::any_of(next.userDataRegisters, [](auto reg) { return reg >= RuntimeAbi::UserDataCapacity; })) fail("shader user data exceeds runtime ABI capacity");
    const bool compute = program.Resources().stage == IrShaderStage::Compute;
    if (compute || (runtimeGraphicsImageState && PipelineSpecialization::RuntimeGraphicsFields(compute))) {
        for (const auto& pair : info.sampledPairs) {
            if (info.images.at(pair.image).table == NoTable) next.sampledImageStateCount = std::max(next.sampledImageStateCount, compute ? static_cast<std::uint32_t>(info.images.size()) : pair.image + 1u);
        }
    }
    if (registrationModules) next.runtimeImageCount = static_cast<std::uint32_t>(info.images.size());
    else if (runtimeDescriptorHeaps && PipelineSpecialization::RuntimeDescriptorFields(program.Resources().stage == IrShaderStage::Compute)) {
        for (std::uint32_t i = 0; i < info.images.size(); ++i) {
            if (info.images[i].table == NoTable) next.runtimeImageCount = i + 1u;
        }
    }
    if (registrationModules && program.Resources().stage == IrShaderStage::Pixel) next.runtimeStateDwords = RuntimeAbi::StateDwords;
    if (quadPixelMask) {
        if (program.Resources().stage != IrShaderStage::Pixel) fail("shader binding layout failed: only a pixel shader takes a quad pixel mask");
        next.runtimeStateDwords += RuntimeAbi::StateQuadPixelMaskDwords;
    }
    if (registrationModules && program.Resources().stage != IrShaderStage::Pixel) {
        std::uint32_t attributes = 0u;
        for (const auto& block : program.Blocks()) {
            for (const IrValue* inst : block->Instructions()) {
                if (inst->Opcode() == IrOpcode::GetAttribute && inst->Flags<std::uint32_t>() == 1u) attributes = std::max(attributes, inst->Argument(0)->Resolve()->ImmediateU32() + 1u);
            }
        }
        next.runtimeStateDwords = (attributes + RuntimeAbi::VertexSelectorsPerDword - 1u) / RuntimeAbi::VertexSelectorsPerDword;
    }
    if (objectPrimitiveId && program.Resources().stage != IrShaderStage::Pixel) fail("shader binding layout failed: object and primitive ID output is only for a pixel shader");
    const auto pushSize = layout.pushConstantSizeBytes / 4u;
    const auto stencilReserve = stencilReplay && pushSize != 0u ? 1u : 0u;
    if (objectPrimitiveId && pushSize < stencilReserve + 1u) fail("shader binding layout failed: object and primitive ID output needs an unused push constant dword");
    const auto dataSize = pushSize - stencilReserve - (objectPrimitiveId ? 1u : 0u);
    next.liftedOffsetCount = static_cast<std::uint32_t>(program.Metadata().liftedOffsets.size());
    if (next.liftedOffsetCount != 0u && next.ShaderDataDwords() > dataSize && next.ShaderDataDwords() - next.liftedOffsetCount <= dataSize) {
        throw LiftedOffsetError("lifted load offsets do not fit the push constant block");
    }
    if (!compute && next.ShaderDataDwords() > dataSize) next.sampledImageStateCount = 0u;
    next.pushDataStartDword = (next.ShaderDataDwords() != 0u || objectPrimitiveId) && next.ShaderDataDwords() <= dataSize ? layout.pushConstantOffsetBytes / 4u : PushData::NoStart;
    if (objectPrimitiveId) next.objectPrimitiveIdDword = layout.pushConstantOffsetBytes / 4u + (next.UsesPushData() ? next.ShaderDataDwords() : 0u);
    if (stencilReplay) {
        const auto offset = (next.UsesPushData() ? next.ShaderDataDwords() : 0u) + (objectPrimitiveId ? 1u : 0u);
        if (offset >= pushSize) fail("stencil replay requires an unused push constant dword");
        next.stencilReferenceDword = offset;
    }

    if (!info.buffers.empty()) {
        std::vector<std::uint32_t> resources(info.buffers.size());
        for (std::uint32_t i = 0; i < resources.size(); i++) {
            resources[i] = i;
        }
        addBinding(next, DescriptorBindingKind::Buffers, std::move(resources));
    }

    std::array<std::vector<std::uint32_t>, ImageBindingCount> imageGroups;
    const auto place = [&](std::uint32_t i) {
        const bool dynamic = info.images[i].mipMode == ImageMipMode::DynamicStorage;
        const std::uint32_t count = dynamic ? RuntimeAbi::StorageMipSlots : 1u;
        std::array<bool, ImageBindingCount> placed{};
        for (const auto& mode : ResourceMaterializer::RuntimeImageModes(info.images[i])) {
            if (ResourceMaterializer::DescriptorOnlyQuery(mode)) continue;
            const auto group = ImageBindingIndex(DescriptorBindingForImage(mode));
            if (placed.at(group)) continue;
            placed[group] = true;
            imageGroups[group].insert(imageGroups[group].end(), count, i);
        }
    };
    for (std::uint32_t i = 0; i < info.images.size(); i++) {
        if (info.images[i].table == NoTable) {
            place(i);
        }
    }
    for (std::uint32_t i = 0; i < imageGroups.size(); i++) {
        if (!imageGroups[i].empty()) {
            if (imageGroups[i].size() > RuntimeAbi::HeapCapacity(static_cast<DescriptorBindingKind>(FirstImageBinding + i))) fail("shader image heap capacity exceeded");
            addBinding(next, static_cast<DescriptorBindingKind>(FirstImageBinding + i), std::move(imageGroups[i]));
        }
    }

    std::vector<std::uint32_t> samplers;
    for (std::uint32_t i = 0; i < info.samplers.size(); i++) {
        if (info.samplers[i].table == NoTable) {
            samplers.insert(samplers.end(), 2u, i);
        }
    }
    if (!samplers.empty()) {
        if (samplers.size() > RuntimeAbi::SamplerHeapCapacity) fail("shader sampler pairs exceed runtime heap capacity: " + std::to_string(samplers.size() / 2u) + " samplers");
        addBinding(next, DescriptorBindingKind::Samplers, std::move(samplers));
    }
    if (usesGds(program)) {
        addBinding(next, DescriptorBindingKind::Gds);
    }
    if (info.usesDma) {
        addBinding(next, DescriptorBindingKind::BdaPagetable);
    }
    if (info.usesDma || info.usesFaultBuffer) {
        addBinding(next, DescriptorBindingKind::FaultBuffer);
    }

    if (!program.Resources().srtReads.empty()) {
        addBinding(next, DescriptorBindingKind::FlattenedSrt);
    }
    const bool imageTables = !bindlessTables && std::ranges::any_of(info.images, [](const ImageResource& image) { return image.table != NoTable; });
    const bool samplerTables = !bindlessTables && std::ranges::any_of(info.samplers, [](const SamplerResource& sampler) { return sampler.table != NoTable; });
    if (samplerTables) {
        addBinding(next, DescriptorBindingKind::SamplerTable);
    }
    if (imageTables || samplerTables) {
        addBinding(next, DescriptorBindingKind::ImageTableMap);
    }
    if (imageTables) {
        addBinding(next, DescriptorBindingKind::ImageTable);
    }
    if (!bindlessTables && std::ranges::any_of(info.images, [](const ImageResource& image) { return image.table != NoTable && image.resourceClass == ImageResourceClass::Storage && image.tableOperation == TableOperation::Supported; })) {
        addBinding(next, DescriptorBindingKind::ImageStorageTable);
    }

    if (next.ShaderDataDwords() != 0u && !next.UsesPushData()) {
        addBinding(next, DescriptorBindingKind::ShaderData);
    }

    metadata.bindings = std::move(next);
    metadata.bindingLayoutComplete = true;

    BindingAllocationResult result;
    result.layout = metadata.bindings;
    result.pushConstantOffsetBytes = layout.pushConstantOffsetBytes;
    if (result.layout.UsesPushData()) {
        result.pushConstantOffsetBytes = result.layout.pushDataStartDword * static_cast<std::uint32_t>(sizeof(std::uint32_t));
        result.pushConstantSizeBytes = (result.layout.ShaderDataDwords() + (objectPrimitiveId ? 1u : 0u)) * static_cast<std::uint32_t>(sizeof(std::uint32_t));
    }
    if (objectPrimitiveId && !result.layout.UsesPushData()) result.pushConstantSizeBytes += sizeof(std::uint32_t);
    if (stencilReplay) {
        result.pushConstantOffsetBytes = layout.pushConstantOffsetBytes;
        result.pushConstantSizeBytes += sizeof(std::uint32_t);
    }
    return result;
}

std::uint32_t DriverStorageBufferCount(bool workgroupMemory, bool scratchPool, bool splitState, bool bindlessHeap) {
    const std::uint32_t sets = splitState ? SplitStateAbi::DescriptorSet : scratchPool ? ScratchPoolDescriptorSet : workgroupMemory ? WorkgroupMemoryDescriptorSet : 0u;
    return sets + (bindlessHeap ? 1u : 0u);
}

bool FitsDescriptorLimits(const IrBindingLayout& layout, const DescriptorTargetLimits& limits, std::uint32_t driverStorageBuffers, bool bindlessHeap) {
    std::uint64_t resources = driverStorageBuffers;
    std::uint64_t storageBuffers = driverStorageBuffers;
    std::uint64_t sampledImages = 0;
    std::uint64_t storageImages = 0;
    std::uint64_t samplers = 0;
    for (const auto& binding : layout.descriptors) {
        const std::uint32_t table = binding.kind == DescriptorBindingKind::ImageTable ? limits.imageTable : binding.kind == DescriptorBindingKind::ImageStorageTable ? limits.storageTable : binding.kind == DescriptorBindingKind::SamplerTable ? limits.samplerTable : 0u;
        const std::uint64_t count = std::max<std::size_t>({binding.resources.size(), table, 1u});
        switch (DescriptorKindForBinding(binding.kind)) {
        case DescriptorKind::Sampler: samplers += count; continue;
        case DescriptorKind::SampledImage: sampledImages += count; break;
        case DescriptorKind::StorageImage: storageImages += count; break;
        default: storageBuffers += count; break;
        }
        resources += count;
    }
    const bool direct = resources <= limits.stageResources && storageBuffers <= std::min(limits.stageStorageBuffers, limits.setStorageBuffers) && sampledImages <= std::min(limits.stageSampledImages, limits.setSampledImages)
        && storageImages <= std::min(limits.stageStorageImages, limits.setStorageImages) && samplers <= std::min(limits.stageSamplers, limits.setSamplers);
    if (!direct || !bindlessHeap) return direct;
    sampledImages += limits.heapSampledImages;
    storageImages += limits.heapStorageImages;
    samplers += limits.heapSamplers;
    resources += static_cast<std::uint64_t>(limits.heapSampledImages) + limits.heapStorageImages;
    return resources <= limits.afterBindStageResources && storageBuffers <= std::min(limits.afterBindStageStorageBuffers, limits.afterBindSetStorageBuffers) && sampledImages <= std::min(limits.afterBindStageSampledImages, limits.afterBindSetSampledImages)
        && storageImages <= std::min(limits.afterBindStageStorageImages, limits.afterBindSetStorageImages) && samplers <= std::min(limits.afterBindStageSamplers, limits.afterBindSetSamplers);
}

bool ProvidesInactiveImages(const IrBindingLayout& layout, const DescriptorTargetLimits& limits) {
    for (const auto& binding : layout.descriptors) {
        const auto heap = static_cast<std::uint32_t>(binding.kind);
        if (ImageBindingResourceClass(binding.kind) == ImageResourceClass::None) continue;
        if (((limits.missingPlaceholderHeaps >> (heap - FirstImageBinding)) & 1u) != 0u) return false;
    }
    return true;
}

const IrDescriptorBinding& BindingAllocator::FindBinding(const IrBindingLayout& layout, DescriptorBindingKind kind) const {
    for (const IrDescriptorBinding& binding : layout.descriptors) {
        if (binding.kind == kind) {
            return binding;
        }
    }
    fail("shader binding layout failed: requested descriptor binding kind is not present in the layout");
}

}
