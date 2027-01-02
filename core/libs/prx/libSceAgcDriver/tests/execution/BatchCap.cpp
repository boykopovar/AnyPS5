#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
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
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static void Stop() { Driver::Get().stop(); }
    static std::uint64_t BatchCap() { return Driver::batchCap(); }
    static std::uint64_t BatchIdleCap() { return Driver::batchIdleCap(); }
    static void SubmitDueAfterCommit(VulkanDevice& device) { Driver::Get().submitDueAfterCommit(&device); }
    static void SubmitOpenWork() { Driver::Get().submitOpenWork(nullptr, SubmitCause::EndOfSubmission); }
    static void FlushBetweenPackets() { Driver::Get().flushBetweenPackets(0, 0xc0001000u, false); }
};

}

namespace {

using AgcDriver::DriverDetail::DrawPipeline;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint64_t DisabledCapWork = 4096;
constexpr std::uint32_t SpinIterations = 1u << 8u;
constexpr std::uint32_t FirstBusyIterations = 1u << 22u;
constexpr std::uint32_t LastBusyIterations = 1u << 28u;
constexpr std::uint32_t WaveSize = 32u;
constexpr std::uint64_t QueuedCommits = 40;
constexpr std::chrono::seconds WaitLimit{10};

alignas(256) std::array<std::uint32_t, 15> SpinCode{0xf4080200u, 0xfa000000u, 0xbe840381u, 0x9304ff04u, 0x0019660du, 0x8004ff04u, 0x3c6ef35fu, 0x80828102u, 0xbf078002u, 0xbf85fff9u, 0xbf8cc07fu, 0x7e000204u, 0xe0700000u, 0x80020000u, 0xbf810000u};

struct Slot {
    alignas(256) std::array<std::uint32_t, 4> spinOutput{};
    alignas(256) std::array<std::uint32_t, 4> spinDescriptor{};
    alignas(256) volatile std::uint32_t label = 0;
    alignas(256) volatile std::uint32_t done = 0;
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "batch cap: cannot allocate the guest block");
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
    Slot& Data() { return *reinterpret_cast<Slot*>(block); }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const void* code, std::initializer_list<std::uint32_t> userData) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void ReleaseLabel(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), Low(target), High(target), value, 0u, 0u});
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void WaitEqual(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

void WaitDeviceIdle(AgcDriver::VulkanDevice& device) {
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    device.WaitIdle();
}

void OpenBatch(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint32_t, 4> zero{};
    Require(device.FillBuffer(block.Address(), BlockBytes, zero), "batch cap: the device must import the test block");
    device.WaitIdle();
    Require(device.FillBuffer(block.Address() + BlockBytes - 16, 16, zero), "batch cap: the fill was not recorded");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->OpenBatchSerial() != 0, "batch cap: no batch is open");
    Require(Recorder::RecordedWorkSinceSubmit() == 0, "batch cap: recorded work is left from an earlier step");
    Require(Recorder::PendingLabelSince() == std::nullopt, "batch cap: a label is pending");
}

void Fire(AgcDriver::VulkanDevice& device, bool packets) {
    if (packets) {
        DriverTestAccess::FlushBetweenPackets();
        return;
    }
    AgcDriver::GuestMemory::TagGpuLockSite(AgcDriver::GuestMemory::GpuLockSite::Draw);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    DriverTestAccess::SubmitDueAfterCommit(device);
}

