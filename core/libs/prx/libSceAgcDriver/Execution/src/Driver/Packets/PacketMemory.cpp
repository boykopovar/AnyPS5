#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libkernel/Time/include/SleepWake.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Eq/include/Event.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>

namespace AgcDriver::DriverDetail {

namespace {

bool gdsWorkPending(std::span<const std::uint32_t> packet, const VulkanDevice* localDevice) {
    const auto address = Pm4::GdsAddress() + packet[4];
    const auto bytes = static_cast<std::size_t>(Pm4::DmaBytes(packet));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + bytes}}};
    if (Graphics::Recorder::SnapshotWriteOverlaps(address, bytes) || Graphics::StorageTexture::AnyPendingOverlaps(range) || Graphics::AnyShadowedOverlaps(address, bytes)) return true;
    if (localDevice == nullptr || !Pm4::GdsImportable()) return false;
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    return localDevice->StoresPendingOver(address, bytes) || localDevice->ReadsPendingOver(address, bytes);
}

std::uint64_t dmaAddress(std::uint32_t low, std::uint32_t high) {
    return low | (static_cast<std::uint64_t>(high) << 32u);
}

bool gdsSpan(std::uint64_t offset, std::size_t bytes) {
    return offset <= Pm4::GdsBytes && bytes <= Pm4::GdsBytes - offset;
}

std::optional<Pm4::MemoryCopy> decodeCopy(std::span<const std::uint32_t> packet) {
    if (auto copy = Pm4::DecodeMemoryCopy(packet)) return copy;
    if (packet.size() != 7 || !Pm4::GdsImportable()) return std::nullopt;
    const auto source = Pm4::DmaSource(packet);
    const auto destination = Pm4::DmaDestination(packet);
    const std::size_t bytes = Pm4::DmaBytes(packet);
    if (bytes == 0) return std::nullopt;
    if (source == Pm4::DmaSelectGds && (destination == 0 || destination == 3) && gdsSpan(packet[2], bytes)) return Pm4::MemoryCopy{Pm4::GdsAddress() + packet[2], dmaAddress(packet[4], packet[5]), bytes};
    if ((source == 0 || source == 3) && destination == Pm4::DmaSelectGds && gdsSpan(packet[4], bytes)) return Pm4::MemoryCopy{dmaAddress(packet[2], packet[3]), Pm4::GdsAddress() + packet[4], bytes};
    return std::nullopt;
}

bool dmaCopiesToMemory(std::span<const std::uint32_t> packet) {
    if (packet.size() < 7) return false;
    const auto destination = Pm4::DmaDestination(packet);
    return Pm4::DmaSource(packet) != Pm4::DmaSourceData && (destination == 0u || destination == 3u) && Pm4::DmaBytes(packet) != 0;
}

void noteDmaCopyDestination(std::span<const std::uint32_t> packet) {
    if (dmaCopiesToMemory(packet)) Graphics::NoteCopyDestination(dmaAddress(packet[4], packet[5]), static_cast<std::size_t>(Pm4::DmaBytes(packet)));
}

}

