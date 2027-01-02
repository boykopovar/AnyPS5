#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

#include <memory>

namespace {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

void TestLayoutAfterASheet() {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return;
    struct Case {
        std::string attributes;
        Reply reply;
        bool isShown{};
        std::size_t imports{};
    };
    const std::string style = "p{color:red}", print = "rel=stylesheet media=print";
    const Case cases[] = {
        {"rel=stylesheet", SheetOf(style), true}, {"rel=stylesheet", SheetOf(""), true}, {"rel=stylesheet", {"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"}, true}, {"rel='alternate stylesheet' title=x", SheetOf(style), false},
        {print, SheetOf(style), true}, {print, SheetOf(".none{color:red}"), false}, {print, SheetOf(""), false}, {print, SheetOf("@import 'gone.css';"), false, 1}, {print, SheetOf("@import 'style.css';"), true, 1}, {print, SheetOf("@import 'gone.css';" + style), true, 1},
        {print, {"HTTP/1.1 404 Not Found\r\nContent-Type: text/css\r\nContent-Length: 12\r\n\r\n" + style}, false}, {print, PageOf(style, "Content-Type: text/plain\r\n"), false},
        {print, {"HTTP/1.1 200 OK\r\nContent-Type: text/css\r\nContent-Length: 99\r\n\r\n" + style}, false}, {print + " integrity=sha256-AAAA", SheetOf(style), false},
    };
    server->Serve("style.css", {SheetOf(style)});
    server->Serve("gone.css", {PageOf("", "Content-Type: text/plain\r\n")});
    for (const char* name : {"never.png", "never.png?2", "never.png?3"}) server->Serve(name, {Never()});
    for (const auto& test : cases) {
        server->Serve("first.css", {Later(test.reply)});
        server->Serve("after.html", {PageOf(std::string(kDeclared) + "<link " + test.attributes + " href=first.css><p>x<img src=never.png><img src=never.png?2><img src=never.png?3>")});
        NetworkScene scene;
        server->TakeRequests();
        scene.LoadURL("after.html");
        scene.RunUntil({"\nparsed"});
        WaitForRequests(3);
        Require(OpenConnections() == 2);
        server->Release();
        const std::size_t images = test.isShown ? 3 : 2;
        WaitForRequests(images - 1 + test.imports);
        WaitUntil([&] { return OpenConnections() <= images; }, __LINE__);
        RunUntilIdle();
        ExpectText(std::to_string(OpenConnections()) + test.attributes + test.reply.text, std::to_string(images) + test.attributes + test.reply.text, __LINE__);
        WKPageStopLoading(scene.page);
    }
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestEndOfAHeldLayout() {
    if (ProgramWebKitVersion() == WebKitVersion::V613) return;
    server->Serve("never.css", {Never()});
    for (const char* name : {"never.png", "never.png?2", "never.png?3"}) server->Serve(name, {Never()});
    server->Serve("held.html", {PageOf(std::string(kDeclared) + "<link rel=stylesheet href=never.css><p>x<img src=never.png><img src=never.png?2><img src=never.png?3>")});
    server->Serve("next.html", {PageOf("<title>Next</title>" + Letters(300))});
    const std::size_t open = ProgramWebKitVersion() == WebKitVersion::V610 ? 4 : 2;
    const auto load = [&](NetworkScene& scene) {
        scene.LoadURL("held.html");
        scene.RunUntil({"\nparsed"});
        WaitUntil([&] { return server->waitingAnswers == open; }, __LINE__);
        Require(WKPageGetEstimatedProgress(scene.page) == 0.5);
        scene.Take();
    };
    const auto requireNothingOpen = [] {
        WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
        Require(OpenConnections() == 0);
    };
    NetworkScene scene;
    load(scene);
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nbroken"});
    Require(WKPageGetEstimatedProgress(scene.page) == 1 && scene.events.find("\nfinish") == std::string::npos);
    requireNothingOpen();
    load(scene);
    RequirePart(scene.RunURL("next.html"), "\nfinish");
    Require(WKPageGetEstimatedProgress(scene.page) == 1);
    requireNothingOpen();
    load(scene);
    WKPageClose(scene.page);
    requireNothingOpen();
}

void TestZoomAtTheFirstLayout() {
    server->Serve("next.html", {PageOf("<title>Next</title>")});
    server->Serve("zoom.html", {PageOf(std::string(kDeclared) + "<link rel=stylesheet href=zoom.css><p>x<img src=zoom.png><img src=zoom.png?2><img src=zoom.png?3>")});
    for (const bool goesBack : {false, true}) {
        server->Serve("zoom.css", {SheetOf("p{color:red}"), Later(SheetOf("p{color:red}"))});
        for (const char* name : {"zoom.png", "zoom.png?2", "zoom.png?3"}) server->Serve(name, {ImageOf(), Never()});
        NetworkScene scene;
        scene.RunURL("zoom.html");
        WKViewSetPageScaleFactor(scene.view, 2);
        if (goesBack) {
            scene.RunURL("next.html");
            WKPageTerminate(scene.page);
            scene.Reload();
        }
        server->TakeRequests();
        (goesBack ? WKPageGoBack : WKPageReload)(scene.page);
        scene.RunUntil({"\nparsed"});
        WKViewSetPageScaleFactor(scene.view, 3);
        WaitUntil([] { return std::ranges::count(server->TakeRequests(), std::string("zoom.css"), &PathOf) != 0; }, __LINE__);
        server->Release();
        WaitUntil([] { return OpenConnections() == 3 && server->waitingAnswers == 3; }, __LINE__);
        RunUntilIdle();
        Require(WKPageGetScaleFactor(scene.page) == (goesBack ? 2 : 3));
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        Require(WKPageGetScaleFactor(scene.page) == 2);
        WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    }
}

void TestPreloadsAfterTheLoad() {
    server->Serve("first.css", {Later(SheetOf("p{}"))});
    std::string body = std::string(kDeclared) + "<link rel='alternate stylesheet' title=x href=first.css><p>x";
    for (const std::string name : {"never.png", "never.png?2", "never.png?3"}) {
        server->Serve(name, {Never()});
        body += "<link rel=preload as=image href=" + name + ">";
    }
    server->Serve("after.html", {PageOf(body)});
    auto scene = std::make_unique<NetworkScene>();
    server->TakeRequests();
    scene->LoadURL("after.html");
    scene->RunUntil({"\nparsed"});
    const std::size_t open = ProgramWebKitVersion() == WebKitVersion::V610 ? 4 : 2;
    WaitForRequests(1 + open);
    Require(OpenConnections() == open);
    server->Release();
    scene->RunUntil({"\nfinish"});
    WaitUntil([] { return server->waitingAnswers == 3; }, __LINE__);
    scene.reset();
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

}  // namespace

int main() {
    RunFileTests({&TestLayoutAfterASheet, &TestEndOfAHeldLayout, &TestZoomAtTheFirstLayout, &TestPreloadsAfterTheLoad});
}
