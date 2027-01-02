#pragma once

#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadScene.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace PageLoadScene {

constexpr std::uint32_t kRed = 0xffff0000;
constexpr std::uint32_t kBlue = 0xff0000ff;

template <typename TScene>
struct PaintedScene : TScene {
    PaintedScene() {
        WKPreferencesSetAcceleratedCompositingEnabled(static_cast<const NKWebKit::Page*>(this->page)->preferences.Get(), false);
        WKViewClientV0 client{{0, this}};
        client.setViewNeedsDisplay = [](const void*, NKWebKit::RectValue, const void* info) APS5_VABI { ++static_cast<PaintedScene*>(const_cast<void*>(info))->displays; };
        WKViewSetViewClient(this->view, &client.base);
        WKViewSetSize(this->view, {64, 48});
    }

    std::uint32_t Paint() const {
        std::vector<std::uint32_t> pixels(64 * 48);
        WKViewPaint(this->view, reinterpret_cast<unsigned char*>(pixels.data()), {64, 48}, {{0, 0}, {64, 48}});
        for (const auto pixel : pixels) Require(pixel == pixels.front());
        return pixels.front();
    }

    void RequireRepaint(std::uint32_t color) {
        Require(displays > 0 && Paint() == color);
        displays = 0;
    }

    void RequireStop(const std::string& reason) {
        Require(displays > 0 && Stopped([&] { Paint(); }) == "WKViewPaint: " + reason + " is not drawn yet not implemented");
        displays = 0;
    }
    void RequireZoomed() { RequireStop("a zoomed page"); }

    void Scale(double factor) const {
        WKViewSetPageScaleFactor(this->view, factor);
        RunUntilIdle();
    }

    int displays{};
};

}  // namespace PageLoadScene
