#include "Optimization/ResourceProgram.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "RuntimeAbi.hpp"
#include "SceShaders.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string_view>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::PipelineCache& NativePipelineCache(const VulkanDevice& device) {
        return device.nativePipelineCache();
    }
};

}

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void InstallDevice(Driver& driver, const std::shared_ptr<VulkanDevice>& device) {
        driver.device = device;
    }

    static bool StillInstalled(const Driver& driver, const std::shared_ptr<VulkanDevice>& device) {
        return driver.device.Load() == device && driver.replacedDevices.empty();
    }
};

}

namespace {

using AgcDriver::Graphics::Require;

alignas(256) constexpr std::array<std::uint32_t, 7> Code{0xd7460000u, 0x04010c04u, 0x7e0202ffu, 0x12345678u, 0xe0702000u, 0x80000100u, 0xbf810000u};
constexpr std::uint32_t StoredFormat = 0x00014204u;
constexpr std::uint32_t Untouched = 0xcafebabeu;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint32_t StoredAgain = 0x87654321u;
alignas(256) constexpr std::array<std::uint32_t, 7> PendingCode{0xd7460000u, 0x04010c04u, 0x7e0202ffu, StoredAgain, 0xe0702000u, 0x80000100u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 64> Output{};

void DispatchAt(std::uintptr_t program) {
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::array<std::uint32_t, 4> data{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(Output.size()), StoredFormat};
    std::vector<std::uint32_t> words{
        0xc0037600u, 0x207, 64, 1, 1,
        0xc0027600u, 0x20c, static_cast<std::uint32_t>(program >> 8u), static_cast<std::uint32_t>(program >> 40u),
        0xc0017600u, 0x213, (4u << 1u) | (1u << 7u),
        0xc0047600u, 0x240, data[0], data[1], data[2], data[3],
        0xc0031500u, 1, 1, 1, 0x41u,
    };
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(address, sizeof(Output));
}

void Dispatch() {
    DispatchAt(reinterpret_cast<std::uintptr_t>(Code.data()));
}

bool Done(std::uint32_t expected = Stored) {
    for (const auto word : Output) {
        if (word != expected) return false;
    }
    return true;
}

unsigned PrebuildThreads() {
    const char* text = std::getenv("APS5_PREBUILD_THREADS");
    return text != nullptr ? std::max(1u, static_cast<unsigned>(std::strtoul(text, nullptr, 10))) : std::max(2u, std::thread::hardware_concurrency() / 2u);
}

struct PrebuildGate {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned blocked = 0;
    bool open = false;
};

class HeldPrebuildPool {
public:
    HeldPrebuildPool() : gate(std::make_shared<PrebuildGate>()), expected(PrebuildThreads()) {
        for (unsigned index = 0; index < expected; ++index) {
            AgcDriver::DriverDetail::SubmitLibraryPrebuild([gate = gate] {
                std::unique_lock lock(gate->mutex);
                ++gate->blocked;
                gate->changed.notify_all();
                gate->changed.wait(lock, [&] { return gate->open; });
            });
        }
    }

    ~HeldPrebuildPool() {
        {
            std::lock_guard lock(gate->mutex);
            gate->open = true;
        }
        gate->changed.notify_all();
        if (releaser.joinable()) releaser.join();
        AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    }

    HeldPrebuildPool(const HeldPrebuildPool&) = delete;
    HeldPrebuildPool& operator=(const HeldPrebuildPool&) = delete;

    void ReleaseAfter(std::chrono::milliseconds delay) {
        releaser = std::thread([gate = gate, delay] {
            std::unique_lock lock(gate->mutex);
            gate->changed.wait_for(lock, delay, [&] { return gate->open; });
            gate->open = true;
            gate->changed.notify_all();
        });
    }

    void WaitBlocked() {
        std::unique_lock lock(gate->mutex);
        Require(gate->changed.wait_for(lock, std::chrono::seconds(10), [&] { return gate->blocked == expected; }), "only " + std::to_string(gate->blocked) + " of " + std::to_string(expected) + " prebuild threads held the dispatch's background shader preparation");
    }

private:
    std::shared_ptr<PrebuildGate> gate;
    std::thread releaser;
    unsigned expected;
};

void CheckPendingDispatchPreparationWaits() {
    const bool pipelineSkips = AgcDriver::DriverDetail::AsyncComputePipelineWords() == 0 && AgcDriver::DriverDetail::AsyncComputeWait().count() == 0;
    if (!AgcDriver::DriverDetail::AsyncDrawCompile() || std::getenv("APS5_ASYNC_DISPATCH_WAIT_MS") != nullptr || pipelineSkips) return;
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    HeldPrebuildPool held;
    held.ReleaseAfter(std::chrono::milliseconds(3000));
    held.WaitBlocked();
    Output.fill(Untouched);
    DispatchAt(reinterpret_cast<std::uintptr_t>(PendingCode.data()));
    Require(Done(StoredAgain), "a compute dispatch whose shader was still being prepared in the background was dropped instead of waiting for it");
}

}

std::string Ms(std::chrono::steady_clock::duration duration) {
    return std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(duration).count() / 1000.0) + " ms";
}

