#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

#include <chrono>
#include <cmath>
#include <string>
#include <tuple>

namespace {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

void ExpectProgress(const NetworkScene& scene, std::chrono::steady_clock::time_point opened, bool isShown, const std::string& subject) {
    const auto afterNotice = opened + 210ms;
    WaitUntil([&] { return std::chrono::steady_clock::now() > afterNotice; }, __LINE__);
    server->Release();
    WaitUntil([] { return OpenConnections() == 1; }, __LINE__);
    RunUntilIdle();
    ExpectText((WKPageGetEstimatedProgress(scene.page) > 0.5 ? "shown " : "held ") + subject, (isShown ? "shown " : "held ") + subject, __LINE__);
    WKPageStopLoading(scene.page);
}

void TestProgressBesideOpenSheets() {
    struct Row {
        std::string body;
        bool isShownBefore900{};
        bool isShownUndeclared{};
        bool isShownDeclared{};
    };
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616;
    const std::string print = "<link rel=stylesheet media=print href=never.css>", active = "<link rel=stylesheet href=never.css>", preload = "<link rel=preload as=style href=never.css>";
    const auto little = "<p>" + Letters(kLittleText), much = "<p>" + Letters(kLittleText + 1);
    const Row rows[] = {{print + little, false, true, false}, {"<body>" + much + active, true, true, true}, {"<body>" + active + much, false, false, false}, {preload + print + little, false, true, false}, {print + preload + little, false, true, false}, {print + active + little, false, false, false}};
    server->Serve("never.css", {Never()});
    for (const auto& row : rows) {
        for (const auto start : {kUndeclared, kDeclared}) {
            if (start == kDeclared && !is616) continue;
            const auto body = std::string(start) + row.body + "<img src=picture.png>";
            const auto scene = OpenPage(body, Later(ImageOf()));
            const auto opened = std::chrono::steady_clock::now();
            WaitForRequests(3);
            ExpectProgress(*scene, opened, is616 ? (start == kUndeclared ? row.isShownUndeclared : row.isShownDeclared) : row.isShownBefore900, body);
        }
    }
}

void TestProgressAfterASheet() {
    if (ProgramWebKitVersion() != WebKitVersion::V610) return;
    const std::string style = "p{color:red}";
    for (const auto& [attributes, reply, isShown] : {std::tuple{"", SheetOf(""), true}, {"media=print", SheetOf(style), true}, {"media=print", SheetOf(""), false}}) {
        server->Serve("first.css", {Later(reply)});
        server->Serve("second.png", {Later(ImageOf())});
        server->Serve("picture.png", {Later(RedirectTo("/second.png"))});
        server->Serve("never.png", {Never()});
        const auto body = std::string(kDeclared) + "<link rel=stylesheet " + attributes + " href=first.css><p>x<img src=picture.png><img src=never.png>";
        server->Serve("after.html", {PageOf(body)});
        NetworkScene scene;
        server->TakeRequests();
        scene.LoadURL("after.html");
        scene.RunUntil({"\nparsed"});
        WaitForRequests(4);
        server->Release();
        WaitForRequests(1);
        WaitUntil([] { return OpenConnections() == 2; }, __LINE__);
        ExpectProgress(scene, std::chrono::steady_clock::now(), isShown, reply.text + body);
    }
}

void TestDisabledSheets() {
    server->Serve("picture.png", {Later(ImageOf())});
    server->Serve("never.png", {Never()});
    server->Serve("disabled.html", {PageOf(std::string(kUndeclared) + "<link rel=stylesheet disabled href=first.css><p>x<img src=picture.png><img src=never.png>")});
    NetworkScene scene;
    server->TakeRequests();
    scene.LoadURL("disabled.html");
    scene.RunUntil({"\nparsed"});
    const auto opened = std::chrono::steady_clock::now();
    WaitForRequests(3);
    Require(OpenConnections() == 2);
    ExpectProgress(scene, opened, true, "a disabled sheet");
}

void TestDataInPieces() {
    if (ProgramWebKitVersion() != WebKitVersion::V613) return;
    constexpr double half = 3000, defaultLength = 16384;
    const std::string text(static_cast<std::size_t>(half), ' ');
    for (const std::string type : {"image/png", "text/css"})
        server->Serve(type == "text/css" ? "pieces.css" : "pieces.png", {{"HTTP/1.1 200 OK\r\nContent-Type: " + type + "\r\nContent-Length: 6000\r\n\r\n" + text, false, text}});
    server->Serve("pieces.html", {PageOf("<!doctype html><body><p>" + Letters(300) + "<link rel=stylesheet href=pieces.css><img src=pieces.png>")});
    NetworkScene scene;
    server->TakeRequests();
    const auto start = std::chrono::steady_clock::now();
    scene.LoadURL("pieces.html");
    scene.RunUntil({"\nparsed"});
    WaitForRequests(3);
    WaitUntil([&] { return WKPageGetEstimatedProgress(scene.page) > 0.5; }, __LINE__);
    Require(std::chrono::steady_clock::now() - start >= 500ms);
    const auto expected = 0.5 + 0.4 * half / (4 * half + 2 * defaultLength);
    const auto afterNotice = std::chrono::steady_clock::now() + 250ms;
    WaitUntil([&] { return std::chrono::steady_clock::now() > afterNotice; }, __LINE__);
    Require(std::abs(WKPageGetEstimatedProgress(scene.page) - expected) < 1e-9);
    server->Release();
    scene.RunUntil({"\nfinish"});

    server->Serve("sheet.html", {PageOf("<!doctype html><body><p>" + Letters(300) + "<link rel=stylesheet href=pieces.css>")});
    NetworkScene sheetScene;
    server->TakeRequests();
    sheetScene.LoadURL("sheet.html");
    sheetScene.RunUntil({"\nparsed"});
    WaitForRequests(2);
    const auto afterHold = std::chrono::steady_clock::now() + 650ms;
    WaitUntil([&] { return std::chrono::steady_clock::now() > afterHold; }, __LINE__);
    Require(WKPageGetEstimatedProgress(sheetScene.page) == 0.5);
    server->Release();
    sheetScene.RunUntil({"\nfinish"});
}

}  // namespace

int main() {
    RunFileTests({&TestProgressBesideOpenSheets, &TestProgressAfterASheet, &TestDisabledSheets, &TestDataInPieces});
}
