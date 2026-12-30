#include "BdaAbi.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "PipelineSpecialization.hpp"
#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

int GraphicsFieldsRequest(const std::filesystem::path& directory, bool formats) {
    using namespace ShaderRecompiler;
    const char* mode = formats ? "1" : "stride";
#ifdef _WIN32
    const bool set = _putenv_s(PipelineSpecialization::RuntimeGraphicsFieldsSwitch, mode) == 0 && _putenv_s(PipelineSpecialization::RuntimeDescriptorFieldsSwitch, "") == 0;
#else
    const bool set = setenv(PipelineSpecialization::RuntimeGraphicsFieldsSwitch, mode, 1) == 0 && unsetenv(PipelineSpecialization::RuntimeDescriptorFieldsSwitch) == 0;
#endif
    if (!set || !PipelineSpecialization::RuntimeGraphicsFields(false) || PipelineSpecialization::RuntimeGraphicsFormats(false) != formats || PipelineSpecialization::RuntimeDescriptorFields(true)) throw std::runtime_error(std::string("cannot set run-time graphics fields to ") + mode + " alone to write a request captured with them");
    std::filesystem::create_directories(directory);
    const std::vector<std::uint32_t> code{0xe00c2000u, 0x80000105u, 0xe0002000u, 0x80010605u, 0xbf8c3f70u, 0x06020d01u, 0xf80008cfu, 0x04030201u, 0xbf810000u};
    const std::array<std::uint32_t, 8> userData{0x00300000u, 16u << 16u, 3u, 0xfacu | (77u << 12u) | (1u << 28u), 0x00400000u, 4u << 16u, 3u, 0xfacu | (22u << 12u) | (1u << 28u)};
    const std::array<MemoryRegion, 1> regions{{{0x60000u, std::as_bytes(std::span(code))}}};
    const std::array<std::uint32_t, 4> capabilities{spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityClipDistance};
    const std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Vertex, 0x60000u, code, 0, {}};
    request.context.waveSize = 64u;
    request.context.userData = userData;
    request.context.memory = regions;
    request.context.vertex.emplace();
    request.target.vulkanVersion = 0x00401000u;
    request.target.spirvVersion = 0x00010300u;
    request.target.subgroupSize = 32u;
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.descriptorLimits = DescriptorTargetLimits{1u << 20u, 7u, 1u << 20u, 1u << 20u, 1u << 20u, 9u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u};
    request.layout.pushConstantSizeBytes = 128u;
    request.graphics = GraphicsCompileContext{0u, {}, std::nullopt, std::nullopt, {}};
    request.graphics->specializedImageSelectors = true;
    request.useCache = false;
    const auto text = RequestSerializer{}.Serialize(request);
    if (RequestSerializer::Version(text) != GraphicsFieldsRequestVersion) throw std::runtime_error("a request captured with run-time graphics fields did not take the graphics fields request version");
    const auto replayed = RequestSerializer{}.Deserialize(text);
    if (replayed.runtimeGraphicsFields != (formats ? RuntimeGraphicsFieldsAll : RuntimeGraphicsFieldsStride) || replayed.runtimeDescriptorFields != std::optional<bool>(false)) throw std::runtime_error("the request did not record its run-time graphics fields without run-time descriptor fields");
    if (!replayed.request.graphics.has_value() || !replayed.request.graphics->specializedImageSelectors) throw std::runtime_error("the request did not record its specialized image selectors");
    if (!replayed.request.target.descriptorLimits.has_value() || replayed.request.target.descriptorLimits->stageStorageBuffers != 7u || replayed.request.target.descriptorLimits->setStorageBuffers != 9u) throw std::runtime_error("the request did not record the device's descriptor limits");
    if (RequestSerializer{}.Serialize(replayed.request) != text) throw std::runtime_error("a request captured with run-time graphics fields did not serialize back to the same text");
    const auto compiled = Recompile(request);
    const auto module = compiled.spirv.Words();
    const std::string name = formats ? "graphics_fields_all" : "graphics_fields";
    std::ofstream file(directory / (name + ".req"), std::ios::binary);
    file << text;
    std::ofstream expected(directory / (name + ".spv"), std::ios::binary);
    expected.write(reinterpret_cast<const char*>(module.data()), static_cast<std::streamsize>(module.size_bytes()));
    file.close();
    expected.close();
    if (!file || !expected) throw std::runtime_error("cannot write synthetic replay request");
    std::printf("graphics fields request written (%zu SPIR-V words)\n", module.size());
    return 0;
}

