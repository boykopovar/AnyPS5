#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include <cstdlib>
#include <memory>
#include <mutex>

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::size_t ItemLimit = 64;
constexpr std::uint64_t ByteLimit = 256ull << 20u;

struct SkippedPrebuilds {
    std::mutex mutex;
    std::size_t items = 0;
    std::uint64_t bytes = 0;
    std::uint64_t submitted = 0;
    std::uint64_t overBudget = 0;
};

SkippedPrebuilds& Prebuilds() {
    static auto* prebuilds = new SkippedPrebuilds();
    return *prebuilds;
}

class Ticket {
public:
    explicit Ticket(std::uint64_t bytes) : bytes(bytes) {}
    ~Ticket() {
        auto& state = Prebuilds();
        std::lock_guard lock(state.mutex);
        --state.items;
        state.bytes -= bytes;
    }
    Ticket(const Ticket&) = delete;
    Ticket& operator=(const Ticket&) = delete;

private:
    std::uint64_t bytes;
};

std::shared_ptr<Ticket> Admit(std::uint64_t bytes) {
    auto& state = Prebuilds();
    std::lock_guard lock(state.mutex);
    if (state.items >= ItemLimit || bytes > ByteLimit - state.bytes) {
        ++state.overBudget;
        return nullptr;
    }
    auto ticket = std::make_shared<Ticket>(bytes);
    ++state.items;
    state.bytes += bytes;
    return ticket;
}

}

void Driver::prebuildSkippedPipeline(const std::shared_ptr<VulkanDevice>& localDevice, const std::shared_ptr<const ShaderRecompiler::RecompileResult>& result, std::uint64_t address) {
    static const bool enabled = std::getenv("APS5_NO_SKIPPED_DISPATCH_PREBUILD") == nullptr;
    if (!enabled) return;
    const auto ticket = Admit(result->spirv.size() * sizeof(std::uint32_t));
    if (ticket == nullptr || localDevice->ComputePipelineAhead(*result) != VulkanDevice::PipelineAhead::Start) return;
    try {
        SubmitComputePrebuild([ticket, localDevice, result, address] {
            try { localDevice->PrebuildComputePipeline(*result, address); } catch (...) {}
        });
    } catch (...) {
        localDevice->AbandonComputePipelineAhead(*result);
        return;
    }
    auto& state = Prebuilds();
    std::lock_guard lock(state.mutex);
    ++state.submitted;
}

SkippedDispatchPrebuilds Driver::SkippedPrebuildCounts() {
    auto& state = Prebuilds();
    std::lock_guard lock(state.mutex);
    return {state.submitted, state.overBudget, state.items, state.bytes, ItemLimit, ByteLimit};
}

}

extern "C" void AgcDriverSkippedDispatchPrebuilds_nid_postfix(AgcDriver::SkippedDispatchPrebuilds* counts) {
    if (counts != nullptr) *counts = AgcDriver::DriverDetail::Driver::SkippedPrebuildCounts();
}
