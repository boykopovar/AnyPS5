#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/SrtWalker/SrtTape.hpp"
#include <charconv>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <span>
#include <sstream>
#include <stdexcept>
#include <exception>
#include <typeinfo>

namespace AgcDriver::DriverDetail {

namespace {

void TraceMaterializationFailure(std::uint64_t token, const Submission& submission, std::size_t packetOffset, std::size_t stage, const char* phase, const std::exception_ptr& failure) {
    if (token == 0) return;
    const char* type = "unknown";
    std::string reason = "unknown exception";
    try {
        if (failure != nullptr) std::rethrow_exception(failure);
    } catch (const std::exception& error) {
        type = typeid(error).name();
        reason = error.what();
    } catch (...) {
    }
    try {
        AgcDriver::CaptureTrace::Log("draw-materialization-failed token=%llu submission=%llu queue=%x offset=%zu stage=%zu phase=%s exception=%s reason=%.256s",
                static_cast<unsigned long long>(token), static_cast<unsigned long long>(submission.serial), submission.queue, packetOffset, stage, phase, type, reason.c_str());
    } catch (...) {
    }
}

void TraceShaderRequestFailure(std::uint64_t token, const Submission& submission, std::size_t packetOffset, const DrawProgram& program, const std::exception_ptr& failure) noexcept {
    if (token == 0) return;
    try {
        std::string reason = "unknown exception";
        const char* type = "unknown";
        try {
            if (failure != nullptr) std::rethrow_exception(failure);
        } catch (const std::exception& error) {
            type = typeid(error).name();
            reason = error.what();
        } catch (...) {
        }
        AgcDriver::CaptureTrace::LogBestEffort("draw-shader-request-failed token=%llu submission=%llu queue=%x offset=%zu snapshot=0x%llx code=%llx codeOffset=%zu stage=%u type=%u reason=%.256s",
                static_cast<unsigned long long>(token), static_cast<unsigned long long>(submission.serial), submission.queue, packetOffset,
                static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(program.snapshot.get())),
                static_cast<unsigned long long>(program.snapshot->codeAddress), program.codeOffset,
                static_cast<unsigned>(program.binary.stage), static_cast<unsigned>(program.snapshot->type), reason.c_str());
    } catch (...) {
    }
}

struct ReplayKey {
    const ShaderRecompiler::CompiledVariant* artifact;
    std::uint64_t address;
    std::uint32_t pushOffset;
    std::uint32_t pushBudget;

    bool operator==(const ReplayKey&) const = default;
};

struct ReplayRecording {
    ReplayKey key{};
    std::shared_ptr<const ShaderRecompiler::DrawStageReplay> replay;
    std::shared_ptr<const std::vector<ShaderRecompiler::RegisteredImageView>> views;
    bool guarded = false;
};

ReplayKey StageReplayKey(const ShaderRecompiler::PreparedShaderInvocation& invocation) {
    const auto& request = invocation.Request();
    return {invocation.ReplayArtifact(), request.shader.codeAddress, request.layout.pushConstantOffsetBytes, request.layout.pushConstantSizeBytes};
}

using ReplayBucket = std::array<ReplayRecording, 2>;
constexpr std::size_t MaxReplayRecordingBytes = 128u * 1024u;

ReplayBucket& StageReplayBucket(const ReplayKey& key) {
    struct ReplayCacheStorage {};
    auto& cache = HostThreadLocal<std::array<ReplayBucket, 128>, ReplayCacheStorage>();
    const auto artifact = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(key.artifact));
    const auto hash = (artifact >> 4u) ^ std::rotr(key.address, 8) ^ key.pushOffset ^ (key.pushBudget << 2u);
    return cache[(hash ^ (hash >> 17u)) % cache.size()];
}

