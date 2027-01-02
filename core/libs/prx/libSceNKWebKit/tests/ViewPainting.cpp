#include "prx/libSceNKWebKit/include/WebKitConfigExports.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadScene.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace PageLoadScene;
using NKWebKit::RectValue;
using NKWebKit::SizeValue;

constexpr std::uint32_t kUntouched = 0x11223344;
constexpr std::uint32_t kWhite = 0xffffffff;
constexpr const char* kWhitePage = "<!doctype html>";

struct Surface {
    int width, height;
    std::vector<std::uint32_t> pixels = std::vector<std::uint32_t>(static_cast<std::size_t>(width) * height, kUntouched);

    unsigned char* Bytes() { return reinterpret_cast<unsigned char*>(pixels.data()); }
    SizeValue Size() const { return {static_cast<double>(width), static_cast<double>(height)}; }

    bool Is(const std::function<std::uint32_t(int x, int y)>& expected) const {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                if (pixels[static_cast<std::size_t>(y) * width + x] != expected(x, y)) return false;
        return true;
    }
    bool IsAll(std::uint32_t color) const { return Is([&](int, int) { return color; }); }
};

void APS5_VABI NeverCalled() { std::abort(); }

enum class Client { None, Displays, Canvas };

struct PaintedPage {
    explicit PaintedPage(Client client = Client::Displays, bool usesCanvas = false) : context(WKContextCreate()), preferences(WKPreferencesCreate()) {
        WKPreferencesSetAcceleratedCompositingEnabled(preferences.Get(), usesCanvas);
        const Owned configuration(WKPageConfigurationCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetPreferences(configuration.Get(), preferences.Get());
        view = WKViewCreate(configuration.Get());
        page = WKViewGetPage(view);
        if (client != Client::None) Listen(client == Client::Canvas);
    }
    PaintedPage(const PaintedPage&) = delete;
    PaintedPage& operator=(const PaintedPage&) = delete;
    ~PaintedPage() {
        if (view) WKRelease(view);
        RunUntilIdle();
    }

    void Listen(bool entersCanvas) {
        WKViewClientV0 client{{0, this}};
        client.setViewNeedsDisplay = &NeedsDisplay;
        if (entersCanvas) client.enterAcceleratedCompositingMode = &EnterCanvas;
        WKViewSetViewClient(view, &client.base);
    }

    static void APS5_VABI NeedsDisplay(const void* view, RectValue rect, const void* info) {
        auto& self = *static_cast<PaintedPage*>(const_cast<void*>(info));
        Require(view == self.view && rect.origin.x == 0.0 && rect.origin.y == 0.0);
        self.displays.push_back(std::to_string(static_cast<int>(rect.size.width)) + "x" + std::to_string(static_cast<int>(rect.size.height)));
        if (const auto hook = std::exchange(self.onDisplay, nullptr)) hook();
    }
    static void APS5_VABI EnterCanvas(const void*, std::uint32_t, const void*) { std::abort(); }

    void Resize(double width, double height) const { WKViewSetSize(view, {width, height}); }
    void Load(const char* html) const {
        const Owned text(WKStringCreateWithUTF8CString(html)), address(WKURLCreateWithUTF8CString("https://example.test/a"));
        WKPageLoadHTMLString(page, text.Get(), address.Get());
    }
    void Show(const char* html) const {
        Load(html);
        RunUntilIdle();
    }

    Surface Paint(int width, int height) const { return Paint(width, height, {{0.0, 0.0}, {static_cast<double>(width), static_cast<double>(height)}}); }
    Surface Paint(int width, int height, RectValue rect) const {
        Surface surface{width, height};
        WKViewPaint(view, surface.Bytes(), surface.Size(), rect);
        return surface;
    }

    Owned context, preferences;
    const void* view{};
    const void* page{};
    std::vector<std::string> displays;
    std::function<void()> onDisplay;
};

void TestFirstPicture() {
    PaintedPage page;
    page.Resize(64, 48);
    Require(page.Paint(64, 48).IsAll(kUntouched));
    page.Show(kWhitePage);
    Require(!page.displays.empty() && std::ranges::all_of(page.displays, [](const auto& size) { return size == "64x48"; }));
    Require(page.Paint(64, 48).IsAll(kWhite));
}

void TestSizeAfterLoad() {
    PaintedPage page;
    page.Show(kWhitePage);
    Require(page.displays.empty());
    Require(page.Paint(64, 48).IsAll(kUntouched));
    page.Resize(64, 48);
    RunUntilIdle();
    Require(page.displays == std::vector<std::string>{"64x48"});
    Require(page.Paint(64, 48).IsAll(kWhite));
}

void TestSizes() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    page.displays.clear();
    page.Resize(64, 48);
    RunUntilIdle();
    Require(page.displays.empty());
    page.Resize(80, 50);
    RunUntilIdle();
    Require(page.displays == std::vector<std::string>{"80x50"});
    Require(page.Paint(80, 50).IsAll(kWhite));
    page.Resize(40, 30);
    RunUntilIdle();
    const auto isSmall = [](int x, int y) { return x < 40 && y < 30 ? kWhite : 0u; };
    Require(page.Paint(80, 50).Is(isSmall));
    for (const auto& [width, height] : {std::pair{0, 0}, std::pair{0, 50}}) {
        page.Resize(width, height);
        RunUntilIdle();
        Require(page.Paint(80, 50).Is(isSmall));
    }
    page.Resize(64, 48);
    RunUntilIdle();
    Require(page.Paint(80, 50).Is([](int x, int y) { return x < 64 && y < 48 ? kWhite : 0u; }));
}

