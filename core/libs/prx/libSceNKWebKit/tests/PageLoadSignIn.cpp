#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

using SignInAnswer = std::function<void(const void* listener)>;

SignInAnswer Use(const char* user, const char* password, std::uint32_t persistence = 1) {
    return [=](const void* listener) {
        const Owned userRef(WKStringCreateWithUTF8CString(user)), passwordRef(WKStringCreateWithUTF8CString(password));
        WKAuthenticationDecisionListenerUseCredential(listener, Owned(WKCredentialCreate(userRef.Get(), passwordRef.Get(), persistence)).Get());
    };
}

void Cancel(const void* listener) { WKAuthenticationDecisionListenerCancel(listener); }
void Reject(const void* listener) { WKAuthenticationDecisionListenerRejectProtectionSpaceAndContinue(listener); }

std::string AreaText(const void* space) {
    Require(WKGetTypeID(space) == WKProtectionSpaceGetTypeID());
    Require(WKProtectionSpaceGetReceivesCredentialSecurely(space) == (WKProtectionSpaceGetAuthenticationScheme(space) == 3) && !WKProtectionSpaceCopyCertificateInfo(space));
    const auto port = std::to_string(WKProtectionSpaceGetPort(space));
    return TextOf(Owned(WKProtectionSpaceCopyHost(space))) + (server->root.find(":" + port + "/") == std::string::npos ? ":" + port : "") + " '" + TextOf(Owned(WKProtectionSpaceCopyRealm(space))) + "' "
        + std::to_string(WKProtectionSpaceGetServerType(space)) + " " + std::to_string(WKProtectionSpaceGetAuthenticationScheme(space)) + (WKProtectionSpaceGetIsProxy(space) ? " proxy" : "");
}

struct SignInScene : NetworkScene {
    explicit SignInScene(const void* dataStore, bool asks = true) : NetworkScene(WKContextCreate(), nullptr, dataStore) {
        if (asks) ListenToChallenges();
    }
    SignInScene(const SignInScene& related, bool asks) : NetworkScene(&related) {
        if (asks) ListenToChallenges();
    }
    ~SignInScene() { Forget(); }

    static SignInScene& Of(const void* clientInfo) { return static_cast<SignInScene&>(SceneOf(clientInfo)); }

    void ListenToChallenges(bool canAsk = true) {
        WKPageNavigationClientV3 client{};
        client.base = {3, static_cast<Scene*>(this)};
        client.didStartProvisionalNavigation = &Started;
        client.didReceiveServerRedirectForProvisionalNavigation = &Redirected;
        client.decidePolicyForNavigationResponse = &DecideResponse;
        client.didFinishNavigation = &Finished;
        client.didFailProvisionalNavigation = &Failed;
        client.didFailNavigation = &Broken;
        client.canAuthenticateAgainstProtectionSpace = [](const void* page, const void* space, const void* clientInfo) APS5_VABI {
            auto& scene = Of(clientInfo);
            Require(page == scene.page);
            scene.asked = AreaText(space);
            return scene.maySignIn;
        };
        if (canAsk) client.didReceiveAuthenticationChallenge = [](const void* page, const void* challenge, const void* clientInfo) APS5_VABI {
            auto& scene = Of(clientInfo);
            Require(page == scene.page && WKGetTypeID(challenge) == WKAuthenticationChallengeGetTypeID());
            Require(WKAuthenticationChallengeIsForMainResource(challenge) && WKAuthenticationChallengeIsInMainFrame(challenge));
            const auto* const proposed = WKAuthenticationChallengeGetProposedCredential(challenge);
            Require(TextOf(Owned(WKCredentialCopyUser(proposed))).empty());
            const auto area = AreaText(WKAuthenticationChallengeGetProtectionSpace(challenge));
            Require(std::exchange(scene.asked, {}) == area);
            scene.Add("sign " + AddressOf(Owned(WKAuthenticationChallengCopyRequestURL(challenge))) + " " + area + " after " + std::to_string(WKAuthenticationChallengeGetPreviousFailureCount(challenge)));
            const auto* const listener = WKAuthenticationChallengeGetDecisionListener(challenge);
            Require(!scene.answers.empty());
            const auto answer = std::move(scene.answers.front());
            scene.answers.pop_front();
            if (answer) answer(listener);
            else scene.kept.push_back(WKRetain(listener));
        };
        WKPageSetPageNavigationClient(page, &client.base);
    }