bool Driver::preparePacketMemory(const Submission& submission, QueueState& queue, std::span<const std::uint32_t> packet, std::uint32_t header, std::uint32_t opcode, std::optional<std::uint32_t> interrupt, bool& wroteOnGpu, bool& endOfPipeInterrupt, bool& interruptDeferred, bool& drawPacket, bool& sampleDump) {
    static const bool drainAll = std::getenv("APS5_DRAIN_ALL") != nullptr;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    wroteOnGpu = false;

    bool orderedAlready = false;

    endOfPipeInterrupt = interrupt.has_value();
    interruptDeferred = false;
    if (!drainAll && endOfPipeInterrupt) {
        const auto label = Pm4::DecodeLabelWrite(packet);
        const bool storesNothing = (packet[2] >> 29u) == 0 || (packet[3] | (static_cast<std::uint64_t>(packet[4]) << 32u)) == 0;
        if (label.has_value() || storesNothing) {
            bumpEpoch(&EpochBumps::drains);
            ++DrainEpochCounts().interrupts;
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            const auto localDevice = device.Load();
            recordDeferredLabels(localDevice.get(), submission.queue);
            bool workOpen = Graphics::Recorder::HasOpenWork();
            int reason = localDevice != nullptr ? 0 : 1;
            if (label.has_value()) {
                const auto bytes = label->Bytes();
                const auto stamp = ++eventSerial;
                if (localDevice != nullptr && submission.queue == 0 && Graphics::StorageTexture::StoreDrawnLinear("label") != 0) workOpen = true;
                const auto kind = opcode == 0x49 ? LabelWriteKind::Completion : LabelWriteKind::Store;
                reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(label->address, bytes, label->Width(), stamp, submission.queue, true, kind) : 4;
                if (reason == 1 || reason == 7) FrameRecorder::StoreGpuLabels(label->address, bytes, label->Width());
                else if (reason == 0 || reason == 5) FrameRecorder::NoteGpuStore(label->address, bytes);
                if (reason == 0 || reason == 1 || reason == 5 || reason == 7) {
                    noteLabelStore(label->address, bytes, stamp, submission.queue);
                    Graphics::Recorder::CloseLabelGroup(GuestMemory::TrackerGeneration());
                }
                countLabelOutcome(reason);
                ++immediateLabels;
            } else {
                if (localDevice != nullptr && submission.queue == 0 && Graphics::StorageTexture::StoreDrawnLinear("interrupt") != 0) workOpen = true;
                if (localDevice != nullptr) Graphics::StorageTexture::StoreReadbackBeforeLabel("readback before interrupt");
                ++noOpLabels;
            }
            if (reason == 0 || reason == 5) {
                const auto queueId = submission.queue;
                const auto context = *interrupt;
                interruptDeferred = localDevice->AfterRecordedWork([this, queueId, context] { deliverGuestEopInterrupt(queueId, context); }, submission.queue == 0);
                if (interruptDeferred && workOpen) localDevice->SubmitRecorded(submission.queue == 0);
                wroteOnGpu = true;
            } else if (reason == 1 || reason == 7) {
                wroteOnGpu = true;
                if (reason == 7) {
                    deliverGuestEopInterrupt(submission.queue, *interrupt);
                    interruptDeferred = true;
                    localDevice->ReapAfterEarlyLabel(submission.queue);
                }
            }
        }
    }
    if (opcode == 0x50 && packet.size() >= 7) {
        const bool literalFill = Pm4::DmaSource(packet) == 2 && Pm4::DmaDestination(packet) != 1;
        if ((literalFill || dmaCopiesToMemory(packet)) && DrawPipeline::Active() && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x50, "dma_ledger");
        if (Pm4::DmaSource(packet) == 0 || Pm4::DmaSource(packet) == 3) Graphics::RequireNoMultisampleTarget(packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u), packet[6] & 0x3ffffffu, "a DMA copy");
        if (Pm4::DmaSource(packet) == 2 && Pm4::DmaDestination(packet) != 1) {
            const auto address = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
            Graphics::NoteDepthMetadataFill(address, packet[6] & 0x3ffffffu, packet[2]);
            Graphics::NoteColorMetadataFill(address, packet[6] & 0x3ffffffu, packet[2]);
        }
        noteDmaCopyDestination(packet);
    }
    if (!drainAll && !endOfPipeInterrupt && (opcode == 0x49 || opcode == 0x37)) {
        if (const auto label = Pm4::DecodeLabelWrite(packet)) {
            const auto bytes = label->Bytes();
            if (DeferLabels() && bytes.size() <= DeferredLabel::Capacity && bytes.size() % 4 == 0 && label->address % 4 == 0) {

                auto& deferred = deferredLabels();
                if (deferred.labels.empty()) deferred.since = std::chrono::steady_clock::now();
                auto& entry = deferred.labels.emplace_back();
                entry.address = label->address;
                entry.issued = issueLabelStore(submission.queue, label->address, bytes.size());
                entry.size = bytes.size();
                entry.width = label->Width();
                entry.completion = opcode == 0x49;
                std::memcpy(entry.bytes.data(), bytes.data(), bytes.size());
                ++queuedLabels;
                wroteOnGpu = true;
            } else {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
                std::lock_guard gpuLock(GuestMemory::GpuMutex());
                const auto localDevice = device.Load();

                recordDeferredLabels(localDevice.get(), submission.queue);
                const auto stamp = ++eventSerial;
                const auto kind = opcode == 0x49 ? LabelWriteKind::Completion : LabelWriteKind::Store;
                const auto reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(label->address, bytes, label->Width(), stamp, submission.queue, true, kind) : 4;
                wroteOnGpu = reason == 0 || reason == 5;
                if (wroteOnGpu) FrameRecorder::NoteGpuStore(label->address, bytes);
                if (reason == 1 || reason == 7) {

                    FrameRecorder::StoreGpuLabels(label->address, bytes, label->Width());
                    wroteOnGpu = true;
                }
                if (wroteOnGpu) noteLabelStore(label->address, bytes, stamp, submission.queue);
                Graphics::Recorder::CloseLabelGroup(GuestMemory::TrackerGeneration());
                if (reason == 7) {
                    localDevice->ReapAfterEarlyLabel(submission.queue);
                }
                countLabelOutcome(reason);
                ++immediateLabels;
            }
        } else if (opcode == 0x49 ? ((packet[2] >> 29u) == 0 || (packet[3] | (static_cast<std::uint64_t>(packet[4]) << 32u)) == 0) : (packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u)) == 0) {
            orderedAlready = true;
            ++noOpLabels;
        } else {
            ++labelFallbacks[4];
        }
    }

    static const bool cpuStores = std::getenv("APS5_CPU_STORES") != nullptr;
    if (!drainAll && !cpuStores && (opcode == 0x40 || opcode == 0x50 || opcode == 0x83)) {
        constexpr std::size_t gpuStoreLimit = 65536;
        bool drained = true;
        const auto copy = opcode == 0x50 ? decodeCopy(packet) : std::nullopt;
        const auto copyBehindPendingSource = [&] { return copy.has_value() && copyOnGpuBehindPendingSource(*copy, submission.queue); };
        const bool gdsDestination = opcode == 0x50 && packet.size() >= 7 && Pm4::DmaDestination(packet) == Pm4::DmaSelectGds;
        const bool gdsOnGpu = gdsDestination && Pm4::GdsImportable();
        if ((!gdsDestination || gdsOnGpu) && copyBehindPendingSource()) {
            ++copiesBehindPendingSources;
            wroteOnGpu = true;
            drained = false;
        } else if (gdsDestination && !gdsWorkPending(packet, device.Load().get())) {
            orderedAlready = true;
            drained = false;
        } else if (const auto store = gdsDestination && !gdsOnGpu ? std::nullopt : Pm4::ResolveStore(packet, queue, gpuStoreLimit)) {
            const auto bytes = store->Bytes();
            if (bytes.empty()) {

                orderedAlready = true;
                drained = false;
            } else {

                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
                std::lock_guard gpuLock(GuestMemory::GpuMutex());
                const auto localDevice = device.Load();

                Graphics::StorageTexture::FlushPending(store->address, bytes.size(), nullptr, "packet store", Graphics::PublishScope::PartialUnits);

                recordDeferredLabels(localDevice.get(), submission.queue);
                const auto stamp = ++eventSerial;
                const auto reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(store->address, bytes, GuestMemory::LabelStoreWidth(store->address, bytes.size()), stamp, submission.queue) : 4;
                if (reason == 0 || reason == 1 || reason == 5 || reason == 7) noteLabelStore(store->address, bytes, stamp, submission.queue, false);
                if (reason == 0 || reason == 5) {
                    FrameRecorder::NoteGpuStore(store->address, bytes);
                    if (reason == 0) ++storesOnGpu;
                    else ++storesBehindCompletions;
                    wroteOnGpu = true;
                    drained = false;
                } else if (reason == 1 || reason == 7 || (reason == 3 && Pm4::CopiesGpuClockToMemory(packet) && !localDevice->StoresPendingOver(store->address, bytes.size()))) {
                    FrameRecorder::StoreGpuBytes(store->address, bytes);
                    if (reason == 7) ++storesSyncedUnimported;
                    else ++storesOnCpu;
                    wroteOnGpu = true;
                    drained = false;
                }
                Graphics::Recorder::CloseLabelGroup(GuestMemory::TrackerGeneration());
                if (reason == 7) {
                    localDevice->ReapAfterEarlyLabel(submission.queue);
                }
            }
        }
        if (drained && opcode == 0x50) {
            if (copy.has_value() && copy->bytes > gpuStoreLimit && GuestMemory::Accessible(reinterpret_cast<const void*>(copy->source), copy->bytes) && GuestMemory::Accessible(reinterpret_cast<const void*>(copy->destination), copy->bytes, true)) {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Copy);
                std::lock_guard gpuLock(GuestMemory::GpuMutex());
                if (const auto localDevice = device.Load()) {
                    recordDeferredLabels(localDevice.get(), submission.queue);
                    const auto outcome = localDevice->CopyBuffer(copy->destination, copy->source, copy->bytes, 0, std::numeric_limits<std::size_t>::max(), 0, 0, submission.queue, [](std::span<const std::byte>, std::uint64_t) {});
                    if (outcome.path == 1 || outcome.path == 3) {
                        wroteOnGpu = true;
                        drained = false;
                    } else if (outcome.path == 2 && !Graphics::RegisteredReadableCovers(copy->destination, copy->bytes)) {
                        auto* recorder = Graphics::Recorder::Active();
                        if (recorder != nullptr && localDevice->StoresPendingOver(copy->destination, copy->bytes)) recorder->SyncThrough(copy->destination, copy->bytes);
                        if (!localDevice->StoresPendingOver(copy->destination, copy->bytes)) {
                            Graphics::StorageTexture::FlushPending(copy->source, copy->bytes, nullptr, "buffer copy source", Graphics::PublishScope::Whole);
                            if (recorder != nullptr) recorder->SyncThrough(copy->source, copy->bytes);
                            ++copiesToHostMemory;
                            orderedAlready = true;
                            drained = false;
                        }
                    }
                }
            }
        }
        if (drained && opcode == 0x50 && Pm4::DmaSource(packet) == 2 && Pm4::DmaDestination(packet) != 1) {
            const auto destination = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
            const std::size_t bytes = packet[6] & 0x3ffffffu;
            if (bytes != 0 && destination % 16 == 0 && bytes % 16 == 0 && GuestMemory::Accessible(reinterpret_cast<const void*>(destination), bytes, true)) {
                if (const auto localDevice = device.Load()) {
                    storeBufferFill(submission.queue, destination, bytes, {packet[2], packet[2], packet[2], packet[2]}, localDevice, false, false);
                    ++dmaFills;
                    wroteOnGpu = true;
                    drained = false;
                }
            }
        }
        if (drained) ++storesDrained;
    }

    static const bool drawDrain = std::getenv("APS5_DRAW_DRAIN") != nullptr;
    drawPacket = Pm4::DrawOpcode(opcode);
    sampleDump = Pm4::SampleDump(packet);
    if (sampleDump && !drainAll) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (const auto localDevice = device.Load()) {
            recordDeferredLabels(localDevice.get(), submission.queue);
            wroteOnGpu = localDevice->DumpSamplesOnGpu(Pm4::SampleDumpAddress(packet), queue.sampleDumpBlocks);
        }
    }

    if (header == FlipPacketHeader) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        static_cast<void>(Graphics::StorageTexture::StoreSmallPending("flip"));
    }

    static const bool syncFlip = std::getenv("APS5_SYNC_FLIP") != nullptr;
    const bool drains = drainAll ? ((Pm4::AccessesMemory(header) && opcode != 0x16) || opcode == 0x42 || opcode == 0x46 || opcode == 0x58 || header == FlipPacketHeader)
                                 : (!wroteOnGpu && !orderedAlready && (opcode == 0x49 || (opcode == 0x37 && !Pm4::WriteDataToRegister(packet)) || opcode == 0x40 || opcode == 0x45 || opcode == 0x50 || opcode == 0x83 || sampleDump || (drawPacket && drawDrain) || (header == FlipPacketHeader && syncFlip)));
    if (drains) {

        static const bool unlockedDrain = std::getenv("APS5_NO_UNLOCKED_DRAIN") == nullptr && !drainAll;

        bumpEpoch(&EpochBumps::drains);
        ++DrainEpochCounts().packets[header == FlipPacketHeader ? DrainEpochs::Flip : opcode & 0xffu];
        std::shared_ptr<VulkanDevice> draining;
        std::uint64_t epoch = 0;
        {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            if (profile) {
                ++drainCounts[header == FlipPacketHeader ? 0xffffu : opcode];
                ++drainTotal;
                if (std::chrono::steady_clock::now() - lastSyncReport > std::chrono::seconds(10)) {
                    lastSyncReport = std::chrono::steady_clock::now();
                    reportSync();
                }
            }
            draining = device.Load();

            recordDeferredLabels(draining.get(), submission.queue);
            if (draining != nullptr) {
                static_cast<void>(Graphics::StorageTexture::StoreDrawnLinear("drain"));
                if (unlockedDrain && draining->CanWaitUnlocked()) epoch = draining->SubmitAndEpoch();
                else draining->WaitIdle();
            }
            if (epoch == 0) draining.reset();
        }
        if (epoch != 0) {
            ++unlockedDrains;
            try {
                draining->WaitRecorded(epoch);
            } catch (...) {

                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
                std::lock_guard gpuLock(GuestMemory::GpuMutex());
                draining.reset();
                throw;
            }
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            draining->ReapRecorded(epoch);
            draining.reset();
        }
    }
    return drains;
}

