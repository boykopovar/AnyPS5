#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelLedger.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/Submission.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GcnPackets.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubmissionCapture.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadPriority.hpp"
#include "prx/libSceAgcDriver/Eq/include/Event.hpp"
#include "ThreadOwned.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>

namespace AgcDriver::DriverDetail {

namespace {

bool pendingWriteOver(const std::uint32_t* target, std::size_t words) {
    const auto address = reinterpret_cast<std::uint64_t>(target);
    const auto bytes = words * sizeof(std::uint32_t);
    return Graphics::Recorder::SnapshotWriteOverlaps(address, bytes) || (DrawPipeline::Active() && DrawPipeline::Queue0().Busy() && DrawPipeline::Queue0().Overlaps(address, bytes));
}

bool registeredReadable(std::uint64_t address, std::size_t bytes) {
    return GuestAllocations::GuestAllocationsRegisteredReadableEnd_nid_postfix(address, bytes, nullptr) >= address + bytes;
}

bool onlyLiveQueueReadsAgain(const std::uint32_t* target, std::size_t words, std::uint64_t copiedAt, bool copiedUnderWrite) {
    const auto address = reinterpret_cast<std::uint64_t>(target);
    const auto bytes = words * sizeof(std::uint32_t);
    return GuestMemory::Watched(address, bytes) && (copiedUnderWrite || GuestMemory::DriverStoredOver(address, bytes, copiedAt));
}

struct SegmentCopyStart {
    std::uint64_t generation;
    bool underWrite;
    std::size_t lowered;
    std::size_t segments;
    std::shared_ptr<const std::vector<std::uint32_t>> source;
};

SegmentCopyStart startSegmentCopy(const Submission& submission, const std::uint32_t* target, std::size_t words) {
    SegmentCopyStart copied{GuestMemory::TrackerGeneration(), pendingWriteOver(target, words), submission.loweredPackets, submission.indirectSegments.size(), nullptr};
    if (ShaderRecompiler::GcnGuestShaders()) copied.source = std::make_shared<const std::vector<std::uint32_t>>(target, target + words);
    return copied;
}

bool lowerGcnPacket(Submission& submission, std::span<const std::uint32_t> packet) {
    if (!ShaderRecompiler::GcnGuestShaders() || Pm4::Predicated(packet[0])) return false;
    if (((packet[0] >> 8u) & 0xffu) == GcnPackets::OpReleaseMem && (packet.size() != 7 || Pm4::GcnReleaseRunsAsWritten(packet))) return false;
    if (!GcnPackets::Lower(submission.commands, packet)) return false;
    ++submission.loweredPackets;
    return true;
}

void noteIndirectSegment(Submission& submission, std::size_t start, const std::uint32_t* target, std::size_t words, const SegmentCopyStart& copied) {
    const auto* copiedFrom = copied.source != nullptr ? copied.source->data() : target;
    const bool same = submission.commands.size() - start == words && std::equal(submission.commands.begin() + static_cast<std::ptrdiff_t>(start), submission.commands.end(), copiedFrom);
    const bool lowered = !same && copied.source != nullptr && submission.loweredPackets != copied.lowered;
    if (!same && !lowered) return;
    submission.indirectSegments.insert(submission.indirectSegments.begin() + static_cast<std::ptrdiff_t>(copied.segments), Submission::IndirectSegment{start, target, words, nullptr, copied.generation, copied.underWrite || pendingWriteOver(target, words), submission.commands.size() - start, lowered ? copied.source : nullptr});
}

void collectLabelDwords(std::span<const std::uint32_t> packet, std::set<std::uint64_t>& dwords) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if ((packet[0] >> 30u) != 3u || (opcode != 0x49 && opcode != 0x37)) return;
    const auto label = Pm4::DecodeLabelWrite(packet);
    if (!label.has_value()) return;
    const auto bytes = label->Bytes();
    if (label->address % 4 != 0 || bytes.size() > 64) return;
    for (std::size_t offset = 0; offset < bytes.size(); offset += 4) dwords.insert(label->address + offset);
}

bool awaitsAny(std::span<const std::uint32_t> commands, std::size_t cursor, const std::set<std::uint64_t>& dwords) {
    if (cursor >= commands.size()) return false;
    const auto packet = commands.subspan(cursor, std::min<std::size_t>(Pm4::PacketWords(commands[cursor]), commands.size() - cursor));
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if ((opcode != 0x3c && opcode != 0x93) || packet.size() < 7) return false;
    const auto wait = Pm4::DecodeWait(packet);
    for (std::size_t offset = 0; offset < wait.bytes; offset += 4) {
        if (dwords.contains(wait.address + offset)) return true;
    }
    return false;
}

template<typename Map>
void shiftKeys(Map& map, std::size_t start, std::size_t end, std::ptrdiff_t delta) {
    Map shifted;
    for (auto& [key, value] : map) {
        if (key >= start && key < end) continue;
        shifted.emplace(key >= end ? static_cast<std::size_t>(static_cast<std::ptrdiff_t>(key) + delta) : key, std::move(value));
    }
    map = std::move(shifted);
}

bool& submitsQueue0() {
    struct SubmitsQueue0Storage {};
    return HostThreadLocal<bool, SubmitsQueue0Storage>();
}

std::uint64_t& flipSubmissionsOfThread() {
    struct FlipSubmissionsStorage {};
    return HostThreadLocal<std::uint64_t, FlipSubmissionsStorage>();
}

bool progressEligible(const Submission& submission) {
    if (submission.queue != 0 || !submission.flips.empty()
        || !submission.renderingWaits.empty() || !submission.conditionalEnds.empty()) return false;
    bool terminalRelease = false;
    std::optional<Pm4::LabelWrite> knownWrite;
    for (std::size_t at = 0; at < submission.commands.size();) {
        const auto packet = std::span(submission.commands).subspan(at);
        const auto count = Pm4::PacketWords(packet[0]);
        if (count == 0 || count > packet.size()) return false;
        const auto opcode = (packet[0] >> 8u) & 0xffu;
        const bool type3 = (packet[0] >> 30u) == 3;
        if (type3 && (opcode == 0x3c || opcode == 0x93)) {
            if (!knownWrite || Pm4::Predicated(packet[0]) || ((packet[1] >> 4u) & 3u) != 1u) return false;
            const auto wait = Pm4::DecodeWait(packet.first(count));
            const auto bytes = knownWrite->Bytes();
            if (wait.address < knownWrite->address) return false;
            const auto offset = wait.address - knownWrite->address;
            if (offset > bytes.size() || wait.bytes > bytes.size() - offset) return false;
            std::uint64_t value = 0;
            std::memcpy(&value, bytes.data() + offset, wait.bytes);
            if (!Pm4::WaitComparesValue(packet.first(count), value)) return false;
            terminalRelease = false;
            at += count;
            continue;
        }
        if (type3 && opcode == 0x59 && submission.rewindTail != nullptr && at + count == submission.commands.size()) {
            at += count;
            continue;
        }
        if (!Pm4::FillerPacket(packet[0]) && !(type3 && opcode == 0x10) && !Pm4::IsTagMarker(packet.first(count))) {
            if (type3 && (opcode == 0x49 || opcode == 0x37)) {
                const auto write = Pm4::DecodeLabelWrite(packet.first(count));
                terminalRelease = opcode == 0x49 && write.has_value();
                if (write && !Pm4::Predicated(packet[0]) && (opcode == 0x37 || (packet[2] >> 29u) < 3)) knownWrite = *write;
                else if (opcode != 0x49 || (packet[2] >> 29u) != 0) knownWrite.reset();
            } else {
                terminalRelease = false;
                if (!type3 || (opcode != 0x42 && opcode != 0x58)) knownWrite.reset();
            }
        }
        at += count;
    }
    return terminalRelease;
}

std::uint64_t captureTime() {
    return static_cast<std::uint64_t>(std::llround(TraceMs() * 1000.0));
}

void writeCaptured(Driver& driver, SubmissionCapture& capture, const CapturedSubmission& captured) {
    try {
        capture.Write(captured);
    } catch (...) {
        driver.ReportFailure(std::current_exception());
        throw;
    }
}

std::uint64_t WordsHash(std::span<const std::uint32_t> words) {
    return CaptureCommandRange::Hash(std::as_bytes(words));
}

bool HasInitialQueueState(const QueueState& state) {
    static const QueueState initial;
    return state.shader.empty() && state.context == initial.context && state.userConfig == initial.userConfig &&
           !state.savedContext && state.constantRam.empty() && state.indexBase == 0 && state.drawIndirectBase == 0 &&
           state.dispatchIndirectBase == 0 && !state.indexBufferSize && state.indexType == 0 && state.instanceCount == 1 &&
           state.markers.empty() && state.predication.operation == 0 && state.sampleDumpBlocks == AllSampleDumpBlocks &&
           !state.splitRenderExtent && !state.splitPrepare;
}

bool KeepsQueueState(std::span<const std::uint32_t> commands) {
    for (std::size_t cursor = 0; cursor < commands.size();) {
        const auto header = commands[cursor];
        if (Pm4::FillerPacket(header)) {
            ++cursor;
            continue;
        }
        if ((header >> 30u) != 3u || Pm4::Predicated(header) || Pm4::PacketWords(header) > commands.size() - cursor) return false;
        const auto opcode = (header >> 8u) & 0xffu;
        const bool plainNop = opcode == 0x10u && ((header >> 2u) & 0x3fu) == 0;
        if (opcode == 0x37u && (Pm4::PacketWords(header) < 2u || (commands[cursor + 1] & 0xf00u) == 0)) return false;
        if (!plainNop && !Pm4::IsTagMarker(commands.subspan(cursor, Pm4::PacketWords(header))) && opcode != 0x37u && opcode != 0x3cu && opcode != 0x93u && opcode != 0x42u && opcode != 0x49u && opcode != 0x50u && opcode != 0x58u) return false;
        cursor += Pm4::PacketWords(header);
    }
    return true;
}

bool RewindPrefixesKeepQueueState(const Submission* segment) {
    for (; segment != nullptr; segment = segment->rewindParent) {
        const auto commands = std::span(segment->commands);
        if (!KeepsQueueState(commands.first(commands.size() - 2))) return false;
    }
    return true;
}

bool EopRelease(std::span<const std::uint32_t> words) {
    return words.size() >= 8 && (words[0] >> 30u) == 3u && Pm4::PacketWords(words[0]) == 8u && ((words[0] >> 8u) & 0xffu) == 0x49u && ((words[2] >> 24u) & 7u) == 2u;
}

bool ScannedPacket(std::uint32_t header, std::uint32_t opcode) {
    return header == FlipPacketHeader || header == RenderingWaitPacketHeader || opcode == 0x49u || opcode == 0x37u || opcode == 0x3cu || opcode == 0x93u || opcode == 0x40u || opcode == 0x50u || opcode == 0x83u;
}

template<typename TAction>
void ScanPackets(const Submission& submission, TAction&& action) {
    if (!submission.scanAll) {
        for (const auto cursor : submission.scanCursors) {
            if (!action(cursor)) return;
        }
        return;
    }
    for (std::size_t cursor = 0; cursor < submission.commands.size(); cursor += Pm4::PacketWords(submission.commands[cursor])) {
        if (!action(cursor)) return;
    }
}

}

namespace {

bool flippedLater(const std::deque<Submission>& pending, const std::pair<std::uint32_t, std::uint32_t>& target) {
    return std::ranges::any_of(pending, [&](const Submission& later) {
        return std::ranges::any_of(later.flipHandles, [&](const auto& flip) {
            const auto* words = later.commands.data() + flip.first;
            return flip.second == target.first && (words[0] != FlipPacketHeader || words[2] == target.second);
        });
    });
}

}

std::uint64_t Driver::FlipSubmissions() const {
    return flipSubmissionsOfThread();
}

std::uint64_t Driver::RewindTailFlips() const {
    return rewindTailFlips.load(std::memory_order_acquire);
}

std::deque<const std::uint32_t*>& Driver::releasedTails() {
    struct ReleasedTailsStorage {};
    return HostThreadLocal<std::deque<const std::uint32_t*>, ReleasedTailsStorage>();
}

void Driver::copyRewindTail(Submission& tail, const std::uint32_t* guest, std::size_t words, std::span<const Submission::RewindReturn> returns) {
    tail.rewindTail = nullptr;
    tail.rewindWords = 0;
    tail.rewindReturns.clear();
    copyCommands(tail, guest, words);
    if (!returns.empty()) tail.directWords = 0;
    std::size_t next = 0;
    std::size_t budget = std::size_t{1} << 26u;
    while (tail.rewindTail == nullptr && next < returns.size()) {
        const auto& resume = returns[next++];
        copySegment(tail, resume.words->data(), resume.words->size(), budget, 0, resume.origin);
    }
    tail.rewindReturns.insert(tail.rewindReturns.end(), returns.begin() + static_cast<std::ptrdiff_t>(next), returns.end());
    std::ranges::stable_sort(tail.indirectSegments, {}, &Submission::IndirectSegment::start);
}

