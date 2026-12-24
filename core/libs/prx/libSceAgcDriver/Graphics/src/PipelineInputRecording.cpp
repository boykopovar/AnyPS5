#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "PipelineSpecialization.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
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
            if (name == ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFieldsSwitch) {
                value = ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFieldsValue(value);
            }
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

struct RegisteredInput {
    std::weak_ptr<const ShaderRecompiler::RecompileResult> object;
    PipelineInputId request;
    std::shared_ptr<std::atomic<std::uint64_t>> publication;
};

struct InputStoreStamp {
    std::optional<std::filesystem::file_time_type> modified;
    std::uint64_t size = 0;

    bool operator==(const InputStoreStamp&) const = default;
};

constexpr std::uint64_t GraphicsWritePending = 0;
constexpr std::uint64_t GraphicsWriteFailed = 1;

std::shared_ptr<std::atomic<std::uint64_t>> pendingInputWrite(const std::shared_ptr<std::atomic<std::uint64_t>>& publication) {
    return std::shared_ptr<std::atomic<std::uint64_t>>(publication.get(), [publication](auto*) {
        auto expected = GraphicsWritePending;
        publication->compare_exchange_strong(expected, GraphicsWriteFailed, std::memory_order_release, std::memory_order_relaxed);
    });
}

using GraphicsInputRequests = std::array<std::optional<PipelineInputId>, static_cast<std::size_t>(ShaderRecompiler::ShaderStage::Mesh) + 1u>;
struct GraphicsInputKey {
    GraphicsInputRequests requests;
    std::array<VkColorComponentFlags, 8> writeMasks{};
    std::array<std::array<std::uint32_t, 3>, 8> colorExports{};
    std::uint64_t recipe = 0;

    auto operator<=>(const GraphicsInputKey&) const = default;
};

using RecordedGraphicsInputs = std::map<GraphicsInputKey, std::shared_ptr<std::atomic<std::uint64_t>>>;

