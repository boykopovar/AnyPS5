#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/tests/LibraryHeap.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace NKWebKit;
using WebCoreAbi::Settings;
using WebCoreAbi::SettingsValues;

namespace {

constexpr const char* kHtml = "<title>a</title><p>text<template><b>b</b></template>";
constexpr int kCommonScript = 0;
constexpr int kLatinScript = 25;
constexpr std::size_t kFlagsOffset = 360;
constexpr std::uint8_t kPageFlags[] = {
    0x3d, 0x00, 0x10, 0xd9, 0xf4, 0x8b, 0xc8, 0x46, 0x18, 0x21, 0x61, 0xa0,
    0xf0, 0xb8, 0x71, 0x00, 0xb0, 0x0a, 0x31, 0x59, 0x08, 0xc7, 0x52, 0x29,
    0xe8, 0x40, 0x26, 0x20, 0xe0, 0x60, 0xf5, 0xa2, 0x20, 0x07, 0x3b, 0xc6,
    0x10,
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Page settings check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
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

void APS5_VABI CallBack(void* context) {
    (*static_cast<std::function<void()>*>(context))();
}

void CallLater(std::function<void()>& call) {
    WKRunLoopCallOnMainThread(&CallBack, &call);
}

std::vector<Dom::Document*> DocumentsOfProgram() {
    std::vector<Dom::Document*> documents;
    const auto range = _ZN7WebCore8Document12allDocumentsEv();
    for (auto* entry = range.begin.position; entry != range.end.position; ++entry) {
        if (!Dom::DocumentsMapTraits::IsEmpty(*entry) && !Dom::DocumentsMapTraits::IsDeleted(*entry)) documents.push_back(entry->document);
    }
    return documents;
}

Settings& SettingsOfTheOnlyPage() {
    const auto documents = DocumentsOfProgram();
    Require(documents.size() == 2 && documents.front()->settings && documents.front()->settings == documents.back()->settings);
    return *documents.front()->settings;
}

struct Scene {
    explicit Scene(const void* sharedPreferences = nullptr, const void* relatedPage = nullptr, const void* sharedGroup = nullptr)
        : context(WKContextCreate()), preferences(sharedPreferences ? WKRetain(sharedPreferences) : WKPreferencesCreate()), group(sharedGroup ? WKRetain(sharedGroup) : WKPageGroupCreateWithIdentifier(nullptr)), view(nullptr) {
        const Owned configuration(WKPageConfigurationCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetPreferences(configuration.Get(), preferences.Get());
        WKPageConfigurationSetPageGroup(configuration.Get(), group.Get());
        WKPageConfigurationSetRelatedPage(configuration.Get(), relatedPage);
        view = WKViewCreate(configuration.Get());
        page = WKViewGetPage(view);
    }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    ~Scene() {
        Release();
        RunUntilIdle();
    }

    void Release() {
        if (const auto* released = std::exchange(view, nullptr)) WKRelease(released);
    }

    void Load(const char* html = kHtml) const {
        const Owned text(WKStringCreateWithUTF8CString(html));
        const Owned address(WKURLCreateWithUTF8CString("https://example.test/a"));
        WKPageLoadHTMLString(page, text.Get(), address.Get());
    }

    void LoadText(std::string_view text, const char* encodingName = "utf-8", const char* typeName = "text/plain") const {
        const Owned data(WKDataCreate(reinterpret_cast<const unsigned char*>(text.data()), text.size()));
        const Owned type(WKStringCreateWithUTF8CString(typeName));
        const Owned encoding(WKStringCreateWithUTF8CString(encodingName));
        const Owned address(WKURLCreateWithUTF8CString("https://example.test/t"));
        WKPageLoadData(page, data.Get(), type.Get(), encoding.Get(), address.Get());
    }

    Dom::Document& ShownDocument() const {
        const auto* document = static_cast<const Page*>(page)->loader->ShownDocument();
        Require(document);
        return *document->content.document;
    }

    Settings& ShownSettings() const {
        Require(ShownDocument().settings);
        return *ShownDocument().settings;
    }

    Preferences& OwnPreferences() const { return *const_cast<Preferences*>(static_cast<const Preferences*>(preferences.Get())); }

    Owned context;
    Owned preferences;
    Owned group;
    const void* view;
    const void* page;
};

std::string TextOf(const WtfAbi::String& string) {
    if (!string.impl) return "null";
    const auto view = WtfAbi::ViewOf(string.impl);
    std::string text;
    for (unsigned index = 0; index < view.length; ++index) text += static_cast<char>(WtfAbi::CodeUnitAt(view, index));
    return text;
}

void TestEveryDocumentOfAPageSharesOneObject() {
    Scene scene;
    WKPageSetBackgroundExtendsBeyondPage(scene.page, true);
    scene.Load();
    Settings* const settings = &SettingsOfTheOnlyPage();
    Require(_ZNK7WebCore8Settings15isScriptEnabledEv(settings));
    RunUntilIdle();
    Require(&SettingsOfTheOnlyPage() == settings && settings->refCount == 3);

    std::uint8_t flags[sizeof(kPageFlags)];
    std::memcpy(flags, reinterpret_cast<const std::uint8_t*>(&settings->values) + kFlagsOffset, sizeof(flags));
    flags[sizeof(flags) - 1] &= 0x1f;
    Require(std::ranges::equal(flags, kPageFlags));

    const Dom::Ref<Dom::Document> first(&scene.ShownDocument());
    Require(first->settings == settings && Dom::EnsureTemplateDocument(*first).settings == settings);

    scene.Load("<p>second");
    RunUntilIdle();
    const Dom::Ref<Dom::Document> second(&scene.ShownDocument());
    Require(second.Get() != first.Get() && second->settings == settings);

    scene.LoadText("plain");
    RunUntilIdle();
    Require(&scene.ShownDocument() != second.Get() && scene.ShownDocument().settings == settings);
    Require(settings->refCount == 5);
}

void TestPagesDoNotShareSettings() {
    const Owned preferences(WKPreferencesCreate());
    Scene first(preferences.Get());
    Scene second(preferences.Get(), first.page);
    first.Load();
    second.Load();
    RunUntilIdle();
    Require(&first.ShownSettings() != &second.ShownSettings());
    WKPreferencesSetJavaScriptEnabled(preferences.Get(), false);
    RunUntilIdle();
    Require(!first.ShownSettings().values.scriptEnabled && !second.ShownSettings().values.scriptEnabled);
}

void TestPreferencesBeforeTheFirstLoad() {
    Scene scene;
    WKPreferencesSetWebSecurityEnabled(scene.preferences.Get(), false);
    scene.Load();
    Require(!_ZNK7WebCore8Settings18webSecurityEnabledEv(&SettingsOfTheOnlyPage()));
}

void TestMomentOfAChange() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    Settings& settings = scene.ShownSettings();
    std::string seen;
    std::function<void()> look = [&] { seen += _ZNK7WebCore8Settings15isScriptEnabledEv(&settings) ? "on " : "off "; };
    CallLater(look);
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    CallLater(look);
    look();
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), true);
    CallLater(look);
    RunUntilIdle();
    Require(seen == "on on off on ");
}

