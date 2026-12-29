#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP

#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"
#include <future>
#include <mutex>

namespace AgcDriver {

bool TrophyNoticesEnabled(const char* value);
OverlayLayout DrawTrophy(const NpTrophy2Unlock& unlock, VkExtent2D extent);
bool TrophyText(OverlayLayout& layout, std::u32string_view points, int x, int y, int size, std::uint32_t color);

class TrophyOverlay {
public:
    TrophyOverlay();
    ~TrophyOverlay();
    const OverlayLayout* Current(VkExtent2D extent);

private:
    struct Notice {
        NpTrophy2Unlock unlock;
        std::filesystem::path package;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
    };
    void Enqueue(const NpTrophy2Unlock& unlock, const std::filesystem::path& package = {}, std::uint64_t offset = 0, std::uint64_t size = 0) noexcept;
    std::mutex mutex;
    std::deque<Notice> pending;
    std::atomic<bool> waiting{false};
    std::future<OverlayLayout> preparing;
    Notice active;
    VkExtent2D preparedExtent{};
    OverlayLayout shown;
    std::chrono::steady_clock::time_point expires;
    std::uint64_t listener;
};

}

#endif
