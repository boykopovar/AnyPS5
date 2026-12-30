#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameCapture.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "tests/TemporaryFile.hpp"
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::uint64_t Accept(std::uint64_t submissions) {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        return std::exchange(driver.accepted, driver.accepted + submissions);
    }
    static void Complete(std::uint64_t serial) {
        auto& driver = Driver::Get();
        {
            std::lock_guard lock(driver.mutex);
            driver.markCompleted(serial);
        }
        driver.changed.notify_all();
    }
    static bool TitleHeld() {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        return driver.idleWaiters != 0;
    }
};

}

namespace {

using AgcDriver::FrameCallKind;
using AgcDriver::FrameCaptureReader;
using AgcDriver::FrameCaptureWriter;
using AgcDriver::FrameMemoryKind;

constexpr std::uint32_t Handle = 7;
constexpr std::size_t BlockBytes = 1u << 20;
constexpr std::size_t Frames = 6;
constexpr std::size_t CapturedFrames = 3;

void check(bool condition, const std::string& reason) {
    if (!condition) throw std::runtime_error(reason);
}

class Request final : public AgcDriver::IFlipRequest {
public:
    explicit Request(std::atomic<int>& ready) : ready(ready) {}
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override { ++ready; }
    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
    }

private:
    std::atomic<int>& ready;
};

class Output final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<Request>(ready); }
    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
    }
    std::atomic<int> ready = 0;
};

class HeldOutput final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<Request>(ready); }
    void WaitForFlipRoom() override {
        std::unique_lock lock(mutex);
        waiting = true;
        changed.notify_all();
        changed.wait(lock, [&] { return room; });
    }
    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
    }
    bool WaitUntilHeld() {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(10), [&] { return waiting; });
    }
    void Open() {
        {
            std::lock_guard lock(mutex);
            room = true;
        }
        changed.notify_all();
    }
    std::atomic<int> ready = 0;

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool waiting = false;
    bool room = false;
};

std::byte* allocate() {
    auto* const block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
    check(block != nullptr, "cannot allocate guest memory");
    GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04, BlockBytes);
    GuestAllocations::Mutation mutation;
    mutation.Add(block, BlockBytes, true, true, true);
    return block;
}

std::byte* allocateWatched() {
    auto* const block = allocate();
#ifndef _WIN32
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
#endif
    check(AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uintptr_t>(block), BlockBytes), "the guest write watch does not cover the test memory");
    return block;
}

