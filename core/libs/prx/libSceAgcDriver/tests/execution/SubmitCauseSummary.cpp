#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct PerformanceTraceTestAccess {
    static std::mutex& GpuMutex() { return PerformanceTrace::gpuMutex; }
    static bool Buffering() { return PerformanceTrace::buffering.load(); }
};

}

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static void Stop() { Driver::Get().stop(); }
    static std::shared_ptr<VulkanDevice> GetDevice() { return Driver::Get().device.Load(); }
    static std::shared_ptr<SubmissionProgress> PendingProgress() {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        const auto& pending = driver.workers.at(0).pending;
        return pending.empty() ? nullptr : pending.back().progress;
    }
    static std::shared_ptr<PreparedShaders> RegisterPendingShader(std::span<const std::uint32_t> code) {
        const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code.data()));
        const auto shader = std::make_shared<ShaderSnapshot>(ShaderSnapshot{address, 0, 0, {code.begin(), code.end()}, {}});
        const auto prepared = shader->prepared;
        prepared->pending = true;
        auto& driver = Driver::Get();
        {
            std::lock_guard lock(driver.mutex);
            PublishRegisteredShader(driver.shaders, shader);
        }
        SubmitRegistrationPreparation([prepared] {
            std::unique_lock lock(prepared->mutex);
            prepared->settled.wait_for(lock, std::chrono::seconds(15), [&] { return !prepared->pending; });
        }, prepared.get());
        return prepared;
    }
    static bool HasUnfinishedWrite(const volatile std::uint32_t* label) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        return driver.workers.at(0).unfinishedWrites.contains(reinterpret_cast<std::uintptr_t>(label));
    }
    static std::uint64_t BatchCap() { return Driver::batchCap(); }
    static void SubmitDueAfterCommit(VulkanDevice& device) { Driver::Get().submitDueAfterCommit(&device); }
    static void SubmitOpenWork() { Driver::Get().submitOpenWork({}, SubmitCause::Other); }
    static void FlushBetweenPackets() { Driver::Get().flushBetweenPackets(0, 0xc0001000u, false); }
};

}

namespace {

using AgcDriver::PerformanceTrace;
using AgcDriver::SubmitCause;
using AgcDriver::SubmitCauseNames;
using AgcDriver::SubmitWaitCounts;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t LabelOffset = 4096;
constexpr std::size_t UnwrittenOffset = 8192;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::uint32_t OutputHandle = 7;
#ifdef _WIN32
constexpr bool Counted = true;
#else
constexpr bool Counted = false;
#endif

alignas(4) std::atomic<std::uint32_t> Gate = 0;

alignas(256) std::array<std::uint32_t, 5> StoreOne{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "submit causes: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }
    std::uint8_t* Data() const { return block; }

private:
    std::uint8_t* block = nullptr;
};

SubmitWaitCounts Since(const SubmitWaitCounts& before) {
    return AgcDriver::SubmitWaitCountsSince(PerformanceTrace::SubmitWaits(), before);
}

std::string Describe(const SubmitWaitCounts& counts) {
    std::string text;
    for (std::size_t index = 0; index < counts.submits.size(); ++index) text += " " + std::string(SubmitCauseNames[index]) + "=" + std::to_string(counts.submits[index]);
    return text + " gpu_write_waits=" + std::to_string(counts.gpuWriteWaits) + " ns=" + std::to_string(counts.gpuWriteWaitNs);
}

std::uint64_t Total(const SubmitWaitCounts& counts) {
    std::uint64_t total = 0;
    for (const auto value : counts.submits) total += value;
    return total;
}

std::uint64_t Count(const SubmitWaitCounts& counts, SubmitCause cause) {
    return counts.submits[static_cast<std::size_t>(cause)];
}

void RequireOne(const SubmitWaitCounts& counts, SubmitCause cause, const std::string& what) {
    Require(Count(counts, cause) == 1 && Total(counts) == 1, "submit causes: " + what + " did not count exactly one " + std::string(SubmitCauseNames[static_cast<std::size_t>(cause)]) + " submit:" + Describe(counts));
    std::cout << "submit causes: " << what << " counted one " << SubmitCauseNames[static_cast<std::size_t>(cause)] << " submit\n";
}

void RequireNone(const SubmitWaitCounts& counts, const std::string& what) {
    Require(Total(counts) == 0 && counts.gpuWriteWaits == 0 && counts.gpuWriteWaitNs == 0, "submit causes: " + what + " counted:" + Describe(counts));
    std::cout << "submit causes: " << what << " counted nothing\n";
}

void OpenBatch(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const std::array<std::uint32_t, 4> zero{};
    Require(device.FillBuffer(block.Address(), BlockBytes, zero), "submit causes: the device must import the test block");
    device.WaitIdle();
    Require(device.FillBuffer(block.Address() + BlockBytes - 16, 16, zero), "submit causes: the fill was not recorded");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->OpenBatchSerial() != 0, "submit causes: no batch is open");
    Require(Recorder::RecordedWorkSinceSubmit() == 0, "submit causes: recorded work is left from an earlier step");
    Require(Recorder::PendingLabelSince() == std::nullopt, "submit causes: a label is pending");
}

