#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <array>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("library prebuild replacement: " + message);
}

bool WaitUntil(const std::function<bool()>& ready) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto& memory = AgcDriver::PipelineCompileMemory();
        std::mutex mutex;
        std::condition_variable changed;
        bool release = false;
        bool released = false;
        std::thread holder([&] {
            static_cast<void>(memory.Compile(0, "held foreground compile", [&] {
                std::unique_lock lock(mutex);
                changed.wait_for(lock, std::chrono::seconds(10), [&] { return release; });
                released = true;
                return VK_SUCCESS;
            }));
        });
        const bool holding = WaitUntil([&] { return memory.ForegroundInFlight() == 1; });
        ShaderRecompiler::RecompileResult fragment;
        fragment.spirv = std::vector<std::uint32_t>(64, 0u);
        const AgcDriver::Graphics::ShaderStages stages{AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 64u, {}, {}};
        bool built = true;
        AgcDriver::DriverDetail::SubmitLibraryPrebuild([&] {
            const std::array<AgcDriver::Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Fragment, &fragment, 0}}};
            built = device->PrebuildGraphicsLibrariesAhead(stages, shaders);
        });
        const bool parked = holding && WaitUntil([&] { return memory.BackgroundWaiting() == 1; });
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            device->PrepareForReplacement();
        }
        bool heldAtReturn = false;
        {
            std::lock_guard lock(mutex);
            heldAtReturn = !released;
            release = true;
        }
        changed.notify_all();
        holder.join();
        Require(holding, "the fixture could not hold a foreground compile");
        Require(parked, "the library prebuild did not wait for compile memory admission");
        Require(heldAtReturn, "device replacement waited for a library prebuild that was still waiting for compile memory admission");
        Require(!built, "a library prebuild stopped by device replacement was built");
        std::cout << "library prebuild replacement tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
