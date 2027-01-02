#include "prx/libSceNKWebKit/src/UrlSchemes.hpp"
#include "prx/libSceNKWebKit/tests/HeldCall.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <tuple>

namespace {

using namespace PageLoadServer;

constexpr std::string_view kStyledPage = "<title>Shown</title><style>p { color: red }</style><div id=one class='a b'><a name=q>link</a></div><p lang=en dir=rtl>text";

void ShowOnMainThread(const Scene& scene) {
    const Owned text(WKStringCreateWithUTF8CString(kStyledPage.data())), address(WKURLCreateWithUTF8CString("http://shown.test/"));
    WKPageLoadHTMLString(scene.page, text.Get(), address.Get());
    RunUntilIdle();
}

template <typename TIsReached>
void WaitUntil(TIsReached&& isReached) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (!isReached()) {
        Require(std::chrono::steady_clock::now() < end);
        RunUntilIdle();
        std::this_thread::sleep_for(1ms);
    }
}

void TestCallsOfAnotherThread() {
    server->Serve("styled.html", {PageOf(kStyledPage)});
    constexpr std::size_t kPages = 6;
    constexpr int kRounds = 4;
    const NetworkScene shown;
    std::vector<std::unique_ptr<NetworkScene>> scenes;
    for (std::size_t i = 0; i < kPages; ++i) scenes.push_back(std::make_unique<NetworkScene>());

    for (int round = 0; round < kRounds; ++round) {
        const bool loadsFiles = round >= 2;
        const bool reloads = round % 2 == 1;
        std::thread caller([&] {
            for (const auto& scene : scenes) {
                if (reloads) WKPageReload(scene->page);
                else if (loadsFiles) scene->Load("file:///page/in/b.html");
                else scene->LoadURL("styled.html");
            }
        });
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        const auto isFinished = [](const auto& scene) { return scene->events.find("\nfinish") != std::string::npos; };
        while (!std::ranges::all_of(scenes, isFinished)) {
            Require(std::chrono::steady_clock::now() < end);
            ShowOnMainThread(shown);
            std::this_thread::sleep_for(1ms);
        }
        caller.join();
        RunUntilIdle();
        const std::string address = loadsFiles ? "file:///page/in/b.html" : "styled.html";
        for (const auto& scene : scenes) {
            Require(scene->Take().ends_with("\nfinish | " + address + " - " + address + " - 1.00"));
            RequireText(TitleOf(*scene), loadsFiles ? "B" : "Shown");
            if (!loadsFiles) Require(SourceOf(*scene) == kStyledPage);
        }
        RequireText(TitleOf(shown), "Shown");
    }
}

struct ReachedSteps {
    template <std::atomic<int> ReachedSteps::*kStep, typename... TArguments>
    static void APS5_VABI Count(TArguments... arguments) {
        ++(static_cast<ReachedSteps*>(const_cast<void*>(std::get<sizeof...(arguments) - 1>(std::tuple(arguments...))))->*kStep);
    }

    std::atomic<int> redirected{0};
    std::atomic<int> failed{0};
    std::atomic<int> broken{0};
    std::atomic<int> finished{0};
};