void Driver::noteReleasedTails(const Submission& submission) {
    auto& released = releasedTails();
    released.clear();
    thread_local Submission* scratchSlot = nullptr;
    auto& scratch = ShaderRecompiler::ThreadOwned(scratchSlot);
    const std::uint32_t* tail = submission.rewindTail;
    std::size_t words = submission.rewindWords;
    auto returns = submission.rewindReturns;
    for (std::size_t chunk = 0; chunk < 256 && tail != nullptr; ++chunk) {
        if ((std::atomic_ref<std::uint32_t>(*const_cast<std::uint32_t*>(tail - 1)).load(std::memory_order_acquire) & 0x80000000u) == 0) break;
        released.push_back(tail - 1);
        scratch.rewindTail = nullptr;
        scratch.rewindWords = 0;
        try {
            copyRewindTail(scratch, tail, words, returns);
        } catch (const std::exception&) {
            break;
        }
        tail = scratch.rewindTail;
        words = scratch.rewindWords;
        returns = std::move(scratch.rewindReturns);
    }
}

void Driver::copyCommands(Submission& submission, const std::uint32_t* guest, std::size_t words) {
    submission.commands.clear();
    submission.conditionalEnds.clear();
    submission.scanCursors.clear();
    submission.scanAll = false;
    submission.indirectSegments.clear();
    submission.source = guest;
    submission.sourceWords = words;
    submission.directWords = std::numeric_limits<std::size_t>::max();
    std::size_t budget = std::size_t{1} << 26u;
    if (words <= budget) submission.commands.reserve(std::min<std::size_t>(words, std::size_t{1} << 14u));
    copySegment(submission, guest, words, budget, 0);
    std::ranges::stable_sort(submission.indirectSegments, {}, &Submission::IndirectSegment::start);
}

bool Driver::copySegment(Submission& submission, const std::uint32_t* guest, std::size_t words, std::size_t& budget, std::size_t depth, const std::uint32_t* origin) {
    require(depth < MaximumSegmentDepth, "command buffer jumps nest too deeply (a jump loop?)");
    const std::uint32_t* markGuest = guest;
    std::size_t markWords = words;
    std::size_t sinceMark = 0;
    std::size_t markSpan = 1;
    for (;;) {
        const std::uint32_t* chained = nullptr;
        std::size_t chainedWords = 0;
        if (copyLink(submission, guest, words, budget, depth, chained, chainedWords, origin)) return true;
        if (chained == nullptr) return false;
        guest = chained;
        words = chainedWords;
        origin = nullptr;
        require(guest != markGuest || words != markWords, "a chained indirect buffer leads back to a buffer of its own chain (a jump loop)");
        if (++sinceMark == markSpan) {
            markGuest = guest;
            markWords = words;
            sinceMark = 0;
            markSpan *= 2;
        }
    }
}

bool Driver::copyLink(Submission& submission, const std::uint32_t* guest, std::size_t words, std::size_t& budget, std::size_t depth, const std::uint32_t*& chained, std::size_t& chainedWords, const std::uint32_t* origin) {
    require(words <= budget, "command buffer jumps exceed the copy limit (a jump loop?)");
    budget -= words;
    const auto* source = origin != nullptr ? origin : guest;
    std::vector<std::uint32_t> copiedCommands;
    if (submission.captureCommands != nullptr && words != 0) {
        const auto bytes = words * sizeof(std::uint32_t);
        require(GuestMemory::Accessible(guest, bytes), "cannot inspect a copied command buffer");
        copiedCommands.reserve(words);
        for (std::size_t cursor = 0; cursor < words;) {
            const auto header = guest[cursor];
            const auto count = Pm4::FillerPacket(header) ? std::size_t{1} : Pm4::PacketWords(header);
            require(count != 0 && count <= words - cursor, "cannot inspect a truncated copied packet");
            if ((header >> 30u) == 3u && ((header >> 8u) & 0xffu) == 0x59u) {
                require(count == 2, "a REWIND packet must be two dwords");
                const auto control = std::atomic_ref<std::uint32_t>(*const_cast<std::uint32_t*>(guest + cursor + 1)).load(std::memory_order_acquire);
                require((control & Pm4::RewindValid) != 0, "cannot inspect a queued indirect buffer with an unreleased REWIND");
                copiedCommands.push_back(header);
                copiedCommands.push_back(control);
            } else {
                copiedCommands.insert(copiedCommands.end(), guest + cursor, guest + cursor + count);
            }
            cursor += count;
        }
        submission.captureCommands->push_back({reinterpret_cast<std::uint64_t>(source), bytes, CaptureCommandRange::Hash(std::as_bytes(std::span(copiedCommands)))});
        guest = copiedCommands.data();
    }
    std::vector<std::pair<std::size_t, std::size_t>> guarded;
    const auto noteScanned = [&](std::size_t index, std::uint32_t header, std::uint32_t opcode) {
        if (!ScannedPacket(header, opcode)) return;
        if (submission.scanCursors.empty()) submission.scanCursors.reserve(8);
        submission.scanCursors.push_back(index);
    };
    const bool gcnGuest = ShaderRecompiler::GcnGuestShaders();
    const auto gcnLowered = [gcnGuest](std::uint32_t opcode) { return gcnGuest && GcnPackets::Lowers(opcode); };
    const auto reach = [&](std::size_t cursor, std::size_t next) {
        std::erase_if(guarded, [&](const auto& range) {
            if (range.first != cursor) return false;
            submission.conditionalEnds.emplace(range.second, submission.commands.size());
            return true;
        });
        for (const auto& range : guarded) require(range.first >= next, "conditional execution range ends inside a packet");
    };
    const auto resumeAfter = [&](std::size_t next) {
        if (next < words) submission.rewindReturns.push_back({std::make_shared<const std::vector<std::uint32_t>>(guest + next, guest + words), source + next});
    };
    for (std::size_t cursor = 0; cursor < words;) {
        const auto header = guest[cursor];
        if (Pm4::FillerPacket(header)) {
            reach(cursor, cursor + 1);
            submission.commands.push_back(header);
            ++cursor;
            continue;
        }
        const auto count = (header & 0xc0000000u) == 0xc0000000u ? Pm4::PacketWords(header) : words - cursor;
        if ((header & 0xc0000000u) != 0xc0000000u || count > words - cursor) {
            submission.scanAll = true;
            submission.commands.insert(submission.commands.end(), guest + cursor, guest + words);
            return false;
        }
        reach(cursor, cursor + count);
        const auto opcode = (header >> 8u) & 0xffu;
        if (opcode == 0x3fu) submission.directWords = std::min(submission.directWords, submission.commands.size());
        if (opcode == 0x3fu && count == 14) {
            const auto mode = guest[cursor + 1] & 3u;
            require(mode == 1u || mode == 2u, "invalid COND_INDIRECT_BUFFER mode");
            require(((guest[cursor + 1] >> 8u) & 7u) == 0u, "a COND_INDIRECT_BUFFER with a comparison is not implemented");
            require(!Pm4::Predicated(header), "a predicated COND_INDIRECT_BUFFER is not implemented");
            const auto* target = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(guest[cursor + 8] & ~3u) | (static_cast<std::uintptr_t>(guest[cursor + 9] & 0xffffu) << 32u));
            const std::size_t targetWords = guest[cursor + 10] & 0xfffffu;
            if (targetWords != 0) {
                GuestMemory::CheckRange(target, targetWords * sizeof(std::uint32_t), alignof(std::uint32_t));
                const auto start = submission.commands.size();
                const auto copied = startSegmentCopy(submission, target, targetWords);
                if (copySegment(submission, copied.source != nullptr ? copied.source->data() : target, targetWords, budget, depth + 1, target)) {
                    require(guarded.empty(), "a REWIND inside a conditional execution range is not implemented");
                    return true;
                }
                noteIndirectSegment(submission, start, target, targetWords, copied);
                if (guarded.empty()) return false;
            }
            cursor += count;
            continue;
        }
        if (opcode == 0x3fu) {
            require(count == 4, "invalid INDIRECT_BUFFER size");
            const auto* target = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(guest[cursor + 1] & ~3u) | (static_cast<std::uintptr_t>(guest[cursor + 2] & 0xffffu) << 32u));
            const std::size_t targetWords = guest[cursor + 3] & 0xfffffu;
            const bool chain = (guest[cursor + 3] & (1u << 20u)) != 0;
            require(!chain || guarded.empty(), "a chained INDIRECT_BUFFER inside a conditional execution range is not implemented");
            if (chain && target == nullptr) {
                require(!Pm4::Predicated(header), "predicated command buffer chains are not implemented");
                chained = nullptr;
                chainedWords = 0;
                return false;
            }
            GuestMemory::CheckRange(target, targetWords * sizeof(std::uint32_t), alignof(std::uint32_t));
            if (Pm4::Predicated(header)) {
                require(!chain, "predicated command buffer chains are not implemented");
                const auto start = submission.commands.size();
                submission.commands.insert(submission.commands.end(), guest + cursor, guest + cursor + count);
                require(!copySegment(submission, target, targetWords, budget, depth + 1), "a REWIND inside a predicated command buffer is not implemented");
                for (auto inner = start + count; inner < submission.commands.size(); inner += Pm4::PacketWords(submission.commands[inner])) {
                    const auto innerHeader = submission.commands[inner];
                    require(innerHeader != FlipPacketHeader && innerHeader != RenderingWaitPacketHeader, "flips and rendering waits in predicated command buffers are not implemented");
                }
                submission.conditionalEnds.emplace(start, submission.commands.size());
                cursor += count;
                continue;
            }
            if (chain) {
                chained = target;
                chainedWords = targetWords;
                return false;
            }
            const auto start = submission.commands.size();
            const auto copied = startSegmentCopy(submission, target, targetWords);
            if (copySegment(submission, copied.source != nullptr ? copied.source->data() : target, targetWords, budget, depth + 1, target)) {
                require(guarded.empty(), "a REWIND inside a conditional execution range is not implemented");
                resumeAfter(cursor + count);
                return true;
            }
            noteIndirectSegment(submission, start, target, targetWords, copied);
            cursor += count;
            continue;
        }
        if (opcode != 0x22u && opcode != 0x59u && guarded.empty() && !gcnLowered(opcode)) {
            const auto first = submission.commands.size();
            auto end = cursor + count;
            noteScanned(first, header, opcode);
            while (end < words) {
                const auto next = guest[end];
                if (Pm4::FillerPacket(next)) {
                    ++end;
                    continue;
                }
                if ((next & 0xc0000000u) != 0xc0000000u) break;
                const auto nextCount = Pm4::PacketWords(next);
                const auto nextOpcode = (next >> 8u) & 0xffu;
                if (nextCount > words - end || nextOpcode == 0x3fu || nextOpcode == 0x22u || nextOpcode == 0x59u || gcnLowered(nextOpcode)) break;
                noteScanned(first + (end - cursor), next, nextOpcode);
                end += nextCount;
            }
            submission.commands.insert(submission.commands.end(), guest + cursor, guest + end);
            cursor = end;
            continue;
        }
        if (opcode == 0x59u) {
            require(count == 2, "a REWIND packet must be two dwords");
            require(guarded.empty(), "a REWIND inside a conditional execution range is not implemented");
            submission.commands.push_back(header);
            submission.commands.push_back(std::atomic_ref<std::uint32_t>(*const_cast<std::uint32_t*>(guest + cursor + 1)).load(std::memory_order_acquire));
            cursor += count;
            submission.rewindTail = source + cursor;
            submission.rewindWords = words - cursor;
            return true;
        }
        if (opcode == 0x22u && count == 5) guarded.emplace_back(cursor + count + Pm4::ConditionalWords(std::span(guest + cursor, count)), submission.commands.size());
        if (const auto at = submission.commands.size(); lowerGcnPacket(submission, std::span(guest + cursor, count))) {
            for (auto next = at; next < submission.commands.size(); next += Pm4::PacketWords(submission.commands[next])) noteScanned(next, submission.commands[next], (submission.commands[next] >> 8u) & 0xffu);
        } else {
            noteScanned(at, header, opcode);
            submission.commands.insert(submission.commands.end(), guest + cursor, guest + cursor + count);
        }
        cursor += count;
    }
    reach(words, words);
    require(guarded.empty(), "conditional execution range exceeds its command buffer");
    return false;
}

