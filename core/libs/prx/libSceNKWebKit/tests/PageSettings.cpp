#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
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
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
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

void TestChangeBehindAMoveInTheList() {
    struct Watched {
        const Settings* settings;
        std::string seen;
        void Look() { seen += _ZNK7WebCore8Settings15isScriptEnabledEv(settings) ? "on " : "off "; }
    } watched{};
    Scene scene;
    for (const auto* item : {"https://example.test/x", "https://example.test/y"}) {
        const Owned text(WKStringCreateWithUTF8CString(kHtml));
        const Owned base(WKURLCreateWithUTF8CString("https://example.test/"));
        const Owned address(WKURLCreateWithUTF8CString(item));
        WKPageLoadAlternateHTMLString(scene.page, text.Get(), base.Get(), address.Get());
        RunUntilIdle();
    }
    watched.settings = &scene.ShownSettings();
    WKPageNavigationClientV3 decisions{};
    decisions.base.version = 3;
    decisions.decidePolicyForNavigationAction = [](const void*, const void*, const void* listener, const void*, const void*) APS5_VABI { WKFramePolicyListenerIgnore(listener); };
    WKPageSetPageNavigationClient(scene.page, &decisions.base);
    WKPageLoaderClientV6 client{};
    client.base = {6, &watched};
    client.didChangeBackForwardList = [](const void* page, const void*, const void*, const void* clientInfo) APS5_VABI {
        WKPageSetPageLoaderClient(page, nullptr);
        for (int turn = 0; turn < 10; ++turn) {
            WKRunLoopCallOnMainThread([](void*) APS5_VABI { WKRunLoopStopMain(); }, nullptr);
            WKRunLoopRunMain();
        }
        const_cast<Watched*>(static_cast<const Watched*>(clientInfo))->Look();
    };
    WKPageSetPageLoaderClient(scene.page, &client.base);
    WKPageGoBack(scene.page);
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    RunUntilIdle();
    watched.Look();
    Require(watched.seen == "on off ");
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

void TestWhatSendsAnUpdate() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    SettingsValues& values = scene.ShownSettings().values;
    Require(values.authorAndUserStylesEnabled);
    const auto sendsPreferences = [&](const std::function<void()>& change) {
        values.authorAndUserStylesEnabled = false;
        change();
        Require(!values.authorAndUserStylesEnabled);
        RunUntilIdle();
        const bool isSent = values.authorAndUserStylesEnabled;
        values.authorAndUserStylesEnabled = true;
        return isSent;
    };
    const auto* preferences = scene.preferences.Get();
    const auto enableAll = [&] { WKPreferencesEnableAllExperimentalFeatures(preferences); };
    Require(sendsPreferences(enableAll) && !sendsPreferences(enableAll));

    const bool isFiltered = values.iceCandidateFilteringEnabled;
    const auto resetAll = [&] { WKPreferencesResetAllInternalDebugFeatures(preferences); };
    Require(!sendsPreferences(resetAll));
    Require(sendsPreferences([&] { scene.OwnPreferences().Set(u"ICECandidateFilteringEnabled", !isFiltered); }));
    Require(values.iceCandidateFilteringEnabled != isFiltered);
    Require(sendsPreferences(resetAll));
    Require(values.iceCandidateFilteringEnabled == isFiltered);

    for (const bool isFixed : {true, false}) {
        for (const bool isSent : {true, false}) {
            values.fixedElementsLayoutRelativeToFrame = !isFixed;
            Require(!sendsPreferences([&] { WKPageSetUseFixedLayout(scene.page, isFixed); }));
            Require((values.fixedElementsLayoutRelativeToFrame == isFixed) == isSent);
        }
        const bool extends = !WKPageBackgroundExtendsBeyondPage(scene.page);
        for (const bool isSent : {true, false}) {
            values.backgroundShouldExtendBeyondPage = !extends;
            Require(!sendsPreferences([&] { WKPageSetBackgroundExtendsBeyondPage(scene.page, extends); }));
            Require((values.backgroundShouldExtendBeyondPage == extends) == isSent);
        }
    }
}

