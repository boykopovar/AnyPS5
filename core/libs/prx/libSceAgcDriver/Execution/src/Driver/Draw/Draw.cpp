#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawProgramTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "SpirvBackend/SpirvVertexLayer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexInput.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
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
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>

namespace AgcDriver::DriverDetail {

namespace {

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

void TraceSubmissionFailure(std::uint64_t token, const Submission& submission, std::size_t packetOffset, std::size_t completedSubdraws, const std::exception_ptr& failure) {
    if (token == 0) return;
    try {
        const auto reason = ExceptionReason(failure);
        AgcDriver::CaptureTrace::Log("draw-submission-failed token=%llu submission=%llu queue=%x offset=%zu exception=%s reason=%.256s completedSubdraws=%zu",
                static_cast<unsigned long long>(token), static_cast<unsigned long long>(submission.serial), submission.queue, packetOffset, ExceptionType(failure), reason.c_str(), completedSubdraws);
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

const char* DrawVerdictName(DrawVerdict verdict) {
    switch (verdict) {
        case DrawVerdict::Drawn: return "Drawn";
        case DrawVerdict::Nothing: return "Nothing";
        case DrawVerdict::Rejected: return "Rejected";
        case DrawVerdict::Split: return "Split";
    }
    return "Unknown";
}

std::string_view TrimmedReason(std::string_view reason) {
    if (reason.size() > 200) reason = reason.substr(0, 200);
    return reason;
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
    if (pass(false, true) == DrawVerdict::Rejected || pass(true, true) == DrawVerdict::Rejected) return DrawVerdict::Rejected;
    const SynchronousDrawCompileScope synchronous;
    const auto depthPass = pass(false, false);
    if (depthPass == DrawVerdict::Rejected) return depthPass;
    const auto mergePass = pass(true, false);
    if (mergePass == DrawVerdict::Rejected) return mergePass;
    return depthPass == DrawVerdict::Drawn || mergePass == DrawVerdict::Drawn ? DrawVerdict::Drawn : DrawVerdict::Nothing;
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
    DrawRelocationPending relocationPending{};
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
    bool sealBefore = false;
    const Submission* submission = nullptr;
    std::uint32_t submissionQueue = 0;
    std::uint64_t drawIdentity = 0;
    std::uint64_t drawAlias = 0;
    bool deferredLookup = false;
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

    void Reset() {
        profile = false;
        phaseMs = {};
        captures = 0;
        phaseLap = {};
        handedAt = {};
        phaseTiming.profile = false;
        drawParameters = {};
        resolvedParameters = {};
        userPatches.clear();
        pipelined = false;
        traceIndirect = false;
        dumpTarget = 0;
        dumpSlot1 = 0;
        localDevice.reset();
        registerKey = false;
        drawKey = 0;
        entry.reset();
        decode.reset();
        relocatedDecode.reset();
        dataEntry.reset();
        shapeKey = 0;
        relocationPending = {};
        pixel = {};
        writablePrograms.clear();
        programs = nullptr;
        memory.clear();
        linked.clear();
        vertexInfos.clear();
        decodeReads.clear();
        shaderMemory.reset();
        results.clear();
        compiledStages.clear();
        stages.clear();
        pushCursorBytes = 0;
        programResults.clear();
        stageCaptures.clear();
        matched.clear();
        matchedRegions.clear();
        fresh.clear();
        recompiled.clear();
        dataCandidates.clear();
        reused.clear();
        stageData.clear();
        drawHit = false;
        verifyHit = false;
        stageEntries = false;
        patchedStages = false;
        sealBefore = false;
        submission = nullptr;
        submissionQueue = 0;
        drawIdentity = 0;
        drawAlias = 0;
        deferredLookup = false;
        submissionSerial = 0;
        packetOffset = 0;
        packetOpcode = 0;
        reg207 = 0;
        epoch = 0;
        queue = nullptr;
        packet = {};
        rejected = nullptr;
        traceToken = 0;
        trace = {};
        ownRejected.clear();
        gpuLock = nullptr;
        if (ownLock.owns_lock()) ownLock.unlock();
    }
};

namespace {

struct DrawTailPool {
    std::mutex mutex;
    std::vector<DrawTail*> freeList;
};

DrawTailPool& drawTailPool() {
    static auto* pool = new DrawTailPool();
    return *pool;
}

std::shared_ptr<DrawTail> acquireDrawTail() {
    DrawTail* raw = nullptr;
    {
        auto& pool = drawTailPool();
        std::lock_guard lock(pool.mutex);
        if (!pool.freeList.empty()) {
            raw = pool.freeList.back();
            pool.freeList.pop_back();
        }
    }
    if (raw == nullptr) raw = new DrawTail();
    return std::shared_ptr<DrawTail>(raw, [](DrawTail* tail) {
        tail->Reset();
        auto& pool = drawTailPool();
        std::lock_guard lock(pool.mutex);
        if (pool.freeList.size() < 32u) {
            pool.freeList.push_back(tail);
            return;
        }
        delete tail;
    });
}

}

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

bool UnderPendingImage(VulkanDevice& device, std::uint64_t address, std::size_t bytes) {
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + bytes}}};
    if (!Graphics::StorageTexture::AnyPendingOverlaps(range)) return false;
    device.SyncRecordedWrites(address, bytes);
    return true;
}

std::vector<Pm4::DrawArguments> ReadIndirectRecords(VulkanDevice& device, const Pm4::DrawParameters::IndirectDraw& indirect) {
    auto count = indirect.count;
    if (indirect.countIndirect) {
        const auto value = UnderPendingImage(device, indirect.countAddress, sizeof(std::uint32_t)) ? Pm4::ReadDrawCountUnsynced(indirect) : Pm4::ReadDrawCount(indirect);
        count = std::min(value, indirect.count);
    }
    std::vector<Pm4::DrawArguments> records;
    if (count == 0) return records;
    const bool unsynced = UnderPendingImage(device, indirect.arguments, static_cast<std::size_t>(static_cast<std::uint64_t>(count - 1) * indirect.stride + indirect.recordBytes));
    records.reserve(count);
    for (std::uint32_t record = 0; record < count; ++record) records.push_back(unsynced ? Pm4::ReadDrawArgumentsUnsynced(indirect, record) : Pm4::ReadDrawArguments(indirect, record));
    return records;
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

struct ContentRecipeSlot {
    std::uint64_t deviceSerial = 0;
    std::uint64_t shape = 0;
    std::uint64_t vertexHash = 0;
    std::vector<std::uint32_t> contentKey;
    std::shared_ptr<const DrawRecipe> recipe;
};

struct ContentRecipeCache {
    static constexpr std::size_t Slots = 4096;
    static constexpr std::size_t Stripes = 64;
    std::array<AgcDriver::Mutex, Stripes> locks;
    std::array<ContentRecipeSlot, Slots> slots;

    static std::uint64_t VertexHash(const Pm4::DrawParameters& params, std::span<const Graphics::CompiledShader> stages) {
        std::uint64_t h = 0xcbf29ce484222325ull;
        const auto mix = [&](std::uint64_t v) {
            h ^= v;
            h *= 0x100000001b3ull;
        };
        mix(params.indexSize);
        mix(params.indexed ? 1u : 0u);
        for (const auto& s : stages) {
            if (s.program == nullptr) {
                mix(0);
                continue;
            }
            const auto* attrs = s.vertexAttributes != nullptr ? s.vertexAttributes : &s.program->vertexAttributes;
            mix(attrs->size());
            for (const auto& a : *attrs) {
                mix(a.location | (a.components << 8u) | (a.fetchIndex << 16u) | (a.formatComponents << 24u));
                mix(static_cast<std::uint32_t>(Graphics::DecodeVertexFormat(a).format));
                mix((Graphics::ZeroVertexChangesLayout(a) ? 1u : 0u) | (Graphics::NullVertexDescriptor(a) ? 2u : 0u));
                mix(a.resource.fields[1] & 0xffff0000u);
                mix(a.resource.fields[3]);
            }
        }
        return h;
    }

    static std::size_t SlotIndex(std::uint64_t deviceSerial, std::uint64_t shape, std::uint64_t vertexHash, const std::vector<std::uint32_t>& contentKey) {
        std::uint64_t h = deviceSerial ^ (shape * 0x9e3779b97f4a7c15ull) ^ (vertexHash * 0xbf58476d1ce4e5b9ull);
        h ^= contentKey.size();
        for (const auto w : contentKey) {
            h ^= w;
            h *= 0x100000001b3ull;
        }
        return static_cast<std::size_t>((h ^ (h >> 32u)) & (Slots - 1u));
    }

    std::shared_ptr<const DrawRecipe> Find(std::uint64_t deviceSerial, std::uint64_t shape, std::uint64_t vertexHash, const std::vector<std::uint32_t>& contentKey) {
        const auto idx = SlotIndex(deviceSerial, shape, vertexHash, contentKey);
        std::lock_guard lock(locks[idx & (Stripes - 1u)]);
        const auto& s = slots[idx];
        if (s.recipe != nullptr && s.deviceSerial == deviceSerial && s.shape == shape && s.vertexHash == vertexHash && s.contentKey == contentKey && !s.recipe->templateRef.expired() && !s.recipe->pipeline.expired()) {
            return s.recipe;
        }
        return nullptr;
    }

    void Store(std::uint64_t deviceSerial, std::uint64_t shape, std::uint64_t vertexHash, const std::vector<std::uint32_t>& contentKey, const std::shared_ptr<const DrawRecipe>& recipe) {
        const auto idx = SlotIndex(deviceSerial, shape, vertexHash, contentKey);
        std::lock_guard lock(locks[idx & (Stripes - 1u)]);
        auto& s = slots[idx];
        s.deviceSerial = deviceSerial;
        s.shape = shape;
        s.vertexHash = vertexHash;
        s.contentKey = contentKey;
        s.recipe = recipe;
    }
};

ContentRecipeCache& contentRecipeCache() {
    static auto* cache = new ContentRecipeCache();
    return *cache;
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

std::unordered_map<std::uint64_t, bool>& CpuIndirectPrograms() {
    return HostThreadLocal<std::unordered_map<std::uint64_t, bool>, CpuIndirectProgramsStorage>();
}

}

DrawVerdict Driver::draw(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::size_t packetOffset, std::string& rejected, DrawSplit& split) {
    PerformanceTimer timing("Driver.Draw");
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto tailHolder = acquireDrawTail();
    auto& tail = *tailHolder;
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
    if (pipelined && drawParameters.indirect) {
        const auto& indirect = *drawParameters.indirect;
        auto& pipeline = DrawPipeline::Queue0();
        const bool overlaps = pipeline.Busy() && (pipeline.Overlaps(indirect.arguments, static_cast<std::size_t>(std::max<std::uint64_t>(indirect.RangeBytes(), indirect.recordBytes))) || (indirect.countIndirect && pipeline.Overlaps(indirect.countAddress, 4)));
        if (!pipelinedIndirect || overlaps) pipeline.Drain(DrawPipeline::DrainReason::Indirect, 0x100, overlaps ? "arguments_queued" : "unpipelined");
    }
    auto& traceIndirect = tail.traceIndirect;
    if (const auto verdict = precheckDraw(queue, submission, packetOffset, packet, drawParameters, rejected, traceIndirect)) {
        TraceDrawAttemptFailure(traceToken, "precheck", "rejected", submission.serial, submission.queue, packetOffset, rejected);
        return *verdict;
    }
    phaseTiming.Phase(DrawRowPrecheck);
    using Stage = ShaderRecompiler::ShaderStage;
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

    const bool useDrawEntries = drawEntries() && !ShaderRecompiler::DebugProbeActive() && !dumpGraphics && dumpTarget == 0 && dumpSlot1 == 0 && drawEntriesThisDraw();
    tail.registerKey = useDrawEntries && registerKeyEnabled();
    const bool registerKey = tail.registerKey;
    auto& drawKey = tail.drawKey;
    std::array<std::uint64_t, 5> drawKeyComponents{};
    auto& entry = tail.entry;
    auto& decode = tail.decode;
    auto& dataEntry = tail.dataEntry;
    auto& shapeKey = tail.shapeKey;
    std::uint64_t drawIdentity = 0, drawAlias = 0;
    auto& userPatches = tail.userPatches;
    if (registerKey) {
        const auto keyStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        std::shared_ptr<const DrawRelocation> relocation;
        bool aliasFirst = false;
        if (drawRelocationEnabled()) {
            drawIdentity = drawIdentityKey(queue, *submission.shaders);
            std::lock_guard cacheLock(drawCacheMutex);
            if (!DrawFinisher::Busy()) learnPendingRelocation();
            const auto known = drawRelocations.find(drawIdentity);
            if (known != drawRelocations.end()) {
                auto& trial = drawRelocationTrials[drawIdentity];
                if (trial.idle != 0) --trial.idle;
                else relocation = known->second;
                aliasFirst = relocation != nullptr && trial.productive;
            }
        }
        drawKey = drawRegisterKey(queue, *submission.shaders, localDevice->Serial(), &shapeKey, traceDrawCache() ? &drawKeyComponents : nullptr, aliasFirst ? relocation.get() : nullptr, aliasFirst ? &drawAlias : nullptr);
        static const bool noteKeys = std::getenv("APS5_PROFILE_DRAW") != nullptr || std::getenv("APS5_PIPELINE_STATS") != nullptr;
        if (noteKeys) DrawPipeline::NoteDrawKey(drawKey, shapeKey);
        std::unique_lock cacheLock(drawCacheMutex);
        ++drawEntryCounters.lookups;
        ++drawEntryCounters.registerKeyLookups;
        if (profile) drawEntryCounters.keyUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - keyStart).count();
        auto found = drawCache.find(drawKey);
        if (found == drawCache.end() && DrawFinisher::Busy()) {
            bool shapeMatters = false;
            if (DrawFinisher::Overlap() && drawDataHits()) {
                const auto shape = drawShapes.find(shapeKey);
                shapeMatters = shape == drawShapes.end() || !drawCache.contains(shape->second);
            }
            const bool drain = !DrawFinisher::Overlap() || DrawFinisher::Get().PendingKey(drawKey, shapeMatters ? shapeKey : 0);
            if (drain) {
                cacheLock.unlock();
                DrawFinisher::Get().Drain();
                cacheLock.lock();
                found = drawCache.find(drawKey);
            }
            if (DrawFinisher::Overlap()) DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Lookup, drain);
        }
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
                drawRelocationPending = {drawKey, drawAlias, drawIdentity};
                tail.relocationPending = drawRelocationPending;
            }
            if (drawAlias != 0) relocateDrawEntry(queue, drawAlias, entry, decode, userPatches);
            if (relocation != nullptr) {
                auto& trial = drawRelocationTrials[drawIdentity];
                ++trial.lookups;
                if (trial.lookups >= DrawRelocationTrial::Window) {
                    trial.productive = trial.hits * DrawRelocationTrial::MinimumHitShare >= trial.lookups;
                    if (!trial.productive) trial.idle = DrawRelocationTrial::IdleDraws;
                    trial.lookups = trial.hits = trial.admissions = 0;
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
                    drawRelocationPending.donor = dataEntry;
                    tail.relocationPending.donor = dataEntry;
                }
            }
        }
        if (traceDrawCache()) traceDrawKeyLookup(drawKeyComponents, found == drawCache.end());
        if (traceDrawCache()) {
            traceInsert(traceKeysSeen, drawKey);
            traceInsert(traceShapes, shapeKey);
        }
        maybeReportDrawCache(profile);
    }
    if (decode != nullptr && !DecodeProgramsCurrent(*decode, *submission.shaders)) {
        userPatches.clear();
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
    const auto writesMemory = [](const DrawProgram& program) { return ProgramWritesMemory(*program.snapshot, program.codeOffset) || (program.tailContinuation != nullptr && ProgramWritesMemory(*program.tailContinuation, 0)); };
    if (const auto targets = Graphics::LateTestMergeSplitTargets(queue.context, graphics, decode->pixel, localDevice->Target().supportedCapabilities); targets != 0 && std::ranges::none_of(decode->programs, writesMemory)) {
        split = {targets, graphics.renderExtent.width, graphics.renderExtent.height};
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
    if (std::any_of(programs.begin(), programs.end(), [](const DrawProgram& program) { return SkippedShader(program.binary.codeAddress); })) return drawn();
    const bool emptyIndirectSkip = EmptyIndirectSkip();
    auto& cpuIndirectPrograms = CpuIndirectPrograms();
    const auto recordDraws = [&](const Pm4::DrawArguments& arguments) { return arguments.count != 0 && arguments.instances != 0 && (!drawParameters.indexed || !drawParameters.indirect->indexLimitKnown || arguments.firstVertexOrIndex < drawParameters.indexCount); };
    if (emptyIndirectSkip && drawParameters.indirect && !programs.empty()) {
        const auto known = cpuIndirectPrograms.find(programs.front().binary.codeAddress);
        if (known != cpuIndirectPrograms.end() && known->second) {
            const auto& indirect = *drawParameters.indirect;
            recordQueuedLabelsBeforeRead(submission.queue);
            const auto readStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            FinishLeaseWritesBeforeRead();
            const auto records = ReadIndirectRecords(*localDevice, indirect);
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
    }
    if (DrawFinisher::Busy()) {
        const bool drain = !DrawFinisher::Overlap();
        if (drain) DrawFinisher::Get().Drain();
        else DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Reads, false);
    }
    const bool earlyHandOff = pipelined && !drawParameters.indirect && !lockedPrepare && !dumpGraphics && dumpTarget == 0 && dumpSlot1 == 0 && !tracePrograms && !verifyDrawDataHits() && deferredLabels().labels.empty() && DrawFinisher::Enabled();
    const bool canDeferLookup = earlyHandOff && registerKey && traceToken == 0 && !verifyDrawEntries() && !verifyDrawRecipe() && std::all_of(programs.begin(), programs.end(), [](const DrawProgram& program) {
        return program.snapshot != nullptr && !ProgramWritesMemory(*program.snapshot, program.codeOffset) && (program.tailContinuation == nullptr || !ProgramWritesMemory(*program.tailContinuation, 0));
    });
    auto& memory = tail.memory;
    auto& linked = tail.linked;
    if (!canDeferLookup || DrawTableSnapshotEnabled()) {
        memory.reserve(2 * programs.size() + 32);
        AppendProgramMemory(memory, programs);
        linked.reserve(programs.size());
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const auto& program = programs[i];
            linked.push_back({roles[i], program.binary, program.userDataBase, program.firstUserSgpr, program.userData});
        }
    }
    timing.Mark("prepare");
    phaseTiming.Phase(DrawRowProgramPrepare);
    if (canDeferLookup) {
        tail.deferredLookup = true;
        tail.drawIdentity = drawIdentity;
        tail.drawAlias = drawAlias;
        tail.stageEntries = useDrawEntries && !(graphics.stages.tessellation && !drawParameters.indirect && drawParameters.instanceCount > 1u);
        tail.relocatedDecode = decode;
        const auto target = graphics.hasColorTarget ? graphics.color.address : 0;
        tail.traceToken = 0;
        tail.trace = VulkanDevice::DrawTraceContext{0, submission.serial, submission.queue, packetOffset, target};
        tail.submission = &submission;
        tail.submissionQueue = submission.queue;
        tail.packetOpcode = (packet[0] >> 8u) & 0xffu;
        tail.reg207 = readRegister(queue.context, 0x207);
        tail.dumpTarget = dumpTarget;
        tail.dumpSlot1 = dumpSlot1;
        tail.sealBefore = submission.queue == 0 && std::exchange(pendingSealWriteOnly(), false);
        tail.epoch = DrawPipeline::EpochToken().load(std::memory_order_relaxed);
        tail.submissionSerial = submission.serial;
        tail.packetOffset = static_cast<std::size_t>(packet.data() - submission.commands.data());
        noteFinisherHandOff(true);
        if (DrawTableSnapshotEnabled()) {
            tail.shaderMemory = std::make_unique<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
            KeepUserDataTables(*tail.shaderMemory, programs);
        }
        DrawFinisher::Pending held;
        if (DrawFinisher::Overlap()) {
            if (entry == nullptr) {
                held.key = drawKey;
                held.shape = shapeKey;
            }
            held.writes = DrawWriteRanges(graphics, {}, ExactDrawWrites());
            held.unknown = false;
            noteHeld(HeldReason::Known);
        }
        const auto handedVerdict = drawn();
        if (profile) tail.handedAt = std::chrono::steady_clock::now();
        DrawFinisher::Get().EnqueueParallel([this, tailHolder] {
            auto& job = *tailHolder;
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
                if (verdict == DrawVerdict::Rejected) throw std::runtime_error(job.ownRejected);
                finished = verdict == DrawVerdict::Drawn;
            } catch (const DrawCompilePending&) {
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

    auto& vertexInfos = tail.vertexInfos;
    vertexInfos.resize(programs.size());
    auto& decodeReads = tail.decodeReads;
    decodeReads.resize(programs.size());
    const auto decodeVertexInfo = [&](std::size_t i) {
        const auto& program = programs[i];
        if (program.binary.stage == Stage::Fragment || roles[i] == Role::GeometryBack) return;
        vertexInfos[i] = DecodeOrderedVertexStageInfo(program.binary.header, program.binary.headerAddress, program.userData, decodeReads[i], 8u - program.firstUserSgpr);
        if (vertexInfos[i]) {
            vertexInfos[i]->paClVsOutCntl = PositionExportLayout(program.snapshot.get(), program.codeOffset, program.binary.code, readRegister(queue.context, 0x207), program.tailContinuation.get()) | graphics.layerExports | graphics.viewportExports;
            vertexInfos[i]->depthRemapMode = graphics.depthRemap.mode;
            Graphics::ApplyPointSize(graphics, *vertexInfos[i]);
        }
    };
    if (!registerKey) {
        for (std::size_t i = 0; i < programs.size(); ++i) decodeVertexInfo(i);
        phaseTiming.Phase(DrawRowDecode);
    }
    auto& shaderMemory = tail.shaderMemory;
    shaderMemory = std::make_unique<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
    auto& results = tail.results;
    auto& compiledStages = tail.compiledStages;
    compiledStages.reserve(programs.size());
    auto& stages = tail.stages;
    stages.reserve(programs.size());
    auto& pushCursorBytes = tail.pushCursorBytes;

    auto& programResults = tail.programResults;
    programResults.assign(programs.size(), nullptr);

    auto& stageCaptures = tail.stageCaptures;
    stageCaptures.resize(programs.size());
    auto& matched = tail.matched;
    matched.resize(programs.size());
    auto& matchedRegions = tail.matchedRegions;
    matchedRegions.resize(programs.size());

    auto& fresh = tail.fresh;
    fresh.resize(programs.size());

    auto& recompiled = tail.recompiled;
    recompiled.assign(programs.size(), false);
    auto& dataCandidates = tail.dataCandidates;
    dataCandidates.resize(programs.size());
    auto& reused = tail.reused;
    reused.assign(programs.size(), false);
    auto& stageData = tail.stageData;
    stageData.resize(programs.size());
    auto& drawHit = tail.drawHit;
    auto& verifyHit = tail.verifyHit;
    tail.stageEntries = useDrawEntries && !(graphics.stages.tessellation && !drawParameters.indirect && drawParameters.instanceCount > 1u);
    const bool stageEntries = tail.stageEntries;
    try {
        lookupDraw(submission, localDevice, graphics, pixel, programs, roles, vertexInfos, stageEntries, registerKey, profile, drawKey, entry, matched, matchedRegions, drawHit, verifyHit, phaseTiming, phaseMs, dataEntry, dataCandidates, stageData);
    } catch (...) {
        TraceDrawAttemptException(traceToken, "lookup", submission.serial, submission.queue, packetOffset, std::current_exception());
        throw;
    }
    for (std::size_t i = 0; i < matched.size(); ++i) {
        if (matched[i] != nullptr) stageCaptures[i].registeredViews = matched[i]->registeredViews;
        if (matched[i] == nullptr || (matched[i]->shaderDataPatches.empty() && matched[i]->descriptorPatches.empty())) continue;
        applyShaderDataPatches(*matched[i]);
        if (stageData[i].compiled != nullptr) stageData[i].compiled = patchDataWords(*matched[i], stageData[i].words);
    }
    if (registerKey && drawHit) {
        bool vertexStructureFailed = false;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (matched[i] == nullptr || matched[i]->vertexTableWords == 0) continue;
            decodeVertexInfo(i);
            if (!vertexInfos[i] || matched[i]->vertexInfo == nullptr || !sameVertexStructure(*vertexInfos[i], *matched[i]->vertexInfo)) {
                vertexStructureFailed = true;
            } else if (!sameVertexInfo(*vertexInfos[i], *matched[i]->vertexInfo)) {
                const auto& base = stageData[i].compiled != nullptr ? *stageData[i].compiled : *matched[i]->compiled;
                patchVertexAttributes(base, *vertexInfos[i], stageData[i].vertexAttributes);
            }
        }
        if (vertexStructureFailed) {
            matched.assign(programs.size(), nullptr);
            stageData.assign(programs.size(), {});
            drawHit = false;
            {
                std::lock_guard cacheLock(drawCacheMutex);
                if (drawEntryCounters.hits != 0) --drawEntryCounters.hits;
            }
        }
    }
    const auto relocatedDecode = decode;
    if (!userPatches.empty()) {
        std::lock_guard cacheLock(drawCacheMutex);
        if (drawHit || verifyHit) {
            ++drawRelocationCounters.hits;
            ++drawRelocationTrials[drawIdentity].hits;
            if (const auto alias = drawAliases.find(drawAlias); alias != drawAliases.end()) {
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
    std::uint64_t stageDataVerified = 0;
    const auto target = graphics.hasColorTarget ? graphics.color.address : 0;
    const VulkanDevice::DrawTraceContext trace{traceToken, submission.serial, submission.queue, packetOffset, target};
    const auto* tracePtr = trace.token != 0 ? &trace : nullptr;
    tail.traceToken = traceToken;
    tail.trace = trace;
    if (trace.token != 0) {
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const auto& program = programs[i];
            AgcDriver::CaptureTrace::LogBestEffort("draw-selected token=%llu submission=%llu queue=%x offset=%zu snapshot=0x%llx code=%llx entryOffset=%zu entry=%llx stage=%u role=%u drawCacheHit=%u variantHit=%u target=%llx",
                    static_cast<unsigned long long>(trace.token), static_cast<unsigned long long>(submission.serial), submission.queue, packetOffset,
                    static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(program.snapshot.get())), static_cast<unsigned long long>(program.snapshot->codeAddress), program.codeOffset,
                    static_cast<unsigned long long>(program.snapshot->codeAddress + program.codeOffset), static_cast<unsigned>(program.binary.stage), static_cast<unsigned>(roles[i]),
                    drawHit ? 1u : 0u, matched[i] != nullptr ? 1u : 0u, static_cast<unsigned long long>(target));
        }
    }

    if (registerKey) {
        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (matched[i] != nullptr && drawHit && matched[i]->vertexTableWords != 0) continue;
            if (matched[i] != nullptr && drawHit && !verifyDrawRecipe()) {
                if (matched[i]->vertexInfo != nullptr) vertexInfos[i] = *matched[i]->vertexInfo;
                continue;
            }
            if (!dataCandidates[i].empty() && !verifyDrawDataHits()) {
                const auto& info = dataCandidates[i].front().first->vertexInfo;
                if (info != nullptr) vertexInfos[i] = *info;
                continue;
            }
            if (!vertexInfos[i]) decodeVertexInfo(i);
            if (matched[i] != nullptr && verifyDrawRecipe() && (vertexInfos[i].has_value() != (matched[i]->vertexInfo != nullptr) || (vertexInfos[i] && !sameVertexInfo(*vertexInfos[i], *matched[i]->vertexInfo)))) {
                static std::atomic<std::uint64_t> reports{0};
                if (reports.fetch_add(1) < 20) std::fprintf(stderr, "[draw-cache] verify: stage %zu (program 0x%llx) of a hit has a vertex stage info unlike its variant's\n", i, static_cast<unsigned long long>(programs[i].binary.codeAddress));
                std::lock_guard cacheLock(drawCacheMutex);
                ++drawEntryCounters.verifyDecodeMismatches;
            }
        }
        phaseTiming.Phase(DrawRowDecode);
    }

    tail.submission = &submission;
    tail.submissionQueue = submission.queue;
    tail.packetOpcode = (packet[0] >> 8u) & 0xffu;
    tail.reg207 = readRegister(queue.context, 0x207);
    if (graphics.rectList) {
        const auto nanInfControl = queue.context.find(0x208);
        constexpr std::uint32_t vteNanControls = 0xf8u;
        constexpr std::uint32_t vsNanToInf = (1u << 8u) | (1u << 10u) | (1u << 12u);
        tail.cullRectListNan = nanInfControl == queue.context.end() || (nanInfControl->second & (vteNanControls | vsNanToInf)) == 0u;
    }
    tail.dumpTarget = dumpTarget;
    tail.dumpSlot1 = dumpSlot1;
    tail.packetOffset = packetOffset;
    tail.sealBefore = submission.queue == 0 && std::exchange(pendingSealWriteOnly(), false);
    const bool handOff = pipelined && !drawParameters.indirect && !queue.splitRenderExtent && !lockedPrepare && !dumpGraphics && dumpTarget == 0 && dumpSlot1 == 0 && !tracePrograms && !verifyDrawDataHits() && deferredLabels().labels.empty() && DrawFinisher::Enabled();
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
        DrawFinisher::Get().EnqueueParallel([this, tailHolder] {
            auto& job = *tailHolder;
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

DrawVerdict Driver::finishDraw(DrawTail& tail, PerformanceTimer& timing) {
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
    bool patchedStages = tail.patchedStages;
    std::uint64_t stageDataVerified = 0;
    const Submission& submission = *tail.submission;
    std::string& rejected = tail.rejected != nullptr ? *tail.rejected : tail.ownRejected;
    static const QueueState noQueue{};
    const QueueState& queue = tail.queue != nullptr ? *tail.queue : noQueue;
    std::optional<Graphics::DirectCensusReason> census;
    if (tail.deferredLookup) {
        if (memory.empty()) {
            memory.reserve(2 * programs.size() + 32);
            AppendProgramMemory(memory, programs);
            linked.reserve(programs.size());
            for (std::size_t i = 0; i < programs.size(); ++i) {
                const auto& program = programs[i];
                linked.push_back({roles[i], program.binary, program.userDataBase, program.firstUserSgpr, program.userData});
            }
        }
        vertexInfos.resize(programs.size());
        decodeReads.resize(programs.size());
        if (shaderMemory == nullptr) shaderMemory = std::make_unique<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
        compiledStages.reserve(programs.size());
        stages.reserve(programs.size());
        programResults.assign(programs.size(), nullptr);
        stageCaptures.resize(programs.size());
        matched.resize(programs.size());
        matchedRegions.resize(programs.size());
        fresh.resize(programs.size());
        recompiled.assign(programs.size(), false);
        dataCandidates.resize(programs.size());
        reused.assign(programs.size(), false);
        stageData.resize(programs.size());
        const auto decodeVertexInfoDeferred = [&](std::size_t i) {
            const auto& program = programs[i];
            if (program.binary.stage == Stage::Fragment || roles[i] == Role::GeometryBack) return;
            vertexInfos[i] = DecodeOrderedVertexStageInfo(program.binary.header, program.binary.headerAddress, program.userData, decodeReads[i], 8u - program.firstUserSgpr);
            if (vertexInfos[i]) {
                vertexInfos[i]->paClVsOutCntl = PositionExportLayout(program.snapshot.get(), program.codeOffset, program.binary.code, tail.reg207, program.tailContinuation.get()) | graphics.layerExports | graphics.viewportExports;
                vertexInfos[i]->depthRemapMode = graphics.depthRemap.mode;
                Graphics::ApplyPointSize(graphics, *vertexInfos[i]);
            }
        };
        lookupDraw(submission, localDevice, graphics, pixel, programs, roles, vertexInfos, stageEntries, registerKey, profile, drawKey, entry, matched, matchedRegions, drawHit, verifyHit, phaseTiming, phaseMs, dataEntry, dataCandidates, stageData);
        for (std::size_t i = 0; i < matched.size(); ++i) {
            if (matched[i] != nullptr) stageCaptures[i].registeredViews = matched[i]->registeredViews;
            if (matched[i] == nullptr || (matched[i]->shaderDataPatches.empty() && matched[i]->descriptorPatches.empty())) continue;
            applyShaderDataPatches(*matched[i]);
            if (stageData[i].compiled != nullptr) stageData[i].compiled = patchDataWords(*matched[i], stageData[i].words);
        }
        if (drawHit) {
            bool vertexStructureFailed = false;
            for (std::size_t i = 0; i < programs.size(); ++i) {
                if (matched[i] == nullptr || matched[i]->vertexTableWords == 0) continue;
                decodeVertexInfoDeferred(i);
                if (!vertexInfos[i] || matched[i]->vertexInfo == nullptr || !sameVertexStructure(*vertexInfos[i], *matched[i]->vertexInfo)) {
                    vertexStructureFailed = true;
                } else if (!sameVertexInfo(*vertexInfos[i], *matched[i]->vertexInfo)) {
                    const auto& base = stageData[i].compiled != nullptr ? *stageData[i].compiled : *matched[i]->compiled;
                    patchVertexAttributes(base, *vertexInfos[i], stageData[i].vertexAttributes);
                }
            }
            if (vertexStructureFailed) {
                matched.assign(programs.size(), nullptr);
                stageData.assign(programs.size(), {});
                drawHit = false;
                {
                    std::lock_guard cacheLock(drawCacheMutex);
                    if (drawEntryCounters.hits != 0) --drawEntryCounters.hits;
                }
            }
        }
        if (!tail.userPatches.empty()) {
            std::lock_guard cacheLock(drawCacheMutex);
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
        if (!tail.userPatches.empty() && !drawHit) {
            auto current = std::make_shared<DrawDecode>(*decode);
            for (const auto& patch : tail.userPatches) current->programs[patch.program].userData[patch.index] = patch.value;
            decode = std::move(current);
        }
        tail.patchedStages = std::any_of(stageData.begin(), stageData.end(), [](const StageDataHit& hit) { return hit.compiled != nullptr; });
        patchedStages = tail.patchedStages;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (matched[i] != nullptr && drawHit && matched[i]->vertexTableWords != 0) continue;
            if (matched[i] != nullptr && drawHit) {
                if (matched[i]->vertexInfo != nullptr) vertexInfos[i] = *matched[i]->vertexInfo;
                continue;
            }
            if (!dataCandidates[i].empty()) {
                const auto& info = dataCandidates[i].front().first->vertexInfo;
                if (info != nullptr) vertexInfos[i] = *info;
                continue;
            }
            if (!vertexInfos[i]) decodeVertexInfoDeferred(i);
        }
        phaseTiming.Phase(DrawRowDecode);
    }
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
        const char* what = joinedRuns(runs) != joinedRuns(kept.runs) ? "runs" : words != kept.words ? "words" : vertexInfos[i].has_value() != (kept.vertexInfo != nullptr) || (vertexInfos[i] && !sameVertexInfo(*vertexInfos[i], *kept.vertexInfo)) ? "vertex stage info" : compiled.variantId != kept.compiled->variantId ? "variant" : compiled.pushConstants != kept.compiled->pushConstants ? "push constants" : nullptr;
        ++dataVerified;
        if (what == nullptr) return;
        char message[640];
        std::snprintf(message, sizeof(message), "APS5_VERIFY_DRAW_DATA_HITS: stage %zu (program 0x%llx) of a data-only hit differs from its full build in its %s (%zu runs / %zu words kept, %zu / %zu fresh; variant 0x%llx / 0x%llx; key 0x%llx, shape 0x%llx; kept%s; fresh%s)", i, static_cast<unsigned long long>(programs[i].binary.codeAddress), what, kept.runs.size(), kept.words.size(), runs.size(), words.size(), static_cast<unsigned long long>(kept.compiled->variantId), static_cast<unsigned long long>(compiled.variantId), static_cast<unsigned long long>(drawKey), static_cast<unsigned long long>(shapeKey), listRuns(joinedRuns(kept.runs)).c_str(), listRuns(joinedRuns(runs)).c_str());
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
    bool forcedBarycentrics = false;
    std::vector<std::size_t> resultIndex(programs.size(), 0);
    const bool fixedSlots = localDevice->GraphicsPipelineLibraries();
    const bool hasFragment = std::ranges::any_of(programs, [](const DrawProgram& program) { return program.binary.stage == ShaderRecompiler::ShaderStage::Fragment; });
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
            auto candidate = std::find_if(dataCandidates[i].begin(), dataCandidates[i].end(), [&](const auto& kept) { return kept.first->pushOffset == pushCursorBytes && kept.first->compiled->pushConstants.size() <= pushBudget; });
            if (candidate != dataCandidates[i].end() && !verifyDrawDataHits() && candidate->first->vertexTableWords != 0) {
                decodeVertexInfo(i);
                if (!vertexInfos[i] || candidate->first->vertexInfo == nullptr || !sameVertexStructure(*vertexInfos[i], *candidate->first->vertexInfo)) {
                    candidate = dataCandidates[i].end();
                } else if (!sameVertexInfo(*vertexInfos[i], *candidate->first->vertexInfo)) {
                    patchVertexAttributes(*candidate->first->compiled, *vertexInfos[i], stageData[i].vertexAttributes);
                }
            }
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
                compiledStages.push_back(materializeDrawStage(i, pushCursorBytes, queue, submission, packetOffset, trace.token, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics));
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
            if (EmptyIndirectSkip()) CpuIndirectPrograms()[programs.front().binary.codeAddress] = indirectCpu.has_value() && *indirectCpu != Graphics::IndirectDrawPath::QuadList;
        } else if (i == 0) {
            fold(result, drawParameters);
        }
        try {
            require(result.pushConstants.size() <= pushBudget, "stage push constants exceed the pipeline push constant block");
            stages.push_back({program.binary.stage, &result, result.pushConstants.empty() ? 0u : pushCursorBytes, stageCaptures[i].registeredViews.get(), stageData[i].vertexAttributes.empty() ? nullptr : &stageData[i].vertexAttributes});
            pushCursorBytes += static_cast<std::uint32_t>(result.pushConstants.size());
        } catch (...) {
            TraceMaterializationFailure(trace.token, submission, packetOffset, "push-constant-validation", completedSubdraws, std::current_exception());
            throw;
        }
    }
    if (PerformanceTrace::Recording()) census = Graphics::ClassifyDirectDraw(graphics, drawParameters, stages, localDevice->PrimitiveListRestart());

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
    cacheDrawStages(stageEntries, drawHit, drawParameters, indirectCpu, programs, stageCaptures, vertexInfos, decodeReads, verifyHit, matched, stageData, fresh, drawKey, registerKey, decode, phaseTiming, reused, entry, shapeKey, shapeNeedsEntry, tail.relocationPending);
    if (tail.relocationPending.key != 0) {
        std::lock_guard cacheLock(drawCacheMutex);
        learnRelocation(tail.relocationPending);
        if (drawRelocationPending.key == tail.relocationPending.key) drawRelocationPending = {};
    }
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
        static std::mutex captureMutex;
        static auto& captureShaders = *new std::map<std::pair<std::uint32_t, std::uint32_t>, ShaderRecompiler::RecompileResult>;
        const auto& geometry = *graphics.stages.tessellationGeometry;
        results.reserve(programs.size() + 2u);
        {
            std::lock_guard captureLock(captureMutex);
            auto found = captureShaders.find({geometry.esgsItemSize, geometry.primitivesPerGroup});
            if (found == captureShaders.end()) found = captureShaders.emplace(std::pair{geometry.esgsItemSize, geometry.primitivesPerGroup}, ShaderRecompiler::BuildTessellationCaptureGeometryShader(geometry, localDevice->Target(), localDevice->GeometryLimits())).first;
            results.push_back(found->second);
        }
        const auto evaluation = std::ranges::find_if(stages, [](const Graphics::CompiledShader& stage) { return stage.stage == Stage::TessellationEvaluation; });
        require(evaluation != stages.end(), "tessellation followed by a geometry stage has no domain program");
        stages.insert(std::next(evaluation), Graphics::CompiledShader{Stage::Geometry, &results.back(), 0});
    }
    const bool lastVertexPatches = programs.size() == 2u && programResults[0] != nullptr && programResults[1] != nullptr && Graphics::LastVertexPatches(graphics, stages, localDevice->ProvokingVertexLast(), localDevice->Target().tessellation.has_value(), localDevice->PrimitiveListRestart(), drawParameters.indexed);
    if (lastVertexPatches && !programResults[1]->barycentricEmulation.active) {
        forcedBarycentrics = true;
        const auto pushBytes = programResults[1]->pushConstants.size();
        pixel = Graphics::DefaultUnexportedInputs(decode->pixel, programResults[0]->parameterExports);
        compiledStages.push_back(materializeDrawStage(1, pushOffsets[1], queue, submission, packetOffset, traceToken, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, true));
        if (!rejected.empty()) return DrawVerdict::Rejected;
        programResults[1] = compiledStages.back().get();
        stages[1].program = programResults[1];
        stages[1].registeredImageViews = stageCaptures[1].registeredViews.get();
        require(programResults[1]->barycentricEmulation.active && programResults[1]->pushConstants.size() == pushBytes, "emulating barycentrics for a last provoking vertex changed the pixel shader's push constants or left it without emulated barycentrics");
    }
    if (!programs.empty() && programResults.back() != nullptr && programResults.back()->barycentricEmulation.active && graphics.stages.path == Graphics::ShaderPath::Geometry) {
        require(localDevice->Target().mesh.has_value(), "a pixel shader on the mesh path reads barycentrics, and this device has neither VK_KHR_fragment_shader_barycentric nor mesh shaders (VK_EXT_mesh_shader), so they cannot be provided or emulated");
        require(!graphics.rectList && graphics.stages.mesh && programs.size() == 2 && programResults[0] != nullptr && programResults[1] != nullptr && stages.size() == 2, "a pixel shader that reads barycentrics needs exactly one mesh program before it to emulate them");
        meshBarycentrics = ShaderRecompiler::MeshBarycentricLayoutOf(*programResults[1]);
        if (programResults[0]->meshBarycentrics != meshBarycentrics) {
            const auto pushBytes = programResults[0]->pushConstants.size();
            const auto exports = programResults[0]->parameterExports;
            compiledStages.push_back(materializeDrawStage(0, pushOffsets[0], queue, submission, packetOffset, traceToken, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics));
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
        if (Graphics::BarycentricGeometryRoute(*programResults[0], lastVertexPatches, geometryLimits.has_value(), localDevice->Target().tessellation.has_value())) {
            results.push_back(ShaderRecompiler::BuildBarycentricGeometryShader(*programResults[0], *programResults[1], localDevice->Target(), geometryLimits));
            stages.insert(stages.begin() + 1, Graphics::CompiledShader{Stage::Geometry, &results.back(), 0});
        } else {
            require(!ShaderRecompiler::FindVertexLayerOutput(programResults[0]->spirv.Words()) || (graphics.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && (!graphics.primitiveRestart || !localDevice->PrimitiveListRestart())) || (graphics.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && (!graphics.primitiveRestart || !drawParameters.indexed)), "a vertex gl_Layer with emulated barycentrics goes through tessellation patches, which need a triangle list, with primitive restart only on a device without VK_EXT_primitive_topology_list_restart, or a triangle strip, with primitive restart only in a non-indexed draw; the geometry stage cannot forward it, as Vulkan does not fix its input vertex order relative to the provoking vertex");
            require((graphics.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && (!graphics.primitiveRestart || !localDevice->PrimitiveListRestart())) || (graphics.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && (!graphics.primitiveRestart || !drawParameters.indexed)), "a pixel shader that reads barycentrics without VK_KHR_fragment_shader_barycentric or geometry shaders needs a triangle list, with primitive restart only on a device without VK_EXT_primitive_topology_list_restart, or a triangle strip, with primitive restart only in a non-indexed draw");
            auto patches = ShaderRecompiler::BuildBarycentricTessellationShaders(*programResults[0], *programResults[1], localDevice->Target(), localDevice->MaxFragmentInputComponents(), graphics.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT ? 2u : 0u);
            const auto first = results.size();
            results.push_back(std::move(patches.control));
            results.push_back(std::move(patches.evaluation));
            stages.insert(stages.begin() + 1, {{Stage::TessellationControl, &results[first], 0}, {Stage::TessellationEvaluation, &results[first + 1], 0}});
            if (drawParameters.indirect && !indirectCpu && graphics.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) {
                indirectCpu = Graphics::IndirectDrawPath::StripPatches;
                if (EmptyIndirectSkip()) CpuIndirectPrograms()[programs.front().binary.codeAddress] = true;
            }
        }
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
        results.reserve(programs.size() + 2u);
        for (std::size_t i = 0; i < programs.size(); ++i) {
            if (programResults[i] == nullptr) continue;
            resultIndex[i] = results.size();
            results.push_back(ShaderRecompiler::RecompileResult(*programResults[i]));
            for (auto& stage : stages) {
                if (stage.program == programResults[i]) stage.program = &results[resultIndex[i]];
            }
            programResults[i] = &results[resultIndex[i]];
        }
        recordQueuedLabelsBeforeRead(submission.queue);
        const auto readStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        FinishLeaseWritesBeforeRead();
        auto records = ReadIndirectRecords(*localDevice, indirect);
        if (profile) Graphics::CountIndirectDraw(*indirectCpu, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count());
        const auto baseVertexWords = UserDataWords(programs, roles, indirect.baseVertexLocation);
        const auto startInstanceWords = UserDataWords(programs, roles, indirect.startInstanceLocation);
        const auto drawIndexWords = indirect.drawIndexEnabled ? UserDataWords(programs, roles, indirect.drawIndexLocation) : std::vector<std::pair<std::size_t, std::size_t>>{};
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
                    DrawFinisher::WaitTurn();
            drainBeforeInline();
                    lockForDraw();
                    runCaptureCheckHook();
                    if (tail.queue != nullptr && capturedMemoryChanged(memory, snapshots)) {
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
        const bool pushWord = drawCachePushWord();
        const bool verifyPushWord = pushWord && verifyDrawPushWord();
        std::uint64_t wordsForwarded = 0, stagesRecompiled = 0, wordsRefused = 0, wordsVerified = 0;
        struct RecordWord {
            std::size_t program;
            std::size_t index;
            std::uint32_t value;
        };
        std::vector<RecordWord> recordWords;
        const auto countRecordWords = [&] {
            if (wordsForwarded == 0 && stagesRecompiled == 0 && wordsRefused == 0 && wordsVerified == 0) return;
            std::lock_guard cacheLock(drawCacheMutex);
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
        bool recordedOne = false;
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
            for (const auto programIndex : patched) {
                auto& result = results[resultIndex[programIndex]];
                const auto pushBytes = result.pushConstants.size();
                const auto previousInfo = vertexInfos[programIndex];
                decodeVertexInfo(programIndex);
                if (pushWord && forwardRecordWords(programIndex, result, previousInfo)) {
                    wordsForwarded += static_cast<std::uint64_t>(std::count_if(recordWords.begin(), recordWords.end(), [&](const RecordWord& word) { return word.program == programIndex; }));
                    if (!verifyPushWord) continue;
                    const auto fresh = materializeDrawStage(programIndex, pushOffsets[programIndex], queue, submission, packetOffset, trace.token, programs, graphics, pixel, vertexInfos, memory, linked, drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, forcedBarycentrics);
                    for (auto& stage : stages) if (stage.program == &result) stage.registeredImageViews = stageCaptures[programIndex].registeredViews.get();
                    if (!rejected.empty()) return DrawVerdict::Rejected;
                    verifyForwardedWords(programIndex, result, *fresh);
                    continue;
                }
                if (pushWord) wordsRefused += static_cast<std::uint64_t>(std::count_if(recordWords.begin(), recordWords.end(), [&](const RecordWord& word) { return word.program == programIndex; }));
                result = *materializeDrawStage(programIndex, pushOffsets[programIndex], queue, submission, packetOffset, trace.token, programs, graphics, pixel, vertexInfos, memory, linked, programs[programIndex].binary.stage == Stage::TessellationControl || programs[programIndex].binary.stage == Stage::TessellationEvaluation ? direct : drawParameters, localDevice, *shaderMemory, stageCaptures, recompiled, drawHit, matched, matchedRegions, profile, dumpTarget, dumpSlot1, captures, phaseTiming, phaseMs, rejected, meshBarycentrics, forcedBarycentrics);
                for (auto& stage : stages) if (stage.program == &result) stage.registeredImageViews = stageCaptures[programIndex].registeredViews.get();
                if (!rejected.empty()) return DrawVerdict::Rejected;
                require(result.pushConstants.size() == pushBytes, "patched program changed its push constant layout");
                ++stagesRecompiled;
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
                if (tail.queue != nullptr && capturedMemoryChanged(memory)) {
                    const RecaptureScope recapture;
                    return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
                }
                phaseTiming.Phase(DrawRowVectors);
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
                DrawFinisher::DeferCommit([held = std::move(held), writes = std::move(writes), reads = std::move(reads)]() mutable {
                    DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::IndirectDraw, [held] { (*held)(); }, std::move(writes), 0, {}, std::move(reads));
                });
                phaseTiming.Phase(DrawRowLockWait);
                countRecordWords();
                timing.Mark("draw_enqueued");
                return drawn();
            }
            DrawFinisher::WaitTurn();
            drainBeforeInline();
            lockForDraw();
            if (!recordedOne) {
                runCaptureCheckHook();
                if (tail.queue != nullptr && capturedMemoryChanged(memory, snapshots)) {
                    gpuLock.unlock();
                    const RecaptureScope recapture;
                    return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
                }
            }
            recordedOne = true;
            noteDrawWriters(stages, submission.queue);
            phaseTiming.Phase(DrawRowVectors);
            localDevice->Draw(graphics, direct, stages, snapshots, nullptr, tracePtr, 0, nullptr, borderColorTable);
            phaseTiming.Phase(DrawRowGraphics);
        }
        countRecordWords();
        timing.Mark("draw_and_resource_release");
        return drawn();
    }

    std::vector<std::shared_ptr<DispatchVariant>> recipeStages;
    if (registerKey && !drawParameters.indirect && !graphics.stages.tessellationGeometry && Graphics::DrawRecipes()) {
        recipeStages.reserve(programs.size());
        for (std::size_t i = 0; i < programs.size(); ++i) recipeStages.push_back(drawHit ? (matched[i] != nullptr && matched[i]->donor != nullptr ? matched[i]->donor : matched[i]) : fresh[i]);
        if (std::all_of(recipeStages.begin(), recipeStages.end(), [](const std::shared_ptr<DispatchVariant>& variant) { return variant == nullptr; })) recipeStages.clear();
    }
    const auto recipeDonor = drawHit && entry != nullptr ? entry->donor : nullptr;
    std::shared_ptr<const DrawRecipe> recipe;
    std::shared_ptr<DrawEntry> shapeRecipeOwner;
    std::uint64_t shapeRecipeHash = 0;
    const auto buildShapeRecipeKey = [](const Pm4::DrawParameters& params, std::span<const Graphics::CompiledShader> compiledStages, ShapeRecipeEntry& out) -> std::uint64_t {
        out.variantIds.clear();
        out.descriptorWords.clear();
        std::uint64_t h = 0xcbf29ce484222325ull;
        const auto mix = [&](std::uint64_t v) {
            h ^= v;
            h *= 0x100000001b3ull;
        };
        const auto pushWord = [&](std::uint32_t w) {
            out.descriptorWords.push_back(w);
            mix(w);
        };
        pushWord(params.indexSize);
        pushWord(params.indexed ? 1u : 0u);
        for (const auto& s : compiledStages) {
            if (s.program == nullptr) {
                out.variantIds.push_back(0);
                mix(0);
                continue;
            }
            const auto vid = s.program->PipelineVariantId();
            out.variantIds.push_back(vid);
            mix(vid);
            const auto* attrs = s.vertexAttributes != nullptr ? s.vertexAttributes : &s.program->vertexAttributes;
            pushWord(static_cast<std::uint32_t>(attrs->size()));
            for (const auto& a : *attrs) {
                pushWord(a.location | (a.components << 8u) | (a.fetchIndex << 16u) | (a.formatComponents << 24u));
                pushWord(static_cast<std::uint32_t>(Graphics::DecodeVertexFormat(a).format));
                pushWord((Graphics::ZeroVertexChangesLayout(a) ? 1u : 0u) | (Graphics::NullVertexDescriptor(a) ? 2u : 0u));
                pushWord(a.resource.fields[1] & 0xffff0000u);
                pushWord(a.resource.fields[3]);
            }
            for (const auto& b : s.program->bindings) {
                pushWord(static_cast<std::uint32_t>(b.role) | (static_cast<std::uint32_t>(b.kind) << 8u) | (b.binding << 16u));
                pushWord(b.count);
                if (b.role == ShaderRecompiler::DescriptorRole::GuestBuffers && b.guestDescriptor.size() == static_cast<std::size_t>(b.count) * 4u) {
                    for (std::uint32_t e = 0; e < b.count; ++e) {
                        const auto off = static_cast<std::size_t>(e) * 4u;
                        const bool readOnly = e < b.bufferWritten.size() && !b.bufferWritten[e] && (e >= b.bufferAtomic.size() || !b.bufferAtomic[e]);
                        if (readOnly) {
                            pushWord(b.guestDescriptor[off + 1u] & 0xffff0000u);
                            pushWord(b.guestDescriptor[off + 2u] != 0 ? 1u : 0u);
                            pushWord(b.guestDescriptor[off + 3u]);
                        } else {
                            pushWord(b.guestDescriptor[off]);
                            pushWord(b.guestDescriptor[off + 1u]);
                            pushWord(b.guestDescriptor[off + 2u]);
                            pushWord(b.guestDescriptor[off + 3u]);
                        }
                    }
                } else if (b.role == ShaderRecompiler::DescriptorRole::ShaderData || b.role == ShaderRecompiler::DescriptorRole::FlattenedSrt) {
                    pushWord(static_cast<std::uint32_t>(b.guestDescriptor.size()));
                } else {
                    for (const auto w : b.guestDescriptor) pushWord(w);
                }
            }
        }
        return h;
    };
    const auto sameShapeRecipeKey = [](const ShapeRecipeEntry& a, const ShapeRecipeEntry& b) {
        return a.variantIds == b.variantIds && a.descriptorWords == b.descriptorWords;
    };
    if (drawHit && !recipeStages.empty()) {
        recipe = findDrawRecipe(drawKey, recipeStages, recipeDonor);
        if (recipe == nullptr) VulkanDevice::NoteDrawRecipeMiss(VulkanDevice::DrawRecipePrecheck::NoRecipe);
    }
    if (recipe == nullptr && dataEntry != nullptr && registerKey && !drawParameters.indirect && !graphics.stages.tessellationGeometry && Graphics::DrawRecipes()) {
        shapeRecipeOwner = dataEntry;
        thread_local ShapeRecipeEntry scratchKey;
        shapeRecipeHash = buildShapeRecipeKey(drawParameters, stages, scratchKey);
        std::lock_guard recipeLock(dataEntry->shapeRecipesMutex);
        if (const auto it = dataEntry->shapeRecipes.find(shapeRecipeHash); it != dataEntry->shapeRecipes.end() && sameShapeRecipeKey(it->second, scratchKey)) {
            recipe = it->second.recipe;
        }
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
        if (capturedMemoryChanged(memory)) {
            const RecaptureScope recapture;
            if (tail.queue != nullptr) return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
            restartFinishedDraw(tail);
            return finishDraw(tail, timing);
        }
        phaseTiming.Phase(DrawRowVectors);
        auto writes = drawWriteRanges(graphics, stages);
        const auto commitQueue = submission.queue;
        const auto commitPacket = tail.packetOpcode;
        const auto epoch = DrawFinisher::OnFinisherThread() ? tail.epoch : DrawPipeline::EpochToken().load(std::memory_order_relaxed);
        auto reads = QueuedDrawReadRanges(drawParameters, stages);
        std::vector<Graphics::PreuploadedDrawInput> preuploaded;
        if (DrawFinisher::OnFinisherThread()) {
            DrawPipeline::FollowEpoch(epoch);
#ifndef _WIN32
            const auto collectEpoch = GuestMemory::CollectEpoch();
            struct WarmedRange {
                std::uint64_t epoch = 0;
                std::uint64_t address = 0;
                std::size_t bytes = 0;
            };
            constexpr std::size_t WarmSlots = 4096;
            thread_local std::vector<WarmedRange> warmed(WarmSlots);
            const auto warmRange = [&](std::uint64_t address, std::size_t bytes) {
                if (address == 0 || bytes == 0 || bytes > (std::size_t{256} << 10u)) return;
                if (collectEpoch != 0) {
                    const auto slot = static_cast<std::size_t>(((address >> 6u) ^ (bytes * 0x9e3779b97f4a7c15ull)) & (WarmSlots - 1u));
                    auto& entry = warmed[slot];
                    if (entry.epoch == collectEpoch && entry.address == address && entry.bytes == bytes) return;
                    entry = {collectEpoch, address, bytes};
                }
                static_cast<void>(GuestMemory::CollectWrites(address, bytes));
            };
            for (const auto& [begin, end] : reads) {
                if (end > begin) warmRange(begin, static_cast<std::size_t>(end - begin));
            }
#endif
            if (localDevice != nullptr && !drawParameters.indirect) localDevice->PreuploadDynamicDrawInputs(drawParameters, stages, preuploaded);
        }
        auto prepared = recipe == nullptr && DrawFinisher::OnFinisherThread() ? localDevice->PrepareDraw(decode->state, drawParameters, stages, !Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoFinisherPrepare)) : Graphics::PreparedDrawPtr{};
        std::vector<std::uint32_t> contentKey;
        if (prepared != nullptr) {
            if (const auto* preparedKey = Graphics::PreparedDrawContentKeyForTest(*prepared); preparedKey != nullptr) contentKey = *preparedKey;
        }
        if (recipe == nullptr && !contentKey.empty() && tail.shapeKey != 0 && !drawParameters.indirect && !graphics.stages.tessellationGeometry && Graphics::DrawRecipes() && localDevice != nullptr) {
            const auto vHash = ContentRecipeCache::VertexHash(drawParameters, stages);
            recipe = contentRecipeCache().Find(localDevice->Serial(), tail.shapeKey, vHash, contentKey);
        }
        const bool sealBefore = tail.sealBefore;
        using WritableProgramsType = std::decay_t<decltype(writablePrograms)>;
        using ResultsType = std::decay_t<decltype(results)>;
        using MemoryType = std::decay_t<decltype(memory)>;
        using LinkedType = std::decay_t<decltype(linked)>;
        using StageCapturesType = std::decay_t<decltype(stageCaptures)>;
        using MatchedType = std::decay_t<decltype(matched)>;
        using MatchedRegionsType = std::decay_t<decltype(matchedRegions)>;
        using FreshType = std::decay_t<decltype(fresh)>;
        using DecodeReadsType = std::decay_t<decltype(decodeReads)>;
        using ShaderMemoryType = std::decay_t<decltype(shaderMemory)>;
        using EntryType = std::decay_t<decltype(entry)>;
        using DataEntryType = std::decay_t<decltype(dataEntry)>;
        using CompiledStagesType = std::decay_t<decltype(compiledStages)>;
        using StageDataType = std::decay_t<decltype(stageData)>;
        struct QueuedDraw {
            Driver* driver;
            Graphics::PreparedDrawPtr prepared;
            std::vector<std::uint32_t> contentKey;
            std::vector<Graphics::PreuploadedDrawInput> preuploaded;
            std::shared_ptr<VulkanDevice> localDevice;
            std::shared_ptr<const DrawDecode> decode;
            Pm4::DrawParameters drawParameters;
            std::vector<Graphics::CompiledShader> stages;
            std::vector<Graphics::GuestMemorySnapshot> snapshots;
            std::shared_ptr<const DrawRecipe> recipe;
            std::vector<std::shared_ptr<DispatchVariant>> recipeStages;
            std::uint64_t drawKey;
            std::shared_ptr<DrawEntry> recipeDonor;
            std::shared_ptr<DrawEntry> shapeRecipeOwner;
            std::uint64_t shapeRecipeHash;
            std::uint64_t shape;
            std::uint32_t commitQueue;
            std::uint32_t commitPacket;
            std::uint64_t epoch;
            std::optional<std::uint64_t> borderColorTable;
            bool sealBefore;
            VulkanDevice::DrawTraceContext trace;
            WritableProgramsType writablePrograms;
            ResultsType results;
            MemoryType memory;
            LinkedType linked;
            StageCapturesType stageCaptures;
            MatchedType matched;
            MatchedRegionsType matchedRegions;
            FreshType fresh;
            DecodeReadsType decodeReads;
            ShaderMemoryType shaderMemory;
            EntryType entry;
            DataEntryType dataEntry;
            CompiledStagesType compiledStages;
            StageDataType stageData;
        };
        auto held = std::make_shared<QueuedDraw>(QueuedDraw{this, std::move(prepared), std::move(contentKey), std::move(preuploaded), std::move(localDevice), std::move(decode), drawParameters, std::move(stages), std::move(snapshots), std::move(recipe), std::move(recipeStages), drawKey, std::move(recipeDonor), std::move(shapeRecipeOwner), shapeRecipeHash, tail.shapeKey, commitQueue, commitPacket, epoch, borderColorTable, sealBefore, trace, std::move(writablePrograms), std::move(results), std::move(memory), linked, std::move(stageCaptures), std::move(matched), std::move(matchedRegions), std::move(fresh), std::move(decodeReads), std::move(shaderMemory), std::move(entry), std::move(dataEntry), std::move(compiledStages), std::move(stageData)});
        DrawPipeline::WavefrontPrepareFn wavefrontPrepare;
        if (held->recipe != nullptr && !held->drawParameters.indirect && held->trace.token == 0) {
            wavefrontPrepare = [held](Graphics::WavefrontDrawSpec& out) -> bool {
                DrawPipeline::FollowEpoch(held->epoch);
                GuestMemory::SetCurrentPacket(held->commitPacket, held->commitQueue);
                if (held->sealBefore || !deferredLabels().labels.empty()) return false;
                if (auto current = held->driver->device.Load(); current != nullptr && current != held->localDevice) held->localDevice = std::move(current);
                if (held->localDevice == nullptr) return false;
                held->driver->noteDrawWriters(held->stages, held->commitQueue);
                return held->localDevice->PrepareWavefrontDraw(held->decode->state, held->drawParameters, held->stages, held->recipe, held->preuploaded.empty() ? nullptr : &held->preuploaded, out);
            };
        }
        auto deferredWrites = std::make_shared<std::vector<DrawPipeline::Range>>(std::move(writes));
        auto deferredReads = std::make_shared<std::vector<DrawPipeline::Range>>(std::move(reads));
        auto deferredWavefront = std::make_shared<DrawPipeline::WavefrontPrepareFn>(std::move(wavefrontPrepare));
        DrawFinisher::DeferCommit([held, deferredWrites, deferredReads, deferredWavefront] {
            DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Draw, [held] {
                DrawPipeline::FollowEpoch(held->epoch);
                GuestMemory::SetCurrentPacket(held->commitPacket, held->commitQueue);
                const Graphics::PreuploadedDrawInputScope preuploadedScope(held->preuploaded.empty() ? nullptr : &held->preuploaded);
                held->driver->commitDraw(held->localDevice, held->commitQueue, held->decode->state, held->drawParameters, held->stages, held->snapshots, held->recipe, held->recipeStages, held->drawKey, held->recipeDonor, held->trace, held->shape, held->prepared.get(), held->borderColorTable, held->shapeRecipeOwner, held->shapeRecipeHash, held->sealBefore, held->contentKey.empty() ? nullptr : &held->contentKey);
            }, std::move(*deferredWrites), 0, {}, std::move(*deferredReads), true, std::move(*deferredWavefront));
        });
        phaseTiming.Phase(DrawRowLockWait);
        timing.Mark("draw_enqueued");
        return drawn();
    }
    DrawFinisher::WaitTurn();
    if (drawParameters.indirect) drainBeforeInline();
    auto pipeline = recipe != nullptr ? recipe->pipeline.lock() : nullptr;
    if (pipeline == nullptr && !gpuLock.owns_lock()) pipeline = localDevice->PrebuildDrawPipeline(graphics, stages);
    lockForDraw();
    runCaptureCheckHook();
    if (tail.queue != nullptr && capturedMemoryChanged(memory, snapshots)) {
        gpuLock.unlock();
        const RecaptureScope recapture;
        return draw(*tail.queue, tail.packet, submission, tail.packetOffset, rejected, *tail.split);
    }
    noteDrawWriters(stages, submission.queue);
    if (tail.sealBefore && localDevice != nullptr) localDevice->SealPassWriteOnly();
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
    localDevice->Draw(graphics, drawParameters, stages, snapshots, (recipeStages.empty() && shapeRecipeOwner == nullptr) ? nullptr : &built, tracePtr, tail.shapeKey, nullptr, borderColorTable);
    phaseTiming.Phase(DrawRowGraphics);
    if (built != nullptr) {
        if (!recipeStages.empty()) attachDrawRecipe(drawKey, recipeStages, std::move(built), recipeDonor);
        else if (shapeRecipeOwner != nullptr) {
            ShapeRecipeEntry slot;
            const auto h = buildShapeRecipeKey(drawParameters, stages, slot);
            slot.recipe = std::move(built);
            std::lock_guard recipeLock(shapeRecipeOwner->shapeRecipesMutex);
            if (shapeRecipeOwner->shapeRecipes.size() >= 2048u && !shapeRecipeOwner->shapeRecipes.contains(h)) shapeRecipeOwner->shapeRecipes.erase(shapeRecipeOwner->shapeRecipes.begin());
            shapeRecipeOwner->shapeRecipes[h] = std::move(slot);
        }
    }
    timing.Mark("draw_and_resource_release");
    return drawn();
}

void Driver::restartFinishedDraw(DrawTail& tail) {
    using Stage = ShaderRecompiler::ShaderStage;
    using Role = ShaderRecompiler::ProgramRole;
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
    const auto& graphics = tail.decode->state;
    const auto& roles = tail.decode->roles;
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
        const auto& program = programs[i];
        if (program.binary.stage == Stage::Fragment || roles[i] == Role::GeometryBack) continue;
        tail.vertexInfos[i] = DecodeOrderedVertexStageInfo(program.binary.header, program.binary.headerAddress, program.userData, tail.decodeReads[i], 8u - program.firstUserSgpr);
        if (!tail.vertexInfos[i]) continue;
        tail.vertexInfos[i]->paClVsOutCntl = PositionExportLayout(program.snapshot.get(), program.codeOffset, program.binary.code, tail.reg207, program.tailContinuation.get()) | graphics.layerExports | graphics.viewportExports;
        tail.vertexInfos[i]->depthRemapMode = graphics.depthRemap.mode;
        Graphics::ApplyPointSize(graphics, *tail.vertexInfos[i]);
    }
    tail.shaderMemory = std::make_unique<ShaderMemory>(tail.memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
}

void Driver::commitDraw(std::shared_ptr<VulkanDevice> localDevice, std::uint32_t queue, const Graphics::State& graphics, const Pm4::DrawParameters& drawParameters, std::span<const Graphics::CompiledShader> stages, std::span<const Graphics::GuestMemorySnapshot> snapshots, const std::shared_ptr<const DrawRecipe>& recipe, const std::vector<std::shared_ptr<DispatchVariant>>& recipeStages, std::uint64_t drawKey, const std::shared_ptr<DrawEntry>& recipeDonor, VulkanDevice::DrawTraceContext trace, std::uint64_t shape, const Graphics::PreparedDraw* prepared, std::optional<std::uint64_t> borderColorTable, const std::shared_ptr<DrawEntry>& shapeRecipeOwner, std::uint64_t shapeRecipeHash, bool sealBefore, const std::vector<std::uint32_t>* contentKey) {
    const auto* tracePtr = trace.token != 0 ? &trace : nullptr;
    const bool earlyTestsModule = localDevice != nullptr && graphics.pixelEarlyZ && Graphics::PartialSampleMask(graphics) && Graphics::DepthStencilTests(graphics) && Graphics::SampleMaskAfterEarlyTests(localDevice->graphicsContext(), graphics, stages);
    if (recipe == nullptr && localDevice != nullptr && !earlyTestsModule) localDevice->PrebuildGraphicsLibrariesOnFirstVisit(graphics.stages, stages);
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
    if (sealBefore && localDevice != nullptr) localDevice->SealPassWriteOnly();
    noteDrawWriters(stages, queue);
    if (recipe != nullptr) {
        if (localDevice->DrawFromRecipe(graphics, drawParameters, stages, snapshots, recipe, tracePtr) == RecipeOutcome::Recorded) return;
        VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Restart, VulkanDevice::RecipeKind::Draw);
    }
    std::shared_ptr<const DrawRecipe> built;
    const bool wantContentRecipe = shape != 0 && contentKey != nullptr && !contentKey->empty() && !drawParameters.indirect && !graphics.stages.tessellationGeometry && Graphics::DrawRecipes() && localDevice != nullptr;
    localDevice->Draw(graphics, drawParameters, stages, snapshots, (recipeStages.empty() && shapeRecipeOwner == nullptr && !wantContentRecipe) ? nullptr : &built, tracePtr, shape, prepared, borderColorTable);
    if (built != nullptr) {
        if (wantContentRecipe) {
            contentRecipeCache().Store(localDevice->Serial(), shape, ContentRecipeCache::VertexHash(drawParameters, stages), *contentKey, built);
        }
        if (!recipeStages.empty()) attachDrawRecipe(drawKey, recipeStages, built, recipeDonor);
        if (shapeRecipeOwner != nullptr) {
            ShapeRecipeEntry slot;
            slot.descriptorWords.push_back(drawParameters.indexSize);
            slot.descriptorWords.push_back(drawParameters.indexed ? 1u : 0u);
            for (const auto& s : stages) {
                if (s.program == nullptr) {
                    slot.variantIds.push_back(0);
                    continue;
                }
                slot.variantIds.push_back(s.program->PipelineVariantId());
                const auto* attrs = s.vertexAttributes != nullptr ? s.vertexAttributes : &s.program->vertexAttributes;
                slot.descriptorWords.push_back(static_cast<std::uint32_t>(attrs->size()));
                for (const auto& a : *attrs) {
                    slot.descriptorWords.push_back(a.location | (a.components << 8u) | (a.fetchIndex << 16u) | (a.formatComponents << 24u));
                    slot.descriptorWords.push_back(static_cast<std::uint32_t>(Graphics::DecodeVertexFormat(a).format));
                    slot.descriptorWords.push_back((Graphics::ZeroVertexChangesLayout(a) ? 1u : 0u) | (Graphics::NullVertexDescriptor(a) ? 2u : 0u));
                    slot.descriptorWords.push_back(a.resource.fields[1] & 0xffff0000u);
                    slot.descriptorWords.push_back(a.resource.fields[3]);
                }
                for (const auto& b : s.program->bindings) {
                    slot.descriptorWords.push_back(static_cast<std::uint32_t>(b.role) | (static_cast<std::uint32_t>(b.kind) << 8u) | (b.binding << 16u));
                    slot.descriptorWords.push_back(b.count);
                    if (b.role == ShaderRecompiler::DescriptorRole::GuestBuffers && b.guestDescriptor.size() == static_cast<std::size_t>(b.count) * 4u) {
                        for (std::uint32_t e = 0; e < b.count; ++e) {
                            const auto off = static_cast<std::size_t>(e) * 4u;
                            const bool readOnly = e < b.bufferWritten.size() && !b.bufferWritten[e] && (e >= b.bufferAtomic.size() || !b.bufferAtomic[e]);
                            if (readOnly) {
                                slot.descriptorWords.push_back(b.guestDescriptor[off + 1u] & 0xffff0000u);
                                slot.descriptorWords.push_back(b.guestDescriptor[off + 2u] != 0 ? 1u : 0u);
                                slot.descriptorWords.push_back(b.guestDescriptor[off + 3u]);
                            } else {
                                slot.descriptorWords.push_back(b.guestDescriptor[off]);
                                slot.descriptorWords.push_back(b.guestDescriptor[off + 1u]);
                                slot.descriptorWords.push_back(b.guestDescriptor[off + 2u]);
                                slot.descriptorWords.push_back(b.guestDescriptor[off + 3u]);
                            }
                        }
                    } else if (b.role == ShaderRecompiler::DescriptorRole::ShaderData || b.role == ShaderRecompiler::DescriptorRole::FlattenedSrt) {
                        slot.descriptorWords.push_back(static_cast<std::uint32_t>(b.guestDescriptor.size()));
                    } else {
                        slot.descriptorWords.insert(slot.descriptorWords.end(), b.guestDescriptor.begin(), b.guestDescriptor.end());
                    }
                }
            }
            slot.recipe = std::move(built);
            std::lock_guard recipeLock(shapeRecipeOwner->shapeRecipesMutex);
            if (shapeRecipeOwner->shapeRecipes.size() >= 2048u && !shapeRecipeOwner->shapeRecipes.contains(shapeRecipeHash)) shapeRecipeOwner->shapeRecipes.erase(shapeRecipeOwner->shapeRecipes.begin());
            shapeRecipeOwner->shapeRecipes[shapeRecipeHash] = std::move(slot);
        }
    }
}

}
