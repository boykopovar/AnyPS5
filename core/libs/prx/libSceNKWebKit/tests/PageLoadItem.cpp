#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

const std::string kEmpty = "\nfail CurlErrorDomain 52 'Server returned nothing (no headers, no data)' ";
const std::string kCancelled = "\nfail WebKitErrorDomain 302 'Load request cancelled' ";

struct ItemScene : NetworkScene {
    explicit ItemScene(const Scene* related) : NetworkScene(related) {}
    explicit ItemScene(std::initializer_list<std::string> addresses = {}) {
        for (const auto& address : addresses) RunURL(address);
        if (addresses.size()) EndProcess();
    }

    void EndProcess() {
        WKPageTerminate(page);
        RunUntilIdle();
        Take();
    }

    void Go(int offset) { WKPageGoToBackForwardListItem(page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(page), offset)); }

    std::string GoAndWait(int offset) {
        Go(offset);
        return Wait();
    }

    void Expect(const std::string& title, const std::string& item, int next) {
        RequireText(TitleOf(*this), title);
        RequireText(ItemsOf(*this), item);
        Require(WKBackForwardListGetForwardListCount(WKPageGetBackForwardList(page)) == next);
    }
};

struct BackScene : ItemScene {
    explicit BackScene(const std::string& first) : ItemScene({first, "b.html"}) {
        RequireText(Reload(), Shown("b.html"));
        Require(server->TakeRequests().size() >= 3);
    }

    static std::string Shown(const std::string& address) { return AskedFor(address) + "\nresponse shown | " + address + " " + address + " - - 0.10" + ShownAs(address, "0.50"); }
};

std::string AskedOver(const std::string& shown, const std::string& address) {
    return "\naction | " + address + " - " + shown + " " + address + " 0.10\nstart | " + address + " " + address + " " + shown + " - 0.10";
}

void ServeThree(const std::string& path, Reply second) { server->Serve(path, {PageOf("<title>One</title>"), std::move(second), PageOf("<title>Three</title>")}); }

void OnAnotherThread(const std::function<void()>& call) { std::thread(call).join(); }

void ShowPageFor(Scene& scene, const std::string& unreachable) { static_cast<ItemScene&>(scene).LoadAlternate("<title>x</title>", "about:blank", unreachable); }

void LoadPageFor(Scene& scene, const std::string& unreachable, bool isOnAnotherThread) {
    if (isOnAnotherThread) OnAnotherThread([&] { ShowPageFor(scene, unreachable); });
    else ShowPageFor(scene, unreachable);
}

void TestLostProcess() {
    for (const auto reload : {&WKPageReload, &WKPageReloadFromOrigin, &WKPageReloadExpiredOnly, &WKPageReloadWithoutContentBlockers}) {
        ServeTwo("page");
        server->TakeRequests();
        ItemScene scene({"page"});
        RequireText(StateOf(scene), "\nstate | - - - - 0.00");
        reload(scene.page);
        RequireText(scene.Wait(), BackScene::Shown("page"));
        scene.Expect("Two", "0 page from page", 0);
        const auto requests = server->TakeRequests();
        Require(requests.size() == 2 && requests[0] == requests[1]);
    }
    {
        ItemScene scene;
        scene.LoadText("<title>x</title>", "page");
        scene.Wait();
        scene.EndProcess();
        WKPageReload(scene.page);
        RunUntilIdle();
        RequireText(StateOf(scene), "\nstate | - - - - 0.00");
    }
    {
        ServeTwo("page");
        ItemScene scene;
        scene.LoadAlternate("<title>x</title>", "about:blank", "page");
        scene.Wait();
        scene.EndProcess();
        RequireText(scene.Reload(), BackScene::Shown("page"));
        scene.Expect("One", "0 page from page", 0);
    }
    {
        ServeTwo("page");
        ItemScene scene({"page"});
        RequireText(scene.RunURL("b.html"), BackScene::Shown("b.html"));
        scene.Expect("B", "1 b.html from b.html", 0);
    }
    {
        ServeTwo("page");
        BackScene scene("page");
        scene.ListenToHistory();
        RequirePart(scene.GoAndWait(-1), "\nresponse shown | page page b.html - 0.10\ncommit | page - page - 0.50\n");
        scene.EndProcess();
        RequirePart(scene.Reload(), "\nresponse shown | page page - - 0.10\nnavigated page from page | page page - - 0.50\ncommit | page - page - 0.50\n");
    }
    {
        ItemScene scene({"about:blank"});
        RequireText(scene.Reload(), AskedFor("about:blank") + ShownAs("about:blank", "0.10"));
        scene.Expect("", "0 about:blank from about:blank", 0);
    }
}