struct StageInputs {
    std::mutex mutex;
    std::unordered_map<const ShaderRecompiler::RecompileResult*, RegisteredInput> entries;
    std::size_t pruneAt = 4096;
    std::map<std::weak_ptr<Pipeline>, RecordedGraphicsInputs, std::owner_less<>> graphics;
    std::chrono::steady_clock::time_point nextStoreCheck;
    InputStoreStamp observedStore;
    std::uint64_t storeGeneration = GraphicsWriteFailed + 1;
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

std::uint64_t writeInputs(const PipelineInputRequest* request, const PipelineInputCompute* compute, const PipelineInputGraphics* graphics) {
    using RequestKey = std::tuple<PipelineInputId, ShaderRecompiler::ShaderStage, std::uint64_t>;
    using ComputeKey = std::tuple<PipelineInputId, ShaderRecompiler::PipelineIdentity, bool>;
    struct Index {
        std::set<RequestKey> requests;
        std::set<ComputeKey> compute;
        std::set<PipelineInputId> graphics;
        std::optional<std::filesystem::file_time_type> stamp;
        std::uint64_t size = 0;
        std::uint64_t validBytes = 0;
        std::uint32_t format = PipelineInputsFormat;
        const char* rejected = nullptr;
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
    const CacheFileLock storeLock(PipelineInputsLockPath(path));
    if (!storeLock.Held()) throw std::runtime_error("could not lock the pipeline input store");
    const auto disk = inputStoreStamp(path);
    const auto size = disk.size;
    const auto stamp = disk.modified;
    if (index.rejected && index.size == size && index.stamp == stamp) throw std::runtime_error(index.rejected);
    if (index.size != size || index.stamp != stamp) {
        observeInputStore(path, disk, true);
        Index current;
        const auto previous = ReadPipelineInputs(path, [&](const PipelineInputRequest& entry) {
            current.requests.emplace(entry.id, entry.stage, entry.sourceVersion);
        }, [&](const PipelineInputGraphics& entry) { current.graphics.insert(entry.id); });
        const auto reject = [&](const char* reason) {
            index = Index{};
            index.size = size;
            index.stamp = stamp;
            index.rejected = reason;
            throw std::runtime_error(reason);
        };
        if (previous.present && !previous.headerValid && !previous.repairableHeader) {
            reject("could not read a compatible pipeline input store");
        }
        if (previous.recordErrors) reject("the pipeline input store contains incompatible or malformed records");
        for (const auto& entry : previous.compute) current.compute.emplace(entry.id, entry.output, entry.pushConstants);
        current.size = size;
        current.validBytes = previous.validBytes;
        if (previous.headerValid) current.format = previous.format;
        current.stamp = stamp;
        index = std::move(current);
    }

    const auto requestKey = request ? RequestKey{request->id, request->stage, request->sourceVersion} : RequestKey{};
    const auto computeKey = compute ? ComputeKey{compute->id, compute->output, compute->pushConstants} : ComputeKey{};
    const bool addRequest = request && !index.requests.contains(requestKey);
    const bool addCompute = compute && !index.compute.contains(computeKey);
    const bool addGraphics = graphics && !index.graphics.contains(graphics->id);
    if (!addRequest && !addCompute && !addGraphics) {
        if (index.size != index.validBytes) {
            std::filesystem::resize_file(path, index.validBytes);
            const auto written = writtenStamp(path);
            index.size = index.validBytes;
            index.stamp = written;
        }
        return observeInputStore(path, {index.stamp, index.size}, false);
    }
    if (addGraphics && std::ranges::any_of(graphics->stages, [&](const PipelineInputStage& stage) {
        return !stage.Generated() && !index.requests.contains({stage.request, stage.stage, ShaderRecompiler::ShaderDiskCache::SourceVersion()});
    })) {
        reportFailure("a graphics recipe refers to a stage input the writer did not store");
        return GraphicsWriteFailed;
    }
    if (index.format != PipelineInputsFormat) {
        if (index.size != index.validBytes) std::filesystem::resize_file(path, index.validBytes);
        UpgradeLockedPipelineInputs(path);
        const auto written = writtenStamp(path);
        index.validBytes = index.size = std::filesystem::file_size(path);
        index.stamp = written;
        index.format = PipelineInputsFormat;
    }
    const auto header = index.validBytes == 0 ? EncodePipelineInputsHeader() : std::vector<std::byte>{};
    const auto requestBytes = addRequest ? EncodePipelineInputRequest(*request) : std::vector<std::byte>{};
    const auto computeBytes = addCompute ? EncodePipelineInputCompute(*compute) : std::vector<std::byte>{};
    const auto graphicsBytes = addGraphics ? EncodePipelineInputGraphics(*graphics) : std::vector<std::byte>{};
    const auto bytesToWrite = header.size() + requestBytes.size() + computeBytes.size() + graphicsBytes.size();
    if (index.validBytes > maxBytes || bytesToWrite > maxBytes - index.validBytes) {
        reportFailure("the pipeline input store reached its size limit");
        return GraphicsWriteFailed;
    }
    if (index.size != index.validBytes) std::filesystem::resize_file(path, index.validBytes);

    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) throw std::runtime_error("could not open the pipeline input store");
    for (const auto* bytes : {&header, &requestBytes, &computeBytes, &graphicsBytes}) {
        if (!bytes->empty()) out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
    }
    out.close();
    if (!out) throw std::runtime_error("could not append to the pipeline input store");
    const auto written = writtenStamp(path);
    index.validBytes += bytesToWrite;
    index.size = index.validBytes;
    index.stamp = written;
    if (addRequest) index.requests.insert(requestKey);
    if (addCompute) index.compute.insert(computeKey);
    if (addGraphics) index.graphics.insert(graphics->id);
    return observeInputStore(path, {index.stamp, index.size}, false);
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

}

bool PipelineInputsEnabled() {
    static const bool configured = [] {
        const char* enabled = std::getenv("APS5_PIPELINE_INPUTS");
        return enabled != nullptr && *enabled != '\0' && std::strcmp(enabled, "0") != 0;
    }();
    return configured && PipelineJournalEnabled();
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
        const auto bytes = input.request.size() + input.imageViews.size() * sizeof(PipelineInputImageView) + sizeof(PipelineInputRequest);
        if (RunOnPipelineJournalWriter([input = std::move(input), compute] { writeInputs(&input, &compute, nullptr); }, bytes)) return true;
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
        const auto found = registered.entries.find(result.get());
        const bool present = found != registered.entries.end() && !found->second.object.expired();
        const bool same = present && found->second.request == input.id;
        if (same) {
            const auto generation = found->second.publication->load(std::memory_order_acquire);
            if (generation == GraphicsWritePending || generation == registered.storeGeneration) return result;
        }
        const auto recorded = present && !same ? std::make_shared<const ShaderRecompiler::RecompileResult>(*result) : result;
        const auto id = input.id;
        const auto bytes = input.request.size() + input.imageViews.size() * sizeof(PipelineInputImageView) + sizeof(PipelineInputRequest);
        const auto publication = std::make_shared<std::atomic<std::uint64_t>>(GraphicsWritePending);
        if (!RunOnPipelineJournalWriter([input = std::move(input), pending = pendingInputWrite(publication)] {
            pending->store(writeInputs(&input, nullptr, nullptr), std::memory_order_release);
        }, bytes)) reportFailure("the pipeline input writer was unavailable or its queue was full");
        if (registered.entries.size() >= registered.pruneAt) {
            std::erase_if(registered.entries, [](const auto& entry) { return entry.second.object.expired(); });
            registered.pruneAt = std::max<std::size_t>(4096u, registered.entries.size() * 2u);
        }
        registered.entries.insert_or_assign(recorded.get(), RegisteredInput{recorded, id, publication});
        return recorded;
    } catch (const std::exception& error) {
        reportFailure(error.what());
        return result;
    }
}