void SubmitLocked(AgcDriver::VulkanDevice& device) {
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    device.SubmitRecorded(false);
}

void Finish(AgcDriver::VulkanDevice& device) {
    SubmitLocked(device);
    device.WaitIdle();
}

void WriteLabel(AgcDriver::VulkanDevice& device, const GuestBlock& block, std::uint8_t value) {
    const std::array<std::byte, 4> bytes{std::byte{value}, std::byte{0}, std::byte{0}, std::byte{0}};
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        const int reason = device.WriteLabelOnGpu(block.Address() + LabelOffset, bytes, value, 0);
        Require(reason == 0, "submit causes: the label was not recorded on the GPU (reason " + std::to_string(reason) + ")");
    }
    Require(Recorder::PendingLabelSince().has_value(), "submit causes: the recorded label is not pending");
}

void CommitDue(AgcDriver::VulkanDevice& device) {
    AgcDriver::GuestMemory::TagGpuLockSite(AgcDriver::GuestMemory::GpuLockSite::Draw);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    DriverTestAccess::SubmitDueAfterCommit(device);
}

void Other(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    OpenBatch(device, block);
    const auto before = PerformanceTrace::SubmitWaits();
    SubmitLocked(device);
    RequireOne(Since(before), SubmitCause::Other, "a submit without a cause site");
    device.WaitIdle();
}

void Empty(AgcDriver::VulkanDevice& device) {
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->OpenBatchSerial() == 0, "submit causes: a batch is open before the empty submit");
    const auto before = PerformanceTrace::SubmitWaits();
    SubmitLocked(device);
    RequireNone(Since(before), "a submit without an open batch");
}

void LabelDeadline(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    OpenBatch(device, block);
    const auto before = PerformanceTrace::SubmitWaits();
    WriteLabel(device, block, 1);
    CommitDue(device);
    Require(!Recorder::PendingLabelSince().has_value(), "submit causes: the commit did not submit the pending label past its deadline");
    RequireOne(Since(before), SubmitCause::LabelDeadline, "a pending label past its deadline at a commit");
    device.WaitIdle();
}

void BatchCap(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto cap = DriverTestAccess::BatchCap();
    Require(cap != 0, "submit causes: the batch cap is disabled");
    OpenBatch(device, block);
    for (std::uint64_t index = 0; index < cap; ++index) Recorder::CountRecordedWork();
    const auto before = PerformanceTrace::SubmitWaits();
    CommitDue(device);
    Require(Recorder::RecordedWorkSinceSubmit() == 0, "submit causes: the commit did not submit the open batch at the cap");
    RequireOne(Since(before), SubmitCause::BatchCap, "the batch cap at a commit");
    device.WaitIdle();
}

