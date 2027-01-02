#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <optional>

namespace {

using namespace PageLoadServer;
using NKWebKit::Dom::Document;
using NKWebKit::Dom::Ref;
using NKWebKit::WebCoreAbi::Settings;

bool HasSettings() { return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V613; }

const void* PreferencesOf(const Scene& scene) { return WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)); }

Document& DocumentOf(const Scene& scene) {
    const auto* shown = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument();
    Require(shown && shown->content.document);
    return *shown->content.document;
}

Settings* SettingsOf(const Scene& scene) {
    auto* const settings = DocumentOf(scene).settings;
    Require((settings != nullptr) == HasSettings());
    return settings;
}

std::string ValuesOf(const Settings* settings) {
    if (!settings) return "none";
    return std::string(settings->values.scriptEnabled ? "script" : "no script") + (settings->values.fixedElementsLayoutRelativeToFrame ? " fixed" : "");
}

std::string Expected(std::string_view values) { return HasSettings() ? std::string(values) : "none"; }

void ShowText(NetworkScene& scene) {
    const Owned text(WKStringCreateWithUTF8CString("<title>Text</title>")), address(WKURLCreateWithUTF8CString("http://text.test/"));
    WKPageLoadHTMLString(scene.page, text.Get(), address.Get());
    scene.RunUntil({"\nfinish"});
    scene.Take();
}

void RunUntilNoAnswerWaits() {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (server->waitingAnswers != 0) {
        Require(std::chrono::steady_clock::now() < end);
        RunUntilIdle();
        std::this_thread::sleep_for(1ms);
    }
    RunUntilIdle();
}

void SendRestUntil(NetworkScene& scene, const char* event) {
    for (int tries = 0; tries < 100 && scene.events.find(event) == std::string::npos; ++tries) {
        server->SendRest();
        RunUntilIdle();
    }
    RequirePart(scene.events, event);
}

void TestOneObjectForEveryPage() {
    server->Serve("cut", {PartOf("<title>Cut</title>x", false)});
    server->Serve("gone", {{}});
    void (*const loads[])(NetworkScene& scene) = {
        [](NetworkScene& scene) { scene.LoadURL("a.html"); },
        [](NetworkScene& scene) { scene.LoadURL("moved"); },
        [](NetworkScene& scene) { scene.LoadURL("cut"); },
        [](NetworkScene& scene) { scene.LoadURL("about:blank"); },
        [](NetworkScene& scene) { scene.LoadURL("gone"); },
        [](NetworkScene& scene) { scene.Load("file:///page/a.html"); },
        [](NetworkScene& scene) { scene.Load("file:///page/none.html"); },
    };
    for (const auto load : loads) {
        NetworkScene scene;
        WKPageSetUseFixedLayout(scene.page, true);
        for (int count = 0; count < 2; ++count) {
            load(scene);
            scene.RunUntil({"\nfinish", "\nbroken"});
            scene.Take();
            const Ref<Document> loaded(&DocumentOf(scene));
            auto* const settings = SettingsOf(scene);
            RequireText(ValuesOf(settings), Expected("script fixed"));
            Require(NKWebKit::Dom::EnsureTemplateDocument(*loaded).settings == settings);
            ShowText(scene);
            Require(&DocumentOf(scene) != loaded.Get() && SettingsOf(scene) == settings);
        }
    }
}

void TestChangesOnTheWay() {
    const auto text = PageOf("<title>Late</title><p>x").text;
    const auto body = text.find("<p>x");
    server->Serve("late", {{"", false, text}});
    server->Serve("half", {{text.substr(0, body), false, text.substr(body)}});
    for (const bool hasFirstBytes : {false, true}) {
        NetworkScene scene;
        scene.LoadURL(hasFirstBytes ? "half" : "late");
        scene.RunUntil({hasFirstBytes ? "\ncommit" : "\nstart"});
        std::optional<Ref<Document>> first;
        if (hasFirstBytes) {
            first.emplace(&DocumentOf(scene));
            RequireText(ValuesOf(SettingsOf(scene)), Expected("script"));
        }
        WKPreferencesSetJavaScriptEnabled(PreferencesOf(scene), false);
        WKPageSetUseFixedLayout(scene.page, true);
        RunUntilIdle();
        if (hasFirstBytes) RequireText(ValuesOf(SettingsOf(scene)), Expected("no script fixed"));
        SendRestUntil(scene, "\nfinish");
        RequireText(TitleOf(scene), "Late");
        auto* const settings = SettingsOf(scene);
        RequireText(ValuesOf(settings), Expected("no script fixed"));
        if (first) Require((*first)->settings == settings);
        WKPreferencesSetJavaScriptEnabled(PreferencesOf(scene), true);
        RunUntilIdle();
        RequireText(ValuesOf(settings), Expected("script fixed"));
    }
}

void TestLoadsOfAnotherThread() {
    void (*const loads[])(NetworkScene& scene) = {
        [](NetworkScene& scene) { scene.LoadURL("a.html"); },
        [](NetworkScene& scene) { scene.Load("file:///page/a.html"); },
        [](NetworkScene& scene) { scene.Load("file:///page/none.html"); },
    };
    for (const auto load : loads) {
        NetworkScene scene;
        std::thread([&] {
            WKPageSetUseFixedLayout(scene.page, true);
            load(scene);
            WKPreferencesSetJavaScriptEnabled(PreferencesOf(scene), false);
        }).join();
        scene.RunUntil({"\nfinish"});
        scene.Take();
        auto* const settings = SettingsOf(scene);
        RequireText(ValuesOf(settings), Expected("no script fixed"));
        ShowText(scene);
        Require(SettingsOf(scene) == settings);
    }
}

