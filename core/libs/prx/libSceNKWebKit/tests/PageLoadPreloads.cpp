#include "prx/libSceNKWebKit/tests/PageLoadFileScene.hpp"

namespace {

using namespace PageLoadFileScene;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;

constexpr std::string_view kPage = "Content-Type: text/html\r\n";

bool Is616() { return ProgramWebKitVersion() == WebKitVersion::V616; }

std::string Preload(const std::string& destination, const std::string& address, const std::string& attributes = "") {
    return "<link rel=preload as='" + destination + "' href=" + address + " " + attributes + ">";
}

std::string Module(const std::string& address, const std::string& attributes = "") {
    return "<link rel=modulepreload href=" + address + " " + attributes + ">";
}

void ServeOthers() {
    for (const char* name : {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k"}) server->Serve(name, {PageOf("x", "Content-Type: text/plain\r\n")});
}

void TestKinds() {
    ServeOthers();
    RequireText(FilesOf(Preload("script", "a") + Preload("font", "b") + Preload("track", "c") + Preload("fetch", "d")), "a b c d");
    RequireText(FilesOf(Preload("Script", "a") + Preload("FONT", "b") + Preload("Track", "c") + Preload("FETCH", "d")), Is616() ? "d" : "a b c d");
    RequireText(FilesOf(Preload("worker", "a") + Preload("sharedworker", "b") + Preload("serviceworker", "c") + Preload("audioworklet", "d") + Preload("paintworklet", "e") + Preload("Worker", "f")), Is616() ? "a b c d e" : "");
    RequireText(FilesOf(Preload("", "a") + Preload("document", "b") + Preload("audio", "c") + Preload("video", "d") + Preload("manifest", "e") + Preload("xslt", "f") + "<link rel=preload href=g>"), "");
    RequireText(FilesOf("<link rel='preload stylesheet' as=font href=a><link rel='preload modulepreload' as=font href=b><link rel='modulepreload stylesheet' href=c>"), "a c");
    RequireText(FilesOf("<p>x", std::string(kPage) + "Link: <a>; rel=preload; as=script, <b>; rel=preload; as=font, <c>; rel=preload; as=track, <d>; rel=preload; as=fetch, <e>; rel=modulepreload, <f>; rel=preload; as=worker, <g>; rel=prefetch; as=script\r\n"), Is616() ? "a b c d e f" : "a b c d");
}

void TestModules() {
    ServeOthers();
    RequireText(FilesOf(Module("a", "as=script") + Module("b", "as=worker") + Module("c", "as=font") + Module("d", "as=image") + Module("e", "as=other") + Module("f", "as=document") + Module("g", "as=fetch") + Module("h", "as=''") + Module("i", "as=track") + Module("j", "as=style") + Module("k")), Is616() ? "a b e f h k" : "");
    RequireText(FilesOf(Module("a", "type=text/plain") + Module("b", "media=print") + Module("c") + Module("c")), Is616() ? "c" : "");
}

void TestTypes() {
    ServeOthers();
    RequireText(FilesOf(Preload("script", "a", "type=text/plain") + Preload("script", "b", "type=TEXT/JavaScript") + Preload("script", "c", "type=module") + Preload("script", "d", "type='text/javascript; charset=utf-8'")), "b");
    RequireText(FilesOf(Preload("font", "a", "type=font/WOFF2") + Preload("font", "b", "type=font/otf") + Preload("font", "c", "type=application/x-font-ttf") + Preload("font", "d", "type=font/x") + Preload("font", "e", "type=text/css") + Preload("font", "f", "type=font/sfnt")), "a b f");
    RequireText(FilesOf(Preload("track", "a", "type=text/vtt") + Preload("track", "b", "type=text/plain") + Preload("fetch", "c", "type=x/y")), "a c");
    RequireText(FilesOf(Preload("script", "a", "media=print") + Preload("font", "b", "media=screen") + Preload("script", "c", "media=','") + Preload("script", "d", "media='print,screen'") + Preload("script", "e", "media=' '") + Preload("script", "f", "media='screen,'")), "b d e f");
    RequireText(FilesOf("<p>x", std::string(kPage) + "Link: <a>; rel=preload; as=script; type=text/plain, <b>; rel=preload; as=script; type=text/javascript, <files.html>; rel=preload; as=fetch, <files.html#x>; rel=preload; as=script\r\n"), "b");
}

std::vector<std::string> RequestsAfter(const std::string& first, const std::string& rest, const std::string& headers = "") {
    const auto start = "<!doctype html><meta charset=utf-8><title>T</title>" + first;
    server->Serve("parts.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n" + headers + "Content-Length: " + std::to_string(start.size() + rest.size()) + "\r\n\r\n" + start, false, rest}});
    server->TakeRequests();
    NetworkScene scene;
    scene.LoadURL("parts.html");
    WaitForRequests(2);
    WaitUntil([] { return OpenConnections() == 0; }, __LINE__);
    server->TakeRequests();
    server->Release();
    scene.RunUntil({"\nfinish"});
    WaitUntil([] { return OpenConnections() == 0; }, __LINE__);
    return server->TakeRequests();
}

void TestRepeatedAddresses() {
    ServeOthers();
    server->Serve("a.png", {ImageOf()});
    const std::string crossOrigin = "crossorigin", withSignIn = "crossorigin=use-credentials";
    RequireText(FilesOf(Preload("script", "a") + Preload("script", "a") + Preload("font", "a#x")), "a");
    RequireText(FilesOf(Preload("script", "a") + Preload("font", "a", crossOrigin) + Preload("track", "a")), "a a");
    RequireText(FilesOf(Preload("script", "a", crossOrigin) + Preload("script", "a") + Preload("script", "a", withSignIn)), "a a");
    RequireText(FilesOf(Preload("font", "a") + Preload("script", "a", crossOrigin)), "a");
    RequireText(FilesOf(Preload("script", "a", crossOrigin), std::string(kPage) + "Link: <a>; rel=preload; as=script\r\n"), "a a");
    server->Serve("twice", {PageOf("x"), RedirectTo(AddressOnLocalhost("b"), "Access-Control-Allow-Origin: *\r\n")});
    RequireText(FilesOf(Preload("script", "twice") + Preload("image", "twice", crossOrigin), std::string(kPage) + "Content-Security-Policy: img-src 'self'\r\n"), "b twice twice");
    server->Serve("b.css", {SheetOf("p{}")});
    const auto sheet = [](const std::string& attributes) { return "<link rel=stylesheet href=b.css " + attributes + ">"; };
    RequireText(FilesOf(sheet("") + Preload("style", "b.css") + Preload("script", "b.css")), "b.css");
    RequireText(FilesOf(Preload("style", "b.css", crossOrigin) + sheet(withSignIn)), "b.css");
    RequireText(FilesOf(Preload("style", "b.css") + sheet(crossOrigin) + sheet("")), "b.css b.css");
    RequireText(FilesOf(sheet("") + sheet(crossOrigin) + sheet(crossOrigin)), "b.css b.css");
    RequireText(FilesOf(sheet("") + sheet(withSignIn) + sheet("")), "b.css b.css");
    RequireText(Sorted(RequestsAfter(Preload("script", "a"), Preload("image", "a", crossOrigin))), "");
    RequirePart(HeaderOf(RequestsAfter(Preload("fetch", "a"), Preload("image", "a", crossOrigin)), "a", "Accept"), "image/png");
    RequireText(FilesOf(Preload("fetch", "a.png") + "<img src=a.png>"), "a.png a.png");
    server->Serve("moved", {RedirectTo("/b")});
    RequireText(FilesOf(Preload("script", "moved") + Preload("font", "c")), "b c moved");
}

void TestFailedFiles() {
    struct RepeatedFile {
        std::string name;
        Reply reply;
        std::string first;
        std::string rest;
        bool isAskedAgain{};
    };
    const auto sheet = [](const std::string& name, const std::string& attributes = "") { return "<link rel=stylesheet href=" + name + " " + attributes + ">"; };
    const auto error = PageOf("p{}", "Content-Type: text/css\r\n", "404 Not Found");
    const std::string shortened = "Content-Type: text/css\r\nContent-Length: 100\r\n\r\n@import 'unread';p{}";
    const Reply cut{"HTTP/1.1 200 OK\r\n" + shortened};
    const std::string crossOrigin = "crossorigin";
    const auto script = [](const std::string& name, const std::string& attributes = "") { return Preload("script", name, attributes); };
    const auto redirected = [&script](const std::string& name, const std::string& target, const std::string& attributes, bool isAskedAgain) {
        return RepeatedFile{name, RedirectTo(target), script(name, attributes), script(name, attributes), isAskedAgain};
    };
    const auto signIn = "http://name:word@" + AddressOnLocalhost("b").substr(7);
    const std::string data = "data:text/plain,a";
    const std::vector<RepeatedFile> repeated{
        {"error1", error, script("error1"), Preload("font", "error1"), false},
        {"error2", error, script("error2"), Preload("image", "error2", crossOrigin), true},
        {"error3", error, Preload("style", "error3"), sheet("error3"), false},
        {"error4", error, sheet("error4"), sheet("error4") + Preload("style", "error4"), false},
        {"error5", error, sheet("error5"), sheet("error5", crossOrigin), true},
        {"cut1", cut, script("cut1"), Preload("track", "cut1"), false},
        {"cut2", cut, Preload("style", "cut2"), sheet("cut2"), false},
        {"cut3", cut, sheet("cut3"), sheet("cut3"), true},
        redirected("port", "http://127.0.0.1:1/", "", ProgramWebKitVersion() != WebKitVersion::V610),
        redirected("invalid", "http://[/", "", true),
        redirected("loop", "/loop", "", false),
        redirected("data1", data, "", false),
        redirected("data2", data, crossOrigin, true),
        redirected("name", signIn, crossOrigin, true),
        redirected("other", AddressOnLocalhost("b"), crossOrigin, false),
        redirected("far1", AddressOnLocalhost("unshared"), crossOrigin, false),
        redirected("far2", AddressOnLocalhost("toData"), crossOrigin, false),
        redirected("far3", AddressOnLocalhost("toName"), crossOrigin, false),
    };
    const std::string forAll = "Access-Control-Allow-Origin: *\r\n";
    server->Serve("b", {SheetOf("p{}")});
    server->Serve("unshared", {RedirectTo(AddressOnLocalhost("b"))});
    server->Serve("toData", {RedirectTo(data, forAll)});
    server->Serve("toName", {RedirectTo(signIn, forAll)});
    std::string first, rest, asked;
    std::set<std::string> names;
    for (const auto& file : repeated) {
        server->Serve(file.name, {file.reply});
        first += file.first;
        rest += file.rest;
        if (file.isAskedAgain) names.insert(file.name);
    }
    for (const auto& name : names) asked += (asked.empty() ? "" : " ") + name;
    RequireText(Sorted(RequestsAfter(first, rest)), asked);
    RequireText(FilesOf(script("far1", crossOrigin)), "far1 unshared");
    RequireText(Sorted(RequestsAfter(script("other"), script("other"), "Content-Security-Policy: script-src 'self'\r\n")), "other");

    server->Serve("picture", {{"HTTP/1.1 404 Not Found\r\n" + shortened}});
    RequireText(Sorted(RequestsAfter("<img src=picture>", "<img src=picture>")), "picture");
}

void TestHeaders() {
    ServeOthers();
    const auto page = [](const std::string& body, const std::string& file, const std::string& name, const std::string& headers = {}) {
        server->Serve("files.html", {PageOf(body, std::string(kPage) + headers)});
        server->TakeRequests();
        NetworkScene scene;
        RequirePart(scene.RunURL("files.html"), "\nfinish");
        WaitUntil([] { return NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
        return HeaderOf(server->TakeRequests(), file, name);
    };
    const auto own = server->root.substr(0, server->root.size() - 1);
    struct Row {
        const char* destination;
        const char* kind;
    };
    for (const auto& [destination, kind] : {Row{"script", "script"}, Row{"font", "font"}, Row{"track", "track"}, Row{"fetch", "empty"}}) {
        RequireText(page(Preload(destination, "a"), "a", "Accept"), "*/*");
        RequireText(page(Preload(destination, "a"), "a", "Origin"), "none");
        RequireText(page(Preload(destination, "a", "crossorigin"), "a", "Origin"), own);
        RequireText(page(Preload(destination, "a"), "a", "Sec-Fetch-Dest"), Is616() ? kind : "none");
    }
    if (!Is616()) return;
    RequireText(page(Module("a"), "a", "Origin"), own);
    RequireText(page("<p>x", "a", "Origin", "Link: <a>; rel=modulepreload\r\n"), own);
    RequireText(page(Module("a"), "a", "Sec-Fetch-Mode"), "cors");
}

void TestPolicies() {
    ServeOthers();
    const auto files = Preload("script", "a") + Preload("font", "b") + Preload("track", "c") + Preload("fetch", "d") + Preload("script", "e", "nonce=q") + Module("f", "nonce=q");
    const std::string last = Is616() ? " f" : "";
    const auto withPolicy = [&](const std::string& policy) { return FilesOf(files, std::string(kPage) + "Content-Security-Policy: " + policy + "\r\n"); };
    RequireText(withPolicy("script-src 'none'"), "b c d");
    RequireText(withPolicy("font-src 'none'"), "a c d e" + last);
    RequireText(withPolicy("media-src 'none'"), "a b d e" + last);
    RequireText(withPolicy("default-src 'none'"), "");
    RequireText(withPolicy("default-src 'none'; font-src *; media-src 'self'; connect-src 'self'"), "b c d");
    RequireText(withPolicy("connect-src 'none'; style-src 'none'; img-src 'none'"), "a b c e" + last);
    RequireText(withPolicy("script-src 'nonce-q'"), Is616() ? "b c d e f" : "b c d");
    RequireText(FilesOf("<p>x", std::string(kPage) + "Content-Security-Policy: script-src 'nonce-q'\r\nLink: <a>; rel=preload; as=script; nonce=q, <b>; rel=preload; as=script\r\n"), Is616() ? "a" : "");
    RequireText(FilesOf("<p>x", std::string(kPage) + "Content-Security-Policy: font-src 'none'\r\nLink: <a>; rel=preload; as=script, <b>; rel=preload; as=font\r\n"), "a");
}

void TestInsecureFiles() {
    ServeOthers();
    server->TakeRequests();
    NetworkScene scene;
    std::string body = "<p>x";
    for (const char* destination : {"script", "font", "track", "fetch"}) body += Preload(destination, server->root + "a");
    const Owned text(WKStringCreateWithUTF8CString(body.c_str())), base(WKURLCreateWithUTF8CString("https://secure.test/x/"));
    WKPageLoadHTMLString(scene.page, text.Get(), base.Get());
    scene.RunUntil({"\nfinish"});
    WaitUntil([] { return NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
    RequireText(Sorted(server->TakeRequests()), "");
}

void TestOrderBesideAnOpenSheet() {
    for (const char* name : {"never.css", "a", "b", "c", "d"}) server->Serve(name, {Never()});
    const auto openBeside = [](const std::string& destination) {
        server->Serve("order.html", {PageOf("<!doctype html><meta charset=utf-8><link rel=stylesheet href=never.css>" + Preload(destination, "a") + Preload(destination, "b") + Preload(destination, "c") + Preload(destination, "d"))});
        NetworkScene scene;
        scene.LoadURL("order.html");
        scene.RunUntil({"\nparsed"});
        RunUntilIdle();
        const auto count = std::to_string(NKWebKit::FileQueue::Shared().OpenConnections());
        WKPageStopLoading(scene.page);
        WaitUntil([] { return server->waitingAnswers == 0 && NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
        return count;
    };
    RequireText(openBeside("track"), ProgramWebKitVersion() == WebKitVersion::V610 ? "5" : "2");
    for (const char* destination : {"font", "fetch", "script"}) RequireText(openBeside(destination), "5");
}

void TestDomainsOfRefusedFiles() {
    ServeOthers();
    const auto other = "http://localhost" + server->root.substr(server->root.rfind(':'));
    const auto domainsOf = [&](const std::string& body, const std::string& headers) {
        server->Serve("domains.html", {PageOf(body, std::string(kPage) + "Content-Security-Policy: connect-src 'none'; script-src 'none'\r\n" + headers)});
        NetworkScene scene;
        RequirePart(scene.RunURL("domains.html"), "\nfinish");
        return DomainsOf(scene);
    };
    RequireText(domainsOf(Preload("fetch", other + "a"), ""), "domains localhost");
    RequireText(domainsOf(Preload("script", other + "a"), ""), "domains");
    RequireText(domainsOf("<p>x", "Link: <" + other + "a>; rel=preload; as=fetch\r\n"), "domains localhost");
}

void TestLayoutBesideOpenFonts() {
    for (const char* name : {"one", "two", "picture.png"}) server->Serve(name, {Never()});
    const auto openBeside = [](const std::string& text) {
        server->Serve("fonts.html", {PageOf(Preload("font", "one") + Preload("font", "two") + "<p>" + text + "<img src=picture.png>")});
        NetworkScene scene;
        scene.LoadURL("fonts.html");
        scene.RunUntil({"\nparsed"});
        RunUntilIdle();
        const auto count = std::to_string(NKWebKit::FileQueue::Shared().OpenConnections());
        WKPageStopLoading(scene.page);
        WaitUntil([] { return server->waitingAnswers == 0 && NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
        return count;
    };
    RequireText(openBeside("x"), ProgramWebKitVersion() == WebKitVersion::V610 ? "3" : "2");
    RequireText(openBeside(std::string(300, 'a')), "3");
}

void TestProgressOfPreloads() {
    const auto waitFor = [](std::chrono::milliseconds time) {
        const auto end = std::chrono::steady_clock::now() + time;
        WaitUntil([end] { return std::chrono::steady_clock::now() > end; }, __LINE__);
    };
    const std::string text(40000, 'a');
    server->Serve("picture.png", {Never()});
    for (const std::string destination : {"fetch", "track", "script"}) {
        server->Serve("pieces", {{"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 80000\r\n\r\n" + text, false, text}});
        server->Serve("moved", {Later(RedirectTo("/pieces"))});
        server->TakeRequests();
        server->Serve("progress.html", {PageOf("<p>" + std::string(300, 'a') + Preload(destination, "moved") + "<img src=picture.png>")});
        NetworkScene scene;
        scene.LoadURL("progress.html");
        scene.RunUntil({"\nparsed"});
        WaitForRequests(3);
        waitFor(250ms);
        server->Release();
        WaitForRequests(1);
        if (destination == "script") {
            waitFor(300ms);
            RequireText(WKPageGetEstimatedProgress(scene.page) > 0.5 ? "told" : "held", "held");
        } else {
            WaitUntil([&scene] { return WKPageGetEstimatedProgress(scene.page) > 0.5; }, __LINE__);
        }
        WKPageStopLoading(scene.page);
        server->Release();
        WaitUntil([] { return server->waitingAnswers == 0 && NKWebKit::FileQueue::Shared().OpenConnections() == 0; }, __LINE__);
    }
}

}  // namespace

int main() {
    RunFileTests({&TestKinds, &TestModules, &TestTypes, &TestRepeatedAddresses, &TestFailedFiles, &TestHeaders, &TestPolicies, &TestInsecureFiles, &TestDomainsOfRefusedFiles, &TestLayoutBesideOpenFonts, &TestOrderBesideAnOpenSheet, &TestProgressOfPreloads});
}
