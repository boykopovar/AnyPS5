#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/General.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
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

namespace PageLoadScene {

inline std::uint32_t Program() {
    std::uint32_t version;
    std::memcpy(&version, ProgramSdk::processParameters.data() + 0x14, sizeof(version));
    return version;
}

class Journal {
public:
    void Add(const std::string& text) {
        const std::lock_guard lock(mutex);
        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
        lines += std::to_string(time) + " ms: " + text + "\n";
        if (lines.size() > kLongest) lines.erase(0, lines.find('\n', lines.size() - kLongest) + 1);
    }

    std::string Text() {
        const std::lock_guard lock(mutex);
        return lines;
    }

private:
    static constexpr std::size_t kLongest = 6000;

    std::mutex mutex;
    std::string lines;
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
};

inline Journal journal;

inline void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "--- last events\n%s", journal.Text().c_str());
    std::fprintf(stderr, "libSceNKWebKit page load check failed at line %d for program %08x\n", line, Program());
    std::abort();
}

#define Require(value) Check((value), __LINE__)

inline void ExpectText(const std::string& actual, std::string_view expected, int line) {
    if (actual == expected) return;
    std::fprintf(stderr, "libSceNKWebKit page load differs at line %d\n--- expected\n%.*s\n--- actual\n%s\n", line, static_cast<int>(expected.size()), expected.data(), actual.c_str());
    Check(false, line);
}

inline void ExpectPart(const std::string& text, std::string_view part, int line) {
    if (text.find(part) == std::string::npos) ExpectText(text, part, line);
}

#define RequireText(actual, expected) ExpectText(actual, expected, __LINE__)
#define RequirePart(text, part) ExpectPart(text, part, __LINE__)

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

inline std::string TextOf(const Owned& stringRef) {
    if (!stringRef.Get()) return "null";
    std::vector<char> buffer(WKStringGetMaximumUTF8CStringSize(stringRef.Get()));
    WKStringGetUTF8CString(stringRef.Get(), buffer.data(), buffer.size());
    return buffer.data();
}

inline std::string start = "file:///page/";

inline std::string AddressOf(const Owned& urlRef) {
    if (!urlRef.Get()) return "-";
    auto text = TextOf(Owned(WKURLCopyString(urlRef.Get())));
    return text.starts_with(start) ? text.substr(start.size()) : text;
}

