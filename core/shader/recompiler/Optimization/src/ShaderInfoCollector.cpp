#include "Optimization/ShaderInfoCollector.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace ShaderRecompiler {
namespace {

[[noreturn]] void Fail(const std::string& message) {
    throw std::runtime_error("shader info collection failed: " + message);
}

void AddInput(ShaderInfo& info, StageInputKind kind, std::uint32_t location, std::uint32_t components, std::string name, bool perVertex = false) {
    const auto input = std::ranges::find_if(info.inputs, [kind, location](const StageInput& value) {
        return value.kind == kind && value.location == location;
    });
    if (input == info.inputs.end()) {
        info.inputs.push_back(StageInput {kind, location, components, std::move(name), perVertex});
    } else {
        input->componentCount = std::max(input->componentCount, components);
        input->perVertex = input->perVertex || perVertex;
    }
}

bool HasOutput(const ShaderInfo& info, StageOutputKind kind, std::uint32_t index) {
    return std::ranges::any_of(info.outputs, [kind, index](const StageOutput& output) {
        return output.kind == kind && output.index == index;
    });
}

void AddOutput(ShaderInfo& info, StageOutputKind kind, std::uint32_t index, std::uint32_t location, std::string name) {
    if (!HasOutput(info, kind, index)) {
        info.outputs.push_back(StageOutput {kind, index, location, std::move(name)});
    }
}

void ValidateOptions(const IrProgram& program, ShaderStageInputInfo inputInfo) {
    switch (program.Resources().stage) {
        case IrShaderStage::Vertex:
        case IrShaderStage::Local:
        case IrShaderStage::TessellationControl:
        case IrShaderStage::TessellationEvaluation:
        case IrShaderStage::Mesh:
            if (inputInfo.vertex == nullptr) {
                return Fail("vertex shader has no input metadata");
            }
            if (inputInfo.vertex->resourcesNum < 0 || inputInfo.vertex->resourcesNum > ShaderVertexInputInfo::MaxResources) {
                return Fail("vertex resource count is out of range");
            }
            return;
        case IrShaderStage::Pixel:
            if (inputInfo.pixel == nullptr) {
                return Fail("pixel shader has no input metadata");
            }
            if (inputInfo.pixel->inputNum > std::size(inputInfo.pixel->interpolatorSettings)) {
                return Fail("pixel input count is out of range");
            }
            return;
        case IrShaderStage::Compute:
            if (inputInfo.compute == nullptr) {
                return Fail("compute shader has no input metadata");
            }
            if (inputInfo.compute->threadIdsNum < 0 || inputInfo.compute->threadIdsNum > 3) {
                return Fail("compute thread ID count is out of range");
            }
            return;
        default:
            return Fail("unsupported shader stage for info collection");
    }
}

void EnsurePixelInterpolatorCoverage(const IrProgram& program, ShaderPixelInputInfo& pixel) {
    std::uint32_t needed = pixel.inputNum;
    const auto consider = [&](std::uint32_t attribute) {
        if (attribute < 32u && attribute + 1u > needed) needed = attribute + 1u;
    };
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            switch (inst->Opcode()) {
                case IrOpcode::GetAttribute:
                case IrOpcode::GetInterpolationParameter:
                case IrOpcode::GetInterpolationParameterF16:
                case IrOpcode::InterpolateHostP1:
                case IrOpcode::InterpolateHostP2: {
                    const IrValue* attribute = inst->Argument(0)->Resolve();
                    if (attribute->HasImmediate() && attribute->Type() == IrType::U32) consider(attribute->ImmediateU32());
                    break;
                }
                default:
                    break;
            }
        }
    }
    if (needed <= pixel.inputNum) return;
    for (std::uint32_t input = pixel.inputNum; input < needed; ++input) {
        pixel.interpolatorSettings[input] = 0x20u;
    }
    pixel.inputNum = needed;
}