void TraceReplayRefusal(const ShaderRecompiler::RecompileRequest& request, std::uint32_t queue, const ShaderRecompiler::ResourceCapture& capture,
    DrawReplayMiss miss, DrawReplayMiss recordMiss, std::size_t recordingBytes) {
    static std::atomic<unsigned> remaining = [] {
        const auto* value = std::getenv("APS5_DRAW_STAGE_REFUSAL_LOG");
        if (value == nullptr) return 0u;
        unsigned budget = 0;
        const auto* end = value + std::strlen(value);
        const auto parsed = std::from_chars(value, end, budget);
        return parsed.ec == std::errc{} && parsed.ptr == end ? budget : 0u;
    }();
    auto budget = remaining.load(std::memory_order_relaxed);
    while (budget != 0 && !remaining.compare_exchange_weak(budget, budget - 1u, std::memory_order_relaxed)) {}
    if (budget == 0) return;
    const auto& plan = *capture.plan;
    const auto& snapshot = capture.snapshot;
    const auto conditional = std::ranges::count_if(plan.controlFlow, [](const auto& block) { return block.condition != nullptr; });
    const auto clean = std::ranges::count_if(plan.cleanFlatSlots, [](auto slot) { return slot != 0u; });
    std::fprintf(stderr, "[draw-stage-refusal] queue=0x%x stage=%u shader=0x%llx plan=0x%llx reason=%s record=%s nodes=%zu bytes=%zu blocks=%zu conditions=%zu flat=%zu clean=%zu buffers=%zu images=%zu samplers=%zu pairs=%zu tables=%zu nested=%zu specialization_memory=%u fill=%u poison=%zu null_roots=%u target_merges=%zu\n",
        queue, static_cast<unsigned>(request.shader.stage), static_cast<unsigned long long>(request.shader.codeAddress),
        static_cast<unsigned long long>(plan.shaderHash), DrawReplayMissNames[static_cast<std::size_t>(miss)],
        DrawReplayMissNames[static_cast<std::size_t>(recordMiss)], capture.replayTapeNodes, recordingBytes,
        plan.controlFlow.size(), static_cast<std::size_t>(conditional), plan.srtReads.size(), static_cast<std::size_t>(clean),
        plan.info.buffers.size(), plan.info.images.size(), plan.info.samplers.size(), plan.info.sampledPairs.size(),
        snapshot.tables.tables.size(), snapshot.tables.nested.size(), static_cast<unsigned>(plan.requiresSpecializationMemory),
        static_cast<unsigned>(plan.uniformFill.fill.kind), snapshot.srtPoison.size(), snapshot.nullRootReads,
        request.context.pixel ? request.context.pixel->targetMerges.size() : 0u);
}

struct PendingMaterialize {
    std::mutex mutex;
    bool finished = false;
    bool waited = false;
    std::shared_ptr<const ShaderRecompiler::RecompileResult> result;
    std::exception_ptr failure;
};

struct PendingMaterializes {
    static constexpr std::size_t Limit = 4096;
    static constexpr double CheapMs = 2.0;
    std::mutex mutex;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::shared_ptr<PendingMaterialize>> byKey;
    std::map<std::uint64_t, double> lastMs;
};

double ElapsedMs(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

PendingMaterializes& pendingMaterializes() {
    static auto* pending = new PendingMaterializes();
    return *pending;
}

}

std::shared_ptr<const ShaderRecompiler::RecompileResult> MaterializeInBackground(const ShaderRecompiler::PreparedShaderInvocation& invocation, const std::shared_ptr<const ShaderRecompiler::ResourceCapture>& capture, ShaderRecompiler::MemoryRegionView memory, std::uint64_t address) {
    if (!AsyncDrawCompile()) return invocation.Materialize(*capture);
    bool contended = false;
    if (auto memoized = invocation.MaterializeIfMemoized(*capture, &contended)) return memoized;
    auto& pending = pendingMaterializes();
    bool cheap = false;
    {
        std::lock_guard lock(pending.mutex);
        const auto found = pending.lastMs.find(address);
        cheap = !contended && found != pending.lastMs.end() && found->second < PendingMaterializes::CheapMs;
    }
    if (cheap) {
        const auto started = std::chrono::steady_clock::now();
        auto result = invocation.Materialize(*capture);
        const auto ms = ElapsedMs(started);
        std::lock_guard lock(pending.mutex);
        pending.lastMs[address] = ms;
        return result;
    }
    const std::pair key{address, invocation.SnapshotKey(*capture)};
    std::shared_ptr<PendingMaterialize> job;
    bool started = false;
    {
        std::lock_guard lock(pending.mutex);
        if (pending.byKey.size() >= PendingMaterializes::Limit) {
            std::erase_if(pending.byKey, [](const auto& entry) {
                std::lock_guard entryLock(entry.second->mutex);
                return entry.second->finished;
            });
        }
        auto& slot = pending.byKey[key];
        if (slot == nullptr) {
            slot = std::make_shared<PendingMaterialize>();
            started = true;
        }
        job = slot;
    }
    if (started) {
        const auto owned = OwnRecompileRequest(invocation.Request(), memory);
        const auto rebound = std::make_shared<const ShaderRecompiler::PreparedShaderInvocation>(invocation.Rebound(owned->request));
        SubmitLibraryPrebuild([job, owned, rebound, capture, address] {
            std::shared_ptr<const ShaderRecompiler::RecompileResult> result;
            std::exception_ptr failure;
            const auto started = std::chrono::steady_clock::now();
            try {
                result = rebound->Materialize(*capture);
            } catch (...) {
                failure = std::current_exception();
            }
            {
                const auto ms = ElapsedMs(started);
                auto& registry = pendingMaterializes();
                std::lock_guard lock(registry.mutex);
                registry.lastMs[address] = ms;
            }
            {
                std::lock_guard lock(job->mutex);
                job->result = std::move(result);
                job->failure = failure;
                job->finished = true;
            }
        });
    }
    AwaitBackgroundJob(job->mutex, job->finished, job->waited);
    {
        std::lock_guard lock(job->mutex);
        if (!job->finished) throw DrawCompilePending("the draw's shader is still being specialized in the background");
    }
    {
        std::lock_guard lock(pending.mutex);
        if (const auto found = pending.byKey.find(key); found != pending.byKey.end() && found->second == job) pending.byKey.erase(found);
    }
    if (job->failure != nullptr) std::rethrow_exception(job->failure);
    return job->result;
}

