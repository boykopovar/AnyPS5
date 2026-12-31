#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "PipelineSpecialization.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawProgramTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawTargetHistory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BarycentricGeometryCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "SpirvBackend/SpirvVertexLayer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/general/LogMacros.hpp"
#include <x86intrin.h>
#include <atomic>
#include <array>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <unordered_set>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <atomic>
#include <exception>
#include <limits>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::size_t MaxPendingRelocations = 1024;

std::atomic<Driver::IndirectRecordHook> indirectRecordHook{nullptr};

void RunIndirectRecordHook(const VulkanDevice& device, const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages, std::uint32_t record) {
    if (const auto hook = indirectRecordHook.load(std::memory_order_acquire)) hook(device, graphics, stages, record);
}

bool TraceShaderCorrelation() {
    static const bool enabled = std::getenv("APS5_TRACE_SHADER_CORRELATION") != nullptr;
    return enabled && AgcDriver::CaptureTrace::Enabled();
}

std::atomic<std::uint64_t>& NextDrawTraceToken() {
    static std::atomic<std::uint64_t> next{0};
    return next;
}

std::string ExceptionReason(const std::exception_ptr& failure) {
    try {
        if (failure != nullptr) std::rethrow_exception(failure);
    } catch (const std::exception& error) {
        return error.what();
    } catch (...) {
    }
    return "unknown exception";
}

const char* ExceptionType(const std::exception_ptr& failure) {
    try {
        if (failure != nullptr) std::rethrow_exception(failure);
    } catch (const std::exception& error) {
        return typeid(error).name();
    } catch (...) {
    }
    return "unknown";
}

void TraceMaterializationFailure(std::uint64_t token, const Submission& submission, std::size_t packetOffset, const char* phase, std::size_t completedSubdraws, const std::exception_ptr& failure) {
    if (token == 0) return;
    try {
        const auto reason = ExceptionReason(failure);
        AgcDriver::CaptureTrace::Log("draw-materialization-failed token=%llu submission=%llu queue=%x offset=%zu phase=%s exception=%s reason=%.256s completedSubdraws=%zu",
                static_cast<unsigned long long>(token), static_cast<unsigned long long>(submission.serial), submission.queue, packetOffset, phase, ExceptionType(failure), reason.c_str(), completedSubdraws);
    } catch (...) {

    }
}

void TraceDrawAttemptFailure(std::uint64_t token, const char* phase, const char* outcome, std::uint64_t submission, std::uint32_t queue, std::size_t packetOffset, std::string_view reason, std::string_view exceptionType = "none") {
    if (token == 0) return;
        AgcDriver::CaptureTrace::LogBestEffort("draw-attempt-failed token=%llu phase=%s outcome=%s submission=%llu queue=%x offset=%zu exception=%s reason=%.256s",
            static_cast<unsigned long long>(token), phase, outcome, static_cast<unsigned long long>(submission), queue, packetOffset, exceptionType.data(), reason.data());
}

void TraceDrawAttemptException(std::uint64_t token, const char* phase, std::uint64_t submission, std::uint32_t queue, std::size_t packetOffset, const std::exception_ptr& failure) noexcept {
    try {
        TraceDrawAttemptFailure(token, phase, "exception", submission, queue, packetOffset, ExceptionReason(failure), ExceptionType(failure));
    } catch (...) {

    }
}

}

DrawVerdict Driver::drawLateTestMergeSplit(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::size_t packetOffset, const DrawSplit& split, std::string& rejected) {
    const auto targets = split.targets;
    require(targets != 0 && queue.context.contains(0x8e) && queue.context.contains(0x200), "a late-test merge split needs its target bits, CB_TARGET_MASK and DB_DEPTH_CONTROL");
    require(split.width != 0 && split.height != 0 && !queue.splitRenderExtent, "a late-test merge split needs the unsplit draw's render extent and runs one split at a time");
    const auto mask = readRegister(queue.context, 0x8e);
    const auto depthControl = readRegister(queue.context, 0x200);
    struct Restore {
        QueueState& queue;
        std::uint32_t mask;
        std::uint32_t depthControl;
        ~Restore() {
            queue.context[0x8e] = mask;
            queue.context[0x200] = depthControl;
            queue.splitRenderExtent.reset();
            queue.splitPrepare = false;
            queue.splitCensusCounted = false;
        }
    } restore{queue, mask, depthControl};
    queue.splitRenderExtent = std::array<std::uint32_t, 2>{split.width, split.height};
    const auto mergeControl = (depthControl & ~0x74u) | (static_cast<std::uint32_t>(VK_COMPARE_OP_EQUAL) << 4u);
    const auto pass = [&](bool merge, bool prepare) {
        queue.context[0x8e] = merge ? mask & targets : mask & ~targets;
        queue.context[0x200] = merge ? mergeControl : depthControl;
        queue.splitPrepare = prepare;
        DrawSplit splitAgain;
        const auto verdict = draw(queue, packet, submission, packetOffset, rejected, splitAgain);
        require(verdict != DrawVerdict::Split, merge ? "the merge pass of a late-test merge split still writes depth or stencil" : "the depth pass of a late-test merge split asked to split again");
        return verdict;
    };
    std::optional<SynchronousDrawCompileScope> preparing;
    if (split.synchronousCompile) preparing.emplace();
    if (pass(false, true) == DrawVerdict::Rejected || pass(true, true) == DrawVerdict::Rejected) return DrawVerdict::Rejected;
    const SynchronousDrawCompileScope synchronous;
    const auto depthPass = pass(false, false);
    if (depthPass == DrawVerdict::Rejected) return depthPass;
    const auto mergePass = pass(true, false);
    if (mergePass == DrawVerdict::Rejected) return mergePass;
    return depthPass == DrawVerdict::Drawn || mergePass == DrawVerdict::Drawn ? DrawVerdict::Drawn : DrawVerdict::Nothing;
}

namespace {

DrawTargetHistory& drawTargetHistory() {
    static auto& history = *new DrawTargetHistory;
    return history;
}

}

struct DrawTail {
    using GpuLock = std::unique_lock<std::remove_reference_t<decltype(GuestMemory::GpuMutex())>>;
    bool profile = false;
    std::array<double, DrawDriverPhaseCount> phaseMs{};
    std::uint64_t captures = 0;
    std::chrono::steady_clock::time_point phaseLap{};
    std::chrono::steady_clock::time_point handedAt{};
    DrawPhaseTiming phaseTiming{false, phaseMs, phaseLap};
    Pm4::DrawParameters drawParameters{};
    Pm4::DrawParameters resolvedParameters{};
    std::vector<DrawUserPatch> userPatches;
    std::shared_ptr<DrawEntry> relocationDonor;
    std::uint64_t drawIdentity = 0;
    std::uint64_t drawAlias = 0;
    bool lookupDeferred = false;
    bool behindWait = false;
    bool synchronousCompile = false;
    bool pipelined = false;
    bool traceIndirect = false;
    std::uint64_t dumpTarget = 0;
    std::uint64_t dumpSlot1 = 0;
    std::shared_ptr<VulkanDevice> localDevice;
    bool registerKey = false;
    std::uint64_t drawKey = 0;
    std::shared_ptr<DrawEntry> entry;
    std::shared_ptr<const DrawDecode> decode;
    std::shared_ptr<const DrawDecode> relocatedDecode;
    std::shared_ptr<DrawEntry> dataEntry;
    std::uint64_t shapeKey = 0;
    std::uint64_t thinKey = 0;
    std::uint64_t thinShape = 0;
    std::shared_ptr<const ThinDrawWordsJob> thinJob;
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    std::vector<DrawProgram> writablePrograms;
    const std::vector<DrawProgram>* programs = nullptr;
    std::vector<ShaderRecompiler::MemoryRegion> memory;
    std::vector<ShaderRecompiler::LinkedProgram> linked;
    std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>> vertexInfos;
    std::vector<std::vector<Graphics::DecodeRead>> decodeReads;
    std::unique_ptr<ShaderMemory> shaderMemory;
    std::vector<ShaderRecompiler::RecompileResult> results;
    std::vector<std::shared_ptr<const ShaderRecompiler::RecompileResult>> compiledStages;
    std::vector<Graphics::CompiledShader> stages;
    std::uint32_t pushCursorBytes = 0;
    std::vector<const ShaderRecompiler::RecompileResult*> programResults;
    std::vector<StageCapture> stageCaptures;
    std::vector<std::shared_ptr<DispatchVariant>> matched;
    std::vector<std::vector<ShaderRecompiler::MemoryRegion>> matchedRegions;
    std::vector<std::shared_ptr<DispatchVariant>> fresh;
    std::vector<bool> recompiled;
    DrawDataCandidates dataCandidates;
    std::vector<bool> reused;
    std::vector<StageDataHit> stageData;
    bool drawHit = false;
    bool verifyHit = false;
    bool stageEntries = false;
    bool patchedStages = false;
    const Submission* submission = nullptr;
    std::uint32_t submissionQueue = 0;
    std::uint64_t submissionSerial = 0;
    std::size_t packetOffset = 0;
    std::uint32_t packetOpcode = 0;
    std::uint32_t reg207 = 0;
    bool cullRectListNan = true;
    std::uint64_t epoch = 0;
    std::optional<std::uint64_t> borderColorTable;
    QueueState* queue = nullptr;
    std::span<const std::uint32_t> packet;
    std::string* rejected = nullptr;
    DrawSplit* split = nullptr;
    std::uint64_t traceToken = 0;
    VulkanDevice::DrawTraceContext trace{};
    std::string ownRejected;
    GpuLock* gpuLock = nullptr;
    GpuLock ownLock{GuestMemory::GpuMutex(), std::defer_lock};
};

namespace {

void noteFinisherHandOff(bool handed) {
    static std::atomic<std::uint64_t> handedOff{0}, kept{0};
    static std::atomic<std::int64_t> reportedAt{0};
    (handed ? handedOff : kept).fetch_add(1, std::memory_order_relaxed);
    static const bool stats = std::getenv("APS5_PIPELINE_STATS") != nullptr || std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!stats) return;
    const auto tenSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 10;
    if (reportedAt.exchange(tenSeconds, std::memory_order_relaxed) == tenSeconds) return;
    AgcDriver::ProfilePrint_nid_no_patch("[finisher] draws (10 s): %llu handed to the draw finisher, %llu finished on the worker%s\n", static_cast<unsigned long long>(handedOff.exchange(0)), static_cast<unsigned long long>(kept.exchange(0)), DrawFinisher::DrainText().c_str());
}

}

namespace {

bool BuildsEarlyTestsModule(const std::shared_ptr<VulkanDevice>& device, const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages) {
    return device != nullptr && graphics.pixelEarlyZ && Graphics::PartialSampleMask(graphics) && Graphics::DepthStencilTests(graphics) && Graphics::SampleMaskAfterEarlyTests(device->graphicsContext(), graphics, stages);
}

void QueueLibrariesAhead(const std::shared_ptr<VulkanDevice>& device, const Graphics::ShaderStages& stageSet, const std::vector<Graphics::CompiledShader>& stages, const std::vector<std::shared_ptr<const ShaderRecompiler::RecompileResult>>& compiledStages, const std::vector<StageCapture>& captures, const std::vector<StageDataHit>& stageData, const std::vector<std::shared_ptr<DispatchVariant>>& matched, const std::vector<std::shared_ptr<DispatchVariant>>& fresh) {
    static const bool enabled = std::getenv("APS5_NO_LIBRARIES_AHEAD") == nullptr;
    if (!enabled || device == nullptr || !device->QueueGraphicsLibrariesAhead(stages)) return;
    std::vector<std::shared_ptr<const void>> candidates(compiledStages.begin(), compiledStages.end());
    for (const auto& capture : captures) candidates.insert(candidates.end(), {capture.compiled, capture.registeredViews});
    for (const auto& hit : stageData) candidates.push_back(hit.compiled);
    for (const auto* variants : {&matched, &fresh}) {
        for (const auto& variant : *variants) {
            if (variant != nullptr) candidates.insert(candidates.end(), {variant->compiled, variant->registeredViews});
        }
    }
    std::vector<std::shared_ptr<const void>> owners;
    const auto own = [&](const void* pointer) {
        if (pointer == nullptr) return true;
        const auto found = std::ranges::find_if(candidates, [&](const std::shared_ptr<const void>& owner) { return owner.get() == pointer; });
        if (found == candidates.end()) return false;
        owners.push_back(*found);
        return true;
    };
    if (!std::ranges::all_of(stages, [&](const Graphics::CompiledShader& stage) { return own(stage.program) && own(stage.registeredImageViews); })) return;
    SubmitUrgentLibraryPrebuild([device, stageSet, stages, owners = std::move(owners)] {
        try {
            static_cast<void>(device->PrebuildGraphicsLibrariesOnFirstVisit(stageSet, stages, true));
        } catch (const std::exception& error) {
            APS5_LOG_OUT("shader library prebuild skipped: %s", error.what());
        }
    });
}

}

namespace {

std::vector<std::pair<std::uint64_t, std::uint64_t>> IndirectRecordViews(const Pm4::DrawParameters::IndirectDraw& indirect) {
    auto views = Graphics::GuestViewsOf(indirect.arguments, static_cast<std::size_t>(std::max<std::uint64_t>(indirect.RangeBytes(), indirect.recordBytes)));
    if (indirect.countIndirect) {
        const auto count = Graphics::GuestViewsOf(indirect.countAddress, sizeof(std::uint32_t));
        views.insert(views.end(), count.begin(), count.end());
    }
    return views;
}

std::vector<Pm4::DrawArguments> ReadIndirectRecords(const Pm4::DrawParameters::IndirectDraw& indirect) {
    for (const auto& [begin, end] : IndirectRecordViews(indirect)) GuestMemory::FlushGpuWrites(begin, static_cast<std::size_t>(end - begin));
    const auto count = indirect.countIndirect ? std::min(Pm4::ReadDrawCount(indirect), indirect.count) : indirect.count;
    std::vector<Pm4::DrawArguments> records;
    records.reserve(count);
    for (std::uint32_t record = 0; record < count; ++record) records.push_back(Pm4::ReadDrawArguments(indirect, record));
    return records;
}

constexpr std::uint32_t SettledScanRecords = 1024;

template<typename Draws>
bool AnyRecordSeemsToDraw(const Pm4::DrawParameters::IndirectDraw& indirect, const Draws& draws) {
    const auto count = std::min(indirect.countIndirect ? Pm4::ReadDrawCountUnsynced(indirect) : indirect.count, indirect.count);
    for (std::uint32_t record = 0; record < std::min(count, SettledScanRecords); ++record) {
        if (draws(Pm4::ReadDrawArgumentsUnsynced(indirect, record))) return true;
    }
    return false;
}

enum class HeldReason : std::size_t { Known, NoDecode, Size, NullVertex, NullFragment, NullOther, Bda, Buffer, Storage, Gds, Count };
std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(HeldReason::Count)> heldReasons{};

void noteHeld(HeldReason reason) {
    heldReasons[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
    static const bool profile = std::getenv("APS5_PIPELINE_STATS") != nullptr || std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    static std::atomic<std::uint64_t> total{0};
    const auto count = ++total;
    if (count % 262144u != 0u && (count > 262144u || (count & (count - 1u)) != 0u)) return;
    constexpr std::array<const char*, static_cast<std::size_t>(HeldReason::Count)> names{"targets only", "no decode", "stage count", "no variant (vertex)", "no variant (fragment)", "no variant (other)", "BDA stores", "written buffer", "storage image", "GDS"};
    std::string text;
    for (std::size_t i = 0; i < names.size(); ++i) {
        char item[64];
        std::snprintf(item, sizeof(item), "%s %s %llu", i == 0 ? "" : ",", names[i], static_cast<unsigned long long>(count >= 262144u ? heldReasons[i].exchange(0) : heldReasons[i].load()));
        text += item;
    }
    AgcDriver::ProfilePrint_nid_no_patch("[finisher-held] held draws' writes:%s\n", text.c_str());
}

std::optional<HeldReason> writesBeyondTargets(const ShaderRecompiler::RecompileResult& compiled) {
    using Role = ShaderRecompiler::DescriptorRole;
    for (const auto& binding : compiled.bindings) {
        if (binding.role == Role::BdaPagetable && Graphics::ShaderStoresThroughAddresses(compiled.spirv)) return HeldReason::Bda;
        if (binding.role == Role::Gds) return HeldReason::Gds;
        if (binding.role == Role::GuestBuffers) {
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                if (element >= binding.bufferWritten.size() || binding.bufferWritten[element]) return HeldReason::Buffer;
            }
        }
        if (binding.role == Role::GuestImages && binding.kind == ShaderRecompiler::DescriptorKind::StorageImage) {
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                if (element >= binding.imageWritten.size() || binding.imageWritten[element]) return HeldReason::Storage;
            }
        }
    }
    return std::nullopt;
}

