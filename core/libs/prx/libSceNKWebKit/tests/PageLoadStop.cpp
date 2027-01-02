#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <algorithm>
#include <thread>

namespace {

using namespace PageLoadServer;

void TestCutOff() {
    server->Serve("cut", {PartOf("<title>Cut</title>x", false)});
    NetworkScene scene;
    RequireText(scene.RunURL("cut"), AskedFor("cut") + "\nresponse shown | cut cut - - 0.10\ncommit | cut - cut - 0.18"
        "\nbroken CurlErrorDomain 18 'Transferred a partial file' cut | cut - cut - 1.00");
    Require(TitleOf(scene) == "Cut" && SourceOf(scene) == "<title>Cut</title>x");
    RequireText(AnswersOf(scene), "source '' data '' ");
    const auto& document = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument()->content->Document();
    Require(NKWebKit::Dom::FirstElementChild(*NKWebKit::Dom::HeadOf(document)) && NKWebKit::Dom::BodyOf(document)->firstChild);
    scene.onAction = [](Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); };
    scene.LoadURL("b.html");
    RunUntilIdle();
    RequireText(scene.Take(), "\naction | b.html - cut b.html 0.10");
    const auto events = scene.RunURL("a.html");
    RequirePart(events, "\naction | a.html - cut a.html 0.10\nparsed | a.html - cut a.html 0.10\nstart ");
    Require(events.ends_with("\nfinish | a.html - a.html - 1.00"));
    RequireText(AnswersOf(scene), "source '<title>A</title><p>a' data '<title>A</title><p>a' ");

    scene.RunURL("cut");
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequireText(scene.Take(), "\nparsed | cut - cut - 1.00");
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequireText(scene.Take(), "");
}

void TestSource() {
    server->Serve("slow", {PartOf("<title>Slow</title>", true)});
    server->Serve("silent", {{"", true}});
    NetworkScene scene;
    scene.LoadURL("slow");
    scene.RunUntil({"\ncommit"});
    RequireText(AnswersOf(scene), "source '<title>Slow</title>' data '<title>Slow</title>' ");
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequireText(AnswersOf(scene), "source '' data '' ");
    scene.Take();

    const std::string shown = "'<title>A</title><p>a' ";
    scene.RunURL("a.html");
    scene.onAction = [](Scene&, const void*) {};
    scene.LoadURL("silent");
    RunUntilIdle();
    RequireText(AnswersOf(scene), "source " + shown + "data " + shown);
    WKFramePolicyListenerUse(scene.listeners.back());
    scene.RunUntil({"\nstart"});
    RequireText(AnswersOf(scene), "source '' data " + shown);
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequireText(AnswersOf(scene), "source " + shown + "data " + shown);

    scene.onResponse = [](Scene&, const void*) {};
    scene.Load("file:///page/in/b.html", "file:///page/");
    RunUntilIdle();
    RequireText(AnswersOf(scene), "source '' data " + shown);
}

void TestStop() {
    server->Serve("slow", {PartOf("<title>Slow</title>", true)});
    server->Serve("silent", {{"", true}});
    const std::string stopped = "\nparsed | slow - slow - 0.18\nbroken WebKitErrorDomain 302 'Load request cancelled' slow | slow - slow - 1.00";
    {
        NetworkScene scene;
        scene.LoadURL("slow");
        scene.RunUntil({"\ncommit"});
        RequireText(scene.Take(), AskedFor("slow") + "\nresponse shown | slow slow - - 0.10\ncommit | slow - slow - 0.18");
        Require(TitleOf(scene) == "Slow");
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), stopped);
        Require(SourceOf(scene) == "<title>Slow</title>");
    }
    {
        NetworkScene scene;
        scene.LoadURL("slow");
        scene.RunUntil({"\ncommit"});
        scene.Take();
        scene.LoadURL("a.html");
        scene.RunUntil({"\nfinish"});
        const auto events = scene.Take();
        RequirePart(events, stopped.substr(0, stopped.find('|')));
        RequirePart(events, "\nbroken WebKitErrorDomain 302 'Load request cancelled' slow | ");
        Require(TitleOf(scene) == "A");
    }
    {
        NetworkScene scene;
        scene.LoadURL("silent");
        scene.RunUntil({"\nstart"});
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), AskedFor("silent") + "\nfail WebKitErrorDomain 302 'Load request cancelled' silent | - - - - 0.10");
    }
    {
        NetworkScene scene;
        scene.LoadURL("slow");
        scene.RunUntil({"\ncommit"});
        scene.Take();
        WKPageClose(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), "");
    }
}

