#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

void TestPage() {
    server->Serve("empty.html", {PageOf("")});
    NetworkScene scene;
    RequireText(scene.RunURL("a.html"), AskedFor("a.html") + "\nresponse shown | a.html a.html - - 0.10" + ShownAs("a.html", "0.50"));
    Require(TitleOf(scene) == "A" && ItemsOf(scene) == "0 a.html from a.html" && SourceOf(scene) == "<title>A</title><p>a");

    const auto addressOf = [](const char* path) { return WKURLCreateWithUTF8CString((server->root + path).c_str()); };
    const Owned first(addressOf("a.html")), second(addressOf("b.html")), firstRequest(WKURLRequestCreateWithWKURL(first.Get())), secondRequest(WKURLRequestCreateWithWKURL(second.Get()));
    const std::pair<std::function<void()>, std::string> calls[] = {
        {[&] { WKPageLoadURLWithUserData(scene.page, second.Get(), first.Get()); }, "b.html"},
        {[&] { WKPageLoadURLWithShouldOpenExternalURLsPolicy(scene.page, first.Get(), true); }, "a.html"},
        {[&] { WKPageLoadURLRequest(scene.page, secondRequest.Get()); }, "b.html"},
        {[&] { WKPageLoadURLRequestWithUserData(scene.page, firstRequest.Get(), second.Get()); }, "a.html"},
    };
    for (const auto& [call, shown] : calls) {
        call();
        scene.RunUntil({"\nfinish"});
        Require(scene.Take().ends_with("\nfinish | " + shown + " - " + shown + " - 1.00") && TitleOf(scene) == (shown == "a.html" ? "A" : "B"));
    }
    RequirePart(scene.RunURL("empty.html"), ShownAs("empty.html", "0.10"));
    Require(TitleOf(scene).empty() && SourceOf(scene).empty());
}

void TestLongPage() {
    server->Serve("long.html", {PageOf("<p>" + std::string(300'000, 'x') + "<title>End</title>")});
    NetworkScene scene;
    Require(scene.RunURL("long.html").ends_with("\nfinish | long.html - long.html - 1.00"));
    Require(TitleOf(scene) == "End" && SourceOf(scene).size() == 300'000 + std::string_view("<p><title>End</title>").size());
    Require(scene.RunURL("chunked.html").ends_with("\nfinish | chunked.html - chunked.html - 1.00"));
    Require(TitleOf(scene) == "Chunks");
}

void TestDisconnected() {
    server->TakeRequests();
    NetworkScene scene;
    {
        const Environment disconnected("APS5_NET_DISCONNECTED", "1");
        RequirePart(scene.RunURL("a.html"), "\nfail CurlErrorDomain 6 'Couldn't resolve host name' a.html | ");
        RequireText(TitleOf(scene), "Network Error");
        Require(server->TakeRequests().empty());
    }
    Require(scene.RunURL("a.html").ends_with("\nfinish | a.html - a.html - 1.00"));
}

void TestAddressOverride() {
    const auto port = server->root.substr(16);
    const std::string first = "http://first.invalid" + port, second = "http://second.invalid" + port, lost = "http://lost.invalid" + port;
    server->Serve("away", {RedirectTo(second + "a.html")});
    server->Serve("lost", {RedirectTo(lost + "a.html")});
    server->TakeRequests();
    NetworkScene scene;
    Require(scene.RunURL(first + "a.html").ends_with("\nfinish | " + first + "a.html - " + first + "a.html - 1.00"));
    Require(scene.RunURL(first + "away").ends_with("\nfinish | " + second + "a.html - " + second + "a.html - 1.00"));
    RequirePart(scene.RunURL(first + "lost"), "\nfail CurlErrorDomain 6 'Couldn't resolve host name' " + lost + "a.html | ");
    const auto requests = server->TakeRequests();
    Require(requests.size() == 4);
    for (const std::size_t index : {0, 1, 3}) RequirePart(requests[index], "\r\nHost: first.invalid" + port.substr(0, port.size() - 1) + "\r\n");
    RequirePart(requests[2], "\r\nHost: second.invalid" + port.substr(0, port.size() - 1) + "\r\n");
    const Environment disconnected("APS5_NET_DISCONNECTED", "1");
    RequirePart(scene.RunURL(first + "a.html"), "\nfail CurlErrorDomain 6 'Couldn't resolve host name' " + first + "a.html | ");
    Require(server->TakeRequests().empty());
}

void TestOtherAddresses() {
    {
        NetworkScene scene;
        RequireText(scene.RunURL("about:blank"), AskedFor("about:blank") + ShownAs("about:blank", "0.10"));
        Require(ItemsOf(scene) == "0 about:blank from about:blank");
        RequireText(SourceOf(scene), "");
    }
    for (const bool isRefused : {true, false}) {
        const Scene::Answer answer = [isRefused](Scene&, const void* listener) {
            if (isRefused) WKFramePolicyListenerIgnore(listener);
        };
        NetworkScene scene;
        scene.onAction = answer;
        RequireText(scene.RunURL("about:blank"), AskedFor("about:blank") + ShownAs("about:blank", "0.10"));
        NetworkScene shown;
        shown.RunURL("a.html");
        shown.onAction = answer;
        shown.LoadURL("about:blank");
        RunUntilIdle();
        RequireText(shown.Take(), "\naction | about:blank - a.html about:blank 0.10");
    }
    {
        NetworkScene scene;
        const Owned empty(WKURLCreateWithUTF8CString(""));
        RequireText(Stopped([&] { WKPageLoadURL(scene.page, empty.Get()); }), "WKPageLoadURL: an empty address not implemented");
        RequirePart(scene.RunURL("http://"), "\nfail WebKitErrorDomain 101 'The URL can\u2019t be shown' ");
        RequireText(Stopped([&] { scene.LoadURL("ftp://127.0.0.1/"); }), "WKPageLoadURL: an address with the scheme \"ftp\" not implemented");
        RequireText(scene.StopReason("http://127.0.0.1:22/"), "NKWebKit page load: an address with a blocked port not implemented");
    }
    {
        NetworkScene scene;
        Require(scene.RunURL("file:///page/a.html").ends_with("\nfinish | file:///page/a.html - file:///page/a.html - 1.00"));
        Require(TitleOf(scene) == "A");
        Require(scene.RunURL("file:///page/in/b.html").ends_with(" 1.00"));
    }
    {
        NetworkScene scene;
        Require(scene.Run("file:///page/in/b.html", "file:///page/in/").ends_with(" 1.00"));
        RequireText(scene.Run("file:///page/a.html", "file:///page/in/"), "");
        scene.LoadURL("file:///page/a.html");
        RunUntilIdle();
        RequireText(scene.Take(), "");
    }
}

}  // namespace

int main() {
    const Environment addresses("ANYPS5_DNS_OVERRIDE", "first.invalid=127.0.0.1,second.invalid=127.0.0.1");
    RunNetworkTests({&TestPage, &TestLongPage, &TestDisconnected, &TestAddressOverride, &TestOtherAddresses});
}
