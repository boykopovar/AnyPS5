#include "prx/libSceNKWebKit/tests/PageLoadSignInScene.hpp"

namespace {

using namespace PageLoadServer;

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
    server->ServeTarget("far.invalid:443", {refusal});
    scene.answers = {&Cancel};
    RequirePart(scene.RunURL("https://far.invalid/s.html"), "\nsign https://far.invalid/s.html 127.0.0.1 'gate' 5 2 proxy after 0");
}

void TestProxyOfSecurePage() {
    const Store store;
    const Owned proxy(WKURLCreateWithUTF8CString(server->root.c_str()));
    WKWebsiteDataStoreEnableCustomNetworkProxySettings(store.Get(), proxy.Get(), nullptr);
    SignInScene scene(store.Get());
    scene.ListenToChallenges(true, true);
    const std::string remote = "https://far.invalid/s.html", target = "far.invalid:443";
    const std::string gate = "sign " + remote + " 127.0.0.1 'gate' 5 2 proxy after 0";
    const auto refusal = PageOf("<title>Refused</title><p>proxy", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"gate\"\r\nConnection: close\r\n", "407 Proxy Authentication Required");

    server->ServeTarget(target, {refusal});
    scene.answers = {&Reject};
    const auto events = scene.RunURL(remote);
    RequirePart(events, "\n" + gate);
    RequirePart(events, "\nresponse shown");
    const auto failure = events.find("\nfail CurlErrorDomain 56 "), commit = events.find("\ncommit");
    Require(failure != std::string::npos && commit != std::string::npos && failure < commit && events.find("\ncommit", commit + 1) == std::string::npos);
    RequireText(TitleOf(scene), "Network Error");

    server->ServeTarget(target, {refusal, refusal, {"HTTP/1.1 200 Connection established\r\n\r\n"}});
    RequireText(scene.Visit(remote, {Use("name", "word")}), gate + "\nfail CurlErrorDomain 35 'SSL connect error' " + remote + "\n" + target + "\n" + target + "\n" + target + Known() + "\nNetwork Error");
}

void TestProxyChangedWhileItAsks() {
    const Store store;
    SignInScene scene(store.Get());
    Server second;
    const auto setProxy = [&store](const Server& proxy) {
        const Owned address(WKURLCreateWithUTF8CString(proxy.root.c_str()));
        WKWebsiteDataStoreEnableCustomNetworkProxySettings(store.Get(), address.Get(), nullptr);
    };
    const std::string remote = "http://far.invalid/a.html";
    const auto refusal = PageOf("", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"gate\"\r\n", "407 Proxy Authentication Required");
    setProxy(*server);
    server->ServeTarget(remote, {refusal});
    second.ServeTarget(remote, {refusal, PageOf("<title>Far</title>")});
    scene.LoadUntilAsked(remote);
    setProxy(second);
    Use("name", "word")(scene.kept.front());
    scene.RunUntil({"\nfinish"});
    RequireText(SignInScene::Requests(), remote + "\n");
    RequireText(SignInScene::TextOfRequests(second.TakeRequests()) + TitleOf(scene), remote + "\n" + remote + Known() + "\nFar");
}

void TestProxyLoginAfterItsStore() {
    const std::string remote = "http://far.invalid/a.html";
    const Store remaining;
    SignInScene last(remaining.Get());
    last.Visit("a.html");
    {
        const Store store;
        const Owned address(WKURLCreateWithUTF8CString(server->root.c_str()));
        WKWebsiteDataStoreEnableCustomNetworkProxySettings(store.Get(), address.Get(), nullptr);
        SignInScene first(store.Get(), last);
        const auto refusal = PageOf("", "Content-Type: text/html\r\nProxy-Authenticate: Basic realm=\"gate\"\r\n", "407 Proxy Authentication Required");
        server->ServeTarget(remote, {refusal, refusal, PageOf("<title>Far</title>")});
        first.Visit(remote, {Use("name", "word")});
    }
    RunUntilIdle();
    RequireText(last.Visit(remote), remote + Known() + "\nFar");
}

}  // namespace

int main() {
    RunNetworkTests({&TestNamesInAddresses, &TestRedirectsOfNamedAddresses, &TestRedirects, &TestProxy, &TestProxyOfSecurePage, &TestProxyChangedWhileItAsks, &TestProxyLoginAfterItsStore});
}
