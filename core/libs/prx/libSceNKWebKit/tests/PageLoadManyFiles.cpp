#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

namespace {

using namespace PageLoadFileScene;

constexpr std::size_t kConnections = 17;

void TestManySlowFiles() {
    std::string body = "<title>Many</title><link rel=stylesheet href=many.css>";
    for (const std::string host : {"127.0.0.1", "localhost", "one.localhost", "two.localhost"}) {
        for (int index = 0; index < 10; ++index) body += "<img src=http://" + host + server->root.substr(16) + "never.png?" + std::to_string(index) + ">";
    }
    for (int index = 0; index < 10; ++index) server->Serve("never.png?" + std::to_string(index), {Never()});
    server->Serve("many.css", {SheetOf("p{}")});
    server->Serve("many.html", {PageOf(body)});
    for (const bool closes : {false, true}) {
        {
            NetworkScene scene;
            scene.LoadURL("many.html");
            WaitUntil([] { return server->waitingAnswers == kConnections; }, __LINE__);
            RequireText(std::to_string(NKWebKit::FileQueue::Shared().OpenConnections()), "17");
            if (closes) WKPageClose(scene.page);
            else RequirePart(scene.RunURL("a.html"), "\nfinish");
        }
        WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
        RequireText(std::to_string(NKWebKit::FileQueue::Shared().OpenConnections()), "0");
    }
}

}  // namespace

int main() {
    RunFileTests({&TestManySlowFiles});
}
