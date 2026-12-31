#include "prx/libSceNKWebKit/src/FileQueue.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <algorithm>
#include <memory>
#include <set>

namespace {

using namespace PageLoadServer;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

constexpr std::string_view kPicture = "not a picture";
constexpr std::size_t kConnections = 17;

Reply SheetOf(std::string_view text, std::string_view headers = "") {
    return PageOf(text, "Content-Type: text/css\r\n" + std::string(headers));
}

Reply ImageOf(std::string_view headers = "") {
    return PageOf(kPicture, "Content-Type: image/png\r\n" + std::string(headers));
}

Reply Never() { return {"", true}; }

Reply Later(const Reply& reply) { return {"", false, reply.text}; }

std::string PathOf(const std::string& request) {
    const auto start = request.find(' ') + 2;
    return request.substr(start, request.find(' ', start) - start);
}

std::string Sorted(const std::vector<std::string>& requests) {
    std::multiset<std::string> paths;
    for (const auto& request : requests) paths.insert(PathOf(request));
    std::string text;
    for (const auto& path : paths) text += (text.empty() ? "" : " ") + path;
    return text;
}

std::string HeaderOf(const std::vector<std::string>& requests, const std::string& path, const std::string& name) {
    const auto request = std::ranges::find(requests, path, &PathOf);
    Require(request != requests.end());
    const auto start = request->find("\r\n" + name + ": ");
    if (start == std::string::npos) return "none";
    const auto value = start + name.size() + 4;
    return request->substr(value, request->find("\r\n", value) - value);
}

void WaitUntil(const std::function<bool()>& isReached, int line) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (!isReached()) {
        Check(std::chrono::steady_clock::now() < end, line);
        RunUntilIdle();
        std::this_thread::sleep_for(1ms);
    }
}

std::string EventNames(const std::string& events) {
    std::string names;
    for (std::size_t start = 1; start < events.size();) {
        const auto end = std::min(events.find('\n', start), events.size());
        names += (names.empty() ? "" : ", ") + events.substr(start, events.find(" |", start) - start);
        start = end + 1;
    }
    return names;
}