void ValidateValueReferences(const IrProgram& program, ShaderStageInputInfo inputInfo) {
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            switch (inst->Opcode()) {
                case IrOpcode::GetAttribute: {
                    const IrValue* attribute = inst->Argument(0)->Resolve();
                    const IrValue* channel = inst->Argument(1)->Resolve();
                    if (!attribute->HasImmediate() || attribute->Type() != IrType::U32 || !channel->HasImmediate() || channel->Type() != IrType::U32) {
                        return Fail("typed attribute reference is not constant");
                    }
                    const auto stage = program.Resources().stage;
                    if ((stage == IrShaderStage::Vertex || stage == IrShaderStage::Local) &&
                        (channel->ImmediateU32() >= 4u || attribute->ImmediateU32() >= static_cast<std::uint32_t>(inputInfo.vertex->resourcesNum))) {
                        return Fail("vertex input reference is out of range");
                    }
                    if (stage == IrShaderStage::Pixel && (channel->ImmediateU32() >= 4u || attribute->ImmediateU32() >= inputInfo.pixel->inputNum)) {
                        return Fail("pixel input reference is out of range");
                    }
                    break;
                }
                case IrOpcode::GetInterpolationParameter: {
                    const IrValue* input = inst->Argument(0)->Resolve();
                    const IrValue* component = inst->Argument(1)->Resolve();
                    const IrValue* mode = inst->Argument(2)->Resolve();
                    if (program.Resources().stage != IrShaderStage::Pixel || !input->HasImmediate() || input->Type() != IrType::U32 ||
                        !component->HasImmediate() || component->Type() != IrType::U32 || !mode->HasImmediate() || mode->Type() != IrType::U32) {
                        return Fail("interpolation parameter reference is invalid");
                    }
                    if (input->ImmediateU32() >= inputInfo.pixel->inputNum || component->ImmediateU32() >= 4u || mode->ImmediateU32() >= 3u) {
                        return Fail("interpolation parameter reference is out of range (attribute " + std::to_string(input->ImmediateU32()) + " component " + std::to_string(component->ImmediateU32()) + " mode " + std::to_string(mode->ImmediateU32()) + ", " + std::to_string(inputInfo.pixel->inputNum) + " inputs)");
                    }
                    break;
                }
                case IrOpcode::GetInterpolationParameterF16: {
                    const IrValue* input = inst->Argument(0)->Resolve();
                    const IrValue* component = inst->Argument(1)->Resolve();
                    const IrValue* mode = inst->Argument(2)->Resolve();
                    const IrValue* high = inst->Argument(3)->Resolve();
                    if (program.Resources().stage != IrShaderStage::Pixel || !input->HasImmediate() || input->Type() != IrType::U32 || !component->HasImmediate() || component->Type() != IrType::U32 ||
                        !mode->HasImmediate() || mode->Type() != IrType::U32 || !high->HasImmediate() || high->Type() != IrType::U32) {
                        return Fail("16-bit interpolation parameter reference is invalid");
                    }
                    if (input->ImmediateU32() >= inputInfo.pixel->inputNum || component->ImmediateU32() >= 4u || mode->ImmediateU32() >= 3u || high->ImmediateU32() >= 2u) {
                        return Fail("16-bit interpolation parameter reference is out of range");
                    }
                    break;
                }
                case IrOpcode::GetBuiltin: {
                    const IrValue* kindValue = inst->Argument(0)->Resolve();
                    const IrValue* componentValue = inst->Argument(1)->Resolve();
                    if (!kindValue->HasImmediate() || kindValue->Type() != IrType::U32 || !componentValue->HasImmediate() || componentValue->Type() != IrType::U32) {
                        return Fail("typed builtin reference is not constant");
                    }
                    const auto kind = static_cast<StageInputKind>(kindValue->ImmediateU32());
                    const auto component = componentValue->ImmediateU32();
                    switch (kind) {
                        case StageInputKind::PackedAncillary: {
                            std::string uses;
                            for (const IrValue* user : inst->Uses()) {
                                uses += uses.empty() ? " (used by " : ", ";
                                uses += IrOpcodeName(user->Opcode());
                                for (std::size_t i = 1; i < user->ArgumentCount(); ++i) {
                                    const IrValue* argument = user->Argument(i)->Resolve();
                                    uses += argument->HasImmediate() && argument->Type() == IrType::U32 ? " " + std::to_string(argument->ImmediateU32()) : " ?";
                                }
                            }
                            return Fail("packed pixel ancillary input has an unsupported live use" + uses + (uses.empty() ? "" : ")"));
                        }
                        case StageInputKind::Layer:
                        case StageInputKind::SampleId:
                        case StageInputKind::SampleMask:
                        case StageInputKind::RasterPrimitive:
                        case StageInputKind::LayerExported:
                            if (program.Resources().stage != IrShaderStage::Pixel || component != 0u) {
                                return Fail("typed pixel scalar input is invalid");
                            }
                            break;
                        case StageInputKind::VertexIndex:
                        case StageInputKind::InstanceIndex:
                        case StageInputKind::BaseInstance:
                        case StageInputKind::InvocationId:
                        case StageInputKind::PrimitiveId:
                        case StageInputKind::FrontFacing:
                        case StageInputKind::HelperInvocation:
                        case StageInputKind::LocalInvocationIndex:
                            if (component != 0u) {
                                return Fail("typed scalar builtin component is out of range");
                            }
                            break;
                        case StageInputKind::FragCoord:
                            if (component >= 4u) {
                                return Fail("typed fragment-coordinate component is out of range");
                            }
                            break;
                        case StageInputKind::BaryCoordSmooth:
                        case StageInputKind::BaryCoordNoPerspective:
                            if (component >= 2u) {
                                return Fail("typed barycentric component is out of range");
                            }
                            break;
                        case StageInputKind::BaryCoordSmoothCenter:
                        case StageInputKind::BaryCoordNoPerspectiveCenter:
                        case StageInputKind::BaryCoordSmoothSample:
                        case StageInputKind::BaryCoordNoPerspectiveSample:
                            if (program.Resources().stage != IrShaderStage::Pixel || component >= 2u) {
                                return Fail("typed offset barycentric input is invalid");
                            }
                            break;
                        case StageInputKind::TessCoord:
                        case StageInputKind::WorkgroupId:
                        case StageInputKind::LocalInvocationId:
                        case StageInputKind::GlobalInvocationId:
                        case StageInputKind::DispatchThreadLimit:
                            if (component >= 3u) {
                                return Fail("typed invocation builtin component is out of range");
                            }
                            break;
                        case StageInputKind::Parameter:
                        default:
                            return Fail("typed builtin kind is invalid");
                    }
                    break;
                }
                case IrOpcode::SetAttribute: {
                    const auto index = inst->Flags<ExportFlags>().index;
                    if (index >= program.Metadata().exportInfo.size()) {
                        return Fail("typed export metadata index is out of range");
                    }
                    const auto& exportInfo = program.Metadata().exportInfo[index];
                    const auto stage = program.Resources().stage;
                    if (exportInfo.kind == ExportTargetKind::Position && exportInfo.index != 0u && exportInfo.en != 0u &&
                        stage != IrShaderStage::Vertex && stage != IrShaderStage::Mesh && stage != IrShaderStage::TessellationEvaluation) {
                        return Fail("auxiliary position export requires a vertex, mesh, or tessellation evaluation shader");
                    }
                    break;
                }
                default:
                    break;
            }
        }
    }
}