void TestPaintRightAfterResize() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    page.Resize(80, 50);
    const bool paintsBeforeFirstUpdate = Program() >= ProgramSdk::Sdk900;
    Require(page.Paint(80, 50).Is([&](int x, int y) { return !paintsBeforeFirstUpdate ? kUntouched : x < 64 && y < 48 ? kWhite : 0u; }));
    RunUntilIdle();
    Require(page.Paint(80, 50).IsAll(kWhite));
    page.Resize(40, 30);
    Require(page.Paint(80, 50).IsAll(kWhite));
    RunUntilIdle();
    Require(page.Paint(80, 50).Is([](int x, int y) { return x < 40 && y < 30 ? kWhite : 0u; }));
    page.Resize(64, 48);
    page.Resize(80, 50);
    RunUntilIdle();
    Require(page.displays.back() == "80x50" && page.Paint(80, 50).IsAll(kWhite));
}

void TestRects() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    struct Case { RectValue rect; int left, top, right, bottom; };
    for (const auto& [rect, left, top, right, bottom] : {
             Case{{{10, 10}, {20, 20}}, 10, 10, 30, 30}, Case{{{-10, -10}, {20, 20}}, 0, 0, 10, 10}, Case{{{60, 40}, {20, 20}}, 60, 40, 64, 48},
             Case{{{0.9, 0.9}, {20.9, 20.9}}, 0, 0, 20, 20}, Case{{{0, 0}, {0, 0}}, 0, 0, 0, 0}, Case{{{10, 10}, {-5, -5}}, 5, 5, 10, 10}, Case{{{10, 10}, {-5, 0}}, 0, 0, 0, 0}, Case{{{100, 100}, {5, 5}}, 0, 0, 0, 0}})
        Require(page.Paint(64, 48, rect).Is([&](int x, int y) { return x >= left && x < right && y >= top && y < bottom ? kWhite : kUntouched; }));
    Surface surface{64, 48};
    for (const auto size : {SizeValue{0, 0}, SizeValue{0, 48}, SizeValue{64, -1}}) WKViewPaint(page.view, surface.Bytes(), size, {{0, 0}, {64, 48}});
    WKViewPaint(page.view, nullptr, {64, 48}, {{0, 0}, {64, 48}});
    Require(surface.IsAll(kUntouched));
    Require(Stopped([&] { WKViewPaint(page.view, reinterpret_cast<unsigned char*>(std::uintptr_t{0x1000}), {64, 48}, {{0, 0}, {64, 48}}); }).starts_with("WKViewPaint"));
}

void TestWritableRows() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    constexpr int width = 256, height = 8;
    constexpr std::size_t stride = width * 4;
    GuestPages pages;
    auto* const end = pages.LastBytes(0);
    const auto stops = [&](auto paint, unsigned char* surface, double top, double rows) {
        return Stopped([&] { paint(surface, SizeValue{width, height}, RectValue{{0.0, top}, {static_cast<double>(width), rows}}); }) != "no error";
    };
    const auto paintView = [&](auto... arguments) { WKViewPaint(page.view, arguments...); };
    Require(!stops(paintView, end - 4 * stride, 0.0, 4.0) && !stops(paintView, end - 4 * stride, 4.0, -2.0) && !stops(paintView, end - 4 * stride, 8.0, 2.0));
    Require(stops(paintView, end - 4 * stride, 0.0, 5.0) && stops(paintView, end - 4 * stride, 4.0, 1.0) && stops(paintView, end - 4 * stride, 5.0, -2.0));
    Require(!stops(paintView, end - height * stride, 4.0, 4.0));
    WKPageSetCustomBackingScaleFactor(page.page, 2.0);
    RunUntilIdle();
    const auto paintPage = [&](auto... arguments) { WKPagePaint(page.page, arguments...); };
    Require(!stops(paintPage, end - 4 * stride, 0.0, 2.0) && stops(paintPage, end - 4 * stride, 0.0, 3.0) && stops(paintPage, end - 4 * stride, 2.0, 1.0));

    pages.MakeOnlySecondPageWritable();
    Require(!stops(paintPage, end - 4 * stride, 2.0, 1.0) && stops(paintPage, end - 4 * stride, 1.0, 1.0));
    Require(!stops(paintView, end - 4 * stride, 4.0, 1.0) && stops(paintView, end - 4 * stride, 3.0, 1.0));
}

