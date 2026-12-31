#include "PipelineRetranslate.hpp"
#include "PipelineInputsCheck.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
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
#include <stdexcept>
#include <thread>

namespace AgcDriver::Tools {

namespace {

using Graphics::PipelineInputId;
using Graphics::PipelineInputRequest;
using ShaderRecompiler::PipelineIdentity;
using ShaderRecompiler::ShaderStage;
using ComputeKey = std::pair<PipelineIdentity, bool>;
using RecordedRequestKey = std::pair<PipelineInputId, PipelineIdentity>;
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

void RestoreRequests(std::map<RecordedRequestKey, TranslatedRequest>& translations, const std::filesystem::path& sourcePath, unsigned workers,
                     const std::function<bool()>& cancelled) {
    using PreparedKey = std::pair<std::uint64_t, std::vector<std::uint64_t>>;
    std::map<PreparedKey, std::vector<TranslatedRequest*>> byCode;
    std::array<std::vector<TranslatedRequest*>, 2> byMode;
    struct RestoreMode {
        const bool gcn = ShaderRecompiler::GcnGuestShaders();
        ~RestoreMode() { ShaderRecompiler::SetGcnGuestShaders(gcn); }
    } restoreMode;

    for (auto& [id, translation] : translations) {
        if (cancelled()) {
            translation.refusal = "translation cancelled";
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
            else byMode[gcn].push_back(entry);
        }
    }

    for (std::size_t mode = 0; mode < byMode.size(); ++mode) {
        ShaderRecompiler::SetGcnGuestShaders(mode != 0);
        const auto& group = byMode[mode];
        RunParallel(group.size(), workers, [&](std::size_t index) {
            auto& translation = *group[index];
            if (cancelled()) {
                translation.refusal = "translation cancelled";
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

void CarryComputeInputs(const std::filesystem::path& path, const Graphics::PipelineInputsContents& existing,
                       const std::filesystem::path& sourcePath, const std::vector<Recipe>& recipes) {
    if (recipes.empty()) return;
    std::set<PipelineInputId> storedRequests;
    std::set<std::pair<PipelineInputId, ComputeKey>> storedRecipes;
    const auto sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
    for (const auto& record : existing.requests) {
        if (record.stage == ShaderStage::Compute && record.sourceVersion == sourceVersion) storedRequests.insert(record.id);
    }
    for (const auto& record : existing.compute) storedRecipes.emplace(record.id, ComputeKey{record.output, record.pushConstants});
    if (existing.validBytes != existing.bytes) std::filesystem::resize_file(path, existing.validBytes);
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) throw std::runtime_error("could not open the target pipeline input store");
    try {
        const auto limit = Graphics::PipelineInputsMaxBytes();
        const std::uint64_t holdLimit = Graphics::PipelineInputsReadHoldLimit();
        auto bytes = existing.validBytes;
        auto held = existing.heldBytes;
        const auto write = [&](const std::vector<std::byte>& record, std::size_t recordHeld) {
            if (bytes > limit || record.size() > limit - bytes) throw std::runtime_error("the target pipeline input store reached its size limit");
            if (held > holdLimit || recordHeld > holdLimit - held) throw std::runtime_error("the target pipeline input store reached the size a read holds in memory");
            out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(record.size()));
            if (!out) throw std::runtime_error("could not append to the target pipeline input store");
            bytes += record.size();
            held += recordHeld;
        };
        if (existing.validBytes == 0) write(Graphics::EncodePipelineInputsHeader(Graphics::NewPipelineInputStoreGeneration()), 0u);
        for (const auto& recipe : recipes) {
            const auto& [identity, pushConstants] = recipe.key;
            if (storedRequests.insert(recipe.translation->input->id).second) {
                auto request = LoadRequest(sourcePath, *recipe.translation->input);
                request.output = identity;
                request.buildSourceVersion = ShaderRecompiler::ShaderDiskCache::Generated::SourceVersion;
                request.sourceVersion = sourceVersion;
                write(Graphics::EncodePipelineInputRequest(request), Graphics::PipelineInputMetadataHeldBytes(request));
            }
            if (storedRecipes.emplace(recipe.input->id, recipe.key).second) {
                auto input = *recipe.input;
                input.output = identity;
                input.pushConstants = pushConstants;
                write(Graphics::EncodePipelineInputCompute(input), Graphics::PipelineInputMetadataHeldBytes(input));
            }
        }
        out.close();
        if (!out) throw std::runtime_error("could not close the target pipeline input store after appending");
    } catch (...) {
        if (out.is_open()) out.close();
        if (existing.present) std::filesystem::resize_file(path, existing.validBytes);
        else std::filesystem::remove(path);
        throw;
    }
}

}

RetranslateReport RetranslateComputeInputs(const Graphics::PipelineInputsContents& source,
                                          const std::filesystem::path& sourcePath, VulkanDevice& device,
                                          unsigned workers, const std::function<bool()>& cancelled) {
    if (!StoreComplete(source)) throw std::runtime_error("the source pipeline input store is incomplete or incompatible");
    if (!device.BindPipelineJournal()) throw std::runtime_error("the target pipeline journal could not be bound");
    const auto outputPath = Graphics::PipelineInputsPath();
    auto existing = Graphics::ReadPipelineInputs(outputPath, {}, {}, Graphics::PipelineInputReadMode::Metadata);
    if (!TargetStoreRecoverable(existing)) throw std::runtime_error("the target pipeline input store is incomplete or incompatible");
    if (existing.headerValid && existing.format != Graphics::PipelineInputsFormat) {
        if (existing.validBytes != existing.bytes) std::filesystem::resize_file(outputPath, existing.validBytes);
        Graphics::UpgradePipelineInputs(outputPath);
        existing = Graphics::ReadPipelineInputs(outputPath, {}, {}, Graphics::PipelineInputReadMode::Metadata);
    }

    std::set<RecordedRequestKey> needed;
    for (const auto& recipe : source.compute) needed.emplace(recipe.request, recipe.output);
    std::map<RecordedRequestKey, TranslatedRequest> translations;
    for (const auto& input : source.requests) {
        const RecordedRequestKey key{input.id, input.output};
        if (input.stage == ShaderStage::Compute && needed.contains(key)) translations.try_emplace(key, TranslatedRequest{&input});
    }
    RestoreRequests(translations, sourcePath, workers, cancelled);

    RetranslateReport report;
    report.graphicsUncovered = source.graphics.size();
    std::map<ComputeKey, BuildJob> builds;
    std::vector<Recipe> recipes;
    for (const auto& input : source.compute) {
        const auto found = translations.find({input.request, input.output});
        const auto* translated = found == translations.end() ? nullptr : &found->second;
        if (!translated || !translated->shader) {
            ++report.uncovered;
            std::fprintf(stderr, "[pipeline-retranslate] compute input uncovered: %s\n", translated ? translated->refusal.c_str() : "its request is missing");
            continue;
        }
        const auto& shader = *translated->shader;
        const std::array<Graphics::CompiledShader, 1> stages{{{ShaderStage::Compute, &shader, 0}}};
        const ComputeKey key{Graphics::DescribedPipelineIdentity(shader), Graphics::PushConstantStages(stages) != 0};
        builds.try_emplace(key, BuildJob{&shader});
        recipes.push_back({&input, translated, key});
    }

    std::vector<std::pair<const ComputeKey, BuildJob>*> jobs;
    for (auto& job : builds) jobs.push_back(&job);
    std::ranges::sort(jobs, std::greater{}, [](const auto* job) { return job->second.shader->spirv.size(); });
    RunParallel(jobs.size(), workers, [&](std::size_t index) {
        auto& [key, job] = *jobs[index];
        if (cancelled()) return;
        try {
            job.result = device.BuildRetranslatedCompute(*job.shader, key.second);
        } catch (const std::exception& error) {
            job.result = {BuildOutcome::Refused, error.what()};
        }
    });
    report.builds = jobs.size();
    Graphics::FlushPipelineJournal();
    const auto journal = Graphics::ReadJournalPipelineRecipes(Graphics::PipelineJournalPath());
    const std::set<ComputeKey> published = journal ? std::set<ComputeKey>(journal->keys.begin(), journal->keys.end()) : std::set<ComputeKey>{};

    std::vector<Recipe> carried;
    for (const auto& recipe : recipes) {
        const auto& build = builds.at(recipe.key).result;
        if (build.outcome == BuildOutcome::MemoryRefused) report.memoryRefused = true;
        if (build.outcome == BuildOutcome::Cancelled || build.outcome == BuildOutcome::MemoryRefused ||
            build.outcome == BuildOutcome::Refused || !published.contains(recipe.key)) {
            ++report.uncovered;
            const auto* reason = build.outcome == BuildOutcome::Cancelled ? "build cancelled" :
                !build.reason.empty() ? build.reason.c_str() : "the target journal did not retain the compute recipe";
            std::fprintf(stderr, "[pipeline-retranslate] compute input uncovered: %s\n", reason);
            continue;
        }
        if (build.outcome == BuildOutcome::Journaled) ++report.deferred;
        else ++report.verified;
        carried.push_back(recipe);
    }
    CarryComputeInputs(outputPath, existing, sourcePath, carried);
    const auto portable = Graphics::CarryPortableInputs(sourcePath, outputPath);
    report.portableCarried = portable.carried + portable.alreadyStored;
    report.portableLost = portable.lost;
    device.SavePipelineCache();
    return report;
}

}
