#include "prx/libSceAgcDriver/Execution/include/TrophyOverlay.hpp"
#include "prx/libSceAudioOut/include/TrophyChime.hpp"
#include "Decoder/Png.hpp"
#include "prx/libSceAgcDriver/Execution/include/KeyboardOverlay.hpp"
#include "prx/libSceIme/include/ImeHostText.hpp"
#include "prx/libSceNpTrophy2/include/TrophyPackage.hpp"
#include "prx/libSceNpTrophy/include/Api.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace AgcDriver {

bool TrophyNoticesEnabled(const char* value) {
    const std::string_view mode = value ? value : "";
    if (mode.empty() || mode == "0") return false;
    if (mode == "1") return true;
    throw std::runtime_error("ANYPS5_TROPHY_NOTICES must be 0 or 1");
}

static unsigned TrophyCup(double x, double y, unsigned grade) {
    constexpr std::array metal{0xffffffu, 0xffe97cu, 0x44ceffu, 0xebdfd5u, 0x659ceeu};
    constexpr std::array shade{0xb8aaa2u, 0xda8738u, 0x1674e4u, 0xab8874u, 0x3641abu};
    const auto square = [](double v) { return v * v; };
    const auto u = std::abs(x);
    if (y >= 2 && y < 7 && square(std::max(0.0, u - 9)) + square(y - 4.5) < 6.25)
        return y < 3.4 ? 0xffffff : y > 5.6 ? shade[grade] : metal[grade];
    if (y >= 6 && square(x / 10.6) + square((y - 6) / 16) < 1) {
        if (std::sqrt(u) + std::sqrt(std::abs(y - 13)) < 2.25) return 0xffffff;
        if (square((x + 7) / 1.15) + square((y - 10) / 2.7) < 1) return 0xffffff;
        return square((x + 2) / 10.5) + square((y - 6) / 13.5) < 1 ? metal[grade] : shade[grade];
    }
    if (y >= 28 && y < 33 && square(std::max(0.0, u - 6)) + square(y - 30.5) < 6.25)
        return y < 30.5 ? metal[grade] : shade[grade];
    if (y >= 20 && y < 29 && u < 2.3 + 0.16 * square(y - 24)) return x < 0 ? metal[grade] : shade[grade];
    const auto handle = square((u - 10) / 7.5) + square((y - 12) / 6.5);
    if (u >= 8 && handle < 1 && handle > 0.29) return y < 11 ? metal[grade] : shade[grade];
    return 0x0c0807;
}

