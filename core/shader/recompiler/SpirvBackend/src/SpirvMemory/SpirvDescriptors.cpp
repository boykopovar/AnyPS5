#include "SpirvBackend/SpirvMemory/SpirvDescriptors.hpp"
#include "SpirvBackend/SpirvMemory/SpirvBufferAccess.hpp"
#include "SpirvBackend/SpirvMemory/SpirvTypes.hpp"
#include "SpirvBackend/SpirvMemory/SpirvConstants.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "PipelineSpecialization.hpp"
#include "RuntimeAbi.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <stdexcept>
#include <string>

namespace ShaderRecompiler
{
namespace {

constexpr RdnaImageDimensionInfo ImageDimensions[] = {
    {RdnaImageDimension::Dim1D, spv::Dim1D, 1, 1, 0, 0},
    {RdnaImageDimension::Dim2D, spv::Dim2D, 2, 2, 0, 0},
    {RdnaImageDimension::Dim3D, spv::Dim3D, 3, 3, 0, 0},
    //{RdnaImageDimension::DimCube, spv::DimCube, 3, 2, 0, 0},
    {RdnaImageDimension::Dim1DArray, spv::Dim1D, 2, 1, 1, 0},
    {RdnaImageDimension::Dim2DArray, spv::Dim2D, 3, 2, 1, 0},
    {RdnaImageDimension::Dim2DMsaa, spv::Dim2D, 2, 2, 0, 1},
    {RdnaImageDimension::Dim2DMsaaArray, spv::Dim2D, 3, 2, 1, 1},
};

}

[[noreturn]] void ExitDescriptorBindingFailure(const SpirvEmitterState& state, DescriptorBindingKind kind, std::uint32_t resource, const char* reason) {
    throw std::runtime_error("shader binding resolution failed during SPIR-V emit: hash=" + std::to_string(state.program.Resources().shaderHash) + " stage=" + std::to_string(static_cast<std::uint32_t>(StageOf(state))) + " resource=" + std::to_string(resource) + " binding_kind=" + std::to_string(static_cast<std::uint32_t>(kind)) + " reason=" + reason);
}

std::uint32_t ResourceForDescriptor(const SpirvEmitterState& state, DescriptorBindingKind kind, std::uint32_t resource) {
    for (const auto& descriptor : state.program.Metadata().bindings.descriptors) {
        if (descriptor.kind != kind) {
            continue;
        }
        const auto found = std::find(descriptor.resources.begin(), descriptor.resources.end(), resource);
        if (found == descriptor.resources.end()) {
            ExitDescriptorBindingFailure(state, kind, resource, "resource is absent from descriptor group");
        }
        return static_cast<std::uint32_t>(found - descriptor.resources.begin());
    }
    ExitDescriptorBindingFailure(state, kind, resource, "descriptor group was not allocated");
}

std::uint32_t DescriptorElementPointer(SpirvEmitterState& state, std::uint32_t resultPtrType, std::uint32_t variableId, std::uint32_t arrayIndex, DescriptorBindingKind kind, std::uint32_t resource, const char* variableName) {
    if (variableId == 0) {
        ExitDescriptorBindingFailure(state, kind, resource, variableName);
    }
    const auto pointer = state.module.AllocateId();
    const bool heap = kind == DescriptorBindingKind::Samplers || ImageBindingResourceClass(kind) != ImageResourceClass::None;
    const auto index = heap && !state.runtimeImageHeaps ? state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::DescriptorIndex(static_cast<std::uint32_t>(kind), arrayIndex), arrayIndex) : ConstantU32(state, arrayIndex);
    state.module.AddFunction(spv::OpAccessChain, resultPtrType, pointer, variableId, index);
    return pointer;
}

std::uint32_t RuntimeImageDword(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t member) {
    constexpr auto metadataDwords = sizeof(RuntimeAbi::ResourceMetadata) / sizeof(std::uint32_t);
    const auto first = state.program.Metadata().bindings.ImageMetadataDword();
    return EmitShaderDataDwordLoad(state, first + resource * metadataDwords + member);
}

std::uint32_t RuntimeMipCount(SpirvEmitterState& state, std::uint32_t resource) {
    const auto word = RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 3u);
    const auto first = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, ConstantU32(state, 12u)), 0xfu);
    const auto last = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, ConstantU32(state, 16u)), 0xfu);
    return Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpISub, TypeU32(state), last, first), ConstantU32(state, 1u));
}