void TestOnlyChangesAreSent() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    SettingsValues& values = scene.ShownSettings().values;
    Require(!values.inertAttributeEnabled);
    const auto isSent = [&](const std::function<void(const void*)>& change) {
        values.inertAttributeEnabled = true;
        change(scene.preferences.Get());
        Require(values.inertAttributeEnabled);
        RunUntilIdle();
        return !values.inertAttributeEnabled;
    };
    Require(!isSent([](const void* preferences) { WKPreferencesSetJavaScriptEnabled(preferences, true); }));
    Require(isSent([](const void* preferences) { WKPreferencesSetJavaScriptEnabled(preferences, false); }));
    Require(!isSent([](const void* preferences) { WKPreferencesSetJavaScriptEnabled(preferences, false); }));
    Require(!isSent([](const void* preferences) { WKPreferencesResetAllInternalDebugFeatures(preferences); }));
    values.inertAttributeEnabled = false;
    WKPreferencesEnableAllExperimentalFeatures(scene.preferences.Get());
    RunUntilIdle();
    Require(values.inertAttributeEnabled);
    values.inertAttributeEnabled = false;
    WKPreferencesEnableAllExperimentalFeatures(scene.preferences.Get());
    RunUntilIdle();
    Require(!values.inertAttributeEnabled);
}