inline void RunUntilIdle() {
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
inline std::string Stopped(TCall&& call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return "no error";
}

struct Scene {
    using Answer = std::function<void(Scene& scene, const void* listener)>;

    Scene() : Scene(nullptr) {}
    explicit Scene(const Scene* related) : context(related ? WKRetain(related->context.Get()) : WKContextCreate()) {
        const Owned configuration(WKPageConfigurationCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetRelatedPage(configuration.Get(), related ? related->page : nullptr);
        view = WKViewCreate(configuration.Get());
        page = WKViewGetPage(view);
        Listen();
        journal.Add("new scene");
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
        journal.Add(text);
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
    std::function<void(Scene& scene)> onFail;
    std::string events;
    std::string response;
};

inline Scene& SceneOf(const void* clientInfo) { return *const_cast<Scene*>(static_cast<const Scene*>(clientInfo)); }

inline void APS5_VABI DecideAction(const void*, const void*, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    auto& scene = SceneOf(clientInfo);
    scene.Ask("action", listener, scene.onAction);
}

inline void APS5_VABI DecideResponse(const void* page, const void* response, const void* listener, const void* userData, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page && !userData && WKGetTypeID(response) == WKNavigationResponseGetTypeID());
    scene.Ask(WKNavigationResponseCanShowMIMEType(response) ? "response shown" : "response not shown", listener, scene.onResponse);
}

inline void APS5_VABI Started(const void*, const void*, const void*, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    scene.Add("start");
    if (const auto hook = std::exchange(scene.onStart, nullptr)) hook(scene);
}

inline void APS5_VABI Committed(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("commit"); }
inline void APS5_VABI Parsed(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("parsed"); }
inline void APS5_VABI Finished(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("finish"); }

inline std::string TextOfError(const void* error) {
    return TextOf(Owned(WKErrorCopyDomain(error))) + " " + std::to_string(WKErrorGetErrorCode(error)) + " '"
        + TextOf(Owned(WKErrorCopyLocalizedDescription(error))) + "' " + AddressOf(Owned(WKErrorCopyFailingURL(error)));
}

inline void APS5_VABI Failed(const void*, const void*, const void* error, const void*, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    scene.Add("fail " + TextOfError(error));
    if (const auto hook = std::exchange(scene.onFail, nullptr)) hook(scene);
}
inline void APS5_VABI Broken(const void*, const void*, const void* error, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("broken " + TextOfError(error)); }
inline void APS5_VABI Redirected(const void*, const void*, const void*, const void* clientInfo) { SceneOf(clientInfo).Add("redirect"); }

inline void Scene::Listen() {
    WKPageNavigationClientV3 client{};
    client.base = {3, this};
    client.decidePolicyForNavigationAction = &DecideAction;
    client.decidePolicyForNavigationResponse = &DecideResponse;
    client.didStartProvisionalNavigation = &Started;
    client.didCommitNavigation = &Committed;
    client.didFinishDocumentLoad = &Parsed;
    client.didFinishNavigation = &Finished;
    client.didFailProvisionalNavigation = &Failed;
    client.didFailNavigation = &Broken;
    client.didReceiveServerRedirectForProvisionalNavigation = &Redirected;
    WKPageSetPageNavigationClient(page, &client.base);
}

inline std::string ResponseText(Scene& scene, const void* frame, const void* response, const void* request) {
    Require(frame == WKPageGetMainFrame(scene.page));
    Require(WKGetTypeID(response) == WKURLResponseGetTypeID() && WKGetTypeID(request) == WKURLRequestGetTypeID());
    scene.response = std::to_string(WKURLResponseHTTPStatusCode(response)) + " " + std::to_string(WKURLResponseGetExpectedContentLength(response))
        + (WKURLResponseIsAttachment(response) ? " attachment '" : " '") + TextOf(Owned(WKURLResponseCopySuggestedFilename(response))) + "'";
    return AddressOf(Owned(WKURLResponseCopyURL(response))) + " " + TextOf(Owned(WKURLResponseCopyMIMEType(response))) + " for " + AddressOf(Owned(WKURLRequestCopyURL(request)))
        + " of " + AddressOf(Owned(WKURLRequestCopyFirstPartyForCookies(request)));
}

inline void APS5_VABI DecideResponseV0(const void*, const void* frame, const void* response, const void* request, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    auto& scene = SceneOf(clientInfo);
    scene.Ask("v0 " + ResponseText(scene, frame, response, request), listener, scene.onResponse);
}

inline void APS5_VABI DecideResponseV1(const void*, const void* frame, const void* response, const void* request, bool canShow, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    auto& scene = SceneOf(clientInfo);
    scene.Ask("v1 " + ResponseText(scene, frame, response, request) + (canShow ? " shown" : " not shown"), listener, scene.onResponse);
}

inline void Scene::ListenToPolicy(bool hasV0, bool hasV1) {
    WKPagePolicyClientV2 client{};
    client.base = {2, this};
    if (hasV0) client.decidePolicyForResponse_deprecatedForUseWithV0 = &DecideResponseV0;
    if (hasV1) client.decidePolicyForResponse = &DecideResponseV1;
    WKPageSetPagePolicyClient(page, &client.base);
}

inline void APS5_VABI Navigated(const void*, const void* page, const void* data, const void* frame, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page && frame == WKPageGetMainFrame(page));
    const Owned request(WKNavigationDataCopyOriginalRequest(data));
    scene.Add("navigated " + AddressOf(Owned(WKNavigationDataCopyNavigationDestinationURL(data))) + " from " + AddressOf(Owned(WKURLRequestCopyURL(request.Get()))));
}

inline void APS5_VABI HistoryTitled(const void*, const void*, const void* title, const void* url, const void*, const void* clientInfo) {
    SceneOf(clientInfo).Add("title " + TextOf(Owned(WKRetain(title))) + " of " + AddressOf(Owned(url ? WKRetain(url) : nullptr)));
}

inline void APS5_VABI HistoryRedirected(const void*, const void* page, const void* source, const void* destination, const void* frame, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page && frame == WKPageGetMainFrame(page));
    scene.Add("redirected " + AddressOf(Owned(WKRetain(source))) + " to " + AddressOf(Owned(WKRetain(destination))));
}

inline void Scene::ListenToHistory() {
    WKContextHistoryClientV0 client{};
    client.base = {0, this};
    client.didNavigateWithNavigationData = &Navigated;
    client.didPerformServerRedirect = &HistoryRedirected;
    client.didUpdateHistoryTitle = &HistoryTitled;
    WKContextSetHistoryClient(context.Get(), &client.base);
}

