#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

constexpr void (APS5_VABI* kReloads[])(const void*) = {&WKPageReload, &WKPageReloadFromOrigin, &WKPageReloadExpiredOnly, &WKPageReloadWithoutContentBlockers};

void TestReload() {
    for (const auto reload : kReloads) {
        ServeTwo("page");
        server->TakeRequests();
        NetworkScene scene;
        scene.RunURL("page");
        auto requests = server->TakeRequests();
        Require(requests.size() == 1);
        if (Program() >= ProgramSdk::Sdk900 && reload == &WKPageReloadFromOrigin)
            requests.front().insert(requests.front().find("\r\n", requests.front().find("\r\nUser-Agent: ") + 2) + 2, "Pragma: no-cache\r\nCache-Control: no-cache\r\n");
        reload(scene.page);
        RequireText(StateOf(scene), "\nstate | page - page page 0.10");
        RequireText(scene.Wait(), AskedAgainFor("page") + "\nresponse shown | page page page - 0.10" + ShownAs("page", "0.50"));
        Require(TitleOf(scene) == "Two" && ItemsOf(scene) == "0 page from page");
        Require(server->TakeRequests() == requests);
    }
}

void TestQuestion() {
    ServeTwo("page");
    server->Serve("away", {PageOf("<title>One</title>"), RedirectTo("/a.html")});
    const auto actionOf = [](const std::string& type, const std::string& address, const std::string& firstParty) {
        return "\naction " + type + " " + address + " of " + firstParty + " from " + address + " of " + firstParty + " | ";
    };
    {
        NetworkScene scene;
        scene.ListenToRequests();
        Require(scene.RunURL("page").starts_with(actionOf("5", "page", "page")));
        Require(scene.Reload().starts_with(actionOf("3", "page", "page")));
        scene.onAction = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
        WKPageReload(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), actionOf("3", "page", "page") + "page - page page 0.10");
        RequireText(StateOf(scene), "\nstate | page - page - 1.00");
        Require(TitleOf(scene) == "Two");
    }
    {
        NetworkScene scene;
        scene.ListenToRequests();
        scene.RunURL("away");
        const auto events = scene.Reload();
        Require(events.starts_with(actionOf("3", "away", "away")));
        RequirePart(events, "\naction 3 a.html of a.html from away of away | a.html a.html away - 0.10\nredirect | a.html a.html away - 0.10\n");
        Require(TitleOf(scene) == "A" && ItemsOf(scene) == "0 a.html from away");
        Require(scene.Reload().starts_with(actionOf("3", "a.html", "a.html")));
        Require(ItemsOf(scene) == "0 a.html from away");
    }
    {
        NetworkScene scene;
        scene.ListenToRequests();
        scene.LoadAlternate("<title>x</title>", "a.html", "page");
        scene.Wait();
        Require(TitleOf(scene) == "x");
        Require(scene.Reload().starts_with(actionOf("3", "page", "a.html") + "page - a.html page 0.10\nstart | page page a.html - 0.10"));
        Require(TitleOf(scene) == "Two" && ItemsOf(scene) == "0 page from page");
        Require(scene.Reload().starts_with(actionOf("3", "page", "page")));
    }
}

