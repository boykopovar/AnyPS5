#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawTargetHistory.hpp"
#include <algorithm>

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
    std::lock_guard lock(mutex);
    if (uses.size() >= pruneAt) {
        std::erase_if(uses, [&](const auto& entry) { return flips - entry.second.last > RecentFlips; });
        pruneAt = std::max(PruneAt, uses.size() * 2u);
    }
    bool noted = false;
    bool redrawn = true;
    const auto noteLayers = [&](std::uint64_t address, std::uint32_t mip, std::uint32_t slice, std::uint32_t layers) {
        noted = true;
        for (std::uint32_t layer = 0; layer < std::max(layers, 1u); ++layer) redrawn = note({address, mip, slice + layer}, flips) && redrawn;
    };
    for (const auto& color : state.colors) {
        if (color.partialWriteMask == 0 && color.exportIndex < state.blends.size() && state.blends[color.exportIndex].colorWriteMask == 0) continue;
        noteLayers(color.address, color.mip, color.volume ? color.depthSlice : color.arraySlice, color.layers);
    }
    if (state.depth.has_value()) {
        const auto& depth = *state.depth;
        if (state.depthWrite) noteLayers(depth.address, 0u, depth.firstSlice, depth.layers);
        if (Graphics::StencilWrites(state)) noteLayers(depth.stencilAddress, 0u, depth.firstSlice, depth.layers);
    }
    return noted && redrawn;
}

}
