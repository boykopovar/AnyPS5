#include "ShaderCompatibilityFixtures.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "WgslBackend/WgslEmitter.hpp"
#include "WgslBackend/WgslTarget.hpp"
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace ShaderRecompiler;
using namespace ShaderRecompiler::Tests;

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("wgsl target: " + message);
}

IrProgram ModuleProgram(IrShaderStage stage) {
    IrProgram program;
    program.Resources().stage = stage;
    program.SetWaveSize(32u);
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    program.Metadata().blockInfo.push_back({.id = block.Id()});
    IrBuilder builder(program);
    builder.SetInsertionPoint(block);
    if (stage == IrShaderStage::Compute) {
        program.Resources().memoryInfo.push_back({.kind = ResourceKind::Lds});
        (void)builder.Emit(IrOpcode::WriteSharedU32, IrType::Void,
            {&builder.Constant(0u), &builder.Constant(1u), &builder.ConstantBool(true)}, MemoryFlags{});
    } else {
        program.Info().inputs.push_back({.kind = StageInputKind::Parameter, .location = 0u, .componentCount = 4u});
        auto& attribute = builder.Emit(IrOpcode::GetAttribute, IrType::U32,
            {&builder.Constant(0u), &builder.Constant(0u)}, stage == IrShaderStage::Vertex ? 1u : 0u);
        auto& data = builder.Emit(IrOpcode::CompositeConstructU32x4, IrType::Vec4U32,
            {&attribute, &builder.Constant(0u), &builder.Constant(0u), &builder.Constant(0x3f800000u)});
        program.Metadata().exportInfo.push_back({
            .kind = stage == IrShaderStage::Pixel ? ExportTargetKind::Mrt : ExportTargetKind::Position, .en = 15u});
        (void)builder.Emit(IrOpcode::SetAttribute, IrType::Void, {&data, &builder.ConstantBool(true)}, ExportFlags{});
    }
    return program;
}

void CheckChangedModule(const WgslSource& source, const ShaderStageInputInfo& info,
                        const std::shared_ptr<const WgslModule>& original, std::string_view expected, const std::string& what) {
    const auto changed = source.Module(info, {}, {});
    Check(changed != original && changed->source != original->source, what + ": reused stale WGSL module");
    Check(changed->source.find(expected) != std::string::npos, what + ": unexpected WGSL");
    Check(source.Module(info, {}, {}) == changed, what + ": identical input did not reuse module");
}

void CheckRejectedModule(const WgslSource& source, const ShaderStageInputInfo& info, std::string_view expected) {
    try {
        (void)source.Module(info, {}, {});
    } catch (const std::runtime_error& error) {
        Check(std::string_view(error.what()).find(expected) != std::string_view::npos, "unexpected WGSL rejection");
        return;
    }
    Check(false, "invalid input reused an earlier WGSL module");
}

void CheckComputeModuleInputs() {
    const WgslSource source(ModuleProgram(IrShaderStage::Compute));
    ShaderComputeInputInfo compute{};
    compute.threadsNum[0] = 8u;
    compute.threadsNum[1] = 2u;
    compute.threadsNum[2] = 1u;
    compute.ldsSizeDwords = 16u;
    const auto baseline = compute;
    const ShaderStageInputInfo info{.compute = &compute};
    const auto original = source.Module(info, {}, {});
    compute.threadsNum[0] = 4u;
    CheckChangedModule(source, info, original, "@workgroup_size(4, 2, 1)", "workgroup X");
    compute = baseline;
    compute.threadsNum[1] = 3u;
    CheckChangedModule(source, info, original, "@workgroup_size(8, 3, 1)", "workgroup Y");
    compute = baseline;
    compute.threadsNum[2] = 2u;
    CheckChangedModule(source, info, original, "@workgroup_size(8, 2, 2)", "workgroup Z");
    compute = baseline;
    compute.ldsSizeDwords = 32u;
    CheckChangedModule(source, info, original, "aps5_lds: array<u32, 32>", "LDS size");
    compute.ldsSizeDwords = 0u;
    CheckRejectedModule(source, info, "without an LDS allocation");
    CheckRejectedModule(source, {}, "compute input info is missing");
    compute = baseline;
    Check(source.Module(info, {}, {}) == original, "restored compute input did not reuse its module");
    const auto copy = compute;
    Check(source.Module({.compute = &copy}, {}, {}) == original, "equal compute input at a different address did not reuse its module");
}

