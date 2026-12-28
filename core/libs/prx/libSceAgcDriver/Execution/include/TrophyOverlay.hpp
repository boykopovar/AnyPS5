#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP

#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"
#include <future>
#include <mutex>

namespace AgcDriver {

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