void Driver::dumpSampleCounters(std::uint64_t address, std::uint32_t blocks) {
    std::uint64_t samples = 0;
    {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        auto* recorder = Graphics::Recorder::Active();
        require(recorder != nullptr, "occlusion counters without the command recorder are not implemented");
        recorder->CountSamples();
        samples = recorder->SamplesTotal();
    }
    constexpr std::uint64_t ready = 1ull << 63u;
    const auto first = static_cast<std::uint64_t>(std::countr_zero(blocks));
    for (std::uint64_t db = 0; db < Pm4::SampleDumpBlocks; ++db) {
        if (((blocks >> db) & 1u) == 0) continue;
        const std::uint64_t value = ready | (db == first ? samples : 0u);
        const auto bytes = std::as_bytes(std::span(&value, 1)).first(Pm4::SampleDumpBlockBytes);
        FrameRecorder::StoreGpuBytes(address + db * Pm4::SampleDumpStride, bytes, 8);
    }
}

bool Driver::enqueueSampleDumpPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, std::uint32_t blocks) {
    static const bool ordered = std::getenv("APS5_PIPELINE_DRAIN_SAMPLE_DUMPS") == nullptr;
    if (!ordered || opcode != 0x46 || queue != 0 || packet.size() < 4 || !Pm4::SampleDump(packet) || !DrawPipeline::Active() || !deferredLabels().labels.empty()) return false;
    const auto address = Pm4::SampleDumpAddress(packet);
    if (address == 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(address), Pm4::SampleDumpBytes, true)) return false;
    DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::SampleDump, [this, queue, address, blocks] {
        GuestMemory::SetCurrentPacket(0x46, queue);
        bool wrote = false;
        {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            if (const auto localDevice = device.Load()) {
                recordDeferredLabels(localDevice.get(), queue);
                wrote = localDevice->DumpSamplesOnGpu(address, blocks);
                if (!wrote) localDevice->WaitIdle();
            }
        }
        if (!wrote) dumpSampleCounters(address, blocks);
    }, {{address, address + Pm4::SampleDumpBytes}});
    ++sampleDumpsQueued;
    Graphics::Recorder::CountRecordedWork();
    return true;
}