void CheckPixelModuleInputs() {
    const WgslSource source(ModuleProgram(IrShaderStage::Pixel));
    ShaderPixelInputInfo pixel{};
    pixel.inputNum = 1u;
    pixel.targetOutputMode[0] = 4u;
    const auto baseline = pixel;
    const ShaderStageInputInfo info{.pixel = &pixel};
    const auto original = source.Module(info, {}, {});
    Check(original->source.find("target0: vec4<f32>") != std::string::npos, "expected float output");
    pixel.targetOutputMode[0] = 7u;
    CheckChangedModule(source, info, original, "target0: vec4<u32>", "integer render target");
    pixel = baseline;
    pixel.interpolatorSettings[0] = 2u;
    CheckChangedModule(source, info, original, "@location(2) @interpolate(perspective, center)", "pixel slot");
    pixel.interpolatorSettings[0] = 0x400u;
    const auto flat = source.Module(info, {}, {});
    Check(flat->source.find("@interpolate(flat)") != std::string::npos, "expected flat interpolation");
    pixel.customInterpolationMask = 1u;
    CheckChangedModule(source, info, flat, "@interpolate(perspective, center)", "custom interpolation mask");
    pixel = baseline;
    pixel.psNoPerspective = true;
    CheckChangedModule(source, info, original, "@interpolate(linear, center)", "linear interpolation");
    pixel = baseline;
    pixel.interpolatorSettings[0] = 0x220u;
    CheckChangedModule(source, info, original, "0x3f800000u", "default pixel input");
    pixel = baseline;
    pixel.inputNum = 0u;
    CheckRejectedModule(source, info, "pixel interpolator index is out of range");
    pixel = baseline;
    pixel.psAlphaToCoverage = true;
    CheckRejectedModule(source, info, "alpha to coverage");
    CheckRejectedModule(source, {}, "pixel input info is missing");
    pixel = baseline;
    Check(source.Module(info, {}, {}) == original, "restored pixel input did not reuse its module");
}

void CheckVertexModuleInputs() {
    const WgslSource source(ModuleProgram(IrShaderStage::Vertex));
    ShaderVertexInputInfo vertex{};
    vertex.fetchEmbedded = true;
    const ShaderStageInputInfo info{.vertex = &vertex};
    const auto original = source.Module(info, {}, {});
    vertex.clipSpace.enabled = true;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        vertex.clipSpace.scale[axis] = 2.0f;
        vertex.clipSpace.offset[axis] = 3.0f;
        vertex.clipSpace.halfExtent[axis] = 4.0f;
    }
    CheckChangedModule(source, info, original, "bitcast<f32>(0x40800000u)", "clip-space transform");
    const auto transformed = source.Module(info, {}, {});
    const auto baseline = vertex;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        vertex.clipSpace.scale[axis] = 5.0f;
        CheckChangedModule(source, info, transformed, "bitcast<f32>(0x40a00000u)", "clip-space scale");
        vertex = baseline;
        vertex.clipSpace.offset[axis] = 0.0f;
        const auto positiveZero = source.Module(info, {}, {});
        vertex.clipSpace.offset[axis] = -0.0f;
        CheckChangedModule(source, info, positiveZero, "bitcast<f32>(0x80000000u)", "clip-space signed zero offset");
        vertex = baseline;
        vertex.clipSpace.halfExtent[axis] = 6.0f;
        CheckChangedModule(source, info, transformed, "bitcast<f32>(0x40c00000u)", "clip-space half extent");
        vertex = baseline;
    }
    vertex.fetchEmbedded = false;
    CheckRejectedModule(source, info, "invalid prepared vertex attribute");
    CheckRejectedModule(source, {}, "invalid prepared vertex attribute");
    vertex = baseline;
    Check(source.Module(info, {}, {}) == transformed, "restored vertex input did not reuse its module");
}

struct Reference {
    std::size_t keyWords;
    std::uint64_t keyHash;
    std::size_t spirvWords;
    std::uint64_t spirvHash;
    std::size_t artifactBytes;
    std::uint64_t artifactHash;
};