void LabelDeadlineAtBatchCap(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto cap = DriverTestAccess::BatchCap();
    OpenBatch(device, block);
    WriteLabel(device, block, 3);
    while (Recorder::RecordedWorkSinceSubmit() < cap) Recorder::CountRecordedWork();
    const auto before = PerformanceTrace::SubmitWaits();
    CommitDue(device);
    Require(!Recorder::PendingLabelSince().has_value() && Recorder::RecordedWorkSinceSubmit() == 0, "submit causes: the commit did not submit the open batch with an overdue label at the cap");
    RequireOne(Since(before), SubmitCause::LabelDeadline, "a pending label past its deadline at the batch cap at a commit");
    device.WaitIdle();
}

void OpenWorkTakesItsCallersCause(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    OpenBatch(device, block);
    Recorder::CountRecordedWork();
    const auto before = PerformanceTrace::SubmitWaits();
    DriverTestAccess::SubmitOpenWork();
    Require(Recorder::RecordedWorkSinceSubmit() == 0, "submit causes: the open-work submit left the batch open");
    RequireOne(Since(before), SubmitCause::Other, "an open-work submit without a calling cause site");
    device.WaitIdle();
}

void FlushAtBatchCap(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto cap = DriverTestAccess::BatchCap();
    OpenBatch(device, block);
    for (std::uint64_t index = 0; index < cap; ++index) Recorder::CountRecordedWork();
    const auto before = PerformanceTrace::SubmitWaits();
    DriverTestAccess::FlushBetweenPackets();
    Require(Recorder::RecordedWorkSinceSubmit() == 0, "submit causes: the flush between packets did not submit the open batch at the cap");
    RequireOne(Since(before), SubmitCause::BatchCap, "the batch cap at the flush between packets");
    device.WaitIdle();
}

void FlushPastLabelDeadline(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    OpenBatch(device, block);
    const auto before = PerformanceTrace::SubmitWaits();
    WriteLabel(device, block, 2);
    DriverTestAccess::FlushBetweenPackets();
    Require(!Recorder::PendingLabelSince().has_value(), "submit causes: the flush between packets did not submit the pending label past its deadline");
    RequireOne(Since(before), SubmitCause::LabelDeadline, "a pending label past its deadline at the flush between packets");
    device.WaitIdle();
}

void Untraced(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    PerformanceTrace::SetOverlayTotals(false);
    Require(!PerformanceTrace::Recording(), "submit causes: the trace still records");
    OpenBatch(device, block);
    Recorder::CountRecordedWork();
    const auto before = PerformanceTrace::SubmitWaits();
    DriverTestAccess::SubmitOpenWork();
    Require(Recorder::RecordedWorkSinceSubmit() == 0, "submit causes: the untraced open-work submit left the batch open");
    RequireNone(Since(before), "a submit while no trace records");
    device.WaitIdle();
    PerformanceTrace::SetOverlayTotals(true);
}

bool GpuWriteWait(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    if (!device.CanWaitUnlocked()) {
        std::cout << "submit causes: the device has no timeline semaphore, so no hook wait releases the mutex; skipping the wait checks\n";
        return false;
    }
    OpenBatch(device, block);
    Finish(device);
    const std::array<std::uint32_t, 4> pattern{7, 7, 7, 7};
    Require(device.FillBuffer(block.Address(), 16, pattern), "submit causes: the written fill was not recorded");
    SubmitLocked(device);
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "submit causes: no recorder");
    const auto before = PerformanceTrace::SubmitWaits();
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        recorder->SyncThrough(block.Address() + UnwrittenOffset, 16, true);
    }
    RequireNone(Since(before), "a CPU access to a range no batch writes");
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        recorder->SyncThrough(block.Address(), 16, true);
    }
    const auto waited = Since(before);
    Require(waited.gpuWriteWaits == 1 && waited.gpuWriteWaitNs != 0 && Total(waited) == 0, "submit causes: a CPU access that waited for a submitted GPU write did not count one timed wait:" + Describe(waited));
    std::cout << "submit causes: a CPU access that waited for a GPU write counted one wait of " << waited.gpuWriteWaitNs << " ns\n";
    device.WaitIdle();
    return true;
}

