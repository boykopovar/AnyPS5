#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/ComputeCompileHelper.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 10> WriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e0002ffu, 0x11223344u, 0x7e020203u, 0x7e040204u, 0xe07c0000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 4> Output{};
alignas(256) std::array<std::uint32_t, 4> OutputDescriptor{};

std::uint32_t Low(const void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

constexpr const char* FailingHelperMessage = "compute compile helper test: the helper failed on purpose";
constexpr const char* FailingHelperOutput = "compute compile helper test: a line the helper printed to its standard output";
constexpr int FailingHelperCode = 0x2a;

int FailAsHelper(const char* capturePath) {
    std::string mode;
    std::getline(std::ifstream(capturePath, std::ios::binary), mode);
    const auto marker = std::filesystem::path(capturePath).string() + ".ran";
    const bool ranBefore = std::filesystem::exists(marker);
    std::ofstream(marker, std::ios::binary) << "ran";
    if (mode == "silent-once") return ranBefore ? 0 : 1;
    if (mode == "silent") return 1;
    if (mode == "message-once") {
        if (ranBefore) return 0;
        std::fprintf(stderr, "compute pipeline replay: failed on purpose\n");
        return 1;
    }
    std::printf("%s\n", FailingHelperOutput);
    std::fflush(stdout);
    std::fprintf(stderr, "%s\n", FailingHelperMessage);
    return FailingHelperCode;
}

int CheckFailingHelperReason(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-stderr-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    const auto cacheOut = directory / "capture.vkcache";
    std::ofstream(capture, std::ios::binary) << "capture";
    std::string error;
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, cacheOut, error);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(!ran, "a helper that exited with code 0x2a was reported as finished");
    Require(error.find("code 0x2a") != std::string::npos, "the helper failure does not name exit code 0x2a: " + error);
    Require(error.find(FailingHelperMessage) != std::string::npos, "the helper failure does not carry the helper's stderr: " + error);
    Require(error.find(FailingHelperOutput) != std::string::npos, "the helper failure does not carry what the helper printed to its standard output: " + error);
    std::cout << "compute compile helper failure reason: " << error << '\n';
    return 0;
}

int CheckSilentHelperRunsOnceMore(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    unsigned waits = 0;
    bool room = true;
    std::vector<std::string> lines;
    const auto run = [&](const char* mode, unsigned& runs, std::string& error) {
        const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-retry-" + std::string(mode) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        const auto capture = directory / "capture.aps5cp";
        std::ofstream(capture, std::ios::binary) << mode << '\n';
        waits = 0;
        lines.clear();
        const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "capture.vkcache", error, runs, {}, [&] {
            ++waits;
            if (waits == 2) std::this_thread::sleep_for(20ms);
            return room;
        }, "0x1234 (5 SPIR-V words)", [&](const std::string& line) { lines.push_back(line); });
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
        return ran;
    };
    const auto logged = [&](std::string_view text) {
        return std::ranges::any_of(lines, [&](const std::string& line) { return line.find("0x1234 (5 SPIR-V words)") != std::string::npos && line.find(text) != std::string::npos; });
    };
    unsigned runs = 0;
    std::string error;
    bool ran = run("silent-once", runs, error);
    Require(waits == 2, "a helper was not held until host memory had room before each of its runs (" + std::to_string(waits) + " waits for 2 runs)");
    Require(ran && runs == 2, "a helper that exited with code 1 and nothing of its own was not run once more (" + std::to_string(runs) + " runs): " + error);
    Require(std::ranges::any_of(lines, [](const std::string& line) {
        const auto at = line.find("the helper's second run starts after waiting ");
        return line.find("0x1234 (5 SPIR-V words)") != std::string::npos && at != std::string::npos && std::strtoll(line.c_str() + at + std::strlen("the helper's second run starts after waiting "), nullptr, 10) >= 20;
    }), "the log does not say when the helper's second run started and how long it waited for host memory");
    Require(!logged("the helper starts"), "the log reported a wait before a first run that did not wait");
    ran = run("silent", runs, error);
    Require(!ran && runs == 2 && error.find("failed twice") != std::string::npos, "a helper that failed silently twice was run " + std::to_string(runs) + " times or did not say so: " + error);
    ran = run("message-once", runs, error);
    Require(waits == 1, "a helper that printed its own error waited for host memory a second time (" + std::to_string(waits) + " waits)");
    Require(!ran && runs == 1, "a helper that printed its own error was run once more (" + std::to_string(runs) + " runs): " + error);
    room = false;
    ran = run("silent-once", runs, error);
    Require(ran && runs == 2 && logged("the helper starts after waiting") && logged("still had no room"), "a helper that started without host memory room was not reported as starting anyway");
    std::cout << "compute compile helper runs once more after a silent exit\n";
    return 0;
}