bool DrawTableSnapshotEnabled() {
    return Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::TableSnapshot);
}

void KeepUserDataTables(ShaderMemory& memory, const std::vector<DrawProgram>& programs) {
    for (const auto& program : programs) {
        const std::span<const std::uint32_t> userData = program.userData;
        for (std::size_t index = 0; index + 1u < userData.size(); ++index) {
            if (userData[index + 1u] > 0xffffu) continue;
            const auto address = static_cast<std::uint64_t>(userData[index]) | (static_cast<std::uint64_t>(userData[index + 1u]) << 32u);
            if (address != 0) static_cast<void>(memory.KeepTable(address));
        }
    }
}

DrawFinisher::Pending heldWrites(const DrawTail& tail) {
    DrawFinisher::Pending held;
    held.key = tail.drawKey;
    held.shape = tail.shapeKey;
    if (tail.decode == nullptr) {
        noteHeld(HeldReason::NoDecode);
        return held;
    }
    if (tail.matched.size() != tail.programs->size()) {
        noteHeld(HeldReason::Size);
        return held;
    }
    const auto& roles = tail.decode->roles;
    for (std::size_t i = 0; i < tail.matched.size(); ++i) {
        if (i < roles.size() && roles[i] == ShaderRecompiler::ProgramRole::GeometryBack) continue;
        const auto& variant = tail.matched[i];
        if (variant == nullptr || variant->compiled == nullptr) {
            const bool candidates = !tail.drawHit && i < tail.dataCandidates.size() && !tail.dataCandidates[i].empty();
            const auto& program = (*tail.programs)[i];
            if (!candidates && program.snapshot != nullptr && !ProgramWritesMemory(*program.snapshot, program.codeOffset) && (program.tailContinuation == nullptr || !ProgramWritesMemory(*program.tailContinuation, 0))) continue;
            if (!candidates) {
                const auto stage = (*tail.programs)[i].binary.stage;
                noteHeld(stage == ShaderRecompiler::ShaderStage::Fragment ? HeldReason::NullFragment : stage == ShaderRecompiler::ShaderStage::Vertex ? HeldReason::NullVertex : HeldReason::NullOther);
                return held;
            }
            for (const auto& [candidate, regions] : tail.dataCandidates[i]) {
                if (candidate == nullptr || candidate->compiled == nullptr) {
                    noteHeld(HeldReason::NullOther);
                    return held;
                }
                if (const auto reason = writesBeyondTargets(*candidate->compiled)) {
                    noteHeld(*reason);
                    return held;
                }
            }
            continue;
        }
        if (const auto reason = writesBeyondTargets(*variant->compiled)) {
            noteHeld(*reason);
            return held;
        }
        if (i < tail.stageData.size() && tail.stageData[i].compiled != nullptr) {
            if (const auto reason = writesBeyondTargets(*tail.stageData[i].compiled)) {
                noteHeld(*reason);
                return held;
            }
        }
    }
    noteHeld(HeldReason::Known);
    held.writes = DrawWriteRanges(tail.decode->state, {}, ExactDrawWrites());
    held.unknown = false;
    return held;
}

bool DeferredDrawLookup() {
    static const bool enabled = std::getenv("APS5_NO_DEFERRED_DRAW_LOOKUP") == nullptr;
    return enabled;
}

void DecodeStageVertexInfo(DrawTail& tail, std::size_t i) {
    using Stage = ShaderRecompiler::ShaderStage;
    using Role = ShaderRecompiler::ProgramRole;
    const auto& program = (*tail.programs)[i];
    if (program.binary.stage == Stage::Fragment || tail.decode->roles[i] == Role::GeometryBack) return;
    const auto& graphics = tail.decode->state;
    auto& info = tail.vertexInfos[i];
    info = DecodeOrderedVertexStageInfo(program.binary.header, program.binary.headerAddress, program.userData, tail.decodeReads[i], 8u - program.firstUserSgpr);
    if (!info) return;
    info->paClVsOutCntl = PositionExportLayout(program.snapshot.get(), program.codeOffset, program.binary.code, tail.reg207, program.tailContinuation.get()) | graphics.layerExports | graphics.viewportExports;
    info->depthRemapMode = graphics.depthRemap.mode;
    Graphics::ApplyPointSize(graphics, *info);
    Graphics::ApplyInstanceStepRate(graphics, *info);
}

bool EmptyIndirectSkip() {
    static const bool enabled = std::getenv("APS5_NO_EMPTY_INDIRECT_SKIP") == nullptr;
    return enabled;
}

void FinishLeaseWritesBeforeRead() {
    if (!Graphics::LeaseWritesMayBePending()) return;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Indirect);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    Graphics::FinishLeaseWrites();
}

struct CpuIndirectProgramsStorage {};

struct CpuIndirectProgram {
    bool classified = false;
    std::uint64_t variant = 0;
};

std::unordered_map<std::uint64_t, CpuIndirectProgram>& CpuIndirectPrograms() {
    return HostThreadLocal<std::unordered_map<std::uint64_t, CpuIndirectProgram>, CpuIndirectProgramsStorage>();
}

}

std::uint64_t& DrawEntryTsc();

void Driver::SetIndirectRecordHook(IndirectRecordHook hook) {
    indirectRecordHook.store(hook, std::memory_order_release);
}