void TestNumberOfUpdates() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    Settings& settings = scene.ShownSettings();
    const std::uint32_t references = settings.refCount;
    const auto updatesOf = [&](const std::function<void()>& change) {
        change();
        const std::uint32_t updates = settings.refCount - references;
        RunUntilIdle();
        Require(settings.refCount == references);
        return updates;
    };
    const auto* preferences = scene.preferences.Get();
    const auto enableAll = [&] { WKPreferencesEnableAllExperimentalFeatures(preferences); };
    Require(updatesOf(enableAll) == 1);
    Require(updatesOf(enableAll) == 0);

    const bool isFiltered = settings.values.iceCandidateFilteringEnabled;
    const auto resetAll = [&] { WKPreferencesResetAllInternalDebugFeatures(preferences); };
    Require(updatesOf(resetAll) == 0);
    Require(updatesOf([&] { scene.OwnPreferences().Set(u"ICECandidateFilteringEnabled", !isFiltered); }) == 1);
    Require(settings.values.iceCandidateFilteringEnabled != isFiltered);
    Require(updatesOf(resetAll) == 1);
    Require(settings.values.iceCandidateFilteringEnabled == isFiltered);

    for (const bool isFixed : {true, false}) {
        const auto setFixed = [&] { WKPageSetUseFixedLayout(scene.page, isFixed); };
        Require(updatesOf(setFixed) == 1);
        Require(updatesOf(setFixed) == 0);
        const bool extends = !WKPageBackgroundExtendsBeyondPage(scene.page);
        const auto setExtends = [&] { WKPageSetBackgroundExtendsBeyondPage(scene.page, extends); };
        Require(updatesOf(setExtends) == 1);
        Require(updatesOf(setExtends) == 0);
    }
}

void TestReplacedPreferences() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    const Settings& settings = scene.ShownSettings();
    const std::uint32_t references = settings.refCount;
    WKPageGroupSetPreferences(scene.group.Get(), scene.preferences.Get());
    Require(settings.refCount == references);

    const Owned replacement(WKPreferencesCreate());
    WKPreferencesSetJavaScriptEnabled(replacement.Get(), false);
    WKPageGroupSetPreferences(scene.group.Get(), replacement.Get());
    Require(settings.values.scriptEnabled && settings.refCount == references + 1);
    RunUntilIdle();
    Require(!settings.values.scriptEnabled);

    Scene other(nullptr, nullptr, scene.group.Get());
    other.Load();
    RunUntilIdle();
    WKPageGroupSetPreferences(scene.group.Get(), replacement.Get());
    RunUntilIdle();
    Require(other.ShownSettings().values.scriptEnabled && !settings.values.scriptEnabled);
}

void TestLoadAfterARefusedOne() {
    Scene scene;
    const Owned refusedEncoding(WKStringCreateWithUTF8CString("iso-2022-kr"));
    WKPreferencesSetDefaultTextEncodingName(scene.preferences.Get(), refusedEncoding.Get());
    bool isRefused = false;
    try {
        scene.LoadText("text", "unknown", "text/html");
    } catch (const std::exception&) {
        isRefused = true;
    }
    Require(isRefused);

    const Owned encoding(WKStringCreateWithUTF8CString("utf-8"));
    WKPreferencesSetDefaultTextEncodingName(scene.preferences.Get(), encoding.Get());
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    WKPageSetUseFixedLayout(scene.page, true);
    scene.Load();
    RunUntilIdle();
    const SettingsValues& values = scene.ShownSettings().values;
    Require(!values.scriptEnabled && values.fixedElementsLayoutRelativeToFrame && TextOf(values.defaultTextEncodingName) == "utf-8");
}