void TestReplacedPreferences() {
    Scene scene;
    scene.Load();
    RunUntilIdle();
    const Settings& settings = scene.ShownSettings();

    const Owned replacement(WKPreferencesCreate());
    WKPreferencesSetJavaScriptEnabled(replacement.Get(), false);
    WKPageGroupSetPreferences(scene.group.Get(), replacement.Get());
    Require(settings.values.scriptEnabled);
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

void TestChangeBeforeAClose() {
    for (const bool isOnAnotherThread : {false, true}) {
        const Scene scene;
        scene.Load();
        RunUntilIdle();
        const Dom::Ref<Dom::Document> document(&scene.ShownDocument());
        const auto leave = [&scene] {
            scene.Load();
            WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
            WKPageClose(scene.page);
        };
        if (isOnAnotherThread) std::thread(leave).join();
        else leave();
        Require(_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings));
        RunUntilIdle();
        Require(!_ZNK7WebCore8Settings15isScriptEnabledEv(document->settings));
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

bool CountsLibraryHeap() {
#ifdef _WIN32
    Require(InspectorTest::CountLibraryHeap());
    return true;
#else
    std::puts("skipped: only the Windows test counts the memory that pages leave behind");
    return false;
#endif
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
    WKPageSetUseFixedLayout(scene.page, true);
    WKPageTerminate(scene.page);
    WKPageSetUseFixedLayout(scene.page, false);
    scene.Load();
    RunUntilIdle();
    Require(!scene.ShownSettings().values.fixedElementsLayoutRelativeToFrame);
}

void OnAnotherThread(const std::function<void()>& call) { std::thread(call).join(); }

std::string TextOf(const Settings& settings) {
    const SettingsValues& values = settings.values;
    return std::string(values.scriptEnabled ? "script " : "") + (values.fixedElementsLayoutRelativeToFrame ? "fixed " : "") + (values.backgroundShouldExtendBeyondPage ? "extends " : "")
        + std::to_string(settings.refCount) + " " + TextOf(_ZNK7WebCore12SettingsBase18standardFontFamilyE11UScriptCode(&settings, kCommonScript));
}

void TestCallsFromAnotherThread() {
    static constexpr auto change = [](const void* clientInfo) {
        const auto& scene = *static_cast<const Scene*>(clientInfo);
        WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
        WKPageSetUseFixedLayout(scene.page, true);
        WKPageSetBackgroundExtendsBeyondPage(scene.page, true);
        scene.OwnPreferences().Set(u"StandardFontFamily", Preferences::StringValue(u"A family of its own"));
    };
    struct Client {
        static void APS5_VABI DidChange(const void* clientInfo) { change(clientInfo); }
    };
    const std::function<void(Scene&)> calls[] = {
        [](Scene& scene) { change(&scene); scene.Load(); },
        [](Scene& scene) { scene.Load(); change(&scene); },
        [](Scene& scene) {
            WKPageStateClientV0 client{};
            client.base = {0, &scene};
            client.didChangeIsLoading = &Client::DidChange;
            WKPageSetPageStateClient(scene.page, &client.base);
            scene.Load();
            WKPageSetPageStateClient(scene.page, nullptr);
        },
        [](Scene& scene) { change(&scene); WKPageTerminate(scene.page); scene.Load(); },
    };
    for (const bool isLoaded : {false, true}) {
        for (const auto& call : calls) {
            Scene expected, scene;
            if (isLoaded) {
                expected.Load();
                scene.Load();
            }
            RunUntilIdle();
            OnAnotherThread([&] { call(scene); });
            call(expected);
            RunUntilIdle();
            Require(TextOf(scene.ShownSettings()) == TextOf(expected.ShownSettings()));
            Require(!scene.ShownSettings().values.scriptEnabled && scene.ShownSettings().values.fixedElementsLayoutRelativeToFrame);
        }
    }
    for (const bool terminates : {true, false}) {
        Scene scene;
        scene.Load();
        RunUntilIdle();
        const Dom::Ref<Dom::Document> document(&scene.ShownDocument());
        const std::uint32_t references = document->settings->refCount;
        OnAnotherThread([&] {
            if (terminates) WKPageTerminate(scene.page);
            else scene.Release();
        });
        Require(document->settings->refCount == references);
        RunUntilIdle();
        Require(document->settings->refCount == 2);
    }
    {
        Scene scene;
        scene.Load();
        RunUntilIdle();
        const Dom::Ref<Dom::Document> document(&scene.ShownDocument());
        WKPageClose(scene.page);
        RunUntilIdle();
        const std::uint32_t references = document->settings->refCount;
        OnAnotherThread([&] { scene.Release(); });
        Require(document->settings->refCount == references);
        RunUntilIdle();
        Require(document->settings->refCount == references - 1);
    }
}

constexpr const char* kLaterHtml = "<title>later</title><p>text";

const Settings* CommonSettings() {
    if (ProgramWebKitVersion() != WebKitVersion::V613) return nullptr;
    const auto documents = DocumentsOfProgram();
    Require(!documents.empty() && std::ranges::all_of(documents, [&](const auto* document) { return document->settings == documents.front()->settings; }));
    return documents.front()->settings;
}

void RequireLiveSettings(const Scene& scene) {
    const auto* settings = scene.ShownDocument().settings;
    if (ProgramWebKitVersion() != WebKitVersion::V613) return Require(!settings);
    Require(settings);
    for (const bool isEnabled : {false, true}) {
        WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), isEnabled);
        WKPageSetUseFixedLayout(scene.page, isEnabled);
        RunUntilIdle();
        Require(scene.ShownDocument().settings == settings && settings->values.scriptEnabled == isEnabled && settings->values.fixedElementsLayoutRelativeToFrame == isEnabled);
    }
}