void CollectVertexInputs(const IrProgram& program, const ShaderVertexInputInfo* vertex, ShaderInfo& info) {
    AddInput(info, StageInputKind::VertexIndex, 0, 1, "gl_VertexIndex");
    AddInput(info, StageInputKind::InstanceIndex, 0, 1, "gl_InstanceIndex");
    std::array<std::uint32_t, ShaderVertexInputInfo::MaxResources> usedComponents {};
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == IrOpcode::GetAttribute) {
                const auto attribute = inst->Argument(0)->Resolve()->ImmediateU32();
                const auto channel = inst->Argument(1)->Resolve()->ImmediateU32();
                usedComponents[attribute] = std::max(usedComponents[attribute], inst->Flags<std::uint32_t>() == 1u ? 4u : channel + 1u);
            }
        }
    }
    for (std::uint32_t attribute = 0; attribute < static_cast<std::uint32_t>(vertex->resourcesNum); attribute++) {
        if (usedComponents[attribute] != 0u) {
            AddInput(info, StageInputKind::Parameter, attribute, usedComponents[attribute], "in_attr_" + std::to_string(attribute));
        }
    }
}

bool IsPixelParameterCustom(const ShaderPixelInputInfo& pixel, std::uint32_t input) {
    return pixel.InputIsCustom(input);
}

bool IsPixelParameterFlat(const ShaderPixelInputInfo& pixel, std::uint32_t input) {
    constexpr std::uint32_t flatShadeBit = 0x00000400u;
    return input < pixel.inputNum && (pixel.interpolatorSettings[input] & flatShadeBit) != 0u && !IsPixelParameterCustom(pixel, input);
}