void RunTurns(int count) {
    struct Step {
        static void APS5_VABI Run(void* context) {
            auto& left = *static_cast<int*>(context);
            if (--left > 0) WKRunLoopCallOnMainThread(&Run, context);
            else WKRunLoopStopMain();
        }
    };
    if (!count) return;
    WKRunLoopCallOnMainThread(&Step::Run, &count);
    WKRunLoopRunMain();
}

void TestChangesOnTheWay() {
    for (int turns = 0; turns < 16; ++turns) {
        PaintedPage page;
        page.Resize(64, 48);
        page.Show(kWhitePage);
        WKViewSetDrawsBackground(page.view, false);
        RunTurns(turns);
        page.displays.clear();
        page.Resize(80, 50);
        RunUntilIdle();
        Require(Program() < ProgramSdk::Sdk900 || std::ranges::find(page.displays, "64x48") == page.displays.end());
        Require(page.Paint(80, 50).IsAll(0));
        for (const bool drawsBackground : {true, false}) {
            WKViewSetDrawsBackground(page.view, drawsBackground);
            page.onDisplay = [&] { WKViewSetDrawsBackground(page.view, !drawsBackground); };
            RunUntilIdle();
            Require(!page.onDisplay && page.Paint(80, 50).IsAll(drawsBackground ? 0 : kWhite));
            WKViewSetDrawsBackground(page.view, drawsBackground);
            RunUntilIdle();
        }
    }
}

void TestVisibility() {
    PaintedPage page;
    WKViewSetVisible(page.view, true);
    page.Resize(64, 48);
    page.Show(kWhitePage);
    WKViewSetVisible(page.view, false);
    RunUntilIdle();
    page.displays.clear();
    WKViewSetVisible(page.view, false);
    RunUntilIdle();
    Require(page.displays.empty());
    WKViewSetVisible(page.view, true);
    RunUntilIdle();
    Require(page.displays == std::vector<std::string>{"64x48"});
}

void TestNewPage() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    page.Load("<!doctype html><title>b</title>");
    Require(page.Paint(64, 48).IsAll(kWhite));
    RunUntilIdle();
    Require(page.Paint(64, 48).IsAll(kWhite));
    page.Show("<body bgcolor=red>");
    std::vector<std::uint32_t> seen;
    std::function<void()> look = [&] {
        seen.push_back(page.Paint(64, 48).pixels.front());
        page.onDisplay = look;
    };
    page.onDisplay = look;
    page.Show("<title>a</title><body bgcolor=lime>");
    Require(!seen.empty() && std::ranges::all_of(seen, [](auto color) { return color == 0xff00ff00; }));
    page.onDisplay = nullptr;
    page.Show("<hr>");
    for (int i = 0; i < 2; ++i) {
        Surface surface{64, 48};
        Require(Stopped([&] { WKViewPaint(page.view, surface.Bytes(), surface.Size(), {{0, 0}, {64, 48}}); }) == "WKViewPaint: the element hr is not drawn yet not implemented");
        Require(surface.IsAll(kUntouched));
    }
    page.Show("<body>text");
    Require(Stopped([&] { page.Paint(64, 48); }) == "WKViewPaint: text is not drawn yet not implemented");
    page.Show("<body bgcolor=red>");
    Require(page.Paint(64, 48).IsAll(0xffff0000));
    page.Show(kWhitePage);
    Require(page.Paint(64, 48).IsAll(kWhite));
}

void TestCallbacks() {
    PaintedPage page;
    page.Resize(64, 48);
    bool hasPainted = false;
    page.onDisplay = [&] { hasPainted = page.Paint(64, 48).IsAll(kWhite); };
    page.Show(kWhitePage);
    Require(hasPainted);
    page.onDisplay = [&] { WKPageClose(page.page); };
    page.Resize(80, 50);
    RunUntilIdle();
    Require(!page.onDisplay);
    Require(page.Paint(80, 50).IsAll(kUntouched));
    page.Resize(64, 48);
    RunUntilIdle();

    PaintedPage silent(Client::None);
    silent.Resize(64, 48);
    silent.Show(kWhitePage);
    Require(silent.Paint(64, 48).IsAll(kWhite));
    silent.Listen(false);
    WKViewSetViewClient(silent.view, nullptr);
    silent.Resize(80, 50);
    RunUntilIdle();
    Require(silent.displays.empty());
}