std::string FilesOf(std::string_view body, std::string_view headers = "Content-Type: text/html\r\n") {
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

void ServeFiles() {
    for (const char* name : {"a.png", "b.png", "c.png", "d.png", "e.png", "f.png", "g.png", "dir/a.png"}) server->Serve(name, {ImageOf()});
    for (const char* name : {"b.css", "c.css", "dir/c.css"}) server->Serve(name, {SheetOf("p{}")});
    server->Serve("a.css", {SheetOf("@import 'dir/b.css'; p { background: url(no.png) }")});
    server->Serve("dir/b.css", {SheetOf("@import 'c.css'; @import '../a.css'; @import 'b.css#x';")});
}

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

void APS5_VABI TakeDomains(const void* domains, void* context) {
    auto& text = *static_cast<std::string*>(context);
    text = "domains";
    for (std::size_t index = 0; index < WKArrayGetSize(domains); ++index) text += " " + TextOf(Owned(WKRetain(WKArrayGetItemAtIndex(domains, index))));
}

std::string DomainsOf(const NetworkScene& scene) {
    std::string text;
    WKPageLoadedSubresourceDomains(scene.page, &TakeDomains, &text);
    Require(ProgramWebKitVersion() == WebKitVersion::V610 || text.empty());
    WaitUntil([&] { return !text.empty(); }, __LINE__);
    return text;
}

void TestDomains() {
    ServeFiles();
    const auto port = server->root.substr(16);
    server->Serve("away/a.png", {RedirectTo("http://two.localhost" + port + "a.png")});
    server->Serve("domains.html", {PageOf("<img src=a.png><img src=http://localhost" + port + "a.png><img src=http://sub.one.localhost" + port + "missing.png><img src=away/a.png><img src=data:image/png,x><img src=http://three.localhost:25/a.png>")});
    server->Serve("plain.html", {PageOf("<title>Plain</title>")});
    NetworkScene scene;
    RequireText(DomainsOf(scene), "domains");
    scene.RunURL("domains.html");
    const auto domains = DomainsOf(scene);
    for (const char* domain : {" localhost", " one.localhost", " two.localhost", " nullOrigin"}) RequirePart(domains, domain);
    Require(domains.find("127.0.0.1") == std::string::npos && (domains.find(" three.localhost") != std::string::npos) == (Program() < 0x05000000));
    WKPageClearLoadedSubresourceDomains(scene.page);
    RequireText(DomainsOf(scene), "domains");
    scene.RunURL("domains.html");
    scene.RunURL("plain.html");
    RequireText(DomainsOf(scene), "domains");
    server->Serve("named.html", {PageOf("<style>p { background: url(a.png) } q { background: url(http://four.localhost/a.png) }</style>")});
    scene.RunURL("named.html");
    std::string text;
    RequireText(Stopped([&] {
        WKPageLoadedSubresourceDomains(scene.page, &TakeDomains, &text);
        RunUntilIdle();
    }), "WKPageLoadedSubresourceDomains: a sheet that names a file of another domain not implemented");
    WKPageClose(scene.page);
    RequireText(DomainsOf(scene), "domains");
}

void TestHeadersOfFiles() {
    ServeFiles();
    const auto port = server->root.substr(16);
    server->Serve("dir/page.html?q", {PageOf("<img src=../a.png><img referrerpolicy=no-referrer src=../b.png><img src=http://localhost" + port + "c.png><img crossorigin src=http://localhost" + port
        + "d.png><link rel=stylesheet href=../a.css><img crossorigin src=../e.png><meta name=referrer content=origin><img src=../f.png>", "Content-Type: text/html\r\nSet-Cookie: page=1; Path=/\r\n")});
    server->TakeRequests();
    NetworkScene scene;
    scene.RunURL("dir/page.html?q#f");
    const auto requests = server->TakeRequests();
    const auto page = server->root + "dir/page.html?q", origin = server->root.substr(0, server->root.size() - 1);
    const bool knowsWebP = Program() >= 0x05000000, tellsMetadata = ProgramWebKitVersion() == WebKitVersion::V616;
    const std::string images = std::string(knowsWebP ? "image/webp," : "") + "image/png,image/svg+xml,image/*;q=0.8,*/*;q=0.5";
    RequireText(HeaderOf(requests, "a.png", "Accept"), images);
    RequireText(HeaderOf(requests, "a.css", "Accept"), "text/css,*/*;q=0.1");
    RequireText(HeaderOf(requests, "a.png", "Referer"), page);
    RequireText(HeaderOf(requests, "b.png", "Referer"), "none");
    RequireText(HeaderOf(requests, "c.png", "Referer"), page);
    RequireText(HeaderOf(requests, "f.png", "Referer"), server->root);
    RequireText(HeaderOf(requests, "a.png", "User-Agent"), HeaderOf(requests, "dir/page.html?q", "User-Agent"));
    RequireText(HeaderOf(requests, "a.png", "Cookie"), "page=1");
    Require(HeaderOf(requests, "c.png", "Cookie") != "page=1");
    RequireText(HeaderOf(requests, "e.png", "Cookie"), "page=1");
    RequireText(HeaderOf(requests, "a.png", "Origin"), "none");
    RequireText(HeaderOf(requests, "d.png", "Origin"), origin);
    RequireText(HeaderOf(requests, "e.png", "Origin"), origin);
    RequireText(HeaderOf(requests, "a.png", "Upgrade-Insecure-Requests"), "none");
    RequireText(HeaderOf(requests, "a.png", "Sec-Fetch-Dest"), tellsMetadata ? "image" : "none");
    RequireText(HeaderOf(requests, "a.css", "Sec-Fetch-Dest"), tellsMetadata ? "style" : "none");
    RequireText(HeaderOf(requests, "a.png", "Sec-Fetch-Mode"), tellsMetadata ? "no-cors" : "none");
    RequireText(HeaderOf(requests, "d.png", "Sec-Fetch-Mode"), tellsMetadata ? "cors" : "none");
    RequireText(HeaderOf(requests, "a.png", "Sec-Fetch-Site"), tellsMetadata ? "same-origin" : "none");
    RequireText(HeaderOf(requests, "c.png", "Sec-Fetch-Site"), tellsMetadata ? "cross-site" : "none");

    server->Serve("cookie.png", {ImageOf("Set-Cookie: file=1; Path=/\r\n")});
    server->Serve("cookie.html", {PageOf("<img src=http://localhost" + port + "cookie.png>")});
    server->Serve("after.html", {PageOf("<img src=http://localhost" + port + "c.png><img crossorigin src=http://localhost" + port + "d.png>")});
    scene.RunURL("cookie.html");
    server->TakeRequests();
    scene.RunURL("after.html");
    const auto later = server->TakeRequests();
    RequireText(HeaderOf(later, "c.png", "Cookie"), "file=1");
    RequireText(HeaderOf(later, "d.png", "Cookie"), "none");
}

void TestProgramsBefore500() {
    if (Program() != 0x05000000) return;
    ProgramSdk::Use(0x03000000);
    TestDomains();
    TestHeadersOfFiles();
    ProgramSdk::Use(0x05000000);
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

void TestOpenFiles() {
    ServeFiles();
    const auto runWith = [](const std::string& file, std::string_view body) {
        server->Serve(file, {Later(file.ends_with("css") ? SheetOf("@import 'b.css';") : ImageOf())});
        server->Serve("open.html", {PageOf(body)});
        server->TakeRequests();
        auto scene = std::make_unique<NetworkScene>();
        scene->LoadURL("open.html");
        scene->RunUntil({"\nparsed"});
        std::string seen;
        WaitUntil([&] { return (seen += " " + Sorted(server->TakeRequests())).find(file) != std::string::npos; }, __LINE__);
        return scene;
    };
    for (const auto& [file, body] : {std::pair{"late.png", "<img src=late.png>"}, {"late.css", "<link rel=stylesheet href=late.css>"}, {"late.css", "<style>@import 'late.css';</style>"}}) {
        const auto scene = runWith(file, body);
        Require(scene->events.find("\nfinish") == std::string::npos);
        Require(WKPageGetEstimatedProgress(scene->page) < 1);
        server->Release();
        scene->RunUntil({"\nfinish"});
        RequireText(EventNames(scene->Take()), "action, start, response shown, commit, parsed, finish");
        RequireText(Sorted(server->TakeRequests()), std::string_view(file) == "late.css" ? "b.css" : "");
    }
    const auto scene = runWith("late.png", "<link rel=preload as=image href=late.png>");
    scene->RunUntil({"\nfinish"});
    server->Release();
}

void TestStop() {
    server->Serve("never.png", {Never()});
    server->Serve("never.html", {PageOf("<title>Never</title><img src=never.png>")});
    server->Serve("a.html", {PageOf("<title>A</title><p>a")});
    const auto open = [](NetworkScene& scene) {
        scene.LoadURL("never.html");
        scene.RunUntil({"\nparsed"});
        WaitUntil([] { return server->waitingAnswers == 1; }, __LINE__);
        scene.Take();
    };
    NetworkScene scene;
    scene.ListenToState();
    open(scene);
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nbroken"});
    RequirePart(scene.events, "\nbroken WebKitErrorDomain 302 'Load request cancelled' never.html | never.html - never.html - 1.00");
    RequirePart(scene.events, "\nloading");
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);
    RequireText(TitleOf(scene), "Never");

    open(scene);
    const auto events = scene.RunURL("a.html");
    Require(events.find("\nbroken") == std::string::npos && events.find("\nfail") == std::string::npos);
    RequirePart(events, "\nstart | a.html a.html never.html - 0.50");
    RequirePart(events, "\nfinish | a.html - a.html - 1.00");
    WaitUntil([] { return server->waitingAnswers == 0; }, __LINE__);

    server->Serve("cut.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 5000\r\n\r\n<title>T</title><img src=late.png>" + std::string(1100, ' ')}});
    server->Serve("late.png", {Later(ImageOf())});
    server->TakeRequests();
    scene.Take();
    scene.LoadURL("cut.html");
    std::string seen;
    WaitUntil([&] { return (seen += " " + Sorted(server->TakeRequests())).find("late.png") != std::string::npos; }, __LINE__);
    RunUntilIdle();
    Require(scene.events.find("\nbroken") == std::string::npos);
    server->Release();
    scene.RunUntil({"\nbroken"});
    RequirePart(scene.events, "\nbroken CurlErrorDomain 18 'Transferred a partial file' cut.html | cut.html - cut.html - 1.00");
    Require(scene.events.find("\nparsed") == std::string::npos);
}