bool Driver::settleStoresOver(std::uint32_t queue, std::uint64_t address, std::size_t bytes, std::uint64_t copiedAt, bool copiedUnderWrite) {
    if (std::ranges::any_of(deferredLabels().labels, [&](const DeferredLabel& label) { return label.address < address + bytes && address < label.address + label.size; })) recordQueuedLabelsBeforeRead(queue);
    const bool pipelineWrites = DrawPipeline::Active() && DrawPipeline::Queue0().Overlaps(address, bytes);
    const bool finisherWrites = DrawFinisher::Busy() && DrawFinisher::Get().PendingOverlaps(address, address + bytes);
    const bool recordedWrites = [&] {
        if (!Graphics::Recorder::SnapshotWriteOverlaps(address, bytes) && !Graphics::LeaseWritesMayBePending()) return false;
        std::lock_guard gpu(GuestMemory::GpuMutex());
        const auto* recorder = Graphics::Recorder::Active();
        return recorder != nullptr && recorder->PendingWriterSerial(address, bytes) != 0;
    }();
    if (!pipelineWrites && !finisherWrites && !recordedWrites && !copiedUnderWrite && !GuestMemory::DriverStoredOver(address, bytes, copiedAt)) return false;
    if (pipelineWrites) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x3f, "indirect_buffer_written");
    if (finisherWrites) DrawFinisher::Get().Drain();
    return true;
}

bool Driver::refreshIndirectSegment(Submission& submission, std::size_t index) {
    const auto segment = submission.indirectSegments[index];
    const auto address = reinterpret_cast<std::uint64_t>(segment.target);
    const auto bytes = segment.words * sizeof(std::uint32_t);
    if (!settleStoresOver(submission.queue, address, bytes, segment.copiedAt, segment.copiedUnderWrite)) return false;
    std::vector<std::uint32_t> words(segment.words);
    GuestMemory::Read(address, std::as_writable_bytes(std::span(words)), alignof(std::uint32_t));
    const auto copiedWords = segment.copiedWords;
    const auto end = segment.start + copiedWords;
    if (segment.source != nullptr ? std::ranges::equal(words, *segment.source) : std::equal(words.begin(), words.end(), submission.commands.begin() + static_cast<std::ptrdiff_t>(segment.start))) return false;
    Submission expanded{};
    expanded.queue = submission.queue;
    std::size_t budget = std::size_t{1} << 26u;
    try {
        if (copySegment(expanded, words.data(), words.size(), budget, 0)) return false;
        validate(expanded, segment.target, false);
        readRegisterLists(expanded);
    } catch (const std::exception& error) {
        static std::atomic<int> reported{0};
        if (reported.fetch_add(1, std::memory_order_relaxed) < 8) std::fprintf(stderr, "[gpu] indirect buffer 0x%llx (%zu dwords) changed since its submission but runs as copied: %s\n", static_cast<unsigned long long>(address), segment.words, error.what());
        return false;
    }
    const auto inside = [&](std::size_t cursor) { return cursor >= segment.start && cursor < end; };
    if (std::ranges::any_of(submission.flips, [&](const auto& entry) { return inside(entry.first); })) return false;
    {
        std::lock_guard lock(mutex);
        for (std::size_t cursor = 0; cursor < expanded.commands.size(); cursor += Pm4::FillerPacket(expanded.commands[cursor]) ? 1u : Pm4::PacketWords(expanded.commands[cursor])) {
            const auto* packet = expanded.commands.data() + cursor;
            if (packet[0] == FlipPacketHeader) return false;
            if (EopRelease(std::span(expanded.commands).subspan(cursor)) && eopFlips.contains(packet[7])) return false;
            if (packet[0] != RenderingWaitPacketHeader) continue;
            const std::pair<std::uint32_t, std::uint32_t> target{packet[1], packet[2]};
            const auto prepared = segment.waits != nullptr ? segment.waits->find(target) : Submission::PreparedWaits::const_iterator{};
            if (segment.waits == nullptr || prepared == segment.waits->end()) {
                renderingWaitTargets.insert(target);
                return false;
            }
            expanded.renderingWaits.emplace(cursor, prepared->second);
        }
    }
    if (DrawPipeline::Active() && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x3f, "indirect_buffer_changed");
    if (DrawFinisher::Busy()) DrawFinisher::Get().Drain();
    const auto delta = static_cast<std::ptrdiff_t>(expanded.commands.size()) - static_cast<std::ptrdiff_t>(copiedWords);
    const auto moved = [&](std::size_t cursor) { return cursor >= end ? static_cast<std::size_t>(static_cast<std::ptrdiff_t>(cursor) + delta) : cursor; };
    auto& commands = submission.commands;
    commands.erase(commands.begin() + static_cast<std::ptrdiff_t>(segment.start), commands.begin() + static_cast<std::ptrdiff_t>(end));
    commands.insert(commands.begin() + static_cast<std::ptrdiff_t>(segment.start), expanded.commands.begin(), expanded.commands.end());
    submission.scanAll = true;
    shiftKeys(submission.flips, segment.start, end, delta);
    shiftKeys(submission.flipHandles, segment.start, end, delta);
    shiftKeys(submission.renderingWaits, segment.start, end, delta);
    for (auto& [cursor, wait] : expanded.renderingWaits) submission.renderingWaits.emplace(segment.start + cursor, std::move(wait));
    submission.registerLists.replace(segment.start, end, delta, std::move(expanded.registerLists));
    std::map<std::size_t, std::size_t> ends;
    for (const auto& [begin, rangeEnd] : submission.conditionalEnds) {
        if (!inside(begin)) ends.emplace(moved(begin), moved(rangeEnd));
    }
    for (const auto& [begin, rangeEnd] : expanded.conditionalEnds) ends.emplace(segment.start + begin, segment.start + rangeEnd);
    submission.conditionalEnds = std::move(ends);
    std::set<std::size_t> held;
    for (const auto cursor : submission.heldAtSubmit) {
        if (!inside(cursor)) held.insert(moved(cursor));
    }
    submission.heldAtSubmit = std::move(held);
    std::vector<Submission::IndirectSegment> segments(submission.indirectSegments.begin(), submission.indirectSegments.begin() + static_cast<std::ptrdiff_t>(index));
    for (auto& outer : segments) outer.copiedWords = moved(outer.start + outer.copiedWords) - outer.start;
    for (const auto& nested : expanded.indirectSegments) segments.push_back({segment.start + nested.start, nested.target, nested.words, segment.waits, 0, false, nested.copiedWords, nested.source});
    for (auto later = submission.indirectSegments.begin() + static_cast<std::ptrdiff_t>(index) + 1; later != submission.indirectSegments.end(); ++later) {
        if (!inside(later->start)) segments.push_back({moved(later->start), later->target, later->words, later->waits, 0, false, later->copiedWords, later->source});
    }
    std::ranges::stable_sort(segments, {}, &Submission::IndirectSegment::start);
    submission.indirectSegments = std::move(segments);
    std::set<std::uint64_t> written;
    for (std::size_t cursor = 0; cursor < expanded.commands.size(); cursor += Pm4::FillerPacket(expanded.commands[cursor]) ? 1u : Pm4::PacketWords(expanded.commands[cursor])) {
        if (Pm4::FillerPacket(expanded.commands[cursor])) continue;
        collectLabelDwords(std::span<const std::uint32_t>(expanded.commands).subspan(cursor, std::min<std::size_t>(Pm4::PacketWords(expanded.commands[cursor]), expanded.commands.size() - cursor)), written);
    }
    if (!written.empty()) {
        std::lock_guard lock(mutex);
        auto& worker = workers[submission.queue];
        for (const auto dword : written) {
            submission.labelWrites.push_back(dword);
            ++worker.unfinishedWrites[dword];
        }
        const auto after = segment.start + expanded.commands.size();
        std::erase_if(submission.heldAtSubmit, [&](std::size_t cursor) { return cursor >= after && awaitsAny(submission.commands, cursor, written); });
        for (auto& later : worker.pending) std::erase_if(later.heldAtSubmit, [&](std::size_t cursor) { return awaitsAny(later.commands, cursor, written); });
    }
    if (QueueCensusEnabled()) {
        noteCensusCommands(submission);
        std::lock_guard lock(mutex);
        workers.at(submission.queue).census = censusSegment(submission);
    }
    clearResolvedAhead();
    return true;
}

ReferencedProgramScan ReferencedPrograms(std::span<const std::uint32_t> commands, const RegisterLists& registerLists) {
    constexpr std::array<std::uint32_t, 7> programRegisters{0x008u, 0x048u, 0x088u, 0x0c8u, 0x108u, 0x148u, 0x20cu};
    std::array<std::uint32_t, programRegisters.size() * 2> values{};
    std::array<bool, programRegisters.size() * 2> written{};
    std::array<bool, programRegisters.size()> bound{};
    ReferencedProgramScan scan;
    const auto write = [&](std::uint32_t offset, std::uint32_t value, bool conditional) {
        const auto base = std::ranges::find_if(programRegisters, [&](std::uint32_t program) { return offset - program < 2u; });
        if (base == programRegisters.end()) return;
        if (conditional) {
            scan.complete = false;
            return;
        }
        const auto slot = static_cast<std::size_t>(base - programRegisters.begin()) * 2u + (offset - *base);
        values[slot] = value;
        written[slot] = true;
        const auto low = slot & ~std::size_t{1};
        if (written[low] && written[low + 1]) {
            bound[low / 2] = true;
            scan.addresses.push_back((static_cast<std::uint64_t>(values[low]) << 8u) | (static_cast<std::uint64_t>(values[low + 1] & 0xffu) << 40u));
        }
    };
    std::size_t guardedEnd = 0;
    for (std::size_t cursor = 0; cursor < commands.size(); cursor += Pm4::PacketWords(commands[cursor])) {
        const auto header = commands[cursor];
        if ((header >> 30u) != 3u) continue;
        const auto opcode = (header >> 8u) & 0xffu;
        const auto words = std::min<std::size_t>(Pm4::PacketWords(header), commands.size() - cursor);
        const bool conditional = (header & 1u) != 0 || cursor < guardedEnd;
        if (opcode == 0x22u && words == 5) guardedEnd = std::max(guardedEnd, cursor + words + Pm4::ConditionalWords(commands.subspan(cursor, words)));
        if (Pm4::DrawOpcode(opcode) && !std::any_of(bound.begin(), bound.end() - 1, [](bool pair) { return pair; })) scan.complete = false;
        if ((opcode == 0x15u || opcode == 0x16u) && !bound.back()) scan.complete = false;
        if (opcode == 0x76u && words >= 3) {
            const auto packet = commands.subspan(cursor, words);
            const auto offset = packet[1] & ~0x70000000u;
            for (std::size_t i = 2; i < words; ++i) write(offset + static_cast<std::uint32_t>(i - 2), packet[i], conditional);
        } else if (opcode == 0x63u) {
            const auto* list = registerLists.find(cursor);
            if (list == nullptr) continue;
            if (!Pm4::IndirectRegistersValid(*list)) {
                scan.complete = false;
                continue;
            }
            for (std::size_t i = 0; i + 1 < list->size(); i += 2) write((*list)[i] & ~0x70000000u, (*list)[i + 1], conditional);
        }
    }
    for (std::size_t slot = 0; slot < written.size(); slot += 2) {
        if (written[slot] != written[slot + 1]) scan.complete = false;
    }
    std::ranges::sort(scan.addresses);
    scan.addresses.erase(std::unique(scan.addresses.begin(), scan.addresses.end()), scan.addresses.end());
    return scan;
}

void Driver::readRegisterLists(Submission& submission) {
    submission.registerLists.clear();
    for (std::size_t cursor = 0; cursor < submission.commands.size(); cursor += Pm4::PacketWords(submission.commands[cursor])) {
        const auto header = submission.commands[cursor];
        if ((header >> 30u) != 3u || !Pm4::IndirectRegisterOpcode((header >> 8u) & 0xffu)) continue;
        try {
            submission.registerLists.append(cursor, Pm4::ReadIndirectRegisters(std::span<const std::uint32_t>(submission.commands).subspan(cursor, Pm4::PacketWords(header))));
        } catch (const std::exception& error) {
            throw std::runtime_error("AGC driver: " + Pm4::Name(header) + " at DWORD " + std::to_string(cursor) + ": " + error.what());
        }
    }
}

void Driver::waitForFlipRoom(const Submission& submission) {
    ScanPackets(submission, [&](std::size_t cursor) {
        if (submission.commands[cursor] != FlipPacketHeader) return true;
        std::shared_ptr<IVideoOutput> output;
        {
            std::lock_guard lock(mutex);
            const auto found = outputs.find(submission.commands[cursor + 1]);
            require(found != outputs.end(), "flip references an unregistered video output");
            output = found->second;
        }
        output->WaitForFlipRoom();
        return true;
    });
}