    void Forget() {
        for (const auto* listener : std::exchange(kept, {})) WKRelease(listener);
    }

    std::string Visit(const std::string& address, std::deque<SignInAnswer> given = {}) {
        Take();
        answers = std::move(given);
        server->TakeRequests();
        const auto reached = RunURL(address);
        Require(answers.empty());
        std::string summary;
        for (std::size_t start = 1, end = 0; end != std::string::npos; start = end + 1) {
            end = reached.find('\n', start);
            const auto line = reached.substr(start, reached.find(" | ", start) - start);
            if (line.starts_with("sign ") || line.starts_with("fail ") || line == "redirect") summary += line + "\n";
        }
        return summary + Requests() + TitleOf(*this);
    }

    static std::string Requests() {
        std::string text;
        for (const auto& request : server->TakeRequests()) {
            text += request.substr(4, request.find(" HTTP/") - 4);
            for (const auto* const name : {"Authorization", "Proxy-Authorization"}) {
                const auto login = LineOf(request, name);
                if (login == "-") continue;
                text += " " + (login.starts_with("Digest ") ? login.substr(0, login.find(',')) : login);
            }
            text += "\n";
        }
        return text;
    }

    void LoadUntilAsked(const std::string& address) {
        answers = {nullptr};
        LoadURL(address);
        RunUntil({"\nsign "});
        Require(kept.size() == 1);
    }

    std::deque<SignInAnswer> answers;
    std::vector<const void*> kept;
    std::string asked;
    bool maySignIn = true;
};

const std::string& Known() {
    static const auto& text = *new const std::string(" Basic " + Base64Of("name:word"));
    return text;
}

Reply Refusal(const std::string& challenges, const std::string& more = "") {
    return PageOf("<title>Refused</title>", "Content-Type: text/html\r\n" + challenges + more, "401 Unauthorized");
}

std::string BasicOf(const std::string& realm) { return "WWW-Authenticate: Basic realm=\"" + realm + "\"\r\n"; }
std::string DigestOf(const std::string& realm) { return "WWW-Authenticate: Digest realm=\"" + realm + "\", nonce=\"abc123\", qop=\"auth\", algorithm=MD5\r\n"; }
std::string AskedIn(const std::string& address, const std::string& realm, int failures = 0) { return "sign " + address + " 127.0.0.1 '" + realm + "' 1 2 after " + std::to_string(failures) + "\n"; }

void ServeRefused(const std::string& path, const std::string& realm, int refusals = 1) {
    std::deque<Reply> list(static_cast<std::size_t>(refusals), Refusal(BasicOf(realm)));
    list.push_back(PageOf("<title>In</title>"));
    server->Serve(path, std::move(list));
}

std::string CancelText(const std::string& address, bool isOfProxy = false) {
    if (Program() == ProgramSdk::Sdk900) return "fail WebKitErrorDomain 302 'Load request cancelled' " + address + "\n";
    return "fail CurlErrorDomain " + std::string(isOfProxy ? "5 'Could not resolve proxy name' " : "6 'Could not resolve hostname' ") + address + "\n";
}

struct Store {
    Owned reference{WKWebsiteDataStoreCreateNonPersistentDataStore()};
    const void* Get() const { return reference.Get(); }
};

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
    Use("name", "word")(scene.kept.front());
    RunUntilIdle();
    Require(server->TakeRequests().size() == 1);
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
        Require(SignInScene::Requests() == (cancels ? "" : "/k/b.html" + Known() + "\n"));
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