OverlayLayout DrawTrophy(const NpTrophy2Unlock& unlock, VkExtent2D extent) {
    OverlayLayout layout;
    if (extent.width < 32 || extent.height < 32) return layout;
    const auto scale = std::min(extent.width / 1920.0, extent.height / 1080.0);
    const auto px = [scale](int value) { return static_cast<int>(std::lround(value * scale)); };
    const int top = px(36);
    const int left = static_cast<int>(extent.width) - top - px(500);
    layout.bounds = {left, top, px(500), px(112)};
    const auto rect = [&](int x, int y, int w, int h, std::uint32_t color) {
        const int width = px(x + w) - px(x);
        const int height = px(y + h) - px(y);
        if (width && height) layout.rects.push_back({left + px(x), top + px(y), width, height, color});
    };
    for (int y = 0; y < 112; ++y) {
        const int dy = std::max({0, 19 - y, y - 92});
        const int inset = 20 - static_cast<int>(std::sqrt(400 - dy * dy));
        rect(inset, y, 500 - 2 * inset, 1, 0xff0c0807);
    }
    const std::span png(reinterpret_cast<const std::uint8_t*>(unlock.icon.data()), unlock.icon.size());
    const auto header = png.size() <= 16 * 1024 * 1024 ? Decoder::Png::ParseHeader(png) : std::nullopt;
    const auto icon = header && header->width && header->height && header->width <= 4096 && header->height <= 4096 ? Decoder::Png::Decode(png) : std::nullopt;
    const auto beforeIcon = layout.rects.size();
    if (icon && icon->width && icon->height) {
        const auto side = std::min(icon->width, icon->height);
        constexpr int samples = 84;
        for (int y = 0; y < samples; ++y) {
            for (int x = 0; x < samples; ++x) {
                const int dx = std::max(0, std::abs(2 * x + 1 - samples) - 60);
                const int dy = std::max(0, std::abs(2 * y + 1 - samples) - 60);
                if (dx * dx + dy * dy > 24 * 24) continue;
                const auto sx = (icon->width - side) / 2 + (2 * x + 1) * side / (2 * samples);
                const auto sy = (icon->height - side) / 2 + (2 * y + 1) * side / (2 * samples);
                const auto* p = icon->pixels.data() + 4 * (sy * icon->width + sx);
                if (!p[3]) continue;
                rect(14 + x, 14 + y, 1, 1, p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t{p[3]} << 24));
            }
        }
    }
    const int start = layout.rects.size() != beforeIcon ? 120 : 28;
    const auto text = [&](std::string_view value, int x, int y, int size, std::uint32_t color) {
        auto points = ImeHostText::DecodeUtf8Lenient(value.data(), std::min<std::size_t>(value.size(), 256), false);
        std::erase_if(points, [](char32_t c) { return c == 0xfe0f || c == 0xfe0e; });
        for (auto& c : points) {
            if (c < 32 || c == 127) c = U' ';
        }
        if (TrophyText(layout, points, x, y, size, color)) return;
        const auto capacity = [&](int step) { return static_cast<std::size_t>((480 - x) / (KeyboardMetrics::Advance * step)); };
        if (size > 2 && points.size() > capacity(size)) size = 2;
        if (points.size() > capacity(size)) {
            points.resize(capacity(size) - 3);
            points += U"...";
        }
        for (const auto point : points) {
            const auto& glyph = KeyboardGlyph(point);
            for (int row = 0; row < KeyboardMetrics::GlyphHeight; ++row) {
                for (int col = 0; col < KeyboardMetrics::GlyphWidth; ++col) {
                    if (glyph[row] & (16 >> col)) rect(x + col * size, y + row * size, size, size, color);
                }
            }
            x += size * KeyboardMetrics::Advance;
        }
    };
    const auto grade = unlock.grade >= 1 && unlock.grade <= NpTrophy2::GradeBronze ? unlock.grade : 0;
    const auto fallback = "Trophy " + std::to_string(unlock.trophyId);
    const int side = std::clamp(px(36), 1, 144);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            unsigned r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; ++j) {
                for (int i = 0; i < 4; ++i) {
                    const auto color = TrophyCup((x + (i + 0.5) / 4) * 36 / side - 18, (y + (j + 0.5) / 4) * 36 / side, grade);
                    r += color & 255;
                    g += (color >> 8) & 255;
                    b += (color >> 16) & 255;
                }
            }
            const auto color = 0xff000000u | (b / 16 << 16) | (g / 16 << 8) | (r / 16);
            if (color == 0xff0c0807) continue;
            const auto edge = [&](int n) { return n * px(36) / side; };
            layout.rects.push_back({left + px(start) + edge(x), top + px(11) + edge(y), edge(x + 1) - edge(x), edge(y + 1) - edge(y), color});
        }
    }
    text(unlock.trophyName.empty() ? std::string_view(fallback) : unlock.trophyName, start + 44, 15, 3, 0xfff5efeb);
    text("Trophy earned!", start, 52, 2, 0xff928a87);
    text(unlock.gameTitle.empty() ? std::string_view(unlock.titleId) : unlock.gameTitle, start, 79, 2, 0xff928a87);
    return layout;
}

void TrophyOverlay::Enqueue(const NpTrophy2Unlock& unlock, const std::filesystem::path& package, std::uint64_t offset, std::uint64_t size) noexcept {
    try {
        std::lock_guard lock(mutex);
        if (pending.size() >= 32) return;
        pending.push_back({unlock, package, offset, size});
        waiting.store(true);
    } catch (const std::exception&) {
        return;
    }
}

