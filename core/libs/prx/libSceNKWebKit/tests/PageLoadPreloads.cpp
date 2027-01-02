#include "prx/libSceNKWebKit/tests/PageLoadPreloadScene.hpp"

namespace {

using namespace PageLoadPreloadScene;

struct FilesOfBody {
    std::string body;
    std::string files;
};

void RequireFiles(const std::vector<FilesOfBody>& parts, const std::string& headers = "") {
    std::string body;
    std::multiset<std::string> names;
    for (const auto& part : parts) {
        body += part.body;
        for (std::size_t start = 0; start < part.files.size();) {
            const auto end = std::min(part.files.find(' ', start), part.files.size());
            names.insert(part.files.substr(start, end - start));
            start = end + 1;
        }
    }
    std::string files;
    for (const auto& name : names) files += (files.empty() ? "" : " ") + name;
    RequireText(FilesOf(body, std::string(kPage) + headers), files);
}

void TestKinds() {
    RequireFiles({
        {Preload("script", "a1") + Preload("font", "a2") + Preload("track", "a3") + Preload("fetch", "a4"), "a1 a2 a3 a4"},
        {Preload("Script", "b1") + Preload("FONT", "b2") + Preload("Track", "b3") + Preload("FETCH", "b4"), Is616() ? "b4" : "b1 b2 b3 b4"},
        {Preload("worker", "c1") + Preload("sharedworker", "c2") + Preload("serviceworker", "c3") + Preload("audioworklet", "c4") + Preload("paintworklet", "c5") + Preload("Worker", "c6"), Is616() ? "c1 c2 c3 c4 c5" : ""},
        {Preload("", "d1") + Preload("document", "d2") + Preload("audio", "d3") + Preload("video", "d4") + Preload("manifest", "d5") + Preload("xslt", "d6") + "<link rel=preload href=d7>", ""},
        {"<link rel='preload stylesheet' as=font href=e1><link rel='preload modulepreload' as=font href=e2><link rel='modulepreload stylesheet' href=e3>", "e1 e3"},
        {"", Is616() ? "f1 f2 f3 f4 f5 f6" : "f1 f2 f3 f4"},
    }, "Link: <f1>; rel=preload; as=script, <f2>; rel=preload; as=font, <f3>; rel=preload; as=track, <f4>; rel=preload; as=fetch, <f5>; rel=modulepreload, <f6>; rel=preload; as=worker, <f7>; rel=prefetch; as=script\r\n");
}

void TestModules() {
    RequireFiles({
        {Module("a1", "as=script") + Module("a2", "as=worker") + Module("a3", "as=font") + Module("a4", "as=image") + Module("a5", "as=other") + Module("a6", "as=document") + Module("a7", "as=fetch") + Module("a8", "as=''") + Module("a9", "as=track") + Module("b1", "as=style") + Module("b2"), Is616() ? "a1 a2 a5 a6 a8 b2" : ""},
        {Module("c1", "type=text/plain") + Module("c2", "media=print") + Module("c3") + Module("c3"), Is616() ? "c3" : ""},
    });
}

void TestTypes() {
    RequireFiles({
        {Preload("script", "a1", "type=text/plain") + Preload("script", "a2", "type=TEXT/JavaScript") + Preload("script", "a3", "type=module") + Preload("script", "a4", "type='text/javascript; charset=utf-8'"), "a2"},
        {Preload("font", "b1", "type=font/WOFF2") + Preload("font", "b2", "type=font/otf") + Preload("font", "b3", "type=application/x-font-ttf") + Preload("font", "b4", "type=font/x") + Preload("font", "b5", "type=text/css") + Preload("font", "b6", "type=font/sfnt"), "b1 b2 b6"},
        {Preload("track", "c1", "type=text/vtt") + Preload("track", "c2", "type=text/plain") + Preload("fetch", "c3", "type=x/y"), "c1 c3"},
        {Preload("script", "d1", "media=print") + Preload("font", "d2", "media=screen") + Preload("script", "d3", "media=','") + Preload("script", "d4", "media='print,screen'") + Preload("script", "d5", "media=' '") + Preload("script", "d6", "media='screen,'"), "d2 d4 d5 d6"},
        {"", "e2"},
    }, "Link: <e1>; rel=preload; as=script; type=text/plain, <e2>; rel=preload; as=script; type=text/javascript, <files.html>; rel=preload; as=fetch, <files.html#x>; rel=preload; as=script\r\n");
}

void TestRepeatedAddresses() {
    for (const char* name : {"a", "b", "c", "d", "e", "to", "other", "last"}) server->Serve(name, {PageOf("x", "Content-Type: text/plain\r\n")});
    for (const char* name : {"f.css", "g.css", "h.css", "i.css", "j.css"}) server->Serve(name, {SheetOf("p{}")});
    server->Serve("k.png", {ImageOf()});
    server->Serve("moved", {RedirectTo("/to")});
    server->Serve("twice", {PageOf("x"), RedirectTo(AddressOnLocalhost("last"), "Access-Control-Allow-Origin: *\r\n")});
    server->Serve("far", {RedirectTo(AddressOnLocalhost("unshared"))});
    server->Serve("unshared", {RedirectTo(AddressOnLocalhost("hidden"))});
    const std::string crossOrigin = "crossorigin", withSignIn = "crossorigin=use-credentials";
    const auto sheet = [](const std::string& name, const std::string& attributes = "") { return "<link rel=stylesheet href=" + name + " " + attributes + ">"; };
    RequireFiles({
        {Preload("script", "a") + Preload("script", "a") + Preload("font", "a#x"), "a"},
        {Preload("script", "b") + Preload("font", "b", crossOrigin) + Preload("track", "b"), "b b"},
        {Preload("script", "c", crossOrigin) + Preload("script", "c") + Preload("script", "c", withSignIn), "c c"},
        {Preload("font", "d") + Preload("script", "d", crossOrigin), "d"},
        {Preload("script", "e", crossOrigin), "e e"},
        {Preload("script", "twice") + Preload("image", "twice", crossOrigin), "last twice twice"},
        {sheet("f.css") + Preload("style", "f.css") + Preload("script", "f.css"), "f.css"},
        {Preload("style", "g.css", crossOrigin) + sheet("g.css", withSignIn), "g.css"},
        {Preload("style", "h.css") + sheet("h.css", crossOrigin) + sheet("h.css"), "h.css h.css"},
        {sheet("i.css") + sheet("i.css", crossOrigin) + sheet("i.css", crossOrigin), "i.css i.css"},
        {sheet("j.css") + sheet("j.css", withSignIn) + sheet("j.css"), "j.css j.css"},
        {Preload("fetch", "k.png") + "<img src=k.png>", "k.png k.png"},
        {Preload("script", "moved") + Preload("font", "other"), "moved other to"},
        {Preload("script", "far", crossOrigin), "far unshared"},
    }, "Content-Security-Policy: img-src 'self'\r\nLink: <e>; rel=preload; as=script\r\n");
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
    const auto plain = PageOf("x", "Content-Type: text/plain\r\n");
    const std::vector<RepeatedFile> repeated{
        {"kept", plain, script("kept"), Preload("image", "kept", crossOrigin), false},
        {"raw", plain, Preload("fetch", "raw"), Preload("image", "raw", crossOrigin), true},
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
    const auto requests = RequestsAfter(first, rest);
    RequireText(Sorted(requests), asked);
    RequirePart(HeaderOf(requests, "raw", "Accept"), "image/png");
    RequireText(Sorted(RequestsAfter(script("other"), script("other"), "Content-Security-Policy: script-src 'self'\r\n")), "other");

    server->Serve("picture", {{"HTTP/1.1 404 Not Found\r\n" + shortened}});
    RequireText(Sorted(RequestsAfter("<img src=picture>", "<img src=picture>")), "picture");
}

void TestReloads() {
    const auto error = PageOf("p{}", "Content-Type: text/css\r\n", "404 Not Found");
    const Reply cut{"HTTP/1.1 200 OK\r\nContent-Type: text/css\r\nContent-Length: 100\r\n\r\np{}"};
    server->Serve("error", {error});
    server->Serve("cut", {cut});
    server->Serve("loop", {RedirectTo("/end")});
    server->Serve("end", {error});
    server->Serve("error.css", {error});
    server->Serve("fine", {SheetOf("p{}")});
    std::string body;
    for (const char* name : {"error", "cut", "loop", "fine"}) body += Preload("script", name);
    body += "<link rel=stylesheet href=error.css>";
    const std::string files = "cut end error error.css fine loop";
    server->Serve("files.html", {PageOf(body)});
    server->Serve("next.html", {PageOf("<p>x")});
    server->TakeRequests();
    NetworkScene scene;
    const auto requestsOf = [&scene](const std::string& page) {
        RequirePart(scene.Wait(), "\nfinish");
        WaitUntil([] { return OpenConnections() == 0; }, __LINE__);
        auto requests = server->TakeRequests();
        Require(std::erase_if(requests, [&page](const std::string& request) { return PathOf(request) == page; }) == 1);
        return requests;
    };
    scene.LoadURL("files.html");
    RequireText(Sorted(requestsOf("files.html")), files);
    for (const auto reload : {&WKPageReload, &WKPageReloadFromOrigin, &WKPageReloadExpiredOnly, &WKPageReloadWithoutContentBlockers}) {
        reload(scene.page);
        const auto requests = requestsOf("files.html");
        RequireText(Sorted(requests), files);
        const bool asksServer = Is616() && reload == &WKPageReloadFromOrigin;
        for (const char* name : {"error", "end", "error.css"}) {
            for (const char* header : {"Pragma", "Cache-Control"}) RequireText(HeaderOf(requests, name, header), asksServer ? "no-cache" : "none");
        }
    }
    scene.LoadURL("next.html");
    RequireText(Sorted(requestsOf("next.html")), "");
    WKPageTerminate(scene.page);
    RunUntilIdle();
    scene.Take();
    WKPageGoBack(scene.page);
    RequireText(Sorted(requestsOf("files.html")), files);
}

void TestHeaders() {
    struct Row {
        const char* destination;
        const char* kind;
    };
    const std::array rows{Row{"script", "script"}, Row{"font", "font"}, Row{"track", "track"}, Row{"fetch", "empty"}};
    std::string body = Module("module");
    for (const auto& row : rows) body += Preload(row.destination, row.destination) + Preload(row.destination, std::string("shared-") + row.destination, "crossorigin");
    server->Serve("files.html", {PageOf(body, std::string(kPage) + "Link: <named>; rel=modulepreload\r\n")});
    server->TakeRequests();
    NetworkScene scene;
    RequirePart(scene.RunURL("files.html"), "\nfinish");
    WaitUntil([] { return OpenConnections() == 0; }, __LINE__);
    const auto requests = server->TakeRequests();
    const auto own = server->root.substr(0, server->root.size() - 1);
    for (const auto& [destination, kind] : rows) {
        RequireText(HeaderOf(requests, destination, "Accept"), "*/*");
        RequireText(HeaderOf(requests, destination, "Origin"), "none");
        RequireText(HeaderOf(requests, std::string("shared-") + destination, "Origin"), own);
        RequireText(HeaderOf(requests, destination, "Sec-Fetch-Dest"), Is616() ? kind : "none");
    }
    if (!Is616()) return;
    for (const char* name : {"module", "named"}) RequireText(HeaderOf(requests, name, "Origin"), own);
    RequireText(HeaderOf(requests, "module", "Sec-Fetch-Mode"), "cors");
}

}  // namespace

int main() {
    RunFileTests({&TestKinds, &TestModules, &TestTypes, &TestRepeatedAddresses, &TestFailedFiles, &TestReloads, &TestHeaders});
}