int RunDirect() {
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    DriverTestAccess::UseDevice(device);
    bool waitsChecked = false;
    {
        GuestBlock block;
        PerformanceTrace::SetOverlayTotals(true);
        Require(PerformanceTrace::Recording(), "submit causes: the trace does not record");
        Other(*device, block);
        Empty(*device);
        LabelDeadline(*device, block);
        BatchCap(*device, block);
        LabelDeadlineAtBatchCap(*device, block);
        FlushAtBatchCap(*device, block);
        FlushPastLabelDeadline(*device, block);
        OpenWorkTakesItsCallersCause(*device, block);
        Untraced(*device, block);
        waitsChecked = GpuWriteWait(*device, block);
        PerformanceTrace::SetOverlayTotals(false);
    }
    device.reset();
    DriverTestAccess::Stop();
    std::cout << (waitsChecked ? "submit cause direct tests passed\n" : "submit cause direct tests passed; the GPU-write wait checks were skipped: no timeline semaphore\n");
    return 0;
}

std::filesystem::path TraceDirectory(const char* name) {
    const auto directory = std::filesystem::temp_directory_path() / (std::string(name) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
#ifdef _WIN32
    Require(_wputenv_s(L"APS5_TRACE_DIR", directory.c_str()) == 0, "submit causes: could not set the trace directory");
#else
    Require(setenv("APS5_TRACE_DIR", directory.c_str(), 1) == 0, "submit causes: could not set the trace directory");
#endif
    return directory;
}

std::string LastSummaryLine(const std::filesystem::path& directory) {
    std::ifstream file(directory / "aps5-summary.jsonl");
    std::string line, last;
    while (std::getline(file, line)) {
        if (!line.empty()) last = line;
    }
    Require(!last.empty(), "submit causes: no summary line was written");
    return last;
}

void RequireSummaryCounts(const std::string& line, const SubmitWaitCounts& counts, const std::string& what) {
    std::string submits = "\"submits\":{";
    for (std::size_t index = 0; index < counts.submits.size(); ++index) submits += "\"" + std::string(SubmitCauseNames[index]) + "\":" + std::to_string(counts.submits[index]) + ",";
    submits += "\"total\":" + std::to_string(Total(counts)) + "}";
    Require(line.find(submits) != std::string::npos, "submit causes: the " + what + " line has no " + submits + ": " + line);
    const auto waits = "\"gpu_write_waits\":{\"count\":" + std::to_string(counts.gpuWriteWaits) + ",";
    Require(line.find(waits) != std::string::npos, "submit causes: the " + what + " line has no " + waits + ": " + line);
    Require(line.find("\"submits_per_present\":{") != std::string::npos && line.find("\"gpu_write_waits_per_present\":{") != std::string::npos, "submit causes: the " + what + " line has no per-present counts: " + line);
    std::cout << "submit causes: the " << what << " line carries " << Total(counts) << " submits and " << counts.gpuWriteWaits << " GPU-write waits\n";
}

void RequireNoSummaryCounts(const std::string& line, const std::string& what) {
    for (const char* field : {"\"submits\"", "\"submits_per_present\"", "\"gpu_write_waits\"", "\"gpu_write_waits_per_present\""}) Require(line.find(field) == std::string::npos, "submit causes: the " + what + " line has " + field + " on a host that does not count submits: " + line);
    std::cout << "submit causes: the " << what << " line has no submit or GPU-write wait counts\n";
}

void SubmitsBetweenPresents(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    OpenBatch(device, block);
    Finish(device);
    if (Counted) static_cast<void>(GpuWriteWait(device, block));
}

int RunSummaryLine(bool interval) {
    const auto directory = TraceDirectory(interval ? "aps5-submit-causes-interval" : "aps5-submit-causes-window");
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) {
        std::filesystem::remove_all(directory);
        return VulkanTestSkipped;
    }
    DriverTestAccess::UseDevice(device);
    {
        GuestBlock block;
        PerformanceTrace::Present(1, 1, device.get());
        Require(PerformanceTrace::Recording(), "submit causes: the trace does not record after the first present");
        const auto before = PerformanceTrace::SubmitWaits();
        SubmitsBetweenPresents(*device, block);
        const auto counts = Since(before);
        if (Counted) Require(Total(counts) != 0, "submit causes: nothing was submitted between the presents");
        else RequireNone(counts, "a traced submit on a host that does not count submits");
        if (interval) std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        PerformanceTrace::Present(1, 1, device.get());
        PerformanceTrace::StopOutput();
        const std::string what = interval ? "interval summary" : "window summary";
        if (Counted) RequireSummaryCounts(LastSummaryLine(directory), counts, what);
        else RequireNoSummaryCounts(LastSummaryLine(directory), what);
    }
    device.reset();
    DriverTestAccess::Stop();
    std::filesystem::remove_all(directory);
    std::cout << "submit cause summary line test passed\n";
    return 0;
}