void CollectPixelInputs(const IrProgram& program, const ShaderPixelInputInfo* pixel, ShaderInfo& info) {
    if (pixel->HasPositionInput() || pixel->psDitheredAlphaToCoverage || pixel->QuadMasked() || pixel->SampleLocationsVary() || pixel->ReordersSamples()) {
        AddInput(info, StageInputKind::FragCoord, 0, 4, "gl_FragCoord");
    }
    if (pixel->psFrontFace) {
        AddInput(info, StageInputKind::FrontFacing, 0, 1, "gl_FrontFacing");
    }
    std::array<bool, 32> read {};
    std::array<bool, 32> perVertex {};
    std::array<bool, 32> interpolated {};
    std::array<bool, 32> halfRead {};
    std::array<bool, 32> readsP10 {};
    std::array<bool, 32> readsP20 {};
    const auto flat = [&](std::uint32_t input) {
        return IsPixelParameterFlat(*pixel, input) || (input < 32u && (program.Metadata().pixelFirstVertexInputs >> input & 1u) != 0u);
    };
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == IrOpcode::GetAttribute) {
                const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
                if (IsPixelParameterCustom(*pixel, input)) {
                    throw std::runtime_error("pixel input " + std::to_string(input) + " passes its vertices through unchanged but is read with v_interp_p1/p2");
                }
                read[input] = true;
                interpolated[input] = true;
                if (program.Metadata().pixelIteratesSamples && input < 32u && (program.Metadata().pixelSampleInputs >> input & 1u) != 0u) AddInput(info, StageInputKind::SampleId, 0, 1, "gl_SampleID");
            } else if (inst->Opcode() == IrOpcode::GetInterpolationParameter) {
                const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
                const auto mode = inst->Argument(2)->Resolve()->ImmediateU32();
                read[input] = true;
                readsP10[input] = readsP10[input] || mode == 0u;
                readsP20[input] = readsP20[input] || mode == 1u;
                perVertex[input] = perVertex[input] || (readsP10[input] && readsP20[input]) || !flat(input);
            } else if (inst->Opcode() == IrOpcode::GetInterpolationParameterF16) {
                const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
                const bool high = inst->Argument(3)->Resolve()->ImmediateU32() != 0u;
                if (pixel->InputIsPointSprite(input)) {
                    throw std::runtime_error("16-bit pixel input " + std::to_string(input) + " takes point sprite coordinates, which is not implemented");
                }
                if (!pixel->InputHalfIsDefault(input, high)) {
                    read[input] = true;
                    perVertex[input] = true;
                    halfRead[input] = true;
                }
            }
        }
    }
    const auto& metadata = program.Metadata();
    const auto linear = [&](std::uint32_t input) {
        return pixel->InputIsLinear(input, metadata.pixelLinearInputs, metadata.pixelPerspectiveInputs);
    };
    const auto interpolation = [&](std::uint32_t input) {
        return flat(input) ? 2u : linear(input) ? 1u : 0u;
    };
    constexpr std::uint32_t unassigned = std::numeric_limits<std::uint32_t>::max();
    std::array<std::uint32_t, 32> slotInterpolation {};
    slotInterpolation.fill(unassigned);
    std::array<bool, 32> slotPerVertex {};
    for (std::uint32_t input = 0; input < pixel->inputNum; input++) {
        if (!read[input] || (pixel->InputIsDefault(input) && !halfRead[input]) || pixel->InputIsWholePointSprite(input)) {
            continue;
        }
        const auto slot = pixel->InputSlot(input);
        if (slotInterpolation[slot] == unassigned) {
            slotInterpolation[slot] = interpolation(input);
        } else if (slotInterpolation[slot] != interpolation(input)) {
            slotPerVertex[slot] = true;
        }
        slotPerVertex[slot] = slotPerVertex[slot] || perVertex[input];
    }
    bool pointCoord = false;
    for (std::uint32_t input = 0; input < pixel->inputNum; input++) {
        if (!read[input] || !pixel->InputIsPointSprite(input)) continue;
        if (pixel->InputIsDefault(input) || pixel->InputIsCustom(input) || IsPixelParameterFlat(*pixel, input)) {
            throw std::runtime_error("pixel input " + std::to_string(input) + " takes point sprite coordinates and is flat, custom or a default value, which is not implemented");
        }
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto select = pixel->PointSpriteSelect(component);
            if (select > 4u) throw std::runtime_error("SPI_INTERP_CONTROL_0 selects reserved point sprite override " + std::to_string(select));
            pointCoord = pointCoord || select == 2u || select == 3u;
        }
    }
    if (pointCoord) {
        AddInput(info, StageInputKind::PointCoord, 0, 2, "gl_PointCoord");
    }
    bool smooth = false;
    bool noPerspective = false;
    for (std::uint32_t input = 0; input < pixel->inputNum; input++) {
        if (!read[input] || (pixel->InputIsDefault(input) && !halfRead[input]) || pixel->InputIsWholePointSprite(input)) {
            continue;
        }
        const bool flatAlias = program.Metadata().barycentricEmulation &&
            IsPixelParameterFlat(*pixel, input) && !perVertex[input];
        const bool vertexInput = !flatAlias && slotPerVertex[pixel->InputSlot(input)];
        AddInput(info, StageInputKind::Parameter, input, 4, "in_param_" + std::to_string(input), vertexInput);
        if (vertexInput && interpolated[input] && !IsPixelParameterFlat(*pixel, input)) {
            (linear(input) ? noPerspective : smooth) = true;
        }
    }
    if (smooth) {
        AddInput(info, StageInputKind::BaryCoordSmooth, 0, 3, "gl_BaryCoordKHR");
    }
    if (noPerspective) {
        AddInput(info, StageInputKind::BaryCoordNoPerspective, 0, 3, "gl_BaryCoordNoPerspKHR");
    }
}