void TestPages() {
    ServeTwo("page");
    NetworkScene scene;
    WKPageReload(scene.page);
    RunUntilIdle();
    RequireText(StateOf(scene), "\nstate | - - - - 0.00");

    scene.LoadText("<title>x</title>", "page");
    scene.Wait();
    Require(TitleOf(scene) == "x");
    Require(scene.Reload().starts_with(AskedAgainFor("page")));
    Require(TitleOf(scene) == "One" && ItemsOf(scene) == "none");

    scene.RunURL("a.html#x");
    RequirePart(scene.Reload(), "\naction | a.html#x - a.html#x a.html#x 0.10\n");
    Require(TitleOf(scene) == "A" && ItemsOf(scene) == "0 a.html#x from a.html#x");

    for (const char* address : {"about:blank", "file:///page/a.html"}) {
        NetworkScene next;
        if (*address == 'a') next.LoadURL(address);
        else next.Load(address);
        next.Wait();
        const auto events = next.Reload();
        Require(events.starts_with(AskedAgainFor(address)) && events.ends_with(ShownAs(address, *address == 'a' ? "0.10" : "0.30")));
        RequireText(ItemsOf(next), "0 " + std::string(address) + " from " + address);
        WKPageClose(next.page);
        WKPageReload(next.page);
        RunUntilIdle();
        RequireText(next.Take(), "");
    }

    NetworkScene closed;
    WKPageSetCustomTextEncodingName(closed.page, Owned(WKStringCreateWithUTF8CString("latin1")).Get());
    RequireText(Stopped([&] { WKPageReload(closed.page); }), "WKPageReload: a custom text encoding not implemented");
    WKPageClose(closed.page);
    for (const auto reload : kReloads) RequireText(Stopped([&] { reload(closed.page); }), "no error");
    RunUntilIdle();
    RequireText(closed.Take(), "");
}

void TestHeaders() {
    ServeTwo("page");
    const auto headersOf = [] {
        std::string text;
        for (const auto& request : server->TakeRequests()) {
            text += "\n" + request.substr(5, request.find(' ', 5) - 5);
            for (auto at = request.find("\r\n") + 2; request.compare(at, 2, "\r\n") != 0; at = request.find("\r\n", at) + 2) {
                const auto header = request.substr(at, request.find("\r\n", at) - at);
                for (const std::string name : {"User-Agent: ", "Cache-Control: ", "Pragma: "}) {
                    if (header.starts_with(name)) text += " " + header.substr(name.size());
                }
            }
        }
        return text;
    };
    const auto setAgent = [](const Scene& scene, const char* text) { WKPageSetCustomUserAgent(scene.page, Owned(WKStringCreateWithUTF8CString(text)).Get()); };
    server->TakeRequests();
    NetworkScene scene;
    WKPreferencesSetNeedsSiteSpecificQuirks(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), false);
    setAgent(scene, "One");
    scene.RunURL("page");
    setAgent(scene, "Two");
    scene.Reload();
    RequireText(headersOf(), "\npage One\npage Two");
    scene.RunURL("page");
    scene.Reload();
    RequireText(headersOf(), "\npage max-age=0 Two\npage max-age=0 Two");
    const bool sendsMore = Program() >= ProgramSdk::Sdk900;
    WKPageReloadFromOrigin(scene.page);
    scene.Wait();
    scene.RunURL("a.html");
    WKPageReloadExpiredOnly(scene.page);
    scene.Wait();
    scene.RunURL("page");
    RequireText(headersOf(), (sendsMore ? "\npage max-age=0 Two no-cache" : "\npage max-age=0 Two") + std::string("\na.html no-cache no-cache Two\na.html no-cache no-cache Two\npage Two"));
    WKPageReloadFromOrigin(scene.page);
    scene.Wait();
    WKPageReloadWithoutContentBlockers(scene.page);
    scene.Wait();
    scene.RunURL("a.html");
    RequireText(headersOf(), (sendsMore ? "\npage Two no-cache no-cache\npage no-cache no-cache Two" : "\npage Two\npage Two") + std::string("\na.html max-age=0 Two"));

    scene.LoadText("<title>x</title>", "page");
    scene.Wait();
    setAgent(scene, "Three");
    scene.Reload();
    scene.LoadAlternate("<title>x</title>", "about:blank", "page");
    scene.Wait();
    setAgent(scene, "Four");
    scene.Reload();
    RequireText(headersOf(), "\npage Three\npage Four");
}