void TestNamesInAddresses() {
    const Store store;
    SignInScene scene(store.Get());
    const auto at = [](const std::string& name, const std::string& path) { return "http://" + name + "@" + server->root.substr(7) + path; };
    ServeRefused("k/a.html", "k");
    RequireText(scene.Visit(AddressWithName("k/a.html")), "/k/a.html\n/k/a.html" + Known() + "\nIn");
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nIn");
    ServeRefused("k/a.html", "k");
    RequireText(scene.Visit(at("na%6de:w%6frd", "k/a.html")), "/k/a.html\n/k/a.html" + Known() + "\nIn");
    ServeRefused("k/a.html", "k");
    RequireText(scene.Visit(at(":word", "k/a.html")), "/k/a.html\n/k/a.html Basic " + Base64Of(":word") + "\nIn");
    ServeRefused("k/a.html", "k");
    RequireText(scene.Visit(at("name", "k/a.html"), {&Reject}), AskedIn("k/a.html", "k") + "/k/a.html\nRefused");
    ServeRefused("k/a.html", "k", 2);
    RequireText(scene.Visit(at("name:wrong", "k/a.html"), {&Reject}), AskedIn("k/a.html", "k", 1) + "/k/a.html\n/k/a.html Basic " + Base64Of("name:wrong") + "\nRefused");
    server->Serve("k/a.html", {PageOf("<title>In</title>")});
    RequireText(scene.Visit(at("name:wrong", "k/a.html")), "/k/a.html\nIn");
    RequireText(scene.Visit("k/a.html"), "/k/a.html\nIn");

    ServeRefused("k/a.html", "k");
    scene.Visit("k/a.html", {Use("name", "word")});
    RequireText(scene.Visit(at("name:wrong", "k/a.html")), "/k/a.html\nIn");
    RequireText(scene.Visit("k/a.html"), "/k/a.html Basic " + Base64Of("name:wrong") + "\nIn");
    ServeRefused("k/a.html", "k", 2);
    RequireText(scene.Visit("k/a.html", {&Reject}), AskedIn("k/a.html", "k") + "/k/a.html Basic " + Base64Of("name:wrong") + "\nRefused");
    RequireText(scene.Visit("k/a.html", {&Reject}), AskedIn("k/a.html", "k") + "/k/a.html\nRefused");
}

void TestRedirectsOfNamedAddresses() {
    const Store store;
    SignInScene scene(store.Get());
    const auto wrong = "http://name:wrong@" + server->root.substr(7);
    ServeRefused("kept/a.html", "kept");
    scene.Visit("kept/a.html", {Use("name", "word")});
    for (const auto& base : {std::string("/"), server->root}) {
        const std::string area = base == "/" ? "relative" : "absolute";
        server->Serve("to/" + area, {RedirectTo(base + area + "/a.html")});
        ServeRefused(area + "/a.html", area);
        RequireText(scene.Visit(AddressWithName("to/" + area), {&Reject}), "redirect\n" + AskedIn(area + "/a.html", area) + "/to/" + area + "\n/" + area + "/a.html\nRefused");
        server->Serve("to/kept", {RedirectTo(base + "kept/a.html")});
        RequireText(scene.Visit(wrong + "to/kept"), "redirect\n/to/kept\n/kept/a.html" + Known() + "\nIn");
    }
}

void TestFailuresOfNamedAddresses() {
    const Store store;
    const auto run = [&](const std::string& address, const std::string& failure, const std::string& shown, std::deque<SignInAnswer> answers = {}) {
        SignInScene scene(store.Get());
        scene.RunURL("a.html");
        scene.answers = std::move(answers);
        const auto events = scene.RunURL(address);
        RequirePart(events, "\n" + failure + " | ");
        if (shown.find("name:") == std::string::npos) Require((events.substr(events.find("\n" + failure)) + TitleOf(scene)).find("name:") == std::string::npos);
        RequireText(AddressOf(Owned(WKPageCopyActiveURL(scene.page))), shown);
        RequireText(ItemsOf(scene), (shown == "a.html" ? "0 " : "1 ") + shown + " from " + shown);
    };
    server->Serve("k/a.html", {Refusal(BasicOf("k"))});
    const auto cancelled = CancelText("k/a.html");
    run("http://name:wrong@" + server->root.substr(7) + "k/a.html", cancelled.substr(0, cancelled.size() - 1), Program() == ProgramSdk::Sdk900 ? "a.html" : "k/a.html", {&Cancel});
    const auto refused = UnusedAddress();
    run("http://name:word@" + refused.substr(7), "fail CurlErrorDomain 7 'Couldn't connect to server' " + refused, refused);
    server->Serve("empty", {{""}});
    run(AddressWithName("empty"), "fail CurlErrorDomain 52 'Server returned nothing (no headers, no data)' empty", "empty");
    server->Serve("part", {PartOf("<title>Part</title>", false)});
    run(AddressWithName("part"), "broken CurlErrorDomain 18 'Transferred a partial file' part", AddressWithName("part"));
    if (Program() == ProgramSdk::Sdk800 || Program() == ProgramSdk::Sdk900) {
        server->Serve("ftp", {RedirectTo("ftp://127.0.0.1/a")});
        run(AddressWithName("ftp"), "fail WebKitInternal 0 'FTP URLs are disabled' " + AddressWithName("ftp"), AddressWithName("ftp"));
    }
}