void RequireLater(const Scene& scene) {
    const auto* shown = static_cast<const Page*>(scene.page)->loader->ShownDocument();
    Require(shown && shown->content.title == u"later");
}

struct DocumentsAtEveryDecision {
    std::size_t decisions = 0;
    std::vector<const Settings*> settings;

    explicit DocumentsAtEveryDecision(const Scene& scene) {
        WKPageNavigationClientV3 client{};
        client.base = {3, this};
        client.decidePolicyForNavigationAction = &Decide;
        WKPageSetPageNavigationClient(scene.page, &client.base);
    }

    static void APS5_VABI Decide(const void*, const void*, const void* listener, const void*, const void* clientInfo) {
        auto& self = *static_cast<DocumentsAtEveryDecision*>(const_cast<void*>(clientInfo));
        ++self.decisions;
        self.settings.push_back(CommonSettings());
        WKFramePolicyListenerUse(listener);
    }
};

void TestLoadsOfTwoThreads() {
    const bool hasSettings = ProgramWebKitVersion() == WebKitVersion::V613;
    for (const bool changesBetween : {false, true}) {
        Scene scene;
        DocumentsAtEveryDecision seen(scene);
        WKPageSetUseFixedLayout(scene.page, true);
        OnAnotherThread([&] {
            scene.Load();
            if (changesBetween) WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
        });
        scene.Load(kLaterHtml);
        const auto* settings = CommonSettings();
        Require((settings != nullptr) == hasSettings);
        if (hasSettings) Require(settings->values.scriptEnabled && settings->values.fixedElementsLayoutRelativeToFrame);
        RunUntilIdle();
        RequireLater(scene);
        Require(seen.decisions == 2 && std::ranges::all_of(seen.settings, [&](const auto* object) { return object == settings; }));
        Require(scene.ShownDocument().settings == settings && (!hasSettings || settings->values.scriptEnabled == !changesBetween));
        RequireLiveSettings(scene);
    }
}

