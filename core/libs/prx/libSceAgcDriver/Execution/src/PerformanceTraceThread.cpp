#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"

namespace AgcDriver {

std::atomic<bool> PerformanceTrace::recording{false};
std::atomic<std::uint64_t> PerformanceTrace::ownedDrawUnbound{0};
std::atomic<std::uint64_t> PerformanceTrace::ownedStorageUnbound{0};

void PerformanceTrace::CountOwnedDraw(const char* scope, std::uint64_t amount) {
    if (amount == 0 || !Recording()) return;
    if (auto* thread = Thread()) thread->Count(scope, amount);
    else if (std::string_view(scope).starts_with("OwnedStorage.")) ownedStorageUnbound.fetch_add(1, std::memory_order_relaxed);
    else ownedDrawUnbound.fetch_add(1, std::memory_order_relaxed);
}

std::uint64_t PerformanceTrace::OwnedDrawUnbound() {
    return ownedDrawUnbound.load(std::memory_order_relaxed);
}
std::uint64_t PerformanceTrace::OwnedStorageUnbound() {
    return ownedStorageUnbound.load(std::memory_order_relaxed);
}

std::array<std::array<std::atomic<std::uint64_t>, 4>, AllocationPoolNames.size()> PerformanceTrace::allocationCounts{};

void PerformanceTrace::AddAllocation(AllocationPool pool, std::uint64_t bytes, bool freed) noexcept {
    auto& counts = allocationCounts[static_cast<std::size_t>(pool)];
    const std::size_t first = freed ? 2 : 0;
    counts[first].fetch_add(1, std::memory_order_relaxed);
    counts[first + 1].fetch_add(bytes, std::memory_order_relaxed);
}

Allocations PerformanceTrace::AllocationTotals() {
    Allocations totals{};
    for (std::size_t index = 0; index < totals.size(); ++index) {
        const auto& counts = allocationCounts[index];
        totals[index] = {counts[0].load(std::memory_order_relaxed), counts[1].load(std::memory_order_relaxed), counts[2].load(std::memory_order_relaxed), counts[3].load(std::memory_order_relaxed)};
    }
    return totals;
}

std::array<std::atomic<std::uint64_t>, SubmitCauseNames.size()> PerformanceTrace::submitted{};
std::atomic<std::uint64_t> PerformanceTrace::gpuWriteWaits{0};
std::atomic<std::uint64_t> PerformanceTrace::gpuWriteWaitNs{0};
thread_local SubmitCause PerformanceTrace::submitCause = SubmitCause::Other;

SubmitCause PerformanceTrace::ExchangeSubmitCause(SubmitCause cause) {
    return std::exchange(submitCause, cause);
}

void PerformanceTrace::AddSubmitted() {
    submitted[static_cast<std::size_t>(submitCause)].fetch_add(1, std::memory_order_relaxed);
}

void PerformanceTrace::AddGpuWriteWait(std::chrono::steady_clock::duration waited) {
    gpuWriteWaits.fetch_add(1, std::memory_order_relaxed);
    gpuWriteWaitNs.fetch_add(static_cast<std::uint64_t>(std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::nanoseconds>(waited).count())), std::memory_order_relaxed);
}

SubmitWaitCounts PerformanceTrace::SubmitWaits() {
    SubmitWaitCounts counts;
    for (std::size_t index = 0; index < counts.submits.size(); ++index) counts.submits[index] = submitted[index].load(std::memory_order_relaxed);
    counts.gpuWriteWaits = gpuWriteWaits.load(std::memory_order_relaxed);
    counts.gpuWriteWaitNs = gpuWriteWaitNs.load(std::memory_order_relaxed);
    return counts;
}

std::array<std::atomic<std::uint64_t>, TransferReasonNames.size()> PerformanceTrace::transferred{};

void PerformanceTrace::AddTransferred(TransferReason reason, std::uint64_t bytes) {
    transferred[static_cast<std::size_t>(reason)].fetch_add(bytes, std::memory_order_relaxed);
}

TransferBytes PerformanceTrace::TransferredBytes() {
    TransferBytes bytes{};
    for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = transferred[index].load(std::memory_order_relaxed);
    return bytes;
}
thread_local TraceThread* PerformanceTrace::local = nullptr;
thread_local const char* PerformanceTrace::localName = nullptr;
std::atomic<TraceThread* (*)()> PerformanceTrace::binder{nullptr};

}

extern "C" bool AgcDriverTraceRecording_nid_postfix() {
    return AgcDriver::PerformanceTrace::recording.load(std::memory_order_relaxed);
}

extern "C" AgcDriver::TraceThread* AgcDriverTraceThread_nid_postfix() {
    if (auto* thread = AgcDriver::PerformanceTrace::local) return thread;
    const auto bind = AgcDriver::PerformanceTrace::binder.load(std::memory_order_acquire);
    return bind != nullptr ? bind() : nullptr;
}

extern "C" void AgcDriverTraceCount_nid_postfix(const char* scope) {
    if (auto* thread = AgcDriverTraceThread_nid_postfix()) thread->Add(scope, nullptr, {}, {});
}