void CheckCap(AgcDriver::VulkanDevice& device, const GuestBlock& block, std::uint64_t cap, bool packets) {
    const std::string site = packets ? "the flush between packets" : "the commit of a draw";
    OpenBatch(device, block);
    auto* recorder = Recorder::Active();
    const std::uint64_t reach = cap != 0 ? cap : DisabledCapWork;
    for (std::uint64_t index = 1; index < reach; ++index) Recorder::CountRecordedWork();
    const auto epoch = device.SubmittedEpoch();
    Fire(device, packets);
    Require(device.SubmittedEpoch() == epoch && recorder->OpenBatchSerial() != 0 && Recorder::RecordedWorkSinceSubmit() == reach - 1, "batch cap: " + site + " submitted the open batch below the cap");
    Recorder::CountRecordedWork();
    Fire(device, packets);
    if (cap == 0) {
        Require(device.SubmittedEpoch() == epoch && recorder->OpenBatchSerial() != 0 && Recorder::RecordedWorkSinceSubmit() == reach, "batch cap: " + site + " submitted the open batch although the cap is disabled");
    } else {
        Require(device.SubmittedEpoch() == epoch + 1 && recorder->OpenBatchSerial() == 0 && Recorder::RecordedWorkSinceSubmit() == 0, "batch cap: " + site + " did not submit the open batch at the cap of " + std::to_string(cap));
    }
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        device.SubmitRecorded(false);
    }
    WaitDeviceIdle(device);
    std::cout << "batch cap " << cap << ": " << site << " checked\n";
}

void CountWork(std::uint64_t count) {
    for (std::uint64_t index = 0; index < count; ++index) Recorder::CountRecordedWork();
}

std::string SiteName(bool packets) {
    return packets ? "the flush between packets" : "the commit of a draw";
}

