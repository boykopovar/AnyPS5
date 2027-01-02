#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

void TestResponse() {
    server->Serve("text", {PageOf("<title>x</title", "Content-Type: text/plain\r\nContent-Disposition: attachment; filename=\"my.txt\"\r\n")});
    server->Serve("a.png", {PageOf("x", "Content-Type: image/png\r\n")});
    server->Serve("refresh", {PageOf("x", "Content-Type: text/html\r\nRefresh: 1; url=/a.html\r\n")});
    NetworkScene scene;
    scene.ListenToPolicy(false, true);
    RequirePart(scene.RunURL("a.html"), "\nv1 a.html text/html for a.html of a.html shown | ");
    RequireText(scene.response, "200 20 ''");
    RequirePart(scene.RunURL("none.html"), ShownAs("none.html", "0.50"));
    RequireText(scene.response, "404 20 ''");
    Require(TitleOf(scene) == "None");
    scene.RunURL("chunked.html");
    RequireText(scene.response, "200 4294967295 ''");
    RequirePart(scene.RunURL("text"), "\nv1 text text/plain for text of text shown | ");
    RequireText(scene.response, "200 15 attachment 'my.txt'");
    Require(TitleOf(scene).empty());

    scene.onResponse = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
    RequirePart(scene.RunURL("a.html"), "\nfail WebKitErrorDomain 102 'Frame load interrupted' a.html | ");
    RequireText(scene.StopReason("a.png"), "NKWebKit page load: the MIME type \"image/png\" not implemented");
    server->Serve("bare", {PageOf("<title>Bare</title>", "Location\r\nContent-Type: text/html\r\n", "302 Found")});
    NetworkScene next;
    RequirePart(next.RunURL("bare"), ShownAs("bare", "0.50"));
    Require(TitleOf(next) == "Bare");
    RequireText(next.StopReason("refresh"), "NKWebKit page load: a Refresh header not implemented");
}

void TestSuggestedFilename() {
    const bool isLater = Program() >= ProgramSdk::Sdk900;
    NetworkScene scene;
    scene.ListenToPolicy(false, true);
    const auto nameOf = [&scene](const std::string& value) {
        server->Serve("named", {PageOf("x", "Content-Type: text/html\r\nContent-Disposition: inline; filename=" + value + "\r\n")});
        scene.RunURL("named");
        return scene.response;
    };
    RequireText(nameOf("\"\xc3\xa4.html\""), isLater ? "200 1 '\u00e4.html'" : "200 1 '\u00c3\u00a4.html'");
    RequireText(nameOf("\"\xe4.html\""), "200 1 '\u00e4.html'");
    RequireText(nameOf("\""), isLater ? "200 1 '\"'" : "200 1 ''");
    RequireText(nameOf("\"\""), "200 1 ''");
    RequireText(nameOf(""), "200 1 ''");
}

void TestEncoding() {
    server->Serve("latin1.html", {PageOf("<title>\xe4</title>", "Content-Type: text/html; charset=iso-8859-1\r\n")});
    server->Serve("utf8.html", {PageOf("<title>\xc3\xa4</title>", "Content-Type: text/html; charset=utf-8\r\n")});
    NetworkScene scene;
    scene.RunURL("latin1.html");
    RequireText(TitleOf(scene), "\u00e4");
    scene.RunURL("utf8.html");
    RequireText(TitleOf(scene), "\u00e4");
}

