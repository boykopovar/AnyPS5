#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <latch>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::VulkanDevice;
using ShaderRecompiler::RecompileResult;

constexpr std::size_t Races = 8;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("libraries ahead: " + message);
}

std::unique_ptr<RecompileResult> Fragment(std::uint32_t variant) {
    auto program = std::make_unique<RecompileResult>();
    program->spirv = {0x07230203u, 0x00010000u, variant, 6u, 0u, 0x00020011u, 1u, 0x0003000eu, 0u, 1u, 0x0005000fu, 4u, 4u, 0x6e69616du, 0u, 0x00030010u, 4u, 7u, 0x00020013u, 2u, 0x00030021u, 3u, 2u, 0x00050036u, 2u, 4u, 0u, 3u, 0x000200f8u, 5u, 0x000100fdu, 0x00010038u};
    program->variantId = 0x61686561'00000000ull | variant;
    program->runtimeAbiVersion = ShaderRecompiler::RuntimeAbi::Version;
    return program;
}

std::array<AgcDriver::Graphics::CompiledShader, 1> Shaders(const RecompileResult& program) {
    return {{{ShaderRecompiler::ShaderStage::Fragment, &program, AgcDriver::Graphics::PipelinePushSlotBytes}}};
}

std::uint64_t FragmentLibraries(const VulkanDevice& device) {
    return AgcDriver::Graphics::PipelineLibraryCountersOf(device.Device()).built[2];
}

std::string Visits(const VulkanDevice::GraphicsLibraryVisits& before) {
    const auto after = VulkanDevice::GraphicsLibraryVisitCounts();
    return std::to_string(after.queued - before.queued) + " queued, " + std::to_string(after.builtAhead - before.builtAhead) + " built ahead, " + std::to_string(after.takenOver - before.takenOver) + " taken over";
}

void QueuedBuildIsUsed(VulkanDevice& device, const AgcDriver::Graphics::ShaderStages& stages) {
    const auto program = Fragment(1u);
    const auto shaders = Shaders(*program);
    const auto visits = VulkanDevice::GraphicsLibraryVisitCounts();
    Require(device.QueueGraphicsLibrariesAhead(shaders), "a first visit was not queued");
    Require(!device.QueueGraphicsLibrariesAhead(shaders), "a queued visit was queued a second time");
    const auto before = FragmentLibraries(device);
    Require(device.PrebuildGraphicsLibrariesOnFirstVisit(stages, shaders, true), "the queued build did not build the libraries");
    Require(FragmentLibraries(device) == before + 1u, "the queued build built " + std::to_string(FragmentLibraries(device) - before) + " fragment libraries, expected 1");
    Require(!device.PrebuildGraphicsLibrariesOnFirstVisit(stages, shaders), "the draw-commit visit after a queued build built the libraries again");
    Require(FragmentLibraries(device) == before + 1u, "the draw-commit visit after a queued build built a fragment library");
    Require(!device.QueueGraphicsLibrariesAhead(shaders), "a visit whose libraries are built was queued");
    Require(Visits(visits) == "1 queued, 1 built ahead, 0 taken over", "a queued build that ran first counted " + Visits(visits));
}

void TakenOverBuildIsNotBuiltTwice(VulkanDevice& device, const AgcDriver::Graphics::ShaderStages& stages) {
    const auto program = Fragment(2u);
    const auto shaders = Shaders(*program);
    const auto visits = VulkanDevice::GraphicsLibraryVisitCounts();
    Require(device.QueueGraphicsLibrariesAhead(shaders), "a first visit was not queued");
    const auto before = FragmentLibraries(device);
    Require(device.PrebuildGraphicsLibrariesOnFirstVisit(stages, shaders), "the draw-commit visit did not take over the queued build");
    Require(FragmentLibraries(device) == before + 1u, "the draw-commit visit that took over built " + std::to_string(FragmentLibraries(device) - before) + " fragment libraries, expected 1");
    Require(!device.PrebuildGraphicsLibrariesOnFirstVisit(stages, shaders, true), "the queued build ran after the draw-commit visit had taken it over");
    Require(FragmentLibraries(device) == before + 1u, "the queued build built the libraries the draw-commit visit had already built");
    Require(Visits(visits) == "1 queued, 0 built ahead, 1 taken over", "a queued build that the draw-commit visit took over counted " + Visits(visits));
}