void TestHeldDocumentOutlivesItsPage() {
    for (const bool closes : {true, false}) {
        const Scene neighbour;
        neighbour.Load();
        RunUntilIdle();
        Scene scene(nullptr, neighbour.page);
        scene.Load();
        RunUntilIdle();
        const Dom::Ref<Dom::Document> document(&scene.ShownDocument());
        const WebCoreAbi::SettingsHandle settings = WebCoreAbi::ShareSettings(*document->settings);
        WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
        WKPageSetUseFixedLayout(scene.page, true);
        if (closes) WKPageClose(scene.page);
        else scene.Release();
        Require(_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings));
        RunUntilIdle();
        Require(document->settings == settings.get());
        Require(!_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings) && settings->values.fixedElementsLayoutRelativeToFrame);
        WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), true);
        RunUntilIdle();
        Require(!_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings));
        if (closes) {
            const bool extends = settings->values.backgroundShouldExtendBeyondPage;
            WKPageSetUseFixedLayout(scene.page, false);
            WKPageSetBackgroundExtendsBeyondPage(scene.page, !extends);
            RunUntilIdle();
            Require(settings->values.fixedElementsLayoutRelativeToFrame && settings->values.backgroundShouldExtendBeyondPage == extends);
        }
        scene.Release();
        RunUntilIdle();
        Require(document->settings == settings.get() && settings->refCount == 3);
    }
    Require(DocumentsOfProgram().empty());
}

void TestLastReference() {
    Dom::Ref<Dom::Document> document;
    {
        Scene scene;
        scene.Load();
        RunUntilIdle();
        document = Dom::Ref<Dom::Document>(&scene.ShownDocument());
    }
    RunUntilIdle();
    Require(document->settings->refCount == 2);
    const WebCoreAbi::SettingsHandle settings = WebCoreAbi::ShareSettings(*document->settings);
    document = nullptr;
    Require(settings->refCount == 1);
}

std::size_t AllocationsAfterSomePages() {
    for (int count = 0; count < 3; ++count) {
        Scene scene;
        scene.OwnPreferences().Set(u"StandardFontFamily", Preferences::StringValue(u"A family of its own"));
        scene.Load();
        WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
        RunUntilIdle();
    }
    return InspectorTest::LibraryAllocationCount();
}

void TestPagesFreeTheirSettings() {
    AllocationsAfterSomePages();
    const std::size_t allocations = AllocationsAfterSomePages();
    Require(AllocationsAfterSomePages() == allocations);
}

void TestTerminatedProcess() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    const Dom::Ref<Dom::Document> document(&scene.ShownDocument());
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    WKPageTerminate(scene.page);
    RunUntilIdle();
    Require(_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings) && document->settings->refCount == 2);
    scene.Load();
    RunUntilIdle();
    Require(&scene.ShownSettings() != document->settings && !scene.ShownSettings().values.scriptEnabled);
    Require(_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings));
}

