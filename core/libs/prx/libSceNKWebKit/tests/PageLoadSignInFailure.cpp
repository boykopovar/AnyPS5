#include "prx/libSceNKWebKit/tests/PageLoadSignInScene.hpp"

namespace {

using namespace PageLoadServer;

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

}  // namespace

int main() {
    RunNetworkTests({&TestFailuresOfNamedAddresses, &TestNetworkActivity});
}