int RunClosingWindow() {
    const auto directory = TraceDirectory("aps5-submit-causes-closing");
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    double gpuNs = 0;
    std::chrono::steady_clock::time_point cpu;
    if (device == nullptr || !device->CalibrateClock(gpuNs, cpu)) {
        if (device != nullptr) std::cout << "submit causes: skipped, the device does not report calibrated timestamps, so a closing window cannot be held\n";
        std::filesystem::remove_all(directory);
        return VulkanTestSkipped;
    }
    PerformanceTrace::Present(1, 1, device.get());
    Require(PerformanceTrace::Recording() && AgcDriver::PerformanceTraceTestAccess::Buffering(), "submit causes: the first present did not open the window");
    const auto before = PerformanceTrace::SubmitWaits();
    PerformanceTrace::Submitted();
    PerformanceTrace::WaitedForGpuWrite(std::chrono::milliseconds(1));
    const auto counts = Since(before);
    {
        std::unique_lock hold(AgcDriver::PerformanceTraceTestAccess::GpuMutex());
        std::jthread presenter([&] { PerformanceTrace::Present(1, 1, device.get()); });
        while (AgcDriver::PerformanceTraceTestAccess::Buffering()) std::this_thread::yield();
        PerformanceTrace::Submitted();
        PerformanceTrace::WaitedForGpuWrite(std::chrono::milliseconds(1));
        hold.unlock();
    }
    Require(Total(Since(before)) == 2, "submit causes: the submit while the window closed was not counted");
    PerformanceTrace::StopOutput();
    RequireSummaryCounts(LastSummaryLine(directory), counts, "closing window summary");
    device.reset();
    std::filesystem::remove_all(directory);
    std::cout << "submit cause closing window test passed\n";
    return 0;
}

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void StoreDispatch(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, const std::uint32_t* code = StoreOne.data()) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    const std::array<std::uint32_t, 4> descriptor{Low(target), High(target) & 0xffffu, 256u, 0x31016facu};
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(descriptor.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : descriptor) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void WaitEqual(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

void SubmitGuest(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submit causes: compute submit failed");
    AgcDriverWaitIdle_nid_postfix();
}

volatile std::uint32_t* Slot(const GuestBlock& block, std::size_t index) {
    return reinterpret_cast<volatile std::uint32_t*>(block.Data() + index * 256u);
}

void SubmitGraphics(std::vector<std::uint32_t>& words, volatile std::uint32_t* target) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "submit causes: graphics submit failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(target), 4);
}

template <class Body>
int WithGuestDriver(const char* name, bool graphics, Body body) {
    auto probe = OpenVulkanTestDevice();
    if (!probe) return VulkanTestSkipped;
    probe.reset();
    GuestBlock block;
    std::vector<std::uint32_t> warm;
    StoreDispatch(warm, Slot(block, 0));
    if (graphics) SubmitGraphics(warm, Slot(block, 0));
    else SubmitGuest(warm);
    Require(*Slot(block, 0) == 1, "submit causes: the warm-up dispatch did not store");
    PerformanceTrace::SetOverlayTotals(true);
    body(block);
    PerformanceTrace::SetOverlayTotals(false);
    AgcDriverShutdown_nid_postfix();
    std::cout << "submit cause " << name << " tests passed\n";
    return 0;
}

