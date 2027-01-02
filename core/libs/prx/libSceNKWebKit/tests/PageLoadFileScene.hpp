#pragma once

#include "prx/libSceNKWebKit/src/FileQueue.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <set>

namespace PageLoadFileScene {

using namespace PageLoadServer;

constexpr std::string_view kPicture = "not a picture";
constexpr std::string_view kDeclared = "<!doctype html><meta charset=utf-8>";
constexpr std::string_view kUndeclared = "<!doctype html>";
constexpr std::size_t kLittleText = 200;

inline Reply SheetOf(std::string_view text, std::string_view headers = "") {
    return PageOf(text, "Content-Type: text/css\r\n" + std::string(headers));
}

inline Reply ImageOf(std::string_view headers = "") {
    return PageOf(kPicture, "Content-Type: image/png\r\n" + std::string(headers));
}

inline Reply Never() { return {"", true}; }

inline Reply Later(const Reply& reply) { return {"", false, reply.text}; }

inline std::string PathOf(const std::string& request) {
    const auto start = request.find(' ') + 2;
    return request.substr(start, request.find(' ', start) - start);
}

inline std::string Sorted(const std::vector<std::string>& requests) {
    std::multiset<std::string> paths;
    for (const auto& request : requests) paths.insert(PathOf(request));
    std::string text;
    for (const auto& path : paths) text += (text.empty() ? "" : " ") + path;
    return text;
}

inline std::string HeaderOf(const std::vector<std::string>& requests, const std::string& path, const std::string& name) {
    const auto request = std::ranges::find(requests, path, &PathOf);
    Require(request != requests.end());
    const auto start = request->find("\r\n" + name + ": ");
    if (start == std::string::npos) return "none";
    const auto value = start + name.size() + 4;
    return request->substr(value, request->find("\r\n", value) - value);
}

inline void WaitUntil(const std::function<bool()>& isReached, int line) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (!isReached()) {
        Check(std::chrono::steady_clock::now() < end, line);
        RunUntilIdle();
        std::this_thread::sleep_for(1ms);
    }
}

inline std::size_t OpenConnections() { return NKWebKit::FileQueue::Shared().OpenConnections(); }

inline std::string Letters(std::size_t count) {
    std::string text;
    for (std::size_t index = 0; index < count; ++index) text += index % 5 ? "a" : " a";
    return text;
}

inline std::string Sheets(std::string_view attributes) {
    std::string text;
    for (const char* name : {"one.css", "two.css"}) text += "<link " + std::string(attributes) + " href=" + name + ">";
    return text;
}

inline void WaitForRequests(std::size_t count) {
    std::size_t seen = 0;
    WaitUntil([&] { return (seen += server->TakeRequests().size()) >= count; }, __LINE__);
}

inline std::unique_ptr<NetworkScene> OpenPage(const std::string& body, const Reply& image) {
    for (const char* name : {"one.css", "two.css", "import.css"}) server->Serve(name, {Later(SheetOf("p{}"))});
    server->Serve("picture.png", {image});
    server->Serve("layout.html", {PageOf(body)});
    auto scene = std::make_unique<NetworkScene>();
    server->TakeRequests();
    scene->LoadURL("layout.html");
    scene->RunUntil({"\nparsed"});
    return scene;
}

inline std::string FilesOf(std::string_view body, std::string_view headers = "Content-Type: text/html\r\n") {
    server->Serve("files.html", {PageOf(body, headers)});
    server->TakeRequests();
    NetworkScene scene;
    RequirePart(scene.RunURL("files.html"), "\nfinish");
    const bool hasPreload = body.find("preload") != std::string_view::npos || headers.find("preload") != std::string_view::npos;
    WaitUntil([&] { return !hasPreload || NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
    auto requests = server->TakeRequests();
    Require(std::erase_if(requests, [](const std::string& request) { return PathOf(request) == "files.html"; }) == 1);
    return Sorted(requests);
}

inline void RunFileTests(std::initializer_list<void (*)()> tests) {
    std::string addresses;
    for (const std::string name : {"one", "two", "three", "sub.one"}) addresses += (addresses.empty() ? "" : ",") + name + ".localhost=127.0.0.1";
    const Environment names("ANYPS5_DNS_OVERRIDE", addresses);
    RunNetworkTests(tests);
}

inline void ServeFiles() {
    for (const char* name : {"a.png", "b.png", "c.png", "d.png", "e.png", "f.png", "g.png", "dir/a.png"}) server->Serve(name, {ImageOf()});
    for (const char* name : {"b.css", "c.css", "dir/c.css"}) server->Serve(name, {SheetOf("p{}")});
    server->Serve("a.css", {SheetOf("@import 'dir/b.css'; p { background: url(no.png) }")});
    server->Serve("dir/b.css", {SheetOf("@import 'c.css'; @import '../a.css'; @import 'b.css#x';")});
}

inline void APS5_VABI TakeDomains(const void* domains, void* context) {
    auto& text = *static_cast<std::string*>(context);
    text = "domains";
    for (std::size_t index = 0; index < WKArrayGetSize(domains); ++index) text += " " + TextOf(Owned(WKRetain(WKArrayGetItemAtIndex(domains, index))));
}

inline std::string DomainsOf(const NetworkScene& scene) {
    std::string text;
    WKPageLoadedSubresourceDomains(scene.page, &TakeDomains, &text);
    Require(NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 || text.empty());
    WaitUntil([&] { return !text.empty(); }, __LINE__);
    return text;
}

}  // namespace PageLoadFileScene