void CheckSlidingWaitBudget() {
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    using Budget = AgcDriver::DriverDetail::SlidingWaitBudget;
    const auto start = Clock::time_point{} + 100s;
    {
        Budget budget(2000ms, 10s, 4000ms);
        const auto first = budget.Take(start);
        Require(first.allowed == 2000ms, "an unused compute pipeline wait budget did not allow a full wait (" + Ms(first.allowed) + ")");
        budget.Finish(first, start + 2s);
        const auto second = budget.Take(start + 2s);
        Require(second.allowed == 2000ms, "a compute pipeline wait budget with 2 of 4 s spent did not allow a full wait (" + Ms(second.allowed) + ")");
        budget.Finish(second, start + 4s);
        Require(budget.Take(start + 4s).allowed == Clock::duration{}, "a compute pipeline wait budget allowed more than its total in 10 s");
        const auto overlap = budget.Take(start + 11s);
        Require(overlap.allowed == 1000ms, "a compute pipeline wait budget did not count the waits that overlap the last 10 s (" + Ms(overlap.allowed) + " allowed)");
        budget.Finish(overlap, start + 11s);
        const auto later = budget.Take(start + 14s);
        Require(later.allowed == 2000ms, "a compute pipeline wait budget kept waits older than 10 s or counted an empty wait (" + Ms(later.allowed) + ")");
    }
    {
        Budget budget(500ms, 10s, 1000ms);
        const auto first = budget.Take(start);
        budget.Finish(first, start + 500ms);
        const auto second = budget.Take(start + 500ms);
        const auto third = budget.Take(start + 999ms);
        Require(second.allowed == 500ms, "a compute pipeline wait budget with 500 of 1000 ms spent did not allow the rest (" + Ms(second.allowed) + ")");
        Require(third.allowed == Clock::duration{}, "two compute pipeline waits outstanding at once were both given the same remaining budget (" + Ms(third.allowed) + " for the second)");
        budget.Finish(second, start + 600ms);
        const auto fourth = budget.Take(start + 600ms);
        Require(fourth.allowed == 400ms, "a wait that ended early did not return the rest of its reservation to the compute pipeline wait budget (" + Ms(fourth.allowed) + ")");
        budget.Finish(third, start + 999ms);
        budget.Finish(fourth, start + 600ms);
    }
    {
        Budget budget(600ms, 10s, 1000ms);
        const auto longer = budget.Take(start);
        const auto shorter = budget.Take(start + 1ms);
        Require(longer.allowed == 600ms && shorter.allowed == 400ms, "two outstanding compute pipeline waits did not split the budget (" + Ms(longer.allowed) + ", " + Ms(shorter.allowed) + ")");
        budget.Finish(longer, start + 600ms);
        budget.Finish(shorter, start + 2ms);
        const auto after = budget.Take(start + 10s + 50ms);
        Require(after.allowed == 450ms, "a compute pipeline wait that finished first but ended out of the window was not dropped from the budget (" + Ms(after.allowed) + " allowed, 450 ms expected)");
    }
}

