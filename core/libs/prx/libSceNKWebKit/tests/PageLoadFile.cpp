#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit file load check failed at line %d for program %08x\n", line, *reinterpret_cast<const std::uint32_t*>(ProgramSdk::processParameters.data() + 0x14));
    std::abort();
}

#define Require(value) Check((value), __LINE__)

void ExpectText(const std::string& actual, std::string_view expected, int line) {
    if (actual == expected) return;
    std::fprintf(stderr, "libSceNKWebKit file load differs at line %d\n--- expected\n%.*s\n--- actual\n%s\n", line, static_cast<int>(expected.size()), expected.data(), actual.c_str());
    Check(false, line);
}

#define RequireText(actual, expected) ExpectText(actual, expected, __LINE__)
#define RequirePart(text, part) ((text).find(part) == std::string::npos ? ExpectText(text, part, __LINE__) : void())

class Owned {
public:
    explicit Owned(const void* object) : object(object) {}
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
    ~Owned() { if (object) WKRelease(object); }
    const void* Get() const { return object; }

private:
    const void* object;
};

std::string TextOf(const Owned& stringRef) {
    if (!stringRef.Get()) return "null";
    std::vector<char> buffer(WKStringGetMaximumUTF8CStringSize(stringRef.Get()));
    WKStringGetUTF8CString(stringRef.Get(), buffer.data(), buffer.size());
    return buffer.data();
}

std::string AddressOf(const Owned& urlRef) {
    if (!urlRef.Get()) return "-";
    auto text = TextOf(Owned(WKURLCopyString(urlRef.Get())));
    constexpr std::string_view folder = "file:///page/";
    return text.starts_with(folder) ? text.substr(folder.size()) : text;
}

void RunUntilIdle() {
    static int turns;
    static std::uintptr_t lastRun;
    turns = 100;
    struct Step {
        static void APS5_VABI Run(void* context) {
            if (reinterpret_cast<std::uintptr_t>(context) != lastRun) return;
            if (--turns) WKRunLoopCallOnMainThread(&Run, context);
            else WKRunLoopStopMain();
        }
    };
    WKRunLoopCallOnMainThread(&Step::Run, reinterpret_cast<void*>(++lastRun));
    WKRunLoopRunMain();
}

template <typename TCall>
std::string Stopped(TCall&& call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return "no error";
}

struct Scene {
    using Answer = std::function<void(Scene& scene, const void* listener)>;

    explicit Scene(const Scene* related = nullptr) : context(related ? WKRetain(related->context.Get()) : WKContextCreate()) {
        const Owned configuration(WKPageConfigurationCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetRelatedPage(configuration.Get(), related ? related->page : nullptr);
        view = WKViewCreate(configuration.Get());
        page = WKViewGetPage(view);
        Listen();
    }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    ~Scene() {
        for (const auto* listener : listeners) WKRelease(listener);
        WKRelease(view);
        RunUntilIdle();
    }

    void Listen();
    void ListenToPolicy(bool hasV0, bool hasV1);
    void ListenToHistory();
    void ListenToDiagnostics();

    void Load(const char* address, const char* directory = "file:///page/") {
        const Owned addressRef(WKURLCreateWithUTF8CString(address)), directoryRef(directory ? WKURLCreateWithUTF8CString(directory) : nullptr);
        WKPageLoadFile(page, addressRef.Get(), directoryRef.Get());
    }

    void Add(const std::string& text) {
        char progress[16];
        std::snprintf(progress, sizeof(progress), " %.2f", WKPageGetEstimatedProgress(page));
        events += "\n" + text + " | " + AddressOf(Owned(WKPageCopyActiveURL(page))) + " " + AddressOf(Owned(WKPageCopyProvisionalURL(page))) + " "
            + AddressOf(Owned(WKPageCopyCommittedURL(page))) + " " + AddressOf(Owned(WKPageCopyPendingAPIRequestURL(page))) + progress;
    }

    void Ask(const std::string& text, const void* listener, Answer& answer) {
        listeners.push_back(WKRetain(listener));
        Add(text);
        if (const auto chosen = std::exchange(answer, nullptr)) chosen(*this, listener);
        else WKFramePolicyListenerUse(listener);
    }

    std::string Take() { return std::exchange(events, {}); }

    std::string Run(const char* address, const char* directory = "file:///page/") {
        Load(address, directory);
        RunUntilIdle();
        return Take();
    }

    Owned context;
    const void* view = nullptr;
    const void* page = nullptr;
    std::vector<const void*> listeners;
    Answer onAction;
    Answer onResponse;
    std::function<void(Scene& scene)> onStart;
    std::string events;
};

Scene& SceneOf(const void* clientInfo) { return *const_cast<Scene*>(static_cast<const Scene*>(clientInfo)); }

void APS5_VABI DecideAction(const void*, const void*, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    auto& scene = SceneOf(clientInfo);
    scene.Ask("action", listener, scene.onAction);
}

void APS5_VABI DecideResponse(const void* page, const void* response, const void* listener, const void* userData, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page && !userData && WKGetTypeID(response) == WKNavigationResponseGetTypeID());
    scene.Ask(WKNavigationResponseCanShowMIMEType(response) ? "response shown" : "response not shown", listener, scene.onResponse);
}