constexpr std::array<Reference, 3> MainReference{{
    {83, 0xa6e147d496e0c2e2ull, 702, 0x755e8a7b8126e908ull, 3299, 0x3f547d2ae99159f8ull},
    {83, 0x0038c0712f3f4488ull, 891, 0x82406d35452c7231ull, 4055, 0xa2856fa4190021f5ull},
    {83, 0x164ee4d1faffa9faull, 1125, 0x56b3efb2c367137eull, 4991, 0x8d56a3da60f5cdadull},
}};

void CheckKeys(const CompatibilityProgram& program, const std::string& what) {
    const auto spirv = CompatibilityKey(program.Request(VulkanTarget(), true));
    auto wgslTarget = VulkanTarget();
    wgslTarget.wgsl = true;
    const auto wgsl = CompatibilityKey(program.Request(wgslTarget, true));
    Check(wgsl.size() == spirv.size() + 1 && wgsl != spirv, what + ": WGSL has no separate key");
}

void CheckSeparation(const CompatibilityProgram& program, std::size_t index, const std::string& what) {
    const auto fresh = Recompile(program.Request(VulkanTarget(), false));
    Check(fresh.spirv.Words().size() >= 5 && fresh.spirv.Words()[0] == spv::MagicNumber, what + ": no SPIR-V module");
    Check(fresh.wgsl.empty(), what + ": a SPIR-V target produced WGSL");
    const auto nativeKey = CompatibilityKey(program.Request(VulkanTarget(), false));
    const auto artifact = CompatibilityArtifact(fresh);
    const auto& reference = MainReference[index];
    Check(nativeKey.size() == reference.keyWords && CompatibilityHash(std::as_bytes(std::span(nativeKey))) == reference.keyHash, what + ": native key differs from main");
    Check(fresh.spirv.size() == reference.spirvWords && CompatibilityHash(std::as_bytes(fresh.spirv.Words())) == reference.spirvHash, what + ": SPIR-V differs from main");
    Check(artifact.size() == reference.artifactBytes && CompatibilityHash(artifact) == reference.artifactHash, what + ": encoded artifact differs from main");
    const auto before = Recompile(program.Request(VulkanTarget(), true));
    auto webGpu = program.Request(WebGpuTarget(), true);
    webGpu.layout = {0, 0, 0, 0};
    const auto wgsl = Recompile(webGpu);
    Check(!wgsl.wgsl.empty(), what + ": the WebGPU target produced no WGSL");
    const auto after = Recompile(program.Request(VulkanTarget(), true));
    Check(after.cacheHit, what + ": the SPIR-V request after the WGSL one was not served from the cache");
    Check(before.wgsl.empty() && after.wgsl.empty(), what + ": a cached SPIR-V result carries WGSL");
    const auto expected = CompatibilityArtifact(fresh);
    Check(CompatibilityArtifact(before) == expected, what + ": the cached SPIR-V result differs from an uncached compile");
    Check(CompatibilityArtifact(after) == expected, what + ": the SPIR-V result changed after the WebGPU target compiled the same program");
}

}

int main(int argc, char** argv) {
    try {
        if (argc != 1 && (argc != 3 || std::string(argv[1]) != "--emit-wgsl")) throw std::runtime_error("expected --emit-wgsl <directory>");
        if (argc == 3) std::filesystem::create_directories(argv[2]);
        CheckPixelModuleInputs();
        CheckVertexModuleInputs();
        CheckComputeModuleInputs();
        std::puts("WGSL module input cache tests passed (pixel, vertex, compute)");
        const auto programs = CompatibilityPrograms();
        for (std::size_t index = 0; index < programs.size(); ++index) {
            const auto what = "program " + std::to_string(index);
            CheckKeys(programs[index], what);
            CheckSeparation(programs[index], index, what);
            if (argc == 3) {
                auto request = programs[index].Request(WebGpuTarget(), false);
                request.layout = {0, 0, 0, 0};
                const auto result = Recompile(request);
                std::ofstream output(std::filesystem::path(argv[2]) / ("program-" + std::to_string(index) + ".cs.wgsl"));
                if (!(output << result.wgsl)) throw std::runtime_error("cannot write WGSL fixture");
            }
        }
        std::printf("wgsl target tests passed (%zu programs)\n", programs.size());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
