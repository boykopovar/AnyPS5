#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/TessellationLowering.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <exception>
#include <typeinfo>

namespace AgcDriver::DriverDetail {

namespace {

std::array<std::uint32_t, ShaderRecompiler::TessellationConstantWords> ReadTessellationConstants(ShaderMemory& shaderMemory, std::span<const std::uint32_t> userData, std::uint32_t word) {
    require(word + 4u <= userData.size(), "the tessellation constant buffer's V# lies past the stage's user data");
    const auto base = static_cast<std::uint64_t>(userData[word]) | (static_cast<std::uint64_t>(userData[word + 1u] & 0xffffu) << 32u);
    const auto stride = (userData[word + 1u] >> 16u) & 0x3fffu;
    const auto size = stride == 0u ? static_cast<std::uint64_t>(userData[word + 2u]) : static_cast<std::uint64_t>(stride) * userData[word + 2u];
    std::array<std::uint32_t, ShaderRecompiler::TessellationConstantWords> constants{};
    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(constants.size(), size / 4u));
    if (count == 0u) return constants;
    require(base % 4u == 0u, "the tessellation constant buffer starts at an address that is not a whole dword");
    require(shaderMemory.ReadWords(base, std::span(constants).first(count)), "the tessellation constant buffer could not be read");
    return constants;
}

std::optional<std::uint32_t> TessellationConstantWord(const ShaderSnapshot& snapshot, std::size_t codeOffset) {
    std::lock_guard lock(snapshot.prepared->mutex);
    for (const auto& [offset, word] : snapshot.prepared->tessellationConstants) {
        if (offset == codeOffset) return word;
    }
    return std::nullopt;
}

void RecordTessellationConstantWord(const ShaderSnapshot& snapshot, std::size_t codeOffset, std::uint32_t word) {
    std::lock_guard lock(snapshot.prepared->mutex);
    for (const auto& [offset, known] : snapshot.prepared->tessellationConstants) {
        if (offset == codeOffset) return;
    }
    snapshot.prepared->tessellationConstants.emplace_back(codeOffset, word);
}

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
    const HostStall::Scope stall;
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
        try {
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
        } catch (...) {
            {
                std::lock_guard lock(job->mutex);
                job->failure = std::current_exception();
                job->finished = true;
            }
            {
                std::lock_guard lock(pending.mutex);
                if (const auto found = pending.byKey.find(key); found != pending.byKey.end() && found->second == job) pending.byKey.erase(found);
            }
            throw;
        }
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

std::shared_ptr<const ShaderRecompiler::RecompileResult> Driver::materializeDrawStage(std::size_t i, std::uint32_t pushOffset, const QueueState& queue, const Submission& submission, std::size_t packetOffset, std::uint64_t traceToken, const std::vector<DrawProgram>& programs, const Graphics::State& graphics, const ShaderRecompiler::ShaderPixelStageInfo& pixel, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, std::vector<ShaderRecompiler::MemoryRegion>& memory, const std::vector<ShaderRecompiler::LinkedProgram>& linked, const Pm4::DrawParameters& drawParameters, const std::shared_ptr<VulkanDevice>& localDevice, ShaderMemory& shaderMemory, std::vector<StageCapture>& stageCaptures, std::vector<bool>& recompiled, bool drawHit, const std::vector<std::shared_ptr<DispatchVariant>>& matched, const std::vector<std::vector<ShaderRecompiler::MemoryRegion>>& matchedRegions, bool profile, std::uint64_t dumpTarget, std::uint64_t dumpSlot1, std::uint64_t& captures, DrawPhaseTiming& phaseTiming, std::array<double, DrawDriverPhaseCount>& phaseMs, std::string& rejected, const std::optional<ShaderRecompiler::MeshBarycentricLayout>& meshBarycentrics, MeshLayerLocation meshLayerLocation, bool emulateBarycentrics) try {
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
        ShaderRecompiler::GraphicsCompileContext{program.firstUserSgpr, linked, Graphics::StageMeshConfiguration(graphics.stages, program.binary.stage), graphics.stages.tessellation, {drawParameters.indexAddress, drawParameters.indexCount, drawParameters.indexSize, drawParameters.instanceCount}, program.binary.stage == Stage::Mesh ? meshBarycentrics : std::nullopt, emulateBarycentrics && program.binary.stage == Stage::Fragment, program.binary.stage == Stage::Mesh ? meshLayerLocation.value : ShaderRecompiler::BarycentricEmulationLayout::NoLocation, specializedImageSelectors(), std::nullopt, Graphics::StageGeometryConfiguration(graphics.stages, program.binary.stage)}
    };
    if (request.graphics->tessellation && request.graphics->tessellation->onChip && (program.binary.stage == Stage::TessellationControl || program.binary.stage == Stage::TessellationEvaluation)) {
        if (const auto word = TessellationConstantWord(*program.snapshot, program.codeOffset)) request.graphics->tessellationConstants = ReadTessellationConstants(shaderMemory, program.userData, *word);
    }
    const auto pinTessellationConstants = [&](const ShaderRecompiler::TessellationConstantsRequired& required) {
        if (request.graphics->tessellationConstants) throw required;
        RecordTessellationConstantWord(*program.snapshot, program.codeOffset, required.UserDataWord());
        request.graphics->tessellationConstants = ReadTessellationConstants(shaderMemory, program.userData, required.UserDataWord());
    };
    const auto waitedBefore = traceCapSync() || profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
    auto invocation = [&] {
        try {
            try {
                return InvocationFor(*program.snapshot, program.codeOffset, request, AsyncDrawCompile());
            } catch (const ShaderRecompiler::TessellationConstantsRequired& required) {
                pinTessellationConstants(required);
                return InvocationFor(*program.snapshot, program.codeOffset, request, AsyncDrawCompile());
            }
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
    const auto capture = [&] {
        const SampledReadScope sampling(evidenceReads);
        try {
            try {
                return CaptureInvocation(shaderMemory, *program.snapshot, program.codeOffset, request, invocation);
            } catch (const ShaderRecompiler::TessellationConstantsRequired& required) {
                pinTessellationConstants(required);
                invocation = InvocationFor(*program.snapshot, program.codeOffset, request, AsyncDrawCompile());
                return CaptureInvocation(shaderMemory, *program.snapshot, program.codeOffset, request, invocation);
            }
        } catch (const DrawCompilePending&) {
            throw;
        } catch (const std::exception& error) {
            throw named(error, shaderMemory.Regions());
        }
    }();

    stageCapture.regions = shaderMemory.TakeRecentRegions();
    stageCapture.supplied = shaderMemory.SuppliedBlocks();
    stageCapture.userDataUse = capture->userDataUse;
    stageCapture.registeredViews = std::make_shared<const std::vector<ShaderRecompiler::RegisteredImageView>>(capture->snapshot.registeredImages);
    recompiled[i] = true;
    memory = shaderMemory.Regions();

    for (std::size_t j = 0; j < programs.size(); ++j) {
        if (matched[j] != nullptr && !recompiled[j] && (drawHit || j < i)) memory.insert(memory.end(), matchedRegions[j].begin(), matchedRegions[j].end());
    }
    request.context.memory = memory;
    static const bool dumpGraphics = std::getenv("APS5_DUMP_GRAPHICS_SHADERS") != nullptr;
    const auto captureSuffix = request.graphics && request.graphics->meshLayerLocation != ShaderRecompiler::BarycentricEmulationLayout::NoLocation ? "_layer" + std::to_string(request.graphics->meshLayerLocation) : std::string();
    if (dumpGraphics) static_cast<void>(dumpRequest(program.binary.codeAddress, request, captureSuffix));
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
        if ((graphics.hasColorTarget && graphics.color.address == dumpTarget) || slot0 == dumpTarget || program.binary.codeAddress == dumpTarget) static_cast<void>(dumpRequest(program.binary.codeAddress, request, captureSuffix));
        }
        if (dumpSlot1 != 0) {
        const auto value = [&](std::uint32_t offset) -> std::uint64_t { const auto it = queue.context.find(offset); return it == queue.context.end() ? 0u : it->second; };
        const auto slot1 = (value(0x391) << 40u) | (value(0x327) << 8u);
        if (slot1 == dumpSlot1) {
            static_cast<void>(dumpRequest(program.binary.codeAddress, request, captureSuffix));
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
        stageCapture.compiled = MaterializeInBackground(invocation, capture, request.context.memory, program.binary.codeAddress);
        stageCapture.capture = capture;
        stageCapture.compiled = Graphics::RecordGraphicsPipelineStageInput(invocation.Request(), request.context.memory, stageCapture.compiled, capture.get());
    } catch (const DrawCompilePending&) {
        throw;
    } catch (const std::exception& error) {
        TraceMaterializationFailure(traceToken, submission, packetOffset, i, "capture-or-materialize", std::current_exception());
        throw named(error, request.context.memory);
    }
    timing.Mark("materialize");
    const auto walked = capture->userDataUse.asValue | capture->userDataUse.asBase;
    auto interpreted = capture->plan != nullptr && capture->plan->srtPlanComplete ? walked : ~std::uint64_t{0};
    if (vertexInfos[i]) {
        for (const auto reg : {static_cast<std::uint32_t>(vertexInfos[i]->fetchAttribReg), static_cast<std::uint32_t>(vertexInfos[i]->fetchBufferReg)}) {
            interpreted |= reg + 1u < 64u ? std::uint64_t{3} << reg : ~std::uint64_t{0};
        }
    }
    if (program.snapshot && program.snapshot->userDataTailRegister) {
        const auto reg = *program.snapshot->userDataTailRegister;
        if (reg >= program.firstUserSgpr) {
            const auto slot = reg - program.firstUserSgpr;
            interpreted |= slot + 1u < 64u ? std::uint64_t{3} << slot : ~std::uint64_t{0};
        } else {
            interpreted = ~std::uint64_t{0};
        }
    }
    if (program.snapshot && StageLinksUserDataCallees(*program.snapshot, program.codeOffset)) {
        interpreted = ~std::uint64_t{0};
    }
    stageCapture.userDataMask = interpreted | stageCapture.compiled->userDataRegisterReads;
    stageCapture.forwardedWords = ForwardedUserWords(*stageCapture.compiled, interpreted);
    phaseTiming.Phase(DrawRowRecompile);
    return stageCapture.compiled;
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
            variant->specializedSelectors = specializedImageSelectors();
            variant->userDataMask = stageCapture.userDataMask;
            if (vertexInfos[i]) variant->vertexInfo = std::make_shared<const ShaderRecompiler::ShaderVertexStageInfo>(*vertexInfos[i]);

            std::vector<ShaderRecompiler::MemoryRegion> regions(stageCapture.regions.begin(), stageCapture.regions.end());
            for (const auto& read : decodeReads[i]) regions.push_back({read.address, read.Bytes()});
            std::stable_sort(regions.begin(), regions.end(), [](const ShaderRecompiler::MemoryRegion& a, const ShaderRecompiler::MemoryRegion& b) { return a.guestAddress < b.guestAddress; });
            std::uint64_t decodePointerWords = 0;
            bool readsContained = !decodeReads[i].empty();
            for (const auto& read : decodeReads[i]) {
                if (read.word < 0 || read.word >= 64) {
                    readsContained = false;
                    break;
                }
                decodePointerWords |= std::uint64_t {1} << read.word;
            }
            const bool relocatable = decodeReads[i].empty() || readsContained;
            auto use = stageCapture.userDataUse;
            if (readsContained) {
                use.asBase |= decodePointerWords & ~use.asValue;
                for (const auto& read : decodeReads[i]) {
                    for (std::uint32_t offset = 0; offset < read.size; offset += sizeof(std::uint32_t)) use.reads.emplace_back(read.address + offset, read.word);
                }
            }
            tagVariantRuns(*variant, regions, use, relocatable && drawRelocationEnabled(), programs[i].hiddenUserWords, stageCapture.supplied);
            variant->decodePointerWords = decodePointerWords & variant->relocatableWords;
            if (relocatable && drawRelocationEnabled()) {
                variant->forwardedWords = stageCapture.forwardedWords;
                for (const auto& read : decodeReads[i]) variant->forwardedWords &= ~(std::uint64_t {3} << read.word);
            }
            if (relocatable) tagUserValueWords(*variant, programs[i]);
            if (drawStageDataHits() && stageCapture.capture != nullptr && !stageCapture.capture->readTrace.leaves.empty()) recordStageDataPositions(*variant, *stageCapture.capture, decodeReads[i]);
            if (traceDrawCache() && entry != nullptr && matched[i] == nullptr && i < entry->stages.size()) {
                const auto& variants = entry->stages[i];
                const auto front = std::find_if(variants.begin(), variants.end(), [&](const std::shared_ptr<DispatchVariant>& kept) { return kept->pushOffset == variant->pushOffset; });
                if (front != variants.end() && (*front)->runs == variant->runs && CapturedWordCount(**front) == variant->words.size()) {
                    ++differingSameRuns;
                    const auto keptWords = CapturedWords(**front);
                    for (std::size_t w = 0; w < variant->words.size(); ++w) differingWords += keptWords[w] != variant->words[w] ? 1u : 0u;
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
                const auto words = stageData[i].compiled != nullptr ? stageData[i].words : CapturedWords(*matched[i]);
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
            if (DrawCacheSharedPages() && variant->linking == nullptr) ShareCapturedWords(*variant);
            fresh[i] = std::move(variant);
        }
        const bool admitted = insertDrawEntry(drawKey, fresh, registerKey ? decode : nullptr, registerKey && drawDataHits() ? shapeKey : 0, replaceShape);
        std::uint64_t dataInserts = 0, dataPositions = 0;
        for (std::size_t i = 0; admitted && i < programs.size(); ++i) {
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
    } else {
        std::lock_guard cacheLock(drawCacheMutex);
        learnPendingRelocation(drawKey);
    }
}

}
