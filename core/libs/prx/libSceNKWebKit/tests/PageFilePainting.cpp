#include "prx/libSceNKWebKit/tests/PaintedScene.hpp"

#include <cstdint>

namespace {

using namespace PageLoadScene;
using FilePaintedScene = PaintedScene<Scene>;

void TestReload() {
    FilePaintedScene scene;
    scene.Run("file:///page/red.html");
    scene.RequireRepaint(kRed);
    RunUntilIdle();
    Require(scene.displays == 0);
    for (const auto reload : {&WKPageReload, &WKPageReloadFromOrigin}) {
        reload(scene.page);
        RunUntilIdle();
        scene.RequireRepaint(kRed);
    }
    scene.Run("file:///page/same.html");
    scene.RequireRepaint(kRed);
}

void TestScale() {
    FilePaintedScene scene;
    scene.Run("file:///page/red.html");
    scene.RequireRepaint(kRed);
    scene.Scale(1);
    Require(scene.displays == 0);
    scene.Scale(2);
    scene.RequireZoomed();
    scene.Scale(2);
    Require(scene.displays == 0);
    WKPageReload(scene.page);
    RunUntilIdle();
    scene.RequireZoomed();
    scene.Scale(1);
    scene.RequireRepaint(kRed);
    scene.Scale(2);
    scene.Run("file:///page/blue.html");
    scene.RequireRepaint(kBlue);
}

void TestBack() {
    FilePaintedScene scene;
    scene.Run("file:///page/red.html");
    scene.Scale(2);
    scene.Run("file:///page/blue.html");
    WKPageTerminate(scene.page);
    WKPageReload(scene.page);
    RunUntilIdle();
    scene.RequireRepaint(kBlue);
    WKPageGoBack(scene.page);
    RunUntilIdle();
    scene.RequireZoomed();
    scene.Scale(1);
    scene.RequireRepaint(kRed);
}

void TestUndrawnPages() {
    FilePaintedScene scene;
    scene.Run("file:///page/import.html");
    scene.RequireStop("the rule @import");
    scene.Run("file:///page/image.html");
    scene.RequireStop("the background image of body");
    scene.Run("file:///page/focus.html");
    scene.RequireRepaint(kRed);
    scene.Run("file:///page/blue.html");
    scene.RequireRepaint(kBlue);
    scene.Run("file:///page/focus.html#a");
    scene.RequireStop("an element with the focus");
}

}  // namespace

int main() {
    ProgramSdk::Install();
    WKRunLoopInitializeMain();
    const Folder folder;
    folder.Write("red.html", "<!doctype html><body bgcolor=red>");
    folder.Write("same.html", "<!doctype html><title>a</title><body bgcolor=red>");
    folder.Write("blue.html", "<!doctype html><body bgcolor=blue>");
    folder.Write("sheet.css", "body{background:lime}");
    folder.Write("import.html", "<!doctype html><style>@import url(sheet.css);</style><body bgcolor=red>");
    folder.Write("image.html", "<!doctype html><body background=a.png>");
    folder.Write("focus.html", "<!doctype html><body bgcolor=red><div id=a tabindex=0></div>");
    for (const auto version : {std::uint32_t{0x05000000}, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        RunUntilIdle();
        ProgramSdk::Use(version);
        TestReload();
        TestScale();
        TestBack();
        TestUndrawnPages();
    }
    RunUntilIdle();
    ProgramSdk::Use(0);
}