void CollectComputeInputs(const ShaderComputeInputInfo* compute, ShaderInfo& info) {
    if (compute->groupId[0] || compute->groupId[1] || compute->groupId[2]) {
        AddInput(info, StageInputKind::WorkgroupId, 0, 3, "gl_WorkGroupID");
    }
    if (compute->threadIdsNum > 0) {
        AddInput(info, StageInputKind::LocalInvocationId, 0, 3, "gl_LocalInvocationID");
    }
    if (compute->threadIdsNum > 0 || compute->tgSizeEn) {
        AddInput(info, StageInputKind::LocalInvocationIndex, 0, 1, "gl_LocalInvocationIndex");
    }
}

bool OwnControlPointWrite(const IrValue& inst) {
    if (inst.Opcode() != IrOpcode::SetTessellationAttribute) return false;
    const auto kind = static_cast<TessellationAttribute>(inst.Argument(0)->ImmediateU32());
    return kind == TessellationAttribute::ControlOutput || kind == TessellationAttribute::ControlShared;
}

void CollectBuiltinInputs(const IrProgram& program, ShaderInfo& info) {
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (program.Resources().stage == IrShaderStage::TessellationControl && (inst->Opcode() == IrOpcode::LaneId || OwnControlPointWrite(*inst))) {
                AddInput(info, StageInputKind::InvocationId, 0, 1, "gl_InvocationID");
            }
            if (inst->Opcode() != IrOpcode::GetBuiltin) {
                continue;
            }
            const auto kind = static_cast<StageInputKind>(inst->Argument(0)->Resolve()->ImmediateU32());
            switch (kind) {
                case StageInputKind::VertexIndex:
                    AddInput(info, kind, 0, 1, "gl_VertexIndex");
                    break;
                case StageInputKind::InstanceIndex:
                    AddInput(info, kind, 0, 1, "gl_InstanceIndex");
                    break;
                case StageInputKind::BaseInstance:
                    AddInput(info, kind, 0, 1, "gl_BaseInstance");
                    break;
                case StageInputKind::InvocationId:
                    AddInput(info, kind, 0, 1, "gl_InvocationID");
                    break;
                case StageInputKind::PrimitiveId:
                    AddInput(info, kind, 0, 1, "gl_PrimitiveID");
                    break;
                case StageInputKind::TessCoord:
                    AddInput(info, kind, 0, 3, "gl_TessCoord");
                    break;
                case StageInputKind::FragCoord:
                    AddInput(info, kind, 0, 4, "gl_FragCoord");
                    break;
                case StageInputKind::FrontFacing:
                    AddInput(info, kind, 0, 1, "gl_FrontFacing");
                    break;
                case StageInputKind::HelperInvocation:
                    AddInput(info, kind, 0, 1, "gl_HelperInvocation");
                    break;
                case StageInputKind::Layer:
                    AddInput(info, kind, 0, 1, "gl_Layer");
                    break;
                case StageInputKind::SampleId:
                    AddInput(info, kind, 0, 1, "gl_SampleID");
                    break;
                case StageInputKind::SampleMask:
                    AddInput(info, kind, 0, 1, "gl_SampleMaskIn");
                    break;
                case StageInputKind::BaryCoordSmooth:
                    AddInput(info, StageInputKind::BaryCoordSmooth, 0, 3, "gl_BaryCoordKHR");
                    if (program.Metadata().barycentricBuiltinsUnnormalized || program.Metadata().barycentricBuiltinsReadFragCoord) AddInput(info, StageInputKind::FragCoord, 0, 4, "gl_FragCoord");
                    break;
                case StageInputKind::BaryCoordSmoothCenter:
                case StageInputKind::BaryCoordSmoothSample:
                    info.smoothOffsetBarycentrics = true;
                    AddInput(info, StageInputKind::BaryCoordSmooth, 0, 3, "gl_BaryCoordKHR");
                    if (program.Metadata().barycentricBuiltinsReadFragCoord) AddInput(info, StageInputKind::FragCoord, 0, 4, "gl_FragCoord");
                    if (kind == StageInputKind::BaryCoordSmoothSample && program.Metadata().pixelIteratesSamples) AddInput(info, StageInputKind::SampleId, 0, 1, "gl_SampleID");
                    break;
                case StageInputKind::BaryCoordNoPerspective:
                case StageInputKind::BaryCoordNoPerspectiveCenter:
                case StageInputKind::BaryCoordNoPerspectiveSample:
                    AddInput(info, StageInputKind::BaryCoordNoPerspective, 0, 3, "gl_BaryCoordNoPerspKHR");
                    if (program.Metadata().barycentricBuiltinsReadFragCoord) AddInput(info, StageInputKind::FragCoord, 0, 4, "gl_FragCoord");
                    if (kind == StageInputKind::BaryCoordNoPerspectiveSample && program.Metadata().pixelIteratesSamples) AddInput(info, StageInputKind::SampleId, 0, 1, "gl_SampleID");
                    break;
                case StageInputKind::WorkgroupId:
                    AddInput(info, kind, 0, 3, "gl_WorkGroupID");
                    break;
                case StageInputKind::LocalInvocationId:
                    AddInput(info, kind, 0, 3, "gl_LocalInvocationID");
                    break;
                case StageInputKind::LocalInvocationIndex:
                    AddInput(info, kind, 0, 1, "gl_LocalInvocationIndex");
                    break;
                case StageInputKind::GlobalInvocationId:
                    AddInput(info, kind, 0, 3, "gl_GlobalInvocationID");
                    break;
                case StageInputKind::DispatchThreadLimit:
                    info.dispatchThreadLimit = true;
                    break;
                case StageInputKind::RasterPrimitive:
                    info.rasterPrimitive = true;
                    break;
                case StageInputKind::LayerExported:
                    info.layerExported = true;
                    break;
                case StageInputKind::PackedAncillary:
                case StageInputKind::Parameter:
                    break;
            }
        }
    }
}