bool Driver::copyOnGpuBehindPendingSource(const Pm4::MemoryCopy& copy, std::uint32_t queue) {
    constexpr std::size_t gpuStoreLimit = 65536;
    if (copy.bytes > gpuStoreLimit || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy.source), copy.bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy.destination), copy.bytes, true)) return false;
    static_cast<void>(Graphics::FlushDepthPlanes(copy.source, copy.bytes));
    const auto end = copy.source + copy.bytes;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{copy.source, end}}};
    const auto& queued = deferredLabels().labels;
    const bool labelQueued = std::any_of(queued.begin(), queued.end(), [&](const DeferredLabel& label) { return label.address < end && copy.source < label.address + label.size; });
    if (!labelQueued && !Graphics::Recorder::SnapshotWriteOverlaps(copy.source, copy.bytes) && !Graphics::StorageTexture::AnyPendingOverlaps(range) && !Graphics::AnyShadowedOverlaps(copy.source, copy.bytes)) return false;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Copy);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    if (localDevice == nullptr) return false;
    recordDeferredLabels(localDevice.get(), queue);
    if (!localDevice->StoresPendingOver(copy.source, copy.bytes) || !localDevice->GpuCopyPossible(copy.destination, copy.source, copy.bytes)) return false;
    const auto outcome = localDevice->CopyBuffer(copy.destination, copy.source, copy.bytes, 0, std::numeric_limits<std::size_t>::max(), 0, 0, queue, [](std::span<const std::byte>, std::uint64_t) {});
    if (outcome.path != 1 && outcome.path != 3) throw std::runtime_error("AGC driver: a DMA_DATA copy of up to 64 KiB that GpuCopyPossible accepted took copy path " + std::to_string(outcome.path));
    return true;
}