int CheckHelperScheduler() {
    using AgcDriver::ComputeHelperMemory;
    using AgcDriver::ComputeHelperSlotLimitFor;
    using AgcDriver::ComputeHelperSlots;
    constexpr std::uint64_t GiB = std::uint64_t{1} << 30u;
    Require(ComputeHelperSlotLimitFor(64u, 32u, 64u * GiB, 32u * GiB, 262144u) == 32u, "configured helper job limit was not clamped to 32");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 32u * GiB, 20u * GiB, 262144u) == 16u, "auto helper job limit did not scale to hardware thread cap");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 32u * GiB, 10u * GiB, 2000000u) == 1u, "auto helper job limit did not shrink for large shaders");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 32u * GiB, 2u * GiB, 262144u) == 1u, "auto helper job limit allowed zero jobs below reserve");

    ComputeHelperSlots slots;
    std::vector<ComputeHelperSlots::Need> order;
    std::mutex orderMutex;
    std::atomic<bool> releaseHolder{false};
    std::atomic<bool> holderRunning{false};
    std::thread holder([&] {
        const auto held = slots.Take(ComputeHelperSlots::Need::Replay, [] { return 1u; });
        holderRunning.store(true, std::memory_order_release);
        while (!releaseHolder.load(std::memory_order_acquire)) std::this_thread::sleep_for(1ms);
    });
    while (!holderRunning.load(std::memory_order_acquire)) std::this_thread::sleep_for(1ms);
    const auto enqueue = [&](ComputeHelperSlots::Need need) {
        return std::thread([&, need] {
            const auto held = slots.Take(need, [] { return 1u; });
            std::lock_guard lock(orderMutex);
            order.push_back(need);
        });
    };
    std::thread replay = enqueue(ComputeHelperSlots::Need::Replay);
    while (slots.Waiting(ComputeHelperSlots::Need::Replay) != 1u) std::this_thread::sleep_for(1ms);
    std::thread ahead = enqueue(ComputeHelperSlots::Need::Ahead);
    while (slots.Waiting(ComputeHelperSlots::Need::Ahead) != 1u) std::this_thread::sleep_for(1ms);
    std::thread atUse = enqueue(ComputeHelperSlots::Need::AtUse);
    while (slots.Waiting(ComputeHelperSlots::Need::AtUse) != 1u) std::this_thread::sleep_for(1ms);
    releaseHolder.store(true, std::memory_order_release);
    holder.join();
    atUse.join();
    ahead.join();
    replay.join();
    Require(order.size() == 3u && order[0] == ComputeHelperSlots::Need::AtUse && order[1] == ComputeHelperSlots::Need::Ahead && order[2] == ComputeHelperSlots::Need::Replay, "helper slots did not prioritize AtUse before Ahead before Replay");

    constexpr std::uint64_t Reserve = 1u * GiB;
    constexpr std::uint64_t Cost = 2u * GiB;
    std::atomic<std::uint64_t> headroom{Reserve + 2u * Cost};
    ComputeHelperMemory memory([&] { return std::optional<std::uint64_t>{headroom.load()}; }, Reserve, 1ms);
    {
        ComputeHelperMemory::Scope first(memory, Cost);
        Require(first.AwaitRoom(50ms), "first helper build did not fit with headroom above reserve");
        const std::uint64_t used = Cost * 3u / 4u;
        headroom = Reserve + 2u * Cost - used;
        ComputeHelperMemory::Scope second(memory, Cost);
        Require(!memory.AwaitRoom(20ms), "second helper fit before first helper reported its private bytes");
        first.NoteUsed(used);
        Require(memory.AwaitRoom(50ms), "second helper did not fit after first helper reported its private bytes");
    }
    Require(memory.ChargedBytes() == 0u, "helper memory charge leaked after scopes ended");
    {
        headroom = Reserve + Cost / 2u;
        ComputeHelperMemory::Scope waiting(memory, Cost);
        Require(!waiting.AwaitRoom(20ms), "AwaitRoom reported room when host memory was short");
        std::thread grow([&] {
            std::this_thread::sleep_for(20ms);
            headroom = Reserve + Cost;
        });
        const bool found = waiting.AwaitRoom(5s);
        grow.join();
        Require(found, "AwaitRoom did not wake when host memory returned");
    }
    std::cout << "compute compile helper scheduler tests passed\n";
    return 0;
}

}

