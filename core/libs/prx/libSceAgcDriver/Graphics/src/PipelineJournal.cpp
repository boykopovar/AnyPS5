#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <zstd.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <pthread.h>
#include <sys/qos.h>
#endif

namespace AgcDriver::Graphics {

namespace {

static_assert(sizeof(VkPipelineColorBlendAttachmentState) == 32, "VkPipelineColorBlendAttachmentState changed: update the recipe codec");
static_assert(sizeof(VkStencilOpState) == 28, "VkStencilOpState changed: update the recipe codec");
static_assert(sizeof(VkVertexInputBindingDescription) == 12, "VkVertexInputBindingDescription changed: update the recipe codec");
static_assert(sizeof(VkVertexInputAttributeDescription) == 16, "VkVertexInputAttributeDescription changed: update the recipe codec");
#if defined(__linux__) && defined(__x86_64__) && defined(__GLIBCXX__)
static_assert(sizeof(State) == 1088, "State changed: update CanonicalPipelineState and the recipe codec");
static_assert(sizeof(ShaderStages) == 172, "ShaderStages changed: update the recipe codec");
static_assert(sizeof(ShaderRecompiler::MeshConfiguration) == 44, "MeshConfiguration changed: update the recipe codec");
static_assert(sizeof(ShaderRecompiler::TessellationConfiguration) == 40, "TessellationConfiguration changed: update the recipe codec");
#endif

struct AnyField {
    template<typename TField>
    operator TField() const;
};

template<typename TStruct, std::size_t... Index>
constexpr bool bracedWith(std::index_sequence<Index...>) {
    return requires { TStruct{(static_cast<void>(Index), AnyField{})...}; };
}

template<typename TStruct, std::size_t Count = 0>
constexpr std::size_t fieldCount() {
    if constexpr (bracedWith<TStruct>(std::make_index_sequence<Count + 1>{})) {
        return fieldCount<TStruct, Count + 1>();
    } else {
        return Count;
    }
}

static_assert(fieldCount<ShaderRecompiler::CompiledShaderArtifact>() == 43, "CompiledShaderArtifact changed: update encodeStage and decodeStage if pipeline creation reads the new field");
static_assert(fieldCount<ShaderRecompiler::ShaderInvocation>() == 15, "ShaderInvocation changed: update encodeStage and decodeStage if pipeline creation reads the new field");
static_assert(fieldCount<ShaderRecompiler::DescriptorBinding>() == 32, "DescriptorBinding changed: update encodeStage and decodeStage if pipeline creation reads the new field");

constexpr std::uint32_t FileMagic = 0x4c4a5041u;
// Bumped when the recipe codec, CanonicalPipelineState or the store key change in a way the
// layout guards above do not catch (a field renumbered or reinterpreted at the same size).
static_assert(PipelineRecipeFormat == 23u && PipelineJournalFileFormat == 24u, "journal records store a recipe without its version: raise PipelineJournalFileFormat with PipelineRecipeFormat");
constexpr std::uint32_t ModuleRecord = 1u;
constexpr std::uint32_t GraphicsRecord = 2u;
constexpr std::uint32_t ComputeRecord = 3u;
constexpr std::uint64_t RecordAlignment = 8u;

struct FileHeader {
    std::uint32_t magic;
    std::uint32_t format;
    std::uint32_t runtimeAbi;
    std::uint32_t generation;
    std::uint64_t sourceVersion;
    std::uint64_t device;
};
static_assert(sizeof(FileHeader) == 32 && std::is_trivially_copyable_v<FileHeader>);

struct RecordHeader {
    std::uint32_t kind;
    std::uint32_t reserved;
    std::uint64_t payloadBytes;
    std::uint64_t payloadHash;
};
static_assert(sizeof(RecordHeader) == 24 && std::is_trivially_copyable_v<RecordHeader>);

class Writer {
public:
    explicit Writer(std::vector<std::byte>& out) : out(out) {}

    template<typename TValue>
    void Raw(const TValue& value) requires std::is_trivially_copyable_v<TValue> {
        const auto offset = out.size();
        out.resize(offset + sizeof(value));
        std::memcpy(out.data() + offset, &value, sizeof(value));
    }

    void Bool(bool value) { Raw<std::uint8_t>(value ? 1u : 0u); }
    void U32(std::uint32_t value) { Raw(value); }
    void U64(std::uint64_t value) { Raw(value); }

    template<typename TValue>
    void Raws(std::span<const TValue> values) requires std::is_trivially_copyable_v<TValue> {
        U64(values.size());
        for (const auto& value : values) Raw(value);
    }

private:
    std::vector<std::byte>& out;
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : bytes(bytes) {}

    [[nodiscard]] bool Ok() const { return ok; }
    [[nodiscard]] bool Done() const { return ok && position == bytes.size(); }
    void Fail() { ok = false; }

    template<typename TValue>
    [[nodiscard]] TValue Raw() requires std::is_trivially_copyable_v<TValue> {
        TValue value{};
        if (!ok || bytes.size() - position < sizeof(value)) {
            ok = false;
            return value;
        }
        std::memcpy(&value, bytes.data() + position, sizeof(value));
        position += sizeof(value);
        return value;
    }

    [[nodiscard]] bool Bool() {
        const auto value = Raw<std::uint8_t>();
        if (value > 1u) ok = false;
        return ok && value == 1u;
    }

    [[nodiscard]] std::uint32_t U32() { return Raw<std::uint32_t>(); }
    [[nodiscard]] std::uint64_t U64() { return Raw<std::uint64_t>(); }

    template<typename TValue>
    [[nodiscard]] TValue Enum(TValue last) {
        const auto value = U32();
        if (value > static_cast<std::uint32_t>(last)) ok = false;
        return ok ? static_cast<TValue>(value) : TValue{};
    }

    template<typename TValue>
    void Raws(std::vector<TValue>& values, std::size_t limit) requires std::is_trivially_copyable_v<TValue> {
        List(values, limit, [](Reader& reader) { return reader.Raw<TValue>(); });
    }