void TestCallbackThatThrows() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    const auto throwNext = [&] {
        page.onDisplay = [] { throw std::runtime_error("display"); };
        Require(Stopped(&RunUntilIdle) == "display");
        RunUntilIdle();
        page.displays.clear();
    };
    page.Load("<body bgcolor=red>");
    throwNext();
    Require(page.Paint(64, 48).IsAll(0xffff0000));
    page.Show("<body bgcolor=lime>");
    Require(!page.displays.empty() && page.Paint(64, 48).IsAll(0xff00ff00));
    page.Resize(80, 50);
    throwNext();
    page.Resize(100, 60);
    RunUntilIdle();
    Require(!page.displays.empty() && page.Paint(100, 60).IsAll(0xff00ff00));
    page.Show("<body bgcolor=blue>");
    Require(page.Paint(100, 60).IsAll(0xff0000ff));
}

void TestCanvas() {
    PaintedPage page(Client::Displays, true);
    page.Resize(64, 48);
    page.Show(kWhitePage);
    Require(page.displays.empty());
    Require(page.Paint(64, 48).IsAll(kUntouched));
    Require(Stopped([&] { page.Listen(true); }) == "WKViewSetViewClient: enterAcceleratedCompositingMode not implemented");
    PaintedPage early(Client::Canvas, true);
    early.Resize(64, 48);
    Require(Stopped([&] { early.Load(kWhitePage); }) == "WKPageLoadHTMLString: enterAcceleratedCompositingMode not implemented");
    PaintedPage plain(Client::Canvas);
    plain.Resize(64, 48);
    plain.Show(kWhitePage);
    Require(plain.Paint(64, 48).IsAll(kWhite));
}

void TestClientVersions() {
    PaintedPage page(Client::None);
    WKViewClientV1Before5 old{};
    old.base = {1, &page};
    old.setViewNeedsDisplay = &PaintedPage::NeedsDisplay;
    WKViewSetViewClient(page.view, &old.base);
    old.didChangeTitle = &NeverCalled;
    const auto stopped = Stopped([&] { WKViewSetViewClient(page.view, &old.base); });
    Require(stopped == (Program() < 0x05000000 ? "WKViewSetViewClient: didChangeTitle not implemented" : "no error"));
    old.didChangeTitle = nullptr;
    old.didSwapWebProcesses = &NeverCalled;
    Require(Stopped([&] { WKViewSetViewClient(page.view, &old.base); }) == (Program() < 0x05000000 ? "WKViewSetViewClient: didSwapWebProcesses not implemented" : "no error"));
    page.Resize(64, 48);
    page.Show(kWhitePage);
    Require(!page.displays.empty());
    WKViewClientV2Before5 latest{};
    latest.base = {2, &page};
    latest.setViewNeedsDisplay = &PaintedPage::NeedsDisplay;
    const bool knowsV2 = Program() >= 0x04000000 && Program() < 0x05000000;
    for (const int version : {2, 3}) {
        page.displays.clear();
        latest.base.version = version;
        WKViewSetViewClient(page.view, &latest.base);
        page.Resize(80 + version, 50);
        RunUntilIdle();
        Require(page.displays.empty() != (version == 2 && knowsV2));
    }
    latest.base.version = 2;
    latest.didSwapWebProcesses = &NeverCalled;
    Require(Stopped([&] { WKViewSetViewClient(page.view, &latest.base); }) == (knowsV2 ? "WKViewSetViewClient: didSwapWebProcesses not implemented" : "no error"));
}

void TestDeviceScale() {
    PaintedPage page;
    page.Resize(64, 48);
    WKPageSetCustomBackingScaleFactor(page.page, 2.0);
    page.Show(kWhitePage);
    const auto paint = [&](int width, int height) {
        Surface surface{width, height};
        WKPagePaint(page.page, surface.Bytes(), surface.Size(), {{0, 0}, {64, 48}});
        return surface;
    };
    Require(page.displays.back() == "64x48");
    Require(paint(130, 98).Is([](int x, int y) { return x < 128 && y < 96 ? kWhite : kUntouched; }));

    page.displays.clear();
    WKPageSetCustomBackingScaleFactor(page.page, 1.0);
    RunUntilIdle();
    const bool isOf616 = Program() >= ProgramSdk::Sdk900;
    Require(page.displays.empty() == isOf616);
    Require(paint(64, 48).IsAll(kWhite));
    page.Show("<body bgcolor=red>");
    WKPageSetCustomBackingScaleFactor(page.page, 1.5);
    RunUntilIdle();
    Require(paint(100, 80).pixels.front() == (isOf616 ? 0xaeae0000u : 0xffff0000u));
    page.Show("<title>a</title><body bgcolor=blue>");
    Require(paint(96, 72).IsAll(0xff0000ff));
}