void TestReloadBeforeTheEndOfTheOldProcess() {
    for (const bool changesBefore : {false, true}) {
        Scene scene;
        scene.Load();
        RunUntilIdle();
        const Dom::Ref<Dom::Document> old(&scene.ShownDocument());
        OnAnotherThread([&] {
            if (changesBefore) WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
            WKPageTerminate(scene.page);
        });
        Require(!old->settings || old->settings->refCount == 3);
        scene.Load(kLaterHtml);
        WKPageSetUseFixedLayout(scene.page, true);
        RunUntilIdle();
        RequireLater(scene);
        if (old->settings) {
            const auto& values = scene.ShownSettings().values;
            Require(&scene.ShownSettings() != old->settings && values.scriptEnabled == !changesBefore && values.fixedElementsLayoutRelativeToFrame);
            Require(old->settings->values.scriptEnabled && !old->settings->values.fixedElementsLayoutRelativeToFrame && old->settings->refCount == 2);
        }
        RequireLiveSettings(scene);
    }
}

void TestReloadBeforeTheStartOfTheOldProcess() {
    Scene scene;
    OnAnotherThread([&] { scene.Load(); });
    WKPageTerminate(scene.page);
    WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
    WKPageSetUseFixedLayout(scene.page, true);
    scene.Load(kLaterHtml);
    RunUntilIdle();
    RequireLater(scene);
    const auto* settings = scene.ShownDocument().settings;
    Require(!settings || (!settings->values.scriptEnabled && settings->values.fixedElementsLayoutRelativeToFrame));
    RequireLiveSettings(scene);
}

void TestPagesOfOneProcess() {
    Scene first;
    first.Load();
    RunUntilIdle();
    std::unique_ptr<Scene> second;
    OnAnotherThread([&] { second = std::make_unique<Scene>(nullptr, first.page); });
    second->Load(kLaterHtml);
    if (ProgramWebKitVersion() == WebKitVersion::V613) Require(std::ranges::all_of(DocumentsOfProgram(), [](const auto* document) { return document->settings != nullptr; }));
    RunUntilIdle();
    RequireLater(*second);
    RequireLiveSettings(first);
    RequireLiveSettings(*second);

    OnAnotherThread([&] { WKPageTerminate(first.page); });
    second->Load(kLaterHtml);
    first.Load(kLaterHtml);
    RunUntilIdle();
    RequireLater(first);
    RequireLater(*second);
    Require(!first.ShownDocument().settings || first.ShownDocument().settings != second->ShownDocument().settings);
    RequireLiveSettings(first);
    RequireLiveSettings(*second);
}

void TestReloadInsideALaunch() {
    struct Client {
        const Scene* scene;
        std::size_t swaps = 0;

        static void APS5_VABI DidSwap(const void* clientInfo) {
            auto& client = *static_cast<Client*>(const_cast<void*>(clientInfo));
            if (++client.swaps != 1) return;
            WKPageTerminate(client.scene->page);
            client.scene->Load();
        }
    };
    Scene scene;
    Client swapped{&scene};
    WKPageStateClientV0 client{};
    client.base = {0, &swapped};
    client.didSwapWebProcesses = &Client::DidSwap;
    WKPageSetPageStateClient(scene.page, &client.base);
    scene.Load(kLaterHtml);
    RunUntilIdle();
    WKPageSetPageStateClient(scene.page, nullptr);
    Require(swapped.swaps == 2);
    RequireLater(scene);
    RequireLiveSettings(scene);
}

void TestChangeInsideALaunch() {
    const Scene related;
    const Scene scene(nullptr, related.page);
    struct Client {
        static void APS5_VABI DidSwap(const void* clientInfo) { WKPageSetUseFixedLayout(static_cast<const Scene*>(clientInfo)->page, true); }
    };
    WKPageStateClientV0 client{};
    client.base = {0, &scene};
    client.didSwapWebProcesses = &Client::DidSwap;
    WKPageTerminate(related.page);
    WKPageSetPageStateClient(related.page, &client.base);
    scene.Load(kLaterHtml);
    WKPageSetPageStateClient(related.page, nullptr);
    const auto* settings = CommonSettings();
    Require(static_cast<const Page*>(scene.page)->useFixedLayout && (!settings || settings->values.fixedElementsLayoutRelativeToFrame));
    RunUntilIdle();
    RequireLater(scene);
    Require(scene.ShownDocument().settings == settings);
    RequireLiveSettings(scene);
}