const ShaderRecompiler::RecompileResult* Driver::materializeDrawStage(std::size_t i, std::uint32_t pushOffset, const QueueState& queue, const Submission& submission, std::size_t packetOffset, std::uint64_t traceToken, const std::vector<DrawProgram>& programs, const Graphics::State& graphics, const ShaderRecompiler::ShaderPixelStageInfo& pixel, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, std::vector<ShaderRecompiler::MemoryRegion>& memory, const std::vector<ShaderRecompiler::LinkedProgram>& linked, const Pm4::DrawParameters& drawParameters, const std::shared_ptr<VulkanDevice>& localDevice, ShaderMemory& shaderMemory, std::vector<StageCapture>& stageCaptures, std::vector<bool>& recompiled, bool drawHit, const std::vector<std::shared_ptr<DispatchVariant>>& matched, const std::vector<std::vector<ShaderRecompiler::MemoryRegion>>& matchedRegions, bool profile, std::uint64_t dumpTarget, std::uint64_t dumpSlot1, std::uint64_t& captures, DrawPhaseTiming& phaseTiming, std::array<double, DrawDriverPhaseCount>& phaseMs, std::string& rejected, const std::optional<ShaderRecompiler::MeshBarycentricLayout>& meshBarycentrics, bool emulateBarycentrics, bool replayable) try {
    PerformanceTimer timing("Shader.DrawStage");
    using Stage = ShaderRecompiler::ShaderStage;
    phaseTiming.Phase(DrawRowVectors);
    const auto& program = programs[i];
    const auto waveSize = Graphics::StageWaveSize(graphics.stages, program.binary.stage);
    const bool fixedSlots = localDevice->GraphicsPipelineLibraries();
    require(pushOffset <= Graphics::PushBlockBytes(fixedSlots), "stage push constant offset exceeds the pipeline push constant block");
    const bool hasFragment = std::ranges::any_of(programs, [](const DrawProgram& value) { return value.binary.stage == Stage::Fragment; });
    const auto pushBytes = Graphics::StagePushBudget(Graphics::StagePushLimit(graphics.stages, pushOffset, graphics.depthRemap.mode != 0u), pushOffset, program.binary.stage, fixedSlots, hasFragment);
    ShaderRecompiler::RecompileRequest request{
        program.binary,
        {waveSize, program.firstUserSgpr, program.userData, std::nullopt, program.binary.stage == Stage::Fragment ? std::optional(pixel) : std::nullopt, vertexInfos[i], memory, RegisteredFloatMode(*program.snapshot)},
        localDevice->Target(),
        {0, 0, pushOffset, pushBytes},
        ShaderRecompiler::GraphicsCompileContext{program.firstUserSgpr, linked, Graphics::StageMeshConfiguration(graphics.stages, program.binary.stage), graphics.stages.tessellation, {drawParameters.indexAddress, drawParameters.indexCount, drawParameters.indexSize, drawParameters.instanceCount}, program.binary.stage == Stage::Mesh ? meshBarycentrics : std::nullopt, emulateBarycentrics && program.binary.stage == Stage::Fragment}
    };
    const auto waitedBefore = traceCapSync() || profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
    auto invocation = [&] {
        try {
            return InvocationFor(*program.snapshot, program.codeOffset, request, AsyncDrawCompile());
        } catch (const DrawCompilePending&) {
            throw;
        } catch (...) {
            TraceShaderRequestFailure(traceToken, submission, packetOffset, program, std::current_exception());
            throw;
        }
    }();
    timing.Mark("prepared_invocation");
    auto& stageCapture = stageCaptures[i];
    stageCapture.forgetSerial = GuestMemory::ForgetSerial();
    stageCapture.pushOffset = pushOffset;
    const auto named = [&](const std::exception& error, std::span<const ShaderRecompiler::MemoryRegion> regions) {
        static const bool dumpShaders = std::getenv("APS5_DUMP_SHADERS") != nullptr;
        std::string dump;
        if (dumpShaders) {
            try {
                auto failed = request;
                failed.context.memory = regions;
                dump = dumpRequest(program.binary.codeAddress, failed, "_failed");
            } catch (...) {}
        }
        std::ostringstream where;
        where << "shader 0x" << std::hex << program.binary.codeAddress << " stage " << std::dec << static_cast<unsigned>(program.binary.stage);
        if (!dump.empty()) where << " (" << dump << ")";
        where << ": ";
        return std::runtime_error(where.str() + error.what());
    };
    const auto collectStageMemory = [&] {
        stageCapture.regions = shaderMemory.TakeRecentRegions();
        stageCapture.supplied = shaderMemory.SuppliedBlocks();
        recompiled[i] = true;
        shaderMemory.Regions(memory);
        for (std::size_t j = 0; j < programs.size(); ++j) {
            if (matched[j] != nullptr && !recompiled[j] && (drawHit || j < i)) {
                memory.insert(memory.end(), matchedRegions[j].begin(), matchedRegions[j].end());
            }
        }
    };
    std::shared_ptr<const ShaderRecompiler::RecompileResult> replayed;
    std::vector<ShaderRecompiler::MemoryRegion> replayRegions;
    std::vector<std::byte> replayBytes;
    std::shared_ptr<const std::vector<ShaderRecompiler::RegisteredImageView>> replayViews;
    std::optional<ShaderRecompiler::ResourceSnapshot> replaySnapshot;
    const auto replayKey = replayable ? StageReplayKey(invocation) : ReplayKey{};
    if (replayable) {
        const bool verify = verifyDrawDataHits();
        if (verify) replaySnapshot.emplace();
        auto& bucket = StageReplayBucket(replayKey);
        stageCapture.replayMiss = DrawReplayMiss::NoRecording;
        for (auto& recording : bucket) {
            if (recording.replay == nullptr || recording.key != replayKey) continue;
            const SampledReadScope sampling(evidenceReads);
            DrawReplayMiss miss = DrawReplayMiss::None;
            ++stageCapture.replayAttempts;
            replayed = shaderMemory.Replay(invocation, *recording.replay, miss, replaySnapshot ? &*replaySnapshot : nullptr, &stageCapture.replayImagesPatched);
            if (!stageCapture.replayAttempted) stageCapture.replayMiss = miss;
            stageCapture.replayAttempted = true;
            if (replayed != nullptr) {
                stageCapture.replayAlternate = &recording != &bucket.front();
                if (stageCapture.replayAlternate) std::swap(recording, bucket.front());
                replayViews = bucket.front().views;
                stageCapture.replayGuarded = bucket.front().guarded;
                stageCapture.replayed = true;
                stageCapture.replayMiss = DrawReplayMiss::None;
                break;
            }
            shaderMemory.ClearRecentReads();
            if (miss == DrawReplayMiss::Read || miss == DrawReplayMiss::ImageViews) break;
        }
        timing.Mark("replay_resources");
        if (replayed != nullptr) {
            if (!verify) {
                stageCapture.compiled = std::move(replayed);
                stageCapture.registeredViews = std::move(replayViews);
                stageCapture.userDataUse.asValue = ~std::uint64_t{0};
                collectStageMemory();
                timing.Mark("replay_regions");
                return stageCapture.compiled.get();
            }
            replayRegions = shaderMemory.TakeRecentRegions();
            std::size_t replaySize = 0;
            for (const auto& region : replayRegions) replaySize += region.bytes.size();
            replayBytes.reserve(replaySize);
            for (auto& region : replayRegions) {
                const auto offset = replayBytes.size();
                replayBytes.insert(replayBytes.end(), region.bytes.begin(), region.bytes.end());
                region.bytes = std::span<const std::byte>(replayBytes).subspan(offset);
            }
        }
    }

    const auto capture = [&] {
        const SampledReadScope sampling(evidenceReads);
        try {
            return CaptureInvocation(shaderMemory, *program.snapshot, program.codeOffset, request, invocation, nullptr, replayable && replayed == nullptr);
        } catch (const std::exception& error) {
            throw named(error, shaderMemory.Regions());
        }
    }();

    collectStageMemory();
    stageCapture.userDataUse = capture->userDataUse;
    stageCapture.registeredViews = std::make_shared<const std::vector<ShaderRecompiler::RegisteredImageView>>(capture->snapshot.registeredImages);
    request.context.memory = memory;
    static const bool dumpGraphics = std::getenv("APS5_DUMP_GRAPHICS_SHADERS") != nullptr;
    if (dumpGraphics) static_cast<void>(dumpRequest(program.binary.codeAddress, request));
    if (traceCapSync()) traceCapture("draw-capture", program.binary.codeAddress, submission.queue, memory, Graphics::Recorder::ThreadWaitedMs() - waitedBefore);
    if (profile) {
        ++captures;
        phaseTiming.Phase(DrawRowCapture);

            const auto waited = std::min(Graphics::Recorder::ThreadWaitedMs() - waitedBefore, phaseMs[DrawRowCapture]);
            phaseMs[DrawRowCapture] -= waited;
            phaseMs[DrawRowCaptureHookWaits] += waited;
        }
        if (dumpTarget != 0) {

        const auto slot0 = (static_cast<std::uint64_t>(readRegister(queue.context, 0x390)) << 40u) | (static_cast<std::uint64_t>(readRegister(queue.context, 0x318)) << 8u);
        if ((graphics.hasColorTarget && graphics.color.address == dumpTarget) || slot0 == dumpTarget || program.binary.codeAddress == dumpTarget) static_cast<void>(dumpRequest(program.binary.codeAddress, request));
        }
        if (dumpSlot1 != 0) {
        const auto value = [&](std::uint32_t offset) -> std::uint64_t { const auto it = queue.context.find(offset); return it == queue.context.end() ? 0u : it->second; };
        const auto slot1 = (value(0x391) << 40u) | (value(0x327) << 8u);
        if (slot1 == dumpSlot1) {
            static_cast<void>(dumpRequest(program.binary.codeAddress, request));
            if (std::FILE* file = std::fopen("draw_slot1.regs", "w")) {
                for (const auto& [offset, value] : queue.context) std::fprintf(file, "context %x %08x\n", offset, value);
                for (const auto& [offset, value] : queue.userConfig) std::fprintf(file, "uconfig %x %08x\n", offset, value);
                for (const auto& [offset, value] : queue.shader) std::fprintf(file, "shader %x %08x\n", offset, value);
                std::fclose(file);
            }
        }
        }

        phaseTiming.Phase(DrawRowCapture);

    timing.Mark("capture_resources");
    try {
        if (replayed != nullptr) {
            stageCapture.compiled = invocation.VerifyReplay(*capture, *replayed, *replaySnapshot);
            if (replayRegions.size() != stageCapture.regions.size() ||
                !std::ranges::equal(replayRegions, stageCapture.regions, [](const auto& a, const auto& b) {
                    return a.guestAddress == b.guestAddress && std::ranges::equal(a.bytes, b.bytes);
                }) || *replayViews != *stageCapture.registeredViews) {
                throw std::runtime_error("APS5_VERIFY_DRAW_DATA_HITS: replayed draw stage differs in its captured resources");
            }
        } else if (replayable) {
            DrawReplayMiss recordMiss = DrawReplayMiss::None;
            std::shared_ptr<const ShaderRecompiler::DrawStageReplay> recording;
            stageCapture.compiled = invocation.RecordReplay(*capture, recording, recordMiss);
            const auto recordingBytes = recording != nullptr ? ShaderRecompiler::DrawStageReplayBytes(*recording) : 0u;
            if (recording != nullptr && recordingBytes <= MaxReplayRecordingBytes) {
                auto& bucket = StageReplayBucket(replayKey);
                bucket.back() = std::move(bucket.front());
                bucket.front() = {replayKey, std::move(recording), stageCapture.registeredViews, capture->replay->hasFailedSteps};
                stageCapture.replayInserted = true;
            } else {
                stageCapture.replayRecordMiss = recording == nullptr ? recordMiss : DrawReplayMiss::RecordingSize;
                if (stageCapture.replayMiss == DrawReplayMiss::NoRecording) stageCapture.replayMiss = stageCapture.replayRecordMiss;
            }
            if (request.shader.stage == Stage::Fragment) {
                TraceReplayRefusal(request, submission.queue, *capture, stageCapture.replayMiss, stageCapture.replayRecordMiss, recordingBytes);
            }
            timing.Mark("record");
        } else {
            stageCapture.compiled = MaterializeInBackground(invocation, capture, request.context.memory, program.binary.codeAddress);
        }
        stageCapture.capture = capture;
    } catch (const DrawCompilePending&) {
        throw;
    } catch (const std::exception& error) {
        TraceMaterializationFailure(traceToken, submission, packetOffset, i, "capture-or-materialize", std::current_exception());
        throw named(error, request.context.memory);
    }
    timing.Mark("materialize");
    const auto walked = capture->userDataUse.asValue | capture->userDataUse.asBase;
    auto mask = capture->plan != nullptr && capture->plan->srtPlanComplete ? walked | stageCapture.compiled->userDataRegisterReads : ~std::uint64_t{0};
    if (vertexInfos[i]) {
        for (const auto reg : {static_cast<std::uint32_t>(vertexInfos[i]->fetchAttribReg), static_cast<std::uint32_t>(vertexInfos[i]->fetchBufferReg)}) {
            mask |= reg + 1u < 64u ? std::uint64_t{3} << reg : ~std::uint64_t{0};
        }
    }
    if (program.snapshot && program.snapshot->userDataTailRegister) {
        const auto reg = *program.snapshot->userDataTailRegister;
        if (reg >= program.firstUserSgpr) {
            const auto slot = reg - program.firstUserSgpr;
            mask |= slot + 1u < 64u ? std::uint64_t{3} << slot : ~std::uint64_t{0};
        } else {
            mask = ~std::uint64_t{0};
        }
    }
    if (program.snapshot && StageLinksUserDataCallees(*program.snapshot, program.codeOffset)) {
        mask = ~std::uint64_t{0};
    }
    stageCapture.userDataMask = mask;
    phaseTiming.Phase(DrawRowRecompile);
    return stageCapture.compiled.get();
} catch (const DrawCompilePending&) {
    throw;
} catch (const std::exception& error) {
    if (!SkipRefusedDraws()) throw;
    throw RefusedDraw(programs[i].binary.codeAddress, error.what());
}