ShaderRecompiler::RecompileResult CompileSpin(AgcDriver::VulkanDevice& device, Slot& slot, std::uint32_t iterations) {
    slot.spinDescriptor = {Low(slot.spinOutput.data()), High(slot.spinOutput.data()) & 0xffffu, sizeof(slot.spinOutput), 0x31016facu};
    const std::array<std::uint32_t, 3> userData{Low(slot.spinDescriptor.data()), High(slot.spinDescriptor.data()), iterations};
    const std::span<const std::uint32_t> code(SpinCode);
    const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
        {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
        {reinterpret_cast<std::uintptr_t>(slot.spinDescriptor.data()), std::as_bytes(std::span<const std::uint32_t>(slot.spinDescriptor))},
    }};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{1, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {WaveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.ComputeTarget(WaveSize),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

bool GpuStillBusy(AgcDriver::VulkanDevice& device) {
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    return device.SubmittedWorkRunning();
}

void RecordWork(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& work, std::uint64_t count) {
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    for (std::uint64_t index = 0; index < count; ++index) device.Dispatch(work, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(SpinCode.data()));
}

void CheckIdleGpu(AgcDriver::VulkanDevice& device, const GuestBlock& block, const ShaderRecompiler::RecompileResult& work, std::uint64_t idleCap, bool packets) {
    const auto site = SiteName(packets);
    OpenBatch(device, block);
    auto* recorder = Recorder::Active();
    CountWork(idleCap);
    RecordWork(device, work, idleCap - 1);
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        recorder->OnComplete([] {});
    }
    const auto epoch = device.SubmittedEpoch();
    Fire(device, packets);
    Require(device.SubmittedEpoch() == epoch && Recorder::OpenGuestWork() == idleCap - 1, "batch cap: " + site + " submitted the open batch below the idle cap");
    RecordWork(device, work, 1);
    Fire(device, packets);
    Require(device.SubmittedEpoch() == epoch + 1 && recorder->OpenBatchSerial() == 0 && Recorder::OpenGuestWork() == 0, "batch cap: " + site + " did not submit the open batch to an idle GPU at the idle cap");
    WaitDeviceIdle(device);
    std::cout << "batch cap: " << site << " submitted at the idle cap of " << idleCap << " to an idle GPU\n";
}

void CheckFillBehindIdleSubmit(AgcDriver::VulkanDevice& device, const GuestBlock& block, const ShaderRecompiler::RecompileResult& work, std::uint64_t idleCap) {
    OpenBatch(device, block);
    CountWork(idleCap);
    RecordWork(device, work, idleCap);
    Fire(device, false);
    const std::array<std::uint32_t, 4> zero{};
    std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
    Require(Recorder::Active()->OpenBatchSerial() == 0 && device.FillBuffer(block.Address() + BlockBytes - 16, 16, zero), "batch cap: no fill was recorded behind a submit to an idle GPU");
    Require(Recorder::Active()->OpenBatchSerial() != 0 && Recorder::RecordedWorkSinceSubmit() == 0 && Recorder::OpenGuestWork() == 0, "batch cap: the fill behind a submit to an idle GPU counts as a draw");
    gpuLock.unlock();
    DriverTestAccess::SubmitOpenWork();
    Require(Recorder::Active()->OpenBatchSerial() == 0, "batch cap: the end of a submission left a fill open that followed a submit to an idle GPU");
    WaitDeviceIdle(device);
}

struct QueuedCommitBatches {
    AgcDriver::VulkanDevice* device = nullptr;
    std::uint64_t epoch = 0;
    std::uint64_t commits = 0;
    std::uint64_t open = 0;
    bool allQueued = false;
    std::vector<std::uint64_t> batches;

    void Before() {
        if (commits == 0) {
            const auto start = std::chrono::steady_clock::now();
            while (DrawPipeline::QueuedItems() < QueuedCommits && std::chrono::steady_clock::now() - start < WaitLimit) std::this_thread::yield();
            allQueued = DrawPipeline::QueuedItems() >= QueuedCommits;
        }
        Note();
        ++commits;
        ++open;
    }

    void Note() {
        if (device->SubmittedEpoch() == epoch) return;
        epoch = device->SubmittedEpoch();
        batches.push_back(std::exchange(open, 0));
        while (GpuStillBusy(*device)) std::this_thread::yield();
    }

    void Check(const std::string& kind, std::uint64_t idleCap) const {
        std::string found;
        for (const auto batch : batches) found += " " + std::to_string(batch);
        Require(allQueued && commits == QueuedCommits, "batch cap: " + std::to_string(QueuedCommits) + " " + kind + " were not queued together, " + std::to_string(commits) + " were committed");
        Require(batches == std::vector<std::uint64_t>(QueuedCommits / idleCap, idleCap) && open == QueuedCommits % idleCap, "batch cap: an idle GPU did not get a batch at every " + std::to_string(idleCap) + " of " + std::to_string(QueuedCommits) + " queued " + kind + ", but at:" + found);
        std::cout << "batch cap: " << QueuedCommits << " queued " << kind << " reached an idle GPU in batches of " << idleCap << "\n";
    }
};

QueuedCommitBatches queuedDispatches;

void BeforeQueuedDispatch(std::span<const AgcDriver::Graphics::GuestMemorySnapshot>) {
    queuedDispatches.Before();
}

void CheckQueuedDraws(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& work, std::uint64_t idleCap) {
    WaitDeviceIdle(device);
    QueuedCommitBatches draws{&device, device.SubmittedEpoch()};
    for (std::uint64_t index = 0; index < QueuedCommits; ++index) {
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Draw, [&] {
            draws.Before();
            RecordWork(device, work, 1);
            Fire(device, false);
        }, {});
        Recorder::CountRecordedWork();
    }
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Submission);
    draws.Note();
    draws.Check("draws", idleCap);
    DriverTestAccess::SubmitOpenWork();
    Require(Recorder::Active()->OpenBatchSerial() == 0, "batch cap: the end of a submission left the last queued draws open after a submit to an idle GPU");
    WaitDeviceIdle(device);
}

