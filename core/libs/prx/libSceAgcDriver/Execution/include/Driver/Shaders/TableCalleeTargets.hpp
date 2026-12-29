#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERS_TABLECALLEETARGETS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERS_TABLECALLEETARGETS_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

class TableCalleeTargets {
public:
    using Target = std::pair<std::uint64_t, std::uint32_t>;

    explicit TableCalleeTargets(std::size_t maxTargets) : maxTargets(maxTargets) {
        targetOffsets.reserve(std::min<std::size_t>(maxTargets, 256u) + 1u);
    }

    void Add(std::uint64_t target, std::uint32_t offset) {
        if (target == 0u || tooManyTargets) return;
        const auto [known, inserted] = targetOffsets.try_emplace(target, offset);
        if (!inserted) return;
        targets.emplace_back(target, known->second);
        tooManyTargets = targets.size() > maxTargets;
    }

    [[nodiscard]] bool TooManyTargets() const { return tooManyTargets; }
    [[nodiscard]] const std::vector<Target>& Targets() const { return targets; }

private:
    std::size_t maxTargets;
    std::unordered_map<std::uint64_t, std::uint32_t> targetOffsets;
    std::vector<Target> targets;
    bool tooManyTargets = false;
};

}

#endif
