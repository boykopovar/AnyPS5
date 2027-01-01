#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DCCKEYLAYOUT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DCCKEYLAYOUT_HPP

#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

struct TextureSwizzleEquation;

inline constexpr std::size_t DccKeyBlockKeys = 4096;
inline constexpr std::size_t DccKeyTexelBytes = 256;

std::array<std::uint32_t, 2> DccKeyBlockExtent(std::uint32_t elementBytes);
const TextureSwizzleEquation* FindDccKeyEquation(std::uint32_t elementBytes);
std::uint32_t DccSliceKeyXor(std::uint32_t elementBytes, std::uint32_t slice);

class DccKeyLayout {
public:
    static bool Covers(const GuestTextureResource& surface, std::uint64_t surfaceBytes);
    static std::optional<DccKeyLayout> Find(const GuestTextureResource& surface, std::uint64_t surfaceBytes);

    std::size_t KeyCount() const { return layerKeys * layers.size(); }

    template<typename Visit>
    void ForEachTile(Visit&& visit) const {
        for (std::size_t layer = 0; layer < layers.size(); ++layer) {
            for (const auto& level : levels) {
                const auto texels = layer * layerBytes + level.tiledOffset;
                const auto keys = layer * layerKeys + level.firstKey;
                for (const auto& row : level.rows) {
                    for (const auto& column : level.columns) {
                        const auto offset = texels + row.block + column.block + (row.swizzle ^ column.swizzle ^ layers[layer].swizzle);
                        const auto key = keys + row.keyBlock + column.keyBlock + (row.key ^ column.key ^ layers[layer].key);
                        visit(offset, key);
                    }
                }
            }
        }
    }

private:
    struct Step {
        std::uint64_t block = 0;
        std::size_t keyBlock = 0;
        std::uint32_t swizzle = 0;
        std::uint32_t key = 0;
    };
    struct Level {
        std::uint64_t tiledOffset = 0;
        std::size_t firstKey = 0;
        std::vector<Step> columns;
        std::vector<Step> rows;
    };

    std::vector<Level> levels;
    std::vector<Step> layers;
    std::uint64_t layerBytes = 0;
    std::size_t layerKeys = 0;
};

}

#endif