void Driver::recordStageDataPositions(DispatchVariant& variant, const ShaderRecompiler::ResourceCapture& capture, const std::vector<Graphics::DecodeRead>& decodeReads) {
    const auto& compiled = *variant.compiled;
    for (std::size_t b = 0; b < compiled.bindings.size(); ++b) {
        if (compiled.bindings[b].role != ShaderRecompiler::DescriptorRole::FlattenedSrt) continue;
        variant.flatBinding = static_cast<std::uint32_t>(b);
        static_cast<void>(DataWordPositions(variant.runs, capture.readTrace.leaves, capture.readTrace.otherReads, variant.words, compiled.bindings[b].guestDescriptor, variant.dataPositions, variant.dataSlots));
        break;
    }
    if (variant.dataPositions.empty() || decodeReads.empty()) return;
    std::vector<bool> decoded(variant.words.size(), false);
    std::size_t offset = 0;
    for (const auto& [begin, end] : variant.runs) {
        for (const auto& read : decodeReads) {
            const auto from = std::max(begin, read.address);
            const auto to = std::min(end, read.address + read.size);
            if (from >= to) continue;
            for (auto word = (from - begin) / sizeof(std::uint32_t); word < (to - begin + sizeof(std::uint32_t) - 1) / sizeof(std::uint32_t); ++word) decoded[offset + static_cast<std::size_t>(word)] = true;
        }
        offset += static_cast<std::size_t>((end - begin) / sizeof(std::uint32_t));
    }
    std::size_t kept = 0;
    for (std::size_t k = 0; k < variant.dataPositions.size(); ++k) {
        if (decoded[variant.dataPositions[k]]) continue;
        variant.dataPositions[kept] = variant.dataPositions[k];
        variant.dataSlots[kept] = variant.dataSlots[k];
        ++kept;
    }
    variant.dataPositions.resize(kept);
    variant.dataSlots.resize(kept);
}

