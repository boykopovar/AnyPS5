#include "PipelineRetranslate.hpp"
#include "PipelineInputsCheck.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <exception>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <thread>
#include <tuple>

namespace AgcDriver::Tools {

namespace {

using Graphics::PipelineInputId;
using Graphics::PipelineInputRequest;
using ShaderRecompiler::PipelineIdentity;
using ShaderRecompiler::ShaderStage;
using ComputeKey = std::pair<PipelineIdentity, bool>;
using RecordedRequestKey = std::tuple<PipelineInputId, ShaderStage, PipelineIdentity>;
using BuildOutcome = VulkanDevice::RetranslatedBuild::Outcome;

template<typename Work>
void RunParallel(std::size_t count, unsigned workers, const Work& work) {
    if (count == 0) return;
    std::atomic<std::size_t> next{0};
    std::mutex failureMutex;
    std::exception_ptr failure;
    const auto run = [&] {
        while (true) {
            const auto index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= count) return;
            try {
                work(index);
            } catch (...) {
                std::lock_guard lock(failureMutex);
                if (!failure) failure = std::current_exception();
                next.store(count, std::memory_order_relaxed);
                return;
            }
        }
    };
    std::vector<std::jthread> pool;
    const auto threads = std::min<std::size_t>(std::max(1u, workers), count);
    for (std::size_t index = 1; index < threads; ++index) pool.emplace_back(run);
    run();
    for (auto& thread : pool) thread.join();
    if (failure) std::rethrow_exception(failure);
}

struct TranslatedRequest {
    const PipelineInputRequest* input = nullptr;
    std::uint64_t codeAddress = 0;
    bool gcnGuestShaders = false;
    bool split = false;
    bool planned = false;
    bool translated = false;
    bool cancelled = false;
    std::optional<ShaderRecompiler::RecompileResult> shader;
    std::string refusal;
};

PipelineInputRequest LoadRequest(const std::filesystem::path& path, const PipelineInputRequest& metadata) {
    auto request = metadata;
    request.request = Graphics::ReadPipelineInputRequestBody(path, metadata);
    return request;
}

struct BuildJob {
    const ShaderRecompiler::RecompileResult* shader = nullptr;
    VulkanDevice::RetranslatedBuild result{BuildOutcome::Cancelled, {}};
};

struct Recipe {
    const Graphics::PipelineInputCompute* input;
    const TranslatedRequest* translation;
    ComputeKey key{};
};

using Graphics::PipelineInputGenerator;
using Graphics::PipelineInputGeneratorParameter;

struct GraphicsBuild {
    const Graphics::PipelineInputGraphics* input = nullptr;
    VulkanDevice::RetranslatedBuild result{BuildOutcome::Cancelled, {}};
};

std::uint32_t parameter(const AgcDriver::Graphics::PipelineInputStage& stage, PipelineInputGeneratorParameter which) {
    const auto index = static_cast<std::size_t>(which);
    return index < stage.parameters.size() ? stage.parameters[index] : 0u;
}

ShaderRecompiler::RecompileResult RegenerateStage(const AgcDriver::Graphics::PipelineInputStage& stage, const AgcDriver::Graphics::GraphicsPipelineRecipe& recipe, const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult* fragment, const ShaderRecompiler::SpirvTarget& target) {
    using Stage = ShaderRecompiler::ShaderStage;
    const auto decodedFragment = [&]() -> const ShaderRecompiler::RecompileResult& {
        if (fragment == nullptr) throw std::runtime_error("the generated stage needs its fragment input request");
        return *fragment;
    };
    std::optional<ShaderRecompiler::GeometryStageLimits> limits;
    if (parameter(stage, PipelineInputGeneratorParameter::GeometryLimits) != 0u) {
        limits = ShaderRecompiler::GeometryStageLimits{parameter(stage, PipelineInputGeneratorParameter::MaxGeometryInputComponents), parameter(stage, PipelineInputGeneratorParameter::MaxGeometryOutputComponents), parameter(stage, PipelineInputGeneratorParameter::MaxGeometryOutputVertices),
                                                       parameter(stage, PipelineInputGeneratorParameter::MaxGeometryTotalOutputComponents), parameter(stage, PipelineInputGeneratorParameter::MaxFragmentInputComponents)};
    }
    const bool last = parameter(stage, PipelineInputGeneratorParameter::ProvokingVertexLast) != 0u;
    ShaderRecompiler::RecompileResult result;
    switch (stage.generator) {
        case PipelineInputGenerator::RectList: {
            auto shaders = ShaderRecompiler::BuildRectListShaders(vertex, decodedFragment(), target);
            result = stage.stage == Stage::TessellationControl ? std::move(last ? shaders.lastVertexControl : shaders.control) : std::move(shaders.evaluation);
            break;
        }
        case PipelineInputGenerator::BarycentricGeometry:
            result = ShaderRecompiler::BuildBarycentricGeometryShader(vertex, decodedFragment(), target, limits);
            break;
        case PipelineInputGenerator::BarycentricTessellation: {
            auto shaders = ShaderRecompiler::BuildBarycentricTessellationShaders(vertex, decodedFragment(), target, parameter(stage, PipelineInputGeneratorParameter::MaxFragmentInputComponents), last ? 2u : 0u);
            result = stage.stage == Stage::TessellationControl ? std::move(shaders.control) : std::move(shaders.evaluation);
            break;
        }
        case PipelineInputGenerator::TessellationCaptureGeometry:
            if (!recipe.state.stages.tessellationGeometry) throw std::runtime_error("the recipe has no tessellation geometry configuration");
            result = ShaderRecompiler::BuildTessellationCaptureGeometryShader(*recipe.state.stages.tessellationGeometry, target, limits);
            break;
        case PipelineInputGenerator::StereoGeometry:
            result = ShaderRecompiler::BuildStereoGeometryShader(vertex, parameter(stage, PipelineInputGeneratorParameter::StereoViewport), target, limits);
            break;
        case PipelineInputGenerator::Guest:
            throw std::runtime_error("a guest stage is not generated");
    }
    for (const auto& [id, value] : stage.specialization) {
        const auto found = std::ranges::find(result.specialization, id, &ShaderRecompiler::PipelineSpecializationConstant::id);
        if (found == result.specialization.end()) throw std::runtime_error("the regenerated stage lacks specialization constant " + std::to_string(id));
        found->value = value;
    }
    return result;
}

VulkanDevice::RetranslatedBuild BuildRecordedGraphics(const Graphics::PipelineInputGraphics& input,
                                                       const std::map<RecordedRequestKey, TranslatedRequest>& translations,
                                                       const std::filesystem::path& sourcePath, VulkanDevice& device) {
    Graphics::GraphicsPipelineRecipe recipe;
    if (input.recipeFormat != Graphics::PipelineInputsRecipeVersion ||
        !Graphics::DecodeGraphicsPipelineRecipe(input.recipe, recipe) ||
        recipe.stages.size() != input.stages.size()) return {BuildOutcome::Refused, "the recorded graphics recipe is invalid"};
    std::vector<Graphics::CompiledShader> stages(input.stages.size());
    std::vector<ShaderRecompiler::RecompileResult> generated;
    generated.reserve(stages.size());
    const TranslatedRequest* vertex = nullptr;
    const TranslatedRequest* fragment = nullptr;
    for (std::size_t index = 0; index < input.stages.size(); ++index) {
        const auto& inputStage = input.stages[index];
        const auto& stage = recipe.stages[index];
        const bool generatedBarycentric = inputStage.generator == PipelineInputGenerator::BarycentricTessellation &&
            !recipe.state.rectList && !recipe.state.stages.tessellation &&
            (stage.stage == ShaderStage::TessellationControl || stage.stage == ShaderStage::TessellationEvaluation);
        if (inputStage.stage != stage.stage || inputStage.output != stage.identity ||
            inputStage.pushConstantOffset != stage.pushConstantOffset ||
            inputStage.Generated() != (stage.generated || generatedBarycentric)) {
            return {BuildOutcome::Refused, "the recorded stage does not match the graphics recipe"};
        }
        stages[index] = {stage.stage, nullptr, stage.pushConstantOffset};
        if (inputStage.Generated()) continue;
        const auto found = translations.find({inputStage.request, inputStage.stage, inputStage.output});
        if (found == translations.end()) return {BuildOutcome::Refused, "a graphics stage request is missing"};
        const auto& translation = found->second;
        if (translation.cancelled) return {BuildOutcome::Cancelled, {}};
        if (!translation.shader) return {BuildOutcome::Refused, translation.refusal};
        stages[index].program = &*translation.shader;
        if (!vertex && stage.stage == ShaderStage::Vertex) vertex = &translation;
        if (stage.stage == ShaderStage::Fragment) fragment = &translation;
    }
    std::optional<DecodedPipelineInput> decodedVertex;
    for (std::size_t index = 0; index < input.stages.size(); ++index) {
        if (!input.stages[index].Generated()) continue;
        const auto generator = input.stages[index].generator;
        const bool needsFragment = generator != PipelineInputGenerator::TessellationCaptureGeometry && generator != PipelineInputGenerator::StereoGeometry;
        if (generator == PipelineInputGenerator::StereoGeometry) recipe.state.stereoViewport = parameter(input.stages[index], PipelineInputGeneratorParameter::StereoViewport);
        if (!vertex || (needsFragment && !fragment)) {
            return {BuildOutcome::Refused, needsFragment ? "a generated stage needs its vertex and fragment input requests" : "a generated stage needs its vertex input request"};
        }
        if (!decodedVertex) decodedVertex = DecodePipelineInput(LoadRequest(sourcePath, *vertex->input));
        generated.push_back(RegenerateStage(input.stages[index], recipe, *vertex->shader, fragment != nullptr ? &*fragment->shader : nullptr,
                                            decodedVertex->decoded.request.target));
        stages[index].program = &generated.back();
    }
    return device.BuildRetranslatedGraphics(recipe.state, stages, recipe.attachmentLayout);
}

bool StoreComplete(const Graphics::PipelineInputsContents& store) {
    return store.headerValid && store.validBytes == store.bytes && std::ranges::all_of(store.skipped, [&](const auto& entry) {
        return entry.first == "duplicate: record held twice" || Graphics::SkipsOnlyPortableInputs(store, entry.first);
    });
}

bool TargetStoreRecoverable(const Graphics::PipelineInputsContents& store) {
    if (!store.present) return store.skipped.empty();
    if (store.recordErrors || (!store.headerValid && !store.repairableHeader)) return false;
    return std::ranges::all_of(store.skipped, [&](const auto& entry) {
        return entry.first == "duplicate: record held twice" || Graphics::SkipsOnlyPortableInputs(store, entry.first) ||
               (store.headerValid && entry.first == "unreadable: torn tail") ||
               (store.repairableHeader && entry.first == "unreadable: file header missing");
    });
}

struct RestoreMode {
    const bool gcn = ShaderRecompiler::GcnGuestShaders();
    ~RestoreMode() { ShaderRecompiler::SetGcnGuestShaders(gcn); }
};

void PlanRestore(std::map<RecordedRequestKey, TranslatedRequest>& translations, const std::filesystem::path& sourcePath,
                 const std::function<bool()>& cancelled) {
    using PreparedKey = std::pair<std::uint64_t, std::vector<std::uint64_t>>;
    std::map<PreparedKey, std::vector<TranslatedRequest*>> byCode;
    const RestoreMode restoreMode;

    for (auto& [id, translation] : translations) {
        if (cancelled()) {
            translation.cancelled = true;
            continue;
        }
        try {
            if (!std::ranges::is_permutation(translation.input->switches, Graphics::CurrentPipelineInputSwitches())) {
                throw std::invalid_argument("the recorded translation switches differ from the current switches");
            }
            const auto decoded = DecodePipelineInput(LoadRequest(sourcePath, *translation.input));
            const auto& request = decoded.decoded.request;
            translation.codeAddress = request.shader.codeAddress;
            translation.gcnGuestShaders = decoded.gcnGuestShaders;
            translation.split = !request.context.splitState.empty();
            ShaderRecompiler::SetGcnGuestShaders(decoded.gcnGuestShaders);
            PreparedKey key;
            key.first = ShaderRecompiler::HashBytes(std::as_bytes(request.shader.code));
            ShaderRecompiler::BuildPreparedShaderKey(request, key.second);
            byCode[std::move(key)].push_back(&translation);
        } catch (const std::exception& error) {
            translation.refusal = error.what();
        }
    }

    for (const auto& [key, entries] : byCode) {
        if (entries.empty()) continue;
        const auto gcn = entries.front()->gcnGuestShaders;
        const auto address = entries.front()->codeAddress;
        const bool mixedModes = std::ranges::any_of(entries, [&](const auto* entry) { return entry->gcnGuestShaders != gcn; });
        const bool split = std::ranges::any_of(entries, [](const auto* entry) { return entry->split; });
        const bool mixedAddresses = split && std::ranges::any_of(entries, [&](const auto* entry) { return entry->codeAddress != address; });
        for (auto* entry : entries) {
            if (mixedModes) entry->refusal = "the same prepared shader was recorded in both guest instruction modes";
            else if (mixedAddresses) entry->refusal = "the split shader's preparation depends on its recorded address";
            else entry->planned = true;
        }
    }
}

void TranslateBatch(std::span<TranslatedRequest* const> batch, const std::filesystem::path& sourcePath, unsigned workers,
                    const std::function<bool()>& cancelled) {
    std::array<std::vector<TranslatedRequest*>, 2> byMode;
    for (auto* translation : batch) {
        if (translation->planned && !translation->translated) byMode[translation->gcnGuestShaders].push_back(translation);
    }
    const RestoreMode restoreMode;
    for (std::size_t mode = 0; mode < byMode.size(); ++mode) {
        ShaderRecompiler::SetGcnGuestShaders(mode != 0);
        const auto& group = byMode[mode];
        RunParallel(group.size(), workers, [&](std::size_t index) {
            auto& translation = *group[index];
            translation.translated = true;
            if (cancelled()) {
                translation.cancelled = true;
                return;
            }
            try {
                const auto decoded = DecodePipelineInput(LoadRequest(sourcePath, *translation.input));
                translation.shader = RetranslatePrepared(decoded.decoded.request, translation.input->imageViews);
            } catch (const std::exception& error) {
                translation.refusal = error.what();
            }
        });
    }
}

struct CarryState {
    std::set<RecordedRequestKey> storedRequests;
    std::set<std::pair<PipelineInputId, ComputeKey>> storedRecipes;
    std::set<std::pair<PipelineInputId, std::vector<std::byte>>> storedGraphics;
    std::set<PipelineInputId> storedLosses;
    bool present = false;
    std::uint64_t validBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t heldBytes = 0;
};

CarryState StartCarry(const Graphics::PipelineInputsContents& existing) {
    CarryState state;
    const auto sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
    for (const auto& record : existing.requests) {
        if (record.sourceVersion == sourceVersion) state.storedRequests.emplace(record.id, record.stage, record.output);
    }
    for (const auto& record : existing.compute) state.storedRecipes.emplace(record.id, ComputeKey{record.output, record.pushConstants});
    for (const auto& record : existing.graphics) state.storedGraphics.emplace(record.id, record.recipe);
    for (const auto& gap : existing.gaps) state.storedLosses.insert(gap.id);
    state.present = existing.present;
    state.validBytes = existing.validBytes;
    state.bytes = existing.bytes;
    state.heldBytes = existing.heldBytes;
    return state;
}

void CarryPipelineInputs(const std::filesystem::path& path, CarryState& state,
                         const std::filesystem::path& sourcePath, const std::vector<Recipe>& recipes,
                         const std::vector<GraphicsBuild>& graphics,
                         const std::map<RecordedRequestKey, TranslatedRequest>& translations,
                         std::span<const Graphics::PipelineInputGap> losses) {
    if (recipes.empty() && graphics.empty() && losses.empty()) return;
    const auto sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
    if (state.present && state.validBytes != state.bytes) std::filesystem::resize_file(path, state.validBytes);
    state.bytes = state.validBytes;
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) throw std::runtime_error("could not open the target pipeline input store");
    try {
        const auto limit = Graphics::PipelineInputsMaxBytes();
        const std::uint64_t holdLimit = Graphics::PipelineInputsReadHoldLimit();
        auto bytes = state.validBytes;
        auto held = state.heldBytes;
        const auto write = [&](const std::vector<std::byte>& record, std::size_t recordHeld) {
            if (bytes > limit || record.size() > limit - bytes) throw std::runtime_error("the target pipeline input store reached its size limit");
            if (held > holdLimit || recordHeld > holdLimit - held) throw std::runtime_error("the target pipeline input store reached the size a read holds in memory");
            out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(record.size()));
            if (!out) throw std::runtime_error("could not append to the target pipeline input store");
            bytes += record.size();
            held += recordHeld;
        };
        if (state.validBytes == 0) write(Graphics::EncodePipelineInputsHeader(Graphics::NewPipelineInputStoreGeneration()), 0u);
        for (const auto& gap : losses) {
            if (state.storedLosses.insert(gap.id).second) write(Graphics::EncodePipelineInputGap(gap), Graphics::PipelineInputMetadataHeldBytes(gap));
        }
        const auto writeRequest = [&](const PipelineInputRequest& source, PipelineIdentity identity) {
            if (!state.storedRequests.emplace(source.id, source.stage, identity).second) return;
            auto request = LoadRequest(sourcePath, source);
            request.output = identity;
            request.buildSourceVersion = ShaderRecompiler::ShaderDiskCache::Generated::SourceVersion;
            request.sourceVersion = sourceVersion;
            write(Graphics::EncodePipelineInputRequest(request), Graphics::PipelineInputMetadataHeldBytes(request));
        };
        for (const auto& recipe : recipes) {
            const auto& [identity, pushConstants] = recipe.key;
            writeRequest(*recipe.translation->input, identity);
            if (state.storedRecipes.emplace(recipe.input->id, recipe.key).second) {
                auto input = *recipe.input;
                input.output = identity;
                input.pushConstants = pushConstants;
                write(Graphics::EncodePipelineInputCompute(input), Graphics::PipelineInputMetadataHeldBytes(input));
            }
        }
        for (const auto& build : graphics) {
            auto input = *build.input;
            input.recipe = build.result.graphicsRecipe;
            Graphics::GraphicsPipelineRecipe recipe;
            if (!Graphics::DecodeGraphicsPipelineRecipe(input.recipe, recipe) || recipe.stages.size() != input.stages.size()) {
                throw std::runtime_error("a rebuilt graphics recipe did not retain all its stages");
            }
            for (std::size_t index = 0; index < input.stages.size(); ++index) {
                auto& stage = input.stages[index];
                if (!stage.Generated()) {
                    writeRequest(*translations.at({stage.request, stage.stage, stage.output}).input, recipe.stages[index].identity);
                }
                stage.output = recipe.stages[index].identity;
                recipe.stages[index].identity = {};
            }
            input.id = Graphics::GraphicsPipelineInputId(input.stages, Graphics::EncodeGraphicsPipelineRecipe(recipe));
            if (state.storedGraphics.emplace(input.id, input.recipe).second) write(Graphics::EncodePipelineInputGraphics(input), Graphics::PipelineInputMetadataHeldBytes(input));
        }
        out.close();
        if (!out) throw std::runtime_error("could not close the target pipeline input store after appending");
        state.present = true;
        state.validBytes = bytes;
        state.bytes = bytes;
        state.heldBytes = held;
    } catch (...) {
        if (out.is_open()) out.close();
        if (state.present) std::filesystem::resize_file(path, state.validBytes);
        else std::filesystem::remove(path);
        throw;
    }
}

}