int main(int argc, char** argv) {
    for (int index = 1; index < argc; ++index) {
        if (std::strcmp(argv[index], "--cache-out") == 0) return FailAsHelper(argv[1]);
    }
    try {
        if (argc == 2 && std::strcmp(argv[1], "--failing-helper") == 0) return CheckFailingHelperReason(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--silent-helper") == 0) return CheckSilentHelperRunsOnceMore(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--scheduler") == 0) return CheckHelperScheduler();
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto salt = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 0x00010001u;
        WriterCode[4] = salt;
        Output = {};
        OutputDescriptor = {Low(Output.data()), High(Output.data()) & 0xffffu, sizeof(Output), 0x31016facu};
        const std::array<std::uint32_t, 5> userData{Low(OutputDescriptor.data()), High(OutputDescriptor.data()), salt, 0x55667788u, 0x99aabbccu};
        const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
            {reinterpret_cast<std::uint64_t>(WriterCode.data()), std::as_bytes(std::span(WriterCode))},
            {reinterpret_cast<std::uint64_t>(OutputDescriptor.data()), std::as_bytes(std::span(OutputDescriptor))},
        }};
        ShaderRecompiler::RecompileRequest request{};
        request.shader = {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uint64_t>(WriterCode.data()), WriterCode, 0, {}};
        request.context.waveSize = 32;
        request.context.userDataBaseRegister = 0;
        request.context.userData = userData;
        request.context.compute = ShaderRecompiler::ShaderComputeStageInfo{{1u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        request.context.memory = memory;
        request.target = device->ComputeTarget(32);
        request.layout = {0, 0, 0, 128};
        request.useCache = false;
        const auto compiled = ShaderRecompiler::Recompile(request);
        const std::array<AgcDriver::Graphics::GuestMemorySnapshot, 2> snapshots{{
            {memory[0].guestAddress, memory[0].bytes},
            {memory[1].guestAddress, memory[1].bytes},
        }};
        device->Dispatch(compiled, 1u, 1u, 1u, snapshots, request.shader.codeAddress);
        device->WaitIdle();
        Require(Output[0] == salt && Output[1] == 0x55667788u && Output[2] == 0x99aabbccu, "compute dispatch output did not match expected values");
        WriterCode[4] = salt ^ 0x01000000u;
        const auto background = ShaderRecompiler::Recompile(request);
        device->PrebuildComputePipeline(background, request.shader.codeAddress);
        Require(device->HasReadyComputePipeline(background), "the background build was not built");
        Require(AgcDriver::BackgroundCompileBudget(device->DriverId()).PeakBuilds() >= 1u, "a background build of a helper-eligible program did not take the background compile budget");
        const char* helperEnv = std::getenv("APS5_COMPUTE_COMPILE_HELPER");
        const std::string_view helperValue = helperEnv != nullptr ? std::string_view(helperEnv) : std::string_view{};
        const bool helperDisabled = helperValue == "0" || helperValue == "off" || helperValue == "none";
        const auto helperCount = device->ComputePipelinesCompiledByHelper();
        if (helperDisabled) {
            Require(helperCount == 0u, "APS5_COMPUTE_COMPILE_HELPER was disabled but a pipeline was compiled by the helper");
        } else {
            Require(helperCount >= 1u, "compute compile helper was configured or auto-discovered but no pipeline was compiled by the helper");
        }
        AgcDriver::VulkanDevice compiler(AgcDriver::VulkanDevice::CompileOnly{});
        const auto capture = compiler.DescribeComputePipeline(compiled, true);
        const auto first = compiler.ReplayComputePipeline(capture, {}, false, true, true);
        Require(first.cache.size() >= 32u, "replay did not export a pipeline cache");
        const auto second = compiler.ReplayComputePipeline(capture, first.cache, false, false, true);
        Require(second.initialCacheBytes == first.cache.size(), "replay did not import the exported pipeline cache");
        std::cout << "compute compile helper test passed (helper builds: " << helperCount << ", cache bytes: " << first.cache.size() << ")\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "compute compile helper test: " << error.what() << '\n';
        return 1;
    }
}
