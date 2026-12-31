#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"

#include "FreedBlocks.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit page lifetime check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

class Owned {
public:
    explicit Owned(const void* object) : object(object) {}
    Owned(const Owned&) = delete;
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

const void* CreateView(const void* context, const void* preferences, const void* group = nullptr, const void* relatedPage = nullptr) {
    const Owned configuration(WKPageConfigurationCreate());
    WKPageConfigurationSetContext(configuration.Get(), context);
    WKPageConfigurationSetPreferences(configuration.Get(), preferences);
    if (group) WKPageConfigurationSetPageGroup(configuration.Get(), group);
    if (relatedPage) WKPageConfigurationSetRelatedPage(configuration.Get(), relatedPage);
    return WKViewCreate(configuration.Get());
}

void Load(const Owned& view) {
    const Owned html(WKStringCreateWithUTF8CString("<title>a</title>text"));
    const Owned address(WKURLCreateWithUTF8CString("https://example.test/a"));
    WKPageLoadHTMLString(WKViewGetPage(view.Get()), html.Get(), address.Get());
}

NKWebKit::WebCoreAbi::Settings& SettingsOf(const Owned& view) {
    const auto* page = static_cast<const NKWebKit::Page*>(WKViewGetPage(view.Get()));
    const auto* shown = page->loader->ShownDocument();
    Require(shown && shown->content->Document().settings);
    return *shown->content->Document().settings;
}

void ToggleScripts(const Owned& preferences) {
    WKPreferencesSetJavaScriptEnabled(preferences.Get(), !WKPreferencesGetJavaScriptEnabled(preferences.Get()));
}

void SetGroupPreferences(const Owned& view, const Owned& preferences) {
    WKPageGroupSetPreferences(WKPageGetPageGroup(WKViewGetPage(view.Get())), preferences.Get());
}

void TestReplacedPreferences() {
    const Owned context(WKContextCreate());
    const Owned first(WKPreferencesCreate());
    const Owned second(WKPreferencesCreate());
    Owned view(CreateView(context.Get(), first.Get()));
    Load(view);
    RunUntilIdle();

    SetGroupPreferences(view, second);
    RunUntilIdle();
    auto& values = SettingsOf(view).values;
    Require(!values.inertAttributeEnabled);
    values.inertAttributeEnabled = true;
    ToggleScripts(first);
    RunUntilIdle();
    Require(values.inertAttributeEnabled && values.scriptEnabled);
    ToggleScripts(second);
    RunUntilIdle();
    Require(!values.inertAttributeEnabled && !values.scriptEnabled);

    SetGroupPreferences(view, first);
    SetGroupPreferences(view, second);
    view.Release();
    ToggleScripts(first);
    ToggleScripts(second);
    RunUntilIdle();
}

void TestReleasedPage() {
    const Owned context(WKContextCreate());
    const Owned preferences(WKPreferencesCreate());
    Owned idle(CreateView(context.Get(), preferences.Get()));
    Owned running(CreateView(context.Get(), preferences.Get()));
    Load(running);
    ToggleScripts(preferences);
    idle.Release();
    ToggleScripts(preferences);
    running.Release();
    ToggleScripts(preferences);
    RunUntilIdle();
    ToggleScripts(preferences);
    RunUntilIdle();
}

void TestReleasedPreferences() {
    const Owned context(WKContextCreate());
    Owned first(WKPreferencesCreate());
    Owned second(WKPreferencesCreate());
    Owned view(CreateView(context.Get(), first.Get()));
    first.Release();
    Load(view);
    RunUntilIdle();
    SetGroupPreferences(view, second);
    second.Release();
    RunUntilIdle();
    WKPreferencesSetJavaScriptEnabled(WKPageGroupGetPreferences(WKPageGetPageGroup(WKViewGetPage(view.Get()))), false);
    RunUntilIdle();
    Require(!SettingsOf(view).values.scriptEnabled);
}

void TestSharedGroup() {
    const Owned context(WKContextCreate());
    const Owned first(WKPreferencesCreate());
    const Owned second(WKPreferencesCreate());
    const Owned group(WKPageGroupCreateWithIdentifier(nullptr));
    WKPageGroupSetPreferences(group.Get(), first.Get());
    Owned kept(CreateView(context.Get(), first.Get(), group.Get()));
    Owned released(CreateView(context.Get(), first.Get(), group.Get()));
    Load(kept);
    Load(released);
    released.Release();
    WKPageGroupSetPreferences(group.Get(), second.Get());
    ToggleScripts(first);
    ToggleScripts(second);
    RunUntilIdle();
    Require(!SettingsOf(kept).values.scriptEnabled);
    kept.Release();
    WKPageGroupSetPreferences(group.Get(), first.Get());
    ToggleScripts(first);
    ToggleScripts(second);
    RunUntilIdle();
}

void TestSharedProcess() {
    const Owned context(WKContextCreate());
    const Owned preferences(WKPreferencesCreate());
    Owned kept(CreateView(context.Get(), preferences.Get()));
    Load(kept);
    Owned related(CreateView(context.Get(), preferences.Get(), nullptr, WKViewGetPage(kept.Get())));
    Load(related);
    RunUntilIdle();
    Load(related);
    related.Release();
    ToggleScripts(preferences);
    WKPageTerminate(WKViewGetPage(kept.Get()));
    RunUntilIdle();
    Load(kept);
    RunUntilIdle();
    Require(!SettingsOf(kept).values.scriptEnabled);
}

}

int main() {
    if (NKWebKitTest::CanKeepFreedLibraryBlocks) Require(NKWebKitTest::KeepFreedLibraryBlocks());
    else std::puts("skipped: only the Windows test looks for writes to freed blocks");
    for (const auto freedByte : {std::byte{0xdd}, std::byte{0}}) {
        NKWebKitTest::FillFreedLibraryBlocksWith(freedByte);
        TestReplacedPreferences();
        TestReleasedPage();
        TestReleasedPreferences();
        TestSharedGroup();
        TestSharedProcess();
    }
    if (NKWebKitTest::CanKeepFreedLibraryBlocks) Require(NKWebKitTest::AreFreedLibraryBlocksUntouched());
}
