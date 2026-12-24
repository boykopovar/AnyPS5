#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unordered_map>

namespace AgcDriver::Graphics {

namespace {

struct TargetFlag {
    const char* name;
    bool ShaderRecompiler::SpirvTarget::*member;
};

constexpr std::array<TargetFlag, 14> targetFlags{{
    {"pixelWave32Subgroups", &ShaderRecompiler::SpirvTarget::pixelWave32Subgroups},
    {"robustBufferAccess2", &ShaderRecompiler::SpirvTarget::robustBufferAccess2},
    {"exactRobustLoads", &ShaderRecompiler::SpirvTarget::exactRobustLoads},
    {"waveLdsMemoryBarriers", &ShaderRecompiler::SpirvTarget::waveLdsMemoryBarriers},
    {"deviceScopeLdsMemoryBarriers", &ShaderRecompiler::SpirvTarget::deviceScopeLdsMemoryBarriers},
    {"ldsLockFences", &ShaderRecompiler::SpirvTarget::ldsLockFences},
    {"deviceAtomicWorkgroupMemoryBarriers", &ShaderRecompiler::SpirvTarget::deviceAtomicWorkgroupMemoryBarriers},
    {"meshWindowBuffer", &ShaderRecompiler::SpirvTarget::meshWindowBuffer},
    {"float16HostNans", &ShaderRecompiler::SpirvTarget::float16HostNans},
    {"meshInlineFunctions", &ShaderRecompiler::SpirvTarget::meshInlineFunctions},
    {"spannedShuffleThroughMemory", &ShaderRecompiler::SpirvTarget::spannedShuffleThroughMemory},
    {"spannedUnreachableStays", &ShaderRecompiler::SpirvTarget::spannedUnreachableStays},
    {"spannedUnreachableVerify", &ShaderRecompiler::SpirvTarget::spannedUnreachableVerify},
    {"twoLaneSpanReadInline", &ShaderRecompiler::SpirvTarget::twoLaneSpanReadInline},
}};

constexpr std::array<const char*, 2> storageReadFormatNames{"storageReadFormats0", "storageReadFormats1"};
constexpr const char* GcnGuestShadersName = "gcnGuestShaders";
constexpr const char* ConvertedSamplesName = "convertedSamples";
constexpr const char* LayerRowSamplesName = "layerRowSamples";
constexpr const char* SpirvOptimizerSwitch = "APS5_SPIRV_OPT";
constexpr const char* RuntimeDescriptorFieldsSwitch = "APS5_RUNTIME_DESCRIPTOR_FIELDS";

constexpr std::array<std::string_view, 19> NeutralSwitches{
    "APS5_PROFILE_DRAW",
    "APS5_DUMP_IR",
    "APS5_DUMP_SPIRV",
    "APS5_KEEP_SPECIALIZED_MIB",
    "APS5_NO_CODE_HASH_KEY",
    "APS5_NO_FAILURE_MEMO",
    "APS5_NO_PERF_FRONTEND_PAIR",
    "APS5_NO_PERF_DISK_PLANS",
    "APS5_NO_PERF_DOM_INTERSECTION",
    "APS5_NO_PERF_ITERATION_SELECTION",
    "APS5_NO_PERF_LAYOUT_PAIR",
    "APS5_NO_RESULT_MEMO",
    "APS5_NO_SPECIALIZED_CACHE",
    "APS5_NO_TABLE_RESOLUTION_REUSE",
    "APS5_NO_TABLE_SNAPSHOT_REUSE",
    "APS5_RESOURCE_PLAN_MB",
    "APS5_RESULT_MEMO_MB",
    "APS5_SHADER_CACHE_NO_PRUNE",
    "APS5_TRACE_SPECIALIZATION_VARIANTS",
};

const PipelineInputSwitches& translationSwitches() {
    static const auto switches = [] {
        PipelineInputSwitches found;
        const auto add = [&](std::string_view name) {
            const std::string text(name);
            const char* value = std::getenv(text.c_str());
            if (!value) return;
            if (name == RuntimeDescriptorFieldsSwitch) {
                if (*value == '\0' || std::strcmp(value, "0") == 0) return;
                value = "1";
            }
            found.emplace_back(text, value);
        };
        for (const auto name : ShaderRecompiler::ShaderDiskCache::Generated::RecompilerSwitches) {
            if (std::ranges::find(NeutralSwitches, name) == NeutralSwitches.end()) add(name);
        }
        add(SpirvOptimizerSwitch);
        std::ranges::sort(found);
        found.erase(std::unique(found.begin(), found.end()), found.end());
        return found;
    }();
    return switches;
}

void reportFailure(const char* detail) {
    static std::atomic<unsigned> reports{0};
    if (reports.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[pipeline-inputs] %s\n", detail);
}

std::uint64_t inputLimit() {
    static const auto limit = PipelineInputsPerPipeline();
    return limit;
}

std::size_t requestBytes(const PipelineInputRequest& request) {
    auto bytes = sizeof(PipelineInputRequest) + request.request.size() + request.imageViews.size() * sizeof(PipelineInputImageView);
    for (const auto& entry : request.switches) bytes += sizeof(entry) + entry.first.size() + entry.second.size();
    for (const auto* fields : {&request.target, &request.context}) {
        for (const auto& entry : *fields) bytes += sizeof(entry) + entry.first.size();
    }
    return bytes;
}

using InputRequest = std::shared_ptr<const PipelineInputRequest>;

std::atomic<std::uint64_t> lostDraws{0};

struct GraphicsWrite {
    bool recorded = false;
    ~GraphicsWrite() { if (!recorded) lostDraws.fetch_add(1, std::memory_order_relaxed); }
};

struct CapturedStage {
    ShaderRecompiler::RecompileResult object;
    InputRequest request;
};

struct CopiedStage {
    std::shared_ptr<const ShaderRecompiler::RecompileResult> object;
    InputRequest request;
};

struct RegisteredInput {
    std::weak_ptr<const ShaderRecompiler::RecompileResult> object;
    std::weak_ptr<const PipelineInputRequest> request;
    std::size_t bytes;
    PipelineInputSubstitution substitution = PipelineInputSubstitution::None;
};

struct CapturedSource {
    std::weak_ptr<const ShaderRecompiler::RecompileResult> source;
    std::weak_ptr<const ShaderRecompiler::RecompileResult> recorded;
};

struct InputStoreStamp {
    std::optional<std::filesystem::file_time_type> modified;
    std::uint64_t size = 0;

    bool operator==(const InputStoreStamp&) const = default;
};

constexpr std::uint64_t GraphicsWritePending = 0;
constexpr std::uint64_t GraphicsWriteFailed = 1;

using RequestKey = std::tuple<PipelineInputId, ShaderRecompiler::ShaderStage, std::uint64_t, ShaderRecompiler::PipelineIdentity>;
using GraphicsInputRequests = std::array<std::optional<RequestKey>, static_cast<std::size_t>(ShaderRecompiler::ShaderStage::Mesh) + 1u>;
struct GraphicsInputKey {
    GraphicsInputRequests requests;
    std::array<bool, std::tuple_size_v<GraphicsInputRequests>> copied{};
    std::array<VkColorComponentFlags, 8> writeMasks{};
    std::array<std::array<std::uint32_t, 3>, 8> colorExports{};
    std::uint64_t recipe = 0;

    auto operator<=>(const GraphicsInputKey&) const = default;
};

struct RecordedGraphicsInputs {
    std::map<GraphicsInputKey, std::shared_ptr<std::atomic<std::uint64_t>>> publications;
    std::uint64_t checkedStore = 0;
};

struct StageInputs {
    std::mutex mutex;
    std::unordered_map<const ShaderRecompiler::RecompileResult*, RegisteredInput> entries;
    std::unordered_map<const ShaderRecompiler::RecompileResult*, CapturedSource> sources;
    std::size_t pruneAt = 4096;
    std::map<std::weak_ptr<Pipeline>, RecordedGraphicsInputs, std::owner_less<>> graphics;
    std::chrono::steady_clock::time_point nextStoreCheck;
    std::uint64_t storeChecks = 0;
    InputStoreStamp observedStore;
    std::uint64_t storeGeneration = GraphicsWriteFailed + 1;
    std::uint32_t localWrites = 0;
};

StageInputs& registeredInputs() {
    static StageInputs& inputs = *new StageInputs;
    return inputs;
}

InputStoreStamp inputStoreStamp(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return {};
    return {std::filesystem::last_write_time(path), std::filesystem::file_size(path)};
}

std::uint64_t observeInputStore(const std::filesystem::path& path, const InputStoreStamp& stamp, bool externalChange) {
    auto& registered = registeredInputs();
    std::lock_guard lock(registered.mutex);
    const auto current = inputStoreStamp(path);
    if ((externalChange || current != stamp) && registered.observedStore != current) ++registered.storeGeneration;
    registered.observedStore = current;
    return current == stamp ? registered.storeGeneration : GraphicsWriteFailed;
}

struct InputWriteResult {
    std::uint64_t generation;
    const char* refusal = nullptr;
};

InputWriteResult writeInputs(std::span<const InputRequest> requests, const PipelineInputCompute* compute, const PipelineInputGraphics* graphics,
                            const SetPipelineInputGeneration& setTarget) {
    struct LocalWrite {
        LocalWrite() {
            auto& registered = registeredInputs();
            std::lock_guard lock(registered.mutex);
            ++registered.localWrites;
        }
        ~LocalWrite() {
            auto& registered = registeredInputs();
            std::lock_guard lock(registered.mutex);
            --registered.localWrites;
        }
        LocalWrite(const LocalWrite&) = delete;
        LocalWrite& operator=(const LocalWrite&) = delete;
    } localWrite;
    using ComputeKey = std::tuple<PipelineInputId, ShaderRecompiler::PipelineIdentity, bool>;
    const auto requestKey = [](const PipelineInputRequest& request) {
        return RequestKey{request.id, request.stage, request.sourceVersion, request.output};
    };
    struct Index {
        std::set<RequestKey> requests;
        std::set<ComputeKey> compute;
        std::set<std::pair<PipelineInputId, PipelineInputId>> graphics;
        std::map<ShaderRecompiler::PipelineIdentity, std::uint64_t> requestsByModule;
        std::set<std::pair<ShaderRecompiler::PipelineIdentity, bool>> computePipelines;
        std::map<PipelineInputId, std::uint64_t> graphicsByRecipe;
        std::optional<std::filesystem::file_time_type> stamp;
        std::uint64_t size = 0;
        std::uint64_t validBytes = 0;
        std::uint32_t format = PipelineInputsFormat;
        const char* rejected = nullptr;
        std::optional<std::uint64_t> generation;
    };
    static Index& index = *new Index;
    const auto writtenStamp = [&](const std::filesystem::path& written) {
        try {
            return std::filesystem::last_write_time(written);
        } catch (...) {
            index = Index{};
            throw;
        }
    };
    static const auto maxBytes = PipelineInputsMaxBytes();
    const auto path = PipelineInputsPath();
    const auto sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
    const CacheFileLock storeLock(PipelineInputsLockPath(path));
    if (!storeLock.Held()) throw std::runtime_error("could not lock the pipeline input store");
    const auto disk = inputStoreStamp(path);
    const auto size = disk.size;
    const auto stamp = disk.modified;
    const auto storedGeneration = index.size == size && index.stamp == stamp && index.generation && size >= EncodePipelineInputsHeader().size() ?
        ReadPipelineInputsGeneration(path) : std::nullopt;
    if (index.rejected && index.size == size && index.stamp == stamp) {
        if (index.generation) setTarget(*index.generation);
        throw std::runtime_error(index.rejected);
    }
    if (index.size != size || index.stamp != stamp || (storedGeneration && storedGeneration != index.generation)) {
        observeInputStore(path, disk, true);
        Index current;
        const auto previous = ReadPipelineInputs(path, [&](const PipelineInputRequest& entry) {
            current.requests.insert(requestKey(entry));
            if (entry.sourceVersion == sourceVersion) ++current.requestsByModule[entry.output];
        }, [&](const PipelineInputGraphics& entry) {
            const auto recipe = PipelineInputRecipeId(entry.recipe);
            current.graphics.emplace(entry.id, recipe);
            ++current.graphicsByRecipe[recipe];
        });
        const auto reject = [&](const char* reason) {
            index = Index{};
            index.size = size;
            index.stamp = stamp;
            index.rejected = reason;
            if (previous.headerValid) index.generation = previous.generation;
            throw std::runtime_error(reason);
        };
        if (previous.headerValid) setTarget(previous.generation);
        if (previous.present && !previous.headerValid && !previous.repairableHeader) {
            reject("could not read a compatible pipeline input store");
        }
        if (previous.recordErrors) reject("the pipeline input store contains incompatible or malformed records");
        for (const auto& entry : previous.compute) {
            current.compute.emplace(entry.id, entry.output, entry.pushConstants);
            current.computePipelines.emplace(entry.output, entry.pushConstants);
        }
        current.size = size;
        current.validBytes = previous.validBytes;
        if (previous.headerValid) current.format = previous.format;
        current.stamp = stamp;
        if (previous.headerValid) current.generation = previous.generation;
        index = std::move(current);
    }

    if (!index.generation) index.generation = NewPipelineInputStoreGeneration();
    setTarget(*index.generation);

    const auto refuse = [&](const char* reason) {
        return InputWriteResult{observeInputStore(path, disk, false), reason};
    };
    const auto cutTornTail = [&] {
        const std::array<std::uint64_t, 1> lost{*index.generation};
        if (!MarkPipelineInputsIncomplete(path, 1u, lost)) throw std::runtime_error("could not record the loss of the store's torn tail before cutting it");
        std::filesystem::resize_file(path, index.validBytes);
    };
    const auto duplicate = [&] {
        if (index.size != index.validBytes) {
            cutTornTail();
            const auto written = writtenStamp(path);
            index.size = index.validBytes;
            index.stamp = written;
        }
        return InputWriteResult{observeInputStore(path, {index.stamp, index.size}, false)};
    };
    const auto computeKey = compute ? ComputeKey{compute->id, compute->output, compute->pushConstants} : ComputeKey{};
    const bool addCompute = compute && !index.compute.contains(computeKey);
    const auto recipe = graphics ? PipelineInputRecipeId(graphics->recipe) : PipelineInputId{};
    const bool addGraphics = graphics && !index.graphics.contains({graphics->id, recipe});
    const auto recordedGraphics = index.graphicsByRecipe.find(recipe);
    const auto graphicsCount = recordedGraphics == index.graphicsByRecipe.end() ? 0u : recordedGraphics->second;
    if (addGraphics && graphicsCount >= inputLimit()) {
        return refuse("a draw's stage inputs exceeded the pipeline input limit");
    }
    const bool firstPipeline = (addGraphics && graphicsCount == 0) ||
        (addCompute && !index.computePipelines.contains({compute->output, compute->pushConstants}));
    std::vector<std::vector<std::byte>> records;
    std::vector<const PipelineInputRequest*> additions;
    bool firstModule = false;
    for (const auto& request : requests) {
        if (!request) continue;
        const auto key = requestKey(*request);
        if (index.requests.contains(key) ||
            std::ranges::any_of(additions, [&](const auto* other) { return requestKey(*other) == key; })) continue;
        const auto recordedRequests = index.requestsByModule.find(request->output);
        const auto count = (recordedRequests == index.requestsByModule.end() ? 0u : recordedRequests->second)
            + std::ranges::count(additions, request->output, &PipelineInputRequest::output);
        if (!firstPipeline && count >= inputLimit()) {
            return refuse("a translation request exceeded the module input limit");
        }
        firstModule = firstModule || count == 0;
        additions.push_back(request.get());
    }
    if (graphics && std::ranges::any_of(graphics->stages, [&](const PipelineInputStage& stage) {
        const RequestKey key{stage.request, stage.stage, sourceVersion, stage.output};
        return !stage.Generated() && !index.requests.contains(key) &&
            std::ranges::none_of(additions, [&](const auto* request) { return requestKey(*request) == key; });
    })) {
        return refuse("a graphics recipe refers to a stage input the writer did not store");
    }
    if (additions.empty() && !addCompute && !addGraphics) return duplicate();
    if (index.format != PipelineInputsFormat) {
        if (index.size != index.validBytes) cutTornTail();
        UpgradeLockedPipelineInputs(path);
        const auto written = writtenStamp(path);
        index.validBytes = index.size = std::filesystem::file_size(path);
        index.stamp = written;
        index.format = PipelineInputsFormat;
    }
    if (index.validBytes == 0) records.push_back(EncodePipelineInputsHeader(*index.generation));
    for (const auto* request : additions) records.push_back(EncodePipelineInputRequest(*request));
    if (addCompute) records.push_back(EncodePipelineInputCompute(*compute));
    if (addGraphics) records.push_back(EncodePipelineInputGraphics(*graphics));
    std::uint64_t bytesToWrite = 0;
    for (const auto& record : records) bytesToWrite += record.size();
    const auto limit = firstModule ? maxBytes : firstPipeline ? maxBytes - maxBytes / 8u : maxBytes - maxBytes / 4u;
    if (index.validBytes > limit || bytesToWrite > limit - index.validBytes) {
        return refuse("the pipeline input store reached its size limit");
    }
    if (index.size != index.validBytes) cutTornTail();

    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) throw std::runtime_error("could not open the pipeline input store");
    for (const auto& record : records) out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(record.size()));
    out.close();
    if (!out) {
        if (disk.modified) std::filesystem::resize_file(path, index.validBytes);
        else std::filesystem::remove(path);
        throw std::runtime_error("could not append to the pipeline input store");
    }
    const auto written = writtenStamp(path);
    index.validBytes += bytesToWrite;
    index.size = index.validBytes;
    index.stamp = written;
    for (const auto* request : additions) {
        index.requests.insert(requestKey(*request));
        ++index.requestsByModule[request->output];
    }
    if (addCompute) {
        index.compute.insert(computeKey);
        index.computePipelines.emplace(compute->output, compute->pushConstants);
    }
    if (addGraphics) {
        index.graphics.emplace(graphics->id, recipe);
        ++index.graphicsByRecipe[recipe];
    }
    return {observeInputStore(path, {index.stamp, index.size}, false)};
}

PipelineInputRequest materializedInput(const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
                                       const ShaderRecompiler::PipelineIdentity& identity, const ShaderRecompiler::ResourceCapture* capture) {
    auto request = translated;
    request.context.memory = memory;
    PipelineInputRequest input;
    input.stage = request.shader.stage;
    input.switches = translationSwitches();
    for (const auto& flag : targetFlags) input.target.emplace_back(flag.name, request.target.*flag.member ? 1u : 0u);
    input.target.emplace_back("bindlessImages", request.target.bindlessImages ? 1u : 0u);
    for (std::size_t index = 0; index < storageReadFormatNames.size(); ++index) input.target.emplace_back(storageReadFormatNames[index], request.target.storageReadFormats[index]);
    input.target.emplace_back(GcnGuestShadersName, ShaderRecompiler::GcnGuestShaders() ? 1u : 0u);
    input.context = {{ConvertedSamplesName, request.context.convertedSamples ? 1u : 0u}, {LayerRowSamplesName, request.context.layerRowSamples ? 1u : 0u}};
    if (capture) {
        for (const auto& view : capture->snapshot.registeredImages) {
            const PipelineInputImageView observed{view.provenance.dwords, view.effective.dwords};
            if (observed.provenance != observed.effective && std::ranges::find(input.imageViews, observed) == input.imageViews.end()) input.imageViews.push_back(observed);
        }
    }
    input.request = ShaderRecompiler::RequestSerializer{}.Serialize(request);
    input.output = identity;
    input.buildSourceVersion = ShaderRecompiler::ShaderDiskCache::Generated::SourceVersion;
    input.sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
    input.id = PipelineRequestInputId(input);
    return input;
}

PipelineInputGenerator generatorOf(const State& state, std::span<const CompiledShader> shaders, const CompiledShader& shader, bool registered) {
    using Stage = ShaderRecompiler::ShaderStage;
    const bool tessellation = shader.stage == Stage::TessellationControl || shader.stage == Stage::TessellationEvaluation;
    if (state.rectList && tessellation) return PipelineInputGenerator::RectList;
    if (shader.stage == Stage::Geometry) return state.stages.tessellationGeometry ? PipelineInputGenerator::TessellationCaptureGeometry : PipelineInputGenerator::BarycentricGeometry;
    if (!tessellation || registered || state.stages.tessellation) return PipelineInputGenerator::Guest;
    const auto fragment = std::ranges::find_if(shaders, [](const CompiledShader& candidate) { return candidate.stage == Stage::Fragment; });
    if (fragment != shaders.end() && fragment->program != nullptr && fragment->program->barycentricEmulation.active) return PipelineInputGenerator::BarycentricTessellation;
    return PipelineInputGenerator::Guest;
}

std::vector<std::uint32_t> generatorParameters(const Context& context, const State& state) {
    std::vector<std::uint32_t> parameters(static_cast<std::size_t>(PipelineInputGeneratorParameter::Count), 0u);
    const auto set = [&](PipelineInputGeneratorParameter parameter, std::uint32_t value) { parameters[static_cast<std::size_t>(parameter)] = value; };
    set(PipelineInputGeneratorParameter::GeometryLimits, context.geometryShader ? 1u : 0u);
    if (context.geometryShader) {
        set(PipelineInputGeneratorParameter::MaxGeometryInputComponents, context.limits.maxGeometryInputComponents);
        set(PipelineInputGeneratorParameter::MaxGeometryOutputComponents, context.limits.maxGeometryOutputComponents);
        set(PipelineInputGeneratorParameter::MaxGeometryOutputVertices, context.limits.maxGeometryOutputVertices);
        set(PipelineInputGeneratorParameter::MaxGeometryTotalOutputComponents, context.limits.maxGeometryTotalOutputComponents);
    }
    set(PipelineInputGeneratorParameter::MaxFragmentInputComponents, context.limits.maxFragmentInputComponents);
    set(PipelineInputGeneratorParameter::ProvokingVertexLast, state.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT ? 1u : 0u);
    return parameters;
}


bool pipelineInputsConfigured() {
    static const bool configured = [] {
        const char* enabled = std::getenv("APS5_PIPELINE_INPUTS");
        return enabled != nullptr && *enabled != '\0' && std::strcmp(enabled, "0") != 0;
    }();
    return configured;
}

}

