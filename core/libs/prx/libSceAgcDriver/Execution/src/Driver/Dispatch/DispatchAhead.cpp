#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "ThreadOwned.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/WriteRangeSet.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "Optimization/ResourceProgram.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace AgcDriver::DriverDetail {

std::map<std::size_t, Driver::ResolvedDispatch>& Driver::resolvedAhead() {
    static thread_local std::map<std::size_t, ResolvedDispatch>* resolved = nullptr;
    return ShaderRecompiler::ThreadOwned(resolved);
}

std::size_t& Driver::skippedEmptyIndirectEnd() {
    static thread_local std::size_t end = 0;
    return end;
}

Driver::GroupCaptureStats& Driver::groupCaptureStats() {
    static thread_local GroupCaptureStats stats;
    return stats;
}

std::size_t& Driver::currentPacketOffset() {
    static thread_local std::size_t offset = 0;
    return offset;
}

bool& Driver::resolvingAhead() {
    static thread_local bool resolving = false;
    return resolving;
}

bool& Driver::gateOpened() {
    static thread_local bool opened = false;
    return opened;
}

std::uint64_t Driver::DispatchesAdoptedAhead() const {
    return dispatchesAdoptedAhead.load(std::memory_order_relaxed);
}

std::uint64_t Driver::DispatchesRejectedAhead() const {
    return dispatchesRejectedAhead.load(std::memory_order_relaxed);
}

void Driver::SetAheadAdoptHook(void (*hook)()) {
    aheadAdoptHook.store(hook, std::memory_order_release);
}

namespace {

std::size_t& PreviewedUntil() {
    static thread_local std::size_t until = 0;
    return until;
}

std::size_t& PrebuiltUntil() {
    static thread_local std::size_t until = 0;
    return until;
}

std::uint64_t& PipelinesAtWalk() {
    static thread_local std::uint64_t created = std::numeric_limits<std::uint64_t>::max();
    return created;
}

bool& WalkingAhead() {
    static thread_local bool walking = false;
    return walking;
}

}

void Driver::clearResolvedAhead() {
    PreviewedUntil() = 0;
    skippedEmptyIndirectEnd() = 0;
    PrebuiltUntil() = 0;
    if (WalkingAhead()) {
        PipelinesAtWalk() = VulkanDevice::ComputePipelineCounts().created;
        WalkingAhead() = false;
    }
    auto& resolved = resolvedAhead();
    if (resolved.empty()) return;
    groupCaptureStats().stale += resolved.size();
    resolved.clear();
}

namespace {

struct RunLabel {
    std::uint64_t address;
    std::size_t size;
    std::uint64_t value;
};

bool InCode(const ShaderRecompiler::MemoryRegion& region, const std::shared_ptr<const ShaderSnapshot>& code) {
    if (code == nullptr) return false;
    if (region.guestAddress >= code->codeAddress && region.guestAddress < code->codeAddress + code->code.size() * sizeof(std::uint32_t)) return true;
    return !code->header.empty() && region.guestAddress >= code->headerAddress && region.guestAddress < code->headerAddress + code->header.size();
}

bool OverlapsRange(std::span<const ShaderRecompiler::MemoryRegion> regions, const WriteRangeSet& ranges, const std::shared_ptr<const ShaderSnapshot>& code, const PreparedShaderState::UserDataLink* linking) {
    for (const auto& region : regions) {
        if (InCode(region, code) && (linking == nullptr || !linking->Overlaps(region.guestAddress, region.bytes.size()))) continue;
        const auto regionEnd = region.guestAddress > std::numeric_limits<std::uint64_t>::max() - region.bytes.size() ? std::numeric_limits<std::uint64_t>::max() : region.guestAddress + region.bytes.size();
        if (ranges.Overlaps(region.guestAddress, regionEnd)) return true;
    }
    return false;
}

bool WrittenByRun(std::span<const std::uint32_t> wait, const std::vector<RunLabel>& labels) {
    const std::uint64_t awaited = wait[2] | (static_cast<std::uint64_t>(wait[3]) << 32u);
    const auto bytes = Pm4::WaitAwaitedBytes(wait);
    for (auto it = labels.rbegin(); it != labels.rend(); ++it) {
        if (it->address != awaited || it->size < bytes) continue;
        return Pm4::WaitComparesValue(wait, bytes == 8 ? it->value : (it->value & 0xffffffffu));
    }
    return false;
}

void NoteLabel(std::vector<RunLabel>& labels, std::uint64_t address, std::span<const std::byte> bytes) {
    if (bytes.size() != 4 && bytes.size() != 8) return;
    std::uint64_t value = 0;
    std::memcpy(&value, bytes.data(), bytes.size());
    labels.push_back({address, bytes.size(), value});
}

bool OverlapsLabel(std::span<const ShaderRecompiler::MemoryRegion> regions, const std::vector<RunLabel>& labels) {
    for (const auto& label : labels) {
        for (const auto& region : regions) {
            if (label.address < region.guestAddress + region.bytes.size() && region.guestAddress < label.address + label.size) return true;
        }
    }
    return false;
}

}

