#include "prx/libSceNKWebKit/tests/PageLoadSignInScene.hpp"

namespace {

using namespace PageLoadServer;

void TestKeptLogin() {
    const Store store, other;
    SignInScene scene(store.Get()), foreign(other.Get(), false);
    ServeRefused("one/a.html", "x");
    scene.answers = {Use("name", "word")};
    const auto asked = scene.RunURL("one/a.html");
    RequireText(asked, "\nstart | one/a.html one/a.html - - 0.10\nsign one/a.html 127.0.0.1 'x' 1 2 after 0 | one/a.html one/a.html - - 0.10\nresponse shown | one/a.html one/a.html - - 0.10\nfinish | one/a.html - one/a.html - 1.00");

    server->Serve("one/b.html", {PageOf("<title>B</title>")});
    server->Serve("one/deep/c.html", {PageOf("<title>C</title>")});
    server->Serve("b.html", {PageOf("<title>B</title>")});
    RequireText(scene.Visit("one/b.html"), "/one/b.html" + Known() + "\nB");
    RequireText(scene.Visit("one/deep/c.html"), "/one/deep/c.html" + Known() + "\nC");
    RequireText(scene.Visit("b.html"), "/b.html\nB");
    ServeRefused("two/a.html", "x");
    RequireText(scene.Visit("two/a.html"), "/two/a.html\n/two/a.html" + Known() + "\nIn");
    RequireText(scene.Visit("two/a.html"), "/two/a.html" + Known() + "\nIn");
    ServeRefused("three/a.html", "x", 2);
    RequireText(scene.Visit("three/a.html", {&Reject}), AskedIn("three/a.html", "x", 1) + "/three/a.html\n/three/a.html" + Known() + "\nRefused");
    server->Serve("three/a.html", {PageOf("<title>In</title>")});
    RequireText(scene.Visit("three/a.html"), "/three/a.html\nIn");
    RequireText(scene.Visit("one/b.html"), "/one/b.html\nB");
    ServeRefused("two/a.html", "x");
    RequireText(scene.Visit("two/a.html", {Use("name", "word")}), AskedIn("two/a.html", "x") + "/two/a.html\n/two/a.html" + Known() + "\nIn");
    RequireText(scene.Visit("one/b.html"), "/one/b.html" + Known() + "\nB");
    ServeRefused("two/b.html", "y");
    RequireText(scene.Visit("two/b.html", {&Reject}), "sign two/b.html 127.0.0.1 'y' 1 2 after 0\n/two/b.html" + Known() + "\nRefused");

    RequireText(foreign.Visit("one/b.html"), "/one/b.html\nB");
    NetworkScene shared(WKRetain(scene.context.Get()), nullptr, store.Get());
    server->TakeRequests();
    shared.RunURL("one/b.html");
    RequireText(SignInScene::Requests(), "/one/b.html" + Known() + "\n");
}

void TestReloads() {
    const std::string path = "k/a.html", plain = "/k/a.html\n", known = "/k/a.html" + Known() + "\n", question = AskedIn(path, "k");
    const auto requireHeader = [](const SignInScene& scene, const char* name, const std::string& value, std::size_t count) {
        Require(scene.lastRequests.size() == count);
        for (const auto& request : scene.lastRequests) RequireText(LineOf(request, name), value);
    };
    for (const bool isKept : {true, false}) {
        const Store store;
        SignInScene scene(store.Get());
        const auto use = Use("name", "word", isKept ? 1 : 0);
        const auto answers = isKept ? std::deque<SignInAnswer>{} : std::deque{use};
        const auto again = (isKept ? "" : question + plain) + known + "In";
        const auto serve = [&] {
            if (isKept) server->Serve(path, {PageOf("<title>In</title>")});
            else ServeRefused(path, "k");
        };
        ServeRefused(path, "k");
        RequireText(scene.Visit(path, {use}), question + plain + known + "In");
        requireHeader(scene, "Cache-Control", "-", 2);
        const auto requireVisit = [&](const auto& visit, const char* header) {
            serve();
            RequireText(visit(), again);
            requireHeader(scene, "Cache-Control", header, isKept ? 1 : 2);
        };
        const bool sendsMore = Program() >= ProgramSdk::Sdk900;
        requireVisit([&] { return scene.VisitAgain(&WKPageReload, answers); }, "-");
        requireVisit([&] { return scene.Visit(path, answers); }, "max-age=0");
        requireVisit([&] { return scene.VisitAgain(&WKPageReloadFromOrigin, answers); }, sendsMore ? "no-cache" : "-");
        requireVisit([&] { return scene.Visit(path, answers); }, "no-cache");
        scene.Visit("a.html");
        serve();
        RequireText(scene.VisitItem(-1, answers), again);
        scene.VisitItem(1);
        serve();
        RequireText(scene.VisitItem(-1, answers), again);
    }

    const Store store;
    SignInScene scene(store.Get());
    ServeRefused(path, "k", 2);
    RequireText(scene.Visit(path, {&Reject}), question + plain + "Refused");
    RequireText(scene.VisitAgain(&WKPageReload, {Use("name", "word", 0)}), question + plain + known + "In");
    const auto named = AddressWithName(path);
    const auto requireIn = [&](const auto& visit) {
        ServeRefused(path, "k");
        RequireText(visit(), plain + known + "In");
    };
    requireIn([&] { return scene.Visit(named); });
    requireIn([&] { return scene.VisitAgain(&WKPageReload); });
    scene.Visit("a.html");
    requireIn([&] { return scene.VisitItem(-1); });
}

void TestAnswers() {
    const Store store;
    SignInScene scene(store.Get());
    const auto refused = AskedIn("k/a.html", "k") + "/k/a.html\nRefused";
    for (const std::uint32_t persistence : {0u, 3u}) {
        ServeRefused("k/a.html", "k");
        RequireText(scene.Visit("k/a.html", {Use("name", "word", persistence)}), AskedIn("k/a.html", "k") + "/k/a.html\n/k/a.html" + Known() + "\nIn");
        RequireText(scene.Visit("k/a.html"), "/k/a.html\nIn");
    }
    server->Serve("k/a.html", {Refusal(BasicOf("k"))});
    const SignInAnswer nothing = [](const void* listener) { WKAuthenticationDecisionListenerUseCredential(listener, nullptr); };
    for (const auto& answer : {SignInAnswer(&Reject), nothing, Use("", "")}) RequireText(scene.Visit("k/a.html", {answer}), refused);
    const auto cancelled = AskedIn("k/a.html", "k") + CancelText("k/a.html") + "/k/a.html\n" + (Program() == ProgramSdk::Sdk900 ? "Refused" : "Network Error");
    for (const auto& answer : {SignInAnswer(&Cancel), SignInAnswer([](const void*) {})}) RequireText(scene.Visit("k/a.html", {answer}), cancelled);
    RequireText(scene.Visit("k/a.html", {[](const void* listener) { Reject(listener); Cancel(listener); }}), refused);
    scene.maySignIn = false;
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nRefused");
    Require(std::exchange(scene.asked, {}) == "127.0.0.1 'k' 1 2");
    scene.maySignIn = true;

    ServeRefused("k/a.html", "k", 3);
    RequireText(scene.Visit("k/a.html", {Use("name", ""), Use("", "word", 2), Use("n\xc3\xa4me", "word", 2)}),
        AskedIn("k/a.html", "k") + AskedIn("k/a.html", "k", 1) + AskedIn("k/a.html", "k", 2) + "/k/a.html\n/k/a.html Basic " + Base64Of("name:") + "\n/k/a.html Basic " + Base64Of(":word") + "\n/k/a.html Basic " + Base64Of("n\xc3\xa4me:word") + "\nIn");
    ServeRefused("k/a.html", "k");
    const auto last = " Basic " + Base64Of("n\xc3\xa4me:word") + "\n";
    RequireText(scene.Visit("k/a.html", {&Reject}), AskedIn("k/a.html", "k") + "/k/a.html" + last + "Refused");
    server->Serve("k/a.html", {PageOf("<title>In</title>")});
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nIn");

    server->Serve("k/a.html", {Refusal(BasicOf("k"))});
    scene.ListenToChallenges(false);
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nRefused");
    Require(scene.asked == "127.0.0.1 'k' 1 2");
    WKPageLoaderClientV6 client{};
    client.base = {6, static_cast<Scene*>(&scene)};
    client.didFinishLoadForFrame = [](const void*, const void*, const void*, const void* clientInfo) APS5_VABI { SceneOf(clientInfo).Add("finish"); };
    WKPageSetPageLoaderClient(scene.page, &client.base);
    scene.asked.clear();
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nRefused");
    Require(scene.asked.empty());
}

void TestOpenQuestion() {
    const Store store;
    SignInScene scene(store.Get());
    const auto serve = [](const char* realm) {
        ServeRefused("k/a.html", realm);
        ServeRefused("k/b.html", realm);
        server->TakeRequests();
    };
    serve("one");
    scene.LoadUntilAsked("k/a.html");
    Require(server->TakeRequests().size() == 1 && scene.Take().find("finish") == std::string::npos);
    std::thread([&scene] { Use("name", "word")(scene.kept.front()); }).join();
    Use("name", "wrong")(scene.kept.front());
    scene.RunUntil({"\nfinish"});
    RequireText(SignInScene::Requests() + TitleOf(scene), "/k/a.html" + Known() + "\nIn");
    scene.Forget();

    serve("two");
    scene.LoadUntilAsked("k/a.html");
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nfail WebKitErrorDomain 302 'Load request cancelled' k/a.html"});
    Use("late", "word")(scene.kept.front());
    scene.Take();
    scene.RunURL("a.html");
    RequireText(SignInScene::Requests(), "/k/a.html" + Known() + "\n/a.html\n");
    scene.Forget();
    RequireText(scene.Visit("k/a.html"), "/k/a.html" + Known() + "\nIn");

    serve("three");
    scene.LoadUntilAsked("k/a.html");
    scene.LoadURL("a.html");
    scene.RunUntil({"\nfinish"});
    Require(TitleOf(scene) == "A");
    Cancel(scene.kept.front());
    scene.Forget();
    RunUntilIdle();
    Require(TitleOf(scene) == "A" && scene.Take().find("Curl") == std::string::npos);

    for (const bool cancels : {false, true}) {
        const Store fresh;
        SignInScene joined(fresh.Get());
        serve("four");
        joined.LoadUntilAsked("k/a.html");
        joined.LoadURL("k/b.html");
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        while (joined.events.find("\nstart | k/b.html") == std::string::npos && std::chrono::steady_clock::now() < end) RunUntilIdle();
        std::vector<std::string> requests;
        while (requests.size() < 2 && std::chrono::steady_clock::now() < end) {
            for (auto& request : server->TakeRequests()) requests.push_back(std::move(request));
            RunUntilIdle();
        }
        for (int turn = 0; turn < 50; ++turn) {
            RunUntilIdle();
            WaitShortly();
        }
        Require(joined.kept.size() == 1);
        joined.Take();
        if (cancels) Cancel(joined.kept.front());
        else Use("name", "word")(joined.kept.front());
        joined.RunUntil({cancels ? "\nfail " : "\nfinish"});
        joined.Take();
        joined.RunURL("a.html");
        RequireText(SignInScene::Requests(), (cancels ? "" : "/k/b.html" + Known() + "\n") + "/a.html\n");
    }

    const Store ended;
    std::vector<const void*> kept;
    {
        SignInScene closed(ended.Get());
        serve("five");
        closed.LoadUntilAsked("k/a.html");
        WKPageClose(closed.page);
        Use("name", "word")(closed.kept.front());
        RunUntilIdle();
        SignInScene gone(ended.Get());
        ServeRefused("k/a.html", "five");
        gone.LoadUntilAsked("k/a.html");
        kept = std::exchange(gone.kept, {});
        SignInScene terminated(ended.Get());
        serve("six");
        terminated.LoadUntilAsked("k/a.html");
        terminated.EndAndLoad("a.html");
        terminated.RunUntil({"\nfinish"});
        Use("name", "word")(terminated.kept.front());
        RunUntilIdle();
        Require(TitleOf(terminated) == "A");
    }
    Use("name", "word")(kept.front());
    WKRelease(kept.front());
    RunUntilIdle();
    server->TakeRequests();
}

void TestMethods() {
    const Store store;
    SignInScene scene(store.Get());
    const std::string digest = " Digest username=\"name\"\n";
    server->Serve("d/a.html", {Refusal(DigestOf("d")), Refusal(DigestOf("d")), PageOf("<title>In</title>")});
    RequireText(scene.Visit("d/a.html", {Use("name", "word")}), "sign d/a.html 127.0.0.1 'd' 1 3 after 0\n/d/a.html\n/d/a.html\n/d/a.html" + digest + "In");
    server->Serve("d/b.html", {Refusal(DigestOf("d")), Refusal(DigestOf("d")), PageOf("<title>In</title>")});
    RequireText(scene.Visit("d/b.html"), "/d/b.html\n/d/b.html\n/d/b.html" + digest + "In");
    server->Serve("both", {Refusal(BasicOf("one") + DigestOf("two"))});
    RequireText(scene.Visit("both", {&Reject}), "sign both 127.0.0.1 'one' 1 3 after 0\n/both\nRefused");
    server->Serve("ntlm", {Refusal("WWW-Authenticate: NTLM\r\n")});
    RequireText(scene.Visit("ntlm", Program() == ProgramSdk::Sdk900 ? std::deque<SignInAnswer>{} : std::deque<SignInAnswer>{&Reject}), (Program() == ProgramSdk::Sdk900 ? "" : "sign ntlm 127.0.0.1 '' 1 5 after 0\n") + std::string("/ntlm\nRefused"));
    server->Serve("none", {Refusal("")});
    RequireText(scene.Visit("none"), "/none\nRefused");
    server->Serve("other", {Refusal("WWW-Authenticate: Unheard realm=\"x\"\r\n")});
    RequireText(scene.Visit("other"), "/other\nRefused");
}

void TestRealms() {
    struct Row {
        const char* challenge;
        const char* realm;
    };
    const Store store;
    SignInScene scene(store.Get());
    for (const auto& [challenge, realm] : {Row{"Basic realm=\"with, a comma\"", "\"with"}, Row{"Basic realm=\"say \\\"hi\\\"\"", "say \\\"hi\\\""}, Row{"Basic", ""}, Row{"Basic realm=plain", "plain"}, Row{"Basic REALM=\"loud\"", "loud"},
             Row{"Basic realm=\"\"", ""}, Row{"Basic realm=\"", "\""}, Row{"Basic charset=\"UTF-8\", realm=\"late\"", "late"}, Row{"Basic realm=\"gr\xfc\xdf\"", "gr\xc3\xbc\xc3\x9f"}, Row{"Basic realm=\"  wide  \"", "  wide  "}}) {
        server->Serve("k/a.html", {Refusal("WWW-Authenticate: " + std::string(challenge) + "\r\n")});
        RequireText(scene.Visit("k/a.html", {&Reject}), AskedIn("k/a.html", realm) + "/k/a.html\nRefused");
    }
    server->Serve("k/a.html", {Refusal("WWW-Authenticate: Basic\r\n"), PageOf("<title>In</title>")});
    scene.Visit("k/a.html", {Use("name", "word")});
    server->Serve("l/a.html", {Refusal("WWW-Authenticate: Basic\r\n"), PageOf("<title>In</title>")});
    RequireText(scene.Visit("l/a.html"), "/l/a.html\n/l/a.html" + Known() + "\nIn");
    server->Serve("m/a.html", {Refusal(BasicOf("")), PageOf("<title>In</title>")});
    RequireText(scene.Visit("m/a.html", {&Reject}), AskedIn("m/a.html", "") + "/m/a.html\nRefused");
}

void TestCookies() {
    const Store store;
    SignInScene scene(store.Get());
    server->Serve("k/a.html", {Refusal(BasicOf("k"), "Set-Cookie: one=1; Path=/\r\n"), PageOf("<title>In</title>")});
    scene.answers = {Use("name", "word")};
    server->TakeRequests();
    scene.RunURL("k/a.html");
    scene.RunURL("a.html");
    const auto requests = server->TakeRequests();
    Require(requests.size() == 3 && LineOf(requests[0], "Cookie") == "-" && LineOf(requests[1], "Cookie") == "-" && LineOf(requests[2], "Cookie") == "one=1");
}

void TestClear() {
    const Store store;
    SignInScene scene(store.Get());
    ServeRefused("k/a.html", "k");
    scene.Visit("k/a.html", {Use("name", "word")});
    const auto clear = [&scene] { WKContextClearCachedCredentials(scene.context.Get()); };
    if (Program() >= 0x06000000) return RequireText(Stopped(clear), "WKContextClearCachedCredentials: a program for 6.00 or later not implemented");
    const Owned unused(WKContextCreate());
    WKContextClearCachedCredentials(unused.Get());
    RunUntilIdle();
    RequireText(scene.Visit("k/a.html"), "/k/a.html" + Known() + "\nIn");
    clear();
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nIn");
}

void TestExit() {
    const Store store;
    auto& scene = *new SignInScene(store.Get());
    ServeRefused("one/a.html", "one");
    scene.Visit("one/a.html", {Use("name", "word")});
    server->Serve("two/a.html", {Refusal(BasicOf("two"))});
    scene.LoadUntilAsked("two/a.html");
}

}  // namespace

int main() {
    RunNetworkTests({&TestKeptLogin, &TestReloads, &TestAnswers, &TestOpenQuestion, &TestMethods, &TestRealms, &TestCookies, &TestClear, &TestExit});
}