    template<typename TValue, typename TDecode>
    void List(std::vector<TValue>& values, std::size_t limit, TDecode decode) {
        const auto count = U64();
        if (!ok || count > limit || count > (bytes.size() - position) / sizeof(TValue)) {
            ok = false;
            values.clear();
            return;
        }
        values.resize(static_cast<std::size_t>(count));
        for (auto& value : values) value = decode(*this);
    }

private:
    std::span<const std::byte> bytes;
    std::size_t position = 0;
    bool ok = true;
};

template<typename TValue>
void encodeOptional(Writer& writer, const std::optional<TValue>& value, void (*encode)(Writer&, const TValue&)) {
    writer.Bool(value.has_value());
    if (value) encode(writer, *value);
}

void encodeMesh(Writer& writer, const ShaderRecompiler::MeshConfiguration& mesh) {
    for (const auto value : {mesh.inputPrimitive, mesh.primitivesPerGroup, mesh.verticesPerGroup, mesh.maxVertices, mesh.maxPrimitives, mesh.threadsPerGroup, mesh.ldsSizeDwords, mesh.provokingVertex, mesh.esgsItemSize, mesh.outputPrimitiveSize, mesh.verticesPerPrimitive}) writer.U32(value);
}

void decodeMesh(Reader& reader, ShaderRecompiler::MeshConfiguration& mesh) {
    for (auto* value : {&mesh.inputPrimitive, &mesh.primitivesPerGroup, &mesh.verticesPerGroup, &mesh.maxVertices, &mesh.maxPrimitives, &mesh.threadsPerGroup, &mesh.ldsSizeDwords, &mesh.provokingVertex, &mesh.esgsItemSize, &mesh.outputPrimitiveSize, &mesh.verticesPerPrimitive}) *value = reader.U32();
}

void encodeTessellation(Writer& writer, const ShaderRecompiler::TessellationConfiguration& tessellation) {
    for (const auto value : {tessellation.inputControlPoints, tessellation.outputControlPoints, tessellation.domain, tessellation.partitioning, tessellation.outputTopology, tessellation.patchesPerGroup, tessellation.primitiveGroupSize}) writer.U32(value);
    writer.Bool(tessellation.breakAtInstance);
    writer.U32(tessellation.instancePatches);
    writer.Bool(tessellation.drawParameters);
    writer.Bool(tessellation.mergedHull);
}

void decodeTessellation(Reader& reader, ShaderRecompiler::TessellationConfiguration& tessellation) {
    for (auto* value : {&tessellation.inputControlPoints, &tessellation.outputControlPoints, &tessellation.domain, &tessellation.partitioning, &tessellation.outputTopology, &tessellation.patchesPerGroup, &tessellation.primitiveGroupSize}) *value = reader.U32();
    tessellation.breakAtInstance = reader.Bool();
    tessellation.instancePatches = reader.U32();
    tessellation.drawParameters = reader.Bool();
    tessellation.mergedHull = reader.Bool();
}

void encodeState(Writer& writer, const State& state) {
    writer.U32(static_cast<std::uint32_t>(state.stages.path));
    writer.U32(state.stages.vertexWaveSize);
    writer.U32(state.stages.fragmentWaveSize);
    writer.U32(state.meshLayerBase);
    writer.U32(state.meshLayerCount);
    encodeOptional(writer, state.stages.mesh, encodeMesh);
    encodeOptional(writer, state.stages.tessellation, encodeTessellation);
    writer.U32(state.stages.hullWaveSize);
    encodeOptional(writer, state.stages.tessellationGeometry, encodeMesh);
    writer.Bool(state.depth.has_value());
    if (state.depth) {
        writer.U32(static_cast<std::uint32_t>(state.depth->format));
        writer.U32(state.depth->samples);
    }
    writer.Bool(state.depthTest);
    writer.Bool(state.depthWrite);
    writer.U32(static_cast<std::uint32_t>(state.depthCompare));
    writer.Bool(state.depthBoundsTest);
    writer.Bool(state.depthBias);
    writer.Raw(state.depthBiasClamp);
    writer.Bool(state.depthBiasPerFace);
    writer.Bool(state.stencilTest);
    writer.Raw(state.stencilFront);
    writer.Raw(state.stencilBack);
    writer.Bool(state.stencilReplayReference.has_value());
    writer.U64(state.colors.size());
    for (const auto& color : state.colors) {
        writer.U32(static_cast<std::uint32_t>(color.format));
        writer.U32(color.exportIndex);
        writer.Raw(color.componentMapping);
        writer.Raw(color.partialWriteMask);
        writer.Raw(color.mergeBlend);
    }
    writer.Raws(std::span<const VkPipelineColorBlendAttachmentState>(state.blends));
    for (const auto value : state.blendConstants) writer.Raw(value);
    writer.Bool(state.hasColorTarget);
    writer.Bool(state.rectList);
    writer.Bool(state.dualSourceBlend);
    writer.U32(state.reversedBlend);
    writer.U32(state.colorRop);
    writer.U32(static_cast<std::uint32_t>(state.topology));
    writer.Bool(state.primitiveRestart);
    writer.Bool(state.negativeOneToOne);
    writer.Raw(state.depthClamp);
    writer.U32(static_cast<std::uint32_t>(state.conservativeRasterization));
    writer.U32(state.cullMode);
    writer.U32(static_cast<std::uint32_t>(state.polygonMode));
    writer.U32(std::bit_cast<std::uint32_t>(state.lineWidth));
    writer.U32(static_cast<std::uint32_t>(state.frontFace));
    writer.U32(static_cast<std::uint32_t>(state.provokingVertexMode));
    writer.U32(state.samples);
    for (const auto value : state.sampleLocations) writer.Raw(value);
    writer.Bool(state.customSampleLocations);
    writer.Bool(state.sampleLocationGrid);
    writer.Bool(state.perSampleShading);
    writer.Bool(state.mergedCoverage);
    writer.Bool(state.truncatedCoverage);
    writer.U32(state.depthAnchorSamples);
    for (const auto mask : state.quadSampleMask) writer.Raw(mask);
    writer.Bool(state.pixelEarlyZ);
    writer.U32(state.depthRemap.mode);
    writer.Bool(state.vertexPoints);
    writer.Raw(state.pointSize);
    writer.Raw(state.pointSizeMin);
    writer.Raw(state.pointSizeMax);
    writer.Bool(state.rasterizerDiscard);
    writer.U32(static_cast<std::uint32_t>(state.extraViewports.size()));
}

VkStencilOpState decodeStencil(Reader& reader) {
    static_assert(sizeof(VkStencilOpState) == 7 * sizeof(std::uint32_t));
    return {reader.Enum(VK_STENCIL_OP_DECREMENT_AND_WRAP), reader.Enum(VK_STENCIL_OP_DECREMENT_AND_WRAP),
        reader.Enum(VK_STENCIL_OP_DECREMENT_AND_WRAP), reader.Enum(VK_COMPARE_OP_ALWAYS), reader.U32(), reader.U32(), reader.U32()};
}

VkPipelineColorBlendAttachmentState decodeBlend(Reader& reader) {
    static_assert(sizeof(VkPipelineColorBlendAttachmentState) == 8 * sizeof(std::uint32_t));
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = reader.U32();
    blend.srcColorBlendFactor = reader.Enum(VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);
    blend.dstColorBlendFactor = reader.Enum(VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);
    blend.colorBlendOp = reader.Enum(VK_BLEND_OP_MAX);
    blend.srcAlphaBlendFactor = reader.Enum(VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);
    blend.dstAlphaBlendFactor = reader.Enum(VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);
    blend.alphaBlendOp = reader.Enum(VK_BLEND_OP_MAX);
    blend.colorWriteMask = reader.U32();
    if (blend.blendEnable > VK_TRUE || blend.colorWriteMask > (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT)) reader.Fail();
    return blend;
}

void decodeState(Reader& reader, State& state) {
    state = State{};
    state.stages.path = reader.Enum(ShaderPath::TessellationGeometry);
    state.stages.vertexWaveSize = reader.U32();
    state.stages.fragmentWaveSize = reader.U32();
    state.meshLayerBase = reader.U32();
    state.meshLayerCount = reader.U32();
    if (reader.Bool()) decodeMesh(reader, state.stages.mesh.emplace());
    if (reader.Bool()) decodeTessellation(reader, state.stages.tessellation.emplace());
    state.stages.hullWaveSize = reader.U32();
    if (reader.Bool()) decodeMesh(reader, state.stages.tessellationGeometry.emplace());
    if (reader.Bool()) {
        auto& depth = state.depth.emplace();
        depth.format = reader.Enum(VK_FORMAT_ASTC_12x12_SRGB_BLOCK);
        depth.samples = reader.U32();
    }
    state.depthTest = reader.Bool();
    state.depthWrite = reader.Bool();
    state.depthCompare = reader.Enum(VK_COMPARE_OP_ALWAYS);
    state.depthBoundsTest = reader.Bool();
    state.depthBias = reader.Bool();
    state.depthBiasClamp = reader.Raw<float>();
    state.depthBiasPerFace = reader.Bool();
    state.stencilTest = reader.Bool();
    state.stencilFront = decodeStencil(reader);
    state.stencilBack = decodeStencil(reader);
    if (reader.Bool()) state.stencilReplayReference = 0u;
    const auto colors = reader.U64();
    if (!reader.Ok() || colors > 8u) {
        reader.Fail();
        state = State{};
        return;
    }
    for (std::uint64_t index = 0; index < colors; ++index) {
        ColorTarget color{};
        color.format = reader.Enum(VK_FORMAT_ASTC_12x12_SRGB_BLOCK);
        color.exportIndex = reader.U32();
        color.componentMapping = reader.Raw<std::uint8_t>();
        color.partialWriteMask = reader.Raw<std::uint32_t>();
        color.mergeBlend = reader.Raw<std::uint32_t>();
        state.colors.push_back(color);
    }
    reader.List(state.blends, 8u, decodeBlend);
    for (auto& value : state.blendConstants) value = reader.Raw<float>();
    state.hasColorTarget = reader.Bool();
    state.rectList = reader.Bool();
    state.dualSourceBlend = reader.Bool();
    state.reversedBlend = reader.U32();
    state.colorRop = static_cast<std::uint8_t>(reader.U32());
    state.topology = reader.Enum(VK_PRIMITIVE_TOPOLOGY_PATCH_LIST);
    state.primitiveRestart = reader.Bool();
    state.negativeOneToOne = reader.Bool();
    state.depthClamp = reader.Raw<RasterDepthClamp>();
    if (state.depthClamp > RasterDepthClamp::WithClip) reader.Fail();
    state.conservativeRasterization = reader.Enum(VK_CONSERVATIVE_RASTERIZATION_MODE_UNDERESTIMATE_EXT);
    state.cullMode = reader.U32();
    state.polygonMode = reader.Enum(VK_POLYGON_MODE_POINT);
    state.lineWidth = std::bit_cast<float>(reader.U32());
    state.frontFace = reader.Enum(VK_FRONT_FACE_CLOCKWISE);
    state.provokingVertexMode = reader.Enum(VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
    state.samples = reader.U32();
    for (auto& value : state.sampleLocations) value = reader.Raw<std::uint8_t>();
    state.customSampleLocations = reader.Bool();
    state.sampleLocationGrid = reader.Bool();
    state.perSampleShading = reader.Bool();
    state.mergedCoverage = reader.Bool();
    state.truncatedCoverage = reader.Bool();
    state.depthAnchorSamples = reader.U32();
    for (auto& mask : state.quadSampleMask) mask = reader.Raw<std::uint16_t>();
    state.pixelEarlyZ = reader.Bool();
    state.depthRemap.mode = reader.U32();
    state.vertexPoints = reader.Bool();
    state.pointSize = reader.Raw<float>();
    state.pointSizeMin = reader.Raw<float>();
    state.pointSizeMax = reader.Raw<float>();
    state.rasterizerDiscard = reader.Bool();
    const auto extraViewports = reader.U32();
    if (!reader.Ok() || extraViewports >= MaxViewports) {
        reader.Fail();
        state = State{};
        return;
    }
    state.extraViewports.assign(extraViewports, VkViewport{0, 0, 1, 1, 0, 1});
}

void encodeRecipe(Writer& writer, const GraphicsPipelineRecipe& recipe) {
    writer.U32(static_cast<std::uint32_t>(recipe.attachmentLayout));
    writer.U64(recipe.stages.size());
    for (const auto& stage : recipe.stages) {
        writer.U32(static_cast<std::uint32_t>(stage.stage));
        writer.U64(stage.identity.low);
        writer.U64(stage.identity.high);
        writer.U32(stage.pushConstantOffset);
        writer.Bool(stage.generated);
    }
    writer.Raws(std::span<const VkVertexInputBindingDescription>(recipe.vertexInput.bindings));
    writer.Raws(std::span<const VkVertexInputAttributeDescription>(recipe.vertexInput.attributes));
    writer.Raws(std::span<const std::uint32_t>(recipe.mainLayoutKey));
    writer.Raws(std::span<const std::uint32_t>(recipe.fragmentLayoutKey));
    writer.Bool(recipe.splitSets);
    encodeState(writer, recipe.state);
}

bool decodeRecipe(Reader& reader, GraphicsPipelineRecipe& recipe) {
    recipe = GraphicsPipelineRecipe{};
    const auto layout = reader.U32();
    if (layout != VK_IMAGE_LAYOUT_GENERAL && layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) return false;
    recipe.attachmentLayout = static_cast<VkImageLayout>(layout);
    const auto stages = reader.U64();
    if (!reader.Ok() || stages > 8u) return false;
    for (std::uint64_t index = 0; index < stages; ++index) {
        GraphicsPipelineRecipe::Stage stage{};
        stage.stage = reader.Enum(ShaderRecompiler::ShaderStage::Mesh);
        stage.identity.low = reader.U64();
        stage.identity.high = reader.U64();
        stage.pushConstantOffset = reader.U32();
        stage.generated = reader.Bool();
        recipe.stages.push_back(stage);
    }
    reader.List(recipe.vertexInput.bindings, 64u, [](Reader& in) {
        static_assert(sizeof(VkVertexInputBindingDescription) == 3 * sizeof(std::uint32_t));
        return VkVertexInputBindingDescription{in.U32(), in.U32(), in.Enum(VK_VERTEX_INPUT_RATE_INSTANCE)};
    });
    reader.List(recipe.vertexInput.attributes, 64u, [](Reader& in) {
        static_assert(sizeof(VkVertexInputAttributeDescription) == 4 * sizeof(std::uint32_t));
        return VkVertexInputAttributeDescription{in.U32(), in.U32(), in.Enum(VK_FORMAT_ASTC_12x12_SRGB_BLOCK), in.U32()};
    });
    reader.Raws(recipe.mainLayoutKey, 4096u);
    reader.Raws(recipe.fragmentLayoutKey, 4096u);
    recipe.splitSets = reader.Bool();
    decodeState(reader, recipe.state);
    return reader.Done();
}

void encodeFlags(Writer& writer, const ShaderRecompiler::ElementFlags& flags) {
    writer.U64(flags.size());
    for (const bool flag : flags) writer.Bool(flag);
}

void decodeFlags(Reader& reader, ShaderRecompiler::ElementFlags& flags) {
    const auto count = reader.U64();
    if (!reader.Ok() || count > (1u << 20u)) {
        reader.Fail();
        return;
    }
    for (std::uint64_t index = 0; index < count && reader.Ok(); ++index) flags.push_back(reader.Bool());
}

void encodeStage(Writer& writer, const ShaderRecompiler::RecompileResult& result) {
    writer.U32(result.runtimeAbiVersion);
    writer.Raws(std::span<const std::uint32_t>(result.spirv.Words()));
    writer.U64(result.specialization.size());
    for (const auto& constant : result.specialization) {
        writer.U32(constant.id);
        writer.U32(constant.value);
    }
    writer.U32(result.hostSubgroupSize);
    writer.Bool(result.fullSubgroups);
    writer.Bool(result.functionLdsBuffer);
    writer.Bool(result.meshWindowBuffer);
    writer.U32(result.splitStateLanes);
    writer.U32(result.scratchPoolSlotDwords);
    writer.U32(result.workgroupMemoryDwords);
    writer.Bool(result.bindlessHeap);
    writer.U64(result.pushConstants.size());
    writer.Bool(result.readsDepthRemapPush);
    writer.Raws(std::span<const std::uint32_t>(result.stencilReferences));
    writer.Bool(result.bdaWrites);
    writer.U64(result.fragmentParameters.size());
    for (const auto& parameter : result.fragmentParameters) {
        for (const bool flag : {parameter.flat, parameter.perVertex, parameter.custom, parameter.flatP10, parameter.vertexOrder, parameter.flatP20}) writer.Bool(flag);
    }
    writer.U64(result.bindings.size());
    for (const auto& binding : result.bindings) {
        writer.U32(static_cast<std::uint32_t>(binding.kind));
        writer.U32(static_cast<std::uint32_t>(binding.role));
        writer.U32(binding.descriptorSet);
        writer.U32(binding.binding);
        writer.U32(binding.count);
        encodeFlags(writer, binding.imageWritten);
        encodeFlags(writer, binding.bufferWritten);
    }
}

bool decodeStage(std::span<const std::byte> bytes, ShaderRecompiler::RecompileResult& result) {
    Reader reader(bytes);
    result = ShaderRecompiler::RecompileResult{};
    result.runtimeAbiVersion = reader.U32();
    std::vector<std::uint32_t> words;
    reader.Raws(words, std::numeric_limits<std::uint32_t>::max());
    result.spirv = std::move(words);
    const auto constants = reader.U64();
    if (!reader.Ok() || constants > 4096u) return false;
    for (std::uint64_t index = 0; index < constants; ++index) {
        const auto id = reader.U32();
        const auto value = reader.U32();
        result.specialization.push_back({id, value});
    }
    result.hostSubgroupSize = reader.U32();
    result.fullSubgroups = reader.Bool();
    result.functionLdsBuffer = reader.Bool();
    result.meshWindowBuffer = reader.Bool();
    result.splitStateLanes = reader.U32();
    result.scratchPoolSlotDwords = reader.U32();
    result.workgroupMemoryDwords = reader.U32();
    result.bindlessHeap = reader.Bool();
    const auto pushBytes = reader.U64();
    if (!reader.Ok() || pushBytes > 65536u) return false;
    result.pushConstants.resize(static_cast<std::size_t>(pushBytes));
    result.readsDepthRemapPush = reader.Bool();
    reader.Raws(result.stencilReferences, 65536u);
    result.bdaWrites = reader.Bool();
    const auto parameters = reader.U64();
    if (!reader.Ok() || parameters > 4096u) return false;
    for (std::uint64_t index = 0; index < parameters; ++index) {
        auto& parameter = result.fragmentParameters.emplace_back();
        for (bool* flag : {&parameter.flat, &parameter.perVertex, &parameter.custom, &parameter.flatP10, &parameter.vertexOrder, &parameter.flatP20}) *flag = reader.Bool();
    }
    const auto bindings = reader.U64();
    if (!reader.Ok() || bindings > 4096u) return false;
    for (std::uint64_t index = 0; index < bindings && reader.Ok(); ++index) {
        auto& binding = result.bindings.emplace_back();
        binding.kind = static_cast<ShaderRecompiler::DescriptorKind>(reader.U32());
        binding.role = static_cast<ShaderRecompiler::DescriptorRole>(reader.U32());
        binding.descriptorSet = reader.U32();
        binding.binding = reader.U32();
        binding.count = reader.U32();
        decodeFlags(reader, binding.imageWritten);
        decodeFlags(reader, binding.bufferWritten);
    }
    return reader.Done() && result.runtimeAbiVersion == ShaderRecompiler::RuntimeAbi::Version;
}

std::uint64_t journalVersion() {
    return ShaderRecompiler::ShaderDiskCache::SourceVersion();
}

FileHeader currentHeader(std::uint64_t device, std::uint32_t generation) {
    return {FileMagic, PipelineJournalFileFormat, ShaderRecompiler::RuntimeAbi::Version, generation, journalVersion(), device};
}

bool isCurrentHeader(const FileHeader& header, std::uint64_t device) {
    const auto current = currentHeader(device, header.generation);
    return header.magic == current.magic && header.format == current.format && header.runtimeAbi == current.runtimeAbi && header.sourceVersion == current.sourceVersion && header.device == current.device;
}

constexpr std::size_t FrontTagBytes = sizeof(std::uint64_t);

std::span<const std::byte> recipeBytes(std::span<const std::byte> payload) {
    return payload.size() < FrontTagBytes ? std::span<const std::byte>{} : payload.first(payload.size() - FrontTagBytes);
}

std::uint64_t frontTag(std::span<const std::byte> payload) {
    std::uint64_t tag = 0;
    if (payload.size() >= FrontTagBytes) std::memcpy(&tag, payload.data() + payload.size() - FrontTagBytes, sizeof(tag));
    return tag;
}

std::uint64_t padded(std::uint64_t bytes) {
    return (bytes + RecordAlignment - 1u) / RecordAlignment * RecordAlignment;
}

std::uint64_t recordBytes(std::uint64_t payloadBytes) {
    return padded(sizeof(RecordHeader) + payloadBytes);
}

bool profiling() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

thread_local bool replayingHere = false;

std::uint64_t configured(const char* name, std::uint64_t fallback, std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max()) {
    const char* text = std::getenv(name);
    if (text == nullptr || *text == '\0') return fallback;
    char* end = nullptr;
    errno = 0;
    const auto value = std::strtoull(text, &end, 10);
    if (end == text || *end != '\0') throw std::runtime_error(std::string("AGC graphics: ") + name + " must be a decimal integer");
    if (std::strchr(text, '-') != nullptr || errno == ERANGE || value > maximum) {
        throw std::runtime_error(std::string("AGC graphics: ") + name + " must be between 0 and " + std::to_string(maximum));
    }
    return value;
}

// Held while the journal is read, cut or appended: another process sharing the directory (a
// second run of the same install) takes the same lock file, so its appends and this run's never
// interleave and neither cuts a record the other is writing. Taken before the journal's mutex,
// never while holding it.
bool replaceFile(const std::filesystem::path& temporary, const std::filesystem::path& target) {
#ifdef _WIN32
    return ::MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::error_code error;
    std::filesystem::rename(temporary, target, error);
    return !error;
#endif
}

class JournalFile {
public:
    explicit JournalFile(const std::filesystem::path& path) {
#ifdef _WIN32
        handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        LARGE_INTEGER length{};
        if (handle != INVALID_HANDLE_VALUE && GetFileSizeEx(handle, &length) && length.QuadPart >= 0) {
            size = static_cast<std::uint64_t>(length.QuadPart);
        } else if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
#else
        descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        struct stat status{};
        if (descriptor >= 0 && ::fstat(descriptor, &status) == 0 && status.st_size >= 0) {
            size = static_cast<std::uint64_t>(status.st_size);
        } else if (descriptor >= 0) {
            ::close(descriptor);
            descriptor = -1;
        }
#endif
    }

    ~JournalFile() {
#ifdef _WIN32
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
#else
        if (descriptor >= 0) ::close(descriptor);
#endif
    }

    JournalFile(const JournalFile&) = delete;
    JournalFile& operator=(const JournalFile&) = delete;

#ifdef _WIN32
    [[nodiscard]] bool Open() const { return handle != INVALID_HANDLE_VALUE; }
#else
    [[nodiscard]] bool Open() const { return descriptor >= 0; }
#endif
    [[nodiscard]] std::uint64_t Size() const { return size; }

    bool Read(std::uint64_t offset, std::span<std::byte> bytes) const {
        for (std::size_t done = 0; done < bytes.size();) {
            const auto position = offset + done;
#ifdef _WIN32
            struct ReadEvent {
                HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                ~ReadEvent() {
                    if (event != nullptr) CloseHandle(event);
                }
            };
            auto& completion = HostThreadLocal<ReadEvent, ReadEvent>();
            if (completion.event == nullptr) return false;
            OVERLAPPED at{};
            at.Offset = static_cast<DWORD>(position);
            at.OffsetHigh = static_cast<DWORD>(position >> 32u);
            at.hEvent = completion.event;
            DWORD count = 0;
            if (!ReadFile(handle, bytes.data() + done, static_cast<DWORD>(std::min<std::size_t>(bytes.size() - done, MAXDWORD)), nullptr, &at) && GetLastError() != ERROR_IO_PENDING) return false;
            if (!GetOverlappedResult(handle, &at, &count, TRUE) || count == 0) return false;
#else
            const auto count = ::pread(descriptor, bytes.data() + done, bytes.size() - done, static_cast<off_t>(position));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
#endif
            done += static_cast<std::size_t>(count);
        }
        return true;
    }

    template<typename TValue>
    bool ReadValue(std::uint64_t offset, TValue& value) const requires std::is_trivially_copyable_v<TValue> {
        return Read(offset, std::as_writable_bytes(std::span(&value, 1)));
    }

private:
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int descriptor = -1;
#endif
    std::uint64_t size = 0;
};

// The end of the last whole record in [from, size) of the file: records another process appended
// after this one loaded the file are kept, the torn tail of a record a crashed run left is cut.
std::uint64_t validTail(const std::filesystem::path& path, std::uint64_t from, std::uint64_t size);

struct LoadedModule {
    ShaderRecompiler::ShaderStage stage;
    std::uint64_t payloadOffset = 0;
    std::uint64_t payloadBytes = 0;
    std::uint64_t payloadHash = 0;
    std::uint32_t moduleBytes = 0;
};

constexpr std::size_t ModuleHeaderBytes = 32u;

bool expandModule(std::span<const std::byte> payload, std::vector<std::byte>& module) {
    if (payload.size() < ModuleHeaderBytes) return false;
    std::uint32_t bytes = 0;
    std::memcpy(&bytes, payload.data() + 20, sizeof(bytes));
    const auto frame = payload.subspan(ModuleHeaderBytes);
    if (ZSTD_getFrameContentSize(frame.data(), frame.size()) != bytes) return false;
    module.resize(bytes);
    const auto expanded = ZSTD_decompress(module.data(), module.size(), frame.data(), frame.size());
    return !ZSTD_isError(expanded) && expanded == bytes;
}

struct LoadedEntry {
    std::uint32_t kind;
    GraphicsPipelineRecipe graphics;
    ShaderRecompiler::PipelineIdentity compute;
    bool pushConstants = false;
    std::uint64_t recipe = 0;
    bool carried = false;
};

struct LoadedJournal {
    std::shared_ptr<const JournalFile> file;
    std::map<ShaderRecompiler::PipelineIdentity, LoadedModule> modules;
    std::vector<LoadedEntry> entries;
    std::set<ShaderRecompiler::PipelineIdentity> indexModules;
    std::map<std::uint64_t, std::uint64_t> indexRecipes;
    std::uint64_t validBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t dropped = 0;
    std::uint32_t generation = 0;
    bool headerValid = false;
};

PipelineIdText entryId(const LoadedEntry& entry) noexcept {
    return entry.kind == ComputeRecord ? ComputePipelineId(entry.compute.high, entry.compute.low, entry.pushConstants) : GraphicsPipelineId(entry.graphics);
}

struct RecordSpan {
    std::uint64_t offset = 0;
    std::uint64_t bytes = 0;
    std::uint32_t kind = 0;
    std::uint64_t hash = 0;
    std::uint64_t recipe = 0;
    std::uint64_t front = 0;
    ShaderRecompiler::PipelineIdentity identity{};
    std::vector<ShaderRecompiler::PipelineIdentity> needs;
    bool decodable = false;
};

class PayloadHash {
public:
    explicit PayloadHash(std::uint64_t bytes) : hash(bytes * Multiplier) {}

    void Update(std::span<const std::byte> bytes) {
        while (!bytes.empty()) {
            const auto take = std::min(bytes.size(), carry.size() - carryBytes);
            std::memcpy(carry.data() + carryBytes, bytes.data(), take);
            carryBytes += take;
            bytes = bytes.subspan(take);
            if (carryBytes == carry.size()) {
                std::uint64_t chunk = 0;
                std::memcpy(&chunk, carry.data(), sizeof(chunk));
                Mix(chunk);
                carryBytes = 0;
            }
        }
    }

    [[nodiscard]] std::uint64_t Finish() {
        if (carryBytes != 0) {
            std::uint64_t chunk = 0;
            std::memcpy(&chunk, carry.data(), carryBytes);
            Mix(chunk ^ 0x8000000000000000ull);
            carryBytes = 0;
        }
        hash ^= hash >> 33u;
        hash *= 0xff51afd7ed558ccdull;
        hash ^= hash >> 33u;
        hash *= 0xc4ceb9fe1a85ec53ull;
        hash ^= hash >> 33u;
        return hash;
    }

private:
    static constexpr std::uint64_t Multiplier = 0x9e3779b97f4a7c15ull;

    void Mix(std::uint64_t chunk) {
        chunk *= 0xff51afd7ed558ccdull;
        chunk ^= chunk >> 32u;
        hash = (hash ^ chunk) * Multiplier;
        hash = (hash << 27u) | (hash >> 37u);
    }

    std::uint64_t hash;
    std::array<std::byte, 8> carry{};
    std::size_t carryBytes = 0;
};

struct SpanScan {
    bool headerValid = false;
    std::vector<RecordSpan> spans;
};

bool readSpanPayload(std::ifstream& file, const RecordHeader& record, std::span<std::byte> prefix, std::vector<std::byte>* graphics, std::uint64_t& hash) {
    constexpr std::uint64_t MaxGraphicsBytes = 16u * 1024u * 1024u;
    PayloadHash hasher(record.payloadBytes);
    std::array<std::byte, 64u * 1024u> chunk{};
    const bool capture = graphics != nullptr && record.kind != ModuleRecord && record.payloadBytes <= MaxGraphicsBytes;
    if (capture) graphics->resize(static_cast<std::size_t>(record.payloadBytes));
    std::size_t copied = 0;
    std::uint64_t left = record.payloadBytes;
    while (left != 0) {
        const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(left, chunk.size()));
        file.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(take));
        if (file.gcount() != static_cast<std::streamsize>(take)) return false;
        const auto bytes = std::span<const std::byte>(chunk.data(), take);
        hasher.Update(bytes);
        const auto prefixBytes = std::min(take, prefix.size() - copied);
        std::memcpy(prefix.data() + copied, bytes.data(), prefixBytes);
        if (prefixBytes < take) copied = prefix.size();
        else copied += take;
        if (capture) std::memcpy(graphics->data() + (static_cast<std::size_t>(record.payloadBytes) - static_cast<std::size_t>(left)), bytes.data(), take);
        left -= take;
    }
    hash = hasher.Finish();
    return true;
}

bool scanSpans(const std::filesystem::path& path, std::uint64_t device, SpanScan& scan) {
    std::error_code error;
    const auto fileSize = std::filesystem::file_size(path, error);
    if (error) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    FileHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (file.gcount() != sizeof(header)) return false;
    if (!isCurrentHeader(header, device)) return false;
    scan.headerValid = true;
    auto cursor = padded(sizeof(FileHeader));
    while (cursor + sizeof(RecordHeader) <= fileSize) {
        file.clear();
        file.seekg(static_cast<std::streamoff>(cursor), std::ios::beg);
        RecordHeader record{};
        file.read(reinterpret_cast<char*>(&record), sizeof(record));
        if (file.gcount() != sizeof(record) || record.kind == 0 || record.kind > ComputeRecord) break;
        const auto payloadOffset = cursor + sizeof(RecordHeader);
        if (record.payloadBytes > fileSize - payloadOffset) break;
        const auto end = padded(payloadOffset + record.payloadBytes);
        if (end > fileSize) break;
        std::array<std::byte, ModuleHeaderBytes> prefix{};
        std::vector<std::byte> graphics;
        std::uint64_t hash = 0;
        if (!readSpanPayload(file, record, prefix, &graphics, hash) || hash != record.payloadHash) break;
        RecordSpan span;
        span.offset = cursor;
        span.bytes = end - cursor;
        span.kind = record.kind;
        span.hash = record.payloadHash;
        if (record.kind == ModuleRecord) {
            if (record.payloadBytes < ModuleHeaderBytes) break;
            std::memcpy(&span.identity.low, prefix.data(), sizeof(span.identity.low));
            std::memcpy(&span.identity.high, prefix.data() + 8, sizeof(span.identity.high));
        } else if (!graphics.empty()) {
            const auto recipe = recipeBytes(graphics);
            span.recipe = ShaderRecompiler::HashBytes(recipe);
            span.front = frontTag(graphics);
            if (record.kind == ComputeRecord) {
                if (recipe.size() >= 16u) {
                    std::memcpy(&span.identity.low, recipe.data(), sizeof(span.identity.low));
                    std::memcpy(&span.identity.high, recipe.data() + 8, sizeof(span.identity.high));
                    span.needs.push_back(span.identity);
                    span.decodable = true;
                }
            } else {
                GraphicsPipelineRecipe decoded;
                if (DecodeGraphicsPipelineRecipe(recipe, decoded)) {
                    for (const auto& stage : decoded.stages) span.needs.push_back(stage.identity);
                    span.decodable = true;
                }
            }
        }
        scan.spans.push_back(std::move(span));
        cursor = end;
    }
    return true;
}

bool copySpans(const std::filesystem::path& path, const SpanScan& scan, const std::set<std::size_t>& kept, const std::filesystem::path& temporary, std::uint32_t generation) {
    std::ifstream source(path, std::ios::binary);
    if (!source) return false;
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    std::array<std::byte, 64u * 1024u> chunk{};
    source.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(padded(sizeof(FileHeader))));
    if (source.gcount() != static_cast<std::streamsize>(padded(sizeof(FileHeader)))) return false;
    std::memcpy(chunk.data() + offsetof(FileHeader, generation), &generation, sizeof(generation));
    out.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(padded(sizeof(FileHeader))));
    for (std::size_t position = 0; position < scan.spans.size(); ++position) {
        if (!kept.contains(position)) continue;
        const auto& span = scan.spans[position];
        source.clear();
        source.seekg(static_cast<std::streamoff>(span.offset), std::ios::beg);
        auto left = span.bytes;
        while (left != 0) {
            const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(left, chunk.size()));
            source.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(take));
            if (source.gcount() != static_cast<std::streamsize>(take)) return false;
            out.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(take));
            left -= take;
        }
    }
    out.flush();
    return !out.fail();
}