void TestStateChanges() {
    server->Serve("cut", {PartOf("<title>Cut</title>x", false)});
    server->Serve("slow", {PartOf("<title>Slow</title>", true)});
    server->Serve("file", {RedirectTo("file:///page/a.html")});
    const auto namesOf = [](const std::string& events) {
        std::string names;
        for (std::size_t at = 0; at < events.size();) {
            const auto end = std::min(events.find('\n', at + 1), events.size());
            names += events.substr(at + 1, std::min(events.find(' ', at), end) - at - 1) + " ";
            at = end;
        }
        return names;
    };
    const auto refused = UnusedAddress();
    for (const auto& [address, expected] : {std::pair{refused, "loading action start network loading fail loading start commit network parsed loading finish "},
             std::pair{std::string("cut"), "loading action start network response commit loading broken network "},
             std::pair{std::string("file"), "loading action start network network loading fail "}}) {
        if (address == "file" && Program() >= ProgramSdk::Sdk900) continue;
        if (address == refused && Program() != ProgramSdk::Sdk800) continue;
        NetworkScene scene;
        scene.ListenToState();
        const auto events = scene.RunURL(address);
        RequireText(namesOf(events), expected);
        if (address != refused) continue;
        RequirePart(events, FailedWith("CurlErrorDomain 7 'Couldn't connect to server'", refused).substr(0, 60));
        RequirePart(SourceOf(scene), "ERROR: 0x00000007<BR>");
    }
    NetworkScene scene;
    scene.ListenToState();
    scene.LoadURL("slow");
    scene.RunUntil({"\ncommit"});
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequireText(namesOf(scene.Take()), "loading action start network response commit parsed network loading broken ");
}

void WaitForRequest() {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (server->TakeRequests().empty()) {
        Require(std::chrono::steady_clock::now() < end);
        std::this_thread::sleep_for(1ms);
    }
}

void TestLateData() {
    server->Serve("late", {{PartOf("<title>Late</title>", true).text, true, "<p>more"}});
    server->Serve("later", {{"", true, PageOf("<title>Later</title>", "Content-Type: text/html\r\nSet-Cookie: later=1\r\n").text}});
    {
        NetworkScene scene;
        scene.ListenToHistory();
        scene.LoadURL("late");
        scene.RunUntil({"\ncommit"});
        server->SendRest();
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        const auto events = scene.Take();
        Require(events.ends_with("\nbroken WebKitErrorDomain 302 'Load request cancelled' late | late - late - 1.00"));
        Require(events.find("\ntitle Late of late") != std::string::npos && events.find("\ntitle Late of late") == events.rfind("\ntitle "));
        RequireText(SourceOf(scene), "<title>Late</title>");
        RequireText(StateOf(scene), "\nstate | late - late - 1.00");
    }
    {
        NetworkScene scene;
        server->TakeRequests();
        scene.LoadURL("later");
        scene.RunUntil({"\nstart"});
        WaitForRequest();
        WKPageStopLoading(scene.page);
        server->SendRest();
        RunUntilIdle();
        Require(scene.Take().ends_with("\nfail WebKitErrorDomain 302 'Load request cancelled' later | - - - - 0.10"));
        server->TakeRequests();
        scene.RunURL("a.html");
        Require(server->TakeRequests().front().find("later=1") == std::string::npos);
    }
}

void TestLateRefusal() {
    server->Serve("closed", {{"", true, PageOf("", "WWW-Authenticate: Basic realm=\"x\"\r\n", "401 Unauthorized").text}});
    NetworkScene scene;
    server->TakeRequests();
    scene.LoadURL(AddressWithName("closed"));
    scene.RunUntil({"\nstart"});
    WaitForRequest();
    WKPageStopLoading(scene.page);
    server->SendRest();
    RequireText(Stopped(&RunUntilIdle), "no error");
    Require(scene.Take().find("Load request cancelled") != std::string::npos);
}

