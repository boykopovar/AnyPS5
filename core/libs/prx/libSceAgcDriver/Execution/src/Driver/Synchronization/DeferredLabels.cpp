#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelDeadlines.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/LabelDemand.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libkernel/Time/include/SleepWake.hpp"
#include "ThreadOwned.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace AgcDriver::DriverDetail {

void AddActiveLabelWaiter() {
    activeLabelWaiters.fetch_add(1u, std::memory_order_relaxed);
}

void RemoveActiveLabelWaiter() {
    activeLabelWaiters.fetch_sub(1u, std::memory_order_relaxed);
}

DeferredLabels& deferredLabels() {
    struct Slot {};
    auto* deferred = HostThreadSlot<DeferredLabels*, Slot>::Get();
    if (deferred == nullptr) {
        ShaderRecompiler::ThreadOwned(deferred);
        HostThreadSlot<DeferredLabels*, Slot>::Set(deferred);
    }
    return *deferred;
}

bool DeferLabels() {

    static const bool defer = std::getenv("APS5_LABEL_LOCK_EACH") == nullptr && std::getenv("APS5_DRAIN_COMPLETION_LABELS") == nullptr;
    return defer;
}

bool QueuedLabelTable() {
    static const bool enabled = std::getenv("APS5_NO_QUEUED_LABELS") == nullptr && std::getenv("APS5_NO_LABEL_BATCHING") == nullptr;
    return enabled;
}

bool LabelBatchSubmit() {
    static const bool enabled = std::getenv("APS5_NO_LABEL_BATCH_SUBMIT") == nullptr && std::getenv("APS5_NO_LABEL_BATCHING") == nullptr;
    return enabled;
}

std::size_t& queuedLabelsNoted() {
    static thread_local std::size_t noted = 0;
    return noted;
}

bool NeedsRecordedLabels(std::uint32_t header) {
    if (header == FlipPacketHeader) return true;
    switch ((header >> 8u) & 0xffu) {
        case 0x10: case 0x11: case 0x12: case 0x13: case 0x26: case 0x28: case 0x2a: case 0x2f:
        case 0x42: case 0x46: case 0x58: case 0x68: case 0x69: case 0x76: case 0x78: case 0x79: case 0x7a: case 0x81: case 0x8e:
            return false;
        default: return true;
    }
}

bool PacketLocksItself(std::uint32_t header) {
    if (header == FlipPacketHeader) return true;
    switch ((header >> 8u) & 0xffu) {
        case 0x15: case 0x16: case 0x27: case 0x2d: case 0x35: case 0x24: case 0x25: case 0x2c: case 0x38: return true;
        default: return false;
    }
}

bool Driver::labelTryEachPacket() {
    static const bool each = std::getenv("APS5_LABEL_TRY_EACH_PACKET") != nullptr;
    return each;
}

namespace {

const LabelDeadlines& labelDeadlines() {
    static const LabelDeadlines value = ReadLabelDeadlines(std::getenv("APS5_LABEL_FLUSH_US"), std::getenv("APS5_LABEL_IDLE_FLUSH_US"), LabelBatchSubmit());
    return value;
}

}

std::chrono::microseconds Driver::labelFlushDeadline() {
    return labelDeadlines().waiter;
}

std::chrono::microseconds Driver::labelIdleDeadline() {
    return EffectiveLabelIdleDeadline(labelDeadlines());
}

std::chrono::microseconds Driver::labelIdleFallbackDeadline() {
    return labelDeadlines().idle;
}

std::chrono::microseconds Driver::labelFlushBusyDeadline() {
    static const std::chrono::microseconds value = [] {
        const char* text = std::getenv("APS5_LABEL_FLUSH_BUSY_US");
        return std::max(labelFlushDeadline(), std::chrono::microseconds(text ? std::atoi(text) : 1000));
    }();
    return value;
}

std::chrono::microseconds Driver::labelTrappedDeadline() {
    static const std::chrono::microseconds value = ReadTrappedLabelDeadline(std::getenv("APS5_LABEL_TRAPPED_FLUSH_US"), labelFlushBusyDeadline());
    return value;
}

bool Driver::pendingLabelDue(std::chrono::steady_clock::time_point now, std::chrono::microseconds deadline) {
    const auto pending = Graphics::Recorder::PendingLabelSince();
    if (!pending.has_value() || now - *pending < deadline) return false;
    Graphics::LabelDemand::NoteDeadline();
    const auto uncovered = Graphics::Recorder::PendingUncoveredLabelSince();
    if (uncovered.has_value() && now - *uncovered >= deadline) return true;
    if (now - *pending >= std::max(deadline, labelTrappedDeadline())) return true;
    if (uncovered.has_value() || Graphics::LabelDemand::StillClosed()) return false;
    Graphics::Recorder::UncoverPendingLabels();
    return true;
}