void Driver::waitForSubmissionRoom(std::unique_lock<std::mutex>& lock) {
    static const std::uint64_t ahead = [] {
        const char* text = std::getenv("APS5_SUBMIT_AHEAD");
        return text != nullptr ? std::strtoull(text, nullptr, 0) : std::uint64_t{12};
    }();
    static const std::uint64_t aheadAll = [] {
        const char* text = std::getenv("APS5_SUBMIT_AHEAD_ALL");
        return text != nullptr ? std::strtoull(text, nullptr, 0) : std::uint64_t{36};
    }();
    if ((ahead == 0 && aheadAll == 0) || onWorkerThread()) return;
    const auto oldestGraphics = [&] {
        std::uint64_t oldest = queue0ExecutingSerial;
        if (!queue0Deferred.empty()) oldest = oldest == 0 ? *queue0Deferred.begin() : std::min(oldest, *queue0Deferred.begin());
        if (const auto found = workers.find(0); found != workers.end() && !found->second.pending.empty()) {
            const auto front = found->second.pending.front().serial;
            oldest = oldest == 0 ? front : std::min(oldest, front);
        }
        return oldest;
    };
    const auto oldestAny = [&] { return accepted > completed ? completed + 1 : std::uint64_t{0}; };
    const auto graphicsFull = [&] { return submissionRoom.GraphicsFull(ahead, accepted, oldestGraphics()); };
    const auto anyFull = [&] { return submissionRoom.AnyFull(aheadAll, accepted, oldestAny()); };
    const auto full = [&] { return graphicsFull() || anyFull(); };
    if (!full()) return;
    const auto graphicsBlocker = [&] { return graphicsFull() ? oldestGraphics() : std::uint64_t{0}; };
    const auto anyBlocker = [&] { return anyFull() ? oldestAny() : std::uint64_t{0}; };
    SubmissionRoomWait wait(graphicsBlocker(), anyBlocker(), std::chrono::steady_clock::now());
    const auto released = [&] {
        if (!full() || failure != nullptr || stopping.load(std::memory_order_acquire) || shutdownToken.stop_requested() || parkedOnTitle()) return true;
        wait.Expire(submissionRoom, graphicsBlocker(), anyBlocker(), std::chrono::steady_clock::now());
        return !full();
    };
    ++idleWaiters;
    while (!released()) changed.wait_for(lock, std::chrono::microseconds(200));
    --idleWaiters;
}

bool Driver::awaitsTitle(std::uint64_t awaited) const {
    return runningWorkers.load(std::memory_order_acquire) == 0 && orderHolders.load(std::memory_order_acquire) == 0 && !completionsPending() && !Graphics::Recorder::SnapshotWriteOverlaps(awaited, 4);
}

std::optional<Driver::AwaitedFields> Driver::readAwaited(const AwaitedSlot& slot, std::uint64_t awaited) {
    const auto generation = slot.generation.load(std::memory_order_acquire);
    const auto address = slot.address.load(std::memory_order_acquire);
    if (address == 0 || (awaited != 0 && address != awaited)) return std::nullopt;
    const auto shape = slot.shape.load(std::memory_order_acquire);
    const auto reference = slot.reference.load(std::memory_order_acquire);
    const auto mask = slot.mask.load(std::memory_order_acquire);
    return AwaitedFields{address, reference, mask, shape, generation};
}

bool Driver::awaitedUnchanged(const AwaitedSlot& slot, const AwaitedFields& fields) {
    return slot.generation.load(std::memory_order_acquire) == fields.generation && slot.address.load(std::memory_order_acquire) == fields.address;
}

bool Driver::awaitedSatisfied(const AwaitedFields& fields) {
    const auto bytes = static_cast<std::uint32_t>(fields.shape >> 32u);
    if (bytes == 0) return (Pm4::LoadLabel(fields.address, 4) & Pm4::RewindValid) != 0;
    return Pm4::WaitCompares(static_cast<std::uint32_t>(fields.shape), fields.reference, fields.mask, Pm4::LoadLabel(fields.address, bytes == 8 ? 8 : 4));
}

std::optional<Driver::AwaitedFields> Driver::blockedOn(const AwaitedSlot& slot, std::uint64_t awaited) {
    const auto fields = readAwaited(slot, awaited);
    if (!fields) return std::nullopt;
    const bool satisfied = awaitedSatisfied(*fields);
    if (!awaitedUnchanged(slot, *fields) || satisfied) return std::nullopt;
    return fields;
}

bool Driver::stillAwaited(const AwaitedSlot& slot, std::uint64_t awaited) {
    return blockedOn(slot, awaited).has_value();
}

bool Driver::slotsHeldStill(std::span<const HeldSlot> held) const {
    if (runningWorkers.load(std::memory_order_seq_cst) != 0) return false;
    return std::all_of(held.begin(), held.end(), [](const HeldSlot& slot) { return awaitedUnchanged(*slot.first, slot.second); });
}

bool Driver::parkedOnTitle(std::optional<std::uint32_t> releasing) const {
    if (!queue0Uncommitted.empty() || DrawPipeline::Queue0().Busy() || DrawFinisher::Busy() || Graphics::Recorder::QueuedLabelsPending()) return false;
    std::array<HeldSlot, std::tuple_size_v<decltype(awaitedSlots)>> held{};
    std::size_t count = 0;
    for (const auto& [queue, worker] : workers) {
        const auto& slot = awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1];
        const auto awaited = slot.address.load(std::memory_order_acquire);
        if (awaited == 0) {
            if (!worker.pending.empty()) return false;
            continue;
        }
        if (!awaitsTitle(awaited)) return false;
        const auto fields = releasing == queue ? readAwaited(slot, awaited) : blockedOn(slot, awaited);
        if (!fields) return false;
        held[count++] = {&slot, *fields};
    }
    return count != 0 && slotsHeldStill(std::span<const HeldSlot>(held.data(), count));
}

bool Driver::submissionPaced() const {
    if (!queue0Uncommitted.empty() || DrawPipeline::Queue0().Busy() || DrawFinisher::Busy() || Graphics::Recorder::QueuedLabelsPending()) return false;
    const auto q0 = workers.find(0);
    if (q0 != workers.end()) {
        if (!q0->second.pending.empty() || queue0Executing != 0) return false;
    }
    for (const auto& [queue, worker] : workers) {
        if (queue == 0) continue;
        const auto& slot = awaitedSlots[queue - 0x20 + 1];
        const auto awaited = slot.address.load(std::memory_order_acquire);
        if (awaited == 0) {
            if (!worker.pending.empty() || worker.executingWaitFree != 0 || worker.executingWaits) return false;
        } else {
            if (!awaitsTitle(awaited) || !stillAwaited(slot, awaited)) return false;
        }
    }
    return true;
}

Driver::ParkPoint& Driver::parkPoint() {
    static thread_local ParkPoint point;
    return point;
}

Driver::ParkResume Driver::resumeAt(const Submission& submission, std::optional<std::size_t> parked) {
    const auto refuse = [&](std::uint64_t reason) { return ParkResume{0, reason, submission.serial, 0, 0}; };
    const auto cursor = parked.value_or(0);
    if (submission.rootUnread) return refuse(ParkWithUnreadCommands);
    if (submission.suspend || submission.source == nullptr) return refuse(ParkWithoutGuestCommands);
    if (parked && submission.directWords != std::numeric_limits<std::size_t>::max()) return refuse(ParkInsideIndirect);
    if (submission.registerLists.size() != 0) return refuse(ParkWithRegisterLists);
    if (submission.heldAtSubmit.lower_bound(cursor) != submission.heldAtSubmit.end()) return refuse(ParkWithAcceptedWait);
    if (parked && (!KeepsQueueState(std::span(submission.commands).first(cursor)) || !RewindPrefixesKeepQueueState(submission.rewindParent))) return refuse(ParkAfterQueueState);
    bool hasReplayWait = false;
    ScanPackets(submission, [&](std::size_t at) {
        if (at < cursor || (parked && at == cursor)) return true;
        const auto header = submission.commands[at];
        const auto opcode = (header >> 8u) & 0xffu;
        hasReplayWait = (header >> 30u) == 3u && (opcode == 0x3cu || opcode == 0x93u) &&
                        Pm4::PacketWords(header) >= 7 && ((submission.commands[at + 1] >> 4u) & 3u) == 1u;
        return !hasReplayWait;
    });
    if (hasReplayWait) return refuse(ParkWithReplayWait);
    for (auto flip = submission.flips.lower_bound(cursor); flip != submission.flips.end(); ++flip) {
        if (EopRelease(std::span(submission.commands).subspan(flip->first))) return refuse(ParkBeforeReservedFlip);
    }
    if (!parked && submission.flips.empty()) {
        const bool onlyReplay = submission.root == nullptr && registeredReadable(reinterpret_cast<std::uint64_t>(submission.source), submission.sourceWords * sizeof(std::uint32_t));
        const bool onlyLive = submission.root != nullptr && onlyLiveQueueReadsAgain(submission.root, submission.rootWords, submission.rootCopiedAt, submission.rootCopiedUnderWrite);
        if (onlyReplay || onlyLive) return refuse(ParkWithCommandsReadAgain);
    }
    if (!parked && std::ranges::any_of(submission.indirectSegments, [](const Submission::IndirectSegment& segment) {
            return onlyLiveQueueReadsAgain(segment.target, segment.words, segment.copiedAt, segment.copiedUnderWrite);
        })) return refuse(ParkWithCommandsReadAgain);
    const auto direct = submission.directWords != std::numeric_limits<std::size_t>::max() ? submission.directWords : submission.commands.size() - (submission.rewindTail != nullptr ? 1 : 0);
    const auto copied = std::span(submission.commands).subspan(cursor, direct - cursor);
    return {reinterpret_cast<std::uint64_t>(submission.source + cursor), submission.sourceWords - cursor, submission.serial, copied.size(), WordsHash(copied)};
}

Driver::ParkResume Driver::resumeAtRewind(const Submission& stalled) {
    if (!stalled.rewindReturns.empty()) return {0, ParkInsideIndirect, stalled.serial, 0, 0};
    const auto commands = std::span(stalled.commands);
    if (!RewindPrefixesKeepQueueState(&stalled)) return {0, ParkAfterQueueState, stalled.serial, 0, 0};
    return {reinterpret_cast<std::uint64_t>(stalled.rewindTail - 2), stalled.rewindWords + 2, stalled.serial, 1, WordsHash(commands.subspan(commands.size() - 2, 1))};
}

const char* Driver::describeParkRefusal(std::uint64_t reason) {
    if (reason == ParkInsideIndirect) return "inside an indirect buffer, behind a REWIND that returns into one, or before copied indirect commands";
    if (reason == ParkWithRegisterLists) return "in a submission with a cached indirect register list";
    if (reason == ParkBeforeReservedFlip) return "ahead of the reserved EOP flip it releases";
    if (reason == ParkWithoutGuestCommands) return "with no command buffer in guest memory (a suspend point, a CPU flip or an empty submission)";
    if (reason == ParkAfterQueueState) return "after packets of its submission that set queue state or are not known to leave it unchanged, which a submit resumed at the wait would not run";
    if (reason == ParkWordsChanged) return "on command words that guest memory no longer holds as the driver read them";
    if (reason == ParkWithAcceptedWait) return "with a wait already satisfied when the submission was accepted";
    if (reason == ParkWithPriorQueueState) return "with queue state left by earlier submissions";
    if (reason == ParkWithReplayWait) return "with a memory wait whose acceptance decision could change in replay";
    if (reason == ParkOnUnregisteredOutput) return "ahead of a flip or rendering wait for a video output that was unregistered after the submission was accepted, which a replayed submit would refuse";
    if (reason == ParkWithUnreadCommands) return "with commands the driver could not read when it was submitted and reads once its queue reaches them";
    if (reason == ParkWithCommandsReadAgain) return "with commands that GPU or driver work may have written since the driver read them, or that only one of the driver and a replay reads again when the queue reaches them";
    return "at a wait landed before a guest read";
}

std::string Driver::DescribeBusy() {
    std::lock_guard lock(mutex);
    char text[224];
    std::snprintf(text, sizeof(text), "%llu of %llu accepted submissions completed", static_cast<unsigned long long>(completed), static_cast<unsigned long long>(accepted));
    std::string report = text;
    for (const auto& [queue, worker] : workers) {
        const auto fields = readAwaited(awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1], 0);
        if (!fields && worker.pending.empty()) continue;
        if (fields) {
            std::snprintf(text, sizeof(text), "; queue 0x%x parked on the %s at 0x%llx, which %s, with %zu queued", queue, (fields->shape >> 32u) == 0 ? "REWIND" : "WAIT_REG_MEM", static_cast<unsigned long long>(fields->address),
                          awaitsTitle(fields->address) ? "only the title stores" : "GPU work in flight may still store", worker.pending.size());
        } else {
            std::snprintf(text, sizeof(text), "; queue 0x%x not parked, with %zu queued", queue, worker.pending.size());
        }
        report += text;
    }
    if (const auto running = runningWorkers.load(std::memory_order_acquire); running != 0) {
        std::snprintf(text, sizeof(text), "; %u queue workers running", running);
        report += text;
    }
    if (!queue0Uncommitted.empty() || DrawPipeline::Queue0().Busy() || DrawFinisher::Busy() || Graphics::Recorder::QueuedLabelsPending()) report += "; queued draws or label writes not committed yet";
    return report;
}