void SubmitDispatches(Slot& slot, std::uint64_t count) {
    std::vector<std::uint32_t> words;
    for (std::uint64_t index = 0; index < count; ++index) Dispatch(words, SpinCode.data(), {Low(slot.spinDescriptor.data()), High(slot.spinDescriptor.data()), 1u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "batch cap: graphics submit failed");
    AgcDriverWaitIdle_nid_postfix();
}

void CheckQueuedDispatches(AgcDriver::VulkanDevice& device, Slot& slot, std::uint64_t idleCap) {
    slot.spinDescriptor = {Low(slot.spinOutput.data()), High(slot.spinOutput.data()) & 0xffffu, sizeof(slot.spinOutput), 0x31016facu};
    SubmitDispatches(slot, 2);
    queuedDispatches = {&device, device.SubmittedEpoch()};
    struct ResetHook { ~ResetHook() { AgcDriver::DriverDetail::Driver::SetDispatchItemHook(nullptr); } } resetHook;
    AgcDriver::DriverDetail::Driver::SetDispatchItemHook(&BeforeQueuedDispatch);
    SubmitDispatches(slot, QueuedCommits);
    queuedDispatches.Check("dispatches", idleCap);
}

std::uint64_t SubmitOpenBatch(AgcDriver::VulkanDevice& device) {
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    const auto serial = Recorder::Active()->OpenBatchSerial();
    device.SubmitRecorded(false);
    return serial;
}

bool HeldWhileBusy(AgcDriver::VulkanDevice& device, GuestBlock& block, const ShaderRecompiler::RecompileResult& work, std::uint64_t cap, bool packets, std::uint32_t iterations) {
    const auto site = SiteName(packets);
    const auto spin = CompileSpin(device, block.Data(), iterations);
    OpenBatch(device, block);
    RecordWork(device, spin, 1);
    const auto spinning = SubmitOpenBatch(device);
    const auto running = [&] { return !Recorder::Active()->WaitSerialFor(spinning, 0); };
    const auto epoch = device.SubmittedEpoch();
    bool busy = running();
    const auto step = [&] {
        RecordWork(device, work, 1);
        CountWork(1);
        Fire(device, packets);
        busy = running();
    };
    while (busy && Recorder::RecordedWorkSinceSubmit() + 1 < cap) {
        step();
        Require(!busy || device.SubmittedEpoch() == epoch, "batch cap: " + site + " submitted a batch below the cap while the GPU was busy");
    }
    if (busy) {
        step();
        Require(device.SubmittedEpoch() == epoch + 1, "batch cap: " + site + " did not submit at the cap while the GPU was busy");
    }
    SubmitOpenBatch(device);
    WaitDeviceIdle(device);
    return busy;
}

void CheckBusyGpu(AgcDriver::VulkanDevice& device, GuestBlock& block, const ShaderRecompiler::RecompileResult& work, std::uint64_t cap, bool packets) {
    for (auto iterations = FirstBusyIterations; iterations <= LastBusyIterations; iterations <<= 1u) {
        if (!HeldWhileBusy(device, block, work, cap, packets, iterations)) continue;
        std::cout << "batch cap: " << SiteName(packets) << " held the open batch up to the cap of " << cap << " behind running work\n";
        return;
    }
    throw std::runtime_error("batch cap: the running work ended before the open batch reached the cap");
}

int RunIdle(std::uint64_t expected) {
    const auto cap = DriverTestAccess::BatchCap();
    Require(DriverTestAccess::BatchIdleCap() == expected && expected != 0 && expected < cap, "batch cap: the idle cap is " + std::to_string(DriverTestAccess::BatchIdleCap()) + ", expected " + std::to_string(expected));
    std::unique_lock setup(AgcDriver::GuestMemory::GpuMutex());
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    setup.unlock();
    if (device == nullptr) return VulkanTestSkipped;
    DriverTestAccess::UseDevice(device);
    {
        GuestBlock block;
        const auto work = CompileSpin(*device, block.Data(), 1u);
        for (const bool packets : {false, true}) {
            for (int batch = 0; batch < 2; ++batch) CheckIdleGpu(*device, block, work, expected, packets);
            CheckBusyGpu(*device, block, work, cap, packets);
        }
        Require(DrawPipeline::Depth() > QueuedCommits, "batch cap: the draw pipeline does not hold " + std::to_string(QueuedCommits) + " commits");
        CheckFillBehindIdleSubmit(*device, block, work, expected);
        CheckQueuedDraws(*device, work, expected);
        CheckQueuedDispatches(*device, block.Data(), expected);
    }
    device.reset();
    DriverTestAccess::Stop();
    std::cout << "batch cap idle test passed\n";
    return 0;
}

void CheckEndOfQueuedDraws(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& work, std::uint64_t cap) {
    WaitDeviceIdle(device);
    std::atomic<bool> queued{false};
    for (std::uint64_t index = 0; index < cap; ++index) {
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Draw, [&] {
            while (!queued.load(std::memory_order_acquire)) std::this_thread::yield();
            RecordWork(device, work, 1);
            Fire(device, false);
        }, {});
        Recorder::CountRecordedWork();
    }
    const auto epoch = device.SubmittedEpoch();
    queued.store(true, std::memory_order_release);
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Submission);
    Require(device.SubmittedEpoch() == epoch + 1 && Recorder::Active()->OpenBatchSerial() != 0, "batch cap: the queued draws were not submitted once at the cap");
    DriverTestAccess::SubmitOpenWork();
    Require(Recorder::Active()->OpenBatchSerial() == 0, "batch cap: the end of a submission left the draws open that were recorded after the submit at the cap");
    WaitDeviceIdle(device);
    std::cout << "batch cap " << cap << ": the end of a submission submitted the draws recorded after the submit at the cap\n";
}