void TestLoadsThatInterruptEachOther() {
    server->Serve("moving.html", {RedirectTo("/moved-page.html")});
    server->Serve("moved-page.html", {PageOf("<title>Moved</title>")});
    server->Serve("cut.html", {PartOf("<title>Cut</title>x", false)});
    server->Serve("last.html", {PageOf("<title>Last</title>")});
    struct Case {
        void (*load)(NetworkScene& scene);
        std::atomic<int> ReachedSteps::*reaches;
    };
    constexpr Case cases[] = {
        {[](NetworkScene& scene) { scene.Load("file:///page/in/b.html"); }, &ReachedSteps::finished},
        {[](NetworkScene& scene) { scene.LoadURL("file:///page/in/b.html"); }, &ReachedSteps::finished},
        {[](NetworkScene& scene) { scene.LoadURL("moving.html"); }, &ReachedSteps::redirected},
        {[](NetworkScene& scene) { scene.LoadURL("cut.html"); }, &ReachedSteps::broken},
        {[](NetworkScene& scene) { scene.Load("file:///page/in/missing.html"); }, &ReachedSteps::failed},
    };
    constexpr decltype(&WKPageCopyTitle) copies[] = {&WKPageCopyTitle, &WKPageCopyActiveURL, &WKPageCopyProvisionalURL, &WKPageCopyCommittedURL, &WKPageCopyPendingAPIRequestURL};
    constexpr int kRounds = 12;
    ReachedSteps steps;
    NetworkScene scene;
    WKPageNavigationClientV3 client{};
    client.base = {3, &steps};
    client.didReceiveServerRedirectForProvisionalNavigation = &ReachedSteps::Count<&ReachedSteps::redirected>;
    client.didFailProvisionalNavigation = &ReachedSteps::Count<&ReachedSteps::failed>;
    client.didFailNavigation = &ReachedSteps::Count<&ReachedSteps::broken>;
    client.didFinishNavigation = &ReachedSteps::Count<&ReachedSteps::finished>;
    WKPageSetPageNavigationClient(scene.page, &client.base);
    std::atomic<bool> isDone{false};
    std::thread caller([&] {
        for (int round = 0; round < kRounds; ++round) {
            for (const auto& [load, reaches] : cases) {
                const int before = steps.*reaches;
                load(scene);
                do {
                    for (const auto copy : copies) const Owned read(copy(scene.page));
                } while (round % 3 && steps.*reaches == before);
            }
        }
        scene.LoadURL("last.html");
        isDone = true;
    });
    WaitUntil([&] { return isDone && TitleOf(scene) == "Last"; });
    caller.join();
    RunUntilIdle();
    Require(AddressOf(Owned(WKPageCopyCommittedURL(scene.page))) == "last.html" && !Owned(WKPageCopyPendingAPIRequestURL(scene.page)).Get());
}

void TestStateClientOfAnotherThread() {
    struct Call {
        void (*run)(NetworkScene& scene);
        bool endsProcess = false;
        bool stops = false;
    };
    const auto reload = [](NetworkScene& scene) { WKPageReload(scene.page); };
    const Call calls[] = {
        {[](NetworkScene& scene) { scene.LoadURL("styled.html"); }},
        {[](NetworkScene& scene) { scene.Load("file:///page/in/b.html"); }},
        {[](NetworkScene& scene) {
            const Owned text(WKStringCreateWithUTF8CString("<title>Other</title>")), address(WKURLCreateWithUTF8CString("http://other.test/"));
            WKPageLoadAlternateHTMLString(scene.page, text.Get(), address.Get(), address.Get());
        }},
        {[](NetworkScene& scene) { WKPageGoBack(scene.page); }, false, true},
        {reload},
        {reload, true},
    };
    server->Serve("styled.html", {PageOf(kStyledPage)});
    std::list<NetworkScene> scenes(std::size(calls));
    for (const char* address : {"a.html", "styled.html"}) {
        for (auto& scene : scenes) scene.LoadURL(address);
        for (auto& scene : scenes) scene.RunUntil({"\nfinish"});
        for (auto& scene : scenes) scene.Take();
    }
    auto next = scenes.begin();
    for (const auto& call : calls) {
        auto& scene = *next++;
        if (call.endsProcess) {
            WKPageTerminate(scene.page);
            RunUntilIdle();
            scene.Take();
        }
        HeldCall held;
        WKPageStateClientV0 client{};
        client.base = {0, &held};
        client.didChangeIsLoading = [](const void* clientInfo) APS5_VABI { const_cast<HeldCall*>(static_cast<const HeldCall*>(clientInfo))->Hold(); };
        WKPageSetPageStateClient(scene.page, &client.base);
        WKContextConnectionClientV0 connection{};
        connection.base = {0, &scene};
        connection.didCreateConnection = [](const void*, const void*, const void* clientInfo) APS5_VABI { SceneOf(clientInfo).events += "\nlaunch"; };
        WKContextSetConnectionClient(scene.context.Get(), &connection.base);
        Require(held.Run([&] { call.run(scene); }, [&scene] {
            RequireText(Stopped(&RunUntilIdle), "no error");
            RequireText(scene.events, "");
        }));
        if (call.stops) RequireText(NetworkScene::NextStop(), "NKWebKit page load: an item whose page the back-forward cache may hold not implemented");
        else scene.RunUntil({"\nfinish"});
        Require(scene.events.starts_with("\nlaunch") == call.endsProcess);
        WKContextSetConnectionClient(scene.context.Get(), nullptr);
        WKPageSetPageStateClient(scene.page, nullptr);
    }
}