TrophyOverlay::TrophyOverlay() {
    listener = NpTrophy2AddUnlockListener_nid_no_patch([](void* context, const NpTrophy2Unlock& unlock) {
        static_cast<TrophyOverlay*>(context)->Enqueue(unlock);
    }, this);
    NpTrophySetNoticeListener_nid_no_patch([](void* context, int id, const std::filesystem::path& package, std::uint64_t offset, std::uint64_t size) noexcept {
        NpTrophy2Unlock unlock{};
        unlock.trophyId = id;
        static_cast<TrophyOverlay*>(context)->Enqueue(unlock, package, offset, size);
    }, this);
}

TrophyOverlay::~TrophyOverlay() {
    NpTrophySetNoticeListener_nid_no_patch(nullptr, this);
    NpTrophy2RemoveUnlockListener_nid_no_patch(listener);
}

const OverlayLayout* TrophyOverlay::Current(VkExtent2D extent, bool obstructed, bool performanceVisible) {
    using namespace std::chrono_literals;
    if (obstructed) {
        if (!shown.rects.empty() && !paused) paused = std::chrono::steady_clock::now();
        return nullptr;
    }
    bool resized = false;
    if (!shown.rects.empty()) {
        resized = preparedExtent.width != extent.width || preparedExtent.height != extent.height;
        const auto now = std::chrono::steady_clock::now();
        if (paused) {
            expires += now - *paused;
            paused.reset();
        }
        const auto remaining = expires - now;
        if (remaining <= 0s) resized = false;
        if (!resized && remaining > 0s) {
            const auto elapsed = 4600ms - remaining;
            const float fade = std::min(1.0f, std::chrono::duration<float>(std::min(elapsed, remaining)).count() / 0.3f);
            shown.opacity = fade * fade * (3 - 2 * fade);
            const float slide = std::max(0.0f, 1 - std::chrono::duration<float>(elapsed).count() / 0.4f);
            shown.offsetX = static_cast<int>(std::lround(28 * shown.bounds.width / 500.0 * slide * slide));
            if (performanceVisible && PerformanceOverlay::Corner() == OverlayCorner::TopRight) {
                const int margin = static_cast<int>(extent.width) - shown.bounds.x - shown.bounds.width;
                shown.offsetX = margin - shown.bounds.x - shown.offsetX;
            }
            return &shown;
        }
        shown = {};
    }
    if (preparing.valid()) {
        if (preparing.wait_for(0s) != std::future_status::ready) return nullptr;
        try {
            shown = preparing.get();
        } catch (const std::exception&) {
            return nullptr;
        }
        if (expires == std::chrono::steady_clock::time_point{}) {
            expires = std::chrono::steady_clock::now() + 4600ms;
            if (!shown.rects.empty()) PlayTrophyChime_nid_no_patch();
        }
        return nullptr;
    }
    if (resized || waiting.load()) {
        if (!resized) {
            expires = {};
            std::lock_guard lock(mutex);
            active = std::move(pending.front());
            pending.pop_front();
            waiting.store(!pending.empty());
        }
        try {
            preparedExtent = extent;
            preparing = std::async(std::launch::async, [item = active, extent]() mutable {
                std::string icon;
                if (!item.package.empty()) {
                    static const auto app = GetAppTitle_nid_postfix();
                    item.unlock.gameTitle = std::string_view(app.value, std::find(std::begin(app.value), std::end(app.value), '\0'));
                    if (item.size && item.size <= 16 * 1024 * 1024) {
                        std::ifstream file(item.package, std::ios::binary);
                        file.seekg(static_cast<std::streamoff>(item.offset));
                        icon.resize(item.size);
                        if (file.read(icon.data(), static_cast<std::streamsize>(item.size))) item.unlock.icon = icon;
                    }
                }
                return DrawTrophy(item.unlock, extent);
            });
        } catch (const std::exception&) {
            return nullptr;
        }
    }
    return nullptr;
}

}
