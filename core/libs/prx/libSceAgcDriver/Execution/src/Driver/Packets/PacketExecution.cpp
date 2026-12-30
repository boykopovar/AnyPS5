#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelLedger.hpp"
#include "ThreadOwned.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Packets/StatePacketCount.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PacketObserver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Eq/include/Event.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace AgcDriver::DriverDetail {

namespace {


struct RingOrder {
    std::uint32_t queue = 0xffffffffu;
    std::uint64_t serial = 0;
    bool afterDispatch = false;
};

thread_local RingOrder ringOrder;

bool statePacketOpcode(std::uint32_t opcode) {
    switch (opcode) {
        case 0x13: case 0x26: case 0x2a: case 0x2f: case 0x68: case 0x69: case 0x76: case 0x79: return true;
        default: return false;
    }
}

void noteRingPacket(std::uint32_t queueId, std::uint64_t serial, std::uint32_t opcode, std::uint32_t header) {
    if (ringOrder.queue != queueId || ringOrder.serial != serial) ringOrder = {queueId, serial, false};
    if (opcode == 0x15 || opcode == 0x16 || opcode == 0x76 || (queueId == 0 && statePacketOpcode(opcode))) return;
    if (opcode == 0x10) {
        const auto sub = (header >> 2u) & 0x3fu;
        if ((header & 0xfcu) == 0 || sub == 0x0b || sub == 0x0c) return;
    }
    ringOrder.afterDispatch = false;
}

bool orderedFills() {
    static const bool ordered = std::getenv("APS5_PIPELINE_DRAIN_FILLS") == nullptr;
    return ordered;
}

bool keepsDrawFinisher(std::uint32_t header, std::uint32_t opcode) {
    if (header == FlipPacketHeader || header == RenderingWaitPacketHeader) return false;
    if (Pm4::DrawOpcode(opcode)) return true;
    switch (opcode) {
        case 0x13: case 0x26: case 0x2a: case 0x2f: case 0x68: case 0x69: case 0x76: case 0x79: return true;
        case 0x10: return ((header >> 2u) & 0x3fu) == 0;
        default: return false;
    }
}

bool skippedDispatch(const QueueState& queue) {
    const auto program = (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20c)) << 8u) | (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20d) & 0xffu) << 40u);
    return SkippedShader(program) || RefusedDispatch(program);
}

bool waitTakesPendingLabel(std::span<const std::uint32_t> packet) {
    if (packet.size() < 5) return false;
    const auto awaitedBytes = Pm4::WaitAwaitedBytes(packet);
    const std::uint64_t awaited = (packet[2] & (awaitedBytes == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
    const auto value = DrawPipeline::Queue0().PendingLabel(awaited, awaitedBytes);
    return value.has_value() && Pm4::WaitComparesValue(packet, *value);
}

bool keepsDrawPipeline(std::span<const std::uint32_t> packet, std::uint32_t header, std::uint32_t opcode) {
    if (header == FlipPacketHeader || header == RenderingWaitPacketHeader) return false;
    if (Pm4::DrawOpcode(opcode)) return true;
    switch (opcode) {
        case 0x11: case 0x12: case 0x13: case 0x26: case 0x2a: case 0x2f: case 0x3f: case 0x42: case 0x58: case 0x59: case 0x68: case 0x69: case 0x76: case 0x79: case 0x7a: case 0x81: case 0x8e: return true;
        case 0x20: return !Pm4::SnapshotsPredicate(packet) || !DrawPipeline::Queue0().Overlaps(packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u), sizeof(std::uint64_t));
        case 0x46: return packet.size() >= 2 && (packet[1] & 0x3fu) != 0x39u;
        case 0x37: return Pm4::WriteDataToRegister(packet);
        case 0x15: return orderedFills();
        case 0x40:
            return packet.size() >= 6 && !Pm4::CopyDataToRegister(packet) && Pm4::CopyDataSource(packet) == Pm4::CopyDataGpuClockSource &&
                   !DrawPipeline::Queue0().Overlaps(packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u), Pm4::CopyDataBytes(packet));
        case 0x63: case 0x64: case 0x9f:
            return packet.size() >= 5 && !DrawPipeline::Queue0().Overlaps(packet[1] | (static_cast<std::uint64_t>(packet[2]) << 32u), static_cast<std::size_t>(packet[4]) * 8);
        case 0x50: {
            if (packet.size() < 7) return false;
            const auto destination = Pm4::DmaDestination(packet);
            if (destination == Pm4::DmaDestinationNowhere) return true;
            const auto bytes = Pm4::DmaBytes(packet);
            if (bytes == 0) return true;
            const auto source = Pm4::DmaSource(packet);
            if ((source == 0 || source == 3) && DrawPipeline::Queue0().Overlaps(packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u), bytes)) return false;
            if (source == Pm4::DmaSelectGds && DrawPipeline::Queue0().Overlaps(Pm4::GdsAddress() + packet[2], bytes)) return false;
            const auto address = destination == Pm4::DmaSelectGds ? Pm4::GdsAddress() + packet[4] : packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
            return !DrawPipeline::Queue0().Overlaps(address, bytes);
        }
        case 0x3c: case 0x93: {
            if (packet.size() < 5) return false;
            const auto bytes = Pm4::WaitAwaitedBytes(packet);
            const std::uint64_t awaited = (packet[2] & (bytes == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
            if (DrawPipeline::Queue0().Overlaps(awaited, bytes)) return false;
            GuestMemory::CheckRange(reinterpret_cast<const void*>(awaited), bytes, bytes);
            return Pm4::WaitSatisfiedUnchecked(packet);
        }
        case 0x10: {
            const auto operation = (header >> 2u) & 0x3fu;
            return operation == 0 || operation == 0x09 || operation == 0x0b || operation == 0x0c || operation == 0x1a;
        }
        default: return false;
    }
}

std::atomic<std::uint64_t> statePacketTotal{0};

bool sealsWriteOnly(std::span<const std::uint32_t> packet, std::uint32_t opcode) {
    if (opcode == 0x58) return true;
    if (opcode != 0x46 || packet.size() < 2) return false;
    switch (packet[1] & 0x3fu) {
        case 0x06: case 0x07: case 0x0f: case 0x10: case 0x16: case 0x2a: case 0x2c: case 0x2e: case 0x31: return true;
        default: return false;
    }
}

struct DrawnSinceSealTag {};
using DrawnSinceSeal = HostThreadSlot<bool, DrawnSinceSealTag>;

bool TakeDrawnSinceSeal() {
    const bool drawn = DrawnSinceSeal::Get();
    DrawnSinceSeal::Set(false);
    return drawn;
}

const char* packetDrainSite(std::span<const std::uint32_t> packet, std::uint32_t header, std::uint32_t opcode) {
    if (header == FlipPacketHeader) return "flip";
    if (header == RenderingWaitPacketHeader) return "rendering";
    if (opcode == 0x15 || opcode == 0x16) return "dispatch";
    if ((opcode != 0x3c && opcode != 0x93) || packet.size() < 5) return "other";
    if (!PerformanceTrace::Recording()) return "label";
    const auto bytes = Pm4::WaitAwaitedBytes(packet);
    const std::uint64_t awaited = (packet[2] & (bytes == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
    if (const auto value = DrawPipeline::Queue0().PendingLabel(awaited, bytes)) return Pm4::WaitComparesValue(packet, *value) ? "label_queued_match" : "label_queued_mismatch";
    return DrawPipeline::Queue0().Overlaps(awaited, bytes) ? "label_queued_unknown" : "label_not_queued";
}

bool verifyUndoEnabled() {
    static const bool enabled = std::getenv("APS5_VERIFY_UNDO") != nullptr;
    return enabled;
}

struct UndoCheck {
    RegisterUndoLog log;
    Registers shader, context, userConfig;
    std::uint32_t packets = 0;
    std::uint64_t draws = 0, checks = 0, skipped = 0, entries = 0;
    bool active = false;
};

UndoCheck& undoCheck() {
    static UndoCheck check;
    return check;
}

}

void AddStatePackets(std::uint64_t count) {
    statePacketTotal.fetch_add(count, std::memory_order_relaxed);
}

std::uint64_t StatePackets() {
    return statePacketTotal.load(std::memory_order_relaxed);
}

void Driver::deliverGuestEopInterrupt(std::uint32_t queue, std::uint32_t context) {
    GuestMemory::NoteGuestSignal();
    AgcDriverDeliverEopInterrupt(queue, context);
}

std::optional<std::uint32_t> Driver::releaseInterrupt(std::span<const std::uint32_t> packet, std::uint32_t opcode, bool carriesFlip) {
    if (opcode != 0x49 || carriesFlip || packet.size() < 3) return std::nullopt;
    const auto interruptSelect = (packet[2] >> 24u) & 7u;
    if (interruptSelect == 0 || interruptSelect == 3) return std::nullopt;
    if (packet.size() < 8) throw std::runtime_error("AGC: an interrupting release has no interrupt context dword");
    const auto context = packet[7] & 0x0fffffffu;
    if ((context & 0x08000000u) != 0) throw std::runtime_error("AGC: a release asks for typed interrupt context " + std::to_string(context) + ", which is not delivered as a graphics end-of-pipe event; not implemented");
    return context;
}

template <typename TWork>
void Driver::timed(double WorkerProfile::*bucket, TWork&& work) {
    static const bool report = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!report) {
        work();
        return;
    }
    struct Slot {};
    auto& profile = ThreadScratch<WorkerProfile, Slot>();
    const auto begin = std::chrono::steady_clock::now();
    work();
    const auto end = std::chrono::steady_clock::now();
    profile.*bucket += std::chrono::duration<double, std::milli>(end - begin).count();
    if (end - profile.reported > std::chrono::seconds(10)) {
        profile.reported = end;
        AgcDriver::ProfilePrint_nid_no_patch( "[gpu] worker at %.0f s: dispatch %.1f s, draw %.1f s, wait %.1f s\n", std::chrono::duration<double>(end - profile.start).count(), profile.dispatchMs / 1000, profile.drawMs / 1000, profile.waitMs / 1000);
    }
    if (bucket == &WorkerProfile::waitMs) return;
    const auto nanoseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(end - begin).count());
    PerformanceCounters::AddDriverNanoseconds(nanoseconds);
    PerformanceCounters::AddPacketNanoseconds(bucket == &WorkerProfile::drawMs, nanoseconds);
}

