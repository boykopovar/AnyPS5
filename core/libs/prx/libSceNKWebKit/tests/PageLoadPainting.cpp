#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"
#include "prx/libSceNKWebKit/tests/PaintedScene.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

namespace {

using namespace PageLoadServer;
using NetworkPaintedScene = PaintedScene<NetworkScene>;

void TestReloadWithLateFile() {
    NetworkPaintedScene scene;
    const auto load = [&](bool isReload) {
        if (isReload) WKPageReload(scene.page);
        else scene.LoadURL("late.html");
        scene.RunUntil({"\ncommit"});
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        while ((!scene.displays || scene.Paint() != kRed) && std::chrono::steady_clock::now() < end) RunUntilIdle();
        scene.RequireRepaint(kRed);
        while (!std::ranges::any_of(server->TakeRequests(), [](const auto& request) { return request.find("late.png") != std::string::npos; })) RunUntilIdle();
        server->Release();
        scene.Wait();
    };
    load(false);
    Require(scene.displays == 0);
    load(true);
    scene.RequireRepaint(kRed);
}

void TestChangeWhileLoading() {
    constexpr std::uint32_t white = 0xffffffff;
    NetworkPaintedScene scene;
    scene.RunURL("white.html");
    scene.RequireRepaint(white);
    server->TakeRequests();
    scene.LoadURL("slow.html");
    scene.RunUntil({"\nstart"});
    WKViewSetDrawsBackground(scene.view, false);
    RunUntilIdle();
    Require(scene.displays == 0 && scene.Paint() == white);
    while (server->TakeRequests().empty()) std::this_thread::yield();
    server->Release();
    scene.Wait();
    scene.RequireRepaint(kBlue);
}

}  // namespace

int main() {
    RunNetworkTests({[] {
        server->Serve("white.html", {PageOf("<!doctype html>")});
        server->Serve("slow.html", {{"", false, PageOf("<!doctype html><body bgcolor=blue>").text}});
        server->Serve("late.html", {PageOf("<!doctype html><body bgcolor=red><img hidden src=late.png>")});
        server->Serve("late.png", {{"", false, PageOf("", "", "404 Not Found").text}});
        TestReloadWithLateFile();
        TestChangeWhileLoading();
    }});
}