void CollectOutputs(const IrProgram& program, ShaderStageInputInfo inputInfo, ShaderInfo& info) {
    bool stereoX = false;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() != IrOpcode::SetAttribute) {
                continue;
            }
            const auto& exportInfo = program.Metadata().exportInfo[inst->Flags<ExportFlags>().index];
            if (exportInfo.kind == ExportTargetKind::MrtZ) {
                if (program.Resources().stage == IrShaderStage::Pixel && (exportInfo.en & 0x1u) != 0u && inputInfo.pixel->psDepthExportEnable) {
                    AddOutput(info, StageOutputKind::Depth, 0, 0, "gl_FragDepth");
                }
                if (program.Resources().stage == IrShaderStage::Pixel && (exportInfo.en & 0x4u) != 0u && inputInfo.pixel->psSampleMaskExportEnable) {
                    AddOutput(info, StageOutputKind::SampleMask, 0, 0, "gl_SampleMask");
                }
                if (program.Resources().stage == IrShaderStage::Pixel && (exportInfo.en & 0x2u) != 0u && inputInfo.pixel->psStencilRefExportEnable) {
                    AddOutput(info, StageOutputKind::StencilRef, 0, 0, "gl_FragStencilRefARB");
                }
                continue;
            }
            if (exportInfo.en == 0u) {
                continue;
            }
            switch (exportInfo.kind) {
                case ExportTargetKind::Position:
                    if (exportInfo.index == 0u) {
                        AddOutput(info, StageOutputKind::Position, 0, 0, "out_position");
                        break;
                    }
                    if (exportInfo.compr) {
                        return Fail("compressed auxiliary position export is unsupported");
                    }
                    for (std::uint32_t component = 0; component < 4u; component++) {
                        if ((exportInfo.en & (1u << component)) == 0u) {
                            continue;
                        }
                        const auto output = DecodePositionExportComponent(inputInfo.vertex->paClVsOutCntl, exportInfo.index, component, GcnGuestShaders());
                        if (output.viewport) {
                            AddOutput(info, StageOutputKind::ViewportIndex, 0, 0, "gl_ViewportIndex");
                        }
                        if (output.pointSize) {
                            AddOutput(info, StageOutputKind::PointSize, 0, 0, "gl_PointSize");
                        }
                        if (output.layer) {
                            AddOutput(info, StageOutputKind::Layer, 0, 0, "gl_Layer");
                        }
                        stereoX = stereoX || (output.stereoX && program.Resources().stage == IrShaderStage::Vertex);
                        if (output.clipDistance != std::numeric_limits<std::uint32_t>::max()) {
                            AddOutput(info, StageOutputKind::ClipDistance, output.clipDistance, 0, "gl_ClipDistance");
                        }
                        if (output.cullDistance != std::numeric_limits<std::uint32_t>::max()) {
                            AddOutput(info, StageOutputKind::CullDistance, output.cullDistance, 0, "gl_CullDistance");
                        }
                    }
                    break;
                case ExportTargetKind::Parameter:
                    AddOutput(info, StageOutputKind::Parameter, exportInfo.index, exportInfo.index, "out_param_" + std::to_string(exportInfo.index));
                    break;
                case ExportTargetKind::Mrt:
                    AddOutput(info, StageOutputKind::Mrt, exportInfo.index, exportInfo.index, "out_mrt_" + std::to_string(exportInfo.index));
                    break;
                default:
                    break;
            }
        }
    }
    if (!stereoX) return;
    std::uint32_t location = 0;
    for (const auto& output : info.outputs) {
        if (output.kind == StageOutputKind::Parameter) location = std::max(location, output.location + 1u);
    }
    if (location <= MaxStereoXLocation) AddOutput(info, StageOutputKind::StereoX, location, location, "out_stereo_x");
}