std::vector<std::byte> Driver::knownCopySource(const Pm4::MemoryCopy& copy) {
    static const bool enabled = std::getenv("APS5_PIPELINE_COPY_AT_COMMIT") == nullptr && std::getenv("APS5_CPU_STORES") == nullptr;
    constexpr std::size_t knownCopyLimit = 65536;
    if (!enabled || copy.bytes > knownCopyLimit) return {};
    std::vector<std::byte> bytes(copy.bytes);
    const auto queued = DrawPipeline::Queue0().StoredBytes(copy.source, copy.bytes, bytes);
    if (queued == DrawPipeline::QueuedWrite::Stored) return bytes;
    if (queued == DrawPipeline::QueuedWrite::Unknown) return {};
    static_cast<void>(Graphics::FlushDepthPlanes(copy.source, copy.bytes));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{copy.source, copy.source + copy.bytes}}};
    if (Graphics::StorageTexture::AnyPendingOverlaps(range) || Graphics::AnyShadowedOverlaps(copy.source, copy.bytes)) return {};
    if (!Graphics::Recorder::SnapshotWriteOverlaps(copy.source, copy.bytes)) {
        GuestMemory::Read(copy.source, bytes, 1);
        return bytes;
    }
    if (Graphics::Recorder::LookupStoredBytes(copy.source, bytes)) return bytes;
    return {};
}

