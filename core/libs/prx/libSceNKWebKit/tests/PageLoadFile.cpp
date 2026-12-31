#include "prx/libSceNKWebKit/tests/PageLoadScene.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

using namespace PageLoadScene;

void Ignore(Scene&, const void* listener) { WKFramePolicyListenerIgnore(listener); }
void Wait(Scene&, const void*) {}

const std::string kAsked = "\naction | a.html - - a.html 0.10\nstart | a.html a.html - - 0.10\nresponse shown | a.html a.html - - 0.10";
const std::string kShown = "\ncommit | a.html - a.html - 0.30\nparsed | a.html - a.html - 0.30\nfinish | a.html - a.html - 1.00";
const std::string kRefused = "\nstate | a.html - - a.html 0.10";

void TestFile() {
    Scene scene;
    scene.Load("file:///page/a.html");
    RequireText(StateOf(scene), "\nstate | a.html - - a.html 0.10");
    RunUntilIdle();
    RequireText(scene.Take(), kAsked + kShown);
    Require(TitleOf(scene) == "A" && ItemsOf(scene) == "0 a.html from a.html");

    const Owned address(WKURLCreateWithUTF8CString("file:///page/in/b.html"));
    WKPageLoadFileWithUserData(scene.page, address.Get(), nullptr, address.Get());
    RunUntilIdle();
    Require(scene.Take().ends_with("\nfinish | in/b.html - in/b.html - 1.00"));
    Require(TitleOf(scene) == "B" && ItemsOf(scene) == "1 in/b.html from in/b.html");
    WKPageGoBack(scene.page);
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: an item whose page the back-forward cache may hold not implemented");
}

void TestNames() {
    Scene scene;
    for (const auto& [address, title] : {std::pair{"file:///page/a%20b.html", "Space"}, std::pair{"file:///page/%C3%A4.html", "Umlaut"}}) {
        Require(scene.Run(address).ends_with(" 1.00"));
        Require(TitleOf(scene) == title);
    }
    Require(scene.Run("file:///page/none/../a.html").find("\ncommit | a.html") != std::string::npos);
}

void TestFilesThatCannotBeRead() {
    Scene scene;
    RequireText(scene.Run("file:///page/none.html"), "\naction | none.html - - none.html 0.10\nstart | none.html none.html - - 0.10\nresponse shown | none.html none.html - - 0.10"
        "\nfail CurlErrorDomain 37 'Couldn't read a file:// file' none.html | - - - - 0.10\nstart | none.html none.html - - 0.10"
        "\ncommit | none.html - none.html - 0.10\nparsed | none.html - none.html - 0.10\nfinish | none.html - none.html - 1.00");
    RequireText(SourceOf(scene), "<HTML><HEAD><TITLE>Network Error</TITLE></HEAD><STYLE TYPE=\"text/css\">body { color: #888888; }</STYLE>"
        "<BODY><P>ERROR: 0x00000025<BR>SSLError: 0x00000000<BR>Couldn't read a file:// file<BR></P></BODY></HTML>");
    Require(TitleOf(scene) == "Network Error" && ItemsOf(scene) == "0 none.html from none.html");
    Require(scene.Run("file:///page/a%00.html").find("\nfail CurlErrorDomain 3 'URL using bad/illegal format or missing URL' a%00.html") != std::string::npos);
    Require(ItemsOf(scene) == "1 a%00.html from a%00.html");
    RequireText(scene.Run("file:///page/empty.html"), "\naction | empty.html - a%00.html empty.html 0.10\nstart | empty.html empty.html a%00.html - 0.10\nresponse shown | empty.html empty.html a%00.html - 0.10"
        "\ncommit | empty.html - empty.html - 0.10\nparsed | empty.html - empty.html - 0.10\nfinish | empty.html - empty.html - 1.00");
}