void RacingVisitsBuildOnce(VulkanDevice& device, const AgcDriver::Graphics::ShaderStages& stages) {
    for (std::uint32_t race = 0; race < Races; ++race) {
        const auto program = Fragment(0x100u + race);
        const auto shaders = Shaders(*program);
        const auto visits = VulkanDevice::GraphicsLibraryVisitCounts();
        Require(device.QueueGraphicsLibrariesAhead(shaders), "race " + std::to_string(race) + ": a first visit was not queued");
        const auto before = FragmentLibraries(device);
        std::latch start(2);
        bool ahead = false;
        std::thread pool([&] {
            start.arrive_and_wait();
            ahead = device.PrebuildGraphicsLibrariesOnFirstVisit(stages, shaders, true);
        });
        start.arrive_and_wait();
        const bool commit = device.PrebuildGraphicsLibrariesOnFirstVisit(stages, shaders);
        pool.join();
        Require(ahead != commit, "race " + std::to_string(race) + ": the queued build " + (ahead ? "built" : "did not build") + " and the draw-commit visit " + (commit ? "built" : "did not build"));
        Require(FragmentLibraries(device) == before + 1u, "race " + std::to_string(race) + ": the two visits built " + std::to_string(FragmentLibraries(device) - before) + " fragment libraries, expected 1");
        const auto counted = Visits(visits);
        Require(counted == (ahead ? "1 queued, 1 built ahead, 0 taken over" : "1 queued, 0 built ahead, 1 taken over"), "race " + std::to_string(race) + ": counted " + counted);
    }
}

unsigned PrebuildThreads() {
    const char* text = std::getenv("APS5_PREBUILD_THREADS");
    return text != nullptr ? std::max(1u, static_cast<unsigned>(std::strtoul(text, nullptr, 10))) : std::max(2u, std::thread::hardware_concurrency() / 2u);
}

struct Gate {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned blocked = 0;
    unsigned released = 0;
    std::vector<int> order;
};

struct ReleaseOnExit {
    std::shared_ptr<Gate> gate;
    ~ReleaseOnExit() {
        {
            std::lock_guard lock(gate->mutex);
            gate->released = ~0u;
        }
        gate->changed.notify_all();
        AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    }
};

void UrgentBuildRunsFirst() {
    const auto gate = std::make_shared<Gate>();
    const ReleaseOnExit release{gate};
    const unsigned threads = PrebuildThreads();
    for (unsigned index = 0; index < threads; ++index) {
        AgcDriver::DriverDetail::SubmitLibraryPrebuild([gate] {
            std::unique_lock lock(gate->mutex);
            ++gate->blocked;
            gate->changed.notify_all();
            gate->changed.wait(lock, [&] { return gate->released != 0; });
            if (gate->released != ~0u) --gate->released;
        });
    }
    std::unique_lock lock(gate->mutex);
    Require(gate->changed.wait_for(lock, std::chrono::seconds(10), [&] { return gate->blocked == threads; }), std::to_string(gate->blocked) + " of " + std::to_string(threads) + " prebuild threads were blocked");
    lock.unlock();
    const auto ran = [gate](int task) {
        return [gate, task] {
            std::lock_guard done(gate->mutex);
            gate->order.push_back(task);
            gate->changed.notify_all();
        };
    };
    AgcDriver::DriverDetail::SubmitLibraryPrebuild(ran(1));
    AgcDriver::DriverDetail::SubmitLibraryPrebuild(ran(2), 0x1234500ull);
    AgcDriver::DriverDetail::SubmitUrgentLibraryPrebuild(ran(3));
    lock.lock();
    gate->released = 1;
    gate->changed.notify_all();
    Require(gate->changed.wait_for(lock, std::chrono::seconds(10), [&] { return !gate->order.empty(); }), "no queued prebuild ran after one prebuild thread was released");
    Require(gate->order.front() == 3, "an urgent prebuild submitted after two others did not run first: task " + std::to_string(gate->order.front()) + " ran first");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        UrgentBuildRunsFirst();
        if (!device->GraphicsPipelineLibraries()) {
            std::cout << "skipped, the device builds no graphics pipeline libraries\n";
            return VulkanTestSkipped;
        }
        const AgcDriver::Graphics::ShaderStages stages{};
        QueuedBuildIsUsed(*device, stages);
        TakenOverBuildIsNotBuiltTwice(*device, stages);
        RacingVisitsBuildOnce(*device, stages);
        std::cout << "libraries ahead tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