void TestFailure() {
    const std::string failed = "\nfail CurlErrorDomain 52 'Server returned nothing (no headers, no data)' gone | gone - gone - 0.10";
    const std::string errorPage = "\nstart | gone gone gone - 0.10" + ShownAs("gone", "0.10");
    const auto serve = [] { server->Serve("gone", {PageOf("<title>One</title>"), {}, PageOf("<title>Three</title>")}); };
    const auto alternate = [](const char* unreachable) {
        return [unreachable](Scene& at) { static_cast<NetworkScene&>(at).LoadAlternate("<title>x</title>", "about:blank", unreachable); };
    };
    const auto started = AskedAgainFor("gone");
    {
        serve();
        NetworkScene scene;
        scene.RunURL("gone");
        server->TakeRequests();
        RequireText(scene.Reload(), started + failed + errorPage);
        Require(TitleOf(scene) == "Network Error" && ItemsOf(scene) == "0 gone from gone");
        scene.Reload();
        Require(TitleOf(scene) == "Three" && ItemsOf(scene) == "0 gone from gone");
        const auto requests = server->TakeRequests();
        Require(requests.size() == 2 && requests[0].find("max-age") == std::string::npos && requests[1].find("\r\nCache-Control: max-age=0\r\nAccept: ") != std::string::npos);
    }
    {
        serve();
        NetworkScene scene;
        scene.RunURL("gone");
        scene.onFail = alternate("gone");
        RequireText(scene.Reload(), started + failed + errorPage + "\nstart | gone about:blank gone - 0.10\ncommit | gone - about:blank - 0.10\nparsed | gone - about:blank - 0.10\nfinish | gone - about:blank - 1.00");
        Require(TitleOf(scene) == "x" && ItemsOf(scene) == "1 gone from gone");
        scene.Reload();
        Require(TitleOf(scene) == "Three" && ItemsOf(scene) == "1 gone from gone");
    }
    {
        serve();
        NetworkScene scene;
        scene.RunURL("gone");
        scene.onFail = alternate("a.html");
        scene.Reload();
        Require(TitleOf(scene) == "x" && ItemsOf(scene) == "1 a.html from a.html");
    }
    {
        server->Serve("half", {PageOf("<title>One</title>"), PartOf("<title>Half</title>", false)});
        NetworkScene scene;
        scene.RunURL("half");
        WKViewSetPageScaleFactor(scene.view, 2);
        RequirePart(scene.Reload(), "\nbroken CurlErrorDomain 18 'Transferred a partial file' half | half - half - 1.00");
        Require(TitleOf(scene) == "Half" && WKPageGetScaleFactor(scene.page) == 2);
    }
}

void TestOthers() {
    server->Serve("silent", {{"", true}});
    server->Serve("late", {PageOf("<title>One</title>"), {"", true}});
    ServeTwo("page");
    const std::string cancelled = "\nfail WebKitErrorDomain 302 'Load request cancelled' ";
    {
        NetworkScene scene;
        scene.RunURL("page");
        scene.LoadURL("silent");
        scene.RunUntil({"\nstart"});
        scene.Take();
        WKPageReload(scene.page);
        scene.RunUntil({"\nfinish"});
        Require(TitleOf(scene) == "Two" && ItemsOf(scene) == "0 page from page");
    }
    {
        NetworkScene scene;
        scene.LoadURL("silent");
        scene.RunUntil({"\nstart"});
        scene.Take();
        WKPageReload(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), "");
    }
    {
        NetworkScene scene;
        scene.RunURL("late");
        WKPageReload(scene.page);
        scene.RunUntil({"\nstart"});
        scene.Take();
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), cancelled + "late | late - late - 0.10");
        Require(TitleOf(scene) == "One" && ItemsOf(scene) == "0 late from late");
        WKPageReload(scene.page);
        scene.LoadURL("b.html");
        scene.RunUntil({"\nfinish"});
        Require(TitleOf(scene) == "B" && ItemsOf(scene) == "1 b.html from b.html");
    }
    {
        ServeTwo("page");
        NetworkScene scene;
        scene.RunURL("page");
        scene.onStart = [](Scene& at) { WKPageReload(at.page); };
        const auto events = scene.Reload();
        RequirePart(events, "\nstart | page page page - 0.10" + cancelled + "page | page - page page 0.10\naction | page - page page 0.10\n");
        if (events.find("\nfinish") == std::string::npos) scene.RunUntil({"\nfinish"});
        Require(TitleOf(scene) == "Two");
    }
}