void APS5_VABI Started(const void*, const void*, const void*, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    scene.Add("start");
    if (const auto hook = std::exchange(scene.onStart, nullptr)) hook(scene);
}

void APS5_VABI Committed(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("commit"); }
void APS5_VABI Parsed(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("parsed"); }
void APS5_VABI Finished(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("finish"); }

void APS5_VABI Failed(const void*, const void*, const void* error, const void*, const void* clientInfo) {
    SceneOf(clientInfo).Add("fail " + TextOf(Owned(WKErrorCopyDomain(error))) + " " + std::to_string(WKErrorGetErrorCode(error)) + " '"
        + TextOf(Owned(WKErrorCopyLocalizedDescription(error))) + "' " + AddressOf(Owned(WKErrorCopyFailingURL(error))));
}

void Scene::Listen() {
    WKPageNavigationClientV3 client{};
    client.base = {3, this};
    client.decidePolicyForNavigationAction = &DecideAction;
    client.decidePolicyForNavigationResponse = &DecideResponse;
    client.didStartProvisionalNavigation = &Started;
    client.didCommitNavigation = &Committed;
    client.didFinishDocumentLoad = &Parsed;
    client.didFinishNavigation = &Finished;
    client.didFailProvisionalNavigation = &Failed;
    WKPageSetPageNavigationClient(page, &client.base);
}

std::string ResponseText(const Scene& scene, const void* frame, const void* response, const void* request) {
    Require(frame == WKPageGetMainFrame(scene.page));
    Require(WKGetTypeID(response) == WKURLResponseGetTypeID() && WKGetTypeID(request) == WKURLRequestGetTypeID());
    Require(WKURLResponseHTTPStatusCode(response) == 200 && WKURLResponseGetExpectedContentLength(response) == 0 && !WKURLResponseIsAttachment(response));
    Require(TextOf(Owned(WKURLResponseCopySuggestedFilename(response))).empty());
    return AddressOf(Owned(WKURLResponseCopyURL(response))) + " " + TextOf(Owned(WKURLResponseCopyMIMEType(response))) + " for " + AddressOf(Owned(WKURLRequestCopyURL(request)))
        + " of " + AddressOf(Owned(WKURLRequestCopyFirstPartyForCookies(request)));
}

void APS5_VABI DecideResponseV0(const void*, const void* frame, const void* response, const void* request, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    auto& scene = SceneOf(clientInfo);
    scene.Ask("v0 " + ResponseText(scene, frame, response, request), listener, scene.onResponse);
}

void APS5_VABI DecideResponseV1(const void*, const void* frame, const void* response, const void* request, bool canShow, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    auto& scene = SceneOf(clientInfo);
    scene.Ask("v1 " + ResponseText(scene, frame, response, request) + (canShow ? " shown" : " not shown"), listener, scene.onResponse);
}

void Scene::ListenToPolicy(bool hasV0, bool hasV1) {
    WKPagePolicyClientV2 client{};
    client.base = {2, this};
    if (hasV0) client.decidePolicyForResponse_deprecatedForUseWithV0 = &DecideResponseV0;
    if (hasV1) client.decidePolicyForResponse = &DecideResponseV1;
    WKPageSetPagePolicyClient(page, &client.base);
}

void APS5_VABI Navigated(const void*, const void* page, const void* data, const void* frame, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page && frame == WKPageGetMainFrame(page));
    const Owned request(WKNavigationDataCopyOriginalRequest(data));
    scene.Add("navigated " + AddressOf(Owned(WKNavigationDataCopyNavigationDestinationURL(data))) + " from " + AddressOf(Owned(WKURLRequestCopyURL(request.Get()))));
}