int CheckCheckpointAfterQueuedBuilds() {
    using namespace std::chrono_literals;
    using Ahead = AgcDriver::VulkanDevice::PipelineAhead;
    const auto root = std::filesystem::temp_directory_path() / ("aps5-checkpoint-queue-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "test cache directory already exists");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{root};
#ifdef _WIN32
    Require(_putenv_s("ANYPS5_NO_SHADER_CACHE", "0") == 0, "could not enable the isolated pipeline cache");
    Require(_wputenv_s(L"ANYPS5_SHADER_CACHE_DIR", root.c_str()) == 0, "could not set the isolated cache directory");
#else
    Require(setenv("ANYPS5_NO_SHADER_CACHE", "0", 1) == 0, "could not enable the isolated pipeline cache");
    Require(setenv("ANYPS5_SHADER_CACHE_DIR", root.c_str(), 1) == 0, "could not set the isolated cache directory");
#endif
    auto& driver = AgcDriver::DriverDetail::Driver::Get();
    struct Shutdown {
        AgcDriver::DriverDetail::Driver& driver;
        ~Shutdown() { try { driver.Shutdown(); } catch (...) {} }
    } shutdown{driver};
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    AgcDriver::DriverDetail::DriverTestAccess::InstallDevice(driver, device);
    auto& cache = AgcDriver::VulkanDeviceTestAccess::NativePipelineCache(*device);
    ShaderRecompiler::RecompileResult abandoned;
    abandoned.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 16u, 0u};
    ShaderRecompiler::RecompileResult failing;
    failing.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 17u, 0u};
    failing.runtimeAbiVersion = ShaderRecompiler::RuntimeAbi::Version + 1u;

    Require(device->ComputePipelineAhead(abandoned) == Ahead::Start, "first compute pipeline was not queued");
    Require(device->ComputePipelineAhead(failing) == Ahead::Start, "second compute pipeline was not queued");
    const auto use = cache.Synchronization().LockForPipelineUse();
    cache.NoteComputeCreate(2s);
    std::async(std::launch::async, [&] {
        cache.SaveUnlessBusy();
        cache.SaveUnlessBusy();
    }).get();
    Require(!cache.BackgroundCheckpointActive(), "checkpoint interrupted queued foreground work");
    device->AbandonComputePipelineAhead(abandoned);
    Require(device->ComputePipelineAhead(abandoned) == Ahead::Unavailable, "abandonment left its key queued");
    Require(!cache.BackgroundCheckpointActive(), "abandonment cleared demand for the remaining key");
    bool threw = false;
    try {
        device->PrebuildComputePipeline(failing);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, "incompatible runtime ABI did not fail the prebuild");
    Require(device->ComputePipelineAhead(failing) == Ahead::Unavailable, "failed prebuild left its key queued");
    Require(cache.BackgroundCheckpointActive(), "checkpoint did not resume after both foreground keys settled");
    bool rejectedWindow = false;
    try {
        driver.AttachWindow(AgcDriver::PresentationWindow{});
    } catch (const std::exception& error) {
        rejectedWindow = std::string_view(error.what()).find("invalid window descriptor") != std::string_view::npos;
    }
    Require(rejectedWindow, "invalid window did not reach replacement construction");
    Require(AgcDriver::DriverDetail::DriverTestAccess::StillInstalled(driver, device), "failed attachment retired the original device");
    Require(cache.BackgroundCheckpointActive(), "failed attachment did not restore checkpoint admission");
    ShaderRecompiler::RecompileResult speculative;
    speculative.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 18u, 0u};
    Require(device->ComputePipelineAhead(speculative, true) == Ahead::Start, "speculative compute pipeline was not queued");
    Require(cache.BackgroundCheckpointActive(), "a speculative prebuild ended the checkpoint");
    Require(device->ComputePipelineAhead(speculative) == Ahead::Building, "a dispatch did not find the speculative prebuild queued");
    Require(!cache.BackgroundCheckpointActive(), "a dispatch that needs a speculative prebuild did not end the checkpoint");
    device->AbandonComputePipelineAhead(speculative);
    const auto resumeBy = std::chrono::steady_clock::now() + 5s;
    while (!cache.BackgroundCheckpointActive() && std::chrono::steady_clock::now() < resumeBy) std::this_thread::sleep_for(10ms);
    Require(cache.BackgroundCheckpointActive(), "the checkpoint did not resume after the speculative prebuild was abandoned");
    std::promise<void> startingWait;
    auto waiter = std::async(std::launch::async, [&] {
        startingWait.set_value();
        cache.WaitForBackgroundCheckpoint();
    });
    startingWait.get_future().wait();
    const auto waiting = waiter.wait_for(50ms);
    device->DisablePipelineCacheCheckpoints();
    Require(waiting == std::future_status::timeout, "speculative work bypassed the active checkpoint");
    Require(waiter.wait_for(2s) == std::future_status::ready, "recovery did not wake checkpoint admission");
    waiter.get();
    Require(!cache.BackgroundCheckpointActive(), "recovery left checkpoint admission closed");
    device->ResumeAfterFailedReplacement();
    std::async(std::launch::async, [&] { cache.SaveUnlessBusy(); }).get();
    Require(!cache.BackgroundCheckpointActive(), "rollback or a save retry reopened checkpoints on a retiring device");
    return 0;
}