void TestSchemesOfOtherThreads() {
    constexpr int kNames = 400;
    const auto nameOf = [](const char* caller, int index) { return caller + std::to_string(Program() >> 24) + "x" + std::to_string(index); };
    const NetworkScene first, second;
    std::atomic<int> callers = 2;
    const auto registerAll = [&](const NetworkScene& scene, const char* caller) {
        for (int index = 0; index < kNames; ++index) {
            const Owned name(WKStringCreateWithUTF8CString(nameOf(caller, index).c_str()));
            WKContextRegisterURLSchemeAsBypassingContentSecurityPolicy(scene.context.Get(), name.Get());
            WKContextRegisterURLSchemeAsSecure(scene.context.Get(), name.Get());
        }
        --callers;
    };
    std::thread one(registerAll, std::cref(first), "one"), two(registerAll, std::cref(second), "two");
    do {
        const NetworkScene loading;
        ShowOnMainThread(loading);
        RequireText(TitleOf(loading), "Shown");
    } while (callers);
    one.join();
    two.join();
    const auto schemes = NKWebKit::SchemesOfProgram();
    for (const char* caller : {"one", "two"}) {
        for (int index = 0; index < kNames; ++index) {
            Require(std::ranges::count(schemes.bypassingCSP, nameOf(caller, index)) == 1);
            Require(std::ranges::count(schemes.secure, nameOf(caller, index)) == 1);
        }
    }
}

void TestAnswersOfAnotherThread() {
    void (*const answers[])(Scene& scene, const void* listener) = {
        [](Scene&, const void* listener) { WKFramePolicyListenerUse(listener); },
        [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); },
        [](Scene& scene, const void* listener) {
            WKPageStopLoading(scene.page);
            WKFramePolicyListenerUse(listener);
        },
    };
    enum class Asked { First, Redirect, Response };
    struct Case {
        Asked asked;
        void (*answer)(Scene& scene, const void* listener);
        bool isOnMain;
        std::string query;
        const void* open = nullptr;
        NetworkScene scene{};
    };
    std::list<Case> cases;
    for (const auto asked : {Asked::First, Asked::Redirect, Asked::Response}) {
        for (const auto answer : answers) {
            for (const bool isOnMain : {true, false}) cases.emplace_back(asked, answer, isOnMain, "?" + std::to_string(10 + cases.size()));
        }
    }
    for (auto& load : cases) {
        server->Serve("moved" + load.query, {RedirectTo("/styled.html" + load.query)});
        server->Serve("styled.html" + load.query, {PageOf(kStyledPage)});
        load.scene.LoadURL("a.html");
    }
    for (auto& load : cases) load.scene.RunUntil({"\nfinish"});
    server->TakeRequests();
    for (auto& load : cases) {
        load.scene.Take();
        const auto wait = [&load](Scene&, const void* listener) { load.open = listener; };
        if (load.asked == Asked::Response) load.scene.onResponse = wait;
        else load.scene.onAction = [&load, wait](Scene& at, const void* listener) {
            if (load.asked == Asked::First) return wait(at, listener);
            at.onAction = wait;
            WKFramePolicyListenerUse(listener);
        };
        load.scene.LoadURL("moved" + load.query);
    }
    WaitUntil([&cases] { return std::ranges::all_of(cases, [](const Case& load) { return load.open != nullptr; }); });

    const NetworkScene shown;
    for (auto& load : cases) {
        if (load.isOnMain) {
            load.answer(load.scene, load.open);
            continue;
        }
        std::atomic<bool> hasReturned{false};
        std::thread caller([&] {
            load.answer(load.scene, load.open);
            hasReturned = true;
        });
        while (!hasReturned) ShowOnMainThread(shown);
        caller.join();
    }
    for (auto& load : cases) {
        if (load.asked != Asked::First || load.answer == answers[0]) load.scene.RunUntil({"\nfinish", "\nfail"});
    }
    RunUntilIdle();
    const auto requests = server->TakeRequests();
    std::string onMain;
    for (auto& load : cases) {
        auto result = load.scene.Take() + "\n" + TitleOf(load.scene);
        for (const auto& request : requests) {
            if (request.find(load.query + " ") != std::string::npos) result += "\n" + request.substr(0, request.find("\r\nHost")) + request.substr(request.find("\r\nUser-Agent"));
        }
        for (auto at = result.find(load.query); at != std::string::npos; at = result.find(load.query)) result.erase(at, load.query.size());
        if (load.isOnMain) onMain = std::move(result);
        else RequireText(result, onMain);
    }
}

