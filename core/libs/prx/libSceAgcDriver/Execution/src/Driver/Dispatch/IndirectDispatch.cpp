#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/IndirectDispatch.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace AgcDriver::DriverDetail {

namespace {

const char* IndirectPathName(int path) {
    switch (path) {
    case IndirectGpu: return "gpu-side";
    case IndirectPendingImage: return "pending image results";
    case IndirectCopiedWrite: return "pending label or copied write";
    case IndirectNotImported: return "not imported";
    case IndirectThreadDimensions: return "thread dimensions";
    case IndirectFillKernel: return "fill kernel";
    case IndirectMisaligned: return "misaligned";
    case IndirectDisabled: return "disabled";
    case IndirectWorkgroupMemory: return "device memory LDS";
    default: return "unknown";
    }
}

}

void Driver::countIndirect(int path, double readMs) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile || path < 0 || path >= IndirectPaths) return;
    static AgcDriver::Mutex countsMutex;
    static std::uint64_t counts[IndirectPaths] = {};
    static double readWaitedMs = 0;
    static auto lastReport = std::chrono::steady_clock::now();
    std::lock_guard lock(countsMutex);
    ++counts[path];
    readWaitedMs += readMs;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastReport < std::chrono::seconds(10)) return;
    lastReport = now;
    std::uint64_t cpu = 0;
    for (int i = 1; i < IndirectPaths; ++i) cpu += counts[i];
    const auto cold = VulkanDevice::ColdIndirectCounts();
    AgcDriver::ProfilePrint_nid_no_patch("[indirect] (cumulative): gpu-side %llu, cpu-side %llu (thread dimensions %llu, fill kernel %llu, pending image results %llu, pending label or copied write %llu, not imported %llu, misaligned %llu, disabled %llu, device memory LDS %llu); CPU argument reads took %.1f s; cold-gpu-checked %llu, cold-gpu-empty-skipped %llu, cold-gpu-nonempty %llu, cold-gpu-unreadable %llu (%.1f ms)\n", static_cast<unsigned long long>(counts[IndirectGpu]), static_cast<unsigned long long>(cpu), static_cast<unsigned long long>(counts[IndirectThreadDimensions]), static_cast<unsigned long long>(counts[IndirectFillKernel]), static_cast<unsigned long long>(counts[IndirectPendingImage]), static_cast<unsigned long long>(counts[IndirectCopiedWrite]), static_cast<unsigned long long>(counts[IndirectNotImported]), static_cast<unsigned long long>(counts[IndirectMisaligned]), static_cast<unsigned long long>(counts[IndirectDisabled]), static_cast<unsigned long long>(counts[IndirectWorkgroupMemory]), readWaitedMs / 1000, static_cast<unsigned long long>(cold.checked), static_cast<unsigned long long>(cold.emptySkipped), static_cast<unsigned long long>(cold.nonEmpty), static_cast<unsigned long long>(cold.unreadable), cold.checkMs);
}

void Driver::noteColdIndirectSkip(std::uint64_t address, std::size_t words, std::uint64_t arguments, const std::array<std::uint32_t, 3>& counts) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    static std::atomic<std::uint64_t> logged{0};
    const auto index = logged.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (words >= 100000u || index <= 20u) {
        AgcDriver::ProfilePrint_nid_no_patch("[indirect] skipped cold pipeline for empty GPU indirect dispatch 0x%llx (%zu SPIR-V words, args 0x%llx -> %ux%ux%u, total skipped %llu)\n", static_cast<unsigned long long>(address), words, static_cast<unsigned long long>(arguments), counts[0], counts[1], counts[2], static_cast<unsigned long long>(VulkanDevice::ColdIndirectCounts().emptySkipped));
    }
}

int Driver::indirectArgumentsPath(std::span<const std::uint32_t> packet, std::uint64_t arguments) {
    static const bool gpuIndirect = std::getenv("APS5_NO_GPU_INDIRECT") == nullptr;
    if (!gpuIndirect) return IndirectDisabled;
    static const bool gpuThreadDimensions = std::getenv("APS5_NO_GPU_THREAD_DIMENSIONS") == nullptr;
    if ((packet.back() & 0x20u) != 0 && !gpuThreadDimensions) return IndirectThreadDimensions;
    if (arguments % 4 != 0) return IndirectMisaligned;
    return IndirectGpu;
}

Driver::IndirectSource& Driver::indirectSource() {
    static thread_local IndirectSource source;
    return source;
}

std::string Driver::describeIndirectSource() {
    const auto& source = indirectSource();
    if (source.arguments == 0) return {};
    const char* ahead = source.ahead == AheadArguments::Matched ? "adopted, its counts matched the re-read" : source.ahead == AheadArguments::Differed ? "dropped, its counts differed from the re-read" : "none";
    char text[256];
    std::snprintf(text, sizeof(text), "; DISPATCH_INDIRECT on queue 0x%x, arguments at 0x%llx, driver path %s, read-ahead %s", source.queue, static_cast<unsigned long long>(source.arguments), IndirectPathName(source.path), ahead);
    return text;
}