void CheckFailedBuildAhead() {
    using Ahead = AgcDriver::VulkanDevice::PipelineAhead;
    auto device = OpenVulkanTestDevice();
    if (!device) return;
    ShaderRecompiler::RecompileResult failing;
    failing.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 16u, 0u};
    failing.runtimeAbiVersion = ShaderRecompiler::RuntimeAbi::Version + 1u;
    const auto first = device->ComputePipelineAhead(failing);
    if (first == Ahead::Unavailable) return;
    Require(first == Ahead::Start, "a compute pipeline that is not built yet was not handed out for a build ahead");
    Require(device->ComputePipelineAhead(failing) == Ahead::Building, "a compute pipeline queued for a build ahead was not reported as building");
    Require(!device->AwaitComputePipelineAhead(failing, std::chrono::steady_clock::now() + std::chrono::milliseconds(20)), "a dispatch waiting for a compute pipeline still queued for a build ahead went ahead before the build");
    bool threw = false;
    try {
        device->PrebuildComputePipeline(failing);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, "a build ahead with an incompatible runtime ABI did not fail");
    Require(device->ComputePipelineAhead(failing) == Ahead::Unavailable, "a build ahead that failed left its compute pipeline queued, so every dispatch of it would be skipped");
    Require(device->AwaitComputePipelineAhead(failing, std::chrono::steady_clock::now()), "a dispatch waiting for a build ahead that failed was skipped instead of building the pipeline itself");
    ShaderRecompiler::RecompileResult abandoned;
    abandoned.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 17u, 0u};
    Require(device->ComputePipelineAhead(abandoned) == Ahead::Start, "a second compute pipeline was not handed out for a build ahead");
    device->AbandonComputePipelineAhead(abandoned);
    Require(device->ComputePipelineAhead(abandoned) == Ahead::Unavailable, "an abandoned build ahead left its compute pipeline queued");
}