int RunCap(std::uint64_t expected) {
    Require(DriverTestAccess::BatchCap() == expected, "batch cap: the cap is " + std::to_string(DriverTestAccess::BatchCap()) + ", expected " + std::to_string(expected));
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    DriverTestAccess::UseDevice(device);
    {
        GuestBlock block;
        for (const bool packets : {false, true}) CheckCap(*device, block, expected, packets);
        if (expected > 1 && expected < DrawPipeline::Depth()) CheckEndOfQueuedDraws(*device, CompileSpin(*device, block.Data(), 1u), expected);
    }
    device.reset();
    DriverTestAccess::Stop();
    std::cout << "batch cap test passed\n";
    return 0;
}

void CheckWait(Slot& slot, std::uint64_t dispatches, std::uint32_t value) {
    slot.spinDescriptor = {Low(slot.spinOutput.data()), High(slot.spinOutput.data()) & 0xffffu, sizeof(slot.spinOutput), 0x31016facu};
    slot.done = 0;
    std::vector<std::uint32_t> words;
    for (std::uint64_t index = 0; index < dispatches; ++index) Dispatch(words, SpinCode.data(), {Low(slot.spinDescriptor.data()), High(slot.spinDescriptor.data()), SpinIterations});
    ReleaseLabel(words, &slot.label, value);
    WaitEqual(words, &slot.label, value);
    WriteData(words, &slot.done, 1);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "batch cap: compute submit failed");
    const auto start = std::chrono::steady_clock::now();
    while (slot.done == 0) {
        Require(std::chrono::steady_clock::now() - start < WaitLimit, "batch cap: a guest wait behind " + std::to_string(dispatches) + " recorded dispatches did not finish: the open batch was not submitted");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    AgcDriverWaitIdle_nid_postfix();
    Require(slot.label == value, "batch cap: the label did not reach memory");
}

int RunWait(std::uint64_t expected) {
    Require(DriverTestAccess::BatchCap() == expected, "batch cap: the cap is " + std::to_string(DriverTestAccess::BatchCap()) + ", expected " + std::to_string(expected));
    auto probe = OpenVulkanTestDevice();
    if (!probe) return VulkanTestSkipped;
    probe.reset();
    GuestBlock block;
    auto& slot = block.Data();
    const std::uint64_t below = expected != 0 ? expected - 1 : DisabledCapWork;
    std::uint32_t value = 1;
    for (const std::uint64_t dispatches : {std::uint64_t{1}, std::uint64_t{3}, below / 2, below}) {
        CheckWait(slot, dispatches, value++);
        std::cout << "batch cap " << expected << ": a guest wait behind " << dispatches << " recorded dispatches submitted the open batch\n";
    }
    AgcDriverShutdown_nid_postfix();
    std::cout << "batch cap wait test passed\n";
    return 0;
}

}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "cap";
    const std::uint64_t expected = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 128;
    try {
        if (mode == "cap") return RunCap(expected);
        if (mode == "wait") return RunWait(expected);
        if (mode == "idle") return RunIdle(expected);
        throw std::runtime_error("batch cap: unknown mode " + mode);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            if (mode == "wait") AgcDriverShutdown_nid_postfix();
            else DriverTestAccess::Stop();
        } catch (const std::exception& stopError) {
            std::cerr << stopError.what() << '\n';
        }
        return 1;
    }
}