void TestStartOfAPage(bool backgroundExtendsBeyondPage) {
    Scene scene;
    WKPageSetBackgroundExtendsBeyondPage(scene.page, backgroundExtendsBeyondPage);
    WKPageSetUseFixedLayout(scene.page, true);
    WKPreferencesSetMediaControlsScaleWithPageZoom(scene.preferences.Get(), true);
    scene.Load();
    RunUntilIdle();
    const SettingsValues& values = scene.ShownSettings().values;
    Require(values.backForwardCacheExpirationInterval.m_value == std::numeric_limits<double>::infinity());
    Require(values.cursorNavigationEnabled && values.mediaEnabled && !values.mediaControlsScaleWithPageZoom);
    Require(values.backgroundShouldExtendBeyondPage == backgroundExtendsBeyondPage && values.fixedElementsLayoutRelativeToFrame);

    WKPageSetBackgroundExtendsBeyondPage(scene.page, !backgroundExtendsBeyondPage);
    WKPageSetUseFixedLayout(scene.page, false);
    Require(values.backgroundShouldExtendBeyondPage == backgroundExtendsBeyondPage && values.fixedElementsLayoutRelativeToFrame);
    RunUntilIdle();
    Require(values.backgroundShouldExtendBeyondPage == !backgroundExtendsBeyondPage && !values.fixedElementsLayoutRelativeToFrame);

    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    RunUntilIdle();
    Require(values.mediaControlsScaleWithPageZoom && values.cursorNavigationEnabled && values.backgroundShouldExtendBeyondPage == !backgroundExtendsBeyondPage);
    Require(values.backForwardCacheExpirationInterval.m_value == std::numeric_limits<double>::infinity());
}

void TestScrollingAndCompositing() {
    for (const bool startsThreaded : {false, true}) {
        Scene scene;
        Preferences& preferences = scene.OwnPreferences();
        preferences.Set(u"ThreadedScrollingEnabled", startsThreaded);
        preferences.Set(u"AsyncFrameScrollingEnabled", true);
        preferences.Set(u"AsyncOverflowScrollingEnabled", true);
        preferences.Set(u"ForceCompositingMode", !startsThreaded);
        preferences.Set(u"AcceleratedCompositingEnabled", startsThreaded);
        scene.Load();
        RunUntilIdle();
        const SettingsValues& values = scene.ShownSettings().values;
        const auto isAsync = [&] { return values.asyncFrameScrollingEnabled && values.asyncOverflowScrollingEnabled; };
        Require(isAsync() == startsThreaded);
        Require(values.forceCompositingMode != startsThreaded && values.acceleratedCompositingForFixedPositionEnabled == startsThreaded);
        preferences.Set(u"ThreadedScrollingEnabled", !startsThreaded);
        preferences.Set(u"ForceCompositingMode", startsThreaded);
        preferences.Set(u"AcceleratedCompositingEnabled", !startsThreaded);
        RunUntilIdle();
        Require(isAsync() == startsThreaded);
        Require(values.forceCompositingMode == startsThreaded && values.acceleratedCompositingForFixedPositionEnabled != startsThreaded);
    }
}

