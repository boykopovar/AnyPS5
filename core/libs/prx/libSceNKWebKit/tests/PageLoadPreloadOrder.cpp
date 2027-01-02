#include "prx/libSceNKWebKit/tests/PageLoadPreloadScene.hpp"

namespace {

using namespace PageLoadPreloadScene;

void TestPolicies() {
    ServeOthers();
    const auto files = Preload("script", "a") + Preload("font", "b") + Preload("track", "c") + Preload("fetch", "d") + Preload("script", "e", "nonce=q") + Module("f", "nonce=q");
    const std::string last = Is616() ? " f" : "";
    const auto withPolicy = [&](const std::string& policy) { return FilesOf(files, std::string(kPage) + "Content-Security-Policy: " + policy + "\r\n"); };
    RequireText(withPolicy("script-src 'none'"), "b c d");
    RequireText(withPolicy("font-src 'none'"), "a c d e" + last);
    RequireText(withPolicy("media-src 'none'"), "a b d e" + last);
    RequireText(withPolicy("default-src 'none'"), "");
    RequireText(withPolicy("default-src 'none'; font-src *; media-src 'self'; connect-src 'self'"), "b c d");
    RequireText(withPolicy("connect-src 'none'; style-src 'none'; img-src 'none'"), "a b c e" + last);
    RequireText(withPolicy("script-src 'nonce-q'"), Is616() ? "b c d e f" : "b c d");
    RequireText(FilesOf("<p>x", std::string(kPage) + "Content-Security-Policy: script-src 'nonce-q'\r\nLink: <a>; rel=preload; as=script; nonce=q, <b>; rel=preload; as=script\r\n"), Is616() ? "a" : "");
    RequireText(FilesOf("<p>x", std::string(kPage) + "Content-Security-Policy: font-src 'none'\r\nLink: <a>; rel=preload; as=script, <b>; rel=preload; as=font\r\n"), "a");
}

void TestInsecureFiles() {
    ServeOthers();
    server->TakeRequests();
    NetworkScene scene;
    std::string body = "<p>x";
    for (const char* destination : {"script", "font", "track", "fetch"}) body += Preload(destination, server->root + "a");
    const Owned text(WKStringCreateWithUTF8CString(body.c_str())), base(WKURLCreateWithUTF8CString("https://secure.test/x/"));
    WKPageLoadHTMLString(scene.page, text.Get(), base.Get());
    scene.RunUntil({"\nfinish"});
    WaitUntil([] { return NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
    RequireText(Sorted(server->TakeRequests()), "");
}

void TestOrderBesideAnOpenSheet() {
    for (const char* name : {"never.css", "a", "b", "c", "d"}) server->Serve(name, {Never()});
    const auto openBeside = [](const std::string& destination) {
        server->Serve("order.html", {PageOf("<!doctype html><meta charset=utf-8><link rel=stylesheet href=never.css>" + Preload(destination, "a") + Preload(destination, "b") + Preload(destination, "c") + Preload(destination, "d"))});
        NetworkScene scene;
        scene.LoadURL("order.html");
        scene.RunUntil({"\nparsed"});
        RunUntilIdle();
        const auto count = std::to_string(NKWebKit::FileQueue::Shared().OpenConnections());
        WKPageStopLoading(scene.page);
        WaitUntil([] { return server->waitingAnswers == 0 && NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
        return count;
    };
    RequireText(openBeside("track"), ProgramWebKitVersion() == WebKitVersion::V610 ? "5" : "2");
    for (const char* destination : {"font", "fetch", "script"}) RequireText(openBeside(destination), "5");
}

void TestDomainsOfRefusedFiles() {
    ServeOthers();
    const auto other = "http://localhost" + server->root.substr(server->root.rfind(':'));
    const auto domainsOf = [&](const std::string& body, const std::string& headers) {
        server->Serve("domains.html", {PageOf(body, std::string(kPage) + "Content-Security-Policy: connect-src 'none'; script-src 'none'\r\n" + headers)});
        NetworkScene scene;
        RequirePart(scene.RunURL("domains.html"), "\nfinish");
        return DomainsOf(scene);
    };
    RequireText(domainsOf(Preload("fetch", other + "a"), ""), "domains localhost");
    RequireText(domainsOf(Preload("script", other + "a"), ""), "domains");
    RequireText(domainsOf("<p>x", "Link: <" + other + "a>; rel=preload; as=fetch\r\n"), "domains localhost");
}

void TestLayoutBesideOpenFonts() {
    for (const char* name : {"one", "two", "picture.png"}) server->Serve(name, {Never()});
    const auto openBeside = [](const std::string& text) {
        server->Serve("fonts.html", {PageOf(Preload("font", "one") + Preload("font", "two") + "<p>" + text + "<img src=picture.png>")});
        NetworkScene scene;
        scene.LoadURL("fonts.html");
        scene.RunUntil({"\nparsed"});
        RunUntilIdle();
        const auto count = std::to_string(NKWebKit::FileQueue::Shared().OpenConnections());
        WKPageStopLoading(scene.page);
        WaitUntil([] { return server->waitingAnswers == 0 && NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
        return count;
    };
    RequireText(openBeside("x"), ProgramWebKitVersion() == WebKitVersion::V610 ? "3" : "2");
    RequireText(openBeside(std::string(300, 'a')), "3");
}

void TestProgressOfPreloads() {
    const auto waitFor = [](std::chrono::milliseconds time) {
        const auto end = std::chrono::steady_clock::now() + time;
        WaitUntil([end] { return std::chrono::steady_clock::now() > end; }, __LINE__);
    };
    const std::string text(40000, 'a');
    server->Serve("picture.png", {Never()});
    for (const std::string destination : {"fetch", "track", "script"}) {
        if (destination != "fetch" && Program() != ProgramSdk::Sdk800) continue;
        server->Serve("pieces", {{"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 80000\r\n\r\n" + text, false, text}});
        server->Serve("moved", {Later(RedirectTo("/pieces"))});
        server->TakeRequests();
        server->Serve("progress.html", {PageOf("<p>" + std::string(300, 'a') + Preload(destination, "moved") + "<img src=picture.png>")});
        NetworkScene scene;
        scene.LoadURL("progress.html");
        scene.RunUntil({"\nparsed"});
        WaitForRequests(3);
        waitFor(250ms);
        server->Release();
        WaitForRequests(1);
        if (destination == "script") {
            waitFor(300ms);
            RequireText(WKPageGetEstimatedProgress(scene.page) > 0.5 ? "told" : "held", "held");
        } else {
            WaitUntil([&scene] { return WKPageGetEstimatedProgress(scene.page) > 0.5; }, __LINE__);
        }
        WKPageStopLoading(scene.page);
        server->Release();
        WaitUntil([] { return server->waitingAnswers == 0 && NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
    }
}

}  // namespace

int main() {
    RunFileTests({&TestPolicies, &TestInsecureFiles, &TestDomainsOfRefusedFiles, &TestLayoutBesideOpenFonts, &TestOrderBesideAnOpenSheet, &TestProgressOfPreloads});
}