class Journal {
public:
    static Journal& Instance() {
        static auto* journal = Create();
        return *journal;
    }

    static Journal* Existing() { return created().load(std::memory_order_acquire); }

    [[nodiscard]] bool Enabled() const { return !path.empty() && !mismatched.load(std::memory_order_relaxed); }
    [[nodiscard]] const std::filesystem::path& Path() const { return path; }

    // The journal belongs to one device per process: the first device to replay binds its
    // fingerprint, the file header names it and a file written by another device starts over. A
    // later device with another fingerprint (the window's device is the headless device's GPU, so a
    // run does not see one) turns the journal off for the rest of the run.
    bool Bind(std::uint64_t fingerprint) {
        std::lock_guard lock(mutex);
        if (!bound.load(std::memory_order_relaxed)) {
            device.store(fingerprint, std::memory_order_relaxed);
            bound.store(true, std::memory_order_release);
            return true;
        }
        if (device.load(std::memory_order_relaxed) == fingerprint) return true;
        if (!mismatched.exchange(true)) std::fprintf(stderr, "[pipeline-journal] %s belongs to another device; the journal is off for this run\n", path.string().c_str());
        return false;
    }

    // Parses the file a record at a time and keeps it open for the replay, fills the dedupe index,
    // and remembers how many bytes parsed so a torn tail is cut before the next append.
    LoadedJournal Load() {
        LoadedJournal loaded;
        if (!Enabled() || !bound.load(std::memory_order_acquire)) return loaded;
        const auto started = std::chrono::steady_clock::now();
        bool read = false;
        {
            CacheFileLock fileLock(lockPath);
            auto file = std::make_shared<const JournalFile>(path);
            read = file->Open() && parse(*file, loaded, true);
            if (read) loaded.file = std::move(file);
            std::lock_guard lock(mutex);
            std::error_code error;
            if (read || (!indexed && !std::filesystem::exists(path, error))) {
                indexed = true;
                validBytes = loaded.validBytes;
                headerValid = loaded.headerValid;
                generation = loaded.generation;
                writtenModules = loaded.indexModules;
                writtenRecipes = loaded.indexRecipes;
            }
        }
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        const auto carried = static_cast<std::size_t>(std::ranges::count_if(loaded.entries, &LoadedEntry::carried));
        {
            std::lock_guard lock(mutex);
            counters.loadedRecipes.store(loaded.entries.size(), std::memory_order_relaxed);
            counters.loadedModules.store(loaded.modules.size(), std::memory_order_relaxed);
            counters.loadedBytes.store(loaded.bytes, std::memory_order_relaxed);
            counters.droppedRecords.store(loaded.dropped, std::memory_order_relaxed);
            counters.carriedRecipes.store(carried, std::memory_order_relaxed);
            loadMs.store(ms, std::memory_order_relaxed);
        }
        if (loaded.bytes != 0 || loaded.dropped != 0) std::fprintf(stderr, "[pipeline-journal] loaded %zu pipelines (%zu last used under another translator front end) and %zu modules (%.1f MiB) from %s in %.0f ms%s\n", loaded.entries.size(), carried, loaded.modules.size(), static_cast<double>(loaded.bytes) / (1024.0 * 1024.0), path.string().c_str(), ms, !loaded.headerValid ? "; written by another build or device, starting over" : loaded.dropped != 0 ? "; the file's tail was unreadable and is dropped" : "");
        return loaded;
    }