void TestUnsupportedLayouts() {
    PaintedPage page;
    page.Resize(64, 48);
    page.Show(kWhitePage);
    const auto stop = [&] {
        RunUntilIdle();
        return Stopped([&] { page.Paint(64, 48); });
    };
    WKPageSetPaginationMode(page.page, 1);
    Require(stop() == "WKViewPaint: a page in columns is not drawn yet not implemented");
    WKPageSetUseFixedLayout(page.page, true);
    Require(stop() == "WKViewPaint: a fixed layout is not drawn yet not implemented");
    WKPageSetUseFixedLayout(page.page, false);
    Require(stop() == "WKViewPaint: a page in columns is not drawn yet not implemented");
    WKPageSetPaginationMode(page.page, 0);
    Require(stop() == "no error");
    WKPageSetPageZoomFactor(page.page, 2.0);
    Require(stop() == "WKViewPaint: a zoomed page is not drawn yet not implemented");
    WKPageSetPageAndTextZoomFactors(page.page, 1.0, 2.0);
    Require(stop() == "WKViewPaint: a zoomed page is not drawn yet not implemented");
    WKPageSetTextZoomFactor(page.page, 1.0);
    Require(stop() == "no error");
    const auto requireStop = [&](auto set, auto on, auto off, const std::string& reason) {
        set(on);
        Require(stop() == "WKViewPaint: " + reason + " is not drawn yet not implemented");
        set(off);
        Require(stop() == "no error");
    };
    const auto* const preferences = page.preferences.Get();
    requireStop([&](double scale) { WKViewSetViewScaleFactor(page.view, scale); }, 2.0, 1.0, "a zoomed page");
    requireStop([&](bool isFixed) { WKPageSetUseFixedLayout(page.page, isFixed); }, true, false, "a fixed layout");
    requireStop([&](bool isOn) { WKPreferencesSetAuthorAndUserStylesEnabled(preferences, isOn); }, false, true, "a page with its styles switched off");
    requireStop([&](bool isOn) { WKPreferencesSetSuppressesIncrementalRendering(preferences, isOn); }, true, false, "a page with incremental rendering switched off");
    requireStop([&](bool isOn) { WKPreferencesSetCaretBrowsingEnabled(preferences, isOn); }, true, false, "a page with a caret");
    requireStop([&](bool isOn) { WKPreferencesSetResourceUsageOverlayVisible(preferences, isOn); }, true, false, "a debug overlay");
    requireStop([&](auto regions) { WKPreferencesSetVisibleDebugOverlayRegions(preferences, regions); }, 1, 0, "a debug overlay");
    const auto* const group = WKPageGetPageGroup(page.page);
    const Owned userStyle(WKStringCreateWithUTF8CString("body { background: lime }"));
    requireStop([&](bool isOn) { isOn ? WKPageGroupAddUserStyleSheet(group, userStyle.Get(), nullptr, nullptr, nullptr, 0) : WKPageGroupRemoveAllUserStyleSheets(group); }, true, false, "a user style sheet");
    page.Show("<!doctype html><body style='margin:48px'>");
    Require(stop() == "no error");
    page.Show("<!doctype html><body style='margin:49px'>");
    Require(stop() == "WKViewPaint: a page that can scroll is not drawn yet not implemented");
    page.Show("<!doctype html><html style='margin:20px'><body style='margin:0'>");
    Require(stop() == "no error");
    page.Show("<!doctype html><html style='margin:21px'><body style='margin:0'>");
    Require(stop() == "WKViewPaint: a page that can scroll is not drawn yet not implemented");
}