std::uint32_t CubeFaceLimit(SpirvEmitterState& state, std::uint32_t resource) {
    if (state.program.Info().images.at(resource).table != NoTable) return ConstantU32(state, 0u);
    if (!state.registrationModules) return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::CubeFaceLimitBase + resource, 0u);
    const auto descriptorDword = offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t);
    const auto typeWord = RuntimeImageDword(state, resource, descriptorDword + 3u);
    const auto word = RuntimeImageDword(state, resource, descriptorDword + 4u);
    const auto type = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), typeWord, ConstantU32(state, 28u)), 0xfu);
    const auto cube = Binary(state, spv::OpIEqual, TypeBool(state), type, ConstantU32(state, static_cast<std::uint32_t>(ImageType::Cube)));
    const auto depth = EmitAndConstant(state, Binary(state, spv::OpBitwiseAnd, TypeU32(state), word, ConstantU32(state, 0x1fffu)), 0x1fffu);
    const auto base = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, ConstantU32(state, 16u)), 0x1fffu);
    const auto span = Binary(state, spv::OpISub, TypeU32(state), depth, base);
    const auto shortRange = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpULessThan, TypeBool(state), base, depth), Binary(state, spv::OpULessThan, TypeBool(state), span, ConstantU32(state, 5u)));
    const auto shortCube = Binary(state, spv::OpLogicalAnd, TypeBool(state), cube, shortRange);
    return Select(state, TypeU32(state), shortCube, Binary(state, spv::OpIAdd, TypeU32(state), span, ConstantU32(state, 1u)), ConstantU32(state, 0u));
}

void DecorateTableNonUniform(SpirvEmitterState& state, std::uint32_t id) {
    if (!state.tableIndexNonUniform && !state.tableAccess.bindless) return;
    state.module.EmitCapability(spv::CapabilityShaderNonUniform);
    state.module.EmitCapability(spv::CapabilitySampledImageArrayNonUniformIndexing);
    if (std::any_of(state.tableImageVariables.begin(), state.tableImageVariables.end(), [](const SpirvTableImageVariable& variable) { return ImageBindingResourceClass(variable.kind) == ImageResourceClass::Storage; })) state.module.EmitCapability(spv::CapabilityStorageImageArrayNonUniformIndexing);
    state.module.AddAnnotation(spv::OpDecorate, id, spv::DecorationNonUniform);
}

std::uint32_t TableStorageImagePointer(SpirvEmitterState& state, DescriptorBindingKind kind, std::uint32_t resource, std::uint32_t pointerType) {
    const auto found = std::find_if(state.tableImageVariables.begin(), state.tableImageVariables.end(), [&](const SpirvTableImageVariable& variable) { return variable.kind == kind; });
    if (found == state.tableImageVariables.end() || !state.tableAccess.active) ExitDescriptorBindingFailure(state, kind, resource, "image storage table array was not emitted for the mode");
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, found->variable, state.tableAccess.element);
    DecorateTableNonUniform(state, pointer);
    return pointer;
}

bool TableModeEmitted(const ImageResource& mode) {
    return RdnaImageDimensionInfoFor(mode.dimension).multisampled == 0u;
}

bool TablePointSampled(const ImageResource& image) {
    return image.numericClass == IrTextureNumericClass::Uint || image.numericClass == IrTextureNumericClass::Sint || image.conversionFormat != IrBufferFormat::Invalid || image.depthBits;
}

std::uint32_t ImageScalarType(SpirvEmitterState& state, IrTextureNumericClass numericClass) {
    switch (numericClass) {
    case IrTextureNumericClass::Float: return TypeF32(state);
    case IrTextureNumericClass::Uint: return TypeU32(state);
    case IrTextureNumericClass::Sint: return TypeI32(state);
    case IrTextureNumericClass::Unsupported: break;
    }
    FailEmit("invalid image numeric class");
}

std::uint32_t ImageVectorType(SpirvEmitterState& state, IrTextureNumericClass numericClass, std::uint32_t components) {
    return state.module.Type(spv::OpTypeVector, ImageScalarType(state, numericClass), components);
}