    void RecordGraphics(const GraphicsPipelineRecipe& recipe, std::span<const CompiledShader> shaders) {
        if (!Enabled() || !bound.load(std::memory_order_acquire)) return;
        Pending pending;
        pending.kind = GraphicsRecord;
        for (std::size_t index = 0; index < shaders.size() && index < recipe.stages.size(); ++index) {
            Require(shaders[index].program != nullptr, "a recorded pipeline stage has no program");
            pending.modules.push_back({recipe.stages[index].identity, recipe.stages[index].stage, std::make_shared<const ShaderRecompiler::RecompileResult>(*shaders[index].program)});
        }
        Writer writer(pending.payload);
        encodeRecipe(writer, recipe);
        writer.U64(ShaderRecompiler::ShaderDiskCache::FrontVersion());
        enqueue(std::move(pending));
    }

    void RecordCompute(const ShaderRecompiler::RecompileResult& shader, bool pushConstants) {
        if (!Enabled() || !bound.load(std::memory_order_acquire)) return;
        const auto identity = DescribedPipelineIdentity(shader);
        if (identity.Empty()) return;
        Pending pending;
        pending.kind = ComputeRecord;
        pending.modules.push_back({identity, ShaderRecompiler::ShaderStage::Compute, std::make_shared<const ShaderRecompiler::RecompileResult>(shader)});
        Writer writer(pending.payload);
        writer.U64(identity.low);
        writer.U64(identity.high);
        writer.Bool(pushConstants);
        writer.U64(ShaderRecompiler::ShaderDiskCache::FrontVersion());
        enqueue(std::move(pending));
    }

    bool Run(std::function<void()> work, std::size_t bytes) {
        if (!work || path.empty()) return false;
        {
            std::lock_guard lock(mutex);
            if (mismatched.load(std::memory_order_relaxed)) return false;
            constexpr std::size_t MaxInputBytes = std::size_t{64} << 20u;
            if (bytes > MaxInputBytes - queuedInputBytes) return false;
            Pending pending;
            pending.input = std::move(work);
            pending.inputBytes = bytes;
            queue.push_back(std::move(pending));
            queuedInputBytes += bytes;
        }
        wake.notify_one();
        return true;
    }

    void Flush() {
        std::unique_lock lock(mutex);
        flushing = true;
        wake.notify_one();
        idle.wait(lock, [&] { return queue.empty() && !writing && !flushing; });
    }

    PipelineJournalCounters Totals() const {
        PipelineJournalCounters totals;
        totals.loadedRecipes = counters.loadedRecipes.load(std::memory_order_relaxed);
        totals.loadedModules = counters.loadedModules.load(std::memory_order_relaxed);
        totals.loadedBytes = counters.loadedBytes.load(std::memory_order_relaxed);
        totals.droppedRecords = counters.droppedRecords.load(std::memory_order_relaxed);
        totals.carriedRecipes = counters.carriedRecipes.load(std::memory_order_relaxed);
        totals.loadMs = loadMs.load(std::memory_order_relaxed);
        totals.recordedGraphics = counters.recordedGraphics.load(std::memory_order_relaxed);
        totals.recordedCompute = counters.recordedCompute.load(std::memory_order_relaxed);
        totals.recordedModules = counters.recordedModules.load(std::memory_order_relaxed);
        totals.writtenBytes = counters.writtenBytes.load(std::memory_order_relaxed);
        totals.writeFailures = counters.writeFailures.load(std::memory_order_relaxed);
        totals.evictedRecords = counters.evictedRecords.load(std::memory_order_relaxed);
        totals.evictedBytes = counters.evictedBytes.load(std::memory_order_relaxed);
        return totals;
    }

    struct Counters {
        std::atomic<std::uint64_t> loadedRecipes{0}, loadedModules{0}, loadedBytes{0}, droppedRecords{0}, carriedRecipes{0};
        std::atomic<std::uint64_t> recordedGraphics{0}, recordedCompute{0}, recordedModules{0}, writtenBytes{0}, writeFailures{0};
        std::atomic<std::uint64_t> evictedRecords{0}, evictedBytes{0};
    };

private:
    struct PendingModule {
        ShaderRecompiler::PipelineIdentity identity;
        ShaderRecompiler::ShaderStage stage;
        std::shared_ptr<const ShaderRecompiler::RecompileResult> result;
    };

    struct Pending {
        std::uint32_t kind = 0;
        std::vector<PendingModule> modules;
        std::vector<std::byte> payload;
        std::function<void()> input;
        std::size_t inputBytes = 0;
        bool retried = false;
    };

    static constexpr std::size_t MaxBacklog = 1024;
    static constexpr std::chrono::seconds RetryDelay{2};

    static std::atomic<Journal*>& created() {
        static std::atomic<Journal*> pointer{nullptr};
        return pointer;
    }

    static Journal* Create() {
        auto* journal = new Journal();
        created().store(journal, std::memory_order_release);
        return journal;
    }

    Journal() {
        const char* off = std::getenv("APS5_NO_PIPELINE_JOURNAL");
        if ((off != nullptr && std::strcmp(off, "0") != 0) || !ShaderRecompiler::ShaderDiskCache::Enabled()) return;
        auto directory = ShaderRecompiler::ShaderDiskCache::EntryDirectory();
#ifdef _WIN32
        std::error_code error;
        const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(directory, error);
        if (error) throw std::filesystem::filesystem_error("cannot resolve the pipeline journal directory", directory, error);
        directory = native;
#endif
        path = directory / ShaderRecompiler::ShaderDiskCache::PipelineJournalName();
        lockPath = directory / (ShaderRecompiler::ShaderDiskCache::PipelineJournalName() + ".lock");
        maxBytes = configured("APS5_PIPELINE_JOURNAL_MAX_MIB", 1024u, std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u;
        Libc::StartHostThread([this] { run(); }).detach();
    }

    // Parses the file: with `loaded` set every record is decoded, otherwise only the index (the
    // module identities and record hashes) is built. Stops at the first record that does not
    // parse; the bytes before it stay valid.
    bool parse(const JournalFile& file, LoadedJournal& loaded, bool decode, std::vector<RecordSpan>* spans = nullptr) {
        std::uint64_t valid = 0;
        bool header = false;
        std::uint64_t dropped = 0;
        const auto size = file.Size();
        if (size >= sizeof(FileHeader)) {
            FileHeader fileHeader;
            if (!file.ReadValue(0, fileHeader)) return false;
            header = isCurrentHeader(fileHeader, device.load(std::memory_order_relaxed));
            loaded.generation = fileHeader.generation;
        }
        if (header) {
            valid = padded(sizeof(FileHeader));
            std::uint64_t cursor = valid;
            std::vector<std::byte> bytes;
            while (cursor + sizeof(RecordHeader) <= size) {
                RecordHeader record;
                if (!file.ReadValue(cursor, record)) return false;
                const auto payloadOffset = cursor + sizeof(RecordHeader);
                if (record.payloadBytes > size - payloadOffset) break;
                const auto end = padded(payloadOffset + record.payloadBytes);
                if (end > size) break;
                bytes.resize(static_cast<std::size_t>(record.payloadBytes));
                if (!file.Read(payloadOffset, bytes)) return false;
                const auto payload = std::span<const std::byte>(bytes);
                if (ShaderRecompiler::HashBytes(payload) != record.payloadHash) break;
                if (record.kind == ModuleRecord) {
                    if (payload.size() < ModuleHeaderBytes) break;
                    ShaderRecompiler::PipelineIdentity identity;
                    std::memcpy(&identity.low, payload.data(), sizeof(identity.low));
                    std::memcpy(&identity.high, payload.data() + 8, sizeof(identity.high));
                    std::uint32_t stage = 0;
                    std::memcpy(&stage, payload.data() + 16, sizeof(stage));
                    const bool validStage = stage <= static_cast<std::uint32_t>(ShaderRecompiler::ShaderStage::Mesh);
                    bool decoded = !decode && validStage;
                    if (decode && !loaded.indexModules.contains(identity)) {
                        ShaderRecompiler::RecompileResult result;
                        std::vector<std::byte> module;
                        decoded = validStage && expandModule(payload, module) && decodeStage(module, result) && (static_cast<ShaderRecompiler::ShaderStage>(stage) == ShaderRecompiler::ShaderStage::Compute ? DescribedPipelineIdentity(result) : result.Identity()) == identity;
                        if (decoded) loaded.modules.emplace(identity, LoadedModule{static_cast<ShaderRecompiler::ShaderStage>(stage), payloadOffset, record.payloadBytes, record.payloadHash, static_cast<std::uint32_t>(module.size())});
                        else ++dropped;
                    }
                    if (decoded) loaded.indexModules.insert(identity);
                    if (spans != nullptr) {
                        RecordSpan span;
                        span.offset = cursor;
                        span.bytes = end - cursor;
                        span.kind = record.kind;
                        span.hash = record.payloadHash;
                        span.identity = identity;
                        spans->push_back(std::move(span));
                    }
                } else if (record.kind == GraphicsRecord || record.kind == ComputeRecord) {
                    const auto recipe = recipeBytes(payload);
                    if (decode) {
                        LoadedEntry entry{};
                        entry.kind = record.kind;
                        entry.recipe = ShaderRecompiler::HashBytes(recipe);
                        entry.carried = frontTag(payload) != ShaderRecompiler::ShaderDiskCache::FrontVersion();
                        bool decoded = false;
                        if (record.kind == GraphicsRecord) {
                            Reader reader(recipe);
                            decoded = decodeRecipe(reader, entry.graphics);
                        } else {
                            Reader reader(recipe);
                            entry.compute.low = reader.U64();
                            entry.compute.high = reader.U64();
                            entry.pushConstants = reader.Bool();
                            decoded = reader.Done();
                        }
                        if (decoded) loaded.entries.push_back(std::move(entry));
                        else ++dropped;
                    }
                    if (frontTag(payload) != ShaderRecompiler::ShaderDiskCache::FrontVersion()) loaded.indexRecipes.clear();
                    loaded.indexRecipes[ShaderRecompiler::HashBytes(recipe)] = record.payloadHash;
                    if (spans != nullptr) {
                        RecordSpan span;
                        span.offset = cursor;
                        span.bytes = end - cursor;
                        span.kind = record.kind;
                        span.hash = record.payloadHash;
                        span.recipe = ShaderRecompiler::HashBytes(recipe);
                        span.front = frontTag(payload);
                        if (record.kind == ComputeRecord) {
                            if (recipe.size() >= 16u) {
                                std::memcpy(&span.identity.low, recipe.data(), sizeof(span.identity.low));
                                std::memcpy(&span.identity.high, recipe.data() + 8, sizeof(span.identity.high));
                                span.needs.push_back(span.identity);
                                span.decodable = true;
                            }
                        } else {
                            GraphicsPipelineRecipe decodedRecipe;
                            if (DecodeGraphicsPipelineRecipe(recipe, decodedRecipe)) {
                                for (const auto& stage : decodedRecipe.stages) span.needs.push_back(stage.identity);
                                span.decodable = true;
                            }
                        }
                        spans->push_back(std::move(span));
                    }
                } else {
                    break;
                }
                valid = end;
                cursor = end;
            }
        }
        if (valid < size) ++dropped;
        if (decode) {
            std::set<std::uint64_t> newer;
            std::vector<LoadedEntry> latest;
            for (auto entry = loaded.entries.rbegin(); entry != loaded.entries.rend(); ++entry) {
                if (newer.insert(entry->recipe).second) latest.push_back(std::move(*entry));
            }
            std::ranges::reverse(latest);
            loaded.entries = std::move(latest);
        }
        loaded.validBytes = valid;
        loaded.bytes = size;
        loaded.dropped = dropped;
        loaded.headerValid = header;
        return true;
    }

    // The index the writer dedupes against, replaced from the file: what it holds and where it
    // ends. Under the file lock. False when the file exists but could not be read, so nothing is
    // written until it can be (the next record tries again) and the file is never started over for
    // a read failure.
    bool indexLocked() {
        LoadedJournal index;
        std::error_code error;
        if (std::filesystem::exists(path, error)) {
            const JournalFile file(path);
            if (!file.Open() || !parse(file, index, false)) return false;
        } else if (error) {
            return false;
        }
        std::lock_guard lock(mutex);
        indexed = true;
        validBytes = index.validBytes;
        headerValid = index.headerValid;
        generation = index.generation;
        writtenModules = std::move(index.indexModules);
        writtenRecipes = std::move(index.indexRecipes);
        return true;
    }

    bool ensureIndexed() {
        {
            std::lock_guard lock(mutex);
            if (indexed) return true;
        }
        CacheFileLock fileLock(lockPath);
        {
            std::lock_guard lock(mutex);
            if (indexed) return true;
        }
        return indexLocked();
    }

    void enqueue(Pending pending) {
        {
            std::lock_guard lock(mutex);
            queue.push_back(std::move(pending));
        }
        wake.notify_one();
    }

    void run() {
        for (;;) {
            std::optional<Pending> pending;
            bool drain = false;
            {
                std::unique_lock lock(mutex);
                const auto arrived = [&] { return !queue.empty() || flushing; };
                if (backlog.empty()) wake.wait(lock, arrived);
                else wake.wait_until(lock, retryAt, arrived);
                if (!queue.empty()) {
                    pending = std::move(queue.front());
                    queue.pop_front();
                } else {
                    drain = std::exchange(flushing, false);
                }
                writing = true;
            }
            const auto inputBytes = pending ? pending->inputBytes : 0u;
            if (pending && pending->input) {
                static_cast<void>(attempt([&] {
                    if (!Enabled()) return;
                    std::filesystem::create_directories(path.parent_path());
                    CacheFileLock lock(lockPath);
                    if (!lock.Held()) throw std::runtime_error("could not lock the pipeline input store");
                    pending->input();
                }));
            } else if (pending) {
                if (backlog.size() == MaxBacklog) backlog.pop_front();
                backlog.push_back(std::move(*pending));
                drain = true;
            }
            if (drain || std::chrono::steady_clock::now() >= retryAt) writeBacklog();
            pending.reset();
            {
                std::lock_guard lock(mutex);
                queuedInputBytes -= inputBytes;
                writing = false;
                if (queue.empty()) idle.notify_all();
            }
        }
    }

    void writeBacklog() {
        while (!backlog.empty()) {
            if (!attempt([&] { write(backlog.front()); })) {
                for (auto& waiting : backlog) waiting.retried = true;
                retryAt = std::chrono::steady_clock::now() + RetryDelay;
                return;
            }
            backlog.pop_front();
        }
    }

    template<typename TWork>
    bool attempt(const TWork& work) {
        retryable = false;
        try {
            work();
        } catch (const std::exception& error) {
            counters.writeFailures.fetch_add(1, std::memory_order_relaxed);
            retryable = true;
            static std::atomic<std::uint64_t> reported{0};
            if (reported.fetch_add(1) < 4) std::fprintf(stderr, "[pipeline-journal] cannot write %s: %s\n", path.string().c_str(), error.what());
        }
        return !retryable;
    }

    // One record per module the file lacks, then the pipeline record; a record whose payload the
    // file already holds is skipped. The file is opened for appending per batch, after the torn
    // tail of a crashed run (bytes past the last parsed record) was cut.
    void write(const Pending& pending) {
        if (!ensureIndexed()) throw std::runtime_error("the journal could not be read");
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            if (append(pending)) return;
        }
        throw std::runtime_error("the journal keeps changing under this run");
    }