void Driver::execute(Submission& submission) {
    auto* submissionTiming = includeTimingSubmission(submission, true);
    struct FlipHold {
        Driver& driver;
        std::uint32_t queue;
        bool held;
        bool working;
        std::shared_ptr<FlipWork> work;
        void Release() {
            if (!held) return;
            held = false;
            driver.releaseFlipHold();
        }
        void Finish() {
            if (!working) return;
            const auto workSerial = driver.submitFlipWork(queue, SubmitCause::EndOfSubmission);
            working = false;
            driver.finishFlipWork(work, workSerial);
        }
        ~FlipHold() {
            Release();
            if (working) driver.finishFlipWork(work, 0);
        }
    } flipHold{*this, submission.queue, submission.holdsFlip, submission.holdsFlip, submission.flipWork};
    const bool pipelined = submission.queue == 0 && DrawPipeline::Depth() != 0;
    static const bool orderedWaits = std::getenv("APS5_PIPELINE_DRAIN_LABELS") == nullptr;
    DrawPipeline::Active() = pipelined;
    struct PipelineDrain {
        bool pipelined;
        ~PipelineDrain() {
            if (!pipelined || std::uncaught_exceptions() == 0) return;
            try {
                DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Submission, 0x100, "exception");
            } catch (...) {
            }
        }
    } pipelineDrain{pipelined};
    static const bool orderedCompletion = std::getenv("APS5_PIPELINE_DRAIN_SUBMISSIONS") == nullptr && orderedWaits;
    if (pipelined && (submission.suspend || !orderedCompletion)) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Submission, 0x100, submission.suspend ? "suspend" : "unordered_completion");
    if (submission.suspend) {
        PerformanceContext timingContext(submissionTiming);
        PerformanceTimer timing("Driver.Suspend");

        static const bool suspendDrain = std::getenv("APS5_SUSPEND_DRAIN") != nullptr;
        static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
        ++suspendPoints;
        auto& costs = submissionCosts(submission.queue);

        if (suspendDrain || !deferredLabels().labels.empty() || Graphics::Recorder::PendingLabelSince().has_value() || Graphics::Recorder::HasOpenWork()) {
            const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            const auto localDevice = device.Load();
            recordDeferredLabels(localDevice.get(), submission.queue);
            if (localDevice != nullptr) {
                if (suspendDrain) localDevice->WaitIdle();
                else localDevice->SubmitRecorded(submission.queue == 0);
            }
            ++costs.suspends;
            if (profile) costs.suspendNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
        } else {
            ++costs.suspendsSkipped;
        }
        resetGraphics = true;
        return;
    }
    QueueState* state = nullptr;
    {
        std::lock_guard lock(mutex);
        if (submission.queue == 0 && resetGraphics) {
            queues.erase(0);
            resetGraphics = false;
        }
        state = &queues[submission.queue];
    }
    auto& queue = *state;
    struct RunAheadExit {
        Driver& driver;
        QueueState& queue;
        const Submission& submission;
        ~RunAheadExit() noexcept(false) {
            if (!driver.runAheadPending()) return;
            if (std::uncaught_exceptions() != 0) driver.runAheadDiscard();
            else driver.runAheadDrain(queue, submission);
        }
    } runAheadExit{*this, queue, submission};
    static const bool traceGpu = std::getenv("APS5_TRACE_GPU") != nullptr;
    if (traceGpu) std::fprintf(stderr, "[gpu] %.1f execute serial=%llu queue=0x%x dwords=%zu\n", TraceMs(), static_cast<unsigned long long>(submission.serial), submission.queue, submission.commands.size());

    static const long dumpQueue = [] { const char* text = std::getenv("APS5_DUMP_QUEUE"); return text ? std::strtol(text, nullptr, 16) : -1L; }();
    if (static_cast<long>(submission.queue) == dumpQueue) {

        static int dumped = 0;
        if (dumped++ < 40) {
            std::string text = "[queue] submission " + std::to_string(submission.serial) + ":\n";
            for (std::size_t cursor = 0; cursor < submission.commands.size();) {
                const auto header = submission.commands[cursor];
                const auto count = Pm4::PacketWords(header);
                char line[200];
                int length = std::snprintf(line, sizeof(line), "[queue]   %s", Pm4::Name(header).c_str());
                for (std::size_t i = 1; i < count && i < 10 && length < 180; ++i) length += std::snprintf(line + length, sizeof(line) - length, " %08x", submission.commands[cursor + i]);
                text += line;
                text += "\n";
                cursor += count;
            }
            std::fputs(text.c_str(), stderr);
        }
    }
    PacketHistory recent{submission.commands};
    struct WorkerPosition {
        std::uint32_t queue;
        ~WorkerPosition() { NoteWorkerIdle(queue); }
    } workerPosition{submission.queue};

    static const bool profilePackets = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static const bool stateFastPath = !APS5_ENABLE_TIMING_LOG && std::getenv("APS5_NO_STATE_FAST_PATH") == nullptr && std::getenv("APS5_DRAIN_ALL") == nullptr && !traceGpu && dumpQueue < 0 && !packetEpoch() && !CaptureTrace::Enabled();
    struct StateCount {
        std::uint64_t packets = 0;
        void Flush() {
            if (packets != 0) AddStatePackets(std::exchange(packets, 0));
        }
        ~StateCount() {
            Flush();
        }
    } stateCount;

    thread_local PacketProfile* packetProfileSlot = nullptr;
    auto& packetProfile = ShaderRecompiler::ThreadOwned(packetProfileSlot);
    ++packetProfile.submissions;
    auto& packetCounters = PacketCounters::ThisThread();

    static const bool epochEach = std::getenv("APS5_SUBMISSION_EPOCH_EACH") != nullptr;
    const bool orderedAtSubmit = submission.rewindTail == nullptr && submission.enqueuedAt != std::chrono::steady_clock::time_point{};
    const auto submittedAt = orderedAtSubmit ? static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(submission.enqueuedAt.time_since_epoch()).count()) : 0;
    if (epochEach || submission.enqueuedAt == std::chrono::steady_clock::time_point{} || submission.enqueuedAt > lastEpochBump()) {
        if (!epochEach) noteReleasedTails(submission);
        bumpEpochSince(&EpochBumps::submissions, submittedAt);
    } else {
        raiseEpochSince(submittedAt);
    }
    clearResolvedAhead();
    gateOpened() = true;
    struct ClearAhead {
        ~ClearAhead() { clearResolvedAhead(); }
    } clearAhead;
    struct SettleFinisher {
        bool queue0;
        ~SettleFinisher() {
            if (queue0) DrawFinisher::Get().Settle();
        }
    } settleFinisher{submission.queue == 0};
    struct CloseUndoCheck {
        bool on;
        ~CloseUndoCheck() {
            if (!on) return;
            auto& check = undoCheck();
            if (!check.active) return;
            if (RegisterUndoLog::Active() == &check.log) RegisterUndoLog::SetActive(nullptr);
            check.log.Clear();
            check.active = false;
        }
    } closeUndoCheck{submission.queue == 0 && verifyUndoEnabled()};
    std::size_t nextSegment = 0;
    auto* const executingPacket = workerPacket();
    const bool watchOpcode = submission.queue == 0 && DrawPipeline::IdleStatsEnabled();
    static const bool runAheadStats = std::getenv("APS5_RUNAHEAD_STATS") != nullptr;
    const bool packetChecks = submission.queue == 0 && (verifyUndoEnabled() || runAheadStats);
    for (std::size_t cursor = 0; cursor < submission.commands.size();) {
        if (packetEpoch()) bumpEpoch(&EpochBumps::packets);
        CheckFailure();
        while (nextSegment < submission.indirectSegments.size() && submission.indirectSegments[nextSegment].start <= cursor) {
            if (submission.queue == 0 && submission.indirectSegments[nextSegment].start == cursor && runAheadPending()) runAheadDrain(queue, submission);
            if (submission.indirectSegments[nextSegment].start == cursor && refreshIndirectSegment(submission, nextSegment)) {
                recent.commands = submission.commands;
                continue;
            }
            ++nextSegment;
        }
        if (cursor >= submission.commands.size()) break;
        const auto header = submission.commands[cursor];
        if (Pm4::FillerPacket(header)) { ++cursor; continue; }
        const auto count = Pm4::PacketWords(header);
        const auto packet = std::span(submission.commands).subspan(cursor, count);
        const auto opcode = (header >> 8u) & 0xffu;
        if (executingPacket != nullptr) executingPacket->store((static_cast<std::uint64_t>(cursor + 1) << 8u) | opcode, std::memory_order_relaxed);
        if (watchOpcode) DrawPipeline::WorkerOpcode().store(header == FlipPacketHeader ? 0x100u : opcode, std::memory_order_relaxed);
        if (submission.queue == 0 && runAheadPending() && (Pm4::FillerPacket(header) || !RunAheadSafePacket(opcode) || header == FlipPacketHeader || header == RenderingWaitPacketHeader || Pm4::Predicated(header))) runAheadDrain(queue, submission);
        if (packetChecks) {
            if (verifyUndoEnabled()) {
                auto& check = undoCheck();
                const bool isDraw = opcode == 0x35 || opcode == 0x2d || opcode == 0x27 || opcode == 0x24 || opcode == 0x2e || opcode == 0x38;
                if (check.active && ++check.packets >= 16) {
                    RegisterUndoLog::SetActive(nullptr);
                    if (check.log.WholeChanged()) {
                        ++check.skipped;
                    } else {
                        const Registers endShader = queue.shader, endContext = queue.context, endUser = queue.userConfig;
                        check.entries += check.log.Position();
                        check.log.Undo(0);
                        if (!(queue.shader == check.shader) || !(queue.context == check.context) || !(queue.userConfig == check.userConfig)) {
                            std::fprintf(stderr, "[undo-verify] undo did not restore the registers after %llu checks%c", static_cast<unsigned long long>(check.checks), 10);
                            std::abort();
                        }
                        check.log.Redo(0);
                        if (!(queue.shader == endShader) || !(queue.context == endContext) || !(queue.userConfig == endUser)) {
                            std::fprintf(stderr, "[undo-verify] redo did not restore the registers after %llu checks%c", static_cast<unsigned long long>(check.checks), 10);
                            std::abort();
                        }
                        if ((++check.checks & 0x3ffu) == 0) std::fprintf(stderr, "[undo-verify] %llu checks passed (%.1f log entries each), %llu skipped on whole changes%c", static_cast<unsigned long long>(check.checks), static_cast<double>(check.entries) / static_cast<double>(check.checks), static_cast<unsigned long long>(check.skipped), 10);
                    }
                    check.log.Clear();
                    check.active = false;
                }
                if (!check.active && isDraw && (++check.draws % 997u) == 0 && !runAheadPending()) {
                    check.shader = queue.shader;
                    check.context = queue.context;
                    check.userConfig = queue.userConfig;
                    check.log.Clear();
                    check.log.Track(&queue.shader, &queue.context, &queue.userConfig);
                    check.packets = 0;
                    check.active = true;
                    RegisterUndoLog::SetActive(&check.log);
                }
            }
            if (runAheadStats) {
                static std::uint64_t regPackets = 0, regWords = 0, otherPackets = 0, draws = 0, sumRegPackets = 0, sumRegWords = 0, drawsWithOther = 0;
                static std::array<std::uint64_t, 256> others{};
                const bool isDraw = opcode == 0x35 || opcode == 0x2d || opcode == 0x27 || opcode == 0x24 || opcode == 0x2e || opcode == 0x38;
                const bool isRegister = opcode == 0x68 || opcode == 0x69 || opcode == 0x76 || opcode == 0x79 || opcode == 0x9b || opcode == 0x6a;
                if (isDraw) {
                    ++draws;
                    sumRegPackets += regPackets;
                    sumRegWords += regWords;
                    if (otherPackets != 0) ++drawsWithOther;
                    regPackets = regWords = otherPackets = 0;
                    if ((draws & 0x3ffffu) == 0) {
                        std::fprintf(stderr, "[run-ahead] %llu draws: between draws %.1f register packets, %.1f register words; %.1f%% of draws follow a non-register packet; those packets:", static_cast<unsigned long long>(draws), static_cast<double>(sumRegPackets) / draws, static_cast<double>(sumRegWords) / draws, 100.0 * drawsWithOther / draws);
                        for (int shown = 0; shown < 14; ++shown) {
                            const auto top = std::max_element(others.begin(), others.end());
                            if (*top == 0) break;
                            std::fprintf(stderr, " 0x%02x %s x%llu", static_cast<unsigned>(top - others.begin()), Pm4::Name(static_cast<std::uint32_t>(top - others.begin()) << 8u).c_str(), static_cast<unsigned long long>(*top));
                            *top = 0;
                        }
                        std::fprintf(stderr, "%c", 10);
                        others = {};
                    }
                } else if (isRegister) {
                    ++regPackets;
                    regWords += count > 2 ? count - 2 : 0;
                } else {
                    ++otherPackets;
                    ++others[opcode & 0xffu];
                }
            }
        }
        auto nextCursor = cursor + count;
        const bool predicated = Pm4::Predicated(header) && queue.predication.operation != 0;
        if (stateFastPath && !predicated && statePacketOpcode(opcode) && (submission.queue == 0 || opcode == 0x76)) {
            recent.Record(cursor);
            Pm4::Execute(packet, queue);
            ++stateCount.packets;
            cursor = nextCursor;
            continue;
        }
        struct StoreGuard {
            bool set = false;
            ~StoreGuard() {
                if (set) DrawFinisher::UnguardStores();
            }
        } storeGuard;
        if (submission.queue == 0 && DrawFinisher::Busy() && !keepsDrawFinisher(header, opcode)) {
            const bool queuesLabel = pipelined && !predicated && header != FlipPacketHeader && header != RenderingWaitPacketHeader && !submission.flips.contains(cursor) && labelPacketQueues(packet, opcode);
            const bool heldLabelWait = pipelined && !predicated && orderedWaits && (opcode == 0x3c || opcode == 0x93) && header != RenderingWaitPacketHeader && waitTakesPendingLabel(packet);
            const bool beside = DrawFinisher::Overlap() && opcode != 0x15 && opcode != 0x16 && opcode != 0x40 && opcode != 0x50 && (queuesLabel || heldLabelWait || keepsDrawPipeline(packet, header, opcode));
            if (!beside) {
                PerformanceTimer finisherWait("Driver.FinisherDrain");
                DrawFinisher::Get().Drain();
            } else {
                DrawFinisher::GuardStores();
                storeGuard.set = true;
            }
            if (DrawFinisher::Overlap()) {
                DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Packet, !beside);
                if (!beside) DrawFinisher::NoteDrainedOpcode(header == FlipPacketHeader ? 0xffu : opcode, keepsDrawPipeline(packet, header, opcode));
            }
        }
        if (APS5_ENABLE_TIMING_LOG && submission.queue == 0 && pendingFrameTiming == nullptr) includeTimingSubmission(submission, false);
        PerformanceContext timingContext(submission.queue == 0 ? pendingFrameTiming.get() : FrameTiming::Async());
        if (Graphics::Recorder::DispatchOverlapEnabled()) noteRingPacket(submission.queue, submission.serial, opcode, header);
        PerformanceTimer timing("Driver.Packet");
        if (!predicated) noteLabelIssue(packet, submission.queue);
        if (!predicated && LabelLedgerEnabled()) LedgerReached(submission.queue, submission.serial, cursor, packet);
        auto* const observer = packetObserver.load(std::memory_order_acquire);
        const auto observePacket = [&] {
            if (observer != nullptr) observer->BeforePacket({submission.queue, submission.serial, cursor, packet, queue, header == FlipPacketHeader || submission.flips.contains(cursor)});
        };
        if (pipelined && !predicated && header != FlipPacketHeader && header != RenderingWaitPacketHeader && !submission.flips.contains(cursor) && (enqueueLabelPacket(packet, opcode, submission.queue, releaseInterrupt(packet, opcode, false)) || enqueueDmaPacket(packet, opcode, submission.queue, queue) || enqueueConstantRamDump(packet, opcode, submission.queue, queue) || enqueueSampleDumpPacket(packet, opcode, submission.queue, queue.sampleDumpBlocks))) {
            observePacket();
            traceLabel(packet, submission.queue);
            recent.Record(cursor);
            cursor = nextCursor;
            continue;
        }
        if (pipelined && !predicated && (opcode == 0x3c || opcode == 0x93) && header != RenderingWaitPacketHeader && orderedWaits && DrawPipeline::Queue0().Busy()) {
            const auto awaitedBytes = Pm4::WaitAwaitedBytes(packet);
            const std::uint64_t awaited = (packet[2] & (awaitedBytes == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
            const auto value = DrawPipeline::Queue0().PendingLabel(awaited, awaitedBytes);
            if (value.has_value() && Pm4::WaitComparesValue(packet, *value)) {
                ++waitOutcomes().fromRecorderSameQueue;
                gateOpened() = true;
                noteLabelPass(packet, submission.queue);
                recent.Record(cursor);
                cursor = nextCursor;
                continue;
            }
            const bool queuedWrite = DrawPipeline::Queue0().Overlaps(awaited, awaitedBytes);
            if (!queuedWrite) GuestMemory::CheckRange(reinterpret_cast<const void*>(awaited), awaitedBytes, awaitedBytes);
            if (!queuedWrite && Pm4::WaitSatisfiedUnchecked(packet) && !OwnStoreRejects(packet, awaited, awaitedBytes, submission.queue)) {
                bumpWaitEpoch(awaited, awaitedBytes, storeOrderingSince(packet, awaited, awaitedBytes, submission.received, submission.queue));
                ++waitOutcomes().atEntry;
                gateOpened() = true;
                noteLabelPass(packet, submission.queue);
                recent.Record(cursor);
                cursor = nextCursor;
                continue;
            }
        }
        timing.Mark("pipeline_prepare");
        if (pipelined && DrawPipeline::Queue0().Busy() && !keepsDrawPipeline(packet, header, opcode)) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, header == FlipPacketHeader ? 0xffu : opcode, packetDrainSite(packet, header, opcode));
        if (pipelined && predicated && !queue.predication.snapshot && DrawPipeline::Queue0().Busy() && DrawPipeline::Queue0().Overlaps(queue.predication.address, Pm4::PredicationBytes(queue.predication))) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, opcode, "predication");
        timing.Mark("pipeline_drain");
        std::shared_lock deviceUse(deviceReplacement, std::defer_lock);
        const bool waitPacket = opcode == 0x3c || opcode == 0x93 || header == RenderingWaitPacketHeader || Pm4::SemaphoreWait(packet);
        if (!waitPacket && header != FlipPacketHeader) deviceUse.lock();

        timing.Mark("device_lock");
        GuestMemory::SetCurrentPacket(header == FlipPacketHeader ? 0xffffu : opcode, submission.queue);
        CaptureTrace::Log("packet submission=%llu queue=%x offset=%zu header=%08x words=%zu", static_cast<unsigned long long>(submission.serial), submission.queue, cursor, header, packet.size());
        const auto readPredicate = [&] {
            landPendingWaits(submission.queue);
            recordQueuedLabelsBeforeRead(submission.queue);
            const bool passes = Pm4::PredicationPasses(queue);
            publishReadPoint();
            return passes;
        };
        if (predicated) {
            if (!(queue.predication.snapshot ? *queue.predication.snapshot : readPredicate())) {
                cursor = opcode == 0x3f ? submission.conditionalEnds.at(cursor) : nextCursor;
                continue;
            }
            noteLabelIssue(packet, submission.queue);
            if (LabelLedgerEnabled()) LedgerReached(submission.queue, submission.serial, cursor, packet);
        }
        if (opcode == 0x3f) {
            cursor = nextCursor;
            continue;
        }
        if (observer != nullptr) {
            const bool inUse = deviceUse.owns_lock();
            if (inUse) deviceUse.unlock();
            observePacket();
            if (inUse) deviceUse.lock();
        }

        const auto flushStart = profilePackets ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        flushBetweenPackets(submission.queue, header, opcode == 0x49 || opcode == 0x37);
        timing.Mark("flush_between_packets");
        PacketTimer packetTimer{profilePackets, header == FlipPacketHeader ? 0xffffu : opcode, submission.queue, packetProfile, profilePackets ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}};

        if (profilePackets) {
            packetStartedAt() = packetTimer.start;
            pendingDispatchPhases() = {};
            pendingDrawPhases() = {};
        }
        const auto finishDispatchPacket = [&](bool indirect) {
            if (!profilePackets) return;
            const auto now = std::chrono::steady_clock::now();
            auto& pending = pendingDispatchPhases();
            if (pending.phases) {
                pending.ms[PhaseEpilogue] = std::chrono::duration<double, std::milli>(now - pending.tailAt).count();
                addDriverPhases(submission.queue != 0 ? OtherQueues : indirect ? Queue0Indirect : Queue0Direct, pending.ms, pending.hit, pending.validated);
            }
            if (indirect) return;
            auto& row = packetProfile.dispatchOutcomes[static_cast<std::size_t>(pending.outcome)];
            ++row.first;
            row.second += std::chrono::duration<double, std::milli>(now - packetTimer.start).count();
        };
        const auto finishDrawPacket = [&](bool drawn) {
            if (!profilePackets) return;
            const auto now = std::chrono::steady_clock::now();
            auto& pending = pendingDrawPhases();
            std::array<double, DrawDriverPhaseCount> ms{};
            if (drawn && pending.phases) {
                ms = pending.ms;
                ms[DrawRowEpilogue] = std::chrono::duration<double, std::milli>(now - pending.tailAt).count();
            } else {
                ms[DrawRowSkipped] = std::chrono::duration<double, std::milli>(now - packetTimer.start).count();
            }
            addDrawPhases(ms, drawn && pending.phases, pending.captures);
        };
        if (profilePackets) packetProfile.flushMs += std::chrono::duration<double, std::milli>(packetTimer.start - flushStart).count();

        if (const auto flip = submission.flips.find(cursor); flip != submission.flips.end()) flip->second->GpuReached();
        bool wroteOnGpu = false, endOfPipeInterrupt = false, interruptDeferred = false, drawPacket = false, sampleDump = false;
        const bool drains = preparePacketMemory(submission, queue, packet, header, opcode, releaseInterrupt(packet, opcode, submission.flips.contains(cursor)), wroteOnGpu, endOfPipeInterrupt, interruptDeferred, drawPacket, sampleDump);
        traceLabel(packet, submission.queue);
        timing.Mark("prepare_memory");

        struct Progress {
            Driver& driver;
            bool counted;
            ~Progress() {
                if (!counted) return;
                --driver.packetsInFlight;
                ++driver.packetsDone;
            }
        } progress{*this, !waitPacket};
        if (!waitPacket) ++packetsInFlight;
        recent.Record(cursor);
        NoteWorkerPacket(submission.queue, submission.serial, cursor);
        if (header == RenderingWaitPacketHeader) {
            timed(&WorkerProfile::waitMs, [&] { submission.renderingWaits.at(cursor)->Wait(); });
            gateOpened() = true;
        } else if (submission.flips.contains(cursor)) {
            gateOpened() = true;
            if (opcode == 0x49) {
                if (!wroteOnGpu) {
                    if (const auto label = Pm4::ExecuteReleaseMem(packet)) noteLabelStore(label->address, label->Bytes(), ++eventSerial, submission.queue);
                }
            }
            if (deviceUse.owns_lock()) deviceUse.unlock();
            CheckFailure();
            std::uint64_t batchesAtFlip = 0, unsignaledAtFlip = 0;
            Graphics::StorageTexture::NoteFlip();
            if (!drains) {

                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
                std::lock_guard gpuLock(GuestMemory::GpuMutex());
                const auto localDevice = device.Load();
                if (localDevice != nullptr) static_cast<void>(Graphics::StorageTexture::StoreDrawnLinear("flip"));

                if (!recordLabelsForPacket(localDevice.get(), submission.queue) && localDevice != nullptr) localDevice->SubmitRecorded(submission.queue == 0);
                if (localDevice != nullptr) localDevice->FlipBatches(batchesAtFlip, unsignaledAtFlip);
            }
            ++flipsCounted;
            Graphics::NoteHostImportFrame();
            if (batchesAtFlip != 0) flipSerial = batchesAtFlip;
            flipBatchesUnsignaled += unsignaledAtFlip;
            if (Graphics::AbConfigured()) {
                static const auto abClock = std::chrono::steady_clock::now();
                std::vector<std::string> abLines;
                {
                    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
                    std::lock_guard gpuLock(GuestMemory::GpuMutex());
                    abLines = Graphics::AbAtPresent(flipsCounted.load(), std::chrono::duration<double>(std::chrono::steady_clock::now() - abClock).count());
                }
                for (const auto& line : abLines) AgcDriver::ProfilePrint_nid_no_patch("%s", line.c_str());
            }

            timing.Mark("flip_flush");
            timing.FinishPacket(submission.serial, cursor, 0xffffu, count);
            const bool queueTiming = APS5_ENABLE_TIMING_LOG && submission.queue == 0;
            auto frame = queueTiming ? std::move(pendingFrameTiming) : std::make_shared<FrameTiming>(++frameSerial);
            require(frame != nullptr, "flip has no frame timing");
            const auto now = FrameTiming::Clock::now();
            if (!queueTiming) frame->IncludeSubmission(submission.serial, now, now, now, true);
            frame->SetFlip(submission.serial, cursor, queueTiming ? submission.receivedAt : now, now);
            if (queueTiming) frame->CollectBackground();
            frame->NoteFlipBatches(batchesAtFlip, unsignaledAtFlip);
            CaptureTrace::Log("flip frame=%llu submission=%llu offset=%zu batch=%llu unsignaled=%llu", static_cast<unsigned long long>(frameSerial.load()), static_cast<unsigned long long>(submission.serial), cursor, static_cast<unsigned long long>(batchesAtFlip), static_cast<unsigned long long>(unsignaledAtFlip));
            struct FlipReadying {
                Driver& driver;
                std::uint32_t handle;
                FlipReadying(Driver& owner, std::uint32_t flipHandle) : driver(owner), handle(flipHandle) { driver.beginFlipReady(handle); }
                FlipReadying(const FlipReadying&) = delete;
                FlipReadying& operator=(const FlipReadying&) = delete;
                ~FlipReadying() { driver.endFlipReady(handle); }
            } readying(*this, submission.flipHandles.at(cursor));
            flipHold.Release();
            if (LabelLedgerEnabled()) LedgerFlip("flip reached queue 0x%x serial %llu +0x%zx", submission.queue, static_cast<unsigned long long>(submission.serial), cursor);
            submission.flips.at(cursor)->GpuReady(frame);
        } else if (opcode == 0x15 || opcode == 0x16) {
            packetCounters.CountDispatch();
            landPendingWaits(submission.queue);
            currentPacketOffset() = cursor;
            const bool gateOpen = gateOpened();
            gateOpened() = false;
            if (gateOpen || submission.queue == 0) timed(&WorkerProfile::dispatchMs, [&] { resolveGroupAhead(submission, queue, cursor, gateOpen); });
            const bool ringOverlap = Graphics::Recorder::DispatchOverlapEnabled();
            if (ringOverlap) Graphics::Recorder::SetDispatchOrder(submission.queue + 1u, ringOrder.afterDispatch);
            struct ClearOrder {
                bool active;
                ~ClearOrder() {
                    if (active) Graphics::Recorder::SetDispatchOrder(0, false);
                }
            } clearOrder{ringOverlap};
            if (opcode == 0x15) timed(&WorkerProfile::dispatchMs, [&] { dispatch(queue, packet, submission); });
            else timed(&WorkerProfile::dispatchMs, [&] { dispatchIndirect(queue, packet, submission); });
            if (ringOverlap) {
                bool leftoverUnordered = false;
                if (Graphics::Recorder::TakeDispatchOrder(leftoverUnordered) == 0) ringOrder.afterDispatch = true;
            }
            Pm4::NoteDispatchRegisters(packet, queue);
            Graphics::Recorder::CountRecordedWork();
            finishDispatchPacket(opcode == 0x16);
            if (observer != nullptr) observer->AfterWork(submission.queue, skippedDispatch(queue) ? WorkOutcome::Skipped : WorkOutcome::Ran);
        } else if (opcode == 0x3c || opcode == 0x93) {
            static const bool traceGpu = std::getenv("APS5_TRACE_GPU") != nullptr;
            const auto waitStart = traceGpu ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            timed(&WorkerProfile::waitMs, [&] { waitMemory(packet, submission.queue, recent, submission.received, submission.heldAtSubmit.contains(cursor), false, std::span<const std::uint32_t>(submission.commands).subspan(cursor + packet.size())); });
            noteLabelPass(packet, submission.queue);
            gateOpened() = true;
            if (traceGpu && std::chrono::steady_clock::now() - waitStart > std::chrono::milliseconds(200)) {

                for (std::size_t next = cursor + count, shown = 0; next < submission.commands.size() && shown < 48; ++shown) {
                    const auto nextHeader = submission.commands[next];
                    const auto nextCount = Pm4::PacketWords(nextHeader);
                    const auto nextPacket = std::span(submission.commands).subspan(next, nextCount);
                    std::fprintf(stderr, "[gpu]   then %s", Pm4::Name(nextHeader).c_str());
                    for (std::size_t i = 1; i < nextPacket.size() && i < 7; ++i) std::fprintf(stderr, " %08x", nextPacket[i]);
                    std::fprintf(stderr, "\n");
                    next += nextCount;
                }
            }
        } else if (Pm4::SemaphoreWait(packet)) {
            timed(&WorkerProfile::waitMs, [&] { waitSemaphore(packet, submission.queue); });
            gateOpened() = true;
        } else if (drawPacket) {
            landPendingWaits(submission.queue);
            packetCounters.CountDraw();
            DrawnSinceSeal::Set(true);
            bool drawn = false;
            bool empty = false;
            timed(&WorkerProfile::drawMs, [&] {
                static const bool traceDraws = std::getenv("APS5_TRACE_DRAWS") != nullptr;
                static const bool profileDraws = std::getenv("APS5_PROFILE_DRAW") != nullptr;
                const auto color = (static_cast<std::uint64_t>(readRegister(queue.context, 0x390)) << 40u) | (static_cast<std::uint64_t>(readRegister(queue.context, 0x318)) << 8u);
                const auto started = profileDraws ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                const auto countSkip = [&](Graphics::DrawSkip kind) {
                    if (profileDraws) Graphics::CountDrawSkip(kind, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count());
                };

                try {
                    std::string rejected;
                    DrawSplit split;
                    auto verdict = draw(queue, packet, submission, cursor, rejected, split);
                    if (verdict == DrawVerdict::Split) verdict = drawLateTestMergeSplit(queue, packet, submission, cursor, split, rejected);
                    drawn = verdict == DrawVerdict::Drawn;
                    empty = verdict == DrawVerdict::Nothing;
                    CaptureTrace::Log("draw submission=%llu queue=%x offset=%zu target=%llx mask=%x verdict=%d reason=%.256s", static_cast<unsigned long long>(submission.serial), submission.queue, cursor, static_cast<unsigned long long>(color), readRegister(queue.context, 0x8e), static_cast<int>(verdict), rejected.c_str());
                    if (verdict == DrawVerdict::Rejected) {
                        countSkip(Graphics::DrawSkip::Prechecked);
                        if (!SkipRefusedDraws()) throw std::runtime_error(rejected);
                        ReportRejectedDraw(rejected);
                    } else if (verdict == DrawVerdict::Nothing) {
                        countSkip(Graphics::DrawSkip::Nothing);
                    } else if (traceDraws) {
                        std::fprintf(stderr, "[draw] target 0x%llx mask 0x%x ok\n",static_cast<unsigned long long>(color), readRegister(queue.context, 0x8e));
                    }
                } catch (const DrawCompilePending&) {
                    NoteResultWarning(ResultWarning::DrawNotCompiled);
                    countSkip(Graphics::DrawSkip::Thrown);
                } catch (const RefusedDraw& refused) {
                    CaptureTrace::Log("draw-refused submission=%llu offset=%zu reason=%.256s", static_cast<unsigned long long>(submission.serial), cursor, refused.what());
                    countSkip(Graphics::DrawSkip::Thrown);
                    ReportRefusedDraw(refused);
                } catch (const std::exception& error) {
                    CaptureTrace::Log("draw-error submission=%llu offset=%zu reason=%.256s", static_cast<unsigned long long>(submission.serial), cursor, error.what());
                    countSkip(Graphics::DrawSkip::Thrown);
                    throw;
                }
            });
            finishDrawPacket(drawn);
            if (observer != nullptr) observer->AfterWork(submission.queue, drawn ? WorkOutcome::Ran : empty ? WorkOutcome::Empty : WorkOutcome::Skipped);
        } else if (opcode == 0x22) {
            landPendingWaits(submission.queue);
            recordQueuedLabelsBeforeRead(submission.queue);
            const auto condition = Pm4::ReadCondition(packet);
            if (condition == 0) nextCursor = submission.conditionalEnds.at(cursor);
            if (traceGpu) std::fprintf(stderr, "[gpu] %.1f queue 0x%x COND_EXEC at DWORD %zu reads 0x%x at 0x%llx: %s %zu dwords\n", TraceMs(), submission.queue, cursor, condition, static_cast<unsigned long long>(packet[1] | (static_cast<std::uint64_t>(packet[2]) << 32u)), condition == 0 ? "skips" : "executes", submission.conditionalEnds.at(cursor) - cursor - count);
        } else if (opcode == 0x91) {
            landPendingWaits(submission.queue);
            recordQueuedLabelsBeforeRead(submission.queue);
            Pm4::Execute(packet, queue);
        } else if (sampleDump && !wroteOnGpu) {
            dumpSampleCounters(Pm4::SampleDumpAddress(packet), queue.sampleDumpBlocks);
        } else if (submission.queue == 0 && sealsWriteOnly(packet, opcode)) {
            if (TakeDrawnSinceSeal()) {
                const auto seal = [this] {
                    if (!Graphics::Recorder::HasWriteOnlyHazards()) return;
                    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
                    std::lock_guard gpuLock(GuestMemory::GpuMutex());
                    if (const auto localDevice = device.Load()) localDevice->SealPassWriteOnly();
                };
                if (pipelined && DrawPipeline::Queue0().Busy()) {
                    auto enqueue = [seal] { DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Seal, seal, {}); };
                    if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
                        DrawFinisher::Pending held;
                        held.unknown = false;
                        DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
                    } else {
                        enqueue();
                    }
                } else {
                    seal();
                }
            }
        } else if (opcode != 0x42 && (opcode != 0x46 || Pm4::SampleControl(packet)) && opcode != 0x58) {
            if (!wroteOnGpu) {
                if (Pm4::IndirectRegisterOpcode(opcode)) {
                    const auto& listed = submission.registerLists.at(cursor);
                    if (Pm4::IndirectRegistersValid(listed)) {
                        Pm4::ExecuteIndirectRegisters(packet, listed, queue);
                    } else {
                        if (runAheadPending()) {
                            runAheadDrain(queue, submission);
                            if (pipelined && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, opcode, "runahead_register_list");
                            else if (DrawFinisher::Busy()) DrawFinisher::Get().Drain();
                        }
                        landPendingWaits(submission.queue);
                        recordQueuedLabelsBeforeRead(submission.queue);
                        const auto current = Pm4::ReadIndirectRegisters(packet);
                        static const bool skipInvalid = std::getenv("APS5_SKIP_INVALID_INDIRECT_REGISTERS") != nullptr;
                        static std::atomic<bool> reported{false};
                        if (!reported.exchange(true)) {
                            std::uint32_t invalid = 0;
                            for (std::size_t i = 0; i < listed.size(); i += 2) {
                                if (!Pm4::IndirectRegistersValid(std::span(&listed[i], 1))) {
                                    invalid = listed[i];
                                    break;
                                }
                            }
                            std::fprintf(stderr, "[gpu] queue 0x%x %s at DWORD %zu: register list entry with offset dword 0x%08x read again where the packet executes%s\n", submission.queue, Pm4::Name(packet[0]).c_str(), cursor, invalid, skipInvalid ? "; invalid entries are skipped (APS5_SKIP_INVALID_INDIRECT_REGISTERS)" : "");
                        }
                        Pm4::ExecuteIndirectRegisters(packet, current, queue, skipInvalid);
                    }
                } else if (opcode == 0x49) {
                    if (const auto label = Pm4::ExecuteReleaseMem(packet)) noteLabelStore(label->address, label->Bytes(), ++eventSerial, submission.queue);
                } else {
                    Pm4::Execute(packet, queue);
                    if (Pm4::SnapshotsPredicate(packet)) queue.predication.snapshot = readPredicate();
                    if (opcode == 0x37) {
                        if (const auto label = Pm4::DecodeLabelWrite(packet)) noteLabelStore(label->address, label->Bytes(), ++eventSerial, submission.queue);
                    }
                }
            }
            if (endOfPipeInterrupt && !interruptDeferred) deliverGuestEopInterrupt(submission.queue, packet[7] & 0x0fffffffu);
        }
        if (drawPacket || (sampleDump && wroteOnGpu)) Graphics::Recorder::CountRecordedWork();
        timing.Mark(header == RenderingWaitPacketHeader ? "rendering_wait" : waitPacket ? "memory_wait" : opcode == 0x15 || opcode == 0x16 ? "dispatch" : drawPacket ? "draw" : "execute");
        if (submission.queue == 0) timing.FinishPacket(submission.serial, cursor, opcode, count);
        else timing.Finish();
        cursor = nextCursor;
    }
    if (runAheadPending()) runAheadDrain(queue, submission);

    stateCount.Flush();
    if (auto* const observer = packetObserver.load(std::memory_order_acquire)) observer->EndSubmission(submission.queue, submission.serial);
    if (submission.queue == 0) {
        PerformanceTimer finisherWait("Driver.FinisherDrain");
        DrawFinisher::Get().Drain();
    }
    auto* const endTimingFrame = submission.queue == 0 ? frameTiming() : FrameTiming::Async();
    const auto endTimingOwner = submission.queue == 0 ? pendingFrameTiming : nullptr;
    PerformanceContext endContext(endTimingFrame);
    PerformanceTimer endTiming("Driver.EndSubmission");
    static const bool submitAtEnd = std::getenv("APS5_SUBMIT_AT_END") != nullptr;
    if (pipelined && orderedCompletion && deferredLabels().labels.empty()) {
        if (submission.rewindTail == nullptr) {
            flipHold.working = false;
            deferCompletion(submission);
            return;
        }
        if ((std::atomic_ref<std::uint32_t>(*const_cast<std::uint32_t*>(submission.rewindTail - 1)).load(std::memory_order_acquire) & 0x80000000u) != 0) {
            const bool holdsFlip = std::exchange(flipHold.working, false);
            DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::SubmitEnd, [this, holdsFlip, flipWork = submission.flipWork, progress = submission.progress] {
                if (holdsFlip) finishFlipWork(flipWork, submitFlipWork(0, SubmitCause::OpenWork));
                else submitOpenWork(progress, SubmitCause::OpenWork);
                wakeQueueZeroForCompletions();
            }, {});
            endTiming.Finish();
            executeRewindTail(submission);
            return;
        }
    }
    if (pipelined) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Submission, 0x100, "end");
    if (!deferredLabels().labels.empty() || Graphics::Recorder::PendingLabelSince().has_value() || Graphics::Recorder::HasOpenWork()) {
        auto& costs = submissionCosts(submission.queue);
        if (!submitAtEnd && submission.rewindTail == nullptr && submission.queue == 0 && workerQueued() != nullptr && workerQueued()->load(std::memory_order_acquire) != 0) {
            ++costs.endSkipped;
            flipHold.Finish();
            return;
        }
        ++costs.endSubmits;
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::End);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        const auto localDevice = device.Load();

        recordDeferredLabels(localDevice.get(), submission.queue);
        const PerformanceTrace::SubmitCauseScope cause(SubmitCause::EndOfSubmission);
        if (localDevice != nullptr) localDevice->SubmitRecorded(submission.queue == 0);
    }
    flipHold.Finish();
    endTiming.Finish();
    if (submission.rewindTail != nullptr) {
        if (submission.progress) submitOpenWork(submission.progress, SubmitCause::OpenWork);
        executeRewindTail(submission);
    }
}

}