DrawVerdict Driver::draw(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::size_t packetOffset, std::string& rejected, DrawSplit& split) {
    static const bool entryTicks = std::getenv("APS5_WORKER_TICKS") != nullptr;
    if (entryTicks) DrawEntryTsc() = __rdtsc();
    PerformanceTimer timing("Driver.Draw");
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto tailHolder = std::make_shared<DrawTail>();
    auto& tail = *tailHolder;
    runDrawEntryHook();
    tail.behindWait = unsatisfiedWaitPending();
    tail.borderColorTable = Graphics::BorderColorTableBase(queue.context, Graphics::GraphicsBorderColorBase);
    auto& phaseMs = tail.phaseMs;
    auto& captures = tail.captures;
    auto& phaseLap = tail.phaseLap;
    phaseLap = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    tail.profile = profile;
    tail.phaseTiming.profile = profile;
    auto& phaseTiming = tail.phaseTiming;
    if (profile && packetStartedAt() != std::chrono::steady_clock::time_point{}) phaseMs[DrawRowPrologue] = std::chrono::duration<double, std::milli>(phaseLap - packetStartedAt()).count();

    const auto drawn = [&] {
        phaseTiming.Phase(DrawRowVectors);
        if (!profile) return DrawVerdict::Drawn;
        auto& pending = pendingDrawPhases();
        pending.phases = true;
        pending.captures = captures;
        pending.ms = phaseMs;
        pending.tailAt = phaseLap;
        return DrawVerdict::Drawn;
    };
    const std::uint64_t traceToken = TraceShaderCorrelation() ? NextDrawTraceToken().fetch_add(1, std::memory_order_relaxed) + 1 : 0;
    if (traceToken != 0) {
        AgcDriver::CaptureTrace::LogBestEffort("draw-attempt token=%llu submission=%llu queue=%x offset=%zu",
                static_cast<unsigned long long>(traceToken), static_cast<unsigned long long>(submission.serial), submission.queue, packetOffset);
    }
    auto& drawParameters = tail.drawParameters;
    try {
        drawParameters = Pm4::ResolveDraw(packet, queue);
        tail.resolvedParameters = drawParameters;
    } catch (...) {
        TraceDrawAttemptException(traceToken, "resolve-draw", submission.serial, submission.queue, packetOffset, std::current_exception());
        throw;
    }
    tail.pipelined = DrawPipeline::Active();
    const bool pipelined = tail.pipelined;
    static const bool pipelinedIndirect = std::getenv("APS5_NO_PIPELINED_INDIRECT") == nullptr;
    const auto recordViews = drawParameters.indirect ? IndirectRecordViews(*drawParameters.indirect) : std::vector<std::pair<std::uint64_t, std::uint64_t>>{};
    if (pipelined && drawParameters.indirect) {
        auto& pipeline = DrawPipeline::Queue0();
        const bool overlaps = pipeline.Busy() && pipeline.OverlapsAny(recordViews);
        const bool underImage = !overlaps && (pipeline.Busy() || DrawFinisher::Busy()) && Graphics::StorageTexture::AnyPendingOverlaps(recordViews);
        if (!pipelinedIndirect || overlaps || underImage) pipeline.Drain(DrawPipeline::DrainReason::Indirect, 0x100, overlaps ? "arguments_queued" : underImage ? "arguments_under_image" : "unpipelined");
    }
    auto& traceIndirect = tail.traceIndirect;
    if (const auto verdict = precheckDraw(queue, submission, packetOffset, packet, drawParameters, rejected, traceIndirect)) {
        TraceDrawAttemptFailure(traceToken, "precheck", "rejected", submission.serial, submission.queue, packetOffset, rejected);
        return *verdict;
    }
    phaseTiming.Phase(DrawRowPrecheck);
    using Role = ShaderRecompiler::ProgramRole;

    static const bool dumpGraphics = std::getenv("APS5_DUMP_GRAPHICS_SHADERS") != nullptr;
    static const std::uint64_t dumpTarget = [] { const char* text = std::getenv("APS5_DUMP_DRAW_SHADERS"); return text ? std::strtoull(text, nullptr, 16) : 0ull; }();

    static const std::uint64_t dumpSlot1 = [] { const char* text = std::getenv("APS5_DUMP_DRAW_SLOT1"); return text ? std::strtoull(text, nullptr, 16) : 0ull; }();

    static const bool lockedPrepare = std::getenv("APS5_LOCKED_DRAW_PREPARE") != nullptr;
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
    auto& localDevice = tail.localDevice;
    if (lockedPrepare) {

        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Draw);
        gpuLock.lock();
        timing.Mark("gpu_mutex_wait");
        phaseTiming.Phase(DrawRowLockWait);
        if (device == nullptr) device = std::make_shared<VulkanDevice>();
        localDevice = device;

        recordLabelsForPacket(localDevice.get(), submission.queue);
        phaseTiming.Phase(DrawRowLabels);
    } else if ((localDevice = device.Load()) == nullptr) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Draw);
        std::lock_guard createLock(GuestMemory::GpuMutex());
        if (device == nullptr) device = std::make_shared<VulkanDevice>();
        localDevice = device;
    }
    timing.Mark("device_setup");
    phaseTiming.Phase(DrawRowVectors);

    const auto forced = std::exchange(forcedThin, std::nullopt);
    if (forced.has_value()) {
        tail.thinKey = forced->key;
        tail.thinShape = forced->shape;
        tail.thinJob = forced->job;
    } else if (ThinDrawEnabled() && pipelined && !drawParameters.indirect && !queue.splitRenderExtent && !queue.splitPrepare && !lockedPrepare && !profile && deferredLabels().labels.empty()) {
        if (RunAheadEnabled() && submission.queue == 0) {
            auto task = thinPrepare(queue, submission, packet, drawParameters, localDevice, tail.thinShape, true);
            if (task != nullptr && runAheadDispatch(queue, submission, packet, packetOffset, task)) return drawn();
            runAheadDrain(queue, submission);
            if (task != nullptr) {
                auto result = ThinRun(*task, true);
                if (thinFinish(*task, result, tail.thinJob)) return drawn();
                tail.thinKey = result.thinKey;
            }
        } else if (thinDraw(queue, submission, packet, drawParameters, localDevice, tail.thinKey, tail.thinShape, tail.thinJob)) {
            return drawn();
        }
    }
    if (runAheadPending()) runAheadDrain(queue, submission);
    const bool useDrawEntries = drawEntries() && !ShaderRecompiler::DebugProbeActive() && !dumpGraphics && dumpTarget == 0 && dumpSlot1 == 0 && drawEntriesThisDraw();
    tail.registerKey = useDrawEntries && registerKeyEnabled();
    const bool registerKey = tail.registerKey;
    auto& drawKey = tail.drawKey;
    std::array<std::uint64_t, 5> drawKeyComponents{};
    auto& entry = tail.entry;
    auto& decode = tail.decode;
    auto& dataEntry = tail.dataEntry;
    auto& shapeKey = tail.shapeKey;
    auto& drawIdentity = tail.drawIdentity;
    auto& drawAlias = tail.drawAlias;
    auto& userPatches = tail.userPatches;
    if (registerKey) {
        const auto keyStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        std::shared_ptr<const DrawRelocation> relocation;
        bool aliasFirst = false;
        if (drawRelocationEnabled()) {
            drawIdentity = drawIdentityKey(queue, *submission.shaders);
            std::lock_guard cacheLock(drawCacheMutex);
            const auto known = drawRelocations.find(drawIdentity);
            if (known != drawRelocations.end()) {
                auto& trial = drawRelocationTrials[drawIdentity];
                if (trial.idle != 0) --trial.idle;
                else relocation = known->second;
                aliasFirst = relocation != nullptr && trial.productive;
            }
        }
        drawKey = drawRegisterKey(queue, *submission.shaders, localDevice->Serial(), &shapeKey, traceDrawCache() ? &drawKeyComponents : nullptr, aliasFirst ? relocation.get() : nullptr, aliasFirst ? &drawAlias : nullptr);
        DrawPipeline::NoteDrawKey(drawKey, shapeKey);
        if (DrawFinisher::Busy()) {
            bool shapeMatters = false;
            if (DrawFinisher::Overlap() && drawDataHits()) {
                std::lock_guard peekLock(drawCacheMutex);
                const auto shape = drawShapes.find(shapeKey);
                shapeMatters = !drawCache.contains(drawKey) && (shape == drawShapes.end() || !drawCache.contains(shape->second));
            }
            const bool drain = !DrawFinisher::Overlap() || DrawFinisher::Get().PendingKey(drawKey, shapeMatters ? shapeKey : 0);
            if (drain) DrawFinisher::Get().Drain();
            if (DrawFinisher::Overlap()) DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Lookup, drain);
        }
        std::unique_lock cacheLock(drawCacheMutex);
        ++drawEntryCounters.lookups;
        ++drawEntryCounters.registerKeyLookups;
        if (profile) drawEntryCounters.keyUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - keyStart).count();
        const auto found = drawCache.find(drawKey);
        const bool missed = found == drawCache.end();
        if (found != drawCache.end()) {
            entry = found->second;
            decode = entry->decode;
        } else {
            ++drawEntryCounters.absent;
            if (relocation != nullptr && !aliasFirst) {
                cacheLock.unlock();
                drawRegisterKey(queue, *submission.shaders, localDevice->Serial(), nullptr, nullptr, relocation.get(), &drawAlias);
                cacheLock.lock();
            }
            if (drawIdentity != 0) {
                if (drawRelocationsPending.size() >= MaxPendingRelocations) drawRelocationsPending.clear();
                drawRelocationsPending[drawKey] = {drawKey, drawAlias, drawIdentity};
            }
            if (drawAlias != 0) findRelocationDonor(queue, drawAlias, tail.relocationDonor, decode, userPatches);
            if (relocation != nullptr) {
                auto& trial = drawRelocationTrials[drawIdentity];
                ++trial.lookups;
                if (trial.lookups >= DrawRelocationTrial::Window) {
                    trial.productive = trial.hits * DrawRelocationTrial::MinimumHitShare >= trial.lookups;
                    if (!trial.productive) trial.idle = DrawRelocationTrial::IdleDraws;
                    trial.lookups = trial.hits = 0;
                }
            }
            if (traceDrawCache()) {
                auto& counters = drawEntryCounters;
                if (traceKeysEvicted.contains(drawKey)) ++counters.absentEvicted;
                else if (traceKeysSeen.contains(drawKey)) ++counters.absentNeverInserted;
                else if (traceShapes.contains(shapeKey)) ++counters.absentUserWords;
                else ++counters.absentNewRegisters;
            }
            if (decode == nullptr && drawDataHits() && !drawParameters.indirect) {
                if (const auto shape = drawShapes.find(shapeKey); shape != drawShapes.end()) {
                    const auto kept = drawCache.find(shape->second);
                    if (kept != drawCache.end() && kept->second->decode != nullptr && kept->second->shape == shapeKey) dataEntry = kept->second;
                }
                if (dataEntry != nullptr) {
                    ++drawEntryCounters.dataHits;
                    drawCacheUseful().fetch_add(1, std::memory_order_relaxed);
                    if (const auto pending = drawRelocationsPending.find(drawKey); pending != drawRelocationsPending.end()) pending->second.donor = dataEntry;
                }
            }
        }
        if (traceDrawCache()) traceDrawKeyLookup(drawKeyComponents, missed);
        if (traceDrawCache()) {
            traceInsert(traceKeysSeen, drawKey);
            traceInsert(traceShapes, shapeKey);
        }
        maybeReportDrawCache(profile);
    }
    if (decode != nullptr && !DecodeProgramsCurrent(*decode, *submission.shaders)) {
        userPatches.clear();
        tail.relocationDonor = nullptr;
        std::lock_guard cacheLock(drawCacheMutex);
        eraseDrawEntry(drawKey, entry);
        ++drawEntryCounters.absent;
        entry = nullptr;
        decode = nullptr;
    }
    if (dataEntry != nullptr && !DecodeProgramsCurrent(*dataEntry->decode, *submission.shaders)) dataEntry = nullptr;
    phaseTiming.Phase(DrawRowKeyLookupValidate);

    if (dataEntry != nullptr) {
        auto refreshed = std::make_shared<DrawDecode>(*dataEntry->decode);
        for (auto& program : refreshed->programs) {
            ReadUserWords(queue, program, false);
            if (program.merged) InitializeMerged(queue, program, program.mergedPointer, program.mergedPointerRequired, false);
        }
        if (verifyDrawDataHits()) {
            const auto full = decodeDraw(queue, submission, localDevice->graphicsContext());
            if (!sameDecode(*refreshed, *full)) {
                std::size_t differing = 0;
                while (differing < full->programs.size() && differing < refreshed->programs.size() && full->programs[differing].userData == refreshed->programs[differing].userData) ++differing;
                char message[320];
                std::snprintf(message, sizeof(message), "APS5_VERIFY_DRAW_DATA_HITS: a data-only hit's decode differs from the full decode (key 0x%llx, shape 0x%llx, %zu / %zu programs, first with differing user words %zu, path %u / %u, target 0x%llx / 0x%llx)", static_cast<unsigned long long>(drawKey), static_cast<unsigned long long>(shapeKey), refreshed->programs.size(), full->programs.size(), differing, static_cast<unsigned>(refreshed->state.stages.path), static_cast<unsigned>(full->state.stages.path), static_cast<unsigned long long>(refreshed->state.color.address), static_cast<unsigned long long>(full->state.color.address));
                throw std::runtime_error(message);
            }
        }
        decode = std::move(refreshed);
    }
    if (decode != nullptr && !userPatches.empty() && verifyDrawRecipe()) {
        auto patched = std::make_shared<DrawDecode>(*decode);
        for (const auto& patch : userPatches) patched->programs.at(patch.program).userData.at(patch.index) = patch.value;
        decode = std::move(patched);
    }
    try {
        resolveDrawDecode(queue, submission, localDevice->graphicsContext(), decode, registerKey, drawKey, profile);
    } catch (...) {
        TraceDrawAttemptFailure(traceToken, "decode", "exception", submission.serial, submission.queue, packetOffset, ExceptionReason(std::current_exception()));
        throw;
    }
    const auto& graphics = decode->state;
    if (std::ranges::any_of(decode->programs, [](const DrawProgram& program) { return SkippedShader(program.binary.codeAddress); })) {
        NoteResultWarning(ResultWarning::DrawSkipped);
        return drawn();
    }
    const auto waitsForShaders = [&] { return AsyncDrawCompile() && (!drawTargetHistory().Redrawn(graphics, flipsCounted.load(std::memory_order_relaxed)) || !graphics.depthTest || graphics.depthCompare == VK_COMPARE_OP_ALWAYS); };
    const auto writesMemory = [](const DrawProgram& program) { return ProgramWritesMemory(*program.snapshot, program.codeOffset) || (program.tailContinuation != nullptr && ProgramWritesMemory(*program.tailContinuation, 0)); };
    if (const auto targets = Graphics::LateTestMergeSplitTargets(queue.context, graphics, decode->pixel, localDevice->Target().supportedCapabilities); targets != 0 && std::ranges::none_of(decode->programs, writesMemory)) {
        split = {targets, graphics.renderExtent.width, graphics.renderExtent.height, waitsForShaders()};
        return DrawVerdict::Split;
    }
    auto& pixel = tail.pixel;
    pixel = decode->pixel;
    const bool writesPrograms = graphics.stages.mesh || drawParameters.indirect || !userPatches.empty();
    auto& writablePrograms = tail.writablePrograms;
    if (writesPrograms) writablePrograms = decode->programs;
    for (const auto& patch : userPatches) writablePrograms[patch.program].userData[patch.index] = patch.value;
    tail.programs = writesPrograms ? &writablePrograms : &decode->programs;
    const auto& programs = *tail.programs;
    const bool emptyIndirectSkip = EmptyIndirectSkip();
    auto& cpuIndirectPrograms = CpuIndirectPrograms();
    const auto recordDraws = [&](const Pm4::DrawArguments& arguments) { return arguments.count != 0 && arguments.instances != 0 && (!drawParameters.indexed || !drawParameters.indirect->indexLimitKnown || arguments.firstVertexOrIndex < drawParameters.indexCount); };
    const auto recordsUnqueued = [&] {
        static const bool settledReads = std::getenv("APS5_NO_SETTLED_INDIRECT_READ") == nullptr;
        const auto& indirect = *drawParameters.indirect;
        const auto bytes = indirect.RangeBytes();
        if (!settledReads || bytes == 0 || bytes > std::numeric_limits<std::size_t>::max()) return false;
        if (bytes > UINT64_MAX - indirect.arguments || (indirect.countIndirect && indirect.countAddress > UINT64_MAX - 4u)) return false;
        const auto labelOver = [](const auto& view) { return std::ranges::any_of(deferredLabels().labels, [&](const DeferredLabel& label) { return label.address < view.second && view.first < label.address + label.size; }); };
        if (std::ranges::any_of(recordViews, labelOver)) return false;
        auto& pipeline = DrawPipeline::Queue0();
        if (DrawPipeline::Active() && pipeline.Busy() && pipeline.OverlapsAny(recordViews)) return false;
        return !DrawFinisher::Busy();
    };
    const bool checkEmpty = emptyIndirectSkip && drawParameters.indirect && !programs.empty();
    const auto known = checkEmpty ? cpuIndirectPrograms.find(programs.front().binary.codeAddress) : cpuIndirectPrograms.end();
    const bool classified = known != cpuIndirectPrograms.end() && known->second.classified;
    const bool readOnCpu = known != cpuIndirectPrograms.end() && !classified && Graphics::IndirectRecordsReadOnCpu(known->second.variant);
    if (checkEmpty && !(readOnCpu && AnyRecordSeemsToDraw(*drawParameters.indirect, recordDraws))) {
        const auto settledRecords = [&] {
            if (DrawFinisher::Busy() && DrawFinisher::Get().PendingOverlapsAny(recordViews)) return false;
            return !Graphics::IndirectRecordsPending(localDevice->graphicsContext(), recordViews);
        };
        const bool learned = readOnCpu && settledRecords();
        if (!classified && !learned) {
            const auto& indirect = *drawParameters.indirect;
            const auto readStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (recordsUnqueued()) {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Indirect);
                std::unique_lock settledLock(GuestMemory::GpuMutex(), std::try_to_lock);
                if (settledLock.owns_lock() && !Graphics::LeaseWritesPending() && localDevice->CpuReadSettled(recordViews)) {
                    const auto count = std::min(indirect.countIndirect ? Pm4::ReadDrawCount(indirect) : indirect.count, indirect.count);
                    bool any = count > SettledScanRecords;
                    for (std::uint32_t record = 0; record < count && !any; ++record) {
                        const auto arguments = Pm4::ReadDrawArguments(indirect, record);
                        any = arguments.count != 0 && arguments.instances != 0;
                    }
                    if (!any) {
                        if (profile) Graphics::CountEmptyIndirectDraw(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count());
                        timing.Mark("empty_indirect_skipped");
                        return drawn();
                    }
                }
            }
        } else {
            const auto& indirect = *drawParameters.indirect;
            recordQueuedLabelsBeforeRead(submission.queue);
            const auto readStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            FinishLeaseWritesBeforeRead();
            const auto records = ReadIndirectRecords(indirect);
            const bool any = std::any_of(records.begin(), records.end(), recordDraws);
            if (!any) {
                if (profile) Graphics::CountEmptyIndirectDraw(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count());
                timing.Mark("empty_indirect_skipped");
                return drawn();
            }
        }
    }
    const auto setMeshIndexBuffer = [&](const Pm4::DrawParameters& parameters) {
        if (!graphics.stages.mesh) return;
        auto& words = writablePrograms.front().userData;
        require(programs.front().firstUserSgpr == 0 && words.size() >= ShaderRecompiler::MeshIndexBufferUserWord + 4, "mesh program lacks the hidden user words");
        const auto descriptor = Graphics::MeshIndexBufferDescriptor(parameters);
        std::copy(descriptor.begin(), descriptor.end(), words.begin() + ShaderRecompiler::MeshIndexBufferUserWord);
    };
    if (graphics.stages.mesh) drawParameters.indexCount = tail.resolvedParameters.indexCount = drawParameters.GuestIndexCount();
    if (graphics.stages.tessellation) drawParameters.indexCount = tail.resolvedParameters.indexCount = drawParameters.PatchIndexCount(graphics.stages.tessellation->inputControlPoints);
    if (!drawParameters.indirect) setMeshIndexBuffer(drawParameters);
    else if (graphics.stages.mesh) setMeshIndexBuffer(Pm4::DrawParameters{drawParameters.indexAddress, std::max(drawParameters.indexCount, 1u), drawParameters.indexSize, 1, 0, drawParameters.indexed});
    const std::vector<Role>& roles = decode->roles;
    static const bool tracePrograms = std::getenv("APS5_TRACE_DRAW_PROGRAMS") != nullptr;
    if (tracePrograms) {
        std::vector<DrawProgramTraceEntry> identities;
        identities.reserve(programs.size());
        for (std::size_t i = 0; i < programs.size(); ++i) {
            identities.push_back({programs[i].binary.stage, roles[i], programs[i].snapshot->codeAddress, programs[i].binary.codeAddress});
        }
        const auto line = FormatDrawProgramTrace(submission.serial, submission.queue, identities);
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    phaseTiming.Phase(DrawRowDecode);

    const auto locate = [&](std::uint32_t location) -> std::optional<std::pair<std::size_t, std::size_t>> {
        const auto words = UserDataWords(programs, roles, location);
        if (words.empty()) return std::nullopt;
        return words.front();
    };
    if (drawParameters.indirect) {
        auto& indirect = *drawParameters.indirect;
        const auto sgprOf = [&](std::uint32_t location) -> std::int32_t {
            const auto word = locate(location);
            if (!word || word->first != 0) return -1;
            return static_cast<std::int32_t>(programs.front().firstUserSgpr + word->second);
        };
        indirect.baseVertexSgpr = sgprOf(indirect.baseVertexLocation);
        indirect.startInstanceSgpr = sgprOf(indirect.startInstanceLocation);
        indirect.drawIndexSgpr = sgprOf(indirect.drawIndexLocation);
        indirect.startIndexSgpr = sgprOf(indirect.startIndexLocation);
    }
    if (DrawFinisher::Busy()) {
        const bool drain = !DrawFinisher::Overlap();
        if (drain) DrawFinisher::Get().Drain();
        else DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Reads, false);
    }
    std::optional<SynchronousDrawCompileScope> synchronous;
    if (waitsForShaders()) synchronous.emplace();
    tail.synchronousCompile = SynchronousDrawCompile();
    auto& memory = tail.memory;
    auto& linked = tail.linked;
    memory.reserve(2 * programs.size() + 32);
    AppendProgramMemory(memory, programs);
    linked.reserve(programs.size());
    for (std::size_t i = 0; i < programs.size(); ++i) {
        const auto& program = programs[i];
        linked.push_back({roles[i], program.binary, program.userDataBase, program.firstUserSgpr, program.userData});
    }
    timing.Mark("prepare");
    phaseTiming.Phase(DrawRowProgramPrepare);

    tail.vertexInfos.resize(programs.size());
    tail.decodeReads.resize(programs.size());
    tail.reg207 = readRegister(queue.context, 0x207);
    if (!registerKey) {
        for (std::size_t i = 0; i < programs.size(); ++i) DecodeStageVertexInfo(tail, i);
        phaseTiming.Phase(DrawRowDecode);
    }
    auto& shaderMemory = tail.shaderMemory;
    shaderMemory = std::make_unique<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
    tail.compiledStages.reserve(programs.size());
    tail.stages.reserve(programs.size());
    tail.programResults.assign(programs.size(), nullptr);
    tail.stageCaptures.resize(programs.size());
    tail.matched.resize(programs.size());
    tail.matchedRegions.resize(programs.size());
    tail.fresh.resize(programs.size());
    tail.recompiled.assign(programs.size(), false);
    tail.dataCandidates.resize(programs.size());
    tail.reused.assign(programs.size(), false);
    tail.stageData.resize(programs.size());
    tail.stageEntries = useDrawEntries && !(graphics.stages.tessellation && !drawParameters.indirect && drawParameters.instanceCount > 1u);
    tail.submission = &submission;
    tail.traceToken = traceToken;
    tail.trace = {traceToken, submission.serial, submission.queue, packetOffset, graphics.hasColorTarget ? graphics.color.address : 0};
    const auto canHandOff = [&] { return pipelined && !drawParameters.indirect && !queue.splitRenderExtent && !lockedPrepare && !dumpGraphics && dumpTarget == 0 && dumpSlot1 == 0 && !tracePrograms && !verifyDrawDataHits() && deferredLabels().labels.empty() && DrawFinisher::Enabled(); };
    const auto cheapReader = [&](const DrawProgram& program) { return program.codeOffset == 0 && !writesMemory(program); };
    tail.lookupDeferred = DeferredDrawLookup() && tail.relocationDonor != nullptr && !verifyDrawRecipe() && canHandOff() && std::ranges::all_of(programs, cheapReader);
    if (!tail.lookupDeferred) resolveDrawStages(tail);

    tail.submissionQueue = submission.queue;
    tail.packetOpcode = (packet[0] >> 8u) & 0xffu;
    if (graphics.rectList) {
        const auto nanInfControl = queue.context.find(0x208);
        constexpr std::uint32_t vteNanControls = 0xf8u;
        constexpr std::uint32_t vsNanToInf = (1u << 8u) | (1u << 10u) | (1u << 12u);
        tail.cullRectListNan = nanInfControl == queue.context.end() || (nanInfControl->second & (vteNanControls | vsNanToInf)) == 0u;
    }
    tail.dumpTarget = dumpTarget;
    tail.dumpSlot1 = dumpSlot1;
    tail.packetOffset = packetOffset;
    const bool handOff = tail.lookupDeferred || canHandOff();
    if (handOff) {
        tail.epoch = DrawPipeline::EpochToken().load(std::memory_order_relaxed);
        tail.submissionSerial = submission.serial;
        tail.packetOffset = static_cast<std::size_t>(packet.data() - submission.commands.data());
        noteFinisherHandOff(true);
        if (DrawTableSnapshotEnabled()) KeepUserDataTables(*shaderMemory, programs);
        DrawFinisher::Pending held;
        if (DrawFinisher::Overlap()) held = heldWrites(tail);
        const auto handedVerdict = drawn();
        if (profile) tail.handedAt = std::chrono::steady_clock::now();
        DrawFinisher::Get().Enqueue([this, tailHolder] {
            auto& job = *tailHolder;
            std::optional<SynchronousDrawCompileScope> synchronousJob;
            if (job.synchronousCompile) synchronousJob.emplace();
            const auto pickedAt = job.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            PendingDrawPhases outer{};
            if (job.profile) {
                job.phaseMs = {};
                job.captures = 0;
                job.phaseLap = pickedAt;
                outer = std::exchange(pendingDrawPhases(), PendingDrawPhases{});
            }
            DrawPipeline::FollowEpoch(job.epoch);
            GuestMemory::SetCurrentPacket(job.packetOpcode, job.submissionQueue);
            PerformanceTimer finishTiming("Driver.DrawFinish");
            bool finished = false;
            try {
                const auto verdict = finishDraw(job, finishTiming);
                if (verdict == DrawVerdict::Rejected) {
                    if (!SkipRefusedDraws()) throw std::runtime_error(job.ownRejected);
                    ReportRejectedDraw(job.ownRejected);
                }
                finished = verdict == DrawVerdict::Drawn;
            } catch (const DrawCompilePending&) {
                NoteResultWarning(ResultWarning::DrawNotCompiled);
                CaptureTrace::Log("draw-pending submission=%llu offset=%zu finisher=1", static_cast<unsigned long long>(job.submissionSerial), job.packetOffset);
            } catch (const RefusedDraw& refused) {
                CaptureTrace::Log("draw-refused submission=%llu offset=%zu finisher=1 reason=%.256s", static_cast<unsigned long long>(job.submissionSerial), job.packetOffset, refused.what());
                ReportRefusedDraw(refused);
            } catch (const std::exception& error) {
                CaptureTrace::Log("draw-error submission=%llu offset=%zu finisher=1 reason=%.256s", static_cast<unsigned long long>(job.submissionSerial), job.packetOffset, error.what());
                throw std::runtime_error("draw at submission " + std::to_string(job.submissionSerial) + " offset " + std::to_string(job.packetOffset) + " (finished on the draw finisher): " + error.what());
            }
            if (!job.profile) return;
            const auto now = std::chrono::steady_clock::now();
            const auto& pending = pendingDrawPhases();
            const bool phases = finished && pending.phases;
            std::array<double, DrawDriverPhaseCount> ms{};
            if (phases) {
                ms = pending.ms;
                ms[DrawRowEpilogue] = std::chrono::duration<double, std::milli>(now - pending.tailAt).count();
            } else {
                ms[DrawRowSkipped] = std::chrono::duration<double, std::milli>(now - pickedAt).count();
            }
            addFinisherDrawPhases(ms, phases, job.captures, std::chrono::duration<double, std::milli>(pickedAt - job.handedAt).count());
            pendingDrawPhases() = outer;
        }, std::move(held));
        timing.Mark("draw_handed_off");
        return handedVerdict;
    }
    noteFinisherHandOff(false);
    if (DrawFinisher::Busy()) {
        DrawFinisher::Get().Drain();
        if (DrawFinisher::Overlap()) DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Kept, true);
    }
    tail.queue = &queue;
    tail.packet = packet;
    tail.rejected = &rejected;
    tail.split = &split;
    tail.gpuLock = &gpuLock;
    return finishDraw(tail, timing);
}