int RunGuest() {
    return WithGuestDriver("guest", false, [](const GuestBlock& block) {
        std::vector<std::uint32_t> end;
        StoreDispatch(end, Slot(block, 1));
        auto before = PerformanceTrace::SubmitWaits();
        SubmitGuest(end);
        Require(*Slot(block, 1) == 1, "submit causes: the dispatch before the end of the submission did not store");
        RequireOne(Since(before), SubmitCause::EndOfSubmission, "the end of a guest submission with open work");

        std::vector<std::uint32_t> wait;
        StoreDispatch(wait, Slot(block, 2));
        WaitEqual(wait, Slot(block, 2), 1);
        before = PerformanceTrace::SubmitWaits();
        SubmitGuest(wait);
        Require(*Slot(block, 2) == 1, "submit causes: the dispatch before the guest wait did not store");
        RequireOne(Since(before), SubmitCause::GuestWait, "a guest wait on memory an open batch writes");
    });
}

int RunGraphics() {
    return WithGuestDriver("graphics", true, [](const GuestBlock& block) {
        std::vector<std::uint32_t> end;
        StoreDispatch(end, Slot(block, 1));
        const auto before = PerformanceTrace::SubmitWaits();
        SubmitGraphics(end, Slot(block, 1));
        Require(*Slot(block, 1) == 1, "submit causes: the graphics dispatch before the end of the submission did not store");
        RequireOne(Since(before), SubmitCause::EndOfSubmission, "the end of a queue-0 submission with open work");
    });
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

int RunRewind(bool forced) {
    return WithGuestDriver("rewind", true, [forced](const GuestBlock& block) {
        std::vector<std::uint32_t> rewound;
        StoreDispatch(rewound, Slot(block, 1));
        rewound.insert(rewound.end(), {0xc0005900u, AgcDriver::Pm4::RewindValid});
        WriteData(rewound, Slot(block, 2), 7);
        StoreDispatch(rewound, Slot(block, 3));
        rewound.insert(rewound.end(), {0xc0005900u, AgcDriver::Pm4::RewindValid});
        StoreDispatch(rewound, Slot(block, 4));
        const auto device = DriverTestAccess::GetDevice();
        const auto epoch = device->SubmittedEpoch();
        const auto before = PerformanceTrace::SubmitWaits();
        SubmitGraphics(rewound, Slot(block, 1));
        const auto counts = Since(before);
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Slot(block, 3)), 4);
        Require(*Slot(block, 1) == 1, "submit causes: the dispatch before the REWIND did not store");
        Require(*Slot(block, 2) == 7, "submit causes: the rewound submission's tail did not run");
        Require(*Slot(block, 3) == 1, "submit causes: the dispatch in the rewound submission's tail did not store");
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Slot(block, 4)), 4);
        Require(*Slot(block, 4) == 1, "submit causes: the second REWIND tail did not store");
        Require(device->SubmittedEpoch() == epoch + (forced ? 3 : 1), "submit causes: unexpected batch count across two ready REWIND tails");
        if (Counted && !forced) RequireOne(counts, SubmitCause::EndOfSubmission, "a submission with two ready REWIND tails");
    });
}

class Request final : public AgcDriver::IFlipRequest {
public:
    explicit Request(std::atomic<int>& ready) : ready(ready) {}
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override { ++ready; }
    void Fail(std::exception_ptr) noexcept override {}

private:
    std::atomic<int>& ready;
};

class Output final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<Request>(ready); }
    void Fail(std::exception_ptr) noexcept override {}
    void WaitForFlipRoom() override {
        if (progress) {
            prefix = progress->WaitUntil(std::chrono::steady_clock::now() + std::chrono::seconds(5)).second;
            progress.reset();
        }
    }
    std::shared_ptr<AgcDriver::DriverDetail::SubmissionProgress> progress;
    std::atomic<std::uint64_t> prefix = 0;
    std::atomic<int> ready = 0;
};

void Flip(std::vector<std::uint32_t>& words) {
    words.insert(words.end(), {AgcDriver::FlipPacketHeader, OutputHandle, 0xfffffffeu, 1, 0, 0});
}