inline void APS5_VABI Logged(const void*, const void* message, const void* description, const void* clientInfo) {
    Require(TextOf(Owned(WKRetain(message))) == "telemetryPageLoad");
    SceneOf(clientInfo).events += "\nlog " + TextOf(Owned(WKRetain(description)));
}

inline void Scene::ListenToDiagnostics() {
    const WKPageDiagnosticLoggingClientV0 client{{0, this}, &Logged};
    WKPageSetPageDiagnosticLoggingClient(page, &client.base);
}

inline std::string ItemsOf(const Scene& scene) {
    const auto* list = WKPageGetBackForwardList(scene.page);
    const auto* item = WKBackForwardListGetCurrentItem(list);
    if (!item) return "none";
    return std::to_string(WKBackForwardListGetBackListCount(list)) + " " + AddressOf(Owned(WKBackForwardListItemCopyURL(item))) + " from " + AddressOf(Owned(WKBackForwardListItemCopyOriginalURL(item)));
}

inline std::string TitleOf(const Scene& scene) { return TextOf(Owned(WKPageCopyTitle(scene.page))); }

inline void LoadAlternate(const Scene& scene, const std::string& html, const std::string& base) {
    const Owned text(WKStringCreateWithUTF8CString(html.c_str())), address(WKURLCreateWithUTF8CString(base.c_str()));
    WKPageLoadAlternateHTMLString(scene.page, text.Get(), address.Get(), address.Get());
}

inline void LoadAlternateOfFailedLoad(Scene& scene, const std::string& html, const std::string& base) {
    scene.onStart = [](Scene& started) { WKPageStopLoading(started.page); };
    scene.onFail = [html, base](Scene& failed) { LoadAlternate(failed, html, base); };
    scene.Load("file:///page/missing.html");
}

constexpr const char* kUnreadableSheet = "@charset \"shift_jis\"; /* \x82 */";
constexpr const char* kPagesThatStop[] = {
    "<link rel=stylesheet href=unreadable.css>",
    "<link rel=stylesheet href=importing.css>",
    "<link rel=preload as=style href=unreadable.css><link rel=stylesheet href=importing.css>",
    "<style>@import 'unreadable.css';</style>",
    "<img srcset='a.png 1w, b.png 2w'>",
};

inline std::string SourceOf(const Scene& scene) {
    const auto* shown = NKWebKit::PageLoader::Of(scene.page, __func__).ShownDocument();
    return shown ? std::string(shown->source.bytes.begin(), shown->source.bytes.end()) : "none";
}

inline void APS5_VABI TakeSource(const void* text, const void* error, void* context) {
    Require(text);
    *static_cast<std::string*>(context) += error ? "source error " : "source '" + TextOf(Owned(WKRetain(text))) + "' ";
}

inline void APS5_VABI TakeData(const void* data, const void* error, void* context) {
    Require(data && !error);
    *static_cast<std::string*>(context) += "data '" + std::string(reinterpret_cast<const char*>(WKDataGetBytes(data)), WKDataGetSize(data)) + "' ";
}

inline void AskForContent(const Scene& scene, std::string& answers) {
    WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &answers, &TakeSource);
    WKFrameGetMainResourceData(WKPageGetMainFrame(scene.page), &TakeData, &answers);
}

inline std::string AnswersOf(const Scene& scene) {
    std::string answers;
    AskForContent(scene, answers);
    RunUntilIdle();
    return answers;
}

inline std::string StateOf(Scene& scene) {
    scene.Add("state");
    return scene.Take();
}

class Folder {
public:
    Folder() {
#ifdef _WIN32
        const auto process = GetCurrentProcessId();
#else
        const auto process = getpid();
#endif
        root = std::filesystem::temp_directory_path() / ("nkwebkit-page-load-" + std::to_string(process));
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

    void Write(const std::filesystem::path& name, const std::string& text) const {
        std::ofstream output(root / name, std::ios::binary);
        output << text;
        output.close();
        Require(output.good());
    }

    std::string HostAddressOf(const std::filesystem::path& name) const {
        const auto path = (root / name).generic_u8string();
        const std::string text(path.begin(), path.end());
        return "file://" + std::string(text.starts_with('/') ? "" : "/") + text;
    }

private:
    std::filesystem::path root;
};

}  // namespace PageLoadScene