void APS5_VABI HistoryTitled(const void*, const void*, const void* title, const void* url, const void*, const void* clientInfo) {
    SceneOf(clientInfo).Add("title " + TextOf(Owned(WKRetain(title))) + " of " + AddressOf(Owned(url ? WKRetain(url) : nullptr)));
}

void Scene::ListenToHistory() {
    WKContextHistoryClientV0 client{};
    client.base = {0, this};
    client.didNavigateWithNavigationData = &Navigated;
    client.didUpdateHistoryTitle = &HistoryTitled;
    WKContextSetHistoryClient(context.Get(), &client.base);
}

void APS5_VABI Logged(const void*, const void* message, const void* description, const void* clientInfo) {
    Require(TextOf(Owned(WKRetain(message))) == "telemetryPageLoad");
    SceneOf(clientInfo).events += "\nlog " + TextOf(Owned(WKRetain(description)));
}

void Scene::ListenToDiagnostics() {
    const WKPageDiagnosticLoggingClientV0 client{{0, this}, &Logged};
    WKPageSetPageDiagnosticLoggingClient(page, &client.base);
}

std::string ItemsOf(const Scene& scene) {
    const auto* list = WKPageGetBackForwardList(scene.page);
    const auto* item = WKBackForwardListGetCurrentItem(list);
    if (!item) return "none";
    return std::to_string(WKBackForwardListGetBackListCount(list)) + " " + AddressOf(Owned(WKBackForwardListItemCopyURL(item))) + " from " + AddressOf(Owned(WKBackForwardListItemCopyOriginalURL(item)));
}

std::string TitleOf(const Scene& scene) { return TextOf(Owned(WKPageCopyTitle(scene.page))); }

std::string SourceOf(const Scene& scene) {
    const auto* shown = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument();
    return shown ? std::string(shown->source.bytes.begin(), shown->source.bytes.end()) : "none";
}

std::string StateOf(Scene& scene) {
    scene.Add("state");
    return scene.Take();
}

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
        Require(events.find(question) != std::string::npos && events.find("\nfail WebKitErrorDomain 102 'Frame load interrupted' a.") != std::string::npos);
    }
    scene.Load("file:///page/a.png");
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: the MIME type \"image/png\" not implemented");

    Scene next;
    for (const std::string name : {"none.png", "none.unknown", "none"}) {
        const auto events = next.Run(("file:///page/" + name).c_str());
        Require(events.find("\nfail CurlErrorDomain 37 'Couldn't read a file:// file' " + name + " | ") != std::string::npos && TitleOf(next) == "Network Error");
    }
}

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
    const auto events = scene.Run("file://server/page/a.html", nullptr);
    RequirePart(events, "\nstart | file://server/page/a.html file://server/page/a.html - - 0.10\nv1 a.html text/html for a.html of file://server/page/a.html shown | ");
    RequirePart(events, "\nnavigated a.html from file://server/page/a.html | ");
    RequirePart(events, "\ntitle A of file://server/page/a.html | ");
    RequirePart(events, "\nfinish | file://server/page/a.html - file://server/page/a.html - 1.00");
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

class Folder {
public:
    Folder() {
#ifdef _WIN32
        const auto process = GetCurrentProcessId();
#else
        const auto process = getpid();
#endif
        root = std::filesystem::temp_directory_path() / ("nkwebkit-page-load-file-" + std::to_string(process));
        std::filesystem::create_directories(root / "in");
        const auto text = root.u8string();
        AddPathAlias_nid_no_patch("/page", reinterpret_cast<const char*>(text.c_str()));
        Write("a.html", "<title>A</title><p>a");
        Write("in/b.html", "<title>B</title><p>b");
        Write("a b.html", "<title>Space</title>");
        Write(u8"\u00e4.html", "<title>Umlaut</title>");
        Write("empty.html", "");
        Write("long.html", "<p>" + std::string(200'000, 'x') + "<title>End</title>");
        Write("a.txt", "<title>text</title>");
        Write("a.png", "x");
        Write("a.unknown", "x");
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

private:
    void Write(const std::filesystem::path& name, const std::string& text) const {
        std::ofstream output(root / name, std::ios::binary);
        output << text;
        output.close();
        Require(output.good());
    }

    std::filesystem::path root;
};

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
        TestTextInsteadOfErrorPage();
        TestLongFile();
        TestTypes();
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