int RunRewindProgress(const std::string& mode) {
    const bool parked = mode == "rewind_parked";
    const bool flip = mode == "rewind_flip";
    const bool preparing = mode == "rewind_preparing";
    const bool unrelated = mode == "rewind_unrelated";
    return WithGuestDriver("rewind progress", true, [&](const GuestBlock& block) {
        const auto device = DriverTestAccess::GetDevice();
        const auto epoch = device->SubmittedEpoch();
        std::array<std::uint32_t, 4> gate{0xc0005900u, 0, 0xc0001000u, 0};
        std::vector<std::uint32_t> words;
        StoreDispatch(words, Slot(block, 1));
        auto* label = Slot(block, 2);
        words.insert(words.end(), {0xc0064900u, 0x514u, 2u << 29u, Low(label), High(label), 7, 0, 0});
        words.insert(words.end(), {0xc0005900u, AgcDriver::Pm4::RewindValid});
        StoreDispatch(words, Slot(block, 3));
        auto* tailLabel = Slot(block, 5);
        words.insert(words.end(), {0xc0064900u, 0x514u, 2u << 29u, Low(tailLabel), High(tailLabel), 9, 0, 0});
        words.insert(words.end(), {0xc0005900u, parked ? 0u : AgcDriver::Pm4::RewindValid});
        const auto control = words.size() - 1;
        alignas(256) static auto tailCode = StoreOne;
        StoreDispatch(words, Slot(block, 4), preparing ? tailCode.data() : StoreOne.data());
        const auto output = std::make_shared<Output>();
        if (flip) {
            AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, output);
            Flip(words);
        }
        Packet barrier{gate.data(), static_cast<std::uint32_t>(gate.size()), 0, {}};
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        AgcDriver::Submit(&barrier, 0);
        AgcDriver::Submit(&packet, 0);
        const auto progress = DriverTestAccess::PendingProgress();
        const auto prepared = preparing || unrelated ? DriverTestAccess::RegisterPendingShader(tailCode) : nullptr;
        if (flip) output->progress = progress;
        const auto release = [](std::uint32_t& word) {
            std::atomic_ref<std::uint32_t>(word).store(AgcDriver::Pm4::RewindValid, std::memory_order_release);
            AgcDriver::GuestMemory::MarkWritten(reinterpret_cast<std::uintptr_t>(&word), 4);
        };
        release(gate[1]);
        const auto result = progress ? progress->WaitUntil(std::chrono::steady_clock::now() + std::chrono::seconds(10))
                                     : AgcDriver::DriverDetail::SubmissionProgress::Ready{};
        if (prepared) {
            bool visible = false;
            if (preparing && result.first && result.first->WaitRecordedFor(result.second, 2'000'000'000)) {
                AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(tailLabel), 4);
                visible = *tailLabel == 9;
            }
            const bool demanded = prepared->demanded.load();
            {
                std::lock_guard lock(prepared->mutex);
                prepared->pending = false;
            }
            prepared->settled.notify_all();
            Require(demanded == preparing, "submit causes: incorrect shader demand in a REWIND tail");
            Require(!preparing || visible, "submit causes: prefix label was not visible before shader preparation finished");
        }
        const bool tracked = parked && DriverTestAccess::HasUnfinishedWrite(label) && DriverTestAccess::HasUnfinishedWrite(tailLabel);
        if (parked) release(words[control]);
        AgcDriverWaitIdle_nid_postfix();
        Require(result.first == device && result.second == epoch + 1, "submit causes: lost progress across a ready REWIND");
        if (flip) Require(output->ready.load() == 1 && output->prefix.load() == epoch + 1, "submit causes: waited for flip room with an open prefix");
        if (parked) Require(tracked, "submit causes: lost a pending label while parked on a REWIND");
        Require(!DriverTestAccess::HasUnfinishedWrite(label) && !DriverTestAccess::HasUnfinishedWrite(tailLabel), "submit causes: a REWIND label stayed unfinished after completion");
        Require(device->SubmittedEpoch() == epoch + (parked || flip || preparing ? 2 : 1), "submit causes: unexpected REWIND prefix or tail submit");
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(tailLabel), 4);
        Require(*tailLabel == 9, "submit causes: missing label in the first REWIND tail");
        for (const auto i : {1u, 2u, 3u, 4u}) {
            AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Slot(block, i)), 4);
            Require(*Slot(block, i) == (i == 2 ? 7u : 1u), "submit causes: missing store across a REWIND");
        }
    });
}