    bool evictUnderLock(std::uint64_t reserve) {
        SpanScan scan;
        if (!scanSpans(path, device.load(std::memory_order_relaxed), scan) || !scan.headerValid) return false;
        const auto& spans = scan.spans;
        std::map<ShaderRecompiler::PipelineIdentity, std::size_t> moduleSpans;
        for (std::size_t position = 0; position < spans.size(); ++position) {
            if (spans[position].kind == ModuleRecord) moduleSpans[spans[position].identity] = position;
        }
        const auto headerBytes = padded(sizeof(FileHeader));
        const auto target = maxBytes - maxBytes / 4u;
        auto budget = target > reserve ? target - reserve : headerBytes;
        if (budget < headerBytes) budget = headerBytes;
        std::set<ShaderRecompiler::PipelineIdentity> keptModules;
        std::set<std::size_t> kept;
        std::set<std::uint64_t> keptRecipes;
        std::uint64_t used = headerBytes;
        for (std::size_t position = spans.size(); position-- > 0;) {
            const auto& span = spans[position];
            if (span.kind == ModuleRecord) continue;
            if (!span.decodable || keptRecipes.contains(span.recipe)) continue;
            std::uint64_t added = span.bytes;
            std::vector<std::size_t> modules;
            bool complete = true;
            for (const auto& identity : span.needs) {
                if (keptModules.contains(identity)) continue;
                const auto found = moduleSpans.find(identity);
                if (found == moduleSpans.end()) {
                    complete = false;
                    break;
                }
                modules.push_back(found->second);
                added += spans[found->second].bytes;
            }
            if (!complete) continue;
            if (used + added > budget) break;
            used += added;
            for (const auto module : modules) keptModules.insert(spans[module].identity);
            kept.insert(position);
            keptRecipes.insert(span.recipe);
        }
        for (const auto& identity : keptModules) kept.insert(moduleSpans[identity]);
        const auto temporary = path.string() + ".evict";
        const auto rewritten = static_cast<std::uint32_t>(std::random_device{}());
        if (!copySpans(path, scan, kept, temporary, rewritten)) {
            std::error_code error;
            std::filesystem::remove(temporary, error);
            return false;
        }
        if (!replaceFile(temporary, path)) {
            std::error_code error;
            std::filesystem::remove(temporary, error);
            return false;
        }
        std::uint64_t evicted = 0;
        std::uint64_t evictedBytes = 0;
        {
            std::lock_guard lock(mutex);
            for (std::size_t position = 0; position < spans.size(); ++position) {
                if (kept.contains(position)) continue;
                ++evicted;
                evictedBytes += spans[position].bytes;
            }
            writtenModules.clear();
            writtenRecipes.clear();
            for (const auto& identity : keptModules) writtenModules.insert(identity);
            for (const auto position : kept) {
                if (spans[position].kind == ModuleRecord) continue;
                if (spans[position].front != ShaderRecompiler::ShaderDiskCache::FrontVersion()) writtenRecipes.clear();
                writtenRecipes[spans[position].recipe] = spans[position].hash;
            }
            validBytes = used;
            headerValid = true;
            generation = rewritten;
        }
        counters.evictedRecords.fetch_add(evicted, std::memory_order_relaxed);
        counters.evictedBytes.fetch_add(evictedBytes, std::memory_order_relaxed);
        std::fprintf(stderr, "[pipeline-journal] %s reached its size cap; %llu records (%.1f MiB) were dropped and the file was rewritten to %.1f MiB\n", path.string().c_str(), static_cast<unsigned long long>(evicted), static_cast<double>(evictedBytes) / (1024.0 * 1024.0), static_cast<double>(used) / (1024.0 * 1024.0));
        return true;
    }

    std::vector<std::byte> EncodeModule(const PendingModule& module) {
        std::vector<std::byte> encoded;
        Writer stage(encoded);
        encodeStage(stage, *module.result);
        if (encoded.size() > std::numeric_limits<std::uint32_t>::max()) return {};
        std::vector<std::byte> payload;
        Writer writer(payload);
        writer.U64(module.identity.low);
        writer.U64(module.identity.high);
        writer.U32(static_cast<std::uint32_t>(module.stage));
        writer.U32(static_cast<std::uint32_t>(encoded.size()));
        writer.U64(ShaderRecompiler::ShaderDiskCache::FrontVersion());
        payload.resize(ModuleHeaderBytes + ZSTD_compressBound(encoded.size()));
        const auto compressed = ZSTD_compress(payload.data() + ModuleHeaderBytes, payload.size() - ModuleHeaderBytes, encoded.data(), encoded.size(), 1);
        if (ZSTD_isError(compressed)) return {};
        payload.resize(ModuleHeaderBytes + compressed);
        return payload;
    }

