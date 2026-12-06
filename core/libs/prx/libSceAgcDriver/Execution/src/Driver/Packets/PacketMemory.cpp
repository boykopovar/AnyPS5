#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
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

bool gdsWritesPending(std::span<const std::uint32_t> packet, const VulkanDevice* localDevice) {
    const auto address = Pm4::GdsAddress() + packet[4];
    const auto bytes = static_cast<std::size_t>(Pm4::DmaBytes(packet));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + bytes}}};
    if (Graphics::Recorder::SnapshotWriteOverlaps(address, bytes) || Graphics::StorageTexture::AnyPendingOverlaps(range) || Graphics::AnyShadowedOverlaps(address, bytes)) return true;
    if (localDevice == nullptr || !Pm4::GdsImportable()) return false;
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    return localDevice->StoresPendingOver(address, bytes);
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
            bool workOpen = Graphics::Recorder::RecordedWorkSinceSubmit() != 0;
            int reason = localDevice != nullptr ? 0 : 1;
            if (label.has_value()) {
                const auto bytes = label->Bytes();
                const auto stamp = ++eventSerial;
                if (localDevice != nullptr && submission.queue == 0 && Graphics::StorageTexture::StoreDrawnLinear("label") != 0) workOpen = true;
                reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(label->address, bytes, stamp, submission.queue) : 4;
                if (reason == 1 || reason == 7) GuestMemory::Write(label->address, bytes, 4);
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
        if (Pm4::DmaSource(packet) == 0 || Pm4::DmaSource(packet) == 3) Graphics::RequireNoMultisampleTarget(packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u), packet[6] & 0x3ffffffu, "a DMA copy");
        if (Pm4::DmaSource(packet) == 2 && Pm4::DmaDestination(packet) != 1) {
            const auto address = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
            Graphics::NoteDepthMetadataFill(address, packet[6] & 0x3ffffffu, packet[2]);
            Graphics::NoteColorMetadataFill(address, packet[6] & 0x3ffffffu, packet[2]);
        }
    }
    if (!drainAll && !endOfPipeInterrupt && (opcode == 0x49 || opcode == 0x37)) {
        if (const auto label = Pm4::DecodeLabelWrite(packet)) {
            const auto bytes = label->Bytes();
            if (DeferLabels() && bytes.size() <= DeferredLabel::Capacity && bytes.size() % 4 == 0 && label->address % 4 == 0) {

                auto& deferred = deferredLabels();
                if (deferred.labels.empty()) deferred.since = std::chrono::steady_clock::now();
                auto& entry = deferred.labels.emplace_back();
                entry.address = label->address;
                entry.size = bytes.size();
                std::memcpy(entry.bytes.data(), bytes.data(), bytes.size());
                ++queuedLabels;
                wroteOnGpu = true;
            } else {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
                std::lock_guard gpuLock(GuestMemory::GpuMutex());
                const auto localDevice = device.Load();

                recordDeferredLabels(localDevice.get(), submission.queue);
                const auto stamp = ++eventSerial;
                const auto reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(label->address, bytes, stamp, submission.queue) : 4;
                wroteOnGpu = reason == 0 || reason == 5;
                if (reason == 1 || reason == 7) {

                    GuestMemory::Write(label->address, bytes, 4);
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
        } else if (gdsDestination && !gdsWritesPending(packet, device.Load().get())) {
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
                const auto reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(store->address, bytes, stamp, submission.queue) : 4;
                if (reason == 0 || reason == 1 || reason == 5 || reason == 7) noteLabelStore(store->address, bytes, stamp, submission.queue, false);
                if (reason == 0 || reason == 5) {
                    if (reason == 0) ++storesOnGpu;
                    else ++storesBehindCompletions;
                    wroteOnGpu = true;
                    drained = false;
                } else if (reason == 1 || reason == 7 || (reason == 3 && opcode == 0x40 && Pm4::CopyDataSource(packet) == Pm4::CopyDataGpuClockSource && !localDevice->StoresPendingOver(store->address, bytes.size()))) {
                    GuestMemory::Write(store->address, bytes, 1);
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
                                 : (!wroteOnGpu && !orderedAlready && (opcode == 0x49 || opcode == 0x37 || opcode == 0x40 || opcode == 0x45 || opcode == 0x50 || opcode == 0x83 || sampleDump || (drawPacket && drawDrain) || (header == FlipPacketHeader && syncFlip)));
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
        GuestMemory::Write(address + db * Pm4::SampleDumpStride, std::as_bytes(std::span(&value, 1)).first(Pm4::SampleDumpBlockBytes), 8);
    }
}

bool Driver::sampleDumpPacketQueues(std::span<const std::uint32_t> packet, std::uint32_t opcode) {
    static const bool ordered = std::getenv("APS5_PIPELINE_DRAIN_SAMPLE_DUMPS") == nullptr;
    if (!ordered || opcode != 0x46 || packet.size() < 4 || !Pm4::SampleDump(packet) || !DrawPipeline::Active() || !deferredLabels().labels.empty()) return false;
    const auto address = Pm4::SampleDumpAddress(packet);
    return address != 0 && GuestMemory::Accessible(reinterpret_cast<const void*>(address), Pm4::SampleDumpBytes, true);
}

bool Driver::enqueueSampleDumpPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, std::uint32_t blocks) {
    if (queue != 0 || !sampleDumpPacketQueues(packet, opcode)) return false;
    const auto address = Pm4::SampleDumpAddress(packet);
    auto enqueue = [this, queue, address, blocks] {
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
    };
    if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
        DrawFinisher::Pending held;
        held.unknown = false;
        held.inlineWrite = {address, address + Pm4::SampleDumpBytes};
        held.hasInlineWrite = true;
        DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
    } else {
        enqueue();
    }
    ++sampleDumpsQueued;
    Graphics::Recorder::CountRecordedWork();
    return true;
}

bool Driver::copyOnGpuBehindPendingSource(const Pm4::MemoryCopy& copy, std::uint32_t queue) {
    constexpr std::size_t gpuStoreLimit = 65536;
    if (copy.bytes > gpuStoreLimit || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy.source), copy.bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy.destination), copy.bytes, true)) return false;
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

