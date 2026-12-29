#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <utility>

namespace {

constexpr std::uint32_t kFirstVersionWithWebKit616 = 0x09000000;
constexpr const char* kHtml = "<title>x</title>";

std::array<std::byte, 0x60> processParameters{};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::uint32_t version;
    std::memcpy(&version, processParameters.data() + 0x14, sizeof(version));
    std::fprintf(stderr, "Page start value check failed at line %u for version %08x\n", static_cast<unsigned>(location.line()), version);
    std::abort();
}

template <typename TCall>
bool Faults(TCall&& call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

class Owned {
public:
    explicit Owned(const void* object) : object(object) {}
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
    ~Owned() { Release(); }
    const void* Get() const { return object; }
    void Release() {
        if (const auto* released = std::exchange(object, nullptr)) WKRelease(released);
    }

private:
    const void* object;
};

void RunUntilIdle() {
    static int turns;
    turns = 20;
    struct Step {
        static void APS5_VABI Run(void* context) {
            if (--turns) WKRunLoopCallOnMainThread(&Run, context);
            else WKRunLoopStopMain();
        }
    };
    WKRunLoopCallOnMainThread(&Step::Run, nullptr);
    WKRunLoopRunMain();
}

const void* CreateView(const void* relatedPage) {
    const Owned configuration(WKPageConfigurationCreate());
    const Owned context(WKContextCreate());
    WKPageConfigurationSetContext(configuration.Get(), context.Get());
    WKPageConfigurationSetRelatedPage(configuration.Get(), relatedPage);
    return WKViewCreate(configuration.Get());
}

struct Visits {
    bool uses;
    int policies = 0;
    int navigations = 0;
};

Visits& VisitsOf(const void* clientInfo) {
    return *static_cast<Visits*>(const_cast<void*>(clientInfo));
}

void APS5_VABI DecidePolicy(const void* page, const void*, const void* listener, const void*, const void* clientInfo) {
    Require(WKPageSupportsTextZoom(page));
    auto& visits = VisitsOf(clientInfo);
    ++visits.policies;
    if (visits.uses) WKFramePolicyListenerUse(listener);
    else WKFramePolicyListenerIgnore(listener);
}

void APS5_VABI Navigated(const void* page, const void*, const void*, const void* clientInfo) {
    Require(WKPageSupportsTextZoom(page));
    ++VisitsOf(clientInfo).navigations;
}

struct Scene {
    explicit Scene(const void* relatedPage = nullptr) : view(CreateView(relatedPage)), page(WKViewGetPage(view.Get())) {}

    void Load(const char* html = kHtml) const {
        const Owned text(WKStringCreateWithUTF8CString(html));
        const Owned address(WKURLCreateWithUTF8CString("https://example.test/a"));
        WKPageLoadHTMLString(page, text.Get(), address.Get());
    }

    void LoadText(const char* text) const {
        const Owned data(WKDataCreate(reinterpret_cast<const unsigned char*>(text), std::strlen(text)));
        const Owned type(WKStringCreateWithUTF8CString("text/plain"));
        const Owned encoding(WKStringCreateWithUTF8CString("utf-8"));
        const Owned address(WKURLCreateWithUTF8CString("https://example.test/t"));
        WKPageLoadData(page, data.Get(), type.Get(), encoding.Get(), address.Get());
    }

    void Listen(Visits& visits) const {
        WKPageNavigationClientV0 client{};
        client.base = {0, &visits};
        client.decidePolicyForNavigationAction = &DecidePolicy;
        client.didStartProvisionalNavigation = &Navigated;
        client.didCommitNavigation = &Navigated;
        client.didFinishNavigation = &Navigated;
        WKPageSetPageNavigationClient(page, &client.base);
    }

    void RequireZoom(double pageZoom, double textZoom, std::source_location location = std::source_location::current()) const {
        Require(WKPageGetPageZoomFactor(page) == pageZoom && WKPageGetTextZoomFactor(page) == textZoom, location);
    }

    void RequireValues(bool background, bool inspection, bool textZoom, std::source_location location = std::source_location::current()) const {
        Require(WKPageBackgroundExtendsBeyondPage(page) == background, location);
        Require(WKPageGetAllowsRemoteInspection(page) == inspection, location);
        Require(WKPageSupportsTextZoom(page) == textZoom, location);
    }

    Owned view;
    const void* page;
};

void TestStart() {
    const Scene scene;
    scene.RequireValues(true, true, false);
    RunUntilIdle();
    scene.RequireValues(true, true, false);
    scene.Load();
    scene.RequireValues(true, true, false);
    RunUntilIdle();
    scene.RequireValues(true, true, true);
    scene.LoadText("plain");
    scene.RequireValues(true, true, true);
    RunUntilIdle();
    scene.RequireValues(true, true, true);
}

void TestCallbacks() {
    const Scene scene;
    Visits refused{false};
    scene.Listen(refused);
    scene.Load();
    scene.RequireValues(true, true, false);
    RunUntilIdle();
    Require(refused.policies == 1 && refused.navigations == 0);
    scene.RequireValues(true, true, true);
    Visits used{true};
    scene.Listen(used);
    scene.Load();
    RunUntilIdle();
    Require(used.policies == 1 && used.navigations == 3);
    scene.RequireValues(true, true, true);
}

void TestInspectionDefault(bool followsDefault) {
    const Scene before;
    JSRemoteInspectorSetInspectionEnabledByDefault(false);
    before.RequireValues(true, true, false);
    const Scene after(before.page);
    after.RequireValues(true, !followsDefault, false);
    after.Load();
    RunUntilIdle();
    after.RequireValues(true, !followsDefault, true);
    WKPageSetAllowsRemoteInspection(after.page, true);
    after.RequireValues(true, true, true);
    WKPageSetAllowsRemoteInspection(after.page, false);
    JSRemoteInspectorSetInspectionEnabledByDefault(true);
    after.RequireValues(true, false, true);
    const Scene last(after.page);
    last.RequireValues(true, true, false);
    before.RequireValues(true, true, true);
}

void TestTerminate() {
    const Scene scene;
    scene.Load();
    WKPageTerminate(scene.page);
    RunUntilIdle();
    scene.RequireValues(true, true, false);
    WKPageSetPageAndTextZoomFactors(scene.page, 1.5, 1.75);
    WKPageSetBackgroundExtendsBeyondPage(scene.page, false);
    scene.Load();
    RunUntilIdle();
    WKPageSetAllowsRemoteInspection(scene.page, false);
    scene.RequireValues(false, false, true);
    WKPageTerminate(scene.page);
    scene.RequireValues(false, false, false);
    scene.RequireZoom(1.5, 1.75);
    RunUntilIdle();
    scene.RequireValues(false, false, false);
    scene.Load();
    scene.RequireValues(false, false, false);
    RunUntilIdle();
    scene.RequireValues(false, false, true);
    scene.RequireZoom(1.5, 1.75);
    WKPageSetBackgroundExtendsBeyondPage(scene.page, true);
    WKPageSetAllowsRemoteInspection(scene.page, true);
    scene.RequireValues(true, true, true);
}

void TestRelatedPages() {
    const Scene first;
    first.Load();
    RunUntilIdle();
    WKPageSetBackgroundExtendsBeyondPage(first.page, false);
    WKPageSetAllowsRemoteInspection(first.page, false);
    const Scene second(first.page);
    second.RequireValues(true, true, false);
    RunUntilIdle();
    second.RequireValues(true, true, true);
    WKPageTerminate(first.page);
    first.RequireValues(false, false, false);
    second.RequireValues(true, true, false);
}

void TestClose(bool loads, bool endsInspectionOnClose) {
    const Scene scene;
    if (loads) scene.Load();
    RunUntilIdle();
    scene.RequireValues(true, true, loads);
    WKPageSetBackgroundExtendsBeyondPage(scene.page, loads);
    WKPageClose(scene.page);
    Require(WKPageBackgroundExtendsBeyondPage(scene.page) == loads && !WKPageSupportsTextZoom(scene.page));
    for (const bool allows : {true, false}) {
        if (endsInspectionOnClose) {
            WKPageSetAllowsRemoteInspection(scene.page, allows);
            Require(!WKPageGetAllowsRemoteInspection(scene.page));
        } else {
            Require(Faults([&] { WKPageSetAllowsRemoteInspection(scene.page, allows); }));
            Require(Faults([&] { WKPageGetAllowsRemoteInspection(scene.page); }));
        }
    }
    scene.Load();
    RunUntilIdle();
    Require(WKPageBackgroundExtendsBeyondPage(scene.page) == loads && !WKPageSupportsTextZoom(scene.page));
    WKPageSetBackgroundExtendsBeyondPage(scene.page, !loads);
    Require(WKPageBackgroundExtendsBeyondPage(scene.page) != loads);
}

void TestReleasedView() {
    Scene scene;
    const Owned page(WKRetain(scene.page));
    scene.Load();
    RunUntilIdle();
    scene.view.Release();
    scene.RequireValues(true, true, true);
}

}

int main() {
    if (!ProcessParametersFixture::Install(processParameters.data(), processParameters.size())) return 1;
    for (const std::uint32_t version : {0u, 0x03200001u, 0x04000001u, 0x05ffffffu, 0x06000000u, 0x08600001u, 0x09000000u, 0x11000001u}) {
        std::memcpy(processParameters.data() + 0x14, &version, sizeof(version));
        const bool isWebKit616 = version >= kFirstVersionWithWebKit616;
        TestStart();
        TestCallbacks();
        TestInspectionDefault(isWebKit616);
        TestTerminate();
        TestRelatedPages();
        for (const bool loads : {false, true}) TestClose(loads, isWebKit616);
        TestReleasedView();
        RunUntilIdle();
    }
}