void TestLinks(const Folder& folder) {
    const auto other = folder.root.string() + "-other", linked = folder.root.string() + "-linked", separated = folder.root.string() + "/";
    std::filesystem::create_directories(other);
    std::ofstream(std::filesystem::path(other) / "a.html") << "<title>Other</title>";
    std::ofstream(std::filesystem::path(other) / "module.html.guest.prx") << "<title>Module</title>";
    std::ofstream(folder.root / "in" / "module.html.guest.prx") << "<title>Module</title>";
    const std::vector<std::filesystem::path> links{folder.root / "out", folder.root / "within", linked};
    Link(links[0], other);
    Link(links[1], folder.root / "in");
    Link(links[2], other);
    AddPathAlias_nid_no_patch("/linked", linked.c_str());
    AddPathAlias_nid_no_patch("/separated", separated.c_str());
    const auto titleOf = [](const std::string& address) {
        Scene scene;
        const auto events = scene.Run(address.c_str(), nullptr);
        return TitleOf(scene) + (events.find("\nfail CurlErrorDomain 37 ") == std::string::npos ? "" : " 37");
    };
    RequireText(titleOf("file:///page/out/a.html"), "Network Error 37");
    RequireText(titleOf("file:///separated/out/a.html"), "Network Error 37");
    for (const std::string name : {"module.html", "MODULE.HTML", "module.html.guest.prx"}) RequireText(titleOf("file:///page/out/" + name), "Network Error 37");
    RequireText(titleOf("file:///page/in/module.html"), "Module");
    RequireText(titleOf("file:///linked/module.html"), "Module");
    for (const std::string start : {"file:////", "file://///", "file:///%2F", "file:///%5C", "file:///%5C%5C/"}) {
        RequireText(titleOf(start + "page/a.html"), "A");
        RequireText(titleOf(start + "page/out/a.html"), "Network Error 37");
    }
    auto share = std::filesystem::path(other).generic_string();
    std::ranges::replace(share, ':', '$');
    RequireText(titleOf("file:////localhost/" + share + "/a.html"), "Network Error 37");
    RequireText(titleOf("file:///dev/none.html"), "Network Error 37");
    RequireText(titleOf("file:///page/within/b.html"), "B");
    RequireText(titleOf("file:///separated/a.html"), "A");
    RequireText(titleOf("file:///linked/a.html"), "Other");
    RemovePathAlias_nid_no_patch("/linked");
    RemovePathAlias_nid_no_patch("/separated");
    for (const auto& link : links) std::filesystem::remove(link);
    std::filesystem::remove(folder.root / "in" / "module.html.guest.prx");
    std::filesystem::remove_all(other);
}

void TestTextInsteadOfErrorPage() {
    Scene scene;
    static const void* text;
    const Owned own(WKStringCreateWithUTF8CString("<title>Own</title>"));
    text = own.Get();
    WKPageNavigationClientV3 client{};
    client.base = {3, &scene};
    client.didStartProvisionalNavigation = &Started;
    client.didCommitNavigation = &Committed;
    client.didFailProvisionalNavigation = [](const void* page, const void* navigation, const void* error, const void* userData, const void* clientInfo) APS5_VABI {
        Failed(page, navigation, error, userData, clientInfo);
        const Owned address(WKErrorCopyFailingURL(error));
        WKPageLoadAlternateHTMLString(page, text, address.Get(), address.Get());
    };
    WKPageSetPageNavigationClient(scene.page, &client.base);
    Require(scene.Run("file:///page/none.html").find("\nfail CurlErrorDomain 37 ") != std::string::npos);
    Require(TitleOf(scene) == "Own" && SourceOf(scene) == "<title>Own</title>");
}

void TestLongFile() {
    Scene scene;
    Require(scene.Run("file:///page/long.html").ends_with(" 1.00"));
    Require(TitleOf(scene) == "End");
}

