#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_DRAWTARGETHISTORY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_DRAWTARGETHISTORY_HPP

#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>

namespace AgcDriver::DriverDetail {

class DrawTargetHistory {
public:
    static constexpr std::uint64_t RecentFlips = 8;
    static constexpr std::size_t PruneAt = 4096;

    bool Redrawn(const Graphics::State& state, std::uint64_t flips);

private:
    using Key = std::tuple<std::uint64_t, std::uint32_t, std::uint32_t>;
    struct Use {
        std::uint64_t last = 0;
        std::optional<std::uint64_t> before;
        std::optional<std::uint64_t> earlier;
    };
    bool note(const Key& key, std::uint64_t flips);

    std::mutex mutex;
    std::map<Key, Use> uses;
    std::size_t pruneAt = PruneAt;
};

}

#endif