bool Driver::labelFlushDue() {
    if (QueuedLabelTable() && !deferredLabels().labels.empty()) Get().recordQueuedLabelsByTry(GuestMemory::GpuLockThreadTag(), pollLabelRecords);
    return pendingLabelDue(std::chrono::steady_clock::now(), labelFlushDeadline());
}

bool Driver::completionsPending() {
    return Graphics::Recorder::PendingCompletionLabels() != 0 || Graphics::Recorder::PendingWriteBackCompletions() != 0;
}

bool Driver::reapEachPacket() {

    static const bool each = std::getenv("APS5_REAP_EACH_PACKET") != nullptr;
    return each;
}

std::uint64_t Driver::batchCap() {
    static const std::uint64_t value = [] {
        const char* text = std::getenv("APS5_BATCH_CAP");
        return text ? std::strtoull(text, nullptr, 10) : 128ull;
    }();
    return value;
}

bool Driver::submitIfGpuIdle(VulkanDevice& localDevice, bool draws) {
    if (!Graphics::Recorder::IdleProbeDue(batchIdleCap())) return false;
    Graphics::Recorder::NoteIdleProbe();
    if (localDevice.SubmittedWorkRunning()) return false;
    const PerformanceTrace::SubmitCauseScope cause(SubmitCause::GpuIdle);
    localDevice.SubmitRecorded(draws);
    Graphics::Recorder::NoteEarlySubmit();
    return true;
}

bool Driver::submitStrandedWork(VulkanDevice& localDevice) {
    if (!localDevice.OpenCompletionPending() || runningWorkers.load(std::memory_order_acquire) != 0 || orderHolders.load(std::memory_order_acquire) != 0) return false;
    if (DrawPipeline::Queue0().Busy() || DrawFinisher::Busy() || localDevice.SubmittedWorkRunning()) return false;
    const PerformanceTrace::SubmitCauseScope cause(SubmitCause::GpuIdle);
    localDevice.SubmitRecorded(false);
    return true;
}

std::uint64_t Driver::batchIdleCap() {
    static const std::uint64_t value = [] {
        const char* text = std::getenv("APS5_BATCH_IDLE_CAP");
        return text ? std::strtoull(text, nullptr, 10) : 0ull;
    }();
    return value;
}

void Driver::recordDeferredLabels(VulkanDevice* localDevice, std::uint32_t queue) {
    auto& deferred = deferredLabels();
    if (deferred.labels.empty()) return;

    static thread_local std::vector<DeferredLabel>* recording = nullptr;
    auto& labels = ShaderRecompiler::ThreadOwned(recording);
    labels.clear();
    labels.swap(deferred.labels);
    struct Clear {
        std::vector<DeferredLabel>& labels;
        std::uint32_t queue;
        VulkanDevice* device;
        ~Clear() {
            const bool failed = std::uncaught_exceptions() != 0;
            if (failed) NoteResultWarning(ResultWarning::LabelsDropped);
            if (failed) std::fprintf(stderr, "[gpu] queue 0x%x dropped %zu queued labels: their record failed\n", queue, labels.size());
            if (failed && device != nullptr) {
                device->DropEarlyLabelReap();
            }
            labels.clear();

            Graphics::Recorder::CloseLabelGroup(failed ? 0 : GuestMemory::TrackerGeneration());

            Graphics::Recorder::ForgetQueuedLabels();
            queuedLabelsNoted() = 0;
        }
    } clear{labels, queue, localDevice};
    bool first = true;
    for (const auto& label : labels) {
        const auto bytes = std::span<const std::byte>(label.bytes).first(label.size);
        const auto stamp = ++eventSerial;
        const auto kind = label.completion ? LabelWriteKind::Completion : LabelWriteKind::Store;
        const int reason = localDevice != nullptr ? localDevice->WriteLabelOnGpu(label.address, bytes, stamp, queue, first, kind) : 4;
        first = false;
        countLabelOutcome(reason);
        if (reason != 0 && reason != 5) {
            if (reason != 1 && reason != 7 && localDevice != nullptr) localDevice->WaitIdle();
            FrameRecorder::StoreGpuBytes(label.address, bytes, 4);
            KernelWakeSleepers_nid_no_patch();
        } else {
            FrameRecorder::NoteGpuStore(label.address, bytes);
        }
        noteLabelStore(label.address, bytes, stamp, queue);
    }
    if (localDevice != nullptr) {
        localDevice->ReapAfterEarlyLabel(queue);
    }
    ++labelGroups;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;

    if (profile && (labelGroups.load(std::memory_order_relaxed) & 63u) == 0 && std::chrono::steady_clock::now() - lastSyncReport > std::chrono::seconds(10)) {
        lastSyncReport = std::chrono::steady_clock::now();
        reportSync();
    }
}