void TestTypes() {
    Scene scene;
    scene.ListenToPolicy(false, true);
    Require(scene.Run("file:///page/a.txt").find("\nv1 a.txt text/plain for a.txt of a.txt shown") != std::string::npos);
    Require(TitleOf(scene).empty() && !WKFrameIsDisplayingMarkupDocument(WKPageGetMainFrame(scene.page)));

    for (const auto& [address, question] : {std::pair{"file:///page/a.png", "\nv1 a.png image/png for a.png of a.png shown"},
             std::pair{"file:///page/a.unknown", "\nv1 a.unknown application/octet-stream for a.unknown of a.unknown not shown"}}) {
        scene.onResponse = &Ignore;
        const auto events = scene.Run(address);
        Require(scene.response == "200 0 ''");
        Require(events.find(question) != std::string::npos && events.find("\nfail WebKitErrorDomain 102 'Frame load interrupted' a.") != std::string::npos);
    }
    scene.Load("file:///page/a.png");
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: the MIME type \"image/png\" not implemented");

    scene.onResponse = &Ignore;
    scene.Load("file:///dev/urandom", "file:///dev/");
    RunUntilIdle();
    Require(scene.Take().find("\nfail WebKitErrorDomain 102 'Frame load interrupted' ") != std::string::npos);
    scene.onResponse = nullptr;
    scene.Load("file:///dev/urandom", "file:///dev/");
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: the device /dev/urandom not implemented");
    scene.onResponse = [](Scene& at, const void* listener) {
        WKFramePolicyListenerUse(listener);
        WKPageStopLoading(at.page);
    };
    scene.Take();
    scene.Load("file:///dev/urandom", "file:///dev/");
    RunUntilIdle();
    Require(scene.Take().find("\nfail WebKitErrorDomain 302 'Load request cancelled' ") != std::string::npos);
    scene.onResponse = nullptr;
    scene.Load("file:///page/in");
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: the MIME type \"application/octet-stream\" not implemented");

    Scene next;
    for (const std::string name : {"none.png", "none.unknown", "none"}) {
        const auto events = next.Run(("file:///page/" + name).c_str());
        Require(events.find("\nfail CurlErrorDomain 37 'Couldn't read a file:// file' " + name + " | ") != std::string::npos && TitleOf(next) == "Network Error");
    }
}

#ifndef _WIN32
void TestPipe(const Folder& folder) {
    const auto pipe = folder.root / "pipe.html";
    Require(::mkfifo(pipe.c_str(), 0600) == 0);
    Scene scene;
    scene.Load("file:///page/pipe.html");
    ::alarm(5);
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: the device /page/pipe.html not implemented");
    ::alarm(0);
    std::filesystem::remove(pipe);
}
#endif

void TestPolicyClient() {
    Scene scene;
    scene.ListenToPolicy(true, true);
    Require(scene.Run("file:///page/a.html").find("\nv0 a.html text/html for a.html of a.html | ") != std::string::npos);
    scene.ListenToPolicy(false, false);
    const auto events = scene.Run("file:///page/in/b.html");
    Require(events.find("response") == std::string::npos && events.ends_with("\nfinish | in/b.html - in/b.html - 1.00"));
}

void TestAnswers() {
    Scene scene;
    scene.onAction = &Ignore;
    RequireText(scene.Run("file:///page/a.html"), "\naction | a.html - - a.html 0.10");
    RequireText(StateOf(scene), "\nstate | - - - - 0.00");

    scene.onResponse = &Ignore;
    RequireText(scene.Run("file:///page/a.html"), kAsked + "\nfail WebKitErrorDomain 102 'Frame load interrupted' a.html | - - - - 0.10");

    scene.onResponse = [](Scene&, const void* listener) { WKFramePolicyListenerDownload(listener); };
    scene.Load("file:///page/a.html");
    Require(Stopped(&RunUntilIdle) == "WKFramePolicyListenerDownload: the response of a page load not implemented");

    Scene next;
    next.onResponse = [](Scene&, const void* listener) { WKFramePolicyListenerUseInNewProcess(listener); };
    next.Load("file:///page/a.html");
    bool faulted = false;
    try {
        RunUntilIdle();
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted);
}