std::uint32_t ImageType(SpirvEmitterState& state, const ImageResource& image) {
    std::uint32_t sampled = 0;
    std::uint32_t format = spv::ImageFormatUnknown;
    const bool lockedAtomic64 = image.atomic64 && state.requirements.imageAtomicLocks;
    if (image.resourceClass == ImageResourceClass::Sampled) {
        if (image.atomic) {
            FailEmit("sampled image cannot be atomic");
        }
        sampled = 1;
    } else if (image.resourceClass == ImageResourceClass::Storage) {
        if (image.numericClass == IrTextureNumericClass::Sint || image.numericClass == IrTextureNumericClass::Unsupported) {
            FailEmit("storage image numeric class is not supported");
        }
        sampled = 2;
        if (image.atomic) {
            if (image.numericClass != IrTextureNumericClass::Uint) {
                FailEmit("atomic storage image must be uint");
            }
            if (NarrowImageAtomicBits(image) == 0u) format = lockedAtomic64 ? spv::ImageFormatRg32ui : image.atomic64 ? spv::ImageFormatR64ui : spv::ImageFormatR32ui;
        }
    } else {
        FailEmit("invalid image resource class");
    }
    const auto& info = RdnaImageDimensionInfoFor(image.dimension);
    if (info.multisampled != 0u) {
        if (sampled == 2u) {
            if (std::ranges::find(state.supportedCapabilities, spv::CapabilityStorageImageMultisample) == state.supportedCapabilities.end()) FailEmit("storage image multisampling is unavailable on the target device");
            state.module.EmitCapability(spv::CapabilityStorageImageMultisample);
            if (info.arrayed != 0u) state.module.EmitCapability(spv::CapabilityImageMSArray);
        }
    }
    const auto scalar = image.atomic64 && !lockedAtomic64 ? TypeScalarU64(state) : ImageScalarType(state, image.numericClass);
    return state.module.Type(spv::OpTypeImage, scalar, info.spirvDimension, image.depthCompare ? 1u : 0u, info.arrayed, info.multisampled, sampled, format);
}

std::uint32_t ImageViewSizeType(SpirvEmitterState& state, RdnaImageDimension dimension) {
    switch (RdnaImageDimensionInfoFor(dimension).coordinateComponents) {
    case 1u: return TypeU32(state);
    case 2u: return TypeU32Vector(state, 2);
    case 3u: return TypeU32Vector(state, 3);
    default: FailEmit("image view size component count is invalid");
    }
}

std::uint32_t LoadSampledImageDescriptor(SpirvEmitterState& state, std::uint32_t resource) {
    const auto& imageResource = state.runtimeImage != nullptr ? *state.runtimeImage : state.program.Info().images.at(resource);
    if (imageResource.resourceClass != ImageResourceClass::Sampled) {
        FailEmit("sampled image descriptor requested for a non-sampled image");
    }
    const auto kind = DescriptorBindingForImage(imageResource);
    const auto imageType = ImageType(state, imageResource);
    const auto pointerType = state.module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, imageType);
    if (imageResource.table != NoTable) {
        const auto& variables = state.tableAccess.bindless ? state.bindlessImageVariables : state.tableImageVariables;
        const auto found = std::find_if(variables.begin(), variables.end(), [&](const SpirvTableImageVariable& variable) { return variable.kind == kind; });
        if (found == variables.end() || !state.tableAccess.active) ExitDescriptorBindingFailure(state, kind, resource, "image table array was not emitted for the mode");
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, found->variable, state.tableAccess.element);
        if (!state.tableAccess.uniform) DecorateTableNonUniform(state, pointer);
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, imageType, image, pointer);
        if (!state.tableAccess.uniform) DecorateTableNonUniform(state, image);
        return image;
    }
    const auto arrayIndex = ResourceForDescriptor(state, kind, resource);
    const auto variable = state.imageVariables.at(ImageBindingIndex(kind));
    if (variable == 0) {
        ExitDescriptorBindingFailure(state, kind, resource, "sampled image descriptor array was not emitted");
    }
    const auto pointer = DescriptorElementPointer(state, pointerType, variable, arrayIndex, kind, resource, "sampled image descriptor array was not emitted");
    const auto image = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, imageType, image, pointer);
    return image;
}

