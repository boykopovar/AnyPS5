#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace PageLoadServer;
using NKWebKit::RectValue;

constexpr std::uint32_t kRed = 0xffff0000;
constexpr std::uint32_t kBlue = 0xff0000ff;

struct PaintedScene : NetworkScene {
    PaintedScene() {
        WKPreferencesSetAcceleratedCompositingEnabled(static_cast<const NKWebKit::Page*>(page)->preferences.Get(), false);
        WKViewClientV0 client{{0, this}};
        client.setViewNeedsDisplay = [](const void*, RectValue, const void* info) APS5_VABI { ++static_cast<PaintedScene*>(const_cast<void*>(info))->displays; };
        WKViewSetViewClient(view, &client.base);
        WKViewSetSize(view, {64, 48});
    }

    std::uint32_t Paint() const {
        std::vector<std::uint32_t> pixels(64 * 48);
        WKViewPaint(view, reinterpret_cast<unsigned char*>(pixels.data()), {64, 48}, {{0, 0}, {64, 48}});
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
        WKViewSetPageScaleFactor(view, factor);
        RunUntilIdle();
    }

    int displays{};
};

void TestReload() {
    PaintedScene scene;
    scene.RunURL("red.html");
    scene.RequireRepaint(kRed);
    RunUntilIdle();
    Require(scene.displays == 0);
    for (const auto reload : {&WKPageReload, &WKPageReloadFromOrigin}) {
        reload(scene.page);
        scene.Wait();
        scene.RequireRepaint(kRed);
    }
}

void TestScale() {
    PaintedScene scene;
    scene.RunURL("red.html");
    scene.RequireRepaint(kRed);
    scene.Scale(1);
    Require(scene.displays == 0);
    scene.Scale(2);
    scene.RequireZoomed();
    scene.Scale(2);
    Require(scene.displays == 0);
    scene.Reload();
    scene.RequireZoomed();
    scene.Scale(1);
    scene.RequireRepaint(kRed);
    scene.Scale(2);
    scene.RunURL("blue.html");
    scene.RequireRepaint(kBlue);
}

void TestBack() {
    PaintedScene scene;
    scene.RunURL("red.html");
    scene.Scale(2);
    scene.RunURL("blue.html");
    WKPageTerminate(scene.page);
    scene.Reload();
    scene.RequireRepaint(kBlue);
    WKPageGoBack(scene.page);
    scene.Wait();
    scene.RequireZoomed();
    scene.Scale(1);
    scene.RequireRepaint(kRed);
}

void TestChangeWhileLoading() {
    constexpr std::uint32_t white = 0xffffffff;
    PaintedScene scene;
    scene.RunURL("white.html");
    scene.RequireRepaint(white);
    server->TakeRequests();
    scene.LoadURL("slow.html");
    scene.RunUntil({"\nstart"});
    WKViewSetDrawsBackground(scene.view, false);
    RunUntilIdle();
    Require(scene.displays == 0 && scene.Paint() == white);
    while (server->TakeRequests().empty()) std::this_thread::yield();
    server->Release();
    scene.Wait();
    scene.RequireRepaint(kBlue);
}

void TestUndrawnPages() {
    PaintedScene scene;
    scene.RunURL("import.html");
    scene.RequireStop("the rule @import");
    scene.RunURL("image.html");
    scene.RequireStop("the background image of body");
    scene.RunURL("focus.html");
    scene.RequireRepaint(kRed);
    scene.RunURL("blue.html");
    scene.RequireRepaint(kBlue);
    scene.RunURL("focus.html#a");
    scene.RequireStop("an element with the focus");
}

}  // namespace

int main() {
    RunNetworkTests({[] {
        server->Serve("red.html", {PageOf("<!doctype html><body bgcolor=red>")});
        server->Serve("blue.html", {PageOf("<!doctype html><body bgcolor=blue>")});
        server->Serve("white.html", {PageOf("<!doctype html>")});
        server->Serve("slow.html", {{"", false, PageOf("<!doctype html><body bgcolor=blue>").text}});
        server->Serve("sheet.css", {PageOf("body{background:lime}", "Content-Type: text/css\r\n")});
        server->Serve("import.html", {PageOf("<!doctype html><style>@import url(sheet.css);</style><body bgcolor=red>")});
        server->Serve("image.html", {PageOf("<!doctype html><body background=red.png>")});
        server->Serve("focus.html", {PageOf("<!doctype html><body bgcolor=red><div id=a tabindex=0></div>")});
        TestReload();
        TestScale();
        TestBack();
        TestChangeWhileLoading();
        TestUndrawnPages();
    }});
}