void RecordGraphicsPipelineInputs(const Context& context, const State& state, const VertexInputLayout& vertexInput,
                                  const PipelineSetLayouts& layouts, std::span<const CompiledShader> shaders,
                                  VkImageLayout attachmentLayout, const std::shared_ptr<Pipeline>& pipeline) {
    if (!PipelineInputsEnabled() || PipelineJournalReplaying() || state.tessellationCapture != nullptr) return;
    try {
        if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program == nullptr; })) return;
        auto recipe = MakeGraphicsPipelineRecipe(state, vertexInput, layouts, shaders, attachmentLayout);
        PipelineInputGraphics input;
        input.recipeFormat = PipelineInputsRecipeVersion;
        input.recipe = EncodeGraphicsPipelineRecipe(recipe);
        std::shared_ptr<std::atomic<std::uint64_t>> pending;
        {
            auto& registered = registeredInputs();
            std::lock_guard lock(registered.mutex);
            const auto now = std::chrono::steady_clock::now();
            const bool checkStore = now >= registered.nextStoreCheck;
            if (checkStore) {
                const auto stamp = inputStoreStamp(PipelineInputsPath());
                if (registered.observedStore != stamp) {
                    ++registered.storeGeneration;
                    registered.observedStore = stamp;
                }
                std::erase_if(registered.graphics, [](const auto& entry) { return entry.first.expired(); });
                registered.nextStoreCheck = now + std::chrono::milliseconds(250);
            }
            GraphicsInputKey key;
            key.recipe = ShaderRecompiler::HashBytes(input.recipe);
            if (shaders.size() > key.requests.size() || state.blends.size() > key.writeMasks.size() ||
                state.colors.size() > key.colorExports.size()) return;
            for (std::size_t index = 0; index < state.blends.size(); ++index) key.writeMasks[index] = state.blends[index].colorWriteMask;
            for (std::size_t index = 0; index < state.colors.size(); ++index) {
                const auto& color = state.colors[index];
                key.colorExports[index] = {color.exportIndex, color.partialWriteMask, color.mergeBlend};
            }
            for (std::size_t index = 0; index < shaders.size(); ++index) {
                const auto* program = shaders[index].program;
                if (!program) return;
                const auto found = registered.entries.find(program);
                if (found != registered.entries.end() && !found->second.object.expired()) key.requests[index] = found->second.request;
            }
            auto& recorded = registered.graphics[pipeline];
            const auto current = [&](const auto& publication) {
                const auto generation = publication->load(std::memory_order_acquire);
                return generation == GraphicsWritePending || generation == registered.storeGeneration;
            };
            if (checkStore) std::erase_if(recorded, [&](const auto& entry) { return !current(entry.second); });
            if (const auto found = recorded.find(key); found != recorded.end() && current(found->second)) return;
            input.stages.reserve(shaders.size());
            for (std::size_t index = 0; index < shaders.size(); ++index) {
                const auto& shader = shaders[index];
                const auto& request = key.requests[index];
                PipelineInputStage stage;
                stage.stage = shader.stage;
                stage.output = shader.program->Identity();
                stage.pushConstantOffset = shader.pushConstantOffset;
                if (GeneratedPipelineStage(state, shaders, shader.stage) || !request) stage.generator = generatorOf(state, shaders, shader, request.has_value());
                if (stage.Generated()) stage.parameters = generatorParameters(context, state);
                else if (request) stage.request = *request;
                else return;
                for (const auto& constant : shader.program->specialization) stage.specialization.emplace_back(constant.id, constant.value);
                input.stages.push_back(std::move(stage));
            }
            const auto publication = std::make_shared<std::atomic<std::uint64_t>>(GraphicsWritePending);
            pending = pendingInputWrite(publication);
            recorded.insert_or_assign(key, publication);
        }
        for (auto& stage : recipe.stages) stage.identity = {};
        input.id = GraphicsPipelineInputId(input.stages, EncodeGraphicsPipelineRecipe(recipe));
        const auto bytes = input.recipe.size() + input.stages.size() * sizeof(PipelineInputStage) + sizeof(PipelineInputGraphics);
        if (!RunOnPipelineJournalWriter([input = std::move(input), pending = std::move(pending)] {
            pending->store(writeInputs(nullptr, nullptr, &input), std::memory_order_release);
        }, bytes)) reportFailure("the pipeline input writer was unavailable or its queue was full");
    } catch (const std::exception& error) {
        reportFailure(error.what());
    }
}

void FlushPipelineInputs() {
    FlushPipelineJournal();
}

}