void TestFiles() {
    const std::string address = "file:///page/in/b.html";
    for (const char* directory : {"file:///page/", "file:///page/in/", ""}) {
        const auto load = [&](ItemScene& scene) {
            if (*directory) scene.Load(address.c_str(), directory);
            else scene.LoadURL(address);
            scene.Wait();
            scene.EndProcess();
        };
        const auto requireAccess = [](const ItemScene& scene, bool isGiven) {
            ItemScene other(&scene);
            const auto events = other.Run("file:///page/a.html", "file:///page/in/");
            if (isGiven) Require(events.ends_with("\nfinish | file:///page/a.html - file:///page/a.html - 1.00"));
            else RequireText(events, "");
        };
        const bool givesMore = !std::string_view(directory).ends_with("in/");
        {
            ItemScene scene;
            load(scene);
            Require(scene.Reload().ends_with(ShownAs(address, "0.30")));
            scene.Expect("B", "0 " + address + " from " + address, 0);
            requireAccess(scene, givesMore);
        }
        for (const bool reloadsAgain : {false, true}) {
            ItemScene scene;
            load(scene);
            scene.onAction = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
            WKPageReload(scene.page);
            RunUntilIdle();
            if (reloadsAgain) WKPageReload(scene.page);
            requireAccess(scene, reloadsAgain && givesMore);
        }
        for (const bool reloads : {false, true}) {
            ItemScene scene;
            load(scene);
            scene.LoadText("<title>x</title>", "a.html");
            scene.Wait();
            if (reloads) RequirePart(scene.Reload(), "\nfinish | a.html - a.html - 1.00");
            requireAccess(scene, reloads && givesMore);
        }
    }
}

void TestRedirects() {
    ServeThree("away", RedirectTo("/a.html"));
    {
        ItemScene scene({"moved"});
        RequireText(scene.Reload(), BackScene::Shown("a.html"));
        scene.Expect("A", "0 a.html from moved", 0);
    }
    {
        ItemScene scene({"away"});
        RequirePart(scene.Reload(), AskedFor("away") + "\naction | a.html a.html - - 0.10\nredirect | a.html a.html - - 0.10\n");
        scene.Expect("A", "0 a.html from away", 0);
    }
    ServeThree("away", RedirectTo("/a.html"));
    BackScene scene("away");
    scene.ListenToRequests();
    const auto events = scene.GoAndWait(-1);
    RequirePart(events, "\naction 2 away of away from away of away | away - b.html away 0.10\nstart | ");
    RequirePart(events, "\naction 2 a.html of a.html from away of away | a.html a.html b.html - 0.10\nredirect | ");
    scene.Expect("A", "0 a.html from away", 1);

    scene.EndProcess();
    RequirePart(scene.GoAndWait(1), "\naction 5 b.html of b.html from b.html of b.html | b.html - - b.html 0.10\nstart | ");
    scene.Expect("B", "1 b.html from b.html", 0);

    BackScene next("moved");
    next.ListenToRequests();
    RequirePart(next.GoAndWait(-1), "\naction 2 a.html of a.html from moved of a.html | a.html - b.html a.html 0.10\nstart | ");
    next.Expect("A", "0 a.html from moved", 1);
}