void Driver::resolveDrawStages(DrawTail& tail) {
    const auto& submission = *tail.submission;
    const auto& localDevice = tail.localDevice;
    const auto& programs = *tail.programs;
    const auto& pixel = tail.pixel;
    const auto& userPatches = tail.userPatches;
    const auto& trace = tail.trace;
    const auto traceToken = tail.traceToken;
    const bool profile = tail.profile;
    const bool registerKey = tail.registerKey;
    const bool stageEntries = tail.stageEntries;
    auto& decode = tail.decode;
    const auto relocatedDecode = decode;
    const auto& graphics = relocatedDecode->state;
    const auto& roles = relocatedDecode->roles;
    auto& drawKey = tail.drawKey;
    auto& entry = tail.entry;
    auto& dataEntry = tail.dataEntry;
    auto& vertexInfos = tail.vertexInfos;
    auto& stageCaptures = tail.stageCaptures;
    auto& matched = tail.matched;
    auto& matchedRegions = tail.matchedRegions;
    auto& dataCandidates = tail.dataCandidates;
    auto& stageData = tail.stageData;
    auto& drawHit = tail.drawHit;
    auto& verifyHit = tail.verifyHit;
    auto& phaseTiming = tail.phaseTiming;
    auto& phaseMs = tail.phaseMs;
    std::uint64_t refused = 0;
    if (tail.relocationDonor != nullptr) entry = relocateDrawEntry(tail.relocationDonor, userPatches, refused);
    try {
        lookupDraw(submission, localDevice, graphics, pixel, programs, roles, vertexInfos, stageEntries, registerKey, profile, drawKey, entry, matched, matchedRegions, drawHit, verifyHit, phaseTiming, phaseMs, dataEntry, dataCandidates, stageData);
    } catch (...) {
        TraceDrawAttemptException(traceToken, "lookup", submission.serial, submission.queue, trace.offset, std::current_exception());
        throw;
    }
    for (std::size_t i = 0; i < matched.size(); ++i) {
        if (matched[i] != nullptr) stageCaptures[i].registeredViews = matched[i]->registeredViews;
    }
    if (!userPatches.empty()) {
        std::lock_guard cacheLock(drawCacheMutex);
        drawRelocationCounters.refused += refused;
        if (DrawFinisher::OnFinisherThread()) ++drawEntryCounters.deferredLookups;
        if (drawHit || verifyHit) {
            ++drawRelocationCounters.hits;
            ++drawRelocationTrials[tail.drawIdentity].hits;
            if (const auto alias = drawAliases.find(tail.drawAlias); alias != drawAliases.end()) {
                const auto donor = drawCache.find(alias->second);
                if (donor != drawCache.end() && drawCacheHits - donor->second->touched > DrawCacheEntries() / 8) {
                    drawOrder.splice(drawOrder.begin(), drawOrder, donor->second->order);
                    donor->second->touched = drawCacheHits;
                    ++drawEntryCounters.touches;
                }
            }
        }
        if (profile && drawRelocationCounters.lookups >= 100000) reportDrawRelocation();
    }
    if (!userPatches.empty() && !drawHit) {
        auto current = std::make_shared<DrawDecode>(*decode);
        for (const auto& patch : userPatches) current->programs[patch.program].userData[patch.index] = patch.value;
        decode = std::move(current);
    }
    tail.patchedStages = std::any_of(stageData.begin(), stageData.end(), [](const StageDataHit& hit) { return hit.compiled != nullptr; });
    tail.relocatedDecode = relocatedDecode;
    if (trace.token != 0) {
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const auto& program = programs[i];
            AgcDriver::CaptureTrace::LogBestEffort("draw-selected token=%llu submission=%llu queue=%x offset=%zu snapshot=0x%llx code=%llx entryOffset=%zu entry=%llx stage=%u role=%u drawCacheHit=%u variantHit=%u target=%llx",
                    static_cast<unsigned long long>(trace.token), static_cast<unsigned long long>(submission.serial), submission.queue, trace.offset,
                    static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(program.snapshot.get())), static_cast<unsigned long long>(program.snapshot->codeAddress), program.codeOffset,
                    static_cast<unsigned long long>(program.snapshot->codeAddress + program.codeOffset), static_cast<unsigned>(program.binary.stage), static_cast<unsigned>(roles[i]),
                    drawHit ? 1u : 0u, matched[i] != nullptr ? 1u : 0u, static_cast<unsigned long long>(trace.target));
        }
    }

    if (registerKey) {

        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (matched[i] != nullptr && drawHit && !verifyDrawRecipe()) {
                if (matched[i]->vertexInfo != nullptr) vertexInfos[i] = *matched[i]->vertexInfo;
                continue;
            }
            if (!dataCandidates[i].empty() && !verifyDrawDataHits()) {
                const auto& info = dataCandidates[i].front().first->vertexInfo;
                if (info != nullptr) vertexInfos[i] = *info;
                continue;
            }
            DecodeStageVertexInfo(tail, i);
            if (matched[i] != nullptr && verifyDrawRecipe() && (vertexInfos[i].has_value() != (matched[i]->vertexInfo != nullptr) || (vertexInfos[i] && !sameVertexInfo(*vertexInfos[i], *matched[i]->vertexInfo)))) {
                static std::atomic<std::uint64_t> reports{0};
                if (reports.fetch_add(1) < 20) std::fprintf(stderr, "[draw-cache] verify: stage %zu (program 0x%llx) of a hit has a vertex stage info unlike its variant's\n", i, static_cast<unsigned long long>(programs[i].binary.codeAddress));
                std::lock_guard cacheLock(drawCacheMutex);
                ++drawEntryCounters.verifyDecodeMismatches;
            }
        }
        phaseTiming.Phase(DrawRowDecode);
    }
}

