#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using Clock = std::chrono::steady_clock;
using Ahead = AgcDriver::VulkanDevice::PipelineAhead;

constexpr int Rounds = 15;
constexpr std::uint32_t AdmittedBuilds = 32;
constexpr auto QueuedFor = std::chrono::milliseconds(20);
#ifdef _WIN32
constexpr auto MedianBound = std::chrono::milliseconds(4);
#endif

double Ms(Clock::duration duration) {
    return std::chrono::duration_cast<std::chrono::microseconds>(duration).count() / 1000.0;
}

void SpinUntil(Clock::time_point when) {
    while (Clock::now() < when) std::this_thread::yield();
}

ShaderRecompiler::RecompileResult EmptyComputeShader(std::uint32_t tag) {
    ShaderRecompiler::RecompileResult shader;
    shader.spirv = std::vector<std::uint32_t>{
        0x07230203u, 0x00010300u, 0u, 7u, 0u,
        (2u << 16u) | 17u, 1u,
        (3u << 16u) | 14u, 0u, 1u,
        (5u << 16u) | 15u, 5u, 1u, 0x6e69616du, 0u,
        (6u << 16u) | 16u, 1u, 17u, 1u, 1u, 1u,
        (2u << 16u) | 19u, 2u,
        (3u << 16u) | 33u, 3u, 2u,
        (4u << 16u) | 21u, 4u, 32u, 0u,
        (4u << 16u) | 43u, 4u, 5u, tag,
        (5u << 16u) | 54u, 2u, 1u, 0u, 3u,
        (2u << 16u) | 248u, 6u,
        (1u << 16u) | 253u,
        (1u << 16u) | 56u,
    };
    shader.runtimeAbiVersion = ShaderRecompiler::RuntimeAbi::Version;
    return shader;
}

void CheckEnoughMemoryKeepsTheWait(AgcDriver::VulkanDevice& device) {
    unsigned skipped = 0;
    for (std::uint32_t index = 0; index < AdmittedBuilds; ++index) {
        const auto shader = EmptyComputeShader(0x10000u + index);
        Require(device.ComputePipelineAhead(shader) == Ahead::Start, "a compute pipeline that is not built yet was not handed out for a build ahead");
        std::thread build([&] { device.PrebuildComputePipeline(shader); });
        const bool settled = device.AwaitComputePipelineAhead(shader, Clock::now() + std::chrono::seconds(10));
        build.join();
        Require(device.HasComputePipeline(shader), "a build ahead with enough memory did not build its compute pipeline");
        if (!settled) ++skipped;
    }
    Require(skipped == 0, std::to_string(skipped) + " of " + std::to_string(AdmittedBuilds) + " dispatches gave up on a compute pipeline built ahead with enough memory");
}

void CheckBlockedBuildEndsTheWait(AgcDriver::VulkanDevice& device) {
    if (!AgcDriver::HostCompileHeadroom().has_value()) {
        std::printf("the host reports no free memory, so no build can be held for it\n");
        return;
    }
    auto& memory = AgcDriver::PipelineCompileMemory();
    std::atomic<bool> holding{false};
    std::atomic<bool> release{false};
    std::thread foreground([&] {
        static_cast<void>(memory.Compile((std::uint64_t{1} << 50u) / AgcDriver::CompileMemory::HostBytesPerSpirvByte, "test", [&] {
            holding.store(true);
            while (!release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return VK_SUCCESS;
        }));
    });
    while (!holding.load()) std::this_thread::yield();
    const auto shader = EmptyComputeShader(0x20000u);
    const auto ahead = device.ComputePipelineAhead(shader);
    std::thread build([&] { device.PrebuildComputePipeline(shader); });
    const auto reachBy = Clock::now() + std::chrono::seconds(10);
    while (memory.BackgroundWaiting() == 0 && Clock::now() < reachBy) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool blocked = memory.BackgroundWaiting() == 1;
    const auto start = Clock::now();
    const bool settled = device.AwaitComputePipelineAhead(shader, start + std::chrono::seconds(10));
    const auto waited = Clock::now() - start;
    release.store(true);
    foreground.join();
    build.join();
    Require(ahead == Ahead::Start && blocked, "a build ahead did not wait for the memory a foreground compile holds");
    Require(!settled && waited < std::chrono::seconds(5), "a dispatch waited " + std::to_string(Ms(waited)) + " ms for a build ahead that is blocked on compile memory");
    Require(device.HasComputePipeline(shader) && device.AwaitComputePipelineAhead(shader, Clock::now()), "a build ahead was still reported as blocked after its memory was released");
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::vector<Clock::duration> latencies;
        for (int round = 0; round < Rounds; ++round) {
            ShaderRecompiler::RecompileResult shader;
            shader.spirv = std::vector<std::uint32_t>{0x07230203u, 0x00010300u, 0u, 1000u + static_cast<std::uint32_t>(round), 0u};
            const auto ahead = device->ComputePipelineAhead(shader);
            if (ahead == Ahead::Unavailable) {
                std::printf("skipped, this device does not build compute pipelines ahead\n");
                return VulkanTestSkipped;
            }
            Require(ahead == Ahead::Start, "a compute pipeline that is not built yet was not handed out for a build ahead");
            std::atomic<bool> waiting{false};
            bool settled = false;
            Clock::time_point returned{};
            std::thread waiter([&] {
                waiting.store(true, std::memory_order_release);
                settled = device->AwaitComputePipelineAhead(shader, Clock::now() + std::chrono::seconds(2));
                returned = Clock::now();
            });
            while (!waiting.load(std::memory_order_acquire)) std::this_thread::yield();
            SpinUntil(Clock::now() + QueuedFor + std::chrono::microseconds(113 * round));
            const auto released = Clock::now();
            device->AbandonComputePipelineAhead(shader);
            waiter.join();
            Require(settled, "a dispatch waiting for a compute pipeline queued for a build ahead was skipped after the build ahead was abandoned");
            latencies.push_back(returned - released);
            std::printf("round %d: the wait returned %.3f ms after the build ahead left the queue\n", round, Ms(returned - released));
        }
        std::sort(latencies.begin(), latencies.end());
        const auto median = latencies[latencies.size() / 2];
        std::printf("median %.3f ms, max %.3f ms over %d rounds\n", Ms(median), Ms(latencies.back()), Rounds);
#ifdef _WIN32
        Require(median <= MedianBound, "a dispatch waiting for a compute pipeline queued for a build ahead noticed the end of the queue " + std::to_string(Ms(median)) + " ms late (median of " + std::to_string(Rounds) + " rounds)");
#endif
        CheckBlockedBuildEndsTheWait(*device);
        CheckEnoughMemoryKeepsTheWait(*device);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
