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
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