void TestContentEncoding() {
    const std::string type = "Content-Type: text/html\r\n";
    const auto serve = [&type](const std::string& headers) { server->Serve("encoded", {PageOf("<title>Read</title>", type + headers)}); };
    for (const auto& [headers, name] : {std::pair{"Content-Encoding: gzip\r\n", "gzip"}, {"content-encoding:Deflate\r\n", "Deflate"}, {"Content-Encoding: identity , , br\r\n", "br"},
             {"Content-Encoding: gzip\r\nContent-Encoding: identity\r\n", "gzip"}, {"Content-Encoding: identities\r\n", "identities"}}) {
        serve(headers);
        NetworkScene scene;
        scene.onResponse = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
        RequirePart(scene.RunURL("encoded"), "\nfail WebKitErrorDomain 102 'Frame load interrupted' encoded | ");
        RequireText(scene.StopReason("encoded"), "NKWebKit page load: a body with the Content-Encoding \"" + std::string(name) + "\" not implemented");
        Require(scene.Take().find("\ncommit") == std::string::npos);
    }
    NetworkScene scene;
    for (const auto* headers : {"Content-Encoding: identity\r\n", "Content-Encoding: None, IDENTITY\r\n", "Content-Encoding:\r\n", "Content-Encoding\r\n", "X-Content-Encoding: gzip\r\n"}) {
        serve(headers);
        RequirePart(scene.RunURL("encoded"), ShownAs("encoded", "0.50"));
        RequireText(TitleOf(scene), "Read");
    }
    server->Serve("encoded", {PageOf("", type + "Content-Encoding: gzip\r\n")});
    RequirePart(scene.RunURL("encoded"), "\nfinish | encoded - encoded - 1.00");
    server->Serve("encoded", {PageOf("moved", "Location: /a.html\r\nContent-Encoding: gzip\r\n", "302 Found")});
    RequirePart(scene.RunURL("encoded"), "\nfinish | a.html - a.html - 1.00");
    for (const std::string status : {"204 No Content", "304 Not Modified"}) {
        std::string events[2];
        for (const bool isEncoded : {false, true}) {
            server->Serve("encoded", {{"HTTP/1.1 " + status + "\r\n" + type + (isEncoded ? "Content-Encoding: gzip\r\n\r\n" : "\r\n")}});
            NetworkScene next;
            events[isEncoded] = next.RunURL("encoded");
        }
        RequireText(events[1], events[0]);
    }
}

void TestLanguage() {
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V613) return;
    const auto languageOf = [](const std::string& headers, const std::string& html = "<p>x") {
        server->Serve("language", {PageOf(html, "Content-Type: text/html\r\n" + headers)});
        NetworkScene scene;
        scene.RunURL("language");
        const auto& document = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument()->content->Document();
        const auto language = _ZNK7WebCore7Element24computeInheritedLanguageEv(NKWebKit::Dom::BodyOf(document));
        return language.string.impl ? NKWebKit::EncodeUtf8(NKWebKit::Dom::UnitsOf(language.string.impl)) : std::string("none");
    };
    RequireText(languageOf(""), "none");
    RequireText(languageOf("Content-Language: de\r\n"), "de");
    RequireText(languageOf("content-LANGUAGE:  de-AT , en\r\nContent-Language: fr\r\n"), "de-AT");
    RequireText(languageOf("Content-Language: , en\r\n"), "none");
    RequireText(languageOf("Content-Language\r\nContent-Language: de\r\n"), "de");
    RequireText(languageOf("Content-Language: de\r\n", "<meta http-equiv=content-language content=pl>"), "pl");
    RequireText(languageOf("Content-Language: de\r\n", "<body lang=it>"), "it");
    RequireText(languageOf("Content-Language: de\r\nContent-Type: text/plain\r\n"), "de");
}

std::string ModifiedOf(const NKWebKit::Dom::Document& document) {
    return NKWebKit::EncodeUtf8(NKWebKit::Dom::UnitsOf(_ZNK7WebCore8Document12lastModifiedEv(&document).impl));
}

std::string TimeText(std::int64_t seconds) {
    GuestTm local{};
    Require(localtime_r_nid_postfix(&seconds, &local));
    char text[64];
    std::snprintf(text, sizeof(text), "%02d/%02d/%04d %02d:%02d:%02d", local.tm_mon + 1, local.tm_mday, 1900 + local.tm_year, local.tm_hour, local.tm_min, local.tm_sec);
    return text;
}