void TestNetworkActivity() {
    const Store store;
    SignInScene scene(store.Get());
    scene.ListenToState();
    const auto next = [&] { return NamesOf(scene.RunURL("a.html")); };
    const std::string shown = "loading start network response loading finish network ";
    RequireText(next(), shown);
    const auto visit = [&](const std::string& address, std::deque<SignInAnswer> answers = {}) {
        scene.answers = std::move(answers);
        return NamesOf(scene.RunURL(address));
    };
    const std::string errorPage = "loading start network loading finish ";
    const std::string cancelled = Program() == ProgramSdk::Sdk900 ? "loading fail network " : "loading fail " + errorPage;
    server->Serve("k/a.html", {Refusal(BasicOf("k"))});
    RequireText(visit("k/a.html", {&Cancel}), "loading start network sign " + cancelled);
    RequireText(next(), shown);
    RequireText(visit("k/a.html", {Use("name", "wrong"), &Cancel}), "loading start network sign sign " + cancelled);
    RequireText(next(), shown);
    server->Serve("nowhere", {RedirectTo("")});
    RequireText(visit("nowhere"), "loading start network network loading fail ");
    RequireText(next(), shown);
    server->Serve("ftp", {RedirectTo("ftp://127.0.0.1/a")});
    RequireText(visit("ftp"), "loading start network " + std::string(Program() < 0x06000000 ? "redirect " : "") + "loading fail " + errorPage);
    RequireText(next(), shown);
    scene.answers = {nullptr};
    scene.LoadURL("k/a.html");
    scene.RunUntil({"\nsign "});
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequireText(NamesOf(scene.Take()), "loading start network sign network loading fail ");
    RequireText(next(), shown);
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

void TestRedirects() {
    const Store store;
    SignInScene scene(store.Get());
    const auto remote = AddressOnLocalhost("far.html");
    server->Serve("far.html", {PageOf("<title>Far</title>")});
    server->Serve("k/away", {Refusal(BasicOf("k")), RedirectTo(remote)});
    RequireText(scene.Visit("k/away", {Use("name", "word")}), AskedIn("k/away", "k") + "redirect\n/k/away\n/k/away" + Known() + "\n/far.html\nFar");
    RequireText(scene.Visit("k/away"), "redirect\n/k/away" + Known() + "\n/far.html\nFar");
    server->Serve("away", {RedirectTo(remote)});
    server->Serve("far.html", {Refusal(BasicOf("k"))});
    const auto askedFar = "sign " + remote + " localhost 'k' 1 2 after ";
    RequireText(scene.Visit(AddressWithName("away"), {&Reject}), "redirect\n" + askedFar + "0\n/away\n/far.html\nRefused");

    const auto known = AddressOnLocalhost("known/a.html");
    ServeRefused("known/a.html", "known");
    scene.Visit(known, {Use("name", "word")});
    RequireText(scene.Visit(known), "/known/a.html" + Known() + "\nIn");
    server->Serve("toknown", {RedirectTo(known)});
    ServeRefused("known/a.html", "known");
    RequireText(scene.Visit("toknown"), "redirect\n/toknown\n/known/a.html\n/known/a.html" + Known() + "\nIn");

    server->Serve("tok", {RedirectTo("/k/a.html")});
    server->Serve("k/a.html", {PageOf("<title>In</title>")});
    RequireText(scene.Visit("tok"), "redirect\n/tok\n/k/a.html" + Known() + "\nIn");
    server->Serve("tonamed", {RedirectTo(AddressWithName("named/a.html"))});
    ServeRefused("named/a.html", "named");
    RequireText(scene.Visit("tonamed"), "redirect\n/tonamed\n/named/a.html\n/named/a.html" + Known() + "\nIn");
    server->Serve("away", {RedirectTo(AddressOnLocalhost("back"))});
    server->Serve("back", {RedirectTo(server->root + "k/a.html")});
    RequireText(scene.Visit("away"), "redirect\nredirect\n/away\n/back\n/k/a.html" + Known() + "\nIn");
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

void TestProxy() {
    const Store store;
    SignInScene scene(store.Get());
    const std::string remote = "http://far.invalid/a.html";
    const std::string gate = "sign " + remote + " 127.0.0.1 'gate' 5 2 proxy after 0\n";
    const auto refusal = PageOf("<title>Refused</title>", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"gate\"\r\n", "407 Proxy Authentication Required");
    const auto shown = PageOf("<title>Far</title>");
    server->Serve("direct", {refusal});
    RequireText(scene.Visit("direct", {&Reject}), "sign direct :0 'gate' 5 2 proxy after 0\n/direct\nRefused");
    server->Serve("direct", {refusal, PageOf("<title>In</title>")});
    RequireText(scene.Visit("direct", {Use("name", "word")}), "sign direct :0 'gate' 5 2 proxy after 0\n/direct\n/direct\nIn");

    const auto setProxy = [&] {
        const Owned address(WKURLCreateWithUTF8CString(server->root.c_str()));
        WKWebsiteDataStoreEnableCustomNetworkProxySettings(store.Get(), address.Get(), nullptr);
    };
    setProxy();
    server->ServeTarget(remote, {refusal});
    RequireText(scene.Visit(remote, {&Reject}), gate + remote + "\nRefused");
    RequireText(scene.Visit(remote, {&Cancel}), gate + CancelText(remote, true) + remote + "\n" + (Program() == ProgramSdk::Sdk900 ? "Refused" : "Network Error"));
    server->ServeTarget(remote, {refusal, refusal, refusal, refusal, shown});
    RequireText(scene.Visit(remote, {Use("name", "wrong"), Use("name", "word", 0)}), gate + gate + remote + "\n" + remote + "\n" + remote + " Basic " + Base64Of("name:wrong") + "\n" + remote + "\n" + remote + Known() + "\nFar");
    RequireText(scene.Visit(remote), remote + Known() + "\nFar");

    server->ServeTarget("http://far.invalid/k/a.html", {Refusal(BasicOf("k")), shown});
    RequireText(scene.Visit("http://far.invalid/k/a.html", {Use("other", "word")}), "sign http://far.invalid/k/a.html far.invalid:80 'k' 1 2 after 0\nhttp://far.invalid/k/a.html" + Known() + "\nhttp://far.invalid/k/a.html Basic " + Base64Of("other:word") + Known() + "\nFar");
    setProxy();
    server->ServeTarget("http://far.invalid/k/a.html", {refusal, refusal, shown});
    const auto withLogin = "http://far.invalid/k/a.html Basic " + Base64Of("other:word");
    RequireText(scene.Visit("http://far.invalid/k/a.html", {Use("n@me", "w/r?#d%2540")}), "sign http://far.invalid/k/a.html 127.0.0.1 'gate' 5 2 proxy after 0\n" + withLogin + "\n" + withLogin + "\n" + withLogin + " Basic " + Base64Of("n@me:w/r?#d@") + "\nFar");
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
    RunNetworkTests({&TestKeptLogin, &TestAnswers, &TestOpenQuestion, &TestNamesInAddresses, &TestRedirectsOfNamedAddresses, &TestFailuresOfNamedAddresses, &TestNetworkActivity, &TestMethods, &TestRealms, &TestRedirects, &TestCookies, &TestClear, &TestProxy, &TestExit});
}