void TestLateAnswers() {
    const std::string cancelled = "\nfail WebKitErrorDomain 302 'Load request cancelled' a.html | - - - - 0.10";
    const std::string interrupted = "\nfail WebKitErrorDomain 102 'Frame load interrupted' a.html | - - - - 0.10";
    {
        Scene scene;
        scene.onStart = [](Scene& at) { WKPageStopLoading(at.page); };
        RequireText(scene.Run("file:///page/a.html"), "\naction | a.html - - a.html 0.10\nstart | a.html a.html - - 0.10" + cancelled);
    }
    {
        Scene scene;
        scene.onResponse = &Wait;
        RequireText(scene.Run("file:///page/a.html"), kAsked);
        WKPageStopLoading(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), interrupted);
        WKFramePolicyListenerUse(scene.listeners.back());
        RunUntilIdle();
        RequireText(scene.Take(), "");
    }
    for (const bool isResponse : {false, true}) {
        Scene scene;
        (isResponse ? scene.onResponse : scene.onAction) = &Wait;
        RequireText(scene.Run("file:///page/a.html"), isResponse ? kAsked : "\naction | a.html - - a.html 0.10");
        WKPageTerminate(scene.page);
        RunUntilIdle();
        RequireText(scene.Take(), "");
        WKFramePolicyListenerUse(scene.listeners.back());
        RunUntilIdle();
        RequireText(scene.Take(), "");
        Require(scene.Run("file:///page/a.html").ends_with("\nfinish | a.html - a.html - 1.00"));
    }
    {
        Scene scene;
        scene.onResponse = [](Scene& at, const void*) { WKPageStopLoading(at.page); };
        RequireText(scene.Run("file:///page/a.html"), kAsked + interrupted);
    }
    {
        Scene scene;
        scene.Run("file:///page/in/b.html");
        const auto shown = SourceOf(scene);
        scene.onResponse = &Wait;
        scene.Run("file:///page/a.html");
        RequireText(AnswersOf(scene), "source '' data '" + shown + "' ");
        WKFramePolicyListenerUse(scene.listeners.back());
        RunUntilIdle();
        RequireText(AnswersOf(scene), "source '" + SourceOf(scene) + "' data '" + SourceOf(scene) + "' ");
        Require(TitleOf(scene) == "A");
    }
    {
        Scene scene;
        scene.Run("file:///page/in/b.html");
        const auto before = SourceOf(scene);
        scene.onResponse = &Wait;
        scene.Run("file:///page/a.html");
        WKFramePolicyListenerUse(scene.listeners.back());
        std::array<std::string, 10> answers;
        for (auto& answer : answers) {
            AskForContent(scene, answer);
            WKRunLoopCallOnMainThread([](void*) APS5_VABI { WKRunLoopStopMain(); }, nullptr);
            WKRunLoopRunMain();
        }
        RunUntilIdle();
        const auto after = SourceOf(scene);
        RequireText(answers.front(), "source '' data '" + before + "' ");
        RequireText(answers.back(), "source '" + after + "' data '" + after + "' ");
        for (const auto& answer : answers) Require(answer != "source '" + after + "' data '" + before + "' ");
    }
    for (const Scene::Answer& answer : {Scene::Answer(&Wait), Scene::Answer([](Scene& at, const void*) { at.Load("file:///page/in/b.html"); })}) {
        Scene scene;
        scene.onResponse = answer;
        auto events = scene.Run("file:///page/a.html");
        if (events == kAsked) events += scene.Run("file:///page/in/b.html");
        Require(events.starts_with(kAsked + "\nfail WebKitErrorDomain 102 'Frame load interrupted' a.html | in/b.html - - in/b.html 0.10"));
        Require(events.ends_with("\nfinish | in/b.html - in/b.html - 1.00") && TitleOf(scene) == "B");
    }
    {
        Scene scene;
        const Owned text(WKStringCreateWithUTF8CString("<title>H</title>"));
        static const void* html;
        html = text.Get();
        scene.onResponse = [](Scene& at, const void*) { WKPageLoadHTMLString(at.page, html, nullptr); };
        const auto events = scene.Run("file:///page/a.html");
        Require(events.starts_with(kAsked + "\nfail WebKitErrorDomain 102 'Frame load interrupted' a.html | ") && TitleOf(scene) == "H");
    }
    {
        Scene scene;
        scene.onResponse = [](Scene& at, const void* listener) {
            WKPageClose(at.page);
            WKFramePolicyListenerUse(listener);
        };
        RequireText(scene.Run("file:///page/a.html"), kAsked);
        RequireText(scene.Run("file:///page/a.html"), "");
    }
}