void TestStateClient() {
    struct Case {
        void (*act)(NetworkScene&);
        const char* error;
    };
    const std::vector<Case> cases{
        {[](NetworkScene& scene) { WKPageStopLoading(scene.page); }, "no error"},
        {[](NetworkScene& scene) { scene.LoadURL("a.html"); }, "no error"},
        {[](NetworkScene&) { throw std::runtime_error("state client"); }, "state client"},
    };
    for (const bool hasEnded : {false, true}) {
        for (const auto& test : cases) {
            ServeTwo("page");
            std::function<void()> act;
            NetworkScene scene;
            scene.RunURL("page");
            if (hasEnded) {
                WKPageTerminate(scene.page);
                RunUntilIdle();
                scene.Take();
            }
            act = [&scene, &test] { test.act(scene); };
            WKPageStateClientV0 client{};
            client.base = {0, &act};
            client.didChangeIsLoading = [](const void* clientInfo) APS5_VABI {
                if (const auto run = std::exchange(*const_cast<std::function<void()>*>(static_cast<const std::function<void()>*>(clientInfo)), nullptr)) run();
            };
            WKPageSetPageStateClient(scene.page, &client.base);
            server->TakeRequests();
            RequireText(Stopped([&scene] { WKPageReload(scene.page); }), test.error);
            RunUntilIdle();
            RequirePart(scene.events, "\nstart | page page ");
            scene.RunUntil({"\nfinish"});
            Require(!act && TitleOf(scene) == "Two" && ItemsOf(scene) == "0 page from page");
            const auto requests = server->TakeRequests();
            Require(requests.size() == 1 && requests.front().starts_with("GET /page "));
        }
    }
}

void TestAlternates() {
    ServeTwo("page");
    const auto itemsOf = [](bool reloads, void (APS5_VABI* reload)(const void*)) {
        NetworkScene scene;
        scene.RunURL("page");
        if (reloads) {
            reload(scene.page);
            scene.Wait();
        }
        scene.LoadAlternate("<title>x</title>", "about:blank", "page");
        scene.Wait();
        return ItemsOf(scene);
    };
    for (const auto reload : kReloads) RequireText(itemsOf(true, reload), "0 page from page");
    RequireText(itemsOf(false, nullptr), "1 page from page");

    NetworkScene scene;
    scene.RunURL("page");
    scene.onAction = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
    WKPageReload(scene.page);
    RunUntilIdle();
    scene.LoadAlternate("<title>x</title>", "about:blank", "page");
    scene.Wait();
    RequireText(ItemsOf(scene), "1 page from page");
    scene.Reload();
    WKPageStopLoading(scene.page);
    scene.LoadAlternate("<title>x</title>", "about:blank", "page");
    scene.Wait();
    RequireText(ItemsOf(scene), "2 page from page");
}

void TestScale() {
    ServeTwo("page");
    NetworkScene scene;
    scene.RunURL("page");
    WKViewSetPageScaleFactor(scene.view, 2);
    for (const auto reload : kReloads) {
        reload(scene.page);
        scene.Wait();
        Require(WKPageGetScaleFactor(scene.page) == 2);
    }
    WKViewSetPageScaleFactor(scene.view, 3);
    WKPageReloadExpiredOnly(scene.page);
    scene.Wait();
    Require(WKPageGetScaleFactor(scene.page) == 2);
    scene.RunURL("page");
    Require(WKPageGetScaleFactor(scene.page) == (Program() < ProgramSdk::Sdk800 ? 2 : 1));
    scene.RunURL("b.html");
    Require(WKPageGetScaleFactor(scene.page) == 1);
}

}  // namespace

int main() {
    RunNetworkTests({&TestReload, &TestQuestion, &TestPages, &TestHeaders, &TestFailure, &TestOthers, &TestStateClient, &TestAlternates, &TestScale});
}
