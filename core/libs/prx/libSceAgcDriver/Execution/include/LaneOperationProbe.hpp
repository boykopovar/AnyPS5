#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_LANEOPERATIONPROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_LANEOPERATIONPROBE_HPP

#include "Recompiler.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace AgcDriver {

class VulkanDevice;

struct LaneOperationMismatch {
    std::string form;
    std::uint32_t wrongLanes = 0;
    std::uint32_t lanes = 0;
    std::uint32_t lane = 0;
    std::uint32_t expected = 0;
    std::uint32_t actual = 0;
};

struct LaneOperationProbeResult {
    std::uint32_t compared = 0;
    std::vector<LaneOperationMismatch> wrong;
    std::vector<std::string> unchecked;
    bool incomplete = false;
};

LaneOperationProbeResult ProbeLaneOperations(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& wave32, const ShaderRecompiler::SpirvTarget& wave64);
std::string DescribeLaneOperations(const LaneOperationProbeResult& result);

}

#endif