void TestAddressesThatAreRefused() {
    constexpr const char* inner = "file:///page/in/";
    {
        Scene scene;
        RequireText(scene.Run("file:///page/a.html", inner), "");
        RequireText(StateOf(scene), kRefused);
        RequireText(scene.Run("file:///page/IN/b.html", inner), "");
        RequireText(StateOf(scene), "\nstate | IN/b.html - - IN/b.html 0.10");
        RequireText(scene.Run("file:///page/%FF.html", inner), "");
        for (const auto* address : {"file:///page/in/../a.html", "file:///page/in/%2e%2e/a.html", "file:///page/in/.%2E/a.html"}) {
            RequireText(scene.Run(address, inner), "");
            RequireText(StateOf(scene), "\nstate | - - - - 0.00");
        }
        Require(scene.Run("file:///page/in/b.html", inner).ends_with(" 1.00"));
        RequireText(scene.Run("file:///page/a.html", inner), "");
    }
    for (const auto* address : {"file:///page/in/..%2Fa.html", "file:///page/in/%2E%2e%2fa.html", "file:///page/in/x%2F..%2F..%2Fa.html", "file:///page/in/.%2e%2Fa.html", "file:///page/in/..%5Ca.html",
             "file:///page/in/%2e%2E%5ca.html", "file:///page/in/x%5C..%2F..%5Ca.html", "file:///page/in/x%2F..%5C..%2Fa.html", "file:///page/in/..%5C", "file:///page/in/%5C..%5Cin%5Cb.html"}) {
        Scene scene;
        scene.Load(address, inner);
        Require(Stopped(&RunUntilIdle) == "NKWebKit page load: a file address with an encoded parent directory not implemented");
    }
    {
        Scene scene;
        for (const auto& [address, directory] : {std::pair{"https://example.test/a.html", inner}, std::pair{"file:///page/a.html", "https://example.test/"}, std::pair{"a.html", inner}}) {
            RequireText(scene.Run(address, directory), "");
            RequireText(StateOf(scene), "\nstate | - - - - 0.00");
        }
    }
}

void TestNamesThatStayInside() {
    Scene scene;
    for (const std::string name : {"...%2Fa.html", "..%20/a.html", "..%20%5Ca.html", "..%09%2Fa.html", ".%20./a.html", "..a.html", "a..%5Ca.html", "a.html..", "C:%5CWindows%5Cwin.ini", "C:/Windows/win.ini", "%5C%5Cserver%5Cshare%5Ca.html"}) {
        const auto address = "file:///page/in/" + name;
        const auto events = scene.Run(address.c_str(), "file:///page/in/");
        if (events.find("\nfail CurlErrorDomain 37 ") == std::string::npos) ExpectText(events, address, __LINE__);
    }
    for (const auto* address : {"file:///C:/Windows/win.ini", "file:///C%3A%5CWindows%5Cwin.ini", "file:////server/share/a.html", "file:///%5C%5Cserver%5Cshare%5Ca.html", "file:////%3F/C:/Windows/win.ini"}) {
        const auto events = scene.Run(address, nullptr);
        if (events.find("\nfail CurlErrorDomain 37 ") == std::string::npos) ExpectText(events, address, __LINE__);
    }
}