bool Driver::recordLabelsForPacket(VulkanDevice* localDevice, std::uint32_t queue) {
    static const bool packetFlush = !LabelBatchSubmit() && std::getenv("APS5_NO_LABEL_PACKET_FLUSH") == nullptr;

    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (!deferredLabels().labels.empty()) {
        recordDeferredLabels(localDevice, queue);
        ++packetLockRecords;
        if (profile) packetLockRecordUs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
    }
    if (localDevice == nullptr || !packetFlush || !Graphics::Recorder::PendingLabelSince().has_value()) return false;

    const auto submitStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    localDevice->SubmitRecorded(queue == 0);
    ++packetLockSubmits;
    if (profile) packetLockSubmitUs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - submitStart).count());
    return true;
}

void Driver::recordQueuedLabelsBeforeRead(std::uint32_t queue) {
    if (deferredLabels().labels.empty()) return;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    recordDeferredLabels(localDevice.get(), queue);
}

bool Driver::recordQueuedLabelsAfterCapture(std::uint32_t queue, std::span<const ShaderRecompiler::MemoryRegion> regions) {
    const auto& labels = deferredLabels().labels;
    if (labels.empty()) return false;
    for (const auto& label : labels) {
        for (const auto& region : regions) {
            if (label.address < region.guestAddress + region.bytes.size() && region.guestAddress < label.address + label.size) {
                recordQueuedLabelsBeforeRead(queue);
                ++captureRetries;
                return true;
            }
        }
    }
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
    if (!gpuLock.try_lock()) {
        ++triesFailed[TryCapture];
        return false;
    }
    const auto localDevice = device.Load();
    recordDeferredLabels(localDevice.get(), queue);
    ++captureTryRecords;
    return false;
}

namespace {

std::atomic<void (*)()> captureCheckHook{nullptr};
std::atomic<void (*)()> drawEntryHook{nullptr};

struct RecapturingTag {};
using Recapturing = HostThreadSlot<bool, RecapturingTag>;

}

void Driver::SetCaptureCheckHook(void (*hook)()) {
    captureCheckHook.store(hook, std::memory_order_release);
}

void Driver::runCaptureCheckHook() {
    if (const auto hook = captureCheckHook.load(std::memory_order_acquire)) hook();
}

void Driver::SetDrawEntryHook(void (*hook)()) {
    drawEntryHook.store(hook, std::memory_order_release);
}

void Driver::runDrawEntryHook() {
    if (const auto hook = drawEntryHook.load(std::memory_order_acquire)) hook();
}