std::uint16_t SamplerUseOf(IrOpcode opcode, const IrProgram& program, const MemoryInfo& memory) {
    const auto flags = memory.imageSampleFlags;
    if (opcode == IrOpcode::ImageGatherRaw) {
        return static_cast<std::uint16_t>((flags & RdnaImageSampleFlagLod) != 0u ? SamplerUseGather | SamplerUseGatherLod : SamplerUseGather);
    }
    if (opcode == IrOpcode::ImageQueryLod) {
        return SamplerUseQueryLod;
    }
    std::uint32_t use = (flags & RdnaImageSampleFlagDerivative) != 0u ? SamplerUseGradient : SampleExplicitLod(program, memory) ? SamplerUseExplicitLod : SamplerUseImplicitLod;
    if (use == SamplerUseExplicitLod && (flags & RdnaImageSampleFlagLevelZero) == 0u) {
        use |= SamplerUseNonZeroLod;
    }
    if ((flags & RdnaImageSampleFlagOffset) != 0u) {
        use |= SamplerUseOffset;
    }
    if ((flags & RdnaImageSampleFlagCompare) != 0u) {
        use |= SamplerUseCompare;
    }
    if ((flags & RdnaImageSampleFlagAdjust) != 0u) {
        use |= SamplerUseAdjust;
    }
    return static_cast<std::uint16_t>(use);
}

void AddTargetMerge(const ShaderPixelInputInfo& pixel, ShaderInfo& info) {
    if (info.runtimeImageModes.size() != info.images.size() || std::ranges::any_of(info.images, [](const ImageResource& image) { return image.targetMerge; })) {
        return Fail("color target merge image cannot join the prepared images");
    }
    ImageResource image;
    image.source = std::numeric_limits<std::uint32_t>::max();
    image.resourceClass = ImageResourceClass::Storage;
    image.read = true;
    image.written = true;
    image.fmaskCompatible = false;
    image.targetMerge = true;
    for (const auto& merge : pixel.merges) {
        image.numericClass = merge.blend.enabled ? IrTextureNumericClass::Float : IrTextureNumericClass::Uint;
        image.dimension = pixel.mergeSamples > 1u ? RdnaImageDimension::Dim2DMsaa : merge.layered ? RdnaImageDimension::Dim2DArray : RdnaImageDimension::Dim2D;
        info.images.push_back(image);
        info.runtimeImageModes.push_back(ResourceMaterializer::SharedRuntimeImageModes(image));
    }
    AddInput(info, StageInputKind::FragCoord, 0, 4, "gl_FragCoord");
    if (pixel.mergeSamples > 1u) AddInput(info, StageInputKind::SampleId, 0, 1, "gl_SampleID");
    if (std::ranges::any_of(pixel.merges, &TargetMerge::layered)) AddInput(info, StageInputKind::Layer, 0, 1, "gl_Layer");
}