    // One attempt: false when the file was cut or replaced by someone else since it was indexed
    // (it is indexed again, and the batch is rebuilt against that index), or when the file was
    // rewritten to make room for the record (the batch is rebuilt against that file).
    bool append(const Pending& pending) {
        const auto recordHash = ShaderRecompiler::HashBytes(pending.payload);
        const auto recipeHash = ShaderRecompiler::HashBytes(recipeBytes(pending.payload));
        std::vector<ShaderRecompiler::PipelineIdentity> missing;
        {
            std::lock_guard lock(mutex);
            for (const auto& module : pending.modules) {
                if (writtenModules.contains(module.identity)) continue;
                if (std::ranges::find(missing, module.identity) != missing.end()) continue;
                missing.push_back(module.identity);
            }
            const auto newest = writtenRecipes.find(recipeHash);
            if (missing.empty() && newest != writtenRecipes.end() && newest->second == recordHash) return true;
        }
        std::vector<std::vector<std::byte>> missingPayloads;
        missingPayloads.reserve(missing.size());
        for (const auto& identity : missing) {
            const auto module = std::ranges::find_if(pending.modules, [&](const PendingModule& candidate) { return candidate.identity == identity; });
            missingPayloads.push_back(EncodeModule(*module));
            if (missingPayloads.back().empty()) return true;
        }
        std::uint64_t batchSize = recordBytes(pending.payload.size());
        for (const auto& payload : missingPayloads) batchSize += recordBytes(payload.size());
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        CacheFileLock fileLock(lockPath);
        if (!fileLock.Held()) {
            static std::atomic<bool> reported{false};
            if (!reported.exchange(true)) std::fprintf(stderr, "[pipeline-journal] cannot lock %s; pipelines are not recorded while it cannot be locked\n", lockPath.string().c_str());
            counters.writeFailures.fetch_add(1, std::memory_order_relaxed);
            retryable = true;
            return true;
        }
        bool foreign = false;
        FileHeader onDisk{};
        const auto ownHeader = [&] {
            const JournalFile current(path);
            if (!current.Open() || !current.ReadValue(0, onDisk)) return false;
            const bool own = isCurrentHeader(onDisk, device.load(std::memory_order_relaxed));
            foreign = onDisk.magic == FileMagic && !own;
            return own;
        };
        const bool headerOk = ownHeader();
        if (pending.retried && foreign) return true;
        bool fresh = false;
        bool stale = false;
        bool overCap = false;
        {
            std::lock_guard lock(mutex);
            fresh = !headerValid;
            if (!fresh) {
                const auto size = std::filesystem::file_size(path, error);
                stale = error || size < validBytes || !headerOk || onDisk.generation != generation;
                if (!stale && size > validBytes) {
                    const auto tail = validTail(path, validBytes, size);
                    if (tail < size) std::filesystem::resize_file(path, tail, error);
                    if (error) stale = true;
                    else validBytes = tail;
                }
            }
            overCap = !fresh && !stale && validBytes + batchSize > maxBytes;
        }
        if (stale) {
            if (!indexLocked()) throw std::runtime_error("the journal could not be read");
            return false;
        }
        if (fresh && std::filesystem::exists(path, error)) {
            if (!indexLocked()) throw std::runtime_error("the journal could not be read");
            std::lock_guard lock(mutex);
            if (headerValid) return false;
        }
        if (overCap) {
            std::uint64_t needed = batchSize;
            std::vector<ShaderRecompiler::PipelineIdentity> held;
            for (const auto& module : pending.modules) {
                if (std::ranges::find(missing, module.identity) != missing.end()) continue;
                if (std::ranges::find(held, module.identity) != held.end()) continue;
                held.push_back(module.identity);
                needed += recordBytes(EncodeModule(module).size());
            }
            if (needed + padded(sizeof(FileHeader)) > maxBytes) {
                static std::atomic<bool> reported{false};
                if (!reported.exchange(true)) std::fprintf(stderr, "[pipeline-journal] %s cannot hold a record of %llu bytes under APS5_PIPELINE_JOURNAL_MAX_MIB; it is not recorded\n", path.string().c_str(), static_cast<unsigned long long>(needed));
                counters.writeFailures.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
            if (!evictUnderLock(needed)) {
                static std::atomic<bool> reported{false};
                if (!reported.exchange(true)) std::fprintf(stderr, "[pipeline-journal] %s reached APS5_PIPELINE_JOURNAL_MAX_MIB; later pipelines are not recorded\n", path.string().c_str());
                counters.writeFailures.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
            return false;
        }
        std::vector<std::byte> batch;
        const auto appendRecord = [&](std::uint32_t kind, std::span<const std::byte> payload) {
            const RecordHeader header{kind, 0u, payload.size(), ShaderRecompiler::HashBytes(payload)};
            Writer writer(batch);
            writer.Raw(header);
            batch.insert(batch.end(), payload.begin(), payload.end());
            batch.resize(static_cast<std::size_t>(padded(batch.size())));
        };
        for (const auto& payload : missingPayloads) appendRecord(ModuleRecord, payload);
        appendRecord(pending.kind, pending.payload);
        std::vector<std::byte> prefix;
        const auto freshGeneration = fresh ? static_cast<std::uint32_t>(std::random_device{}()) : 0u;
        if (fresh) {
            const auto header = currentHeader(device.load(std::memory_order_relaxed), freshGeneration);
            Writer writer(prefix);
            writer.Raw(header);
            prefix.resize(static_cast<std::size_t>(padded(prefix.size())));
        }
        std::ofstream file(path, fresh ? std::ios::binary | std::ios::trunc : std::ios::binary | std::ios::app);
        if (!file) throw std::runtime_error("cannot open the journal for writing");
        if (!prefix.empty()) file.write(reinterpret_cast<const char*>(prefix.data()), static_cast<std::streamsize>(prefix.size()));
        file.write(reinterpret_cast<const char*>(batch.data()), static_cast<std::streamsize>(batch.size()));
        file.flush();
        if (file.fail()) throw std::runtime_error("the journal write failed");
        std::lock_guard lock(mutex);
        headerValid = true;
        if (fresh) generation = freshGeneration;
        validBytes = (fresh ? padded(sizeof(FileHeader)) : validBytes) + batch.size();
        for (const auto& identity : missing) writtenModules.insert(identity);
        writtenRecipes[recipeHash] = recordHash;
        counters.recordedModules.fetch_add(missing.size(), std::memory_order_relaxed);
        if (pending.kind == GraphicsRecord) counters.recordedGraphics.fetch_add(1, std::memory_order_relaxed);
        else counters.recordedCompute.fetch_add(1, std::memory_order_relaxed);
        counters.writtenBytes.fetch_add(prefix.size() + batch.size(), std::memory_order_relaxed);
        return true;
    }

    std::filesystem::path path;
    std::filesystem::path lockPath;
    std::uint64_t maxBytes = 0;
    std::atomic<std::uint64_t> device{0};
    std::atomic<bool> bound{false};
    std::atomic<bool> mismatched{false};
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<Pending> queue;
    std::size_t queuedInputBytes = 0;
    bool writing = false;
    bool indexed = false;
    bool headerValid = false;
    std::uint32_t generation = 0;
    std::uint64_t validBytes = 0;
    std::set<ShaderRecompiler::PipelineIdentity> writtenModules;
    std::map<std::uint64_t, std::uint64_t> writtenRecipes;
    std::deque<Pending> backlog;
    std::chrono::steady_clock::time_point retryAt{};
    bool flushing = false;
    bool retryable = false;
    Counters counters;
    std::atomic<double> loadMs{0};
};

std::uint64_t validTail(const std::filesystem::path& path, std::uint64_t from, std::uint64_t size) {
    if (size <= from) return from;
    std::ifstream file(path, std::ios::binary);
    if (!file) return from;
    file.seekg(static_cast<std::streamoff>(from));
    std::vector<std::byte> bytes(static_cast<std::size_t>(size - from));
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (static_cast<std::uint64_t>(file.gcount()) != bytes.size()) return from;
    const auto span = std::span<const std::byte>(bytes);
    std::uint64_t cursor = 0;
    std::uint64_t valid = 0;
    while (cursor + sizeof(RecordHeader) <= span.size()) {
        RecordHeader record;
        std::memcpy(&record, span.data() + cursor, sizeof(record));
        const auto payloadOffset = cursor + sizeof(RecordHeader);
        if (record.kind == 0 || record.kind > ComputeRecord || record.payloadBytes > span.size() - payloadOffset) break;
        const auto end = padded(payloadOffset + record.payloadBytes);
        if (end > span.size()) break;
        if (ShaderRecompiler::HashBytes(span.subspan(static_cast<std::size_t>(payloadOffset), static_cast<std::size_t>(record.payloadBytes))) != record.payloadHash) break;
        valid = end;
        cursor = end;
    }
    return from + valid;
}

struct ReplayCounters {
    std::atomic<std::uint64_t> graphics{0}, compute{0}, present{0}, skipped{0}, memoryRefused{0}, rejected{0}, failed{0};
    std::atomic<std::uint64_t> held{0}, heldPeak{0};
    std::atomic<std::uint64_t> total{0}, done{0};
    std::atomic<std::uint32_t> threads{0}, running{0};
    std::atomic<double> ms{0};
};

ReplayCounters& replayCounters() {
    static ReplayCounters counters;
    return counters;
}

// Builds the journal's pipelines for one device on a pool: the first thread loads the file, every
// thread then takes the next entry. A pipeline the store already holds counts as present; an entry
// whose modules are missing or whose set layouts differ from what its modules describe is rejected.
class Replay : public PipelineJournalReplay {
public:
    // The context keeps the device's buffer pool: a store entry is alive for a draw only while its
    // pool is the draw's (the pool tells device instances apart), so the entries built here must
    // name it. The pool is released with the replay, before the device's teardown resets it.
    Replay(Context context, PipelineJournalHooks hooks, unsigned threads) : context(std::move(context)), hooks(std::move(hooks)), active(threads) {
        started = std::chrono::steady_clock::now();
        replayCounters().threads.store(threads, std::memory_order_relaxed);
        replayCounters().heldPeak.store(0, std::memory_order_relaxed);
        replayCounters().running.fetch_add(1, std::memory_order_relaxed);
        workers.reserve(threads);
        for (unsigned index = 0; index < threads; ++index) workers.push_back(Libc::StartHostThread([this] { run(); }));
    }

    ~Replay() override {
        Cancel();
        Wait();
    }

    void Cancel() override { stop.request_stop(); }

    void Wait() override {
        std::lock_guard lock(waiting);
        for (auto& worker : workers) {
            if (worker.joinable()) worker.join();
        }
        workers.clear();
    }

    [[nodiscard]] bool Done() const override { return finished.load(std::memory_order_acquire); }

private:
    void run() {
#ifdef _WIN32
        if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL)) std::fprintf(stderr, "[pipeline-journal] replay thread priority not lowered (error %lu)\n", GetLastError());
#elif defined(__APPLE__)
        if (const int error = pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0); error != 0) std::fprintf(stderr, "[pipeline-journal] replay thread priority not lowered (error %d)\n", error);
#endif
        std::call_once(loadOnce, [&] {
            try {
                auto journal = Journal::Instance().Load();
                const bool traced = PipelineIdsTraced();
                if (traced && journal.dropped != 0) {
                    char detail[96];
                    std::snprintf(detail, sizeof(detail), "(%llu records or the file's tail)", static_cast<unsigned long long>(journal.dropped));
                    TracePipelineId("load", "unknown", "unreadable", detail);
                }
                if (traced && journal.bytes != 0 && !journal.headerValid) TracePipelineId("load", "unknown", "discarded", "(the file was written by another build or device)");
                const auto graphicsLimit = configured("APS5_PIPELINE_JOURNAL_ENTRIES", 4096u);
                const auto computeLimit = configured("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", 1024u);
                const auto compute = static_cast<std::uint64_t>(std::ranges::count_if(journal.entries, [](const LoadedEntry& entry) { return entry.kind == ComputeRecord; }));
                const auto graphics = journal.entries.size() - compute;
                auto graphicsLeft = graphics > graphicsLimit ? graphics - graphicsLimit : 0u;
                auto computeLeft = compute > computeLimit ? compute - computeLimit : 0u;
                if (graphicsLeft + computeLeft != 0) {
                    std::fprintf(stderr, "[pipeline-journal] replaying the newest %llu of %llu graphics and %llu of %llu compute pipelines (APS5_PIPELINE_JOURNAL_ENTRIES, APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES)\n", static_cast<unsigned long long>(graphics - graphicsLeft), static_cast<unsigned long long>(graphics), static_cast<unsigned long long>(compute - computeLeft), static_cast<unsigned long long>(compute));
                    std::vector<LoadedEntry> kept;
                    kept.reserve(static_cast<std::size_t>(journal.entries.size() - graphicsLeft - computeLeft));
                    for (auto& entry : journal.entries) {
                        auto& left = entry.kind == ComputeRecord ? computeLeft : graphicsLeft;
                        if (left != 0) {
                            --left;
                            if (traced && !stop.stop_requested()) TracePipelineId("load", entryId(entry).data(), "skipped", "(replay cap)");
                            continue;
                        }
                        kept.push_back(std::move(entry));
                    }
                    journal.entries = std::move(kept);
                }
                if (traced) {
                    for (const auto& entry : journal.entries) {
                        if (stop.stop_requested()) break;
                        TracePipelineId("load", entryId(entry).data(), "pending");
                    }
                }
                loaded = std::move(journal);
                loadedEntries = loaded.entries.size();
                replayCounters().total.fetch_add(loadedEntries, std::memory_order_relaxed);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "[pipeline-journal] cannot load %s: %s\n", Journal::Instance().Path().string().c_str(), error.what());
                if (PipelineIdsTraced()) TracePipelineId("load", "unknown", "failed", error.what());
            }
        });
        for (;;) {
            if (stop.stop_requested()) break;
            const auto index = cursor.fetch_add(1, std::memory_order_relaxed);
            if (index >= loaded.entries.size()) break;
            try {
                replay(loaded.entries[index]);
            } catch (const std::exception& error) {
                replayCounters().failed.fetch_add(1, std::memory_order_relaxed);
                static std::atomic<std::uint64_t> reported{0};
                if (reported.fetch_add(1) < 8) std::fprintf(stderr, "[pipeline-journal] replay failed: %s\n", error.what());
                if (PipelineIdsTraced()) TracePipelineId("load", entryId(loaded.entries[index]).data(), "failed", error.what());
            }
            processed.fetch_add(1, std::memory_order_relaxed);
            replayCounters().done.fetch_add(1, std::memory_order_relaxed);
        }
        if (active.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            if (const auto claimed = std::min(cursor.load(std::memory_order_relaxed), loaded.entries.size()); PipelineIdsTraced() && claimed < loaded.entries.size()) {
                char detail[96];
                std::snprintf(detail, sizeof(detail), "(%llu entries not replayed)", static_cast<unsigned long long>(loaded.entries.size() - claimed));
                TracePipelineId("load", "unknown", "cancelled", detail);
            }
            loaded = LoadedJournal{};
            const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            replayCounters().ms.store(ms, std::memory_order_relaxed);
            replayCounters().done.fetch_add(loadedEntries - processed.load(std::memory_order_relaxed), std::memory_order_relaxed);
            replayCounters().running.fetch_sub(1, std::memory_order_relaxed);
            finished.store(true, std::memory_order_release);
            ReportPipelineJournal();
        }
    }

    std::shared_ptr<const ShaderRecompiler::RecompileResult> readModule(const ShaderRecompiler::PipelineIdentity& identity, const LoadedModule& module) const {
        std::vector<std::byte> payload(static_cast<std::size_t>(module.payloadBytes));
        if (loaded.file == nullptr || !loaded.file->Read(module.payloadOffset, payload) || ShaderRecompiler::HashBytes(payload) != module.payloadHash) return nullptr;
        auto bytes = std::make_shared<std::vector<std::byte>>();
        if (!expandModule(payload, *bytes)) return nullptr;
        auto result = std::make_shared<ShaderRecompiler::RecompileResult>();
        if (!decodeStage(*bytes, *result) || !((module.stage == ShaderRecompiler::ShaderStage::Compute ? DescribedPipelineIdentity(*result) : result->Identity()) == identity)) return nullptr;
        return result;
    }

    bool servesHeap(const ShaderRecompiler::RecompileResult& result) const {
        return !result.bindlessHeap || context.bindlessTable != nullptr;
    }

    struct Held {
        explicit Held(std::uint64_t bytes) : bytes(bytes) {
            auto& counters = replayCounters();
            const auto now = counters.held.fetch_add(bytes, std::memory_order_relaxed) + bytes;
            auto peak = counters.heldPeak.load(std::memory_order_relaxed);
            while (peak < now && !counters.heldPeak.compare_exchange_weak(peak, now, std::memory_order_relaxed)) {}
        }
        ~Held() { replayCounters().held.fetch_sub(bytes, std::memory_order_relaxed); }
        Held(const Held&) = delete;
        Held& operator=(const Held&) = delete;
        std::uint64_t bytes;
    };

    void replay(const LoadedEntry& entry) {
        struct Replaying {
            Replaying() { replayingHere = true; }
            ~Replaying() { replayingHere = false; }
        } replaying;
        auto& counters = replayCounters();
        const bool traced = PipelineIdsTraced();
        const auto id = traced ? entryId(entry) : PipelineIdText{};
        const auto outcome = [&](const char* what, const char* detail = "") {
            if (traced) TracePipelineId("load", id.data(), what, detail);
        };
        if (entry.kind == ComputeRecord) {
            const auto module = loaded.modules.find(entry.compute);
            if (module == loaded.modules.end() || module->second.stage != ShaderRecompiler::ShaderStage::Compute || !hooks.compute) {
                counters.rejected.fetch_add(1, std::memory_order_relaxed);
                outcome("rejected", "(module missing)");
                return;
            }
            const Held held(module->second.moduleBytes);
            const auto result = readModule(module->first, module->second);
            if (result == nullptr || !servesHeap(*result)) {
                counters.rejected.fetch_add(1, std::memory_order_relaxed);
                outcome("rejected", result == nullptr ? "(module unreadable)" : "(no bindless heap)");
                return;
            }
            switch (hooks.compute(*result, entry.pushConstants, stop.get_token())) {
                case ComputePipelineReplayStatus::Built:
                    counters.compute.fetch_add(1, std::memory_order_relaxed);
                    outcome("built");
                    break;
                case ComputePipelineReplayStatus::Present:
                    counters.present.fetch_add(1, std::memory_order_relaxed);
                    outcome("present");
                    break;
                case ComputePipelineReplayStatus::Building:
                    counters.present.fetch_add(1, std::memory_order_relaxed);
                    break;
                case ComputePipelineReplayStatus::Empty:
                    counters.rejected.fetch_add(1, std::memory_order_relaxed);
                    outcome("empty");
                    break;
                case ComputePipelineReplayStatus::MemoryRefused:
                    counters.memoryRefused.fetch_add(1, std::memory_order_relaxed);
                    outcome("refused", "(host memory)");
                    break;
                case ComputePipelineReplayStatus::Cancelled:
                    outcome("cancelled");
                    break;
                case ComputePipelineReplayStatus::Skipped:
                    counters.skipped.fetch_add(1, std::memory_order_relaxed);
                    outcome("skipped", "(compile-only replay)");
                    break;
            }
            return;
        }
        if (hooks.computeOnly) {
            counters.skipped.fetch_add(1, std::memory_order_relaxed);
            outcome("skipped", "(compute-only replay)");
            return;
        }
        std::vector<const std::pair<const ShaderRecompiler::PipelineIdentity, LoadedModule>*> modules;
        std::uint64_t bytes = 0;
        for (const auto& stage : entry.graphics.stages) {
            const auto module = loaded.modules.find(stage.identity);
            if (module == loaded.modules.end() || module->second.stage != stage.stage) {
                counters.rejected.fetch_add(1, std::memory_order_relaxed);
                outcome("rejected", "(module missing)");
                return;
            }
            modules.push_back(&*module);
            bytes += module->second.moduleBytes;
        }
        if (modules.empty() || context.descriptorCache == nullptr) {
            counters.rejected.fetch_add(1, std::memory_order_relaxed);
            outcome("rejected", modules.empty() ? "(no stages)" : "(no descriptor cache)");
            return;
        }
        const auto store = PipelineStoreTotals();
        if (store.cached >= store.bound && !PipelineStoreCanGrow()) {
            counters.skipped.fetch_add(1, std::memory_order_relaxed);
            outcome("skipped", "(cache full)");
            return;
        }
        const Held held(bytes);
        std::vector<std::shared_ptr<const ShaderRecompiler::RecompileResult>> results;
        std::vector<CompiledShader> shaders;
        for (std::size_t index = 0; index < modules.size(); ++index) {
            auto result = readModule(modules[index]->first, modules[index]->second);
            if (result == nullptr || !servesHeap(*result)) {
                counters.rejected.fetch_add(1, std::memory_order_relaxed);
                outcome("rejected", result == nullptr ? "(module unreadable)" : "(no bindless heap)");
                return;
            }
            shaders.push_back({entry.graphics.stages[index].stage, result.get(), entry.graphics.stages[index].pushConstantOffset});
            results.push_back(std::move(result));
        }
        const auto layouts = DescribeSetLayouts(context, shaders);
        if (!std::ranges::equal(layouts.mainKey, entry.graphics.mainLayoutKey) || !std::ranges::equal(layouts.fragmentKey, entry.graphics.fragmentLayoutKey) || layouts.layouts.split != entry.graphics.splitSets) {
            counters.rejected.fetch_add(1, std::memory_order_relaxed);
            outcome("rejected", "(set layouts)");
            return;
        }
        std::uint64_t spirvBytes = 0;
        for (const auto& result : results) spirvBytes += result->spirv.size() * sizeof(std::uint32_t);
        const CompileBudget::Hold hold(BackgroundCompileBudget(context.driverId), spirvBytes, stop.get_token());
        if (!hold.Admitted()) {
            outcome("cancelled");
            return;
        }
        const CompileMemory::Background admission(PipelineCompileMemory(context.compileMemory), spirvBytes, stop.get_token());
        if (stop.stop_requested()) {
            outcome("cancelled");
            return;
        }
        if (!admission.Admitted()) {
            counters.memoryRefused.fetch_add(1, std::memory_order_relaxed);
            outcome("refused", "(host memory)");
            return;
        }
        auto disposition = PipelineStoreDisposition::Private;
        static_cast<void>(CachedPipeline(context, entry.graphics.state, entry.graphics.vertexInput, layouts.View(), shaders, entry.graphics.attachmentLayout, nullptr, nullptr, &disposition));
        switch (disposition) {
            case PipelineStoreDisposition::Created:
                counters.graphics.fetch_add(1, std::memory_order_relaxed);
                outcome("built");
                break;
            case PipelineStoreDisposition::Resident:
                counters.present.fetch_add(1, std::memory_order_relaxed);
                outcome("present");
                break;
            case PipelineStoreDisposition::Full:
                counters.skipped.fetch_add(1, std::memory_order_relaxed);
                outcome("skipped", "(cache full)");
                break;
            case PipelineStoreDisposition::Private:
                counters.rejected.fetch_add(1, std::memory_order_relaxed);
                outcome("rejected", "(built privately, not stored)");
                break;
        }
    }

    Context context;
    PipelineJournalHooks hooks;
    std::mutex waiting;
    std::vector<std::thread> workers;
    std::once_flag loadOnce;
    LoadedJournal loaded;
    std::atomic<std::size_t> cursor{0};
    std::atomic<std::size_t> processed{0};
    std::size_t loadedEntries = 0;
    std::atomic<unsigned> active{0};
    std::atomic<bool> finished{false};
    std::stop_source stop;
    std::chrono::steady_clock::time_point started;
};

}