bool Driver::ParkedSubmissions(std::vector<ParkedSubmission>& parked, std::vector<std::uint64_t>& finishedAhead, std::string& refusal) {
    std::lock_guard lock(mutex);
    parked.clear();
    finishedAhead.clear();
    if (!captureHold.load(std::memory_order_relaxed)) {
        refusal = "the queue workers are not held at a settled boundary";
        return false;
    }
    finishedAhead.assign(completedOutOfOrder.begin(), completedOutOfOrder.end());
    std::vector<ParkedSubmission> ordered;
    char text[384];
    const auto refuse = [&](std::uint32_t queue, std::uint64_t awaited, std::uint64_t reason, const char* which) {
        std::snprintf(text, sizeof(text), "%s of queue 0x%x, parked on 0x%llx, cannot be resumed by a replay: it waits %s", which, queue, static_cast<unsigned long long>(awaited), describeParkRefusal(reason));
        refusal = text;
        return false;
    };
    const auto namesUnregisteredOutput = [&](const Submission& submission, std::optional<std::size_t> parkedAt) {
        const auto cursor = parkedAt.value_or(0);
        bool missing = false;
        ScanPackets(submission, [&](std::size_t at) {
            if (at < cursor || (parkedAt && at == cursor)) return true;
            const auto header = submission.commands[at];
            missing = (header == FlipPacketHeader || header == RenderingWaitPacketHeader) && at + 1 < submission.commands.size() && !outputs.contains(submission.commands[at + 1]);
            return !missing;
        });
        return missing;
    };
    const auto changed = [](const ParkResume& resume) {
        if (resume.copied == 0) return false;
        const auto* const words = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(resume.address));
        return !GuestMemory::Accessible(words, resume.copied * sizeof(std::uint32_t)) || WordsHash(std::span(words, resume.copied)) != resume.hash;
    };
    for (const auto& [queue, worker] : workers) {
        const auto& slot = awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1];
        const auto awaited = slot.address.load(std::memory_order_acquire);
        if (awaited == 0) {
            if (worker.pending.empty()) continue;
            std::snprintf(text, sizeof(text), "queue 0x%x has %zu submissions queued but is not parked on a wait", queue, worker.pending.size());
            refusal = text;
            return false;
        }
        const auto fields = blockedOn(slot, awaited);
        if (!fields) {
            std::snprintf(text, sizeof(text), "the wait of queue 0x%x at 0x%llx was released or satisfied", queue, static_cast<unsigned long long>(awaited));
            refusal = text;
            return false;
        }
        const auto& point = slot.park;
        if (point.submission == nullptr) return refuse(queue, awaited, 0, "the submission");
        const auto resume = point.rewind ? resumeAtRewind(*point.submission) : resumeAt(*point.submission, point.cursor);
        if (resume.address == 0) return refuse(queue, awaited, resume.words, "the submission");
        if (changed(resume)) return refuse(queue, awaited, ParkWordsChanged, "the submission");
        if (!point.rewind && namesUnregisteredOutput(*point.submission, point.cursor)) return refuse(queue, awaited, ParkOnUnregisteredOutput, "the submission");
        ParkedSubmission item{queue, resume.address, resume.words, resume.serial, fields->generation, {}};
        item.wait = {fields->address, fields->reference, fields->mask, static_cast<std::uint32_t>(fields->shape), static_cast<std::uint32_t>(fields->shape >> 32u)};
        if (resume.copied != 0) item.commands.push_back({resume.address, resume.copied * sizeof(std::uint32_t), resume.hash});
        ordered.push_back(std::move(item));
        for (const auto& pending : worker.pending) {
            const auto queued = resumeAt(pending, std::nullopt);
            if (queued.address == 0) return refuse(queue, awaited, queued.words, "a submission queued behind the one");
            if (changed(queued)) return refuse(queue, awaited, ParkWordsChanged, "a submission queued behind the one");
            if (namesUnregisteredOutput(pending, std::nullopt)) return refuse(queue, awaited, ParkOnUnregisteredOutput, "a submission queued behind the one");
            ParkedSubmission item{queue, queued.address, queued.words, queued.serial, 0, {}};
            if (pending.directWords != std::numeric_limits<std::size_t>::max()) {
                try {
                    Submission observed{};
                    observed.captureCommands = &item.commands;
                    copyCommands(observed, pending.source, pending.sourceWords);
                    const bool sameTargets = std::ranges::equal(observed.indirectSegments, pending.indirectSegments, [](const auto& a, const auto& b) {
                        return a.start == b.start && a.target == b.target && a.words == b.words;
                    });
                    const bool sameReturns = std::ranges::equal(observed.rewindReturns, pending.rewindReturns, [](const auto& a, const auto& b) {
                        return a.origin == b.origin && *a.words == *b.words;
                    });
                    if (observed.commands != pending.commands || observed.conditionalEnds != pending.conditionalEnds || !sameTargets ||
                        observed.rewindTail != pending.rewindTail || observed.rewindWords != pending.rewindWords || !sameReturns) {
                        return refuse(queue, awaited, ParkWordsChanged, "a submission queued behind the one");
                    }
                } catch (const std::exception&) {
                    return refuse(queue, awaited, ParkWordsChanged, "a submission queued behind the one");
                }
            } else if (queued.copied != 0) {
                item.commands.push_back({queued.address, queued.copied * sizeof(std::uint32_t), queued.hash});
                if (pending.rewindTail != nullptr) {
                    const auto* const control = pending.rewindTail - 1;
                    if (!GuestMemory::Accessible(control, sizeof(*control))) return refuse(queue, awaited, ParkWordsChanged, "a submission queued behind the one");
                    const auto address = reinterpret_cast<std::uint64_t>(control);
                    const auto value = static_cast<std::uint32_t>(Pm4::LoadLabel(address, sizeof(*control)));
                    item.commands.push_back({address, sizeof(value), CaptureCommandRange::Hash(std::as_bytes(std::span(&value, 1)))});
                }
            }
            ordered.push_back(std::move(item));
        }
    }
    if (completed < accepted && runningWorkers.load(std::memory_order_seq_cst) != 0) {
        refusal = "a queue worker passed its wait while the boundary was held";
        return false;
    }
    if (!ordered.empty()) {
        for (const auto& [queue, state] : queues) {
            if (HasInitialQueueState(state)) continue;
            const auto item = std::ranges::find(ordered, queue, &ParkedSubmission::queue);
            if (item != ordered.end()) return refuse(queue, item->wait.address, ParkWithPriorQueueState, "the submission");
            if (queue == 0 && resetGraphics) continue;
            std::snprintf(text, sizeof(text), "idle queue 0x%x retains queue state left by earlier submissions", queue);
            refusal = text;
            return false;
        }
    }
    if (ordered.size() + finishedAhead.size() != accepted - completed) {
        std::snprintf(text, sizeof(text), "%llu submissions are in flight but %zu wait on a parked queue", static_cast<unsigned long long>(accepted - completed - finishedAhead.size()), ordered.size());
        refusal = text;
        return false;
    }
    std::ranges::sort(ordered, {}, &ParkedSubmission::serial);
    parked = std::move(ordered);
    return true;
}

void Driver::noteAwaitingTitle(std::uint32_t queue, std::uint64_t awaited) {
    if (queue != 0 || flipHolders.load(std::memory_order_acquire) == 0 || queue0AwaitsTitle.load(std::memory_order_acquire) || !awaitsTitle(awaited)) return;
    std::lock_guard lock(mutex);
    queue0AwaitsTitle.store(true, std::memory_order_release);
    changed.notify_all();
}

bool Driver::holdFlipBehindWorker(const Submission& submission, bool cpuFlip) {
    if (submission.queue != 0 || onWorkerThread()) return false;
    bool candidate = false;
    ScanPackets(submission, [&](std::size_t cursor) {
        const auto words = std::span(submission.commands).subspan(cursor);
        candidate = words[0] == FlipPacketHeader || EopRelease(words);
        return !candidate;
    });
    if (!candidate) return false;
    std::unique_lock lock(mutex);
    bool flips = false;
    ScanPackets(submission, [&](std::size_t cursor) {
        const auto words = std::span(submission.commands).subspan(cursor);
        flips = words[0] == FlipPacketHeader || (EopRelease(words) && eopFlips.contains(words[7]));
        return !flips;
    });
    if (!flips) return false;
    flipHolders.fetch_add(1, std::memory_order_acq_rel);
    changed.wait(lock, [&] { return failure != nullptr || stopping.load(std::memory_order_acquire) || shutdownToken.stop_requested() || flipsAhead.load(std::memory_order_acquire) == 0 || queue0AwaitsTitle.load(std::memory_order_acquire); });
    flipHolders.fetch_sub(1, std::memory_order_acq_rel);
    return !cpuFlip && !(failure != nullptr || stopping.load(std::memory_order_acquire) || shutdownToken.stop_requested()) && flipsAhead.load(std::memory_order_acquire) == 0;
}

bool Driver::flipWorkDone(const std::shared_ptr<FlipWork>& work) {
    if (work == nullptr) return true;
    if (!work->finished || !flipWorkDone(work->previous)) return false;
    if (work->previous != nullptr) {
        work->serial = std::max(work->serial, work->previous->serial);
        work->previous.reset();
    }
    return true;
}

void Driver::holdFlipBehindWork(const std::shared_ptr<FlipWork>& earlier) {
    if (earlier == nullptr) return;
    std::unique_lock lock(mutex);
    flipHolders.fetch_add(1, std::memory_order_acq_rel);
    changed.wait(lock, [&] { return failure != nullptr || stopping.load(std::memory_order_acquire) || shutdownToken.stop_requested() || flipWorkDone(earlier) || queue0AwaitsTitle.load(std::memory_order_acquire); });
    flipHolders.fetch_sub(1, std::memory_order_acq_rel);
    if (failure != nullptr || stopping.load(std::memory_order_acquire) || shutdownToken.stop_requested() || !flipWorkDone(earlier)) return;
    const auto workSerial = earlier->serial;
    lock.unlock();
    waitFlipWork(workSerial);
}

void Driver::waitFlipWork(std::uint64_t workSerial) {
    waitRecordedWork(device.Load(), workSerial);
}

void Driver::waitRecordedWork(std::shared_ptr<VulkanDevice> localDevice, std::uint64_t workSerial) {
    if (localDevice == nullptr || workSerial == 0) return;
    if (localDevice->CanWaitUnlocked()) {
        try {
            localDevice->WaitRecorded(workSerial);
        } catch (...) {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Wait);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            localDevice.reset();
            throw;
        }
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Wait);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        localDevice->ReapRecorded(workSerial);
        localDevice.reset();
        return;
    }
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Wait);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    localDevice->WaitIdle();
    localDevice.reset();
}

void Driver::releaseFlipHold() {
    std::lock_guard lock(mutex);
    flipsAhead.fetch_sub(1, std::memory_order_acq_rel);
    if (flipHolders.load(std::memory_order_acquire) != 0) changed.notify_all();
}

void Driver::beginFlipReady(std::uint32_t handle) {
    std::lock_guard lock(mutex);
    ++flipsReadying[handle];
}

void Driver::endFlipReady(std::uint32_t handle) {
    std::lock_guard lock(mutex);
    const auto found = flipsReadying.find(handle);
    if (found != flipsReadying.end() && --found->second == 0) flipsReadying.erase(found);
}

void Driver::finishFlipWork(const std::shared_ptr<FlipWork>& work, std::uint64_t workSerial) {
    GuestMemory::NoteGuestSignal();
    std::lock_guard lock(mutex);
    if (work != nullptr) {
        work->serial = std::max(work->serial, workSerial);
        work->finished = true;
        flipWorkDone(work);
    }
    if (flipHolders.load(std::memory_order_acquire) != 0) changed.notify_all();
}

namespace {

class ClosedOutputFlip final : public IFlipRequest {
public:
    void GpuReady(const std::shared_ptr<FrameTiming>&) override {}
    void Fail(std::exception_ptr) noexcept override {}
};

class ClosedOutputWait final : public IRenderingWait {
public:
    void Wait() override {}
};

}