bool Driver::enqueueDmaPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, const QueueState& state) {
    if (opcode != 0x50 || queue != 0 || packet.size() < 7 || !DrawPipeline::Active() || !deferredLabels().labels.empty()) return false;
    const auto source = ((packet[1] >> 29u) & 3u) | ((packet[6] >> 24u) & 4u) | ((packet[6] >> 25u) & 8u);
    if (Pm4::DmaDestination(packet) == Pm4::DmaSelectGds && (gdsWritesPending(packet, device.Load().get()) || DrawPipeline::Queue0().Overlaps(Pm4::GdsAddress() + packet[4], static_cast<std::size_t>(Pm4::DmaBytes(packet))))) return false;
    constexpr std::size_t immediateLimit = std::size_t{16} << 20u;
    constexpr std::size_t dmaFillThreshold = Graphics::Recorder::LabelTableBytes;
    if (source == 2 && Pm4::DmaBytes(packet) > dmaFillThreshold && Pm4::DmaDestination(packet) != Pm4::DmaSelectGds) {
        const auto fillAddress = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
        const auto fillBytes = Pm4::DmaBytes(packet);
        const auto pattern = packet[2];
        if (fillAddress % 16 == 0 && fillBytes % 16 == 0 && GuestMemory::Accessible(reinterpret_cast<const void*>(fillAddress), fillBytes, true) && device.Load()) {
            auto enqueue = [this, queue, fillAddress, fillBytes, pattern] {
                DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::DmaFill, [this, queue, fillAddress, fillBytes, pattern] {
                    GuestMemory::SetCurrentPacket(0x50, queue);
                    if (const auto localDevice = device.Load()) {
                        storeBufferFill(queue, fillAddress, fillBytes, {pattern, pattern, pattern, pattern}, localDevice, false, true);
                        ++dmaFills;
                    }
                }, {{fillAddress, fillAddress + fillBytes}});
            };
            if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
                DrawFinisher::Pending held;
                held.unknown = false;
                held.inlineWrite = {fillAddress, fillAddress + fillBytes};
                held.hasInlineWrite = true;
                DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
            } else {
                enqueue();
            }
            return true;
        }
        if (fillBytes > 65536) return false;
    }
    if (source == 2) {
        const auto store = Pm4::ResolveStore(packet, state, immediateLimit);
        if (!store.has_value() || store->Bytes().empty()) return false;
        const auto address = store->address;
        const auto size = store->Bytes().size();
        struct AccessibleWritePage {
            std::uint64_t gen = 0;
            std::uint64_t page = 0;
        };
        thread_local std::array<AccessibleWritePage, 64> writePages{};
        const auto allocGen = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        const auto firstPage = address >> 12u;
        const auto lastPage = (address + size - 1u) >> 12u;
        bool pageOk = false;
        if (firstPage == lastPage) {
            const auto& slot = writePages[static_cast<std::size_t>(firstPage & 63u)];
            pageOk = slot.gen == allocGen && slot.page == firstPage;
        }
        if (!pageOk) {
            if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), size, true)) return false;
            if (firstPage == lastPage) writePages[static_cast<std::size_t>(firstPage & 63u)] = {allocGen, firstPage};
        }
        const bool gds = Pm4::DmaDestination(packet) == Pm4::DmaSelectGds;
        const bool metadataFill = Pm4::DmaDestination(packet) != 1;
        const auto fillAddress = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
        const auto fillBytes = packet[6] & 0x3ffffffu;
        const auto pattern = packet[2];
        if (size <= 8u) {
            std::array<std::byte, 8> inlineBytes{};
            std::memcpy(inlineBytes.data(), store->Bytes().data(), size);
            const auto inlineSize = static_cast<std::uint8_t>(size);
            auto enqueue = [this, queue, address, inlineBytes, inlineSize, gds, metadataFill, fillAddress, fillBytes, pattern] {
                DrawPipeline::Queue0().EnqueueLabel(DrawPipeline::CommitKind::DmaWrite, [this, queue, address, inlineBytes, inlineSize, gds, metadataFill, fillAddress, fillBytes, pattern] {
                    GuestMemory::SetCurrentPacket(0x50, queue);
                    const auto span = std::span<const std::byte>(inlineBytes.data(), inlineSize);
                    if (gds) {
                        GuestMemory::Write(address, span, 1);
                        return;
                    }
                    if (metadataFill) {
                        Graphics::NoteDepthMetadataFill(fillAddress, fillBytes, pattern);
                        Graphics::NoteColorMetadataFill(fillAddress, fillBytes, pattern);
                    }
                    commitStore(queue, address, span);
                }, address, std::span<const std::byte>(inlineBytes.data(), inlineSize));
            };
            if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
                DrawFinisher::Pending held;
                held.unknown = false;
                held.inlineWrite = {address, address + size};
                held.hasInlineWrite = true;
                DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
            } else {
                enqueue();
            }
            return true;
        }
        std::vector<std::byte> bytes(store->Bytes().begin(), store->Bytes().end());
        auto heldBytes = std::make_shared<std::vector<std::byte>>(std::move(bytes));
        auto enqueue = [this, queue, address, heldBytes, size, gds, metadataFill, fillAddress, fillBytes, pattern] {
            DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::DmaWrite, [this, queue, address, heldBytes, gds, metadataFill, fillAddress, fillBytes, pattern] {
                GuestMemory::SetCurrentPacket(0x50, queue);
                if (gds) {
                    GuestMemory::Write(address, *heldBytes, 1);
                    return;
                }
                if (metadataFill) {
                    Graphics::NoteDepthMetadataFill(fillAddress, fillBytes, pattern);
                    Graphics::NoteColorMetadataFill(fillAddress, fillBytes, pattern);
                }
                commitStore(queue, address, *heldBytes);
            }, {{address, address + size}});
        };
        if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
            DrawFinisher::Pending held;
            held.unknown = false;
            held.inlineWrite = {address, address + size};
            held.hasInlineWrite = true;
            DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
        } else {
            enqueue();
        }
        return true;
    }
    if (Pm4::DmaSource(packet) == 0 || Pm4::DmaSource(packet) == 3) Graphics::RequireNoMultisampleTarget(packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u), packet[6] & 0x3ffffffu, "a DMA copy");
    const auto copy = Pm4::DecodeMemoryCopy(packet);
    if (!copy.has_value() || copy->destination % 4 != 0 || copy->bytes % 4 != 0 || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy->source), copy->bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(copy->destination), copy->bytes, true)) return false;
    auto enqueue = [this, queue, copy = *copy] {
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::DmaCopy, [this, queue, copy] {
            DrawPipeline::Queue0().ReleaseRunningReads();
            GuestMemory::SetCurrentPacket(0x50, queue);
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
            commitStore(queue, copy.destination, bytes);
        }, {{copy.destination, copy.destination + copy.bytes}}, 0, {}, {{copy.source, copy.source + copy.bytes}});
    };
    if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
        DrawFinisher::Pending held;
        held.unknown = true;
        DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
    } else {
        enqueue();
    }
    return true;
}

