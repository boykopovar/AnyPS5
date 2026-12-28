#include "prx/libSceAgcDriver/Execution/include/TrophyOverlay.hpp"
#include "Decoder/Png.hpp"
#include "prx/libSceAgcDriver/Execution/include/KeyboardOverlay.hpp"
#include "prx/libSceIme/include/ImeHostText.hpp"
#include "prx/libSceNpTrophy2/include/TrophyPackage.hpp"
#include <algorithm>
#include <cmath>

namespace AgcDriver {

OverlayLayout DrawTrophy(const NpTrophy2Unlock& unlock, VkExtent2D extent) {
    OverlayLayout layout;
    const auto scale = std::min(extent.width / 1920.0, extent.height / 1080.0);
    const auto px = [scale](int value) { return static_cast<int>(std::lround(value * scale)); };
    const int left = static_cast<int>(extent.width) - px(560);
    const int top = px(60);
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
    const auto header = Decoder::Png::ParseHeader(png);
    const auto icon = header && header->width && header->height && header->width <= 4096 && header->height <= 4096 && png.size() <= 16 * 1024 * 1024 ? Decoder::Png::Decode(png) : std::nullopt;
    if (icon && icon->width && icon->height) {
        for (int y = 0; y < 42; ++y) {
            for (int x = 0; x < 42; ++x) {
                const int dx = std::max({0, 5 - x, x - 36});
                const int dy = std::max({0, 5 - y, y - 36});
                if (dx * dx + dy * dy > 36) continue;
                const auto* p = icon->pixels.data() + 4 * ((y * icon->height / 42) * icon->width + x * icon->width / 42);
                if (p[3]) rect(14 + x * 2, 14 + y * 2, 2, 2, p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t{p[3]} << 24));
            }
        }
    }
    const int start = icon ? 120 : 28;
    const auto text = [&](std::string_view value, int x, int y, int size, std::uint32_t color) {
        auto points = ImeHostText::DecodeUtf8Lenient(value.data(), std::min<std::size_t>(value.size(), 256), false);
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
    constexpr std::array colors{0xffffffffu, 0xffe0cb9fu, 0xff4ab0ddu, 0xffcdbeb4u, 0xff5e8ac9u};
    constexpr std::array grades{"", "PLATINUM ", "GOLD ", "SILVER ", "BRONZE "};
    const auto grade = unlock.grade >= 1 && unlock.grade <= NpTrophy2::GradeBronze ? unlock.grade : 0;
    const auto fallback = "Trophy " + std::to_string(unlock.trophyId);
    constexpr std::array cup{0x401, 0x5fd, 0x7ff, 0x3fe, 0x0f8, 0x070, 0x020, 0x020, 0x0f8};
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 11; ++x) {
            if (cup[y] & (1 << x)) rect(start + x * 3, 15 + y * 3, 3, 3, colors[grade]);
        }
    }
    text(unlock.trophyName.empty() ? std::string_view(fallback) : unlock.trophyName, start + 44, 15, 3, 0xffffffff);
    text(std::string(grades[grade]) + "TROPHY EARNED", start, 52, 2, colors[grade]);
    text(unlock.gameTitle.empty() ? std::string_view(unlock.titleId) : unlock.gameTitle, start, 79, 2, 0xffc4b8b3);
    return layout;
}

TrophyOverlay::TrophyOverlay() {
    listener = NpTrophy2AddUnlockListener_nid_no_patch([](void* context, const NpTrophy2Unlock& unlock) {
        auto& overlay = *static_cast<TrophyOverlay*>(context);
        std::lock_guard lock(overlay.mutex);
        overlay.pending.push_back(unlock);
        overlay.waiting.store(true);
    }, this);
}

TrophyOverlay::~TrophyOverlay() {
    NpTrophy2RemoveUnlockListener_nid_no_patch(listener);
}

const OverlayLayout* TrophyOverlay::Current(VkExtent2D extent) {
    using namespace std::chrono_literals;
    if (!shown.rects.empty()) {
        if (std::chrono::steady_clock::now() < expires) return &shown;
        shown = {};
    }
    if (preparing.valid()) {
        if (preparing.wait_for(0s) != std::future_status::ready) return nullptr;
        try {
            shown = preparing.get();
        } catch (const std::exception&) {
            return nullptr;
        }
        expires = std::chrono::steady_clock::now() + 4600ms;
        return shown.rects.empty() ? nullptr : &shown;
    }
    if (waiting.load()) {
        NpTrophy2Unlock unlock;
        {
            std::lock_guard lock(mutex);
            unlock = std::move(pending.front());
            pending.pop_front();
            waiting.store(!pending.empty());
        }
        try {
            preparing = std::async(std::launch::async, DrawTrophy, std::move(unlock), extent);
        } catch (const std::system_error&) {
            return nullptr;
        }
    }
    return nullptr;
}

}