std::uint32_t LoadSamplerDescriptor(SpirvEmitterState& state, std::uint32_t sampler) {
    const auto& samplerResource = state.program.Info().samplers.at(sampler);
    const auto& image = state.runtimeImage;
    const bool table = samplerResource.table != NoTable || (image != nullptr && image->table != NoTable);
    const bool point = image != nullptr && (table ? TablePointSampled(*image) : (image->numericClass == IrTextureNumericClass::Uint || image->numericClass == IrTextureNumericClass::Sint || image->conversionFormat != IrBufferFormat::Invalid || image->depthBits));
    const auto samplerType = state.module.Type(spv::OpTypeSampler);
    const auto pointerType = state.module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, samplerType);
    if (state.tableAccess.bindless) {
        if (state.bindlessSamplerVariable == 0 || !state.tableAccess.active) ExitDescriptorBindingFailure(state, DescriptorBindingKind::SamplerTable, sampler, "bindless sampler array was not emitted");
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, state.bindlessSamplerVariable, state.tableAccess.samplerElement);
        DecorateTableNonUniform(state, pointer);
        const auto loaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, samplerType, loaded, pointer);
        DecorateTableNonUniform(state, loaded);
        return loaded;
    }
    if (samplerResource.table != NoTable) {
        if (state.tableSamplerVariable == 0 || !state.tableAccess.active) ExitDescriptorBindingFailure(state, DescriptorBindingKind::SamplerTable, sampler, "sampler table array was not emitted");
        const bool integerImage = image != nullptr && (image->numericClass == IrTextureNumericClass::Uint || image->numericClass == IrTextureNumericClass::Sint);
        std::uint32_t offsetId = 0;
        if (integerImage && state.tableAccess.samplerHasIntegerBorder != 0u) {
            offsetId = state.module.AllocateId();
            state.module.AddFunction(spv::OpSelect, TypeU32(state), offsetId, state.tableAccess.samplerHasIntegerBorder, ConstantU32(state, 4u), ConstantU32(state, 1u));
        } else {
            const std::uint32_t offset = integerImage ? 1u : ((image != nullptr && image->depthCompare ? 2u : 0u) + (point ? 1u : 0u));
            offsetId = ConstantU32(state, offset);
        }
        const auto element = Binary(state, spv::OpIAdd, TypeU32(state), state.tableAccess.samplerElement, offsetId);
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, state.tableSamplerVariable, element);
        DecorateTableNonUniform(state, pointer);
        const auto loaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, samplerType, loaded, pointer);
        DecorateTableNonUniform(state, loaded);
        return loaded;
    }
    const auto arrayIndex = ResourceForDescriptor(state, DescriptorBindingKind::Samplers, sampler) + (point ? 1u : 0u);
    const auto pointer = DescriptorElementPointer(state, pointerType, state.samplerVariable, arrayIndex, DescriptorBindingKind::Samplers, sampler, "sampler descriptor array was not emitted");
    const auto samplerId = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, samplerType, samplerId, pointer);
    return samplerId;
}

std::uint32_t MakeSampledImage(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t sampler) {
    const auto& imageResource = state.runtimeImage != nullptr ? *state.runtimeImage : state.program.Info().images.at(resource);
    const auto image = LoadSampledImageDescriptor(state, resource);
    const auto samplerId = LoadSamplerDescriptor(state, sampler);
    const auto sampledImage = state.module.AllocateId();
    const auto sampledType = state.module.Type(spv::OpTypeSampledImage, ImageType(state, imageResource));
    state.module.AddFunction(spv::OpSampledImage, sampledType, sampledImage, image, samplerId);
    if ((imageResource.table != NoTable && !state.tableAccess.uniform) || state.program.Info().samplers.at(sampler).table != NoTable) DecorateTableNonUniform(state, sampledImage);
    return sampledImage;
}

std::uint32_t StorageImageDescriptorPointer(SpirvEmitterState& state, std::uint32_t resource) {
    const auto& image = state.runtimeImage != nullptr ? *state.runtimeImage : state.program.Info().images.at(resource);
    if (image.resourceClass != ImageResourceClass::Storage) {
        FailEmit("storage image descriptor requested for a non-storage image");
    }
    const auto kind = DescriptorBindingForImage(image);
    const auto pointerType = state.module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, ImageType(state, image));
    if (image.table != NoTable) return TableStorageImagePointer(state, kind, resource, pointerType);
    const auto arrayIndex = ResourceForDescriptor(state, kind, resource);
    const auto variable = state.imageVariables.at(ImageBindingIndex(kind));
    return DescriptorElementPointer(state, pointerType, variable, arrayIndex, kind, resource, "storage image descriptor array was not emitted");
}