DrawVerdict Driver::finishDraw(DrawTail& tail, PerformanceTimer& timing) {
    if (std::exchange(tail.lookupDeferred, false)) resolveDrawStages(tail);
    const auto borderColorTable = tail.borderColorTable;
    using Stage = ShaderRecompiler::ShaderStage;
    using Role = ShaderRecompiler::ProgramRole;
    const bool profile = tail.profile;
    const auto traceToken = tail.traceToken;
    const auto& trace = tail.trace;
    const auto* tracePtr = trace.token != 0 ? &trace : nullptr;
    const auto packetOffset = tail.packetOffset;
    const auto packet = tail.packet;
    auto& phaseMs = tail.phaseMs;
    auto& phaseLap = tail.phaseLap;
    auto& captures = tail.captures;
    auto& phaseTiming = tail.phaseTiming;
    auto& drawParameters = tail.drawParameters;
    const bool pipelined = tail.pipelined;
    static const bool pipelinedIndirect = std::getenv("APS5_NO_PIPELINED_INDIRECT") == nullptr;
    const auto drainBeforeInline = [&] {
        if (pipelined && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Indirect, 0x100, "inline");
    };
    auto& traceIndirect = tail.traceIndirect;
    const auto dumpTarget = tail.dumpTarget;
    const auto dumpSlot1 = tail.dumpSlot1;
    auto& gpuLock = tail.gpuLock != nullptr ? *tail.gpuLock : tail.ownLock;
    auto& localDevice = tail.localDevice;
    const bool registerKey = tail.registerKey;
    auto& drawKey = tail.drawKey;
    auto& entry = tail.entry;
    auto& decode = tail.decode;
    auto& dataEntry = tail.dataEntry;
    auto& shapeKey = tail.shapeKey;
    const auto& graphics = decode->state;
    auto& pixel = tail.pixel;
    auto& writablePrograms = tail.writablePrograms;
    const auto& programs = *tail.programs;
    const std::vector<Role>& roles = decode->roles;
    auto& memory = tail.memory;
    auto& linked = tail.linked;
    auto& vertexInfos = tail.vertexInfos;
    auto& decodeReads = tail.decodeReads;
    auto& shaderMemory = tail.shaderMemory;
    const auto compareRequired = [&] {
        return tail.behindWait || !tail.userPatches.empty() || (shaderMemory != nullptr && shaderMemory->ServedKnownValues()) || std::any_of(tail.programs->begin(), tail.programs->end(), [](const DrawProgram& program) { return !program.nullPixel && program.binary.header.empty(); });
    };
    auto& results = tail.results;
    auto& compiledStages = tail.compiledStages;
    auto& stages = tail.stages;
    auto& pushCursorBytes = tail.pushCursorBytes;
    auto& programResults = tail.programResults;
    auto& stageCaptures = tail.stageCaptures;
    auto& matched = tail.matched;
    auto& matchedRegions = tail.matchedRegions;
    auto& fresh = tail.fresh;
    auto& recompiled = tail.recompiled;
    auto& dataCandidates = tail.dataCandidates;
    auto& reused = tail.reused;
    auto& stageData = tail.stageData;
    std::uint64_t dataStagesReused = 0, dataStagesCompiled = 0, dataVerified = 0;
    auto& drawHit = tail.drawHit;
    auto& verifyHit = tail.verifyHit;
    const bool stageEntries = tail.stageEntries;
    const bool patchedStages = tail.patchedStages;
    std::uint64_t stageDataVerified = 0;
    for (std::size_t i = 0; i < matched.size(); ++i) {
        if (matched[i] == nullptr || !matched[i]->PatchesPending()) continue;
        applyShaderDataPatches(*matched[i], stageData[i].compiled != nullptr ? &stageData[i].words : nullptr);
        if (stageData[i].compiled != nullptr) stageData[i].compiled = matched[i]->compiled;
    }
    const Submission& submission = *tail.submission;
    std::string& rejected = tail.rejected != nullptr ? *tail.rejected : tail.ownRejected;
    static const QueueState noQueue{};
    const QueueState& queue = tail.queue != nullptr ? *tail.queue : noQueue;
    std::optional<Graphics::DirectCensusReason> census;
    const auto drawn = [&] {
        if (census.has_value() && !(tail.queue != nullptr && tail.queue->splitRenderExtent && std::exchange(tail.queue->splitCensusCounted, true))) Graphics::CountDirectDraw(*census);
        phaseTiming.Phase(DrawRowVectors);
        if (!profile) return DrawVerdict::Drawn;
        auto& pending = pendingDrawPhases();
        pending.phases = true;
        pending.captures = captures;
        pending.ms = phaseMs;
        pending.tailAt = phaseLap;
        return DrawVerdict::Drawn;
    };
    const auto setMeshIndexBuffer = [&](const Pm4::DrawParameters& parameters) {
        if (!graphics.stages.mesh) return;
        auto& words = writablePrograms.front().userData;
        require(programs.front().firstUserSgpr == 0 && words.size() >= ShaderRecompiler::MeshIndexBufferUserWord + 4, "mesh program lacks the hidden user words");
        const auto descriptor = Graphics::MeshIndexBufferDescriptor(parameters);
        std::copy(descriptor.begin(), descriptor.end(), words.begin() + ShaderRecompiler::MeshIndexBufferUserWord);
    };
    const auto locate = [&](std::uint32_t location) -> std::optional<std::pair<std::size_t, std::size_t>> {
        if (location == 0x280u) return std::nullopt;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (roles[i] == Role::Fragment || roles[i] == Role::GeometryBack || location < programs[i].userDataBase) continue;
            const auto word = location - programs[i].userDataBase + (8u - programs[i].firstUserSgpr);
            if (word < programs[i].userData.size()) return std::make_pair(i, static_cast<std::size_t>(word));
        }
        return std::nullopt;
    };
    const auto decodeVertexInfo = [&](std::size_t i) {
        const auto& program = programs[i];
        if (program.binary.stage == Stage::Fragment || roles[i] == Role::GeometryBack) return;
        decodeReads[i].clear();
        vertexInfos[i] = Graphics::DecodeVertexStageInfo(program.binary.header, program.binary.headerAddress, program.userData, &decodeReads[i], false, 8u - program.firstUserSgpr);
        if (vertexInfos[i]) {
            vertexInfos[i]->paClVsOutCntl = PositionExportLayout(program.snapshot.get(), program.codeOffset, program.binary.code, tail.reg207, program.tailContinuation.get()) | graphics.layerExports | graphics.viewportExports;
            vertexInfos[i]->depthRemapMode = graphics.depthRemap.mode;
            Graphics::ApplyPointSize(graphics, *vertexInfos[i]);
            Graphics::ApplyInstanceStepRate(graphics, *vertexInfos[i]);
        }
    };
    const auto fold = [&](const ShaderRecompiler::RecompileResult& main, Pm4::DrawParameters& parameters) { FoldDrawOffsets(main, programs.front(), parameters); };

    const auto freshRuns = [&](std::size_t i, std::vector<std::pair<std::uint64_t, std::uint64_t>>& runs, std::vector<std::uint32_t>& words) {
        std::vector<ShaderRecompiler::MemoryRegion> regions(stageCaptures[i].regions.begin(), stageCaptures[i].regions.end());
        for (const auto& read : decodeReads[i]) regions.push_back({read.address, read.Bytes()});
        std::stable_sort(regions.begin(), regions.end(), [](const ShaderRecompiler::MemoryRegion& a, const ShaderRecompiler::MemoryRegion& b) { return a.guestAddress < b.guestAddress; });
        for (const auto& region : regions) {
            runs.emplace_back(region.guestAddress, region.guestAddress + region.bytes.size());
            const auto count = region.bytes.size() / sizeof(std::uint32_t);
            const auto offset = words.size();
            words.resize(offset + count);
            std::memcpy(words.data() + offset, region.bytes.data(), count * sizeof(std::uint32_t));
        }
    };
    const auto joinedRuns = [](const std::vector<std::pair<std::uint64_t, std::uint64_t>>& runs) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> joined;
        for (const auto& run : runs) {
            if (!joined.empty() && joined.back().second == run.first) joined.back().second = run.second;
            else joined.push_back(run);
        }
        return joined;
    };
    const auto listRuns = [](const std::vector<std::pair<std::uint64_t, std::uint64_t>>& runs) {
        std::string text;
        for (std::size_t run = 0; run < runs.size() && run < 4; ++run) {
            char item[48];
            std::snprintf(item, sizeof(item), " [0x%llx,0x%llx)", static_cast<unsigned long long>(runs[run].first), static_cast<unsigned long long>(runs[run].second));
            text += item;
        }
        return text;
    };
    const auto verifyDataStage = [&](std::size_t i, const DispatchVariant& kept) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
        std::vector<std::uint32_t> words;
        freshRuns(i, runs, words);
        const auto& compiled = *stageCaptures[i].compiled;
        const char* what = joinedRuns(runs) != joinedRuns(kept.runs) ? "runs" : words != CapturedWords(kept) ? "words" : vertexInfos[i].has_value() != (kept.vertexInfo != nullptr) || (vertexInfos[i] && !sameVertexInfo(*vertexInfos[i], *kept.vertexInfo)) ? "vertex stage info" : compiled.variantId != kept.compiled->variantId ? "variant" : compiled.pushConstants != kept.compiled->pushConstants ? "push constants" : nullptr;
        ++dataVerified;
        if (what == nullptr) return;
        char message[640];
        std::snprintf(message, sizeof(message), "APS5_VERIFY_DRAW_DATA_HITS: stage %zu (program 0x%llx) of a data-only hit differs from its full build in its %s (%zu runs / %zu words kept, %zu / %zu fresh; variant 0x%llx / 0x%llx; key 0x%llx, shape 0x%llx; kept%s; fresh%s)", i, static_cast<unsigned long long>(programs[i].binary.codeAddress), what, kept.runs.size(), CapturedWordCount(kept), runs.size(), words.size(), static_cast<unsigned long long>(kept.compiled->variantId), static_cast<unsigned long long>(compiled.variantId), static_cast<unsigned long long>(drawKey), static_cast<unsigned long long>(shapeKey), listRuns(joinedRuns(kept.runs)).c_str(), listRuns(joinedRuns(runs)).c_str());
        throw std::runtime_error(message);
    };
    const auto verifyStageData = [&](std::size_t i) {
        const auto& hit = stageData[i];
        const auto& kept = *matched[i];
        std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
        std::vector<std::uint32_t> words;
        freshRuns(i, runs, words);
        const auto& fresh = *stageCaptures[i].compiled;
        const auto& patched = *hit.compiled;
        const bool sameBindings = fresh.bindings.size() == patched.bindings.size() && std::equal(fresh.bindings.begin(), fresh.bindings.end(), patched.bindings.begin(), [](const auto& a, const auto& b) { return a.kind == b.kind && a.role == b.role && a.binding == b.binding && a.count == b.count && a.guestDescriptor == b.guestDescriptor; });
        const char* what = joinedRuns(runs) != joinedRuns(kept.runs) ? "runs" : words != hit.words ? "words" : fresh.variantId != patched.variantId ? "variant" : fresh.pushConstants != patched.pushConstants ? "push constants" : !sameBindings ? "bindings" : nullptr;
        ++stageDataVerified;
        if (what == nullptr) return;
        char message[256];
        std::snprintf(message, sizeof(message), "APS5_VERIFY_DRAW_DATA_HITS: stage %zu (program 0x%llx) of a stage data hit differs from its full build in its %s (%zu data positions refreshed)", i, static_cast<unsigned long long>(programs[i].binary.codeAddress), what, kept.dataPositions.size());
        throw std::runtime_error(message);
    };
    std::optional<Graphics::IndirectDrawPath> indirectCpu;
    std::size_t completedSubdraws = 0;
    std::vector<std::uint32_t> pushOffsets(programs.size(), 0);
    std::optional<ShaderRecompiler::MeshBarycentricLayout> meshBarycentrics;
    std::uint32_t meshLayerLocation = ShaderRecompiler::BarycentricEmulationLayout::NoLocation;
    bool forcedBarycentrics = false;
    std::vector<std::size_t> resultIndex(programs.size(), 0);
    const bool fixedSlots = localDevice->GraphicsPipelineLibraries();
    const bool hasFragment = std::ranges::any_of(programs, [](const DrawProgram& program) { return program.binary.stage == ShaderRecompiler::ShaderStage::Fragment; });
    const auto stageGraphics = [&](std::size_t index) -> std::optional<Graphics::State> {
        if (programs[index].binary.stage != ShaderRecompiler::ShaderStage::Mesh || !graphics.stages.tessellationGeometry) return std::nullopt;
        for (auto previous = index; previous-- > 0;) {
            if (programs[previous].binary.stage != ShaderRecompiler::ShaderStage::TessellationEvaluation || programResults[previous] == nullptr) continue;
            const auto items = programResults[previous]->geometryItemDwords;
            if (items == 0u || items == graphics.stages.tessellationGeometry->esgsItemSize) return std::nullopt;
            auto measured = graphics;
            measured.stages.tessellationGeometry->esgsItemSize = items;
            return measured;
        }
        return std::nullopt;
    };
    for (std::size_t i = 0; i < programs.size(); ++i) {
        if (roles[i] == Role::GeometryBack) continue;
        const auto& program = programs[i];
        pushCursorBytes = Graphics::StagePushOffset(pushCursorBytes, program.binary.stage, fixedSlots);
        require(pushCursorBytes <= Graphics::PushBlockBytes(fixedSlots), "stage push constant offset exceeds the pipeline push constant block");
        const auto pushBudget = Graphics::StagePushBudget(Graphics::StagePushLimit(graphics.stages, pushCursorBytes, graphics.depthRemap.mode != 0u), pushCursorBytes, program.binary.stage, fixedSlots, hasFragment);
        pushOffsets[i] = pushCursorBytes;
        if (drawHit) {

            programResults[i] = stageData[i].compiled != nullptr ? stageData[i].compiled.get() : matched[i]->compiled.get();
            memory.insert(memory.end(), matchedRegions[i].begin(), matchedRegions[i].end());
        } else {
            const auto candidate = std::find_if(dataCandidates[i].begin(), dataCandidates[i].end(), [&](const auto& kept) { return kept.first->pushOffset == pushCursorBytes && kept.first->compiled->pushConstants.size() <= pushBudget && (!specializedImageSelectors() || kept.first->specializedSelectors); });
            if (candidate != dataCandidates[i].end() && !verifyDrawDataHits()) {
                matched[i] = candidate->first;
                stageCaptures[i].registeredViews = matched[i]->registeredViews;
                matchedRegions[i] = std::move(candidate->second);
                reused[i] = true;
                programResults[i] = stageData[i].compiled != nullptr ? stageData[i].compiled.get() : matched[i]->compiled.get();
                memory.insert(memory.end(), matchedRegions[i].begin(), matchedRegions[i].end());
            } else {
                if (!dataCandidates[i].empty() && !verifyDrawDataHits()) decodeVertexInfo(i);
                if (program.binary.stage == ShaderRecompiler::ShaderStage::Fragment) {
                    for (auto previous = i; previous-- > 0;) {
                        if (programResults[previous] == nullptr) continue;
                        pixel = Graphics::DefaultUnexportedInputs(decode->pixel, programResults[previous]->parameterExports);
                        break;
                    }
                }
                const auto stageState = stageGraphics(i);
                compiledStages.push_back(materializeDrawStage(i, pushCursorBytes, queue, submission, packetOffset, trace.token, programs, stageState ? *stageState : graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation));
                if (!rejected.empty()) return DrawVerdict::Rejected;
                programResults[i] = compiledStages.back().get();
                if (candidate != dataCandidates[i].end()) verifyDataStage(i, *candidate->first);
                if (stageData[i].compiled != nullptr && verifyDrawDataHits()) verifyStageData(i);
            }
            if (dataEntry != nullptr && reused[i]) ++dataStagesReused;
            else if (dataEntry != nullptr) ++dataStagesCompiled;
        }
        const auto& result = *programResults[i];
        if (i == 0 && drawParameters.indirect) {
            indirectCpu = ClassifyIndirectDraw(result, graphics, programs.front(), localDevice, drawParameters, traceIndirect);
            if (EmptyIndirectSkip()) CpuIndirectPrograms()[programs.front().binary.codeAddress] = {indirectCpu.has_value() && *indirectCpu != Graphics::IndirectDrawPath::QuadList, result.variantId};
        } else if (i == 0) {
            fold(result, drawParameters);
        }
        try {
            require(result.pushConstants.size() <= pushBudget, "stage push constants exceed the pipeline push constant block");
            stages.push_back({program.binary.stage, &result, result.pushConstants.empty() ? 0u : pushCursorBytes, stageCaptures[i].registeredViews.get(), program.binary.codeAddress});
            pushCursorBytes += static_cast<std::uint32_t>(result.pushConstants.size());
        } catch (...) {
            TraceMaterializationFailure(trace.token, submission, packetOffset, "push-constant-validation", completedSubdraws, std::current_exception());
            throw;
        }
    }
    if (PerformanceTrace::Recording()) census = Graphics::ClassifyDirectDraw(graphics, drawParameters, stages, localDevice->PrimitiveListRestart());

    const auto captureGeometryShader = [&]() -> const ShaderRecompiler::RecompileResult& {
        static std::mutex captureMutex;
        static auto& captureShaders = *new std::map<std::pair<std::uint32_t, std::uint32_t>, ShaderRecompiler::RecompileResult>;
        auto geometry = *graphics.stages.tessellationGeometry;
        geometry.esgsItemSize = Graphics::CapturedItemDwords(geometry, stages);
        std::lock_guard captureLock(captureMutex);
        auto found = captureShaders.find({geometry.esgsItemSize, geometry.primitivesPerGroup});
        if (found == captureShaders.end()) found = captureShaders.emplace(std::pair{geometry.esgsItemSize, geometry.primitivesPerGroup}, ShaderRecompiler::BuildTessellationCaptureGeometryShader(geometry, localDevice->Target(), localDevice->GeometryLimits())).first;
        return found->second;
    };
    const auto withCaptureGeometry = [](std::vector<Graphics::CompiledShader>& drawn, const ShaderRecompiler::RecompileResult& capture) {
        const auto evaluation = std::ranges::find_if(drawn, [](const Graphics::CompiledShader& stage) { return stage.stage == Stage::TessellationEvaluation; });
        require(evaluation != drawn.end(), "tessellation followed by a geometry stage has no domain program");
        drawn.insert(std::next(evaluation), Graphics::CompiledShader{Stage::Geometry, &capture, 0});
    };
    bool captureGeometryInserted = false;
    const auto drawDescriptorsFit = [&] {
        if (!graphics.stages.tessellationGeometry || captureGeometryInserted) return localDevice->DrawDescriptorsFit(graphics, stages);
        auto drawn = stages;
        withCaptureGeometry(drawn, captureGeometryShader());
        return localDevice->DrawDescriptorsFit(graphics, drawn);
    };
    const auto logSpecializedSelectors = [&] {
        static std::mutex loggedMutex;
        static std::set<std::uint64_t> logged;
        if (std::lock_guard loggedLock(loggedMutex); logged.insert(programs.front().binary.codeAddress).second) std::fprintf(stderr, "[runtime-graphics-fields] a draw of 0x%llx specializes its image selectors: its descriptors exceed a limit of the device\n", static_cast<unsigned long long>(programs.front().binary.codeAddress));
    };
    const auto selectorsExceedLimits = [&] {
        if (!ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFields(false) || specializedImageSelectors() || drawDescriptorsFit()) return false;
        logSpecializedSelectors();
        return true;
    };
    if (selectorsExceedLimits()) {
        {
            std::lock_guard cacheLock(drawCacheMutex);
            ++drawEntryCounters.selectorRestarts;
        }
        const SpecializedSelectorsScope selectors;
        if (tail.queue != nullptr) return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
        restartFinishedDraw(tail);
        return finishDraw(tail, timing);
    }
    if (stageDataVerified != 0) {
        std::lock_guard cacheLock(drawCacheMutex);
        drawEntryCounters.stageDataVerified += stageDataVerified;
    }
    if (dataEntry != nullptr) {
        std::lock_guard cacheLock(drawCacheMutex);
        drawEntryCounters.dataStagesReused += dataStagesReused;
        drawEntryCounters.dataStagesCompiled += dataStagesCompiled;
        drawEntryCounters.dataVerified += dataVerified;
    }
    const bool shapeRefresh = Graphics::DrawPipelineEnabled();
    const auto refreshSeenTwice = [&] {
        std::uint64_t data = shapeKey;
        bool stored = false;
        const auto mix = [&data](std::uint64_t value) {
            data ^= value + 0x9e3779b97f4a7c15ull + (data << 6u) + (data >> 2u);
        };
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const auto& capture = stageCaptures[i];
            if (reused[i] || capture.compiled == nullptr || !CacheableResult(*capture.compiled)) continue;
            stored = true;
            const auto& words = programs[i].userData;
            for (std::size_t w = 0; w < words.size(); ++w) {
                if (w >= 64u || (capture.userDataMask >> w & 1u) != 0) mix((static_cast<std::uint64_t>(i) << 40u) ^ (static_cast<std::uint64_t>(w) << 32u) ^ words[w]);
            }
        }
        if (!stored) return false;
        static std::array<std::atomic<std::uint64_t>, 4096> lastData{};
        return lastData[shapeKey % lastData.size()].exchange(data, std::memory_order_relaxed) == data;
    };
    const bool shapeNeedsEntry = shapeRefresh && registerKey && shapeKey != 0 && drawDataHits() && !drawParameters.indirect && dataEntry != nullptr && dataStagesCompiled != 0 && refreshSeenTwice();
    cacheDrawStages(stageEntries, drawHit, drawParameters, indirectCpu, programs, stageCaptures, vertexInfos, decodeReads, verifyHit, matched, stageData, fresh, drawKey, registerKey, decode, phaseTiming, reused, entry, shapeKey, shapeNeedsEntry);
    timing.Mark("shader_compile_and_link");

    for (const auto& reads : decodeReads) {
        for (const auto& read : reads) memory.push_back({read.address, read.Bytes()});
    }

    if (tail.queue != nullptr && pipelined && !deferredLabels().labels.empty()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Labels, 0x100, "draw_capture");
    if (recordQueuedLabelsAfterCapture(submission.queue, memory)) return draw(*tail.queue, packet, submission, packetOffset, rejected, *tail.split);

    bool rectListBuilt = false;

    std::size_t rectIndex = 0;
    const auto buildRectList = [&] {
        try {
            phaseTiming.Phase(DrawRowVectors);
            require(programs.size() == 2 && programResults[0] != nullptr && programResults[1] != nullptr, "rect-list requires vertex and fragment programs");
            auto rectangle = DrawRectangle(*programs[0].snapshot, programs[1].snapshot, programResults[0]->variantId, programResults[1]->variantId, localDevice->Target());
            auto& control = graphics.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT ? rectangle.lastVertexControl : rectangle.control;
            if (!tail.cullRectListNan) {
                const auto cullNan = std::ranges::find(control.specialization, ShaderRecompiler::PipelineSpecialization::RectListCullNan, &ShaderRecompiler::PipelineSpecializationConstant::id);
                require(cullNan != control.specialization.end(), "rect-list control shader is missing its NaN culling mode");
                cullNan->value = 0u;
            }
            if (rectListBuilt) {
                results[rectIndex] = std::move(control);
                results[rectIndex + 1] = std::move(rectangle.evaluation);
                phaseTiming.Phase(DrawRowRectList);
                return;
            }
            require(stages.size() == 2, "rect-list requires vertex and fragment programs");
            results.reserve(programs.size() + 2u);
            rectIndex = results.size();
            results.push_back(std::move(control));
            results.push_back(std::move(rectangle.evaluation));
            stages.insert(stages.begin() + 1, {{Stage::TessellationControl, &results[rectIndex], 0}, {Stage::TessellationEvaluation, &results[rectIndex + 1], 0}});
            rectListBuilt = true;
            phaseTiming.Phase(DrawRowRectList);
        } catch (...) {
            TraceMaterializationFailure(trace.token, submission, packetOffset, "rect-list", completedSubdraws, std::current_exception());
            throw;
        }
    };
    if (graphics.rectList) buildRectList();
    if (graphics.stages.tessellationGeometry) {
        results.reserve(programs.size() + 2u);
        results.push_back(captureGeometryShader());
        withCaptureGeometry(stages, results.back());
        captureGeometryInserted = true;
    }
    const bool lastVertexPatches = programs.size() == 2u && programResults[0] != nullptr && programResults[1] != nullptr && Graphics::LastVertexPatches(graphics, stages, localDevice->ProvokingVertexLast(), localDevice->Target().tessellation.has_value(), localDevice->PrimitiveListRestart(), drawParameters.indexed);
    const bool perVertexInputs = lastVertexPatches || (programs.size() == 2u && Graphics::LastVertexPerVertexInputs(graphics, stages, localDevice->ProvokingVertexLast()));
    if (perVertexInputs && !programResults[1]->barycentricEmulation.active) {
        forcedBarycentrics = true;
        const auto pushBytes = programResults[1]->pushConstants.size();
        pixel = Graphics::DefaultUnexportedInputs(decode->pixel, programResults[0]->parameterExports);
        compiledStages.push_back(materializeDrawStage(1, pushOffsets[1], queue, submission, packetOffset, traceToken, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation, true));
        if (!rejected.empty()) return DrawVerdict::Rejected;
        programResults[1] = compiledStages.back().get();
        stages[1].program = programResults[1];
        stages[1].registeredImageViews = stageCaptures[1].registeredViews.get();
        require(programResults[1]->barycentricEmulation.active && programResults[1]->pushConstants.size() == pushBytes, "emulating barycentrics for a last provoking vertex changed the pixel shader's push constants or left it without emulated barycentrics");
    }
    auto meshIndex = programs.size();
    for (std::size_t i = 0; i < programs.size() && meshIndex == programs.size(); ++i) {
        if (programs[i].binary.stage == Stage::Mesh && roles[i] != Role::GeometryBack) meshIndex = i;
    }
    const bool meshPair = !graphics.rectList && graphics.stages.mesh && stages.size() == 2u && stages[0].stage == Stage::Mesh && stages[1].stage == Stage::Fragment && meshIndex < programs.size() && programResults[meshIndex] != nullptr && programResults.back() != nullptr;
    if (meshPair) meshLayerLocation = programResults.back()->meshLayerLocation;
    else require(programs.empty() || programResults.back() == nullptr || programResults.back()->meshLayerLocation == ShaderRecompiler::BarycentricEmulationLayout::NoLocation, "a pixel shader that reads Layer behind a mesh shader needs exactly one materialized mesh program before it");
    if (!programs.empty() && programResults.back() != nullptr && programResults.back()->barycentricEmulation.active && graphics.stages.path == Graphics::ShaderPath::Geometry) {
        require(localDevice->Target().mesh.has_value(), "a pixel shader on the mesh path reads barycentrics, and this device has neither VK_KHR_fragment_shader_barycentric nor mesh shaders (VK_EXT_mesh_shader), so they cannot be provided or emulated");
        require(!graphics.rectList && graphics.stages.mesh && stages.size() == 2 && stages[0].stage == Stage::Mesh && stages[1].stage == Stage::Fragment && programResults[0] != nullptr && programResults.back() != nullptr, "a pixel shader that reads barycentrics needs exactly one mesh program before it to emulate them");
        meshBarycentrics = ShaderRecompiler::MeshBarycentricLayoutOf(*programResults.back());
        if (programResults[0]->meshBarycentrics != meshBarycentrics) {
            const auto pushBytes = programResults[0]->pushConstants.size();
            const auto exports = programResults[0]->parameterExports;
            compiledStages.push_back(materializeDrawStage(0, pushOffsets[0], queue, submission, packetOffset, traceToken, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation));
            if (!rejected.empty()) return DrawVerdict::Rejected;
            programResults[0] = compiledStages.back().get();
            stages[0].program = programResults[0];
            stages[0].registeredImageViews = stageCaptures[0].registeredViews.get();
            require(programResults[0]->pushConstants.size() == pushBytes && programResults[0]->parameterExports == exports, "pairing the mesh program with its pixel shader changed the push constants or the parameter exports the pixel shader was built for");
        }
        require(programResults[0]->meshBarycentrics == meshBarycentrics, "the mesh program was compiled for a different barycentric layout than its pixel shader");
    } else if (!graphics.rectList && !programs.empty() && programResults.back() != nullptr && programResults.back()->barycentricEmulation.active) {
        require(graphics.stages.path == Graphics::ShaderPath::Vertex && programs.size() == 2 && programResults[0] != nullptr && stages.size() == 2, "a pixel shader that reads barycentrics without VK_KHR_fragment_shader_barycentric needs a vertex shader before it");
        const auto geometryLimits = localDevice->GeometryLimits();
        results.reserve(programs.size() + 2u);
        const bool tessellation = localDevice->Target().tessellation.has_value();
        const bool patchTopology = Graphics::BarycentricPatchTopology(graphics, localDevice->PrimitiveListRestart(), drawParameters.indexed);
        static auto& geometryStages = *new Graphics::BarycentricGeometryCache;
        auto geometry = !lastVertexPatches && geometryLimits ? geometryStages.Find(*programResults[0], *programResults[1], localDevice->Target(), *geometryLimits) : nullptr;
        if (geometry == nullptr && Graphics::BarycentricGeometryRoute(*programResults[0], lastVertexPatches, geometryLimits.has_value(), tessellation)) {
            geometry = geometryStages.Build(*programResults[0], *programResults[1], localDevice->Target(), geometryLimits);
            require(geometry != nullptr || (tessellation && patchTopology), "the emulated barycentric interface exceeds the geometry stage's device limits, and the tessellation patches that would replace it need tessellation shaders and a triangle list or strip they can take");
        }
        if (geometry != nullptr) {
            results.push_back(*geometry);
            stages.insert(stages.begin() + 1, Graphics::CompiledShader{Stage::Geometry, &results.back(), 0});
        } else {
            require(patchTopology || !ShaderRecompiler::FindVertexLayerOutput(programResults[0]->spirv.Words()), "a vertex gl_Layer with emulated barycentrics goes through tessellation patches, which need a triangle list, with primitive restart only on a device without VK_EXT_primitive_topology_list_restart, or a triangle strip, with primitive restart only in a non-indexed draw; the geometry stage cannot forward it, as Vulkan does not fix its input vertex order relative to the provoking vertex");
            require(patchTopology, "a pixel shader that reads barycentrics without VK_KHR_fragment_shader_barycentric or geometry shaders needs a triangle list, with primitive restart only on a device without VK_EXT_primitive_topology_list_restart, or a triangle strip, with primitive restart only in a non-indexed draw");
            auto patches = ShaderRecompiler::BuildBarycentricTessellationShaders(*programResults[0], *programResults[1], localDevice->Target(), localDevice->MaxFragmentInputComponents(), graphics.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT ? 2u : 0u);
            const auto first = results.size();
            results.push_back(std::move(patches.control));
            results.push_back(std::move(patches.evaluation));
            stages.insert(stages.begin() + 1, {{Stage::TessellationControl, &results[first], 0}, {Stage::TessellationEvaluation, &results[first + 1], 0}});
            if (drawParameters.indirect && !indirectCpu && graphics.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) {
                indirectCpu = Graphics::IndirectDrawPath::StripPatches;
                if (EmptyIndirectSkip()) CpuIndirectPrograms()[programs.front().binary.codeAddress].classified = true;
            }
        }
    } else if (graphics.stereoViewport != 0u && graphics.stages.path == Graphics::ShaderPath::Vertex && !graphics.rectList && programs.size() == 2 && programResults[0] != nullptr && stages.size() == 2) {
        if (const auto stereo = ShaderRecompiler::SharedStereoGeometryShader(*programResults[0], graphics.stereoViewport, localDevice->Target(), localDevice->GeometryLimits())) {
            results.reserve(programs.size() + 2u);
            results.push_back(*stereo);
            stages.insert(stages.begin() + 1, Graphics::CompiledShader{Stage::Geometry, &results.back(), 0});
        }
    }
    if (meshPair && programResults[meshIndex]->meshLayerLocation != meshLayerLocation) {
        const auto pushBytes = programResults[meshIndex]->pushConstants.size();
        const auto exports = programResults[meshIndex]->parameterExports;
        compiledStages.push_back(materializeDrawStage(meshIndex, pushOffsets[meshIndex], queue, submission, packetOffset, traceToken, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation));
        if (!rejected.empty()) return DrawVerdict::Rejected;
        programResults[meshIndex] = compiledStages.back().get();
        stages[0].program = programResults[meshIndex];
        stages[0].registeredImageViews = stageCaptures[meshIndex].registeredViews.get();
        require(programResults[meshIndex]->pushConstants.size() == pushBytes && programResults[meshIndex]->parameterExports == exports, "pairing the mesh program with its pixel shader's Layer input changed the push constants or the parameter exports the pixel shader was built for");
        require(programResults[meshIndex]->meshLayerLocation == meshLayerLocation, "the mesh program was not compiled to pass Layer at its pixel shader's location");
    }
    if (tail.queue != nullptr && tail.queue->splitPrepare) return DrawVerdict::Nothing;
    std::vector<Graphics::GuestMemorySnapshot> snapshots;
    const auto snapshot = [&] {
        snapshots.clear();
        snapshots.reserve(memory.size());
        for (const auto& region : memory) snapshots.push_back({region.guestAddress, region.bytes});
    };
    snapshot();
    localDevice->PrimeBindlessDraw(compiledStages);
    timing.Mark("post_compile_prepare");
    const auto lockForDraw = [&] {
        require(tail.queue != nullptr, "the draw finisher reached a draw it cannot commit through the pipeline");
        if (gpuLock.owns_lock()) return;
        phaseTiming.Phase(DrawRowVectors);
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Draw);
        gpuLock.lock();
        timing.Mark("gpu_mutex_wait");
        phaseTiming.Phase(DrawRowLockWait);

        if (auto current = device.Load(); current != nullptr && current != localDevice) {
            static std::atomic<std::uint64_t> replaced{0};
            std::fprintf(stderr, "[draw] device replaced during unlocked preparation (%llu)\n", static_cast<unsigned long long>(++replaced));
            localDevice = std::move(current);
        }

        recordLabelsForPacket(localDevice.get(), submission.queue);
        phaseTiming.Phase(DrawRowLabels);
    };
    if (drawParameters.indirect && indirectCpu) {

        const auto indirect = *drawParameters.indirect;
        const bool captureInputs = Graphics::PipelineInputsEnabled();
        if (!captureInputs) {
            results.reserve(programs.size() + 2u);
            for (std::size_t i = 0; i < programs.size(); ++i) {
                if (programResults[i] == nullptr) continue;
                resultIndex[i] = results.size();
                results.push_back(*programResults[i]);
                for (auto& stage : stages) {
                    if (stage.program == programResults[i]) stage.program = &results[resultIndex[i]];
                }
                programResults[i] = &results[resultIndex[i]];
            }
        }
        recordQueuedLabelsBeforeRead(submission.queue);
        const auto readStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        FinishLeaseWritesBeforeRead();
        auto records = ReadIndirectRecords(indirect);
        if (profile) Graphics::CountIndirectDraw(*indirectCpu, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count());
        const auto baseVertexWords = UserDataWords(programs, roles, indirect.baseVertexLocation);
        const auto startInstanceWords = UserDataWords(programs, roles, indirect.startInstanceLocation);
        const auto drawIndexWords = indirect.drawIndexEnabled ? UserDataWords(programs, roles, indirect.drawIndexLocation) : std::vector<std::pair<std::size_t, std::size_t>>{};
        const auto startIndexWords = indirect.startIndexEnabled ? UserDataWords(programs, roles, indirect.startIndexLocation) : std::vector<std::pair<std::size_t, std::size_t>>{};
        const auto drawable = [&](const Pm4::DrawArguments& arguments) { return arguments.count != 0 && arguments.instances != 0 && (!drawParameters.indexed || !indirect.indexLimitKnown || arguments.firstVertexOrIndex < drawParameters.indexCount); };
        std::size_t lastDrawable = records.size();
        for (std::size_t record = 0; record < records.size(); ++record) {
            if (drawable(records[record])) lastDrawable = record;
        }
        static const bool uniformRecords = std::getenv("APS5_UNIFORM_INDIRECT_RECORDS") != nullptr;
        const auto plainStages = [&] {
            return std::ranges::all_of(stages, [](const Graphics::CompiledShader& shader) {
                return shader.program != nullptr && (shader.stage == Stage::Vertex || shader.stage == Stage::Fragment) && shader.program->stencilReferences.empty() && !shader.program->functionLdsBuffer;
            }) && !Graphics::ShadersWriteMemory(stages);
        };
        if (uniformRecords && *indirectCpu == Graphics::IndirectDrawPath::NotFolded && !indirect.drawIndexEnabled &&
            !graphics.rectList && !graphics.quadList && !graphics.primitiveRestart && !graphics.stages.mesh && !graphics.stages.tessellation &&
            graphics.stages.path == Graphics::ShaderPath::Vertex && !graphics.depthBiasPerFace &&
            !Graphics::SplitsAlternateAlpha(graphics) && plainStages()) {
            const auto live = std::count_if(records.begin(), records.end(), drawable);
            const auto equalWords = [&](const auto& slots, std::uint32_t value) {
                return std::all_of(slots.begin(), slots.end(), [&](const auto& slot) { return programs[slot.first].userData.at(slot.second) == value; });
            };
            const auto unchanged = [&](const Pm4::DrawArguments& args) {
                return args.count == 0 || args.instances == 0 || (equalWords(baseVertexWords, indirect.recordBytes == 20 ? args.vertexOffset : args.firstVertexOrIndex) && equalWords(startInstanceWords, args.firstInstance));
            };
            if (live > 1 && std::all_of(records.begin(), records.end(), unchanged)) {
                auto grouped = drawParameters;
                auto& args = *grouped.indirect;
                args.baseVertexSgpr = -1;
                args.startInstanceSgpr = -1;
                args.countIndirect = false;
                args.count = static_cast<std::uint32_t>(records.size());
                if (!ClassifyIndirectDraw(*programResults[0], graphics, programs.front(), localDevice, grouped, false) && !localDevice->KnownDrawRejection(graphics, stages)) {
                    drainBeforeInline();
                    lockForDraw();
                    runCaptureCheckHook();
                    if (tail.queue != nullptr && capturedMemoryChanged(memory, snapshots, nullptr, compareRequired())) {
                        gpuLock.unlock();
                        const RecaptureScope recapture;
                        return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
                    }
                    auto captured = std::make_shared<std::vector<Pm4::DrawArguments>>(std::move(records));
                    args.capturedRecords = captured;
                    noteDrawWriters(stages, submission.queue);
                    phaseTiming.Phase(DrawRowVectors);
                    if (localDevice->Draw(graphics, grouped, stages, snapshots, nullptr, tracePtr) == Graphics::DrawResult::Handled) {
                        if (traceIndirect) std::fprintf(stderr, "[uniform-indirect] grouped %zu drawable records\n", static_cast<std::size_t>(live));
                        phaseTiming.Phase(DrawRowGraphics);
                        timing.Mark("draw_and_resource_release");
                        return drawn();
                    }
                    records = std::move(*captured);
                }
            }
        }
        const bool pushWord = !captureInputs && drawCachePushWord();
        const bool verifyPushWord = pushWord && verifyDrawPushWord();
        std::uint64_t wordsForwarded = 0, stagesRecompiled = 0, wordsRefused = 0, wordsVerified = 0;
        struct RecordWord {
            std::size_t program;
            std::size_t index;
            std::uint32_t value;
        };
        std::vector<RecordWord> recordWords;
        std::uint64_t recordDescriptorChecks = 0;
        const auto countRecordWords = [&] {
            if (wordsForwarded == 0 && stagesRecompiled == 0 && wordsRefused == 0 && wordsVerified == 0 && recordDescriptorChecks == 0) return;
            std::lock_guard cacheLock(drawCacheMutex);
            drawEntryCounters.recordDescriptorChecks += recordDescriptorChecks;
            drawEntryCounters.recordWordsForwarded += wordsForwarded;
            drawEntryCounters.recordStagesRecompiled += stagesRecompiled;
            drawEntryCounters.recordWordsRefused += wordsRefused;
            drawEntryCounters.recordWordsVerified += wordsVerified;
        };
        const auto sameInfo = [&](const std::optional<ShaderRecompiler::ShaderVertexStageInfo>& a, const std::optional<ShaderRecompiler::ShaderVertexStageInfo>& b) { return a.has_value() == b.has_value() && (!a || sameVertexInfo(*a, *b)); };
        const auto forwardRecordWords = [&](std::size_t programIndex, ShaderRecompiler::RecompileResult& result, const std::optional<ShaderRecompiler::ShaderVertexStageInfo>& previousInfo) {
            std::uint64_t walked = 0;
            if (stageCaptures[programIndex].capture != nullptr) walked = stageCaptures[programIndex].userDataUse.asBase | stageCaptures[programIndex].userDataUse.asValue;
            else if (matched[programIndex] != nullptr) walked = matched[programIndex]->userWordsWalked;
            else return false;
            if ((graphics.stages.mesh && programIndex == 0) || !sameInfo(previousInfo, vertexInfos[programIndex])) return false;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> slots;
            bool any = false;
            for (const auto& word : recordWords) {
                if (word.program != programIndex) continue;
                any = true;
                if (word.index >= ShaderRecompiler::SrtUserDataUse::TrackedWords || (walked >> word.index & 1u) != 0) return false;
                const auto& forwarded = result.shaderDataUserWords;
                const auto slot = std::find(forwarded.begin(), forwarded.end(), static_cast<std::uint32_t>(word.index));
                if (slot != forwarded.end()) slots.emplace_back(static_cast<std::uint32_t>(slot - forwarded.begin()), word.value);
            }
            if (!any) return false;
            for (const auto& [slot, value] : slots) patchForwardedWord(result, slot, value);
            return true;
        };
        const auto verifyForwardedWords = [&](std::size_t programIndex, const ShaderRecompiler::RecompileResult& forwarded, const ShaderRecompiler::RecompileResult& fresh) {
            const bool sameBindings = forwarded.bindings.size() == fresh.bindings.size() && std::equal(forwarded.bindings.begin(), forwarded.bindings.end(), fresh.bindings.begin(), [](const auto& a, const auto& b) { return a.kind == b.kind && a.role == b.role && a.binding == b.binding && a.count == b.count && a.guestDescriptor == b.guestDescriptor; });
            std::uint64_t walked = 0;
            for (const auto& word : recordWords) {
                if (word.program == programIndex && word.index < ShaderRecompiler::SrtUserDataUse::TrackedWords) walked |= (stageCaptures[programIndex].userDataUse.asBase | stageCaptures[programIndex].userDataUse.asValue) >> word.index & 1u;
            }
            const char* what = forwarded.variantId != fresh.variantId ? "variant" : forwarded.pushConstants != fresh.pushConstants ? "push constants" : !sameBindings ? "bindings" : forwarded.shaderDataUserWords != fresh.shaderDataUserWords ? "forwarded words" : walked != 0 ? "walked user word" : nullptr;
            ++wordsVerified;
            if (what == nullptr) return;
            char message[256];
            std::snprintf(message, sizeof(message), "APS5_VERIFY_DRAW_PUSH_WORD: stage %zu (program 0x%llx) with its record's user word forwarded as push data differs from its full build in its %s", programIndex, static_cast<unsigned long long>(programs[programIndex].binary.codeAddress), what);
            throw std::runtime_error(message);
        };
        const auto recordFits = [&] {
            ++recordDescriptorChecks;
            return drawDescriptorsFit();
        };
        bool recordedOne = false;
        bool layoutFits = true;
        const SynchronousDrawCompileScope synchronous;
        std::optional<SpecializedSelectorsScope> recordSelectors;
        for (std::uint32_t record = 0; record < records.size(); ++record) {
            const auto& arguments = records[record];
            if (traceIndirect) std::fprintf(stderr, "[draw]   record %u: count %u instances %u first %u vertexOffset %u startInstance %u\n", record, arguments.count, arguments.instances, arguments.firstVertexOrIndex, arguments.vertexOffset, arguments.firstInstance);
            if (arguments.count == 0 || arguments.instances == 0) continue;
            std::set<std::size_t> patched;
            recordWords.clear();
            const auto patch = [&](const std::vector<std::pair<std::size_t, std::size_t>>& words, std::uint32_t value) {
                for (const auto& [program, word] : words) {
                    writablePrograms[program].userData[word] = value;
                    patched.insert(program);
                    recordWords.push_back({program, word, value});
                }
            };
            patch(baseVertexWords, indirect.recordBytes == 20 ? arguments.vertexOffset : arguments.firstVertexOrIndex);
            patch(startInstanceWords, arguments.firstInstance);
            patch(drawIndexWords, record);
            patch(startIndexWords, arguments.firstVertexOrIndex);
            if (graphics.stages.tessellation) {
                for (std::size_t i = 0; i < programs.size(); ++i) {
                    if (programs[i].binary.stage == Stage::TessellationControl || programs[i].binary.stage == Stage::TessellationEvaluation) patched.insert(i);
                }
            }
            Pm4::DrawParameters direct{0, arguments.count, 0, arguments.instances, drawParameters.flags, drawParameters.indexed, 0, 0};
            if (drawParameters.indexed) {
                if (indirect.indexLimitKnown) {
                    if (arguments.firstVertexOrIndex >= drawParameters.indexCount) continue;
                    direct.indexCount = std::min(arguments.count, drawParameters.indexCount - arguments.firstVertexOrIndex);
                } else {
                    const auto end = static_cast<std::uint64_t>(arguments.firstVertexOrIndex) + arguments.count;
                    require(end <= std::numeric_limits<std::uint32_t>::max(), "indirect draw index range overflow");
                    require(end * drawParameters.indexSize <= std::numeric_limits<std::uint64_t>::max() - drawParameters.indexAddress, "indirect draw index range address overflow");
                    direct.indexCount = arguments.count;
                }
                direct.indexAddress = drawParameters.indexAddress + static_cast<std::uint64_t>(arguments.firstVertexOrIndex) * drawParameters.indexSize;
                direct.indexSize = drawParameters.indexSize;
            } else {
                direct.firstVertex = indirect.indxOffset;
            }
            if (graphics.stages.mesh) {
                setMeshIndexBuffer(direct);
                patched.insert(0);
            }
            bool rematerialized = false;
            for (const auto programIndex : patched) {
                const auto pushBytes = programResults[programIndex]->pushConstants.size();
                const auto previousInfo = vertexInfos[programIndex];
                decodeVertexInfo(programIndex);
                if (pushWord && forwardRecordWords(programIndex, results[resultIndex[programIndex]], previousInfo)) {
                    const auto& result = results[resultIndex[programIndex]];
                    wordsForwarded += static_cast<std::uint64_t>(std::count_if(recordWords.begin(), recordWords.end(), [&](const RecordWord& word) { return word.program == programIndex; }));
                    if (!verifyPushWord) continue;
                    const auto rebuiltState = stageGraphics(programIndex);
                    const auto fresh = materializeDrawStage(programIndex, pushOffsets[programIndex], queue, submission, packetOffset, trace.token, programs, rebuiltState ? *rebuiltState : graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation, forcedBarycentrics);
                    for (auto& stage : stages) if (stage.program == &result) stage.registeredImageViews = stageCaptures[programIndex].registeredViews.get();
                    if (!rejected.empty()) return DrawVerdict::Rejected;
                    verifyForwardedWords(programIndex, result, *fresh);
                    continue;
                }
                if (pushWord) wordsRefused += static_cast<std::uint64_t>(std::count_if(recordWords.begin(), recordWords.end(), [&](const RecordWord& word) { return word.program == programIndex; }));
                auto& programResult = programResults[programIndex];
                const auto stage = std::ranges::find(stages, programResult, &Graphics::CompiledShader::program);
                const auto patchedState = stageGraphics(programIndex);
                const auto fresh = materializeDrawStage(programIndex, pushOffsets[programIndex], queue, submission, packetOffset, trace.token, programs, patchedState ? *patchedState : graphics, pixel, vertexInfos, memory, linked, programs[programIndex].binary.stage == Stage::TessellationControl || programs[programIndex].binary.stage == Stage::TessellationEvaluation ? direct : drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation, forcedBarycentrics);
                if (!rejected.empty()) return DrawVerdict::Rejected;
                require(fresh->pushConstants.size() == pushBytes, "patched program changed its push constant layout");
                if (captureInputs) programResult = fresh.get();
                else results[resultIndex[programIndex]] = *fresh;
                if (stage != stages.end()) {
                    stage->program = programResult;
                    stage->registeredImageViews = stageCaptures[programIndex].registeredViews.get();
                }
                ++stagesRecompiled;
                rematerialized = true;
            }
            if (rematerialized && ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFields(false)) layoutFits = recordFits();
            const bool recordOverLimit = !layoutFits;
            const auto refuseOverLimit = [&] {
                {
                    std::lock_guard cacheLock(drawCacheMutex);
                    ++drawEntryCounters.recordsOverLimit;
                }
                ReportRefusedDraw(RefusedDraw(programs.front().binary.codeAddress, "indirect draw record " + std::to_string(record) + " exceeds a device descriptor limit after specializing its image selectors"));
            };
            if (recordOverLimit && specializedImageSelectors()) {
                refuseOverLimit();
                continue;
            } else if (recordOverLimit) {
                logSpecializedSelectors();
                recordSelectors.emplace();
                std::uint32_t recordCursor = 0;
                for (std::size_t programIndex = 0; programIndex < programs.size(); ++programIndex) {
                    if (programResults[programIndex] == nullptr || roles[programIndex] == Role::GeometryBack) continue;
                    const auto stageKind = programs[programIndex].binary.stage;
                    recordCursor = Graphics::StagePushOffset(recordCursor, stageKind, fixedSlots);
                    require(recordCursor <= Graphics::PushBlockBytes(fixedSlots), "stage push constant offset exceeds the pipeline push constant block");
                    const auto pushBudget = Graphics::StagePushBudget(Graphics::StagePushLimit(graphics.stages, recordCursor, graphics.depthRemap.mode != 0u), recordCursor, stageKind, fixedSlots, hasFragment);
                    pushOffsets[programIndex] = recordCursor;
                    auto& programResult = programResults[programIndex];
                    const auto* previousResult = programResult;
                    const bool tessellation = stageKind == Stage::TessellationControl || stageKind == Stage::TessellationEvaluation;
                    if (stageKind == Stage::Fragment) {
                        for (auto previous = programIndex; previous-- > 0;) {
                            if (programResults[previous] == nullptr) continue;
                            pixel = Graphics::DefaultUnexportedInputs(decode->pixel, programResults[previous]->parameterExports);
                            break;
                        }
                    }
                    const auto rebuiltState = stageGraphics(programIndex);
                    const auto materialized = materializeDrawStage(programIndex, recordCursor, queue, submission, packetOffset, trace.token, programs, rebuiltState ? *rebuiltState : graphics, pixel, vertexInfos, memory, linked, tessellation ? direct : drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, meshLayerLocation, forcedBarycentrics);
                    if (!rejected.empty()) return DrawVerdict::Rejected;
                    require(materialized->pushConstants.size() <= pushBudget, "stage push constants exceed the pipeline push constant block");
                    if (captureInputs) programResult = materialized.get();
                    else results[resultIndex[programIndex]] = *materialized;
                    for (auto& stage : stages) {
                        if (stage.program != previousResult) continue;
                        stage.program = programResult;
                        stage.registeredImageViews = stageCaptures[programIndex].registeredViews.get();
                        stage.pushConstantOffset = programResult->pushConstants.empty() ? 0u : recordCursor;
                    }
                    recordCursor += static_cast<std::uint32_t>(programResult->pushConstants.size());
                }
                {
                    std::lock_guard cacheLock(drawCacheMutex);
                    ++drawEntryCounters.recordSelectorRebuilds;
                }
                layoutFits = recordFits();
                if (!layoutFits) {
                    refuseOverLimit();
                    continue;
                }
            }
            fold(*programResults[0], direct);
            if (graphics.rectList && patched.contains(0)) buildRectList();
            snapshot();
            if (auto known = localDevice->KnownDrawRejection(graphics, stages)) {
                rejected = std::move(*known);
                return DrawVerdict::Rejected;
            }
            if (pipelined && pipelinedIndirect && record == lastDrawable && !gpuLock.owns_lock() && deferredLabels().labels.empty()) {
                runCaptureCheckHook();
                if (tail.queue != nullptr && capturedMemoryChanged(memory, {}, nullptr, compareRequired())) {
                    const RecaptureScope recapture;
                    return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
                }
                phaseTiming.Phase(DrawRowVectors);
                RunIndirectRecordHook(*localDevice, graphics, stages, record);
                auto writes = drawWriteRanges(graphics, stages);
                auto reads = QueuedDrawReadRanges(direct, stages);
                const auto commitQueue = submission.queue;
                const auto commitPacket = tail.packetOpcode;
                const auto epoch = DrawPipeline::EpochToken().load(std::memory_order_relaxed);
                auto commit = [this, localDevice = std::move(localDevice), decode = std::move(decode), direct, stages = std::move(stages), snapshots = std::move(snapshots), commitQueue, commitPacket, epoch, borderColorTable, writablePrograms = std::move(writablePrograms), results = std::move(results), memory = std::move(memory), linked = std::move(linked), stageCaptures = std::move(stageCaptures), matched = std::move(matched), matchedRegions = std::move(matchedRegions), fresh = std::move(fresh), decodeReads = std::move(decodeReads), shaderMemory = std::move(shaderMemory), entry = std::move(entry), dataEntry = std::move(dataEntry), compiledStages = std::move(compiledStages), stageData = std::move(stageData)] {
                    DrawPipeline::FollowEpoch(epoch);
                    GuestMemory::SetCurrentPacket(commitPacket, commitQueue);
                    commitDraw(localDevice, commitQueue, decode->state, direct, stages, snapshots, nullptr, {}, 0, nullptr, {}, 0, nullptr, borderColorTable);
                };
                auto held = std::make_shared<decltype(commit)>(std::move(commit));
                DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::IndirectDraw, [held] { (*held)(); }, std::move(writes), 0, {}, std::move(reads));
                phaseTiming.Phase(DrawRowLockWait);
                countRecordWords();
                timing.Mark("draw_enqueued");
                return drawn();
            }
            drainBeforeInline();
            lockForDraw();
            if (!recordedOne) {
                runCaptureCheckHook();
                if (tail.queue != nullptr && capturedMemoryChanged(memory, snapshots, nullptr, compareRequired())) {
                    gpuLock.unlock();
                    const RecaptureScope recapture;
                    return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
                }
            }
            recordedOne = true;
            noteDrawWriters(stages, submission.queue);
            phaseTiming.Phase(DrawRowVectors);
            localDevice->Draw(graphics, direct, stages, snapshots, nullptr, tracePtr, 0, nullptr, borderColorTable);
            RunIndirectRecordHook(*localDevice, graphics, stages, record);
            phaseTiming.Phase(DrawRowGraphics);
        }
        countRecordWords();
        timing.Mark("draw_and_resource_release");
        return drawn();
    }

    std::vector<std::shared_ptr<DispatchVariant>> recipeStages;
    if (registerKey && !drawParameters.indirect && !patchedStages && !graphics.stages.tessellationGeometry && Graphics::DrawRecipes()) {
        recipeStages.reserve(programs.size());
        for (std::size_t i = 0; i < programs.size(); ++i) recipeStages.push_back(drawHit ? (matched[i] != nullptr && matched[i]->donor != nullptr ? matched[i]->donor : matched[i]) : fresh[i]);
        if (std::all_of(recipeStages.begin(), recipeStages.end(), [](const std::shared_ptr<DispatchVariant>& variant) { return variant == nullptr; })) recipeStages.clear();
    }
    const auto recipeDonor = drawHit && entry != nullptr ? entry->donor : nullptr;
    std::shared_ptr<const DrawRecipe> recipe;
    if (drawHit && !recipeStages.empty()) {
        recipe = findDrawRecipe(drawKey, recipeStages, recipeDonor);
        if (recipe == nullptr) VulkanDevice::NoteDrawRecipeMiss(VulkanDevice::DrawRecipePrecheck::NoRecipe);
    }
    if (recipe == nullptr) {
        if (auto known = localDevice->KnownDrawRejection(graphics, stages)) {
            rejected = std::move(*known);
            return DrawVerdict::Rejected;
        }
    }
    if (static const bool nameVariants = std::getenv("APS5_PROFILE_GPU_DRAWS") != nullptr; nameVariants && stages.size() == programs.size()) {
        static std::mutex namedMutex;
        static auto& named = *new std::set<std::uint64_t>;
        std::lock_guard namedLock(namedMutex);
        for (std::size_t i = 0; i < stages.size(); ++i) {
            if (stages[i].program == nullptr || !named.insert(stages[i].program->variantId).second) continue;
            std::fprintf(stderr, "[drawvariant] 0x%llx stage %d code 0x%llx\n", static_cast<unsigned long long>(stages[i].program->variantId), static_cast<int>(stages[i].stage), static_cast<unsigned long long>(programs[i].binary.codeAddress));
        }
    }
    if (pipelined && (!drawParameters.indirect || pipelinedIndirect) && (tail.queue == nullptr || deferredLabels().labels.empty())) {
        runCaptureCheckHook();
        if (capturedMemoryChanged(memory, {}, nullptr, compareRequired())) {
            const RecaptureScope recapture;
            if (tail.queue != nullptr) return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
            restartFinishedDraw(tail);
            return finishDraw(tail, timing);
        }
        phaseTiming.Phase(DrawRowVectors);
        auto writes = drawWriteRanges(graphics, stages);
        if (tail.thinShape != 0 && tail.thinKey == 0 && tail.programs != nullptr) registerThinShape(tail.thinShape, *tail.programs, stageCaptures, vertexInfos);
        const auto thinKey = tail.thinKey;
        auto thinJob = tail.thinJob;
        const auto commitQueue = submission.queue;
        const auto commitPacket = tail.packetOpcode;
        const auto epoch = DrawFinisher::OnFinisherThread() ? tail.epoch : DrawPipeline::EpochToken().load(std::memory_order_relaxed);
        auto reads = QueuedDrawReadRanges(drawParameters, stages);
        auto prepared = recipe == nullptr && DrawFinisher::OnFinisherThread() ? localDevice->PrepareDraw(decode->state, drawParameters, stages, !Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoFinisherPrepare)) : Graphics::PreparedDrawPtr{};
        const bool pipelineRequested = recipe == nullptr && !drawHit && !drawParameters.indirect && localDevice->RequestDrawPipeline(decode->state, stages);
        if (!BuildsEarlyTestsModule(localDevice, graphics, stages)) QueueLibrariesAhead(localDevice, graphics.stages, stages, compiledStages, stageCaptures, stageData, matched, fresh);
        auto commit = [this, thinKey, thinJob, prepared = std::move(prepared), localDevice = std::move(localDevice), decode = std::move(decode), drawParameters, stages = std::move(stages), snapshots = std::move(snapshots), recipe = std::move(recipe), recipeStages = std::move(recipeStages), drawKey, recipeDonor, shape = tail.shapeKey, commitQueue, commitPacket, epoch, borderColorTable, pipelineRequested, trace = trace, writablePrograms = std::move(writablePrograms), results = std::move(results), memory = std::move(memory), linked = std::move(linked), stageCaptures = std::move(stageCaptures), matched = std::move(matched), matchedRegions = std::move(matchedRegions), fresh = std::move(fresh), decodeReads = std::move(decodeReads), shaderMemory = std::move(shaderMemory), entry = std::move(entry), dataEntry = std::move(dataEntry), compiledStages = std::move(compiledStages), stageData = std::move(stageData)]() mutable {
            DrawPipeline::FollowEpoch(epoch);
            GuestMemory::SetCurrentPacket(commitPacket, commitQueue);
            const bool pendingThin = thinKey != 0 || thinJob != nullptr;
            if (pendingThin) {
                ThinPendingKey() = thinKey;
                ThinPendingJob() = thinJob;
            }
            commitDraw(localDevice, commitQueue, decode->state, drawParameters, stages, snapshots, recipe, recipeStages, drawKey, recipeDonor, trace, shape, prepared.get(), borderColorTable, true, pipelineRequested);
            if (pendingThin) {
                ThinPendingKey() = 0;
                ThinPendingJob() = nullptr;
            }
        };
        auto held = std::make_shared<decltype(commit)>(std::move(commit));
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Draw, [held] { (*held)(); }, std::move(writes), 0, {}, std::move(reads), true);
        phaseTiming.Phase(DrawRowLockWait);
        timing.Mark("draw_enqueued");
        return drawn();
    }
    if (drawParameters.indirect) drainBeforeInline();
    auto pipeline = recipe != nullptr ? recipe->pipeline.lock() : nullptr;
    if (pipeline == nullptr && !gpuLock.owns_lock()) pipeline = localDevice->PrebuildDrawPipeline(graphics, stages);
    lockForDraw();
    runCaptureCheckHook();
    if (tail.queue != nullptr && capturedMemoryChanged(memory, snapshots, nullptr, compareRequired())) {
        gpuLock.unlock();
        const RecaptureScope recapture;
        return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
    }
    noteDrawWriters(stages, submission.queue);
    phaseTiming.Phase(DrawRowVectors);
    if (recipe != nullptr) {
        if (localDevice->DrawFromRecipe(graphics, drawParameters, stages, snapshots, recipe, tracePtr) == RecipeOutcome::Recorded) {
            phaseTiming.Phase(DrawRowGraphics);
            timing.Mark("draw_and_resource_release");
            return drawn();
        }

        VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Restart, VulkanDevice::RecipeKind::Draw);
    }
    std::shared_ptr<const DrawRecipe> built;
    localDevice->Draw(graphics, drawParameters, stages, snapshots, recipeStages.empty() ? nullptr : &built, tracePtr, tail.shapeKey, nullptr, borderColorTable);
    phaseTiming.Phase(DrawRowGraphics);
    if (built != nullptr) attachDrawRecipe(drawKey, recipeStages, std::move(built), recipeDonor);
    timing.Mark("draw_and_resource_release");
    return drawn();
}