void TestFailures() {
    {
        ServeThree("gone", {});
        ItemScene scene({"gone"});
        RequireText(scene.Reload(), AskedFor("gone") + FailedWith("CurlErrorDomain 52 'Server returned nothing (no headers, no data)'", "gone"));
        scene.Expect("Network Error", "0 gone from gone", 0);
        scene.Reload();
        scene.Expect("Three", "0 gone from gone", 0);
    }
    for (const auto& [isLost, isOnAnotherThread] : {std::pair{true, false}, std::pair{true, true}, std::pair{false, false}, std::pair{false, true}}) {
        ServeThree("gone", {});
        ItemScene scene;
        scene.RunURL("gone");
        if (!isLost) scene.RunURL("b.html");
        scene.EndProcess();
        if (!isLost) scene.Reload();
        scene.onFail = [isOnAnotherThread = isOnAnotherThread](Scene& at) { LoadPageFor(at, "gone", isOnAnotherThread); };
        if (isLost) scene.Reload();
        else RequireText(scene.GoAndWait(-1), AskedOver("b.html", "gone") + kEmpty + "gone | b.html - b.html - 0.10\nstart | gone gone b.html - 0.10" + ShownAs("gone", "0.10")
            + "\nstart | gone about:blank gone - 0.10\ncommit | gone - about:blank - 0.10\nparsed | gone - about:blank - 0.10\nfinish | gone - about:blank - 1.00");
        scene.Expect("x", "0 gone from gone", isLost ? 0 : 1);
        scene.Reload();
        scene.Expect("Three", "0 gone from gone", isLost ? 0 : 1);
    }
    {
        ServeThree("gone", {});
        BackScene scene("gone");
        scene.onFail = [](Scene& at) { ShowPageFor(at, "a.html"); };
        scene.GoAndWait(-1);
        scene.Expect("x", "1 a.html from a.html", 0);
    }
    {
        ServeThree("half", PartOf("<title>Half</title>", false));
        BackScene scene("half");
        RequirePart(scene.GoAndWait(-1), "\nbroken CurlErrorDomain 18 'Transferred a partial file' half | half - half - 1.00");
        scene.Expect("Half", "0 half from half", 1);
    }
}

void TestStops() {
    std::string late;
    auto serve = [&late, count = 0]() mutable {
        late = "late" + std::to_string(++count);
        ServeThree(late, {"", true});
    };
    const auto goBack = [&late](BackScene& scene) {
        scene.Go(-1);
        scene.RunUntil({"\nstart"});
        RequireText(scene.Take(), AskedOver("b.html", late));
    };
    {
        serve();
        ItemScene scene({late});
        WKPageReload(scene.page);
        scene.RunUntil({"\nstart"});
        scene.Take();
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), kCancelled + late + " | - - - - 0.10");
        scene.Expect("", "0 " + late + " from " + late, 0);
    }
    {
        serve();
        BackScene scene(late);
        goBack(scene);
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), kCancelled + late + " | b.html - b.html - 0.10");
        scene.Expect("B", "1 b.html from b.html", 0);
    }
    for (const auto& [isOnAnotherThread, isForFailedAddress] : {std::pair{false, true}, std::pair{true, true}, std::pair{false, false}, std::pair{true, false}}) {
        serve();
        ItemScene scene({late, "b.html"});
        scene.Go(-1);
        scene.RunUntil({"\nstart"});
        const auto unreachable = isForFailedAddress ? late : std::string("a.html");
        scene.onFail = [&unreachable, isOnAnotherThread = isOnAnotherThread](Scene& at) { LoadPageFor(at, unreachable, isOnAnotherThread); };
        WKPageStopLoading(scene.page);
        scene.RunUntil({"\nfinish"});
        if (isForFailedAddress) scene.Expect("x", "0 " + late + " from " + late, 1);
        else scene.Expect("x", "1 a.html from a.html", 0);
    }
    {
        serve();
        BackScene scene(late);
        scene.Go(-1);
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), "\naction | " + late + " - b.html " + late + " 0.10");
        scene.Expect("B", "1 b.html from b.html", 0);
    }
    {
        serve();
        BackScene scene(late);
        goBack(scene);
        scene.LoadURL("a.html");
        scene.RunUntil({"\nfinish"});
        Require(scene.Take().starts_with(kCancelled + late + " | a.html - b.html a.html 0.10" + AskedOver("b.html", "a.html")));
        scene.Expect("A", "1 a.html from a.html", 0);
    }
    {
        serve();
        BackScene scene(late);
        goBack(scene);
        WKPageReload(scene.page);
        scene.RunUntil({"\nfinish"});
        Require(scene.Take().ends_with(ShownAs("b.html", "0.50")));
        scene.Expect("B", "0 " + late + " from " + late, 1);
    }
}