State CanonicalPipelineState(const State& state) {
    State canonical{};
    canonical.stages.path = state.stages.path;
    canonical.stages.vertexWaveSize = state.stages.vertexWaveSize;
    canonical.stages.fragmentWaveSize = state.stages.fragmentWaveSize;
    canonical.meshLayerBase = state.meshLayerBase;
    canonical.meshLayerCount = state.meshLayerCount;
    canonical.countsSamples = state.countsSamples;
    canonical.stages.mesh = state.stages.mesh;
    canonical.stages.tessellation = state.stages.tessellation;
    canonical.stages.hullWaveSize = state.stages.hullWaveSize;
    canonical.stages.tessellationGeometry = state.stages.tessellationGeometry;
    if (state.depth) {
        DepthTarget depth{};
        depth.format = state.depth->format;
        depth.samples = state.depth->samples;
        canonical.depth = depth;
    }
    canonical.depthTest = state.depthTest;
    canonical.depthWrite = state.depthWrite;
    canonical.depthCompare = state.depthCompare;
    canonical.depthBoundsTest = state.depthBoundsTest;
    canonical.depthBias = state.depthBias;
    canonical.depthBiasClamp = state.depthBiasClamp;
    canonical.depthBiasPerFace = state.depthBiasPerFace;
    canonical.stencilTest = state.stencilTest;
    canonical.stencilFront = state.stencilFront;
    canonical.stencilBack = state.stencilBack;
    if (state.stencilReplayReference) canonical.stencilReplayReference = 0u;
    for (const auto& color : state.colors) {
        ColorTarget canonicalColor{};
        canonicalColor.format = color.format;
        canonicalColor.exportIndex = color.exportIndex;
        canonicalColor.componentMapping = color.componentMapping;
        canonicalColor.partialWriteMask = color.partialWriteMask;
        canonicalColor.mergeBlend = color.mergeBlend;
        canonical.colors.push_back(canonicalColor);
    }
    canonical.blends = state.blends;
    canonical.blendConstants = state.blendConstants;
    canonical.hasColorTarget = state.hasColorTarget;
    canonical.rectList = state.rectList;
    canonical.dualSourceBlend = state.dualSourceBlend;
    canonical.reversedBlend = state.reversedBlend;
    canonical.colorRop = state.colorRop;
    canonical.topology = state.topology;
    canonical.primitiveRestart = state.primitiveRestart;
    canonical.negativeOneToOne = state.negativeOneToOne;
    canonical.depthClamp = state.depthClamp;
    canonical.conservativeRasterization = state.conservativeRasterization;
    canonical.cullMode = state.cullMode;
    canonical.polygonMode = state.polygonMode;
    canonical.lineWidth = state.lineWidth;
    canonical.frontFace = state.frontFace;
    canonical.provokingVertexMode = state.provokingVertexMode;
    canonical.samples = state.samples;
    canonical.sampleLocations = state.sampleLocations;
    canonical.customSampleLocations = state.customSampleLocations;
    canonical.sampleLocationGrid = state.sampleLocationGrid;
    canonical.perSampleShading = state.perSampleShading;
    canonical.mergedCoverage = state.mergedCoverage;
    canonical.truncatedCoverage = state.truncatedCoverage;
    canonical.depthAnchorSamples = state.depthAnchorSamples;
    canonical.quadSampleMask = state.quadSampleMask;
    canonical.pixelEarlyZ = state.pixelEarlyZ;
    canonical.depthRemap.mode = state.depthRemap.mode;
    canonical.vertexPoints = state.vertexPoints;
    canonical.pointSize = state.pointSize;
    canonical.pointSizeMin = state.pointSizeMin;
    canonical.pointSizeMax = state.pointSizeMax;
    canonical.rasterizerDiscard = state.rasterizerDiscard;
    canonical.extraViewports.assign(state.extraViewports.size(), VkViewport{0, 0, 1, 1, 0, 1});
    return canonical;
}

bool GeneratedPipelineStage(const State& state, std::span<const CompiledShader> shaders, ShaderRecompiler::ShaderStage stage) {
    using Stage = ShaderRecompiler::ShaderStage;
    if (stage == Stage::Geometry) return true;
    const bool tessellation = stage == Stage::TessellationControl || stage == Stage::TessellationEvaluation;
    return tessellation && (state.rectList || BarycentricPatches(state, shaders));
}

GraphicsPipelineRecipe MakeGraphicsPipelineRecipe(const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout) {
    GraphicsPipelineRecipe recipe;
    recipe.attachmentLayout = attachmentLayout;
    for (const auto& shader : shaders) {
        Require(shader.program != nullptr, "missing compiled shader");
        recipe.stages.push_back({shader.stage, shader.program->Identity(), shader.pushConstantOffset, GeneratedPipelineStage(state, shaders, shader.stage)});
    }
    recipe.vertexInput = vertexInput;
    recipe.mainLayoutKey.assign(resources.mainKey.begin(), resources.mainKey.end());
    recipe.fragmentLayoutKey.assign(resources.fragmentKey.begin(), resources.fragmentKey.end());
    recipe.splitSets = resources.split;
    recipe.state = CanonicalPipelineState(state);
    return recipe;
}

std::vector<std::byte> EncodeGraphicsPipelineRecipe(const GraphicsPipelineRecipe& recipe) {
    std::vector<std::byte> bytes;
    Writer writer(bytes);
    encodeRecipe(writer, recipe);
    return bytes;
}

bool DecodeGraphicsPipelineRecipe(std::span<const std::byte> bytes, GraphicsPipelineRecipe& recipe) {
    Reader reader(bytes);
    return decodeRecipe(reader, recipe);
}

std::vector<std::byte> EncodePipelineJournalStage(const ShaderRecompiler::RecompileResult& result) {
    std::vector<std::byte> bytes;
    Writer writer(bytes);
    encodeStage(writer, result);
    return bytes;
}

bool DecodePipelineJournalStage(std::span<const std::byte> bytes, ShaderRecompiler::RecompileResult& result) {
    return decodeStage(bytes, result);
}

std::uint64_t PipelineSwitch(const char* name, std::uint64_t fallback) {
    return configured(name, fallback);
}

bool PipelineJournalEnabled() {
    return Journal::Instance().Enabled();
}

bool PipelineJournalReplaying() {
    return replayingHere;
}

std::uint64_t PipelineJournalSourceVersion() {
    return journalVersion();
}

std::filesystem::path PipelineJournalPath() {
    return Journal::Instance().Path();
}

PipelineJournalReplayProgress PipelineJournalReplayed() {
    const auto& replay = replayCounters();
    return {replay.done.load(std::memory_order_relaxed), replay.total.load(std::memory_order_relaxed), replay.running.load(std::memory_order_relaxed)};
}