bool Driver::capturedMemoryChanged(std::span<const ShaderRecompiler::MemoryRegion> regions, std::span<Graphics::GuestMemorySnapshot> compared, const PreparedShaderState::UserDataLink* linking, bool required) {
    if (Recapturing::Get()) return false;
    if (!required && !unsatisfiedWaitPending()) {
        ++captureChecksSkipped;
        return false;
    }
    ++captureChecks;
    if (DrawPipeline::HoldsKnownStores() && compared.empty()) {
        auto& pipeline = DrawPipeline::Queue0();
        const auto answered = [&](const ShaderRecompiler::MemoryRegion& region) {
            if (region.bytes.empty() || !pipeline.Overlaps(region.guestAddress, region.bytes.size())) return false;
            std::vector<DrawPipeline::Range> unwritten;
            if (!pipeline.LeavesBytes(region.guestAddress, region.bytes, &unwritten)) return false;
            return std::none_of(unwritten.begin(), unwritten.end(), [&](const DrawPipeline::Range& part) { return GuestMemory::CompareMapped(part.first, region.bytes.subspan(part.first - region.guestAddress, part.second - part.first)) == GuestMemory::Compare::Differs; });
        };
        if (std::any_of(regions.begin(), regions.end(), answered)) {
            return std::any_of(regions.begin(), regions.end(), [&](const ShaderRecompiler::MemoryRegion& region) { return !region.bytes.empty() && !answered(region) && GuestMemory::CompareMapped(region.guestAddress, region.bytes) == GuestMemory::Compare::Differs; });
        }
    }
    const bool mark = compared.size() == regions.size();
    std::vector<VouchedRegions> vouched;
    if (linking != nullptr && vouchedValidation() && !validateLegacy()) linking->VouchRegions(regions, vouched);
    for (std::size_t i = 0, range = 0; i < regions.size(); ++i) {
        while (range < vouched.size() && i >= vouched[range].end) ++range;
        if (range < vouched.size() && i >= vouched[range].begin) {
            if (mark) compared[i].compared = true;
            continue;
        }
#ifndef _WIN32
        constexpr std::uint64_t PageMask = ~std::uint64_t{4095};
        const auto page = regions[i].guestAddress & PageMask;
        const auto onPage = [&](std::size_t at) { return !regions[at].bytes.empty() && (regions[at].guestAddress & PageMask) == page && ((regions[at].guestAddress + regions[at].bytes.size() - 1u) & PageMask) == page; };
        std::size_t last = i;
        std::uint64_t low = regions[i].guestAddress;
        std::uint64_t high = regions[i].guestAddress + regions[i].bytes.size();
        if (onPage(i)) {
            const auto nextVouched = range < vouched.size() ? vouched[range].begin : regions.size();
            while (last + 1u < regions.size() && last + 1u < nextVouched && onPage(last + 1u)) {
                ++last;
                low = std::min(low, regions[last].guestAddress);
                high = std::max<std::uint64_t>(high, regions[last].guestAddress + regions[last].bytes.size());
            }
        }
        if (last > i) {
            struct PageCompareScratch {};
            auto& copy = HostThreadLocal<std::vector<std::byte>, PageCompareScratch>();
            if (copy.size() < high - low) copy.resize(4096u);
            for (std::size_t at = i; at <= last; ++at) GuestMemory::NoteCompareMapped(regions[at].guestAddress, regions[at].bytes.size());
            if (GuestMemory::CopyMapped(low, std::span(copy).first(high - low)) == GuestMemory::Compare::Equal) {
                for (std::size_t at = i; at <= last; ++at) {
                    if (std::memcmp(copy.data() + (regions[at].guestAddress - low), regions[at].bytes.data(), regions[at].bytes.size()) != 0) return true;
                    if (mark) compared[at].compared = true;
                }
                i = last;
                continue;
            }
            for (std::size_t at = i; at <= last; ++at) {
                const auto outcome = GuestMemory::CompareMapped(regions[at].guestAddress, regions[at].bytes);
                if (outcome == GuestMemory::Compare::Differs) return true;
                if (mark && outcome == GuestMemory::Compare::Equal) compared[at].compared = true;
            }
            i = last;
            continue;
        }
#endif
        const auto outcome = GuestMemory::CompareMapped(regions[i].guestAddress, regions[i].bytes);
        if (outcome == GuestMemory::Compare::Differs) return true;
        if (mark && outcome == GuestMemory::Compare::Equal) compared[i].compared = true;
    }
    return false;
}

Driver::RecaptureScope::RecaptureScope() {
    Recapturing::Set(true);
    ++captureChangeRetries;
}

Driver::RecaptureScope::~RecaptureScope() {
    Recapturing::Set(false);
}

bool& Driver::specializedImageSelectors() {
    thread_local bool specialized = false;
    return specialized;
}

Driver::SpecializedSelectorsScope::SpecializedSelectorsScope() : previous(specializedImageSelectors()) {
    specializedImageSelectors() = true;
}

Driver::SpecializedSelectorsScope::~SpecializedSelectorsScope() {
    specializedImageSelectors() = previous;
}

void Driver::noteQueuedLabels(std::uint32_t queue) {
    static const bool installed = (Graphics::Recorder::SetQueuedLabelRecorder(&Driver::recordQueuedLabelsFromHook), true);
    (void)installed;
    const auto& labels = deferredLabels().labels;
    for (auto& noted = queuedLabelsNoted(); noted < labels.size(); ++noted) {
        const auto& label = labels[noted];
        Graphics::Recorder::NoteQueuedLabel(label.address, std::span<const std::byte>(label.bytes).first(label.size), ++eventSerial, queue);
    }
}

void Driver::recordQueuedLabelsByTry(std::uint32_t queue, std::atomic<std::uint64_t>& counter) {
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
    if (!gpuLock.try_lock()) {
        ++triesFailed[TryPollRecord];
        return;
    }
    const auto localDevice = device.Load();
    recordDeferredLabels(localDevice.get(), queue);
    ++counter;
}

void Driver::recordQueuedLabelsFromHook() {
    if (deferredLabels().labels.empty()) return;
    auto& driver = Get();
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = driver.device.Load();
    driver.recordDeferredLabels(localDevice.get(), GuestMemory::GpuLockThreadTag());
    ++hookLabelRecords;
}

}
