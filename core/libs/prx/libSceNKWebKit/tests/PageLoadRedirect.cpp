#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"

namespace {

using namespace PageLoadServer;

void TestRedirect() {
    server->Serve("chain", {RedirectTo("/moved")});
    server->Serve("fragment", {RedirectTo("/a.html#y")});
    server->Serve("fragments", {RedirectTo("/moved#z")});
    NetworkScene scene;
    scene.ListenToHistory();
    const std::string moved = "\nresponse shown | a.html a.html - - 0.10\nnavigated a.html from moved | a.html a.html - - 0.50\nredirected moved to a.html | a.html a.html - - 0.50"
        "\ncommit | a.html - a.html - 0.50";
    const auto events = scene.RunURL("moved");
    RequirePart(events, AskedFor("moved") + "\naction | a.html a.html - - 0.10\nredirect | a.html a.html - - 0.10" + moved);
    RequirePart(events, "\ntitle A of moved | ");
    Require(events.find("\nfinish | a.html - a.html - 1.00") != std::string::npos);
    Require(TitleOf(scene) == "A" && ItemsOf(scene) == "0 a.html from moved");
    const auto* shown = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument();
    RequireText(NKWebKit::Text(NKWebKit::WtfAbi::ViewOf(shown->source.url.impl)), server->root + "a.html");

    scene.ListenToActions();
    scene.onStart = [](Scene& at) {
        at.onAction = [](Scene& asked, const void* listener) {
            RequireText(AddressOf(Owned(WKFrameCopyProvisionalURL(WKPageGetMainFrame(asked.page)))), "a.html");
            WKFramePolicyListenerUse(listener);
        };
    };
    RequirePart(scene.RunURL("moved"), "\naction a.html from moved | a.html a.html a.html - 0.10");

    NetworkScene next;
    for (const auto& [address, target] : {std::pair{"moved#x", "a.html#x"}, std::pair{"chain#x", "a.html#x"}, std::pair{"fragment#x", "a.html#y"}, std::pair{"fragments#x", "a.html#x"}})
        Require(next.RunURL(address).ends_with("\nfinish | " + std::string(target) + " - " + target + " - 1.00"));

    SwapOnNavigation(next);
    server->Serve("away", {RedirectTo(AddressOnLocalhost("a.html"))});
    RequireText(next.StopReason("away"), "WKFramePolicyListenerUse: a process swap on navigation not implemented");
}

void TestNamesInAddresses() {
    server->Serve("named", {RedirectTo(AddressWithName("a.html"))});
    server->Serve("named#x", {RedirectTo(AddressWithName("a.html"))});
    server->Serve("hop", {RedirectTo("moved")});
    const auto requireNoName = [](const std::vector<std::string>& requests) {
        for (const auto& request : requests) Require(request.find("name") == std::string::npos || request.starts_with("GET /named"));
        for (const auto& request : requests) Require(request.find("Authorization") == std::string::npos);
    };
    server->TakeRequests();
    NetworkScene scene;
    scene.ListenToHistory();
    scene.ListenToPolicy(false, true);
    auto events = scene.RunURL("named#x");
    Require(events.find("word") == std::string::npos);
    RequirePart(events, "\nredirect | a.html#x a.html#x - - 0.10\nv1 a.html#x text/html for a.html#x of a.html#x shown | ");
    RequirePart(events, "\nnavigated a.html#x from named#x | ");
    RequireText(ItemsOf(scene), "0 a.html#x from named#x");
    requireNoName(server->TakeRequests());

    for (const std::string path : {"moved", "hop"}) {
        const auto first = AddressWithName(path);
        NetworkScene next;
        next.ListenToHistory();
        next.ListenToActions();
        events = next.RunURL(first);
        RequirePart(events, "\naction " + first + " from " + first + " | " + first + " - - " + first + " 0.10");
        RequirePart(events, "\naction a.html from a.html | a.html ");
        RequirePart(events, "\nnavigated a.html from " + first + " | a.html ");
        Require(events.substr(events.find("\naction", 1)).find("word") > events.substr(events.find("\naction", 1)).find(" from "));
        RequireText(ItemsOf(next), "0 a.html from " + first);
        RequirePart(next.RunURL(first), "\naction a.html from " + first + " | a.html ");
        requireNoName(server->TakeRequests());
    }

    const auto named = AddressWithName("a.html");
    NetworkScene plain;
    plain.ListenToPolicy(false, true);
    events = plain.RunURL(named);
    RequirePart(events, "\nv1 a.html text/html for " + named + " of " + named + " shown | " + named + " ");
    Require(events.ends_with("\nfinish | " + named + " - " + named + " - 1.00"));
    RequireText(ItemsOf(plain), "0 " + named + " from " + named);
    requireNoName(server->TakeRequests());
}

}  // namespace

int main() {
    RunNetworkTests({&TestRedirect, &TestNamesInAddresses});
}