void Driver::reserveOutputs(Submission& submission, const std::map<std::uint32_t, std::shared_ptr<IVideoOutput>>* submittedTo, const Submission::PreparedWaits* atSubmit) {
    const auto closedSince = [&](std::uint32_t handle) {
        if (submittedTo == nullptr) return false;
        const auto before = submittedTo->find(handle);
        if (before == submittedTo->end()) return false;
        const auto now = outputs.find(handle);
        return now == outputs.end() || now->second != before->second;
    };
    std::set<std::uint32_t> eopTokens;
    const auto capture = [&](const std::pair<std::uint32_t, std::uint32_t>& target) -> std::shared_ptr<IRenderingWait> {
        if (closedSince(target.first)) return std::make_shared<ClosedOutputWait>();
        if (atSubmit != nullptr) {
            if (const auto prepared = atSubmit->find(target); prepared != atSubmit->end()) return prepared->second;
            require(!flippedLater(workers.at(submission.queue).pending, target), "a rendering wait first read after its submission names a buffer a later submission flips");
        }
        const auto output = outputs.find(target.first);
        require(output != outputs.end(), "rendering wait references an unregistered video output");
        return output->second->CaptureRenderingWait(target.second);
    };
    const auto prepareWaits = [&] {
        Submission::PreparedWaits waits;
        for (const auto& target : renderingWaitTargets) {
            if (!outputs.contains(target.first) && !closedSince(target.first) && (atSubmit == nullptr || !atSubmit->contains(target))) continue;
            try {
                if (auto wait = capture(target)) waits.emplace(target, std::move(wait));
            } catch (const std::exception&) {
            }
        }
        return waits;
    };
    const auto prepare = [&](Submission::IndirectSegment& segment) { segment.waits = std::make_shared<const Submission::PreparedWaits>(prepareWaits()); };
    std::size_t nextSegment = 0;
    ScanPackets(submission, [&](std::size_t cursor) {
        while (nextSegment < submission.indirectSegments.size() && submission.indirectSegments[nextSegment].start <= cursor) prepare(submission.indirectSegments[nextSegment++]);
        const auto* words = submission.commands.data() + cursor;
        if (words[0] == RenderingWaitPacketHeader) {
            auto wait = capture({words[1], words[2]});
            require(wait != nullptr, "video output returned a null rendering wait");
            submission.renderingWaits.emplace(cursor, std::move(wait));
            renderingWaitTargets.emplace(words[1], words[2]);
        }
        if (EopRelease(std::span(submission.commands).subspan(cursor))) {
            const auto token = words[7];
            const auto flip = eopFlips.find(token);
            if (flip != eopFlips.end()) {
                require(submission.queue == 0, "EOP flips on async queues are not implemented");
                require(eopTokens.insert(token).second, "EOP flip token repeated in a submission");
                submission.flips.emplace(cursor, flip->second.request);
                submission.flipHandles.emplace(cursor, flip->second.info.handle);
            }
        }
        noteHeldAtSubmit(submission, cursor);
        if (words[0] == FlipPacketHeader && closedSince(words[1])) {
            submission.flips.emplace(cursor, std::make_shared<ClosedOutputFlip>());
            submission.flipHandles.emplace(cursor, words[1]);
        } else if (words[0] == FlipPacketHeader) {
            const auto output = outputs.find(words[1]);
            require(output != outputs.end(), "flip references an unregistered video output");
            const FlipInfo info{words[1], std::bit_cast<std::int32_t>(words[2]), words[3], std::bit_cast<std::int64_t>(static_cast<std::uint64_t>(words[4]) | (static_cast<std::uint64_t>(words[5]) << 32u))};
            auto request = output->second->Reserve(info);
            require(request != nullptr, "video output returned a null flip reservation");
            submission.flips.emplace(cursor, std::move(request));
            submission.flipHandles.emplace(cursor, words[1]);
        }
        return true;
    });
    while (nextSegment < submission.indirectSegments.size() && submission.indirectSegments[nextSegment].start < submission.commands.size()) prepare(submission.indirectSegments[nextSegment++]);
    if (submission.root != nullptr && submission.flips.empty()) submission.rootWaits = prepareWaits();
    for (const auto token : eopTokens) eopFlips.erase(token);
}

namespace {

std::vector<std::uint64_t> BoundGraphicsPrograms(const Submission& submission) {
    constexpr std::array<std::uint32_t, 6> programRegisters{0x008u, 0x048u, 0x088u, 0x0c8u, 0x108u, 0x148u};
    static std::array<std::atomic<std::uint32_t>, programRegisters.size()> lastHigh{};
    std::array<std::optional<std::uint32_t>, programRegisters.size()> low{};
    std::array<bool, programRegisters.size()> written{};
    std::vector<std::uint64_t> programs;
    const auto note = [&](std::uint32_t offset, std::uint32_t value) {
        for (std::size_t program = 0; program < programRegisters.size(); ++program) {
            if (offset == programRegisters[program] + 1u) lastHigh[program].store(value & 0xffu, std::memory_order_relaxed);
            else if (offset == programRegisters[program]) low[program] = value;
            else continue;
            written[program] = true;
        }
    };
    const auto flush = [&] {
        for (std::size_t program = 0; program < programRegisters.size(); ++program) {
            if (!written[program] || !low[program]) continue;
            written[program] = false;
            programs.push_back((static_cast<std::uint64_t>(*low[program]) << 8u) | (static_cast<std::uint64_t>(lastHigh[program].load(std::memory_order_relaxed)) << 40u));
        }
    };
    const auto& commands = submission.commands;
    for (std::size_t cursor = 0; cursor < commands.size();) {
        const auto header = commands[cursor];
        const auto count = Pm4::PacketWords(header);
        if (cursor + count > commands.size()) break;
        const auto packet = std::span(commands).subspan(cursor, count);
        const auto opcode = (header >> 8u) & 0xffu;
        if (!Pm4::FillerPacket(header) && opcode == 0x76 && count > 2 && !Pm4::IsTagMarker(packet)) {
            for (std::size_t index = 2; index < count; ++index) note((packet[1] & ~0x70000000u) + static_cast<std::uint32_t>(index - 2), packet[index]);
        } else if (!Pm4::FillerPacket(header) && opcode == 0x63) {
            if (const auto* found = submission.registerLists.find(cursor); found != nullptr) {
                for (std::size_t index = 0; index + 1 < found->size(); index += 2) note((*found)[index] & ~0x70000000u, (*found)[index + 1]);
            }
        }
        flush();
        cursor += count;
    }
    std::ranges::sort(programs);
    programs.erase(std::ranges::unique(programs).begin(), programs.end());
    return programs;
}

}

void Driver::executeRewindTail(Submission& stalled) {
    PerformanceTimer timing("Driver.Rewind");
    static const bool ring = ReadSubmissionRingSettings();
    if (ring) PrepareSubmissionRing(stalled.queue);
    std::atomic_ref<std::uint32_t> control(*const_cast<std::uint32_t*>(stalled.rewindTail - 1));
    if ((control.load(std::memory_order_acquire) & Pm4::RewindValid) == 0) {
        noteRewindWaitFields(stalled.queue);
        const ParkPointScope resumable({&stalled, 0, true});
        noteWaitBlocked(stalled.queue, reinterpret_cast<std::uint64_t>(stalled.rewindTail - 1), true);
        struct BlockedWait {
            Driver& driver;
            std::uint32_t queue;
            ~BlockedWait() { driver.noteWaitBlocked(queue, 0, false); }
        } blocked{*this, stalled.queue};
        StallWatch stall(stalled.queue);
        while ((control.load(std::memory_order_acquire) & Pm4::RewindValid) == 0) {
            CheckFailure();
            checkStopping();
            noteAwaitingTitle(stalled.queue, reinterpret_cast<std::uint64_t>(stalled.rewindTail - 1));
            stall.Check("REWIND at", reinterpret_cast<std::uint64_t>(stalled.rewindTail - 1));
            if (stalled.queue == 0 && completionsPending()) reapCompletionLabels();
            PollSleep();
        }
        if (auto* const recorder = FrameRecorder::Active()) recorder->RewindReleased(stalled.queue);
    }
    executeCommandsAt(stalled, timing);
}

bool Driver::queueBusy(std::uint32_t queue) {
    std::lock_guard lock(mutex);
    const auto worker = workers.find(queue);
    return worker != workers.end() && (worker->second.executing || !worker->second.pending.empty());
}

bool Driver::prepareRootWaits(Submission& submission, const Submission& current) {
    bool ordered = true;
    std::lock_guard lock(mutex);
    ScanPackets(current, [&](std::size_t cursor) {
        const auto* words = current.commands.data() + cursor;
        if (words[0] != RenderingWaitPacketHeader) return true;
        const std::pair<std::uint32_t, std::uint32_t> target{words[1], words[2]};
        const auto output = outputs.find(target.first);
        if (output == outputs.end() || submission.rootWaits.contains(target)) return true;
        ordered = !flippedLater(workers.at(submission.queue).pending, target);
        if (ordered) submission.rootWaits.emplace(target, output->second->CaptureRenderingWait(target.second));
        else renderingWaitTargets.insert(target);
        return ordered;
    });
    if (ordered) return true;
    static std::atomic<int> reported{0};
    if (reported.fetch_add(1, std::memory_order_relaxed) < 8) std::fprintf(stderr, "[gpu] command buffer %p (%zu dwords) changed since its submission but runs as copied: its new rendering wait names a buffer a later submission flips\n", static_cast<const void*>(submission.root), submission.rootWords);
    return false;
}

bool Driver::rootRewritten(Submission& submission) {
    const auto address = reinterpret_cast<std::uint64_t>(submission.root);
    const auto bytes = submission.rootWords * sizeof(std::uint32_t);
    if (!GuestMemory::Accessible(submission.root, bytes) || !settleStoresOver(submission.queue, address, bytes, submission.rootCopiedAt, submission.rootCopiedUnderWrite)) return false;
    GuestMemory::FlushGpuWrites(address, bytes);
    Submission current{};
    current.queue = submission.queue;
    try {
        copyCommands(current, submission.root, submission.rootWords);
    } catch (const std::exception&) {
        return true;
    }
    const auto compared = static_cast<std::ptrdiff_t>(current.commands.size() - (current.rewindTail != nullptr ? 1u : 0u));
    if (current.rewindTail == submission.rewindTail && current.commands.size() == submission.commands.size() && std::equal(current.commands.begin(), current.commands.begin() + compared, submission.commands.begin())) return false;
    if (!submission.flips.empty()) return true;
    try {
        validate(current, submission.root, false);
    } catch (const std::exception&) {
        return true;
    }
    return prepareRootWaits(submission, current);
}

bool Driver::executeRewrittenRoot(Submission& submission) {
    if (submission.root == nullptr) return false;
    if (submission.rootUnread) {
        const auto bytes = submission.rootWords * sizeof(std::uint32_t);
        GuestMemory::CheckRange(submission.root, bytes, alignof(std::uint32_t));
        static_cast<void>(settleStoresOver(submission.queue, reinterpret_cast<std::uint64_t>(submission.root), bytes, submission.rootCopiedAt, submission.rootCopiedUnderWrite));
    } else if (!rootRewritten(submission)) {
        return false;
    }
    if (!submission.flips.empty()) {
        static std::atomic<int> reported{0};
        if (reported.fetch_add(1, std::memory_order_relaxed) < 8) std::fprintf(stderr, "[gpu] command buffer %p (%zu dwords) with a flip changed since its submission but runs as copied\n", static_cast<const void*>(submission.root), submission.rootWords);
        return false;
    }
    PerformanceTimer timing("Driver.RewrittenCommands");
    if (submission.rewindTail != nullptr) noteTailRead(submission.rewindTail, submission.queue, nullptr);
    Submission source{};
    source.queue = submission.queue;
    source.serial = submission.serial;
    source.rewindTail = submission.root;
    source.rewindWords = submission.rootWords;
    GuestMemory::FlushGpuWrites(reinterpret_cast<std::uint64_t>(submission.root), submission.rootWords * sizeof(std::uint32_t));
    source.labelWrites = std::move(submission.labelWrites);
    source.rootWaits = std::move(submission.rootWaits);
    source.progress = submission.progress;
    executeCommandsAt(source, timing, true);
    submission.labelWrites = std::move(source.labelWrites);
    submission.rewindTail = source.rewindTail;
    return true;
}