void Driver::restartFinishedDraw(DrawTail& tail) {
    const auto changed = [](const DrawProgram& program) {
        return std::any_of(program.memory.begin(), program.memory.end(), [](const ShaderRecompiler::MemoryRegion& region) { return !region.bytes.empty() && GuestMemory::CompareMapped(region.guestAddress, region.bytes) != GuestMemory::Compare::Equal; });
    };
    if (std::any_of(tail.programs->begin(), tail.programs->end(), changed)) {
        if (tail.programs != &tail.writablePrograms) {
            tail.writablePrograms = *tail.programs;
            tail.programs = &tail.writablePrograms;
        }
        for (auto& program : tail.writablePrograms) {
            if (program.nullPixel || !changed(program)) continue;
            auto snapshot = ProgramSnapshot(*tail.submission->shaders, program.binary.codeAddress, {program.snapshot->type});
            if (snapshot == program.snapshot) continue;
            const auto& fresh = *snapshot;
            program.codeOffset = static_cast<std::size_t>((program.binary.codeAddress - fresh.codeAddress) / sizeof(std::uint32_t));
            program.binary.code = std::span(fresh.code).subspan(program.codeOffset);
            program.binary.headerAddress = fresh.headerAddress;
            program.binary.header = fresh.header;
            program.memory = {{{fresh.codeAddress, std::as_bytes(std::span(fresh.code))}, {fresh.headerAddress, fresh.header}}};
            if (fresh.header.empty()) NoteRawGraphicsDraw(fresh);
            program.snapshot = std::move(snapshot);
        }
    }
    if (tail.drawHit && !tail.userPatches.empty()) {
        if (verifyDrawRecipe()) {
            std::lock_guard cacheLock(drawCacheMutex);
            ++drawEntryCounters.restartPatchSkipped;
        } else {
            auto patched = std::make_shared<DrawDecode>(*tail.decode);
            for (const auto& patch : tail.userPatches) patched->programs[patch.program].userData[patch.index] = patch.value;
            tail.decode = std::move(patched);
        }
    }
    const auto& programs = *tail.programs;
    const auto count = programs.size();
    tail.drawParameters = tail.resolvedParameters;
    tail.memory.clear();
    AppendProgramMemory(tail.memory, programs);
    tail.results.clear();
    tail.compiledStages.clear();
    tail.stages.clear();
    tail.pushCursorBytes = 0;
    tail.programResults.assign(count, nullptr);
    tail.stageCaptures.assign(count, {});
    tail.matched.assign(count, nullptr);
    tail.matchedRegions.assign(count, {});
    tail.fresh.assign(count, nullptr);
    tail.recompiled.assign(count, false);
    tail.dataCandidates.assign(count, {});
    tail.reused.assign(count, false);
    tail.stageData.assign(count, {});
    tail.dataEntry = nullptr;
    tail.drawHit = false;
    tail.verifyHit = false;
    tail.patchedStages = false;
    for (std::size_t i = 0; i < count; ++i) {
        tail.decodeReads[i].clear();
        tail.vertexInfos[i].reset();
        DecodeStageVertexInfo(tail, i);
    }
    tail.shaderMemory = std::make_unique<ShaderMemory>(tail.memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
}

void Driver::commitDraw(std::shared_ptr<VulkanDevice> localDevice, std::uint32_t queue, const Graphics::State& graphics, const Pm4::DrawParameters& drawParameters, std::span<const Graphics::CompiledShader> stages, std::span<const Graphics::GuestMemorySnapshot> snapshots, const std::shared_ptr<const DrawRecipe>& recipe, const std::vector<std::shared_ptr<DispatchVariant>>& recipeStages, std::uint64_t drawKey, const std::shared_ptr<DrawEntry>& recipeDonor, VulkanDevice::DrawTraceContext trace, std::uint64_t shape, const Graphics::PreparedDraw* prepared, std::optional<std::uint64_t> borderColorTable, bool allowIndexWait, bool pipelineRequested) {
    const auto* tracePtr = trace.token != 0 ? &trace : nullptr;
    const bool earlyTestsModule = BuildsEarlyTestsModule(localDevice, graphics, stages);
    if (localDevice != nullptr && !earlyTestsModule && !pipelineRequested) localDevice->PrebuildGraphicsLibrariesOnFirstVisit(graphics.stages, stages);
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Draw);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    if (auto current = device.Load(); current != nullptr && current != localDevice) localDevice = std::move(current);
    struct SubmitDue {
        Driver& driver;
        const std::shared_ptr<VulkanDevice>& device;
        ~SubmitDue() noexcept(false) {
            if (std::uncaught_exceptions() == 0) driver.submitDueAfterCommit(device.get());
        }
    } submitDue{*this, localDevice};
    recordLabelsForPacket(localDevice.get(), queue);
    noteDrawWriters(stages, queue);
    const auto resumeIndexRead = [&] {
        if (device.Load() != localDevice) return false;
        noteDrawWriters(stages, queue);
        return true;
    };
    std::function<bool()> deviceCurrent;
    if (allowIndexWait && drawParameters.indexed && !drawParameters.indirect) deviceCurrent = std::cref(resumeIndexRead);
    const auto skipDraw = [&] {
        CaptureTrace::LogBestEffort("draw-skipped token=%llu submission=%llu queue=%u offset=%zu reason=index-wait-recorder-lost", static_cast<unsigned long long>(trace.token), static_cast<unsigned long long>(trace.submission), queue, trace.offset);
        localDevice.reset();
    };
    if (recipe != nullptr) {
        const auto result = localDevice->DrawFromRecipe(graphics, drawParameters, stages, snapshots, recipe, tracePtr, deviceCurrent);
        if (result == RecipeOutcome::Recorded) {
            if (const auto thinKey = ThinDrawEnabled() ? std::exchange(ThinPendingKey(), 0) : 0; thinKey != 0) registerThinEntry(thinKey, recipe, graphics, stages, ThinPendingJob().get());
            return;
        }
        if (result == RecipeOutcome::RecorderLost) {
            skipDraw();
            return;
        }
        VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Restart, VulkanDevice::RecipeKind::Draw);
    }
    std::shared_ptr<const DrawRecipe> built;
    const auto thinKey = ThinDrawEnabled() ? std::exchange(ThinPendingKey(), 0) : std::uint64_t{0};
    if (localDevice->Draw(graphics, drawParameters, stages, snapshots, recipeStages.empty() && thinKey == 0 ? nullptr : &built, tracePtr, shape, prepared, borderColorTable, deviceCurrent) == Graphics::DrawResult::RecorderLost) {
        skipDraw();
        return;
    }
    if (built != nullptr && thinKey != 0) registerThinEntry(thinKey, built, graphics, stages, ThinPendingJob().get());
    if (built != nullptr && !recipeStages.empty()) attachDrawRecipe(drawKey, recipeStages, std::move(built), recipeDonor);
}

}