void TestIgnoredQuestions() {
    const Scene::Answer ignore = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
    ServeTwo("page");
    {
        ItemScene scene({"page"});
        scene.onAction = ignore;
        WKPageReload(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), "\naction | page - - page 0.10");
        RequireText(StateOf(scene), "\nstate | - - - - 0.00");
        scene.Expect("", "0 page from page", 0);
    }
    BackScene scene("page");
    scene.onAction = ignore;
    scene.Go(-1);
    RunUntilIdle();
    RequireText(scene.Take(), "\naction | page - b.html page 0.10");
    scene.Expect("B", "1 b.html from b.html", 0);
    ShowPageFor(scene, "page");
    scene.Wait();
    scene.Expect("x", "2 page from page", 0);

    BackScene next("page");
    next.onAction = [](Scene& at, const void*) { ShowPageFor(at, "page"); };
    next.GoAndWait(-1);
    next.Expect("x", "0 page from page", 1);
}

void TestScale() {
    ServeTwo("page");
    ItemScene scene;
    const auto expect = [&scene](double scale) { Require(WKPageGetScaleFactor(scene.page) == scale); };
    scene.RunURL("page");
    WKViewSetPageScaleFactor(scene.view, 2);
    scene.RunURL("b.html");
    expect(1);
    scene.EndProcess();
    scene.Reload();
    expect(1);
    WKViewSetPageScaleFactor(scene.view, 3);
    scene.GoAndWait(-1);
    expect(2);
    WKViewSetPageScaleFactor(scene.view, 1.5);
    scene.Reload();
    expect(1.5);
    scene.EndProcess();
    scene.GoAndWait(1);
    expect(3);
    scene.EndProcess();
    scene.GoAndWait(-1);
    expect(1.5);
}

void TestProcessSwaps() {
    const auto other = AddressOnLocalhost("b.html");
    const auto show = [&other](ItemScene& scene) {
        SwapOnNavigation(scene);
        for (const auto& address : {other, std::string("a.html")}) {
            scene.LoadAlternate("<title>x</title>", address, address);
            scene.Wait();
        }
    };
    {
        ItemScene scene;
        show(scene);
        Require(scene.GoAndWait(-1).ends_with("\nfinish | " + other + " - " + other + " - 1.00"));
        scene.Expect("B", "0 " + other + " from " + other, 1);
    }
    ItemScene scene;
    show(scene);
    scene.EndProcess();
    scene.Reload();
    scene.Expect("A", "1 a.html from a.html", 0);
    scene.Go(-1);
    RequireText(NetworkScene::NextStop(), "WKFramePolicyListenerUse: a process swap on navigation not implemented");
}

void TestUnsupportedItems() {
    ServeTwo("page");
    {
        ItemScene scene({"page", "b.html"});
        const Owned encoding(WKStringCreateWithUTF8CString("utf-8"));
        WKPageSetCustomTextEncodingName(scene.page, encoding.Get());
        scene.Go(-1);
        RequireText(NetworkScene::NextStop(), "NKWebKit page load: a custom text encoding not implemented");
    }
    ItemScene scene;
    ShowPageFor(scene, "ftp://a.test/");
    scene.Wait();
    scene.EndProcess();
    WKPageReload(scene.page);
    RequireText(NetworkScene::NextStop(), "NKWebKit page load: an address with the scheme \"ftp\" not implemented");
}

}  // namespace

int main() {
    RunNetworkTests({&TestLostProcess, &TestFiles, &TestRedirects, &TestFailures, &TestStops, &TestIgnoredQuestions, &TestScale, &TestProcessSwaps, &TestUnsupportedItems});
}
