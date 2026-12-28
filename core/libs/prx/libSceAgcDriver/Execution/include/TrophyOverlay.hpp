#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP

#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"
#include <future>
#include <mutex>

namespace AgcDriver {

OverlayLayout DrawTrophy(const NpTrophy2Unlock& unlock, VkExtent2D extent);
bool TrophyText(OverlayLayout& layout, std::u32string_view points, int x, int y, int size, std::uint32_t color);

class TrophyOverlay {
public:
    TrophyOverlay();
    ~TrophyOverlay();
    const OverlayLayout* Current(VkExtent2D extent);

private:
    std::mutex mutex;
    std::deque<NpTrophy2Unlock> pending;
    std::atomic<bool> waiting{false};
    std::future<OverlayLayout> preparing;
    OverlayLayout shown;
    std::chrono::steady_clock::time_point expires;
    std::uint64_t listener;
};

}

#endif