bool IsModifiedNow(const NKWebKit::Dom::Document& document) {
    auto now = static_cast<std::int64_t>(_ZN3WTF8WallTime3nowEv().m_value);
    const auto text = ModifiedOf(document);
    for (const auto end = static_cast<std::int64_t>(_ZN3WTF8WallTime3nowEv().m_value); now <= end; ++now) {
        if (TimeText(now) == text) return true;
    }
    return false;
}

void TestLastModified() {
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V613) return;
    const std::string gmt = "Last-Modified: Sun, 06 Nov 1994 08:49:37 GMT\r\n";
    NetworkScene scene;
    const auto documentOf = [&scene](const std::string& headers, const std::string& type = "text/html") {
        server->Serve("dated", {PageOf("x", "Content-Type: " + type + "\r\n" + headers)});
        scene.RunURL("dated");
        return NKWebKit::Dom::Ref<NKWebKit::Dom::Document>(&NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument()->content->Document());
    };
    const auto document = documentOf(gmt);
    RequireText(ModifiedOf(*document), TimeText(784'111'777));
    Require(IsModifiedNow(*documentOf("")) && IsModifiedNow(*document));
    RequireText(ModifiedOf(*documentOf(gmt, "text/plain")), TimeText(784'111'777));
    RequireText(ModifiedOf(*documentOf(gmt + "last-modified:  Sunday, 06-Nov-94 08:49:38 GMT \r\n")), TimeText(784'111'778));
    RequireText(ModifiedOf(*documentOf("Last-Modified: Sun Nov  6 08:49:37 1994\r\n")), "11/06/1994 08:49:37");
    RequireText(ModifiedOf(*documentOf("Last-Modified: Thu, 01 Jan 1970 00:00:00 GMT\r\n")), TimeText(0));
    RequireText(ModifiedOf(*documentOf("Last-Modified: Sun, 06 Nov 1994 08:49:37 GMT+01:2147483646\r\n")), TimeText(129'633'127'177));
    for (const auto* value : {"", "yesterday", "Sun, 06 Nov 1994 25:49:37 GMT", "2000/12/9223372036854775800"}) Require(IsModifiedNow(*documentOf("Last-Modified: " + std::string(value) + "\r\n")));
    scene.Run("file:///page/a.html");
    Require(IsModifiedNow(NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument()->content->Document()));
}

void TestCookies() {
    const auto name = "k" + std::to_string(Program());
    server->Serve("login", {RedirectTo("/login", "Set-Cookie: " + name + "=1; Path=/; Expires=Sun, 06 Nov 1994 08:49:37 GMT+01:2147483646\r\nSet-Cookie: other=2; Path=/elsewhere\r\n"
        "Set-Cookie: old" + name + "=3; Path=/; Expires=Sun, 06 Nov 1994 08:49:37 GMT-01:2147483646\r\n"), PageOf("<title>In</title>")});
    server->TakeRequests();
    NetworkScene scene;
    const auto events = scene.RunURL("login");
    RequireText(events, AskedFor("login") + "\naction | login login - - 0.10\nredirect | login login - - 0.10\nresponse shown | login login - - 0.10" + ShownAs("login", "0.50"));
    const auto requests = server->TakeRequests();
    Require(requests.size() == 2 && requests[0].find(name + "=1") == std::string::npos);
    Require(requests[1].find(name + "=1") != std::string::npos && requests[1].find("other") == std::string::npos && requests[1].find("=3") == std::string::npos);
    NetworkScene next;
    next.RunURL("a.html");
    Require(server->TakeRequests().front().find(name + "=1") != std::string::npos);
}

void TestHeaders() {
    server->Serve("a.html?q", {PageOf("<title>A</title><p>a")});
    server->TakeRequests();
    NetworkScene scene;
    const Owned agent(WKStringCreateWithUTF8CString("Agent"));
    WKPageSetCustomUserAgent(scene.page, agent.Get());
    scene.RunURL("a.html?q#part");
    const auto valueOf = [](const std::string& request, std::string_view name) {
        const auto at = request.find(name);
        const auto start = at + name.size();
        return at == std::string::npos ? std::string() : request.substr(start, request.find("\r\n", start) - start);
    };
    const std::string version = Program() < 0x06000000 ? "14.0" : Program() < ProgramSdk::Sdk900 ? "15.4" : "17.0";
    RequireText(valueOf(server->TakeRequests().front(), "\r\nUser-Agent: "),
        "Mozilla/5.0 (PlayStation; PlayStation/0.00) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/" + version + " Safari/605.1.15");

    WKPreferencesSetNeedsSiteSpecificQuirks(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), false);
    scene.RunURL("a.html?q#part");
    auto request = server->TakeRequests().front();
    for (const std::string name : {"Cookie: ", "Accept-Language: "}) {
        if (const auto at = request.find(name); at != std::string::npos) request.erase(at, request.find("\r\n", at) + 2 - at);
    }
    const std::string site = Program() >= ProgramSdk::Sdk900 ? "Sec-Fetch-Dest: document\r\nSec-Fetch-Mode: navigate\r\nSec-Fetch-Site: none\r\n" : "";
    RequireText(request, "GET /a.html?q HTTP/1.1\r\nHost: " + server->root.substr(7, server->root.size() - 8) + "\r\n"
        "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\nUpgrade-Insecure-Requests: 1\r\n" + site + "User-Agent: Agent\r\n\r\n");
}