void TestLocalFiles() {
    const Folder folder;
    server->Serve("b.css", {SheetOf("")});
    folder.Write("local.html", "<title>Local</title><link rel=stylesheet href=in/local.css><img src=a.png><img src=missing.png>");
    folder.Write("in/local.css", "@import '" + server->root + "b.css'; @import 'next.css'; @import 'missing.css';");
    folder.Write("in/next.css", "@import url(" + server->root + "b.css?next);");
    server->Serve("b.css?next", {SheetOf("")});
    server->TakeRequests();
    NetworkScene scene;
    scene.Load("file:///page/local.html");
    scene.RunUntil({"\nfinish"});
    const auto requests = server->TakeRequests();
    RequireText(Sorted(requests), "b.css b.css?next");
    for (const auto& request : requests) RequireText(HeaderOf({request}, PathOf(request), "Referer"), "none");
    RequireText(TitleOf(scene), "Local");
}

void TestImagesOff() {
    ServeFiles();
    server->Serve("off.html", {PageOf("<title>Off</title><img src=a.png><img src=http://one.localhost:1/a.png><link rel=stylesheet href=b.css><noscript><img src=c.png></noscript>")});
    NetworkScene scene;
    const auto* preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
    const auto requests = [&] {
        server->TakeRequests();
        RequirePart(scene.RunURL("off.html"), "\nfinish");
        return Sorted(server->TakeRequests());
    };
    WKPreferencesSetLoadsImagesAutomatically(preferences, false);
    RequireText(requests(), "b.css off.html");
    WKPreferencesSetLoadsImagesAutomatically(preferences, true);
    RequireText(requests(), "a.png b.css off.html");
    WKPreferencesSetJavaScriptEnabled(preferences, false);
    RequireText(requests(), "a.png b.css c.png off.html");
}

void TestManySlowFiles() {
    std::string body = "<title>Many</title>";
    for (const std::string host : {"127.0.0.1", "localhost", "one.localhost", "two.localhost"}) {
        for (int index = 0; index < 10; ++index) body += "<img src=http://" + host + server->root.substr(16) + "never.png?" + std::to_string(index) + ">";
    }
    for (int index = 0; index < 10; ++index) server->Serve("never.png?" + std::to_string(index), {Never()});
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
    RunNetworkTests({&TestFilesOfElements, &TestAnswers, &TestPolicies, &TestInsecureFiles, &TestDomains, &TestHeadersOfFiles, &TestProgramsBefore500, &TestProgressOfEndedFiles, &TestOpenFiles, &TestStop, &TestLocalFiles, &TestImagesOff, &TestManySlowFiles});
}