int RunFlip(const std::string& mode) {
    const bool rewind = mode == "flip_rewind";
    const bool skipped = mode == "flip_end_skipped";
    return WithGuestDriver("flip", true, [&](const GuestBlock& block) {
        const auto output = std::make_shared<Output>();
        AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, output);
        std::vector<std::uint32_t> words;
        StoreDispatch(words, Slot(block, 1));
        Flip(words);
        if (skipped) WaitEqual(words, reinterpret_cast<volatile std::uint32_t*>(&Gate), 1);
        StoreDispatch(words, Slot(block, 2));
        if (rewind) {
            words.insert(words.end(), {0xc0005900u, AgcDriver::Pm4::RewindValid});
            StoreDispatch(words, Slot(block, 3));
        }
        const auto before = PerformanceTrace::SubmitWaits();
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "submit causes: the flip submit failed");
        if (skipped) {
            std::array<std::uint32_t, 2> nop{0xc0001000u, 0};
            Packet behind{nop.data(), static_cast<std::uint32_t>(nop.size()), 0, {}};
            Require(sceAgcDriverSubmitDcb(&behind) == 0, "submit causes: the submit behind the gated flip failed");
            Gate.store(1, std::memory_order_release);
        }
        AgcDriverWaitIdle_nid_postfix();
        const auto counts = Since(before);
        Require(output->ready.load() == 1, "submit causes: the flip did not reach the video output");
        for (std::size_t index = 1; index < (rewind ? 4u : 3u); ++index) {
            AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Slot(block, index)), 4);
            Require(*Slot(block, index) == 1, "submit causes: dispatch " + std::to_string(index) + " of the flip submission did not store");
        }
        const std::uint64_t openWork = rewind ? 1 : 0;
        const auto what = rewind ? "a rewound queue-0 submission that holds a flip" : skipped ? "a submission that holds a flip with another one queued behind it" : "a submission that holds a flip and completes on the draw pipeline";
        const auto expected = "one other submit at the flip, " + std::to_string(openWork) + " open_work submits and one end_of_submission submit";
        Require(Count(counts, SubmitCause::Other) == 1 && Count(counts, SubmitCause::OpenWork) == openWork && Count(counts, SubmitCause::EndOfSubmission) == 1 && Total(counts) == 2 + openWork, std::string("submit causes: ") + what + " did not count " + expected + ":" + Describe(counts));
        std::cout << "submit causes: " << what << " counted " << expected << '\n';
        AgcDriverUnregisterVideoOutput_nid_postfix(OutputHandle, output);
    });
}

}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "direct";
    try {
        if (!Counted && mode != "window" && mode != "interval" && !mode.starts_with("rewind")) throw std::runtime_error("submit causes: mode " + mode + " is registered on Windows only");
        if (mode == "direct") return RunDirect();
        if (mode == "guest") return RunGuest();
        if (mode == "graphics") return RunGraphics();
        if (mode == "rewind" || mode == "rewind_forced") return RunRewind(mode == "rewind_forced");
        if (mode == "rewind_progress" || mode == "rewind_parked" || mode == "rewind_flip" || mode == "rewind_preparing" || mode == "rewind_unrelated") return RunRewindProgress(mode);
        if (mode == "flip" || mode == "flip_rewind" || mode == "flip_end_skipped") return RunFlip(mode);
        if (mode == "window") return RunSummaryLine(false);
        if (mode == "closing") return RunClosingWindow();
        if (mode == "interval") return RunSummaryLine(true);
        throw std::runtime_error("submit causes: unknown mode " + mode);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            PerformanceTrace::StopOutput();
            if (mode == "guest" || mode == "graphics" || mode.starts_with("rewind") || mode.starts_with("flip")) AgcDriverShutdown_nid_postfix();
            else DriverTestAccess::Stop();
        } catch (const std::exception& stopError) {
            std::cerr << stopError.what() << '\n';
        }
        return 1;
    }
}