void CheckNonBlockingInvocationPreparation() {
    auto device = OpenVulkanTestDevice();
    if (!device) return;
    const auto program = reinterpret_cast<std::uintptr_t>(Code.data());
    AgcDriver::DriverDetail::ShaderSnapshot pendingSnapshot{program, 0, 0, {Code.begin(), Code.end()}, {}};
    ShaderRecompiler::ShaderComputeStageInfo computeInfo{};
    computeInfo.numThreads = {1, 1, 1};
    computeInfo.partialThreads = {1, 1, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, program, pendingSnapshot.code, 0, {}},
        {64, 0, {}, computeInfo, std::nullopt, std::nullopt, {}, std::nullopt},
        device->ComputeTarget(64),
        {0, 0, 0, 128}
    };
    {
        std::lock_guard lock(pendingSnapshot.prepared->mutex);
        pendingSnapshot.prepared->pending = true;
    }
    bool pendingThrewEarly = false;
    try {
        static_cast<void>(AgcDriver::DriverDetail::InvocationFor(pendingSnapshot, 0, request, true));
    } catch (const AgcDriver::DriverDetail::DrawCompilePending&) {
        std::lock_guard lock(pendingSnapshot.prepared->mutex);
        pendingThrewEarly = pendingSnapshot.prepared->pending;
    }
    {
        std::lock_guard lock(pendingSnapshot.prepared->mutex);
        pendingSnapshot.prepared->pending = false;
        pendingSnapshot.prepared->settled.notify_all();
    }
    Require(pendingThrewEarly, "InvocationFor with deferPreparation blocked on pending registration preparation");

    AgcDriver::DriverDetail::ShaderSnapshot inFlightAbiSnapshot{program, 0, 0, {Code.begin(), Code.end()}, {}};
    request.shader.code = inFlightAbiSnapshot.code;
    {
        std::lock_guard lock(inFlightAbiSnapshot.prepared->mutex);
        inFlightAbiSnapshot.prepared->deferredPreparing = true;
    }
    bool abiThrewEarly = false;
    try {
        static_cast<void>(AgcDriver::DriverDetail::InvocationFor(inFlightAbiSnapshot, 0, request, true));
    } catch (const AgcDriver::DriverDetail::DrawCompilePending&) {
        std::lock_guard lock(inFlightAbiSnapshot.prepared->mutex);
        abiThrewEarly = inFlightAbiSnapshot.prepared->deferredPreparing;
    }
    {
        std::lock_guard lock(inFlightAbiSnapshot.prepared->mutex);
        inFlightAbiSnapshot.prepared->deferredPreparing = false;
        inFlightAbiSnapshot.prepared->settled.notify_all();
    }
    Require(abiThrewEarly, "InvocationFor with deferPreparation blocked on in-flight deferred ABI preparation");

    using ShaderSpecialsType = std::remove_pointer_t<decltype(Shader{}.specials)>;
    std::vector<std::byte> headerBytes(sizeof(Shader) + sizeof(ShaderSpecialsType));
    auto* specialsPtr = reinterpret_cast<ShaderSpecialsType*>(headerBytes.data() + sizeof(Shader));
    ShaderSpecialsType specials{};
    std::memcpy(specialsPtr, &specials, sizeof(specials));
    Shader header{};
    header.specials = specialsPtr;
    std::memcpy(headerBytes.data(), &header, sizeof(header));
    AgcDriver::DriverDetail::ShaderSnapshot deferredAbiSnapshot{
        program,
        reinterpret_cast<std::uintptr_t>(headerBytes.data()),
        0,
        {Code.begin(), Code.end()},
        headerBytes
    };
    auto regState = std::make_shared<AgcDriver::DriverDetail::RegisteredShaderState>();
    regState->shader.emplace(0x207u, 1u);
    regState->shader.emplace(0x208u, 1u);
    regState->shader.emplace(0x209u, 1u);
    regState->shader.emplace(0x20cu, static_cast<std::uint32_t>(program >> 8u));
    regState->shader.emplace(0x20du, static_cast<std::uint32_t>(program >> 40u));
    regState->shader.emplace(0x213u, 0u);
    deferredAbiSnapshot.registeredState = regState;
    std::shared_ptr<AgcDriver::VulkanDevice> sharedDevice = OpenVulkanTestDevice();
    Require(sharedDevice != nullptr, "failed to open Vulkan device for deferred ABI test");
    {
        std::lock_guard lock(deferredAbiSnapshot.prepared->mutex);
        deferredAbiSnapshot.prepared->deferredAbis.push_back({{}, {}, {}, sharedDevice});
    }
    auto deferredRequest = request;
    deferredRequest.shader.code = deferredAbiSnapshot.code;
    deferredRequest.context.compute->threadIdComponentCount = 1u;
    bool deferredSucceeded = false;
    try {
        static_cast<void>(AgcDriver::DriverDetail::InvocationFor(deferredAbiSnapshot, 0, deferredRequest, true));
        deferredSucceeded = true;
    } catch (const AgcDriver::DriverDetail::DrawCompilePending&) {
    }
    {
        std::unique_lock lock(deferredAbiSnapshot.prepared->mutex);
        deferredAbiSnapshot.prepared->settled.wait(lock, [&] { return !deferredAbiSnapshot.prepared->deferredPreparing; });
        const bool landed = std::ranges::any_of(deferredAbiSnapshot.prepared->entries, [](const auto& entry) { return entry.fromDeferredAbi; });
        Require(landed, "background deferred ABI preparation did not land an entry");
    }
    if (!deferredSucceeded) {
        static_cast<void>(AgcDriver::DriverDetail::InvocationFor(deferredAbiSnapshot, 0, deferredRequest, true));
    }

    for (int round = 0; round < 8; ++round) {
        AgcDriver::DriverDetail::ShaderSnapshot concurrentSnapshot{program, 0, 0, {Code.begin(), Code.end()}, {}};
        ShaderRecompiler::RecompileRequest concurrentRequest = request;
        concurrentRequest.shader.code = concurrentSnapshot.code;
        ShaderRecompiler::RecompileRequest otherLayoutRequest = concurrentRequest;
        otherLayoutRequest.layout.pushConstantSizeBytes = 0u;
        std::atomic<bool> go{false};
        bool syncOk = false;
        bool waiterOk = false;
        {
            std::jthread syncThread([&] {
                while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
                static_cast<void>(AgcDriver::DriverDetail::InvocationFor(concurrentSnapshot, 0, concurrentRequest, false));
                syncOk = true;
            });
            std::jthread syncWaiter([&] {
                while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
                static_cast<void>(AgcDriver::DriverDetail::InvocationFor(concurrentSnapshot, 0, otherLayoutRequest, false));
                waiterOk = true;
            });
            go.store(true, std::memory_order_release);
            bool asyncOk = false;
            for (int attempt = 0; attempt < 2000; ++attempt) {
                try {
                    static_cast<void>(AgcDriver::DriverDetail::InvocationFor(concurrentSnapshot, 0, concurrentRequest, true));
                    asyncOk = true;
                    break;
                } catch (const AgcDriver::DriverDetail::DrawCompilePending&) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
            Require(asyncOk, "concurrent InvocationFor with deferPreparation never succeeded");
        }
        Require(syncOk && waiterOk, "concurrent synchronous InvocationFor with differing layout failed");
    }
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--checkpoint-queue") return CheckCheckpointAfterQueuedBuilds();
        CheckSlidingWaitBudget();
        CheckFailedBuildAhead();
        CheckNonBlockingInvocationPreparation();
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Output.fill(Untouched);
        const bool async = AgcDriver::DriverDetail::AsyncDrawCompile();
        const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
        std::size_t attempts = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        do {
            Dispatch();
            ++attempts;
            if (Done()) break;
            for (const auto word : Output) Require(word == Untouched || word == Stored, "a skipped dispatch stored a partial result");
            Require(async, "a dispatch without APS5_ASYNC_DRAW_COMPILE was skipped");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < deadline);
        Require(Done(), "the dispatch never stored after its shader was prepared and specialized in the background");
        Require(async || attempts == 1, "a dispatch without APS5_ASYNC_DRAW_COMPILE needed more than one attempt");
        const bool ahead = async && AgcDriver::DriverDetail::AsyncComputePipelineWords() == 0;
        const char* dispatchWait = std::getenv("APS5_ASYNC_DISPATCH_WAIT_MS");
        const bool waits = async && (dispatchWait == nullptr || std::strtoll(dispatchWait, nullptr, 10) > 0) && (!ahead || AgcDriver::DriverDetail::AsyncComputeWait().count() > 0);
        Require(!waits || attempts == 1, "a dispatch whose shader was prepared and specialized before it recorded, and whose compute pipeline was built ahead within APS5_ASYNC_COMPUTE_WAIT_MS, was skipped (" + std::to_string(attempts) + " attempts)");
        const auto after = AgcDriver::VulkanDevice::ComputePipelineCounts();
        Require(after.created > before.created, "the dispatch stored without creating a compute pipeline");
        if (ahead) Require(after.created - before.created == after.ahead - before.ahead, "a dispatch with APS5_ASYNC_DRAW_COMPILE and APS5_ASYNC_COMPUTE_WORDS=0 created its compute pipeline itself (" + std::to_string(after.created - before.created) + " created, " + std::to_string(after.ahead - before.ahead) + " on the library prebuild pool)");
        else Require(after.ahead == before.ahead, "a dispatch whose compute pipeline is below APS5_ASYNC_COMPUTE_WORDS, or without APS5_ASYNC_DRAW_COMPILE, built its pipeline on the library prebuild pool");
        CheckPendingDispatchPreparationWaits();
        AgcDriverShutdown_nid_postfix();
        std::printf("async draw compile tests passed (%s, %zu dispatches)\n", async ? "enabled" : "disabled", attempts);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