bool Driver::enqueueConstantRamDump(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, const QueueState& state) {
    static const bool enabled = std::getenv("APS5_PIPELINE_DRAIN_DUMPS") == nullptr && std::getenv("APS5_CPU_STORES") == nullptr;
    if (!enabled || opcode != 0x83 || queue != 0 || !DrawPipeline::Active() || !deferredLabels().labels.empty()) return false;
    constexpr std::size_t gpuStoreLimit = 65536;
    const auto store = Pm4::ResolveStore(packet, state, gpuStoreLimit);
    if (!store.has_value()) return false;
    const auto stored = store->Bytes();
    if (stored.empty()) return true;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(store->address), stored.size(), true)) return false;
    const auto address = store->address;
    const auto size = stored.size();
    std::vector<std::byte> bytes(stored.begin(), stored.end());
    auto queued = bytes;
    auto enqueue = [this, queue, address, bytes = std::move(bytes), queued = std::move(queued)]() mutable {
        DrawPipeline::Queue0().EnqueueStore([this, queue, address, bytes = std::move(bytes)] {
            GuestMemory::SetCurrentPacket(0x83, queue);
            commitStore(queue, address, bytes);
        }, address, std::move(queued));
    };
    if (DrawFinisher::Overlap() && DrawFinisher::Busy()) {
        DrawFinisher::Pending held;
        held.unknown = false;
        held.inlineWrite = {address, address + size};
        held.hasInlineWrite = true;
        DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
    } else {
        enqueue();
    }
    return true;
}

