#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawTargetHistory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include <algorithm>
#include <array>
#include <span>

namespace AgcDriver::DriverDetail {

bool DrawTargetHistory::note(const Key& key, std::uint64_t flips) {
    auto& use = uses.try_emplace(key, Use{flips, std::nullopt, std::nullopt}).first->second;
    if (use.last != flips) {
        use.earlier = use.before;
        use.before = use.last;
        use.last = flips;
    }
    return use.earlier.has_value() && flips - *use.before <= RecentFlips && *use.before - *use.earlier <= RecentFlips;
}

bool DrawTargetHistory::Redrawn(const Graphics::State& state, std::uint64_t flips) {
    struct Target {
        std::uint64_t address;
        std::uint32_t mip;
        std::uint32_t slice;
        std::uint32_t layers;
        std::uint64_t layerBytes;
    };
    constexpr std::size_t MaxTargets = 10;
    std::array<Target, MaxTargets> targets{};
    std::size_t count = 0;
    const auto add = [&](const Target& target) {
        Graphics::Require(count < MaxTargets, "a draw writes more than eight color targets");
        targets[count++] = target;
    };
    for (const auto& color : state.colors) {
        if (color.partialWriteMask == 0 && color.exportIndex < state.blends.size() && state.blends[color.exportIndex].colorWriteMask == 0) continue;
        add({color.address, color.mip, color.depthSlice, color.layers, color.volume || color.layers <= 1u ? 0u : Graphics::ColorSliceBytes(color)});
    }
    if (state.depth.has_value()) {
        const auto& depth = *state.depth;
        const bool d16 = depth.format == VK_FORMAT_D16_UNORM || depth.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto addPlane = [&](std::uint64_t address, std::uint32_t slicePitch, std::uint32_t texelBytes) {
            add({address, 0u, 0u, depth.layers, depth.layers <= 1u ? 0u : slicePitch != 0u ? slicePitch : Graphics::DepthPlaneBytes(depth, texelBytes)});
        };
        if (state.depthWrite) addPlane(depth.address, depth.depthSlicePitch, d16 ? 2u : 4u);
        if (Graphics::StencilWrites(state)) addPlane(depth.stencilAddress, depth.stencilSlicePitch, 1u);
    }
    std::lock_guard lock(mutex);
    if (uses.size() >= pruneAt) {
        std::erase_if(uses, [&](const auto& entry) { return flips - entry.second.last > RecentFlips; });
        pruneAt = std::max(PruneAt, uses.size() * 2u);
    }
    bool redrawn = count != 0;
    for (const auto& target : std::span(targets).first(count)) {
        for (std::uint32_t layer = 0; layer < std::max(target.layers, 1u); ++layer) redrawn = note({target.address + layer * target.layerBytes, target.mip, target.layerBytes == 0u ? target.slice + layer : 0u}, flips) && redrawn;
    }
    return redrawn;
}

}
