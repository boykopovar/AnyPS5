#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

void TestRedirectsThatFail() {
    server->Serve("loop", {RedirectTo("loop")});
    server->Serve("ftp", {RedirectTo("ftp://127.0.0.1/x")});
    server->Serve("file", {RedirectTo("file:///page/a.html")});
    server->Serve("port", {RedirectTo("http://127.0.0.1:22/")});
    server->Serve("invalid", {RedirectTo("http://")});
    server->Serve("data", {RedirectTo("data:text/html,x")});
    const auto countOf = [](const std::string& text, std::string_view part) {
        int count = 0;
        for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++count;
        return count;
    };
    if (Program() == ProgramSdk::Sdk800) {
        NetworkScene scene;
        const auto events = scene.RunURL("loop");
        Require(countOf(events, "\nredirect | loop loop - - 0.10") == 20 && countOf(events, "\naction") == 2);
        Require(events.ends_with(FailedWith(" 0 'Load cannot follow more than 20 redirections'", "loop")));
        RequirePart(SourceOf(scene), "Load cannot follow more than 20 redirections<BR>");
    }
    {
        NetworkScene scene;
        const std::string other = "ftp://127.0.0.1/x", at = " | " + other + " " + other + " - - 0.10";
        RequireText(scene.RunURL("ftp"), AskedFor("ftp") + (Program() < 0x06000000 ? "\naction" + at + "\nredirect" + at + FailedWith(" 0 'Redirection to URL with a scheme that is not HTTP(S)'", other)
            : FailedWith("WebKitInternal 0 'FTP URLs are disabled'", "ftp")));
    }
    {
        NetworkScene scene;
        if (Program() < ProgramSdk::Sdk900) RequireText(scene.RunURL("file"), AskedFor("file") + "\nfail WebKitErrorDomain 302 'Load request cancelled' file:///page/a.html | - - - - 0.10");
        else RequireText(scene.StopReason("file"), "NKWebKit page load: an error that ends the web process not implemented");
    }
    {
        NetworkScene scene;
        RequireText(scene.RunURL("port"), AskedFor("port") + FailedWith("WebKitErrorDomain 103 'Not allowed to use restricted network port'", "http://127.0.0.1:22/"));
    }
    {
        NetworkScene scene;
        RequirePart(scene.RunURL("invalid"), "\nfail WebKitErrorDomain 101 'The URL can\u2019t be shown' invalid | ");
        scene.onStart = [](Scene& at) { at.onAction = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); }; };
        RequirePart(scene.RunURL("moved"), "\nfail WebKitErrorDomain 102 'Frame load interrupted' a.html | ");
    }
    NetworkScene scene;
    RequireText(scene.StopReason("data"), "NKWebKit page load: a redirect to an address with the scheme \"data\" not implemented");
}

void TestNetworkStateAfterAFailure() {
    server->Serve("custom", {RedirectTo("myapp://done")});
    const auto namesOf = [](const std::string& events) {
        std::string names;
        for (std::size_t at = 0; at != std::string::npos; at = events.find('\n', at + 1)) names += events.substr(at + 1, events.find_first_of(" \n", at + 1) - at - 1) + " ";
        return names;
    };
    NetworkScene scene;
    scene.ListenToState();
    const std::string shown = "loading action start network response commit parsed loading finish network ";
    RequireText(namesOf(scene.RunURL("a.html")), shown);
    RequireText(namesOf(scene.RunURL("custom")), "loading action start network action redirect loading fail loading start network commit parsed loading finish ");
    RequireText(namesOf(scene.RunURL("b.html")), shown);
    RequireText(namesOf(scene.RunURL(UnusedAddress())), "loading action start network loading fail loading start commit network parsed loading finish ");
}

void TestEmptyLocation() {
    for (const auto* status : {"301 Moved", "302 Found", "303 See Other", "307 Temporary Redirect", "308 Permanent Redirect"}) {
        server->Serve("nowhere", {PageOf("<title>No</title>", "Content-Type: text/html\r\nLocation: \r\n", status)});
        NetworkScene scene;
        RequireText(scene.RunURL("nowhere"), AskedFor("nowhere") + "\nfail WebKitErrorDomain 302 'Load request cancelled' nowhere | - - - - 0.10");
    }
    NetworkScene scene;
    for (const auto* status : {"300 Multiple Choices", "304 Not Modified", "200 OK"}) {
        server->Serve("nowhere", {PageOf("", "Content-Type: text/html\r\nLocation: \r\n", status)});
        Require(scene.RunURL("nowhere").ends_with("\nfinish | nowhere - nowhere - 1.00"));
    }
    server->Serve("nowhere", {PageOf("<title>No</title>", "Content-Type: text/html\r\n", "302 Found")});
    Require(scene.RunURL("nowhere").ends_with("\nfinish | nowhere - nowhere - 1.00"));
}

}  // namespace

int main() {
    RunNetworkTests({&TestRedirectsThatFail, &TestNetworkStateAfterAFailure, &TestEmptyLocation});
}