bool Driver::enqueueDmaPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, const QueueState& state) {
    if (opcode != 0x50 || queue != 0 || packet.size() < 7 || !DrawPipeline::Active() || !deferredLabels().labels.empty()) return false;
    const auto source = ((packet[1] >> 29u) & 3u) | ((packet[6] >> 24u) & 4u) | ((packet[6] >> 25u) & 8u);
    if (Pm4::DmaDestination(packet) == Pm4::DmaSelectGds && gdsWorkPending(packet, device.Load().get())) return false;
    constexpr std::size_t immediateLimit = std::size_t{16} << 20u;
    constexpr std::size_t gpuStoreLimit = 65536;
    if (source == 2 && Pm4::DmaBytes(packet) > gpuStoreLimit && Pm4::DmaDestination(packet) != Pm4::DmaSelectGds) {
        const auto fillAddress = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
        const auto fillBytes = Pm4::DmaBytes(packet);
        const auto pattern = packet[2];
        if (fillAddress % 16 != 0 || fillBytes % 16 != 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(fillAddress), fillBytes, true) || !device.Load()) return false;
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::DmaFill, [this, queue, fillAddress, fillBytes, pattern] {
            GuestMemory::SetCurrentPacket(0x50, queue);
            if (const auto localDevice = device.Load()) {
                storeBufferFill(queue, fillAddress, fillBytes, {pattern, pattern, pattern, pattern}, localDevice, false, true);
                ++dmaFills;
            }
        }, {{fillAddress, fillAddress + fillBytes}});
        return true;
    }
    if (source == 2) {
        const auto store = Pm4::ResolveStore(packet, state, immediateLimit);
        if (!store.has_value() || store->Bytes().empty() || !GuestMemory::Accessible(reinterpret_cast<const void*>(store->address), store->Bytes().size(), true)) return false;
        const auto address = store->address;
        std::vector<std::byte> bytes(store->Bytes().begin(), store->Bytes().end());
        const auto size = bytes.size();
        const bool gds = Pm4::DmaDestination(packet) == Pm4::DmaSelectGds;
        const bool metadataFill = Pm4::DmaDestination(packet) != 1;
        const auto fillAddress = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
        const auto fillBytes = packet[6] & 0x3ffffffu;
        const auto pattern = packet[2];
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::DmaWrite, [this, queue, issued = gds ? 0 : issueLabelStore(queue, address, size), address, bytes = std::move(bytes), gds, metadataFill, fillAddress, fillBytes, pattern] {
            GuestMemory::SetCurrentPacket(0x50, queue);
            if (gds) {
                FrameRecorder::StoreGpuBytes(address, bytes);
                return;
            }
            if (metadataFill) {
                Graphics::NoteDepthMetadataFill(fillAddress, fillBytes, pattern);
                Graphics::NoteColorMetadataFill(fillAddress, fillBytes, pattern);
            }
            commitStore(queue, address, bytes, issued);
        }, {{address, address + size}});
        return true;
    }
    if (Pm4::DmaSource(packet) == 0 || Pm4::DmaSource(packet) == 3) Graphics::RequireNoMultisampleTarget(packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u), packet[6] & 0x3ffffffu, "a DMA copy");
    const auto copy = Pm4::DecodeMemoryCopy(packet);
    if (!copy.has_value() || copy->destination % 4 != 0 || copy->bytes % 4 != 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy->source), copy->bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy->destination), copy->bytes, true)) return false;
    if (auto known = knownCopySource(*copy); !known.empty()) {
        auto queued = known;
        DrawPipeline::Queue0().EnqueueStore([this, queue, issued = issueLabelStore(queue, copy->destination, copy->bytes), address = copy->destination, bytes = std::move(known)] {
            GuestMemory::SetCurrentPacket(0x50, queue);
            Graphics::NoteCopyDestination(address, bytes.size());
            commitStore(queue, address, bytes, issued);
        }, copy->destination, std::move(queued));
        ++dmaCopiesOfKnownBytes;
        return true;
    }
    DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::DmaCopy, [this, queue, issued = issueLabelStore(queue, copy->destination, copy->bytes), copy = *copy] {
        GuestMemory::SetCurrentPacket(0x50, queue);
        Graphics::NoteCopyDestination(copy.destination, copy.bytes);
        constexpr std::size_t gpuStoreLimit = 65536;
        if (copy.bytes > gpuStoreLimit) {
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Copy);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            if (const auto localDevice = device.Load()) {
                recordDeferredLabels(localDevice.get(), queue);
                const auto outcome = localDevice->CopyBuffer(copy.destination, copy.source, copy.bytes, 0, std::numeric_limits<std::size_t>::max(), 0, 0, queue, [](std::span<const std::byte>, std::uint64_t) {});
                if (outcome.path == 1 || outcome.path == 3) return;
                if (outcome.path == 2 && !Graphics::RegisteredReadableCovers(copy.destination, copy.bytes)) {
                    auto* recorder = Graphics::Recorder::Active();
                    if (recorder != nullptr && localDevice->StoresPendingOver(copy.destination, copy.bytes)) recorder->SyncThrough(copy.destination, copy.bytes);
                    if (!localDevice->StoresPendingOver(copy.destination, copy.bytes)) ++copiesToHostMemory;
                }
            }
        }
        if (copyOnGpuBehindPendingSource(copy, queue)) {
            ++pipelinedCopiesBehindPendingSources;
            return;
        }
        std::vector<std::byte> bytes(copy.bytes);
        GuestMemory::Read(copy.source, bytes, 1);
        commitStore(queue, copy.destination, bytes, issued);
    }, {{copy->destination, copy->destination + copy->bytes}}, 0, {}, {{copy->source, copy->source + copy->bytes}});
    return true;
}