bool PipelineInputsEnabled() {
    return pipelineInputsConfigured() && PipelineJournalEnabled();
}

std::filesystem::path PipelineInputsPath() {
    auto path = PipelineJournalPath();
    if (!path.empty()) path.replace_extension(".inputs");
    return path;
}

bool RecordComputePipelineInput(const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
                                const ShaderRecompiler::RecompileResult& result, const ShaderRecompiler::ResourceCapture* capture) {
    try {
        if (!PipelineInputsEnabled() || translated.shader.stage != ShaderRecompiler::ShaderStage::Compute) return true;
        const auto identity = DescribedPipelineIdentity(result);
        if (identity.Empty()) return true;
        auto input = materializedInput(translated, memory, identity, capture);
        const std::array<CompiledShader, 1> stages{{{ShaderRecompiler::ShaderStage::Compute, &result, 0}}};
        const PipelineInputCompute compute{ComputePipelineInputId(input.id), input.id, PushConstantStages(stages) != 0, identity};
        const auto bytes = requestBytes(input);
        const std::array<InputRequest, 1> requests{std::make_shared<const PipelineInputRequest>(std::move(input))};
        if (RunOnPipelineJournalWriter([requests, compute](const SetPipelineInputGeneration& setTarget) {
            const auto result = writeInputs(requests, &compute, nullptr, setTarget);
            if (result.refusal) throw std::runtime_error(result.refusal);
        }, bytes)) return true;
        reportFailure("the pipeline input writer was unavailable or its queue was full");
    } catch (const std::exception& error) {
        reportFailure(error.what());
    }
    return false;
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> RecordGraphicsPipelineStageInput(
    const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
    const std::shared_ptr<const ShaderRecompiler::RecompileResult>& result, const ShaderRecompiler::ResourceCapture* capture) {
    if (!result || !PipelineInputsEnabled() || PipelineJournalReplaying()) return result;
    try {
        const auto identity = result->Identity();
        if (identity.Empty()) return result;
        auto input = materializedInput(translated, memory, identity, capture);
        auto& registered = registeredInputs();
        std::lock_guard lock(registered.mutex);
        const auto same = [&](const ShaderRecompiler::RecompileResult* object) -> std::shared_ptr<const ShaderRecompiler::RecompileResult> {
            const auto found = registered.entries.find(object);
            const auto previous = found == registered.entries.end() ? nullptr : found->second.object.lock();
            if (!previous) return nullptr;
            const auto request = found->second.request.lock();
            return request && request->id == input.id && request->sourceVersion == input.sourceVersion && request->output == input.output ? previous : nullptr;
        };
        if (auto previous = same(result.get())) return previous;
        if (const auto source = registered.sources.find(result.get()); source != registered.sources.end() && source->second.source.lock() == result) {
            if (const auto copy = source->second.recorded.lock()) {
                if (auto previous = same(copy.get())) return previous;
            }
        }
        const auto bytes = requestBytes(input);
        const auto owner = std::make_shared<const CapturedStage>(*result, std::make_shared<const PipelineInputRequest>(std::move(input)));
        const std::shared_ptr<const ShaderRecompiler::RecompileResult> recorded(owner, &owner->object);
        if (registered.entries.size() >= registered.pruneAt) {
            std::erase_if(registered.entries, [](const auto& entry) { return entry.second.object.expired(); });
            std::erase_if(registered.sources, [](const auto& entry) { return entry.second.source.expired() || entry.second.recorded.expired(); });
            registered.pruneAt = std::max<std::size_t>(4096u, std::max(registered.entries.size(), registered.sources.size()) * 2u);
        }
        registered.entries.insert_or_assign(recorded.get(), RegisteredInput{recorded, owner->request, bytes});
        registered.sources.insert_or_assign(result.get(), CapturedSource{result, recorded});
        return recorded;
    } catch (const std::exception& error) {
        reportFailure(error.what());
        return result;
    }
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> RecordCopiedGraphicsPipelineStage(
    const ShaderRecompiler::RecompileResult& source, std::shared_ptr<const ShaderRecompiler::RecompileResult> copy) {
    if (!copy || !PipelineInputsEnabled() || PipelineJournalReplaying()) return copy;
    try {
        auto& registered = registeredInputs();
        std::lock_guard lock(registered.mutex);
        const auto found = registered.entries.find(&source);
        if (found == registered.entries.end() || found->second.object.expired()) return copy;
        auto request = found->second.request.lock();
        if (!request) return copy;
        auto entry = found->second;
        const auto owner = std::make_shared<const CopiedStage>(CopiedStage{copy, std::move(request)});
        const std::shared_ptr<const ShaderRecompiler::RecompileResult> recorded(owner, owner->object.get());
        entry.object = recorded;
        entry.substitution = PipelineInputSubstitution::Copied;
        if (registered.entries.size() >= registered.pruneAt) {
            std::erase_if(registered.entries, [](const auto& registration) { return registration.second.object.expired(); });
            registered.pruneAt = std::max<std::size_t>(4096u, registered.entries.size() * 2u);
        }
        registered.entries.insert_or_assign(recorded.get(), std::move(entry));
        return recorded;
    } catch (const std::exception& error) {
        reportFailure(error.what());
    }
    return copy;
}

std::shared_ptr<const ShaderRecompiler::RecompileResult> RecordPatchedGraphicsPipelineStageInput(
    const ShaderRecompiler::RecompileResult& donor, ShaderRecompiler::RecompileResult&& patched) {
    if (!PipelineInputsEnabled() || PipelineJournalReplaying()) return std::make_shared<const ShaderRecompiler::RecompileResult>(std::move(patched));
    std::shared_ptr<const ShaderRecompiler::RecompileResult> recorded;
    try {
        auto& registered = registeredInputs();
        std::lock_guard lock(registered.mutex);
        const auto found = registered.entries.find(&donor);
        const auto object = found == registered.entries.end() ? nullptr : found->second.object.lock();
        auto request = object ? found->second.request.lock() : nullptr;
        if (!request || request->output != patched.Identity()) return std::make_shared<const ShaderRecompiler::RecompileResult>(std::move(patched));
        const auto bytes = found->second.bytes;
        const auto owner = std::make_shared<const CapturedStage>(std::move(patched), std::move(request));
        recorded = std::shared_ptr<const ShaderRecompiler::RecompileResult>(owner, &owner->object);
        if (registered.entries.size() >= registered.pruneAt) {
            std::erase_if(registered.entries, [](const auto& entry) { return entry.second.object.expired(); });
            std::erase_if(registered.sources, [](const auto& entry) { return entry.second.source.expired() || entry.second.recorded.expired(); });
            registered.pruneAt = std::max<std::size_t>(4096u, std::max(registered.entries.size(), registered.sources.size()) * 2u);
        }
        registered.entries.insert_or_assign(recorded.get(), RegisteredInput{recorded, owner->request, bytes, found->second.substitution});
        return recorded;
    } catch (const std::exception& error) {
        reportFailure(error.what());
        return recorded ? recorded : std::make_shared<const ShaderRecompiler::RecompileResult>(std::move(patched));
    }
}

std::size_t GraphicsPipelineStageInputBytes(const ShaderRecompiler::RecompileResult& result) {
    if (!pipelineInputsConfigured()) return 0;
    auto& registered = registeredInputs();
    std::lock_guard lock(registered.mutex);
    const auto found = registered.entries.find(&result);
    return found == registered.entries.end() || found->second.object.expired() ? 0u : found->second.bytes;
}

void RecordGraphicsPipelineInputs(const Context& context, const State& state, const VertexInputLayout& vertexInput,
                                  const PipelineSetLayouts& layouts, std::span<const CompiledShader> shaders,
                                  VkImageLayout attachmentLayout, const std::shared_ptr<Pipeline>& pipeline) {
    if (!PipelineInputsEnabled() || PipelineJournalReplaying() || state.tessellationCapture != nullptr) return;
    std::shared_ptr<GraphicsWrite> write;
    try {
        if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program == nullptr; })) return;
        auto recipe = MakeGraphicsPipelineRecipe(state, vertexInput, layouts, shaders, attachmentLayout);
        PipelineInputGraphics input;
        std::vector<InputRequest> requests;
        input.recipeFormat = PipelineInputsRecipeVersion;
        input.recipe = EncodeGraphicsPipelineRecipe(recipe);
        std::shared_ptr<std::atomic<std::uint64_t>> pending;
        {
            auto& registered = registeredInputs();
            std::lock_guard lock(registered.mutex);
            const auto now = std::chrono::steady_clock::now();
            const bool checkStore = now >= registered.nextStoreCheck && registered.localWrites == 0;
            if (checkStore) {
                const auto stamp = inputStoreStamp(PipelineInputsPath());
                const bool changed = registered.observedStore != stamp;
                if (changed) {
                    ++registered.storeGeneration;
                    registered.observedStore = stamp;
                }
                std::erase_if(registered.graphics, [](const auto& entry) { return entry.first.expired(); });
                if (changed) {
                    for (auto& [owner, inputs] : registered.graphics) {
                        std::erase_if(inputs.publications, [&](const auto& entry) {
                            const auto generation = entry.second->load(std::memory_order_acquire);
                            return generation != GraphicsWritePending && generation != registered.storeGeneration;
                        });
                    }
                }
                ++registered.storeChecks;
                registered.nextStoreCheck = now + std::chrono::milliseconds(250);
            }
            GraphicsInputKey key;
            std::array<InputRequest, std::tuple_size_v<GraphicsInputRequests>> captured;
            std::array<PipelineInputSubstitution, std::tuple_size_v<GraphicsInputRequests>> substitutions{};
            key.recipe = ShaderRecompiler::HashBytes(input.recipe);
            if (shaders.size() > key.requests.size() || state.blends.size() > key.writeMasks.size() ||
                state.colors.size() > key.colorExports.size()) {
                lostDraws.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            for (std::size_t index = 0; index < state.blends.size(); ++index) key.writeMasks[index] = state.blends[index].colorWriteMask;
            for (std::size_t index = 0; index < state.colors.size(); ++index) {
                const auto& color = state.colors[index];
                key.colorExports[index] = {color.exportIndex, color.partialWriteMask, color.mergeBlend};
            }
            for (std::size_t index = 0; index < shaders.size(); ++index) {
                const auto* program = shaders[index].program;
                if (!program) {
                    lostDraws.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                const auto found = registered.entries.find(program);
                if (found == registered.entries.end() || found->second.object.expired()) continue;
                captured[index] = found->second.request.lock();
                if (const auto& request = captured[index]) {
                    key.requests[index].emplace(request->id, request->stage, request->sourceVersion, request->output);
                    substitutions[index] = found->second.substitution;
                    key.copied[index] = substitutions[index] != PipelineInputSubstitution::None;
                }
            }
            auto& recorded = registered.graphics[pipeline];
            const auto current = [&](const auto& publication) {
                const auto generation = publication->load(std::memory_order_acquire);
                return generation == GraphicsWritePending || generation == registered.storeGeneration;
            };
            if (recorded.checkedStore != registered.storeChecks) {
                std::erase_if(recorded.publications, [&](const auto& entry) { return !current(entry.second); });
                recorded.checkedStore = registered.storeChecks;
            }
            if (const auto found = recorded.publications.find(key); found != recorded.publications.end() && current(found->second)) return;
            write = std::make_shared<GraphicsWrite>();
            input.stages.reserve(shaders.size());
            requests.reserve(shaders.size());
            for (std::size_t index = 0; index < shaders.size(); ++index) {
                const auto& shader = shaders[index];
                const auto& request = captured[index];
                PipelineInputStage stage;
                stage.stage = shader.stage;
                stage.output = shader.program->Identity();
                stage.pushConstantOffset = shader.pushConstantOffset;
                if (GeneratedPipelineStage(state, shaders, shader.stage) || !request) stage.generator = generatorOf(state, shaders, shader, static_cast<bool>(request));
                if (stage.Generated()) stage.parameters = generatorParameters(context, state);
                else if (request) {
                    stage.request = request->id;
                    stage.substitution = substitutions[index];
                    requests.push_back(std::move(captured[index]));
                } else return;
                for (const auto& constant : shader.program->specialization) stage.specialization.emplace_back(constant.id, constant.value);
                input.stages.push_back(std::move(stage));
            }
            const auto publication = std::make_shared<std::atomic<std::uint64_t>>(GraphicsWritePending);
            pending = std::shared_ptr<std::atomic<std::uint64_t>>(publication.get(), [publication](auto*) {
                auto expected = GraphicsWritePending;
                publication->compare_exchange_strong(expected, GraphicsWriteFailed, std::memory_order_release, std::memory_order_relaxed);
            });
            recorded.publications.insert_or_assign(key, publication);
        }
        for (auto& stage : recipe.stages) stage.identity = {};
        input.id = GraphicsPipelineInputId(input.stages, EncodeGraphicsPipelineRecipe(recipe));
        auto bytes = input.recipe.size() + input.stages.size() * sizeof(PipelineInputStage) + sizeof(PipelineInputGraphics);
        for (const auto& request : requests) bytes += requestBytes(*request);
        for (const auto& stage : input.stages) bytes += stage.parameters.size() * sizeof(std::uint32_t) + stage.specialization.size() * sizeof(PipelineInputSpecialization::value_type);
        if (!RunOnPipelineJournalWriter([input = std::move(input), requests = std::move(requests), pending = std::move(pending), write](const SetPipelineInputGeneration& setTarget) {
            const auto result = writeInputs(requests, nullptr, &input, setTarget);
            write->recorded = result.refusal == nullptr;
            pending->store(result.generation, std::memory_order_release);
            if (result.refusal) throw std::runtime_error(result.refusal);
        }, bytes)) reportFailure("the pipeline input writer was unavailable or its queue was full");
    } catch (const std::exception& error) {
        if (!write) lostDraws.fetch_add(1, std::memory_order_relaxed);
        reportFailure(error.what());
    }
}

std::uint64_t PipelineInputLostDraws() {
    return lostDraws.load(std::memory_order_relaxed);
}

std::size_t PipelineInputDrawRecordsForTest() {
    auto& registered = registeredInputs();
    std::lock_guard lock(registered.mutex);
    std::size_t records = 0;
    for (const auto& [owner, inputs] : registered.graphics) records += inputs.publications.size();
    return records;
}

void FlushPipelineInputs() {
    FlushPipelineJournal();
}

}