void TestUserAgent() {
    const auto agentOf = [](const std::string& request) {
        const auto at = request.find("\r\nUser-Agent: ") + 14;
        return request.substr(at, request.find("\r\n", at) - at);
    };
    NetworkScene scene;
    WKPreferencesSetNeedsSiteSpecificQuirks(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), false);
    const Owned first(WKStringCreateWithUTF8CString("First")), second(WKStringCreateWithUTF8CString("Second"));
    static const void* later;
    later = second.Get();
    const auto change = [](Scene& at) { WKPageSetCustomUserAgent(at.page, later); };
    server->TakeRequests();

    WKPageSetCustomUserAgent(scene.page, first.Get());
    scene.LoadURL("moved");
    WKPageSetCustomUserAgent(scene.page, second.Get());
    scene.RunUntil({"\nfinish"});
    scene.Take();
    WKPageSetCustomUserAgent(scene.page, first.Get());
    scene.onStart = change;
    scene.RunURL("moved");
    WKPageSetCustomUserAgent(scene.page, first.Get());
    scene.onAction = [change](Scene& at, const void* listener) {
        at.onAction = [change](Scene& asked, const void* next) {
            change(asked);
            WKFramePolicyListenerUse(next);
        };
        WKFramePolicyListenerUse(listener);
    };
    scene.RunURL("moved");
    scene.RunURL("a.html");
    const auto requests = server->TakeRequests();
    Require(requests.size() == 7);
    for (std::size_t index = 0; index < requests.size(); ++index) ExpectText(agentOf(requests[index]), index < 2 || index == 6 ? "Second" : "First", static_cast<int>(index));
}