void TestProcessSwapOfAnotherThread() {
    NetworkScene scene;
    scene.RunURL("a.html");
    SwapOnNavigation(scene);
    const void* open = nullptr;
    scene.onAction = [&open](Scene&, const void* listener) { open = listener; };
    scene.LoadURL(AddressOnLocalhost("a.html"));
    WaitUntil([&open] { return open != nullptr; });
    std::string stop;
    std::thread([&] { stop = Stopped([&open] { WKFramePolicyListenerUse(open); }); }).join();
    RequireText(stop, "no error");
    RequireText(NetworkScene::NextStop(), "WKFramePolicyListenerUse: a process swap on navigation not implemented");
}

bool IsArriving(const Scene& scene) {
    const auto* shown = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument();
    return shown && shown->transfer;
}

void TestAlternatePageOfAnotherThread() {
    server->Serve("unreadable.css", {PageOf(kUnreadableSheet, "Content-Type: text/css\r\n")});
    NetworkScene scene;
    scene.onStart = [](Scene& started) { WKPageStopLoading(started.page); };
    scene.onFail = [](Scene& failed) { std::thread([&] { LoadAlternate(failed, "<title>1</title><link rel=stylesheet href=unreadable.css>", server->root); }).join(); };
    scene.Load("file:///page/missing.html");
    Require(NetworkScene::NextStop() != "no stop");
    scene.Take();
    std::thread([&] { LoadAlternate(scene, "<title>2</title>", server->root); }).join();
    scene.RunUntil({"\nfinish"});
    RequireText(TitleOf(scene), "2");
}

void TestEndsOnAnotherThread() {
    server->Serve("silent", {Reply{"", true}});
    for (const std::string address : {"slow", "asked"}) server->Serve(address, {PartOf("<title>Slow</title>", true)});
    struct Case {
        std::string address;
        bool isOnMain;
        void (*end)(NetworkScene& scene);
        bool endsAtOnce = false;
        bool keepsPage = true;
        NetworkScene scene{};
    };
    const auto close = [](NetworkScene& scene) { WKPageClose(scene.page); };
    const auto terminate = [](NetworkScene& scene) { WKPageTerminate(scene.page); };
    const auto release = [](NetworkScene& scene) { WKRelease(std::exchange(scene.view, WKRetain(scene.context.Get()))); };
    std::list<Case> cases;
    for (const std::string address : {"silent", "slow", "asked"}) {
        for (const bool isOnMain : {true, false}) {
            cases.emplace_back(address, isOnMain, close);
            cases.emplace_back(address, isOnMain, terminate, true);
            cases.emplace_back(address, isOnMain, release, false, false);
        }
    }
    for (auto& [address, isOnMain, end, endsAtOnce, keepsPage, scene] : cases) {
        if (address == "asked") scene.onResponse = [](Scene&, const void*) {};
        scene.LoadURL(address);
    }
    const auto isWaiting = [](const Case& load) {
        return load.address == "silent" || load.scene.events.find(load.address == "asked" ? "\nresponse shown" : "\ncommit") != std::string::npos;
    };
    WaitUntil([&] { return server->waitingAnswers == cases.size() && std::ranges::all_of(cases, isWaiting); });

    const NetworkScene shown;
    for (auto& [address, isOnMain, end, endsAtOnce, keepsPage, scene] : cases) {
        scene.Take();
        if (isOnMain) end(scene);
        else std::thread([&] { end(scene); }).join();
        if (keepsPage) Require(IsArriving(scene) == (address == "slow" && !(isOnMain && endsAtOnce)));
    }
    ShowOnMainThread(shown);
    WaitUntil([] { return server->waitingAnswers == 0; });
    for (const auto& load : cases) {
        if (load.keepsPage) Require(!IsArriving(load.scene));
        RequireText(load.scene.events, "");
    }
    RequireText(TitleOf(shown), "Shown");
}

}  // namespace

int main() {
    RunNetworkTests({&TestCallsOfAnotherThread, &TestLoadsThatInterruptEachOther, &TestStateClientOfAnotherThread, &TestSchemesOfOtherThreads, &TestAnswersOfAnotherThread, &TestProcessSwapOfAnotherThread, &TestAlternatePageOfAnotherThread, &TestEndsOnAnotherThread});
}