void Driver::executeCommandsAt(Submission& stalled, PerformanceTimer& timing, bool rewritten) {
    static const bool ring = ReadSubmissionRingSettings();
    Submission tail{};
    tail.queue = stalled.queue;
    tail.rewindParent = rewritten ? nullptr : &stalled;
    if (APS5_ENABLE_TIMING_LOG) tail.receivedAt = std::chrono::steady_clock::now();
    auto& released = releasedTails();
    if (!released.empty() && released.front() == stalled.rewindTail - 1) {
        released.pop_front();
        tail.enqueuedAt = lastEpochBump();
    } else {
        released.clear();
        tail.enqueuedAt = std::chrono::steady_clock::now();
    }
    copyRewindTail(tail, stalled.rewindTail, stalled.rewindWords, stalled.rewindReturns);
    noteTailRead(stalled.rewindTail, tail.queue, tail.rewindTail);
    if (APS5_ENABLE_TIMING_LOG) tail.copiedAt = std::chrono::steady_clock::now();
    validate(tail, stalled.rewindTail);
    readRegisterLists(tail);
    noteCensusCommands(tail);
    const auto ledgerHits = LabelLedgerEnabled() ? LedgerScan(tail.commands) : std::vector<LabelLedgerHit>{};
    std::vector<std::size_t> ledgerFlips;
    const auto scan = ReferencedPrograms(tail.commands, tail.registerLists);
    std::shared_ptr<const ShaderRegistry> registry;
    {
        std::lock_guard lock(mutex);
        registry = shaders;
    }
    if (registry != nullptr) AwaitReferencedPreparations(*registry, scan.addresses);
    if (LibraryPrebuildsWaiting()) PrioritizeLibraryPrebuilds(BoundGraphicsPrograms(tail));
    if (APS5_ENABLE_TIMING_LOG) tail.validatedAt = std::chrono::steady_clock::now();
    waitForFlipRoom(tail);
    if (APS5_ENABLE_TIMING_LOG) tail.roomReadyAt = std::chrono::steady_clock::now();
    auto* const capture = SubmissionCapture::Active();
    auto captured = capture != nullptr ? SubmissionCapture::Prepare(tail.queue, SubmissionKind::Rewind, tail.commands, tail.conditionalEnds) : CapturedSubmission{};
    std::uint64_t retiredTakes = 0;
    bool startsWaiting = false;
    {
        std::lock_guard lock(mutex);
        rethrowFailure();
        checkStopping();
        auto& worker = workers.at(tail.queue);
        if (rewritten) {
            forgetUnfinishedWrites(worker, std::exchange(stalled.labelWrites, {}));
            tail.progress = stalled.progress;
        }
        reserveOutputs(tail, nullptr, rewritten ? &stalled.rootWaits : nullptr);
        for (const auto dword : tail.labelWrites) ++worker.unfinishedWrites[dword];
        const std::set<std::uint64_t> written(tail.labelWrites.begin(), tail.labelWrites.end());
        if (!written.empty()) {
            for (auto& later : worker.pending) std::erase_if(later.heldAtSubmit, [&](std::size_t cursor) { return awaitsAny(later.commands, cursor, written); });
        }
        const auto carried = std::exchange(stalled.labelWrites, {});
        tail.labelWrites.insert(tail.labelWrites.end(), carried.begin(), carried.end());
        if (worker.executingWaitFree != 0 && !waitFree(tail)) {
            worker.executingWaitFree = 0;
            worker.executingWaits = true;
            startsWaiting = true;
        }
        if (!tail.flips.empty()) rewindTailFlips.fetch_add(1, std::memory_order_acq_rel);
        tail.shaders = shaders;
        tail.serial = stalled.serial;
        tail.received = ++eventSerial;
        if (QueueCensusEnabled()) {
            worker.executingPacket.store(0, std::memory_order_relaxed);
            worker.census = censusSegment(tail);
        }
        if (LabelLedgerEnabled()) {
            for (const auto& [offset, flip] : tail.flips) ledgerFlips.push_back(offset);
        }
        const auto& waiting = worker.pending;
        retiredTakes = waiting.empty() ? tail.received : std::min(tail.received, waiting.front().received);
        if (capture != nullptr) capture->Take(captured, tail.serial, captureTime(), tail.heldAtSubmit);
        if (ring) RecordSubmission(tail.queue, tail.serial, tail.commands, stalled.rewindTail, true);
    }
    if (startsWaiting) changed.notify_all();
    if (capture != nullptr) writeCaptured(*this, *capture, captured);
    if (APS5_ENABLE_TIMING_LOG) tail.enqueuedAt = tail.dequeuedAt = tail.orderedAt = std::chrono::steady_clock::now();
    timing.Finish();
    if (LabelLedgerEnabled()) LedgerQueued(tail.queue, tail.serial, ledgerHits, ledgerFlips, true);
    retireLabelTakes(tail.queue, retiredTakes);
    execute(tail);
    stalled.labelWrites = std::move(tail.labelWrites);
    if (rewritten) stalled.rewindTail = tail.rewindTail;
}

void Driver::SubmitFlip(const FlipInfo& info) {
    const auto argument = static_cast<std::uint64_t>(info.argument);
    std::array<std::uint32_t, FlipPacketWords> words{FlipPacketHeader, info.handle, static_cast<std::uint32_t>(info.index), info.mode, static_cast<std::uint32_t>(argument), static_cast<std::uint32_t>(argument >> 32u)};
    const Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    if (LabelLedgerEnabled()) LedgerFlip("cpu flip submitted handle %u index %d mode %u argument 0x%llx", info.handle, info.index, info.mode, static_cast<unsigned long long>(argument));
    Submit(&packet, 0, true);
}

void Driver::Submit(const Packet* packet, std::uint32_t queue, bool cpuFlip) {
    const auto receivedAt = APS5_ENABLE_TIMING_LOG ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    CheckFailure();
    require(queue == 0 || (queue >= 0x20 && queue < SubmissionQueueEnd), "unsupported compute queue");
    static const bool ring = ReadSubmissionRingSettings();
    if (ring) PrepareSubmissionRing(queue);
    if (QueueCensusEnabled() || LabelLedgerEnabled()) startQueueCensus();
    static const bool flipsInOrder = std::getenv("APS5_CPU_FLIP_IN_ORDER") != nullptr || std::getenv("APS5_SYNC_FLIP") != nullptr;
    const bool unorderedFlip = cpuFlip && !flipsInOrder && !APS5_ENABLE_TIMING_LOG && !Graphics::AbConfigured() && !submitsQueue0();
    if (queue == 0 && !cpuFlip) submitsQueue0() = true;
    GuestMemory::CheckRange(packet, sizeof(Packet), alignof(Packet));
    const auto descriptor = *packet;
    require(descriptor.flags == 0, "nonzero submission flags are not implemented");
    SubmitCall call(queue, static_cast<std::size_t>(descriptor.dw_num));
    Submission submission{};
    submission.queue = queue;
    submission.receivedAt = receivedAt;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& costs = submissionCosts(queue);
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (descriptor.dw_num != 0) {
        require(descriptor.dw_num <= std::numeric_limits<std::size_t>::max() / sizeof(std::uint32_t), "command size overflow");
        GuestMemory::CheckRange(descriptor.addr, static_cast<std::size_t>(descriptor.dw_num) * sizeof(std::uint32_t), alignof(std::uint32_t));
    }
    const auto rootAddress = reinterpret_cast<std::uint64_t>(descriptor.addr);
    const auto rootBytes = static_cast<std::size_t>(descriptor.dw_num) * sizeof(std::uint32_t);
    const bool behindWork = !cpuFlip && rootBytes != 0 && registeredReadable(rootAddress, rootBytes) && queueBusy(queue);
    const auto rootCopiedAt = behindWork ? GuestMemory::TrackerGeneration() : 0;
    const bool rootUnderWrite = behindWork && pendingWriteOver(descriptor.addr, descriptor.dw_num);
    auto copied = start;
    try {
        if (descriptor.dw_num != 0) copyCommands(submission, descriptor.addr, descriptor.dw_num);
        if (profile) copied = std::chrono::steady_clock::now();
        if (APS5_ENABLE_TIMING_LOG) submission.copiedAt = std::chrono::steady_clock::now();
        validate(submission, descriptor.addr, !behindWork);
        readRegisterLists(submission);
    } catch (const std::exception&) {
        if (!behindWork) throw;
        submission = Submission{};
        submission.queue = queue;
        submission.receivedAt = receivedAt;
        submission.rootUnread = true;
    }
    if (cpuFlip) submission.source = nullptr;
    if (behindWork) {
        submission.root = descriptor.addr;
        submission.rootWords = descriptor.dw_num;
        submission.rootCopiedAt = rootCopiedAt;
        submission.rootCopiedUnderWrite = rootUnderWrite || pendingWriteOver(descriptor.addr, descriptor.dw_num);
    }
    noteCensusCommands(submission);
    const auto ledgerHits = LabelLedgerEnabled() ? LedgerScan(submission.commands) : std::vector<LabelLedgerHit>{};
    std::vector<std::size_t> ledgerFlips;
    std::uint64_t ledgerSerial = 0;
    if (APS5_ENABLE_TIMING_LOG) submission.validatedAt = std::chrono::steady_clock::now();
    call.Enter(SubmitStage::FlipRoom);
    waitForFlipRoom(submission);
    call.Enter(SubmitStage::FlipHold);
    const bool holdsWork = holdFlipBehindWorker(submission, cpuFlip);
    std::shared_ptr<FlipWork> earlierFlipWork;
    call.Enter(SubmitStage::ShaderPreparation);
    const auto scan = ReferencedPrograms(submission.commands, submission.registerLists);
    if (!scan.complete) {
        AwaitRegistrationPreparation();
    } else {
        std::shared_ptr<const ShaderRegistry> registry;
        {
            std::lock_guard lock(mutex);
            registry = shaders;
        }
        if (registry != nullptr) AwaitReferencedPreparations(*registry, scan.addresses);
    }
    call.Enter(SubmitStage::Accepting);
    if (LibraryPrebuildsWaiting()) PrioritizeLibraryPrebuilds(BoundGraphicsPrograms(submission));
    if (APS5_ENABLE_TIMING_LOG) submission.roomReadyAt = std::chrono::steady_clock::now();
    static const bool trace = std::getenv("APS5_TRACE_GPU") != nullptr;
    if (trace) std::fprintf(stderr, "[gpu] %.1f submit queue=0x%x dwords=%zu at %p\n", TraceMs(), queue, submission.commands.size(), static_cast<const void*>(descriptor.addr));
    const auto validated = profile ? std::chrono::steady_clock::now() : start;
    auto* const capture = SubmissionCapture::Active();
    auto captured = capture != nullptr ? SubmissionCapture::Prepare(queue, SubmissionKind::Submit, submission.commands, submission.conditionalEnds) : CapturedSubmission{};
    static const bool progressEnabled = std::getenv("APS5_SUBMIT_PROGRESS") != nullptr;
    const auto progress = progressEnabled && progressEligible(submission) ? std::make_shared<SubmissionProgress>() : nullptr;
    submission.progress = progress;
    const auto progressDeadline = progress ? std::chrono::steady_clock::now() + std::chrono::milliseconds(2) : std::chrono::steady_clock::time_point{};
    {
        std::unique_lock lock(mutex);
        const auto flipHandle = [&]() -> std::optional<std::uint32_t> {
            if (!submission.flipHandles.empty()) return submission.flipHandles.begin()->second;
            if (submission.commands.size() > 1 && submission.commands[0] == FlipPacketHeader) return submission.commands[1];
            return std::nullopt;
        };
        const auto immediateFlip = [&] {
            if (!unorderedFlip || capture != nullptr || accepted == 0 || flipsAhead.load(std::memory_order_acquire) != 0) return false;
            const auto handle = flipHandle();
            return handle.has_value() && !flipsReadying.contains(*handle);
        };
        const auto submittedTo = outputs;
        for (;;) {
            if (!immediateFlip()) waitForSubmissionRoom(lock);
            if (!captureHold.load(std::memory_order_relaxed)) break;
            changed.wait(lock, [&] { return !captureHold.load(std::memory_order_relaxed); });
        }
        rethrowFailure();
        checkStopping();
        require(accepted != std::numeric_limits<std::uint64_t>::max(), "submission serial overflow");
        reserveOutputs(submission, &submittedTo);
        if (immediateFlip()) {
            const auto now = FrameTiming::Clock::now();
            auto frame = std::make_shared<FrameTiming>(++frameSerial);
            frame->IncludeSubmission(accepted, now, now, now, true);
            frame->SetFlip(accepted, 0, now, now);
            ++flipsCounted;
            submission.flips.begin()->second->GpuReady(frame);
            lock.unlock();
            Graphics::NoteHostImportFrame();
            if (LabelLedgerEnabled()) LedgerFlip("cpu flip accepted out of order: GPU-ready at once");
            return;
        }
        submission.shaders = shaders;
        submission.serial = accepted + 1;
        if (trace) std::fprintf(stderr, "[gpu] %.1f accepted serial=%llu queue=0x%x dwords=%zu at %p%s\n", TraceMs(), static_cast<unsigned long long>(submission.serial), queue, submission.commands.size(),
                                static_cast<const void*>(descriptor.addr), cpuFlip ? " (cpu flip)" : "");

        submission.received = ++eventSerial;
        const auto now = std::chrono::steady_clock::now();
        submission.enqueuedAt = now;
        if (capture != nullptr) capture->Take(captured, submission.serial, captureTime(), submission.heldAtSubmit);
        if (ring) RecordSubmission(queue, submission.serial, submission.commands, descriptor.addr, false);
        call.Accepted();
        if (profile) {
            ++costs.submissions;
            costs.validateNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(validated - copied).count());
            costs.copyNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>((copied - start) + (now - validated)).count());
        }
        if (APS5_ENABLE_TIMING_LOG) submission.enqueuedAt = std::chrono::steady_clock::now();
        if (queue == 0 && !submission.flips.empty()) {
            submission.holdsFlip = true;
            flipsAhead.fetch_add(1, std::memory_order_acq_rel);
            submission.flipWork = std::make_shared<FlipWork>();
            submission.flipWork->previous = lastFlipWork;
            if (holdsWork) earlierFlipWork = lastFlipWork;
            lastFlipWork = submission.flipWork;
        }
        if (!submission.flips.empty()) ++flipSubmissionsOfThread();
        if (submission.rewindTail != nullptr) noteTailRead(nullptr, queue, submission.rewindTail);
        if (LabelLedgerEnabled()) {
            ledgerSerial = submission.serial;
            for (const auto& [offset, flip] : submission.flips) ledgerFlips.push_back(offset);
        }
        enqueue(std::move(submission));
        ++accepted;
    }
    changed.notify_all();
    if (LabelLedgerEnabled()) LedgerQueued(queue, ledgerSerial, ledgerHits, ledgerFlips, false);
    if (capture != nullptr) writeCaptured(*this, *capture, captured);
    if (progress) {
        PerformanceTimer timing("Driver.SubmitProgress");
        const auto [localDevice, epoch] = progress->WaitUntil(progressDeadline);
        const auto now = std::chrono::steady_clock::now();
        bool gpuReady = false;
        if (localDevice && epoch != 0 && now < progressDeadline) {
            const auto remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(progressDeadline - now).count();
            gpuReady = localDevice->WaitRecordedFor(epoch, static_cast<std::uint64_t>(remaining));
        }
        if (profile) {
            static std::atomic<std::uint64_t> eligible{0}, ready{0}, expired{0};
            if (gpuReady) ready.fetch_add(1, std::memory_order_relaxed);
            else expired.fetch_add(1, std::memory_order_relaxed);
            const auto count = eligible.fetch_add(1, std::memory_order_relaxed) + 1;
            if (count % 1000 == 0) AgcDriver::ProfilePrint_nid_no_patch("[submit-progress] %llu eligible terminal releases, %llu GPU-ready returns, %llu expired or unsupported\n",
                static_cast<unsigned long long>(count), static_cast<unsigned long long>(ready.load()), static_cast<unsigned long long>(expired.load()));
        }
        CheckFailure();
    }
    holdFlipBehindWork(earlierFlipWork);
}

