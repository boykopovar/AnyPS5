#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

#include <chrono>
#include <cmath>
#include <memory>

namespace {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

constexpr std::string_view kDeclared = "<!doctype html><meta charset=utf-8>";
constexpr std::string_view kUndeclared = "<!doctype html>";
constexpr std::size_t kLittleText = 200;

std::size_t OpenConnections() { return NKWebKit::FileQueue::Shared().OpenConnections(); }

std::string Letters(std::size_t count) {
    std::string text;
    for (std::size_t index = 0; index < count; ++index) text += index % 5 ? "a" : " a";
    return text;
}

std::string Sheets(std::string_view attributes) {
    std::string text;
    for (const char* name : {"one.css", "two.css"}) text += "<link " + std::string(attributes) + " href=" + name + ">";
    return text;
}

std::unique_ptr<NetworkScene> OpenPage(const std::string& body, const Reply& image) {
    for (const char* name : {"one.css", "two.css", "import.css"}) server->Serve(name, {Later(SheetOf("p{}"))});
    server->Serve("picture.png", {image});
    server->Serve("layout.html", {PageOf(body)});
    auto scene = std::make_unique<NetworkScene>();
    server->TakeRequests();
    scene->LoadURL("layout.html");
    scene->RunUntil({"\nparsed"});
    return scene;
}

void WaitForRequests(std::size_t count) {
    std::size_t seen = 0;
    WaitUntil([&] { return (seen += server->TakeRequests().size()) >= count; }, __LINE__);
}

void Finish(NetworkScene& scene) {
    WaitUntil([&] {
        server->Release();
        return scene.events.find("\nfinish") != std::string::npos;
    }, __LINE__);
    RunUntilIdle();
    Require(WKPageGetEstimatedProgress(scene.page) == 1 && OpenConnections() == 0);
}

struct Row {
    std::string body;
    bool isShownBefore900{};
    bool isShownUndeclared{};
    bool isShownDeclared{};
};

const std::string kPrint = "rel=stylesheet media=print";

std::vector<Row> Rows() {
    const auto print = Sheets(kPrint), active = Sheets("rel=stylesheet"), other = Sheets("rel='alternate stylesheet' title=x");
    const auto little = "<p>" + Letters(kLittleText), much = "<p>" + Letters(kLittleText + 1);
    return {
        {print + little, false, true, false},
        {print + much, true, true, true},
        {other + little, false, true, false},
        {other + much, true, true, true},
        {active + much, false, false, false},
        {"<body>" + much + active, true, true, true},
        {"<body>" + active + much, false, false, false},
        {"<body>" + little + active, false, false, false},
        {print + little + "<p hidden>" + Letters(50), false, true, false},
        {print + little + "<p style='color: red; Display : none'>" + Letters(50), false, true, false},
        {print + little + "<template>" + Letters(50) + "</template><noembed>" + Letters(50) + "</noembed><input type=hidden value=" + std::string(50, 'a') + ">", false, true, false},
        {"<title>" + Letters(300) + "</title>" + print + little, false, true, false},
        {print + little + "<input value=a>", true, true, true},
        {print + little + "<input placeholder=a>", true, true, true},
        {print + little + "<textarea>a</textarea>", true, true, true},
        {print + little + "<select><option>a<option>b</select>", true, true, true},
        {print + little + "<select multiple><option>a</select>", false, true, false},
        {print + "<p>" + Letters(kLittleText) + "<select><option>a<option selected></select>", false, true, false},
        {print + little + "<svg><g>" + Letters(50) + "</g></svg><svg><text><desc>" + Letters(50) + "</desc></text><metadata>" + Letters(50) + "</metadata></svg><details><summary></summary>" + Letters(50) + "<p>" + Letters(50) + "</p></details>", false, true, false},
        {print + little + "<details>" + Letters(50) + "</details><option>" + Letters(50) + "</option><optgroup>" + Letters(50) + "</optgroup><canvas>" + Letters(50) + "</canvas><p style='visibility: hidden'>" + Letters(50) + "</p>", false, true, false},
        {print + little + "<svg><text>" + Letters(50) + "</text></svg>", true, true, true},
        {print + little + "<svg><text><tspan><a>" + Letters(50) + "</a></tspan></text></svg>", true, true, true},
        {print + little + "<svg><foreignObject><p>" + Letters(50) + "</p></foreignObject></svg>", true, true, true},
        {print + little + "<details open>" + Letters(50) + "</details>", true, true, true},
        {print + little + "<details>" + Letters(50) + "<summary>" + Letters(50) + "</summary></details>", true, true, true},
        {print + little + "<dialog open>" + Letters(50) + "</dialog>", true, true, true},
        {print + little + "<input type=submit>", true, true, true},
        {print + little + "<input type=file>", true, true, true},
        {print + little + "<textarea placeholder=" + Letters(50) + "></textarea>", true, true, true},
        {print + little + "<dialog>" + Letters(50) + "</dialog>", ProgramWebKitVersion() == WebKitVersion::V610, true, false},
        {print + "<p>" + Letters(kLittleText - 5) + "</p><input type=reset>", false, true, false},
        {print + little + "<svg><desc><p>" + Letters(50) + "</p></desc></svg>", false, true, false},
        {"<body>" + active + "<frameset></frameset>", false, false, false},
        {print + "<body style='color: red; Opacity : 0.0 !important'>" + much, false, false, false},
        {print + "<body style=opacity:0%>" + much, false, false, false},
        {print + "<body style='fill-opacity: 0; opacity: 0; opacity: .5'>" + much, true, true, true},
        {print + "<body style=visibility:hidden>" + little, false, false, false},
        {print + "<body style=visibility:collapse>" + much, false, false, false},
        {print + "<body style=display:none>" + much, false, false, false},
        {print + "<body hidden>" + much, false, false, false},
        {print + "<body style=display:contents>" + much, false, false, false},
        {print + "<body hidden style=display:block>" + much, true, true, true},
        {"<html style=opacity:0>" + print + much, false, false, false},
        {print + "<body style='opacity: 0; opacity: bogus'>" + much, false, false, false},
        {print + little + "<p hidden style='display: bogus'>" + Letters(50), false, true, false},
        {print + little + "<p hidden style='display: block'>" + Letters(50), true, true, true},
        {print + little + "<p style='visibility: hidden; visibility: visible'>" + Letters(50), true, true, true},
        {"<style media=print>@import 'one.css'; @import 'two.css';</style>" + much, false, false, false},
    };
}

void TestWaitingImages() {
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616, is610 = ProgramWebKitVersion() == WebKitVersion::V610;
    for (const auto& row : Rows()) {
        for (const auto start : {kUndeclared, kDeclared}) {
            const bool isReleased = is610 || (is616 ? start == kUndeclared && row.isShownUndeclared : row.isShownBefore900);
            const auto body = std::string(start) + row.body + "<img src=picture.png>";
            const auto scene = OpenPage(body, Later(ImageOf()));
            ExpectText(std::to_string(OpenConnections()) + body, (isReleased ? "3" : "2") + body, __LINE__);
            WaitForRequests(isReleased ? 4 : 3);
            Finish(*scene);
        }
    }
}

void TestProgressBesideOpenSheets() {
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616;
    const std::string print = "<link rel=stylesheet media=print href=never.css>", active = "<link rel=stylesheet href=never.css>", other = "<link rel='alternate stylesheet' title=x href=never.css>", preload = "<link rel=preload as=style href=never.css>";
    const auto little = "<p>" + Letters(kLittleText), much = "<p>" + Letters(kLittleText + 1);
    const Row rows[] = {{print + little, false, true, false}, {print + much, true, true, true}, {other + little, false, true, false}, {"<body>" + much + active, true, true, true}, {"<body>" + active + much, false, false, false}, {print + active + little, false, false, false},
        {preload + print + little, false, true, false}, {preload + other + little, false, true, false}, {print + "<body>" + little + active, false, false, false}, {print + "<body style=opacity:0>" + much, false, false, false},
        {print + little + "<dialog>" + Letters(1) + "</dialog>", ProgramWebKitVersion() == WebKitVersion::V610, true, false}};
    server->Serve("never.css", {Never()});
    for (const auto& row : rows) {
        for (const auto start : {kUndeclared, kDeclared}) {
            const auto body = std::string(start) + row.body + "<img src=picture.png>";
            const bool isShown = is616 ? (start == kUndeclared ? row.isShownUndeclared : row.isShownDeclared) : row.isShownBefore900;
            const auto scene = OpenPage(body, Later(ImageOf()));
            const auto afterNotice = std::chrono::steady_clock::now() + 210ms;
            WaitForRequests(3);
            WaitUntil([&] { return std::chrono::steady_clock::now() > afterNotice; }, __LINE__);
            server->Release();
            WaitUntil([] { return OpenConnections() == 1; }, __LINE__);
            RunUntilIdle();
            ExpectText((WKPageGetEstimatedProgress(scene->page) > 0.5 ? "shown " : "held ") + body, (isShown ? "shown " : "held ") + body, __LINE__);
            WKPageStopLoading(scene->page);
        }
    }
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestLayoutAfterASheet() {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return;
    for (const auto& [sheet, isShown] : {std::pair{"<link rel=stylesheet media=print href=first.css>", true}, {"<link rel=stylesheet href=first.css>", true}, {"<link rel='alternate stylesheet' title=x href=first.css>", false}}) {
        server->Serve("first.css", {Later(SheetOf("p{color:red}"))});
        for (const char* name : {"never.png", "never.png?2", "never.png?3"}) server->Serve(name, {Never()});
        server->Serve("after.html", {PageOf(std::string(kDeclared) + sheet + "<p>x<img src=never.png><img src=never.png?2><img src=never.png?3>")});
        NetworkScene scene;
        server->TakeRequests();
        scene.LoadURL("after.html");
        scene.RunUntil({"\nparsed"});
        WaitForRequests(3);
        Require(OpenConnections() == 2);
        server->Release();
        WaitUntil([&] { return server->waitingAnswers == (isShown ? 3u : 2u); }, __LINE__);
        RunUntilIdle();
        ExpectText(std::to_string(OpenConnections()) + sheet, (isShown ? "3" : "2") + std::string(sheet), __LINE__);
        WKPageStopLoading(scene.page);
        WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    }
}

void TestLayoutAfterEmptySheets() {
    struct Answer {
        Reply reply;
        bool mayChangeStyle{};
        std::string attributes{};
        std::size_t imports{};
    };
    const bool isBefore600 = ProgramWebKitVersion() == WebKitVersion::V610;
    const std::string style = "p{color:red}";
    const Answer answers[] = {
        {SheetOf(style), true}, {SheetOf("@page{}"), true}, {SheetOf(style + "@import 'gone.css';"), true}, {SheetOf("@import 'gone.css';" + style), true, "", 1}, {SheetOf("@import 'style.css';"), true, "", 1},
        {SheetOf("@import 'gone.css';"), false, "", 1}, {SheetOf(""), false}, {SheetOf("p{}"), false}, {SheetOf("@media print{" + style + "}"), false},
        {{"HTTP/1.1 404 Not Found\r\nContent-Type: text/css\r\nContent-Length: 12\r\n\r\n" + style}, false}, {PageOf(style, "Content-Type: text/plain\r\n"), false},
        {{"HTTP/1.1 200 OK\r\nContent-Type: text/css\r\nContent-Length: 99\r\n\r\n" + style}, false}, {SheetOf(style), false, " integrity=sha256-AAAA"},
    };
    server->Serve("style.css", {SheetOf(style)});
    server->Serve("gone.css", {PageOf("", "Content-Type: text/plain\r\n")});
    server->Serve("never.png", {Never()});
    server->Serve("second.png", {Later(ImageOf())});
    for (const auto& answer : answers) {
        for (const bool isActive : {true, false}) {
            server->Serve("first.css", {Later(answer.reply)});
            server->Serve("picture.png", {Later(RedirectTo("/second.png"))});
            const auto body = std::string(kDeclared) + "<link rel=stylesheet " + (isActive ? "" : "media=print") + answer.attributes + " href=first.css><p>x<img src=picture.png><img src=never.png>";
            server->Serve("empty.html", {PageOf(body)});
            NetworkScene scene;
            server->TakeRequests();
            scene.LoadURL("empty.html");
            scene.RunUntil({"\nparsed"});
            WaitForRequests(isBefore600 ? 4 : 3);
            server->Release();
            WaitForRequests((isBefore600 ? 1 : 2) + answer.imports);
            WaitUntil([] { return OpenConnections() == 2; }, __LINE__);
            const auto afterNotice = std::chrono::steady_clock::now() + 210ms;
            WaitUntil([&] { return std::chrono::steady_clock::now() > afterNotice; }, __LINE__);
            server->Release();
            WaitUntil([] { return OpenConnections() == 1; }, __LINE__);
            RunUntilIdle();
            ExpectText((WKPageGetEstimatedProgress(scene.page) > 0.5 ? "shown " : "held ") + answer.reply.text + body, (isActive || answer.mayChangeStyle ? "shown " : "held ") + answer.reply.text + body, __LINE__);
            WKPageStopLoading(scene.page);
            WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
        }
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
    const auto afterNotice = std::chrono::steady_clock::now() + 210ms;
    WaitUntil([&] { return std::chrono::steady_clock::now() > afterNotice && server->waitingAnswers == 1; }, __LINE__);
    Require(OpenConnections() == 2);
    server->Release();
    WaitUntil([] { return OpenConnections() == 1; }, __LINE__);
    RunUntilIdle();
    Require(WKPageGetEstimatedProgress(scene.page) > 0.5);
    WKPageStopLoading(scene.page);
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestEndOfAHeldLayout() {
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
    WaitForRequests(3);
    Require(OpenConnections() == (ProgramWebKitVersion() == WebKitVersion::V610 ? 4 : 2));
    server->Release();
    scene->RunUntil({"\nfinish"});
    WaitUntil([] { return server->waitingAnswers == 3; }, __LINE__);
    scene.reset();
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestLayoutNoticeBesideParsing() {
    for (const auto start : {kUndeclared, kDeclared}) {
        server->Serve("notice.html", {PageOf(std::string(start) + "<p>" + Letters(kLittleText + 1))});
        NetworkScene scene;
        WKPageNavigationClientV0 client{};
        client.base = {0, &scene};
        client.didFinishDocumentLoad = &Parsed;
        client.renderingProgressDidChange = []() APS5_VABI {};
        WKPageSetPageNavigationClient(scene.page, &client.base);
        scene.LoadURL("notice.html");
        RequireText(NetworkScene::NextStop(), "WKPageNavigationClient renderingProgressDidChange not implemented");
        const bool isEarly = ProgramWebKitVersion() == WebKitVersion::V616 && start == kDeclared;
        Require((scene.events.find("\nparsed") == std::string::npos) == isEarly);
        RunUntilIdle();
    }
}

void TestDataInPieces() {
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
    RunFileTests({&TestWaitingImages, &TestProgressBesideOpenSheets, &TestLayoutAfterASheet, &TestLayoutAfterEmptySheets, &TestDisabledSheets, &TestEndOfAHeldLayout, &TestPreloadsAfterTheLoad, &TestLayoutNoticeBesideParsing, &TestDataInPieces});
}