void TestSizesThatAreNotDrawn() {
    PaintedPage page;
    page.Show("<!doctype html><style>body{display:none}</style>");
    for (const auto& [width, height] : {std::pair{30000.0, 30000.0}, std::pair{2000000000.0, 2000000000.0}, std::pair{32768.0, 1.0}, std::pair{1.0, 32768.0}}) {
        page.displays.clear();
        page.Resize(width, height);
        RunUntilIdle();
        Require(page.displays.size() == 1);
        RequireText(Stopped([&] { page.Paint(64, 48); }), "WKViewPaint: a view of this size is not drawn yet not implemented");
    }
    page.Show("<!doctype html>a");
    Require(Stopped([&] { page.Paint(64, 48); }) == "WKViewPaint: text is not drawn yet not implemented");
    page.Show("<!doctype html><style>body{display:none}</style>");
    page.Resize(32767, 1);
    RunUntilIdle();
    Require(page.Paint(64, 1).IsAll(kWhite));

    PaintedPage empty;
    WKPageSetUseFixedLayout(empty.page, true);
    Require(empty.Paint(64, 48).IsAll(kUntouched));
    empty.Load(kWhitePage);
    Require(empty.Paint(64, 48).IsAll(kUntouched));
    RunUntilIdle();
    Require(Stopped([&] { empty.Paint(64, 48); }) == (Program() < 0x05000000 ? "WKViewPaint: a fixed layout is not drawn yet not implemented" : "no error"));
    WKPageSetUseFixedLayout(empty.page, false);
    Require(empty.Paint(64, 48).IsAll(kUntouched));
    WKPageSetUseFixedLayout(empty.page, true);
    empty.Resize(64, 48);
    Require(empty.Paint(64, 48).IsAll(kUntouched));
    RunUntilIdle();
    Require(Stopped([&] { empty.Paint(64, 48); }) == "WKViewPaint: a fixed layout is not drawn yet not implemented");
}

void TestBackground() {
    PaintedPage page;
    page.Resize(64, 48);
    WKViewSetDrawsBackground(page.view, false);
    page.Show(kWhitePage);
    Require(page.Paint(64, 48).IsAll(0));
    WKViewSetDrawsBackground(page.view, true);
    RunUntilIdle();
    Require(page.Paint(64, 48).IsAll(kWhite));
}

struct PictureCase {
    const char* html;
    const char* picture;
};

std::string PictureOf(const PaintedPage& page) {
    Surface surface{64, 48};
    const auto stopped = Stopped([&] { WKViewPaint(page.view, surface.Bytes(), surface.Size(), {{0, 0}, {64, 48}}); });
    Require(surface.IsAll(surface.pixels.front()));
    if (stopped == "no error") return std::format("{:08x}", surface.pixels.front());
    Require(surface.IsAll(kUntouched));
    constexpr std::string_view before = "WKViewPaint: ", after = " is not drawn yet not implemented";
    Require(stopped.starts_with(before) && stopped.ends_with(after));
    return stopped.substr(before.size(), stopped.size() - before.size() - after.size());
}

