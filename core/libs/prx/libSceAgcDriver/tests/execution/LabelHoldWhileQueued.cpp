#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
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
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static void Stop() { Driver::Get().stop(); }
    static std::uint64_t BatchCap() { return Driver::batchCap(); }
    static void SubmitDueAfterCommit(VulkanDevice& device) { Driver::Get().submitDueAfterCommit(&device); }
};

}

namespace {

using AgcDriver::DriverDetail::DrawPipeline;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::chrono::seconds WaitLimit{10};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "label hold: cannot allocate the guest block");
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

private:
    std::uint8_t* block = nullptr;
};

struct Outcome {
    bool submitted = false;
    bool open = false;
    bool pending = false;
};

void OpenBatchWithPendingLabel(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const std::array<std::uint32_t, 4> zero{};
    Require(device.FillBuffer(block.Address(), BlockBytes, zero), "label hold: the device must import the test block");
    device.WaitIdle();
    Require(device.FillBuffer(block.Address() + BlockBytes - 16, 16, zero), "label hold: the fill was not recorded");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->OpenBatchSerial() != 0, "label hold: no batch is open");
    Require(!device.SubmittedWorkRunning(), "label hold: submitted work is still running");
    Require(Recorder::PendingLabelSince() == std::nullopt, "label hold: a label is pending before the test made one");
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        Require(device.AfterRecordedWork([] {}, false), "label hold: the completion was not held behind the open batch");
    }
    Require(Recorder::PendingLabelSince().has_value(), "label hold: the completion did not start the label flush deadline");
}

Outcome SubmitDue(AgcDriver::VulkanDevice& device) {
    const auto epoch = device.SubmittedEpoch();
    AgcDriver::GuestMemory::TagGpuLockSite(AgcDriver::GuestMemory::GpuLockSite::Draw);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    DriverTestAccess::SubmitDueAfterCommit(device);
    auto* recorder = Recorder::Active();
    return {device.SubmittedEpoch() != epoch, recorder != nullptr && recorder->OpenBatchSerial() != 0, Recorder::PendingLabelSince().has_value()};
}

void WaitFor(const std::atomic<bool>& flag, const char* what) {
    const auto start = std::chrono::steady_clock::now();
    while (!flag.load(std::memory_order_acquire)) {
        Require(std::chrono::steady_clock::now() - start < WaitLimit, std::string("label hold: timed out waiting for ") + what);
        std::this_thread::yield();
    }
}

Outcome SubmitDueOnCommitter(AgcDriver::VulkanDevice& device, std::optional<DrawPipeline::CommitKind> behind) {
    auto& pipeline = DrawPipeline::Queue0();
    std::atomic<bool> queued{false};
    std::atomic<bool> ran{false};
    Outcome outcome;
    pipeline.Enqueue(DrawPipeline::CommitKind::Draw, [&] {
        WaitFor(queued, "the commit queued behind");
        outcome = SubmitDue(device);
        ran.store(true, std::memory_order_release);
    }, {});
    if (behind.has_value()) pipeline.Enqueue(*behind, [] {}, {});
    queued.store(true, std::memory_order_release);
    pipeline.Drain(DrawPipeline::DrainReason::Submission);
    Require(ran.load(std::memory_order_acquire), "label hold: the committer did not run the commit");
    return outcome;
}

Outcome SubmitDueOffCommitter(AgcDriver::VulkanDevice& device) {
    auto& pipeline = DrawPipeline::Queue0();
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
    pipeline.Enqueue([&] {
        started.store(true, std::memory_order_release);
        WaitFor(release, "the test thread's check");
    }, {});
    pipeline.Enqueue(DrawPipeline::CommitKind::Draw, [] {}, {});
    WaitFor(started, "the committer to start the first commit");
    Outcome outcome;
    try {
        outcome = SubmitDue(device);
    } catch (...) {
        release.store(true, std::memory_order_release);
        pipeline.Drain(DrawPipeline::DrainReason::Submission);
        throw;
    }
    release.store(true, std::memory_order_release);
    pipeline.Drain(DrawPipeline::DrainReason::Submission);
    return outcome;
}

void ExpectSubmitted(const Outcome& outcome, const std::string& what) {
    Require(outcome.submitted && !outcome.open && !outcome.pending, "label hold: " + what + " did not submit the batch holding the pending label");
}

void ExpectHeld(const Outcome& outcome, const std::string& what) {
    Require(!outcome.submitted && outcome.open && outcome.pending, "label hold: " + what + " submitted the batch holding the pending label");
}

int Run(const std::string& mode) {
    if (DrawPipeline::Depth() == 0) return VulkanTestSkipped;
    const bool hold = std::getenv("APS5_LABEL_HOLD_WHILE_QUEUED") != nullptr;
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    DriverTestAccess::UseDevice(device);
    {
        GuestBlock block;
        OpenBatchWithPendingLabel(*device, block);
        if (mode == "expired") std::this_thread::sleep_for(std::chrono::milliseconds(20));
        else std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (mode == "queued" || mode == "indirect" || mode == "label") {
            const auto behind = mode == "queued" ? DrawPipeline::CommitKind::Draw : mode == "indirect" ? DrawPipeline::CommitKind::IndirectDraw : DrawPipeline::CommitKind::EndOfPipe;
            const std::string what = std::string("a draw commit with ") + (mode == "indirect" ? "an indirect draw" : "a " + mode) + " commit queued behind it";
            const auto outcome = SubmitDueOnCommitter(*device, behind);
            if (hold) ExpectHeld(outcome, what);
            else ExpectSubmitted(outcome, what + " and the hold off");
            if (hold) ExpectSubmitted(SubmitDueOnCommitter(*device, std::nullopt), "the last queued draw commit");
        } else if (mode == "nondraw") {
            ExpectSubmitted(SubmitDueOnCommitter(*device, DrawPipeline::CommitKind::DmaFill), "a draw commit with only a DMA fill queued behind it");
        } else if (mode == "last") {
            ExpectSubmitted(SubmitDueOnCommitter(*device, std::nullopt), "a draw commit with nothing queued behind it");
        } else if (mode == "expired") {
            ExpectSubmitted(SubmitDueOnCommitter(*device, DrawPipeline::CommitKind::Draw), "a draw commit whose label is past the busy deadline");
        } else if (mode == "capped") {
            const auto cap = DriverTestAccess::BatchCap();
            Require(cap != 0, "label hold: the capped case needs a batch cap");
            while (Recorder::RecordedWorkSinceSubmit() < cap) Recorder::CountRecordedWork();
            ExpectSubmitted(SubmitDueOnCommitter(*device, DrawPipeline::CommitKind::Draw), "a draw commit at the batch cap");
        } else if (mode == "worker") {
            ExpectSubmitted(SubmitDueOffCommitter(*device), "a commit outside the draw committer");
        } else {
            throw std::runtime_error("label hold: unknown mode " + mode);
        }
        {
            std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
            device->SubmitRecorded(false);
        }
        device->WaitIdle();
    }
    device.reset();
    DriverTestAccess::Stop();
    std::cout << "label hold " << mode << (hold ? " (hold on)" : " (hold off)") << " passed\n";
    return 0;
}

}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "queued";
    try {
        return Run(mode);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            DriverTestAccess::Stop();
        } catch (const std::exception& stopError) {
            std::cerr << stopError.what() << '\n';
        }
        return 1;
    }
}