void Driver::cacheDrawStages(bool useDrawEntries, bool drawHit, const Pm4::DrawParameters& drawParameters, const std::optional<Graphics::IndirectDrawPath>& indirectCpu, const std::vector<DrawProgram>& programs, const std::vector<StageCapture>& stageCaptures, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, const std::vector<std::vector<Graphics::DecodeRead>>& decodeReads, bool verifyHit, const std::vector<std::shared_ptr<DispatchVariant>>& matched, const std::vector<StageDataHit>& stageData, std::vector<std::shared_ptr<DispatchVariant>>& fresh, std::uint64_t drawKey, bool registerKey, const std::shared_ptr<const DrawDecode>& decode, DrawPhaseTiming& phaseTiming, const std::vector<bool>& reused, const std::shared_ptr<DrawEntry>& entry, std::uint64_t shapeKey, bool shapeNeedsEntry) {
    const bool cacheable = useDrawEntries && !drawHit && (drawCacheIndirect() || !(drawParameters.indirect && indirectCpu));
    const bool admitted = cacheable && (verifyHit || admitDrawKey(drawKey, registerKey && drawDataHits() ? shapeKey : 0));
    const bool replaceShape = cacheable && !admitted && shapeNeedsEntry;
    if (admitted || replaceShape) {
        phaseTiming.Phase(DrawRowVectors);
        std::uint64_t unstable = 0, mismatches = 0, differingSameRuns = 0, differingWords = 0, differingRunsChanged = 0;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const auto& stageCapture = stageCaptures[i];
            if (reused[i]) {
                fresh[i] = matched[i];
                continue;
            }
            if (stageCapture.compiled == nullptr || !CacheableResult(*stageCapture.compiled)) continue;
            auto variant = std::make_shared<DispatchVariant>();
            variant->compiled = stageCapture.compiled;
            variant->registeredViews = stageCapture.registeredViews;
            if (programs[i].binary.stage == ShaderRecompiler::ShaderStage::Mesh) {
                std::copy_n(programs[i].userData.begin() + ShaderRecompiler::MeshIndexBufferUserWord, variant->meshIndexDescriptor.size(), variant->meshIndexDescriptor.begin());
            }
            variant->shader = programs[i].snapshot;
            variant->forgetSerial = stageCapture.forgetSerial;
            variant->pushOffset = stageCapture.pushOffset;
            variant->userDataMask = stageCapture.userDataMask;
            if (vertexInfos[i]) variant->vertexInfo = std::make_shared<const ShaderRecompiler::ShaderVertexStageInfo>(*vertexInfos[i]);

            std::vector<ShaderRecompiler::MemoryRegion> regions(stageCapture.regions.begin(), stageCapture.regions.end());
            for (const auto& read : decodeReads[i]) regions.push_back({read.address, read.Bytes()});
            std::stable_sort(regions.begin(), regions.end(), [](const ShaderRecompiler::MemoryRegion& a, const ShaderRecompiler::MemoryRegion& b) { return a.guestAddress < b.guestAddress; });
            const bool relocatable = decodeReads[i].empty() && (!vertexInfos[i] || vertexInfos[i]->resourcesNum == 0);
            tagVariantRuns(*variant, regions, stageCapture.userDataUse, relocatable, programs[i].hiddenUserWords, stageCapture.supplied);
            if (relocatable) tagUserValueWords(*variant, programs[i]);
            if (drawStageDataHits() && stageCapture.capture != nullptr && !stageCapture.capture->readTrace.leaves.empty()) recordStageDataPositions(*variant, *stageCapture.capture, decodeReads[i]);
            if (traceDrawCache() && entry != nullptr && matched[i] == nullptr && i < entry->stages.size()) {
                const auto& variants = entry->stages[i];
                const auto front = std::find_if(variants.begin(), variants.end(), [&](const std::shared_ptr<DispatchVariant>& kept) { return kept->pushOffset == variant->pushOffset; });
                if (front != variants.end() && (*front)->runs == variant->runs && (*front)->words.size() == variant->words.size()) {
                    ++differingSameRuns;
                    for (std::size_t w = 0; w < variant->words.size(); ++w) differingWords += (*front)->words[w] != variant->words[w] ? 1u : 0u;
                } else if (front != variants.end()) {
                    ++differingRunsChanged;
                }
            }
            const auto sameContent = [](const DispatchVariant& a, const std::vector<std::uint32_t>& words, const DispatchVariant& b) {
                const auto flatten = [](const DispatchVariant& source, const std::vector<std::uint32_t>& values) {
                    std::vector<std::pair<std::uint64_t, std::uint32_t>> flat;
                    std::size_t word = 0;
                    for (const auto& [begin, end] : source.runs) {
                        for (auto address = begin; address < end && word < values.size(); address += sizeof(std::uint32_t)) flat.emplace_back(address, values[word++]);
                    }
                    std::sort(flat.begin(), flat.end());
                    return flat;
                };
                return (a.runs == b.runs && words == b.words) || flatten(a, words) == flatten(b, b.words);
            };
            const auto sameForwardedWords = [](const ShaderRecompiler::RecompileResult& a, const ShaderRecompiler::RecompileResult& b, std::uint32_t hidden) {
                if (a.pushConstants.size() != b.pushConstants.size() || a.shaderDataUserWords != b.shaderDataUserWords) return false;
                for (std::size_t slot = 0; slot < a.shaderDataUserWords.size() && (slot + 1) * sizeof(std::uint32_t) <= a.pushConstants.size(); ++slot) {
                    if (a.shaderDataUserWords[slot] >= hidden && std::memcmp(a.pushConstants.data() + slot * sizeof(std::uint32_t), b.pushConstants.data() + slot * sizeof(std::uint32_t), sizeof(std::uint32_t)) != 0) return false;
                }
                return true;
            };
            if (verifyHit && matched[i] != nullptr) {
                const auto& words = stageData[i].compiled != nullptr ? stageData[i].words : matched[i]->words;
                const auto& compiled = stageData[i].compiled != nullptr ? *stageData[i].compiled : *matched[i]->compiled;
                if (!sameContent(*matched[i], words, *variant) || !sameForwardedWords(compiled, *variant->compiled, programs[i].hiddenUserWords)) {
                    ++mismatches;
                    static std::atomic<std::uint64_t> reports{0};
                    if (reports.fetch_add(1) < 20) std::fprintf(stderr, "[draw-cache] verify: stage %zu (program 0x%llx) of a hit captured differently: %zu runs / %zu words matched, %zu / %zu fresh\n", i, static_cast<unsigned long long>(programs[i].binary.codeAddress), matched[i]->runs.size(), words.size(), variant->runs.size(), variant->words.size());
                }
            }
            if (insertCompare()) {
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::DrawCache);
                if (!captureStable(stageCapture.regions)) {
                    ++unstable;
                    continue;
                }
            }
            fresh[i] = std::move(variant);
        }
        insertDrawEntry(drawKey, fresh, registerKey ? decode : nullptr, registerKey && drawDataHits() ? shapeKey : 0, replaceShape);
        std::uint64_t dataInserts = 0, dataPositions = 0;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (fresh[i] == nullptr || reused[i] || fresh[i]->dataPositions.empty()) continue;
            ++dataInserts;
            dataPositions += fresh[i]->dataPositions.size();
        }
        if (unstable != 0 || mismatches != 0 || differingSameRuns != 0 || differingRunsChanged != 0 || dataInserts != 0) {
            std::lock_guard cacheLock(drawCacheMutex);
            drawEntryCounters.stageDataInserts += dataInserts;
            drawEntryCounters.stageDataPositions += dataPositions;
            drawEntryCounters.unstable += unstable;
            drawEntryCounters.verifyMismatches += mismatches;
            drawEntryCounters.differingSameRuns += differingSameRuns;
            drawEntryCounters.differingWords += differingWords;
            drawEntryCounters.differingRunsChanged += differingRunsChanged;
        }
        phaseTiming.Phase(DrawRowKeyLookupValidate);
    }
}

}
