#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

namespace {

using namespace PageLoadFileScene;

void TestFilesOfElements() {
    ServeFiles();
    RequireText(FilesOf("<img src=a.png><img src=' '><img><p>x"), "a.png");
    RequireText(FilesOf("<img src=a.png><img src='a.png#x'><img src=a.png>"), "a.png");
    RequireText(FilesOf("<img src=a.png srcset='b.png 1x, c.png 2x'>"), "b.png");
    RequireText(FilesOf("<picture><source type=text/x srcset=a.png><source media=print srcset=b.png><source srcset=c.png><img src=d.png></picture>"), "c.png");
    RequireText(FilesOf("<picture><source srcset=a.png><img src=b.png><img src=c.png></picture><picture><img src=d.png><source srcset=b.png><img src=c.png></picture>"), "a.png b.png d.png");
    RequireText(FilesOf("<input type=image src=a.png><input src=b.png><svg><image href=c.png /></svg><body background=d.png><table background=e.png><td background=f.png></table>"), "a.png c.png d.png e.png f.png");
    RequireText(FilesOf("<template><img src=a.png></template><img src=b1.png><base href=dir/><img src=a.png>"), "b1.png dir/a.png");
    RequireText(FilesOf("<link rel=stylesheet href=b.css><link rel='alternate stylesheet' title=x href=c.css><link rel=stylesheet disabled href=no.css><link rel=stylesheet type=text/plain href=no.css><link rel=icon href=no.png>"), "b.css c.css");
    RequireText(FilesOf("<link rel=stylesheet href=a.css>"), "a.css dir/b.css dir/c.css");
    RequireText(FilesOf("<style>@import 'b.css'; @import url(c.css) print; p{} @import 'no.css';</style><style type=text/x>@import 'no.css';</style>"), "b.css c.css");
    RequireText(FilesOf("<p style='background: url(no.png)'>"), "");
    RequireText(FilesOf("<link rel=preload as=image href=a.png><link rel=preload as=style href=a.css><link rel=preload as=image media=print href=no.png>"), "a.css a.png");
    RequireText(FilesOf("<p>x", "Content-Type: text/html\r\nLink: <a.png>; rel=preload; as=image, <b.css>; rel=preload; as=style; media=print, <c.css>; rel=stylesheet\r\n"), "a.png");
    const std::string preload = "Content-Type: text/html\r\nLink: <a.png>; rel=preload; as=image\r\n", noImages = "img-src 'none'";
    const std::string policy = "<meta http-equiv=Content-Security-Policy content=\"" + noImages + "\"><img src=b.png>";
    RequireText(FilesOf(policy, preload), "a.png");
    RequireText(FilesOf("<meta charset=utf-8>" + policy + std::string(5000, 'x'), preload), "a.png");
    RequireText(FilesOf("<p>x", preload + "Content-Security-Policy: " + noImages + "\r\n"), "");
    RequireText(FilesOf("<img src=http://127.0.0.1:25/a.png><img src=nothing:x><img src=about:blank><img src=blob:x><img src=data:image/png,x><img src='http://'>"), "");
    RequireText(FilesOf("<link rel=stylesheet href='data:text/css,@import%20\"" + server->root + "b.css\";@import%20\"no.css\"'>"), "b.css");
}

void TestAnswers() {
    ServeFiles();
    const std::string sheet = "@import 'b.css';", hash = "sha256-jmY/ROYzjvXCfaLXNDzIryM5y0zHb8G/AcO95NUM9ts=";
    const auto importsOf = [](const Reply& reply, std::string_view attributes = "", std::string_view before = "") {
        server->Serve("sheet.css", {reply});
        return FilesOf(std::string(before) + "<link rel=stylesheet href=sheet.css " + std::string(attributes) + ">");
    };
    RequireText(importsOf(SheetOf(sheet)), "b.css sheet.css");
    RequireText(importsOf(PageOf(sheet, "Content-Type: text/css\r\n", "404 Not Found")), "sheet.css");
    RequireText(importsOf(PageOf(sheet)), "b.css sheet.css");
    RequireText(importsOf(PageOf(sheet), "", "<!doctype html>"), "sheet.css");
    RequireText(importsOf(PageOf(sheet, "Content-Type: text/plain\r\nX-Content-Type-Options: nosniff\r\n")), "sheet.css");
    RequireText(importsOf(PageOf(sheet, ""), "", "<!doctype html>"), "b.css sheet.css");
    RequireText(importsOf(SheetOf(sheet), "integrity=sha256-AAAA"), "sheet.css");
    RequireText(importsOf(SheetOf(sheet), "integrity=nonsense"), "b.css sheet.css");
    RequireText(importsOf(SheetOf(sheet), "integrity=" + hash), "b.css sheet.css");
    RequireText(importsOf({"HTTP/1.1 200 OK\r\nContent-Type: text/css\r\nContent-Length: 100\r\n\r\n" + sheet}), "sheet.css");

    const std::string latinPage = "Content-Type: text/html; charset=windows-1252\r\n";
    server->Serve("sheet.css", {SheetOf("@import '\xc3\xa9.css';")});
    RequireText(FilesOf("<link rel=stylesheet href=sheet.css>", latinPage), "%C3%83%C2%A9.css sheet.css");
    server->Serve("sheet.css", {SheetOf("@charset \"utf-8\"; @import '\xc3\xa9.css';")});
    RequireText(FilesOf("<link rel=stylesheet href=sheet.css>", latinPage), "%C3%A9.css sheet.css");

    const std::string svgImage = "<svg><image href='\xc3\xa9.png?\xc3\xa9' /></svg>";
    RequireText(FilesOf(svgImage + "<base href=dir/>" + svgImage, latinPage), "%C3%83%C2%A9.png?%C3%83%C2%A9 dir/%C3%83%C2%A9.png?%C3%83%C2%A9");

    server->Serve("moved.css", {RedirectTo("/dir/moved.css")});
    server->Serve("dir/moved.css", {SheetOf("@import 'c.css'; @import '/moved.css';")});
    RequireText(FilesOf("<link rel=stylesheet href=moved.css>"), "dir/c.css dir/moved.css moved.css");
    server->Serve("parts.png", {{"HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=next\r\n\r\n--next\r\nContent-Type: image/png\r\n\r\nx\r\n--next\r\n", true}});
    server->Serve("parts.html", {PageOf("<img src=parts.png>")});
    {
        NetworkScene scene;
        RequirePart(scene.RunURL("parts.html"), "\nfinish");
        RequireText(std::to_string(NKWebKit::FileQueue::Shared().OpenConnections()), "1");
    }
    {
        const std::string image = "<img src=parts.png>";
        server->Serve("parts.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(2 * image.size()) + "\r\n\r\n" + image, false, image}});
        server->TakeRequests();
        NetworkScene scene;
        scene.LoadURL("parts.html");
        WaitForRequests(2);
        const auto end = std::chrono::steady_clock::now() + 200ms;
        WaitUntil([end] { return std::chrono::steady_clock::now() > end; }, __LINE__);
        server->Release();
        scene.RunUntil({"\nfinish"});
        RequireText(std::to_string(NKWebKit::FileQueue::Shared().OpenConnections()), "1");
    }
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    server->Serve("loop.png", {RedirectTo("/loop.png")});
    std::string loop = "loop.png";
    for (int count = 0; count < 20; ++count) loop += " loop.png";
    RequireText(FilesOf("<img src=loop.png>"), loop);
    server->Serve("away.png", {RedirectTo("file:///page/a.png")});
    RequireText(FilesOf("<img src=away.png>"), "away.png");

    const auto importsOfOther = [](const Reply& reply, std::string_view attributes) {
        server->Serve("sheet.css", {reply});
        return FilesOf("<link rel=stylesheet href=" + AddressOnLocalhost("sheet.css") + " " + std::string(attributes) + ">");
    };
    const auto allowed = "Access-Control-Allow-Origin: " + server->root.substr(0, server->root.size() - 1) + "\r\n";
    RequireText(importsOfOther(SheetOf(sheet), ""), "b.css sheet.css");
    RequireText(importsOfOther(SheetOf(sheet), "crossorigin"), "sheet.css");
    RequireText(importsOfOther(SheetOf(sheet, "Access-Control-Allow-Origin: *\r\n"), "crossorigin"), "b.css sheet.css");
    RequireText(importsOfOther(SheetOf(sheet, "Access-Control-Allow-Origin: *\r\n"), "crossorigin=use-credentials"), "sheet.css");
    RequireText(importsOfOther(SheetOf(sheet, allowed), "crossorigin=use-credentials"), "sheet.css");
    RequireText(importsOfOther(SheetOf(sheet, allowed + "Access-Control-Allow-Credentials: true\r\n"), "crossorigin=use-credentials"), "b.css sheet.css");
    RequireText(importsOfOther(SheetOf(sheet), "integrity=" + hash), "sheet.css");
    RequireText(importsOfOther(SheetOf(sheet, allowed), "crossorigin integrity=" + hash), "b.css sheet.css");
    RequireText(importsOfOther(SheetOf(sheet, "Cross-Origin-Resource-Policy: same-origin\r\n"), ""), "sheet.css");
}

void TestReloadsAndListItems() {
    ServeFiles();
    server->Serve("files.html", {PageOf("<title>Files</title><img src=a.png><link rel=stylesheet href=b.css>")});
    NetworkScene scene;
    const auto requireFiles = [&scene](const std::string& events) {
        RequirePart(events, "\nfinish");
        Require(events.find("\nbroken") == std::string::npos);
        RequireText(TitleOf(scene), "Files");
        RequireText(Sorted(server->TakeRequests()), "a.png b.css files.html");
    };
    server->TakeRequests();
    requireFiles(scene.RunURL("files.html"));
    requireFiles(scene.Reload());
    for (const auto reload : {&WKPageReload, &WKPageReloadFromOrigin}) {
        reload(scene.page);
        RequirePart(scene.Wait(), "\nfinish");
        const auto requests = server->TakeRequests();
        const bool asksServer = Program() >= ProgramSdk::Sdk900 && reload == &WKPageReloadFromOrigin;
        for (const char* name : {"a.png", "b.css"}) {
            for (const char* header : {"Pragma", "Cache-Control"}) RequireText(HeaderOf(requests, name, header), asksServer ? "no-cache" : "none");
        }
    }

    server->Serve("a.png", {Never(), ImageOf()});
    WKPageReload(scene.page);
    WaitForRequests(3);
    scene.RunUntil({"\nparsed"});
    scene.Take();
    requireFiles(scene.Reload());

    scene.RunURL("b.html");
    WKPageTerminate(scene.page);
    scene.Reload();
    server->TakeRequests();
    WKPageGoBack(scene.page);
    requireFiles(scene.Wait());
}

void TestFilesInParts() {
    ServeFiles();
    struct Row {
        std::string first;
        std::string rest;
        std::string files;
    };
    const Row rows[] = {
        {"<img src=a.png>", "<img src=b.png>", "a.png b.png"},
        {"<table><tr><td>x</td></tr>", "<img src=a.png><tr><td><img src=b.png>", "a.png b.png"},
        {"<b><p>x</p><p>y", "<img src=a.png></b><img src=b.png>", "a.png b.png"},
        {"<b><p><img src=a.png>", "</b><img src=b.png>", "a.png b.png"},
        {"<picture><source srcset=a.png><img src=b.png>", "<img src=c.png><source srcset=d.png><img src=e.png></picture><img src=f.png>", "a.png f.png"},
        {"<style>@import 'b", ".css';</style><img src=a.png>", "a.png b.css"},
        {"<table><style>@import 'b", ".css';</style><link rel=stylesheet href=c.css>", "b.css c.css"},
        {"<body><p>x", "<body background=a.png><p>y", "a.png"},
        {"<template><img src=" + server->root + "a.png>", "<img src=" + server->root + "b.png></template><img src=c.png>", "c.png"},
    };
    for (const auto& [first, rest, files] : rows) {
        const auto start = "<!doctype html><meta charset=utf-8><title>T</title>" + first;
        server->Serve("parts.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + std::to_string(start.size() + rest.size()) + "\r\n\r\n" + start, false, rest}});
        server->TakeRequests();
        NetworkScene scene;
        scene.LoadURL("parts.html");
        scene.RunUntil({"\ncommit"});
        Require(scene.events.find("\nparsed") == std::string::npos);
        server->Release();
        scene.RunUntil({"\nfinish"});
        RequireText(Sorted(server->TakeRequests()), files + " parts.html");
    }
}

void TestPolicies() {
    ServeFiles();
    const auto withPolicy = [](std::string_view body, const std::string& policy) { return FilesOf(body, "Content-Type: text/html\r\nContent-Security-Policy: " + policy + "\r\n"); };
    constexpr std::string_view body = "<img src=a.png><link rel=stylesheet href=a.css>";
    RequireText(withPolicy(body, "img-src 'none'"), "a.css dir/b.css dir/c.css");
    RequireText(withPolicy(body, "style-src 'none'"), "a.png");
    RequireText(withPolicy(body, "default-src 'none'"), "");
    RequireText(withPolicy(body, "style-src " + server->root + "a.css"), "a.css a.png");
    RequireText(FilesOf("<link rel=stylesheet href=b.css><meta http-equiv=Content-Security-Policy content=\"img-src 'none'; style-src 'none'\"><link rel=stylesheet href=c.css><img src=a.png>"), "b.css");
    RequireText(FilesOf("<img src=a.png><meta http-equiv=Content-Security-Policy content=\"img-src 'none'\"><img src=b.png>"), "a.png b.png");
    server->Serve("moved.png", {RedirectTo(AddressOnLocalhost("b.png"))});
    RequireText(withPolicy("<img src=moved.png>", "img-src 'self'"), "moved.png");
    RequireText(withPolicy("<img src=moved.png>", "img-src *"), "b.png moved.png");
    RequireText(withPolicy("<img src=moved.png>", "img-src " + server->root + "moved.png " + AddressOnLocalhost("other.png")), "b.png moved.png");
    RequireText(withPolicy("<img src=moved.png>", "img-src " + server->root + "other.png " + AddressOnLocalhost("b.png")), "");
}

void TestInsecureFiles() {
    ServeFiles();
    const auto image = "<img src=" + server->root + "a.png>", sheet = "<link rel=stylesheet href=" + server->root + "a.css>";
    const auto filesOf = [](const std::string& body) {
        server->TakeRequests();
        NetworkScene scene;
        WKPageStateClientV0 client{};
        client.base = {0, &scene};
        client.didChangeHasOnlySecureContent = [](const void* clientInfo) APS5_VABI { SceneOf(clientInfo).events += "\nsecurity"; };
        WKPageSetPageStateClient(scene.page, &client.base);
        const Owned text(WKStringCreateWithUTF8CString(body.c_str())), base(WKURLCreateWithUTF8CString("https://secure.test/x/"));
        WKPageLoadHTMLString(scene.page, text.Get(), base.Get());
        scene.RunUntil({"\nfinish"});
        const auto first = scene.events.find("\nsecurity");
        return Sorted(server->TakeRequests()) + (scene.events.find("\nsecurity", first + 1) == std::string::npos ? "" : " insecure");
    };
    const std::string block = "<meta http-equiv=Content-Security-Policy content=block-all-mixed-content>";
    RequireText(filesOf(image), "a.png insecure");
    RequireText(filesOf(sheet), "");
    RequireText(filesOf(block + image + sheet), "");
    RequireText(filesOf("<meta http-equiv=Content-Security-Policy content=\"img-src https:\">" + image), "");
}

void TestRedirectsToOneServer() {
    const auto port = server->root.substr(16);
    std::string body = "<title>Moved</title>";
    std::vector<std::string> targets;
    for (const std::string host : {"one", "two", "three"}) {
        for (int index = 0; index < 5; ++index) {
            const auto name = host + std::to_string(index);
            body += "<link rel=stylesheet href=http://" + host + ".localhost" + port + "from/" + name + ">";
            server->Serve("from/" + name, {RedirectTo("http://localhost" + port + "to/" + name)});
            server->Serve("to/" + name, {Never()});
            targets.push_back("to/" + name);
        }
    }
    server->Serve("moved.html", {PageOf(body)});
    server->TakeRequests();
    NetworkScene scene;
    std::vector<std::string> requests;
    const auto count = [&](std::string_view start) {
        std::ranges::move(server->TakeRequests(), std::back_inserter(requests));
        return std::ranges::count_if(requests, [&](const std::string& request) { return PathOf(request).starts_with(start); });
    };
    scene.LoadURL("moved.html");
    WaitUntil([&] { return count("from/") == 15 && NKWebKit::FileQueue::Shared().OpenConnections() == server->waitingAnswers; }, __LINE__);
    RequireText(std::to_string(server->waitingAnswers), "6");
    WKPageStopLoading(scene.page);
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    RequireText(std::to_string(NKWebKit::FileQueue::Shared().OpenConnections()), "0");
    RequireText(std::to_string(count("to/")), "6");
    scene.RunUntil({"\nbroken"});
    scene.Take();
    for (const auto& target : targets) server->Serve(target, {SheetOf("p{}")});
    requests.clear();
    RequirePart(scene.RunURL("moved.html"), "\nfinish");
    RequireText(std::to_string(count("to/")), "15");
}

void TestProgressAfterAnEndedFile() {
    const std::string first = "<!doctype html><meta charset=utf-8><img src=a.png>", rest = "<img src=never.png>";
    server->Serve("a.png", {ImageOf()});
    server->Serve("never.png", {Never()});
    server->Serve("ended.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + std::to_string(first.size() + rest.size()) + "\r\n\r\n" + first, false, rest}});
    server->TakeRequests();
    NetworkScene scene;
    scene.LoadURL("ended.html");
    std::string seen;
    WaitUntil([&] { return (seen += " " + Sorted(server->TakeRequests())).find("a.png") != std::string::npos && !NKWebKit::FileQueue::Shared().OpenConnections(); }, __LINE__);
    const auto afterNotice = std::chrono::steady_clock::now() + 250ms;
    WaitUntil([&] { return std::chrono::steady_clock::now() > afterNotice; }, __LINE__);
    Require(WKPageGetEstimatedProgress(scene.page) < 0.5);
    server->Release();
    scene.RunUntil({"\nparsed"});
    Require(WKPageGetEstimatedProgress(scene.page) == 0.5);
    WaitUntil([] { return server->waitingAnswers == 1; }, __LINE__);
    WKPageStopLoading(scene.page);
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
}

void TestAlternatePagesThatStop() {
    server->Serve("unreadable.css", {SheetOf(kUnreadableSheet)});
    server->Serve("importing.css", {SheetOf("@import 'unreadable.css';")});
    for (const std::string page : kPagesThatStop) {
        NetworkScene scene;
        LoadAlternateOfFailedLoad(scene, "<title>1</title>" + page, server->root);
        if (NetworkScene::NextStop() == "no stop") RequireText(page + scene.Take(), "a page that stops");
        scene.Take();
        LoadAlternate(scene, "<title>2</title>", server->root);
        scene.RunUntil({"\nfinish"});
        RequireText(TitleOf(scene), "2");
    }
}

void TestProgressOfEndedFiles() {
    constexpr NKWebKit::LoadProgress::Item kEnded = 1, kOpen = 2;
    const auto progressAfter = [](std::int64_t endedLength) {
        NKWebKit::LoadProgress progress;
        progress.EndFirstLayout();
        if (endedLength) progress.Expect(kEnded, endedLength);
        progress.Complete(kEnded);
        progress.Expect(kOpen, 1000);
        return progress.Receive(kOpen, 500);
    };
    Require(progressAfter(0).has_value() && progressAfter(1000) == progressAfter(0));
}

}  // namespace

int main() {
    RunFileTests({&TestFilesOfElements, &TestAnswers, &TestFilesInParts, &TestPolicies, &TestInsecureFiles, &TestRedirectsToOneServer, &TestProgressAfterAnEndedFile, &TestProgressOfEndedFiles, &TestAlternatePagesThatStop, &TestReloadsAndListItems});
}