PipelineJournalCounters PipelineJournalTotals() {
    auto totals = Journal::Instance().Totals();
    const auto& replay = replayCounters();
    totals.replayedGraphics = replay.graphics.load(std::memory_order_relaxed);
    totals.replayedCompute = replay.compute.load(std::memory_order_relaxed);
    totals.replayPresent = replay.present.load(std::memory_order_relaxed);
    totals.replaySkipped = replay.skipped.load(std::memory_order_relaxed);
    totals.replayMemoryRefused = replay.memoryRefused.load(std::memory_order_relaxed);
    totals.replayRejected = replay.rejected.load(std::memory_order_relaxed);
    totals.replayFailed = replay.failed.load(std::memory_order_relaxed);
    totals.replayMs = replay.ms.load(std::memory_order_relaxed);
    totals.replayThreads = replay.threads.load(std::memory_order_relaxed);
    totals.replayHeldPeakBytes = replay.heldPeak.load(std::memory_order_relaxed);
    return totals;
}

void RecordGraphicsPipeline(const GraphicsPipelineRecipe& recipe, std::span<const CompiledShader> shaders) {
    Journal::Instance().RecordGraphics(recipe, shaders);
}

static std::filesystem::path NativeJournalPath(const std::filesystem::path& path) {
#ifdef _WIN32
    std::error_code error;
    auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
    if (error) throw std::filesystem::filesystem_error("cannot resolve the pipeline journal path", path, error);
    return native;
#else
    return path;
#endif
}

namespace {

struct JournalRecipeScan {
    bool complete = false;
    std::vector<JournalComputePipeline> pipelines;
    std::map<std::vector<std::byte>, std::set<std::uint64_t>> graphics;
};

JournalRecipeScan readJournalRecipes(const std::filesystem::path& path, bool sameSourceVersion) {
    Require(std::filesystem::is_regular_file(path), "the pipeline journal is not a regular file");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    Require(file.good(), "cannot open the pipeline journal");
    const auto end = file.tellg();
    Require(end >= 0, "cannot size the pipeline journal");
    const auto size = static_cast<std::uint64_t>(end);
    file.seekg(0);
    FileHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    Require(file.gcount() == sizeof(header) && header.magic == FileMagic, "not a pipeline journal");
    Require(header.format == PipelineJournalFileFormat && header.runtimeAbi == ShaderRecompiler::RuntimeAbi::Version && (!sameSourceVersion || header.sourceVersion == journalVersion()), "the pipeline journal was written by another build");
    std::map<ShaderRecompiler::PipelineIdentity, JournalComputePipeline> modules;
    std::map<std::pair<ShaderRecompiler::PipelineIdentity, bool>, std::set<std::uint64_t>> finished;
    auto cursor = padded(sizeof(FileHeader));
    bool validRecords = true;
    std::map<std::vector<std::byte>, std::set<std::uint64_t>> graphics;
    std::set<std::pair<ShaderRecompiler::PipelineIdentity, ShaderRecompiler::ShaderStage>> moduleStages;
    std::vector<std::pair<ShaderRecompiler::PipelineIdentity, ShaderRecompiler::ShaderStage>> graphicsStages;
    for (; cursor <= size && size - cursor >= sizeof(RecordHeader);) {
        RecordHeader record{};
        file.seekg(static_cast<std::streamoff>(cursor), std::ios::beg);
        file.read(reinterpret_cast<char*>(&record), sizeof(record));
        const auto payloadOffset = cursor + sizeof(RecordHeader);
        if (file.gcount() != sizeof(record) || record.kind == 0 || record.kind > ComputeRecord || record.payloadBytes > size - payloadOffset || padded(payloadOffset + record.payloadBytes) > size) break;
        constexpr std::size_t MaxZstdFrameHeaderBytes = 18u;
        std::array<std::byte, ModuleHeaderBytes + MaxZstdFrameHeaderBytes> prefix{};
        std::uint64_t hash = 0;
        std::vector<std::byte> graphicsPayload;
        if (!readSpanPayload(file, record, prefix, sameSourceVersion ? nullptr : &graphicsPayload, hash) || hash != record.payloadHash) break;
        const auto payload = std::span<const std::byte>(prefix).first(static_cast<std::size_t>(std::min<std::uint64_t>(record.payloadBytes, prefix.size())));
        if (record.kind == ModuleRecord) {
            if (payload.size() < ModuleHeaderBytes) break;
            Reader reader(payload);
            const ShaderRecompiler::PipelineIdentity identity{reader.U64(), reader.U64()};
            const auto stage = static_cast<ShaderRecompiler::ShaderStage>(reader.Raw<std::uint32_t>());
            const auto bytes = reader.Raw<std::uint32_t>();
            moduleStages.emplace(identity, stage);
            if (stage == ShaderRecompiler::ShaderStage::Compute) {
                const auto frame = payload.subspan(ModuleHeaderBytes);
                if (frame.empty() || bytes == 0 || ZSTD_getFrameContentSize(frame.data(), frame.size()) != bytes) break;
                modules.try_emplace(identity, JournalComputePipeline{identity, false, payloadOffset, record.payloadBytes, record.payloadHash, bytes, header.device});
            }
        } else if (record.kind == ComputeRecord && record.payloadBytes == 17u + FrontTagBytes) {
            validRecords &= std::to_integer<std::uint8_t>(payload[16]) <= 1u;
            Reader reader(recipeBytes(payload));
            const ShaderRecompiler::PipelineIdentity identity{reader.U64(), reader.U64()};
            const bool pushConstants = reader.Bool();
            if (reader.Done()) finished[{identity, pushConstants}].insert(ShaderRecompiler::ShaderDiskCache::BuildVersionFor(header.sourceVersion, frontTag(payload)));
        } else if (record.kind == ComputeRecord) {
            validRecords = false;
        } else if (!sameSourceVersion) {
            GraphicsPipelineRecipe recipe;
            const auto encoded = recipeBytes(graphicsPayload);
            if (encoded.empty() || !DecodeGraphicsPipelineRecipe(encoded, recipe)) validRecords = false;
            else {
                for (const auto& stage : recipe.stages) graphicsStages.emplace_back(stage.identity, stage.stage);
                graphics[{encoded.begin(), encoded.end()}].insert(ShaderRecompiler::ShaderDiskCache::BuildVersionFor(header.sourceVersion, frontTag(graphicsPayload)));
            }
        }
        cursor = padded(payloadOffset + record.payloadBytes);
    }
    JournalRecipeScan result{validRecords && cursor == size, {}, std::move(graphics)};
    if (std::ranges::any_of(graphicsStages, [&](const auto& stage) { return !moduleStages.contains(stage); })) result.complete = false;
    for (const auto& [key, buildVersions] : finished) {
        const auto module = modules.find(key.first);
        if (module == modules.end()) {
            result.complete = false;
            continue;
        }
        result.pipelines.push_back(module->second);
        result.pipelines.back().pushConstants = key.second;
        result.pipelines.back().buildVersions.assign(buildVersions.begin(), buildVersions.end());
    }
    return result;
}

}

std::vector<JournalComputePipeline> ReadJournalComputePipelines(const std::filesystem::path& path) {
    auto scan = readJournalRecipes(NativeJournalPath(path), true);
    Require(scan.complete, "the pipeline journal scan was incomplete");
    return std::move(scan.pipelines);
}

std::optional<JournalPipelineRecipes> ReadJournalPipelineRecipes(const std::filesystem::path& path) {
    try {
#ifdef _WIN32
        std::error_code error;
        const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
        if (error) return std::nullopt;
#else
        const auto& native = path;
#endif
        auto scan = readJournalRecipes(native, false);
        if (!scan.complete) return std::nullopt;
        return JournalPipelineRecipes{std::move(scan.pipelines), std::move(scan.graphics)};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> ReadJournalComputeModule(const std::filesystem::path& requested, const JournalComputePipeline& pipeline) {
    const auto path = NativeJournalPath(requested);
    Require(std::filesystem::is_regular_file(path), "the pipeline journal is not a regular file");
    std::ifstream file(path, std::ios::binary);
    Require(file.good(), "cannot open the pipeline journal");
    std::vector<std::byte> payload(static_cast<std::size_t>(pipeline.modulePayloadBytes));
    file.seekg(static_cast<std::streamoff>(pipeline.moduleOffset), std::ios::beg);
    file.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    Require(file.gcount() == static_cast<std::streamsize>(payload.size()) && ShaderRecompiler::HashBytes(payload) == pipeline.modulePayloadHash, "the journal module record is unreadable");
    auto bytes = std::make_shared<std::vector<std::byte>>();
    auto result = std::make_shared<ShaderRecompiler::RecompileResult>();
    Require(expandModule(payload, *bytes) && decodeStage(*bytes, *result) && DescribedPipelineIdentity(*result) == pipeline.identity, "the journal module does not decode to its identity");
    return result;
}

void RecordComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants) {
    Journal::Instance().RecordCompute(shader, pushConstants);
}

bool RunOnPipelineJournalWriter(std::function<void()> work, std::size_t bytes) {
    return Journal::Instance().Run(std::move(work), bytes);
}

void FlushPipelineJournal() {
    auto* journal = Journal::Existing();
    if (journal != nullptr && !journal->Path().empty()) journal->Flush();
}

void ReportPipelineJournal() noexcept {
    try {
        if (!profiling() || !Journal::Instance().Enabled()) return;
        const auto totals = PipelineJournalTotals();
        AgcDriver::ProfilePrint_nid_no_patch("[pipeline-journal] loaded %llu pipelines (%llu last used under another translator front end), %llu modules (%.1f MiB, %.0f ms); replay on %u threads: %llu graphics and %llu compute built, %llu present, %llu skipped (store full), %llu refused (host memory), %llu rejected, %llu failed in %.0f ms, holding at most %.1f MiB of modules; recorded this run: %llu graphics, %llu compute, %llu modules (%.1f MiB), %llu write failures, %llu records evicted (%.1f MiB)\n",
                                             static_cast<unsigned long long>(totals.loadedRecipes), static_cast<unsigned long long>(totals.carriedRecipes), static_cast<unsigned long long>(totals.loadedModules), static_cast<double>(totals.loadedBytes) / (1024.0 * 1024.0), totals.loadMs, totals.replayThreads,
                                             static_cast<unsigned long long>(totals.replayedGraphics), static_cast<unsigned long long>(totals.replayedCompute), static_cast<unsigned long long>(totals.replayPresent), static_cast<unsigned long long>(totals.replaySkipped), static_cast<unsigned long long>(totals.replayMemoryRefused), static_cast<unsigned long long>(totals.replayRejected), static_cast<unsigned long long>(totals.replayFailed), totals.replayMs, static_cast<double>(totals.replayHeldPeakBytes) / (1024.0 * 1024.0),
                                             static_cast<unsigned long long>(totals.recordedGraphics), static_cast<unsigned long long>(totals.recordedCompute), static_cast<unsigned long long>(totals.recordedModules), static_cast<double>(totals.writtenBytes) / (1024.0 * 1024.0), static_cast<unsigned long long>(totals.writeFailures), static_cast<unsigned long long>(totals.evictedRecords), static_cast<double>(totals.evictedBytes) / (1024.0 * 1024.0));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[pipeline-journal] report not written: %s\n", error.what());
    } catch (...) {
        std::fprintf(stderr, "[pipeline-journal] report not written\n");
    }
}

bool PipelineIdsTraced() noexcept {
    return profiling();
}

PipelineIdText ComputePipelineId(std::uint64_t high, std::uint64_t low, bool pushConstants) noexcept {
    PipelineIdText text{};
    std::snprintf(text.data(), text.size(), "c%016llx%016llxp%u", static_cast<unsigned long long>(high), static_cast<unsigned long long>(low), pushConstants ? 1u : 0u);
    return text;
}

PipelineIdText GraphicsPipelineId(const GraphicsPipelineRecipe& recipe) noexcept {
    PipelineIdText text{};
    try {
        const auto bytes = EncodeGraphicsPipelineRecipe(recipe);
        PayloadHash hash(bytes.size());
        hash.Update(bytes);
        std::snprintf(text.data(), text.size(), "g%016llx", static_cast<unsigned long long>(hash.Finish()));
    } catch (...) {
        std::snprintf(text.data(), text.size(), "unknown");
    }
    return text;
}

void TracePipelineId(const char* site, const char* id, const char* outcome, const char* detail) noexcept {
    try {
        AgcDriver::ProfilePrint_nid_no_patch("[pipeline-id] %s %s %s%s%s\n", site, id, outcome, detail[0] == '\0' ? "" : " ", detail);
    } catch (...) {
    }
}

std::uint64_t PipelineJournalDeviceFingerprint(const VkPhysicalDeviceProperties& properties) {
    const std::array<std::uint32_t, 3> words{properties.vendorID, properties.deviceID, properties.driverVersion};
    return ShaderRecompiler::HashSpirvWords(words, 0x6a6f75726e616c01ull);
}

std::shared_ptr<PipelineJournalReplay> StartPipelineJournalReplay(const Context& context, std::uint64_t deviceFingerprint, PipelineJournalHooks hooks) {
    if (!Journal::Instance().Enabled() || !Journal::Instance().Bind(deviceFingerprint)) return nullptr;
    const auto threads = static_cast<unsigned>(configured("APS5_PIPELINE_JOURNAL_THREADS", std::max(1u, std::thread::hardware_concurrency() / 2u), std::numeric_limits<unsigned>::max()));
    if (threads == 0) return nullptr;
    return std::make_shared<Replay>(context, std::move(hooks), threads);
}

}