void TestEveryWayToTheParent() {
    int stops = 0;
    for (const std::string first : {"..", "%2e%2E", "...", "x"}) {
        for (const std::string second : {"..", ".%2e", "..%20", "."}) {
            for (int separators = 0; separators < 27; ++separators) {
                constexpr const char* kSeparators[] = {"/", "%2F", "%5C"};
                const auto address = "file:///page/in" + (kSeparators[separators / 9] + first) + kSeparators[separators / 3 % 3] + second + kSeparators[separators % 3] + "a.html";
                Scene scene;
                scene.Load(address.c_str(), "file:///page/in/");
                const auto reason = Stopped(&RunUntilIdle);
                if (reason != "no error") RequireText(reason, "NKWebKit page load: a file address with an encoded parent directory not implemented");
                if (reason != "no error") ++stops;
                if (TitleOf(scene) == "A") ExpectText(address, "an address inside the directory", __LINE__);
            }
        }
    }
    Require(stops > 0);
}

void TestAccessThatIsKept() {
    constexpr const char* inner = "file:///page/in/";
    {
        Scene scene;
        Require(scene.Run("file:///page/a.html", "file:///page/in").ends_with(kShown));
        Require(scene.Run("file:///page/a.html", inner).ends_with(" 1.00"));
    }
    {
        Scene scene;
        RequireText(scene.Run("file:///page/a.html", inner), "");
        const Owned text(WKStringCreateWithUTF8CString("<p>x")), base(WKURLCreateWithUTF8CString("file:///page/base.html"));
        WKPageLoadHTMLString(scene.page, text.Get(), base.Get());
        RunUntilIdle();
        scene.Take();
        Require(scene.Run("file:///page/a.html", inner).ends_with(" 1.00"));
    }
    {
        Scene scene;
        Require(scene.Run("file:///page/a.html").ends_with(kShown));
        WKPageTerminate(scene.page);
        RunUntilIdle();
        scene.Take();
        Require(scene.Run("file:///page/a%20b.html", inner).ends_with(" 1.00"));
    }
    {
        Scene scene;
        Require(scene.Run("file:///page/in/b.html", inner).ends_with(" 1.00"));
        WKPageTerminate(scene.page);
        RunUntilIdle();
        scene.Take();
        const Owned outside(WKURLCreateWithUTF8CString("file:///page/a.html"));
        WKPageLoadURL(scene.page, outside.Get());
        RunUntilIdle();
        RequireText(StateOf(scene), "\nstate | a.html - - a.html 0.10");
        RequireText(scene.Run("file:///page/a.html", inner), "");
    }
    {
        Scene scene;
        scene.Run("file:///page/none.html");
        Scene related(&scene);
        Require(related.Run("file:///page/a.html", inner).ends_with(kShown));
        Scene other;
        Require(other.Run("file:///page/a.html", "file:///other/").ends_with(kShown));
        RequireText(other.Run("file:///page/in/b.html", "file:///other/"), "");
    }
    {
        Scene scene;
        RequireText(scene.Run("file:///page/a.html", "file:///other/"), "");
    }
}

void TestSameAddress() {
    Scene scene;
    scene.ListenToHistory();
    Require(scene.Run("file:///page/a.html").find("\nnavigated a.html from a.html | a.html a.html - - 0.30\ncommit") != std::string::npos);
    const auto again = scene.Run("file:///page/a.html");
    Require(again.find("navigated") == std::string::npos && again.find("\ncommit | a.html - a.html - 0.30") != std::string::npos);
    Require(ItemsOf(scene) == "0 a.html from a.html");

    scene.Load("file:///page/a.html#part");
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: a fragment of the address the page shows not implemented");

    Scene parts;
    Require(parts.Run("file:///page/a.html#part").ends_with("\nfinish | a.html#part - a.html#part - 1.00"));
    Require(parts.Run("file:///page/a.html#part").ends_with("\nfinish | a.html#part - a.html#part - 1.00"));
    Require(ItemsOf(parts) == "0 a.html#part from a.html#part");
}

