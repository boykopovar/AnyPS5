#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

#include <memory>

namespace {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

void Finish(NetworkScene& scene) {
    WaitUntil([&] {
        server->Release();
        return scene.events.find("\nfinish") != std::string::npos;
    }, __LINE__);
    RunUntilIdle();
    Require(WKPageGetEstimatedProgress(scene.page) == 1 && OpenConnections() == 0);
}

void TestWaitingImages() {
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616, is610 = ProgramWebKitVersion() == WebKitVersion::V610;
    struct Row {
        std::string body;
        bool isShownBefore900{};
        bool isShownUndeclared{};
    };
    const auto print = Sheets("rel=stylesheet media=print"), active = Sheets("rel=stylesheet");
    const auto little = "<p>" + Letters(kLittleText), much = "<p>" + Letters(kLittleText + 1);
    const Row rows[] = {
        {print + little, false, true}, {print + much, true, true}, {active + much, false, false}, {"<body>" + much + active, true, true}, {print + "<body style=opacity:0>" + much, false, false},
        {"<style media=print>@import 'one.css'; @import 'two.css';</style>" + much, false, false},
    };
    for (const auto& row : rows) {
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

}  // namespace

int main() {
    RunFileTests({&TestWaitingImages, &TestLayoutNoticeBesideParsing});
}