void Driver::resolveGroupAhead(const Submission& submission, const QueueState& live, std::size_t from, bool gateOpen) {
    static const bool allQueues = std::getenv("APS5_GROUP_CAPTURE_ALL_QUEUES") != nullptr;
    static const bool prebuildGraphicsQueue = std::getenv("APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD") == nullptr;
    const bool prebuildOnly = submission.queue == 0 && (!allQueues || pipelineDispatch());
    static const bool probing = std::getenv("APS5_PROBE_DISPATCH") != nullptr;
    if (!prebuildOnly && (!gateOpen || from < skippedEmptyIndirectEnd())) return;
    if (prebuildOnly && (!prebuildGraphicsQueue || probing || AsyncDrawCompile() || from < PrebuiltUntil())) return;
    if (prebuildOnly && !WalkingAhead()) {
        if (VulkanDevice::ComputePipelineCounts().created == PipelinesAtWalk()) return;
        WalkingAhead() = true;
    }
    if (!prebuildOnly && submission.queue == 0 && DrawPipeline::Depth() != 0 && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, (submission.commands[from] >> 8u) & 0xffu, "group_ahead");
    auto& resolved = resolvedAhead();
    const auto localDevice = device.Load();
    if (resolved.contains(from) || localDevice == nullptr) return;
    auto& stats = groupCaptureStats();
    const auto begin = std::chrono::steady_clock::now();
    ++stats.runs;
    QueueState scratch = live;
    std::vector<RunLabel> labels;
    WriteRangeSet writes;
    for (const auto& label : deferredLabels().labels) NoteLabel(labels, label.address, std::span<const std::byte>(label.bytes).first(label.size));
    struct Resolving {
        std::size_t offset;
        Resolving() : offset(currentPacketOffset()) { resolvingAhead() = true; }
        ~Resolving() {
            resolvingAhead() = false;
            currentPacketOffset() = offset;
        }
    } resolving;
    const auto& commands = submission.commands;
    if (!prebuildOnly && submission.shaders != nullptr && from >= PreviewedUntil()) {
        bool hasFurtherDispatch = false;
        std::size_t limit = from < commands.size() ? from + Pm4::PacketWords(commands[from]) : commands.size();
        while (limit < commands.size()) {
            const auto header = commands[limit];
            if (Pm4::FillerPacket(header)) {
                ++limit;
                continue;
            }
            const auto count = Pm4::PacketWords(header);
            if (limit + count > commands.size()) break;
            const auto opcode = (header >> 8u) & 0xffu;
            if (header == FlipPacketHeader || submission.flips.contains(limit) || header == RenderingWaitPacketHeader || opcode == 0x22 || opcode == 0x3f || opcode == 0x3c || opcode == 0x93) break;
            if (opcode == 0x15 || opcode == 0x16) hasFurtherDispatch = true;
            limit += count;
        }
        PreviewedUntil() = limit;
        if (hasFurtherDispatch) {
            static thread_local QueueState* previewSlot = nullptr;
            auto& preview = ShaderRecompiler::ThreadOwned(previewSlot);
            preview.shader = live.shader;
            preview.predication = live.predication;
            std::vector<PreparedShaders*> pendingShaders;
            std::vector<PreparedShaders*> submittedShaders;
            std::size_t scan = from;
            while (scan < limit) {
                const auto header = commands[scan];
                if (Pm4::FillerPacket(header)) {
                    ++scan;
                    continue;
                }
                const auto count = Pm4::PacketWords(header);
                if (scan + count > limit) break;
                const auto packet = std::span(commands).subspan(scan, count);
                const auto opcode = (header >> 8u) & 0xffu;
                const auto next = scan + count;
                if (opcode == 0x45 && ((packet[1] >> 8u) & 3u) == 0) break;
                if (opcode == 0x15 || opcode == 0x16) {
                    if (count < (opcode == 0x15 ? 5u : 3u)) break;
                    if (scan > from) {
                        const auto low = preview.shader.find(0x20c);
                        const auto high = preview.shader.find(0x20d);
                        if (low != preview.shader.end() && high != preview.shader.end()) {
                            const auto address = (static_cast<std::uint64_t>(low->second) << 8u) | (static_cast<std::uint64_t>(high->second & 0xffu) << 40u);
                            if (auto registered = RegisteredProgram(*submission.shaders, address, {0}); registered != nullptr && registered->type == 0) {
                                bool isPending = false;
                                bool isEmpty = false;
                                {
                                    std::lock_guard lock(registered->prepared->mutex);
                                    isPending = registered->prepared->pending;
                                    isEmpty = registered->prepared->entries.empty();
                                }
                                if (isPending) {
                                    if (std::ranges::find(pendingShaders, registered->prepared.get()) == pendingShaders.end()) {
                                        pendingShaders.push_back(registered->prepared.get());
                                    }
                                } else if (isEmpty && std::ranges::find(submittedShaders, registered->prepared.get()) == submittedShaders.end()) {
                                    const auto codeOffset = static_cast<std::size_t>((address - registered->codeAddress) / sizeof(std::uint32_t));
                                    if (codeOffset < registered->code.size()) {
                                        try {
                                            auto compute = Graphics::DecodeComputeStageInfo(preview.shader, registered->header);
                                            submittedShaders.push_back(registered->prepared.get());
                                            const auto rsrc2 = preview.shader.find(0x213);
                                            const auto userCount = rsrc2 != preview.shader.end() ? ((rsrc2->second >> 1u) & 0x1fu) : 0u;
                                            std::vector<std::uint32_t> userData(userCount, 0u);
                                            for (std::uint32_t i = 0; i < userCount; ++i) {
                                                if (const auto reg = preview.shader.find(0x240u + i); reg != preview.shader.end()) userData[i] = reg->second;
                                            }
                                            const auto wave = (packet.back() & 0x8000u) != 0 ? 32u : 64u;
                                            SubmitRegistrationPreparation([registered, localDevice, address, codeOffset, wave, compute, userData = std::move(userData), state = preview.shader]() mutable {
                                                std::vector<ShaderRecompiler::MemoryRegion> memory{{registered->codeAddress, std::as_bytes(std::span(registered->code))}};
                                                if (!registered->header.empty()) memory.push_back({registered->headerAddress, registered->header});
                                                ShaderRecompiler::RecompileRequest request{
                                                    {ShaderRecompiler::ShaderStage::Compute, address, std::span(registered->code).subspan(codeOffset), registered->headerAddress, registered->header},
                                                    {wave, 0, userData, compute, std::nullopt, std::nullopt, memory, DispatchFloatMode(*registered, state)},
                                                    localDevice->ComputeTarget(wave),
                                                    {0, 0, 0, 128}
                                                };
                                                try { static_cast<void>(InvocationFor(*registered, codeOffset, request)); } catch (const std::exception&) {}
                                            }, registered->prepared.get());
                                        } catch (const std::exception&) {}
                                    }
                                }
                            }
                        }
                    }
                    Pm4::NoteDispatchRegisters(packet, preview);
                } else if (Pm4::IndirectRegisterOpcode(opcode)) {
                    const auto* found = submission.registerLists.find(scan);
                    if (count != 5 || found == nullptr || found->size() != static_cast<std::size_t>(packet[4]) * 2 || !Pm4::IndirectRegistersValid(*found)) break;
                    Pm4::ExecuteIndirectRegisters(packet, *found, preview);
                } else if (!Pm4::AccessesMemory(header) && opcode != 0x3c && opcode != 0x93 && opcode != 0x37 && opcode != 0x42 && opcode != 0x46 && opcode != 0x49 && opcode != 0x58) {
                    try {
                        Pm4::Execute(packet, preview);
                    } catch (const std::exception&) {
                        break;
                    }
                }
                scan = next;
            }
            for (auto it = pendingShaders.rbegin(); it != pendingShaders.rend(); ++it) {
                PrioritizeRegistrationPreparation(**it);
            }
        }
    }
    std::size_t cursor = from;
    while (cursor < commands.size()) {
        const auto header = commands[cursor];
        if (Pm4::FillerPacket(header)) {
            ++cursor;
            continue;
        }
        const auto count = Pm4::PacketWords(header);
        if (cursor + count > commands.size()) break;
        const auto packet = std::span(commands).subspan(cursor, count);
        const auto opcode = (header >> 8u) & 0xffu;
        const auto next = cursor + count;
        if (header == FlipPacketHeader || submission.flips.contains(cursor) || header == RenderingWaitPacketHeader || opcode == 0x22 || (Pm4::Predicated(header) && scratch.predication.operation != 0)) break;
        if (opcode == 0x3c || opcode == 0x93) {
            if (!prebuildOnly && !Pm4::WaitSatisfiedUnchecked(packet) && !WrittenByRun(packet, labels)) break;
        } else if (opcode == 0x15 || opcode == 0x16) {
            if (count < (opcode == 0x15 ? 5u : 3u) || resolved.contains(cursor)) break;
            if (prebuildOnly) {
                bool first = false;
                const auto low = scratch.shader.find(0x20c);
                const auto high = scratch.shader.find(0x20d);
                if (low != scratch.shader.end() && high != scratch.shader.end()) {
                    const auto address = (static_cast<std::uint64_t>(low->second) << 8u) | (static_cast<std::uint64_t>(high->second & 0xffu) << 40u);
                    try {
                        const auto program = submission.shaders != nullptr ? ProgramSnapshot(*submission.shaders, address, {0}) : ReadRawShader(address);
                        if (program->type == 0) {
                            std::lock_guard lock(program->prepared->mutex);
                            first = !program->prepared->pending && !program->prepared->dispatched.load(std::memory_order_relaxed);
                        }
                    } catch (const std::exception&) {
                        first = false;
                    }
                }
                if (first && opcode == 0x16) {
                    try {
                        first = indirectArgumentsPath(packet, Pm4::DispatchArgumentAddress(packet, scratch)) == IndirectGpu;
                    } catch (const std::exception&) {
                        first = false;
                    }
                }
                if (first) {
                    currentPacketOffset() = cursor;
                    try {
                        if (opcode == 0x15) dispatch(scratch, packet, submission);
                        else dispatchIndirect(scratch, packet, submission);
                    } catch (const std::exception&) {
                        ++stats.failures;
                    }
                    resolved.erase(cursor);
                }
                try {
                    Pm4::NoteDispatchRegisters(packet, scratch);
                } catch (const std::exception&) {
                    break;
                }
                cursor = next;
                continue;
            }
            if (opcode == 0x16) {
                std::uint64_t arguments = 0;
                try {
                    arguments = Pm4::DispatchArgumentAddress(packet, scratch);
                } catch (const std::exception&) {
                    break;
                }
                const auto wrappedArguments = arguments > std::numeric_limits<std::uint64_t>::max() - 3u * sizeof(std::uint32_t);
                const auto argumentsEnd = wrappedArguments ? std::numeric_limits<std::uint64_t>::max() : arguments + 3u * sizeof(std::uint32_t);
                const bool written = wrappedArguments || writes.Overlaps(arguments, argumentsEnd)
                    || std::any_of(labels.begin(), labels.end(), [&](const RunLabel& label) { return label.address < argumentsEnd && arguments < label.address + label.size; });
                if (written && indirectArgumentsPath(packet, arguments) != IndirectGpu) {
                    ++stats.writtenBefore;
                    break;
                }
            }
            currentPacketOffset() = cursor;
            try {
                bool skippedEmpty = false;
                if (opcode == 0x15) dispatch(scratch, packet, submission);
                else skippedEmpty = dispatchIndirect(scratch, packet, submission) == IndirectDispatchResult::SkippedEmpty;
                Pm4::NoteDispatchRegisters(packet, scratch);
                if (skippedEmpty) {
                    skippedEmptyIndirectEnd() = next;
                    cursor = next;
                    continue;
                }
            } catch (const std::exception&) {
                ++stats.failures;
                break;
            }
            if (const auto found = resolved.find(cursor); found != resolved.end()) {
                if (OverlapsLabel(found->second.captured, labels)) {
                    resolved.erase(found);
                    ++stats.labelOverlaps;
                    break;
                }
                const auto* linking = found->second.linking != nullptr ? found->second.linking.get() : found->second.keepVariant != nullptr ? found->second.keepVariant->linking.get() : nullptr;
                if (OverlapsRange(found->second.captured, writes, found->second.registeredShader, linking)) {
                    resolved.erase(found);
                    ++stats.writtenBefore;
                    break;
                }
                if (found->second.compiledResult == nullptr) {
                    ++stats.unknownWrites;
                    break;
                }
                if (!found->second.cached && found->second.registeredShader != nullptr) {
                    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
                    const auto& snapshot = *found->second.registeredShader;
                    std::vector<ShaderRecompiler::MemoryRegion> memory{{snapshot.codeAddress, std::as_bytes(std::span(snapshot.code))}};
                    if (!snapshot.header.empty()) memory.push_back({snapshot.headerAddress, snapshot.header});
                    auto lap = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                    std::array<double, DriverPhaseCount> phaseMs{};
                    auto phaseLap = lap;
                    DispatchPhaseTiming phaseTiming{profile, lap, phaseMs, phaseLap};
                    insertDispatch(found->second.address, found->second.key, found->second.noDispatchCache, profile, found->second.registeredShader, found->second.forgetAtCapture, memory, found->second.shaderMemory, found->second.captured, found->second.capture, found->second.compiledResult, found->second.missedEntry, found->second.missedDiffering, found->second.attachVariant, phaseTiming, found->second.linking, found->second.identity, found->second.userData);
                }
                bool bounded = false;
                const auto itemWrites = DispatchWriteRanges(*found->second.compiledResult, bounded);
                if (!bounded) {
                    ++stats.unknownWrites;
                    break;
                }
                for (const auto& [begin, end] : itemWrites) writes.Add(begin, end);
            } else {
                ++stats.unknownWrites;
                break;
            }
        } else if (prebuildOnly && Pm4::IndirectRegisterOpcode(opcode)) {
            const auto* found = submission.registerLists.find(cursor);
            if (count != 5 || found == nullptr || found->size() != static_cast<std::size_t>(packet[4]) * 2 || !Pm4::IndirectRegistersValid(*found)) break;
            Pm4::ExecuteIndirectRegisters(packet, *found, scratch);
        } else if (opcode == 0x37 && Pm4::WriteDataToRegister(packet)) {
            try {
                Pm4::Execute(packet, scratch);
            } catch (const std::exception&) {
                break;
            }
        } else if (opcode == 0x37 || opcode == 0x49) {
            const auto label = Pm4::DecodeLabelWrite(packet);
            if (!label && prebuildOnly) {
                cursor = next;
                continue;
            }
            if (!label) break;
            NoteLabel(labels, label->address, label->Bytes());
            writes.Add(label->address, label->address + label->Bytes().size());
        } else if (opcode != 0x3f && opcode != 0x42 && opcode != 0x46 && opcode != 0x58) {
            if (Pm4::AccessesMemory(header) && prebuildOnly) {
                cursor = next;
                continue;
            }
            if (Pm4::AccessesMemory(header)) break;
            try {
                Pm4::Execute(packet, scratch);
            } catch (const std::exception&) {
                break;
            }
        }
        cursor = next;
    }
    if (prebuildOnly) PrebuiltUntil() = std::max(cursor, from + 1);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    stats.resolveMs += ms;
    stats.resolveMaxMs = std::max(stats.resolveMaxMs, ms);
    reportGroupCapture(submission.queue);
}