void Driver::commitStore(std::uint32_t queue, std::uint64_t address, std::span<const std::byte> bytes) {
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
        reason = localDevice->WriteLabelOnGpu(address, bytes, stamp, queue);
    }
    if (reason == 0 || reason == 5 || reason == 6) {
        noteLabelStore(address, bytes, stamp, queue, false);
        if (reason == 0) ++storesOnGpu;
        else ++storesBehindCompletions;
    } else {
        if (reason != 1 && reason != 7 && localDevice != nullptr) localDevice->WaitIdle();
        GuestMemory::Write(address, bytes, 1);
        noteLabelStore(address, bytes, stamp != 0 ? stamp : ++eventSerial, queue, false);
        if (reason == 7) ++storesSyncedUnimported;
        else ++storesOnCpu;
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
    std::array<std::byte, 8> inlineBytes{};
    std::uint8_t inlineSize = 0;
    std::vector<std::byte> heapBytes;
    if (label.has_value()) {
        const auto stored = label->Bytes();
        address = label->address;
        if (stored.size() <= inlineBytes.size()) {
            inlineSize = static_cast<std::uint8_t>(stored.size());
            std::memcpy(inlineBytes.data(), stored.data(), inlineSize);
        } else {
            heapBytes.assign(stored.begin(), stored.end());
        }
    }
    if (endOfPipeInterrupt) {
        bumpEpoch(&EpochBumps::drains);
        ++DrainEpochCounts().queuedInterrupts;
    }
    if (heapBytes.empty() && !interrupt.has_value() && inlineSize != 0) {
        const auto span = std::span<const std::byte>(inlineBytes.data(), inlineSize);
        if (queue == 0 && DrawFinisher::Overlap() && DrawFinisher::Busy()) {
            DrawFinisher::Get().EnqueueFastLabel(&Driver::commitFastLabelBatch, this, queue, static_cast<std::uint8_t>(opcode), address, span);
            return true;
        }
        DrawPipeline::Queue0().EnqueueFastLabel(&Driver::commitFastLabelBatch, this, queue, static_cast<std::uint8_t>(opcode), address, span);
        return true;
    }
    if (heapBytes.empty()) {
        auto enqueue = [this, queue, opcode, address, inlineBytes, inlineSize, interrupt]() {
            const auto span = std::span<const std::byte>(inlineBytes.data(), inlineSize);
            DrawPipeline::Queue0().EnqueueLabel(DrawPipeline::CommitKind::EndOfPipe, [this, queue, opcode, address, inlineBytes, inlineSize, interrupt] {
                GuestMemory::SetCurrentPacket(opcode, queue);
                commitLabel(queue, address, std::span<const std::byte>(inlineBytes.data(), inlineSize), interrupt);
            }, address, span);
        };
        if (queue == 0 && DrawFinisher::Overlap() && DrawFinisher::Busy()) {
            DrawFinisher::Pending held;
            held.unknown = false;
            if (inlineSize != 0) {
                held.inlineWrite = {address, address + inlineSize};
                held.hasInlineWrite = true;
                held.labelAddress = address;
                held.inlineLabel = inlineBytes;
                held.inlineLabelSize = inlineSize;
            }
            DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
            return true;
        }
        enqueue();
        return true;
    }
    std::vector<DrawPipeline::Range> writes;
    writes.emplace_back(address, address + heapBytes.size());
    auto stored = heapBytes;
    auto labelBytes = heapBytes;
    auto enqueue = [this, queue, opcode, address, bytes = std::move(heapBytes), interrupt, writes = std::move(writes), stored = std::move(stored)]() mutable {
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::EndOfPipe, [this, queue, opcode, address, bytes = std::move(bytes), interrupt] {
            GuestMemory::SetCurrentPacket(opcode, queue);
            commitLabel(queue, address, bytes, interrupt);
        }, std::move(writes), address, std::move(stored));
    };
    if (queue == 0 && DrawFinisher::Overlap() && DrawFinisher::Busy()) {
        DrawFinisher::Pending held;
        held.unknown = false;
        held.writes.emplace_back(address, address + labelBytes.size());
        held.labelAddress = address;
        held.labelBytes = std::move(labelBytes);
        DrawFinisher::Get().Enqueue(std::move(enqueue), std::move(held));
        return true;
    }
    enqueue();
    return true;
}

