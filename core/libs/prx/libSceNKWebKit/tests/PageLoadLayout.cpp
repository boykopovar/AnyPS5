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
    const std::string print = "<link rel=stylesheet media=print href=never.css>", active = "<link rel=stylesheet href=never.css>", other = "<link rel='alternate stylesheet' title=x href=never.css>";
    const auto little = "<p>" + Letters(kLittleText), much = "<p>" + Letters(kLittleText + 1);
    const Row rows[] = {{print + little, false, true, false}, {print + much, true, true, true}, {other + little, false, true, false}, {"<body>" + much + active, true, true, true}, {"<body>" + active + much, false, false, false}, {print + active + little, false, false, false}, {print + little + "<dialog>" + Letters(1) + "</dialog>", ProgramWebKitVersion() == WebKitVersion::V610, true, false}};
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
        server->Serve("first.css", {Later(SheetOf("p{}"))});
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
    scene.LoadURL("pieces.html");
    scene.RunUntil({"\nparsed"});
    WaitForRequests(3);
    const auto start = std::chrono::steady_clock::now();
    WaitUntil([&] { return WKPageGetEstimatedProgress(scene.page) > 0.5; }, __LINE__);
    Require(std::chrono::steady_clock::now() - start > 300ms);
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
    RunFileTests({&TestWaitingImages, &TestProgressBesideOpenSheets, &TestLayoutAfterASheet, &TestPreloadsAfterTheLoad, &TestLayoutNoticeBesideParsing, &TestDataInPieces});
}
