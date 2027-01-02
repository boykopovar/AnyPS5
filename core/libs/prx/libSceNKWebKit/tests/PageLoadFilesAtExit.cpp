#include "prx/libSceNKWebKit/src/FileQueue.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

constexpr std::size_t kConnections = 6;

}  // namespace

int main() {
#ifdef _WIN32
    WSADATA data;
    Require(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    ProgramSdk::Install();
    ProgramSdk::Use(ProgramSdk::Sdk800);
    WKRunLoopInitializeMain();
    server = new Server;
    start = server->root;
    std::string body = "<title>Open</title>";
    for (int index = 0; index < 20; ++index) {
        const auto path = "open.png?" + std::to_string(index);
        server->Serve(path, {{"", true}});
        body += "<img src=/" + path + ">";
    }
    server->Serve("open.html", {PageOf(body)});
    auto& scene = *new NetworkScene;
    scene.LoadURL("open.html");
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (server->waitingAnswers != kConnections) {
        Require(std::chrono::steady_clock::now() < end);
        RunUntilIdle();
        std::this_thread::sleep_for(1ms);
    }
    Require(NKWebKit::FileQueue::Shared().OpenConnections() == kConnections);
    return 0;
}