void TestLateTitle() {
    server->Serve("half", {{PartOf("<title>Ha", false).text, false, "lf</title>x"}});
    NetworkScene scene;
    scene.LoadURL("half");
    scene.RunUntil({"\ncommit"});
    for (int tries = 0; tries < 100 && scene.events.find("\nbroken") == std::string::npos; ++tries) {
        server->SendRest();
        RunUntilIdle();
    }
    scene.RunUntil({"\nbroken"});
    RequireText(TitleOf(scene), "Half");
}

void TestTitleInParts() {
    const auto wide = [](std::string_view text) {
        std::string bytes;
        for (const char character : text) bytes.append({character, '\0'});
        return bytes;
    };
    struct Case {
        std::string first;
        std::string rest;
        const char* atCommit;
        const char* encoding = "utf-8";
    };
    const std::vector<Case> cases{
        {"<!-- </title --><title>Ha", "lf</title><p>x", "Ha"},
        {"<style></title></style><title>Ha", "lf</title><p>x", "Ha"},
        {"<title>Half</title", "><p>x", "Half"},
        {"<title>Half</title>", "<p>x", "Half"},
        {"<title>Half</title><title>Ot", "her</title><p>x", "Half"},
        {wide("<title>Half</title>"), wide("<p>x"), "Half", "utf-16le"},
        {wide("<title>Ha"), wide("lf</title><p>x"), "Ha", "utf-16le"},
    };
    std::deque<NetworkScene> scenes;
    for (const auto& test : cases) {
        const auto path = "part" + std::to_string(scenes.size());
        const auto text = PageOf(test.first + test.rest, "Content-Type: text/html; charset=" + std::string(test.encoding) + "\r\n").text;
        server->Serve(path, {{text.substr(0, text.size() - test.rest.size()), false, test.rest}});
        auto& scene = scenes.emplace_back();
        scene.ListenToHistory();
        scene.LoadURL(path);
    }
    for (std::size_t index = 0; index < cases.size(); ++index) {
        scenes[index].RunUntil({"\ncommit"});
        RequireText(TitleOf(scenes[index]), cases[index].atCommit);
    }
    const auto isLoading = [](const NetworkScene& scene) { return scene.events.find("\nfinish") == std::string::npos; };
    for (int tries = 0; tries < 100 && std::ranges::any_of(scenes, isLoading); ++tries) {
        server->SendRest();
        RunUntilIdle();
    }
    for (std::size_t index = 0; index < cases.size(); ++index) {
        auto& scene = scenes[index];
        scene.RunUntil({"\nfinish"});
        const auto events = scene.Take();
        const auto first = events.find("\ntitle " + std::string(cases[index].atCommit) + " of part");
        Require(first != std::string::npos && first == events.find("\ntitle "));
        const auto last = events.rfind("\ntitle ");
        Require(last == events.rfind("\ntitle Half of part") && (last == first) == (cases[index].atCommit == std::string_view("Half")));
        Require(events.find("\ntitle ", first + 1) == (last == first ? std::string::npos : last));
        RequireText(TitleOf(scene), "Half");
    }
}

void SetEncoding(const NetworkScene& scene, const char* defaultEncoding, bool usesDetector) {
    const void* const preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
    WKPreferencesSetDefaultTextEncodingName(preferences, Owned(WKStringCreateWithUTF8CString(defaultEncoding)).Get());
    WKPreferencesSetEncodingDetectorEnabled(preferences, usesDetector);
}