std::uint32_t EmitStorageImageRead(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t coord, std::uint32_t sample) {
    const auto& image = state.program.Info().images.at(resource);
    if (image.resourceClass != ImageResourceClass::Storage || image.table != NoTable || image.mipMode == ImageMipMode::DynamicStorage || image.atomic) {
        FailEmit("storage image read requested for an image that is not one plain storage descriptor");
    }
    if (std::ranges::find(state.supportedCapabilities, spv::CapabilityStorageImageReadWithoutFormat) == state.supportedCapabilities.end()) FailEmit("storage image reads without a format are unavailable on the target device");
    state.module.EmitCapability(spv::CapabilityStorageImageReadWithoutFormat);
    const auto imageType = ImageType(state, image);
    const auto descriptor = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, imageType, descriptor, StorageImageDescriptorPointer(state, resource));
    const auto texel = state.module.AllocateId();
    const auto texelType = ImageVectorType(state, image.numericClass, 4u);
    if (RdnaImageDimensionInfoFor(image.dimension).multisampled != 0u) {
        if (sample == 0u) FailEmit("multisampled storage image read requires a sample");
        state.module.AddFunction(spv::OpImageRead, texelType, texel, descriptor, coord, spv::ImageOperandsSampleMask, sample);
    } else {
        state.module.AddFunction(spv::OpImageRead, texelType, texel, descriptor, coord);
    }
    return texel;
}