void TestPictures() {
    const PictureCase cases[] = {
        {"<!doctype html><body bgcolor=red>", "ffff0000"},
        {"<!doctype html><body bgcolor='#123456'>", "ff123456"},
        {"<!doctype html><body bgcolor=chucknorris>", "ffc00000"},
        {"<!doctype html><body bgcolor=0f0>", "ff000f00"},
        {"<!doctype html><body bgcolor=' red '>", "ffff0000"},
        {"<!doctype html><body bgcolor=transparent>", "ffffffff"},
        {"<!doctype html><body bgcolor=''>", "ffffffff"},
        {"<!doctype html><body bgcolor=violetred>", "ffd02090"},
        {"<!doctype html><html bgcolor=red><body>", "ffffffff"},
        {"<!doctype html><style>body{background:currentcolor}</style><body text=red>", "ffff0000"},
        {"<!doctype html><style>body{background:blue}</style><body bgcolor=red>", "ff0000ff"},
        {"<!doctype html><style>body{background:red}</style>", "ffff0000"},
        {"<!doctype html><style>html{background:red}</style>", "ffff0000"},
        {"<!doctype html><style>html{background:transparent}body{background:blue}</style>", "ff0000ff"},
        {"<!doctype html><style>html{background:red;}}body{background:lime}</style>", "ffff0000"},
        {"<!doctype html><style>html{background:red}body{display:none}</style>", "ffff0000"},
        {"<!doctype html><style>body{display:none;background:red}</style>", "ffffffff"},
        {"<!doctype html><style>html{display:none;background:red}</style>", "ffffffff"},
        {"<!doctype html><style>body{visibility:hidden;background:red}</style>", "ffff0000"},
        {"<!doctype html><style>html{color:red}body{color:inherit;background:currentcolor}</style>", "ffff0000"},
        {"<!doctype html><style>html{color:red}body{color:currentcolor;background:currentcolor}</style>", "ffff0000"},
        {"<!doctype html><style>html{background-color:RED}</style>", "ffff0000"},
        {"<!doctype html><style>html{background-color:#f00}</style>", "ffff0000"},
        {"<!doctype html><style>html{background-color:#00ff00}</style>", "ff00ff00"},
        {"<!doctype html><style>html{background-color:rgb(1,2,3)}</style>", "ff010203"},
        {"<!doctype html><style>html{background-color:rgb(300,-5,10)}</style>", "ffff000a"},
        {"<!doctype html><style>html{background-color:rgb(2147483647,-99999999999999999999,0)}</style>", "ffff0000"},
        {"<!doctype html><style>html{background-color:rgb(99999999999999999999,0,0)}</style>", "a value of the property background-color"},
        {"<!doctype html><style>html{color:teal;background-color:currentcolor}</style>", "ff008080"},
        {"<!doctype html><style>html{background-color:rebeccapurple}</style>", "ff663399"},
        {"<!doctype html><style>html{background:red}html{background:initial}body{background:lime}</style>", "ff00ff00"},
        {"<!doctype html><style>html{background:red;background:unset}</style>", "ffffffff"},
        {"<!doctype html><style>html{background-color:red;background:none}</style>", "ffffffff"},
        {"<!doctype html><style>html{background:red!important}html{background:lime}</style>", "ffff0000"},
        {"<!doctype html><style>html{background:red !IMPORTANT;background:lime}</style>", "ffff0000"},
        {"<!doctype html><html style='background:lime'><style>html{background:red}</style>", "ff00ff00"},
        {"<!doctype html><html style='background:lime'><style>html{background:red!important}</style>", "ffff0000"},
        {"<!doctype html><html style='background:lime!important'><style>html{background:red!important}</style>", "ff00ff00"},
        {"<!doctype html><html id=a class=b c><style>#a{background:red}html.b[c]{background:lime}</style>", "ffff0000"},
        {"<!doctype html><html id=a class=b><style>:is(#a,p){background:red}html.b{background:lime}</style>", "ffff0000"},
        {"<!doctype html><html id=a><style>:where(#a){background:red}html{background:lime}</style>", "ff00ff00"},
        {"<!doctype html><style>html{background:red}:root{background:lime}</style>", "ff00ff00"},
        {"<!doctype html><style>body{background:red}body{background:lime}</style>", "ff00ff00"},
        {"<!doctype html><style>html,#z{background:red}html{background:lime}</style>", "ff00ff00"},
        {"<!doctype html><style>html>body{background:red}</style>", "ffff0000"},
        {"<!doctype html><style>@media print{html{background:red}}</style>", "ffffffff"},
        {"<!doctype html><style>@media screen{html{background:red}}</style>", "ffff0000"},
        {"<!doctype html><style>@charset \"utf-8\";html{background:red}</style>", "ffff0000"},
        {"<!doctype html><style>@keyframes a{from{background:lime}}html{background:red}</style>", "ffff0000"},
        {"<!doctype html><style type=text/x>body{background:red}</style>", "ffffffff"},
        {"<!doctype html><style><!-- body{background:red} --></style>", "ffff0000"},
        {"<!doctype html><style>body{background:red}</style><div style='display:none'>text</div>", "ffff0000"},
        {"<!doctype html><style>body{background:red}</style><div hidden>text</div>", "ffff0000"},
        {"<!doctype html><style>p{display:none}body{background:red}</style><p>text", "ffff0000"},
        {"<!doctype html><style>body::first-line{background:red}</style>", "a selector of a sheet"},
        {"<!doctype html><body bgcolor=lime><svg hidden></svg>", "the element svg"},
        {"<!doctype html><body bgcolor=lime><svg style='display:none'><text>text</text></svg>", "ff00ff00"},
        {"<!doctype html><body bgcolor=lime><svg style='display:none'><style>body{background:red}</style></svg>", "ffff0000"},
        {"<!doctype html><style>svg{display:none}</style><body bgcolor=lime><svg hidden></svg>", "ff00ff00"},
        {"<!doctype html><body bgcolor=lime><math hidden><mi>x</mi></math>", "the element math"},
        {"<!doctype html><body bgcolor=lime><math style='display:none'><mi>x</mi></math>", "the element math"},
        {"<!doctype html><style>math{display:none}</style><body bgcolor=lime><math style='display:block'><mi>x</mi></math>", "ff00ff00"},
        {"<!doctype html><body bgcolor=lime><unknown hidden>text</unknown>", "ff00ff00"},
        {"<!doctype html><style>body{background:red;font-size:100px}</style><span></span>", "ffff0000"},
        {"<!doctype html><style>body{background:red}div{margin:30px}</style><div></div><div></div>", "ffff0000"},
        {"<!doctype html><style>body{background:red;margin-left:5000px}</style>", "ffff0000"},
        {"<!doctype html><style>html{display:flex;margin:9px;background:red}</style>", "ffff0000"},
        {"<!doctype html><style>html:has(body){background:red}</style>", "a selector of a sheet"},
        {"<!doctype html><style>@media screen{<!-- body{background:red}}</style>", "ffffffff"},
        {"<!doctype html><style>@media screen{--> body{background:red}}</style>", "ffffffff"},
        {"<!doctype html><style>html{color:transparent;background:currentcolor}body{background:inherit;color:blue}</style>", "ff0000ff"},
        {"<!doctype html><style>html{color:lime;background:currentcolor}body{background:inherit;color:blue;display:none}</style>", "ff00ff00"},
        {"<!doctype html><html contenteditable><body>", "an element that can be edited"},
        {"<!doctype html><body contenteditable>", "an element that can be edited"},
        {"<!doctype html><body><div contenteditable=true></div>", "an element that can be edited"},
        {"<!doctype html><body><div style='display:none' contenteditable autofocus></div>", "ffffffff"},
        {"<!doctype html><body autofocus tabindex=0>", "an element with the focus"},
        {"<!doctype html><body tabindex=0 bgcolor=red>", "ffff0000"},
        {"<!doctype html>text", "text"},
        {"<!doctype html><br>", "the element br"},
        {"<!doctype html><p></p>", "the element p"},
        {"<!doctype html><div style='background:red'></div>", "the background of the element div"},
        {"<!doctype html><body topmargin=90>", "the attribute topmargin"},
        {"<!doctype html><style>html{background:red}body{background:blue}</style>", "the background of body over the background of html"},
        {"<!doctype html><style>html{background:rgba(255,0,0,.5)}</style>", "a value of the property background"},
        {"<!doctype html><style>html{background-color:hsl(1,2%,3%)}</style>", "a value of the property background-color"},
        {"<!doctype html><style>body{display:grid}</style>", "a value of the property display"},
        {"<!doctype html><style>body{opacity:.5}</style>", "the property opacity"},
        {"<!doctype html><style>body{margin:-5px}</style>", "a value of the property margin"},
        {"<!doctype html><style>body{display:inline}</style>", "the margins of the inline element body"},
        {"<!doctype html><style>body{margin-bottom:49px}</style>", "a page that can scroll"},
        {"<!doctype html><style>div{display:flex;margin:20px}</style><div></div><div></div>", "a page that can scroll"},
        {"<!doctype html><style>@supports(color:red){html{background:red}}</style>", "the rule @supports"},
        {"<!doctype html><style>@media (min-width:1px){html{background:red}}</style>", "a condition of @media"},
        {"<!doctype html><style media='(min-width:1px)'>html{background:red}</style>", "the media of a sheet"},
        {"<!doctype html><style title=a>html{background:red}</style>", "a sheet with a title"},
        {"<!doctype html><style>html:hover{background:red}</style>", "a selector of a sheet"},
        {"<!doctype html><style>html{a{color:red}}</style>", "a block inside a rule"},
    };
    const bool matchesRoot = Program() >= ProgramSdk::Sdk900;
    PaintedPage page;
    page.Resize(64, 48);
    for (const std::string name : {"first-child", "last-child", "only-child", "first-of-type", "last-of-type", "only-of-type"}) {
        page.Show(("<!doctype html><style>html:" + name + "{background:red}</style>").c_str());
        Require(PictureOf(page) == (matchesRoot ? "ffff0000" : "ffffffff"));
        page.Show(("<!doctype html><style>html:not(:" + name + "){background:red}</style>").c_str());
        Require(PictureOf(page) == (matchesRoot ? "ffffffff" : "ffff0000"));
    }
    for (const auto& [html, picture] : cases) {
        page.Show(html);
        const auto actual = PictureOf(page);
        if (actual == picture) continue;
        std::fprintf(stderr, "program %08x, %s: expected %s, got %s\n", Program(), html, picture, actual.c_str());
        std::abort();
    }
}

}  // namespace

int main() {
    ProgramSdk::Install();
    WKRunLoopInitializeMain();
    for (const auto version : {std::uint32_t{0x04000000}, std::uint32_t{0x03000000}, std::uint32_t{0x07000000}, ProgramSdk::Sdk900, std::uint32_t{0x04000000}}) {
        RunUntilIdle();
        ProgramSdk::Use(version);
        TestFirstPicture();
        TestSizeAfterLoad();
        TestSizes();
        TestPaintRightAfterResize();
        TestRects();
        TestWritableRows();
        TestChangesOnTheWay();
        TestVisibility();
        TestNewPage();
        TestCallbacks();
        TestCallbackThatThrows();
        TestCanvas();
        TestClientVersions();
        TestDeviceScale();
        TestUnsupportedLayouts();
        TestSizesThatAreNotDrawn();
        TestBackground();
        TestPictures();
    }
    return 0;
}