void TestNeedsInParts() {
    struct Case {
        std::string first;
        std::string rest;
        std::string stop;
        const char* headers = "Content-Type: text/html; charset=utf-8\r\n";
        const char* defaultEncoding = "windows-1252";
        bool usesDetector = false;
    };
    constexpr const char* kNoEncoding = "Content-Type: text/html\r\n";
    const std::vector<Case> cases{
        {"<style>a{fill:url(", "#b)}</style>x", ""},
        {"<svg><style>a{fill:url(&#3", "5;b)}</style></svg>x", ""},
        {"<!-- <img src=x>", "-->x", ""},
        {"<p title='<img src=x>", "'>x", ""},
        {"<p>x", "<meta charset=utf-8>", "", kNoEncoding, "shift_jis"},
        {"<p>x", "<meta charset=utf-8>", "", kNoEncoding, "windows-1252", true},
        {"<p>x", "<p>y", "the encoding \"shift_jis\"", kNoEncoding, "shift_jis"},
        {"<p>x", "<p>y", "the encoding detector", kNoEncoding, "windows-1252", true},
        {"<object da", "ta=x>", "a document with the element object"},
        {"<embed alt='>' src", "=x>", "a document with the element embed"},
        {"<audio>", "<source src=x>", "a document with the element audio"},
        {"<video>", "<source src=x>", "a document with the element video"},
        {"<audio>", "<track kind=metadata default src=x>", "a document with the element track"},
        {"<video>", "<track kind=metadata default src=x>", "a document with the element track"},
        {"<object>", "<param name=a value=x>", "a document with the element object"},
        {"<object>", "<p>x</p></object>", ""},
        {"<meta http-equiv=refresh conte", "nt=0>", "a document with the http-equiv refresh"},
        {"<p>x", "", "the encoding \"shift_jis\"", kNoEncoding, "shift_jis"},
    };
    std::deque<NetworkScene> scenes;
    std::vector<std::string> expected, stops;
    for (const auto& test : cases) {
        const auto path = "need" + std::to_string(scenes.size());
        const auto text = PageOf(test.first + test.rest, test.headers).text;
        server->Serve(path, {{text.substr(0, text.size() - test.rest.size()), false, test.rest}});
        auto& scene = scenes.emplace_back();
        SetEncoding(scene, test.defaultEncoding, test.usesDetector);
        scene.LoadURL(path);
        if (!test.rest.empty()) scene.RunUntil({"\ncommit"});
        if (!test.stop.empty()) expected.push_back("NKWebKit page load: " + test.stop + " not implemented");
    }
    const auto takeStops = [&stops] {
        for (auto reason = Stopped(&RunUntilIdle); reason != "no error"; reason = Stopped(&RunUntilIdle)) stops.push_back(reason);
    };
    const auto isFinished = [](const NetworkScene& scene) { return scene.events.find("\nfinish") != std::string::npos; };
    for (int tries = 0; tries < 100 && stops.size() + std::ranges::count_if(scenes, isFinished) < cases.size(); ++tries) {
        server->SendRest();
        takeStops();
    }
    std::ranges::sort(expected);
    std::ranges::sort(stops);
    Require(stops == expected);
    for (std::size_t index = 0; index < cases.size(); ++index) Require(isFinished(scenes[index]) == cases[index].stop.empty() && scenes[index].events.find("\ncommit") != std::string::npos);

    server->Serve("object", {PartOf("<object data=x></object>", true)});
    server->Serve("named", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=shift_jis\r\nContent-Length: 100\r\n\r\n<p>x", true}});
    server->Serve("importcut", {PartOf("<style>@import 'x';", false)});
    server->Serve("importopen", {PartOf("<style>@import 'x';", true)});
    NetworkScene scene;
    scene.LoadURL("importcut");
    scene.RunUntil({"\nbroken"});
    scene.Take();
    scene.LoadURL("importopen");
    scene.RunUntil({"\ncommit"});
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nbroken"});
    for (const auto& [path, reason] : {std::pair{"object", "a document with the element object"}, {"named", "the encoding \"shift_jis\""}}) {
        NetworkScene next;
        next.LoadURL(path);
        RequireText(NetworkScene::NextStop(), "NKWebKit page load: " + std::string(reason) + " not implemented");
        Require(next.Take().find("\ncommit") == std::string::npos);
    }
}

void TestHeldText() {
    const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 100\r\n\r\n", text = "<title>Held</title><p>x";
    server->Serve("held", {{head + text, true}});
    server->Serve("heldcut", {{head + text}});
    const auto requireNoText = [&text](NetworkScene& scene) {
        RequireText(TitleOf(scene), "");
        RequireText(SourceOf(scene), text);
        RequireText(AnswersOf(scene), "source '' data '' ");
        const auto* shown = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument();
        Require(!shown->title && !NKWebKit::Dom::DocumentElementOf(shown->content->Document()));
        RequireText(StateOf(scene).substr(0, 8), "\nstate |");
    };
    {
        NetworkScene scene;
        RequireText(scene.RunURL("heldcut"), AskedFor("heldcut") + "\nresponse shown | heldcut heldcut - - 0.10\ncommit | heldcut - heldcut - 0.19"
            "\nbroken CurlErrorDomain 18 'Transferred a partial file' heldcut | heldcut - heldcut - 1.00");
        requireNoText(scene);
    }
    {
        NetworkScene scene;
        SetEncoding(scene, "shift_jis", false);
        RequirePart(scene.RunURL("heldcut"), "\nbroken CurlErrorDomain 18 ");
        RequireText(TitleOf(scene) + AnswersOf(scene), "source '' data '' ");
    }
    NetworkScene scene;
    scene.ListenToHistory();
    scene.LoadURL("held");
    scene.RunUntil({"\ncommit"});
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    const auto events = scene.Take();
    Require(events.ends_with("\nbroken WebKitErrorDomain 302 'Load request cancelled' held | held - held - 1.00") && events.find("\ntitle") == std::string::npos);
    requireNoText(scene);
}

void APS5_VABI TakeContents(const void* answer, const void*, void* context) {
    *static_cast<std::string*>(context) = TextOf(Owned(WKRetain(answer)));
}

void TestPlainTextWithoutItsEncoding() {
    const std::string head = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\nContent-Type: text/plain\r\n\r\n", text = "plain ~ text", rest = " and more";
    server->Serve("plain", {{head + text, true, rest}});
    for (const auto& [encoding, usesDetector] : {std::pair("windows-1252", false), std::pair("shift_jis", false), std::pair("windows-1252", true)}) {
        NetworkScene scene;
        SetEncoding(scene, encoding, usesDetector);
        scene.LoadURL("plain");
        scene.RunUntil({"\ncommit"});
        const auto contentsOf = [](const NetworkScene& shown) {
            std::string contents;
            WKPageGetContentsAsString(shown.page, &contents, &TakeContents);
            RunUntilIdle();
            return contents;
        };
        const auto requireText = [&](const std::string& expected) {
            const auto end = std::chrono::steady_clock::now() + kLongestWait;
            while (contentsOf(scene) != expected && std::chrono::steady_clock::now() < end) std::this_thread::yield();
            RequireText(contentsOf(scene), expected);
            RequireText(AnswersOf(scene).substr(0, expected.size() + 10), "source '" + expected + "' ");
        };
        requireText(text);
        server->SendRest();
        requireText(text + rest);
        WKPageStopLoading(scene.page);
        RunUntilIdle();
    }
}

NKWebKit::Dom::Document& DocumentOf(const NetworkScene& scene) { return NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument()->content->Document(); }

const NKWebKit::Dom::Element* ElementOf(const NetworkScene& scene, const char16_t* id) {
    const auto name = NKWebKit::WtfAbi::MakeString(id);
    const auto atom = NKWebKit::WtfAbi::LookUpAtom(NKWebKit::WtfAbi::ViewOf(name.impl));
    return atom.impl ? NKWebKit::Dom::ElementById(DocumentOf(scene).scope, *atom.impl) : nullptr;
}

void ServeInParts(const char* path, const std::string& first, const std::string& rest) {
    const auto text = PageOf(first + rest, "Content-Type: text/html; charset=utf-8\r\n").text;
    server->Serve(path, {{text.substr(0, text.size() - rest.size()), false, rest}});
}

void ArriveAsOneTree(NetworkScene& scene) {
    scene.RunUntil({"\ncommit"});
    const auto* document = &DocumentOf(scene);
    const auto* first = ElementOf(scene, u"first");
    Require(first && !ElementOf(scene, u"second") && document->bParsing && document->readyState == NKWebKit::WebCoreAbi::ReadyStateLoading);
    RequireText(NKWebKit::EncodeUtf8(NKWebKit::Dom::UnitsOf(NKWebKit::Dom::TextContent(*first, false).impl)), "one");
    Require(scene.events.find("\nparsed") == std::string::npos);
    server->SendRest();
    scene.RunUntil({"\nfinish"});
    Require(document == &DocumentOf(scene) && first == ElementOf(scene, u"first") && ElementOf(scene, u"second"));
    Require(!document->bParsing && document->readyState == NKWebKit::WebCoreAbi::ReadyStateComplete);
    RequireText(NKWebKit::EncodeUtf8(NKWebKit::Dom::UnitsOf(NKWebKit::Dom::TextContent(*first, false).impl)), "one more");
}

void TestTreeWhileArriving() {
    const auto load = [](NetworkScene& scene) { scene.LoadURL("tree"); };
    const auto reload = [](NetworkScene& scene) {
        scene.RunURL("tree");
        WKPageReload(scene.page);
    };
    const auto goBack = [](NetworkScene& scene) {
        scene.RunURL("tree");
        scene.RunURL("b.html");
        WKPageTerminate(scene.page);
        scene.Reload();
        WKPageGoBack(scene.page);
    };
    using Start = void (*)(NetworkScene& scene);
    for (const Start start : {Start(load), Start(reload), Start(goBack)}) {
        const std::string first = "<title>T</title><p id=first>one", rest = " more<p id=second>two";
        const auto text = PageOf(first + rest, "Content-Type: text/html; charset=utf-8\r\n").text;
        const Reply inParts{text.substr(0, text.size() - rest.size()), false, rest};
        server->Serve("tree", start == Start(load) ? std::deque<Reply>{inParts} : std::deque<Reply>{Reply{text}, inParts});
        NetworkScene scene;
        start(scene);
        ArriveAsOneTree(scene);
    }
}

void TestParsingAfterABreak() {
    const std::string text = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: 100\r\n\r\n<p>x";
    server->Serve("cut", {{text}});
    server->Serve("open", {{text, true}});
    NetworkScene scene;
    RequirePart(scene.RunURL("cut"), "\nbroken CurlErrorDomain 18 ");
    const NKWebKit::Dom::Ref<NKWebKit::Dom::Document> cut(&DocumentOf(scene));
    Require(cut->bParsing && cut->readyState == NKWebKit::WebCoreAbi::ReadyStateLoading);
    scene.LoadURL("open");
    scene.RunUntil({"\ncommit"});
    Require(!cut->bParsing && DocumentOf(scene).bParsing);
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nbroken"});
    Require(!DocumentOf(scene).bParsing && DocumentOf(scene).readyState == NKWebKit::WebCoreAbi::ReadyStateLoading);
}

std::string ContentsOf(const NetworkScene& scene) {
    std::string contents = "none";
    WKPageGetContentsAsString(scene.page, &contents, [](const void* string, const void*, void* context) APS5_VABI { *static_cast<std::string*>(context) = TextOf(Owned(WKRetain(string))); });
    RunUntilIdle();
    return contents;
}

void TestEmptyAnswers() {
    struct Case {
        const char* headers;
        const char* defaultEncoding = "windows-1252";
        bool usesDetector = false;
        bool isText = false;
    };
    for (const auto& test : {Case{"Content-Type: text/html; charset=shift_jis\r\n"}, Case{"Content-Type: text/plain; charset=shift_jis\r\n", "windows-1252", false, true}, Case{"Content-Type: text/html\r\n", "shift_jis"}, Case{"Content-Type: text/html\r\n", "windows-1252", true}}) {
        server->Serve("empty", {PageOf("", test.headers)});
        NetworkScene scene;
        scene.RunURL("a.html");
        SetEncoding(scene, test.defaultEncoding, test.usesDetector);
        const auto events = scene.RunURL("empty");
        RequirePart(events, "\ncommit");
        RequirePart(events, "\nfinish");
        RequireText(TitleOf(scene), "");
        RequireText(AnswersOf(scene), "source '' data '' ");
        if (test.isText) RequireText(ContentsOf(scene), "");
    }
}

void TestTextWithoutACharacter() {
    server->Serve("character", {{"HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: 100\r\n\r\n\xe2", true}});
    NetworkScene scene;
    scene.LoadURL("character");
    scene.RunUntil({"\ncommit"});
    Require(!NKWebKit::Dom::DocumentElementOf(DocumentOf(scene)));
    RequireText(ContentsOf(scene), "");
}

void TestNeedInHeldText() {
    const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 100\r\n\r\n";
    for (const auto& [text, need] : {std::pair{"<title>T</title><embed src=x>", "element embed"}, {"<img src=x><object data=x></object>", "element object"}, {"<?xml <iframe></iframe><iframe>", "element iframe"}}) {
        server->Serve("held", {{head + text, true}});
        NetworkScene scene;
        scene.RunURL("a.html");
        SetEncoding(scene, "windows-1252", true);
        const auto* const shown = &DocumentOf(scene);
        scene.Take();
        scene.LoadURL("held");
        RequireText(NetworkScene::NextStop(), "NKWebKit page load: a document with the " + std::string(need) + " not implemented");
        Require(scene.Take().find("\ncommit") == std::string::npos && &DocumentOf(scene) == shown);
        RequireText(TitleOf(scene), "A");
    }
}

void TestStopAfterANeed() {
    const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: 200000\r\n\r\n";
    const auto requireNoOpenAnswer = [] {
        for (int tries = 0; tries < 1000 && server->waitingAnswers; ++tries) {
            RunUntilIdle();
            std::this_thread::sleep_for(1ms);
        }
        Require(!server->waitingAnswers);
    };
    requireNoOpenAnswer();
    server->Serve("need", {{head + "<title>T</title><p>x", true, "<embed src=x>" + std::string(100000, 'x')}});
    NetworkScene scene;
    scene.LoadURL("need");
    scene.RunUntil({"\ncommit"});
    RunUntilIdle();
    scene.Take();
    server->SendRest();
    RequireText(NetworkScene::NextStop(), "NKWebKit page load: a document with the element embed not implemented");
    for (int tries = 0; tries < 1000 && !server->waitingAnswers; ++tries) std::this_thread::sleep_for(1ms);
    Require(server->waitingAnswers == 1 && scene.Take().find("\nbroken") == std::string::npos);
    for (int tries = 0; tries < 20; ++tries) {
        RequireText(Stopped(&RunUntilIdle), "no error");
        std::this_thread::sleep_for(5ms);
    }
    WKPageStopLoading(scene.page);
    scene.RunUntil({"\nbroken"});
    RequirePart(scene.Take(), "\nbroken WebKitErrorDomain 302 'Load request cancelled' need");
    requireNoOpenAnswer();
    RequireText(TitleOf(scene), "T");
}

void TestTitleThatIsRemoved() {
    ServeInParts("removed", "<div><title>a</title>", "<frameset></frameset>");
    NetworkScene scene;
    scene.ListenToHistory();
    scene.LoadURL("removed");
    scene.RunUntil({"\ntitle a of removed"});
    RunUntilIdle();
    RequireText(TitleOf(scene), "a");
    server->SendRest();
    scene.RunUntil({"\nfinish"});
    RunUntilIdle();
    RequirePart(scene.Take(), "\ntitle  of removed");
    RequireText(TitleOf(scene), "");
}

void TestSettingsWhileArriving() {
    for (const bool isEnabledAtTheStart : {false, true}) {
        ServeInParts("settings", "<p>x", "<noscript><p id=inside></noscript><script>x()</script>");
        NetworkScene scene;
        const void* const preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
        WKPreferencesSetJavaScriptEnabled(preferences, isEnabledAtTheStart);
        scene.LoadURL("settings");
        scene.RunUntil({"\ncommit"});
        WKPreferencesSetJavaScriptEnabled(preferences, !isEnabledAtTheStart);
        RunUntilIdle();
        server->SendRest();
        if (isEnabledAtTheStart) {
            RequireText(NetworkScene::NextStop(), "NKWebKit page load: a document with the element script not implemented");
            Require(!ElementOf(scene, u"inside"));
        } else {
            scene.RunUntil({"\nfinish"});
            Require(ElementOf(scene, u"inside"));
        }
    }
}

}  // namespace

int main() {
    RunNetworkTests({&TestCutOff, &TestSource, &TestStop, &TestStateChanges, &TestLateData, &TestLateRefusal, &TestLateTitle, &TestTitleInParts, &TestNeedsInParts, &TestHeldText, &TestPlainTextWithoutItsEncoding, &TestTreeWhileArriving, &TestParsingAfterABreak, &TestTextWithoutACharacter, &TestNeedInHeldText, &TestStopAfterANeed, &TestTitleThatIsRemoved, &TestSettingsWhileArriving, &TestEmptyAnswers});
}