bool Driver::enqueueResolvedStore(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, const QueueState& state) {
    static const bool enabled = std::getenv("APS5_CPU_STORES") == nullptr;
    static const bool queueDumps = std::getenv("APS5_PIPELINE_DRAIN_DUMPS") == nullptr;
    const bool clock = Pm4::CopiesGpuClockToMemory(packet);
    if (!enabled || !(clock || (opcode == 0x83 && queueDumps)) || queue != 0 || !DrawPipeline::Active() || !deferredLabels().labels.empty()) return false;
    constexpr std::size_t gpuStoreLimit = 65536;
    const auto store = Pm4::ResolveStore(packet, state, gpuStoreLimit);
    if (!store.has_value()) return false;
    const auto stored = store->Bytes();
    if (stored.empty()) return true;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(store->address), stored.size(), true)) return false;
    const auto address = store->address;
    std::vector<std::byte> bytes(stored.begin(), stored.end());
    auto queued = bytes;
    DrawPipeline::Queue0().EnqueueStore([this, opcode, queue, issued = issueLabelStore(queue, address, stored.size()), address, clock, bytes = std::move(bytes)] {
        GuestMemory::SetCurrentPacket(opcode, queue);
        commitStore(queue, address, bytes, issued, clock);
    }, address, std::move(queued));
    return true;
}

void Driver::commitStore(std::uint32_t queue, std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t issued, bool clock) {
    constexpr std::size_t gpuStoreLimit = 65536;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    Graphics::StorageTexture::FlushPending(address, bytes.size(), nullptr, "packet store", Graphics::PublishScope::PartialUnits);
    recordDeferredLabels(localDevice.get(), queue);
    int reason = 4;
    std::uint64_t stamp = 0;
    if (bytes.size() <= gpuStoreLimit && localDevice != nullptr) {
        stamp = ++eventSerial;
        reason = localDevice->WriteLabelOnGpu(address, bytes, GuestMemory::LabelStoreWidth(address, bytes.size()), stamp, queue);
    }
    if (reason == 0 || reason == 5 || reason == 6) {
        FrameRecorder::NoteGpuStore(address, bytes);
        noteLabelStore(address, bytes, stamp, queue, false, issued);
        if (reason == 0) ++storesOnGpu;
        else ++storesBehindCompletions;
    } else {
        const bool settled = localDevice == nullptr || reason == 1 || reason == 7 || (clock && reason == 3 && !localDevice->StoresPendingOver(address, bytes.size()));
        if (!settled) localDevice->WaitIdle();
        FrameRecorder::StoreGpuBytes(address, bytes);
        noteLabelStore(address, bytes, stamp != 0 ? stamp : ++eventSerial, queue, false, issued);
        if (reason == 7) ++storesSyncedUnimported;
        else if (settled) ++storesOnCpu;
        else ++storesDrained;
    }
    Graphics::Recorder::CloseLabelGroup(GuestMemory::TrackerGeneration());
    if (reason == 7) {
        localDevice->ReapAfterEarlyLabel(queue);
    }
}

bool Driver::labelPacketQueues(std::span<const std::uint32_t> packet, std::uint32_t opcode) {
    static const bool ordered = std::getenv("APS5_PIPELINE_DRAIN_LABELS") == nullptr;
    if (!ordered || !DeferLabels() || (opcode != 0x49 && opcode != 0x37) || !deferredLabels().labels.empty()) return false;
    if (Pm4::DecodeLabelWrite(packet).has_value()) return true;
    return opcode == 0x49 && ((packet[2] >> 29u) == 0 || (packet[3] | (static_cast<std::uint64_t>(packet[4]) << 32u)) == 0);
}