RetranslateReport RetranslatePipelineInputs(const Graphics::PipelineInputsContents& source,
                                          const std::filesystem::path& sourcePath, VulkanDevice& device,
                                          unsigned workers, unsigned batch, const std::function<bool()>& cancelled) {
    if (!source.headerValid) throw std::runtime_error("the source pipeline input store is incompatible");
    const auto existingJournalPath = Graphics::PipelineJournalFile(Graphics::PipelineJournalDirectory());
    if (std::filesystem::exists(existingJournalPath)) {
        const auto existingJournal = Graphics::ReadJournalPipelineRecipes(existingJournalPath, Graphics::JournalTail::Cut);
        if (!existingJournal || existingJournal->device != device.JournalDeviceFingerprint() ||
            existingJournal->sourceVersion != ShaderRecompiler::ShaderDiskCache::SourceVersion()) {
            throw std::runtime_error("the target pipeline journal is unreadable or belongs to another build or device; move " +
                                     existingJournalPath.string() + " aside to retranslate into a new journal");
        }
    }
    if (!device.BindPipelineJournal()) throw std::runtime_error("the target pipeline journal could not be bound");
    const auto outputPath = Graphics::PipelineInputsPath();
    auto existing = Graphics::ReadPipelineInputs(outputPath, {}, {}, Graphics::PipelineInputReadMode::Metadata);
    if (!TargetStoreRecoverable(existing)) throw std::runtime_error("the target pipeline input store is incomplete or incompatible");
    if (existing.headerValid && existing.format != Graphics::PipelineInputsFormat) {
        if (existing.validBytes != existing.bytes) std::filesystem::resize_file(outputPath, existing.validBytes);
        Graphics::UpgradePipelineInputs(outputPath);
        existing = Graphics::ReadPipelineInputs(outputPath, {}, {}, Graphics::PipelineInputReadMode::Metadata);
    }

    std::map<RecordedRequestKey, std::size_t> uses;
    for (const auto& recipe : source.compute) ++uses[{recipe.request, ShaderStage::Compute, recipe.output}];
    for (const auto& recipe : source.graphics) {
        for (const auto& stage : recipe.stages) {
            if (!stage.Generated()) ++uses[{stage.request, stage.stage, stage.output}];
        }
    }
    std::map<RecordedRequestKey, TranslatedRequest> translations;
    for (const auto& input : source.requests) {
        const RecordedRequestKey key{input.id, input.stage, input.output};
        if (uses.contains(key)) translations.try_emplace(key, TranslatedRequest{&input});
    }
    PlanRestore(translations, sourcePath, cancelled);

    RetranslateReport report;
    std::set<PipelineInputId> priorIds;
    std::vector<Graphics::PipelineInputGap> losses;
    std::set<std::pair<Graphics::PipelineInputGapSubject, PipelineIdentity>> retried;
    const auto lose = [&](Graphics::PipelineInputGapSubject subject, PipelineIdentity output, std::string reason) {
        reason.resize(std::min(reason.size(), std::size_t{4000}));
        losses.push_back({Graphics::PipelineInputGapId(subject, output, reason), subject, output, std::move(reason)});
    };
    if (!StoreComplete(source)) {
        lose(Graphics::PipelineInputGapSubject::Store, {}, "the source store contains missing or unreadable records");
        priorIds.insert(losses.back().id);
    }
    auto carry = StartCarry(existing);
    std::map<ComputeKey, BuildJob> builds;
    std::size_t held = 0;
    const auto release = [&](const RecordedRequestKey& key) {
        const auto found = translations.find(key);
        if (found == translations.end() || --uses.at(key) != 0 || !found->second.shader) return;
        found->second.shader.reset();
        --held;
    };
    const auto computeCount = source.compute.size();
    const auto recipeCount = computeCount + source.graphics.size();
    const std::size_t step = std::max(1u, batch);
    for (std::size_t first = 0; first < recipeCount; first += step) {
        const auto last = std::min(recipeCount, first + step);
        ++report.batches;
        std::vector<TranslatedRequest*> pending;
        const auto want = [&](const RecordedRequestKey& key) {
            const auto found = translations.find(key);
            if (found != translations.end() && !found->second.translated && std::ranges::find(pending, &found->second) == pending.end()) pending.push_back(&found->second);
        };
        for (auto index = first; index < last; ++index) {
            if (index < computeCount) {
                const auto& recipe = source.compute[index];
                want({recipe.request, ShaderStage::Compute, recipe.output});
                continue;
            }
            for (const auto& stage : source.graphics[index - computeCount].stages) {
                if (!stage.Generated()) want({stage.request, stage.stage, stage.output});
            }
        }
        TranslateBatch(pending, sourcePath, workers, cancelled);
        held += static_cast<std::size_t>(std::ranges::count_if(pending, [](const auto* translation) { return translation->shader.has_value(); }));
        report.heldTranslations = std::max(report.heldTranslations, held);

        std::vector<Recipe> recipes;
        std::vector<std::pair<const ComputeKey, BuildJob>*> jobs;
        for (auto index = first; index < std::min(last, computeCount); ++index) {
            const auto& input = source.compute[index];
            const auto found = translations.find({input.request, ShaderStage::Compute, input.output});
            const auto* translated = found == translations.end() ? nullptr : &found->second;
            if (translated && translated->cancelled) continue;
            if (!translated || !translated->shader) {
                ++report.uncovered;
                const auto* reason = translated ? translated->refusal.c_str() : "its request is missing";
                lose(Graphics::PipelineInputGapSubject::Dispatch, input.output, reason);
                std::fprintf(stderr, "[pipeline-retranslate] compute input uncovered: %s\n", reason);
                continue;
            }
            const auto& shader = *translated->shader;
            const std::array<Graphics::CompiledShader, 1> stages{{{ShaderStage::Compute, &shader, 0}}};
            const ComputeKey key{Graphics::DescribedPipelineIdentity(shader), Graphics::PushConstantStages(stages) != 0};
            const auto [job, added] = builds.try_emplace(key, BuildJob{&shader});
            if (added) jobs.push_back(&*job);
            recipes.push_back({&input, translated, key});
        }
        std::ranges::sort(jobs, std::greater{}, [](const auto* job) { return job->second.shader->spirv.size(); });
        RunParallel(jobs.size(), workers, [&](std::size_t index) {
            auto& [key, job] = *jobs[index];
            if (cancelled()) return;
            if (const auto limit = DriverDetail::MaxComputeSpirvWords(); limit != 0 && job.shader->spirv.size() > limit) {
                job.result = {BuildOutcome::Refused, "the compute module is above APS5_MAX_COMPUTE_SPIRV_WORDS"};
                return;
            }
            try {
                job.result = device.BuildRetranslatedCompute(*job.shader, key.second);
            } catch (const std::exception& error) {
                job.result = {BuildOutcome::Refused, error.what()};
            }
        });
        for (auto* job : jobs) job->second.shader = nullptr;
        report.builds += jobs.size();
        const auto graphicsFirst = std::max(first, computeCount);
        std::vector<GraphicsBuild> graphics(last > graphicsFirst ? last - graphicsFirst : 0);
        RunParallel(graphics.size(), workers, [&](std::size_t index) {
            auto& build = graphics[index];
            build.input = &source.graphics[graphicsFirst - computeCount + index];
            if (cancelled()) return;
            try {
                build.result = BuildRecordedGraphics(*build.input, translations, sourcePath, device);
            } catch (const std::exception& error) {
                build.result = {BuildOutcome::Refused, error.what()};
            }
        });
        Graphics::FlushPipelineJournal();
        const auto journal = Graphics::ReadJournalPipelineRecipes(Graphics::PipelineJournalPath(), Graphics::JournalTail::Cut);
        const std::set<ComputeKey> published = journal ? std::set<ComputeKey>(journal->keys.begin(), journal->keys.end()) : std::set<ComputeKey>{};

        std::vector<Recipe> carried;
        for (const auto& recipe : recipes) {
            const auto& build = builds.at(recipe.key).result;
            if (build.outcome == BuildOutcome::MemoryRefused) report.memoryRefused = true;
            const bool transient = build.outcome == BuildOutcome::Cancelled || build.outcome == BuildOutcome::MemoryRefused;
            if (!transient) {
                retried.emplace(Graphics::PipelineInputGapSubject::Dispatch, recipe.input->output);
                retried.emplace(Graphics::PipelineInputGapSubject::Dispatch, recipe.key.first);
            }
            if (transient || build.outcome == BuildOutcome::Refused || !published.contains(recipe.key)) {
                ++report.uncovered;
                const auto* reason = build.outcome == BuildOutcome::Cancelled ? "build cancelled" :
                    !build.reason.empty() ? build.reason.c_str() : "the target journal did not retain the compute recipe";
                std::fprintf(stderr, "[pipeline-retranslate] compute input uncovered: %s\n", reason);
                if (!transient) lose(Graphics::PipelineInputGapSubject::Dispatch, recipe.key.first, reason);
                carried.push_back(recipe);
                continue;
            }
            if (build.outcome == BuildOutcome::Journaled) ++report.deferred;
            else ++report.verified;
            carried.push_back(recipe);
        }
        std::vector<GraphicsBuild> carriedGraphics;
        for (auto& build : graphics) {
            const auto& result = build.result;
            if (result.outcome == BuildOutcome::MemoryRefused) report.memoryRefused = true;
            const bool transient = result.outcome == BuildOutcome::Cancelled || result.outcome == BuildOutcome::MemoryRefused;
            if (!transient) {
                retried.emplace(Graphics::PipelineInputGapSubject::Graphics, Graphics::PipelineInputRecipeSubject(build.input->recipe));
                if (!result.graphicsRecipe.empty()) retried.emplace(Graphics::PipelineInputGapSubject::Graphics, Graphics::PipelineInputRecipeSubject(result.graphicsRecipe));
            }
            if (transient || result.outcome == BuildOutcome::Refused || !journal || !journal->graphics.contains(result.graphicsRecipe)) {
                ++report.graphicsUncovered;
                const auto* reason = result.outcome == BuildOutcome::Cancelled ? "build cancelled" :
                    !result.reason.empty() ? result.reason.c_str() : "the target journal did not retain the graphics recipe";
                std::fprintf(stderr, "[pipeline-retranslate] graphics input uncovered: %s\n", reason);
                const bool carry = !result.graphicsRecipe.empty();
                if (!transient) lose(Graphics::PipelineInputGapSubject::Graphics, Graphics::PipelineInputRecipeSubject(carry ? result.graphicsRecipe : build.input->recipe), reason);
                if (carry) carriedGraphics.push_back(std::move(build));
                continue;
            }
            if (result.outcome == BuildOutcome::Journaled) ++report.graphicsDeferred;
            else if (std::ranges::any_of(build.input->stages, &Graphics::PipelineInputStage::Substituted)) ++report.graphicsSubstituted;
            else ++report.graphicsVerified;
            carriedGraphics.push_back(std::move(build));
        }
        CarryPipelineInputs(outputPath, carry, sourcePath, carried, carriedGraphics, translations, losses);
        losses.clear();
        device.FinishRetranslatedBuilds();
        for (auto index = first; index < last; ++index) {
            if (index < computeCount) {
                const auto& recipe = source.compute[index];
                release({recipe.request, ShaderStage::Compute, recipe.output});
                continue;
            }
            for (const auto& stage : source.graphics[index - computeCount].stages) {
                if (!stage.Generated()) release({stage.request, stage.stage, stage.output});
            }
        }
    }
    std::vector<Graphics::PipelineInputGap> prior;
    for (const auto& gap : source.gaps) {
        if (retried.contains({gap.subject, gap.output})) continue;
        priorIds.insert(gap.id);
        prior.push_back(gap);
    }
    for (const auto& gap : existing.gaps) {
        if (!retried.contains({gap.subject, gap.output})) priorIds.insert(gap.id);
    }
    report.priorLosses = priorIds.size();
    losses.insert(losses.begin(), prior.begin(), prior.end());
    CarryPipelineInputs(outputPath, carry, sourcePath, {}, {}, translations, losses);
    if (report.batches == 0) device.FinishRetranslatedBuilds();
    const auto portable = Graphics::CarryPortableInputs(sourcePath, outputPath);
    report.portableCarried = portable.carried + portable.alreadyStored;
    report.portableLost = portable.lost;
    return report;
}

}