void TestLoadAfterTheEndOfTheProcess() {
    void (*const loads[])(NetworkScene& scene) = {
        [](NetworkScene& scene) { scene.LoadURL("b.html"); },
        [](NetworkScene& scene) { scene.Load("file:///page/in/b.html"); },
    };
    for (const auto load : loads) {
        NetworkScene scene;
        scene.RunURL("a.html");
        const Ref<Document> old(&DocumentOf(scene));
        WKPageTerminate(scene.page);
        WKPreferencesSetJavaScriptEnabled(PreferencesOf(scene), false);
        WKPageSetUseFixedLayout(scene.page, true);
        load(scene);
        scene.RunUntil({"\nfinish"});
        RequireText(TitleOf(scene), "B");
        RequireText(ValuesOf(SettingsOf(scene)), Expected("no script fixed"));
        RequireText(ValuesOf(old->settings), Expected("script"));
        Require(!HasSettings() || (SettingsOf(scene) != old->settings && old->settings->refCount == 1));
    }
}

void TestReloadsAndListItems() {
    NetworkScene scene;
    const auto go = [&scene](int offset) {
        const Ref<Document> last(&DocumentOf(scene));
        WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), offset));
        scene.Wait();
        Require(&DocumentOf(scene) != last.Get() && last->settings == DocumentOf(scene).settings);
    };
    scene.Run("file:///page/a.html");
    auto* const first = SettingsOf(scene);
    scene.Reload();
    Require(SettingsOf(scene) == first);
    scene.RunURL("moved");
    scene.Reload();
    Require(SettingsOf(scene) == first);

    const Ref<Document> old(&DocumentOf(scene));
    WKPageTerminate(scene.page);
    WKPreferencesSetJavaScriptEnabled(PreferencesOf(scene), false);
    scene.Reload();
    RequireText(ValuesOf(SettingsOf(scene)), Expected("no script"));
    RequireText(ValuesOf(old->settings), Expected("script"));
    go(-1);
    RequireText(ValuesOf(SettingsOf(scene)), Expected("no script"));
}

void TestEndDuringATransfer() {
    server->Serve("open", {PartOf("<title>Open</title>", true)});
    void (*const ends[])(NetworkScene& scene) = {
        [](NetworkScene& scene) { WKPageClose(scene.page); },
        [](NetworkScene& scene) { WKPageTerminate(scene.page); },
        [](NetworkScene& scene) { WKRelease(std::exchange(scene.view, WKRetain(scene.context.Get()))); },
    };
    for (const auto end : ends) {
        NetworkScene scene;
        scene.LoadURL("open");
        scene.RunUntil({"\ncommit"});
        Ref<Document> document(&DocumentOf(scene));
        auto* const settings = SettingsOf(scene);
        const auto own = settings ? NKWebKit::WebCoreAbi::ShareSettings(*settings) : nullptr;
        end(scene);
        RunUntilNoAnswerWaits();
        Require(document->settings == settings);
        RequireText(ValuesOf(settings), Expected("script"));
        document = nullptr;
        scene.events.clear();
        if (own && end != ends[0]) Require(own->refCount == 1);
    }
}

void TestPagesWithAPolicy() {
    const std::string type = "Content-Type: text/html\r\n", policy = "Content-Security-Policy: script-src 'none'\r\n", script = "NKWebKit page load: a document with the element script not implemented";
    const std::string body = "<title>Policy</title><script>1</script>";
    const auto text = PageOf(body, type + policy).text;
    const auto rest = text.find("<script>");
    server->Serve("policy", {PageOf(body, type + policy)});
    server->Serve("to-policy", {RedirectTo("/policy")});
    server->Serve("no-policy", {PageOf(body, type)});
    server->Serve("from-policy", {RedirectTo("/no-policy", policy)});
    server->Serve("half-policy", {{text.substr(0, rest), false, text.substr(rest)}});
    for (const auto* const address : {"policy", "to-policy"}) {
        NetworkScene scene;
        WKPageSetUseFixedLayout(scene.page, true);
        scene.RunURL(address);
        RequireText(TitleOf(scene), "Policy");
        RequireText(ValuesOf(SettingsOf(scene)), Expected("script fixed"));
        scene.Reload();
        RequireText(TitleOf(scene), "Policy");
        RequireText(ValuesOf(SettingsOf(scene)), Expected("script fixed"));
        const Owned alternate(WKStringCreateWithUTF8CString(body.c_str())), shown(WKPageCopyActiveURL(scene.page));
        RequireText(Stopped([&] { WKPageLoadAlternateHTMLString(scene.page, alternate.Get(), shown.Get(), shown.Get()); }), "WKPageLoadAlternateHTMLString: a document with the element script not implemented");
    }
    {
        NetworkScene scene;
        scene.LoadURL("half-policy");
        scene.RunUntil({"\ncommit"});
        WKPreferencesSetHTTPEquivEnabled(PreferencesOf(scene), false);
        WKPageSetUseFixedLayout(scene.page, true);
        SendRestUntil(scene, "\nfinish");
        RequireText(TitleOf(scene), "Policy");
        RequireText(ValuesOf(SettingsOf(scene)), Expected("script fixed"));
        RequireText(scene.StopReason("no-policy"), script);
    }
    NetworkScene scene;
    RequireText(scene.StopReason("from-policy"), script);
}

}  // namespace

int main() {
    RunNetworkTests({&TestOneObjectForEveryPage, &TestChangesOnTheWay, &TestLoadsOfAnotherThread, &TestLoadAfterTheEndOfTheProcess, &TestReloadsAndListItems, &TestEndDuringATransfer, &TestPagesWithAPolicy});
}