void CollectSamplerUses(const IrProgram& program, ShaderInfo& info) {
    for (auto& sampler : info.samplers) {
        sampler.uses = 0;
    }
    const auto& memoryInfo = program.Resources().memoryInfo;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (!ImageOpcodeInfoOf(inst->Opcode()).needsSampler) {
                continue;
            }
            const auto index = inst->Flags<MemoryFlags>().index;
            if (index >= memoryInfo.size()) {
                return Fail("image instruction has no memory metadata");
            }
            const auto& memory = memoryInfo[index];
            if (memory.sampler >= info.samplers.size()) {
                return Fail("image instruction references an unknown sampler");
            }
            auto& sampler = info.samplers[memory.sampler];
            sampler.uses = static_cast<std::uint16_t>(sampler.uses | SamplerUseOf(inst->Opcode(), program, memory) | (memory.imagePacked ? SamplerUsePackedGather : 0u));
        }
    }
}

}

void ShaderInfoCollector::Collect(IrProgram& program, const ShaderStageInputInfo& inputInfo) const {
    if (!program.Resources().resourceTrackingComplete || program.Metadata().shaderInfoComplete) {
        return Fail(!program.Resources().resourceTrackingComplete ? "shader resources were not tracked" : "shader info already collected");
    }
    if (program.Resources().stage == IrShaderStage::Pixel && inputInfo.pixel != nullptr) {
        EnsurePixelInterpolatorCoverage(program, const_cast<ShaderPixelInputInfo&>(*inputInfo.pixel));
    }
    ValidateOptions(program, inputInfo);
    ValidateValueReferences(program, inputInfo);
    auto next = program.Info();
    next.inputs.clear();
    next.outputs.clear();
    next.hasBitwiseXor = std::ranges::any_of(program.Blocks(), [](const auto& block) {
        return std::ranges::any_of(block->Instructions(), [](const IrValue* inst) {
            return inst->Opcode() == IrOpcode::BitwiseXor32;
        });
    });
    next.usesFaultBuffer = next.usesFaultBuffer || (program.Metadata().splitState && program.Resources().stage == IrShaderStage::Compute) || std::ranges::any_of(program.Blocks(), [](const auto& block) {
        return std::ranges::any_of(block->Instructions(), [](const IrValue* inst) {
            return SharedAccessOf(inst->Opcode()) == SharedAccess::Atomic && inst->Type() == IrType::U64;
        });
    });
    switch (program.Resources().stage) {
        case IrShaderStage::Vertex:
        case IrShaderStage::Local:
            CollectVertexInputs(program, inputInfo.vertex, next);
            break;
        case IrShaderStage::TessellationControl:
        case IrShaderStage::TessellationEvaluation:
            break;
        case IrShaderStage::Mesh:
            AddInput(next, StageInputKind::LocalInvocationIndex, 0, 1, "gl_LocalInvocationIndex");
            break;
        case IrShaderStage::Pixel:
            CollectPixelInputs(program, inputInfo.pixel, next);
            break;
        case IrShaderStage::Compute:
            CollectComputeInputs(inputInfo.compute, next);
            if (!next.buffers.empty()) AddInput(next, StageInputKind::LocalInvocationIndex, 0, 1, "gl_LocalInvocationIndex");
            break;
        default:
            return Fail("unsupported shader stage for info collection");
    }
    CollectBuiltinInputs(program, next);
    CollectOutputs(program, inputInfo, next);
    if (program.Resources().stage == IrShaderStage::Pixel && !inputInfo.pixel->merges.empty()) AddTargetMerge(*inputInfo.pixel, next);
    if ((program.Resources().stage == IrShaderStage::Vertex || program.Resources().stage == IrShaderStage::Mesh) && inputInfo.vertex != nullptr && inputInfo.vertex->pointList) AddOutput(next, StageOutputKind::PointSize, 0, 0, "gl_PointSize");
    CollectSamplerUses(program, next);
    bool cubeOffsetsOnly = false;
    for (const auto& pair : next.sampledPairs) {
        auto& image = next.images.at(pair.image);
        const auto& sampler = next.samplers.at(pair.sampler);
        if (!image.foldTexelOffsetsOnly || image.cubeTexelOffsetsOnly || !sampler.foldTexelOffsetsOnly || FoldsTexelOffsets(sampler) || SamplesBaseLevelIfUnnormalized(sampler)) continue;
        image.cubeTexelOffsetsOnly = true;
        cubeOffsetsOnly = true;
    }
    if (cubeOffsetsOnly) ResourceMaterializer::PrepareImageModes(next);
    program.Info() = std::move(next);
    program.Metadata().shaderInfoComplete = true;
}

void ShaderInfoCollector::Collect(IrProgram& program) const {
    Collect(program, ShaderStageInputInfo {});
}

}