std::size_t BlocksOfTheSizeOfSettings() {
#ifdef _WIN32
    void* const settings = _ZN3WTF10fastMallocEm(sizeof(Settings));
    std::size_t count;
    {
        const std::lock_guard lock(InspectorTest::libraryHeapMutex);
        const auto size = std::prev(InspectorTest::libraryAllocations.upper_bound(settings))->second;
        count = static_cast<std::size_t>(std::ranges::count(InspectorTest::libraryAllocations, size, [](const auto& allocation) { return allocation.second; }));
    }
    _ZN3WTF8fastFreeEPv(settings);
    return count;
#else
    return 0;
#endif
}

void TestMainRunLoopMakesTheSettings() {
    void (*const loads[])(const Scene& scene) = {
        [](const Scene& scene) { scene.Load(); },
        [](const Scene& scene) { WKPageLoadURL(scene.page, Owned(WKURLCreateWithUTF8CString("about:blank")).Get()); },
    };
    for (const auto load : loads) {
        const Scene scene;
        const std::size_t count = BlocksOfTheSizeOfSettings();
        OnAnotherThread([&] { load(scene); });
        Require(BlocksOfTheSizeOfSettings() == count);
        RunUntilIdle();
        Require(BlocksOfTheSizeOfSettings() > count);
    }
}

void TestLaunchesOfTwoThreads() {
    TestLoadsOfTwoThreads();
    TestReloadBeforeTheEndOfTheOldProcess();
    TestReloadBeforeTheStartOfTheOldProcess();
    TestPagesOfOneProcess();
    TestReloadInsideALaunch();
    TestChangeInsideALaunch();
}

void TestBackgroundOfANewPage() {
    Scene scene;
    Require(WKPageBackgroundExtendsBeyondPage(scene.page));
    scene.Load();
    RunUntilIdle();
    Require(scene.ShownSettings().values.backgroundShouldExtendBeyondPage);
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
        const auto isAsync = [&] { return scene.ShownSettings().values.asyncFrameScrollingEnabled && scene.ShownSettings().values.asyncOverflowScrollingEnabled; };
        Require(isAsync() == startsThreaded);
        Require(values.forceCompositingMode != startsThreaded && values.acceleratedCompositingForFixedPositionEnabled == startsThreaded);
        preferences.Set(u"ThreadedScrollingEnabled", !startsThreaded);
        preferences.Set(u"ForceCompositingMode", startsThreaded);
        preferences.Set(u"AcceleratedCompositingEnabled", !startsThreaded);
        RunUntilIdle();
        Require(isAsync() == startsThreaded);
        Require(values.forceCompositingMode == startsThreaded && values.acceleratedCompositingForFixedPositionEnabled != startsThreaded);

        WKPageTerminate(scene.page);
        scene.Load();
        RunUntilIdle();
        Require(isAsync() != startsThreaded);
        WKPreferencesSetJavaScriptEnabled(scene.preferences.Get(), false);
        RunUntilIdle();
        Require(!scene.ShownSettings().values.scriptEnabled && isAsync() != startsThreaded);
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
        TestLaunchesOfTwoThreads();
    }
    ProgramSdkVersion::Set(0);
    Require(DocumentsOfProgram().empty());
}

}

int main() {
    const bool countsLibraryHeap = CountsLibraryHeap();
    for (const std::uint32_t version : {0u, 0x06000000u, 0x08600001u}) {
        ProgramSdkVersion::Set(version);
        TestEveryDocumentOfAPageSharesOneObject();
        TestPagesDoNotShareSettings();
        TestPreferencesBeforeTheFirstLoad();
        TestMomentOfAChange();
        TestChangeBehindAMoveInTheList();
        TestOnlyChangesAreSent();
        TestWhatSendsAnUpdate();
        TestReplacedPreferences();
        TestLoadAfterARefusedOne();
        TestHeldDocumentOutlivesItsPage();
        TestChangeBeforeAClose();
        TestLastReference();
        if (countsLibraryHeap) {
            TestPagesFreeTheirSettings();
            TestMainRunLoopMakesTheSettings();
        }
        TestTerminatedProcess();
        TestCallsFromAnotherThread();
        TestLaunchesOfTwoThreads();
        TestBackgroundOfANewPage();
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