void TestSecurityPolicies() {
    const std::string type = "Content-Type: text/html\r\n", header = "Content-Security-Policy: ", reportOnly = "Content-Security-Policy-Report-Only: ";
    const std::string script = "NKWebKit page load: a document with the element script not implemented", link = "NKWebKit page load: a document with the element link not implemented";
    const auto loadsIn = [](NetworkScene& scene, std::string_view body, const std::string& headers) {
        server->Serve("policy", {PageOf(body, headers)});
        scene.Take();
        scene.LoadURL("policy");
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        while (scene.events.find("\nfinish") == std::string::npos && std::chrono::steady_clock::now() < end) {
            if (auto reason = Stopped(&RunUntilIdle); reason != "no error") return reason;
            std::this_thread::sleep_for(1ms);
        }
        if (scene.events.find("\nfinish") == std::string::npos) return "no finish: " + scene.events;
        if (auto reason = Stopped(&RunUntilIdle); reason != "no error") return reason;
        return TitleOf(scene);
    };
    const auto bypass = [](const Scene& scene, const std::string& scheme) {
        WKContextRegisterURLSchemeAsBypassingContentSecurityPolicy(scene.context.Get(), Owned(WKStringCreateWithUTF8CString(scheme.c_str())).Get());
    };
    const auto loads = [&](std::string_view body, const std::string& headers, const std::string& bypassingScheme = {}) {
        NetworkScene scene;
        if (!bypassingScheme.empty()) bypass(scene, bypassingScheme);
        return loadsIn(scene, body, headers);
    };
    constexpr std::string_view scripts = "<title>Shown</title><script>1</script><script src=/a.js></script>";
    const std::string number = std::to_string(Program() >> 24), sheet = "<title>Shown</title><link rel=stylesheet href=", stars = type + header + "style-src *\r\n";
    RequireText(loads(scripts, type), script);
    RequireText(loads(scripts, type + header + "script-src 'none'\r\n"), "Shown");
    RequireText(loads(scripts, type + header + "script-src *\r\n"), script);
    RequireText(loads(scripts, type + header + "default-src 'none', script-src *\r\n"), "Shown");
    RequireText(loads(scripts, type + header + "script-src *\r\n" + header + "default-src 'none'\r\n"), "Shown");
    RequireText(loads(scripts, type + header + "default-src 'none'\r\n" + header + "script-src *\r\n"), script);
    RequireText(loads(scripts, type + header + "sandbox\r\n"), "Shown");
    RequireText(loads(scripts, type + reportOnly + "script-src 'none'\r\n"), script);
    RequireText(loads("<title>Shown</title><body onload=go()>", type), "NKWebKit page load: a document with the attribute onload not implemented");
    RequireText(loads("<title>Shown</title><body onload=go()>", type + header + "script-src 'self'\r\n"), "Shown");
    RequireText(loads("<title>Shown</title><body onload=go()>", type + header + "sandbox\r\n"), "Shown");
    RequireText(loads("<title>Shown</title><style>@import 'x'</style><p style='background:url(x)'>", type + header + "style-src 'self'\r\n"), "Shown");
    RequireText(loads(sheet + "own" + number + ":x>", type), link);
    RequireText(loads(sheet + "own" + number + ":x>", stars), "Shown");
    RequireText(loads(sheet + "own" + number + ":x>", stars, "own" + number), link);
    RequireText(loads(sheet + "cap" + number + ":x>", stars, "Cap" + number), Program() < ProgramSdk::Sdk900 ? link : "Shown");

    const std::string ofAnother = sheet + "another" + number + ":x>", late = sheet + "late" + number + ":x>";
    NetworkScene registering;
    {
        NetworkScene running;
        RequireText(loadsIn(running, ofAnother, stars), "Shown");
        bypass(registering, "another" + number);
        RequireText(loadsIn(running, ofAnother, stars), "Shown");
        RequireText(loads(ofAnother, stars), link);
        WKPageTerminate(running.page);
        RequireText(loadsIn(running, ofAnother, stars), link);
    }
    RequireText(loadsIn(registering, late, stars), "Shown");
    bypass(registering, "late" + number);
    RequireText(loadsIn(registering, late, stars), link);
}

}  // namespace

int main() {
    RunNetworkTests({&TestResponse, &TestSuggestedFilename, &TestEncoding, &TestContentEncoding, &TestLanguage, &TestLastModified, &TestCookies, &TestHeaders, &TestUserAgent, &TestSecurityPolicies});
}