void TestHost() {
    Scene scene;
    scene.ListenToHistory();
    scene.ListenToPolicy(false, true);
    if (ProgramSdk::Sdk900 <= Program()) {
        scene.Load("file://server/page/a.html", nullptr);
        return Require(Stopped(&RunUntilIdle) == "NKWebKit page load: a file address with a host not implemented");
    }
    const auto events = scene.Run("file://server/page/a.html", nullptr);
    RequirePart(events, "\nstart | file://server/page/a.html file://server/page/a.html - - 0.10\nv1 a.html text/html for a.html of a.html shown | a.html a.html - - 0.10");
    RequirePart(events, "\nnavigated a.html from file://server/page/a.html | ");
    RequirePart(events, "\ntitle A of file://server/page/a.html | ");
    RequirePart(events, "\nfinish | a.html - a.html - 1.00");
    Require(ItemsOf(scene) == "0 a.html from file://server/page/a.html");
}

void TestResults() {
    const auto logsOf = [](const std::string& events) {
        std::string logs;
        for (auto start = events.find("\nlog"); start != std::string::npos; start = events.find("\nlog", start + 1)) logs += events.substr(start, events.find('\n', start + 1) - start);
        return logs;
    };
    Scene scene;
    scene.ListenToDiagnostics();
    RequireText(logsOf(scene.Run("file:///page/a.html")), "\nlog succeededLessThan2Seconds\nlog occurred");
    RequireText(logsOf(scene.Run("file:///page/none.html")), "\nlog failedLessThan2Seconds\nlog occurred\nlog succeededLessThan2Seconds\nlog occurred");
    scene.onResponse = &Ignore;
    RequireText(logsOf(scene.Run("file:///page/a.html")), "\nlog canceledLessThan2Seconds\nlog occurred");
    scene.onStart = [](Scene& at) { WKPageStopLoading(at.page); };
    RequireText(logsOf(scene.Run("file:///page/a.html")), "\nlog canceledLessThan2Seconds\nlog occurred");
}

void TestCallbacksThatThrow() {
    Scene scene;
    scene.onResponse = [](Scene&, const void*) { throw std::runtime_error("from the program"); };
    scene.Load("file:///page/a.html");
    Require(Stopped(&RunUntilIdle) == "from the program");
    RunUntilIdle();
    scene.Take();
    Require(scene.Run("file:///page/in/b.html").ends_with("\nfinish | in/b.html - in/b.html - 1.00"));
    Require(TitleOf(scene) == "B");
}

void TestCustomEncoding() {
    Scene scene;
    const Owned name(WKStringCreateWithUTF8CString("latin1"));
    WKPageSetCustomTextEncodingName(scene.page, name.Get());
    Require(Stopped([&] { scene.Load("file:///page/a.html"); }) == "WKPageLoadFile: a custom text encoding not implemented");
}

}  // namespace

int main() {
    ProgramSdk::Install();
    WKRunLoopInitializeMain();
    const Folder folder;
    for (const auto version : {std::uint32_t{0x05000000}, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        RunUntilIdle();
        ProgramSdk::Use(version);
        TestFile();
        TestNames();
        TestFilesThatCannotBeRead();
        TestLinks(folder);
        TestTextInsteadOfErrorPage();
        TestLongFile();
        TestTypes();
#ifndef _WIN32
        TestPipe(folder);
#endif
        TestPolicyClient();
        TestAnswers();
        TestLateAnswers();
        TestAddressesThatAreRefused();
        TestNamesThatStayInside();
        TestEveryWayToTheParent();
        TestAccessThatIsKept();
        TestSameAddress();
        TestHost();
        TestResults();
        TestCallbacksThatThrow();
        TestCustomEncoding();
    }
    RunUntilIdle();
    ProgramSdk::Use(0);
}