bool Driver::enqueueLabelPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, std::optional<std::uint32_t> interrupt) {
    if (!labelPacketQueues(packet, opcode)) return false;
    const bool endOfPipeInterrupt = interrupt.has_value();
    const auto label = Pm4::DecodeLabelWrite(packet);
    if (!label.has_value()) {
        if (opcode != 0x49) return false;
        const bool storesNothing = (packet[2] >> 29u) == 0 || (packet[3] | (static_cast<std::uint64_t>(packet[4]) << 32u)) == 0;
        if (!storesNothing) return false;
        if (!endOfPipeInterrupt) {
            ++noOpLabels;
            return true;
        }
    }
    std::uint64_t address = 0;
    std::size_t width = 0;
    std::vector<std::byte> bytes;
    std::vector<DrawPipeline::Range> writes;
    if (label.has_value()) {
        const auto stored = label->Bytes();
        address = label->address;
        width = label->Width();
        bytes.assign(stored.begin(), stored.end());
        writes.emplace_back(address, address + bytes.size());
    }
    if (endOfPipeInterrupt) {
        bumpEpoch(&EpochBumps::drains);
        ++DrainEpochCounts().queuedInterrupts;
    }
    auto stored = bytes;
    auto labelBytes = bytes;
    auto enqueue =[this, queue, issued = issueLabelStore(queue, address, labelBytes.size()), opcode, address, width, bytes = std::move(bytes), interrupt, writes, stored = std::move(stored)]() mutable {
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::EndOfPipe, [this, queue, issued, opcode, address, width, bytes = std::move(bytes), interrupt] {
            GuestMemory::SetCurrentPacket(opcode, queue);
            commitLabel(queue, issued, opcode, address, bytes, width, interrupt);
        }, std::move(writes), address, std::move(stored));
    };
    if (queue == 0 && DrawFinisher::Overlap() && DrawFinisher::Busy()) {
        DrawFinisher::Pending held;
        held.unknown = false;
        held.writes = std::move(writes);
        held.labelAddress = address;
        held.labelBytes = std::move(labelBytes);
        DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
        return true;
    }
    enqueue();
    return true;
}

void Driver::commitLabel(std::uint32_t queue, std::uint64_t issued, std::uint32_t opcode, std::uint64_t address, std::span<const std::byte> bytes, std::size_t width, std::optional<std::uint32_t> interrupt) {
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    recordDeferredLabels(localDevice.get(), queue);
    bool workOpen = Graphics::Recorder::HasOpenWork();
    int reason = localDevice != nullptr ? 0 : 1;
    if (!bytes.empty()) {
        const auto stamp = ++eventSerial;
        if (localDevice != nullptr && queue == 0 && Graphics::StorageTexture::StoreDrawnLinear("label") != 0) workOpen = true;
        const auto kind = opcode == 0x49 ? LabelWriteKind::Completion : LabelWriteKind::Store;
        reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(address, bytes, width, stamp, queue, true, kind) : 4;
        if (reason != 0 && reason != 5 && reason != 6) {
            if (reason != 1 && reason != 7 && localDevice != nullptr) localDevice->WaitIdle();
            FrameRecorder::StoreGpuLabels(address, bytes, width);
            KernelWakeSleepers_nid_no_patch();
        } else {
            FrameRecorder::NoteGpuStore(address, bytes);
        }
        noteLabelStore(address, bytes, stamp, queue, true, issued);
        Graphics::Recorder::CloseLabelGroup(GuestMemory::TrackerGeneration());
        countLabelOutcome(reason);
        ++immediateLabels;
    } else {
        ++noOpLabels;
    }
    if (interrupt.has_value()) {
        const auto context = *interrupt;
        bool deferred = false;
        if (bytes.empty() && localDevice != nullptr && queue == 0 && Graphics::StorageTexture::StoreDrawnLinear("interrupt") != 0) workOpen = true;
        if (localDevice != nullptr && (reason == 0 || reason == 5 || reason == 6)) {
            deferred = localDevice->AfterRecordedWork([this, queue, context] { deliverGuestEopInterrupt(queue, context); }, queue == 0);
            if (deferred && workOpen) localDevice->SubmitRecorded(queue == 0);
        }
        if (!deferred) deliverGuestEopInterrupt(queue, context);
    }
    if (reason == 7) {
        localDevice->ReapAfterEarlyLabel(queue);
    }
    submitDueAfterCommit(localDevice.get());
}

void Driver::submitDueAfterCommit(VulkanDevice* localDevice) {
    if (localDevice == nullptr) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto pending = Graphics::Recorder::PendingLabelSince();
    const auto age = pending.has_value() ? now - *pending : std::chrono::steady_clock::duration::zero();
    const bool due = pendingLabelDue(now, labelIdleDeadline()) && (pendingLabelDue(now, labelFlushBusyDeadline()) || !localDevice->SubmittedWorkRunning());
    const bool capped = batchCap() != 0 && Graphics::Recorder::RecordedWorkSinceSubmit() >= batchCap();
    if (!due && !capped) {
        submitIfGpuIdle(*localDevice, true);
        return;
    }
    static const bool holdWhileQueued = std::getenv("APS5_LABEL_HOLD_WHILE_QUEUED") != nullptr;
    if (holdWhileQueued && !capped && age < labelFlushBusyDeadline() && DrawPipeline::DueCheckQueuedBehindCommit()) return;
    const PerformanceTrace::SubmitCauseScope cause(due ? SubmitCause::LabelDeadline : SubmitCause::BatchCap);
    localDevice->SubmitRecorded(true);
}

}