std::array<std::uint32_t, 5> Driver::readDispatchArguments(std::uint32_t queue, std::uint64_t arguments, std::uint32_t initiator) {
    recordQueuedLabelsBeforeRead(queue);
    if (!resolvingAhead()) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Indirect);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        Graphics::FinishLeaseWork();
    }
    return Pm4::ReadDispatchArguments(arguments, initiator);
}

void Driver::stopOverLimit(QueueState& queue, const std::array<std::uint32_t, 5>& counts, std::uint64_t arguments, const Submission& submission) {
    if (!Graphics::Recorder::CheckGpuIndirect() || resolvingAhead() || counts[1] == 0 || counts[2] == 0 || counts[3] == 0) return;
    std::array<std::uint32_t, 3> groups{counts[1], counts[2], counts[3]};
    if ((counts[4] & 0x20u) != 0) {
        for (std::uint32_t axis = 0; axis < 3; ++axis) groups[axis] = ThreadDimensionGroups(groups[axis], std::max(readRegister(queue.shader, 0x207 + axis) & 0xffffu, 1u));
    }
    auto localDevice = device.Load();
    if (localDevice == nullptr) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Dispatch);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (device == nullptr) device = std::make_shared<VulkanDevice>();
        localDevice = device;
    }
    const auto* limit = localDevice->WorkGroupCountLimit();
    if (groups[0] <= limit[0] && groups[1] <= limit[1] && groups[2] <= limit[2]) return;
    auto& parked = resolvedAhead();
    parked.erase(currentPacketOffset());
    if (parked.empty()) gateOpened() = true;
    const auto program = (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20c)) << 8u) | (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20d) & 0xffu) << 40u);
    char text[384];
    std::snprintf(text, sizeof(text), "Vulkan dispatch: workgroup count %ux%ux%u read on the CPU from the indirect arguments at 0x%llx (program 0x%llx, queue 0x%x, serial %llu, arguments %ux%ux%u%s) exceeds device limits %ux%ux%u", groups[0], groups[1], groups[2], static_cast<unsigned long long>(arguments), static_cast<unsigned long long>(program), submission.queue, static_cast<unsigned long long>(submission.serial), counts[1], counts[2], counts[3], (counts[4] & 0x20u) != 0 ? " threads" : "", limit[0], limit[1], limit[2]);
    throw std::runtime_error(text);
}

Driver::IndirectDispatchResult Driver::dispatchIndirect(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission) {
    const auto arguments = Pm4::DispatchArgumentAddress(packet, queue);
    const auto initiator = packet.back();
    const int path = indirectArgumentsPath(packet, arguments);
    struct Scope {
        IndirectSource& source;
        IndirectSource previous;
        ~Scope() { source = previous; }
    } scope{indirectSource(), indirectSource()};
    scope.source = IndirectSource{arguments, path, submission.queue, AheadArguments::None};
    if (path != IndirectGpu) {
        const auto readStart = std::chrono::steady_clock::now();
        const auto direct = readDispatchArguments(submission.queue, arguments, initiator);
        countIndirect(path, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count());
        const bool empty = direct[1] == 0 || direct[2] == 0 || direct[3] == 0;
        if (!resolvingAhead()) {
            const auto offset = currentPacketOffset();
            auto& resolved = resolvedAhead();
            const auto found = resolved.find(offset);
            if (!empty && found == resolved.end() && offset < skippedEmptyIndirectEnd()) {
                clearResolvedAhead();
                ++groupCaptureStats().argumentMismatches;
                scope.source.ahead = AheadArguments::Differed;
            } else if (found != resolved.end() && found->second.indirectArguments == 0 && found->second.packet[0] == 0xc0031500u) {
                if (found->second.packet == direct) {
                    scope.source.ahead = AheadArguments::Matched;
                } else {
                    resolved.erase(found);
                    ++groupCaptureStats().argumentMismatches;
                    scope.source.ahead = AheadArguments::Differed;
                }
            }
            if (empty) {
                resolved.erase(offset);
                if (resolved.empty() && offset + packet.size() >= skippedEmptyIndirectEnd()) gateOpened() = true;
            }
        }
        if (empty) {
            if (!resolvingAhead()) {
                try { prebuildSkippedDispatch(queue, initiator, submission); } catch (const std::exception&) {}
            }
            return IndirectDispatchResult::SkippedEmpty;
        }
        stopOverLimit(queue, direct, arguments, submission);
        dispatch(queue, direct, submission);
        return IndirectDispatchResult::DispatchPath;
    }

    const std::array<std::uint32_t, 5> unresolved{0xc0031500u, 0, 0, 0, initiator};
    dispatch(queue, unresolved, submission, arguments);
    return IndirectDispatchResult::DispatchPath;
}

}