void EmitStorageImageWrite(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t mipLod, std::uint32_t coord, std::uint32_t texel, std::uint32_t sample) {
    const auto& image = state.runtimeImage != nullptr ? *state.runtimeImage : state.program.Info().images.at(resource);
    if (image.resourceClass != ImageResourceClass::Storage) {
        FailEmit("storage image write requested for a non-storage image");
    }
    if (!image.atomic) {
        state.module.EmitCapability(spv::CapabilityStorageImageWriteWithoutFormat);
    }
    const auto kind = DescriptorBindingForImage(image);
    const auto imageType = ImageType(state, image);
    const auto pointerType = state.module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, imageType);
    if (image.table != NoTable) {
        if (RdnaImageDimensionInfoFor(image.dimension).multisampled != 0u) FailEmit("an image table store to a multisampled image is not implemented");
        if (image.mipMode != ImageMipMode::DynamicStorage) {
            const auto descriptor = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, imageType, descriptor, TableStorageImagePointer(state, kind, resource, pointerType));
            DecorateTableNonUniform(state, descriptor);
            state.module.AddFunction(spv::OpImageWrite, descriptor, coord, texel);
            return;
        }
        const auto found = std::find_if(state.tableImageVariables.begin(), state.tableImageVariables.end(), [&](const SpirvTableImageVariable& variable) { return variable.kind == kind; });
        if (found == state.tableImageVariables.end() || !state.tableAccess.active) ExitDescriptorBindingFailure(state, kind, resource, "image storage table array was not emitted for the mode");
        const auto u32 = TypeU32(state);
        const auto first = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, state.tableAccess.dword3, ConstantU32(state, 12u)), 0xfu);
        const auto last = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, state.tableAccess.dword3, ConstantU32(state, 16u)), 0xfu);
        const auto count = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpISub, u32, last, first), ConstantU32(state, 1u));
        const bool nonUniformStorage = std::ranges::find(state.supportedCapabilities, spv::CapabilityStorageImageArrayNonUniformIndexing) != state.supportedCapabilities.end();
        if (nonUniformStorage) {
            const auto active = Binary(state, spv::OpULessThan, TypeBool(state), mipLod, count);
            const auto writeLabel = state.module.AllocateId();
            const auto mergeLabel = state.module.AllocateId();
            state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
            state.module.AddFunction(spv::OpBranchConditional, active, writeLabel, mergeLabel);
            EmitLabel(state, writeLabel);
            state.module.EmitCapability(spv::CapabilityShaderNonUniform);
            state.module.EmitCapability(spv::CapabilityStorageImageArrayNonUniformIndexing);
            const auto index = Binary(state, spv::OpIAdd, u32, state.tableAccess.element, mipLod);
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, found->variable, index);
            state.module.AddAnnotation(spv::OpDecorate, pointer, spv::DecorationNonUniform);
            const auto descriptor = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, imageType, descriptor, pointer);
            state.module.AddAnnotation(spv::OpDecorate, descriptor, spv::DecorationNonUniform);
            state.module.AddFunction(spv::OpImageWrite, descriptor, coord, texel);
            state.module.AddFunction(spv::OpBranch, mergeLabel);
            EmitLabel(state, mergeLabel);
            return;
        }
        const auto mergeLabel = state.module.AllocateId();
        std::vector<std::uint32_t> labels(RuntimeAbi::StorageMipSlots);
        std::vector<std::uint32_t> words{spv::OpSwitch, mipLod, mergeLabel};
        for (std::uint32_t mip = 0; mip < RuntimeAbi::StorageMipSlots; mip++) {
            labels[mip] = state.module.AllocateId();
            words.push_back(mip);
            words.push_back(labels[mip]);
        }
        state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
        state.module.AddFunction(std::span<const std::uint32_t>(words));
        for (std::uint32_t mip = 0; mip < RuntimeAbi::StorageMipSlots; mip++) {
            EmitLabel(state, labels[mip]);
            const auto active = Binary(state, spv::OpULessThan, TypeBool(state), ConstantU32(state, mip), count);
            const auto writeLabel = state.module.AllocateId();
            const auto nextLabel = state.module.AllocateId();
            state.module.AddFunction(spv::OpSelectionMerge, nextLabel, spv::SelectionControlMaskNone);
            state.module.AddFunction(spv::OpBranchConditional, active, writeLabel, nextLabel);
            EmitLabel(state, writeLabel);
            const auto index = mip == 0u ? state.tableAccess.element : Binary(state, spv::OpIAdd, u32, state.tableAccess.element, ConstantU32(state, mip));
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, found->variable, index);
            DecorateTableNonUniform(state, pointer);
            const auto descriptor = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, imageType, descriptor, pointer);
            DecorateTableNonUniform(state, descriptor);
            state.module.AddFunction(spv::OpImageWrite, descriptor, coord, texel);
            state.module.AddFunction(spv::OpBranch, nextLabel);
            EmitLabel(state, nextLabel);
            state.module.AddFunction(spv::OpBranch, mergeLabel);
        }
        EmitLabel(state, mergeLabel);
        return;
    }
    const auto arrayIndex = ResourceForDescriptor(state, kind, resource);
    const auto variable = state.imageVariables.at(ImageBindingIndex(kind));
    const auto loadAt = [&](std::uint32_t index) {
        const auto pointer = DescriptorElementPointer(state, pointerType, variable, index, kind, resource, "storage image descriptor array was not emitted");
        const auto descriptor = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, imageType, descriptor, pointer);
        return descriptor;
    };
    if (RdnaImageDimensionInfoFor(image.dimension).multisampled != 0u) {
        if (sample == 0u || image.mipMode == ImageMipMode::DynamicStorage) FailEmit("multisampled storage image requires a sample and cannot have mip levels");
        state.module.AddFunction(spv::OpImageWrite, loadAt(arrayIndex), coord, texel, spv::ImageOperandsSampleMask, sample);
        return;
    }
    if (image.mipMode != ImageMipMode::DynamicStorage) {
        state.module.AddFunction(spv::OpImageWrite, loadAt(arrayIndex), coord, texel);
        return;
    }
    if (image.mipCount == 0u) {
        ExitDescriptorBindingFailure(state, kind, resource, "dynamic storage image has no mip descriptors");
    }
    const auto count = state.registrationModules ? RuntimeMipCount(state, resource) : state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::MipCountBase + resource, image.mipCount);
    const auto mergeLabel = state.module.AllocateId();
    std::vector<std::uint32_t> labels(image.mipCount);
    std::vector<std::uint32_t> words{spv::OpSwitch, mipLod, mergeLabel};
    for (std::uint32_t mip = 0; mip < image.mipCount; mip++) {
        labels[mip] = state.module.AllocateId();
        words.push_back(mip);
        words.push_back(labels[mip]);
    }
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(std::span<const std::uint32_t>(words));
    for (std::uint32_t mip = 0; mip < image.mipCount; mip++) {
        EmitLabel(state, labels[mip]);
        const auto active = Binary(state, spv::OpULessThan, TypeBool(state), ConstantU32(state, mip), count);
        const auto writeLabel = state.module.AllocateId();
        const auto nextLabel = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelectionMerge, nextLabel, spv::SelectionControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, active, writeLabel, nextLabel);
        EmitLabel(state, writeLabel);
        state.module.AddFunction(spv::OpImageWrite, loadAt(arrayIndex + mip), coord, texel);
        state.module.AddFunction(spv::OpBranch, nextLabel);
        EmitLabel(state, nextLabel);
        state.module.AddFunction(spv::OpBranch, mergeLabel);
    }
    EmitLabel(state, mergeLabel);
}

const RdnaImageDimensionInfo& RdnaImageDimensionInfoFor(RdnaImageDimension dimension) {
    for (const auto& info : ImageDimensions) {
        if (info.dimension == dimension) {
            return info;
        }
    }
    FailEmit("image dimension " + std::to_string(static_cast<std::uint32_t>(dimension)) + " is invalid");
}

}
