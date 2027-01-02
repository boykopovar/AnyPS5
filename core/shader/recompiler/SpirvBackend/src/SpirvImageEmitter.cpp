#include "SpirvBackend/SpirvImageEmitter.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "PipelineSpecialization.hpp"
#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvBufferFormat.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "SpirvBackend/SpirvMemory/SpirvDescriptors.hpp"
#include "SpirvBackend/SpirvMemory/SpirvFormatConvert.hpp"
#include "SpirvBackend/SpirvOutline.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaImageOpDecoder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ImageTableAbi.hpp"
#include "BindlessImageAbi.hpp"
#include "DeviceImageTableAbi.hpp"
#include <iterator>
#include <span>
#include <initializer_list>
#include <algorithm>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
namespace {

void EmitImageAtomicOrdering(SpirvEmitterState& state) {
#ifdef __APPLE__
    state.module.AddFunction(spv::OpMemoryBarrier, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsImageMemoryMask));
#else
    static_cast<void>(state);
#endif
}

struct ImageEmitAccess {
    const IrValue& inst;
    const MemoryInfo& mem;
    const ImageResource& image;
    const IrValue& address;
};

struct SampleSetup {
    const RdnaImageDimensionInfo& dimensionInfo;
    ImageSampleLayout layout;
    IrTextureNumericClass numericClass;
    bool dref;
    std::uint32_t coord;
    std::uint32_t unroundedCoord;
};

std::uint32_t RuntimeImageSwizzle(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t component) {
    const bool table = state.program.Info().images.at(resource).table != NoTable;
    const auto& layout = state.program.Metadata().bindings;
    if (!table && resource < layout.sampledImageStateCount) {
        const auto packed = EmitShaderDataDwordLoad(state, layout.SampledImageStateDword() + resource);
        return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), packed, ConstantU32(state, component * 3u)), 7u);
    }
    if (!table && !state.runtimeImageHeaps) return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::ImageBase + resource * PipelineSpecialization::ImageWords + 1u + component, component + 4u);
    if (table && !state.tableAccess.active) FailEmit("image table swizzle requested outside a table access");
    if (table && state.tableAccess.swizzle.at(component).selector != 0u) return state.tableAccess.swizzle.at(component).selector;
    const auto descriptor = table ? state.tableAccess.dword3 : RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 3u);
    return Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), descriptor, ConstantU32(state, component * 3u)), ConstantU32(state, 7u));
}

std::uint32_t RuntimeMinLodClamp(SpirvEmitterState& state, std::uint32_t resource) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    constexpr auto descriptor = offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t);
    const auto field = [&](std::uint32_t word, std::uint32_t shift, std::uint32_t mask) {
        return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, RuntimeImageDword(state, resource, descriptor + word), ConstantU32(state, shift)), mask);
    };
    const auto extremum = [&](GLSLstd450 operation, std::uint32_t left, std::uint32_t right) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u32, value, GlslStd450(state), operation, left, right);
        return value;
    };
    const auto minLod = field(1u, 8u, 0xfffu);
    const auto baseLevel = field(3u, 12u, 0xfu);
    const auto lastLevel = field(3u, 16u, 0xfu);
    const auto maxMip = field(5u, 4u, 0xfu);
    const auto boundedLast = Select(state, u32, Binary(state, spv::OpULessThanEqual, boolean, baseLevel, maxMip), extremum(GLSLstd450UMin, lastLevel, maxMip), lastLevel);
    const auto last = extremum(GLSLstd450UMax, boundedLast, baseLevel);
    const auto baseLod = Binary(state, spv::OpIMul, u32, baseLevel, ConstantU32(state, 256u));
    const auto levelLods = Binary(state, spv::OpIMul, u32, Binary(state, spv::OpISub, u32, last, baseLevel), ConstantU32(state, 256u));
    const auto relative = Binary(state, spv::OpISub, u32, minLod, baseLod);
    const auto clamp = Select(state, u32, Binary(state, spv::OpUGreaterThan, boolean, minLod, baseLod), extremum(GLSLstd450UMin, relative, levelLods), ConstantU32(state, 0u));
    return Binary(state, spv::OpFMul, TypeF32(state), Unary(state, spv::OpConvertUToF, TypeF32(state), clamp), ConstantF32(state, std::bit_cast<std::uint32_t>(1.0f / 256.0f)));
}

std::uint32_t RuntimeImageSwizzleMode(SpirvEmitterState& state, std::uint32_t resource) {
    const bool table = state.program.Info().images.at(resource).table != NoTable;
    if (!table && !state.registrationModules) return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::PackedStoreSwizzleModeBase + resource, 0u);
    if (table && !state.tableAccess.active) FailEmit("image table swizzle mode requested outside a table access");
    const auto descriptor = table ? state.tableAccess.dword3 : RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 3u);
    return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), descriptor, ConstantU32(state, 20u)), 0x1fu);
}

SpirvSwizzleSelector DecodeSwizzleSelector(SpirvEmitterState& state, std::uint32_t selector) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    SpirvSwizzleSelector decoded;
    decoded.selector = selector;
    decoded.index = Binary(state, spv::OpBitwiseAnd, u32, selector, ConstantU32(state, 3u));
    decoded.channel = Binary(state, spv::OpULessThan, boolean, Binary(state, spv::OpISub, u32, selector, ConstantU32(state, 4u)), ConstantU32(state, 4u));
    decoded.one = Binary(state, spv::OpIEqual, boolean, selector, ConstantU32(state, 1u));
    return decoded;
}

SpirvSwizzleSelector SwizzleSelectorOf(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t component) {
    const bool table = state.program.Info().images.at(resource).table != NoTable;
    if (table && state.tableAccess.active && state.tableAccess.swizzle.at(component).selector != 0u) return state.tableAccess.swizzle.at(component);
    return DecodeSwizzleSelector(state, RuntimeImageSwizzle(state, resource, component));
}

std::uint32_t RuntimeSwizzledComponent(SpirvEmitterState& state, const SpirvSwizzleSelector& selector, const std::array<std::uint32_t, 4>& components, std::uint32_t one) {
    const auto u32 = TypeU32(state);
    const auto vector = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), vector, components[0], components[1], components[2], components[3]);
    const auto picked = state.module.AllocateId();
    state.module.AddFunction(spv::OpVectorExtractDynamic, u32, picked, vector, selector.index);
    return Select(state, u32, selector.channel, picked, Select(state, u32, selector.one, one, ConstantU32(state, 0u)));
}

std::uint32_t EffectiveDmask(const MemoryInfo& mem) {
    return mem.dmask != 0u ? mem.dmask : 1u;
}

std::uint32_t DmaskComponentIndex(std::uint32_t dmask, std::uint32_t component) {
    std::uint32_t index = 0;
    for (std::uint32_t i = 0; i < component; i++) {
        index += (dmask >> i) & 1u;
    }
    return index;
}

std::uint32_t DmaskComponent(std::uint32_t dmask, std::uint32_t index) {
    for (std::uint32_t component = 0; component < 4u; component++) {
        if (((dmask >> component) & 1u) != 0u && index-- == 0u) {
            return component;
        }
    }
    throw std::runtime_error("image dmask has fewer components than requested");
}

std::uint32_t ImageGatherComponent(std::uint32_t dmask) {
    switch (dmask) {
        case 0x1u:
            return 0;
        case 0x2u:
            return 1;
        case 0x4u:
            return 2;
        case 0x8u:
            return 3;
        default:
            throw std::runtime_error("image gather dmask must select exactly one component");
    }
}

bool HasFlag(const MemoryInfo& mem, std::uint32_t flag) {
    return (mem.imageSampleFlags & flag) != 0u;
}

const RdnaImageDimensionInfo& AddressDimension(const ImageEmitAccess& access) {
    return RdnaImageDimensionInfoFor(access.mem.imageDimension);
}

std::uint32_t ZeroF32(SpirvEmitterState& state) {
    return ConstantF32(state, 0);
}

std::uint32_t F32BitsToU32(SpirvValueEmitContext& ctx, std::uint32_t value) {
    return Unary(ctx.state, spv::OpBitcast, TypeU32(ctx.state), value);
}

std::uint32_t AddressU32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t component) {
    const auto layout = GetRdnaImageAddressComponentLayout(access.mem.imageSampleFlags, component);
    const auto packed = layout.bitOffset / 32u;
    if (packed >= access.address.ArgumentCount()) {
        ctx.Fail(access.inst, "has an image address component outside of the address operands");
    }
    auto value = ctx.Def(access.address.Argument(packed));
    if (layout.bitWidth == 16u) {
        if ((layout.bitOffset & 31u) != 0u) {
            value = Binary(ctx.state, spv::OpShiftRightLogical, TypeU32(ctx.state), value, ConstantU32(ctx.state, 16));
        }
        value = Binary(ctx.state, spv::OpBitwiseAnd, TypeU32(ctx.state), value, ConstantU32(ctx.state, 0xffffu));
    }
    return value;
}

std::uint32_t AddressF32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t component) {
    const auto value = AddressU32(ctx, access, component);
    return GetRdnaImageAddressComponentLayout(access.mem.imageSampleFlags, component).bitWidth == 16u ? EmitF16BitsToF32(ctx.state, value) : Unary(ctx.state, spv::OpBitcast, TypeF32(ctx.state), value);
}

ImageSampleLayout Layout(const MemoryInfo& mem) {
    ImageSampleLayout layout;
    std::uint32_t cursor = 0;
    const auto& info = RdnaImageDimensionInfoFor(mem.imageDimension);
    if (HasFlag(mem, RdnaImageSampleFlagOffset)) {
        layout.offset = cursor++;
    }
    if (HasFlag(mem, RdnaImageSampleFlagBias)) {
        layout.bias = cursor++;
    }
    if (HasFlag(mem, RdnaImageSampleFlagCompare)) {
        layout.dref = cursor++;
    }
    if (HasFlag(mem, RdnaImageSampleFlagDerivative)) {
        layout.gradX = cursor;
        cursor += info.spatialComponents;
        layout.gradY = cursor;
        cursor += info.spatialComponents;
    }
    layout.coord = cursor;
    cursor += info.coordinateComponents;
    if (HasFlag(mem, RdnaImageSampleFlagLod)) {
        layout.lod = cursor++;
    }
    if (HasFlag(mem, RdnaImageSampleFlagLodClamp)) {
        layout.clamp = cursor++;
    }
    return layout;
}

std::uint32_t CubeAxis(SpirvEmitterState& state, std::uint32_t value) {
    return Binary(state, spv::OpFSub, TypeF32(state), value, ConstantF32(state, 0x3f800000u));
}

std::uint32_t CubeLayer(SpirvEmitterState& state, const ImageEmitAccess& access, std::uint32_t value) {
    if (GcnGuestShaders()) {
        const auto guest = Unary(state, spv::OpConvertFToU, TypeU32(state), value);
        const auto padding = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), guest, ConstantU32(state, 3)), ConstantU32(state, 1));
        return Unary(state, spv::OpConvertUToF, TypeF32(state), Binary(state, spv::OpISub, TypeU32(state), guest, padding));
    }
    const auto i32 = TypeI32(state);
    const auto ext = [&](std::uint32_t op, std::uint32_t a, std::uint32_t b) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, i32, id, GlslStd450(state), op, a, b);
        return id;
    };
    const auto guest = Unary(state, spv::OpConvertFToS, i32, value);
    const auto face = ext(GLSLstd450SMin, Binary(state, spv::OpBitwiseAnd, i32, guest, ConstantI32(state, 7)), ConstantI32(state, 5));
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, TypeI32Vector(state, 3), size, LoadSampledImageDescriptor(state, access.mem.resource), ConstantU32(state, 0u));
    const auto layers = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, i32, layers, size, 2u);
    const auto lastCube = ext(GLSLstd450SMax, Binary(state, spv::OpISub, i32, Binary(state, spv::OpSDiv, i32, layers, ConstantI32(state, 6)), ConstantI32(state, 1)), ConstantI32(state, 0));
    const auto cube = ext(GLSLstd450SMin, ext(GLSLstd450SMax, Binary(state, spv::OpShiftRightArithmetic, i32, guest, ConstantI32(state, 3)), ConstantI32(state, 0)), lastCube);
    const auto host = Binary(state, spv::OpIAdd, i32, Binary(state, spv::OpIMul, i32, cube, ConstantI32(state, 6)), face);
    return Unary(state, spv::OpConvertSToF, TypeF32(state), host);
}

std::uint32_t CoordF32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t first, std::uint32_t components, std::uint32_t encoded, bool gradient = false) {
    const bool cube = access.image.cube;
    const auto present = std::min(encoded, components);
    const bool cubeFace = cube && access.mem.imageDimension == RdnaImageDimension::Dim2D;
    if (first == NoImageComponent || (encoded < components && ((cube && !cubeFace) || encoded == 0u)) || access.mem.imageAddressComponents < first + present) {
        ctx.Fail(access.inst, "has an image address with too few coordinate components");
    }
    const auto component = [&](std::uint32_t index) { return index < present ? AddressF32(ctx, access, first + index) : ZeroF32(ctx.state); };
    auto x = component(0u);
    if (components == 1u) {
        return x;
    }
    auto y = component(1u);
    if (cube && !gradient) {
        x = CubeAxis(ctx.state, x);
        y = CubeAxis(ctx.state, y);
    }
    if (!gradient && access.image.depthCompare && (access.image.remappedDepth1D || access.mem.imageDimension == RdnaImageDimension::Dim1D || access.mem.imageDimension == RdnaImageDimension::Dim1DArray)) {
        y = ConstantF32(ctx.state, 0x3f000000u);
    }
    if (gradient && access.image.remappedDepth1D) {
        y = ZeroF32(ctx.state);
    }
    const auto result = ctx.state.module.AllocateId();
    if (components == 3u) {
        auto z = (access.image.depthCompare && (access.mem.imageDimension == RdnaImageDimension::Dim1DArray || (access.image.remappedDepth1D && access.image.dimension == RdnaImageDimension::Dim2DArray))) ? component(1u) : component(2u);
        if (cube) {
            z = CubeLayer(ctx.state, access, z);
        }
        ctx.state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(ctx.state, 3), result, x, y, z);
    } else {
        ctx.state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(ctx.state, 2), result, x, y);
    }
    return result;
}

std::uint32_t LayerRowsCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t coord) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto extract = [&](std::uint32_t type, std::uint32_t composite, std::uint32_t index) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, type, value, composite, index);
        return value;
    };
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, RdnaImageDimension::Dim2D), size, LoadSampledImageDescriptor(state, access.mem.resource), ConstantU32(state, 0u));
    const auto rows = extract(u32, size, 1u);
    const auto lastLayer = Binary(state, spv::OpISub, u32, Binary(state, spv::OpShiftRightLogical, u32, rows, ConstantU32(state, 1u)), ConstantU32(state, 1u));
    const auto rounded = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, rounded, GlslStd450(state), GLSLstd450RoundEven, extract(f32, coord, 1u));
    const auto clamped = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, clamped, GlslStd450(state), GLSLstd450NClamp, rounded, ConstantF32(state, 0u), Unary(state, spv::OpConvertUToF, f32, lastLayer));
    const auto center = Binary(state, spv::OpFAdd, f32, Binary(state, spv::OpFMul, f32, clamped, ConstantF32(state, std::bit_cast<std::uint32_t>(2.0f))), ConstantF32(state, std::bit_cast<std::uint32_t>(1.0f)));
    const auto v = Binary(state, spv::OpFDiv, f32, center, Unary(state, spv::OpConvertUToF, f32, rows));
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, extract(f32, coord, 0u), v);
    return result;
}

std::uint32_t LodU32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access);

std::uint32_t HasOwnExtent(SpirvEmitterState& state) {
    return Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), state.tableAccess.ownExtent, ConstantU32(state, ImageTableAbi::OwnExtentFlag)), ConstantU32(state, 0u));
}

std::uint32_t OwnLevelExtent(SpirvEmitterState& state, std::uint32_t axis, std::uint32_t lod) {
    const auto u32 = TypeU32(state);
    const auto last = EmitBitFieldUExtract(state, state.tableAccess.ownExtent, ConstantU32(state, axis * ImageTableAbi::OwnExtentBits), ConstantU32(state, ImageTableAbi::OwnExtentBits));
    const auto base = Binary(state, spv::OpIAdd, u32, last, ConstantU32(state, 1u));
    if (lod == 0u) return base;
    const auto level = Binary(state, spv::OpShiftRightLogical, u32, base, Binary(state, spv::OpBitwiseAnd, u32, lod, ConstantU32(state, 31u)));
    const auto extent = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, u32, extent, GlslStd450(state), GLSLstd450UMax, level, ConstantU32(state, 1u));
    return extent;
}

std::uint32_t OwnExtentInRange(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t condition) {
    auto& state = ctx.state;
    if (state.tableAccess.ownExtent == 0u) return condition;
    const auto boolean = TypeBool(state);
    const auto lod = access.mem.imageHasMip ? LodU32(ctx, access) : 0u;
    const auto axes = std::min({AddressDimension(access).coordinateComponents, RdnaImageDimensionInfoFor(access.image.dimension).spatialComponents, 2u});
    auto inside = Unary(state, spv::OpLogicalNot, boolean, HasOwnExtent(state));
    std::uint32_t within = 0u;
    for (std::uint32_t axis = 0; axis < axes; ++axis) {
        const auto before = Binary(state, spv::OpULessThan, boolean, AddressU32(ctx, access, axis), OwnLevelExtent(state, axis, lod));
        within = within == 0u ? before : Binary(state, spv::OpLogicalAnd, boolean, within, before);
    }
    inside = Binary(state, spv::OpLogicalOr, boolean, inside, within);
    return Binary(state, spv::OpLogicalAnd, boolean, condition, inside);
}

struct GuestImageExtent {
    std::uint32_t present = 0u;
    std::array<std::uint32_t, 2> axes{};
};

GuestImageExtent RuntimeGuestExtent(SpirvEmitterState& state, std::uint32_t resource) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto one = ConstantU32(state, 1u);
    const auto word = [&](std::uint32_t index) { return RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + index); };
    const auto both = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpLogicalAnd, boolean, left, right); };
    const auto extent = word(2u);
    const auto view = EmitAndConstant(state, word(3u), 0xf00ff000u);
    const auto viewIs = [&](enum ShaderRecompiler::ImageType type) { return Binary(state, spv::OpIEqual, boolean, view, ConstantU32(state, static_cast<std::uint32_t>(type) << 28u)); };
    const auto low = Binary(state, spv::OpShiftRightLogical, u32, word(1u), ConstantU32(state, 30u));
    const auto high = Binary(state, spv::OpShiftLeftLogical, u32, EmitAndConstant(state, extent, 0xfffu), ConstantU32(state, 2u));
    const auto width = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpBitwiseOr, u32, high, low), one);
    const auto height = Binary(state, spv::OpIAdd, u32, EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, extent, ConstantU32(state, 14u)), 0x3fffu), one);
    const auto oneLayer = Binary(state, spv::OpIEqual, boolean, EmitAndConstant(state, word(4u), 0x1fff1fffu), ConstantU32(state, 0u));
    const auto flat = Binary(state, spv::OpLogicalOr, boolean, viewIs(ShaderRecompiler::ImageType::Color2D), both(viewIs(ShaderRecompiler::ImageType::Color2DArray), oneLayer));
    const auto large = both(Binary(state, spv::OpUGreaterThanEqual, boolean, width, ConstantU32(state, PipelineSpecialization::ScaledImageMinWidth)), Binary(state, spv::OpUGreaterThanEqual, boolean, height, ConstantU32(state, PipelineSpecialization::ScaledImageMinHeight)));
    return {both(flat, large), {width, height}};
}

std::optional<GuestImageExtent> ScaledGuestExtent(SpirvEmitterState& state, const ImageEmitAccess& access) {
    if (!state.program.Metadata().renderScaled || access.image.table != NoTable) return std::nullopt;
    if (access.image.dimension != RdnaImageDimension::Dim2D && access.image.dimension != RdnaImageDimension::Dim2DArray) return std::nullopt;
    if (state.registrationModules) return RuntimeGuestExtent(state, access.mem.resource);
    const auto u32 = TypeU32(state);
    const auto packed = state.module.SpecializationConstant(u32, PipelineSpecialization::GuestExtentBase + access.mem.resource, 0u);
    return GuestImageExtent{Binary(state, spv::OpINotEqual, TypeBool(state), packed, ConstantU32(state, 0u)), {EmitAndConstant(state, packed, 0xffffu), Binary(state, spv::OpShiftRightLogical, u32, packed, ConstantU32(state, 16u))}};
}

std::uint32_t HostTexel(SpirvEmitterState& state, const GuestImageExtent& guest, std::uint32_t size, std::uint32_t axis, std::uint32_t texel) {
    const auto u32 = TypeU32(state);
    const auto host = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, host, size, axis);
    const auto inside = Binary(state, spv::OpULessThan, TypeBool(state), texel, guest.axes[axis]);
    const auto divisor = Select(state, u32, guest.present, guest.axes[axis], ConstantU32(state, 1u));
    const auto scaled = Binary(state, spv::OpUDiv, u32, Binary(state, spv::OpIMul, u32, texel, host), divisor);
    return Select(state, u32, Binary(state, spv::OpLogicalAnd, TypeBool(state), guest.present, inside), scaled, texel);
}

std::uint32_t GuestSize(SpirvEmitterState& state, const std::optional<GuestImageExtent>& guest, std::uint32_t size, std::uint32_t type) {
    if (!guest) return size;
    const auto u32 = TypeU32(state);
    for (std::uint32_t axis = 0; axis < 2u; ++axis) {
        const auto host = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, host, size, axis);
        const auto inserted = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeInsert, type, inserted, Select(state, u32, guest->present, guest->axes[axis], host), size, axis);
        size = inserted;
    }
    return size;
}

std::uint32_t HostUnnormalizedCoord(SpirvEmitterState& state, const GuestImageExtent& guest, std::uint32_t size, std::uint32_t applies, std::uint32_t coord) {
    const auto u32 = TypeU32(state);
    const auto f32 = TypeF32(state);
    const auto converts = Binary(state, spv::OpLogicalAnd, TypeBool(state), applies, guest.present);
    std::array<std::uint32_t, 2> values{};
    for (std::uint32_t axis = 0; axis < 2u; ++axis) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, f32, value, coord, axis);
        const auto host = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, host, size, axis);
        const auto divisor = Select(state, u32, guest.present, guest.axes[axis], ConstantU32(state, 1u));
        const auto ratio = Binary(state, spv::OpFDiv, f32, Unary(state, spv::OpConvertUToF, f32, host), Unary(state, spv::OpConvertUToF, f32, divisor));
        values[axis] = Select(state, f32, converts, Binary(state, spv::OpFMul, f32, value, ratio), value);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, values[0], values[1]);
    return result;
}

std::uint32_t BoundImageSize(SpirvEmitterState& state, const ImageEmitAccess& access) {
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    const auto type = ImageViewSizeType(state, access.image.dimension);
    if (access.image.resourceClass == ImageResourceClass::Storage) {
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
        state.module.AddFunction(spv::OpImageQuerySize, type, size, image);
    } else {
        state.module.AddFunction(spv::OpImageQuerySizeLod, type, size, LoadSampledImageDescriptor(state, access.mem.resource), ConstantU32(state, 0u));
    }
    return size;
}

std::uint32_t CoordU32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    const auto components = RdnaImageDimensionInfoFor(access.image.dimension).coordinateComponents;
    const auto encoded = std::min(components, AddressDimension(access).coordinateComponents);
    if (access.mem.imageAddressComponents < encoded) {
        ctx.Fail(access.inst, "has an image address with too few coordinate components");
    }
    const auto component = [&](std::uint32_t index) { return index < encoded ? AddressU32(ctx, access, index) : ConstantU32(ctx.state, 0); };
    auto x = component(0);
    if (components == 1u) {
        return x;
    }
    auto y = component(1);
    if (const auto guest = ScaledGuestExtent(ctx.state, access)) {
        const auto size = BoundImageSize(ctx.state, access);
        x = HostTexel(ctx.state, *guest, size, 0u, x);
        y = HostTexel(ctx.state, *guest, size, 1u, y);
    }
    const auto result = ctx.state.module.AllocateId();
    if (components == 3u) {
        const auto z = component(2);
        ctx.state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(ctx.state, 3), result, x, y, z);
    } else {
        ctx.state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(ctx.state, 2), result, x, y);
    }
    return result;
}

std::uint32_t LodU32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    if (!access.mem.imageHasMip) {
        return ConstantU32(ctx.state, 0);
    }
    const auto component = AddressDimension(access).coordinateComponents;
    if (access.mem.imageAddressComponents <= component) {
        ctx.Fail(access.inst, "has an image address without the mip level component");
    }
    return AddressU32(ctx, access, component);
}

bool VolumeSliceAddress(const ImageEmitAccess& access) {
    return access.mem.imageDimension == RdnaImageDimension::Dim2DArray && access.image.dimension == RdnaImageDimension::Dim3D;
}

bool ArraySliceAddress(const ImageEmitAccess& access) {
    return access.mem.imageDimension == RdnaImageDimension::Dim3D && access.image.dimension == RdnaImageDimension::Dim2DArray;
}

std::uint32_t VolumeSliceInRange(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t image, std::optional<std::uint32_t> lod) {
    auto& state = ctx.state;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    if (lod.has_value()) {
        state.module.AddFunction(spv::OpImageQuerySizeLod, TypeU32Vector(state, 3), size, image, *lod);
    } else {
        state.module.AddFunction(spv::OpImageQuerySize, TypeU32Vector(state, 3), size, image);
    }
    const auto depth = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), depth, size, 2u);
    return Binary(state, spv::OpULessThan, TypeBool(state), AddressU32(ctx, access, 2u), depth);
}

bool VolumeLineAddress(const ImageEmitAccess& access) {
    return access.mem.imageDimension == RdnaImageDimension::Dim3D && access.image.dimension == RdnaImageDimension::Dim1D;
}

std::uint32_t LineTexelInRange(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    const auto lod = LodU32(ctx, access);
    const auto levels = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQueryLevels, TypeU32(state), levels, image);
    const auto lodInside = Binary(state, spv::OpULessThan, TypeBool(state), lod, levels);
    const auto width = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, TypeU32(state), width, image, Select(state, TypeU32(state), lodInside, lod, ConstantU32(state, 0u)));
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), lodInside, Binary(state, spv::OpULessThan, TypeBool(state), AddressU32(ctx, access, 0u), width));
}

std::uint32_t DrefValueF32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const ImageSampleLayout& layout) {
    if (layout.dref == NoImageComponent || access.mem.imageAddressComponents <= layout.dref) {
        ctx.Fail(access.inst, "has no depth reference in the image address");
    }
    return AddressF32(ctx, access, layout.dref);
}

std::uint32_t CompareReferenceFormat(SpirvEmitterState& state, const ImageEmitAccess& access) {
    const auto u32 = TypeU32(state);
    const auto& layout = state.program.Metadata().bindings;
    std::uint32_t format;
    const auto& image = state.program.Info().images.at(access.mem.resource);
    const bool volumeCompare = image.depthCompare && image.dimension == RdnaImageDimension::Dim3D;
    if (state.registrationModules || (!volumeCompare && layout.sampledImageStateCount != 0u && image.table == NoTable)) {
        const auto packed = state.registrationModules
            ? RuntimeImageDword(state, access.mem.resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 1u)
            : EmitShaderDataDwordLoad(state, layout.SampledImageStateDword() + access.mem.resource);
        const auto shift = state.registrationModules ? 20u : RuntimeAbi::SampledImageFormatShift;
        format = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, packed, ConstantU32(state, shift)), 0x1ffu);
    } else {
        format = state.module.SpecializationConstant(u32, PipelineSpecialization::CompareReferenceFormatBase + access.mem.resource, 0u);
    }
    return format;
}

std::uint32_t CompareReferenceF32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t reference) {
    auto& state = ctx.state;
    const auto format = CompareReferenceFormat(state, access);
    const auto f32 = TypeF32(state);
    const auto scaled = Binary(state, spv::OpFMul, f32, reference, ConstantF32Value(state, 65535.0f));
    const auto roundedCode = EmitGlsl<GLSLstd450FClamp, IrType::F32>(state, EmitGlsl<GLSLstd450RoundEven, IrType::F32>(state, scaled), ConstantF32Value(state, 0.0f), ConstantF32Value(state, 65535.0f));
    const auto normalized = Binary(state, spv::OpFDiv, f32, roundedCode, ConstantF32Value(state, 65535.0f));
    const auto inRange = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpFOrdGreaterThanEqual, TypeBool(state), reference, ConstantF32Value(state, 0.0f)), Binary(state, spv::OpFOrdLessThanEqual, TypeBool(state), reference, ConstantF32Value(state, 1.0f)));
    const auto selected = Select(state, f32, inRange, normalized, reference);
    return Select(state, f32, Binary(state, spv::OpIEqual, TypeBool(state), format, ConstantU32(state, static_cast<std::uint32_t>(IrBufferFormat::Format16UNorm))), selected, reference);
}

std::uint32_t SampledComponentBits(SpirvValueEmitContext& ctx, std::uint32_t value, IrTextureNumericClass numericClass) {
    if (numericClass == IrTextureNumericClass::Uint) {
        return value;
    }
    return Unary(ctx.state, spv::OpBitcast, TypeU32(ctx.state), value);
}

std::uint32_t SampledComponentZero(SpirvEmitterState& state, IrTextureNumericClass numericClass) {
    switch (numericClass) {
        case IrTextureNumericClass::Float:
            return ZeroF32(state);
        case IrTextureNumericClass::Uint:
            return ConstantU32(state, 0);
        case IrTextureNumericClass::Sint:
            return ConstantI32(state, 0);
        case IrTextureNumericClass::Unsupported:
            break;
    }
    throw std::runtime_error("invalid sampled image numeric class");
}

std::uint32_t ImageConstantComponents(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    if (access.image.table != NoTable) return 0u;
    const auto& layout = state.program.Metadata().bindings;
    if (access.mem.resource >= layout.sampledImageStateCount) return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::ImageComponentBase + access.mem.resource, 0u);
    const auto packed = EmitShaderDataDwordLoad(state, layout.SampledImageStateDword() + access.mem.resource);
    return Binary(state, spv::OpShiftRightLogical, TypeU32(state), packed, ConstantU32(state, RuntimeAbi::SampledImageComponentShift));
}

std::uint32_t ApplyImageConstant(SpirvEmitterState& state, std::uint32_t constants, std::uint32_t channel, std::uint32_t bits, bool allConstants) {
    using Component = PipelineSpecialization::ImageComponentConstant;
    const auto constant = state.module.AllocateId();
    state.module.AddFunction(spv::OpBitFieldUExtract, TypeU32(state), constant, constants, ConstantU32(state, channel * PipelineSpecialization::ImageComponentBits), ConstantU32(state, PipelineSpecialization::ImageComponentBits));
    const auto equals = [&](Component kind) { return Binary(state, spv::OpIEqual, TypeBool(state), constant, ConstantU32(state, static_cast<std::uint32_t>(kind))); };
    if (!allConstants) return Select(state, TypeU32(state), equals(Component::IntegerOne), ConstantU32(state, 1u), bits);
    const auto constantBits = Select(state, TypeU32(state), equals(Component::FloatOne), ConstantU32(state, 0x3f800000u), Select(state, TypeU32(state), equals(Component::IntegerOne), ConstantU32(state, 1u), ConstantU32(state, 0u)));
    return Select(state, TypeU32(state), equals(Component::None), bits, constantBits);
}

std::uint32_t ResultVector(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t value, IrTextureNumericClass numericClass, bool dref, bool gather) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    auto valueClass = numericClass;
    if (dref) {
        valueClass = IrTextureNumericClass::Float;
    }
    const bool integer = valueClass == IrTextureNumericClass::Uint || valueClass == IrTextureNumericClass::Sint;
    if (mem.dataBits == 16u && access.image.depthBits) {
        ctx.Fail(access.inst, "reads the bits of a depth plane as 16-bit results");
    }
    if (mem.dataBits == 16u) {
        if (mem.dataDwords > 4u) {
            ctx.Fail(access.inst, "has more than four packed image result dwords");
        }
        std::uint32_t packed[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
        const auto dmask = EffectiveDmask(mem);
        const auto constants = dref ? 0u : ImageConstantComponents(ctx, access);
        const auto channelOf = [&](std::uint32_t index) { return gather ? ImageGatherComponent(dmask) : DmaskComponent(dmask, index); };
        const auto scalar = [&](std::uint32_t index) -> std::uint32_t {
            if (dref) {
                return value;
            }
            const auto component = gather ? index : DmaskComponent(dmask, index);
            const auto result = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, ImageScalarType(state, valueClass), result, value, component);
            return result;
        };
        const bool convertedSint = access.image.conversionFormat != IrBufferFormat::Invalid && GetFormatInfo(access.image.conversionFormat).type == SpirvFormatComponentType::Sint;
        for (std::uint32_t word = 0; word < mem.dataDwords; word++) {
            const auto lowIndex = word * 2u;
            const auto highIndex = lowIndex + 1u;
            const auto low = scalar(lowIndex);
            const auto high = highIndex < mem.componentCount ? scalar(highIndex) : SampledComponentZero(state, valueClass);
            if (integer) {
                const auto saturate = [&](std::uint32_t bits) {
                    const auto clamped = state.module.AllocateId();
                    if (valueClass == IrTextureNumericClass::Uint && !convertedSint) {
                        state.module.AddFunction(spv::OpExtInst, TypeU32(state), clamped, GlslStd450(state), GLSLstd450UMin, bits, ConstantU32(state, 0xffffu));
                        return clamped;
                    }
                    state.module.AddFunction(spv::OpExtInst, TypeI32(state), clamped, GlslStd450(state), GLSLstd450SClamp, Unary(state, spv::OpBitcast, TypeI32(state), bits), ConstantI32(state, -32768), ConstantI32(state, 32767));
                    return Unary(state, spv::OpBitcast, TypeU32(state), clamped);
                };
                const auto lowBits = saturate(SampledComponentBits(ctx, low, valueClass));
                const auto highBits = saturate(SampledComponentBits(ctx, high, valueClass));
                const auto mask = ConstantU32(state, 0xffffu);
                packed[word] = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), lowBits, mask), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), highBits, mask), ConstantU32(state, 16u)));
            } else {
                const auto pair = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), pair, low, high);
                const auto towardZero = access.image.table == NoTable && !state.registrationModules ? Binary(state, spv::OpINotEqual, TypeBool(state), state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::D16TowardZeroBase + mem.resource, 0u), ConstantU32(state, 0u)) : ConstantBool(state, false);
                const auto rounded = Select(state, TypeU32(state), towardZero, EmitPackFloat2x16Rtz(state, low, high), EmitPackHalf2x16(state, pair));
                const auto keepNan = [&](std::uint32_t value, std::uint32_t half) {
                    const auto bits = Unary(state, spv::OpBitcast, TypeU32(state), value);
                    const auto mantissa = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), bits, ConstantU32(state, 13u)), ConstantU32(state, 0x3ffu));
                    const auto payload = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), mantissa, ConstantU32(state, 0u)), ConstantU32(state, 1u), mantissa);
                    const auto sign = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), bits, ConstantU32(state, 16u)), ConstantU32(state, 0x8000u));
                    const auto nan = Binary(state, spv::OpBitwiseOr, TypeU32(state), sign, Binary(state, spv::OpBitwiseOr, TypeU32(state), ConstantU32(state, 0x7c00u), payload));
                    return Select(state, TypeU32(state), Unary(state, spv::OpIsNan, TypeBool(state), value), nan, half);
                };
                const auto lowHalf = keepNan(low, Binary(state, spv::OpBitwiseAnd, TypeU32(state), rounded, ConstantU32(state, 0xffffu)));
                const auto highHalf = keepNan(high, Binary(state, spv::OpShiftRightLogical, TypeU32(state), rounded, ConstantU32(state, 16u)));
                packed[word] = Binary(state, spv::OpBitwiseOr, TypeU32(state), lowHalf, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), highHalf, ConstantU32(state, 16u)));
            }
        }
        for (std::uint32_t index = 0; constants != 0u && index < mem.componentCount; index++) {
            auto& word = packed[index / 2u];
            const auto shift = ConstantU32(state, (index % 2u) * 16u);
            const auto half = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, shift), ConstantU32(state, 0xffffu));
            const auto kept = Binary(state, spv::OpBitwiseAnd, TypeU32(state), word, ConstantU32(state, (index % 2u) == 0u ? 0xffff0000u : 0x0000ffffu));
            word = Binary(state, spv::OpBitwiseOr, TypeU32(state), kept, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), ApplyImageConstant(state, constants, channelOf(index), half, false), shift));
        }
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, packed[0], packed[1], packed[2], packed[3]);
        return result;
    }
    const bool sample = !gather && access.inst.Opcode() == IrOpcode::ImageSampleRaw;
    const auto constants = dref ? 0u : ImageConstantComponents(ctx, access);
    const bool selectsDepthBits = access.image.depthBits && mem.imageByElements == 0u;
    std::uint32_t component[4] = {};
    for (std::uint32_t index = 0; index < 4u; index++) {
        if (dref) {
            component[index] = F32BitsToU32(ctx, value);
            continue;
        }
        const auto scalar = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, ImageScalarType(state, valueClass), scalar, value, selectsDepthBits && !gather ? 0u : index);
        if (access.image.depthUnorm16) {
            const auto scaled = Binary(state, spv::OpFMul, TypeF32(state), scalar, ConstantF32Value(state, 65535.0f));
            component[index] = Unary(state, spv::OpConvertFToU, TypeU32(state), Binary(state, spv::OpFAdd, TypeF32(state), scaled, ConstantF32Value(state, 0.5f)));
        } else {
            component[index] = SampledComponentBits(ctx, scalar, valueClass);
        }
        if (selectsDepthBits) {
            const auto selector = RuntimeImageSwizzle(state, mem.resource, gather ? ImageGatherComponent(EffectiveDmask(mem)) : index);
            const auto one = Binary(state, spv::OpLogicalOr, TypeBool(state), Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, 1u)), Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, 7u)));
            component[index] = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, 4u)), component[index], Select(state, TypeU32(state), one, ConstantU32(state, 1u), ConstantU32(state, 0u)));
        }
        if (constants != 0u) {
            component[index] = ApplyImageConstant(state, constants, gather ? ImageGatherComponent(EffectiveDmask(mem)) : index, component[index], sample);
        }
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, component[0], component[1], component[2], component[3]);
    return result;
}

std::uint32_t CanonicalSampleNans(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t bits, IrTextureNumericClass numericClass, bool dref) {
    auto& state = ctx.state;
    if (numericClass != IrTextureNumericClass::Float || dref || access.mem.dataBits != 32u || access.image.depthBits || access.image.depthUnorm16) return bits;
    std::uint32_t component[4] = {};
    for (std::uint32_t index = 0; index < 4u; index++) {
        const auto scalar = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), scalar, bits, index);
        const auto nan = Unary(state, spv::OpIsNan, TypeBool(state), Unary(state, spv::OpBitcast, TypeF32(state), scalar));
        component[index] = Select(state, TypeU32(state), nan, ConstantU32(state, 0xffc00000u), scalar);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, component[0], component[1], component[2], component[3]);
    return result;
}

constexpr std::array<std::uint32_t, 256> SrgbToLinear{
    0x00000000u, 0x399f0000u, 0x3a1f0000u, 0x3a6f0000u, 0x3a9f0000u, 0x3ac70000u, 0x3aef0000u, 0x3b0b0000u,
    0x3b1f0000u, 0x3b330000u, 0x3b470000u, 0x3b5b0000u, 0x3b710000u, 0x3b840000u, 0x3b900000u, 0x3b9d0000u,
    0x3baa0000u, 0x3bb80000u, 0x3bc60000u, 0x3bd50000u, 0x3be50000u, 0x3bf60000u, 0x3c030000u, 0x3c0c0000u,
    0x3c160000u, 0x3c1f0000u, 0x3c290000u, 0x3c340000u, 0x3c3e0000u, 0x3c490000u, 0x3c550000u, 0x3c600000u,
    0x3c6d0000u, 0x3c790000u, 0x3c830000u, 0x3c8a0000u, 0x3c910000u, 0x3c980000u, 0x3c9f0000u, 0x3ca60000u,
    0x3cae0000u, 0x3cb60000u, 0x3cbe0000u, 0x3cc60000u, 0x3cce0000u, 0x3cd70000u, 0x3ce00000u, 0x3ce90000u,
    0x3cf20000u, 0x3cfc0000u, 0x3d030000u, 0x3d080000u, 0x3d0d0000u, 0x3d120000u, 0x3d170000u, 0x3d1c0000u,
    0x3d220000u, 0x3d280000u, 0x3d2d0000u, 0x3d330000u, 0x3d390000u, 0x3d3f0000u, 0x3d450000u, 0x3d4c0000u,
    0x3d520000u, 0x3d590000u, 0x3d5f0000u, 0x3d660000u, 0x3d6d0000u, 0x3d740000u, 0x3d7b0000u, 0x3d810000u,
    0x3d850000u, 0x3d880000u, 0x3d8c0000u, 0x3d900000u, 0x3d940000u, 0x3d980000u, 0x3d9c0000u, 0x3da00000u,
    0x3da40000u, 0x3da90000u, 0x3dad0000u, 0x3db10000u, 0x3db60000u, 0x3dba0000u, 0x3dbf0000u, 0x3dc30000u,
    0x3dc80000u, 0x3dcd0000u, 0x3dd10000u, 0x3dd60000u, 0x3ddb0000u, 0x3de00000u, 0x3de50000u, 0x3dea0000u,
    0x3df00000u, 0x3df50000u, 0x3dfa0000u, 0x3e000000u, 0x3e020000u, 0x3e050000u, 0x3e080000u, 0x3e0b0000u,
    0x3e0e0000u, 0x3e110000u, 0x3e140000u, 0x3e170000u, 0x3e1a0000u, 0x3e1d0000u, 0x3e200000u, 0x3e230000u,
    0x3e260000u, 0x3e290000u, 0x3e2c0000u, 0x3e300000u, 0x3e330000u, 0x3e360000u, 0x3e3a0000u, 0x3e3d0000u,
    0x3e400000u, 0x3e440000u, 0x3e470000u, 0x3e4b0000u, 0x3e4e0000u, 0x3e520000u, 0x3e560000u, 0x3e590000u,
    0x3e5d0000u, 0x3e610000u, 0x3e650000u, 0x3e680000u, 0x3e6c0000u, 0x3e700000u, 0x3e740000u, 0x3e780000u,
    0x3e7c0000u, 0x3e800000u, 0x3e820000u, 0x3e840000u, 0x3e860000u, 0x3e880000u, 0x3e8a0000u, 0x3e8d0000u,
    0x3e8f0000u, 0x3e910000u, 0x3e930000u, 0x3e950000u, 0x3e980000u, 0x3e9a0000u, 0x3e9c0000u, 0x3e9e0000u,
    0x3ea10000u, 0x3ea30000u, 0x3ea50000u, 0x3ea80000u, 0x3eaa0000u, 0x3ead0000u, 0x3eaf0000u, 0x3eb20000u,
    0x3eb40000u, 0x3eb60000u, 0x3eb90000u, 0x3ebc0000u, 0x3ebe0000u, 0x3ec10000u, 0x3ec30000u, 0x3ec60000u,
    0x3ec80000u, 0x3ecb0000u, 0x3ece0000u, 0x3ed10000u, 0x3ed30000u, 0x3ed60000u, 0x3ed90000u, 0x3edb0000u,
    0x3ede0000u, 0x3ee10000u, 0x3ee40000u, 0x3ee70000u, 0x3eea0000u, 0x3eed0000u, 0x3ef00000u, 0x3ef20000u,
    0x3ef50000u, 0x3ef80000u, 0x3efb0000u, 0x3efe0000u, 0x3f010000u, 0x3f020000u, 0x3f040000u, 0x3f050000u,
    0x3f070000u, 0x3f090000u, 0x3f0a0000u, 0x3f0c0000u, 0x3f0d0000u, 0x3f0f0000u, 0x3f110000u, 0x3f120000u,
    0x3f140000u, 0x3f160000u, 0x3f170000u, 0x3f190000u, 0x3f1b0000u, 0x3f1c0000u, 0x3f1e0000u, 0x3f200000u,
    0x3f210000u, 0x3f230000u, 0x3f250000u, 0x3f270000u, 0x3f290000u, 0x3f2a0000u, 0x3f2c0000u, 0x3f2e0000u,
    0x3f300000u, 0x3f320000u, 0x3f330000u, 0x3f350000u, 0x3f370000u, 0x3f390000u, 0x3f3b0000u, 0x3f3d0000u,
    0x3f3f0000u, 0x3f410000u, 0x3f430000u, 0x3f450000u, 0x3f470000u, 0x3f490000u, 0x3f4b0000u, 0x3f4d0000u,
    0x3f4f0000u, 0x3f510000u, 0x3f530000u, 0x3f550000u, 0x3f570000u, 0x3f590000u, 0x3f5b0000u, 0x3f5d0000u,
    0x3f5f0000u, 0x3f610000u, 0x3f630000u, 0x3f650000u, 0x3f680000u, 0x3f6a0000u, 0x3f6c0000u, 0x3f6e0000u,
    0x3f700000u, 0x3f730000u, 0x3f750000u, 0x3f770000u, 0x3f790000u, 0x3f7b0000u, 0x3f7e0000u, 0x3f800000u,
};

std::uint32_t SrgbTable(SpirvEmitterState& state) {
    if (state.srgbTableVariable != 0u) return state.srgbTableVariable;
    std::array<std::uint32_t, SrgbToLinear.size()> words{};
    for (std::size_t index = 0; index < words.size(); ++index) words[index] = ConstantU32(state, SrgbToLinear[index]);
    const auto arrayType = state.module.Type(spv::OpTypeArray, TypeU32(state), ConstantU32(state, static_cast<std::uint32_t>(words.size())));
    const auto table = state.module.Constant(spv::OpConstantComposite, arrayType, std::span<const std::uint32_t>(words));
    state.srgbTableVariable = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, arrayType), spv::StorageClassPrivate, table);
    return state.srgbTableVariable;
}

std::uint32_t DecodeSrgbTexel(SpirvEmitterState& state, std::uint32_t color) {
    const auto pointerType = TypePointer(state, spv::StorageClassPrivate, TypeU32(state));
    const auto table = SrgbTable(state);
    std::uint32_t components[4] = {};
    for (std::uint32_t index = 0; index < 4u; index++) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeF32(state), value, color, index);
        const auto scaled = Binary(state, spv::OpFAdd, TypeF32(state), Binary(state, spv::OpFMul, TypeF32(state), value, ConstantF32Value(state, 255.0f)), ConstantF32Value(state, 0.5f));
        const auto code = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, TypeU32(state), code, GlslStd450(state), GLSLstd450UMin, Unary(state, spv::OpConvertFToU, TypeU32(state), scaled), ConstantU32(state, 255u));
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, table, code);
        const auto bits = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), bits, pointer);
        components[index] = Unary(state, spv::OpBitcast, TypeF32(state), bits);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 4), result, components[0], components[1], components[2], components[3]);
    return result;
}

bool ReportsLayers(RdnaImageDimension requested) {
    return requested != RdnaImageDimension::Dim1D && requested != RdnaImageDimension::Dim2D && requested != RdnaImageDimension::Dim2DMsaa;
}

std::uint32_t DescriptorDimensions(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto resource = access.mem.resource;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto zero = ConstantU32(state, 0u);
    const auto one = ConstantU32(state, 1u);
    const auto id = PipelineSpecialization::DescriptorQueryBase + 4u * resource;
    const auto word = [&](std::uint32_t index, std::uint32_t slot) {
        if (state.registrationModules) return RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + index);
        return state.module.SpecializationConstant(u32, id + slot, 0u);
    };
    const auto extract = [&](std::uint32_t value, std::uint32_t offset, std::uint32_t bits) {
        return EmitBitFieldUExtract(state, value, ConstantU32(state, offset), ConstantU32(state, bits));
    };
    const auto add = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpIAdd, u32, left, right); };
    const auto either = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpLogicalOr, boolean, left, right); };
    const auto address = word(1u, 0u);
    const auto extent = word(2u, 1u);
    const auto view = word(3u, 3u);
    const auto slices = word(4u, 2u);
    const auto present = state.registrationModules
        ? Binary(state, spv::OpIEqual, boolean, EmitAndConstant(state, RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, flags) / sizeof(std::uint32_t)), 1u), zero)
        : Binary(state, spv::OpINotEqual, boolean, view, zero);
    const auto type = extract(view, 28u, 4u);
    const auto is = [&](enum ShaderRecompiler::ImageType expected) { return Binary(state, spv::OpIEqual, boolean, type, ConstantU32(state, static_cast<std::uint32_t>(expected))); };
    const auto volume = is(ShaderRecompiler::ImageType::Color3D);
    const auto cube = is(ShaderRecompiler::ImageType::Cube);
    const auto multisampled = either(is(ShaderRecompiler::ImageType::Color2DMsaa), is(ShaderRecompiler::ImageType::Color2DMsaaArray));
    const auto line = either(is(ShaderRecompiler::ImageType::Color1D), is(ShaderRecompiler::ImageType::Color1DArray));
    const auto single = either(is(ShaderRecompiler::ImageType::Color1D), either(is(ShaderRecompiler::ImageType::Color2D), is(ShaderRecompiler::ImageType::Color2DMsaa)));
    const auto firstLevel = Select(state, u32, multisampled, zero, extract(view, 12u, 4u));
    const auto lastLevel = Select(state, u32, multisampled, zero, extract(view, 16u, 4u));
    const auto levels = Select(state, u32, present, add(Binary(state, spv::OpISub, u32, lastLevel, firstLevel), one), zero);
    const auto lod = AddressU32(ctx, access, 0);
    const auto exists = Binary(state, spv::OpULessThan, boolean, lod, levels);
    const auto level = add(firstLevel, Select(state, u32, exists, lod, zero));
    const auto inRange = Binary(state, spv::OpLogicalAnd, boolean, exists, Binary(state, spv::OpUGreaterThanEqual, boolean, level, extract(address, 16u, 4u)));
    const auto atLevel = [&](std::uint32_t lastTexel) {
        const auto size = Binary(state, spv::OpShiftRightLogical, u32, add(lastTexel, one), level);
        return Select(state, u32, Binary(state, spv::OpIEqual, boolean, size, zero), one, size);
    };
    const auto width = atLevel(Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftLeftLogical, u32, extract(extent, 0u, 12u), ConstantU32(state, 2u)), extract(address, 30u, 2u)));
    const auto height = atLevel(extract(extent, 14u, 14u));
    const auto lastSlice = extract(slices, 0u, 13u);
    auto layers = zero;
    if (ReportsLayers(access.mem.imageDimension)) {
        const auto count = add(Binary(state, spv::OpISub, u32, lastSlice, extract(slices, 16u, 13u)), one);
        const auto faces = Select(state, u32, Binary(state, spv::OpIEqual, boolean, count, one), ConstantU32(state, 6u), count);
        layers = Select(state, u32, single, one, Select(state, u32, cube, faces, count));
    }
    layers = Select(state, u32, volume, atLevel(lastSlice), layers);
    const auto component = [&](std::uint32_t value) { return Select(state, u32, inRange, value, zero); };
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), size, component(width), component(Select(state, u32, line, layers, height)), component(Select(state, u32, line, zero, layers)), levels);
    return size;
}

std::uint32_t QueryDimensions(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    if (ResourceMaterializer::DescriptorOnlyQuery(access.image)) return DescriptorDimensions(ctx, access);
    const auto dimension = access.image.dimension;
    const auto& info = RdnaImageDimensionInfoFor(dimension);
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    const auto size = state.module.AllocateId();
    const auto lod = AddressU32(ctx, access, 0);
    std::uint32_t levels = ConstantU32(state, 1u);
    if (info.multisampled == 0u) {
        levels = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQueryLevels, TypeU32(state), levels, image);
    }
    const auto inRange = Binary(state, spv::OpULessThan, TypeBool(state), lod, levels);
    std::uint32_t level = 0u;
    if (info.multisampled != 0u) {
        state.module.AddFunction(spv::OpImageQuerySize, ImageViewSizeType(state, dimension), size, image);
    } else {
        level = Select(state, TypeU32(state), inRange, lod, ConstantU32(state, 0));
        state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, dimension), size, image, level);
    }
    const auto components = info.coordinateComponents;
    std::uint32_t result[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), levels};
    if (components == 1u) {
        result[0] = size;
    } else {
        for (std::uint32_t index = 0; index < components; index++) {
            result[index] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), result[index], size, index);
        }
    }
    if (const auto guest = ScaledGuestExtent(state, access)) {
        for (std::uint32_t axis = 0; axis < 2u; ++axis) result[axis] = Select(state, TypeU32(state), guest->present, guest->axes[axis], result[axis]);
    }
    if (state.tableAccess.ownExtent != 0u) {
        const auto own = HasOwnExtent(state);
        for (std::uint32_t axis = 0; axis < std::min(info.spatialComponents, 2u); ++axis) result[axis] = Select(state, TypeU32(state), own, OwnLevelExtent(state, axis, level), result[axis]);
    }
    const auto requested = access.mem.imageDimension;
    if ((dimension == RdnaImageDimension::Dim2D || dimension == RdnaImageDimension::Dim2DMsaa) && (requested == RdnaImageDimension::Dim3D || (ReportsLayers(requested) && !GcnGuestShaders()))) {
        result[2] = ConstantU32(state, 1);
    }
    if (dimension == RdnaImageDimension::Dim1D && ReportsLayers(requested) && !GcnGuestShaders()) {
        result[1] = ConstantU32(state, 1);
    }
    if (!ReportsLayers(requested) && dimension != RdnaImageDimension::Dim3D && !(GcnGuestShaders() && access.image.cube)) {
        result[2] = ConstantU32(state, 0);
    }
    if (access.image.dimension == RdnaImageDimension::Dim2DArray && access.mem.imageDimension == RdnaImageDimension::Dim2DArray) {
        const auto limit = CubeFaceLimit(state, access.mem.resource);
        result[2] = Select(state, TypeU32(state), Binary(state, spv::OpINotEqual, TypeBool(state), limit, ConstantU32(state, 0u)), limit, result[2]);
    }
    for (std::uint32_t index = 0; index < 3u; index++) result[index] = Select(state, TypeU32(state), inRange, result[index], ConstantU32(state, 0));
    const auto vector = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), vector, result[0], result[1], result[2], result[3]);
    return vector;
}

std::uint32_t PackedOffset(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const ImageSampleLayout& layout) {
    auto& state = ctx.state;
    if (layout.offset == NoImageComponent || access.mem.imageAddressComponents <= layout.offset) {
        ctx.Fail(access.inst, "has no texel offset in the image address");
    }
    const auto components = RdnaImageDimensionInfoFor(access.image.dimension).spatialComponents;
    const auto packed = Unary(state, spv::OpBitcast, TypeI32(state), AddressU32(ctx, access, layout.offset));
    std::uint32_t values[3] = {};
    for (std::uint32_t index = 0; index < components; index++) {
        values[index] = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitFieldSExtract, TypeI32(state), values[index], packed, ConstantU32(state, index * 8u), ConstantU32(state, 6));
    }
    if (access.image.remappedDepth1D && components >= 2u) {
        values[1] = ConstantI32(state, 0);
    }
    if (components == 1u) {
        return values[0];
    }
    const auto result = state.module.AllocateId();
    if (components == 3u) {
        state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 3), result, values[0], values[1], values[2]);
    } else {
        state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 2), result, values[0], values[1]);
    }
    return result;
}

std::uint32_t ExtInst(SpirvEmitterState& state, std::uint32_t type, std::uint32_t op, std::initializer_list<std::uint32_t> arguments) {
    const auto result = state.module.AllocateId();
    std::vector<std::uint32_t> words{spv::OpExtInst, type, result, GlslStd450(state), op};
    words.insert(words.end(), arguments);
    state.module.AddFunction(words);
    return result;
}

std::uint32_t ComponentOf(SpirvEmitterState& state, std::uint32_t type, std::uint32_t composite, std::uint32_t components, std::uint32_t index) {
    if (components == 1u) return composite;
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, type, result, composite, index);
    return result;
}

std::uint32_t CompositeOf(SpirvEmitterState& state, std::uint32_t type, const std::vector<std::uint32_t>& components) {
    if (components.size() == 1u) return components.front();
    const auto result = state.module.AllocateId();
    std::vector<std::uint32_t> words{spv::OpCompositeConstruct, type, result};
    words.insert(words.end(), components.begin(), components.end());
    state.module.AddFunction(words);
    return result;
}

std::uint32_t ClampTexelOffset(SpirvEmitterState& state, std::uint32_t components, std::uint32_t& offset, std::int32_t low, std::int32_t high) {
    const auto type = components == 1u ? TypeI32(state) : TypeI32Vector(state, components);
    const auto splat = [&](std::int32_t value) {
        const auto constant = ConstantI32(state, value);
        if (components == 1u) return constant;
        if (components == 2u) return state.module.Constant(spv::OpConstantComposite, type, constant, constant);
        return state.module.Constant(spv::OpConstantComposite, type, constant, constant, constant);
    };
    const auto full = offset;
    offset = ExtInst(state, type, GLSLstd450SClamp, {full, splat(low), splat(high)});
    return Binary(state, spv::OpISub, type, full, offset);
}

std::uint32_t NanToZero(SpirvEmitterState& state, std::uint32_t value) {
    return Select(state, TypeF32(state), Unary(state, spv::OpIsNan, TypeBool(state), value), ZeroF32(state), value);
}

std::uint32_t SaturatedShaderBias(SpirvValueEmitContext& ctx, std::uint32_t bias) {
    auto& state = ctx.state;
    return EmitGlsl<GLSLstd450FClamp, IrType::F32>(state, NanToZero(state, bias), ConstantF32Value(state, -16.0f), ConstantF32Value(state, 16.0f - 1.0f / 256.0f));
}

std::uint32_t BeyondSamplerBiasLimit(SpirvEmitterState& state, std::uint32_t selector) {
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, TypeU32(state), selector, ConstantU32(state, 0x7fffffffu));
    return Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, 0x41700000u));
}

std::uint32_t ShiftedCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t texels, std::uint32_t lod) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto viewDimension = access.image.layerRows ? RdnaImageDimension::Dim2D : access.image.dimension;
    const auto& view = RdnaImageDimensionInfoFor(viewDimension);
    const auto spatial = setup.dimensionInfo.spatialComponents;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    auto level = ConstantI32(state, 0);
    if (lod != 0u) {
        const auto levels = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQueryLevels, u32, levels, image);
        const auto last = Binary(state, spv::OpISub, i32, Unary(state, spv::OpBitcast, i32, levels), ConstantI32(state, 1));
        const auto rounded = ExtInst(state, f32, GLSLstd450Floor, {Binary(state, spv::OpFAdd, f32, lod, ConstantF32(state, 0x3f000000u))});
        const auto bounded = ExtInst(state, f32, GLSLstd450NClamp, {rounded, ZeroF32(state), ConstantF32(state, 0x41f80000u)});
        level = ExtInst(state, i32, GLSLstd450SClamp, {Unary(state, spv::OpConvertFToS, i32, bounded), ConstantI32(state, 0), last});
    }
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, viewDimension), size, image, level);
    std::vector<std::uint32_t> shift(view.coordinateComponents, ZeroF32(state));
    for (std::uint32_t index = 0; index < spatial; index++) {
        const auto extent = Unary(state, spv::OpConvertUToF, f32, ComponentOf(state, u32, size, view.coordinateComponents, index));
        const auto offset = Unary(state, spv::OpConvertSToF, f32, ComponentOf(state, i32, texels, spatial, index));
        shift[index] = Binary(state, spv::OpFDiv, f32, offset, extent);
    }
    const auto type = view.coordinateComponents == 1u ? f32 : TypeF32Vector(state, view.coordinateComponents);
    const auto sum = Binary(state, spv::OpFAdd, type, setup.coord, CompositeOf(state, type, shift));
    state.module.AddAnnotation(spv::OpDecorate, sum, spv::DecorationNoContraction);
    return sum;
}

std::uint32_t GradientLod(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t gradX, std::uint32_t gradY) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto components = setup.dimensionInfo.spatialComponents;
    const auto type = components == 1u ? f32 : TypeF32Vector(state, components);
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, access.image.dimension), size, LoadSampledImageDescriptor(state, access.mem.resource), ConstantI32(state, 0));
    const auto viewComponents = setup.dimensionInfo.coordinateComponents;
    std::vector<std::uint32_t> extents;
    for (std::uint32_t index = 0; index < components; index++) {
        extents.push_back(Unary(state, spv::OpConvertUToF, f32, ComponentOf(state, TypeU32(state), size, viewComponents, index)));
    }
    const auto extent = CompositeOf(state, type, extents);
    const auto length = [&](std::uint32_t gradient) {
        return ExtInst(state, f32, GLSLstd450Length, {Binary(state, spv::OpFMul, type, gradient, extent)});
    };
    return ExtInst(state, f32, GLSLstd450Log2, {ExtInst(state, f32, GLSLstd450FMax, {length(gradX), length(gradY)})});
}

std::uint32_t QueriedLod(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t bias) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto sampled = MakeSampledImage(state, access.mem.resource, access.mem.sampler);
    const auto coord = CoordF32(ctx, access, setup.layout.coord, setup.dimensionInfo.spatialComponents, AddressDimension(access).spatialComponents);
    const auto lods = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQueryLod, TypeF32Vector(state, 2), lods, sampled, coord);
    if (bias == 0u) return ComponentOf(state, f32, lods, 2u, 0u);
    return Binary(state, spv::OpFAdd, f32, ComponentOf(state, f32, lods, 2u, 1u), bias);
}

std::uint32_t SamplerClampedLod(SpirvEmitterState& state, std::uint32_t sampler, std::uint32_t lod) {
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto words = state.module.SpecializationConstant(u32, PipelineSpecialization::GatherLodBase + sampler, 4u << 24u);
    const auto field = [&](std::uint32_t shift, std::uint32_t mask) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, words, ConstantU32(state, shift)), mask); };
    const auto fixedLod = [&](std::uint32_t shift) { return Binary(state, spv::OpFMul, f32, Unary(state, spv::OpConvertUToF, f32, field(shift, 0xfffu)), ConstantF32(state, 0x3b800000u)); };
    const auto clamped = ExtInst(state, f32, GLSLstd450NClamp, {lod, fixedLod(0u), fixedLod(12u)});
    const auto mipNone = Binary(state, spv::OpINotEqual, TypeBool(state), field(30u, 1u), ConstantU32(state, 0u));
    return Select(state, f32, mipNone, ZeroF32(state), clamped);
}

std::uint32_t FoldedOffsetCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto components = setup.dimensionInfo.spatialComponents;
    const auto type = components == 1u ? TypeF32(state) : TypeF32Vector(state, components);
    const auto offset = Unary(state, spv::OpConvertSToF, type, PackedOffset(ctx, access, setup.layout));
    if (state.fusedExactArithmetic) {
        auto one = ConstantF32(state, 0x3f800000u);
        if (components != 1u) {
            const auto ones = state.module.AllocateId();
            std::vector<std::uint32_t> words{spv::OpCompositeConstruct, type, ones};
            words.insert(words.end(), components, one);
            state.module.AddFunction(words);
            one = ones;
        }
        const auto fused = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, type, fused, GlslStd450(state), GLSLstd450Fma, one, setup.coord, offset);
        state.module.AddAnnotation(spv::OpDecorate, fused, spv::DecorationNoContraction);
        return fused;
    }
    const auto sum = Binary(state, spv::OpFAdd, type, setup.coord, offset);
    state.module.AddAnnotation(spv::OpDecorate, sum, spv::DecorationNoContraction);
    return sum;
}

bool MirrorsSampleIfUnnormalized(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    const auto dimension = access.image.dimension;
    return !setup.dref && !access.image.cube && (dimension == RdnaImageDimension::Dim1D || dimension == RdnaImageDimension::Dim2D) && MirrorsIfUnnormalized(ctx.state.program.Info().samplers.at(access.mem.sampler));
}

bool ScalesSampleIfUnnormalized(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    const auto dimension = access.image.dimension;
    return !setup.dref && !access.image.cube && (dimension == RdnaImageDimension::Dim1D || dimension == RdnaImageDimension::Dim2D) && ScalesIfUnnormalized(ctx.state.program.Info().samplers.at(access.mem.sampler));
}

std::uint32_t ScaledUnnormalizedCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t coord) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto components = setup.dimensionInfo.spatialComponents;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, access.image.dimension), size, LoadSampledImageDescriptor(state, access.mem.resource), ConstantU32(state, 0u));
    const auto guest = ScaledGuestExtent(state, access);
    std::array<std::uint32_t, 2> values{};
    for (std::uint32_t index = 0; index < components; ++index) {
        auto x = coord;
        auto extent = size;
        if (components != 1u) {
            x = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, f32, x, coord, index);
            extent = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, extent, size, index);
            if (guest) extent = Select(state, u32, guest->present, guest->axes[index], extent);
        }
        values[index] = Binary(state, spv::OpFDiv, f32, x, Unary(state, spv::OpConvertUToF, f32, extent));
    }
    if (components == 1u) return values[0];
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, values[0], values[1]);
    return result;
}

std::uint32_t QuantizedUnnormalizedCoord(SpirvValueEmitContext& ctx, const SampleSetup& setup, std::uint32_t coord, std::uint32_t control) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto flag = [&](std::uint32_t mask) { return Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, control, ConstantU32(state, mask)), ConstantU32(state, 0u)); };
    const auto ext = [&](std::uint32_t op, std::uint32_t value) {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, result, GlslStd450(state), op, value);
        return result;
    };
    const auto quantize = [&](std::uint32_t value, bool half) {
        const auto small = Binary(state, spv::OpFOrdLessThan, boolean, ext(GLSLstd450FAbs, value), ConstantF32(state, half ? 0x4a800000u : 0x47000000u));
        const auto bounded = Select(state, f32, small, value, ZeroF32(state));
        const auto scaled = Binary(state, spv::OpFMul, f32, bounded, ConstantF32(state, half ? 0x40000000u : 0x43800000u));
        const auto down = ext(GLSLstd450Floor, scaled);
        const auto rounded = half ? down : Select(state, f32, flag(2u), down, ext(GLSLstd450RoundEven, scaled));
        return Select(state, f32, small, Binary(state, spv::OpFMul, f32, rounded, ConstantF32(state, half ? 0x3f000000u : 0x3b800000u)), value);
    };
    const auto components = setup.dimensionInfo.spatialComponents;
    std::array<std::uint32_t, 2> values{};
    for (std::uint32_t index = 0; index < components; ++index) {
        auto value = coord;
        if (components != 1u) {
            value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, f32, value, coord, index);
        }
        const auto fixed = quantize(value, false);
        values[index] = Select(state, f32, flag(4u), quantize(fixed, true), fixed);
    }
    if (components == 1u) return values[0];
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, values[0], values[1]);
    return result;
}

std::uint32_t MirroredUnnormalizedCoord(SpirvValueEmitContext& ctx, const SampleSetup& setup, std::uint32_t coord, std::uint32_t axes, std::uint32_t control) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto components = setup.dimensionInfo.spatialComponents;
    std::array<std::uint32_t, 2> values{};
    for (std::uint32_t index = 0; index < components; ++index) {
        auto x = coord;
        if (components != 1u) {
            x = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, f32, x, coord, index);
        }
        const auto mirrors = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, axes, ConstantU32(state, 1u << index)), ConstantU32(state, 0u));
        const auto negative = Binary(state, spv::OpFOrdLessThan, boolean, x, ConstantF32(state, 0u));
        const auto below = Unary(state, spv::OpBitcast, f32, Binary(state, spv::OpISub, u32, Unary(state, spv::OpBitcast, u32, Unary(state, spv::OpFNegate, f32, x)), ConstantU32(state, 1u)));
        const auto nonMcFolded = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, nonMcFolded, GlslStd450(state), GLSLstd450FMax, Select(state, f32, negative, below, x), ConstantF32(state, 0x3f000000u));
        const auto mc = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, control, ConstantU32(state, 1u)), ConstantU32(state, 0u));
        const auto linear = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, control, ConstantU32(state, 4u)), ConstantU32(state, 0u));
        const auto indexFloor = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, indexFloor, GlslStd450(state), GLSLstd450Floor, x);
        const auto center = Binary(state, spv::OpFSub, f32, Unary(state, spv::OpFNegate, f32, indexFloor), ConstantF32(state, 0x3f000000u));
        const auto mcReflected = Select(state, f32, linear, Unary(state, spv::OpFNegate, f32, x), center);
        const auto mcFolded = Select(state, f32, negative, mcReflected, x);
        const auto folded = Select(state, f32, mc, mcFolded, nonMcFolded);
        values[index] = Select(state, f32, mirrors, folded, x);
    }
    if (components == 1u) return values[0];
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, values[0], values[1]);
    return result;
}

std::uint32_t HalfBorderClampedCoord(SpirvValueEmitContext& ctx, const SampleSetup& setup, std::uint32_t coord, std::uint32_t axes, std::uint32_t size) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto components = setup.dimensionInfo.spatialComponents;
    std::array<std::uint32_t, 2> values{};
    for (std::uint32_t index = 0; index < components; ++index) {
        auto x = coord;
        auto extent = size;
        if (components != 1u) {
            x = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, f32, x, coord, index);
            extent = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, extent, size, index);
        }
        const auto clamped = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, clamped, GlslStd450(state), GLSLstd450FClamp, x, ConstantF32(state, 0u), Unary(state, spv::OpConvertUToF, f32, extent));
        const auto halfBorder = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, axes, ConstantU32(state, 1u << index)), ConstantU32(state, 0u));
        values[index] = Select(state, f32, halfBorder, clamped, x);
    }
    if (components == 1u) return values[0];
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, values[0], values[1]);
    return result;
}

std::uint32_t HalfBorderUnnormalizedCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t coord, std::uint32_t axes) {
    auto& state = ctx.state;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, access.image.dimension), size, LoadSampledImageDescriptor(state, access.mem.resource), ConstantU32(state, 0u));
    return HalfBorderClampedCoord(ctx, setup, coord, axes, GuestSize(state, ScaledGuestExtent(state, access), size, ImageViewSizeType(state, access.image.dimension)));
}

std::uint32_t HorizontalOffsets(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto components = RdnaImageDimensionInfoFor(access.image.dimension).spatialComponents;
    if (components != 1u && components != 2u) {
        ctx.Fail(access.inst, "has horizontal gather offsets for an unsupported image dimension");
    }
    const auto count = ConstantU32(state, 4);
    const auto elementType = components == 1u ? TypeI32(state) : TypeI32Vector(state, 2);
    const auto arrayType = state.module.Type(spv::OpTypeArray, elementType, count);
    std::uint32_t offsets[4] = {};
    for (std::uint32_t index = 0; index < 4u; index++) {
        const auto x = ConstantI32(state, static_cast<std::int32_t>(index) - 1);
        if (components == 1u) {
            offsets[index] = x;
        } else {
            offsets[index] = state.module.Constant(spv::OpConstantComposite, TypeI32Vector(state, 2), x, ConstantI32(state, 0));
        }
    }
    return state.module.Constant(spv::OpConstantComposite, arrayType, offsets[0], offsets[1], offsets[2], offsets[3]);
}

SpirvBufferFormatInfo ImageConversionFormat(const ImageResource& image) {
    const auto format = image.conversionFormat;
    if (format == IrBufferFormat::Invalid) {
        return {};
    }
    const auto info = GetImageFormatInfo(format);
    const auto remapped = image.resourceClass == ImageResourceClass::Storage ? RemapStorageTextureFormat(format) : RemapTextureFormat(format);
    if (SampledTextureNumericClass(remapped) != IrTextureNumericClass::Uint || remapped == format || (info.type != SpirvFormatComponentType::Uint && info.type != SpirvFormatComponentType::Sint && info.type != SpirvFormatComponentType::Unorm && info.type != SpirvFormatComponentType::Snorm && info.type != SpirvFormatComponentType::Uscaled && info.type != SpirvFormatComponentType::Sscaled && info.type != SpirvFormatComponentType::Float) || !info.packedBitfield || (info.byteSize != 2u && info.byteSize != 4u) || info.componentCount == 0u || info.componentCount > 4u) {
        throw std::runtime_error("image conversion format is not a packed 16-bit or 32-bit integer, normalized, scaled or float format");
    }
    return info;
}

void RequireConvertedUnormAccess(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SpirvBufferFormatInfo& info) {
    for (std::uint32_t component = 0; component < 4u; component++) {
        const auto selector = (access.image.shaderSwizzle >> (component * 3u)) & 7u;
        if (selector >= 4u && selector - 4u >= info.componentCount && info.byteSize != 2u) {
            ctx.Fail(access.inst, "selects a channel the converted image format does not have");
        }
    }
}

enum class ConversionKind : std::uint32_t {
    Raw,
    Unorm,
    UFloat,
    UFloat6E4,
};

struct ConversionComponent {
    ConversionKind kind = ConversionKind::Raw;
    std::uint32_t offset = 0;
    std::uint32_t bits = 0;
};

std::optional<std::array<ConversionComponent, 4>> DataDrivenConversion(const ImageResource& mode) {
    if (mode.conversionFormat == IrBufferFormat::Invalid || mode.conversionFormat == FmaskExpansion || mode.srgbDecode || mode.depthBits || mode.depthUnorm16 || mode.packedFormat != IrBufferFormat::Invalid || mode.numericClass != IrTextureNumericClass::Uint) return std::nullopt;
    const auto info = ImageConversionFormat(mode);
    std::array<ConversionComponent, 4> components{};
    for (std::uint32_t component = 0u; component < components.size(); ++component) {
        const auto physical = component % info.componentCount;
        auto& entry = components[component];
        entry.offset = info.componentBitOffset[physical];
        entry.bits = info.componentBits[physical];
        if (info.format == IrBufferFormat::Format6E4Float) {
            entry.kind = physical < 3u ? ConversionKind::UFloat6E4 : ConversionKind::Unorm;
        } else if (info.type == SpirvFormatComponentType::Uint) {
            entry.kind = ConversionKind::Raw;
        } else if (info.type == SpirvFormatComponentType::Unorm) {
            entry.kind = ConversionKind::Unorm;
        } else if (info.type == SpirvFormatComponentType::Float && (entry.bits == 10u || entry.bits == 11u)) {
            entry.kind = ConversionKind::UFloat;
        } else {
            return std::nullopt;
        }
        if (entry.bits == 0u || entry.bits >= 32u) return std::nullopt;
    }
    return components;
}

bool MergedConversionModes(const IrValue& inst, const MemoryInfo& memory, const ImageResource& a, const ImageResource& b) {
    if (inst.Opcode() != IrOpcode::ImageRead || memory.dataBits != 32u || memory.imagePacked || memory.imageByElements != 0u || a.table == NoTable || a.conversionFormat == b.conversionFormat) return false;
    if (!DataDrivenConversion(a).has_value() || !DataDrivenConversion(b).has_value()) return false;
    auto left = a;
    auto right = b;
    left.conversionFormat = IrBufferFormat::Invalid;
    right.conversionFormat = IrBufferFormat::Invalid;
    right.shaderSwizzle = left.shaderSwizzle;
    return left == right;
}

std::uint32_t UnpackConversionModes(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t texel) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto& modes = state.tableAccess.conversionModes;
    std::vector<std::uint32_t> chosen;
    std::vector<std::array<ConversionComponent, 4>> layouts;
    std::vector<std::uint32_t> ones;
    for (const auto& [index, mode] : modes) {
        const auto info = ImageConversionFormat(*mode);
        if (info.type == SpirvFormatComponentType::Unorm || info.type == SpirvFormatComponentType::Float) RequireConvertedUnormAccess(ctx, ImageEmitAccess{access.inst, access.mem, *mode, access.address}, info);
        const auto layout = DataDrivenConversion(*mode);
        if (!layout.has_value()) ctx.Fail(access.inst, "merges an image mode whose conversion is not data-driven");
        layouts.push_back(*layout);
        ones.push_back(ConstantU32(state, FormattedConstantBits(info, SpirvFormattedSourceKind::One)));
        chosen.push_back(Binary(state, spv::OpIEqual, boolean, state.tableAccess.modeSelector, ConstantU32(state, index)));
    }
    const auto choose = [&](const std::vector<std::uint32_t>& values) {
        auto result = values.back();
        for (std::size_t member = values.size() - 1u; member-- > 0u;) {
            if (values[member] != values.back()) result = Select(state, u32, chosen[member], values[member], result);
        }
        return result;
    };
    const auto chooseF32 = [&](const std::vector<std::uint32_t>& values) {
        auto result = values.back();
        for (std::size_t member = values.size() - 1u; member-- > 0u;) {
            if (values[member] != values.back()) result = Select(state, TypeF32(state), chosen[member], values[member], result);
        }
        return result;
    };
    const auto packed = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, packed, texel, 0u);
    std::array<std::uint32_t, 4> components{};
    for (std::uint32_t component = 0u; component < components.size(); ++component) {
        std::vector<std::uint32_t> offsets, widths, mantissas, scales;
        for (const auto& layout : layouts) {
            const auto& entry = layout[component];
            offsets.push_back(ConstantU32(state, entry.offset));
            widths.push_back(ConstantU32(state, entry.bits));
            mantissas.push_back(ConstantU32(state, entry.bits == 11u ? 6u : 5u));
            scales.push_back(ConstantF32Value(state, UFloatSubnormalScale(entry.bits)));
        }
        const auto width = choose(widths);
        const auto raw = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitFieldUExtract, u32, raw, packed, choose(offsets), width);
        std::vector<std::pair<ConversionKind, std::uint32_t>> kinds;
        for (const auto kind : {ConversionKind::Raw, ConversionKind::Unorm, ConversionKind::UFloat, ConversionKind::UFloat6E4}) {
            std::uint32_t any = 0u;
            for (std::size_t member = 0; member < layouts.size(); ++member) {
                if (layouts[member][component].kind != kind) continue;
                any = any == 0u ? chosen[member] : Binary(state, spv::OpLogicalOr, boolean, any, chosen[member]);
            }
            if (any != 0u) kinds.emplace_back(kind, any);
        }
        const auto convert = [&](ConversionKind kind) {
            switch (kind) {
                case ConversionKind::Raw: return raw;
                case ConversionKind::Unorm: return NormalizeFormatComponentWidth(state, SpirvFormatComponentType::Unorm, width, raw);
                case ConversionKind::UFloat: return EmitUFloatWidthToF32Bits(state, raw, choose(mantissas), chooseF32(scales));
                case ConversionKind::UFloat6E4: return EmitUFloat6E4ToF32Bits(state, raw);
            }
            FailEmit("unknown image conversion kind");
        };
        auto value = convert(kinds.back().first);
        for (std::size_t kind = kinds.size() - 1u; kind-- > 0u;) value = Select(state, u32, kinds[kind].second, convert(kinds[kind].first), value);
        components[component] = value;
    }
    const auto one = choose(ones);
    std::uint32_t selected[4] = {};
    for (std::uint32_t component = 0; component < 4u; component++) {
        selected[component] = RuntimeSwizzledComponent(state, SwizzleSelectorOf(state, access.mem.resource, component), components, one);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, selected[0], selected[1], selected[2], selected[3]);
    return result;
}

std::uint32_t ExpandFmaskTexel(SpirvEmitterState& state, const ImageEmitAccess& access, std::uint32_t texel) {
    const auto resource = access.mem.resource;
    const auto u32 = TypeU32(state);
    const auto format = state.registrationModules
        ? Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 1u), ConstantU32(state, 20u)), ConstantU32(state, 0x1ffu))
        : state.module.SpecializationConstant(u32, PipelineSpecialization::FmaskFormatBase + resource, 0u);
    auto layout = ConstantU32(state, 0u);
    for (auto value = static_cast<std::uint32_t>(IrBufferFormat::Fmask8_S2_F1); value <= static_cast<std::uint32_t>(IrBufferFormat::Fmask64_S16_F8); ++value) {
        const auto fmask = FmaskLayoutOf(static_cast<IrBufferFormat>(value));
        if (!fmask.has_value()) continue;
        layout = Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), format, ConstantU32(state, value)), ConstantU32(state, fmask->sampleBits | (fmask->samples << 8u) | (fmask->fragments << 16u)), layout);
    }
    const auto sampleBits = Binary(state, spv::OpBitwiseAnd, u32, layout, ConstantU32(state, 0xffu));
    const auto samples = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, layout, ConstantU32(state, 8u)), ConstantU32(state, 0xffu));
    const auto fragments = Binary(state, spv::OpShiftRightLogical, u32, layout, ConstantU32(state, 16u));
    const auto fragmentMask = Binary(state, spv::OpISub, u32, fragments, ConstantU32(state, 1u));
    const auto packedLow = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, packedLow, texel, 0u);
    const auto packedHigh = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, packedHigh, texel, 1u);
    auto expandedLow = ConstantU32(state, 0u);
    auto expandedHigh = ConstantU32(state, 0u);
    for (std::uint32_t sample = 0; sample < 16u; ++sample) {
        const auto offset = Binary(state, spv::OpIMul, u32, sampleBits, ConstantU32(state, sample));
        const auto shift = Binary(state, spv::OpBitwiseAnd, u32, offset, ConstantU32(state, 31u));
        const auto lowField = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitFieldUExtract, u32, lowField, packedLow, shift, sampleBits);
        const auto highField = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitFieldUExtract, u32, highField, packedHigh, shift, sampleBits);
        const auto field = Select(state, u32, Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), offset, ConstantU32(state, 32u)), highField, lowField);
        const auto index = Binary(state, spv::OpBitwiseAnd, u32, field, fragmentMask);
        const auto unknown = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, field, fragments), ConstantU32(state, 0u));
        const auto nibbleValue = Select(state, u32, unknown, Binary(state, spv::OpBitwiseOr, u32, index, ConstantU32(state, 8u)), index);
        const auto nibble = Select(state, u32, Binary(state, spv::OpULessThan, TypeBool(state), ConstantU32(state, sample), samples), nibbleValue, ConstantU32(state, 0u));
        const auto masked = Binary(state, spv::OpBitwiseAnd, u32, nibble, ConstantU32(state, 0xfu));
        auto& expanded = sample < 8u ? expandedLow : expandedHigh;
        expanded = Binary(state, spv::OpBitwiseOr, u32, expanded, Binary(state, spv::OpShiftLeftLogical, u32, masked, ConstantU32(state, (sample & 7u) * 4u)));
    }
    const auto firstShift = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpIMul, u32, samples, ConstantU32(state, 4u)), ConstantU32(state, 31u));
    const auto secondShift = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpIMul, u32, samples, ConstantU32(state, 8u)), ConstantU32(state, 31u));
    const auto replicate = Binary(state, spv::OpINotEqual, TypeBool(state), format, ConstantU32(state, static_cast<std::uint32_t>(IrBufferFormat::Fmask8_S2_F2)));
    const auto firstReplicationShift = Select(state, u32, replicate, firstShift, ConstantU32(state, 0u));
    const auto secondReplicationShift = Select(state, u32, replicate, secondShift, ConstantU32(state, 0u));
    auto replicatedLow = Binary(state, spv::OpBitwiseOr, u32, expandedLow, Binary(state, spv::OpShiftLeftLogical, u32, expandedLow, firstReplicationShift));
    replicatedLow = Binary(state, spv::OpBitwiseOr, u32, replicatedLow, Binary(state, spv::OpShiftLeftLogical, u32, replicatedLow, secondReplicationShift));
    const auto wide = Binary(state, spv::OpUGreaterThan, TypeBool(state), samples, ConstantU32(state, 8u));
    const std::array<std::uint32_t, 4> components{replicatedLow, expandedHigh, Select(state, u32, wide, replicatedLow, ConstantU32(state, 0u)), Select(state, u32, wide, expandedHigh, ConstantU32(state, 0u))};
    std::uint32_t selected[4] = {};
    for (std::uint32_t component = 0; component < 4u; component++) selected[component] = RuntimeSwizzledComponent(state, SwizzleSelectorOf(state, resource, component), components, ConstantU32(state, 1u));
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, selected[0], selected[1], selected[2], selected[3]);
    return result;
}

std::uint32_t UnpackImageTexel(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t texel) {
    auto& state = ctx.state;
    if (access.image.srgbDecode) {
        return DecodeSrgbTexel(state, texel);
    }
    if (access.image.conversionFormat == FmaskExpansion) {
        return ExpandFmaskTexel(state, access, texel);
    }
    if (!state.tableAccess.conversionModes.empty() && access.image.conversionFormat != IrBufferFormat::Invalid) return UnpackConversionModes(ctx, access, texel);
    const auto info = ImageConversionFormat(access.image);
    if (info.format == IrBufferFormat::Invalid) {
        return texel;
    }
    const bool unorm = info.type == SpirvFormatComponentType::Unorm || info.type == SpirvFormatComponentType::Snorm || info.type == SpirvFormatComponentType::Float;
    const bool scaled = info.type == SpirvFormatComponentType::Uscaled || info.type == SpirvFormatComponentType::Sscaled;
    if (unorm) {
        RequireConvertedUnormAccess(ctx, access, info);
    }
    const auto packed = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), packed, texel, 0u);
    std::array<std::uint32_t, 4> components{ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
    for (std::uint32_t component = 0; component < info.componentCount; component++) {
        components[component] = state.module.AllocateId();
        const auto extract = info.type == SpirvFormatComponentType::Sint || info.type == SpirvFormatComponentType::Snorm || info.type == SpirvFormatComponentType::Sscaled ? spv::OpBitFieldSExtract : spv::OpBitFieldUExtract;
        state.module.AddFunction(extract, TypeU32(state), components[component], packed, ConstantU32(state, info.componentBitOffset[component]), ConstantU32(state, info.componentBits[component]));
        if (unorm || scaled) {
            components[component] = NormalizeFormatComponent(state, info, component, components[component]);
        }
    }
    for (std::uint32_t component = info.componentCount; component < 4u; component++) {
        components[component] = components[component % info.componentCount];
    }
    std::uint32_t selected[4] = {};
    for (std::uint32_t component = 0; component < 4u; component++) {
        selected[component] = RuntimeSwizzledComponent(state, SwizzleSelectorOf(state, access.mem.resource, component), components, ConstantU32(state, FormattedConstantBits(info, SpirvFormattedSourceKind::One)));
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, selected[0], selected[1], selected[2], selected[3]);
    return result;
}

std::uint32_t LoadedTexelResult(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t texel, IrTextureNumericClass numericClass) {
    auto& state = ctx.state;
    const auto unpacked = UnpackImageTexel(ctx, access, texel);
    if (access.mem.dataBits != 16u || access.image.srgbDecode || access.image.conversionFormat == FmaskExpansion) {
        return ResultVector(ctx, access, unpacked, numericClass, false, false);
    }
    const auto info = ImageConversionFormat(access.image);
    if (info.format == IrBufferFormat::Invalid || (info.type != SpirvFormatComponentType::Unorm && info.type != SpirvFormatComponentType::Snorm && info.type != SpirvFormatComponentType::Uscaled && info.type != SpirvFormatComponentType::Sscaled && info.type != SpirvFormatComponentType::Float)) {
        return ResultVector(ctx, access, unpacked, numericClass, false, false);
    }
    return ResultVector(ctx, access, Unary(state, spv::OpBitcast, TypeF32Vector(state, 4), unpacked), IrTextureNumericClass::Float, false, false);
}

SpirvBufferFormatInfo PackedTexelFormat(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    const auto format = access.image.packedFormat;
    if (format == IrBufferFormat::Invalid || access.image.depthBits || access.image.conversionFormat != IrBufferFormat::Invalid) {
        ctx.Fail(access.inst, "accesses packed texels of an image without a packed format");
    }
    const auto info = GetImageFormatInfo(format);
    if (info.packedBitfield) {
        ctx.Fail(access.inst, "accesses packed texels of a bitfield format");
    }
    return info;
}

std::uint32_t PackedImageTexel(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t texel) {
    auto& state = ctx.state;
    const auto info = PackedTexelFormat(ctx, access);
    std::uint32_t texelBits = 0;
    for (std::uint32_t component = 0; component < info.componentCount; component++) {
        const auto bits = info.componentBits[component];
        const bool exact = info.type == SpirvFormatComponentType::Uint || info.type == SpirvFormatComponentType::Sint || (info.type == SpirvFormatComponentType::Unorm && bits <= 16u) || (info.type == SpirvFormatComponentType::Float && bits == 32u);
        if (!exact) {
            ctx.Fail(access.inst, "reads packed texels of a format whose bits are not recoverable from the view");
        }
        texelBits += bits;
    }
    const auto numericClass = access.image.numericClass;
    std::uint32_t words[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
    std::uint32_t position = 0;
    for (std::uint32_t component = 0; component < info.componentCount; component++) {
        const auto bits = info.componentBits[component];
        const auto scalar = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, ImageScalarType(state, numericClass), scalar, texel, component);
        std::uint32_t value;
        if (info.type == SpirvFormatComponentType::Unorm) {
            const auto scaled = Binary(state, spv::OpFMul, TypeF32(state), scalar, ConstantF32Value(state, static_cast<float>((1u << bits) - 1u)));
            value = Unary(state, spv::OpConvertFToU, TypeU32(state), Binary(state, spv::OpFAdd, TypeF32(state), scaled, ConstantF32Value(state, 0.5f)));
        } else {
            value = SampledComponentBits(ctx, scalar, numericClass);
        }
        if (bits < 32u) {
            value = Binary(state, spv::OpBitwiseAnd, TypeU32(state), value, ConstantU32(state, (1u << bits) - 1u));
        }
        const auto word = position / 32u;
        if (position % 32u != 0u) {
            value = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), value, ConstantU32(state, position % 32u));
        }
        words[word] = Binary(state, spv::OpBitwiseOr, TypeU32(state), words[word], value);
        position += bits;
    }
    if (access.mem.dataSigned && texelBits < 32u) {
        const auto shift = ConstantU32(state, 32u - texelBits);
        words[0] = Binary(state, spv::OpShiftRightArithmetic, TypeU32(state), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), words[0], shift), shift);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, words[0], words[1], words[2], words[3]);
    return result;
}

bool SelectsInShader(const ImageEmitAccess& access) {
    return ImageConversionFormat(access.image).format != IrBufferFormat::Invalid || access.image.depthBits;
}

std::uint32_t GatheredViewComponent(const ImageEmitAccess& access) {
    return SelectsInShader(access) ? 0u : ImageGatherComponent(EffectiveDmask(access.mem));
}

std::uint32_t UnpackImageGather(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t gathered) {
    auto& state = ctx.state;
    const auto info = ImageConversionFormat(access.image);
    if (info.format == IrBufferFormat::Invalid) {
        return gathered;
    }
    const auto component = ImageGatherComponent(EffectiveDmask(access.mem));
    const auto selector = SwizzleSelectorOf(state, access.mem.resource, component);
    std::uint32_t values[4] = {};
    for (std::uint32_t lane = 0; lane < 4u; lane++) {
        const auto packed = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), packed, gathered, lane);
        std::array<std::uint32_t, 4> components{};
        for (std::uint32_t index = 0u; index < components.size(); ++index) {
            const auto physical = index % info.componentCount;
            components[index] = state.module.AllocateId();
            state.module.AddFunction(spv::OpBitFieldUExtract, TypeU32(state), components[index], packed, ConstantU32(state, info.componentBitOffset[physical]), ConstantU32(state, info.componentBits[physical]));
        }
        values[lane] = RuntimeSwizzledComponent(state, selector, components, ConstantU32(state, 1u));
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, values[0], values[1], values[2], values[3]);
    return result;
}

std::uint32_t SnapImageCoordinate(SpirvEmitterState& state, std::uint32_t coord, std::uint32_t extent) {
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto shifted = [&](std::uint32_t op, std::uint32_t value, std::uint32_t amount) { return Binary(state, op, u32, value, amount); };
    const auto below = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpULessThan, boolean, value, ConstantU32(state, literal)); };
    const auto bits = Unary(state, spv::OpBitcast, u32, coord);
    const auto negative = Binary(state, spv::OpINotEqual, boolean, shifted(spv::OpShiftRightLogical, bits, ConstantU32(state, 31u)), ConstantU32(state, 0u));
    const auto exponent = EmitAndConstant(state, shifted(spv::OpShiftRightLogical, bits, ConstantU32(state, 23u)), 0xffu);
    const auto normal = Binary(state, spv::OpINotEqual, boolean, exponent, ConstantU32(state, 0u));
    const auto mantissa = Binary(state, spv::OpBitwiseOr, u32, EmitAndConstant(state, bits, 0x7fffffu), Select(state, u32, normal, ConstantU32(state, 0x800000u), ConstantU32(state, 0u)));
    const auto shift = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, u32, shift, GlslStd450(state), GLSLstd450UMin, Binary(state, spv::OpISub, u32, ConstantU32(state, 142u), Select(state, u32, normal, exponent, ConstantU32(state, 1u))), ConstantU32(state, 40u));
    const auto product = state.module.AllocateId();
    state.module.AddFunction(spv::OpUMulExtended, TypeU32Pair(state), product, mantissa, extent);
    const auto productLow = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, productLow, product, 0u);
    const auto productHigh = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, productHigh, product, 1u);
    const auto halfShift = Binary(state, spv::OpISub, u32, shift, ConstantU32(state, 1u));
    const auto halfInLow = below(halfShift, 32u);
    const auto halfLow = Select(state, u32, halfInLow, shifted(spv::OpShiftLeftLogical, ConstantU32(state, 1u), halfShift), ConstantU32(state, 0u));
    const auto halfHigh = Select(state, u32, halfInLow, ConstantU32(state, 0u), shifted(spv::OpShiftLeftLogical, ConstantU32(state, 1u), Binary(state, spv::OpISub, u32, halfShift, ConstantU32(state, 32u))));
    const auto quotient = Select(state, u32, below(shift, 32u), shifted(spv::OpShiftRightLogical, productLow, shift), shifted(spv::OpShiftRightLogical, productHigh, Binary(state, spv::OpISub, u32, shift, ConstantU32(state, 32u))));
    const auto even = Binary(state, spv::OpIEqual, boolean, EmitAndConstant(state, quotient, 1u), ConstantU32(state, 0u));
    const auto borrow = Select(state, u32, even, ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto biasLow = Binary(state, spv::OpISub, u32, halfLow, borrow);
    const auto biasHigh = Binary(state, spv::OpISub, u32, halfHigh, Select(state, u32, Binary(state, spv::OpLogicalAnd, boolean, even, Unary(state, spv::OpLogicalNot, boolean, halfInLow)), ConstantU32(state, 1u), ConstantU32(state, 0u)));
    const auto sum = state.module.AllocateId();
    state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), sum, productLow, biasLow);
    const auto sumLow = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, sumLow, sum, 0u);
    const auto carry = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, carry, sum, 1u);
    const auto sumHigh = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpIAdd, u32, productHigh, biasHigh), carry);
    const auto inLow = below(shift, 32u);
    const auto fromLow = Binary(state, spv::OpBitwiseOr, u32, shifted(spv::OpShiftRightLogical, sumLow, shift), shifted(spv::OpShiftLeftLogical, sumHigh, Binary(state, spv::OpISub, u32, ConstantU32(state, 32u), shift)));
    const auto fromHigh = shifted(spv::OpShiftRightLogical, sumHigh, Binary(state, spv::OpISub, u32, shift, ConstantU32(state, 32u)));
    const auto magnitude = Unary(state, spv::OpBitcast, i32, Select(state, u32, inLow, fromLow, fromHigh));
    return Select(state, i32, negative, Unary(state, spv::OpSNegate, i32, magnitude), magnitude);
}

std::uint32_t FoldImageCoordinate(SpirvEmitterState& state, std::uint32_t coord) {
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](float value) { return ConstantF32(state, std::bit_cast<std::uint32_t>(value)); };
    const auto exact = [&](std::uint32_t op, std::uint32_t lhs, std::uint32_t rhs) {
        const auto id = Binary(state, op, f32, lhs, rhs);
        state.module.AddAnnotation(spv::OpDecorate, id, spv::DecorationNoContraction);
        return id;
    };
    const auto ext = [&](std::uint32_t op, std::uint32_t value) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, id, GlslStd450(state), op, value);
        return id;
    };
    const auto side = Select(state, f32, Binary(state, spv::OpFOrdLessThan, boolean, coord, constant(0.0f)), constant(-64.0f), constant(64.0f));
    const auto pairs = ext(GLSLstd450Trunc, exact(spv::OpFMul, coord, constant(0.5f)));
    const auto phase = exact(spv::OpFSub, coord, exact(spv::OpFMul, pairs, constant(2.0f)));
    const auto folded = Select(state, f32, Unary(state, spv::OpIsInf, boolean, coord), side, exact(spv::OpFAdd, phase, side));
    const auto bounded = Select(state, f32, Binary(state, spv::OpFOrdLessThan, boolean, ext(GLSLstd450FAbs, coord), constant(64.0f)), coord, folded);
    return Select(state, f32, Unary(state, spv::OpIsNan, boolean, coord), constant(0.0f), bounded);
}

std::uint32_t EmitOneDimensionalGatherLz(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto numericClass = access.image.numericClass;
    const bool arrayed = access.image.dimension == RdnaImageDimension::Dim1DArray;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    auto width = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, arrayed ? TypeU32Vector(state, 2) : TypeU32(state), width, image, ConstantU32(state, 0));
    auto coord = setup.coord;
    std::uint32_t layer = 0;
    if (arrayed) {
        const auto size = width;
        width = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), width, size, 0u);
        coord = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeF32(state), coord, setup.coord, 0u);
        layer = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeF32(state), layer, setup.coord, 1u);
    }
    const auto widthF32 = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToF, TypeF32(state), widthF32, width);
    auto texel = Binary(state, spv::OpShiftRightArithmetic, TypeI32(state), Binary(state, spv::OpISub, TypeI32(state), SnapImageCoordinate(state, FoldImageCoordinate(state, coord), width), ConstantI32(state, 128)), ConstantI32(state, 8));
    if (setup.layout.offset != NoImageComponent) {
        texel = Binary(state, spv::OpIAdd, TypeI32(state), texel, PackedOffset(ctx, access, setup.layout));
    }
    const auto left = Unary(state, spv::OpConvertSToF, TypeF32(state), texel);
    const auto sampled = MakeSampledImage(state, access.mem.resource, access.mem.sampler);
    const auto vectorType = ImageVectorType(state, numericClass, 4);
    const auto scalarType = ImageScalarType(state, numericClass);
    const auto component = GatheredViewComponent(access);
    std::uint32_t values[2] = {};
    for (std::uint32_t index = 0; index < 2u; index++) {
        auto sampleCoord = Binary(state, spv::OpFDiv, TypeF32(state), Binary(state, spv::OpFAdd, TypeF32(state), left, ConstantF32(state, index == 0u ? 0x3f000000u : 0x3fc00000u)), widthF32);
        if (arrayed) {
            const auto pair = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), pair, sampleCoord, layer);
            sampleCoord = pair;
        }
        const auto sample = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageSampleExplicitLod, vectorType, sample, sampled, sampleCoord, spv::ImageOperandsLodMask, ZeroF32(state));
        values[index] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, scalarType, values[index], sample, component);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, vectorType, result, values[0], values[1], values[1], values[0]);
    return result;
}

std::uint32_t SnapGatherCoordinate(SpirvEmitterState& state, std::uint32_t raw, std::uint32_t extent, std::uint32_t mode) {
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
    const auto exact = [&](std::uint32_t op, std::uint32_t type, std::uint32_t lhs, std::uint32_t rhs) {
        const auto id = Binary(state, op, type, lhs, rhs);
        state.module.AddAnnotation(spv::OpDecorate, id, spv::DecorationNoContraction);
        return id;
    };
    const auto floorOf = [&](std::uint32_t value) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, id, GlslStd450(state), GLSLstd450Floor, value);
        return id;
    };
    const auto finite = Select(state, f32, Unary(state, spv::OpIsInf, boolean, raw), Select(state, f32, Binary(state, spv::OpFOrdLessThan, boolean, raw, ConstantF32(state, 0u)), ConstantF32(state, 0xc2800000u), ConstantF32(state, 0x42800000u)), raw);
    const auto coord = Select(state, f32, Unary(state, spv::OpIsNan, boolean, raw), ConstantF32(state, 0u), finite);
    const auto wrapped = exact(spv::OpFSub, f32, coord, floorOf(coord));
    const auto mirrored = exact(spv::OpFSub, f32, coord, exact(spv::OpFMul, f32, floorOf(exact(spv::OpFMul, f32, coord, ConstantF32(state, 0x3f000000u))), ConstantF32(state, 0x40000000u)));
    const auto bounded = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, bounded, GlslStd450(state), GLSLstd450FClamp, coord, ConstantF32(state, 0xc2800000u), ConstantF32(state, 0x42800000u));
    const auto reduced = Select(state, f32, equal(mode, 0u), wrapped, Select(state, f32, equal(mode, 1u), mirrored, bounded));
    return SnapImageCoordinate(state, reduced, extent);
}

std::uint32_t VolumeSamplerState(SpirvEmitterState& state, std::uint32_t resource) {
    const auto u32 = TypeU32(state);
    return state.registrationModules
        ? EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, flags) / sizeof(std::uint32_t)), ConstantU32(state, RuntimeAbi::CompareStateShift)), RuntimeAbi::CompareStateMask)
        : state.module.SpecializationConstant(u32, PipelineSpecialization::VolumeGatherBase + resource, 0u);
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> ResolveVolumeTexels(SpirvEmitterState& state, std::initializer_list<std::uint32_t> indices, std::uint32_t extent, std::uint32_t mode) {
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
    const auto last = Binary(state, spv::OpISub, i32, extent, ConstantI32(state, 1));
    const auto modulo = [&](std::uint32_t value, std::uint32_t period) {
        const auto lifted = Unary(state, spv::OpBitcast, u32, Binary(state, spv::OpIAdd, i32, value, Binary(state, spv::OpShiftLeftLogical, i32, period, ConstantU32(state, 7u))));
        return Unary(state, spv::OpBitcast, i32, Binary(state, spv::OpUMod, u32, lifted, Unary(state, spv::OpBitcast, u32, period)));
    };
    const auto extInst = [&](std::uint32_t op, std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const auto id = state.module.AllocateId();
        if (c == 0u) {
            state.module.AddFunction(spv::OpExtInst, i32, id, GlslStd450(state), op, a, b);
        } else {
            state.module.AddFunction(spv::OpExtInst, i32, id, GlslStd450(state), op, a, b, c);
        }
        return id;
    };
    const auto once = Binary(state, spv::OpINotEqual, boolean, EmitAndConstant(state, mode, 1u), ConstantU32(state, 0u));
    const auto halfBorder = equal(EmitAndConstant(state, mode, 6u), 4u);
    const bool footprint = indices.size() == 2u;
    std::vector<std::uint32_t> sources;
    for (const auto index : indices) {
        const auto folded = Select(state, i32, Binary(state, spv::OpSLessThan, boolean, index, ConstantI32(state, 0)), Binary(state, spv::OpISub, i32, ConstantI32(state, -1), index), index);
        sources.push_back(Select(state, i32, once, folded, index));
    }
    std::uint32_t low = 0u;
    std::uint32_t pinned = 0u;
    std::uint32_t inPlace = 0u;
    if (footprint) {
        low = extInst(GLSLstd450SMin, sources[0], sources[1], 0u);
        pinned = extInst(GLSLstd450SClamp, low, ConstantI32(state, -1), last);
        inPlace = Binary(state, spv::OpIEqual, boolean, pinned, low);
    }
    const auto period = Binary(state, spv::OpIMul, i32, extent, ConstantI32(state, 2));
    std::vector<std::pair<std::uint32_t, std::uint32_t>> resolved;
    auto source = sources.begin();
    std::int32_t position = 0;
    for (const auto index : indices) {
        auto effective = *source++;
        if (footprint) {
            const auto ascending = Binary(state, spv::OpIAdd, i32, pinned, ConstantI32(state, position++));
            effective = Select(state, i32, halfBorder, Select(state, i32, inPlace, effective, ascending), effective);
        }
        const auto phase = modulo(index, period);
        const auto mirrored = Select(state, i32, Binary(state, spv::OpSLessThan, boolean, phase, extent), phase, Binary(state, spv::OpISub, i32, Binary(state, spv::OpISub, i32, period, ConstantI32(state, 1)), phase));
        const auto clamped = extInst(GLSLstd450SClamp, effective, ConstantI32(state, 0), last);
        const auto coordinate = Select(state, i32, equal(mode, 0u), modulo(index, extent), Select(state, i32, equal(mode, 1u), mirrored, clamped));
        const auto outside = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpSLessThan, boolean, effective, ConstantI32(state, 0)), Binary(state, spv::OpSGreaterThan, boolean, effective, last));
        const auto bordering = Binary(state, spv::OpUGreaterThanEqual, boolean, mode, ConstantU32(state, footprint ? 4u : 6u));
        resolved.emplace_back(coordinate, Binary(state, spv::OpLogicalAnd, boolean, bordering, outside));
    }
    return resolved;
}

struct VolumeComparison {
    std::uint32_t reference;
    std::uint32_t border;
    std::uint32_t function;
};

VolumeComparison LoadVolumeComparison(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t samplerState) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto field = [&](std::uint32_t shift, std::uint32_t mask) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), samplerState, ConstantU32(state, shift)), mask); };
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, TypeBool(state), value, ConstantU32(state, literal)); };
    const auto zero = ConstantF32(state, 0u);
    const auto one = ConstantF32(state, 0x3f800000u);
    const auto reference = CompareReferenceF32(ctx, access, DrefValueF32(ctx, access, setup.layout));
    const auto clamped = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, clamped, GlslStd450(state), GLSLstd450NClamp, reference, zero, one);
    return {
        Select(state, f32, equal(field(VolumeGather::UnormShift, 1u), 1u), clamped, reference),
        Select(state, f32, equal(field(VolumeGather::BorderShift, 3u), VolumeGather::BorderOpaqueWhite), one, zero),
        field(VolumeGather::FunctionShift, 7u),
    };
}

std::uint32_t CompareVolumeTexel(SpirvEmitterState& state, const ImageEmitAccess& access, const VolumeComparison& comparison, std::uint32_t texel, std::uint32_t outside) {
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
    const auto zero = ConstantF32(state, 0u);
    const auto one = ConstantF32(state, 0x3f800000u);
    const auto extract = [&](std::uint32_t index) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, f32, id, texel, index);
        return id;
    };
    auto red = extract(3u);
    for (std::uint32_t channel = 3u; channel-- > 0u;) red = Select(state, f32, equal(RuntimeImageSwizzle(state, access.mem.resource, channel), 4u), extract(channel), red);
    red = Select(state, f32, outside, comparison.border, red);
    constexpr std::array<spv::Op, 6> operations{spv::OpFOrdLessThan, spv::OpFOrdEqual, spv::OpFOrdLessThanEqual, spv::OpFOrdGreaterThan, spv::OpFUnordNotEqual, spv::OpFOrdGreaterThanEqual};
    auto passed = Select(state, f32, equal(comparison.function, 7u), one, zero);
    for (std::uint32_t index = 0; index < operations.size(); ++index) {
        passed = Select(state, f32, equal(comparison.function, index + 1u), Select(state, f32, Binary(state, operations[index], boolean, comparison.reference, red), one, zero), passed);
    }
    return passed;
}

std::uint32_t VolumeComparisonResult(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t compared, bool gather) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
    const auto extract = [&](std::uint32_t composite, std::uint32_t index) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, id, composite, index);
        return id;
    };
    std::uint32_t constants[4] = {};
    for (std::uint32_t index = 0; index < 4u; ++index) {
        const auto selector = RuntimeImageSwizzle(state, access.mem.resource, gather ? ImageGatherComponent(EffectiveDmask(access.mem)) : index);
        constants[index] = Select(state, u32, equal(selector, 1u), ConstantU32(state, 1u), ConstantU32(state, 0u));
    }
    const auto constant = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), constant, constants[0], constants[1], constants[2], constants[3]);
    const auto comparedBits = ResultVector(ctx, access, compared, IrTextureNumericClass::Float, false, gather);
    const auto constantBits = ResultVector(ctx, access, constant, IrTextureNumericClass::Uint, false, gather);
    const auto format = CompareReferenceFormat(state, access);
    const auto comparable = Binary(state, spv::OpLogicalOr, boolean, equal(format, static_cast<std::uint32_t>(IrBufferFormat::Format32Float)), equal(format, static_cast<std::uint32_t>(IrBufferFormat::Format16UNorm)));
    std::uint32_t words[4] = {};
    for (std::uint32_t index = 0; index < 4u; ++index) words[index] = Select(state, u32, comparable, extract(comparedBits, index), extract(constantBits, index));
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, words[0], words[1], words[2], words[3]);
    return result;
}

std::uint32_t EmitVolumeGatherLz(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto numericClass = setup.dref ? IrTextureNumericClass::Float : access.image.numericClass;
    const auto f32 = TypeF32(state);
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto gatherState = VolumeSamplerState(state, access.mem.resource);
    const auto field = [&](std::uint32_t shift, std::uint32_t mask) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, gatherState, ConstantU32(state, shift)), mask); };
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, TypeU32Vector(state, 3), size, image, ConstantU32(state, 0));
    const std::uint32_t modes[3] = {field(VolumeGather::ClampXShift, 7u), field(VolumeGather::ClampYShift, 7u), field(VolumeGather::ClampZShift, 7u)};
    const auto offsets = setup.layout.offset != NoImageComponent ? PackedOffset(ctx, access, setup.layout) : 0u;
    std::uint32_t extents[3] = {};
    std::uint32_t starts[3] = {};
    for (std::uint32_t axis = 0; axis < 3u; axis++) {
        const auto queried = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, queried, size, axis);
        const auto extent = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u32, extent, GlslStd450(state), GLSLstd450UMax, queried, ConstantU32(state, 1u));
        extents[axis] = Unary(state, spv::OpBitcast, i32, extent);
        const auto raw = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, f32, raw, setup.coord, axis);
        auto snapped = SnapGatherCoordinate(state, raw, extent, modes[axis]);
        if (axis < 2u) {
            snapped = Binary(state, spv::OpISub, i32, snapped, ConstantI32(state, 128));
        }
        starts[axis] = Binary(state, spv::OpShiftRightArithmetic, i32, snapped, ConstantI32(state, 8));
        if (offsets != 0u) {
            const auto offset = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, i32, offset, offsets, axis);
            starts[axis] = Binary(state, spv::OpIAdd, i32, starts[axis], offset);
        }
    }
    const auto columns = ResolveVolumeTexels(state, {starts[0], Binary(state, spv::OpIAdd, i32, starts[0], ConstantI32(state, 1))}, extents[0], modes[0]);
    const auto rows = ResolveVolumeTexels(state, {starts[1], Binary(state, spv::OpIAdd, i32, starts[1], ConstantI32(state, 1))}, extents[1], modes[1]);
    const auto slice = ResolveVolumeTexels(state, {starts[2]}, extents[2], modes[2])[0];
    const auto vectorType = ImageVectorType(state, numericClass, 4);
    const auto scalarType = ImageScalarType(state, numericClass);
    const auto component = GatheredViewComponent(access);
    std::uint32_t borderValue = 0u;
    VolumeComparison comparison{};
    if (setup.dref) {
        comparison = LoadVolumeComparison(ctx, access, setup, gatherState);
    } else {
        const auto borderConstant = [&](std::uint32_t value) {
            if (numericClass == IrTextureNumericClass::Float) return ConstantF32Value(state, static_cast<float>(value));
            return numericClass == IrTextureNumericClass::Sint ? ConstantI32(state, static_cast<std::int32_t>(value)) : ConstantU32(state, value);
        };
        borderValue = Select(state, scalarType, equal(field(VolumeGather::BorderOnesShift + component, 1u), 1u), borderConstant(1u), borderConstant(0u));
    }
    constexpr std::uint32_t footprint[4][2] = {{0u, 1u}, {1u, 1u}, {1u, 0u}, {0u, 0u}};
    std::uint32_t values[4] = {};
    for (std::uint32_t index = 0; index < 4u; index++) {
        const auto& column = columns[footprint[index][0]];
        const auto& row = rows[footprint[index][1]];
        const auto coord = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 3), coord, column.first, row.first, slice.first);
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageFetch, vectorType, texel, image, coord, spv::ImageOperandsLodMask, ConstantU32(state, 0u));
        const auto outside = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpLogicalOr, boolean, column.second, row.second), slice.second);
        if (setup.dref) {
            const auto selector = RuntimeImageSwizzle(state, access.mem.resource, component);
            values[index] = Select(state, f32, equal(selector, 0u), ConstantF32(state, 0u), Select(state, f32, equal(selector, 1u), ConstantF32(state, 0x3f800000u), CompareVolumeTexel(state, access, comparison, texel, outside)));
            continue;
        }
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, scalarType, value, texel, component);
        values[index] = Select(state, scalarType, outside, borderValue, value);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, vectorType, result, values[0], values[1], values[2], values[3]);
    return result;
}

std::uint32_t GatherAddress(SpirvEmitterState& state, std::uint32_t mode, std::uint32_t texel, std::uint32_t extent) {
    const auto i32 = TypeI32(state);
    const auto boolean = TypeBool(state);
    const auto positiveRemainder = [&](std::uint32_t divisor) {
        const auto remainder = Binary(state, spv::OpSRem, i32, texel, divisor);
        return Select(state, i32, Binary(state, spv::OpSLessThan, boolean, remainder, ConstantI32(state, 0)), Binary(state, spv::OpIAdd, i32, remainder, divisor), remainder);
    };
    const auto wrapped = positiveRemainder(extent);
    const auto period = Binary(state, spv::OpIMul, i32, extent, ConstantI32(state, 2));
    const auto folded = positiveRemainder(period);
    const auto mirrored = Select(state, i32, Binary(state, spv::OpSLessThan, boolean, folded, extent), folded, Binary(state, spv::OpISub, i32, Binary(state, spv::OpISub, i32, period, ConstantI32(state, 1)), folded));
    const auto last = Binary(state, spv::OpISub, i32, extent, ConstantI32(state, 1));
    const auto clamped = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, i32, clamped, GlslStd450(state), GLSLstd450SClamp, texel, ConstantI32(state, 0), last);
    const auto reflected = Select(state, i32, Binary(state, spv::OpSLessThan, boolean, texel, ConstantI32(state, 0)), Binary(state, spv::OpISub, i32, ConstantI32(state, -1), texel), texel);
    const auto mirroredOnce = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, i32, mirroredOnce, GlslStd450(state), GLSLstd450SMin, reflected, last);
    const auto is = [&](std::uint32_t value) { return Binary(state, spv::OpIEqual, boolean, mode, ConstantU32(state, value)); };
    return Select(state, i32, is(0u), wrapped, Select(state, i32, is(1u), mirrored, Select(state, i32, is(2u), clamped, mirroredOnce)));
}

std::uint32_t FloatClamp(SpirvEmitterState& state, std::uint32_t value, std::uint32_t low, std::uint32_t high) {
    const auto clamped = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, TypeF32(state), clamped, GlslStd450(state), GLSLstd450NClamp, value, low, high);
    return clamped;
}

std::uint32_t GatherBorderColor(SpirvEmitterState& state, std::uint32_t sampler) {
    return EmitAndConstant(state, state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::GatherBorderBase + sampler, 0u), 3u);
}

std::uint32_t GatherCompareFunction(SpirvEmitterState& state, std::uint32_t sampler) {
    const auto word = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::GatherBorderBase + sampler, 0u);
    return Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, ConstantU32(state, PipelineSpecialization::GatherCompareFunctionShift));
}

std::uint32_t CompareGatheredTexel(SpirvEmitterState& state, std::uint32_t function, std::uint32_t reference, std::uint32_t texel) {
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto one = ConstantF32Value(state, 1.0f);
    const auto zero = ZeroF32(state);
    const auto selected = [&](std::uint32_t value) { return Binary(state, spv::OpIEqual, boolean, function, ConstantU32(state, value)); };
    constexpr std::array<spv::Op, 6> operations{spv::OpFOrdLessThan, spv::OpFOrdEqual, spv::OpFOrdLessThanEqual, spv::OpFOrdGreaterThan, spv::OpFUnordNotEqual, spv::OpFOrdGreaterThanEqual};
    auto result = Select(state, f32, selected(7u), one, zero);
    for (std::uint32_t index = 0; index < operations.size(); ++index) {
        const auto passed = Select(state, f32, Binary(state, operations[index], boolean, reference, texel), one, zero);
        result = Select(state, f32, selected(index + 1u), passed, result);
    }
    return result;
}

std::uint32_t GatherLodSupported(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto samplerState = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::GatherLodBase + access.mem.sampler, 4u << 24u);
    const auto boolean = TypeBool(state);
    const auto borderColor = GatherBorderColor(state, access.mem.sampler);
    const bool converted = ImageConversionFormat(access.image).format != IrBufferFormat::Invalid;
    const auto borderSupported = converted ? Binary(state, spv::OpIEqual, boolean, borderColor, ConstantU32(state, 0u)) : Binary(state, spv::OpINotEqual, boolean, borderColor, ConstantU32(state, 3u));
    const auto supported = [&](std::uint32_t shift) {
        const auto mode = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), samplerState, ConstantU32(state, shift)), 7u);
        const auto withoutBorder = Binary(state, spv::OpINotEqual, boolean, mode, ConstantU32(state, 6u));
        return Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpINotEqual, boolean, mode, ConstantU32(state, 4u)), Binary(state, spv::OpLogicalOr, boolean, withoutBorder, borderSupported));
    };
    return Binary(state, spv::OpLogicalAnd, boolean, supported(24u), supported(27u));
}

std::uint32_t EmitTwoDimensionalGatherLod(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto u32 = TypeU32(state);
    const auto i32 = TypeI32(state);
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto samplerState = state.module.SpecializationConstant(u32, PipelineSpecialization::GatherLodBase + access.mem.sampler, 4u << 24u);
    const auto bias = Unary(state, spv::OpBitcast, f32, state.module.SpecializationConstant(u32, PipelineSpecialization::GatherLodBiasBase + access.mem.sampler, 0u));
    const auto field = [&](std::uint32_t shift, std::uint32_t mask) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, samplerState, ConstantU32(state, shift)), mask); };
    const auto fixedLod = [&](std::uint32_t raw) { return Binary(state, spv::OpFMul, f32, Unary(state, spv::OpConvertUToF, f32, raw), ConstantF32(state, 0x3b800000u)); };
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    const auto shape = state.module.SpecializationConstant(u32, PipelineSpecialization::GatherImageShapeBase + access.mem.resource, 0u);
    const auto shapeField = [&](std::uint32_t shift, std::uint32_t mask) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, shape, ConstantU32(state, shift)), mask); };
    const auto queriedLevels = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQueryLevels, u32, queriedLevels, image);
    const auto levels = Select(state, u32, Binary(state, spv::OpIEqual, boolean, queriedLevels, ConstantU32(state, 0u)), Binary(state, spv::OpIAdd, u32, shapeField(0u, 0xfu), ConstantU32(state, 1u)), queriedLevels);
    const auto atLeastOne = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, u32, atLeastOne, GlslStd450(state), GLSLstd450UMax, levels, ConstantU32(state, 1u));
    const auto lastLevel = Unary(state, spv::OpConvertUToF, f32, Binary(state, spv::OpISub, u32, atLeastOne, ConstantU32(state, 1u)));
    const auto biased = Binary(state, spv::OpFAdd, f32, AddressF32(ctx, access, setup.layout.lod), bias);
    const auto atLeastMin = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, atLeastMin, GlslStd450(state), GLSLstd450NMax, biased, fixedLod(field(0u, 0xfffu)));
    const auto ceiling = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, ceiling, GlslStd450(state), GLSLstd450NMin, atLeastMin, fixedLod(field(12u, 0xfffu)));
    const auto imageMinLod = fixedLod(state.module.SpecializationConstant(u32, PipelineSpecialization::GatherImageMinLodBase + access.mem.resource, 0u));
    const auto raised = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, raised, GlslStd450(state), GLSLstd450NMax, ceiling, imageMinLod);
    const auto lod = FloatClamp(state, raised, ZeroF32(state), lastLevel);
    const auto rounded = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, rounded, GlslStd450(state), GLSLstd450Floor, Binary(state, spv::OpFAdd, f32, lod, ConstantF32(state, 0x3f008000u)));
    const auto nearest = FloatClamp(state, rounded, ZeroF32(state), lastLevel);
    const auto mipNone = Binary(state, spv::OpINotEqual, boolean, field(30u, 1u), ConstantU32(state, 0u));
    const auto imageMinLevel = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, imageMinLevel, GlslStd450(state), GLSLstd450Floor, imageMinLod);
    const auto baseLevel = FloatClamp(state, imageMinLevel, ZeroF32(state), lastLevel);
    const auto level = Select(state, i32, mipNone, Unary(state, spv::OpConvertFToS, i32, baseLevel), Unary(state, spv::OpConvertFToS, i32, nearest));
    const auto size = state.module.AllocateId();
    const bool arrayed = access.image.dimension == RdnaImageDimension::Dim2DArray;
    state.module.AddFunction(spv::OpImageQuerySizeLod, TypeI32Vector(state, arrayed ? 3u : 2u), size, image, ConstantI32(state, 0));
    std::uint32_t extent[2] = {};
    std::uint32_t first[2] = {};
    for (std::uint32_t axis = 0; axis < 2u; axis++) {
        const auto queried = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, i32, queried, size, axis);
        const auto shifted = Binary(state, spv::OpShiftRightLogical, u32, Binary(state, spv::OpIAdd, u32, shapeField(axis == 0u ? 4u : 18u, 0x3fffu), ConstantU32(state, 1u)), Unary(state, spv::OpBitcast, u32, level));
        const auto texels = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u32, texels, GlslStd450(state), GLSLstd450UMax, shifted, ConstantU32(state, 1u));
        const auto levelTexels = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u32, levelTexels, GlslStd450(state), GLSLstd450UMax, Binary(state, spv::OpShiftRightLogical, u32, Unary(state, spv::OpBitcast, u32, queried), Unary(state, spv::OpBitcast, u32, level)), ConstantU32(state, 1u));
        extent[axis] = Select(state, i32, Binary(state, spv::OpIEqual, boolean, queried, ConstantI32(state, 0)), Unary(state, spv::OpBitcast, i32, texels), Unary(state, spv::OpBitcast, i32, levelTexels));
        const auto coord = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, f32, coord, setup.coord, axis);
        const auto exact = [&](std::uint32_t op, std::uint32_t lhs, std::uint32_t rhs) {
            const auto id = Binary(state, op, f32, lhs, rhs);
            state.module.AddAnnotation(spv::OpDecorate, id, spv::DecorationNoContraction);
            return id;
        };
        const auto floorOf = [&](std::uint32_t value) {
            const auto id = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, f32, id, GlslStd450(state), GLSLstd450Floor, value);
            return id;
        };
        const auto scaled = exact(spv::OpFMul, exact(spv::OpFMul, coord, Unary(state, spv::OpConvertSToF, f32, extent[axis])), ConstantF32(state, 0x43800000u));
        const auto whole = floorOf(scaled);
        const auto carry = Select(state, f32, Binary(state, spv::OpFOrdGreaterThanEqual, boolean, exact(spv::OpFSub, scaled, whole), ConstantF32(state, 0x3f000000u)), ConstantF32(state, 0x3f800000u), ZeroF32(state));
        const auto snapped = exact(spv::OpFAdd, whole, carry);
        const auto floored = floorOf(exact(spv::OpFMul, exact(spv::OpFSub, snapped, ConstantF32(state, 0x43000000u)), ConstantF32(state, 0x3b800000u)));
        first[axis] = Unary(state, spv::OpConvertFToS, i32, FloatClamp(state, floored, ConstantF32(state, 0xcb800000u), ConstantF32(state, 0x4b800000u)));
    }
    std::uint32_t layer = 0;
    if (arrayed) {
        const auto layers = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, i32, layers, size, 2u);
        const auto slice = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, f32, slice, setup.coord, 2u);
        const auto rounded = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, rounded, GlslStd450(state), GLSLstd450RoundEven, slice);
        layer = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, i32, layer, GlslStd450(state), GLSLstd450SClamp, Unary(state, spv::OpConvertFToS, i32, rounded), ConstantI32(state, 0), Binary(state, spv::OpISub, i32, layers, ConstantI32(state, 1)));
    }
    if (setup.layout.offset != NoImageComponent) {
        const auto offset = PackedOffset(ctx, access, setup.layout);
        for (std::uint32_t axis = 0; axis < 2u; axis++) {
            const auto texels = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, i32, texels, offset, axis);
            first[axis] = Binary(state, spv::OpIAdd, i32, first[axis], texels);
        }
    }
    const bool compared = setup.dref;
    auto reference = compared ? CompareReferenceF32(ctx, access, DrefValueF32(ctx, access, setup.layout)) : 0u;
    if (compared) {
        const auto format = CompareReferenceFormat(state, access);
        const auto unorm = Binary(state, spv::OpIEqual, boolean, format, ConstantU32(state, static_cast<std::uint32_t>(IrBufferFormat::Format16UNorm)));
        const auto one = ConstantF32Value(state, 1.0f);
        const auto below = Select(state, f32, Binary(state, spv::OpFOrdLessThan, boolean, reference, ZeroF32(state)), ZeroF32(state), reference);
        const auto clamped = Select(state, f32, Binary(state, spv::OpFOrdGreaterThan, boolean, below, one), one, below);
        reference = Select(state, f32, unorm, clamped, reference);
    }
    const auto function = compared ? GatherCompareFunction(state, access.mem.sampler) : 0u;
    const auto vectorType = ImageVectorType(state, setup.numericClass, 4);
    const auto scalarType = ImageScalarType(state, setup.numericClass);
    const auto component = compared ? 0u : GatheredViewComponent(access);
    const bool integer = setup.numericClass == IrTextureNumericClass::Uint || setup.numericClass == IrTextureNumericClass::Sint;
    const auto constant = [&](std::uint32_t value) { return setup.numericClass == IrTextureNumericClass::Sint ? ConstantI32(state, static_cast<std::int32_t>(value)) : integer ? ConstantU32(state, value) : ConstantF32(state, std::bit_cast<std::uint32_t>(static_cast<float>(value))); };
    const auto borderColor = GatherBorderColor(state, access.mem.sampler);
    auto borderSet = Binary(state, spv::OpIEqual, boolean, borderColor, ConstantU32(state, 2u));
    if (!compared && !SelectsInShader(access)) {
        const auto selector = RuntimeImageSwizzle(state, access.mem.resource, component);
        const auto selects = [&](std::uint32_t op, std::uint32_t value) { return Binary(state, op, boolean, selector, ConstantU32(state, value)); };
        const auto opaque = Binary(state, spv::OpINotEqual, boolean, borderColor, ConstantU32(state, 0u));
        const auto white = Binary(state, spv::OpLogicalAnd, boolean, selects(spv::OpUGreaterThanEqual, 4u), borderSet);
        const auto alpha = Binary(state, spv::OpLogicalAnd, boolean, selects(spv::OpIEqual, 7u), opaque);
        borderSet = Binary(state, spv::OpLogicalOr, boolean, selects(spv::OpIEqual, 1u), Binary(state, spv::OpLogicalOr, boolean, white, alpha));
    }
    const auto one = !access.image.depthBits ? constant(1u) : ConstantF32(state, access.image.depthUnorm16 ? std::bit_cast<std::uint32_t>(1.0f / 65535.0f) : 1u);
    const auto border = Select(state, scalarType, borderSet, one, constant(0u));
    const auto outside = [&](std::uint32_t mode, std::uint32_t texel, std::uint32_t texels) {
        const auto beyond = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpSLessThan, boolean, texel, ConstantI32(state, 0)), Binary(state, spv::OpSGreaterThanEqual, boolean, texel, texels));
        return Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpIEqual, boolean, mode, ConstantU32(state, 6u)), beyond);
    };
    const std::int32_t corners[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    std::uint32_t values[4] = {};
    for (std::uint32_t index = 0; index < 4u; index++) {
        const auto column = Binary(state, spv::OpIAdd, i32, first[0], ConstantI32(state, corners[index][0]));
        const auto row = Binary(state, spv::OpIAdd, i32, first[1], ConstantI32(state, corners[index][1]));
        const auto x = GatherAddress(state, field(24u, 7u), column, extent[0]);
        const auto y = GatherAddress(state, field(27u, 7u), row, extent[1]);
        const auto texelCoord = state.module.AllocateId();
        if (arrayed) {
            state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 3), texelCoord, x, y, layer);
        } else {
            state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 2), texelCoord, x, y);
        }
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageFetch, vectorType, texel, image, texelCoord, spv::ImageOperandsLodMask, level);
        const auto channelOf = [&](std::uint32_t channel) {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, scalarType, value, texel, channel);
            return value;
        };
        auto fetched = channelOf(compared ? 3u : component);
        if (compared) {
            for (std::uint32_t channel = 3u; channel-- > 0u;) fetched = Select(state, scalarType, Binary(state, spv::OpIEqual, boolean, RuntimeImageSwizzle(state, access.mem.resource, channel), ConstantU32(state, 4u)), channelOf(channel), fetched);
            fetched = CompareReferenceF32(ctx, access, fetched);
        }
        values[index] = Select(state, scalarType, Binary(state, spv::OpLogicalOr, boolean, outside(field(24u, 7u), column, extent[0]), outside(field(27u, 7u), row, extent[1])), border, fetched);
        if (compared) values[index] = CompareGatheredTexel(state, function, reference, values[index]);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, vectorType, result, values[0], values[1], values[2], values[3]);
    return result;
}

std::uint32_t PackImageTexel(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t texel) {
    auto& state = ctx.state;
    const auto info = ImageConversionFormat(access.image);
    if (info.format == IrBufferFormat::Invalid) {
        return texel;
    }
    if (info.format == IrBufferFormat::Format6E4Float) {
        ctx.Fail(access.inst, "stores a 10_10_10_2 float image, which is not implemented");
    }
    if (info.type == SpirvFormatComponentType::Uscaled || info.type == SpirvFormatComponentType::Sscaled) {
        ctx.Fail(access.inst, "stores a converted scaled image, which is not implemented");
    }
    const bool unorm = info.type == SpirvFormatComponentType::Unorm || info.type == SpirvFormatComponentType::Snorm || info.type == SpirvFormatComponentType::Float;
    const bool unormTiesUp = info.format == IrBufferFormat::Format5_6_5UNorm ||
                             info.format == IrBufferFormat::Format5_5_5_1UNorm ||
                             info.format == IrBufferFormat::Format4_4_4_4UNorm;
    if (unorm) {
        RequireConvertedUnormAccess(ctx, access, info);
    }
    auto packed = ConstantU32(state, 0u);
    for (std::uint32_t component = 0; component < info.componentCount; component++) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, texel, component);
        auto clamped = value;
        if (unorm) {
            if (access.mem.dataBits == 16u) clamped = Unary(state, spv::OpBitcast, TypeU32(state), EmitF16BitsToF32(state, value));
            clamped = EmitFormatStoreComponent(state, info, component, clamped, unormTiesUp);
        } else if (info.type == SpirvFormatComponentType::Sint) {
            clamped = access.mem.dataBits == 16u ? EmitD16StoreComponent(state, info, component, value) : EmitFormatStoreComponent(state, info, component, value);
        } else {
            const auto maximum = ConstantU32(state, info.componentBits[component] == 32u ? UINT32_MAX : (1u << info.componentBits[component]) - 1u);
            const auto within = Binary(state, spv::OpULessThan, TypeBool(state), value, maximum);
            clamped = Select(state, TypeU32(state), within, value, maximum);
        }
        const auto shifted = info.componentBitOffset[component] == 0u ? clamped : Binary(state, spv::OpShiftLeftLogical, TypeU32(state), clamped, ConstantU32(state, info.componentBitOffset[component]));
        packed = Binary(state, spv::OpBitwiseOr, TypeU32(state), packed, shifted);
    }
    const auto zero = ConstantU32(state, 0u);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, packed, zero, zero, zero);
    return result;
}

SpirvBufferFormatInfo SintStorageFormat(const ImageResource& image) {
    const auto format = image.conversionFormat;
    if (image.resourceClass != ImageResourceClass::Storage || format == IrBufferFormat::Invalid || SampledTextureNumericClass(format) != IrTextureNumericClass::Sint) {
        return {};
    }
    const auto info = GetImageFormatInfo(format);
    if (info.packedBitfield) return {};
    if (image.numericClass != IrTextureNumericClass::Uint || info.type != SpirvFormatComponentType::Sint || info.packedBitfield || info.componentCount == 0u || info.byteSize == 12u) {
        throw std::runtime_error("storage image conversion format is not a SINT format written through a UINT view");
    }
    return info;
}

std::uint32_t StoreChannelClassValue(SpirvEmitterState& state, const ImageEmitAccess& access) {
    const auto u32 = TypeU32(state);
    const auto resource = access.mem.resource;
    if (access.image.table != NoTable) return ConstantU32(state, 0u);
    return state.module.SpecializationConstant(u32, PipelineSpecialization::StoreChannelsBase + resource, 0u);
}

std::array<std::uint32_t, 4> SwizzledStoreChannels(SpirvEmitterState& state, const std::array<std::uint32_t, 4>& selectors, const std::array<std::uint32_t, 4>& slots) {
    std::array<std::uint32_t, 4> channels{};
    for (std::uint32_t component = 0; component < 4u; component++) {
        channels[component] = ConstantU32(state, 0u);
        for (std::uint32_t reverse = 4u; reverse != 0u; --reverse) {
            const auto source = reverse - 1u;
            channels[component] = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), selectors[source], ConstantU32(state, component + 4u)), slots[source], channels[component]);
        }
    }
    return channels;
}

std::array<std::uint32_t, 4> MeasuredStoreChannels(SpirvEmitterState& state, std::uint32_t storeClass, const std::array<std::uint32_t, 4>& selectors, const std::array<std::uint32_t, 4>& slots,
                                                   const std::array<std::uint32_t, 4>& fallback) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto equal = [&](std::uint32_t value, std::uint32_t constant) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, constant)); };
    const auto pick = [&](std::uint32_t condition, std::uint32_t yes, std::uint32_t no) { return Select(state, u32, condition, yes, no); };
    const auto names = [&](std::uint32_t selector) { return Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, selector, ConstantU32(state, 4u)), ConstantU32(state, 0u)); };
    const auto count = Binary(state, spv::OpBitwiseAnd, u32, storeClass, ConstantU32(state, StoreChannelCountMask));
    const auto integerFormat = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, storeClass, ConstantU32(state, StoreChannelInteger)), ConstantU32(state, 0u));
    const auto one = pick(integerFormat, ConstantU32(state, 1u), ConstantU32(state, 0x3f800000u));
    const auto source = [&](std::uint32_t selector, bool reversed) {
        auto value = pick(equal(selector, 1u), one, ConstantU32(state, 0u));
        for (std::uint32_t index = 0; index < 4u; ++index) value = pick(equal(selector, index + 4u), slots[reversed ? 3u - index : index], value);
        return value;
    };
    const auto xIsX = equal(selectors[0], 4u);
    const auto yNames = names(selectors[1]);
    const auto zNames = names(selectors[2]);
    const auto zConstant = Unary(state, spv::OpLogicalNot, boolean, zNames);
    const auto pair = Binary(state, spv::OpLogicalAnd, boolean, yNames, zConstant);
    const auto neither = Binary(state, spv::OpLogicalAnd, boolean, Unary(state, spv::OpLogicalNot, boolean, yNames), zConstant);
    const std::array<std::uint32_t, 2> two{
        pick(xIsX, slots[0], pick(neither, slots[0], pick(pair, slots[1], slots[3]))),
        pick(xIsX, pick(pair, slots[1], slots[3]), pick(neither, slots[3], slots[0])),
    };
    const auto yIsY = equal(selectors[1], 5u);
    std::array<std::uint32_t, 4> result{};
    for (std::uint32_t component = 0; component < 4u; ++component) {
        auto value = pick(equal(count, 4u), pick(yIsY, source(selectors[component], false), source(selectors[3u - component], true)), fallback[component]);
        if (component < 2u) value = pick(equal(count, 2u), two[component], value);
        if (component == 0u) value = pick(equal(count, 1u), pick(xIsX, slots[0], slots[3]), value);
        result[component] = value;
    }
    return result;
}

std::array<std::uint32_t, 4> RegistrationStoreChannels(SpirvEmitterState& state, std::uint32_t resource, const std::array<std::uint32_t, 4>& selectors, const std::array<std::uint32_t, 4>& slots) {
    const auto u32 = TypeU32(state);
    const auto vector = TypeU32Vector(state, 4);
    const auto split = [&](std::uint32_t value) {
        std::array<std::uint32_t, 4> parts{};
        for (std::uint32_t index = 0; index < 4u; ++index) {
            parts[index] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, parts[index], value, index);
        }
        return parts;
    };
    const auto join = [&](const std::array<std::uint32_t, 4>& parts) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, vector, id, parts[0], parts[1], parts[2], parts[3]);
        return id;
    };
    if (state.imageStoreChannelsFunction == 0u) {
        const auto id = state.module.AllocateId();
        struct Restore {
            SpirvEmitterState& state;
            std::uint32_t label;
            ~Restore() {
                state.module.EndHelperFunction();
                state.currentLabel = label;
            }
        };
        state.module.BeginHelperFunction();
        const Restore restore{state, state.currentLabel};
        state.module.AddName(id, "image_store_channels");
        state.module.AddFunction(spv::OpFunction, vector, id, spv::FunctionControlMaskNone, state.module.Type(spv::OpTypeFunction, vector, u32, vector, vector));
        const auto code = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, u32, code);
        const auto selectorVector = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, vector, selectorVector);
        const auto slotVector = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, vector, slotVector);
        EmitLabel(state, state.module.AllocateId());
        auto storeClass = ConstantU32(state, 0u);
        for (std::uint32_t value = 1u; value <= static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float); ++value) {
            const auto known = StoreChannelClass(value);
            if (known != 0u) storeClass = Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), code, ConstantU32(state, value)), ConstantU32(state, known), storeClass);
        }
        const auto selectorParts = split(selectorVector);
        const auto slotParts = split(slotVector);
        state.module.AddFunction(spv::OpReturnValue, join(MeasuredStoreChannels(state, storeClass, selectorParts, slotParts, SwizzledStoreChannels(state, selectorParts, slotParts))));
        state.module.AddFunction(spv::OpFunctionEnd);
        state.imageStoreChannelsFunction = id;
    }
    const auto word1 = RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 1u);
    const auto code = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, word1, ConstantU32(state, 20u)), ConstantU32(state, 0x1ffu));
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, vector, result, state.imageStoreChannelsFunction, code, join(selectors), join(slots));
    return split(result);
}

std::uint32_t StoreTexel(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t data, bool integer) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    const bool narrowUint = NarrowImageAtomicBits(access.image) != 0u && !NarrowImageAtomicSigned(access.image);
    const auto sint = narrowUint ? GetImageFormatInfo(access.image.conversionFormat) : SintStorageFormat(access.image);
    const auto storageFormat = GetImageFormatInfo(access.image.conversionFormat);
    const auto float16 = access.image.resourceClass == ImageResourceClass::Storage && access.image.numericClass == IrTextureNumericClass::Uint &&
        (access.image.conversionFormat == IrBufferFormat::Format16Float || access.image.conversionFormat == IrBufferFormat::Format16_16Float || access.image.conversionFormat == IrBufferFormat::Format16_16_16_16Float);
    std::uint32_t values[4] = {};
    const auto dmask = EffectiveDmask(mem);
    std::array<std::uint32_t, 4> slots{};
    std::array<std::uint32_t, 4> selectors{};
    for (std::uint32_t source = 0; source < 4u; source++) {
        const auto packedIndex = DmaskComponentIndex(dmask, source);
        slots[source] = ConstantU32(state, 0u);
        if (((dmask >> source) & 1u) != 0u) {
            slots[source] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), slots[source], data, mem.dataBits == 16u ? packedIndex / 2u : packedIndex);
            if (mem.dataBits == 16u) {
                if ((packedIndex & 1u) != 0u) {
                    slots[source] = Binary(state, spv::OpShiftRightLogical, TypeU32(state), slots[source], ConstantU32(state, 16u));
                }
                slots[source] = Binary(state, spv::OpBitwiseAnd, TypeU32(state), slots[source], ConstantU32(state, 0xffffu));
            }
        }
        selectors[source] = mem.imageByElements != 0u && !mem.imagePacked ? ConstantU32(state, source + 4u) : RuntimeImageSwizzle(state, mem.resource, source);
    }
    const bool measured = mem.dataBits != 16u && mem.imageByElements == 0u && !access.image.atomic64;
    const bool shared = measured && state.registrationModules && access.image.table == NoTable;
    auto channels = shared ? RegistrationStoreChannels(state, mem.resource, selectors, slots) : SwizzledStoreChannels(state, selectors, slots);
    if (!shared && measured) {
        channels = MeasuredStoreChannels(state, StoreChannelClassValue(state, access), selectors, slots, channels);
    }
    for (std::uint32_t component = 0; component < 4u; component++) {
        const auto raw = channels[component];
        values[component] = integer ? raw : mem.dataBits == 16u ? EmitF16BitsToF32(state, raw) : Unary(state, spv::OpBitcast, TypeF32(state), raw);
        if (float16 && component < storageFormat.componentCount && mem.dataBits != 16u) {
            values[component] = EmitFormatStoreComponent(state, storageFormat, component, values[component]);
        }
        if (component < sint.componentCount && (mem.dataBits == 16u || sint.componentBits[component] < 32u)) {
            values[component] = mem.dataBits == 16u ? EmitD16StoreComponent(state, sint, component, values[component]) : EmitFormatStoreComponent(state, sint, component, values[component]);
        }
    }
    const auto texel = state.module.AllocateId();
    const bool rawUintStorage = sint.format != IrBufferFormat::Invalid || float16;
    state.module.AddFunction(spv::OpCompositeConstruct, integer || rawUintStorage ? TypeU32Vector(state, 4) : TypeF32Vector(state, 4), texel, values[0], values[1], values[2], values[3]);
    return rawUintStorage ? texel : PackImageTexel(ctx, access, texel);
}

std::uint32_t PackedStoreTexel(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t data) {
    auto& state = ctx.state;
    const auto info = PackedTexelFormat(ctx, access);
    const auto numericClass = access.image.numericClass;
    if (info.byteSize == 12u) {
        ctx.Fail(access.inst, "stores packed texels of a format the hardware does not write");
    }
    std::uint32_t words[4] = {};
    for (std::uint32_t word = 0; word < 4u; word++) {
        if (((access.mem.dmask >> word) & 1u) == 0u) {
            words[word] = ConstantU32(state, 0u);
            continue;
        }
        words[word] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), words[word], data, DmaskComponentIndex(access.mem.dmask, word));
    }
    std::uint32_t values[4] = {};
    for (std::uint32_t component = 0; component < 4u; component++) {
        if (component >= info.componentCount) {
            values[component] = numericClass == IrTextureNumericClass::Float ? ZeroF32(state) : ConstantU32(state, 0u);
            continue;
        }
        const auto bits = info.componentBits[component];
        const auto offset = info.componentBitOffset[component];
        const bool exact = numericClass == IrTextureNumericClass::Uint || (bits == 32u && info.type == SpirvFormatComponentType::Float && numericClass == IrTextureNumericClass::Float);
        if (!exact || offset % 32u + bits > 32u) {
            ctx.Fail(access.inst, "stores packed texels of a format whose bits are not reproducible through the view");
        }
        auto value = words[offset / 32u];
        if (offset % 32u != 0u) {
            value = Binary(state, spv::OpShiftRightLogical, TypeU32(state), value, ConstantU32(state, offset % 32u));
        }
        if (bits < 32u) {
            value = Binary(state, spv::OpBitwiseAnd, TypeU32(state), value, ConstantU32(state, (1u << bits) - 1u));
        }
        values[component] = numericClass == IrTextureNumericClass::Float ? Unary(state, spv::OpBitcast, TypeF32(state), value) : value;
    }
    const auto texel = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, numericClass == IrTextureNumericClass::Float ? TypeF32Vector(state, 4) : TypeU32Vector(state, 4), texel, values[0], values[1], values[2], values[3]);
    return texel;
}

std::uint32_t ImageAtomicOpcode(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::ImageAtomicSwap32:
        case IrOpcode::ImageAtomicSwap64:
            return spv::OpAtomicExchange;
        case IrOpcode::ImageAtomicIAdd32:
        case IrOpcode::ImageAtomicIAdd64:
            return spv::OpAtomicIAdd;
        case IrOpcode::ImageAtomicUMin32:
        case IrOpcode::ImageAtomicUMin64:
            return spv::OpAtomicUMin;
        case IrOpcode::ImageAtomicUMax32:
        case IrOpcode::ImageAtomicUMax64:
            return spv::OpAtomicUMax;
        case IrOpcode::ImageAtomicAnd32:
        case IrOpcode::ImageAtomicAnd64:
            return spv::OpAtomicAnd;
        case IrOpcode::ImageAtomicOr32:
        case IrOpcode::ImageAtomicOr64:
            return spv::OpAtomicOr;
        case IrOpcode::ImageAtomicXor32:
        case IrOpcode::ImageAtomicXor64:
            return spv::OpAtomicXor;
        case IrOpcode::ImageAtomicISub32:
        case IrOpcode::ImageAtomicISub64:
            return spv::OpAtomicISub;
        case IrOpcode::ImageAtomicSMin32:
        case IrOpcode::ImageAtomicSMin64:
            return spv::OpAtomicSMin;
        case IrOpcode::ImageAtomicSMax32:
        case IrOpcode::ImageAtomicSMax64:
            return spv::OpAtomicSMax;
        default:
            throw std::runtime_error("opcode is not an image atomic");
    }
}

const ImageResource& ImageResourceOf(const SpirvEmitterState& state, const MemoryInfo& mem) {
    return state.program.Resources().info.images.at(mem.resource);
}

void EmitQueryDimensionsOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    ctx.state.module.EmitCapability(spv::CapabilityImageQuery);
    ctx.Define(access.inst, QueryDimensions(ctx, access));
}

void EmitQueryLodOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    if (ImageConversionFormat(access.image).type == SpirvFormatComponentType::Unorm) {
        ctx.Fail(access.inst, "queries the level of detail of a converted unorm image, which is not implemented");
    }
    if (IsConvertedScaledTextureFormat(access.image.conversionFormat)) {
        ctx.Fail(access.inst, "queries the level of detail of a converted scaled image, which is not implemented");
    }
    if (ImageConversionFormat(access.image).type == SpirvFormatComponentType::Float) {
        ctx.Fail(access.inst, "queries the level of detail of a converted float image, which is not implemented");
    }
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto sampled = MakeSampledImage(state, access.mem.resource, access.mem.sampler);
    const auto coord = CoordF32(ctx, access, 0, RdnaImageDimensionInfoFor(access.image.dimension).spatialComponents, AddressDimension(access).spatialComponents);
    const auto lod = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQueryLod, TypeF32Vector(state, 2), lod, sampled, coord);
    std::uint32_t values[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
    for (std::uint32_t index = 0; index < 2u; index++) {
        const auto component = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeF32(state), component, lod, index);
        values[index] = F32BitsToU32(ctx, component);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, values[0], values[1], values[2], values[3]);
    ctx.Define(access.inst, result);
}

void EmitByReadOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto elements = access.mem.imageByElements;
    const bool packed = access.mem.imagePacked;
    const auto components = packed ? 1u : access.mem.dataDwords / elements;
    if (access.image.dimension != RdnaImageDimension::Dim2D || components == 0u || (packed ? access.mem.dataDwords != 1u : components * elements != access.mem.dataDwords) || access.mem.dataBits != 32u) {
        ctx.Fail(access.inst, "is a MIMG BY2/BY4 load outside the measured 2D, 32-bit data subset");
    }
    if (!packed && access.image.table == NoTable && access.image.byTexelBytes == 0u) {
        ctx.Define(access.inst, ConstantU32CompositeZero(state, 4));
        return;
    }
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto condition = ctx.Arg(access.inst, 3);
    ctx.Define(access.inst, EmitValueOrDefaultIfCondition(state, condition, TypeU32Vector(state, 4), ConstantU32CompositeZero(state, 4), [&]() {
        const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
        const auto x = AddressU32(ctx, access, 0);
        const auto y = AddressU32(ctx, access, 1);
        const auto lod = LodU32(ctx, access);
        const auto levels = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQueryLevels, TypeU32(state), levels, image);
        const auto lodInside = Binary(state, spv::OpULessThan, TypeBool(state), lod, levels);
        const auto queryLod = Select(state, TypeU32(state), lodInside, lod, ConstantU32(state, 0));
        const auto size = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, access.image.dimension), size, image, ConstantU32(state, 0));
        const auto guest = ScaledGuestExtent(state, access);
        const auto extents = GuestSize(state, guest, size, ImageViewSizeType(state, access.image.dimension));
        const auto levelExtent = [&](std::uint32_t axis) {
            const auto base = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), base, extents, axis);
            const auto shifted = Binary(state, spv::OpShiftRightLogical, TypeU32(state), base, queryLod);
            const auto extent = Select(state, TypeU32(state), Binary(state, spv::OpUGreaterThan, TypeBool(state), shifted, ConstantU32(state, 1)), shifted, ConstantU32(state, 1));
            if (state.tableAccess.ownExtent == 0u) return extent;
            const auto bound = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, TypeU32(state), bound, GlslStd450(state), GLSLstd450UMin, Select(state, TypeU32(state), HasOwnExtent(state), OwnLevelExtent(state, axis, queryLod), extent), extent);
            return bound;
        };
        const auto width = levelExtent(0u);
        const auto height = levelExtent(1u);
        auto inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), lodInside, Binary(state, spv::OpULessThan, TypeBool(state), x, width));
        inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), inside, Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), Binary(state, spv::OpISub, TypeU32(state), width, x), ConstantU32(state, elements)));
        inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), inside, Binary(state, spv::OpULessThan, TypeBool(state), y, height));
        const auto first = Select(state, TypeU32(state), inside, Binary(state, spv::OpBitwiseAnd, TypeU32(state), x, ConstantU32(state, ~(elements - 1u))), ConstantU32(state, 0));
        const auto row = Select(state, TypeU32(state), inside, y, ConstantU32(state, 0));
        MemoryInfo texelMemory = access.mem;
        texelMemory.dmask = (1u << components) - 1u;
        texelMemory.dataDwords = components;
        texelMemory.componentCount = components;
        const ImageEmitAccess texelAccess{access.inst, texelMemory, access.image, access.address};
        std::uint32_t words[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
        std::uint32_t texelBits = 0;
        if (packed) {
            const auto info = PackedTexelFormat(ctx, access);
            for (std::uint32_t component = 0; component < info.componentCount; ++component) texelBits += info.componentBits[component];
        }
        for (std::uint32_t element = 0; texelBits * elements <= 32u && element < elements; ++element) {
            const auto column = Binary(state, spv::OpIAdd, TypeU32(state), first, ConstantU32(state, element));
            const auto coord = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 2), coord, guest ? HostTexel(state, *guest, size, 0u, column) : column, guest ? HostTexel(state, *guest, size, 1u, row) : row);
            const auto color = state.module.AllocateId();
            state.module.AddFunction(spv::OpImageFetch, ImageVectorType(state, access.image.numericClass, 4), color, image, coord, spv::ImageOperandsLodMask, queryLod);
            if (packed) {
                const auto raw = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), raw, PackedImageTexel(ctx, access, color), 0u);
                const auto bits = Binary(state, spv::OpBitwiseAnd, TypeU32(state), raw, ConstantU32(state, texelBits == 32u ? 0xffffffffu : (1u << texelBits) - 1u));
                const auto shifted = element == 0u ? bits : Binary(state, spv::OpShiftLeftLogical, TypeU32(state), bits, ConstantU32(state, element * texelBits));
                words[0] = Binary(state, spv::OpBitwiseOr, TypeU32(state), words[0], Select(state, TypeU32(state), inside, shifted, ConstantU32(state, 0)));
                continue;
            }
            const auto texel = LoadedTexelResult(ctx, texelAccess, color, access.image.numericClass);
            for (std::uint32_t component = 0; component < components; ++component) {
                const auto value = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, texel, component);
                words[element * components + component] = Select(state, TypeU32(state), inside, value, ConstantU32(state, 0));
            }
        }
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, words[0], words[1], words[2], words[3]);
        return result;
    }));
}

struct StorageReadAlias {
    std::uint32_t image = NoTable;
    std::vector<std::uint32_t> modes;
};

std::uint32_t StorageReadSwizzled(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t texel, IrTextureNumericClass numericClass) {
    const auto u32 = TypeU32(state);
    const auto words = numericClass == IrTextureNumericClass::Uint ? texel : Unary(state, spv::OpBitcast, TypeU32Vector(state, 4), texel);
    std::array<std::uint32_t, 4> channels{};
    for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
        channels[channel] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, channels[channel], words, channel);
    }
    const auto one = ConstantU32(state, numericClass == IrTextureNumericClass::Float ? 0x3f800000u : 1u);
    std::array<std::uint32_t, 4> selected{};
    for (std::uint32_t component = 0u; component < 4u; ++component) selected[component] = RuntimeSwizzledComponent(state, SwizzleSelectorOf(state, resource, component), channels, one);
    const auto swizzled = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), swizzled, selected[0], selected[1], selected[2], selected[3]);
    return numericClass == IrTextureNumericClass::Uint ? swizzled : Unary(state, spv::OpBitcast, ImageVectorType(state, numericClass, 4), swizzled);
}

bool FlatLineAddress(const ImageEmitAccess& access) {
    return access.image.dimension == RdnaImageDimension::Dim1D && (access.mem.imageDimension == RdnaImageDimension::Dim2D || access.mem.imageDimension == RdnaImageDimension::Dim2DArray);
}

StorageReadAlias StorageReadAliasFor(SpirvEmitterState& state, const ImageEmitAccess& access) {
    if (state.registrationModules || access.mem.imagePacked || access.mem.imageHasMip || (access.mem.imageDimension != access.image.dimension && !FlatLineAddress(access)) || access.image.table != NoTable) return {};
    const bool formatless = std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityStorageImageReadWithoutFormat)) != state.supportedCapabilities.end();
    const auto& info = state.program.Info();
    StorageReadAlias alias;
    alias.image = ResourceMaterializer::StorageReadImage(info, access.mem.resource);
    if (alias.image == NoTable || alias.image >= info.runtimeImageModes.size()) return {};
    const auto& modes = info.runtimeImageModes[alias.image];
    for (std::uint32_t index = 0u; index < modes.size(); ++index) {
        if ((formatless || modes[index].atomic) && ResourceMaterializer::StorageReadCandidate(modes[index], access.image)) alias.modes.push_back(index);
    }
    return alias;
}

std::uint32_t StorageReadTexel(SpirvEmitterState& state, std::uint32_t image, const ImageResource& mode, std::uint32_t coord, IrTextureNumericClass numericClass) {
    const auto* sampled = state.runtimeImage;
    state.runtimeImage = &mode;
    const auto pointer = StorageImageDescriptorPointer(state, image);
    state.runtimeImage = sampled;
    const auto descriptor = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, ImageType(state, mode), descriptor, pointer);
    if (mode.atomic64) {
        if (state.requirements.imageAtomicLocks) {
            const auto pair = state.module.AllocateId();
            state.module.AddFunction(spv::OpImageRead, TypeU32Vector(state, 4), pair, descriptor, coord);
            return pair;
        }
        const auto scalar = TypeScalarU64(state);
        const auto wide = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageRead, state.module.Type(spv::OpTypeVector, scalar, 4u), wide, descriptor, coord);
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, scalar, texel, wide, 0u);
        const auto pair = Unary(state, spv::OpBitcast, TypeU64(state), texel);
        const auto low = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, pair, 0u);
        const auto high = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, pair, 1u);
        const auto loaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), loaded, low, high, ConstantU32(state, 0u), ConstantU32(state, 1u));
        return loaded;
    }
    if (!mode.atomic) state.module.EmitCapability(spv::CapabilityStorageImageReadWithoutFormat);
    const auto raw = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageRead, ImageVectorType(state, mode.numericClass, 4), raw, descriptor, coord);
    if (mode.atomic) {
        if (numericClass == IrTextureNumericClass::Uint) return raw;
        if (numericClass == IrTextureNumericClass::Sint) return Unary(state, spv::OpBitcast, ImageVectorType(state, numericClass, 4), raw);
        const auto word = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, raw, 0u);
        const auto zero = ConstantF32Value(state, 0.0f);
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, ImageVectorType(state, numericClass, 4), texel, Unary(state, spv::OpBitcast, TypeF32(state), word), zero, zero, ConstantF32Value(state, 1.0f));
        return texel;
    }
    if (mode.conversionFormat == IrBufferFormat::Invalid || (numericClass == IrTextureNumericClass::Uint && GetImageFormatInfo(mode.conversionFormat).packedBitfield)) return raw;
    const auto format = GetFormatInfo(mode.conversionFormat);
    const bool sint = numericClass == IrTextureNumericClass::Sint;
    const auto scalar = sint ? TypeI32(state) : TypeF32(state);
    std::array<std::uint32_t, 4> components{};
    for (std::uint32_t component = 0u; component < 4u; ++component) {
        if (component >= format.componentCount) {
            components[component] = sint ? ConstantI32(state, component == 3u ? 1 : 0) : ConstantF32Value(state, component == 3u ? 1.0f : 0.0f);
            continue;
        }
        auto word = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, raw, format.packedBitfield ? 0u : component);
        if (format.packedBitfield) {
            const auto bits = format.componentBits[component];
            const auto field = state.module.AllocateId();
            state.module.AddFunction(spv::OpBitFieldUExtract, TypeU32(state), field, word, ConstantU32(state, format.componentBitOffset[component]), ConstantU32(state, bits));
            word = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), field, ConstantU32(state, 15u - bits));
        }
        if (sint) {
            const auto shift = ConstantU32(state, 32u - format.componentBits[component]);
            const auto value = Unary(state, spv::OpBitcast, scalar, word);
            components[component] = format.componentBits[component] >= 32u ? value : Binary(state, spv::OpShiftRightArithmetic, scalar, Binary(state, spv::OpShiftLeftLogical, scalar, value, shift), shift);
            continue;
        }
        const auto pair = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, TypeF32Vector(state, 2u), pair, GlslStd450(state), GLSLstd450UnpackHalf2x16, word);
        const auto unpacked = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, scalar, unpacked, pair, 0u);
        const auto u32 = TypeU32(state);
        const auto special = Binary(state, spv::OpIEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, word, ConstantU32(state, 0x7c00u)), ConstantU32(state, 0x7c00u));
        const auto sign = Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, word, ConstantU32(state, 0x8000u)), ConstantU32(state, 16u));
        const auto mantissa = Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, word, ConstantU32(state, 0x3ffu)), ConstantU32(state, 13u));
        const auto exact = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseOr, u32, sign, ConstantU32(state, 0x7f800000u)), mantissa);
        components[component] = Unary(state, spv::OpBitcast, scalar, Select(state, u32, special, exact, Unary(state, spv::OpBitcast, u32, unpacked)));
    }
    const auto texel = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, ImageVectorType(state, numericClass, 4), texel, components[0], components[1], components[2], components[3]);
    return texel;
}

std::uint32_t CubeFaceInRange(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t condition) {
    if (access.image.dimension != RdnaImageDimension::Dim2DArray || access.mem.imageDimension != RdnaImageDimension::Dim2DArray || access.image.table != NoTable) return condition;
    auto& state = ctx.state;
    const auto limit = CubeFaceLimit(state, access.mem.resource);
    const auto layer = AddressU32(ctx, access, 2u);
    const auto inside = Binary(state, spv::OpLogicalOr, TypeBool(state), Binary(state, spv::OpIEqual, TypeBool(state), limit, ConstantU32(state, 0u)), Binary(state, spv::OpULessThan, TypeBool(state), layer, limit));
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, inside);
}

std::uint32_t ImageAtomicsIgnored(SpirvEmitterState& state, std::uint32_t resource) {
    const auto& layout = state.program.Metadata().bindings;
    const auto flags = resource < layout.sampledImageStateCount
        ? EmitShiftRightConstant(state, EmitShaderDataDwordLoad(state, layout.SampledImageStateDword() + resource), RuntimeAbi::SampledImageComponentShift)
        : state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::ImageComponentBase + resource, 0u);
    return EmitCompareU32Constant(state, spv::OpINotEqual, EmitAndConstant(state, flags, PipelineSpecialization::ImageAtomicsIgnored), 0u);
}

void EmitReadOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    if (access.mem.imageByElements != 0u) {
        EmitByReadOp(ctx, access);
        return;
    }
    auto& state = ctx.state;
    const auto& dimensionInfo = RdnaImageDimensionInfoFor(access.image.dimension);
    const auto numericClass = access.image.numericClass;
    auto condition = ctx.Arg(access.inst, 3);
    if (access.mem.imageDimension == RdnaImageDimension::Dim3D && (access.image.dimension == RdnaImageDimension::Dim2D || access.image.dimension == RdnaImageDimension::Dim1D)) {
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Binary(state, spv::OpIEqual, TypeBool(state), AddressU32(ctx, access, 2u), ConstantU32(state, 0u)));
    }
    if (VolumeLineAddress(access) || FlatLineAddress(access)) {
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, LineTexelInRange(ctx, access));
    }
    const bool layeredAddress = access.mem.imageDimension == RdnaImageDimension::Dim1DArray || access.mem.imageDimension == RdnaImageDimension::Dim2DArray;
    if (layeredAddress && !GcnGuestShaders() && !access.image.layerRows && (access.image.dimension == RdnaImageDimension::Dim2D || access.image.dimension == RdnaImageDimension::Dim1D)) {
        const auto layer = AddressU32(ctx, access, AddressDimension(access).coordinateComponents - 1u);
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Binary(state, spv::OpIEqual, TypeBool(state), layer, ConstantU32(state, 0u)));
    }
    if (VolumeSliceAddress(access)) {
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, VolumeSliceInRange(ctx, access, LoadSampledImageDescriptor(state, access.mem.resource), LodU32(ctx, access)));
    }
    condition = OwnExtentInRange(ctx, access, CubeFaceInRange(ctx, access, condition));
    auto skipped = ConstantU32CompositeZero(state, 4);
    if (access.image.table == NoTable && !GcnGuestShaders() && access.image.resourceClass == ImageResourceClass::Sampled && !access.mem.imagePacked && access.mem.imageByElements == 0u) {
        const auto ignored = ImageAtomicsIgnored(state, access.mem.resource);
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Unary(state, spv::OpLogicalNot, TypeBool(state), ignored));
        const auto selector = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeBoolVector(state, 4u), selector, ignored, ignored, ignored, ignored);
        skipped = Select(state, TypeU32Vector(state, 4u), selector, ctx.Arg(access.inst, 2), skipped);
    }
    ctx.Define(access.inst, EmitValueOrDefaultIfCondition(state, condition, TypeU32Vector(state, 4), skipped, [&]() {
        const auto descriptor = LoadSampledImageDescriptor(state, access.mem.resource);
        const auto color = state.module.AllocateId();
        const auto coord = CoordU32(ctx, access);
        if (dimensionInfo.multisampled != 0u) {
            const auto& addressInfo = AddressDimension(access);
            if (addressInfo.multisampled == 0u || access.mem.imageAddressComponents <= addressInfo.coordinateComponents) {
                ctx.Fail(access.inst, "has no sample index in the image address");
            }
            state.module.AddFunction(spv::OpImageFetch, ImageVectorType(state, numericClass, 4), color, descriptor, coord, spv::ImageOperandsSampleMask, AddressU32(ctx, access, addressInfo.coordinateComponents));
        } else {
            state.module.AddFunction(spv::OpImageFetch, ImageVectorType(state, numericClass, 4), color, descriptor, coord, spv::ImageOperandsLodMask, LodU32(ctx, access));
        }
        if (access.mem.imagePacked) {
            return PackedImageTexel(ctx, access, color);
        }
        const auto alias = dimensionInfo.multisampled == 0u ? StorageReadAliasFor(state, access) : StorageReadAlias{};
        if (alias.modes.empty()) return LoadedTexelResult(ctx, access, color, numericClass);
        const auto vector = ImageVectorType(state, numericClass, 4);
        const auto selector = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::StorageReadBase + access.mem.resource, 0u);
        const auto& modes = state.program.Info().runtimeImageModes[alias.image];
        auto texel = color;
        for (const auto mode : alias.modes) {
            const auto chosen = Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, mode + 1u));
            texel = EmitValueOrDefaultIfCondition(state, chosen, vector, texel, [&]() {
                const auto stored = StorageReadTexel(state, alias.image, modes[mode], coord, numericClass);
                return modes[mode].atomic64 || access.image.conversionFormat != IrBufferFormat::Invalid ? stored : StorageReadSwizzled(state, access.mem.resource, stored, numericClass);
            });
        }
        return LoadedTexelResult(ctx, access, texel, numericClass);
    }));
}

std::uint32_t ImageSampleIndex(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    if (RdnaImageDimensionInfoFor(access.image.dimension).multisampled == 0u) return ConstantU32(ctx.state, 0u);
    const auto& addressInfo = AddressDimension(access);
    if (addressInfo.multisampled == 0u || access.mem.imageAddressComponents <= addressInfo.coordinateComponents) ctx.Fail(access.inst, "has no sample index in the image address");
    return AddressU32(ctx, access, addressInfo.coordinateComponents);
}

std::array<std::uint32_t, PipelineSpecialization::StoreQuantizeWords> StoreQuantizeWordValues(SpirvEmitterState& state, std::uint32_t resource) {
    const auto u32 = TypeU32(state);
    std::array<std::uint32_t, PipelineSpecialization::StoreQuantizeWords> words{};
    if (!state.registrationModules) {
        const auto first = PipelineSpecialization::StoreQuantizeBase + resource * PipelineSpecialization::StoreQuantizeWords;
        for (std::uint32_t index = 0; index < words.size(); ++index) words[index] = state.module.SpecializationConstant(u32, first + index, 0u);
        return words;
    }
    words.fill(ConstantU32(state, 0u));
    const auto& image = state.program.Info().images.at(resource);
    if (image.resourceClass != ImageResourceClass::Storage || !image.written || image.atomic) return words;
    const auto code = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t) + 1u), ConstantU32(state, 20u)), 0x1ffu);
    const auto unquantized = StoreQuantizeValues(0u);
    for (std::uint32_t index = 0; index < words.size(); ++index) words[index] = ConstantU32(state, unquantized[index]);
    for (std::uint32_t value = 0; value <= 0x1ffu; ++value) {
        const auto values = StoreQuantizeValues(value);
        if (values[0] == 0u) continue;
        const auto match = Binary(state, spv::OpIEqual, TypeBool(state), code, ConstantU32(state, value));
        for (std::uint32_t index = 0; index < words.size(); ++index) words[index] = Select(state, u32, match, ConstantU32(state, values[index]), words[index]);
    }
    return words;
}

std::uint32_t QuantizeStoreTexel(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t texel) {
    const auto words = StoreQuantizeWordValues(state, resource);
    const auto f32 = TypeF32(state);
    const auto vec4 = TypeF32Vector(state, 4u);
    const auto bvec4 = state.module.Type(spv::OpTypeVector, TypeBool(state), 4u);
    const auto splat = [&](std::uint32_t type, std::uint32_t scalar) {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, type, result, scalar, scalar, scalar, scalar);
        return result;
    };
    const auto word = [&](std::uint32_t index) { return words.at(index); };
    const auto enabled = Binary(state, spv::OpINotEqual, TypeBool(state), word(0u), ConstantU32(state, 0u));
    const auto scale = splat(vec4, Unary(state, spv::OpBitcast, f32, word(1u)));
    const auto reciprocal = splat(vec4, Unary(state, spv::OpBitcast, f32, word(2u)));
    const auto snorm = Binary(state, spv::OpINotEqual, TypeBool(state), word(3u), ConstantU32(state, 0u));
    const auto lower = splat(vec4, Select(state, f32, snorm, ConstantF32(state, std::bit_cast<std::uint32_t>(-1.0f)), ConstantF32(state, 0u)));
    const auto zero = splat(vec4, ConstantF32(state, 0u));
    const auto one = splat(vec4, ConstantF32(state, std::bit_cast<std::uint32_t>(1.0f)));
    const auto finite = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelect, vec4, finite, Unary(state, spv::OpIsNan, bvec4, texel), zero, texel);
    const auto clamped = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, vec4, clamped, GlslStd450(state), GLSLstd450FClamp, finite, lower, one);
    const auto product = Binary(state, spv::OpFMul, vec4, clamped, scale);
    state.module.AddAnnotation(spv::OpDecorate, product, spv::DecorationNoContraction);
    const auto ext = [&](GLSLstd450 op, const auto&... operands) {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, vec4, result, GlslStd450(state), static_cast<std::uint32_t>(op), operands...);
        return result;
    };
    const auto exact = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) {
        const auto value = Binary(state, opcode, vec4, lhs, rhs);
        state.module.AddAnnotation(spv::OpDecorate, value, spv::DecorationNoContraction);
        return value;
    };
    const auto spreadFactor = splat(vec4, ConstantF32(state, std::bit_cast<std::uint32_t>(4097.0f)));
    const auto high = [&](std::uint32_t value) {
        const auto spread = exact(spv::OpFMul, value, spreadFactor);
        return exact(spv::OpFSub, spread, exact(spv::OpFSub, spread, value));
    };
    const auto clampedHigh = high(clamped);
    const auto scaleHigh = high(scale);
    const auto clampedLow = exact(spv::OpFSub, clamped, clampedHigh);
    const auto scaleLow = exact(spv::OpFSub, scale, scaleHigh);
    auto error = exact(spv::OpFSub, exact(spv::OpFMul, clampedHigh, scaleHigh), product);
    error = exact(spv::OpFAdd, error, exact(spv::OpFMul, clampedHigh, scaleLow));
    error = exact(spv::OpFAdd, error, exact(spv::OpFMul, clampedLow, scaleHigh));
    error = exact(spv::OpFAdd, error, exact(spv::OpFMul, clampedLow, scaleLow));
    const auto below = ext(GLSLstd450Floor, product);
    const auto fraction = Binary(state, spv::OpFSub, vec4, product, below);
    state.module.AddAnnotation(spv::OpDecorate, fraction, spv::DecorationNoContraction);
    const auto tie = Binary(state, spv::OpFOrdEqual, bvec4, fraction, splat(vec4, ConstantF32(state, std::bit_cast<std::uint32_t>(0.5f))));
    const auto above = Binary(state, spv::OpFAdd, vec4, below, one);
    const auto even = ext(GLSLstd450RoundEven, product);
    const auto broken = Select(state, vec4, Binary(state, spv::OpFOrdGreaterThan, bvec4, error, zero), above, Select(state, vec4, Binary(state, spv::OpFOrdLessThan, bvec4, error, zero), below, even));
    const auto level = Select(state, vec4, tie, broken, even);
    const auto quantized = Binary(state, spv::OpFMul, vec4, level, reciprocal);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelect, vec4, result, splat(bvec4, enabled), quantized, texel);
    return result;
}

void EmitPackedByStoreOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto elements = access.mem.imageByElements;
    if (access.image.dimension != RdnaImageDimension::Dim2D || access.mem.dataDwords != 1u || access.mem.dmask != 1u || access.mem.dataBits != 32u) {
        ctx.Fail(access.inst, "is a MIMG PCK2/PCK4 store outside the measured 2D, one-dword subset");
    }
    const auto info = PackedTexelFormat(ctx, access);
    std::uint32_t texelBits = 0;
    for (std::uint32_t component = 0; component < info.componentCount; ++component) texelBits += info.componentBits[component];
    if (texelBits == 0u || texelBits % 8u != 0u || texelBits * elements > 32u) ctx.Fail(access.inst, "is a MIMG PCK2/PCK4 store whose elements do not fit one dword");
    const auto groupTexels = 32u / texelBits;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    EmitIfCondition(state, ctx.Arg(access.inst, 3), [&]() {
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
        const auto x = AddressU32(ctx, access, 0);
        const auto y = AddressU32(ctx, access, 1);
        const auto lod = access.mem.imageHasMip ? LodU32(ctx, access) : ConstantU32(state, 0u);
        const auto shiftLod = Select(state, TypeU32(state), Binary(state, spv::OpUGreaterThan, TypeBool(state), lod, ConstantU32(state, 31u)), ConstantU32(state, 31u), lod);
        const auto size = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQuerySize, ImageViewSizeType(state, access.image.dimension), size, image);
        const auto guest = ScaledGuestExtent(state, access);
        const auto extents = GuestSize(state, guest, size, ImageViewSizeType(state, access.image.dimension));
        const auto levelExtent = [&](std::uint32_t axis) {
            const auto base = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), base, extents, axis);
            const auto shifted = Binary(state, spv::OpShiftRightLogical, TypeU32(state), base, shiftLod);
            return Select(state, TypeU32(state), Binary(state, spv::OpUGreaterThan, TypeBool(state), shifted, ConstantU32(state, 1)), shifted, ConstantU32(state, 1));
        };
        const auto width = levelExtent(0u);
        const auto height = levelExtent(1u);
        auto inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpULessThan, TypeBool(state), x, width), Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), Binary(state, spv::OpISub, TypeU32(state), width, x), ConstantU32(state, elements)));
        inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), inside, Binary(state, spv::OpULessThan, TypeBool(state), y, height));
        const auto lane = Binary(state, spv::OpBitwiseAnd, TypeU32(state), x, ConstantU32(state, groupTexels - 1u));
        const auto zOrder = texelBits == 8u ? Binary(state, spv::OpIEqual, TypeBool(state), RuntimeImageSwizzleMode(state, access.mem.resource), ConstantU32(state, 24u)) : 0u;
        const auto zByte = texelBits == 8u ? Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), x, ConstantU32(state, 1u)), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), y, ConstantU32(state, 1u)), ConstantU32(state, 1u))) : 0u;
        const auto word = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, ctx.Arg(access.inst, 2), 0u);
        const auto mipLod = access.image.mipMode == ImageMipMode::DynamicStorage ? lod : 0u;
        for (std::uint32_t element = 0; element < elements; ++element) {
            auto enabled = Binary(state, spv::OpULessThan, TypeBool(state), Binary(state, spv::OpIAdd, TypeU32(state), lane, ConstantU32(state, element)), ConstantU32(state, groupTexels));
            auto coordX = Binary(state, spv::OpIAdd, TypeU32(state), x, ConstantU32(state, element));
            auto coordY = y;
            if (texelBits == 8u) {
                const auto byte = Binary(state, spv::OpIAdd, TypeU32(state), zByte, ConstantU32(state, element));
                const auto zX = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), x, ConstantU32(state, ~1u)), Binary(state, spv::OpBitwiseAnd, TypeU32(state), byte, ConstantU32(state, 1u)));
                const auto zY = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), y, ConstantU32(state, ~1u)), Binary(state, spv::OpShiftRightLogical, TypeU32(state), byte, ConstantU32(state, 1u)));
                const auto zEnabled = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpULessThan, TypeBool(state), byte, ConstantU32(state, 4u)), Binary(state, spv::OpULessThan, TypeBool(state), zY, height));
                enabled = Select(state, TypeBool(state), zOrder, zEnabled, enabled);
                coordX = Select(state, TypeU32(state), zOrder, zX, coordX);
                coordY = Select(state, TypeU32(state), zOrder, zY, coordY);
            }
            enabled = Binary(state, spv::OpLogicalAnd, TypeBool(state), inside, enabled);
            EmitIfCondition(state, enabled, [&]() {
                const auto coord = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 2), coord, guest ? HostTexel(state, *guest, size, 0u, coordX) : coordX, guest ? HostTexel(state, *guest, size, 1u, coordY) : coordY);
                const auto shifted = element == 0u ? word : Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, ConstantU32(state, element * texelBits));
                const auto bits = Binary(state, spv::OpBitwiseAnd, TypeU32(state), shifted, ConstantU32(state, (1u << texelBits) - 1u));
                const auto source = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), source, bits, ConstantU32(state, 0u), ConstantU32(state, 0u), ConstantU32(state, 0u));
                EmitStorageImageWrite(state, access.mem.resource, mipLod, coord, PackedStoreTexel(ctx, access, source), ImageSampleIndex(ctx, access));
            });
        }
    });
}

void EmitByStoreOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto elements = access.mem.imageByElements;
    const auto components = elements != 0u ? access.mem.dataDwords / elements : 0u;
    if (access.image.dimension != RdnaImageDimension::Dim2D || components == 0u || components * elements != access.mem.dataDwords || access.mem.dataDwords > 4u || access.mem.dataBits != 32u) {
        ctx.Fail(access.inst, "is a MIMG BY2/BY4 store outside the measured 2D, 32-bit data subset");
    }
    const auto texelBytes = access.image.byTexelBytes;
    if (texelBytes == 0u) return;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto condition = ctx.Arg(access.inst, 3);
    EmitIfCondition(state, condition, [&]() {
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
        const auto x = AddressU32(ctx, access, 0);
        const auto y = AddressU32(ctx, access, 1);
        const auto lod = LodU32(ctx, access);
        const auto shiftLod = Select(state, TypeU32(state), Binary(state, spv::OpUGreaterThan, TypeBool(state), lod, ConstantU32(state, 31u)), ConstantU32(state, 31u), lod);
        const auto size = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQuerySize, ImageViewSizeType(state, access.image.dimension), size, image);
        const auto guest = ScaledGuestExtent(state, access);
        const auto extents = GuestSize(state, guest, size, ImageViewSizeType(state, access.image.dimension));
        const auto levelExtent = [&](std::uint32_t axis) {
            const auto base = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), base, extents, axis);
            const auto shifted = Binary(state, spv::OpShiftRightLogical, TypeU32(state), base, shiftLod);
            return Select(state, TypeU32(state), Binary(state, spv::OpUGreaterThan, TypeBool(state), shifted, ConstantU32(state, 1)), shifted, ConstantU32(state, 1));
        };
        const auto width = levelExtent(0u);
        const auto height = levelExtent(1u);
        auto inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpULessThan, TypeBool(state), x, width), Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), Binary(state, spv::OpISub, TypeU32(state), width, x), ConstantU32(state, elements)));
        inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), inside, Binary(state, spv::OpULessThan, TypeBool(state), y, height));
        if (access.image.mipMode == ImageMipMode::DynamicStorage) {
            const auto count = state.registrationModules ? RuntimeMipCount(state, access.mem.resource) : state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::MipCountBase + access.mem.resource, access.image.mipCount);
            inside = Binary(state, spv::OpLogicalAnd, TypeBool(state), inside, Binary(state, spv::OpULessThan, TypeBool(state), lod, count));
        }
        const auto u32 = TypeU32(state);
        const auto boolean = TypeBool(state);
        if (texelBytes * elements > 4u) ctx.Fail(access.inst, "is a MIMG BY2/BY4 store outside the measured byte-sized formats");
        const auto groupTexels = ConstantU32(state, 4u / texelBytes);
        const auto lane = Binary(state, spv::OpBitwiseAnd, u32, x, ConstantU32(state, 4u / texelBytes - 1u));
        const auto data = ctx.Arg(access.inst, 2);
        MemoryInfo texelMemory = access.mem;
        texelMemory.dmask = (1u << components) - 1u;
        texelMemory.dataDwords = components;
        texelMemory.componentCount = components;
        const ImageEmitAccess texelAccess{access.inst, texelMemory, access.image, access.address};
        const bool uintImage = access.image.numericClass == IrTextureNumericClass::Uint;
        const auto mipLod = access.image.mipMode == ImageMipMode::DynamicStorage ? lod : 0u;
        for (std::uint32_t element = 0; element < elements; ++element) {
            const auto enabled = Binary(state, spv::OpLogicalAnd, boolean, inside, Binary(state, spv::OpULessThan, boolean, Binary(state, spv::OpIAdd, u32, lane, ConstantU32(state, element)), groupTexels));
            EmitIfCondition(state, enabled, [&]() {
                const auto column = Binary(state, spv::OpIAdd, u32, x, ConstantU32(state, element));
                const auto coord = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 2), coord, guest ? HostTexel(state, *guest, size, 0u, column) : column, guest ? HostTexel(state, *guest, size, 1u, y) : y);
                std::uint32_t lanes[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
                for (std::uint32_t component = 0; component < components; ++component) {
                    const auto value = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, data, element * components + component);
                    lanes[component] = value;
                }
                const auto source = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), source, lanes[0], lanes[1], lanes[2], lanes[3]);
                auto texel = StoreTexel(ctx, texelAccess, source, uintImage);
                if (!uintImage && !access.mem.imagePacked && !access.image.atomic && access.image.table == NoTable && access.image.conversionFormat == IrBufferFormat::Invalid) texel = QuantizeStoreTexel(state, access.mem.resource, texel);
                EmitStorageImageWrite(state, access.mem.resource, mipLod, coord, texel, ImageSampleIndex(ctx, access));
            });
        }
    });
}

void EmitAtomic64ImageStore(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t coord, std::uint32_t texel);

void EmitWriteOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    if (access.mem.imagePacked && access.mem.imageByElements != 0u) {
        EmitPackedByStoreOp(ctx, access);
        return;
    }
    if (access.mem.imageByElements != 0u) {
        EmitByStoreOp(ctx, access);
        return;
    }
    auto& state = ctx.state;
    const bool uintImage = access.image.numericClass == IrTextureNumericClass::Uint;
    auto condition = ctx.Arg(access.inst, 3);
    if ((access.mem.imageDimension == RdnaImageDimension::Dim2DArray && access.image.dimension == RdnaImageDimension::Dim1D) || (access.mem.imageDimension == RdnaImageDimension::Dim3D && (access.image.dimension == RdnaImageDimension::Dim2D || access.image.dimension == RdnaImageDimension::Dim1D))) {
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Binary(state, spv::OpIEqual, TypeBool(state), AddressU32(ctx, access, 2u), ConstantU32(state, 0u)));
    }
    const bool layeredAddress = access.mem.imageDimension == RdnaImageDimension::Dim1DArray || access.mem.imageDimension == RdnaImageDimension::Dim2DArray;
    if (layeredAddress && !GcnGuestShaders() && !access.image.layerRows && (access.image.dimension == RdnaImageDimension::Dim2D || (access.image.dimension == RdnaImageDimension::Dim1D && access.mem.imageDimension == RdnaImageDimension::Dim1DArray))) {
        const auto layer = AddressU32(ctx, access, AddressDimension(access).coordinateComponents - 1u);
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Binary(state, spv::OpIEqual, TypeBool(state), layer, ConstantU32(state, 0u)));
    }
    if (VolumeSliceAddress(access) || ArraySliceAddress(access)) {
        if (access.image.mipMode == ImageMipMode::DynamicStorage) ctx.Fail(access.inst, "stores a 2D-array address to a 3D image or a 3D address to a 2D-array image with dynamic mips, which is not implemented");
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, VolumeSliceInRange(ctx, access, image, std::nullopt));
    }
    condition = CubeFaceInRange(ctx, access, condition);
    EmitIfCondition(state, condition, [&]() {
        const auto mipLod = access.image.mipMode == ImageMipMode::DynamicStorage ? LodU32(ctx, access) : 0u;
        const auto coord = CoordU32(ctx, access);
        auto texel = access.mem.imagePacked ? PackedStoreTexel(ctx, access, ctx.Arg(access.inst, 2)) : StoreTexel(ctx, access, ctx.Arg(access.inst, 2), uintImage);
        if (!uintImage && !access.mem.imagePacked && !access.image.atomic && access.image.table == NoTable && access.image.conversionFormat == IrBufferFormat::Invalid) texel = QuantizeStoreTexel(state, access.mem.resource, texel);
        if (access.image.atomic64) {
            EmitAtomic64ImageStore(ctx, access, coord, texel);
            return;
        }
        EmitStorageImageWrite(state, access.mem.resource, mipLod, coord, texel, ImageSampleIndex(ctx, access));
    });
}

std::uint32_t ImageTexelLockIndex(SpirvEmitterState& state, std::uint32_t coord, std::uint32_t components) {
    constexpr std::array<std::uint32_t, 3> factors{0x9e3779b1u, 0x85ebca77u, 0xc2b2ae3du};
    std::uint32_t hash = ConstantU32(state, 0u);
    for (std::uint32_t component = 0; component < components; ++component) {
        auto value = coord;
        if (components > 1u) {
            value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, coord, component);
        }
        hash = Binary(state, spv::OpBitwiseXor, TypeU32(state), hash, Binary(state, spv::OpIMul, TypeU32(state), value, ConstantU32(state, factors[component])));
    }
    return Binary(state, spv::OpBitwiseXor, TypeU32(state), hash, Binary(state, spv::OpShiftRightLogical, TypeU32(state), hash, ConstantU32(state, 16u)));
}

std::uint32_t ImageAtomicNextScalar64(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t current, std::uint32_t data, std::uint32_t comparator) {
    const auto u64 = TypeScalarU64(state);
    const auto constant = [&](std::uint32_t low) { return state.module.Constant(spv::OpConstant, u64, low, 0u); };
    const auto pick = [&](spv::Op compare) { return Select(state, u64, Binary(state, compare, TypeBool(state), data, current), data, current); };
    std::uint32_t next = 0;
    switch (opcode) {
    case IrOpcode::ImageAtomicSwap64: next = data; break;
    case IrOpcode::ImageAtomicCmpSwap64: next = Select(state, u64, Binary(state, spv::OpIEqual, TypeBool(state), current, comparator), data, current); break;
    case IrOpcode::ImageAtomicIAdd64: next = Binary(state, spv::OpIAdd, u64, current, data); break;
    case IrOpcode::ImageAtomicISub64: next = Binary(state, spv::OpISub, u64, current, data); break;
    case IrOpcode::ImageAtomicSMin64: next = pick(spv::OpSLessThan); break;
    case IrOpcode::ImageAtomicUMin64: next = pick(spv::OpULessThan); break;
    case IrOpcode::ImageAtomicSMax64: next = pick(spv::OpSGreaterThan); break;
    case IrOpcode::ImageAtomicUMax64: next = pick(spv::OpUGreaterThan); break;
    case IrOpcode::ImageAtomicAnd64: next = Binary(state, spv::OpBitwiseAnd, u64, current, data); break;
    case IrOpcode::ImageAtomicOr64: next = Binary(state, spv::OpBitwiseOr, u64, current, data); break;
    case IrOpcode::ImageAtomicXor64: next = Binary(state, spv::OpBitwiseXor, u64, current, data); break;
    case IrOpcode::ImageAtomicInc64: next = Select(state, u64, Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), current, data), constant(0u), Binary(state, spv::OpIAdd, u64, current, constant(1u))); break;
    case IrOpcode::ImageAtomicDec64:
        next = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u64, next, GlslStd450(state), GLSLstd450UMin, Binary(state, spv::OpISub, u64, current, constant(1u)), data);
        break;
    default: throw std::runtime_error("opcode is not a 64-bit image atomic");
    }
    return next;
}

std::uint32_t ImageAtomicNext64(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t old, std::uint32_t value, std::uint32_t comparator) {
    const auto u64 = TypeScalarU64(state);
    const auto scalarComparator = opcode == IrOpcode::ImageAtomicCmpSwap64 ? Unary(state, spv::OpBitcast, u64, comparator) : 0u;
    return Unary(state, spv::OpBitcast, TypeU64(state), ImageAtomicNextScalar64(state, opcode, Unary(state, spv::OpBitcast, u64, old), Unary(state, spv::OpBitcast, u64, value), scalarComparator));
}

std::uint32_t LockedImageAtomic64(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto opcode = access.inst.Opcode();
    if (RdnaImageDimensionInfoFor(access.image.dimension).multisampled != 0u) ctx.Fail(access.inst, "is a 64-bit atomic on a multisampled image, which is not implemented");
    const auto coord = CoordU32(ctx, access);
    const auto value = ctx.Arg(access.inst, 2);
    const auto comparator = opcode == IrOpcode::ImageAtomicCmpSwap64 ? ctx.Arg(access.inst, 3) : 0u;
    const auto lock = EmitAtomicLockPointer(state, ImageTexelLockIndex(state, coord, RdnaImageDimensionInfoFor(access.image.dimension).coordinateComponents));
    return LockedDeviceUpdate(state, lock, TypeU64(state), ConstantU64(state, 0u), [&]() {
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
        if (access.image.table != NoTable) DecorateTableNonUniform(state, image);
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageRead, TypeU32Vector(state, 4), texel, image, coord);
        const auto old = state.module.AllocateId();
        state.module.AddFunction(spv::OpVectorShuffle, TypeU64(state), old, texel, texel, 0u, 1u);
        auto next = ImageAtomicNext64(state, opcode, old, value, comparator);
        if (opcode == IrOpcode::ImageAtomicSwap64) {
            const auto held = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), held, lock, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
            const auto zero = Binary(state, spv::OpISub, TypeU32(state), held, ConstantU32(state, 1u));
            const auto mask = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), mask, zero, zero);
            next = Binary(state, spv::OpBitwiseOr, TypeU64(state), next, Binary(state, spv::OpBitwiseAnd, TypeU64(state), old, mask));
        }
        const auto stored = state.module.AllocateId();
        state.module.AddFunction(spv::OpVectorShuffle, TypeU32Vector(state, 4), stored, next, next, 0u, 1u, 0u, 1u);
        state.module.AddFunction(spv::OpImageWrite, image, coord, stored);
        return old;
    });
}

void EmitAtomic64ImageStore(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t coord, std::uint32_t texel) {
    auto& state = ctx.state;
    if (access.image.numericClass != IrTextureNumericClass::Uint || access.mem.imagePacked || access.mem.dmask != 3u || access.mem.dataBits != 32u) ctx.Fail(access.inst, "is a store other than two whole dwords to an image used by 64-bit atomics, which is not implemented");
    if (RdnaImageDimensionInfoFor(access.image.dimension).multisampled != 0u || access.image.mipMode == ImageMipMode::DynamicStorage) ctx.Fail(access.inst, "is a store to a multisampled or mipped image used by 64-bit atomics, which is not implemented");
    if (state.requirements.imageAtomicLocks) {
        const auto lock = EmitAtomicLockPointer(state, ImageTexelLockIndex(state, coord, RdnaImageDimensionInfoFor(access.image.dimension).coordinateComponents));
        LockedDeviceUpdate(state, lock, TypeU32(state), ConstantU32(state, 0u), [&]() {
            EmitStorageImageWrite(state, access.mem.resource, 0u, coord, texel, 0u);
            return ConstantU32(state, 0u);
        });
        return;
    }
    const auto scalar = TypeScalarU64(state);
    const auto pair = state.module.AllocateId();
    state.module.AddFunction(spv::OpVectorShuffle, TypeU64(state), pair, texel, texel, 0u, 1u);
    const auto wide = Unary(state, spv::OpBitcast, scalar, pair);
    const auto zero = state.module.Constant(spv::OpConstant, scalar, 0u, 0u);
    const auto stored = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, state.module.Type(spv::OpTypeVector, scalar, 4u), stored, wide, zero, zero, zero);
    const auto image = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
    if (access.image.table != NoTable) DecorateTableNonUniform(state, image);
    state.module.AddFunction(spv::OpImageWrite, image, coord, stored);
}

std::uint32_t NarrowImageAtomicNext(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t current, std::uint32_t data, std::uint32_t comparator, std::uint32_t bits) {
    const auto u32 = TypeU32(state);
    const auto extend = [&](std::uint32_t value) {
        const auto shift = ConstantU32(state, 32u - bits);
        return Binary(state, spv::OpShiftRightArithmetic, u32, Binary(state, spv::OpShiftLeftLogical, u32, value, shift), shift);
    };
    const auto pick = [&](spv::Op compare, bool signedCompare) {
        const auto lhs = signedCompare ? extend(data) : data;
        const auto rhs = signedCompare ? extend(current) : current;
        return Select(state, u32, Binary(state, compare, TypeBool(state), lhs, rhs), data, current);
    };
    std::uint32_t next = 0;
    switch (opcode) {
    case IrOpcode::ImageAtomicSwap32: next = data; break;
    case IrOpcode::ImageAtomicCmpSwap32: next = Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), current, comparator), data, current); break;
    case IrOpcode::ImageAtomicIAdd32: next = Binary(state, spv::OpIAdd, u32, current, data); break;
    case IrOpcode::ImageAtomicISub32: next = Binary(state, spv::OpISub, u32, current, data); break;
    case IrOpcode::ImageAtomicSMin32: next = pick(spv::OpSLessThan, true); break;
    case IrOpcode::ImageAtomicUMin32: next = pick(spv::OpULessThan, false); break;
    case IrOpcode::ImageAtomicSMax32: next = pick(spv::OpSGreaterThan, true); break;
    case IrOpcode::ImageAtomicUMax32: next = pick(spv::OpUGreaterThan, false); break;
    case IrOpcode::ImageAtomicAnd32: next = Binary(state, spv::OpBitwiseAnd, u32, current, data); break;
    case IrOpcode::ImageAtomicOr32: next = Binary(state, spv::OpBitwiseOr, u32, current, data); break;
    case IrOpcode::ImageAtomicXor32: next = Binary(state, spv::OpBitwiseXor, u32, current, data); break;
    case IrOpcode::ImageAtomicInc32: next = AtomicIncrement(state, current, data); break;
    case IrOpcode::ImageAtomicDec32: next = AtomicDecrement(state, current, data); break;
    default: FailEmit("opcode is not an integer image atomic an 8- or 16-bit texel can take");
    }
    return Binary(state, spv::OpBitwiseAnd, u32, next, ConstantU32(state, (1u << bits) - 1u));
}

std::uint32_t LockedNarrowImageAtomic(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto opcode = access.inst.Opcode();
    const auto bits = NarrowImageAtomicBits(access.image);
    const auto u32 = TypeU32(state);
    if (!state.requirements.narrowImageAtomicLocks) ctx.Fail(access.inst, "is an 8- or 16-bit image atomic in a program prepared without its texel locks");
    if (RdnaImageDimensionInfoFor(access.image.dimension).multisampled != 0u || access.image.table != NoTable) ctx.Fail(access.inst, "is an 8- or 16-bit atomic on a multisampled image or an image table entry, which is not implemented");
    const auto mask = ConstantU32(state, (1u << bits) - 1u);
    const auto coord = CoordU32(ctx, access);
    const auto data = Binary(state, spv::OpBitwiseAnd, u32, ctx.Arg(access.inst, 2), mask);
    const auto comparator = opcode == IrOpcode::ImageAtomicCmpSwap32 ? Binary(state, spv::OpBitwiseAnd, u32, ctx.Arg(access.inst, 3), mask) : 0u;
    const auto lock = EmitAtomicLockPointer(state, ImageTexelLockIndex(state, coord, RdnaImageDimensionInfoFor(access.image.dimension).coordinateComponents));
    return LockedDeviceUpdate(state, lock, u32, ConstantU32(state, 0u), [&]() {
        const auto image = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, ImageType(state, access.image), image, StorageImageDescriptorPointer(state, access.mem.resource));
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageRead, TypeU32Vector(state, 4), texel, image, coord);
        const auto component = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, component, texel, 0u);
        const auto old = Binary(state, spv::OpBitwiseAnd, u32, component, mask);
        auto next = NarrowImageAtomicNext(state, opcode, old, data, comparator, bits);
        if (opcode == IrOpcode::ImageAtomicSwap32) {
            const auto held = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicLoad, u32, held, lock, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
            next = Binary(state, spv::OpBitwiseOr, u32, next, Binary(state, spv::OpBitwiseAnd, u32, old, Binary(state, spv::OpISub, u32, held, ConstantU32(state, 1u))));
        }
        const auto zero = ConstantU32(state, 0u);
        const auto stored = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), stored, next, zero, zero, zero);
        state.module.AddFunction(spv::OpImageWrite, image, coord, stored);
        return old;
    });
}

void EmitAtomicOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto opcode = access.inst.Opcode();
    auto condition = ctx.Arg(access.inst, access.inst.ArgumentCount() - 1u);
    const bool layeredAddress = access.mem.imageDimension == RdnaImageDimension::Dim1DArray || access.mem.imageDimension == RdnaImageDimension::Dim2DArray;
    if (layeredAddress && !GcnGuestShaders() && !access.image.layerRows && (access.image.dimension == RdnaImageDimension::Dim2D || access.image.dimension == RdnaImageDimension::Dim1D)) {
        const auto layer = AddressU32(ctx, access, AddressDimension(access).coordinateComponents - 1u);
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Binary(state, spv::OpIEqual, TypeBool(state), layer, ConstantU32(state, 0u)));
    }
    condition = CubeFaceInRange(ctx, access, condition);
    const bool wide = IsImageAtomic64Opcode(opcode);
    const auto resultType = wide ? TypeU64(state) : TypeU32(state);
    auto skipped = wide ? ConstantU64(state, 0u) : ConstantU32(state, 0u);
    if (access.image.table == NoTable) {
        const auto ignored = ImageAtomicsIgnored(state, access.mem.resource);
        condition = Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, Unary(state, spv::OpLogicalNot, TypeBool(state), ignored));
        auto selector = ignored;
        if (wide) {
            selector = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, TypeBoolVector(state, 2u), selector, ignored, ignored);
        }
        skipped = Select(state, resultType, selector, ctx.Arg(access.inst, 2), skipped);
    }
    if (NarrowImageAtomicBits(access.image) != 0u) {
        ctx.Define(access.inst, EmitValueOrDefaultIfCondition(state, condition, resultType, skipped, [&]() { return LockedNarrowImageAtomic(ctx, access); }));
        return;
    }
    if (IsImageAtomic64Opcode(opcode) && state.requirements.imageAtomicLocks) {
        ctx.Define(access.inst, EmitValueOrDefaultIfCondition(state, condition, resultType, skipped, [&]() { return LockedImageAtomic64(ctx, access); }));
        return;
    }
    if (IsImageAtomic64Opcode(opcode)) {
        ctx.Define(access.inst, EmitValueOrDefaultIfCondition(state, condition, resultType, skipped, [&]() {
            const auto scalar = TypeScalarU64(state);
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpImageTexelPointer, TypePointer(state, spv::StorageClassImage, scalar), pointer, StorageImageDescriptorPointer(state, access.mem.resource), CoordU32(ctx, access), ConstantU32(state, 0));
            const auto value = Unary(state, spv::OpBitcast, scalar, ctx.Arg(access.inst, 2));
            if (opcode == IrOpcode::ImageAtomicInc64 || opcode == IrOpcode::ImageAtomicDec64) {
                const auto updated = AtomicUpdateTyped(state, pointer, ResourceKind::Image, scalar, [&](std::uint32_t current) { return ImageAtomicNextScalar64(state, opcode, current, value, 0u); });
                return Unary(state, spv::OpBitcast, TypeU64(state), updated);
            }
            const auto old = state.module.AllocateId();
            EmitImageAtomicOrdering(state);
            if (opcode == IrOpcode::ImageAtomicCmpSwap64) {
                const auto comparator = Unary(state, spv::OpBitcast, scalar, ctx.Arg(access.inst, 3));
                state.module.AddFunction(spv::OpAtomicCompareExchange, scalar, old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, spv::MemorySemanticsMaskNone), value, comparator);
            } else {
                state.module.AddFunction(ImageAtomicOpcode(opcode), scalar, old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), value);
            }
            EmitDeviceAtomicMemoryBarrier(state);
            return Unary(state, spv::OpBitcast, TypeU64(state), old);
        }));
        return;
    }
    const auto value = ctx.Arg(access.inst, 2);
    ctx.Define(access.inst, EmitValueOrDefaultIfCondition(state, condition, resultType, skipped, [&]() {
        const auto pointer = state.module.AllocateId();
        const auto pointerType = TypePointer(state, spv::StorageClassImage, TypeU32(state));
        state.module.AddFunction(spv::OpImageTexelPointer, pointerType, pointer, StorageImageDescriptorPointer(state, access.mem.resource), CoordU32(ctx, access), ImageSampleIndex(ctx, access));
        if (opcode == IrOpcode::ImageAtomicInc32 || opcode == IrOpcode::ImageAtomicDec32) {
            return AtomicUpdate(state, pointer, ResourceKind::Image, [&](std::uint32_t current) {
                return opcode == IrOpcode::ImageAtomicInc32 ? AtomicIncrement(state, current, value) : AtomicDecrement(state, current, value);
            });
        }
        if (opcode == IrOpcode::ImageAtomicFMin32 || opcode == IrOpcode::ImageAtomicFMax32) {
            return AtomicUpdate(state, pointer, ResourceKind::Image, [&](std::uint32_t current) {
                return AtomicFloatMinMax(state, current, value, opcode == IrOpcode::ImageAtomicFMax32, access.mem.flushDenormals);
            });
        }
        if (opcode == IrOpcode::ImageAtomicFCmpSwap32) {
            const auto comparator = ctx.Arg(access.inst, 3);
            return AtomicUpdate(state, pointer, ResourceKind::Image, [&](std::uint32_t current) {
                return AtomicFloatCompareSwap(state, current, value, comparator, access.mem.flushDenormals);
            });
        }
        EmitImageAtomicOrdering(state);
        const auto old = state.module.AllocateId();
        if (opcode == IrOpcode::ImageAtomicCmpSwap32) {
            state.module.AddFunction(spv::OpAtomicCompareExchange, TypeU32(state), old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, spv::MemorySemanticsMaskNone), value, ctx.Arg(access.inst, 3));
        } else {
            state.module.AddFunction(ImageAtomicOpcode(opcode), TypeU32(state), old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), value);
        }
        EmitDeviceAtomicMemoryBarrier(state);
        return old;
    }));
}

std::uint32_t PointSampleExtractF32(SpirvValueEmitContext& ctx, const SampleSetup& setup, std::uint32_t coord, std::uint32_t component) {
    if (setup.dimensionInfo.coordinateComponents == 1u) return coord;
    const auto value = ctx.state.module.AllocateId();
    ctx.state.module.AddFunction(spv::OpCompositeExtract, TypeF32(ctx.state), value, coord, component);
    return value;
}

std::uint32_t PointSampleComposeF32(SpirvValueEmitContext& ctx, const std::array<std::uint32_t, 3>& values, std::uint32_t components) {
    auto& state = ctx.state;
    if (components == 1u) return values[0];
    const auto result = state.module.AllocateId();
    if (components == 2u) state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 2), result, values[0], values[1]);
    else state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 3), result, values[0], values[1], values[2]);
    return result;
}

std::uint32_t PointSampleSpatialCoord(SpirvValueEmitContext& ctx, const SampleSetup& setup, std::uint32_t coord) {
    const auto spatial = setup.dimensionInfo.spatialComponents;
    if (setup.dimensionInfo.coordinateComponents == spatial) return coord;
    std::array<std::uint32_t, 3> values{};
    for (std::uint32_t component = 0; component < spatial; ++component) values[component] = PointSampleExtractF32(ctx, setup, coord, component);
    return PointSampleComposeF32(ctx, values, spatial);
}

std::array<std::uint32_t, 3> PointSampleExtents(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t image, std::uint32_t level) {
    auto& state = ctx.state;
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto u32 = TypeU32(state);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, access.image.dimension), size, image, level);
    std::array<std::uint32_t, 3> extents{};
    const auto spatial = setup.dimensionInfo.spatialComponents;
    if (setup.dimensionInfo.coordinateComponents == 1u) {
        extents[0] = size;
        return extents;
    }
    for (std::uint32_t component = 0; component < spatial; ++component) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, value, size, component);
        extents[component] = value;
    }
    return extents;
}

std::uint32_t PointSampleGlslFMax(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, TypeF32(state), value, GlslStd450(state), GLSLstd450FMax, lhs, rhs);
    return value;
}

bool EmulatesSample(const ImageEmitAccess& access) {
    return HasFlag(access.mem, RdnaImageSampleFlagCompare) ? (access.image.emulatedCompare & EmulatedCompare::Enabled) != 0u : IsConvertedSampleTextureFormat(access.image.conversionFormat);
}

std::uint32_t PointSampleLevelU32(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t image, std::uint32_t pointState, std::uint32_t coord) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    const auto u32 = TypeU32(state);
    const auto f32 = TypeF32(state);
    const bool levelZero = HasFlag(mem, RdnaImageSampleFlagLevelZero);
    const bool explicitLod = HasFlag(mem, RdnaImageSampleFlagLod);
    const bool derivative = HasFlag(mem, RdnaImageSampleFlagDerivative);
    const bool implicit = !levelZero && !explicitLod && !derivative && !SampleExplicitLod(state.program, mem) && !EmulatesSample(access);
    if (!levelZero && !explicitLod && !derivative && !implicit) return ConstantU32(state, 0u);
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto levels = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQueryLevels, u32, levels, image);
    const auto lastLevel = Binary(state, spv::OpISub, u32, levels, ConstantU32(state, 1u));
    const auto lastLevelF32 = Unary(state, spv::OpConvertUToF, f32, lastLevel);
    const auto mask = ConstantU32(state, PipelineSpecialization::PointRoundCoordLodMask);
    const auto minRaw = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordMinLodShift)), mask);
    const auto maxRaw = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordMaxLodShift)), mask);
    const auto units = ConstantF32Value(state, 1.0f / 256.0f);
    const auto minLod = Binary(state, spv::OpFMul, f32, Unary(state, spv::OpConvertUToF, f32, minRaw), units);
    const auto maxLod = Binary(state, spv::OpFMul, f32, Unary(state, spv::OpConvertUToF, f32, maxRaw), units);
    if (implicit) {
        const auto sampled = MakeSampledImage(state, mem.resource, mem.sampler);
        const auto lod = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQueryLod, TypeF32Vector(state, 2), lod, sampled, PointSampleSpatialCoord(ctx, setup, coord));
        auto selected = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, f32, selected, lod, 0u);
        selected = FloatClamp(state, selected, minLod, maxLod);
        if (setup.layout.clamp != NoImageComponent) selected = PointSampleGlslFMax(state, selected, AddressF32(ctx, access, setup.layout.clamp));
        if (access.image.table == NoTable && !state.registrationModules) {
            const auto imageMin = Unary(state, spv::OpBitcast, f32, state.module.SpecializationConstant(u32, PipelineSpecialization::MinLodBase + mem.resource, 0u));
            selected = PointSampleGlslFMax(state, selected, imageMin);
        }
        const auto nearest = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, f32, nearest, GlslStd450(state), GLSLstd450Floor, Binary(state, spv::OpFAdd, f32, selected, ConstantF32Value(state, 0.5f)));
        const auto clamped = FloatClamp(state, nearest, ZeroF32(state), lastLevelF32);
        return Unary(state, spv::OpConvertFToU, u32, clamped);
    }
    std::uint32_t lambda = 0u;
    if (explicitLod) {
        lambda = AddressF32(ctx, access, setup.layout.lod);
        if (setup.layout.bias != NoImageComponent) lambda = Binary(state, spv::OpFAdd, f32, lambda, AddressF32(ctx, access, setup.layout.bias));
        if (AppliesLodBiasInShader(state.program.Info().samplers.at(mem.sampler))) {
            const auto guestBias = Unary(state, spv::OpBitcast, f32, state.module.SpecializationConstant(u32, PipelineSpecialization::SamplerLodBiasBase + mem.sampler, 0u));
            lambda = Binary(state, spv::OpFAdd, f32, lambda, guestBias);
        }
    } else {
        lambda = ZeroF32(state);
    }
    auto clamped = FloatClamp(state, lambda, minLod, maxLod);
    if (setup.layout.clamp != NoImageComponent) clamped = PointSampleGlslFMax(state, clamped, AddressF32(ctx, access, setup.layout.clamp));
    if (access.image.table == NoTable && !state.registrationModules) {
        const auto imageMin = Unary(state, spv::OpBitcast, f32, state.module.SpecializationConstant(u32, PipelineSpecialization::MinLodBase + mem.resource, 0u));
        clamped = PointSampleGlslFMax(state, clamped, imageMin);
    }
    clamped = FloatClamp(state, clamped, ZeroF32(state), lastLevelF32);
    const auto nearest = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, nearest, GlslStd450(state), GLSLstd450Floor, Binary(state, spv::OpFAdd, f32, clamped, ConstantF32Value(state, 0.5f)));
    auto selected = FloatClamp(state, nearest, ZeroF32(state), lastLevelF32);
    return Unary(state, spv::OpConvertFToU, u32, selected);
}

std::uint32_t PointSampleSnapValue(SpirvEmitterState& state, std::uint32_t value, std::uint32_t extent) {
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto scaled = Binary(state, spv::OpFMul, f32, value, Unary(state, spv::OpConvertUToF, f32, extent));
    const auto floored = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, f32, floored, GlslStd450(state), GLSLstd450Floor, scaled);
    const auto fraction = Binary(state, spv::OpFSub, f32, scaled, floored);
    const auto aboveLower = Binary(state, spv::OpFOrdGreaterThanEqual, boolean, fraction, ConstantF32Value(state, 1.0f / 128.0f));
    const auto belowUpper = Binary(state, spv::OpFOrdLessThan, boolean, fraction, ConstantF32Value(state, 127.0f / 128.0f));
    const auto safeFraction = Binary(state, spv::OpLogicalAnd, boolean, aboveLower, belowUpper);
    const auto inRangeLow = Binary(state, spv::OpFOrdGreaterThanEqual, boolean, scaled, ConstantF32Value(state, -16384.0f));
    const auto inRangeHigh = Binary(state, spv::OpFOrdLessThanEqual, boolean, scaled, ConstantF32Value(state, 16384.0f));
    const auto reliable = Binary(state, spv::OpLogicalAnd, boolean, inRangeLow, inRangeHigh);
    const auto fast = Binary(state, spv::OpLogicalAnd, boolean, safeFraction, reliable);
    return EmitValueIfElse(state, fast, f32, [&] {
        return value;
    }, [&] {
        state.module.EmitCapability(spv::CapabilityInt64);
        const auto u32 = TypeU32(state);
        const auto i32 = TypeI32(state);
        const auto u64 = TypeScalarU64(state);
        const auto i64 = state.module.Type(spv::OpTypeInt, 64u, 1u);
        const auto c64 = [&](std::uint64_t bits) { return state.module.Constant(spv::OpConstant, u64, static_cast<std::uint32_t>(bits), static_cast<std::uint32_t>(bits >> 32u)); };
        const auto bits = Unary(state, spv::OpBitcast, u32, value);
        const auto sign = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, bits, ConstantU32(state, 31u)), ConstantU32(state, 1u));
        const auto exponent = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, bits, ConstantU32(state, 23u)), ConstantU32(state, 0xffu));
        const auto mantissa = Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffu));
        const auto isSubnormal = Binary(state, spv::OpIEqual, boolean, exponent, ConstantU32(state, 0u));
        const auto isNonFinite = Binary(state, spv::OpIEqual, boolean, exponent, ConstantU32(state, 0xffu));
        const auto significand = Select(state, u32, isSubnormal, mantissa, Binary(state, spv::OpBitwiseOr, u32, mantissa, ConstantU32(state, 0x800000u)));
        const auto exponentSigned = Unary(state, spv::OpBitcast, i32, exponent);
        const auto kValue = Select(state, i32, isSubnormal, ConstantI32(state, -141), Binary(state, spv::OpISub, i32, exponentSigned, ConstantI32(state, 142)));
        const auto product = Binary(state, spv::OpIMul, u64, Unary(state, spv::OpUConvert, u64, significand), Unary(state, spv::OpUConvert, u64, extent));
        const auto kNonNegative = Binary(state, spv::OpSGreaterThanEqual, boolean, kValue, ConstantI32(state, 0));
        const auto kBits = Unary(state, spv::OpBitcast, u32, kValue);
        const auto kShift = Select(state, u32, Binary(state, spv::OpUGreaterThan, boolean, kBits, ConstantU32(state, 63u)), ConstantU32(state, 63u), kBits);
        const auto maxIndex = c64(0x7fffffffffffffffull);
        const auto shifted = Binary(state, spv::OpShiftLeftLogical, u64, product, kShift);
        const auto limit = Binary(state, spv::OpShiftRightLogical, u64, maxIndex, kShift);
        const auto positiveOverflow = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpSGreaterThan, boolean, kValue, ConstantI32(state, 63)), Binary(state, spv::OpUGreaterThan, boolean, product, limit));
        const auto roundedPositive = Select(state, u64, positiveOverflow, maxIndex, shifted);
        const auto sSigned = Binary(state, spv::OpISub, i32, ConstantI32(state, 0), kValue);
        const auto sBits = Unary(state, spv::OpBitcast, u32, sSigned);
        const auto tooFar = Binary(state, spv::OpUGreaterThanEqual, boolean, sBits, ConstantU32(state, 64u));
        const auto sShift = Select(state, u32, Binary(state, spv::OpUGreaterThan, boolean, sBits, ConstantU32(state, 63u)), ConstantU32(state, 63u), sBits);
        const auto quotient = Binary(state, spv::OpShiftRightLogical, u64, product, sShift);
        const auto bit = Binary(state, spv::OpISub, u32, sBits, ConstantU32(state, 1u));
        const auto bitShift = Select(state, u32, Binary(state, spv::OpUGreaterThan, boolean, bit, ConstantU32(state, 63u)), ConstantU32(state, 63u), bit);
        const auto one = c64(1u);
        const auto guard = Binary(state, spv::OpBitwiseAnd, u64, Binary(state, spv::OpShiftRightLogical, u64, product, bitShift), one);
        const auto stickyMask = Binary(state, spv::OpISub, u64, Binary(state, spv::OpShiftLeftLogical, u64, one, bitShift), one);
        const auto sticky = Binary(state, spv::OpBitwiseAnd, u64, product, stickyMask);
        const auto guardSet = Binary(state, spv::OpINotEqual, boolean, guard, c64(0u));
        const auto stickySet = Binary(state, spv::OpINotEqual, boolean, sticky, c64(0u));
        const auto odd = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u64, quotient, one), c64(0u));
        const auto increment = Binary(state, spv::OpLogicalAnd, boolean, guardSet, Binary(state, spv::OpLogicalOr, boolean, stickySet, odd));
        const auto roundedUp = Select(state, u64, increment, Binary(state, spv::OpIAdd, u64, quotient, one), quotient);
        const auto roundedNegative = Select(state, u64, tooFar, c64(0u), roundedUp);
        const auto magnitude = Select(state, u64, kNonNegative, roundedPositive, roundedNegative);
        const auto signedMagnitude = Unary(state, spv::OpBitcast, i64, magnitude);
        const auto negative = Binary(state, spv::OpINotEqual, boolean, sign, ConstantU32(state, 0u));
        const auto signedValue = Select(state, i64, negative, Unary(state, spv::OpSNegate, i64, signedMagnitude), signedMagnitude);
        const auto index = Binary(state, spv::OpShiftRightArithmetic, i64, signedValue, ConstantU32(state, 8u));
        const auto coordinate = Unary(state, spv::OpConvertSToF, f32, index);
        const auto centre = Binary(state, spv::OpFAdd, f32, coordinate, ConstantF32Value(state, 0.5f));
        const auto snapped = Binary(state, spv::OpFDiv, f32, centre, Unary(state, spv::OpConvertUToF, f32, extent));
        return Select(state, f32, isNonFinite, value, snapped);
    });
}

std::uint32_t PointSampleSnapFunction(SpirvEmitterState& state) {
    if (state.pointSampleSnapFunction != 0u) return state.pointSampleSnapFunction;
    const auto f32 = TypeF32(state);
    const auto u32 = TypeU32(state);
    const auto id = state.module.AllocateId();
    struct Restore {
        SpirvEmitterState& state;
        std::uint32_t label;
        ~Restore() {
            state.module.EndHelperFunction();
            state.currentLabel = label;
        }
    };
    state.module.BeginHelperFunction();
    const Restore restore{state, state.currentLabel};
    state.module.AddName(id, "point_sample_snap");
    state.module.AddFunction(spv::OpFunction, f32, id, spv::FunctionControlMaskNone, state.module.Type(spv::OpTypeFunction, f32, f32, u32));
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, f32, value);
    const auto extent = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u32, extent);
    EmitLabel(state, state.module.AllocateId());
    state.module.AddFunction(spv::OpReturnValue, PointSampleSnapValue(state, value, extent));
    state.module.AddFunction(spv::OpFunctionEnd);
    state.pointSampleSnapFunction = id;
    return id;
}

std::uint32_t PointSampleSnapComponent(SpirvEmitterState& state, std::uint32_t value, std::uint32_t extent) {
    if (state.module.InHelperFunction() && state.pointSampleSnapFunction == 0u) return PointSampleSnapValue(state, value, extent);
    const auto function = PointSampleSnapFunction(state);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, TypeF32(state), result, function, value, extent);
    return result;
}

std::uint32_t PointSampleCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, std::uint32_t pointState, std::uint32_t unnormalized) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto spatial = setup.dimensionInfo.spatialComponents;
    const auto components = setup.dimensionInfo.coordinateComponents;
    const auto type = spatial == 1u ? u32 : TypeU32Composite(state, spatial);
    const auto compose = [&](const std::array<std::uint32_t, 3>& values) {
        if (spatial == 1u) return values[0];
        const auto vector = state.module.AllocateId();
        if (spatial == 2u) state.module.AddFunction(spv::OpCompositeConstruct, type, vector, values[0], values[1]);
        else state.module.AddFunction(spv::OpCompositeConstruct, type, vector, values[0], values[1], values[2]);
        return vector;
    };
    const auto extents = EmitValueIfElse(state, unnormalized, type, [&] {
        const auto one = ConstantU32(state, 1u);
        return compose({one, one, one});
    }, [&] {
        const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
        const auto level = PointSampleLevelU32(ctx, access, setup, image, pointState, setup.coord);
        return compose(PointSampleExtents(ctx, access, setup, image, level));
    });
    std::array<std::uint32_t, 3> values{};
    for (std::uint32_t component = 0; component < components; ++component) {
        values[component] = PointSampleExtractF32(ctx, setup, setup.coord, component);
        if (component >= spatial) continue;
        auto extent = extents;
        if (spatial != 1u) {
            extent = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, extent, extents, component);
        }
        values[component] = PointSampleSnapComponent(state, values[component], extent);
    }
    return PointSampleComposeF32(ctx, values, components);
}

std::uint32_t PointRoundSampleCoord(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto pointState = state.module.SpecializationConstant(u32, PipelineSpecialization::PointRoundCoordBase + access.mem.sampler, 0u);
    auto snap = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordSnap)), ConstantU32(state, 0u));
    const bool implicit = !HasFlag(access.mem, RdnaImageSampleFlagLevelZero) && !HasFlag(access.mem, RdnaImageSampleFlagLod) && !HasFlag(access.mem, RdnaImageSampleFlagDerivative) && !SampleExplicitLod(state.program, access.mem) && !EmulatesSample(access);
    const bool derivative = HasFlag(access.mem, RdnaImageSampleFlagDerivative);
    const bool requireFixed = derivative || (implicit && setup.layout.bias != NoImageComponent);
    if (requireFixed || implicit) {
        const auto fixed = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordFixedLevel)), ConstantU32(state, 0u));
        if (requireFixed) {
            snap = Binary(state, spv::OpLogicalAnd, boolean, snap, fixed);
        } else {
            const auto biasClear = Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordGuestBiasBeyond)), ConstantU32(state, 0u));
            snap = Binary(state, spv::OpLogicalAnd, boolean, snap, Binary(state, spv::OpLogicalOr, boolean, biasClear, fixed));
        }
    }
    const auto components = setup.dimensionInfo.coordinateComponents;
    const auto type = components == 1u ? TypeF32(state) : TypeF32Vector(state, components);
    return EmitValueIfElse(state, snap, type, [&] {
        const auto unnormalized = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordUnnormalized)), ConstantU32(state, 0u));
        return PointSampleCoord(ctx, access, setup, pointState, unnormalized);
    }, [&] {
        return setup.coord;
    });
}

SampleSetup MakeSampleSetup(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    const auto& dimensionInfo = RdnaImageDimensionInfoFor(access.image.dimension);
    auto layout = Layout(access.mem);
    if (access.image.cube) layout.offset = NoImageComponent;
    const bool dref = HasFlag(access.mem, RdnaImageSampleFlagCompare);
    if (dref && access.image.conversionFormat != IrBufferFormat::Invalid) {
        ctx.Fail(access.inst, "uses depth comparison with a packed integer image");
    }
    const bool filtered = !dref && (access.inst.Opcode() == IrOpcode::ImageSampleRaw || access.inst.Opcode() == IrOpcode::ImageGatherRaw);
    if (!filtered && ImageConversionFormat(access.image).type == SpirvFormatComponentType::Unorm) {
        ctx.Fail(access.inst, "samples or gathers a converted unorm image, which needs filtering in the shader and is not implemented");
    }
    if (ImageConversionFormat(access.image).type == SpirvFormatComponentType::Float && !(filtered && IsConvertedSampleTextureFormat(access.image.conversionFormat))) {
        ctx.Fail(access.inst, "samples or gathers a converted float image, which needs filtering in the shader and is not implemented");
    }
    auto coord = CoordF32(ctx, access, layout.coord, dimensionInfo.coordinateComponents, AddressDimension(access).coordinateComponents);
    if (access.image.layerRows) {
        if (dref || access.inst.Opcode() != IrOpcode::ImageSampleRaw || (access.mem.imageSampleFlags != RdnaImageSampleFlagLevelZero && access.mem.imageSampleFlags != RdnaImageSampleFlagLod)) ctx.Fail(access.inst, "reads a 1D array laid out as rows of a 2D image other than by image_sample_lz or image_sample_l");
        coord = LayerRowsCoord(ctx, access, coord);
    }
    SampleSetup setup{dimensionInfo, layout, access.image.numericClass, dref, coord, coord};
    const auto& sampler = ctx.state.program.Info().samplers.at(access.mem.sampler);
    const bool pointRoundSampled = sampler.table == NoTable && (sampler.uses & (SamplerUseExplicitLod | SamplerUseImplicitLod | SamplerUseGradient | SamplerUseCompare)) != 0u;
    if (!GcnGuestShaders() && !access.image.cube && !access.image.layerRows && dimensionInfo.multisampled == 0u && access.inst.Opcode() != IrOpcode::ImageGatherRaw && !(dref && access.image.dimension == RdnaImageDimension::Dim3D) && pointRoundSampled) setup.coord = PointRoundSampleCoord(ctx, access, setup);
    return setup;
}

void EmitPackedHorizontalGatherOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    const auto dimension = access.image.dimension;
    const bool rows = dimension == RdnaImageDimension::Dim2D || dimension == RdnaImageDimension::Dim2DArray || dimension == RdnaImageDimension::Dim3D;
    const bool layered = dimension == RdnaImageDimension::Dim1DArray || dimension == RdnaImageDimension::Dim2DArray;
    if (!rows && !layered && dimension != RdnaImageDimension::Dim1D) {
        ctx.Fail(access.inst, "is a packed horizontal gather of an image dimension whose row and slice rules are not measured");
    }
    if (access.image.layerRows) {
        ctx.Fail(access.inst, "is a packed horizontal gather of a 1D array laid out as rows of a 2D image, which is not implemented");
    }
    if (Layout(mem).clamp != NoImageComponent || HasFlag(mem, RdnaImageSampleFlagCompare)) {
        ctx.Fail(access.inst, "is a packed horizontal gather with depth comparison or an LOD clamp, which is not implemented");
    }
    if (AddressDimension(access).coordinateComponents < RdnaImageDimensionInfoFor(dimension).coordinateComponents) {
        ctx.Fail(access.inst, "has an image address with too few coordinate components");
    }
    const auto info = PackedTexelFormat(ctx, access);
    std::uint32_t texelBits = 0;
    for (std::uint32_t component = 0; component < info.componentCount; component++) {
        texelBits += info.componentBits[component];
    }
    const std::uint32_t elements = HasFlag(mem, RdnaImageSampleFlagGatherEight) ? 8u : 4u;
    const bool fits = texelBits * elements <= 128u;
    if (elements == 8u && fits && dimension != RdnaImageDimension::Dim2D) {
        ctx.Fail(access.inst, "is a packed eight-texel gather of an image that is not 2D, which is not measured");
    }
    std::uint32_t streamWords[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
    if (fits) {
        const auto components = RdnaImageDimensionInfoFor(dimension).coordinateComponents;
        const auto i32 = TypeI32(state);
        const auto u32 = TypeU32(state);
        const auto boolean = TypeBool(state);
        state.module.EmitCapability(spv::CapabilityImageQuery);
        const auto image = LoadSampledImageDescriptor(state, mem.resource);
        const auto size = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQuerySizeLod, components == 1u ? u32 : TypeU32Vector(state, components), size, image, ConstantU32(state, 0));
        const auto extent = [&](std::uint32_t axis) {
            auto queried = size;
            if (components != 1u) {
                queried = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, u32, queried, size, axis);
            }
            const auto length = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, u32, length, GlslStd450(state), GLSLstd450UMax, queried, ConstantU32(state, 1u));
            return length;
        };
        const auto clampModes = state.program.Info().samplers.at(mem.sampler).table != NoTable ? ConstantU32(state, PipelineSpecialization::PackedGatherClampToEdge) : state.module.SpecializationConstant(u32, PipelineSpecialization::PackedGatherClampBase + mem.sampler, PipelineSpecialization::PackedGatherClampToEdge);
        const auto clampMode = [&](std::uint32_t axis) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, clampModes, ConstantU32(state, axis * 3u)), 7u); };
        const auto is = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
        const auto either = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalOr, boolean, lhs, rhs); };
        const auto beyond = [&](std::uint32_t value, std::uint32_t length) {
            return either(Binary(state, spv::OpSLessThan, boolean, value, ConstantI32(state, 0)), Binary(state, spv::OpSGreaterThanEqual, boolean, value, length));
        };
        const auto clampInto = [&](std::uint32_t value, std::uint32_t length) {
            const auto clamped = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, i32, clamped, GlslStd450(state), GLSLstd450SClamp, value, ConstantI32(state, 0), Binary(state, spv::OpISub, i32, length, ConstantI32(state, 1)));
            return clamped;
        };
        const auto texelFloor = [&](std::uint32_t address, std::uint32_t length, std::uint32_t mode, bool centre) {
            auto snapped = SnapGatherCoordinate(state, AddressF32(ctx, access, address), length, mode);
            if (centre) snapped = Binary(state, spv::OpISub, i32, snapped, ConstantI32(state, 128));
            return Binary(state, spv::OpShiftRightArithmetic, i32, snapped, ConstantI32(state, 8));
        };
        const auto edge = ConstantU32(state, 2u);
        const auto queriedWidth = extent(0u);
        const auto width = Unary(state, spv::OpBitcast, i32, queriedWidth);
        const auto borderX = is(clampMode(0u), 6u);
        const auto anchor = texelFloor(0u, queriedWidth, edge, true);
        auto outside = ConstantBool(state, false);
        std::uint32_t row = 0;
        if (rows) {
            const auto queriedHeight = extent(1u);
            const auto height = Unary(state, spv::OpBitcast, i32, queriedHeight);
            const auto unclamped = texelFloor(1u, queriedHeight, edge, false);
            outside = Binary(state, spv::OpLogicalAnd, boolean, is(clampMode(1u), 6u), beyond(unclamped, height));
            row = clampInto(unclamped, height);
        }
        std::uint32_t slice = 0;
        if (dimension == RdnaImageDimension::Dim3D) {
            const auto queriedDepth = extent(2u);
            const auto depth = Unary(state, spv::OpBitcast, i32, queriedDepth);
            const auto mode = clampMode(2u);
            const auto unclamped = texelFloor(2u, queriedDepth, mode, false);
            const auto once = Binary(state, spv::OpBitwiseOr, u32, EmitAndConstant(state, mode, 1u), edge);
            const auto pastEdge = Binary(state, spv::OpUGreaterThanEqual, boolean, mode, edge);
            slice = GatherAddress(state, Select(state, u32, pastEdge, once, mode), unclamped, depth);
            const auto mirrored = Select(state, i32, Binary(state, spv::OpSLessThan, boolean, unclamped, ConstantI32(state, 0)), Binary(state, spv::OpISub, i32, ConstantI32(state, -1), unclamped), unclamped);
            const auto source = Select(state, i32, is(mode, 7u), mirrored, unclamped);
            outside = either(outside, Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpUGreaterThanEqual, boolean, mode, ConstantU32(state, 6u)), beyond(source, depth)));
        } else if (layered) {
            const auto axis = components - 1u;
            const auto rounded = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, TypeF32(state), rounded, GlslStd450(state), GLSLstd450RoundEven, AddressF32(ctx, access, axis));
            const auto bounded = FloatClamp(state, rounded, ConstantF32(state, 0u), ConstantF32(state, 0x46000000u));
            slice = clampInto(Unary(state, spv::OpConvertFToS, i32, bounded), Unary(state, spv::OpBitcast, i32, extent(axis)));
        }
        for (std::uint32_t element = 0; element < elements; element++) {
            const auto unclamped = Binary(state, spv::OpIAdd, i32, anchor, ConstantI32(state, static_cast<std::int32_t>(element) - static_cast<std::int32_t>(elements / 2u - 1u)));
            const auto column = clampInto(unclamped, width);
            const auto border = either(outside, Binary(state, spv::OpLogicalAnd, boolean, borderX, beyond(unclamped, width)));
            std::uint32_t coord = column;
            if (components == 2u) {
                coord = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 2), coord, column, rows ? row : slice);
            } else if (components == 3u) {
                coord = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 3), coord, column, row, slice);
            }
            const auto color = state.module.AllocateId();
            state.module.AddFunction(spv::OpImageFetch, ImageVectorType(state, access.image.numericClass, 4), color, image, coord, spv::ImageOperandsLodMask, ConstantI32(state, 0));
            const auto packed = PackedImageTexel(ctx, access, color);
            const auto texel = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, texel, packed, 0u);
            const auto bits = Select(state, u32, border, ConstantU32(state, 0u), texel);
            const auto position = element * texelBits;
            const auto word = position / 32u;
            const auto shift = position % 32u;
            streamWords[word] = Binary(state, spv::OpBitwiseOr, TypeU32(state), streamWords[word], shift == 0u ? bits : Binary(state, spv::OpShiftLeftLogical, TypeU32(state), bits, ConstantU32(state, shift)));
            if (shift != 0u && shift + texelBits > 32u) {
                streamWords[word + 1u] = Binary(state, spv::OpBitwiseOr, TypeU32(state), streamWords[word + 1u], Binary(state, spv::OpShiftRightLogical, TypeU32(state), bits, ConstantU32(state, 32u - shift)));
            }
        }
    }
    std::uint32_t selected[4] = {ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0), ConstantU32(state, 0)};
    std::uint32_t next = 0;
    for (std::uint32_t bit = 0; bit < 4u; bit++) {
        if (((mem.dmask >> bit) & 1u) == 0u) {
            continue;
        }
        if (fits) {
            selected[next] = streamWords[bit];
        }
        next++;
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), result, selected[0], selected[1], selected[2], selected[3]);
    ctx.Define(access.inst, result);
}

void EmitColorCompare(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, bool gather) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    std::array<std::uint32_t, 4> channels{};
    for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
        const auto selector = RuntimeImageSwizzle(state, access.mem.resource, channel);
        channels[channel] = Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, 1u)), ConstantU32(state, 1u), ConstantU32(state, 0u));
    }
    if (gather) channels.fill(channels.at(ImageGatherComponent(EffectiveDmask(access.mem))));
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4), value, channels[0], channels[1], channels[2], channels[3]);
    ctx.Define(access.inst, ResultVector(ctx, access, value, IrTextureNumericClass::Uint, false, gather));
}

void EmitConvertedSample(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, bool gather);

void EmitGatherOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    const auto dimension = access.image.dimension;
    if (setup.layout.clamp != NoImageComponent) {
        ctx.Fail(access.inst, "is a gather with an LOD clamp, which is not implemented");
    }
    if (!setup.dref && IsConvertedSampleTextureFormat(access.image.conversionFormat)) {
        if (HasFlag(mem, RdnaImageSampleFlagGatherHorizontal)) ctx.Fail(access.inst, "is a horizontal gather of a converted image, which is not implemented");
        EmitConvertedSample(ctx, access, setup, true);
        return;
    }
    if (dimension == RdnaImageDimension::Dim1D || dimension == RdnaImageDimension::Dim1DArray || access.image.remappedDepth1D) {
        if (setup.dref || !HasFlag(mem, RdnaImageSampleFlagLevelZero) || HasFlag(mem, RdnaImageSampleFlagGatherHorizontal) || access.image.remappedDepth1D) {
            ctx.Fail(access.inst, "has an unsupported 1D gather variant");
        }
        const auto sample = EmitOneDimensionalGatherLz(ctx, access, setup);
        ctx.Define(access.inst, ResultVector(ctx, access, UnpackImageGather(ctx, access, sample), setup.numericClass, false, true));
        return;
    }
    if (dimension == RdnaImageDimension::Dim3D) {
        if (!HasFlag(mem, RdnaImageSampleFlagLevelZero) || HasFlag(mem, RdnaImageSampleFlagGatherHorizontal)) {
            ctx.Fail(access.inst, "has an unsupported 3D gather variant");
        }
        const auto sample = EmitVolumeGatherLz(ctx, access, setup);
        ctx.Define(access.inst, setup.dref ? VolumeComparisonResult(ctx, access, sample, true) : ResultVector(ctx, access, UnpackImageGather(ctx, access, sample), setup.numericClass, false, true));
        return;
    }
    const auto sampled = MakeSampledImage(state, mem.resource, mem.sampler);
    const auto sample = state.module.AllocateId();
    std::vector<std::uint32_t> words;
    if (setup.dref) {
        const auto drefValue = CompareReferenceF32(ctx, access, DrefValueF32(ctx, access, setup.layout));
        words = {spv::OpImageDrefGather, TypeF32Vector(state, 4), sample, sampled, setup.coord, drefValue};
    } else {
        words = {spv::OpImageGather, ImageVectorType(state, setup.numericClass, 4), sample, sampled, setup.coord, ConstantU32(state, GatheredViewComponent(access))};
    }
    if (HasFlag(mem, RdnaImageSampleFlagGatherHorizontal)) {
        words.push_back(spv::ImageOperandsConstOffsetsMask);
        words.push_back(HorizontalOffsets(ctx, access));
    } else if (setup.layout.offset != NoImageComponent) {
        auto offset = PackedOffset(ctx, access, setup.layout);
        const auto& limits = state.texelOffsetLimits;
        if (limits.minGather > -32 || limits.maxGather < 31) {
            const auto excess = ClampTexelOffset(state, setup.dimensionInfo.spatialComponents, offset, limits.minGather, limits.maxGather);
            words[4] = ShiftedCoord(ctx, access, setup, excess, 0u);
        }
        words.push_back(spv::ImageOperandsOffsetMask);
        words.push_back(offset);
    }
    state.module.AddFunction(words);
    auto resultNumericClass = setup.numericClass;
    if (setup.dref) {
        resultNumericClass = IrTextureNumericClass::Float;
    }
    // Debug aid: APS5_GATHER_CONST=<n> makes every non-depth gather return that integer (or its
    // float value) in all four texels, to separate a wrong gather result from wrong math after it.
    static const char* gatherConstText = std::getenv("APS5_GATHER_CONST");
    auto gathered = sample;
    if (gatherConstText != nullptr && !setup.dref) {
        const auto value = static_cast<std::uint32_t>(std::strtoul(gatherConstText, nullptr, 0));
        const bool integer = resultNumericClass == IrTextureNumericClass::Uint || resultNumericClass == IrTextureNumericClass::Sint;
        const auto component = resultNumericClass == IrTextureNumericClass::Sint ? ConstantI32(state, std::bit_cast<std::int32_t>(value)) : integer ? ConstantU32(state, value) : ConstantF32(state, std::bit_cast<std::uint32_t>(static_cast<float>(value)));
        gathered = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, ImageVectorType(state, resultNumericClass, 4), gathered, component, component, component, component);
    }
    if (HasFlag(mem, RdnaImageSampleFlagLod) && setup.layout.lod != NoImageComponent && (dimension == RdnaImageDimension::Dim2D || dimension == RdnaImageDimension::Dim2DArray) && !access.image.cube && !access.image.remappedDepth1D && !HasFlag(mem, RdnaImageSampleFlagGatherHorizontal) && state.program.Info().images.at(mem.resource).table == NoTable && state.program.Info().samplers.at(mem.sampler).table == NoTable) {
        const auto fetched = EmitTwoDimensionalGatherLod(ctx, access, setup);
        const auto supported = GatherLodSupported(ctx, access);
        const auto scalarType = ImageScalarType(state, resultNumericClass);
        std::uint32_t lanes[4] = {};
        for (std::uint32_t lane = 0; lane < 4u; lane++) {
            const auto fromFetch = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, scalarType, fromFetch, fetched, lane);
            const auto fromGather = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, scalarType, fromGather, gathered, lane);
            lanes[lane] = Select(state, scalarType, supported, fromFetch, fromGather);
        }
        gathered = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, ImageVectorType(state, resultNumericClass, 4), gathered, lanes[0], lanes[1], lanes[2], lanes[3]);
    }
    ctx.Define(access.inst, ResultVector(ctx, access, UnpackImageGather(ctx, access, gathered), resultNumericClass, false, true));
}

void EmitConvertedSample(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup, bool gather) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    const auto& image = access.image;
    const auto compare = state.registrationModules ? EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), RuntimeImageDword(state, mem.resource, offsetof(RuntimeAbi::ResourceMetadata, flags) / sizeof(std::uint32_t)), ConstantU32(state, RuntimeAbi::CompareStateShift)), RuntimeAbi::CompareStateMask) : 0u;
    const auto parameter = [&](std::uint32_t word) {
        if (!state.registrationModules) return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::CompareBase + mem.resource * PipelineSpecialization::CompareWords + word, 0u);
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 3> fields{{{4u, 1u}, {EmulatedCompare::ClampXShift, 3u}, {EmulatedCompare::ClampYShift, 3u}}};
        return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), compare, ConstantU32(state, fields.at(word).first)), fields.at(word).second);
    };
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, TypeBool(state), value, ConstantU32(state, literal)); };
    const bool arrayed = image.dimension == RdnaImageDimension::Dim2DArray;
    if (image.dimension != RdnaImageDimension::Dim2D && !arrayed) ctx.Fail(access.inst, "samples a converted image that is not a 2D or 2D array view, which is not implemented");
    const auto f32 = TypeF32(state);
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto ext = [&](std::uint32_t type, std::uint32_t op, std::initializer_list<std::uint32_t> args) {
        const auto value = state.module.AllocateId();
        std::array<std::uint32_t, 8> words{spv::OpExtInst, type, value, GlslStd450(state), op};
        std::copy(args.begin(), args.end(), words.begin() + 5);
        state.module.AddFunction(std::span<const std::uint32_t>(words.data(), 5u + args.size()));
        return value;
    };
    const auto extract = [&](std::uint32_t type, std::uint32_t composite, std::uint32_t index) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, type, value, composite, index);
        return value;
    };
    const auto f32Constant = [&](float value) { return ConstantF32(state, std::bit_cast<std::uint32_t>(value)); };
    const auto descriptor = LoadSampledImageDescriptor(state, mem.resource);
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, image.dimension), size, descriptor, ConstantU32(state, 0u));
    const auto width = Unary(state, spv::OpBitcast, i32, extract(u32, size, 0u));
    const auto height = Unary(state, spv::OpBitcast, i32, extract(u32, size, 1u));
    auto layer = ConstantU32(state, 0u);
    if (arrayed) {
        const auto layers = Unary(state, spv::OpBitcast, i32, extract(u32, size, 2u));
        const auto rounded = Unary(state, spv::OpConvertFToS, i32, ext(f32, GLSLstd450RoundEven, {extract(f32, setup.coord, 2u)}));
        layer = Unary(state, spv::OpBitcast, u32, ext(i32, GLSLstd450SClamp, {rounded, ConstantI32(state, 0), Binary(state, spv::OpISub, i32, layers, ConstantI32(state, 1))}));
    }
    const auto address = [&](std::uint32_t index, std::uint32_t extent, std::uint32_t mode) {
        const auto remainder = Binary(state, spv::OpSRem, i32, index, extent);
        const auto negative = Binary(state, spv::OpSLessThan, TypeBool(state), remainder, ConstantI32(state, 0));
        const auto correction = Select(state, i32, negative, extent, ConstantI32(state, 0));
        const auto wrapped = Binary(state, spv::OpIAdd, i32, remainder, correction);
        const auto clamped = ext(i32, GLSLstd450SClamp, {index, ConstantI32(state, 0), Binary(state, spv::OpISub, i32, extent, ConstantI32(state, 1))});
        return Select(state, i32, equal(mode, EmulatedCompare::AddressWrap), wrapped, clamped);
    };
    const auto texelType = TypeF32Vector(state, 4);
    const auto fetchTexel = [&](std::uint32_t x, std::uint32_t y) {
        const auto ux = Unary(state, spv::OpBitcast, u32, address(x, width, parameter(1u)));
        const auto uy = Unary(state, spv::OpBitcast, u32, address(y, height, parameter(2u)));
        const auto coord = state.module.AllocateId();
        if (arrayed) state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 3), coord, ux, uy, layer);
        else state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 2), coord, ux, uy);
        const auto raw = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageFetch, ImageVectorType(state, IrTextureNumericClass::Uint, 4), raw, descriptor, coord, spv::ImageOperandsLodMask, ConstantU32(state, 0u));
        return Unary(state, spv::OpBitcast, texelType, UnpackImageTexel(ctx, access, raw));
    };
    const auto scaledU = Binary(state, spv::OpFMul, f32, extract(f32, setup.coord, 0u), Unary(state, spv::OpConvertSToF, f32, width));
    const auto scaledV = Binary(state, spv::OpFMul, f32, extract(f32, setup.coord, 1u), Unary(state, spv::OpConvertSToF, f32, height));
    auto offsetX = ConstantI32(state, 0);
    auto offsetY = ConstantI32(state, 0);
    if (setup.layout.offset != NoImageComponent) {
        const auto offset = PackedOffset(ctx, access, setup.layout);
        offsetX = extract(i32, offset, 0u);
        offsetY = extract(i32, offset, 1u);
    }
    const auto texelIndex = [&](std::uint32_t coordinate, std::uint32_t offset) {
        return Binary(state, spv::OpIAdd, i32, Unary(state, spv::OpConvertFToS, i32, ext(f32, GLSLstd450Floor, {coordinate})), offset);
    };
    const auto mix = [&](std::uint32_t first, std::uint32_t second, std::uint32_t weight) {
        const auto weights = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, texelType, weights, weight, weight, weight, weight);
        return ext(texelType, GLSLstd450FMix, {first, second, weights});
    };
    if (gather) {
        const auto half = f32Constant(0.5f);
        const auto corner = [&](std::uint32_t scaled) {
            const auto steps = Binary(state, spv::OpFMul, f32, Binary(state, spv::OpFSub, f32, scaled, half), f32Constant(256.0f));
            const auto whole = ext(f32, GLSLstd450Floor, {steps});
            const auto up = ext(f32, GLSLstd450Step, {half, Binary(state, spv::OpFSub, f32, steps, whole)});
            const auto centre = Binary(state, spv::OpFMul, f32, Binary(state, spv::OpFAdd, f32, whole, up), f32Constant(1.0f / 256.0f));
            return Unary(state, spv::OpConvertFToS, i32, ext(f32, GLSLstd450Floor, {centre}));
        };
        const auto x0 = Binary(state, spv::OpIAdd, i32, corner(scaledU), offsetX);
        const auto y0 = Binary(state, spv::OpIAdd, i32, corner(scaledV), offsetY);
        const auto x1 = Binary(state, spv::OpIAdd, i32, x0, ConstantI32(state, 1));
        const auto y1 = Binary(state, spv::OpIAdd, i32, y0, ConstantI32(state, 1));
        const auto component = ImageGatherComponent(EffectiveDmask(mem));
        const auto bottomLeft = extract(f32, fetchTexel(x0, y1), component);
        const auto bottomRight = extract(f32, fetchTexel(x1, y1), component);
        const auto topRight = extract(f32, fetchTexel(x1, y0), component);
        const auto topLeft = extract(f32, fetchTexel(x0, y0), component);
        const auto gathered = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, texelType, gathered, bottomLeft, bottomRight, topRight, topLeft);
        ctx.Define(access.inst, ResultVector(ctx, access, gathered, IrTextureNumericClass::Float, false, true));
        return;
    }
    const auto filtered = EmitValueIfElse(state, equal(parameter(0u), 0u), texelType, [&] {
        return fetchTexel(texelIndex(scaledU, offsetX), texelIndex(scaledV, offsetY));
    }, [&] {
        const auto half = f32Constant(0.5f);
        const auto centreU = Binary(state, spv::OpFSub, f32, scaledU, half);
        const auto centreV = Binary(state, spv::OpFSub, f32, scaledV, half);
        const auto floorU = ext(f32, GLSLstd450Floor, {centreU});
        const auto floorV = ext(f32, GLSLstd450Floor, {centreV});
        const auto weight = [&](std::uint32_t centre, std::uint32_t floored) {
            const auto fraction = Binary(state, spv::OpFSub, f32, centre, floored);
            const auto steps = ext(f32, GLSLstd450RoundEven, {Binary(state, spv::OpFMul, f32, fraction, f32Constant(256.0f))});
            return Binary(state, spv::OpFMul, f32, steps, f32Constant(1.0f / 256.0f));
        };
        const auto weightU = weight(centreU, floorU);
        const auto weightV = weight(centreV, floorV);
        const auto x0 = Binary(state, spv::OpIAdd, i32, Unary(state, spv::OpConvertFToS, i32, floorU), offsetX);
        const auto y0 = Binary(state, spv::OpIAdd, i32, Unary(state, spv::OpConvertFToS, i32, floorV), offsetY);
        const auto x1 = Binary(state, spv::OpIAdd, i32, x0, ConstantI32(state, 1));
        const auto y1 = Binary(state, spv::OpIAdd, i32, y0, ConstantI32(state, 1));
        const auto topLeft = fetchTexel(x0, y0);
        const auto topRight = fetchTexel(x1, y0);
        const auto top = mix(topLeft, topRight, weightU);
        const auto bottomLeft = fetchTexel(x0, y1);
        const auto bottomRight = fetchTexel(x1, y1);
        const auto bottom = mix(bottomLeft, bottomRight, weightU);
        return mix(top, bottom, weightV);
    });
    ctx.Define(access.inst, CanonicalSampleNans(ctx, access, ResultVector(ctx, access, filtered, IrTextureNumericClass::Float, false, false), IrTextureNumericClass::Float, false));
}

std::uint32_t EmitVolumeCompare(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto samplerState = VolumeSamplerState(state, access.mem.resource);
    const auto field = [&](std::uint32_t shift, std::uint32_t mask) { return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, samplerState, ConstantU32(state, shift)), mask); };
    const auto equal = [&](std::uint32_t value, std::uint32_t literal) { return Binary(state, spv::OpIEqual, boolean, value, ConstantU32(state, literal)); };
    const auto extract = [&](std::uint32_t type, std::uint32_t composite, std::uint32_t index) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, type, id, composite, index);
        return id;
    };
    const auto ext = [&](std::uint32_t type, std::uint32_t op, std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, type, id, GlslStd450(state), op, a, b, c);
        return id;
    };
    const auto zero = ConstantF32(state, 0u);
    const auto one = ConstantF32(state, 0x3f800000u);
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto image = LoadSampledImageDescriptor(state, access.mem.resource);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, TypeU32Vector(state, 3), size, image, ConstantU32(state, 0));
    const auto offsets = setup.layout.offset != NoImageComponent ? PackedOffset(ctx, access, setup.layout) : 0u;
    std::uint32_t modes[3] = {field(VolumeGather::ClampXShift, 7u), field(VolumeGather::ClampYShift, 7u), field(VolumeGather::ClampZShift, 7u)};
    const auto linearXy = equal(field(VolumeGather::LinearXyShift, 1u), 1u);
    const std::uint32_t linear[3] = {linearXy, linearXy, equal(field(VolumeGather::LinearZShift, 1u), 1u)};
    if (state.program.Info().images.at(access.mem.resource).volumeGather) {
        for (std::uint32_t axis = 0; axis < 2u; axis++) {
            const auto edge = Select(state, u32, equal(EmitAndConstant(state, modes[axis], 6u), 4u), Binary(state, spv::OpBitwiseXor, u32, modes[axis], ConstantU32(state, 6u)), modes[axis]);
            modes[axis] = Select(state, u32, linearXy, modes[axis], edge);
        }
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> texels[3];
    std::uint32_t weights[3][2] = {};
    for (std::uint32_t axis = 0; axis < 3u; axis++) {
        const auto extent = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u32, extent, GlslStd450(state), GLSLstd450UMax, extract(u32, size, axis), ConstantU32(state, 1u));
        const auto extentI32 = Unary(state, spv::OpBitcast, i32, extent);
        auto steps = SnapImageCoordinate(state, FoldImageCoordinate(state, extract(f32, setup.coord, axis)), extent);
        if (offsets != 0u) steps = Binary(state, spv::OpIAdd, i32, steps, Binary(state, spv::OpIMul, i32, extract(i32, offsets, axis), ConstantI32(state, 256)));
        const auto folded = Select(state, i32, Binary(state, spv::OpSLessThan, boolean, steps, ConstantI32(state, 0)), Unary(state, spv::OpSNegate, i32, steps), steps);
        const auto onceOrPlain = Select(state, i32, equal(modes[axis], 5u), folded, steps);
        const auto bounded = ext(i32, GLSLstd450SClamp, onceOrPlain, ConstantI32(state, 0), Binary(state, spv::OpIMul, i32, extentI32, ConstantI32(state, 256)));
        steps = Select(state, i32, equal(EmitAndConstant(state, modes[axis], 6u), 4u), bounded, steps);
        steps = Select(state, i32, linear[axis], Binary(state, spv::OpISub, i32, steps, ConstantI32(state, 128)), steps);
        const auto first = Binary(state, spv::OpShiftRightArithmetic, i32, steps, ConstantI32(state, 8));
        texels[axis] = ResolveVolumeTexels(state, {first, Binary(state, spv::OpIAdd, i32, first, ConstantI32(state, 1))}, extentI32, modes[axis]);
        const auto fraction = Unary(state, spv::OpConvertUToF, f32, EmitAndConstant(state, Unary(state, spv::OpBitcast, u32, steps), 0xffu));
        weights[axis][1] = Select(state, f32, linear[axis], Binary(state, spv::OpFMul, f32, fraction, ConstantF32Value(state, 1.0f / 256.0f)), zero);
        weights[axis][0] = Binary(state, spv::OpFSub, f32, one, weights[axis][1]);
    }
    const auto comparison = LoadVolumeComparison(ctx, access, setup, samplerState);
    auto result = zero;
    for (std::uint32_t corner = 0; corner < 8u; corner++) {
        const auto& x = texels[0][corner & 1u];
        const auto& y = texels[1][(corner >> 1u) & 1u];
        const auto& z = texels[2][corner >> 2u];
        const auto coord = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeI32Vector(state, 3), coord, x.first, y.first, z.first);
        const auto texel = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageFetch, ImageVectorType(state, IrTextureNumericClass::Float, 4), texel, image, coord, spv::ImageOperandsLodMask, ConstantU32(state, 0u));
        const auto outside = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpLogicalOr, boolean, x.second, y.second), z.second);
        const auto passed = CompareVolumeTexel(state, access, comparison, texel, outside);
        const auto weight = Binary(state, spv::OpFMul, f32, Binary(state, spv::OpFMul, f32, weights[0][corner & 1u], weights[1][(corner >> 1u) & 1u]), weights[2][corner >> 2u]);
        result = Binary(state, spv::OpFAdd, f32, result, Binary(state, spv::OpFMul, f32, passed, weight));
    }
    std::uint32_t channels[4] = {};
    for (std::uint32_t channel = 0; channel < 4u; ++channel) {
        const auto selector = RuntimeImageSwizzle(state, access.mem.resource, channel);
        channels[channel] = Select(state, f32, equal(selector, 0u), zero, Select(state, f32, equal(selector, 1u), one, result));
    }
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeF32Vector(state, 4), value, channels[0], channels[1], channels[2], channels[3]);
    return value;
}

struct VolumeSlices {
    std::uint32_t first;
    std::uint32_t second;
    std::uint32_t weight;
};

VolumeSlices EmitVolumeSlices(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, std::uint32_t coordinate, std::uint32_t truncate, std::uint32_t periodic, std::uint32_t blend) {
    auto& state = ctx.state;
    const auto f32 = TypeF32(state);
    const auto i32 = TypeI32(state);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto zero = ConstantU32(state, 0u);
    const auto one = ConstantU32(state, 1u);
    const auto ext = [&](std::uint32_t type, std::uint32_t op, std::initializer_list<std::uint32_t> args) {
        const auto value = state.module.AllocateId();
        std::array<std::uint32_t, 8> words{spv::OpExtInst, type, value, GlslStd450(state), op};
        std::copy(args.begin(), args.end(), words.begin() + 5);
        state.module.AddFunction(std::span<const std::uint32_t>(words.data(), 5u + args.size()));
        return value;
    };
    const auto extract = [&](std::uint32_t composite, std::uint32_t index) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, value, composite, index);
        return value;
    };
    const auto nonZero = [&](std::uint32_t value) { return Binary(state, spv::OpINotEqual, boolean, value, zero); };
    state.module.EmitCapability(spv::CapabilityImageQuery);
    const auto size = state.module.AllocateId();
    state.module.AddFunction(spv::OpImageQuerySizeLod, TypeU32Vector(state, 3), size, LoadSampledImageDescriptor(state, access.mem.resource), zero);
    const auto depth = ext(u32, GLSLstd450UMax, {extract(size, 2u), one});
    const auto periods = ext(f32, GLSLstd450Trunc, {Binary(state, spv::OpFMul, f32, coordinate, ConstantF32(state, 0x3f000000u))});
    const auto wrapped = Select(state, f32, Unary(state, spv::OpIsInf, boolean, coordinate), ConstantF32(state, 0u), Binary(state, spv::OpFSub, f32, coordinate, Binary(state, spv::OpFMul, f32, periods, ConstantF32(state, 0x40000000u))));
    const auto bounded = ext(f32, GLSLstd450FClamp, {coordinate, ConstantF32(state, 0xc3800000u), ConstantF32(state, 0x43800000u)});
    const auto reduced = Select(state, f32, Unary(state, spv::OpIsNan, boolean, coordinate), ConstantF32(state, 0u), Select(state, f32, periodic, wrapped, bounded));
    const auto bits = Unary(state, spv::OpBitcast, u32, reduced);
    const auto negative = nonZero(Binary(state, spv::OpShiftRightLogical, u32, bits, ConstantU32(state, 31u)));
    const auto exponent = EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, u32, bits, ConstantU32(state, 23u)), 0xffu);
    const auto mantissa = Binary(state, spv::OpBitwiseOr, u32, EmitAndConstant(state, bits, 0x7fffffu), Select(state, u32, nonZero(exponent), ConstantU32(state, 0x800000u), zero));
    const auto product = state.module.AllocateId();
    state.module.AddFunction(spv::OpUMulExtended, TypeU32Pair(state), product, mantissa, depth);
    const auto low = extract(product, 0u);
    const auto high = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftRightLogical, u32, low, ConstantU32(state, 6u)), Binary(state, spv::OpShiftLeftLogical, u32, extract(product, 1u), ConstantU32(state, 26u)));
    const auto shift = Binary(state, spv::OpISub, u32, ConstantU32(state, 135u), ext(u32, GLSLstd450UMax, {exponent, one}));
    const auto vanishes = Binary(state, spv::OpUGreaterThan, boolean, shift, ConstantU32(state, 31u));
    const auto halfShift = Select(state, u32, vanishes, zero, shift);
    const auto halves = Select(state, u32, vanishes, zero, Binary(state, spv::OpShiftRightLogical, u32, high, halfShift));
    const auto floored = Binary(state, spv::OpShiftRightLogical, u32, halves, one);
    const auto halfBit = EmitAndConstant(state, halves, 1u);
    const auto belowHalf = Binary(state, spv::OpBitwiseAnd, u32, high, Binary(state, spv::OpISub, u32, Binary(state, spv::OpShiftLeftLogical, u32, one, halfShift), one));
    const auto rest = Binary(state, spv::OpBitwiseOr, u32, Select(state, u32, vanishes, high, belowHalf), EmitAndConstant(state, low, 0x3fu));
    const auto roundsUp = Binary(state, spv::OpLogicalAnd, boolean, nonZero(halfBit), nonZero(Binary(state, spv::OpBitwiseOr, u32, rest, EmitAndConstant(state, floored, 1u))));
    const auto truncatesAway = Binary(state, spv::OpLogicalAnd, boolean, negative, nonZero(Binary(state, spv::OpBitwiseOr, u32, rest, halfBit)));
    const auto increment = Select(state, u32, Select(state, boolean, truncate, truncatesAway, roundsUp), one, zero);
    const auto magnitude = Unary(state, spv::OpBitcast, i32, Binary(state, spv::OpIAdd, u32, floored, increment));
    const auto fixed = Select(state, i32, negative, Unary(state, spv::OpSNegate, i32, magnitude), magnitude);
    const auto position = Binary(state, spv::OpISub, i32, fixed, Select(state, i32, blend, ConstantI32(state, 128), ConstantI32(state, 0)));
    const auto slice = Unary(state, spv::OpConvertSToF, f32, Binary(state, spv::OpShiftRightArithmetic, i32, position, ConstantI32(state, 8)));
    const auto extent = Unary(state, spv::OpConvertUToF, f32, depth);
    const auto centre = [&](std::uint32_t offset) {
        return Binary(state, spv::OpFDiv, f32, Binary(state, spv::OpFAdd, f32, slice, ConstantF32(state, offset)), extent);
    };
    const auto fraction = Unary(state, spv::OpConvertUToF, f32, EmitAndConstant(state, Unary(state, spv::OpBitcast, u32, position), 0xffu));
    return {centre(0x3f000000u), centre(0x3fc00000u), Binary(state, spv::OpFMul, f32, fraction, ConstantF32(state, 0x3b800000u))};
}

void EmitSampleOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access, const SampleSetup& setup) {
    auto& state = ctx.state;
    const auto& mem = access.mem;
    const auto& image = access.image;
    if (setup.dref && image.dimension == RdnaImageDimension::Dim3D) {
        ctx.Define(access.inst, VolumeComparisonResult(ctx, access, EmitVolumeCompare(ctx, access, setup), false));
        return;
    }
    if (!setup.dref && IsConvertedSampleTextureFormat(image.conversionFormat)) {
        EmitConvertedSample(ctx, access, setup, false);
        return;
    }
    const bool explicitLod = SampleExplicitLod(state.program, mem);
    std::uint32_t opcode = spv::OpImageSampleImplicitLod;
    if (explicitLod) {
        opcode = setup.dref ? spv::OpImageSampleDrefExplicitLod : spv::OpImageSampleExplicitLod;
    } else if (setup.dref) {
        opcode = spv::OpImageSampleDrefImplicitLod;
    }
    std::uint32_t resultType = ImageVectorType(state, setup.numericClass, 4);
    std::uint32_t drefValue = 0;
    if (setup.dref) {
        resultType = TypeF32(state);
        drefValue = CompareReferenceF32(ctx, access, DrefValueF32(ctx, access, setup.layout));
    }
    std::uint32_t operandMask = 0;
    std::vector<std::uint32_t> operands;
    const bool computeImplicitClamp = state.program.Resources().stage == IrShaderStage::Compute && !explicitLod && setup.layout.clamp != NoImageComponent;
    std::uint32_t clampGradX = 0;
    std::uint32_t clampGradY = 0;
    if (computeImplicitClamp) {
        const auto count = setup.dimensionInfo.spatialComponents;
        const auto type = count == 1u ? TypeF32(state) : TypeF32Vector(state, count);
        auto coord = setup.unroundedCoord;
        if (setup.dimensionInfo.coordinateComponents != count) {
            coord = state.module.AllocateId();
            if (count == 1u) {
                state.module.AddFunction(spv::OpCompositeExtract, type, coord, setup.unroundedCoord, 0u);
            } else {
                std::vector<std::uint32_t> words{spv::OpVectorShuffle, type, coord, setup.unroundedCoord, setup.unroundedCoord};
                for (std::uint32_t index = 0; index < count; ++index) words.push_back(index);
                state.module.AddFunction(words);
            }
        }
        clampGradX = Unary(state, spv::OpDPdx, type, coord);
        clampGradY = Unary(state, spv::OpDPdy, type, coord);
    }
    if (computeImplicitClamp && setup.layout.bias == NoImageComponent) {
        opcode = setup.dref ? spv::OpImageSampleDrefExplicitLod : spv::OpImageSampleExplicitLod;
        operandMask |= spv::ImageOperandsGradMask;
        operands.push_back(clampGradX);
        operands.push_back(clampGradY);
    } else if (HasFlag(mem, RdnaImageSampleFlagDerivative)) {
        operandMask |= spv::ImageOperandsGradMask;
        operands.push_back(CoordF32(ctx, access, setup.layout.gradX, setup.dimensionInfo.spatialComponents, AddressDimension(access).spatialComponents, true));
        operands.push_back(CoordF32(ctx, access, setup.layout.gradY, setup.dimensionInfo.spatialComponents, AddressDimension(access).spatialComponents, true));
    } else if (explicitLod) {
        operandMask |= spv::ImageOperandsLodMask;
        operands.push_back(HasFlag(mem, RdnaImageSampleFlagLod) ? AddressF32(ctx, access, setup.layout.lod) : ZeroF32(state));
    } else if (setup.layout.bias != NoImageComponent) {
        operandMask |= spv::ImageOperandsBiasMask;
        operands.push_back(AddressF32(ctx, access, setup.layout.bias));
    }
    const auto unclampedLod = (operandMask & spv::ImageOperandsLodMask) != 0u ? operands.back() : 0u;
    std::uint32_t lodClamp = 0;
    std::uint32_t lodViewClamp = 0;
    std::uint32_t optionalMinLod = 0;
    const auto fmax = [&](std::uint32_t left, std::uint32_t right) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, TypeF32(state), value, GlslStd450(state), GLSLstd450FMax, left, right);
        return value;
    };
    const auto clampLod = [&](std::uint32_t lod) {
        if (lodClamp != 0u) lod = fmax(lod, lodClamp);
        if (lodViewClamp != 0u) lod = Select(state, TypeF32(state), Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), lodViewClamp, ZeroF32(state)), fmax(lod, lodViewClamp), lod);
        return lod;
    };
    const bool descriptorClamp = state.shaderImageMinLod && state.program.Info().images.at(mem.resource).table == NoTable;
    if (setup.layout.clamp != NoImageComponent || descriptorClamp) {
        const auto& capabilities = state.supportedCapabilities;
        if (std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityMinLod)) == capabilities.end()) ctx.Fail(access.inst, "clamps its LOD, which needs the device's shaderResourceMinLod");
        lodClamp = setup.layout.clamp != NoImageComponent ? AddressF32(ctx, access, setup.layout.clamp) : 0u;
        lodViewClamp = !descriptorClamp ? 0u : state.registrationModules ? RuntimeMinLodClamp(state, mem.resource) : Unary(state, spv::OpBitcast, TypeF32(state), state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::MinLodBase + mem.resource, 0u));
        if ((operandMask & spv::ImageOperandsLodMask) != 0u) {
            operands.back() = clampLod(operands.back());
        } else {
            state.module.EmitCapability(spv::CapabilityMinLod);
            operandMask |= spv::ImageOperandsMinLodMask;
            operands.push_back(lodClamp == 0u ? lodViewClamp : lodViewClamp == 0u ? lodClamp : fmax(lodClamp, lodViewClamp));
            if (lodClamp == 0u) optionalMinLod = lodViewClamp;
        }
    }
    const auto lodOperand = (operandMask & spv::ImageOperandsLodMask) != 0u ? operands.back() : 0u;
    const auto constantOffset = [&]() -> const IrValue* {
        const auto component = GetRdnaImageAddressComponentLayout(mem.imageSampleFlags, setup.layout.offset);
        const auto argument = component.bitOffset / 32u;
        if (component.bitWidth != 32u || argument >= access.address.ArgumentCount()) return nullptr;
        const auto* value = access.address.Argument(argument)->Resolve();
        return value->HasImmediate() ? value : nullptr;
    };
    const bool hasOffset = setup.layout.offset != NoImageComponent;
    const bool takesUnnormalized = ResourceMaterializer::UnnormalizedSampleMismatch(image) == nullptr;
    const bool alreadyBaseLevel = !hasOffset && opcode == spv::OpImageSampleExplicitLod && operandMask == spv::ImageOperandsLodMask && !HasFlag(mem, RdnaImageSampleFlagLod) && setup.layout.clamp == NoImageComponent;
    const bool baseLevelIfUnnormalized = !setup.dref && !alreadyBaseLevel && takesUnnormalized && SamplesBaseLevelIfUnnormalized(state.program.Info().samplers.at(mem.sampler));
    const bool foldOffset = hasOffset && takesUnnormalized && (FoldsTexelOffsets(state.program.Info().samplers.at(mem.sampler)) || baseLevelIfUnnormalized);
    const auto foldedMask = operandMask;
    auto foldedOperands = operands;
    const bool gatherExtended = std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), static_cast<std::uint32_t>(spv::CapabilityImageGatherExtended)) != state.supportedCapabilities.end();
    const bool offsetOperand = hasOffset && (constantOffset() != nullptr || (state.nonConstantImageOffsets && gatherExtended));
    if (hasOffset && !offsetOperand && !foldOffset) {
        ctx.Fail(access.inst, "has a texel offset that is not a constant, which image sampling takes only with VK_KHR_maintenance8 and shaderImageGatherExtended");
    }
    const auto& limits = state.texelOffsetLimits;
    std::uint32_t excess = 0;
    if (offsetOperand && constantOffset() == nullptr) {
        state.module.EmitCapability(spv::CapabilityImageGatherExtended);
        operandMask |= spv::ImageOperandsOffsetMask;
        auto offset = PackedOffset(ctx, access, setup.layout);
        if (limits.minSample > -32 || limits.maxSample < 31) {
            excess = ClampTexelOffset(state, setup.dimensionInfo.spatialComponents, offset, limits.minSample, limits.maxSample);
        }
        operands.insert(operands.end() - ((operandMask & spv::ImageOperandsMinLodMask) != 0u ? 1 : 0), offset);
    } else if (offsetOperand) {
        const auto bits = constantOffset()->ImmediateU32();
        const auto count = setup.dimensionInfo.spatialComponents;
        std::array<std::uint32_t, 3> values{};
        std::array<std::int32_t, 3> beyond{};
        for (std::uint32_t index = 0; index < count; index++) {
            const auto field = (bits >> (index * 8u)) & 0x3fu;
            const bool dropped = index == 1u && access.image.remappedDepth1D;
            const auto value = dropped ? 0 : static_cast<std::int32_t>(field ^ 0x20u) - 0x20;
            const auto clamped = std::clamp(value, limits.minSample, limits.maxSample);
            values[index] = ConstantI32(state, clamped);
            beyond[index] = value - clamped;
        }
        const auto offset = count == 1u ? values[0] : count == 2u
            ? state.module.Constant(spv::OpConstantComposite, TypeI32Vector(state, 2), values[0], values[1])
            : state.module.Constant(spv::OpConstantComposite, TypeI32Vector(state, 3), values[0], values[1], values[2]);
        if (beyond != std::array<std::int32_t, 3>{}) {
            std::vector<std::uint32_t> components;
            for (std::uint32_t index = 0; index < count; index++) components.push_back(ConstantI32(state, beyond[index]));
            excess = CompositeOf(state, count == 1u ? TypeI32(state) : TypeI32Vector(state, count), components);
        }
        operandMask |= spv::ImageOperandsConstOffsetMask;
        operands.insert(operands.end() - ((operandMask & spv::ImageOperandsMinLodMask) != 0u ? 1 : 0), offset);
    }
    const bool biasesInShader = AppliesLodBiasInShader(state.program.Info().samplers.at(mem.sampler));
    const auto biasSelector = [&] {
        return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::SamplerLodBiasBase + mem.sampler, 0u);
    };
    const bool shiftsImplicitLod = excess != 0u && !explicitLod && constantOffset() == nullptr;
    auto operandCoord = setup.coord;
    if (excess != 0u) {
        const auto f32 = TypeF32(state);
        std::uint32_t shaderBias = 0;
        std::uint32_t samplerBias = 0;
        std::uint32_t beyondLimit = 0;
        if (biasesInShader) {
            const auto guestBias = Unary(state, spv::OpBitcast, f32, biasSelector());
            samplerBias = Unary(state, spv::OpBitcast, f32, state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::GatherLodBiasBase + mem.sampler, 0u));
            beyondLimit = BeyondSamplerBiasLimit(state, biasSelector());
            shaderBias = Select(state, f32, beyondLimit, guestBias, ZeroF32(state));
        }
        const auto add = [&](std::uint32_t value, std::uint32_t bias) { return bias == 0u ? value : Binary(state, spv::OpFAdd, f32, value, bias); };
        const auto samplerClamped = [&](std::uint32_t value) { return biasesInShader ? SamplerClampedLod(state, mem.sampler, value) : value; };
        if ((foldedMask & spv::ImageOperandsBiasMask) != 0u) {
            const auto raw = foldedOperands.at(0);
            auto low = ConstantF32(state, std::bit_cast<std::uint32_t>(-limits.maxLodBias));
            auto high = ConstantF32(state, std::bit_cast<std::uint32_t>(limits.maxLodBias));
            if (samplerBias != 0u) {
                low = Binary(state, spv::OpFSub, f32, low, samplerBias);
                high = Binary(state, spv::OpFSub, f32, high, samplerBias);
            }
            auto bias = ExtInst(state, f32, GLSLstd450NClamp, {NanToZero(state, raw), low, high});
            if (beyondLimit != 0u) bias = Select(state, f32, beyondLimit, SaturatedShaderBias(ctx, raw), bias);
            operands.front() = foldedOperands.front() = bias;
        }
        std::uint32_t lod = lodOperand;
        if ((foldedMask & spv::ImageOperandsGradMask) != 0u) {
            lod = clampLod(samplerClamped(add(GradientLod(ctx, access, setup, foldedOperands.at(0), foldedOperands.at(1)), samplerBias)));
        } else if (!explicitLod) {
            const auto bias = (foldedMask & spv::ImageOperandsBiasMask) != 0u ? foldedOperands.at(0) : 0u;
            lod = QueriedLod(ctx, access, setup, bias);
            if (biasesInShader) lod = Select(state, f32, beyondLimit, QueriedLod(ctx, access, setup, add(shaderBias, bias)), lod);
            lod = clampLod(samplerClamped(lod));
        } else {
            lod = add(lodOperand, samplerBias);
            if (beyondLimit != 0u) {
                const auto explicitValue = HasFlag(mem, RdnaImageSampleFlagLod) ? NanToZero(state, unclampedLod) : unclampedLod;
                lod = Select(state, f32, beyondLimit, clampLod(add(explicitValue, samplerBias)), lod);
            }
            lod = samplerClamped(lod);
        }
        operandCoord = ShiftedCoord(ctx, access, setup, excess, lod);
    }
    const auto emitPlainSample = [&](std::uint32_t coord, std::uint32_t mask, const std::vector<std::uint32_t>& arguments, std::uint32_t sampleOpcode) {
        const auto sampled = MakeSampledImage(state, mem.resource, mem.sampler);
        const auto emit = [&](std::uint32_t op, std::uint32_t operandsMask, const std::vector<std::uint32_t>& operands) {
            const auto value = state.module.AllocateId();
            std::vector<std::uint32_t> words{op, resultType, value, sampled, coord};
            if (setup.dref) words.push_back(drefValue);
            if (operandsMask != 0u) {
                words.push_back(operandsMask);
                words.insert(words.end(), operands.begin(), operands.end());
            }
            state.module.AddFunction(words);
            return value;
        };
        const auto sample = emit(sampleOpcode, mask, arguments);
        if (computeImplicitClamp && (mask & spv::ImageOperandsBiasMask) != 0u) {
            std::vector<std::uint32_t> zeroBiasOperands{clampGradX, clampGradY};
            zeroBiasOperands.insert(zeroBiasOperands.end(), arguments.begin() + 1, arguments.end());
            const auto zeroBiasMask = (mask & ~spv::ImageOperandsBiasMask) | spv::ImageOperandsGradMask;
            const auto zeroBiasSample = emit(setup.dref ? spv::OpImageSampleDrefExplicitLod : spv::OpImageSampleExplicitLod, zeroBiasMask, zeroBiasOperands);
            const auto zeroBias = Binary(state, spv::OpFOrdEqual, TypeBool(state), arguments.front(), ZeroF32(state));
            auto condition = zeroBias;
            if (!setup.dref) {
                condition = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeBoolVector(state, 4u), condition, zeroBias, zeroBias, zeroBias, zeroBias);
            }
            return Select(state, resultType, condition, zeroBiasSample, sample);
        }
        return sample;
    };
    const auto emitDirectSample = [&](std::uint32_t coord, std::uint32_t mask, const std::vector<std::uint32_t>& arguments, std::uint32_t sampleOpcode) {
        if (optionalMinLod == 0u || (mask & spv::ImageOperandsMinLodMask) == 0u) return emitPlainSample(coord, mask, arguments, sampleOpcode);
        const auto clamped = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), optionalMinLod, ZeroF32(state));
        return EmitValueIfElse(state, clamped, resultType, [&] {
            return emitPlainSample(coord, mask, arguments, sampleOpcode);
        }, [&] {
            return emitPlainSample(coord, mask & ~static_cast<std::uint32_t>(spv::ImageOperandsMinLodMask), std::vector<std::uint32_t>(arguments.begin(), arguments.end() - 1), sampleOpcode);
        });
    };
    const bool filtersSlices = !setup.dref && image.dimension == RdnaImageDimension::Dim3D && state.program.Info().images.at(mem.resource).dimension == RdnaImageDimension::Dim3D && setup.numericClass == IrTextureNumericClass::Float && image.conversionFormat == IrBufferFormat::Invalid && state.program.Info().samplers.at(mem.sampler).table == NoTable;
    const auto emitVolumeSample = [&](std::uint32_t coord, std::uint32_t mask, const std::vector<std::uint32_t>& arguments, std::uint32_t sampleOpcode) {
        const auto f32 = TypeF32(state);
        const auto boolean = TypeBool(state);
        const auto filter = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::VolumeFilterBase + mem.sampler, 0u);
        const auto any = [&](std::uint32_t flags) { return Binary(state, spv::OpINotEqual, boolean, EmitAndConstant(state, filter, flags), ConstantU32(state, 0u)); };
        state.module.EmitCapability(spv::CapabilityImageQuery);
        const auto levels = state.module.AllocateId();
        state.module.AddFunction(spv::OpImageQueryLevels, TypeU32(state), levels, LoadSampledImageDescriptor(state, mem.resource));
        auto readsBaseLevel = Binary(state, spv::OpULessThanEqual, boolean, levels, ConstantU32(state, 1u));
        if (setup.layout.clamp == NoImageComponent) {
            readsBaseLevel = Binary(state, spv::OpLogicalOr, boolean, readsBaseLevel, any(VolumeFilter::HoldsBaseLevel | (HasFlag(mem, RdnaImageSampleFlagLevelZero) ? VolumeFilter::LevelZeroReadsBaseLevel : 0u)));
        }
        const auto filters = any(VolumeFilter::NearestSlice | VolumeFilter::BlendSlices);
        auto sliceArguments = arguments;
        auto sliceMask = mask;
        const auto takeDerivatives = [&] {
            if (sampleOpcode == spv::OpImageSampleImplicitLod) {
                const auto gradientType = TypeF32Vector(state, 3);
                auto gradientX = Unary(state, spv::OpDPdx, gradientType, coord);
                auto gradientY = Unary(state, spv::OpDPdy, gradientType, coord);
                if ((mask & spv::ImageOperandsBiasMask) != 0u) {
                    const auto shaderBias = Select(state, f32, Unary(state, spv::OpIsNan, boolean, sliceArguments.front()), ZeroF32(state), sliceArguments.front());
                    const auto bias = state.module.AllocateId();
                    state.module.AddFunction(spv::OpExtInst, f32, bias, GlslStd450(state), GLSLstd450FClamp, shaderBias, ConstantF32(state, 0xc1800000u), ConstantF32(state, 0x417ff000u));
                    const auto scale = state.module.AllocateId();
                    state.module.AddFunction(spv::OpExtInst, f32, scale, GlslStd450(state), GLSLstd450Exp2, bias);
                    gradientX = Binary(state, spv::OpVectorTimesScalar, gradientType, gradientX, scale);
                    gradientY = Binary(state, spv::OpVectorTimesScalar, gradientType, gradientY, scale);
                    sliceArguments.erase(sliceArguments.begin());
                    sliceMask &= ~static_cast<std::uint32_t>(spv::ImageOperandsBiasMask);
                }
                sliceArguments.insert(sliceArguments.begin(), {gradientX, gradientY});
                sliceMask |= spv::ImageOperandsGradMask;
            }
        };
        const auto sampleSlices = [&] {
            const auto component = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, f32, component, setup.unroundedCoord, 2u);
            const auto blend = any(VolumeFilter::BlendSlices);
            const auto slices = EmitVolumeSlices(ctx, access, component, any(VolumeFilter::Truncate), any(VolumeFilter::Periodic), blend);
            const bool dropsMinLod = optionalMinLod != 0u && (sliceMask & spv::ImageOperandsMinLodMask) != 0u;
            const auto baseMask = dropsMinLod ? sliceMask & ~static_cast<std::uint32_t>(spv::ImageOperandsMinLodMask) : sliceMask;
            const std::vector<std::uint32_t> baseArguments(sliceArguments.begin(), sliceArguments.end() - (dropsMinLod ? 1 : 0));
            const auto sampleSlice = [&](std::uint32_t slice) {
                const auto moved = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeInsert, TypeF32Vector(state, 3), moved, slice, coord, 2u);
                return emitPlainSample(moved, baseMask, baseArguments, spv::OpImageSampleExplicitLod);
            };
            const auto first = sampleSlice(slices.first);
            const auto blends = Binary(state, spv::OpLogicalAnd, boolean, blend, Binary(state, spv::OpFOrdNotEqual, boolean, slices.weight, ConstantF32(state, 0u)));
            return EmitValueIfElse(state, blends, resultType, [&] {
                const auto second = sampleSlice(slices.second);
                const auto combine = [&](std::uint32_t op, std::initializer_list<std::uint32_t> operands) {
                    const auto value = state.module.AllocateId();
                    std::vector<std::uint32_t> words{spv::OpExtInst, resultType, value, GlslStd450(state), op};
                    words.insert(words.end(), operands);
                    state.module.AddFunction(words);
                    return value;
                };
                const auto weights = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, resultType, weights, slices.weight, slices.weight, slices.weight, slices.weight);
                const auto pick = [&](std::uint32_t flag, std::uint32_t reduced, std::uint32_t otherwise) {
                    const auto condition = any(flag);
                    const auto conditions = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeConstruct, TypeBoolVector(state, 4), conditions, condition, condition, condition, condition);
                    return Select(state, resultType, conditions, reduced, otherwise);
                };
                const auto mixed = combine(GLSLstd450FMix, {first, second, weights});
                return pick(VolumeFilter::ReduceMin, combine(GLSLstd450FMin, {first, second}), pick(VolumeFilter::ReduceMax, combine(GLSLstd450FMax, {first, second}), mixed));
            }, [&] {
                return first;
            });
        };
        const auto sampleDirectly = [&] { return emitDirectSample(coord, mask, arguments, sampleOpcode); };
        if (access.image.table != NoTable && sampleOpcode == spv::OpImageSampleImplicitLod) {
            return EmitValueIfElse(state, filters, resultType, [&] {
                takeDerivatives();
                return EmitValueIfElse(state, readsBaseLevel, resultType, sampleSlices, [&] {
                    return emitDirectSample(coord, sliceMask, sliceArguments, spv::OpImageSampleExplicitLod);
                });
            }, sampleDirectly);
        }
        return EmitValueIfElse(state, Binary(state, spv::OpLogicalAnd, boolean, filters, readsBaseLevel), resultType, [&] {
            takeDerivatives();
            return sampleSlices();
        }, sampleDirectly);
    };
    const bool mirrors = MirrorsSampleIfUnnormalized(ctx, access, setup);
    const bool scales = ScalesSampleIfUnnormalized(ctx, access, setup);
    const auto emitMirroredSample = [&](std::uint32_t coord, std::uint32_t mask, const std::vector<std::uint32_t>& arguments, std::uint32_t sampleOpcode) {
        if (!mirrors) return emitDirectSample(coord, mask, arguments, sampleOpcode);
        const auto axes = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::MirrorUnnormalizedBase + mem.sampler, 0u);
        const auto control = Binary(state, spv::OpShiftRightLogical, TypeU32(state), axes, ConstantU32(state, 2u));
        const auto quantized = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), control, ConstantU32(state, 1u)), ConstantU32(state, 0u));
        const auto coordinateType = setup.dimensionInfo.spatialComponents == 1u ? TypeF32(state) : TypeF32Vector(state, 2);
        coord = EmitValueIfElse(state, quantized, coordinateType, [&] { return QuantizedUnnormalizedCoord(ctx, setup, coord, control); }, [&] { return coord; });
        const auto halfBorderAxes = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::HalfBorderUnnormalizedBase + mem.sampler, 0u);
        const auto addressed = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), axes, ConstantU32(state, 3u)), halfBorderAxes), ConstantU32(state, 0u));
        const auto guest = ScaledGuestExtent(state, access);
        const auto toHost = [&](std::uint32_t guestCoord) {
            if (!guest) return guestCoord;
            const auto native = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), axes, ConstantU32(state, PipelineSpecialization::MirrorUnnormalizedNative)), ConstantU32(state, 0u));
            return HostUnnormalizedCoord(state, *guest, BoundImageSize(state, access), native, guestCoord);
        };
        return EmitValueIfElse(state, addressed, resultType, [&] {
            return emitDirectSample(toHost(HalfBorderUnnormalizedCoord(ctx, access, setup, MirroredUnnormalizedCoord(ctx, setup, coord, axes, control), halfBorderAxes)), mask, arguments, sampleOpcode);
        }, [&] {
            return emitDirectSample(toHost(coord), mask, arguments, sampleOpcode);
        });
    };
    const auto emitSample = [&](std::uint32_t coord, std::uint32_t mask, const std::vector<std::uint32_t>& arguments, std::uint32_t sampleOpcode) {
        if (filtersSlices) return emitVolumeSample(coord, mask, arguments, sampleOpcode);
        if (!scales) return emitMirroredSample(coord, mask, arguments, sampleOpcode);
        const auto scaled = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::ScaleUnnormalizedBase + mem.sampler, 0u);
        const auto selected = Binary(state, spv::OpINotEqual, TypeBool(state), scaled, ConstantU32(state, 0u));
        return EmitValueIfElse(state, selected, resultType, [&] {
            auto folded = coord;
            if (mirrors) folded = MirroredUnnormalizedCoord(ctx, setup, coord, state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::MirrorUnnormalizedBase + mem.sampler, 0u), ConstantU32(state, 0u));
            auto scaledArguments = arguments;
            if ((mask & spv::ImageOperandsGradMask) != 0u) {
                for (std::size_t index = 0; index < 2u; ++index) scaledArguments[index] = ScaledUnnormalizedCoord(ctx, access, setup, arguments[index]);
            }
            return emitDirectSample(ScaledUnnormalizedCoord(ctx, access, setup, folded), mask, scaledArguments, sampleOpcode);
        }, [&] {
            return emitMirroredSample(coord, mask, arguments, sampleOpcode);
        });
    };
    const auto emitBiasedSample = [&](std::uint32_t coord, std::uint32_t mask, const std::vector<std::uint32_t>& arguments, std::uint32_t sampleOpcode) {
        if (!biasesInShader && !shiftsImplicitLod) return emitSample(coord, mask, arguments, sampleOpcode);
        const auto f32 = TypeF32(state);
        const auto selector = biasesInShader ? biasSelector() : ConstantU32(state, 0u);
        const auto guestBias = Unary(state, spv::OpBitcast, f32, selector);
        const auto beyondLimit = BeyondSamplerBiasLimit(state, selector);
        const auto sampleBiased = [&] {
            const auto bias = Select(state, f32, beyondLimit, guestBias, ZeroF32(state));
            auto biased = arguments;
            if ((mask & spv::ImageOperandsLodMask) != 0u) {
                const auto lod = HasFlag(mem, RdnaImageSampleFlagLod) ? NanToZero(state, unclampedLod) : unclampedLod;
                biased.front() = clampLod(Binary(state, spv::OpFAdd, f32, lod, bias));
                return emitSample(coord, mask, biased, sampleOpcode);
            }
            auto gradMask = mask;
            auto total = bias;
            if ((mask & spv::ImageOperandsBiasMask) != 0u) {
                total = Binary(state, spv::OpFAdd, f32, total, SaturatedShaderBias(ctx, biased.front()));
                biased.erase(biased.begin());
                gradMask &= ~static_cast<std::uint32_t>(spv::ImageOperandsBiasMask);
            }
            const auto components = setup.dimensionInfo.spatialComponents;
            const auto gradientType = components == 1u ? f32 : TypeF32Vector(state, components);
            if ((mask & spv::ImageOperandsGradMask) == 0u) {
                const auto spatial = CoordF32(ctx, access, setup.layout.coord, components, AddressDimension(access).spatialComponents);
                biased.insert(biased.begin(), {Unary(state, spv::OpDPdx, gradientType, spatial), Unary(state, spv::OpDPdy, gradientType, spatial)});
                gradMask |= spv::ImageOperandsGradMask;
            }
            const auto scale = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, f32, scale, GlslStd450(state), GLSLstd450Pow, ConstantF32(state, 0x40000000u), total);
            for (std::size_t index = 0; index < 2u; ++index) {
                biased[index] = Binary(state, components == 1u ? spv::OpFMul : spv::OpVectorTimesScalar, gradientType, biased[index], scale);
            }
            return emitSample(coord, gradMask, biased, setup.dref ? spv::OpImageSampleDrefExplicitLod : spv::OpImageSampleExplicitLod);
        };
        if (shiftsImplicitLod) return sampleBiased();
        auto useGradients = beyondLimit;
        if (!explicitLod && !access.image.cube) {
            const auto pointState = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::PointRoundCoordBase + mem.sampler, 0u);
            const auto snaps = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), pointState, ConstantU32(state, PipelineSpecialization::PointRoundCoordSnap)), ConstantU32(state, 0u));
            useGradients = Binary(state, spv::OpLogicalOr, TypeBool(state), beyondLimit, snaps);
        }
        return EmitValueIfElse(state, useGradients, resultType, sampleBiased, [&] {
            return emitSample(coord, mask, arguments, sampleOpcode);
        });
    };
    const auto emitUnscaled = [&] {
        std::uint32_t sample = 0;
        if (baseLevelIfUnnormalized) {
            const auto selector = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::UnnormalizedBaseLevelBase + mem.sampler, 0u);
            const auto unnormalized = Binary(state, spv::OpINotEqual, TypeBool(state), selector, ConstantU32(state, 0u));
            sample = EmitValueIfElse(state, unnormalized, resultType, [&] {
                return emitSample(hasOffset ? FoldedOffsetCoord(ctx, access, setup) : setup.coord, spv::ImageOperandsLodMask, {ZeroF32(state)}, spv::OpImageSampleExplicitLod);
            }, [&] {
                return emitBiasedSample(operandCoord, operandMask, operands, opcode);
            });
        } else if (!foldOffset) {
            sample = emitBiasedSample(operandCoord, operandMask, operands, opcode);
        } else if (!offsetOperand) {
            sample = emitBiasedSample(FoldedOffsetCoord(ctx, access, setup), foldedMask, foldedOperands, opcode);
        } else {
            const auto selector = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::FoldOffsetBase + mem.sampler, 0u);
            const auto folded = Binary(state, spv::OpINotEqual, TypeBool(state), selector, ConstantU32(state, 0u));
            const auto foldLabel = state.module.AllocateId();
            const auto operandLabel = state.module.AllocateId();
            const auto merge = state.module.AllocateId();
            state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
            state.module.AddFunction(spv::OpBranchConditional, folded, foldLabel, operandLabel);
            EmitLabel(state, foldLabel);
            const auto foldSample = emitBiasedSample(FoldedOffsetCoord(ctx, access, setup), foldedMask, foldedOperands, opcode);
            const auto foldEnd = state.currentLabel;
            state.module.AddFunction(spv::OpBranch, merge);
            EmitLabel(state, operandLabel);
            const auto operandSample = emitBiasedSample(operandCoord, operandMask, operands, opcode);
            const auto operandEnd = state.currentLabel;
            state.module.AddFunction(spv::OpBranch, merge);
            EmitLabel(state, merge);
            sample = state.module.AllocateId();
            state.module.AddFunction(spv::OpPhi, resultType, sample, foldSample, foldEnd, operandSample, operandEnd);
        }
        return sample;
    };
    const bool scaledIfUnnormalized = !setup.dref && takesUnnormalized && SamplesScaledIfUnnormalized(state.program.Info().samplers.at(mem.sampler), state.program.Resources().stage == IrShaderStage::Compute);
    std::uint32_t sample = 0;
    if (scaledIfUnnormalized) {
        const auto selector = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::UnnormalizedScaledBase + mem.sampler, 0u);
        const auto mode = Binary(state, spv::OpBitwiseAnd, TypeU32(state), selector, ConstantU32(state, 3u));
        const auto scaled = Binary(state, spv::OpINotEqual, TypeBool(state), mode, ConstantU32(state, 0u));
        sample = EmitValueIfElse(state, scaled, resultType, [&] {
            state.module.EmitCapability(spv::CapabilityImageQuery);
            const auto image = LoadSampledImageDescriptor(state, mem.resource);
            const auto f32 = TypeF32(state);
            const auto u32 = TypeU32(state);
            const bool lodOperand = (foldedMask & spv::ImageOperandsLodMask) != 0u;
            auto lodArgument = lodOperand ? foldedOperands.front() : clampLod(ZeroF32(state));
            const auto lodSteps = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, f32, lodSteps, GlslStd450(state), GLSLstd450Floor, Binary(state, spv::OpFAdd, f32, Binary(state, spv::OpFMul, f32, lodArgument, ConstantF32(state, 0x43800000u)), ConstantF32(state, 0x3f000000u)));
            lodArgument = Binary(state, spv::OpFDiv, f32, lodSteps, ConstantF32(state, 0x43800000u));
            const auto lodField = [&](std::uint32_t shift) {
                const auto field = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, selector, ConstantU32(state, shift)), ConstantU32(state, 0xfffu));
                return Binary(state, spv::OpFDiv, f32, Unary(state, spv::OpConvertUToF, f32, field), ConstantF32(state, 0x43800000u));
            };
            const auto effectiveLod = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, f32, effectiveLod, GlslStd450(state), GLSLstd450FClamp, lodArgument, lodField(2u), lodField(14u));
            const auto level = Unary(state, spv::OpConvertFToS, TypeI32(state), Binary(state, spv::OpFAdd, f32, effectiveLod, ConstantF32(state, 0x3f000000u)));
            const auto levels = state.module.AllocateId();
            state.module.AddFunction(spv::OpImageQueryLevels, TypeU32(state), levels, image);
            const auto lastLevel = Binary(state, spv::OpISub, TypeI32(state), Unary(state, spv::OpBitcast, TypeI32(state), levels), ConstantI32(state, 1));
            const auto clamped = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, TypeI32(state), clamped, GlslStd450(state), GLSLstd450SClamp, level, ConstantI32(state, 0), lastLevel);
            const auto hostSize = state.module.AllocateId();
            state.module.AddFunction(spv::OpImageQuerySizeLod, ImageViewSizeType(state, access.image.dimension), hostSize, image, clamped);
            const auto size = GuestSize(state, ScaledGuestExtent(state, access), hostSize, ImageViewSizeType(state, access.image.dimension));
            const auto& imageInfo = RdnaImageDimensionInfoFor(access.image.dimension);
            const auto components = imageInfo.spatialComponents;
            auto unscaled = hasOffset ? FoldedOffsetCoord(ctx, access, setup) : setup.coord;
            if (mirrors) unscaled = MirroredUnnormalizedCoord(ctx, setup, unscaled, state.module.SpecializationConstant(u32, PipelineSpecialization::MirrorUnnormalizedBase + mem.sampler, 0u), ConstantU32(state, 0u));
            if (mirrors) unscaled = HalfBorderClampedCoord(ctx, setup, unscaled, state.module.SpecializationConstant(u32, PipelineSpecialization::HalfBorderUnnormalizedBase + mem.sampler, 0u), size);
            const auto point = Binary(state, spv::OpIEqual, TypeBool(state), mode, ConstantU32(state, 2u));
            std::vector<std::uint32_t> scaledComponents;
            const auto total = imageInfo.coordinateComponents;
            for (std::uint32_t index = 0; index < total; ++index) {
                const auto spatial = index < components;
                const auto source = spatial ? unscaled : setup.coord;
                auto component = source;
                if ((spatial && hasOffset ? components : total) != 1u) {
                    component = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeExtract, f32, component, source, index);
                }
                if (spatial) {
                    auto extent = size;
                    if (total != 1u) {
                        extent = state.module.AllocateId();
                        state.module.AddFunction(spv::OpCompositeExtract, u32, extent, size, index);
                    }
                    const auto extentF = Unary(state, spv::OpConvertUToF, f32, extent);
                    const auto linear = Binary(state, spv::OpFDiv, f32, component, extentF);
                    const auto center = state.module.AllocateId();
                    state.module.AddFunction(spv::OpExtInst, f32, center, GlslStd450(state), GLSLstd450Floor, component);
                    component = Select(state, f32, point, Binary(state, spv::OpFDiv, f32, Binary(state, spv::OpFAdd, f32, center, ConstantF32(state, 0x3f000000u)), extentF), linear);
                }
                scaledComponents.push_back(component);
            }
            std::uint32_t scaledCoord = scaledComponents.front();
            if (total != 1u) {
                scaledCoord = state.module.AllocateId();
                std::vector<std::uint32_t> words = {spv::OpCompositeConstruct, TypeF32Vector(state, total), scaledCoord};
                words.insert(words.end(), scaledComponents.begin(), scaledComponents.end());
                state.module.AddFunction(words);
            }
            return emitDirectSample(scaledCoord, spv::ImageOperandsLodMask, {Unary(state, spv::OpConvertSToF, f32, clamped)}, spv::OpImageSampleExplicitLod);
        }, emitUnscaled);
    } else {
        sample = emitUnscaled();
    }
    const auto result = setup.dref ? sample : UnpackImageTexel(ctx, access, sample);
    ctx.Define(access.inst, CanonicalSampleNans(ctx, access, ResultVector(ctx, access, result, setup.numericClass, setup.dref, false), setup.numericClass, setup.dref));
}

void EmitConstantSwizzleSample(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    auto& state = ctx.state;
    const auto numericClass = access.image.numericClass;
    const bool gather = access.inst.Opcode() == IrOpcode::ImageGatherRaw;
    const auto scalarType = ImageScalarType(state, numericClass);
    const auto one = numericClass == IrTextureNumericClass::Float ? ConstantF32(state, 0x3f800000u) : numericClass == IrTextureNumericClass::Sint ? ConstantI32(state, 1) : ConstantU32(state, 1u);
    const auto zero = SampledComponentZero(state, numericClass);
    std::uint32_t channels[4] = {};
    for (std::uint32_t channel = 0; channel < 4u; channel++) {
        const auto selector = RuntimeImageSwizzle(state, access.mem.resource, gather ? ImageGatherComponent(EffectiveDmask(access.mem)) : channel);
        channels[channel] = Select(state, scalarType, Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, 1u)), one, zero);
    }
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, ImageVectorType(state, numericClass, 4), value, channels[0], channels[1], channels[2], channels[3]);
    ctx.Define(access.inst, ResultVector(ctx, access, value, numericClass, false, gather));
}

void EmitSamplingOp(SpirvValueEmitContext& ctx, const ImageEmitAccess& access) {
    if (access.image.constantSwizzle) {
        EmitConstantSwizzleSample(ctx, access);
        return;
    }
    if (HasFlag(access.mem, RdnaImageSampleFlagCompare) && EmulatedCompare::IsConstantColorCompare(access.image.dimension, access.image.emulatedCompare)) {
        const bool gather = access.inst.Opcode() == IrOpcode::ImageGatherRaw;
        if (gather && HasFlag(access.mem, RdnaImageSampleFlagLodClamp)) ctx.Fail(access.inst, "is a gather with an LOD clamp, which is not implemented");
        if (gather && HasFlag(access.mem, RdnaImageSampleFlagGatherHorizontal)) ctx.Fail(access.inst, "is a horizontal comparison gather of a color texture, which is not implemented");
        EmitColorCompare(ctx, access, gather);
        return;
    }
    if (access.image.srgbDecode) {
        ctx.Fail(access.inst, "samples or gathers an sRGB image the device cannot sample, which is not implemented");
    }
    if (access.mem.imagePacked) {
        EmitPackedHorizontalGatherOp(ctx, access);
        return;
    }
    const auto setup = MakeSampleSetup(ctx, access);
    if (access.inst.Opcode() == IrOpcode::ImageGatherRaw) {
        EmitGatherOp(ctx, access, setup);
    } else {
        EmitSampleOp(ctx, access, setup);
    }
}

constexpr std::uint32_t InvalidTableSelector = 0xffffffffu;

struct ScalarBufferDword {
    std::uint32_t byte = 0;
    std::uint32_t inRange = 0;
};

ScalarBufferDword EmitScalarBufferDword(SpirvEmitterState& state, std::uint32_t offset, std::uint32_t immediate, std::uint32_t sizeLow, std::uint32_t sizeHigh) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto sum = state.module.AllocateId();
    state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), sum, Binary(state, spv::OpBitwiseAnd, u32, offset, ConstantU32(state, ~3u)), Binary(state, spv::OpBitwiseAnd, u32, immediate, ConstantU32(state, ~3u)));
    const auto address = state.module.AllocateId();
    const auto carry = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, address, sum, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, u32, carry, sum, 1u);
    ScalarBufferDword dword;
    dword.byte = address;
    const auto below = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpINotEqual, boolean, sizeHigh, ConstantU32(state, 0u)), Binary(state, spv::OpULessThan, boolean, dword.byte, Binary(state, spv::OpBitwiseAnd, u32, sizeLow, ConstantU32(state, ~3u))));
    dword.inRange = Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpIEqual, boolean, carry, ConstantU32(state, 0u)), below);
    return dword;
}

std::uint32_t LoadTableMap(SpirvEmitterState& state, std::uint32_t index) {
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.tableMapVariable, ConstantU32(state, 0u), index);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
    return value;
}

std::uint32_t TableMapAt(SpirvEmitterState& state, std::uint32_t base, std::uint32_t offset) {
    return LoadTableMap(state, offset == 0u ? base : Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, offset)));
}

struct TableWord {
    std::uint32_t code = 0;
    std::uint32_t addressLow = 0;
    std::uint32_t addressHigh = 0;
    std::uint32_t poisoned = 0;
};

TableWord LookupTableWord(SpirvEmitterState& state, const TableColumn& column, std::uint32_t offset, std::uint32_t header, bool dynamicHeader = false, std::uint32_t active = 0u) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto field = [&](std::uint32_t index) { return dynamicHeader ? TableMapAt(state, header, index) : LoadTableMap(state, ConstantU32(state, header + index)); };
    const auto mapStart = field(ImageTableAbi::TableMapStart);
    const auto keys = field(ImageTableAbi::TableKeyCount);
    const auto sizeLow = field(ImageTableAbi::TableSizeLow);
    const auto sizeHigh = field(ImageTableAbi::TableSizeHigh);
    const auto baseLow = field(ImageTableAbi::TableBaseLow);
    const auto baseHigh = field(ImageTableAbi::TableBaseHigh);
    const auto outsideCode = field(ImageTableAbi::TableOutsideCode);
    const auto tableFault = field(ImageTableAbi::TableFault);
    if (column.laneKey) {
        const auto isActive = Binary(state, spv::OpINotEqual, boolean, active, ConstantU32(state, 0u));
        const auto inMap = Binary(state, spv::OpULessThan, boolean, offset, keys);
        const auto mapped = LoadTableMap(state, Select(state, u32, inMap, Binary(state, spv::OpIAdd, u32, mapStart, offset), ConstantU32(state, 0u)));
        const auto loaded = Binary(state, spv::OpULessThan, boolean, offset, field(ImageTableAbi::TableRecordCount));
        const auto outside = Select(state, u32, loaded, ConstantU32(state, ImageTableAbi::PoisonCode(ImageTableAbi::OutsideSnapshotPoison)), ConstantU32(state, ImageTableAbi::NullCode));
        TableWord word;
        word.code = Select(state, u32, isActive, Select(state, u32, Binary(state, spv::OpINotEqual, boolean, tableFault, ConstantU32(state, 0u)), tableFault, Select(state, u32, inMap, mapped, outside)), ConstantU32(state, ImageTableAbi::NullCode));
        word.addressLow = baseLow;
        word.addressHigh = baseHigh;
        word.poisoned = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, word.code, ConstantU32(state, ImageTableAbi::PoisonFlag)), ConstantU32(state, 0u));
        return word;
    }
    const auto relative = Binary(state, spv::OpISub, u32, offset, ConstantU32(state, column.addend));
    const auto record = Binary(state, spv::OpUDiv, u32, relative, ConstantU32(state, column.stride));
    const auto remainder = Binary(state, spv::OpISub, u32, relative, Binary(state, spv::OpIMul, u32, record, ConstantU32(state, column.stride)));
    const auto aligned = Binary(state, spv::OpIEqual, boolean, remainder, ConstantU32(state, 0u));
    const auto inMap = Binary(state, spv::OpLogicalAnd, boolean, aligned, Binary(state, spv::OpULessThan, boolean, record, keys));
    const auto mapped = LoadTableMap(state, Select(state, u32, inMap, Binary(state, spv::OpIAdd, u32, mapStart, record), ConstantU32(state, 0u)));
    if (column.address) {
        TableWord word;
        word.code = Select(state, u32, Binary(state, spv::OpINotEqual, boolean, tableFault, ConstantU32(state, 0u)), tableFault, Select(state, u32, inMap, mapped, ConstantU32(state, ImageTableAbi::PoisonCode(ImageTableAbi::OutsideSnapshotPoison))));
        const auto immediate = column.offset & ~3u;
        const auto first = state.module.AllocateId();
        state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), first, baseLow, Binary(state, spv::OpBitwiseAnd, u32, offset, ConstantU32(state, ~3u)));
        const auto firstLow = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, firstLow, first, 0u);
        const auto firstCarry = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, firstCarry, first, 1u);
        const auto second = state.module.AllocateId();
        state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), second, firstLow, ConstantU32(state, immediate));
        word.addressLow = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, word.addressLow, second, 0u);
        const auto secondCarry = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, secondCarry, second, 1u);
        const auto extension = ConstantU32(state, (immediate & 0x80000000u) != 0u ? 0xffffffffu : 0u);
        word.addressHigh = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpIAdd, u32, baseHigh, extension), Binary(state, spv::OpIAdd, u32, firstCarry, secondCarry));
        word.poisoned = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, word.code, ConstantU32(state, ImageTableAbi::PoisonFlag)), ConstantU32(state, 0u));
        return word;
    }
    const auto dword = EmitScalarBufferDword(state, offset, ConstantU32(state, column.offset), sizeLow, sizeHigh);
    const auto outside = Select(state, u32, dword.inRange, ConstantU32(state, ImageTableAbi::PoisonCode(ImageTableAbi::OutsideSnapshotPoison)), outsideCode);
    TableWord word;
    word.code = Select(state, u32, Binary(state, spv::OpINotEqual, boolean, tableFault, ConstantU32(state, 0u)), tableFault, Select(state, u32, inMap, mapped, outside));
    const auto low = state.module.AllocateId();
    state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), low, baseLow, dword.byte);
    const auto carry = state.module.AllocateId();
    word.addressLow = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, word.addressLow, low, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, u32, carry, low, 1u);
    word.addressHigh = Binary(state, spv::OpIAdd, u32, baseHigh, carry);
    word.poisoned = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, word.code, ConstantU32(state, ImageTableAbi::PoisonFlag)), ConstantU32(state, 0u));
    return word;
}

TableWord LookupTablePointer(SpirvEmitterState& state, std::uint32_t pointerLow, std::uint32_t pointerHigh, std::uint32_t tableHeader) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto field = [&](std::uint32_t offset) { return LoadTableMap(state, constant(tableHeader + offset)); };
    const auto both = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpLogicalAnd, boolean, left, right); };
    const auto mapStart = field(ImageTableAbi::TableMapStart);
    const auto storedCount = field(ImageTableAbi::TableKeyCount);
    const auto fault = field(ImageTableAbi::TableFault);
    const auto usable = both(Binary(state, spv::OpULessThanEqual, boolean, storedCount, constant(ImageTableAbi::MaxParentKeys)), Binary(state, spv::OpIEqual, boolean, fault, constant(0u)));
    const auto count = Select(state, u32, usable, storedCount, constant(0u));
    const auto recordAt = [&](std::uint32_t index) { return Binary(state, spv::OpIAdd, u32, mapStart, Binary(state, spv::OpIMul, u32, index, constant(ImageTableAbi::PointerRecordWords))); };
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto entryLabel = state.currentLabel;
    const auto lower = state.module.AllocateId();
    const auto upper = state.module.AllocateId();
    const auto newLower = state.module.AllocateId();
    const auto newUpper = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, lower, constant(0u), entryLabel, newLower, continuation);
    state.module.AddFunction(spv::OpPhi, u32, upper, count, entryLabel, newUpper, continuation);
    const auto search = Binary(state, spv::OpULessThan, boolean, lower, upper);
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, search, body, merge);
    EmitLabel(state, body);
    const auto midpoint = Binary(state, spv::OpIAdd, u32, lower, Binary(state, spv::OpShiftRightLogical, u32, Binary(state, spv::OpISub, u32, upper, lower), constant(1u)));
    const auto record = recordAt(midpoint);
    const auto low = TableMapAt(state, record, 0u);
    const auto high = TableMapAt(state, record, 1u);
    const auto less = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpULessThan, boolean, high, pointerHigh), both(Binary(state, spv::OpIEqual, boolean, high, pointerHigh), Binary(state, spv::OpULessThan, boolean, low, pointerLow)));
    state.module.AddFunction(spv::OpSelect, u32, newLower, less, Binary(state, spv::OpIAdd, u32, midpoint, constant(1u)), lower);
    state.module.AddFunction(spv::OpSelect, u32, newUpper, less, upper, midpoint);
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    const auto inBounds = Binary(state, spv::OpULessThan, boolean, lower, count);
    const auto selected = Select(state, u32, inBounds, recordAt(lower), constant(tableHeader));
    const auto same = both(Binary(state, spv::OpIEqual, boolean, TableMapAt(state, selected, 0u), pointerLow), Binary(state, spv::OpIEqual, boolean, TableMapAt(state, selected, 1u), pointerHigh));
    const auto nullPointer = both(Binary(state, spv::OpIEqual, boolean, pointerLow, constant(0u)), Binary(state, spv::OpIEqual, boolean, pointerHigh, constant(0u)));
    const auto missing = Select(state, u32, nullPointer, field(ImageTableAbi::TableOutsideCode), constant(ImageTableAbi::PoisonCode(ImageTableAbi::OutsideSnapshotPoison)));
    const auto code = Select(state, u32, both(inBounds, same), TableMapAt(state, selected, 2u), missing);
    TableWord word;
    word.code = Select(state, u32, Binary(state, spv::OpINotEqual, boolean, fault, constant(0u)), fault, code);
    word.addressLow = pointerLow;
    word.addressHigh = pointerHigh;
    word.poisoned = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, word.code, constant(ImageTableAbi::PoisonFlag)), constant(0u));
    return word;
}

TableWord EmitTableWord(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t source, std::uint32_t table, std::size_t argument) {
    auto& state = ctx.state;
    const IrValue* handle = inst.Argument(argument)->Resolve();
    const auto& sources = state.program.Resources().descriptorSources;
    if (handle->ArgumentCount() == 0u || source >= sources.size() || !sources[source].tableColumn.has_value()) ctx.Fail(inst, "has an image table handle without its column");
    const auto& column = *sources[source].tableColumn;
    if (column.dynamic) ctx.Fail(inst, "reads a descriptor whose address is known only at run time outside the bindless heap");
    const auto offset = ctx.Def(handle->Argument(0));
    const auto header = ImageTableAbi::TableHeader(table);
    std::uint32_t active = 0u;
    if (column.laneKey) {
        if (handle->ArgumentCount() < 2u) ctx.Fail(inst, "has a lane image table handle without its descriptor-load predicate");
        active = ctx.Def(handle->Argument(1));
    }
    const auto& parent = sources.at(column.heapSource).tableColumn;
    if (!parent.has_value() && column.pointerKeyed) {
        if (!column.indirect || handle->ArgumentCount() < 3u) ctx.Fail(inst, "has a pointer-keyed image table without its pointer");
        return LookupTablePointer(state, ctx.Def(handle->Argument(1)), ctx.Def(handle->Argument(2)), header);
    }
    if (!parent.has_value()) return LookupTableWord(state, column, offset, header, false, active);
    if (!parent->buffer || !parent->indirect || handle->ArgumentCount() < 3u) ctx.Fail(inst, "has a nested image table without its buffer pointer");
    const auto root = LookupTablePointer(state, ctx.Def(handle->Argument(1)), ctx.Def(handle->Argument(2)), header);
    const auto u32 = TypeU32(state);
    const auto childHeader = Select(state, u32, root.poisoned, ConstantU32(state, header), root.code);
    auto word = LookupTableWord(state, column, offset, childHeader, true, active);
    word.code = Select(state, u32, root.poisoned, root.code, word.code);
    word.addressLow = Select(state, u32, root.poisoned, root.addressLow, word.addressLow);
    word.addressHigh = Select(state, u32, root.poisoned, root.addressHigh, word.addressHigh);
    word.poisoned = Binary(state, spv::OpLogicalOr, TypeBool(state), root.poisoned, word.poisoned);
    return word;
}

void EmitTableFault(SpirvValueEmitContext& ctx, const IrValue& inst, const TableWord& word, std::uint32_t poison, std::uint32_t condition) {
    auto& state = ctx.state;
    EmitIfCondition(state, condition, [&] {
        RecordBdaFaultWords(state, word.addressLow, word.addressHigh, Binary(state, spv::OpBitwiseAnd, TypeU32(state), poison, ConstantU32(state, ~ImageTableAbi::PoisonFlag)), ConstantU32(state, inst.Flags<MemoryFlags>().pc), BdaAbi::FaultReason::ImageTable);
    });
}

std::uint32_t ZeroResult(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    switch (inst.Type()) {
        case IrType::U32: return ConstantU32(state, 0u);
        case IrType::U64: return ConstantU64(state, 0u);
        case IrType::U32x4: return ConstantU32CompositeZero(state, 4u);
        default: break;
    }
    ctx.Fail(inst, "has no zero result for an image table access");
}

struct TableAccessResult {
    std::uint32_t valid = 0;
    std::uint32_t flags = 0;
    bool unsupported = false;
};

TableAccessResult EmitTableAccess(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& memory, const ImageResource& base, bool tableSampler) {
    auto& state = ctx.state;
    if (state.tableMapVariable == 0 || state.faultBufferVariable == 0) ctx.Fail(inst, "reads an image table without its map or fault buffer");
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto both = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpLogicalAnd, boolean, left, right); };
    const auto negate = [&](std::uint32_t value) { return Unary(state, spv::OpLogicalNot, boolean, value); };
    const auto flagged = [&](std::uint32_t value) { return Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, value, ConstantU32(state, ImageTableAbi::PoisonFlag)), ConstantU32(state, 0u)); };
    const auto exec = ctx.Arg(inst, inst.ArgumentCount() - 1u);
    const IrValue* handle = inst.ArgumentCount() > 0u ? inst.Argument(0)->Resolve() : nullptr;
    std::uint32_t active = ConstantU32(state, 1u);
    std::uint32_t observed = ConstantU32(state, 1u);
    if (base.table != NoTable && base.source < state.program.Resources().descriptorSources.size()) {
        const auto& source = state.program.Resources().descriptorSources[base.source];
        if (source.tableColumn.has_value() && source.tableColumn->laneKey && handle != nullptr && handle->ArgumentCount() > 1u) {
            active = ctx.Def(handle->Argument(1));
            if (handle->ArgumentCount() > 2u) observed = ctx.Def(handle->Argument(2));
        }
    }
    const auto activeBool = Binary(state, spv::OpINotEqual, boolean, active, ConstantU32(state, 0u));
    const auto observedBool = Binary(state, spv::OpINotEqual, boolean, observed, ConstantU32(state, 0u));
    const auto faultBool = both(activeBool, observedBool);
    const bool mergeFaults = state.sharesReadSites;
    const auto emitOneFault = [&](const TableWord& word, std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> checks, std::uint32_t guard) {
        auto failed = ConstantBool(state, false);
        auto code = ConstantU32(state, 0u);
        for (auto check = std::rbegin(checks); check != std::rend(checks); ++check) {
            failed = Binary(state, spv::OpLogicalOr, boolean, check->first, failed);
            code = Select(state, u32, check->first, check->second, code);
        }
        EmitTableFault(ctx, inst, word, code, both(guard, failed));
    };
    TableAccessResult result;
    result.valid = ConstantBool(state, true);
    auto live = ConstantBool(state, true);
    state.tableAccess = {};
    if (base.table != NoTable) {
        const auto word = EmitTableWord(ctx, inst, base.source, base.table, 0u);
        const bool unsupported = base.tableOperation == TableOperation::Unsupported || state.program.Info().runtimeImageModes.at(memory.resource).empty();
        if (!mergeFaults || unsupported) EmitTableFault(ctx, inst, word, word.code, both(both(exec, faultBool), word.poisoned));
        if (unsupported) {
            if (inst.Type() != IrType::Void) ctx.Define(inst, ZeroResult(ctx, inst));
            result.unsupported = true;
            return result;
        }
        const auto selected = both(Binary(state, spv::OpINotEqual, boolean, word.code, ConstantU32(state, ImageTableAbi::NullCode)), negate(word.poisoned));
        const auto record = Select(state, u32, selected, word.code, ConstantU32(state, 0u));
        const auto flags = TableMapAt(state, record, ImageTableAbi::ImageRecordFlags);
        const auto dword3 = TableMapAt(state, record, ImageTableAbi::ImageRecordDword3);
        const auto element = TableMapAt(state, record, ImageTableAbi::ImageRecordElement);
        const auto rejected = both(selected, flagged(flags));
        if (!mergeFaults) EmitTableFault(ctx, inst, word, flags, both(both(exec, faultBool), rejected));
        const auto inBounds = Binary(state, spv::OpULessThan, boolean, element, LoadTableMap(state, ConstantU32(state, ImageTableAbi::HeaderElementCount)));
        const auto outside = both(both(selected, negate(rejected)), negate(inBounds));
        if (!mergeFaults) EmitTableFault(ctx, inst, word, ConstantU32(state, ImageTableAbi::OutsideSnapshotPoison), both(both(exec, faultBool), outside));
        const auto checked = both(both(selected, negate(rejected)), inBounds);
        const auto faults = LoadTableMap(state, ConstantU32(state, ImageTableAbi::HeaderElementFaults));
        const auto driverFault = LoadTableMap(state, Select(state, u32, checked, Binary(state, spv::OpIAdd, u32, faults, element), ConstantU32(state, 0u)));
        const auto driverRejected = both(checked, flagged(driverFault));
        if (!mergeFaults) EmitTableFault(ctx, inst, word, driverFault, both(both(exec, faultBool), driverRejected));
        else emitOneFault(word, {{word.poisoned, word.code}, {rejected, flags}, {outside, ConstantU32(state, ImageTableAbi::OutsideSnapshotPoison)}, {driverRejected, driverFault}}, both(exec, faultBool));
        result.valid = both(checked, negate(driverRejected));
        result.flags = flags;
        live = selected;
        state.tableAccess.element = Binary(state, spv::OpIAdd, u32, LoadTableMap(state, ConstantU32(state, ImageTableAbi::HeaderElementBase)), element);
        const auto& sources = state.program.Resources().descriptorSources;
        state.tableAccess.uniform = base.source < sources.size() && sources[base.source].tableColumn.has_value() && sources[base.source].tableColumn->selected;
        if (!state.tableAccess.uniform) DecorateTableNonUniform(state, state.tableAccess.element);
        state.tableAccess.dword3 = dword3;
        if (inst.Opcode() == IrOpcode::ImageQueryDimensions || inst.Opcode() == IrOpcode::ImageRead) state.tableAccess.ownExtent = driverFault;
        const bool swizzled = inst.Opcode() != IrOpcode::ImageQueryDimensions && inst.Opcode() != IrOpcode::ImageQueryLod && ImageOpcodeInfoOf(inst.Opcode()).access != ImageAccess::Atomic;
        for (std::uint32_t component = 0u; swizzled && component < state.tableAccess.swizzle.size(); ++component) {
            const auto selector = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, dword3, ConstantU32(state, component * 3u)), ConstantU32(state, 7u));
            state.tableAccess.swizzle[component] = DecodeSwizzleSelector(state, selector);
        }
    }
    if (tableSampler) {
        const auto& sampler = state.program.Info().samplers.at(memory.sampler);
        const auto word = EmitTableWord(ctx, inst, sampler.source, sampler.table, 1u);
        if (!mergeFaults) EmitTableFault(ctx, inst, word, word.code, both(both(exec, both(live, observedBool)), word.poisoned));
        const auto selected = negate(word.poisoned);
        const auto record = Select(state, u32, selected, word.code, ConstantU32(state, 0u));
        const auto flags = TableMapAt(state, record, ImageTableAbi::SamplerRecordFlags);
        const auto element = TableMapAt(state, record, ImageTableAbi::SamplerRecordElement);
        const auto rejected = both(selected, flagged(flags));
        if (!mergeFaults) EmitTableFault(ctx, inst, word, flags, both(both(exec, both(live, observedBool)), rejected));
        const auto hasIntegerBorder = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, flags, ConstantU32(state, ImageTableAbi::SamplerHasIntegerBorderFlag)), ConstantU32(state, 0u));
        const auto entryElements = Select(state, u32, hasIntegerBorder, ConstantU32(state, ImageTableAbi::SamplerBorderEntryElements), ConstantU32(state, ImageTableAbi::SamplerEntryElements));
        const auto end = Binary(state, spv::OpIAdd, u32, element, entryElements);
        const auto inBounds = Binary(state, spv::OpULessThanEqual, boolean, end, LoadTableMap(state, ConstantU32(state, ImageTableAbi::HeaderSamplerCount)));
        const auto outside = both(both(selected, negate(rejected)), negate(inBounds));
        if (!mergeFaults) EmitTableFault(ctx, inst, word, ConstantU32(state, ImageTableAbi::OutsideSnapshotPoison), both(both(exec, both(live, observedBool)), outside));
        const auto checked = both(both(selected, negate(rejected)), inBounds);
        const auto driverFault = LoadTableMap(state, Select(state, u32, checked, Binary(state, spv::OpIAdd, u32, LoadTableMap(state, ConstantU32(state, ImageTableAbi::HeaderSamplerFaults)), element), ConstantU32(state, 0u)));
        const auto driverRejected = both(checked, flagged(driverFault));
        if (!mergeFaults) EmitTableFault(ctx, inst, word, driverFault, both(both(exec, both(live, observedBool)), driverRejected));
        else emitOneFault(word, {{word.poisoned, word.code}, {rejected, flags}, {outside, ConstantU32(state, ImageTableAbi::OutsideSnapshotPoison)}, {driverRejected, driverFault}}, both(exec, both(live, observedBool)));
        result.valid = both(result.valid, both(checked, negate(driverRejected)));
        state.tableAccess.samplerElement = element;
        state.tableAccess.samplerHasIntegerBorder = hasIntegerBorder;
        DecorateTableNonUniform(state, state.tableAccess.samplerElement);
    }
    state.tableAccess.active = true;
    return result;
}

constexpr std::uint32_t BindlessOk = 0u;
constexpr std::uint32_t BindlessNull = 1u;
constexpr std::uint32_t BindlessMiss = 2u;
constexpr std::uint32_t BindlessRefused = 3u;
constexpr std::uint32_t BindlessSlow = 4u;
constexpr std::uint32_t BindlessStatusShift = 24u;
constexpr std::uint32_t BindlessSamplerRejected = 0x100u;

struct BindlessColumn {
    const TableColumn* column = nullptr;
    const IrValue* offset = nullptr;
    std::vector<const IrValue*> heap;
};

BindlessColumn BindlessColumnOf(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t source, std::size_t argument, std::uint32_t width) {
    const auto& sources = ctx.state.program.Resources().descriptorSources;
    const IrValue* handle = inst.Argument(argument)->Resolve();
    if (source >= sources.size() || !sources[source].tableColumn.has_value()) ctx.Fail(inst, "has a bindless table handle without its column");
    const auto& column = *sources[source].tableColumn;
    if (column.heapSource >= sources.size()) ctx.Fail(inst, "has a bindless table column without its heap source");
    const auto& kept = ctx.state.program.Metadata().bindlessHandleWords;
    const auto words = kept.find(handle);
    const auto heapWords = column.dynamic ? (column.address ? 2u : 4u) : sources[column.heapSource].dwordCount;
    if (handle->ArgumentCount() != width || words == kept.end() || words->second.size() != heapWords) ctx.Fail(inst, "has a bindless table handle without its local heap dwords");
    BindlessColumn found{&column, handle->Argument(0), {}};
    for (const auto* reference : words->second) found.heap.push_back(reference->Argument(0));
    return found;
}

std::array<const IrValue*, 4> BindlessDirectSampler(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const IrValue* handle = inst.Argument(1)->Resolve();
    const auto& kept = ctx.state.program.Metadata().bindlessHandleWords;
    const auto words = kept.find(handle);
    if (handle->Opcode() != IrOpcode::GetSamplerResource || words == kept.end() || words->second.size() != 4u) ctx.Fail(inst, "has a bindless direct sampler handle without its canonical S# dwords");
    return {words->second[0]->Argument(0), words->second[1]->Argument(0), words->second[2]->Argument(0), words->second[3]->Argument(0)};
}

std::uint32_t BindlessWide(SpirvEmitterState& state, std::uint32_t value) {
    return Unary(state, spv::OpUConvert, TypeScalarU64(state), value);
}

std::uint32_t BindlessPair(SpirvEmitterState& state, std::uint32_t low, std::uint32_t high) {
    const auto u64 = TypeScalarU64(state);
    return Binary(state, spv::OpBitwiseOr, u64, BindlessWide(state, low), Binary(state, spv::OpShiftLeftLogical, u64, BindlessWide(state, high), BdaConstant(state, 32u)));
}

std::uint32_t BindlessLow(SpirvEmitterState& state, std::uint32_t value) {
    return Unary(state, spv::OpUConvert, TypeU32(state), value);
}

std::uint32_t BindlessHigh(SpirvEmitterState& state, std::uint32_t value) {
    return Unary(state, spv::OpUConvert, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeScalarU64(state), value, BdaConstant(state, 32u)));
}

std::uint32_t BindlessAddWrapping(SpirvEmitterState& state, std::uint32_t address, std::uint32_t addend, std::uint32_t& wrapped) {
    const auto boolean = TypeBool(state);
    const auto sum = Binary(state, spv::OpIAdd, TypeScalarU64(state), address, addend);
    wrapped = Binary(state, spv::OpLogicalOr, boolean, wrapped, Binary(state, spv::OpULessThan, boolean, sum, address));
    return sum;
}

std::uint32_t BindlessDwordBase(SpirvEmitterState& state, std::uint32_t pointer) {
    return Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), pointer, BdaConstant(state, ~std::uint64_t{3u}));
}

std::uint32_t BindlessAddSignedWrapping(SpirvEmitterState& state, std::uint32_t address, std::uint32_t immediate, std::uint32_t& wrapped) {
    const auto delta = static_cast<std::int32_t>(immediate & ~3u);
    if (delta == 0) return address;
    if (delta > 0) return BindlessAddWrapping(state, address, BdaConstant(state, static_cast<std::uint64_t>(delta)), wrapped);
    const auto boolean = TypeBool(state);
    const auto magnitude = BdaConstant(state, static_cast<std::uint64_t>(-static_cast<std::int64_t>(delta)));
    wrapped = Binary(state, spv::OpLogicalOr, boolean, wrapped, Binary(state, spv::OpUGreaterThan, boolean, magnitude, address));
    return Binary(state, spv::OpISub, TypeScalarU64(state), address, magnitude);
}

std::uint32_t BindlessMin(SpirvEmitterState& state, std::uint32_t left, std::uint32_t right) {
    return Select(state, TypeScalarU64(state), Binary(state, spv::OpULessThan, TypeBool(state), left, right), left, right);
}

struct BindlessAddress {
    std::uint32_t address = 0;
    std::uint32_t count = 0;
    std::uint32_t invalid = 0;
    std::uint32_t base = 0;
    std::uint32_t unreadable = 0;
    std::uint32_t rejected = 0;
};

std::uint32_t BindlessPhysicalLoad(SpirvEmitterState& state, std::uint32_t base, std::uint32_t word);

BindlessAddress EmitBindlessAddress(SpirvValueEmitContext& ctx, const IrValue& inst, const BindlessColumn& column, bool recording) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto& info = *column.column;
    const auto& heap = column.heap;
    const auto word = [&](std::uint32_t index) { return ctx.Def(heap[index]); };
    const auto offset = ctx.Def(column.offset);
    const auto dwords = BdaConstant(state, info.dwordCount);
    const auto carried = info.foldedCarry == 0u ? ConstantBool(state, false)
        : Binary(state, spv::OpLogicalAnd, boolean,
                 Binary(state, spv::OpUGreaterThanEqual, boolean, offset, ConstantU32(state, info.foldedAddend)),
                 Binary(state, spv::OpUGreaterThan, boolean, offset, ConstantU32(state, 0xffffffffu - info.foldedCarry)));
    if (info.address) {
        if (heap.size() != 2u) ctx.Fail(inst, "has a bindless pointer column without its two address dwords");
        auto wrapped = ConstantBool(state, false);
        auto address = BindlessAddWrapping(state, BindlessDwordBase(state, BindlessPair(state, word(0), word(1))), BindlessWide(state, Binary(state, spv::OpBitwiseAnd, u32, offset, ConstantU32(state, ~3u))), wrapped);
        address = BindlessAddSignedWrapping(state, address, info.offset, wrapped);
        const auto invalid = Binary(state, spv::OpLogicalOr, boolean, carried, wrapped);
        const auto count = Select(state, u32, invalid, ConstantU32(state, 0u), ConstantU32(state, info.dwordCount));
        return {address, count, invalid, address, 0u, invalid};
    }
    if (heap.size() != 4u) ctx.Fail(inst, "has a bindless buffer column without its four V# dwords");
    const auto base = Binary(state, spv::OpBitwiseAnd, u64, BindlessPair(state, word(0), word(1)), BdaConstant(state, ImageTableAbi::ScalarBufferBase(0xffffffffffffull)));
    const auto stride = EmitBitFieldUExtract(state, word(1), ConstantU32(state, 16u), ConstantU32(state, 14u));
    const auto records = BindlessWide(state, word(2));
    const auto size = Select(state, u64, Binary(state, spv::OpIEqual, boolean, stride, ConstantU32(state, 0u)), records, Binary(state, spv::OpIMul, u64, BindlessWide(state, stride), records));
    const auto invalidDescriptor = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpShiftRightLogical, u32, word(3), ConstantU32(state, 30u)), ConstantU32(state, 0u));
    const auto invalid = Binary(state, spv::OpLogicalOr, boolean, invalidDescriptor, carried);
    const auto inRange = [&](std::uint32_t immediate) {
        const auto start = Binary(state, spv::OpIAdd, u64, BindlessWide(state, Binary(state, spv::OpBitwiseAnd, u32, offset, ConstantU32(state, ~3u))), BdaConstant(state, immediate & ~3u));
        const auto limit = BdaConstant(state, 0xffffffffull);
        const auto carried = Select(state, u64, Binary(state, spv::OpULessThanEqual, boolean, start, limit), Binary(state, spv::OpIAdd, u64, Binary(state, spv::OpShiftRightLogical, u64, Binary(state, spv::OpISub, u64, limit, start), BdaConstant(state, 2u)), BdaConstant(state, 1u)), BdaConstant(state, 0u));
        const auto end = Binary(state, spv::OpIAdd, u64, start, BdaConstant(state, 4u));
        const auto sized = Select(state, u64, Binary(state, spv::OpUGreaterThanEqual, boolean, size, end), Binary(state, spv::OpIAdd, u64, Binary(state, spv::OpShiftRightLogical, u64, Binary(state, spv::OpISub, u64, size, end), BdaConstant(state, 2u)), BdaConstant(state, 1u)), BdaConstant(state, 0u));
        return std::pair{start, BindlessMin(state, carried, sized)};
    };
    if (!info.indirect) {
        const auto [aligned, count] = inRange(info.offset);
        const auto clamped = Select(state, u64, invalid, BdaConstant(state, 0u), BindlessMin(state, count, dwords));
        return {Binary(state, spv::OpIAdd, u64, base, aligned), BindlessLow(state, clamped), invalid, base, 0u, invalid};
    }
    const auto [aligned, count] = inRange(info.offset);
    const auto readable = Binary(state, spv::OpLogicalAnd, boolean, Unary(state, spv::OpLogicalNot, boolean, invalid), Binary(state, spv::OpUGreaterThanEqual, boolean, count, BdaConstant(state, 2u)));
    const auto uvec2 = TypeU32Vector(state, 2u);
    const auto zeroPair = state.module.Constant(spv::OpConstantComposite, uvec2, ConstantU32(state, 0u), ConstantU32(state, 0u));
    auto read = readable;
    auto wrapped = ConstantBool(state, false);
    const auto readPointer = [&](std::uint32_t at) {
        const auto inBounds = Unary(state, spv::OpLogicalNot, boolean, wrapped);
        if (recording) {
            return EmitValueOrDefaultIfCondition(state, Binary(state, spv::OpLogicalAnd, boolean, readable, inBounds), uvec2, zeroPair, [&] {
                const auto words = EmitBdaDwordReads(ctx, inst, at, 0u, 2u, true);
                const auto value = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, uvec2, value, words[0], words[1]);
                return value;
            });
        }
        if (state.bdaProbeFunction == 0u) {
            read = ConstantBool(state, false);
            return zeroPair;
        }
        read = Binary(state, spv::OpLogicalAnd, boolean, read, inBounds);
        const auto physical = EmitValueOrDefaultIfCondition(state, read, u64, BdaConstant(state, 0u), [&] {
            const auto found = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, u64, found, state.bdaProbeFunction, at, ConstantU32(state, 8u), ConstantU32(state, inst.Flags<MemoryFlags>().pc));
            return found;
        });
        const auto aligned = Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u64, physical, BdaConstant(state, 3u)), BdaConstant(state, 0u));
        read = Binary(state, spv::OpLogicalAnd, boolean, read, Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpINotEqual, boolean, physical, BdaConstant(state, 0u)), aligned));
        return EmitValueOrDefaultIfCondition(state, read, uvec2, zeroPair, [&] {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, uvec2, value, BindlessPhysicalLoad(state, physical, ConstantU32(state, 0u)), BindlessPhysicalLoad(state, physical, ConstantU32(state, 1u)));
            return value;
        });
    };
    auto pair = readPointer(Binary(state, spv::OpIAdd, u64, base, aligned));
    const auto part = [&](std::uint32_t index) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, value, pair, index);
        return value;
    };
    const auto addLink = [&](std::uint32_t from, std::uint32_t offset, std::uint32_t immediate) {
        auto linkWrapped = ConstantBool(state, false);
        const auto sum = BindlessAddSignedWrapping(state, BindlessAddWrapping(state, BindlessDwordBase(state, from), BdaConstant(state, offset & ~3u), linkWrapped), immediate, linkWrapped);
        if (!recording) linkWrapped = Binary(state, spv::OpLogicalAnd, boolean, read, linkWrapped);
        wrapped = Binary(state, spv::OpLogicalOr, boolean, wrapped, linkWrapped);
        return sum;
    };
    auto address = BindlessPair(state, part(0u), part(1u));
    for (const auto& hop : info.pointerHops) {
        pair = readPointer(addLink(address, hop.offset, hop.immediate));
        address = BindlessPair(state, part(0u), part(1u));
    }
    address = addLink(address, info.indirectOffset, info.indirectImmediate);
    const auto inBounds = Unary(state, spv::OpLogicalNot, boolean, wrapped);
    const auto unreadable = recording ? 0u : Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpLogicalAnd, boolean, readable, inBounds), Unary(state, spv::OpLogicalNot, boolean, read));
    const auto counted = Binary(state, spv::OpLogicalAnd, boolean, read, inBounds);
    const auto rejected = Binary(state, spv::OpLogicalOr, boolean, invalid, Binary(state, spv::OpLogicalAnd, boolean, readable, wrapped));
    return {address, Select(state, u32, counted, ConstantU32(state, info.dwordCount), ConstantU32(state, 0u)), rejected, base, unreadable, Unary(state, spv::OpLogicalNot, boolean, counted)};
}

std::uint32_t BindlessSamplerClass(const SpirvEmitterState& state, const MemoryInfo& memory, const IrValue& inst) {
    if (!ImageOpcodeInfoOf(inst.Opcode()).needsSampler) return BindlessImageAbi::NoSamplerClass;
    const auto& samplers = state.program.Info().samplers;
    if (memory.sampler >= samplers.size()) return BindlessImageAbi::NoSamplerClass;
    return samplers[memory.sampler].table != NoTable ? BindlessImageAbi::TableSamplerClass : BindlessImageAbi::DirectSamplerClass;
}

struct BindlessInputs {
    std::vector<std::uint32_t> scalars;
    std::vector<const IrValue*> values;
    bool indirect = false;
};

BindlessInputs BindlessInputsOf(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& memory) {
    auto& state = ctx.state;
    const auto& info = state.program.Info();
    BindlessInputs inputs;
    const auto column = [&](std::uint32_t source, std::size_t argument, std::uint32_t width) {
        const auto found = BindlessColumnOf(ctx, inst, source, argument, width);
        inputs.indirect = inputs.indirect || found.column->indirect;
        inputs.scalars.push_back(source);
        inputs.values.push_back(found.offset);
        inputs.values.insert(inputs.values.end(), found.heap.begin(), found.heap.end());
    };
    inputs.scalars.push_back(memory.resource);
    column(info.images.at(memory.resource).source, 0u, 8u);
    const auto samplerClass = BindlessSamplerClass(state, memory, inst);
    inputs.scalars.push_back(samplerClass);
    if (samplerClass == BindlessImageAbi::TableSamplerClass) {
        column(info.samplers.at(memory.sampler).source, 1u, 4u);
    } else if (samplerClass == BindlessImageAbi::DirectSamplerClass) {
        for (const auto* word : BindlessDirectSampler(ctx, inst)) inputs.values.push_back(word);
    }
    return inputs;
}

std::vector<std::uint32_t> BindlessKeyOf(SpirvValueEmitContext& ctx, const BindlessInputs& inputs) {
    auto key = inputs.scalars;
    for (const auto* value : inputs.values) key.push_back(ctx.Def(value));
    return key;
}

std::uint32_t BindlessVector(SpirvEmitterState& state, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w) {
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), value, x, y, z, w);
    return value;
}

std::uint32_t BindlessExtract(SpirvEmitterState& state, std::uint32_t vector, std::uint32_t index) {
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, vector, index);
    return value;
}

struct BindlessArguments {
    SpirvBindlessProbe probe;
    std::uint32_t addressed = 0;
};

BindlessArguments EmitBindlessArguments(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& memory, bool recording) {
    auto& state = ctx.state;
    const auto& info = state.program.Info();
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto image = EmitBindlessAddress(ctx, inst, BindlessColumnOf(ctx, inst, info.images.at(memory.resource).source, 0u, 8u), recording);
    const auto samplerClass = BindlessSamplerClass(state, memory, inst);
    auto samplerAddress = BdaConstant(state, 0u);
    auto samplerCount = ConstantU32(state, 0u);
    auto samplerWords = ConstantU32CompositeZero(state, 4u);
    std::uint32_t samplerInvalid = 0u;
    std::uint32_t samplerBase = 0u;
    std::uint32_t samplerUnreadable = 0u;
    std::uint32_t samplerRejected = 0u;
    std::uint32_t addressed = 0u;
    if (samplerClass == BindlessImageAbi::TableSamplerClass) {
        const auto sampler = EmitBindlessAddress(ctx, inst, BindlessColumnOf(ctx, inst, info.samplers.at(memory.sampler).source, 1u, 4u), recording);
        samplerAddress = sampler.address;
        samplerCount = sampler.count;
        samplerInvalid = sampler.invalid;
        samplerBase = sampler.base;
        samplerUnreadable = sampler.unreadable;
        samplerRejected = sampler.rejected;
        addressed = 1u;
    } else if (samplerClass == BindlessImageAbi::DirectSamplerClass) {
        const auto words = BindlessDirectSampler(ctx, inst);
        const auto raw0 = ctx.Def(words[0]);
        const auto reduction = Binary(state, spv::OpBitwiseAnd, u32, raw0, ConstantU32(state, 3u << 29u));
        const auto word0 = Select(state, u32, Binary(state, spv::OpIEqual, boolean, reduction, ConstantU32(state, 3u << 29u)), Binary(state, spv::OpBitwiseAnd, u32, raw0, ConstantU32(state, ~(3u << 29u))), raw0);
        samplerWords = BindlessVector(state, word0, ctx.Def(words[1]), ctx.Def(words[2]), ctx.Def(words[3]));
    }
    const auto id = ResourceMaterializer::BindlessInterfaceId(info.images.at(memory.resource), info.runtimeImageModes.at(memory.resource));
    auto counts = Binary(state, spv::OpBitwiseOr, u32, image.count, Binary(state, spv::OpShiftLeftLogical, u32, samplerCount, ConstantU32(state, 4u)));
    if (samplerRejected != 0u) counts = Binary(state, spv::OpBitwiseOr, u32, counts, Select(state, u32, samplerRejected, ConstantU32(state, BindlessSamplerRejected), ConstantU32(state, 0u)));
    SpirvBindlessProbe probe;
    probe.image = image.address;
    probe.sampler = samplerAddress;
    probe.samplerWords = samplerWords;
    probe.extra = BindlessVector(state, ConstantU32(state, static_cast<std::uint32_t>(id)), ConstantU32(state, static_cast<std::uint32_t>(id >> 32u)), ConstantU32(state, samplerClass), counts);
    probe.invalid = image.invalid;
    probe.base = image.base;
    if (samplerInvalid != 0u) {
        const auto imageInvalid = image.invalid != 0u ? image.invalid : ConstantBool(state, false);
        probe.invalid = Binary(state, spv::OpLogicalOr, boolean, imageInvalid, samplerInvalid);
        probe.base = Select(state, TypeScalarU64(state), imageInvalid, image.base, samplerBase);
    }
    probe.unreadable = image.unreadable;
    probe.samplerUnreadable = samplerUnreadable;
    return {probe, addressed};
}

SpirvBindlessProbe EmitBindlessProbe(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& memory) {
    auto& state = ctx.state;
    const auto uvec4 = TypeU32Vector(state, 4u);
    auto [probe, addressed] = EmitBindlessArguments(ctx, inst, memory, false);
    probe.result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, uvec4, probe.result, state.bindlessProbeFunctions[addressed], probe.image, probe.sampler, probe.samplerWords, probe.extra, ConstantU32(state, 0u), ConstantBool(state, false));
    return probe;
}

bool BindlessDominates(const SpirvEmitterState& state, const IrBlock* dominator, const IrBlock* block);

SpirvBindlessProbe BindlessProbeFor(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& memory) {
    auto& state = ctx.state;
    if (!state.reuseBindlessProbes) return EmitBindlessProbe(ctx, inst, memory);
    const auto key = BindlessKeyOf(ctx, BindlessInputsOf(ctx, inst, memory));
    if (const auto found = state.bindlessHoisted.find(key); found != state.bindlessHoisted.end()) {
        for (const auto& [block, probe] : found->second) {
            if (BindlessDominates(state, block, state.currentBlock)) return probe;
        }
    }
    if (state.bindlessProbeBlock != state.currentBlock) {
        state.bindlessBlockProbes.clear();
        state.bindlessProbeBlock = state.currentBlock;
    }
    if (const auto found = state.bindlessBlockProbes.find(key); found != state.bindlessBlockProbes.end()) return found->second;
    return state.bindlessBlockProbes.emplace(key, EmitBindlessProbe(ctx, inst, memory)).first->second;
}

struct BindlessAccess {
    std::uint32_t valid = 0;
    std::uint32_t selector = 0;
};

BindlessAccess EmitBindlessAccess(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& memory) {
    auto& state = ctx.state;
    const auto addressed = BindlessSamplerClass(state, memory, inst) == BindlessImageAbi::TableSamplerClass ? 1u : 0u;
    if (state.bindlessProbeFunctions[addressed] == 0 || state.bindlessLookupFunctions[addressed] == 0 || state.faultBufferVariable == 0) ctx.Fail(inst, "reads a bindless image without its lookup functions or fault buffer");
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto uvec4 = TypeU32Vector(state, 4u);
    const auto probe = BindlessProbeFor(ctx, inst, memory);
    const auto exec = ctx.Arg(inst, inst.ArgumentCount() - 1u);
    const auto pc = ConstantU32(state, inst.Flags<MemoryFlags>().pc);
    const auto status = Binary(state, spv::OpShiftRightLogical, u32, BindlessExtract(state, probe.result, 0u), ConstantU32(state, BindlessStatusShift));
    auto unreadable = probe.unreadable;
    if (probe.samplerUnreadable != 0u) {
        const auto samplerNeeded = Binary(state, spv::OpLogicalAnd, boolean, probe.samplerUnreadable, Binary(state, spv::OpINotEqual, boolean, status, ConstantU32(state, BindlessNull)));
        unreadable = unreadable != 0u ? Binary(state, spv::OpLogicalOr, boolean, unreadable, samplerNeeded) : samplerNeeded;
    }
    auto redo = Binary(state, spv::OpLogicalAnd, boolean, exec, Binary(state, spv::OpUGreaterThanEqual, boolean, status, ConstantU32(state, BindlessMiss)));
    if (unreadable != 0u) redo = Binary(state, spv::OpLogicalAnd, boolean, redo, Unary(state, spv::OpLogicalNot, boolean, unreadable));
    auto result = EmitValueOrDefaultIfCondition(state, redo, uvec4, probe.result, [&] {
        const auto record = ConstantBool(state, true);
        const auto looked = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionCall, uvec4, looked, state.bindlessLookupFunctions[addressed], probe.image, probe.sampler, probe.samplerWords, probe.extra, pc, record);
        return looked;
    });
    if (unreadable != 0u) {
        result = EmitValueOrDefaultIfCondition(state, Binary(state, spv::OpLogicalAnd, boolean, exec, unreadable), uvec4, result, [&] {
            const auto read = EmitBindlessArguments(ctx, inst, memory, true).probe;
            const auto record = ConstantBool(state, true);
            const auto looked = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, uvec4, looked, state.bindlessLookupFunctions[addressed], read.image, read.sampler, read.samplerWords, read.extra, pc, record);
            return looked;
        });
    }
    if (probe.invalid != 0u) {
        EmitIfCondition(state, Binary(state, spv::OpLogicalAnd, boolean, exec, probe.invalid), [&] {
            RecordBdaFaultWords(state, BindlessLow(state, probe.base), BindlessHigh(state, probe.base), ConstantU32(state, 0u), pc, BdaAbi::FaultReason::InvalidDescriptor);
        });
    }
    const auto first = BindlessExtract(state, result, 0u);
    BindlessAccess access;
    access.valid = Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpShiftRightLogical, u32, first, ConstantU32(state, BindlessStatusShift)), ConstantU32(state, BindlessOk));
    access.selector = BindlessExtract(state, result, 1u);
    state.tableAccess = {};
    state.tableAccess.bindless = true;
    state.tableAccess.element = Binary(state, spv::OpBitwiseAnd, u32, first, ConstantU32(state, BindlessImageAbi::SlotMask));
    DecorateTableNonUniform(state, state.tableAccess.element);
    state.tableAccess.dword3 = BindlessExtract(state, result, 2u);
    const bool swizzled = inst.Opcode() != IrOpcode::ImageQueryDimensions && inst.Opcode() != IrOpcode::ImageQueryLod && ImageOpcodeInfoOf(inst.Opcode()).access != ImageAccess::Atomic;
    for (std::uint32_t component = 0u; swizzled && component < state.tableAccess.swizzle.size(); ++component) {
        const auto selector = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, state.tableAccess.dword3, ConstantU32(state, component * 3u)), ConstantU32(state, 7u));
        state.tableAccess.swizzle[component] = DecodeSwizzleSelector(state, selector);
    }
    if (BindlessSamplerClass(state, memory, inst) != BindlessImageAbi::NoSamplerClass) {
        state.tableAccess.samplerElement = BindlessExtract(state, result, 3u);
        DecorateTableNonUniform(state, state.tableAccess.samplerElement);
    }
    state.tableAccess.active = true;
    return access;
}

std::uint32_t BindlessHash(SpirvEmitterState& state, std::span<const std::uint32_t> key) {
    namespace Table = DeviceImageTableAbi;
    const auto u32 = TypeU32(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto rotate = [&](std::uint32_t value, std::uint32_t bits) {
        return Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftLeftLogical, u32, value, constant(bits)), Binary(state, spv::OpShiftRightLogical, u32, value, constant(32u - bits)));
    };
    auto hash = constant(Table::HashSeed);
    for (const auto word : key) {
        const auto mixed = Binary(state, spv::OpIMul, u32, rotate(Binary(state, spv::OpIMul, u32, word, constant(Table::HashC1)), 15u), constant(Table::HashC2));
        hash = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpIMul, u32, rotate(Binary(state, spv::OpBitwiseXor, u32, hash, mixed), 13u), constant(5u)), constant(Table::HashRound));
    }
    const auto shiftXor = [&](std::uint32_t value, std::uint32_t bits) { return Binary(state, spv::OpBitwiseXor, u32, value, Binary(state, spv::OpShiftRightLogical, u32, value, constant(bits))); };
    hash = Binary(state, spv::OpBitwiseXor, u32, hash, constant(Table::KeyWords * 4u));
    hash = Binary(state, spv::OpIMul, u32, shiftXor(hash, 16u), constant(Table::HashMix1));
    hash = Binary(state, spv::OpIMul, u32, shiftXor(hash, 13u), constant(Table::HashMix2));
    return shiftXor(hash, 16u);
}

std::uint32_t BindlessPhysicalPointer(SpirvEmitterState& state, std::uint32_t base, std::uint32_t word) {
    const auto pointer = state.module.AllocateId();
    const auto address = Binary(state, spv::OpIAdd, TypeScalarU64(state), base, BindlessWide(state, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), word, ConstantU32(state, 2u))));
    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, address);
    return pointer;
}

std::uint32_t BindlessPhysicalLoad(SpirvEmitterState& state, std::uint32_t base, std::uint32_t word) {
    base = BdaReadAddress(state, base, Binary(state, spv::OpINotEqual, TypeBool(state), base, BdaConstant(state, 0u)));
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, BindlessPhysicalPointer(state, base, word), spv::MemoryAccessAlignedMask, 4u);
    return value;
}

std::uint32_t BindlessHeaderWord(SpirvEmitterState& state, std::uint32_t index) {
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.bindlessHeaderVariable, ConstantU32(state, 0u), ConstantU32(state, index));
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
    return value;
}

std::uint32_t DefineBindlessLookup(SpirvEmitterState& state, bool full, bool addressed) {
    namespace Table = DeviceImageTableAbi;
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto uvec4 = TypeU32Vector(state, 4u);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto binary = [&](std::uint32_t op, std::uint32_t type, std::uint32_t left, std::uint32_t right) { return Binary(state, op, type, left, right); };
    const auto equal = [&](std::uint32_t left, std::uint32_t right) { return binary(spv::OpIEqual, boolean, left, right); };
    const auto both = [&](std::uint32_t left, std::uint32_t right) { return binary(spv::OpLogicalAnd, boolean, left, right); };
    const auto either = [&](std::uint32_t left, std::uint32_t right) { return binary(spv::OpLogicalOr, boolean, left, right); };
    const auto negate = [&](std::uint32_t value) { return Unary(state, spv::OpLogicalNot, boolean, value); };
    const auto load = [&](std::uint32_t variable, std::uint32_t type) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, type, value, variable);
        return value;
    };
    const auto function = state.module.AllocateId();
    state.module.AddName(function, std::string(full ? "bindless_lookup" : "bindless_probe") + (addressed ? "_table_sampler" : ""));
    state.module.AddFunction(spv::OpFunction, uvec4, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, uvec4, u64, u64, uvec4, uvec4, u32, boolean));
    const auto image = state.module.AllocateId();
    const auto sampler = state.module.AllocateId();
    const auto samplerParameter = state.module.AllocateId();
    const auto extra = state.module.AllocateId();
    const auto pc = state.module.AllocateId();
    const auto record = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u64, image);
    state.module.AddFunction(spv::OpFunctionParameter, u64, sampler);
    state.module.AddFunction(spv::OpFunctionParameter, uvec4, samplerParameter);
    state.module.AddFunction(spv::OpFunctionParameter, uvec4, extra);
    state.module.AddFunction(spv::OpFunctionParameter, u32, pc);
    state.module.AddFunction(spv::OpFunctionParameter, boolean, record);
    EmitLabel(state, state.module.AllocateId());
    const auto stepVariable = state.module.AllocateId();
    const auto doneVariable = state.module.AllocateId();
    const auto foundVariable = state.module.AllocateId();
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, u32), stepVariable, spv::StorageClassFunction);
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, boolean), doneVariable, spv::StorageClassFunction);
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, uvec4), foundVariable, spv::StorageClassFunction);
    const auto hashVariable = full ? state.module.AllocateId() : 0u;
    const auto claimVariable = full ? state.module.AllocateId() : 0u;
    const auto settledVariable = full ? state.module.AllocateId() : 0u;
    if (full) {
        state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, u32), hashVariable, spv::StorageClassFunction);
        state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, boolean), claimVariable, spv::StorageClassFunction);
        state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, boolean), settledVariable, spv::StorageClassFunction);
        state.module.AddFunction(spv::OpStore, hashVariable, constant(0u));
    }
    const auto counts = BindlessExtract(state, extra, 3u);
    const auto imageCount = binary(spv::OpBitwiseAnd, u32, counts, constant(0xfu));
    const auto samplerCount = binary(spv::OpBitwiseAnd, u32, binary(spv::OpShiftRightLogical, u32, counts, constant(4u)), constant(0xfu));
    const auto read = [&](std::uint32_t address, std::uint32_t count, std::uint32_t dwords, std::array<std::uint32_t, 8>& words) {
        if (full) {
            const auto span = state.bdaSpanReadFunctions[0][0];
            for (std::uint32_t quad = 0; quad < dwords / 4u; ++quad) {
                if (span != 0u) {
                    const auto first = constant(quad * 4u);
                    const auto clamped = Select(state, u32, binary(spv::OpUGreaterThan, boolean, count, first), binary(spv::OpISub, u32, count, first), constant(0u));
                    const auto limited = Select(state, u32, binary(spv::OpUGreaterThan, boolean, clamped, constant(4u)), constant(4u), clamped);
                    const auto used = binary(spv::OpISub, u32, binary(spv::OpShiftLeftLogical, u32, constant(1u), limited), constant(1u));
                    const auto values = EmitValueOrDefaultIfCondition(state, binary(spv::OpINotEqual, boolean, used, constant(0u)), uvec4, ConstantU32CompositeZero(state, 4u), [&] {
                        const auto loaded = state.module.AllocateId();
                        state.module.AddFunction(spv::OpFunctionCall, uvec4, loaded, span, address, constant(quad * 16u), used, pc);
                        return loaded;
                    });
                    for (std::uint32_t dword = 0; dword < 4u; ++dword) words[quad * 4u + dword] = BindlessExtract(state, values, dword);
                    continue;
                }
                for (std::uint32_t dword = 0; dword < 4u; ++dword) {
                    const auto index = quad * 4u + dword;
                    words[index] = EmitValueOrZeroIfCondition(state, binary(spv::OpULessThan, boolean, constant(index), count), [&] {
                        const auto pair = state.module.AllocateId();
                        state.module.AddFunction(spv::OpFunctionCall, TypeU32Vector(state, 2u), pair, state.bdaDwordReadFunctions[0][0], binary(spv::OpIAdd, u64, address, BdaConstant(state, index * 4u)), pc);
                        return BindlessExtract(state, pair, 0u);
                    });
                }
            }
            return ConstantBool(state, true);
        }
        if (state.bdaProbeFunction == 0u) {
            for (std::uint32_t dword = 0; dword < dwords; ++dword) words[dword] = constant(0u);
            return binary(spv::OpIEqual, boolean, count, constant(0u));
        }
        const auto present = binary(spv::OpINotEqual, boolean, count, constant(0u));
        const auto physical = EmitValueOrDefaultIfCondition(state, present, u64, BdaConstant(state, 0u), [&] {
            const auto found = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, u64, found, state.bdaProbeFunction, address, binary(spv::OpShiftLeftLogical, u32, count, constant(2u)), pc);
            return found;
        });
        const auto usable = either(negate(present), both(binary(spv::OpINotEqual, boolean, physical, BdaConstant(state, 0u)), binary(spv::OpIEqual, boolean, binary(spv::OpBitwiseAnd, u64, physical, BdaConstant(state, 3u)), BdaConstant(state, 0u))));
        for (std::uint32_t dword = 0; dword < dwords; ++dword) {
            words[dword] = EmitValueOrZeroIfCondition(state, both(usable, binary(spv::OpULessThan, boolean, constant(dword), count)), [&] { return BindlessPhysicalLoad(state, physical, constant(dword)); });
        }
        return usable;
    };
    std::array<std::uint32_t, 8> words{};
    const auto imageUsable = read(image, imageCount, 8u, words);
    auto null = either(equal(imageCount, constant(0u)), both(equal(words[0], constant(0u)), equal(binary(spv::OpBitwiseAnd, u32, words[1], constant(0xffu)), constant(0u))));
    auto unbound = equal(imageCount, constant(Table::DescriptorWords));
    for (const auto word : words) unbound = both(unbound, equal(word, constant(0xffffffffu)));
    null = either(null, unbound);
    std::array<std::uint32_t, 8> samplerRead{};
    const auto samplerUsable = addressed ? read(sampler, Select(state, u32, both(imageUsable, null), constant(0u), samplerCount), 4u, samplerRead) : ConstantBool(state, true);
    std::array<std::uint32_t, Table::KeyWords> key{};
    for (std::uint32_t word = 0; word < Table::DescriptorWords; ++word) {
        const auto mask = BindlessImageAbi::MaskedDescriptorWord(word, 0xffffffffu, GcnGuestShaders());
        key[word] = mask == 0xffffffffu ? words[word] : binary(spv::OpBitwiseAnd, u32, words[word], constant(mask));
    }
    key[Table::InterfaceWord] = BindlessExtract(state, extra, 0u);
    key[Table::InterfaceWord + 1u] = BindlessExtract(state, extra, 1u);
    key[Table::SamplerClassWord] = addressed ? constant(BindlessImageAbi::TableImageKeyClass) : BindlessExtract(state, extra, 2u);
    for (std::uint32_t word = 0; word < Table::SamplerWords; ++word) key[Table::SamplerWord + word] = addressed ? constant(0u) : BindlessExtract(state, samplerParameter, word);
    const auto slow = negate(both(imageUsable, samplerUsable));
    if (addressed) null = either(null, binary(spv::OpINotEqual, boolean, binary(spv::OpBitwiseAnd, u32, counts, constant(BindlessSamplerRejected)), constant(0u)));
    const auto search = [&](const std::array<std::uint32_t, Table::KeyWords>& wanted) {
        const auto hash = BindlessHash(state, wanted);
        if (full) state.module.AddFunction(spv::OpStore, hashVariable, hash);
        const auto table = BindlessPair(state, BindlessHeaderWord(state, Table::HeaderTableLow), BindlessHeaderWord(state, Table::HeaderTableHigh));
        const auto mask = BindlessHeaderWord(state, Table::HeaderMask);
        const auto home = binary(spv::OpBitwiseAnd, u32, hash, mask);
        state.module.AddFunction(spv::OpStore, stepVariable, constant(0u));
        state.module.AddFunction(spv::OpStore, doneVariable, ConstantBool(state, false));
        const auto loopHeader = state.module.AllocateId();
        const auto body = state.module.AllocateId();
        const auto continuation = state.module.AllocateId();
        const auto merge = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, loopHeader);
        EmitLabel(state, loopHeader);
        const auto step = load(stepVariable, u32);
        const auto done = load(doneVariable, boolean);
        const auto searching = both(negate(done), binary(spv::OpULessThan, boolean, step, constant(Table::ProbeSteps)));
        state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, searching, body, merge);
        EmitLabel(state, body);
        const auto bucket = binary(spv::OpIMul, u32, binary(spv::OpBitwiseAnd, u32, binary(spv::OpIAdd, u32, home, step), mask), constant(Table::BucketWords));
        const auto at = [&](std::uint32_t word) { return BindlessPhysicalLoad(state, table, binary(spv::OpIAdd, u32, bucket, constant(word))); };
        const auto live = equal(at(Table::StateWord), constant(Table::LiveState));
        auto same = live;
        for (std::uint32_t word = 0; word < Table::KeyWords; ++word) same = both(same, equal(at(word), wanted[word]));
        const auto hit = BindlessVector(state, at(Table::SlotWord), at(Table::ModeWord), at(Table::FaultWord), binary(spv::OpIAdd, u32, at(Table::SamplerSlotWord), constant(1u)));
        const auto previous = load(foundVariable, uvec4);
        const auto selector = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeBoolVector(state, 4u), selector, same, same, same, same);
        state.module.AddFunction(spv::OpStore, foundVariable, Select(state, uvec4, selector, hit, previous));
        state.module.AddFunction(spv::OpStore, doneVariable, either(negate(live), same));
        state.module.AddFunction(spv::OpBranch, continuation);
        EmitLabel(state, continuation);
        state.module.AddFunction(spv::OpStore, stepVariable, binary(spv::OpIAdd, u32, step, constant(1u)));
        state.module.AddFunction(spv::OpBranch, loopHeader);
        EmitLabel(state, merge);
    };
    state.module.AddFunction(spv::OpStore, foundVariable, ConstantU32CompositeZero(state, 4u));
    EmitIfCondition(state, both(negate(slow), negate(null)), [&] { search(key); });
    const auto imageFound = load(foundVariable, uvec4);
    auto samplerWanted = ConstantBool(state, false);
    if (addressed) {
        const auto variant = binary(spv::OpISub, u32, BindlessExtract(state, imageFound, 3u), constant(1u));
        samplerWanted = both(binary(spv::OpINotEqual, boolean, BindlessExtract(state, imageFound, 3u), constant(0u)), both(equal(BindlessExtract(state, imageFound, 2u), constant(0u)), equal(binary(spv::OpBitwiseAnd, u32, variant, constant(BindlessImageAbi::SamplerVariant::NoSampler)), constant(0u))));
        std::array<std::uint32_t, Table::KeyWords> samplerKey{};
        samplerKey.fill(constant(0u));
        samplerKey[BindlessImageAbi::SamplerVariantWord] = variant;
        samplerKey[Table::SamplerClassWord] = constant(BindlessImageAbi::TableSamplerKeyClass);
        for (std::uint32_t word = 0; word < Table::SamplerWords; ++word) samplerKey[Table::SamplerWord + word] = samplerRead[word];
        EmitIfCondition(state, samplerWanted, [&] {
            state.module.AddFunction(spv::OpStore, foundVariable, ConstantU32CompositeZero(state, 4u));
            search(samplerKey);
        });
        for (std::uint32_t word = 0; full && word < Table::SamplerWord; ++word) key[word] = Select(state, u32, samplerWanted, samplerKey[word], key[word]);
        std::copy_n(samplerRead.begin(), Table::SamplerWords, key.begin() + Table::SamplerWord);
    }
    const auto found = load(foundVariable, uvec4);
    const auto present = binary(spv::OpINotEqual, boolean, BindlessExtract(state, found, 3u), constant(0u));
    const auto fault = BindlessExtract(state, found, 2u);
    const auto refused = binary(spv::OpINotEqual, boolean, fault, constant(0u));
    auto status = Select(state, u32, refused, constant(BindlessRefused), constant(BindlessOk));
    status = Select(state, u32, present, status, constant(BindlessMiss));
    status = Select(state, u32, null, constant(BindlessNull), status);
    status = Select(state, u32, slow, constant(BindlessSlow), status);
    if (full) {
        EmitIfCondition(state, both(record, equal(status, constant(BindlessMiss))), [&] {
            const auto seen = BindlessPair(state, BindlessHeaderWord(state, Table::HeaderSeenLow), BindlessHeaderWord(state, Table::HeaderSeenHigh));
            const auto seenSlots = BindlessHeaderWord(state, Table::HeaderSeenSlots);
            auto tag = constant(Table::SeenTagSeed);
            for (const auto word : key) tag = binary(spv::OpIMul, u32, binary(spv::OpBitwiseXor, u32, tag, word), constant(Table::SeenTagPrime));
            tag = binary(spv::OpBitwiseOr, u32, tag, constant(1u));
            const auto unset = equal(seenSlots, constant(0u));
            state.module.AddFunction(spv::OpStore, claimVariable, unset);
            state.module.AddFunction(spv::OpStore, settledVariable, unset);
            state.module.AddFunction(spv::OpStore, stepVariable, constant(0u));
            const auto seenHash = addressed ? binary(spv::OpBitwiseXor, u32, load(hashVariable, u32), tag) : load(hashVariable, u32);
            const auto seenMask = binary(spv::OpISub, u32, seenSlots, constant(1u));
            const auto seenHeader = state.module.AllocateId();
            const auto seenBody = state.module.AllocateId();
            const auto seenContinue = state.module.AllocateId();
            const auto seenMerge = state.module.AllocateId();
            state.module.AddFunction(spv::OpBranch, seenHeader);
            EmitLabel(state, seenHeader);
            const auto seenStep = load(stepVariable, u32);
            const auto settled = load(settledVariable, boolean);
            const auto probing = both(negate(settled), binary(spv::OpULessThan, boolean, seenStep, constant(Table::SeenProbeSteps)));
            state.module.AddFunction(spv::OpLoopMerge, seenMerge, seenContinue, spv::LoopControlMaskNone);
            state.module.AddFunction(spv::OpBranchConditional, probing, seenBody, seenMerge);
            EmitLabel(state, seenBody);
            const auto slotIndex = binary(spv::OpBitwiseAnd, u32, binary(spv::OpIAdd, u32, seenHash, seenStep), seenMask);
            const auto current = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicLoad, u32, current, BindlessPhysicalPointer(state, seen, slotIndex), constant(spv::ScopeDevice), constant(spv::MemorySemanticsMaskNone));
            const auto previous = EmitValueOrDefaultIfCondition(state, equal(current, constant(0u)), u32, current, [&] {
                const auto exchanged = state.module.AllocateId();
                state.module.AddFunction(spv::OpAtomicCompareExchange, u32, exchanged, BindlessPhysicalPointer(state, seen, slotIndex), constant(spv::ScopeDevice), constant(spv::MemorySemanticsMaskNone), constant(spv::MemorySemanticsMaskNone), tag, constant(0u));
                return exchanged;
            });
            const auto won = equal(previous, constant(0u));
            state.module.AddFunction(spv::OpStore, claimVariable, won);
            state.module.AddFunction(spv::OpStore, settledVariable, either(won, equal(previous, tag)));
            state.module.AddFunction(spv::OpBranch, seenContinue);
            EmitLabel(state, seenContinue);
            state.module.AddFunction(spv::OpStore, stepVariable, binary(spv::OpIAdd, u32, seenStep, constant(1u)));
            state.module.AddFunction(spv::OpBranch, seenHeader);
            EmitLabel(state, seenMerge);
            const auto report = either(load(claimVariable, boolean), negate(load(settledVariable, boolean)));
            EmitIfCondition(state, report, [&] {
                const auto ring = BindlessPair(state, BindlessHeaderWord(state, Table::HeaderRingLow), BindlessHeaderWord(state, Table::HeaderRingHigh));
                const auto capacity = BindlessHeaderWord(state, Table::HeaderRingCapacity);
                const auto index = state.module.AllocateId();
                state.module.AddFunction(spv::OpAtomicIAdd, u32, index, BindlessPhysicalPointer(state, ring, constant(Table::RingCountWord)), constant(spv::ScopeDevice), constant(spv::MemorySemanticsMaskNone), constant(1u));
                EmitIfCondition(state, binary(spv::OpULessThan, boolean, index, capacity), [&] {
                    const auto first = binary(spv::OpIAdd, u32, constant(Table::RingRecordsWord), binary(spv::OpIMul, u32, index, constant(Table::RecordWords)));
                    const auto store = [&](std::uint32_t word, std::uint32_t value) {
                        state.module.AddFunction(spv::OpStore, BindlessPhysicalPointer(state, ring, binary(spv::OpIAdd, u32, first, constant(word))), value, spv::MemoryAccessAlignedMask, 4u);
                    };
                    for (std::uint32_t word = 0; word < Table::KeyWords; ++word) store(word, key[word]);
                    store(Table::RecordPcWord, pc);
                });
            });
        });
        EmitIfCondition(state, both(record, equal(status, constant(BindlessRefused))), [&] {
            RecordBdaFaultWords(state, BindlessLow(state, image), BindlessHigh(state, image), binary(spv::OpISub, u32, fault, constant(1u)), pc, BdaAbi::FaultReason::BindlessRefused);
        });
    }
    const auto ok = equal(status, constant(BindlessOk));
    const auto slot = Select(state, u32, ok, binary(spv::OpBitwiseAnd, u32, BindlessExtract(state, imageFound, 0u), constant(BindlessImageAbi::SlotMask)), constant(0u));
    const auto samplerSlot = Select(state, u32, addressed ? both(ok, samplerWanted) : ok, binary(spv::OpBitwiseAnd, u32, binary(spv::OpISub, u32, BindlessExtract(state, found, 3u), constant(1u)), constant(BindlessImageAbi::SlotMask)), constant(0u));
    const auto result = BindlessVector(state, binary(spv::OpBitwiseOr, u32, binary(spv::OpShiftLeftLogical, u32, status, constant(BindlessStatusShift)), slot), Select(state, u32, ok, BindlessExtract(state, imageFound, 1u), constant(InvalidTableSelector)), words[3], samplerSlot);
    state.module.AddFunction(spv::OpReturnValue, result);
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

std::unordered_map<const IrBlock*, std::uint32_t> BindlessLoopComponents(const IrProgram& program) {
    const auto& order = program.BlockOrder();
    std::unordered_map<const IrBlock*, std::uint32_t> index;
    for (std::uint32_t at = 0; at < order.size(); ++at) index.emplace(order[at], at);
    std::vector<std::uint32_t> number(order.size(), 0u);
    std::vector<std::uint32_t> low(order.size(), 0u);
    std::vector<bool> stacked(order.size(), false);
    std::vector<std::uint32_t> stack;
    std::unordered_map<const IrBlock*, std::uint32_t> cyclic;
    std::uint32_t components = 0;
    std::uint32_t counter = 0;
    struct Frame {
        std::uint32_t block;
        std::size_t next;
    };
    for (std::uint32_t root = 0; root < order.size(); ++root) {
        if (number[root] != 0u) continue;
        std::vector<Frame> frames{{root, 0u}};
        number[root] = low[root] = ++counter;
        stack.push_back(root);
        stacked[root] = true;
        while (!frames.empty()) {
            auto& frame = frames.back();
            const auto& successors = order[frame.block]->Successors();
            if (frame.next < successors.size()) {
                const auto found = index.find(successors[frame.next++]);
                if (found == index.end()) continue;
                const auto successor = found->second;
                if (number[successor] == 0u) {
                    number[successor] = low[successor] = ++counter;
                    stack.push_back(successor);
                    stacked[successor] = true;
                    frames.push_back({successor, 0u});
                } else if (stacked[successor]) {
                    low[frame.block] = std::min(low[frame.block], number[successor]);
                }
                continue;
            }
            const auto block = frame.block;
            frames.pop_back();
            if (!frames.empty()) low[frames.back().block] = std::min(low[frames.back().block], low[block]);
            if (low[block] != number[block]) continue;
            std::vector<std::uint32_t> component;
            for (;;) {
                const auto member = stack.back();
                stack.pop_back();
                stacked[member] = false;
                component.push_back(member);
                if (member == block) break;
            }
            const auto& own = order[block]->Successors();
            const bool selfLoop = std::find(own.begin(), own.end(), order[block]) != own.end();
            if (component.size() > 1u || selfLoop) {
                for (const auto member : component) cyclic.emplace(order[member], components);
                ++components;
            }
        }
    }
    return cyclic;
}

bool BindlessDominates(const SpirvEmitterState& state, const IrBlock* dominator, const IrBlock* block) {
    while (block != nullptr) {
        if (block == dominator) return true;
        const auto found = state.bindlessDominators.find(block);
        if (found == state.bindlessDominators.end() || found->second == block) return false;
        block = found->second;
    }
    return false;
}

void PlanBindlessHoists(SpirvValueEmitContext& ctx) {
    auto& state = ctx.state;
    state.bindlessHoistPlanned = true;
    const auto& order = state.program.BlockOrder();
    if (order.empty() || !order.front()->Predecessors().empty()) return;
    std::vector<const IrBlock*> postorder;
    std::unordered_map<const IrBlock*, std::uint32_t> number;
    std::vector<std::pair<const IrBlock*, std::size_t>> stack{{order.front(), 0u}};
    std::unordered_map<const IrBlock*, bool> seen{{order.front(), true}};
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = block->Successors();
        if (next < successors.size()) {
            const IrBlock* successor = successors[next++];
            if (!seen[successor]) {
                seen[successor] = true;
                stack.push_back({successor, 0u});
            }
            continue;
        }
        number[block] = static_cast<std::uint32_t>(postorder.size());
        postorder.push_back(block);
        stack.pop_back();
    }
    auto& idom = state.bindlessDominators;
    idom[order.front()] = order.front();
    const auto intersect = [&](const IrBlock* left, const IrBlock* right) {
        while (left != right) {
            while (number.at(left) < number.at(right)) left = idom.at(left);
            while (number.at(right) < number.at(left)) right = idom.at(right);
        }
        return left;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto at = postorder.rbegin(); at != postorder.rend(); ++at) {
            const IrBlock* block = *at;
            if (block == order.front()) continue;
            const IrBlock* chosen = nullptr;
            for (const IrBlock* predecessor : block->Predecessors()) {
                if (!idom.contains(predecessor)) continue;
                chosen = chosen == nullptr ? predecessor : intersect(predecessor, chosen);
            }
            if (chosen != nullptr && (!idom.contains(block) || idom.at(block) != chosen)) {
                idom[block] = chosen;
                changed = true;
            }
        }
    }
    const auto components = BindlessLoopComponents(state.program);
    const auto writesGuestMemory = [](IrOpcode opcode) {
        const auto buffer = BufferAccessOf(opcode);
        const auto address = AddressOpcodeInfoOf(opcode).access;
        const auto image = ImageOpcodeInfoOf(opcode).access;
        return buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || address == AddressAccess::Write || address == AddressAccess::Atomic || image == ImageAccess::Write || image == ImageAccess::Atomic || opcode == IrOpcode::Barrier;
    };
    std::unordered_set<const IrBlock*> writeBlocks;
    for (const IrBlock* candidate : order) {
        for (const IrValue* inst : candidate->Instructions()) {
            if (writesGuestMemory(inst->Opcode())) {
                writeBlocks.insert(candidate);
                break;
            }
        }
    }
    const auto hasWriteBetween = [&](const IrBlock* from, const IrBlock* to) {
        if (writeBlocks.empty()) return false;
        if (writeBlocks.contains(to)) return true;
        std::vector<const IrBlock*> work;
        std::unordered_set<const IrBlock*> visited{to};
        for (const IrBlock* pred : to->Predecessors()) {
            if (pred != from && visited.insert(pred).second) work.push_back(pred);
        }
        while (!work.empty()) {
            const IrBlock* current = work.back();
            work.pop_back();
            if (writeBlocks.contains(current)) return true;
            for (const IrBlock* pred : current->Predecessors()) {
                if (pred != from && visited.insert(pred).second) work.push_back(pred);
            }
        }
        return false;
    };
    const auto& info = state.program.Info();
    const auto stage = state.program.Resources().stage;
    for (const IrBlock* block : order) {
        const auto member = components.find(block);
        if (member == components.end()) continue;
        const auto component = member->second;
        const IrBlock* target = block;
        while (target != nullptr && components.contains(target) && components.at(target) == component) {
            const auto found = idom.find(target);
            target = found == idom.end() || found->second == target ? nullptr : found->second;
        }
        if (target == nullptr || hasWriteBetween(target, block)) continue;
        for (const IrValue* inst : block->Instructions()) {
            if (ImageOpcodeInfoOf(inst->Opcode()).access == ImageAccess::None) continue;
            const auto& memory = ctx.Memory(*inst);
            if (!ResourceMaterializer::BindlessImage(info, stage, memory.resource)) continue;
            const auto inputs = BindlessInputsOf(ctx, *inst, memory);
            const auto available = [&](const IrValue* value) {
                const IrValue* resolved = value->Resolve();
                return resolved->HasImmediate() || (resolved->Parent() != nullptr && BindlessDominates(state, resolved->Parent(), target));
            };
            const bool hoist = !inputs.indirect && std::all_of(inputs.values.begin(), inputs.values.end(), available);
            if (!hoist) continue;
            state.bindlessHoistAt[target].push_back(inst);
        }
    }
}

}

void DefineBindlessFunctions(SpirvEmitterState& state) {
    if (!state.bindlessImages) return;
    if (state.bindlessHeaderVariable == 0u || state.bdaDwordReadFunctions[0][0] == 0u || state.bdaFaultFunction == 0u) throw std::runtime_error("bindless images need the heap header, the BDA read functions and the fault buffer");
    const auto& info = state.program.Info();
    const auto stage = state.program.Resources().stage;
    bool tableSamplers = false;
    for (const auto& pair : info.sampledPairs) tableSamplers = tableSamplers || (ResourceMaterializer::BindlessImage(info, stage, pair.image) && info.samplers.at(pair.sampler).table != NoTable);
    state.bindlessProbeFunctions[0] = DefineBindlessLookup(state, false, false);
    state.bindlessLookupFunctions[0] = DefineBindlessLookup(state, true, false);
    if (!tableSamplers) return;
    state.bindlessProbeFunctions[1] = DefineBindlessLookup(state, false, true);
    state.bindlessLookupFunctions[1] = DefineBindlessLookup(state, true, true);
}

void EmitBindlessEntryProbes(SpirvValueEmitContext& ctx) {
    auto& state = ctx.state;
    if (!state.bindlessImages || !state.reuseBindlessProbes) return;
    if (!state.bindlessHoistPlanned) PlanBindlessHoists(ctx);
    const auto planned = state.bindlessHoistAt.find(state.currentBlock);
    if (planned == state.bindlessHoistAt.end()) return;
    for (const IrValue* inst : planned->second) {
        const auto& memory = ctx.Memory(*inst);
        const auto key = BindlessKeyOf(ctx, BindlessInputsOf(ctx, *inst, memory));
        auto& probes = state.bindlessHoisted[key];
        if (std::any_of(probes.begin(), probes.end(), [&](const auto& probe) { return BindlessDominates(state, probe.first, state.currentBlock); })) continue;
        probes.emplace_back(state.currentBlock, EmitBindlessProbe(ctx, *inst, memory));
    }
}

void EmitImageOperation(SpirvModule& module, const IrValue& value, std::uint32_t resultId) {
    throw std::logic_error("EmitImageOperation(SpirvModule&) is not used: image instructions are emitted per opcode through EmitImage");
}

void EmitImageOperation(SpirvValueEmitContext& context, const IrValue& value, std::uint32_t resultId) {
    throw std::logic_error("EmitImageOperation(SpirvValueEmitContext&) is not used: image instructions are emitted per opcode through EmitImage");
}

void EmitImageMode(SpirvValueEmitContext& ctx, const IrValue& inst, const ImageResource& image) {
    const auto irOpcode = inst.Opcode();
    const auto imageInfo = ImageOpcodeInfoOf(irOpcode);
    const auto& mem = ctx.Memory(inst);
    ctx.ResourceIndex(inst.Argument(0), IrOpcode::GetImageResource);
    const auto* address = ctx.ImageAddress(inst.Argument(imageInfo.needsSampler ? 2 : 1));
    if (address == nullptr) {
        ctx.Fail(inst, "has no image address");
    }
    MemoryInfo gcnMemory = mem;
    if (GcnGuestShaders() && irOpcode != IrOpcode::ImageQueryDimensions) {
        const bool line = image.dimension == RdnaImageDimension::Dim1D || image.dimension == RdnaImageDimension::Dim1DArray;
        const auto addressed = mem.imageDimension != RdnaImageDimension::Dim2DArray ? image.dimension : line ? RdnaImageDimension::Dim1DArray : mem.imageDimension;
        const auto& from = RdnaImageDimensionInfoFor(mem.imageDimension);
        const auto& to = RdnaImageDimensionInfoFor(addressed);
        const bool gradients = (mem.imageSampleFlags & RdnaImageSampleFlagDerivative) != 0u;
        const auto removed = from.coordinateComponents + (gradients ? 2u * from.spatialComponents : 0u);
        const auto added = to.coordinateComponents + to.multisampled + (gradients ? 2u * to.spatialComponents : 0u);
        if (mem.imageAddressComponents < removed) ctx.Fail(inst, "has fewer GCN image address components than its coordinates");
        gcnMemory.imageDimension = addressed;
        gcnMemory.imageAddressComponents = mem.imageAddressComponents - removed + added;
    }
    const ImageEmitAccess access{inst, gcnMemory, image, *address};
    if (imageInfo.access == ImageAccess::Atomic) {
        EmitAtomicOp(ctx, access);
        return;
    }
    switch (irOpcode) {
        case IrOpcode::ImageQueryDimensions:
            EmitQueryDimensionsOp(ctx, access);
            return;
        case IrOpcode::ImageQueryLod:
            EmitQueryLodOp(ctx, access);
            return;
        case IrOpcode::ImageRead:
            EmitReadOp(ctx, access);
            return;
        case IrOpcode::ImageWrite:
            EmitWriteOp(ctx, access);
            return;
        case IrOpcode::ImageSampleRaw:
        case IrOpcode::ImageGatherRaw:
            EmitSamplingOp(ctx, access);
            return;
        default:
            ctx.Fail(inst, "has no image SPIR-V emitter");
    }
}

bool SameImageModeForInstruction(const IrValue& inst, const MemoryInfo& memory, const ImageResource& a, const ImageResource& b) {
    if (a.resourceClass != b.resourceClass || a.dimension != b.dimension || a.numericClass != b.numericClass ||
        a.depthCompare != b.depthCompare || a.atomic != b.atomic || a.atomic64 != b.atomic64 || a.table != b.table || a.depthBits != b.depthBits) {
        return false;
    }
    const auto opcode = inst.Opcode();
    if (ImageOpcodeInfoOf(opcode).access == ImageAccess::Atomic) {
        return NarrowImageAtomicBits(a) == NarrowImageAtomicBits(b);
    }
    if (opcode == IrOpcode::ImageQueryDimensions) {
        return true;
    }
    if (opcode == IrOpcode::ImageQueryLod) {
        const bool pointA = a.table != NoTable ? TablePointSampled(a) : (a.numericClass == IrTextureNumericClass::Sint || a.conversionFormat != IrBufferFormat::Invalid || a.depthBits);
        const bool pointB = b.table != NoTable ? TablePointSampled(b) : (b.numericClass == IrTextureNumericClass::Sint || b.conversionFormat != IrBufferFormat::Invalid || b.depthBits);
        return a.cube == b.cube && pointA == pointB && ImageConversionFormat(a).type == ImageConversionFormat(b).type;
    }
    if (opcode == IrOpcode::ImageRead) {
        if (a.depthUnorm16 != b.depthUnorm16 || a.srgbDecode != b.srgbDecode || (memory.imageByElements != 0u && (a.byTexelBytes == 0u) != (b.byTexelBytes == 0u))) {
            return false;
        }
        if (memory.imagePacked) {
            return a.packedFormat == b.packedFormat && (a.conversionFormat != IrBufferFormat::Invalid) == (b.conversionFormat != IrBufferFormat::Invalid);
        }
        return a.conversionFormat == b.conversionFormat && (a.conversionFormat == IrBufferFormat::Invalid || a.shaderSwizzle == b.shaderSwizzle);
    }
    if (opcode == IrOpcode::ImageWrite) {
        if (a.mipMode != b.mipMode || (memory.imageByElements != 0u && a.byTexelBytes != b.byTexelBytes)) {
            return false;
        }
        if (memory.imagePacked) {
            return a.packedFormat == b.packedFormat && (a.conversionFormat != IrBufferFormat::Invalid) == (b.conversionFormat != IrBufferFormat::Invalid);
        }
        const auto formatForWrite = [&](const ImageResource& image) {
            if (memory.dataBits != 16u && (image.conversionFormat == IrBufferFormat::Format32SInt || image.conversionFormat == IrBufferFormat::Format32_32SInt || image.conversionFormat == IrBufferFormat::Format32_32_32_32SInt)) {
                return IrBufferFormat::Invalid;
            }
            return image.conversionFormat;
        };
        return formatForWrite(a) == formatForWrite(b);
    }
    return false;
}

std::uint32_t DirectImageModeSelector(SpirvEmitterState& state, std::uint32_t resource) {
    if (state.registrationModules || !state.runtimeImageHeaps) return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::ImageBase + resource * PipelineSpecialization::ImageWords, 0u);
    const auto flags = RuntimeImageDword(state, resource, offsetof(RuntimeAbi::ResourceMetadata, flags) / sizeof(std::uint32_t));
    return EmitAndConstant(state, Binary(state, spv::OpShiftRightLogical, TypeU32(state), flags, ConstantU32(state, 1u)), RuntimeAbi::ImageModeMask);
}

void EmitCheckedImageMode(SpirvValueEmitContext& ctx, const IrValue& inst, const ImageResource& mode) {
    auto& state = ctx.state;
    const auto& memory = ctx.Memory(inst);
    state.runtimeImage = &mode;
    if (mode.depthBits && memory.dataBits == 16u) {
        ctx.Fail(inst, "depth bits require a 32-bit image result");
    } else {
        EmitImageMode(ctx, inst, mode);
    }
}

void EmitImageVariants(SpirvValueEmitContext& ctx, const IrValue& inst, const ImageResource& base, std::span<const ImageResource> modes, bool tables, std::uint32_t selector, std::uint32_t samplerGuard) {
    auto& state = ctx.state;
    const auto& memory = ctx.Memory(inst);
    const bool returnsValue = inst.Opcode() != IrOpcode::ImageWrite;
    const auto guardedId = returnsValue ? ctx.Result(inst) : 0u;
    ctx.definitions.Erase(&inst);
    const bool exits = !state.continueTarget;
    const bool zeroDefault = tables || (!state.registrationModules && state.runtimeImageHeaps);
    const auto guardMerge = samplerGuard != 0u ? state.module.AllocateId() : 0u;
    const auto guardSkip = samplerGuard != 0u ? state.module.AllocateId() : 0u;
    if (samplerGuard != 0u) {
        const auto guardBody = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelectionMerge, guardMerge, spv::SelectionControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, samplerGuard, guardBody, guardSkip);
        EmitLabel(state, guardBody);
    }
    const auto resultId = returnsValue && samplerGuard != 0u ? state.module.AllocateId() : guardedId;
    const auto merge = state.module.AllocateId();
    const auto invalid = zeroDefault || exits ? state.module.AllocateId() : merge;
    const auto undefined = returnsValue && !zeroDefault && !exits ? state.module.AllocateId() : 0u;
    std::vector<std::uint32_t> labels(modes.size());
    std::vector<bool> emitLabel(modes.size(), false);
    std::vector<std::vector<std::uint32_t>> members(modes.size());
    std::vector<std::uint32_t> words{spv::OpSwitch, selector, invalid};
    for (std::uint32_t index = 0u; index < modes.size(); ++index) {
        if (base.table != NoTable && !TableModeEmitted(modes[index])) continue;
        std::uint32_t reused = 0u;
        const auto oneCase = [&](std::uint32_t prev) {
            return SameImageModeForInstruction(inst, memory, modes[prev], modes[index]) || (tables && MergedConversionModes(inst, memory, modes[prev], modes[index]));
        };
        for (std::uint32_t prev = 0u; prev < index; ++prev) {
            if (emitLabel[prev] && oneCase(prev)) {
                reused = labels[prev];
                members[prev].push_back(index);
                break;
            }
        }
        if (reused != 0u) {
            labels[index] = reused;
        } else {
            labels[index] = state.module.AllocateId();
            emitLabel[index] = true;
            members[index].push_back(index);
        }
        words.insert(words.end(), {index, labels[index]});
    }
    SpirvOutline outline(state);
    std::vector<std::uint32_t> incoming;
    if (undefined != 0u) {
        state.module.AddFunction(spv::OpUndef, TypeId(state, inst.Type()), undefined);
        incoming.insert(incoming.end(), {undefined, state.currentLabel});
    }
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(words);
    for (std::uint32_t index = 0u; index < modes.size(); ++index) {
        if (!emitLabel[index]) continue;
        EmitLabel(state, labels[index]);
        state.tableAccess.conversionModes.clear();
        const bool converted = std::ranges::any_of(members[index], [&](std::uint32_t member) { return modes[member].conversionFormat != modes[index].conversionFormat; });
        if (converted) {
            state.tableAccess.modeSelector = selector;
            for (const auto member : members[index]) state.tableAccess.conversionModes.emplace_back(member, &modes[member]);
        }
        EmitCheckedImageMode(ctx, inst, modes[index]);
        state.tableAccess.conversionModes.clear();
        if (returnsValue) incoming.insert(incoming.end(), {ctx.Def(&inst), state.currentLabel});
        ctx.definitions.Erase(&inst);
        state.module.AddFunction(spv::OpBranch, merge);
    }
    state.runtimeImage = nullptr;
    state.tableAccess = {};
    if (zeroDefault) {
        EmitLabel(state, invalid);
        if (returnsValue) incoming.insert(incoming.end(), {ZeroResult(ctx, inst), invalid});
        state.module.AddFunction(spv::OpBranch, merge);
    } else if (exits) {
        EmitLabel(state, invalid);
        state.module.AddFunction(spv::OpUnreachable);
    }
    EmitLabel(state, merge);
    if (returnsValue) {
        std::vector<std::uint32_t> phi{spv::OpPhi, TypeId(state, inst.Type()), resultId};
        phi.insert(phi.end(), incoming.begin(), incoming.end());
        state.module.AddFunction(phi);
    }
    outline.End(returnsValue ? TypeId(state, inst.Type()) : TypeVoid(state), returnsValue ? resultId : 0u);
    const auto resultLabel = state.currentLabel;
    if (samplerGuard != 0u) {
        state.module.AddFunction(spv::OpBranch, guardMerge);
        EmitLabel(state, guardSkip);
        state.module.AddFunction(spv::OpBranch, guardMerge);
        EmitLabel(state, guardMerge);
        if (returnsValue) state.module.AddFunction(spv::OpPhi, TypeId(state, inst.Type()), guardedId, resultId, resultLabel, ZeroResult(ctx, inst), guardSkip);
    }
    if (returnsValue) ctx.definitions.Emplace(&inst, guardedId);
}

void EmitBindlessQuadSamples(SpirvValueEmitContext& ctx, const IrValue& inst, const ImageResource& base, std::span<const ImageResource> modes, const BindlessAccess& access) {
    auto& state = ctx.state;
    state.module.EmitCapability(spv::CapabilityGroupNonUniformQuad);
    state.module.EmitCapability(spv::CapabilityGroupNonUniformBallot);
    if (state.subgroupLocalInvocationIdVariable == 0) FailEmit("SubgroupLocalInvocationId was not declared for bindless quad sampling");
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto scope = ConstantU32(state, spv::ScopeSubgroup);
    const auto invalid = ConstantU32(state, InvalidTableSelector);
    const auto hostLane = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, u32, hostLane, state.subgroupLocalInvocationIdVariable);
    const auto ballot = state.module.AllocateId();
    state.module.AddFunction(spv::OpGroupNonUniformBallot, TypeU32Vector(state, 4u), ballot, scope, ConstantBool(state, true));
    const auto quadBase = Binary(state, spv::OpBitwiseAnd, u32, hostLane, ConstantU32(state, ~3u));
    const auto original = state.tableAccess;
    struct Selection {
        std::uint32_t valid;
        std::uint32_t selector;
        std::uint32_t element;
        std::uint32_t sampler;
        std::uint32_t dword3;
    };
    const Selection local{access.valid, access.selector, original.element, original.samplerElement, original.dword3};
    const bool sampled = original.samplerElement != 0u;
    const auto same = [&](const Selection& left, const Selection& right) {
        const auto equal = [&](std::uint32_t a, std::uint32_t b) { return Binary(state, spv::OpIEqual, boolean, a, b); };
        auto match = Binary(state, spv::OpLogicalAnd, boolean, equal(left.selector, right.selector), equal(left.element, right.element));
        match = Binary(state, spv::OpLogicalAnd, boolean, match, equal(left.dword3, right.dword3));
        if (sampled) match = Binary(state, spv::OpLogicalAnd, boolean, match, equal(left.sampler, right.sampler));
        return match;
    };
    std::array<Selection, 4> quad{};
    for (std::uint32_t lane = 0; lane < quad.size(); ++lane) {
        const auto index = ConstantU32(state, lane);
        const auto source = Binary(state, spv::OpBitwiseOr, u32, quadBase, index);
        const auto balloted = state.module.AllocateId();
        state.module.AddFunction(spv::OpGroupNonUniformBallotBitExtract, boolean, balloted, scope, ballot, source);
        const auto active = Binary(state, spv::OpLogicalOr, boolean, balloted, Binary(state, spv::OpIEqual, boolean, source, hostLane));
        const auto broadcast = [&](std::uint32_t type, std::uint32_t value, std::uint32_t fallback) {
            const auto result = state.module.AllocateId();
            state.module.AddFunction(spv::OpGroupNonUniformQuadBroadcast, type, result, scope, value, index);
            return Select(state, type, active, result, fallback);
        };
        const auto zero = ConstantU32(state, 0u);
        quad[lane] = {broadcast(boolean, local.valid, ConstantBool(state, false)), broadcast(u32, local.selector, invalid),
            broadcast(u32, local.element, zero), sampled ? broadcast(u32, local.sampler, zero) : 0u, broadcast(u32, local.dword3, zero)};
    }
    const auto resultId = ctx.Result(inst);
    ctx.definitions.Erase(&inst);
    auto result = ZeroResult(ctx, inst);
    for (std::size_t lane = 0; lane < quad.size(); ++lane) {
        const auto& choice = quad[lane];
        auto distinct = choice.valid;
        for (std::size_t earlier = 0; earlier < lane; ++earlier) {
            const auto duplicate = Binary(state, spv::OpLogicalAnd, boolean, quad[earlier].valid, same(choice, quad[earlier]));
            distinct = Binary(state, spv::OpLogicalAnd, boolean, distinct, Unary(state, spv::OpLogicalNot, boolean, duplicate));
        }
        state.tableAccess = original;
        state.tableAccess.element = choice.element;
        state.tableAccess.samplerElement = choice.sampler;
        state.tableAccess.dword3 = choice.dword3;
        DecorateTableNonUniform(state, choice.element);
        if (sampled) DecorateTableNonUniform(state, choice.sampler);
        EmitImageVariants(ctx, inst, base, modes, true, Select(state, u32, distinct, choice.selector, invalid), 0u);
        const auto sampledValue = ctx.Def(&inst);
        ctx.definitions.Erase(&inst);
        const auto matches = Binary(state, spv::OpLogicalAnd, boolean, local.valid, same(local, choice));
        const auto take = Binary(state, spv::OpLogicalAnd, boolean, distinct, matches);
        const auto mask = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeBoolVector(state, 4u), mask, take, take, take, take);
        result = Select(state, TypeId(state, inst.Type()), mask, sampledValue, result);
    }
    state.module.AddFunction(spv::OpCopyObject, TypeId(state, inst.Type()), resultId, result);
    ctx.definitions.Emplace(&inst, resultId);
}

void EmitImage(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto& memory = ctx.Memory(inst);
    const auto& base = ImageResourceOf(state, memory);
    const auto imageInfo = ImageOpcodeInfoOf(inst.Opcode());
    const auto& samplers = state.program.Info().samplers;
    const bool tableSampler = imageInfo.needsSampler && memory.sampler < samplers.size() && samplers[memory.sampler].table != NoTable;
    const bool tables = base.table != NoTable || tableSampler;
    const auto directModes = base.table == NoTable ? ResourceMaterializer::RuntimeImageModes(base) : std::vector<ImageResource>{};
    const std::span<const ImageResource> modes = base.table == NoTable ? std::span<const ImageResource>(directModes) : std::span<const ImageResource>(state.program.Info().runtimeImageModes.at(memory.resource));
    std::uint32_t tableSelector = 0u;
    std::uint32_t samplerGuard = 0u;
    if (state.bindlessImages && ResourceMaterializer::BindlessImage(state.program.Info(), state.program.Resources().stage, memory.resource)) {
        const auto access = EmitBindlessAccess(ctx, inst, memory);
        tableSelector = access.selector;
        const bool derivatives = inst.Opcode() == IrOpcode::ImageQueryLod ||
            ((inst.Opcode() == IrOpcode::ImageSampleRaw || inst.Opcode() == IrOpcode::ImageGatherRaw) &&
             !ImageSampleExplicitLod(memory.imageSampleFlags, state.program.Resources().stage));
        if (state.bindlessQuadUniform && derivatives) {
            EmitBindlessQuadSamples(ctx, inst, base, modes, access);
            return;
        }
    } else if (tables) {
        const auto access = EmitTableAccess(ctx, inst, memory, base, tableSampler);
        if (access.unsupported) {
            state.tableAccess = {};
            return;
        }
        if (base.table != NoTable) {
            const auto mode = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), access.flags, ConstantU32(state, ImageTableAbi::ModeShift)), ConstantU32(state, ImageTableAbi::ModeMask));
            tableSelector = Select(state, TypeU32(state), access.valid, mode, ConstantU32(state, InvalidTableSelector));
        } else {
            tableSelector = DirectImageModeSelector(state, memory.resource);
            samplerGuard = access.valid;
        }
    }
    if (modes.size() == 1u && !tables) {
        EmitCheckedImageMode(ctx, inst, modes.front());
        state.runtimeImage = nullptr;
        return;
    }
    const auto selector = tables ? tableSelector : DirectImageModeSelector(state, memory.resource);
    EmitImageVariants(ctx, inst, base, modes, tables, selector, samplerGuard);
}

void EmitGetImageResource(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitGetSamplerResource(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitMakeImageAddress(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitImageQueryDimensions(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageQueryLod(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageRead(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageWrite(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageSampleRaw(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageGatherRaw(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicIAdd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicUMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicUMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicAnd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicOr32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicXor32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicCmpSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicISub32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicSMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicSMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicInc32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicDec32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicFCmpSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicFMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicFMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicSwap64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicIAdd64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicISub64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicUMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicUMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicSMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicSMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicAnd64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicOr64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicXor64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicInc64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicDec64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageAtomicCmpSwap64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitImage(ctx, inst);
}

void EmitImageBvhIntersectRay(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto result4 = TypeU32Composite(state, 4u);
    const auto invalid = ConstantU32(state, 0xffffffffu);
    const auto uint = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto real = [&](std::uint32_t bits) { return ConstantF32(state, bits); };
    const auto op = [&](spv::Op opcode, std::uint32_t type, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, type, lhs, rhs); };
    const auto compose = [&](const std::array<std::uint32_t, 4>& values) {
        const auto id = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, result4, id, values[0], values[1], values[2], values[3]);
        return id;
    };
    const auto asFloat = [&](std::uint32_t value) { return Unary(state, spv::OpBitcast, f32, value); };
    const auto asUint = [&](std::uint32_t value) { return Unary(state, spv::OpBitcast, u32, value); };
    const auto selectF = [&](std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) { return Select(state, f32, condition, whenTrue, whenFalse); };
    const auto selectU = [&](std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) { return Select(state, u32, condition, whenTrue, whenFalse); };
    const auto both = [&](std::uint32_t lhs, std::uint32_t rhs) { return op(spv::OpLogicalAnd, boolean, lhs, rhs); };
    const auto either = [&](std::uint32_t lhs, std::uint32_t rhs) { return op(spv::OpLogicalOr, boolean, lhs, rhs); };
    const auto isNan = [&](std::uint32_t value) { return Unary(state, spv::OpIsNan, boolean, value); };
    const auto widen = [&](std::uint32_t value) { return Unary(state, spv::OpUConvert, u64, value); };
    const auto pair = [&](std::uint32_t low, std::uint32_t high) { return op(spv::OpBitwiseOr, u64, widen(low), op(spv::OpShiftLeftLogical, u64, widen(high), BdaConstant(state, 32u))); };

    const auto query = [&] {
        const auto descriptor = ctx.Arg(inst, 0);
        std::array<std::uint32_t, 4> word{};
        for (std::uint32_t i = 0; i < 4u; ++i) {
            word[i] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, word[i], descriptor, i);
        }
        const IrValue* address = ctx.ImageAddress(inst.Argument(1));
        const auto component = [&](std::uint32_t index) { return ctx.Arg(*address, index); };
        const bool a16 = (ctx.Memory(inst).imageSampleFlags & RdnaImageSampleFlagA16) != 0u;
        const bool node64 = ctx.Memory(inst).addressIsFull;
        const std::uint32_t ray = node64 ? 2u : 1u;

        const auto nodeLow = component(0);
        const auto node = node64 ? pair(nodeLow, component(1)) : widen(nodeLow);
        const auto type = op(spv::OpBitwiseAnd, u32, nodeLow, uint(7u));
        const auto nodeIndex = op(spv::OpShiftRightLogical, u64, node, BdaConstant(state, 3u));
        const auto baseUnits = pair(word[0], op(spv::OpBitwiseAnd, u32, word[1], uint(0xffu)));
        const auto lastNode = pair(word[2], op(spv::OpBitwiseAnd, u32, word[3], uint(0x3ffu)));
        const auto boxGrow = op(spv::OpBitwiseAnd, u32, op(spv::OpShiftRightLogical, u32, word[1], uint(23u)), uint(0xffu));
        const auto boxSort = op(spv::OpINotEqual, boolean, op(spv::OpBitwiseAnd, u32, word[1], uint(0x80000000u)), uint(0u));
        const auto barycentrics = op(spv::OpINotEqual, boolean, op(spv::OpBitwiseAnd, u32, word[3], uint(1u << 24u)), uint(0u));
        const auto nodeAddress = op(spv::OpIAdd, u64, op(spv::OpShiftLeftLogical, u64, baseUnits, BdaConstant(state, 8u)), op(spv::OpShiftLeftLogical, u64, op(spv::OpBitwiseAnd, u64, node, BdaConstant(state, ~std::uint64_t{7u})), BdaConstant(state, 3u)));
        const auto isImage = op(spv::OpINotEqual, boolean, op(spv::OpBitwiseAnd, u32, word[3], uint(0x80000000u)), uint(0u));
        const auto within = [&](spv::Op compare) {
            const auto inRange = both(isImage, op(compare, boolean, nodeIndex, lastNode));
            return node64 ? inRange : both(op(spv::OpINotEqual, boolean, baseUnits, BdaConstant(state, 0u)), inRange);
        };
        const auto valid = within(spv::OpULessThanEqual);
        const auto isTriangleType = op(spv::OpULessThanEqual, boolean, type, uint(3u));
        const auto isTriangle = both(valid, isTriangleType);
        const auto isBox16 = both(valid, op(spv::OpIEqual, boolean, type, uint(4u)));
        const auto isBox32 = both(within(spv::OpULessThan), op(spv::OpIEqual, boolean, type, uint(5u)));

        const auto extent = asFloat(component(ray));
        std::array<std::uint32_t, 3> origin{};
        std::array<std::uint32_t, 3> direction{};
        std::array<std::uint32_t, 3> inverse{};
        for (std::uint32_t axis = 0; axis < 3u; ++axis) {
            origin[axis] = asFloat(component(ray + 1u + axis));
            if (!a16) {
                direction[axis] = asFloat(component(ray + 4u + axis));
                inverse[axis] = asFloat(component(ray + 7u + axis));
                continue;
            }
            const auto half = [&](std::uint32_t index) {
                const auto packed = component(ray + 4u + index / 2u);
                return EmitF16BitsToF32(state, index % 2u == 0u ? op(spv::OpBitwiseAnd, u32, packed, uint(0xffffu)) : op(spv::OpShiftRightLogical, u32, packed, uint(16u)));
            };
            direction[axis] = half(axis);
            inverse[axis] = half(3u + axis);
        }

        const auto nodeDwords = [&](std::uint32_t count) {
            std::vector<std::uint32_t> dwords;
            if (state.bdaProbeFunction == 0) {
                for (std::uint32_t first = 0; first < count; first += 4u) {
                    const auto read = EmitBdaDwordReads(ctx, inst, nodeAddress, first * 4u, 4u, true);
                    dwords.insert(dwords.end(), read.begin(), read.end());
                }
                return dwords;
            }
            const auto pc = uint(inst.Flags<MemoryFlags>().pc);
            const auto bytes = uint(count * 4u);
            const auto probe = [&](std::uint32_t address, std::uint32_t length) {
                const auto physical = state.module.AllocateId();
                state.module.AddFunction(spv::OpFunctionCall, u64, physical, state.bdaProbeFunction, address, length, pc);
                return physical;
            };
            const auto usable = [&](std::uint32_t physical) {
                return both(op(spv::OpINotEqual, boolean, physical, BdaConstant(state, 0u)), op(spv::OpIEqual, boolean, op(spv::OpBitwiseAnd, u64, physical, BdaConstant(state, 3u)), BdaConstant(state, 0u)));
            };
            constexpr std::uint32_t splitDwords = 16u;
            const auto physical = probe(nodeAddress, bytes);
            auto mapped = usable(physical);
            std::array<std::uint32_t, 2> parts{physical, physical};
            if (count > splitDwords) {
                const auto whole = mapped;
                const auto part = [&](std::uint32_t offset, std::uint32_t length) {
                    return EmitValueIfElse(state, whole, u64, [&] { return op(spv::OpIAdd, u64, physical, BdaConstant(state, offset)); }, [&] { return probe(op(spv::OpIAdd, u64, nodeAddress, BdaConstant(state, offset)), uint(length)); });
                };
                parts = {part(0u, splitDwords * 4u), part(splitDwords * 4u, (count - splitDwords) * 4u)};
                mapped = both(usable(parts[0]), usable(parts[1]));
            }
            const auto unmapped = Unary(state, spv::OpLogicalNot, boolean, mapped);
            EmitIfCondition(state, unmapped, [&] { RecordBdaFault(state, nodeAddress, bytes, pc, BdaAbi::FaultReason::Unmapped); });
            StopBdaInvocationIf(state, unmapped);
            for (std::uint32_t first = 0; first < count; first += 4u) {
                const auto quad = EmitValueOrDefaultIfCondition(state, mapped, result4, ConstantU32CompositeZero(state, 4u), [&] {
                    std::array<std::uint32_t, 4> values{};
                    const bool upper = first >= splitDwords;
                    const auto base = parts[upper ? 1u : 0u];
                    for (std::uint32_t i = 0; i < 4u; ++i) {
                        const auto pointer = state.module.AllocateId();
                        state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, op(spv::OpIAdd, u64, base, BdaConstant(state, (first + i - (upper ? splitDwords : 0u)) * 4u)));
                        values[i] = state.module.AllocateId();
                        state.module.AddFunction(spv::OpLoad, u32, values[i], pointer, spv::MemoryAccessAlignedMask, 4u);
                    }
                    return compose(values);
                });
                for (std::uint32_t i = 0; i < 4u; ++i) {
                    const auto value = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeExtract, u32, value, quad, i);
                    dwords.push_back(value);
                }
            }
            return dwords;
        };
        const auto sub = [&](const std::array<std::uint32_t, 3>& a, const std::array<std::uint32_t, 3>& b) {
            return std::array<std::uint32_t, 3>{op(spv::OpFSub, f32, a[0], b[0]), op(spv::OpFSub, f32, a[1], b[1]), op(spv::OpFSub, f32, a[2], b[2])};
        };
        const auto cross = [&](const std::array<std::uint32_t, 3>& a, const std::array<std::uint32_t, 3>& b) {
            const auto term = [&](std::uint32_t i, std::uint32_t j) { return op(spv::OpFSub, f32, op(spv::OpFMul, f32, a[i], b[j]), op(spv::OpFMul, f32, a[j], b[i])); };
            return std::array<std::uint32_t, 3>{term(1, 2), term(2, 0), term(0, 1)};
        };
        const auto dot = [&](const std::array<std::uint32_t, 3>& a, const std::array<std::uint32_t, 3>& b) {
            return op(spv::OpFAdd, f32, op(spv::OpFAdd, f32, op(spv::OpFMul, f32, a[0], b[0]), op(spv::OpFMul, f32, a[1], b[1])), op(spv::OpFMul, f32, a[2], b[2]));
        };

        const auto triangle = [&] {
            const auto d = nodeDwords(16u);
            const auto isType = [&](std::uint32_t value) { return op(spv::OpIEqual, boolean, type, uint(value)); };
            const auto vertex = [&](std::array<std::uint32_t, 4> byType, std::uint32_t axis) {
                const auto at = [&](std::uint32_t index) { return asFloat(d[index * 3u + axis]); };
                return selectF(isType(3u), at(byType[3]), selectF(isType(2u), at(byType[2]), selectF(isType(1u), at(byType[1]), at(byType[0]))));
            };
            std::array<std::uint32_t, 3> v1{};
            std::array<std::uint32_t, 3> v2{};
            std::array<std::uint32_t, 3> v3{};
            for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                v1[axis] = vertex({0u, 1u, 2u, 2u}, axis);
                v2[axis] = vertex({1u, 3u, 3u, 4u}, axis);
                v3[axis] = vertex({2u, 2u, 4u, 0u}, axis);
            }
            const auto e1 = sub(v2, v1);
            const auto e2 = sub(v3, v1);
            const auto e3 = sub(origin, v1);
            const auto s1 = cross(direction, e2);
            const auto s2 = cross(e3, e1);
            auto tNum = dot(e2, s2);
            auto tDenom = dot(s1, e1);
            const auto iNum = dot(e3, s1);
            const auto jNum = dot(direction, s2);
            const auto t = op(spv::OpFDiv, f32, tNum, tDenom);
            const auto u = op(spv::OpFDiv, f32, iNum, tDenom);
            const auto v = op(spv::OpFDiv, f32, jNum, tDenom);
            const auto zero = real(0u);
            const auto one = real(0x3f800000u);
            const auto missed = either(either(either(op(spv::OpFOrdLessThan, boolean, u, zero), op(spv::OpFOrdGreaterThan, boolean, u, one)), either(op(spv::OpFOrdLessThan, boolean, v, zero), op(spv::OpFOrdGreaterThan, boolean, op(spv::OpFAdd, f32, u, v), one))), op(spv::OpFOrdLessThan, boolean, t, zero));
            const auto signedInfinity = asFloat(op(spv::OpBitwiseOr, u32, op(spv::OpBitwiseAnd, u32, asUint(tDenom), uint(0x80000000u)), uint(0x7f800000u)));
            const auto baryNum = selectF(missed, signedInfinity, tNum);
            tNum = selectF(missed, real(0x7f800000u), tNum);
            const auto realDenom = tDenom;
            tDenom = selectF(missed, one, tDenom);
            const auto triangleId = d[15];
            const auto shift = op(spv::OpShiftLeftLogical, u32, type, uint(3u));
            const auto barycentric = [&](std::uint32_t sourceShift) {
                const auto source = op(spv::OpBitwiseAnd, u32, op(spv::OpShiftRightLogical, u32, triangleId, op(spv::OpIAdd, u32, shift, uint(sourceShift))), uint(3u));
                const auto rest = op(spv::OpFSub, f32, op(spv::OpFSub, f32, realDenom, iNum), jNum);
                return selectF(op(spv::OpIEqual, boolean, source, uint(1u)), iNum, selectF(op(spv::OpIEqual, boolean, source, uint(2u)), jNum, rest));
            };
            const auto hit = Unary(state, spv::OpLogicalNot, boolean, missed);
            return compose({selectU(barycentrics, asUint(baryNum), asUint(tNum)), selectU(barycentrics, asUint(realDenom), asUint(tDenom)), selectU(barycentrics, asUint(barycentric(0u)), op(spv::OpIAdd, u32, triangleId, type)), selectU(barycentrics, asUint(barycentric(2u)), selectU(hit, uint(1u), uint(0u)))});
        };

        const auto boxes = [&](bool fp16) {
            const auto d = nodeDwords(fp16 ? 16u : 28u);
            const auto bound = [&](std::uint32_t child, std::uint32_t index) {
                const auto position = child * 6u + index;
                if (!fp16) {
                    return asFloat(d[4u + position]);
                }
                const auto packed = d[4u + position / 2u];
                return EmitF16BitsToF32(state, position % 2u == 0u ? op(spv::OpBitwiseAnd, u32, packed, uint(0xffffu)) : op(spv::OpShiftRightLogical, u32, packed, uint(16u)));
            };
            const auto nanMax = [&](std::uint32_t a, std::uint32_t b) { return selectF(either(isNan(b), op(spv::OpFOrdGreaterThan, boolean, a, b)), a, b); };
            const auto nanMin = [&](std::uint32_t a, std::uint32_t b) { return selectF(either(isNan(b), op(spv::OpFOrdLessThan, boolean, a, b)), a, b); };
            const auto zero = real(0u);
            const auto growFactor = op(spv::OpFAdd, f32, real(0x3f800000u), op(spv::OpFMul, f32, Unary(state, spv::OpConvertUToF, f32, boxGrow), real(0x33800000u)));
            std::array<std::uint32_t, 4> children{};
            std::array<std::uint32_t, 4> keys{};
            auto rayNan = either(isNan(origin[0]), isNan(inverse[0]));
            for (std::uint32_t axis = 1; axis < 3u; ++axis) rayNan = either(rayNan, either(isNan(origin[axis]), isNan(inverse[axis])));
            for (std::uint32_t child = 0; child < 4u; ++child) {
                std::uint32_t enter = 0;
                std::uint32_t leave = 0;
                for (std::uint32_t axis = 0; axis < 3u; ++axis) {
                    const auto planeMin = op(spv::OpFMul, f32, op(spv::OpFSub, f32, bound(child, axis), origin[axis]), inverse[axis]);
                    const auto planeMax = op(spv::OpFMul, f32, op(spv::OpFSub, f32, bound(child, axis + 3u), origin[axis]), inverse[axis]);
                    const auto positive = op(spv::OpFOrdGreaterThanEqual, boolean, inverse[axis], zero);
                    const auto near = selectF(positive, planeMin, planeMax);
                    const auto far = selectF(positive, planeMax, planeMin);
                    enter = axis == 0u ? near : nanMax(enter, near);
                    leave = axis == 0u ? far : nanMin(leave, far);
                }
                const auto nan = either(rayNan, either(isNan(enter), isNan(leave)));
                const auto minT = selectF(nan, real(0x7f800000u), selectF(op(spv::OpFOrdGreaterThan, boolean, enter, zero), enter, zero));
                const auto maxT = selectF(nan, real(0xff800000u), selectF(op(spv::OpFOrdLessThan, boolean, leave, extent), leave, extent));
                const auto hit = op(spv::OpFOrdLessThanEqual, boolean, minT, op(spv::OpFMul, f32, maxT, growFactor));
                children[child] = selectU(hit, d[child], invalid);
                keys[child] = minT;
            }
            auto sorted = children;
            for (const auto [a, b] : std::array<std::pair<std::uint32_t, std::uint32_t>, 5>{{{0, 2}, {1, 3}, {0, 1}, {2, 3}, {1, 2}}}) {
                const auto bValid = op(spv::OpINotEqual, boolean, sorted[b], invalid);
                const auto aInvalid = op(spv::OpIEqual, boolean, sorted[a], invalid);
                const auto swap = either(both(bValid, op(spv::OpFOrdLessThan, boolean, keys[b], keys[a])), aInvalid);
                const auto sortedA = selectU(swap, sorted[b], sorted[a]);
                const auto sortedB = selectU(swap, sorted[a], sorted[b]);
                const auto keyA = selectF(swap, keys[b], keys[a]);
                const auto keyB = selectF(swap, keys[a], keys[b]);
                sorted[a] = sortedA;
                sorted[b] = sortedB;
                keys[a] = keyA;
                keys[b] = keyB;
            }
            for (std::uint32_t child = 0; child < 4u; ++child) {
                children[child] = selectU(boxSort, sorted[child], children[child]);
            }
            return compose(children);
        };

        const auto isTrianglePastEnd = both(isTriangleType, op(spv::OpUGreaterThan, boolean, nodeIndex, lastNode));
        const auto untested = [&](std::uint32_t pastEnd) { return selectU(isImage, selectU(isTrianglePastEnd, pastEnd, invalid), uint(0u)); };
        const auto none = compose({untested(uint(0x7f800000u)), untested(uint(0x3f800000u)), untested(selectU(barycentrics, uint(0u), invalid)), untested(uint(0u))});
        const auto tested = EmitValueOrDefaultIfCondition(state, isTriangle, result4, none, triangle);
        const auto box16 = EmitValueOrDefaultIfCondition(state, isBox16, result4, tested, [&] { return boxes(true); });
        return EmitValueOrDefaultIfCondition(state, isBox32, result4, box16, [&] { return boxes(false); });
    };
    const auto inactive = compose({invalid, invalid, invalid, invalid});
    ctx.Define(inst, EmitValueOrDefaultIfCondition(state, ctx.Arg(inst, 2), result4, inactive, query));
}

}