void Driver::SuspendPoint() {
    const auto receivedAt = APS5_ENABLE_TIMING_LOG ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    require(!onWorkerThread(), "worker cannot suspend itself");
    submitsQueue0() = true;
    auto* const capture = SubmissionCapture::Active();
    auto captured = capture != nullptr ? SubmissionCapture::Prepare(0, SubmissionKind::Suspend, {}, {}) : CapturedSubmission{};
    std::unique_lock lock(mutex);
    if (captureHold.load(std::memory_order_relaxed)) changed.wait(lock, [&] { return !captureHold.load(std::memory_order_relaxed); });
    rethrowFailure();
    checkStopping();
    require(accepted != std::numeric_limits<std::uint64_t>::max(), "submission serial overflow");
    Submission boundary{};
    boundary.serial = accepted + 1;
    boundary.suspend = true;
    static const bool trace = std::getenv("APS5_TRACE_GPU") != nullptr;
    if (trace) std::fprintf(stderr, "[gpu] %.1f accepted serial=%llu suspend point\n", TraceMs(), static_cast<unsigned long long>(boundary.serial));

    boundary.queue = 0;
    boundary.receivedAt = receivedAt;
    boundary.enqueuedAt = std::chrono::steady_clock::now();
    if (capture != nullptr) capture->Take(captured, boundary.serial, captureTime(), boundary.heldAtSubmit);
    enqueue(std::move(boundary));
    ++accepted;

    changed.notify_all();
    if (capture == nullptr) return;
    lock.unlock();
    writeCaptured(*this, *capture, captured);
}

bool Driver::waitFree(const Submission& submission) {
    if (submission.queue == 0 || submission.suspend || !submission.flips.empty() || !submission.renderingWaits.empty() || submission.rewindTail != nullptr || submission.rootUnread) return false;
    for (std::size_t at = 0; at < submission.commands.size(); at += std::max<std::size_t>(1, Pm4::PacketWords(submission.commands[at]))) {
        const auto header = submission.commands[at];
        const auto opcode = (header >> 8u) & 0xffu;
        if ((header >> 30u) == 3u && (opcode == 0x3c || opcode == 0x93)) return false;
    }
    return true;
}

bool Driver::queue0Before(std::uint64_t received) const {
    if (queue0Executing != 0 && queue0Executing < received) return true;
    if (!queue0Uncommitted.empty() && queue0Uncommitted.front() < received) return true;
    const auto worker = workers.find(0);
    if (worker == workers.end()) return false;
    for (const auto& pending : worker->second.pending) {
        if (pending.suspend) continue;
        return pending.received < received;
    }
    return false;
}

bool Driver::waitFreeBefore(std::uint64_t received) const {
    for (const auto& [queue, worker] : workers) {
        if (queue == 0 || worker.executingWaits) continue;
        if (worker.executingWaitFree != 0 && worker.executingWaitFree < received) return true;
        for (const auto& pending : worker.pending) {
            if (!pending.waitFree || pending.received >= received) break;
            return true;
        }
    }
    return false;
}

bool Driver::orderReleased(std::uint32_t queue, std::uint64_t received) const {
    if (!queue0Before(received)) return true;
    const auto awaited = queue0Awaited.load(std::memory_order_acquire);
    if (awaited == 0) return false;
    if (workers.at(queue).unfinishedWrites.contains(awaited & ~std::uint64_t{3})) return true;
    return runningWorkers.load(std::memory_order_acquire) == 0 && !completionsPending() && !Graphics::Recorder::SnapshotWriteOverlaps(awaited, 4);
}

void Driver::TrackRewindTails() {
    tracksTails.store(true, std::memory_order_relaxed);
}

void Driver::noteTailRead(const std::uint32_t* read, std::uint32_t queue, const std::uint32_t* next) {
    if (!tracksTails.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(tailsMutex);
    if (read != nullptr) {
        if (const auto copied = std::ranges::find(unreadTails, std::pair{queue, read}); copied != unreadTails.end()) unreadTails.erase(copied);
    }
    if (next != nullptr) unreadTails.emplace_back(queue, next);
}

bool Driver::RewindTailsUnread() {
    CheckFailure();
    std::lock_guard lock(tailsMutex);
    return std::ranges::any_of(unreadTails, [&](const auto& tail) {
        const auto [queue, words] = tail;
        if ((std::atomic_ref<std::uint32_t>(*const_cast<std::uint32_t*>(words - 1)).load(std::memory_order_acquire) & Pm4::RewindValid) == 0) return false;
        const auto& slot = awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1];
        const auto fields = readAwaited(slot, 0);
        if (!fields || fields->address == reinterpret_cast<std::uint64_t>(words - 1) || !awaitsTitle(fields->address)) return true;
        const bool satisfied = awaitedSatisfied(*fields);
        return !awaitedUnchanged(slot, *fields) || satisfied;
    });
}

void Driver::noteWaitFields(std::uint32_t queue, std::span<const std::uint32_t> packet) {
    const auto fields = Pm4::DecodeWait(packet);
    auto& slot = awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1];
    slot.reference.store(fields.reference, std::memory_order_release);
    slot.mask.store(fields.mask, std::memory_order_release);
    slot.shape.store(static_cast<std::uint64_t>(fields.function) | static_cast<std::uint64_t>(fields.bytes) << 32u, std::memory_order_release);
}

void Driver::noteRewindWaitFields(std::uint32_t queue) {
    auto& slot = awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1];
    slot.reference.store(0, std::memory_order_release);
    slot.mask.store(0, std::memory_order_release);
    slot.shape.store(0, std::memory_order_release);
}

void Driver::noteWaitBlocked(std::uint32_t queue, std::uint64_t awaited, bool blocked) {
    auto& slot = awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1];
    if (!blocked) {
        runningWorkers.fetch_add(1, std::memory_order_seq_cst);
        while (captureHold.load(std::memory_order_seq_cst)) PollSleep();
        slot.generation.fetch_add(1, std::memory_order_release);
    } else {
        slot.park = parkPoint();
    }
    slot.address.store(blocked ? awaited : 0, std::memory_order_release);
    if (blocked) {
        if (runningWorkers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            {
                std::lock_guard lock(mutex);
                idleEpoch.fetch_add(1, std::memory_order_release);
            }
            changed.notify_all();
        }
    }
    if (queue == 0) queue0Awaited.store(blocked ? awaited : 0, std::memory_order_release);
    if (queue == 0 && !blocked) queue0AwaitsTitle.store(false, std::memory_order_release);
    if (blocked && orderHolders.load(std::memory_order_acquire) != 0) {
        std::lock_guard lock(mutex);
        changed.notify_all();
    }
}

void Driver::enqueue(Submission submission) {
    const auto queue = submission.queue;
    submission.waitFree = waitFree(submission);
    const std::span<const std::uint32_t> packet = submission.commands;
    if (!submission.suspend && submission.rewindTail == nullptr && submission.indirectSegments.empty() && !packet.empty()) {
        const auto header = packet.front();
        const auto opcode = (header >> 8u) & 0xffu;
        if (header == FlipPacketHeader && packet.size() == FlipPacketWords && packet[1] != 0 && std::bit_cast<std::int32_t>(packet[2]) < 0) {
            reopenExemptions.emplace(submission.serial, ReopenExemption{packet[1]});
        } else if ((header >> 30u) == 3u && header != RenderingWaitPacketHeader && !Pm4::Predicated(header) &&
                   ((opcode == 0x3cu && packet.size() == 7) || (opcode == 0x93u && packet.size() == 9)) &&
                   Pm4::PacketWords(header) == packet.size() && ((packet[1] >> 4u) & 3u) == 1u) {
            const auto wait = Pm4::DecodeWait(packet);
            reopenExemptions.emplace(submission.serial, ReopenExemption{0u, wait.address, wait.bytes});
        }
    }
    auto& worker = workers[queue];
    for (const auto dword : submission.labelWrites) ++worker.unfinishedWrites[dword];
    worker.pending.push_back(std::move(submission));
    worker.queued.fetch_add(1, std::memory_order_acq_rel);
    if (!worker.thread.joinable()) worker.thread = Libc::StartHostThread([this, queue] {
        char role[32];
        std::snprintf(role, sizeof(role), "queue 0x%x worker", queue);
        try {
            RaiseWorkerThreadPriority(role);
        } catch (...) {
            ReportFailure(std::current_exception());
            return;
        }
        run(queue);
    });
}

void Driver::noteHeldAtSubmit(Submission& submission, std::size_t cursor) {
    const auto packet = std::span<const std::uint32_t>(submission.commands).subspan(cursor, std::min<std::size_t>(Pm4::PacketWords(submission.commands[cursor]), submission.commands.size() - cursor));
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if ((packet[0] >> 30u) != 3u) return;
    if (opcode == 0x49 || opcode == 0x37) {
        if (const auto label = Pm4::DecodeLabelWrite(packet)) {
            const auto bytes = label->Bytes();
            if (label->address % 4 == 0 && bytes.size() <= 64) {
                for (std::size_t offset = 0; offset < bytes.size(); offset += 4) submission.labelWrites.push_back(label->address + offset);
            } else {
                submission.storedRanges.emplace_back(label->address, label->address + bytes.size());
            }
        }
        return;
    }
    if (opcode == 0x40 || opcode == 0x50 || opcode == 0x83) {
        for (const auto& store : Pm4::DecodeStores(packet)) submission.storedRanges.emplace_back(store.address, store.address + store.bytes);
        return;
    }
    if ((opcode != 0x3c && opcode != 0x93) || packet.size() < 7 || ((packet[1] >> 4u) & 3u) != 1u) return;
    const auto wait = Pm4::DecodeWait(packet);
    const auto address = wait.address;
    const std::size_t bytes = wait.bytes;
    if (address % bytes != 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes)) return;
    const auto worker = workers.find(submission.queue);
    for (std::size_t offset = 0; offset < bytes; offset += 4) {
        const auto dword = address + offset;
        if (std::find(submission.labelWrites.begin(), submission.labelWrites.end(), dword) != submission.labelWrites.end()) return;
        if (worker != workers.end() && worker->second.unfinishedWrites.contains(dword)) return;
    }
    if (!Pm4::WaitComparesValue(packet, Pm4::LoadLabel(address, bytes))) return;
    if (std::any_of(submission.storedRanges.begin(), submission.storedRanges.end(), [&](const auto& range) { return range.first < address + bytes && address < range.second; })) return;
    submission.heldAtSubmit.insert(cursor);
}

void Driver::forgetUnfinishedWrites(QueueWorker& worker, const Submission& submission) {
    forgetUnfinishedWrites(worker, submission.labelWrites);
}

void Driver::forgetUnfinishedWrites(QueueWorker& worker, std::span<const std::uint64_t> labelWrites) {
    for (const auto dword : labelWrites) {
        const auto found = worker.unfinishedWrites.find(dword);
        if (found == worker.unfinishedWrites.end()) continue;
        if (--found->second == 0) worker.unfinishedWrites.erase(found);
    }
}

}
