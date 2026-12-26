#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/SkippedPrebuildBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include <cstdlib>
#include <memory>

namespace AgcDriver::DriverDetail {

SkippedPrebuildBudget& SessionSkippedPrebuilds() {
    static auto* budget = new SkippedPrebuildBudget(64, 32ull << 20u);
    return *budget;
}

bool SkippedDispatchPrebuildEnabled() {
    static const bool enabled = std::getenv("APS5_NO_SKIPPED_DISPATCH_PREBUILD") == nullptr;
    return enabled;
}

void Driver::prebuildSkippedPipeline(const std::shared_ptr<VulkanDevice>& localDevice, const std::shared_ptr<const ShaderRecompiler::RecompileResult>& result, std::uint64_t address) {
    if (!SkippedDispatchPrebuildEnabled() || SessionSkippedPrebuilds().Admit(Graphics::DescribedPipelineIdentity(*result), result->spirv.size() * sizeof(std::uint32_t)) != SkippedPrebuildBudget::Admission::Admitted) return;
    SubmitIdleComputePrebuild([localDevice, result, address] {
        try {
            if (localDevice->ComputePipelineAhead(*result, VulkanDevice::AheadDemand::Speculative) == VulkanDevice::PipelineAhead::Start) localDevice->PrebuildComputePipeline(*result, address);
        } catch (...) {
        }
    });
}

SkippedDispatchPrebuilds Driver::SkippedPrebuildCounts() {
    return SessionSkippedPrebuilds().Counts();
}

}

extern "C" void AgcDriverSkippedDispatchPrebuilds_nid_postfix(AgcDriver::SkippedDispatchPrebuilds* counts) {
    if (counts != nullptr) *counts = AgcDriver::DriverDetail::Driver::SkippedPrebuildCounts();
}