void Driver::commitFastLabelBatch(void* context, std::uint32_t queue, std::span<const DrawPipeline::FastLabelEntry> labels) {
    if (labels.empty()) return;
    auto& self = *static_cast<Driver*>(context);
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = self.device.Load();
    self.recordDeferredLabels(localDevice.get(), queue);
    if (localDevice != nullptr && queue == 0) static_cast<void>(Graphics::StorageTexture::StoreDrawnLinear("label"));
    bool first = true;
    bool wokeCpu = false;
    for (const auto& entry : labels) {
        if (entry.size == 0) continue;
        GuestMemory::SetCurrentPacket(entry.opcode, queue);
        const auto bytes = std::span<const std::byte>(entry.bytes.data(), entry.size);
        const auto stamp = ++self.eventSerial;
        const int reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(entry.address, bytes, stamp, queue, first, false) : 4;
        first = false;
        if (reason != 0 && reason != 5 && reason != 6) {
            if (reason != 1 && reason != 7 && localDevice != nullptr) localDevice->WaitIdle();
            GuestMemory::Write(entry.address, bytes, 4);
            wokeCpu = true;
        }
        self.noteLabelStore(entry.address, bytes, stamp, queue);
        countLabelOutcome(reason);
        ++immediateLabels;
    }
    if (wokeCpu) KernelWakeSleepers_nid_no_patch();
    Graphics::Recorder::CloseLabelGroup(GuestMemory::TrackerGeneration());
    thread_local std::uint32_t batchSubmitChecks = 0;
    if (!DrawPipeline::Queue0().Busy() || (++batchSubmitChecks & 7u) == 0u) {
        self.submitDueAfterCommit(localDevice.get());
    }
}

