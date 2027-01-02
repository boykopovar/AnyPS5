#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TROPHYOVERLAY_HPP

#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceNpTrophy2/include/TrophyStore.hpp"
#include <atomic>
#include <chrono>
#include <deque>
#include <future>
#include <mutex>
#include <optional>

namespace AgcDriver {

bool TrophyNoticesEnabled(const char* value);
OverlayLayout DrawTrophy(const NpTrophy2Unlock& unlock, VkExtent2D extent, bool hostFonts = true);
bool TrophyText(OverlayLayout& layout, std::u32string_view points, int x, int y, int size, std::uint32_t color);

class TrophyOverlay {
public:
    TrophyOverlay();
    ~TrophyOverlay();
    const OverlayLayout* Current(VkExtent2D extent, bool obstructed, bool performanceVisible, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    void Enqueue(const NpTrophy2Unlock& unlock, const std::filesystem::path& package = {}, std::uint64_t offset = 0, std::uint64_t size = 0) noexcept;

private:
    struct Notice {
        NpTrophy2Unlock unlock;
        std::filesystem::path package;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
    };
    void Prepare(VkExtent2D extent);

    std::mutex mutex;
    std::deque<Notice> pending;
    std::atomic<bool> waiting{false};
    std::future<OverlayLayout> preparing;
    Notice active;
    VkExtent2D preparedExtent{};
    OverlayLayout shown;
    VkExtent2D shownExtent{};
    std::chrono::steady_clock::time_point expires{};
    std::optional<std::chrono::steady_clock::time_point> paused;
    std::uint64_t listener;
};

}

#endif