void TestFontFamilies() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    Settings& settings = scene.ShownSettings();
    const struct {
        decltype(&_ZNK7WebCore12SettingsBase18standardFontFamilyE11UScriptCode) family;
        const char16_t* key;
        const char* name;
    } families[] = {
        {_ZNK7WebCore12SettingsBase18standardFontFamilyE11UScriptCode, u"StandardFontFamily", "Times"},
        {_ZNK7WebCore12SettingsBase15serifFontFamilyE11UScriptCode, u"SerifFontFamily", "Times"},
        {_ZNK7WebCore12SettingsBase15fixedFontFamilyE11UScriptCode, u"FixedFontFamily", "Courier New"},
        {_ZNK7WebCore12SettingsBase19sansSerifFontFamilyE11UScriptCode, u"SansSerifFontFamily", "Helvetica"},
        {_ZNK7WebCore12SettingsBase17cursiveFontFamilyE11UScriptCode, u"CursiveFontFamily", "Comic Sans MS"},
        {_ZNK7WebCore12SettingsBase17fantasyFontFamilyE11UScriptCode, u"FantasyFontFamily", "Impact"},
        {_ZNK7WebCore12SettingsBase20pictographFontFamilyE11UScriptCode, u"PictographFontFamily", "Times"},
    };
    for (const auto& [family, key, name] : families) {
        Require(TextOf(family(&settings, kCommonScript)) == name);
        Require(TextOf(family(&settings, kLatinScript)) == name);
        scene.OwnPreferences().Set(key, Preferences::StringValue(u"Changed"));
        RunUntilIdle();
        for (const auto& other : families) Require((TextOf(other.family(&settings, kCommonScript)) == "Changed") == (other.key == key));
        scene.OwnPreferences().Set(key, Preferences::StringValue(std::u16string(name, name + std::strlen(name))));
        RunUntilIdle();
    }

    const auto& map = settings.values.fontGenericFamilies.standardFontFamilyMap;
    const auto setStandard = [&](const char* name) {
        const Owned text(WKStringCreateWithUTF8CString(name));
        WKPreferencesSetStandardFontFamily(scene.preferences.Get(), text.Get());
        RunUntilIdle();
    };
    const auto* before = map.Find(kCommonScript)->value.impl;
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    RunUntilIdle();
    Require(map.Find(kCommonScript)->value.impl == before);
    setStandard("Arial");
    Require(TextOf(_ZNK7WebCore12SettingsBase18standardFontFamilyE11UScriptCode(&settings, kCommonScript)) == "Arial" && map.KeyCount() == 1);
    setStandard("");
    Require(map.KeyCount() == 0 && map.DeletedCount() == 1 && !map.Find(kCommonScript));
    setStandard("Times");
    Require(TextOf(_ZNK7WebCore12SettingsBase18standardFontFamilyE11UScriptCode(&settings, kCommonScript)) == "Times");
}

void TestCopyOfThePreferences() {
    Scene scene;
    scene.OwnPreferences().Set(u"ShouldRestrictBaseURLSchemes", false);
    scene.Load();
    RunUntilIdle();
    Require(!scene.ShownSettings().values.shouldRestrictBaseURLSchemes);
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    RunUntilIdle();
    Require(!scene.ShownSettings().values.shouldRestrictBaseURLSchemes);
}

void TestOtherWebKits() {
    for (const std::uint32_t version : {0x03200001u, 0x05000001u, 0x05ffffffu, 0x09000000u, 0x10000000u}) {
        ProgramSdkVersion::Set(version);
        Scene scene;
        scene.Load();
        RunUntilIdle();
        Require(!scene.ShownDocument().settings && !Dom::EnsureTemplateDocument(scene.ShownDocument()).settings);
        WKPreferencesSetWebSecurityEnabled(scene.preferences.Get(), false);
        WKPageSetBackgroundExtendsBeyondPage(scene.page, !WKPageBackgroundExtendsBeyondPage(scene.page));
        WKPageSetUseFixedLayout(scene.page, true);
        RunUntilIdle();
        scene.Release();
        RunUntilIdle();
    }
    ProgramSdkVersion::Set(0x06000000u);
    Require(DocumentsOfProgram().empty());
}

}

int main() {
    Require(InspectorTest::CountLibraryHeap());
    for (const std::uint32_t version : {0u, 0x06000000u, 0x08600001u}) {
        ProgramSdkVersion::Set(version);
        TestEveryDocumentOfAPageSharesOneObject();
        TestPagesDoNotShareSettings();
        TestPreferencesBeforeTheFirstLoad();
        TestMomentOfAChange();
        TestOnlyChangesAreSent();
        TestNumberOfUpdates();
        TestReplacedPreferences();
        TestLoadAfterARefusedOne();
        TestHeldDocumentOutlivesItsPage();
        TestLastReference();
        TestPagesFreeTheirSettings();
        TestTerminatedProcess();
        TestStartOfAPage(false);
        TestStartOfAPage(true);
        TestScrollingAndCompositing();
        TestFontFamilies();
        TestCopyOfThePreferences();
        RunUntilIdle();
        Require(DocumentsOfProgram().empty());
    }
    TestOtherWebKits();
}