void Driver::commitLabel(std::uint32_t queue, std::uint64_t address, std::span<const std::byte> bytes, std::optional<std::uint32_t> interrupt) {
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    recordDeferredLabels(localDevice.get(), queue);
    bool workOpen = Graphics::Recorder::RecordedWorkSinceSubmit() != 0;
    int reason = localDevice != nullptr ? 0 : 1;
    if (!bytes.empty()) {
        const auto stamp = ++eventSerial;
        if (localDevice != nullptr && queue == 0 && Graphics::StorageTexture::StoreDrawnLinear("label") != 0) workOpen = true;
        reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(address, bytes, stamp, queue, true, false) : 4;
        if (reason != 0 && reason != 5 && reason != 6) {
            if (reason != 1 && reason != 7 && localDevice != nullptr) localDevice->WaitIdle();
            GuestMemory::Write(address, bytes, 4);
            KernelWakeSleepers_nid_no_patch();
        }
        noteLabelStore(address, bytes, stamp, queue);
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
    if (reason == 7 && localDevice != nullptr) {
        localDevice->ReapAfterEarlyLabel(queue);
    }
    thread_local std::uint32_t labelSubmitChecks = 0;
    if (interrupt.has_value() || !DrawPipeline::Queue0().Busy() || (++labelSubmitChecks & 7u) == 0u) {
        submitDueAfterCommit(localDevice.get());
    }
}

void Driver::submitDueAfterCommit(VulkanDevice* localDevice) {
    if (localDevice == nullptr) {
        return;
    }
    const auto pending = Graphics::Recorder::PendingLabelSince();
    const auto age = pending.has_value() ? std::chrono::steady_clock::now() - *pending : std::chrono::steady_clock::duration::zero();
    const auto* recorder = Graphics::Recorder::Active();
    const bool passOpen = recorder != nullptr && recorder->RenderPassOpen();
    const bool due = pending.has_value() && age >= labelIdleDeadline() && (age >= labelFlushBusyDeadline() || (!passOpen && !localDevice->SubmittedWorkRunning()));
    const bool capped = batchCap() != 0 && Graphics::Recorder::RecordedWorkSinceSubmit() >= (passOpen ? 4 * batchCap() : batchCap());
    if (!due && !capped) return;
    const PerformanceTrace::SubmitCauseScope cause(due ? SubmitCause::LabelDeadline : SubmitCause::BatchCap);
    localDevice->SubmitRecorded(true);
}

}