void Driver::reportGroupCapture(std::uint32_t queue) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& stats = groupCaptureStats();
    const auto now = std::chrono::steady_clock::now();
    if (now - stats.reported < std::chrono::seconds(10)) return;
    AgcDriver::ProfilePrint_nid_no_patch("[groupcap] queue 0x%x (10 s): %llu runs resolved %llu dispatches (%llu cache hits) in %.1f ms (max %.2f ms); %llu adopted %.2f ms after the resolve on average, max %.2f ms; mismatches: address %llu key %llu memory %llu; %llu resolve failures, %llu stale, %llu label overlaps, %llu read an earlier dispatch's output, %llu stopped at unknown writes, %llu rejected by the device, %llu dropped because the argument re-read differed\n",
                                         queue, static_cast<unsigned long long>(stats.runs), static_cast<unsigned long long>(stats.resolved), static_cast<unsigned long long>(stats.resolvedHits), stats.resolveMs, stats.resolveMaxMs,
                                         static_cast<unsigned long long>(stats.adopted), stats.adopted != 0 ? stats.ageMs / static_cast<double>(stats.adopted) : 0.0, stats.ageMaxMs, static_cast<unsigned long long>(stats.addressMismatches), static_cast<unsigned long long>(stats.keyMismatches), static_cast<unsigned long long>(stats.memoryMismatches),
                                         static_cast<unsigned long long>(stats.failures), static_cast<unsigned long long>(stats.stale), static_cast<unsigned long long>(stats.labelOverlaps), static_cast<unsigned long long>(stats.writtenBefore), static_cast<unsigned long long>(stats.unknownWrites), static_cast<unsigned long long>(stats.deviceRejects), static_cast<unsigned long long>(stats.argumentMismatches));
    stats = GroupCaptureStats{};
    stats.reported = now;
}

}