int main(int argc, char** argv) try {
    if (argc == 3 && std::string_view(argv[2]) == "--graphics-fields") return GraphicsFieldsRequest(argv[1], false);
    if (argc == 3 && std::string_view(argv[2]) == "--graphics-fields-all") return GraphicsFieldsRequest(argv[1], true);
    if (argc != 2) return 2;
    using namespace ShaderRecompiler;
#ifdef _WIN32
    const bool runtimeFields = _putenv_s(PipelineSpecialization::RuntimeDescriptorFieldsSwitch, "1") == 0 && _putenv_s(PipelineSpecialization::RuntimeGraphicsFieldsSwitch, "") == 0;
#else
    const bool runtimeFields = setenv(PipelineSpecialization::RuntimeDescriptorFieldsSwitch, "1", 1) == 0 && unsetenv(PipelineSpecialization::RuntimeGraphicsFieldsSwitch) == 0;
#endif
    if (!runtimeFields || !PipelineSpecialization::RuntimeDescriptorFields(true) || PipelineSpecialization::RuntimeGraphicsFields(false)) throw std::runtime_error("cannot turn on run-time descriptor fields alone to write a request captured with them");
    const std::filesystem::path directory = argv[1];
    std::filesystem::create_directories(directory);
    const std::vector<std::uint32_t> code{0xf4000400u, 0xfa000050u, 0xf4080500u, 0xfa000020u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xbf068010u, 0xbf850006u, 0xf40c0200u, 0xfa000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u};
    std::array<std::uint32_t, 32> srt{};
    srt[0] = 0x12345678u;
    srt[1] = 0xffffffffu;
    srt[2] = 0xffffffffu;
    srt[3] = 0x20000000u;
    srt[16] = 0x100000u;
    srt[18] = 16u;
    srt[19] = 0xfacu;
    const std::array<std::uint32_t, 2> userData{0x200000u, 0u};
    const std::array<MemoryRegion, 1> regions{{{0x200000u, std::as_bytes(std::span(srt))}}};
    const std::array<std::uint32_t, 4> capabilities{spv::CapabilityImageGatherExtended, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess};
    const std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x22000u, code, 0, {}};
    request.context.waveSize = 32u;
    request.context.userData = userData;
    request.context.memory = regions;
    request.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00401000u;
    request.target.spirvVersion = 0x00010300u;
    request.target.subgroupSize = 32u;
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.layout.pushConstantSizeBytes = 128u;
    for (const auto mode : {0u, 1u}) {
        srt[20] = mode;
        std::ofstream file(directory / (mode == 0u ? "inactive.req" : "invalid.req"), std::ios::binary);
        file << RequestSerializer{}.Serialize(request);
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    {
        srt[20] = 0u;
        auto captured = request;
        captured.target.descriptorLimits = DescriptorTargetLimits{1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u, 1u << 20u};
        const auto text = RequestSerializer{}.Serialize(captured);
        if (RequestSerializer::Version(text) != DescriptorLimitsRequestVersion || RequestSerializer::Version(RequestSerializer{}.Serialize(request)) == DescriptorLimitsRequestVersion) throw std::runtime_error("a request with descriptor limits and one without did not take the two request versions");
        std::ofstream file(directory / "runtime_fields.req", std::ios::binary);
        file << text;
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    {
        auto layered = request;
        layered.graphics.emplace();
        layered.graphics->meshLayerLocation = 3u;
        std::ofstream file(directory / "layer.req", std::ios::binary);
        file << RequestSerializer{}.Serialize(layered);
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    const std::array<std::uint32_t, 7> globalCode{0x7e020280u, 0xdc308000u, 0x027d0000u, 0xbf8c3f70u, 0xdc708000u, 0x007d0200u, 0xbf810000u};
    request.shader.code = globalCode;
    for (const auto& [name, version] : {std::pair{"this_abi.req", BdaAbi::Version}, std::pair{"earlier_abi.req", BdaAbi::Version - 1u}, std::pair{"later_abi.req", BdaAbi::Version + 1u}, std::pair{"no_abi.req", 0u}}) {
        request.target.bdaAbiVersion = version;
        std::ofstream file(directory / name, std::ios::binary);
        file << RequestSerializer{}.Serialize(request);
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    const std::array<std::uint32_t, 19> ldsCode{
        0x34040082u, 0x4a020081u, 0xd8340000u, 0x00000102u, 0xbf8cc07fu, 0xbf8a0000u, 0x7da800ffu, 0x00000080u,
        0xbf880006u, 0xd8d80200u, 0x03000002u, 0xbf8cc07fu, 0x4a020701u, 0xd8340000u, 0x00000102u, 0xbefe03c1u,
        0xbf8cc07fu, 0xbf8a0000u, 0xbf810000u,
    };
    const std::array<std::uint32_t, 2> ldsCapabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform};
    const std::array<std::string_view, 1> ldsExtensions{"SPV_KHR_storage_buffer_storage_class"};
    RecompileRequest lds{};
    lds.shader = {ShaderStage::Compute, 0x20000u, ldsCode, 0, {}};
    lds.context.waveSize = 32u;
    lds.context.compute = ShaderComputeStageInfo{{256u, 1u, 1u}, 512u, {false, false, false}, false, 1u};
    lds.target.vulkanVersion = 0x00403000u;
    lds.target.spirvVersion = 0x00010600u;
    lds.target.subgroupSize = 32u;
    lds.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    lds.target.supportedCapabilities = ldsCapabilities;
    lds.target.supportedExtensions = ldsExtensions;
    lds.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    lds.target.maxWorkgroupInvocations = 1024u;
    lds.target.maxWorkgroupSharedMemoryBytes = 49152u;
    lds.layout = {0, 0, 0, 128};
    {
        std::ofstream file(directory / "lds.req", std::ios::binary);
        file << RequestSerializer{}.Serialize(lds);
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    const std::array<std::uint32_t, 1> endProgram{0xbf810000u};
    RecompileRequest pixel{};
    pixel.shader = {ShaderStage::Fragment, 0x24000u, endProgram, 0, {}};
    pixel.context.waveSize = 64u;
    pixel.context.pixel = ShaderPixelStageInfo{};
    pixel.context.pixel->interpolatorCount = 3u;
    pixel.context.pixel->interpolatorSettings[0] = 0x0u;
    pixel.context.pixel->interpolatorSettings[1] = 0x401u;
    pixel.context.pixel->interpolatorSettings[2] = 0x423u;
    pixel.context.pixel->inputAddr = 0x1002u;
    pixel.target = lds.target;
    for (const auto& [name, frontFace, allBits] : {std::tuple{"pixel_unused.req", false, false}, std::tuple{"pixel_float.req", true, false}, std::tuple{"pixel_all_bits.req", true, true}}) {
        pixel.context.pixel->frontFace = frontFace;
        pixel.context.pixel->frontFaceAllBits = allBits;
        std::ofstream file(directory / name, std::ios::binary);
        file << RequestSerializer{}.Serialize(pixel);
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    RecompileRequest vertex{};
    vertex.shader = {ShaderStage::Vertex, 0x26000u, endProgram, 0, {}};
    vertex.context.waveSize = 64u;
    vertex.context.vertex = ShaderVertexStageInfo{};
    vertex.context.vertex->resourcesNum = 1u;
    vertex.context.vertex->resources[0].fields = {0x22f7e3f8u, 0x00280010u, 0x6b7u, 0x32facu};
    vertex.context.vertex->resourcesDst[0] = {12, 3, 5, 1u};
    vertex.context.vertex->fetchEmbedded = true;
    vertex.target = lds.target;
    {
        std::ofstream file(directory / "vertex.req", std::ios::binary);
        file << RequestSerializer{}.Serialize(vertex);
        if (!file) throw std::runtime_error("cannot write synthetic replay request");
    }
    std::puts("synthetic guarded replay requests written");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