void submitEopFrame(std::byte* block, std::size_t frame) {
    const auto token = AgcDriverReserveEopFlip_nid_postfix(AgcDriver::FlipInfo{Handle, 0, 1, static_cast<std::int64_t>(frame)});
    check(token != 0, "the EOP flip of frame " + std::to_string(frame) + " was not reserved");
    auto* const words = reinterpret_cast<std::uint32_t*>(block + frame * 256);
    const auto label = reinterpret_cast<std::uintptr_t>(block + BlockBytes / 2 + frame * 8);
    const std::array<std::uint32_t, 8> release{0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(label), static_cast<std::uint32_t>(label >> 32u), 1u, 0u, token};
    std::memcpy(words, release.data(), sizeof(release));
    Packet packet{words, static_cast<std::uint32_t>(release.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the EOP submission of frame " + std::to_string(frame) + " failed");
}

std::uint32_t* submitRewound(std::byte* block, std::size_t frame) {
    const auto token = AgcDriverReserveEopFlip_nid_postfix(AgcDriver::FlipInfo{Handle, 0, 1, static_cast<std::int64_t>(frame)});
    check(token != 0, "the EOP flip of frame " + std::to_string(frame) + " was not reserved");
    auto* const words = reinterpret_cast<std::uint32_t*>(block + frame * 256);
    const auto label = reinterpret_cast<std::uintptr_t>(block + BlockBytes / 2 + frame * 8);
    const std::array<std::uint32_t, 10> commands{0xc0005900u, 0u, 0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(label), static_cast<std::uint32_t>(label >> 32u), 1u, 0u, token};
    std::memcpy(words, commands.data(), sizeof(commands));
    Packet packet{words, static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the rewound submission of frame " + std::to_string(frame) + " failed");
    return &words[1];
}

void release(std::uint32_t* control) {
    std::atomic_ref<std::uint32_t>(*control).store(AgcDriver::Pm4::RewindValid, std::memory_order_release);
}

void waitPresented(const Output& output, int presented) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (output.ready.load() < presented) {
        check(std::chrono::steady_clock::now() < deadline, "the rewind tail of frame " + std::to_string(presented - 1) + " did not flip");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void submitRewindFrame(std::byte* block, std::size_t frame, const Output& output) {
    const auto presented = output.ready.load();
    release(submitRewound(block, frame));
    waitPresented(output, presented + 1);
}

std::filesystem::path captureDirectory() {
#ifdef _WIN32
    const wchar_t* directory = _wgetenv(L"APS5_FRAME_CAPTURE");
#else
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
#endif
    check(directory != nullptr && *directory != 0, "APS5_FRAME_CAPTURE is not set");
    return directory;
}

std::filesystem::path triggerPath() {
#ifdef _WIN32
    const wchar_t* trigger = _wgetenv(L"APS5_FRAME_CAPTURE_TRIGGER");
#else
    const char* trigger = std::getenv("APS5_FRAME_CAPTURE_TRIGGER");
#endif
    return trigger == nullptr ? std::filesystem::path() : std::filesystem::path(trigger);
}

std::filesystem::path clearCaptureAndTrigger() {
    const auto trigger = triggerPath();
    check(!trigger.empty(), "the test needs APS5_FRAME_CAPTURE_TRIGGER");
    const std::filesystem::path directory(captureDirectory());
    std::filesystem::remove(trigger);
    std::filesystem::remove_all(directory);
    return directory;
}

void checkCapturedFrames(const std::filesystem::path& directory) {
    const FrameCaptureReader reader{directory};
    check(!reader.Truncated(), "the capture is truncated");
    check(reader.Header().find("\"frames\":" + std::to_string(CapturedFrames)) != std::string::npos, "the capture header does not record " + std::to_string(CapturedFrames) + " frames: " + reader.Header());
    const auto& calls = reader.Calls();
    const auto start = std::find_if(calls.begin(), calls.end(), [](const auto& call) { return call.kind == FrameCallKind::FrameStart; });
    check(start != calls.end(), "the capture has no frame start");
    std::size_t submits = 0, reservations = 0;
    FrameCallKind first = FrameCallKind::End;
    for (auto call = start + 1; call != calls.end(); ++call) {
        if (call->kind == FrameCallKind::Submit || call->kind == FrameCallKind::ReserveEopFlip) {
            if (first == FrameCallKind::End) first = call->kind;
            submits += call->kind == FrameCallKind::Submit;
            reservations += call->kind == FrameCallKind::ReserveEopFlip;
        }
    }
    check(first == FrameCallKind::ReserveEopFlip, "the capture started between a reservation and the submission that flips it");
    check(submits == CapturedFrames && reservations == CapturedFrames,
          "the captured frames hold " + std::to_string(submits) + " submissions and " + std::to_string(reservations) + " reservations, expected " + std::to_string(CapturedFrames) + " of each");
}

void testEopFramesCountOnce() {
    const auto directory = captureDirectory();
    auto* const block = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    for (std::size_t frame = 0; frame < Frames; ++frame) submitEopFrame(block, frame);
    AgcDriverWaitIdle_nid_postfix();
    check(output->ready.load() == static_cast<int>(Frames), "the driver presented " + std::to_string(output->ready.load()) + " of the EOP flips");
    checkCapturedFrames(directory);
}

void submitWords(std::span<const std::uint32_t> words, std::byte* at) {
    std::memcpy(at, words.data(), words.size_bytes());
    Packet packet{reinterpret_cast<std::uint32_t*>(at), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "a submission was refused");
}

void testClockHeldWhileStoring() {
    constexpr std::size_t StoredBlocks = 96;
    const auto directory = captureDirectory();
    std::filesystem::remove_all(directory);
    auto* const block = allocate();
    std::vector<std::byte*> stored(StoredBlocks);
    for (auto& data : stored) data = allocate();
    std::mt19937_64 random(1);
    const auto fill = [&] {
        for (auto* const data : stored) {
            for (std::size_t offset = 0; offset < BlockBytes; offset += sizeof(std::uint64_t)) {
                const auto value = random();
                std::memcpy(data + offset, &value, sizeof(value));
            }
        }
    };
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    std::vector<std::uint64_t> clock;
    const auto submit = [&](std::size_t frame) {
        fill();
        AgcDriverWaitIdle_nid_postfix();
        const auto host = std::chrono::steady_clock::now();
        const auto title = sceKernelGetProcessTime();
        submitEopFrame(block, frame);
        clock.push_back(sceKernelGetProcessTime());
        const auto hostMicros = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - host).count();
        const auto titleMicros = static_cast<std::int64_t>(clock.back() - title);
        check(titleMicros * 2 < hostMicros, "the title's clock ran " + std::to_string(titleMicros) + " us of the " + std::to_string(hostMicros) + " us in which the recorder stored memory at frame " + std::to_string(frame));
    };
    const std::array<std::uint32_t, 2> nop{0xc0001000u, 0};
    submitWords(nop, block + 2048);
    AgcDriverWaitIdle_nid_postfix();
    for (std::size_t frame = 0; frame <= CapturedFrames; ++frame) submit(frame);
    AgcDriverWaitIdle_nid_postfix();
    for (std::size_t frame = 1; frame < clock.size(); ++frame) {
        check(clock[frame] > clock[frame - 1], "the title's clock stood still from the store of frame " + std::to_string(frame - 1) + " to the store of frame " + std::to_string(frame));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    check(sceKernelGetProcessTime() > clock.back(), "the title's clock stood still after the store of the last frame");
    const FrameCaptureReader reader{directory};
    const std::string key = "\"guest_clock_us\":[";
    const auto begin = reader.Header().find(key);
    check(begin != std::string::npos, "the capture header has no title clock: " + reader.Header());
    std::istringstream list(reader.Header().substr(begin + key.size()));
    std::vector<std::uint64_t> times;
    for (std::uint64_t time = 0; list >> time;) {
        times.push_back(time);
        if (list.get() != ',') break;
    }
    check(times.size() == CapturedFrames + 1, "the capture header holds " + std::to_string(times.size()) + " title times for " + std::to_string(CapturedFrames) + " frames");
    for (std::size_t frame = 0; frame < times.size(); ++frame) {
        check(times[frame] <= clock[frame] && (frame == 0 || times[frame] >= clock[frame - 1]), "the title time of frame boundary " + std::to_string(frame) + " lies outside the call that ended the frame");
    }
}

std::int64_t clockRunWhile(const std::function<void()>& body) {
    const auto before = sceKernelGetProcessTime();
    body();
    return static_cast<std::int64_t>(sceKernelGetProcessTime() - before);
}

void testClockHeldWhileRecorderWaits() {
    using AgcDriver::DriverDetail::DriverTestAccess;
    constexpr std::chrono::milliseconds Wait(50);
    auto* const recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "the frame recorder is not active");
    const std::filesystem::path directory(captureDirectory());
    std::filesystem::remove_all(directory);
    auto* const block = allocate();
    auto* const display = allocate();
    AgcDriverWaitIdle_nid_postfix();
    const auto pause = [&] { std::this_thread::sleep_for(Wait); };
    std::int64_t startRan = -1;
    AgcDriver::FrameRecorder::SetStartIdleWaitForTest([&] {
        startRan = clockRunWhile(pause);
        return true;
    });
    struct Restore {
        AgcDriver::FrameRecorder& recorder;
        ~Restore() {
            AgcDriver::FrameRecorder::SetStartIdleWaitForTest({});
            recorder.SetSettlementWaitObserverForTest({});
        }
    } restore{*recorder};
    recorder->FrameBoundary();
    check(std::filesystem::exists(directory / FrameCaptureWriter::MemoryName), "the capture did not start at the first frame boundary");
    check(startRan == 0, "the title's clock ran " + std::to_string(startRan) + " us while the recorder waited for the driver to go idle before its snapshot");

    block[0] = std::byte{1};
    const auto settling = DriverTestAccess::Accept(1) + 1;
    std::int64_t settleRan = -1;
    recorder->SetSettlementWaitObserverForTest([&] {
        if (settleRan < 0) settleRan = clockRunWhile(pause);
        DriverTestAccess::Complete(settling);
    });
    recorder->Suspend([] {});
    recorder->SetSettlementWaitObserverForTest({});
    check(settleRan >= 0, "the recorder did not wait for submitted GPU work before storing a title write");
    check(settleRan == 0, "the title's clock ran " + std::to_string(settleRan) + " us while the recorder waited for submitted GPU work before storing a title write");

    recorder->PresentBuffer(AgcDriver::DisplayBuffer{reinterpret_cast<std::uintptr_t>(display), 0x8000000000000000ull, 64, 64, 1, 64});
    const auto drawing = DriverTestAccess::Accept(1) + 1;
    bool settledAgain = false;
    recorder->SetSettlementWaitObserverForTest([&] { settledAgain = true; });
    std::int64_t referenceRan = -1;
    std::atomic<bool> finished = false;
    std::thread completer([&] {
        while (!DriverTestAccess::TitleHeld() && !finished.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!finished.load()) referenceRan = clockRunWhile(pause);
        DriverTestAccess::Complete(drawing);
    });
    recorder->FrameBoundary();
    finished.store(true);
    completer.join();
    check(!settledAgain, "the recorder waited for submitted GPU work before its last memory delta, so the clock was not measured in the wait before the reference frames");
    check(std::filesystem::exists(directory / FrameCaptureWriter::HeaderName), "the capture did not finish at the second frame boundary");
    check(referenceRan >= 0, "the recorder did not wait for the driver to go idle before storing the reference frames");
    check(referenceRan == 0, "the title's clock ran " + std::to_string(referenceRan) + " us while the recorder waited for the driver to go idle before storing the reference frames");
}

void testRewindTailFramesCount() {
    const auto directory = captureDirectory();
    std::filesystem::remove_all(directory);
    auto* const block = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    for (std::size_t frame = 0; frame < Frames; ++frame) submitRewindFrame(block, frame, *output);
    AgcDriverWaitIdle_nid_postfix();
    check(std::filesystem::exists(directory), "flips made by rewind tails did not reach the frame recorder, so the capture did not start");
    checkCapturedFrames(directory);
}

void testRewindReleasedAfterCall() {
    const auto directory = captureDirectory();
    std::filesystem::remove_all(directory);
    auto* const block = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    std::chrono::steady_clock::duration slowest{};
    std::uint32_t* parked = nullptr;
    for (std::size_t frame = 0; frame < Frames; ++frame) {
        const auto began = std::chrono::steady_clock::now();
        auto* const control = submitRewound(block, frame);
        slowest = std::max(slowest, std::chrono::steady_clock::now() - began);
        if (parked != nullptr) {
            release(parked);
            waitPresented(*output, static_cast<int>(frame));
        }
        parked = control;
    }
    release(parked);
    waitPresented(*output, static_cast<int>(Frames));
    for (std::size_t frame = Frames; frame < 2 * Frames; ++frame) submitRewindFrame(block, frame, *output);
    AgcDriverWaitIdle_nid_postfix();
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(slowest).count();
    check(slowest < std::chrono::seconds(1), "a driver call waited " + std::to_string(waited) + " ms at a frame boundary for a REWIND its thread releases after the call");
    check(std::filesystem::exists(directory), "the capture did not start at an idle frame boundary after the busy ones");
    checkCapturedFrames(directory);
    const FrameCaptureReader reader{std::filesystem::path(directory)};
    const auto start = std::find_if(reader.Calls().begin(), reader.Calls().end(), [](const auto& call) { return call.kind == FrameCallKind::FrameStart; });
    check(start->values.at(0) >= Frames - 1, "the capture started at frame boundary " + std::to_string(start->values.at(0)) + ", while a REWIND was still parked");
}

void testFlipsCountPerThread() {
    auto* const block = allocate();
    const auto& driver = AgcDriver::DriverDetail::Driver::Get();
    const auto before = driver.FlipSubmissions();
    std::uint64_t otherBefore = 0, otherAfter = 0;
    std::exception_ptr failure;
    std::thread submitter([&] {
        try {
            otherBefore = driver.FlipSubmissions();
            submitEopFrame(block, 0);
            otherAfter = driver.FlipSubmissions();
        } catch (...) {
            failure = std::current_exception();
        }
    });
    submitter.join();
    if (failure) std::rethrow_exception(failure);
    AgcDriverWaitIdle_nid_postfix();
    check(otherAfter == otherBefore + 1, "the flipping submission did not count on the thread that made it");
    check(driver.FlipSubmissions() == before, "a flip submitted on another thread changed this thread's flip count, so a submission of this thread that overlaps it would end a captured frame");
}

void testSettledHoldsAdmissions() {
    AgcDriverWaitIdle_nid_postfix();
    check(AgcDriverHoldSettled_nid_postfix(1000), "the idle driver did not settle");
    std::uint64_t before = 0, completed = 0;
    AgcDriverSerialProgress_nid_postfix(&before, &completed);
    std::atomic<bool> admitted{false};
    std::thread submitter([&] {
        AgcDriverSuspendPoint_nid_postfix();
        admitted.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::uint64_t accepted = 0;
    AgcDriverSerialProgress_nid_postfix(&accepted, &completed);
    const bool held = !admitted.load() && accepted == before;
    AgcDriverReleaseSettled_nid_postfix();
    submitter.join();
    AgcDriverWaitIdle_nid_postfix();
    check(held, "the driver admitted a submission while a settled hold was taken on an idle driver");
}

void testCompletedWorkStartsAtOnce() {
    using namespace AgcDriver::DriverDetail;
    auto& driver = Driver::Get();
    auto* const block = allocate();
    const std::array<std::uint32_t, 2> nop{0xc0001000u, 0u};
    AgcDriverWaitIdle_nid_postfix();
    for (int round = 0; round < 20000; ++round) {
        submitWords(nop, block);
        check(driver.WaitSettledFor(std::chrono::seconds(5)), "the driver did not settle behind a NOP");
        std::vector<ParkedSubmission> parked;
        std::vector<std::uint64_t> finished;
        std::string reason;
        const bool resumable = driver.ParkedSubmissions(parked, finished, reason);
        driver.ReleaseSettled();
        check(resumable && parked.empty() && finished.empty(), "a capture could not start in round " + std::to_string(round) + " although every submission had completed: " + reason);
    }
}

void testParkedResumesRefuseUnsavedState() {
    using namespace AgcDriver::DriverDetail;
    auto& driver = Driver::Get();
    auto* const block = allocate();
    auto* const label = reinterpret_cast<std::uint32_t*>(block + BlockBytes / 2);
    auto gate = std::atomic_ref<std::uint32_t>(*label);
    const auto address = reinterpret_cast<std::uintptr_t>(label);
    const std::array<std::uint32_t, 7> wait{0xc0053c00u, 0x13u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u, 0xffffffffu, 0u};
    const std::array<std::uint32_t, 5> writeRegister{0xc0033700u, 0u, 0xc340u, 0u, 74u};
    const auto refusal = [&] {
        std::string reason;
        if (!driver.WaitSettledFor(std::chrono::seconds(2))) return std::string("the driver did not settle");
        std::vector<ParkedSubmission> parked;
        std::vector<std::uint64_t> finished;
        const bool resumable = driver.ParkedSubmissions(parked, finished, reason);
        driver.ReleaseSettled();
        return resumable ? std::string("the snapshot would resume it") : reason;
    };

    std::array<std::uint32_t, writeRegister.size() + wait.size()> local{};
    std::ranges::copy(writeRegister, local.begin());
    std::ranges::copy(wait, local.begin() + writeRegister.size());
    submitWords(local, block);
    const auto localRefusal = refusal();
    gate.store(1, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(localRefusal.find("after packets of its submission that set queue state") != std::string::npos, "capturing after a local register WRITE_DATA: " + localRefusal);

    const std::array<std::uint32_t, 4> twoRewinds{0xc0005900u, 0u, 0xc0005900u, 0u};
    std::array<std::uint32_t, writeRegister.size() + twoRewinds.size()> ancestor{};
    std::ranges::copy(writeRegister, ancestor.begin());
    std::ranges::copy(twoRewinds, ancestor.begin() + writeRegister.size());
    auto* const chained = reinterpret_cast<std::uint32_t*>(block + 1024);
    submitWords(ancestor, block + 1024);
    const auto firstRefusal = refusal();
    release(chained + 6);
    const auto ancestorRefusal = refusal();
    release(chained + 8);
    AgcDriverWaitIdle_nid_postfix();
    check(firstRefusal.find("after packets of its submission that set queue state") != std::string::npos, "capturing at the REWIND after a register WRITE_DATA: " + firstRefusal);
    check(ancestorRefusal.find("after packets of its submission that set queue state") != std::string::npos, "capturing with a register WRITE_DATA in a REWIND ancestor: " + ancestorRefusal);

    const std::array<std::uint32_t, 4> rewind{0xc0005900u, 0u, 0xc0001000u, 0u};
    submitWords(rewind, block + 2048);
    submitWords(wait, block + 3072);
    gate.store(0, std::memory_order_release);
    const auto queuedRefusal = refusal();
    release(reinterpret_cast<std::uint32_t*>(block + 2048) + 1);
    const bool liveFinished = driver.WaitIdleFor(std::chrono::seconds(2));
    gate.store(1, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(liveFinished, "the live queue did not honor the wait decision it made at acceptance");
    check(queuedRefusal.find("with a wait already satisfied when the submission was accepted") != std::string::npos, "capturing a queued wait with an acceptance decision: " + queuedRefusal);

    gate.store(0, std::memory_order_release);
    auto* const later = reinterpret_cast<std::uint32_t*>(block + 4096);
    submitWords(rewind, block + 4096);
    submitWords(wait, block + 5120);
    gate.store(1, std::memory_order_release);
    const auto replayWaitRefusal = refusal();
    release(later + 1);
    AgcDriverWaitIdle_nid_postfix();
    check(replayWaitRefusal.find("with a memory wait whose acceptance decision could change in replay") != std::string::npos,
          "capturing a queued wait that replay could newly accept as satisfied: " + replayWaitRefusal);

    auto* const inherited = reinterpret_cast<std::uint32_t*>(block + 6144);
    submitWords(rewind, block + 6144);
    const auto inheritedRefusal = refusal();
    release(inherited + 1);
    AgcDriverWaitIdle_nid_postfix();
    check(inheritedRefusal.find("with queue state left by earlier submissions") != std::string::npos,
          "capturing a parked submission that inherited changed queue registers: " + inheritedRefusal);

    gate.store(0, std::memory_order_release);
    auto* const compute = reinterpret_cast<std::uint32_t*>(block + 7168);
    std::ranges::copy(wait, compute);
    const Packet computeWait{compute, static_cast<std::uint32_t>(wait.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(0x20, &computeWait) == 0, "the compute wait could not be submitted");
    const auto idleRefusal = refusal();
    gate.store(1, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(idleRefusal.find("idle queue 0x0 retains queue state left by earlier submissions") != std::string::npos,
          "capturing with changed registers on an idle graphics queue: " + idleRefusal);

    AgcDriverSuspendPoint_nid_postfix();
    AgcDriverWaitIdle_nid_postfix();
    gate.store(0, std::memory_order_release);
    check(sceAgcDriverSubmitAcb(0x20, &computeWait) == 0, "the compute wait after suspend could not be submitted");
    const auto afterSuspend = refusal();
    gate.store(1, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(afterSuspend == "the snapshot would resume it", "capturing after a completed suspend reset the next graphics submission: " + afterSuspend);

    auto* const semaphore = reinterpret_cast<std::uint64_t*>(label + 2);
    const auto semaphoreAddress = reinterpret_cast<std::uintptr_t>(semaphore);
    auto* const taking = reinterpret_cast<std::uint32_t*>(block + 8192);
    const std::array<std::uint32_t, 4> semaphoreWait{0xc0023900u, static_cast<std::uint32_t>(semaphoreAddress), static_cast<std::uint32_t>(semaphoreAddress >> 32u), 0xe0000000u};
    std::ranges::copy(semaphoreWait, taking);
    const Packet computeSemaphore{taking, static_cast<std::uint32_t>(semaphoreWait.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(0x20, &computeSemaphore) == 0, "the compute semaphore wait could not be submitted");
    const auto semaphoreRefusal = refusal();
    std::atomic_ref<std::uint64_t>(*semaphore).store(1, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(semaphoreRefusal.find("at a MEM_SEMAPHORE") != std::string::npos, "capturing a queue parked on a MEM_SEMAPHORE: " + semaphoreRefusal);
}

void testQueuedCommandsReadAgain() {
    using namespace AgcDriver::DriverDetail;
    auto& driver = Driver::Get();
    auto* const block = allocateWatched();
    auto* const labels = reinterpret_cast<std::uint32_t*>(block + BlockBytes / 2);
    const auto at = [&](std::size_t offset) { return reinterpret_cast<std::uint32_t*>(block + offset); };
    const auto lowOf = [](const void* pointer) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer)); };
    const auto highOf = [](const void* pointer) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer) >> 32u); };
    const auto waitFor = [&](const std::uint32_t* label) { return std::vector<std::uint32_t>{0xc0053c00u, 0x13u, lowOf(label), highOf(label), 1u, 0xffffffffu, 0u}; };
    const auto store = [&](const std::uint32_t* label, std::uint32_t value) { return std::vector<std::uint32_t>{0xc0033700u, 0x00100200u, lowOf(label), highOf(label), value}; };
    const auto joined = [](std::vector<std::uint32_t> first, const std::vector<std::uint32_t>& second) {
        first.insert(first.end(), second.begin(), second.end());
        return first;
    };
    const auto set = [](std::uint32_t* label, std::uint32_t value) { std::atomic_ref<std::uint32_t>(*label).store(value, std::memory_order_release); };
    const auto get = [](std::uint32_t* label) { return std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire); };
    std::vector<ParkedSubmission> parked;
    const auto refusal = [&] {
        std::string reason;
        std::vector<std::uint64_t> finished;
        if (!driver.WaitSettledFor(std::chrono::seconds(5))) return std::string("the driver did not settle");
        const bool resumable = driver.ParkedSubmissions(parked, finished, reason);
        driver.ReleaseSettled();
        return resumable ? std::string() : reason;
    };

    auto* const unread = at(1024);
    submitWords(waitFor(labels), block);
    auto broken = store(labels + 1, 1);
    broken[0] = 0xc0ff3700u;
    submitWords(broken, block + 1024);
    const auto unreadRefusal = refusal();
    unread[0] = 0xc0033700u;
    set(labels, 1);
    AgcDriverWaitIdle_nid_postfix();
    check(unreadRefusal.find("with commands the driver could not read when it was submitted") != std::string::npos, "a capture would start with a queued submission whose commands were not read yet: " + unreadRefusal);
    check(get(labels + 1) == 1, "the queue did not run the commands written after their submission");

    auto* const stored = at(4096);
    submitWords(waitFor(labels + 2), block + 3072);
    submitWords(store(labels + 3, 1), block + 4096);
    const auto unchanged = refusal();
    const auto sameValue = joined(store(stored + 4, 1), store(labels + 4, 1));
    std::ranges::copy(sameValue, at(5120));
    const Packet compute{at(5120), static_cast<std::uint32_t>(sameValue.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(0x20, &compute) == 0, "the compute store was refused");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (get(labels + 4) != 1 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool ahead = get(labels + 4) == 1;
    const auto storedRefusal = refusal();
    set(stored + 4, 2);
    set(labels + 2, 1);
    AgcDriverWaitIdle_nid_postfix();
    check(unchanged.empty(), "a queued submission nothing wrote since it was read was refused: " + unchanged);
    check(ahead, "the compute store did not run beside the parked queue");
    check(get(labels + 3) == 2, "the queue did not read commands again that a queue stored over and the title rewrote");
    check(storedRefusal.find("that GPU or driver work may have written since the driver read them") != std::string::npos, "a capture would take commands for final that the live queue reads again: " + storedRefusal);

    auto* const gated = at(8192);
    auto hidden = joined(waitFor(labels + 6), store(labels + 7, 1));
    hidden[0] = 0xc0051000u;
    submitWords(joined(waitFor(labels + 5), store(gated, 0xc0053c00u)), block + 7168);
    submitWords(hidden, block + 8192);
    const auto beforeStore = refusal();
    set(labels + 5, 1);
    const auto parkedBy = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto parkedAgain = [&] {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == reinterpret_cast<std::uintptr_t>(labels + 6); });
    };
    while (!parkedAgain() && std::chrono::steady_clock::now() < parkedBy) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool readAgain = parkedAgain();
    const auto insideRefusal = readAgain ? refusal() : std::string("the queue did not park at the wait a queue stored into its commands");
    set(labels + 6, 1);
    AgcDriverWaitIdle_nid_postfix();
    check(beforeStore.empty(), "a queued submission that its queue rewrites only after the start was refused: " + beforeStore);
    check(insideRefusal.empty() && parked.size() == 1 && parked[0].address == reinterpret_cast<std::uintptr_t>(gated) && parked[0].words == hidden.size(),
          "a queue parked in commands it read again is not resumed at its wait: " + insideRefusal);
    check(get(labels + 7) == 1, "the commands read again did not run past their wait");

    auto* const late = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
    check(late != nullptr, "cannot allocate guest memory");
    GuestArena::GuestArenaCommit_nid_postfix(late, BlockBytes, 0x04, BlockBytes);
    submitWords(waitFor(labels + 8), block + 9216);
    submitWords(store(labels + 9, 1), late);
    const auto unregistered = refusal();
    GuestAllocations::Mutation().Add(late, BlockBytes, true, true, true);
    const auto registered = refusal();
    set(labels + 8, 1);
    AgcDriverWaitIdle_nid_postfix();
    check(unregistered.empty(), "a queued submission neither the driver nor a replay reads again was refused: " + unregistered);
    check(registered.find("that only one of the driver and a replay reads again") != std::string::npos, "a capture would start with commands only a replay reads again: " + registered);
    check(get(labels + 9) == 1, "the submission outside the registered allocations did not run");
}

void testWaitingRecorderAdmitsBesideBlockedFlip() {
    const auto directory = clearCaptureAndTrigger();
    auto* const block = allocate();
    auto output = std::make_shared<HeldOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto* const done = reinterpret_cast<std::uint32_t*>(block + BlockBytes / 2);
    auto* const registers = reinterpret_cast<std::uint32_t*>(block + BlockBytes / 2 + 256);
    registers[0] = 0x10;
    registers[1] = 74;
    const auto at = [](const void* pointer) { return reinterpret_cast<std::uintptr_t>(pointer); };
    const std::array<std::uint32_t, 10> listed{
        0xc0039f00u, static_cast<std::uint32_t>(at(registers)), static_cast<std::uint32_t>(at(registers) >> 32u), 0x80000000u, 1u,
        0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(at(done)), static_cast<std::uint32_t>(at(done) >> 32u), 1u};
    submitWords(listed, block);
    std::exception_ptr flipFailure;
    std::thread flipper([&] {
        try {
            const std::array<std::uint32_t, 6> flip{AgcDriver::FlipPacketHeader, Handle, 0, 1, 0, 0};
            submitWords(flip, block + 1024);
        } catch (...) {
            flipFailure = std::current_exception();
        }
    });
    const bool held = output->WaitUntilHeld();
    std::promise<void> admitted;
    auto admission = admitted.get_future();
    std::thread writer([&] {
        const std::array<std::uint32_t, 2> nop{0xc0001000u, 0};
        submitWords(nop, block + 2048);
        admitted.set_value();
    });
    const bool besideFlip = admission.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    output->Open();
    writer.join();
    flipper.join();
    if (flipFailure) std::rethrow_exception(flipFailure);
    AgcDriverWaitIdle_nid_postfix();
    check(held, "the flip submission did not wait for flip room");
    check(besideFlip, "with the frame recorder waiting for its trigger, a submission waited for another thread's submission that was waiting for flip room");
    check(std::atomic_ref<std::uint32_t>(*done).load() == 1, "the register list submitted before the flip was not executed");
    check(!std::filesystem::exists(directory) || std::filesystem::is_empty(directory), "the frame recorder started without its trigger");
}

class Latch {
public:
    void Open() {
        {
            std::lock_guard lock(mutex);
            open = true;
        }
        changed.notify_all();
    }
    bool Wait() {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(10), [&] { return open; });
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool open = false;
};

class HeldCall {
public:
    HeldCall(AgcDriver::FrameRecorder& recorder, const Packet& packet) : thread([this, &recorder, &packet] {
        try {
            recorder.Submit(packet, 0, [&] {
                entered.Open();
                check(release.Wait(), "the test did not release a call held in its acceptance");
                check(sceAgcDriverSubmitDcb(const_cast<Packet*>(&packet)) == 0, "a held call's submission was refused");
            });
        } catch (...) {
            failure = std::current_exception();
        }
    }) {}
    HeldCall(const HeldCall&) = delete;
    HeldCall& operator=(const HeldCall&) = delete;
    ~HeldCall() {
        release.Open();
        if (thread.joinable()) thread.join();
    }
    bool Entered() { return entered.Wait(); }
    void Finish() {
        release.Open();
        thread.join();
        if (failure) std::rethrow_exception(failure);
    }

private:
    Latch entered;
    Latch release;
    std::exception_ptr failure;
    std::thread thread;
};

void finishedWithin(const std::function<void()>& call, const char* what) {
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    std::thread([call, done] {
        try {
            call();
            done->set_value();
        } catch (...) {
            done->set_exception(std::current_exception());
        }
    }).detach();
    if (finished.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
        std::fprintf(stderr, "FAILED: %s did not return within 10 s\n", what);
        std::fflush(stderr);
        std::_Exit(1);
    }
    finished.get();
}

class RefusedSnapshotWrites {
public:
    static constexpr std::uint32_t WritableBytes = 64;

    explicit RefusedSnapshotWrites(const std::filesystem::path& directory) {
        std::filesystem::create_directories(directory);
#ifdef _WIN32
        file = CreateFileW((directory / FrameCaptureWriter::MemoryName).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        OVERLAPPED from{};
        from.Offset = WritableBytes;
        check(file != INVALID_HANDLE_VALUE && LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, MAXDWORD, 0, &from), "could not lock the memory file");
#else
        previousSignal = std::signal(SIGXFSZ, SIG_IGN);
        check(getrlimit(RLIMIT_FSIZE, &previous) == 0, "could not read the file size limit");
        rlimit limit = previous;
        limit.rlim_cur = WritableBytes;
        check(setrlimit(RLIMIT_FSIZE, &limit) == 0, "could not limit the file size");
#endif
    }
    RefusedSnapshotWrites(const RefusedSnapshotWrites&) = delete;
    RefusedSnapshotWrites& operator=(const RefusedSnapshotWrites&) = delete;
    ~RefusedSnapshotWrites() {
#ifdef _WIN32
        CloseHandle(file);
#else
        setrlimit(RLIMIT_FSIZE, &previous);
        std::signal(SIGXFSZ, previousSignal);
#endif
    }

private:
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
#else
    rlimit previous{};
    void (*previousSignal)(int) = SIG_DFL;
#endif
};

void testRecorderBeforeFirstSubmission(const std::string& mode) {
    auto* const recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "the frame recorder is not active");
    const std::filesystem::path directory(captureDirectory());
    std::filesystem::remove_all(directory);
    const auto trigger = triggerPath();
    if (!trigger.empty()) std::filesystem::remove(trigger);
    auto& driver = AgcDriver::DriverDetail::Driver::Get();
    auto* const block = allocate();
    auto* const label = reinterpret_cast<std::uint32_t*>(block + BlockBytes / 2);
    *label = 2;
    const auto address = reinterpret_cast<std::uintptr_t>(label);
    const std::array<std::uint32_t, 5> write{0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u};
    std::memcpy(block, write.data(), sizeof(write));
    const Packet packet{reinterpret_cast<std::uint32_t*>(block), static_cast<std::uint32_t>(write.size()), 0, {}};
    if (mode == "before_failure") {
        const auto callsDirectory = directory / FrameCaptureWriter::CallsName;
        std::filesystem::create_directories(callsDirectory);
        { std::ofstream(callsDirectory / "occupied").put('x'); }
        bool failed = false;
        bool accepted = false;
        try {
            recorder->Submit(packet, 0, [&] { accepted = true; });
        } catch (const std::runtime_error& failure) {
            failed = std::string_view(failure.what()).find("cannot create the capture files") != std::string_view::npos;
        }
        check(failed && !accepted, "a capture startup with an unwritable calls file was accepted");
        constexpr std::size_t PageBytes = 4096;
        const auto page = reinterpret_cast<std::uintptr_t>(block);
        AgcDriver::GuestMemory::SeedComparedPages(page, std::span<const std::byte>(block, PageBytes));
        block[PageBytes - 1] ^= std::byte{1};
        std::vector<std::pair<std::uint64_t, std::uint64_t>> changed;
        AgcDriver::GuestMemory::ChangedComparedPages(page, PageBytes, changed);
        check(changed.empty(), "failed capture startup left page comparison enabled");
        return;
    }
    if (mode == "before_write_failure") {
        constexpr std::size_t CommandPageBytes = 4096;
        std::uint32_t noise = 0x9e3779b9u;
        for (std::size_t at = CommandPageBytes; at < BlockBytes; ++at) {
            noise ^= noise << 13u;
            noise ^= noise >> 17u;
            noise ^= noise << 5u;
            block[at] = static_cast<std::byte>(noise);
        }
        bool failed = false;
        bool accepted = false;
        {
            const RefusedSnapshotWrites refused(directory);
            try {
                recorder->Submit(packet, 0, [&] { accepted = true; });
            } catch (const std::runtime_error& failure) {
                failed = std::string_view(failure.what()).find(FrameCaptureWriter::MemoryName) != std::string_view::npos;
            }
        }
        check(failed && !accepted, "a capture startup whose snapshot could not be written was accepted");
        check(!AgcDriver::FrameRecorder::NotingGpuStoresForTest(), "failed capture startup left GPU-store tracking enabled");
        return;
    }
    if (mode == "before_prior") {
        driver.Submit(&packet, 0);
        AgcDriverWaitIdle_nid_postfix();
    }
    const bool early = mode == "before_first";
    recorder->Submit(packet, 0, [&] {
        check(std::filesystem::exists(directory / FrameCaptureWriter::MemoryName) == early,
              early ? "capture did not start before accepting the first submission" : "capture started despite a delayed or previously accepted submission");
        driver.Submit(&packet, 0);
    });
    AgcDriverWaitIdle_nid_postfix();
    check(*label == 1, "the submission did not write its label");
    if (!trigger.empty()) { std::ofstream(trigger) << 1; }
    recorder->FrameBoundary();
    if (!early) recorder->FrameBoundary();
    const FrameCaptureReader reader(directory);
    const auto submits = std::ranges::count_if(reader.Calls(), [](const auto& call) { return call.kind == FrameCallKind::Submit; });
    check(submits == (early ? 1 : 0), "the capture did not retain exactly the submissions accepted while recording");
    const bool snapshotted = std::ranges::any_of(reader.Chunks(), [&](const auto& chunk) {
        if (chunk.kind != FrameMemoryKind::Snapshot || chunk.address > address || address + 4 > chunk.address + chunk.bytes) return false;
        const auto bytes = reader.Read(chunk);
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + (address - chunk.address), sizeof(value));
        return value == (early ? 2u : 1u);
    });
    check(snapshotted, "the initial snapshot was not taken on the requested side of the first submission");
    const auto begin = std::ranges::find_if(reader.Calls(), [](const auto& call) { return call.kind == FrameCallKind::FrameStart; });
    check(begin != reader.Calls().end(), "the capture has no frame start");
    check(early ? begin->accepted == 0 && begin->completed == 0 : begin->accepted != 0 && begin->accepted == begin->completed,
          "the capture started at an unexpected driver serial");
}

void testRecorderStartsAfterAdmittedCalls() {
    auto* const recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "the frame recorder is not active");
    const auto directory = clearCaptureAndTrigger();
    const auto trigger = triggerPath();
    const auto started = [&] { return std::filesystem::exists(directory / FrameCaptureWriter::MemoryName); };
    std::atomic<bool> holding{false};
    std::atomic<std::uint64_t> waits{0};
    std::atomic<std::uint64_t> waitsWhileHeld{0};
    AgcDriver::FrameRecorder::SetStartIdleWaitForTest([&] {
        waits.fetch_add(1);
        if (holding.load()) waitsWhileHeld.fetch_add(1);
        return AgcDriver::DriverDetail::Driver::Get().WaitIdleUnlessTitleWaitsFor(std::chrono::seconds(10));
    });
    struct Restore {
        ~Restore() { AgcDriver::FrameRecorder::SetStartIdleWaitForTest({}); }
    } restore;
    auto* const block = allocate();
    const std::array<std::uint32_t, 2> nop{0xc0001000u, 0};
    std::memcpy(block, nop.data(), sizeof(nop));
    const Packet idle{reinterpret_cast<std::uint32_t*>(block), static_cast<std::uint32_t>(nop.size()), 0, {}};

    bool inner = false;
    finishedWithin([&] { recorder->Submit(idle, 0, [&] { recorder->Submit(idle, 0, [&] { inner = true; }); }); }, "a call accepted from inside another call's acceptance");
    check(inner, "the call accepted from inside another call's acceptance did not run");

    bool thrown = false;
    try {
        recorder->Submit(idle, 0, [] { throw std::runtime_error("refused by the test"); });
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    check(thrown, "a call whose acceptance threw did not pass the exception on");

    auto* const label = reinterpret_cast<std::uint32_t*>(block + BlockBytes / 2);
    const auto address = reinterpret_cast<std::uintptr_t>(label);
    const std::array<std::uint32_t, 5> write{0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u};
    std::memcpy(block + 1024, write.data(), sizeof(write));
    const Packet labelled{reinterpret_cast<std::uint32_t*>(block + 1024), static_cast<std::uint32_t>(write.size()), 0, {}};
    std::optional<HeldCall> first(std::in_place, *recorder, labelled);
    std::optional<HeldCall> second(std::in_place, *recorder, labelled);
    check(first->Entered() && second->Entered(), "the held calls did not reach their acceptance");
    holding.store(true);
    { std::ofstream(trigger) << 1; }
    finishedWithin([&] { recorder->FrameBoundary(); }, "a frame boundary while two calls were being accepted");
    const bool deferredBoth = !started();
    first->Finish();
    first.reset();
    finishedWithin([&] { recorder->FrameBoundary(); }, "a frame boundary while the second of two calls was being accepted");
    const bool deferredSecond = !started();
    holding.store(false);
    second->Finish();
    second.reset();
    check(deferredBoth, "the frame recorder started while two calls it does not record were still being accepted");
    check(deferredSecond, "the frame recorder started once the first of two overlapping calls was accepted, while the second was still being accepted");
    check(waitsWhileHeld.load() == 0, "the frame recorder waited for the driver to go idle while a call it does not record was still being accepted");
    finishedWithin([&] { recorder->FrameBoundary(); }, "a frame boundary after the held calls");
    check(started(), "the frame recorder did not start once no call was being accepted, so a call whose acceptance threw or re-entered is still counted");
    check(waits.load() == 1, "the frame recorder did not wait for the driver to go idle exactly once, at the start");
    finishedWithin([&] { recorder->FrameBoundary(); }, "the frame boundary that ends the capture");
    AgcDriverWaitIdle_nid_postfix();
    const FrameCaptureReader reader(directory);
    const bool snapshotted = std::ranges::any_of(reader.Chunks(), [&](const auto& chunk) {
        if (chunk.kind != FrameMemoryKind::Snapshot || chunk.address > address || address + 4 > chunk.address + chunk.bytes) return false;
        const auto bytes = reader.Read(chunk);
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + (address - chunk.address), sizeof(value));
        return value == 1;
    });
    check(snapshotted, "the snapshot does not hold the label written by the GPU work of a call accepted before the start");
}

}

template<class Function>
std::string capturedStandardError(Function function) {
    std::fflush(stderr);
    std::FILE* const captured = TemporaryFile::Open();
    check(captured != nullptr, "could not open a temporary file for standard error");
#ifdef _WIN32
    const int saved = ::_dup(::_fileno(stderr));
    check(saved >= 0 && ::_dup2(::_fileno(captured), ::_fileno(stderr)) == 0, "could not redirect standard error");
#else
    const int saved = ::dup(::fileno(stderr));
    check(saved >= 0 && ::dup2(::fileno(captured), ::fileno(stderr)) == ::fileno(stderr), "could not redirect standard error");
#endif
    std::exception_ptr failure;
    try {
        function();
    } catch (...) {
        failure = std::current_exception();
    }
    std::fflush(stderr);
#ifdef _WIN32
    const bool restored = ::_dup2(saved, ::_fileno(stderr)) == 0 && ::_close(saved) == 0;
#else
    const bool restored = ::dup2(saved, ::fileno(stderr)) == ::fileno(stderr) && ::close(saved) == 0;
#endif
    std::rewind(captured);
    std::string text;
    char buffer[4096];
    while (const auto read = std::fread(buffer, 1, sizeof(buffer), captured)) text.append(buffer, read);
    std::fclose(captured);
    check(restored, "could not restore standard error");
    if (failure) std::rethrow_exception(failure);
    return text;
}

std::size_t occurrences(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    for (auto at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++count;
    return count;
}

void testWaitingRecorderReportsProgress() {
    auto* const recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "the frame recorder is not active");
    const auto trigger = triggerPath();
    const bool triggerFile = !trigger.empty();
    const char* scheduled = std::getenv("APS5_FRAME_CAPTURE_AT_FLIP");
    check(triggerFile != (scheduled != nullptr && *scheduled != '\0'), "the waiting log test needs exactly one of APS5_FRAME_CAPTURE_TRIGGER and APS5_FRAME_CAPTURE_AT_FLIP");
    const std::filesystem::path directory(captureDirectory());
    std::filesystem::remove_all(directory);
    if (triggerFile) std::ofstream(trigger) << 1;
    std::uint64_t waits = 0;
    AgcDriver::FrameRecorder::SetStartIdleWaitForTest([&] {
        ++waits;
        return false;
    });
    struct Restore {
        ~Restore() { AgcDriver::FrameRecorder::SetStartIdleWaitForTest({}); }
    } restore;
    const auto log = capturedStandardError([&] { recorder->RewindTailFlips(650); });
    if (triggerFile) std::filesystem::remove(trigger);
    check(waits == 600, "the recorder did not try to start once per frame boundary until it gave up: " + std::to_string(waits) + " tries");
    check(occurrences(log, "[frame-capture] waiting to start the capture:") == 12, "the waiting recorder did not report at the first and every 50th boundary:\n" + log);
    for (const auto attempt : {1u, 50u, 100u, 550u}) {
        check(log.find("at " + std::to_string(attempt) + " of up to 600 frame boundaries") != std::string::npos, "no waiting report at boundary " + std::to_string(attempt) + ":\n" + log);
    }
    check(log.find("at 2 of up to 600") == std::string::npos && log.find("at 600 of up to 600") == std::string::npos, "the waiting recorder reported between its intervals or at its last try:\n" + log);
    check(occurrences(log, "[frame-capture] giving up:") == 1, "the waiting recorder did not give up once after 600 boundaries:\n" + log);
    check(log.find("giving up") > log.rfind("[frame-capture] waiting to start the capture:"), "the waiting recorder reported after it gave up:\n" + log);
    check(log.find("trigger") == std::string::npos, "the waiting recorder mentioned a trigger:\n" + log);
    check(log.find("[frame-capture] started") == std::string::npos && !std::filesystem::exists(directory / FrameCaptureWriter::MemoryName), "the capture started although the driver never went idle");
}

void testOutOfOrderCompletionsCountAsProgress() {
    using AgcDriver::DriverDetail::DriverTestAccess;
    AgcDriverWaitIdle_nid_postfix();
    auto& driver = AgcDriver::DriverDetail::Driver::Get();
    const auto before = driver.WorkProgress();
    const auto first = DriverTestAccess::Accept(2);
    DriverTestAccess::Complete(first + 2);
    const auto ahead = driver.WorkProgress();
    const auto serialsAhead = driver.SerialProgress();
    DriverTestAccess::Complete(first + 1);
    const auto caughtUp = driver.WorkProgress();
    const auto serialsCaughtUp = driver.SerialProgress();
    check(ahead.first == before.first + 1, "a submission that completed out of order did not count as progress");
    check(serialsAhead.second == first, "a submission that completed out of order moved the in-order serial");
    check(caughtUp.first == before.first + 2 && serialsCaughtUp.second == first + 2, "the progress count changed wrongly when the earlier submission completed");
}

void testStallStopsOnlyWithoutProgress() {
    auto* const recorder = AgcDriver::FrameRecorder::Active();
    check(recorder != nullptr, "the frame recorder is not active");
    const char* configured = std::getenv("APS5_FRAME_CAPTURE_STALL_MS");
    check(configured != nullptr && std::string(configured) == "250", "the stall test needs APS5_FRAME_CAPTURE_STALL_MS=250");
    check(recorder->Stall() == std::chrono::milliseconds(250), "the recorder did not take its stall limit from APS5_FRAME_CAPTURE_STALL_MS");
    constexpr std::chrono::milliseconds Stall(250);
    using Progress = std::pair<std::uint64_t, std::uint64_t>;
    std::vector<std::chrono::milliseconds> waits;
    std::uint64_t completed = 0;
    const bool serials = AgcDriver::FrameRecorder::WaitWhileProgressing([&](std::chrono::milliseconds timeout) {
        waits.push_back(timeout);
        return waits.size() == 4;
    }, [&] { return Progress{completed++, 0}; }, Stall);
    check(serials && waits.size() == 4, "the wait gave up while submissions kept completing: " + std::to_string(waits.size()) + " waits");
    check(std::ranges::all_of(waits, [&](auto timeout) { return timeout == Stall; }), "a wait was not given the whole stall limit");
    waits.clear();
    std::uint64_t packets = 0;
    const bool packetsOnly = AgcDriver::FrameRecorder::WaitWhileProgressing([&](std::chrono::milliseconds timeout) {
        waits.push_back(timeout);
        return waits.size() == 3;
    }, [&] { return Progress{7, packets++}; }, Stall);
    check(packetsOnly && waits.size() == 3, "the wait gave up while packets of one submission kept finishing: " + std::to_string(waits.size()) + " waits");
    waits.clear();
    std::uint64_t moved = 0;
    const bool stalled = AgcDriver::FrameRecorder::WaitWhileProgressing([&](std::chrono::milliseconds timeout) {
        waits.push_back(timeout);
        return false;
    }, [&] { return Progress{std::min<std::uint64_t>(moved++, 2), 0}; }, Stall);
    check(!stalled && waits.size() == 3, "the wait did not give up after one stall limit without progress: " + std::to_string(waits.size()) + " waits");
    waits.clear();
    const bool hung = AgcDriver::FrameRecorder::WaitWhileProgressing([&](std::chrono::milliseconds timeout) {
        waits.push_back(timeout);
        return false;
    }, [] { return Progress{5, 9}; }, Stall);
    check(!hung && waits.size() == 1, "a hung wait was retried although nothing progressed");
    AgcDriverWaitIdle_nid_postfix();
    auto& driver = AgcDriver::DriverDetail::Driver::Get();
    const auto began = std::chrono::steady_clock::now();
    const bool idle = AgcDriver::FrameRecorder::WaitWhileProgressing([&](std::chrono::milliseconds timeout) { return driver.WaitIdleFor(timeout); }, [&] { return driver.WorkProgress(); }, Stall);
    check(idle && std::chrono::steady_clock::now() - began < Stall, "the idle driver did not end the wait at once");
    testOutOfOrderCompletionsCountAsProgress();
}

void testCaptureAloneHoldsNoPipelineBuild() {
    check(std::getenv("APS5_PAUSE_CLOCK_FOR_PIPELINES") == nullptr, "the clock test needs APS5_PAUSE_CLOCK_FOR_PIPELINES unset");
    check(KernelGuestClockPauseEnabled_nid_no_patch(), "a frame capture did not enable the guest clock pause");
    check(!AgcDriver::PipelineBuildClockPause::Enabled(), "a frame capture turned on the pipeline build clock holds");
    const auto generation = KernelGuestClockPauseGeneration_nid_no_patch();
    { const AgcDriver::PipelineBuildClockPause pause(true); }
    check(KernelGuestClockPauseGeneration_nid_no_patch() == generation, "a pipeline build held the guest clock because a frame capture is configured");
}

int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::string(argv[1]) == "stall") {
            testStallStopsOnlyWithoutProgress();
            std::puts("frame capture stall tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]).starts_with("before_")) {
            testRecorderBeforeFirstSubmission(argv[1]);
            std::puts("frame capture first submission tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "waiting_log") {
            testWaitingRecorderReportsProgress();
            std::puts("frame capture waiting log tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "clock") {
            testCaptureAloneHoldsNoPipelineBuild();
            testClockHeldWhileStoring();
            std::puts("frame capture clock tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "clock_waits") {
            testClockHeldWhileRecorderWaits();
            std::puts("frame capture clock wait tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "rewind") {
            testRewindTailFramesCount();
            std::puts("frame capture rewind tail tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "startup") {
            testRecorderStartsAfterAdmittedCalls();
            std::puts("frame capture startup tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "waiting") {
            testWaitingRecorderAdmitsBesideBlockedFlip();
            std::puts("frame capture waiting recorder tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "rewind_held") {
            testRewindReleasedAfterCall();
            std::puts("frame capture busy boundary tests passed");
            return 0;
        }
        testEopFramesCountOnce();
        testFlipsCountPerThread();
        testSettledHoldsAdmissions();
        testCompletedWorkStartsAtOnce();
        testParkedResumesRefuseUnsavedState();
        testQueuedCommandsReadAgain();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAILED: %s\n", error.what());
        return 1;
    }
    std::puts("frame capture EOP tests passed");
    return 0;
}
