#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/HeldCall.hpp"
#include "prx/libSceNKWebKit/tests/LibraryHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pthread.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using namespace std::string_view_literals;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit page load check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

const char* currentScene = "";

std::array<std::byte, 0x60> processParameters{};

void RunUntilIdle();

class ProgramOf {
public:
    explicit ProgramOf(std::uint32_t sdkVersion) { set(sdkVersion); }
    ~ProgramOf() { set(0); }

private:
    static void set(std::uint32_t sdkVersion) {
        RunUntilIdle();
        std::memcpy(processParameters.data() + 0x14, &sdkVersion, sizeof(sdkVersion));
    }
};

constexpr std::uint32_t kSdkVersions[] = {0x05000000, 0x08000000, 0x09000000};

void ExpectEvents(const std::string& actual, std::string_view expected, int line) {
    if (actual == expected) return;
    std::fprintf(stderr, "libSceNKWebKit page load events differ in \"%s\" at line %d\n--- expected\n%.*s\n--- actual\n%s\n", currentScene, line,
        static_cast<int>(expected.size()), expected.data(), actual.c_str());
    std::abort();
}

#define RequireEvents(scene, expected) ExpectEvents((scene).TakeEvents(), expected, __LINE__)

template <typename TCall>
std::string Stopped(TCall&& call) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        call();
    } catch (const std::runtime_error& error) {
        return NotImplementedCalls_nid_no_patch() == before + 1 ? error.what() : "another error";
    }
    return "no error";
}

template <typename TCall>
bool Faults(TCall&& call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

class Owned {
public:
    explicit Owned(const void* object) : object(object) {}
    Owned(Owned&& other) noexcept : object(std::exchange(other.object, nullptr)) {}
    Owned& operator=(Owned&& other) noexcept {
        std::swap(object, other.object);
        return *this;
    }
    ~Owned() { if (object) WKRelease(object); }
    const void* Get() const { return object; }

private:
    const void* object;
};

Owned Text(const char* text) { return Owned(WKStringCreateWithUTF8CString(text)); }
Owned Address(const char* address) { return Owned(WKURLCreateWithUTF8CString(address)); }

std::string Utf8(const void* stringRef) {
    std::vector<char> buffer(WKStringGetMaximumUTF8CStringSize(stringRef));
    WKStringGetUTF8CString(stringRef, buffer.data(), buffer.size());
    return buffer.data();
}

std::string Quoted(Owned stringRef) {
    return stringRef.Get() ? "'" + Utf8(stringRef.Get()) + "'" : "''";
}

std::string Quoted(Owned urlRef, std::nullptr_t) {
    if (!urlRef.Get()) return "-";
    auto text = Utf8(Owned(WKURLCopyString(urlRef.Get())).Get());
    if (text.starts_with("https://example.test")) text.replace(0, 20, "H");
    return "'" + text + "'";
}

std::string FrameText(const void* frame) {
    if (!frame) return "no frame";
    const char* states[] = {"provisional", "committed", "finished"};
    return std::string("frame ") + states[WKFrameGetFrameLoadState(frame)] + " url " + Quoted(Owned(WKFrameCopyURL(frame)), nullptr) + " prov "
        + Quoted(Owned(WKFrameCopyProvisionalURL(frame)), nullptr) + " title " + Quoted(Owned(WKFrameCopyTitle(frame))) + " type "
        + Quoted(Owned(WKFrameCopyMIMEType(frame)));
}

std::string PageText(const void* page) {
    char progress[16];
    std::snprintf(progress, sizeof(progress), "%.2f", WKPageGetEstimatedProgress(page));
    return "active " + Quoted(Owned(WKPageCopyActiveURL(page)), nullptr) + " prov " + Quoted(Owned(WKPageCopyProvisionalURL(page)), nullptr) + " comm "
        + Quoted(Owned(WKPageCopyCommittedURL(page)), nullptr) + " pend " + Quoted(Owned(WKPageCopyPendingAPIRequestURL(page)), nullptr) + " title "
        + Quoted(Owned(WKPageCopyTitle(page))) + " prog " + progress + " | " + FrameText(WKPageGetMainFrame(page));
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

constexpr const char* kStateNames[] = {"wLoad", "dLoad", "wTitle", "dTitle", "wAct", "dAct", "wSec", "dSec", "wProg", "dProg", "wBack", "dBack", "wFwd", "dFwd",
    "wNet", "dNet", "wCert", "dCert", "wResp", "dResp", "swap"};

enum StateEvent { LoadingChanged = 1, TitleChanging = 2, TitleChanged = 3, SecurityChanged = 7, ProgressChanged = 9, CanGoBackWillChange = 10, CertificateChanged = 17, ProcessesSwapped = 20 };

enum Event { Start, Commit, Parsed, Finish, Fail, FrameStart, FrameCommit, FrameFinish, FrameFail, Policy, Terminated };
constexpr const char* kEventNames[] = {"start", "commit", "parsed", "finish", "fail", "frame start", "frame commit", "frame finish", "frame fail", "policy", "terminated"};

struct Scene {
    using Hook = std::function<void(Scene& scene)>;

    explicit Scene(const char* name, bool snapshots = false, const void* relatedPage = nullptr, const void* preferences = nullptr) : snapshots(snapshots) {
        currentScene = name;
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetRelatedPage(configuration.Get(), relatedPage);
        if (preferences) WKPageConfigurationSetPreferences(configuration.Get(), preferences);
        view = WKViewCreate(configuration.Get());
        page = WKViewGetPage(view);
        ListenToState();
        ListenToNavigation();
    }

    ~Scene() {
        if (listener) WKRelease(listener);
        if (view) WKRelease(view);
    }

    void ListenToState();
    void ListenToNavigation(bool decidesPolicy = false);
    void ListenToFrames();

    void Load(const char* html, const char* address = "https://example.test/a") const {
        const Owned url(address ? WKURLCreateWithUTF8CString(address) : nullptr);
        WKPageLoadHTMLString(page, Text(html).Get(), url.Get());
    }

    void AddState(int state) {
        events += (inStates ? " " : "\n. ") + std::string(kStateNames[state]);
        inStates = true;
        if (const auto hook = std::exchange(stateHooks[state], nullptr)) hook(*this);
    }

    void Add(const std::string& name) {
        events += "\n" + name;
        inStates = false;
        if (snapshots) events += " " + PageText(page);
    }

    void Happened(Event event, const void* pageRef, const std::string& detail = {}) {
        Require(pageRef == page);
        Add(kEventNames[event] + detail);
        if (const auto hook = std::exchange(hooks[event], nullptr)) hook(*this);
    }

    void Turn() {
        inStates = false;
        RunUntilIdle();
    }

    std::string TakeEvents() {
        inStates = false;
        return std::exchange(events, {});
    }

    const void* view = nullptr;
    const void* page = nullptr;
    const void* listener = nullptr;
    std::map<Event, Hook> hooks;
    std::map<int, Hook> stateHooks;
    std::string events;
    bool inStates = false;
    bool snapshots;
};

Scene& SceneOf(const void* clientInfo) { return *const_cast<Scene*>(static_cast<const Scene*>(clientInfo)); }

void APS5_VABI TakeContents(const void* contents, const void* error, void* context) {
    Require(!error);
    *static_cast<std::string*>(context) = Quoted(Owned(WKRetain(contents)));
}

std::string ContentsOf(const void* page) {
    std::string contents;
    WKPageGetContentsAsString(page, &contents, &TakeContents);
    Require(contents.empty());
    RunUntilIdle();
    return contents;
}

void APS5_VABI TakeAnswer(const void* answer, const void* error, void* context) {
    Require(!error);
    auto& answers = *static_cast<std::string*>(context);
    if (!answer) answers += " null";
    else if (WKGetTypeID(answer) == WKDataGetTypeID()) answers += " data " + std::to_string(WKDataGetSize(answer));
    else answers += " " + Quoted(Owned(WKRetain(answer)));
}

std::string ErrorText(const void* error) {
    Require(WKGetTypeID(error) == WKErrorGetTypeID());
    return " " + Quoted(Owned(WKErrorCopyDomain(error))) + " " + std::to_string(WKErrorGetErrorCode(error)) + " "
        + Quoted(Owned(WKErrorCopyLocalizedDescription(error))) + " " + Quoted(Owned(WKErrorCopyFailingURL(error)), nullptr);
}

template <int TState>
void APS5_VABI StateChanged(const void* clientInfo) {
    SceneOf(clientInfo).AddState(TState);
}

template <Event TEvent>
void APS5_VABI Navigated(const void* page, const void* navigation, const void* userData, const void* clientInfo) {
    Require(WKGetTypeID(navigation) == WKNavigationGetTypeID() && !userData);
    SceneOf(clientInfo).Happened(TEvent, page);
}

template <Event TEvent>
void APS5_VABI FrameLoaded(const void* page, const void* frame, const void* userData, const void* clientInfo) {
    Require(frame && frame == WKPageGetMainFrame(page) && !userData);
    SceneOf(clientInfo).Happened(TEvent, page);
}

void APS5_VABI NavigationFailed(const void* page, const void* navigation, const void* error, const void*, const void* clientInfo) {
    Require(WKGetTypeID(navigation) == WKNavigationGetTypeID());
    SceneOf(clientInfo).Happened(Fail, page, ErrorText(error));
}

void APS5_VABI FrameLoadFailed(const void* page, const void* frame, const void* error, const void*, const void* clientInfo) {
    Require(frame && frame == WKPageGetMainFrame(page));
    SceneOf(clientInfo).Happened(FrameFail, page, ErrorText(error));
}

void APS5_VABI DecidePolicy(const void* page, const void* action, const void* listener, const void*, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(!WKNavigationActionShouldPerformDownload(action));
    if (scene.listener) WKRelease(scene.listener);
    scene.listener = WKRetain(listener);
    scene.Happened(Policy, page);
}

void APS5_VABI ProcessTerminated(const void* page, std::uint32_t reason, const void* clientInfo) {
    Require(reason == 2);
    SceneOf(clientInfo).Happened(Terminated, page);
}

void APS5_VABI Unused() {
    std::abort();
}

void Scene::ListenToState() {
    const WKPageStateClientV0 client{{0, this}, &StateChanged<0>, &StateChanged<1>, &StateChanged<2>, &StateChanged<3>, &StateChanged<4>, &StateChanged<5>,
        &StateChanged<6>, &StateChanged<7>, &StateChanged<8>, &StateChanged<9>, &StateChanged<10>, &StateChanged<11>, &StateChanged<12>, &StateChanged<13>,
        &StateChanged<14>, &StateChanged<15>, &StateChanged<16>, &StateChanged<17>, &StateChanged<18>, &StateChanged<19>, &StateChanged<20>};
    WKPageSetPageStateClient(page, &client.base);
}

void Scene::ListenToNavigation(bool decidesPolicy) {
    WKPageNavigationClientV3 client{};
    client.base = {3, this};
    if (decidesPolicy) client.decidePolicyForNavigationAction = &DecidePolicy;
    client.didStartProvisionalNavigation = &Navigated<Start>;
    client.didCommitNavigation = &Navigated<Commit>;
    client.didFinishDocumentLoad = &Navigated<Parsed>;
    client.didFinishNavigation = &Navigated<Finish>;
    client.didFailProvisionalNavigation = &NavigationFailed;
    client.webProcessDidTerminate = &ProcessTerminated;
    WKPageSetPageNavigationClient(page, &client.base);
}

void Scene::ListenToFrames() {
    WKPageLoaderClientV6 client{};
    client.base = {6, this};
    client.didStartProvisionalLoadForFrame = &FrameLoaded<FrameStart>;
    client.didCommitLoadForFrame = &FrameLoaded<FrameCommit>;
    client.didFinishLoadForFrame = &FrameLoaded<FrameFinish>;
    client.didFailProvisionalLoadWithErrorForFrame = &FrameLoadFailed;
    WKPageSetPageLoaderClient(page, &client.base);
}

constexpr const char* kLoadCall = "\n. swap wLoad wAct wProg dProg dAct dLoad";
constexpr const char* kNextLoadCall = "\n. wLoad wAct wProg dProg dAct dLoad";
constexpr const char* kLoad = "\n. wSec dSec\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle";

void TestFirstPage() {
    Scene scene("first page", true);
    Require(!WKPageGetMainFrame(scene.page) && !WKPageGetFocusedFrame(scene.page));
    Require(WKPageGetProcessIdentifier(scene.page) == 0 && WKPageGetPageCount(scene.page) == 0 && WKPageGetRenderTreeSize(scene.page) == 0);
    scene.Turn();
    RequireEvents(scene, "");

    WKViewSetPageScaleFactor(scene.view, 2.0);
    WKPageSetCustomBackingScaleFactor(scene.page, 1.5);
    Require(WKPageGetScaleFactor(scene.page) == 2.0 && WKViewGetPageScaleFactor(scene.view) == 2.0);
    scene.Load("<title>  One \n two </title><p>text");
    scene.Add("returned");
    RequireEvents(scene, R"(
. swap wLoad wAct wProg dProg dAct dLoad
returned active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | no frame)");
    scene.Turn();
    scene.Add("settled");
    RequireEvents(scene, R"(
. wSec dSec
start active 'H/a' prov 'H/a' comm - pend - title '' prog 0.10 | frame provisional url - prov 'H/a' title '' type ''
. wNet dNet wCert dCert
commit active 'H/a' prov - comm 'H/a' pend - title '' prog 0.10 | frame committed url 'H/a' prov - title '' type 'text/html'
. wNet dNet
parsed active 'H/a' prov - comm 'H/a' pend - title '' prog 0.10 | frame committed url 'H/a' prov - title '' type 'text/html'
. wProg dProg wLoad dLoad
finish active 'H/a' prov - comm 'H/a' pend - title '' prog 1.00 | frame finished url 'H/a' prov - title '' type 'text/html'
. wTitle dTitle
settled active 'H/a' prov - comm 'H/a' pend - title 'One two' prog 1.00 | frame finished url 'H/a' prov - title 'One two' type 'text/html')");

    const auto* frame = WKPageGetMainFrame(scene.page);
    Require(WKPageGetFocusedFrame(scene.page) == frame && WKFrameGetPage(frame) == scene.page && WKFrameIsMainFrame(frame));
    Require(WKFrameIsDisplayingMarkupDocument(frame));
    Require(WKViewGetPageScaleFactor(scene.view) == 1.0 && WKPageGetScaleFactor(scene.page) == 1.0 && WKPageGetBackingScaleFactor(scene.page) == 1.5);
    Require(WKPageGetProcessIdentifier(scene.page) != 0 && WKPageGetPageCount(scene.page) == 0);
}

void TestPlainPages() {
    constexpr const char* blank = "\nstart\n. wCert dCert\ncommit\nparsed\n. wProg dProg wLoad dLoad\nfinish";
    {
        Scene scene("no address");
        scene.Load("<title>x</title>", nullptr);
        Require(Quoted(Owned(WKPageCopyPendingAPIRequestURL(scene.page)), nullptr) == "'about:blank'");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + blank + "\n. wTitle dTitle");
    }
    {
        Scene scene("plain text", true);
        WKPageLoadPlainTextString(scene.page, Text("<title>not a title</title>").Get());
        scene.Turn();
        scene.TakeEvents();
        scene.Add("settled");
        RequireEvents(scene, "\nsettled active 'about:blank' prov - comm 'about:blank' pend - title '' prog 1.00 | frame finished url 'about:blank' prov - title '' type 'text/plain'");
        Require(!WKFrameIsDisplayingMarkupDocument(WKPageGetMainFrame(scene.page)));
    }
    {
        Scene scene("empty html");
        scene.Load("");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wNet dNet wNet dNet wCert dCert\ncommit\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    for (const auto* address : {"foo", "file:///app0/a"}) {
        Scene scene(address);
        scene.Load("<title>x</title>", address);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + blank + "\n. wTitle dTitle");
    }
    {
        Scene scene("http address");
        scene.Load("<p>x", "http://example.test/a");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    {
        Scene scene("address without slash");
        scene.Load("<p>x", "https://example.test");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wLoad wAct wProg dProg dAct dLoad wProg dProg wLoad wAct wSec dSec dAct dLoad"
            "\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish");
        Require(Quoted(Owned(WKPageCopyActiveURL(scene.page)), nullptr) == "'H/'");
    }
}

void LoadAlternate(const Scene& scene, const char* html, const char* base, const char* unreachable) {
    WKPageLoadAlternateHTMLString(scene.page, Text(html).Get(), Address(base).Get(), Address(unreachable).Get());
}

std::string ItemText(const void* item) {
    if (!item) return "-";
    return Quoted(Owned(WKBackForwardListItemCopyURL(item)), nullptr) + " " + Quoted(Owned(WKBackForwardListItemCopyTitle(item))) + " " + Quoted(Owned(WKBackForwardListItemCopyOriginalURL(item)), nullptr);
}

std::string ListText(const void* page) {
    const auto* list = WKPageGetBackForwardList(page);
    return std::to_string(WKBackForwardListGetBackListCount(list)) + "/" + std::to_string(WKBackForwardListGetForwardListCount(list)) + (WKPageCanGoBack(page) ? " back" : "")
        + (WKPageCanGoForward(page) ? " forward" : "") + " " + ItemText(WKBackForwardListGetCurrentItem(list));
}

std::string UnreachableText(const void* page) {
    return Quoted(Owned(WKFrameCopyUnreachableURL(WKPageGetMainFrame(page))), nullptr);
}

template <Event TEvent>
void APS5_VABI AlternateNavigated(const void* page, const void* navigation, const void*, const void* clientInfo) {
    Require(!navigation);
    SceneOf(clientInfo).Happened(TEvent, page);
}

void APS5_VABI AlternateFailed(const void* page, const void* navigation, const void* error, const void*, const void* clientInfo) {
    Require(!navigation);
    SceneOf(clientInfo).Happened(Fail, page, ErrorText(error));
}

void ListenToAlternateNavigation(Scene& scene) {
    WKPageNavigationClientV3 client{};
    client.base = {3, &scene};
    client.decidePolicyForNavigationAction = &DecidePolicy;
    client.didStartProvisionalNavigation = &AlternateNavigated<Start>;
    client.didCommitNavigation = &AlternateNavigated<Commit>;
    client.didFinishDocumentLoad = &AlternateNavigated<Parsed>;
    client.didFinishNavigation = &AlternateNavigated<Finish>;
    client.didFailProvisionalNavigation = &AlternateFailed;
    WKPageSetPageNavigationClient(scene.page, &client.base);
}

void APS5_VABI ListChanged(const void* page, const void* added, const void* removed, const void* clientInfo) {
    std::string text = " +" + ItemText(added);
    if (removed) {
        Require(WKGetTypeID(removed) == WKArrayGetTypeID() && WKArrayGetSize(removed));
        for (std::uint64_t index = 0; index < WKArrayGetSize(removed); ++index) text += " -" + ItemText(WKArrayGetItemAtIndex(removed, index));
    }
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page);
    scene.Add("list" + text + " now " + ListText(page));
}

template <bool TKeep>
bool APS5_VABI KeepItem(const void* page, const void* item, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page);
    scene.Add("keep " + ItemText(item));
    return TKeep;
}

void ListenToList(Scene& scene, WKPageKeepBackForwardListItemCallback keep = nullptr, bool hasStart = false) {
    ListenToAlternateNavigation(scene);
    WKPageLoaderClientV6 client{};
    client.base = {6, &scene};
    if (hasStart) client.didStartProvisionalLoadForFrame = &FrameLoaded<FrameStart>;
    client.didCommitLoadForFrame = &FrameLoaded<FrameCommit>;
    client.didChangeBackForwardList = &ListChanged;
    client.shouldKeepCurrentBackForwardListItemInList = keep;
    WKPageSetPageLoaderClient(scene.page, &client.base);
}

void TestAlternatePages() {
    {
        Scene scene("alternate page", true);
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, "<title>gone</title>", "https://example.test/base", "HTTPS://Example.test/x%20y#part");
        scene.Add("returned");
        scene.Turn();
        scene.Add("settled");
        RequireEvents(scene, R"(
. swap wLoad wAct wProg dProg dAct dLoad
returned active 'H/x%20y#part' prov - comm - pend 'H/x%20y#part' title '' prog 0.10 | no frame
. wSec dSec
start active 'H/x%20y#part' prov 'H/base' comm - pend - title '' prog 0.10 | frame provisional url - prov 'H/base' title '' type ''
. wNet dNet wCert dCert
commit active 'H/x%20y#part' prov - comm 'H/base' pend - title '' prog 0.10 | frame committed url 'H/base' prov - title '' type 'text/html'
. wNet dNet
parsed active 'H/x%20y#part' prov - comm 'H/base' pend - title '' prog 0.10 | frame committed url 'H/base' prov - title '' type 'text/html'
. wProg dProg wLoad dLoad
finish active 'H/x%20y#part' prov - comm 'H/base' pend - title '' prog 1.00 | frame finished url 'H/base' prov - title '' type 'text/html'
. wTitle dTitle
settled active 'H/x%20y#part' prov - comm 'H/base' pend - title 'gone' prog 1.00 | frame finished url 'H/base' prov - title 'gone' type 'text/html')");
        Require(UnreachableText(scene.page) == "'H/x%20y#part'");
        Require(ListText(scene.page) == "0/0 'H/x%20y#part' 'gone' 'H/x%20y#part'");

        scene.ListenToNavigation();
        scene.Load("<title>found</title>", "https://example.test/found");
        Require(PageText(scene.page).starts_with("active 'H/found' prov - comm 'H/base' pend 'H/found'"));
        Require(UnreachableText(scene.page) == "'H/x%20y#part'");
        scene.Turn();
        Require(PageText(scene.page).starts_with("active 'H/found' prov - comm 'H/found' pend - title 'found'"));
        Require(UnreachableText(scene.page) == "-");
        Require(ListText(scene.page) == "0/0 'H/x%20y#part' 'found' 'H/x%20y#part'");
    }
    {
        Scene scene("alternate page without an address");
        scene.ListenToNavigation(true);
        const auto html = Text("<title>x</title>");
        WKPageLoadAlternateHTMLStringWithUserData(scene.page, html.Get(), Address("https://example.test/a").Get(), nullptr, html.Get());
        RequireEvents(scene, "\n. swap");
        scene.Turn();
        RequireEvents(scene, "\npolicy");
        Require(WKPageGetBackForwardList(scene.page) && ListText(scene.page) == "0/0 -");
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "\n. wProg dProg wLoad wAct wSec dSec dAct dLoad\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle");
        Require(ListText(scene.page) == "0/0 -" && UnreachableText(scene.page) == "-");
    }
    {
        Scene scene("alternate page with an empty address");
        LoadAlternate(scene, "<title>x</title>", "https://example.test/a", "");
        RequireEvents(scene, "\n. swap wLoad wAct wProg dProg dAct dLoad");
        Require(PageText(scene.page) == "active '' prov - comm - pend '' title '' prog 0.10 | no frame");
        scene.Turn();
        Require(scene.TakeEvents().starts_with("\n. wAct wSec dSec dAct\nstart\n"));
        Require(PageText(scene.page).starts_with("active 'H/a' prov - comm 'H/a' pend - title 'x'"));
        Require(ListText(scene.page) == "0/0 -" && UnreachableText(scene.page) == "-");
        LoadAlternate(scene, "", "https://example.test/b", "");
        Require(UnreachableText(scene.page) == "''");
        scene.Turn();
        Require(UnreachableText(scene.page) == "-");
    }
    {
        Scene scene("load after an alternate page without an address");
        scene.ListenToNavigation(true);
        WKPageLoadAlternateHTMLString(scene.page, Text("").Get(), nullptr, nullptr);
        scene.Load("<title>2</title>", "https://example.test/2");
        scene.hooks[Policy] = [](Scene& first) {
            first.hooks[Policy] = [](Scene& second) {
                Require(PageText(second.page).starts_with("active 'H/2' prov - comm - pend 'H/2'"));
                WKFramePolicyListenerUse(second.listener);
            };
        };
        scene.Turn();
        Require(PageText(scene.page).starts_with("active 'H/2' prov - comm 'H/2' pend - title '2'"));
    }
    {
        Scene scene("alternate page that is stopped");
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, "", "https://example.test/1", "https://example.test/x");
        WKPageStopLoading(scene.page);
        scene.Turn();
        Require(PageText(scene.page).starts_with("active 'H/x' prov - comm - pend -") && UnreachableText(scene.page) == "-");
        LoadAlternate(scene, "", "https://example.test/1", "https://example.test/x");
        scene.Turn();
        LoadAlternate(scene, "", "https://example.test/2", "https://example.test/y");
        WKPageStopLoading(scene.page);
        scene.Turn();
        Require(PageText(scene.page).starts_with("active 'H/y' prov - comm 'H/1' pend -") && UnreachableText(scene.page) == "'H/y'");
    }
    {
        Scene scene("alternate pages in a row", true);
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, "<title>1</title>", "https://example.test/1", "https://example.test/x");
        LoadAlternate(scene, "<title>2</title>", "https://example.test/2", "https://example.test/y");
        scene.hooks[Fail] = [](Scene& failed) { Require(UnreachableText(failed.page) == "-"); };
        scene.Turn();
        const auto events = scene.TakeEvents();
        Require(events.find("\nfail 'WebKitErrorDomain' 302 'Load request cancelled' 'H/1' active 'H/y' prov - comm - pend -") != std::string::npos);
        Require(ListText(scene.page) == "0/0 'H/y' '2' 'H/y'");
        Require(PageText(scene.page).starts_with("active 'H/y' prov - comm 'H/2' pend - title '2'"));
    }
    for (const auto version : {0x08000000u, 0x09000000u}) {
        const ProgramOf program(version);
        Scene scene("alternate page out of the start of another");
        ListenToAlternateNavigation(scene);
        std::string starts;
        scene.hooks[Start] = [&starts](Scene& started) {
            LoadAlternate(started, "<title>2</title>", "https://example.test/2", "https://example.test/y");
            started.hooks[Start] = [&starts](Scene& next) { starts = PageText(next.page); };
        };
        LoadAlternate(scene, "<title>1</title>", "https://example.test/1", "https://example.test/x");
        scene.Turn();
        Require(starts.starts_with("active 'H/y' prov 'H/2' comm 'H/1' pend - title '1'"));
        Require(ListText(scene.page) == "1/0 back 'H/y' '2' 'H/y'");
    }
    {
        Scene scene("page of a failed load");
        scene.ListenToNavigation(true);
        scene.hooks[Policy] = [](Scene& at) { WKFramePolicyListenerUse(at.listener); WKPageStopLoading(at.page); };
        scene.hooks[Fail] = [](Scene& failed) {
            ListenToAlternateNavigation(failed);
            LoadAlternate(failed, "<title>error</title>", "https://example.test/error", "https://example.test/1");
            LoadAlternate(failed, "<title>ignored</title>", "https://example.test/ignored", "https://example.test/2");
        };
        scene.Load("<title>1</title>", "https://example.test/1");
        scene.Turn();
        Require(PageText(scene.page).starts_with("active 'H/1' prov - comm 'H/error' pend - title 'error'"));
        Require(ListText(scene.page) == "0/0 'H/1' 'error' 'H/1'");
        LoadAlternate(scene, "<title>3</title>", "https://example.test/3", "https://example.test/3");
        scene.Turn();
        Require(ListText(scene.page) == "1/0 back 'H/3' '3' 'H/3'");
    }
}

void TestBackForwardList() {
    {
        Scene scene("list of alternate pages");
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, "<title>1</title>", "https://example.test/1", "https://example.test/x");
        scene.Turn();
        scene.TakeEvents();
        LoadAlternate(scene, "<p>2", "https://example.test/2", "https://example.test/y");
        scene.stateHooks[CanGoBackWillChange] = [](Scene& changing) { Require(ListText(changing.page) == "1/0 back 'H/y' '' 'H/y'"); };
        scene.Turn();
        RequireEvents(scene, "\n. wLoad wAct wProg dProg dAct dLoad\nstart\n. wNet dNet wBack dBack wTitle wCert dCert dTitle\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish");
        const auto* list = WKPageGetBackForwardList(scene.page);
        Require(ItemText(WKBackForwardListGetBackItem(list)) == "'H/x' '1' 'H/x'");
        WKPageGoForward(scene.page);
        scene.Turn();
        RequireEvents(scene, "");

        const auto* current = WKBackForwardListGetCurrentItem(list);
        LoadAlternate(scene, "<title>3</title>", "https://example.test/y", "https://example.test/z");
        scene.Turn();
        Require(WKBackForwardListGetCurrentItem(list) == current && ListText(scene.page) == "1/0 back 'H/y' '3' 'H/y'");
        scene.TakeEvents();

        WKPageTerminate(scene.page);
        RequireEvents(scene, "\n. wTitle wAct wSec wProg dProg dSec dAct dTitle");
        Require(ListText(scene.page) == "1/0 back 'H/y' '3' 'H/y'");
        const std::string longTitle(1200, 'x');
        LoadAlternate(scene, ("<title>" + longTitle + "</title>").c_str(), "https://example.test/y", "https://example.test/z");
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'" + longTitle.substr(200) + "'");
        Require(ListText(scene.page) == "2/0 back 'H/z' '" + longTitle + "' 'H/z'");
        LoadAlternate(scene, "<title>4</title>", "https://example.test/z", "https://example.test/z");
        scene.Turn();
        Require(ListText(scene.page) == "2/0 back 'H/z' '4' 'H/z'");
        scene.TakeEvents();
        WKBackForwardListClear(list);
        RequireEvents(scene, "\n. wBack dBack");
        Require(ListText(scene.page) == "0/0 'H/z' '4' 'H/z'");
        WKPageClose(scene.page);
        Require(ListText(scene.page) == "0/0 -");
    }
    {
        Scene scene("list callbacks");
        ListenToList(scene);
        LoadAlternate(scene, "<title>1</title>", "https://example.test/1", "https://example.test/x");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec wNet dNet\nlist +'H/x' '' 'H/x' now 0/0 'H/x' '' 'H/x'"
            "\n. wCert dCert\nframe commit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad wTitle dTitle");
        ListenToList(scene, &KeepItem<true>);
        LoadAlternate(scene, "", "https://example.test/2", "https://example.test/y");
        scene.Turn();
        Require(scene.TakeEvents().find("\nkeep 'H/x' '1' 'H/x'\nlist +'H/y' '' 'H/y' now 1/0 back 'H/y' '' 'H/y'\n. wBack dBack ") != std::string::npos);
        ListenToList(scene, &KeepItem<false>);
        LoadAlternate(scene, "", "https://example.test/3", "https://example.test/z");
        scene.Turn();
        Require(scene.TakeEvents().find("\nkeep 'H/y' '' 'H/y'\nlist +'H/z' '' 'H/z' -'H/y' '' 'H/y' now 1/0 back 'H/z' '' 'H/z'") != std::string::npos);
        WKBackForwardListClear(WKPageGetBackForwardList(scene.page));
        RequireEvents(scene, "\nlist +- -'H/x' '1' 'H/x' now 0/0 'H/z' '' 'H/z'\n. wBack dBack");
    }
    {
        Scene scene("list capacity");
        ListenToList(scene);
        for (int index = 0; index < 101; ++index) {
            const auto address = "https://example.test/" + std::to_string(index);
            LoadAlternate(scene, "", address.c_str(), address.c_str());
            RunUntilIdle();
            if (index == 99) Require(ListText(scene.page) == "99/0 back 'H/99' '' 'H/99'");
            if (index < 100) scene.TakeEvents();
        }
        Require(scene.TakeEvents().find("\nlist +'H/100' '' 'H/100' -'H/0' '' 'H/0' now 99/0 back 'H/100' '' 'H/100'") != std::string::npos);
    }
}

bool APS5_VABI CloseAndKeep(const void* page, const void*, const void*) {
    WKPageClose(page);
    return true;
}

void APS5_VABI ClearList(const void* page) { WKBackForwardListClear(WKPageGetBackForwardList(page)); }

bool APS5_VABI ClearAndKeep(const void* page, const void*, const void*) {
    ClearList(page);
    return true;
}

bool APS5_VABI LeaveProcessAndKeep(const void* page, const void*, const void*) {
    WKPageTerminate(page);
    WKPageLoadHTMLString(page, Text("<title>new</title>").Get(), Address("https://example.test/new").Get());
    return true;
}

void TestListOwners() {
    const auto listOf = [](const Scene& scene) { return const_cast<NKWebKit::BackForwardList*>(static_cast<const NKWebKit::BackForwardList*>(WKPageGetBackForwardList(scene.page))); };
    {
        Scene scene("pages ahead in the list");
        ListenToList(scene);
        LoadAlternate(scene, "", "https://example.test/1", "https://example.test/x");
        scene.Turn();
        LoadAlternate(scene, "", "https://example.test/2", "https://example.test/y");
        scene.Turn();
        scene.TakeEvents();
        listOf(scene)->currentIndex = 0;
        LoadAlternate(scene, "", "https://example.test/3", "https://example.test/z");
        scene.Turn();
        Require(scene.TakeEvents().find("\nlist +'H/z' '' 'H/z' -'H/y' '' 'H/y' now 1/0 back 'H/z' '' 'H/z'") != std::string::npos);
    }
    {
        Scene scene("page closed while it is asked about its list");
        ListenToList(scene, &CloseAndKeep);
        LoadAlternate(scene, "", "https://example.test/1", "https://example.test/x");
        scene.Turn();
        scene.TakeEvents();
        LoadAlternate(scene, "", "https://example.test/2", "https://example.test/y");
        scene.Turn();
        Require(scene.TakeEvents().find("\nlist") == std::string::npos);
        Require(ListText(scene.page) == "0/0 -" && listOf(scene)->entries.empty() && !listOf(scene)->currentIndex);
    }
}

void TestSeveralLoads() {
    {
        Scene scene("two loads in a row");
        scene.Load("<title>1</title>", "https://example.test/1");
        scene.Load("<title>2</title>", "https://example.test/2");
        RequireEvents(scene, std::string(kLoadCall) + " wAct dAct");
        scene.Turn();
        RequireEvents(scene, "\n. wLoad wAct wProg dProg dAct dLoad wProg dProg wLoad wAct wSec dSec dAct dLoad"
            "\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle");
        Require(PageText(scene.page) == "active 'H/2' prov - comm 'H/2' pend - title '2' prog 1.00 | frame finished url 'H/2' prov - title '2' type 'text/html'");
    }
    {
        Scene scene("second load after the first", true);
        scene.Load("<title>1</title>", "https://example.test/1");
        scene.Turn();
        scene.TakeEvents();
        scene.Load("<title>2</title>", "https://example.test/2");
        scene.Turn();
        RequireEvents(scene, R"(
. wLoad wAct wProg dProg dAct dLoad
start active 'H/2' prov 'H/2' comm 'H/1' pend - title '1' prog 0.10 | frame provisional url 'H/1' prov 'H/2' title '1' type 'text/html'
. wNet dNet wTitle wCert dCert dTitle
commit active 'H/2' prov - comm 'H/2' pend - title '' prog 0.10 | frame committed url 'H/2' prov - title '' type 'text/html'
. wNet dNet
parsed active 'H/2' prov - comm 'H/2' pend - title '' prog 0.10 | frame committed url 'H/2' prov - title '' type 'text/html'
. wProg dProg wLoad dLoad
finish active 'H/2' prov - comm 'H/2' pend - title '' prog 1.00 | frame finished url 'H/2' prov - title '' type 'text/html'
. wTitle dTitle)");
        scene.Load("<title>2</title>", "https://example.test/2");
        RequireEvents(scene, "\n. wLoad wProg dProg dLoad");
    }
    {
        Scene scene("stopped at once");
        scene.Load("<title>1</title>", "https://example.test/1");
        WKPageStopLoading(scene.page);
        scene.Turn();
        RequireEvents(scene, kLoadCall);
        Require(PageText(scene.page) == "active 'H/1' prov - comm - pend 'H/1' title '' prog 0.10 | frame finished url - prov - title '' type ''");
    }
    {
        Scene scene("load at start");
        scene.hooks[Start] = [](Scene& at) { at.Load("<p>2", "https://example.test/2"); };
        scene.Load("<p>1", "https://example.test/1");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wAct dAct wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\nfinish"
            "\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    {
        Scene scene("stop at start");
        scene.hooks[Start] = [](Scene& at) { WKPageStopLoading(at.page); };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + kLoad);
    }
}

void TestCertificateInfo() {
    {
        Scene scene("certificate information");
        const void* information = nullptr;
        scene.hooks[Start] = [](Scene& at) { Require(!WKFrameGetCertificateInfo(WKPageGetMainFrame(at.page))); };
        scene.stateHooks[CertificateChanged] = [&information](Scene& at) { information = WKFrameGetCertificateInfo(WKPageGetMainFrame(at.page)); };
        scene.Load("<title>1</title>", "https://example.test/1");
        scene.Turn();
        const Owned frame(WKRetain(WKPageGetMainFrame(scene.page)));
        Require(information && WKFrameGetCertificateInfo(frame.Get()) == information);
        Require(WKGetTypeID(information) == WKCertificateInfoGetTypeID() && WKCertificateInfoGetCertificateChainSize(information) == 0);

        const Owned first(WKRetain(information));
        WKPageLoadPlainTextString(scene.page, Text("2").Get());
        scene.Turn();
        information = WKFrameGetCertificateInfo(frame.Get());
        Require(information && information != first.Get());

        scene.TakeEvents();
        WKPageTerminate(scene.page);
        RequireEvents(scene, "\nterminated\n. wAct wProg dProg dAct");
        Require(WKFrameGetCertificateInfo(frame.Get()) == information);
        WKPageClose(scene.page);
        Require(WKFrameGetCertificateInfo(frame.Get()) == information);
    }
    {
        Scene scene("terminate when the certificate changes", true);
        scene.stateHooks[CertificateChanged] = [](Scene& at) {
            at.TakeEvents();
            WKPageTerminate(at.page);
        };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, R"(
terminated active 'H/a' prov - comm 'H/a' pend - title '' prog 0.10 | no frame
commit active 'H/a' prov - comm 'H/a' pend - title '' prog 0.10 | no frame
. wLoad wAct wSec wProg wNet dNet dProg dSec dAct dLoad)");
    }
    {
        Scene scene("close when the certificate changes");
        scene.stateHooks[CertificateChanged] = [](Scene& at) { WKPageClose(at.page); };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wNet dNet wCert dCert");
    }
}

void TestTitles() {
    constexpr std::pair<const char*, const char*> titles[] = {
        {"<title></title>", nullptr},
        {"<title> \n </title>", ""},
        {"<title>a &amp; b &lt;c&gt; &#65; &eacute; &foo &</title>", "a & b <c> A \xc3\xa9 &foo &"},
        {"<title>AT&T &noti &#0; &#x80; &#xD800; &#x110000; &#; &#x; &amp</title>", "AT&T \xc2\xaci \xef\xbf\xbd \xe2\x82\xac \xef\xbf\xbd \xef\xbf\xbd &#; &#x; &"},
        {"<p>a<title>first</title><title>second</title>", "first"},
        {"<title></title><title>second</title>", nullptr},
        {"<title>never closed <b>x</b>", "never closed <b>x</b>"},
        {"<title>a</titles></TITLE >b", "a</titles>"},
        {"<!-- <title>no</title> --><title>yes</title>", "yes"},
        {"<!--><title>yes</title>-->", "yes"},
        {"<!-- a --!><title>yes</title>", "yes"},
        {"<!-- <title>no</title>", nullptr},
        {"<!doctype html><html lang=en><title>yes</title>", "yes"},
        {"<p title='<title>no</title>'><title>yes</title>", "yes"},
        {"<p title=\"<title>no", nullptr},
        {"</p title='<title>no</title>'><title>yes</title>", "yes"},
        {"<style>p { color: red } <title>no</title></style><title>yes</title>", "yes"},
        {"<title>a</title><table><tr><td><title>b</title></table>", "a"},
        {"<table></table><title>a</title><title>b</title>", "a"},
        {"<table><tr><td><table></table></table><title>a</title><title>b</title>", "a"},
        {"</table><title>a</title><title>b</title>", "a"},
        {"<table><title>a</title></table>", "a"},
        {"<table><tr><td><title>a</title></table><title>b</title>", "a"},
        {"<table><tr><td><table><caption><title>a</title></table></table><table><tr><td><title>b</title></table>", "a"},
        {"<table title='</table>'><!--</table>--><tr><td><title>a</title>", "a"},
        {"<title>a</title><table><title>b</title></table>", "a"},
        {"<table><table></table><title>a</title><title>b</title>", "a"},
        {"<table><tr><table><title>a</title></table><title>b</title>", "a"},
        {"<table><title>a</title><tr><title>b</title></table>", "a"},
        {"<table><tr><td><title>a</title><table><title>b</title></table></table>", "a"},
        {"<table><tr><td><title>a</title></table><table><title>b</title></table>", "a"},
        {"<table><tr><td><title>a</title></th><title>b</title></table>", "a"},
        {"<table><tr><td><title>a</title></thead><title>b</title></table>", "a"},
        {"<table><caption><title>a</title></tr><title>b</title></table>", "a"},
        {"<table><tr><td><title>a</title></td><title>b</title><title>c</title></table>", "b"},
        {"<table><caption><title></title><tr><title>b</title></table>", "b"},
        {"<table><caption><title>a</title></caption><title>b</title></table>", "b"},
        {"<table><tr><td><title>a</title><tr><title>b</title></table>", "b"},
        {"<table><tr><td><title>a</title><tbody><title>b</title></table>", "b"},
        {"<table><tr><td><title>a</title><col><title>b</title></table>", "b"},
        {"<table><td><title>a</title></tbody><title>b</title></table>", "b"},
        {"<table><thead><tr><th><title>a</title></thead><title>b</title></table>", "b"},
        {"<table><tr><td><table></table><title>a</title></td><title>b</title></table>", "b"},
        {"<table><tr><td><table><title>a</title></table></td><title>b</title></table>", "b"},
        {"<table><tr><td><table><table><title>a</title></table></td><title>b</title></table>", "b"},
        {"<table><tr><td><table><tr><td><title>a</title></td><title>b</title></table></td><title>c</title></table>", "c"},
        {"a < b <1 </ <title>yes</title>", nullptr},
        {"a < b <1 <title>yes</title>", "yes"},
        {"\xef\xbb\xbf<title>\xc3\xa9</title>", "\xc3\xa9"},
        {"<title>\xf0\x9f\x98\x80 &#x1F600;</title>", "\xf0\x9f\x98\x80 \xf0\x9f\x98\x80"},
    };
    for (const auto& [html, title] : titles) {
        Scene scene(html);
        scene.Load(html);
        scene.Turn();
        const bool changed = scene.TakeEvents().ends_with("\nfinish\n. wTitle dTitle");
        if (changed != (title != nullptr) || Quoted(Owned(WKPageCopyTitle(scene.page))) != "'" + std::string(title ? title : "") + "'")
            ExpectEvents(PageText(scene.page), title ? title : "(no title)", __LINE__);
    }
    {
        std::string html;
        for (int count = 0; count < 2000000; ++count) html += "<!---->";
        std::fputs("libSceNKWebKit page load: nothing after this line means that reading comments takes too long\n", stderr);
        Scene scene("many comments");
        scene.Load((html + "<title>yes</title>").c_str());
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'yes'");
    }
    {
        std::string html = "<meta name=viewport content='";
        for (int count = 0; count < 200000; ++count) html += "width=1 ";
        html += "'><picture>";
        for (int count = 0; count < 200000; ++count) html += "<img>";
        std::fputs("libSceNKWebKit page load: nothing after this line means that a long viewport or many images in a picture take too long\n", stderr);
        Scene scene("a long viewport and many images in a picture");
        scene.Load((html + "</picture><title>yes</title>").c_str());
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'yes'");
    }
    Scene scene("long title");
    scene.Load(("<title>" + std::string(1200, 'x') + "</title>").c_str());
    scene.Turn();
    Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'" + std::string(1000, 'x') + "'");
}

void TestDocumentsThatStop() {
    constexpr std::pair<const char*, const char*> documents[] = {
        {"<title>a</title><script>document.title='b'</script>", "the element script"},
        {"<p>a<IMG src=x>", "the element img"},
        {"<img srcset='x 1x'>", "the element img"},
        {"<picture><source srcset=x><img></picture>", "the element img"},
        {"<picture><source srcset=x><p><picture><source srcset=y></picture></p><img></picture>", "the element img"},
        {"<svg><script>x()</script></svg>", "the element script"},
        {"<script src='' onerror='x()'></script>", "the attribute onerror"},
        {"<svg><image href=x /></svg>", "the element image"},
        {"<svg><image href='#a'/></svg>", "the element image"},
        {"<svg><use xlink:href='x#a' /></svg>", "the element use"},
        {"<svg><feImage href=x /></svg>", "the element feImage"},
        {"<svg><feImage href='#'/></svg>", "the element feImage"},
        {"<svg><feImage xlink:href=''/></svg>", "the element feImage"},
        {"<svg><font-face-uri xlink:href='#f'/></svg>", "the element font-face-uri"},
        {"<svg><font-face-uri href=''/></svg>", "the element font-face-uri"},
        {"<svg><use><set attributeName=href to='x#a'/></use></svg>", "the element set"},
        {"<svg><use><animate attributeName=href from='x#a'/></use></svg>", "the element animate"},
        {"<svg><use><animate attributeName=href by='x#a'/></use></svg>", "the element animate"},
        {"<svg><use><animate attributeName=href values='#a;x#a'/></use></svg>", "the element animate"},
        {"<svg><feImage><set attributeName=href to=''/></feImage></svg>", "the element set"},
        {"<svg><feImage><set attributeName=href to='#'/></feImage></svg>", "the element set"},
        {"<svg xmlns:xlink='http://www.w3.org/1999/xlink'><use><set attributeName=xlink:href to='x#a'/></use></svg>", "the element set"},
        {"<svg xmlns:xlink='http://www.w3.org/1999/xlink'><use><animate attributeName=xlink:href values='x#a;#b'/></use></svg>", "the element animate"},
        {"<svg xmlns:xlink='http://www.w3.org/1999/xlink'><filter><feImage><set attributeName=xlink:href to=x /></feImage></filter></svg>", "the element set"},
        {"<svg><use><set xmlns:xlink='http://www.w3.org/1999/xlink' attributeName=xlink:href to='x#a'/></use></svg>", "the element set"},
        {"<svg xmlns:xlink=x><use xmlns:xlink='http://www.w3.org/1999/xlink'><set attributeName=xlink:href to='x#a'/></use></svg>", "the element set"},
        {"<svg><rect fill='url( \"x#a\")'/></svg>", "the style text url("},
        {"<svg><path clip-path='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path clip-path='\\75rl(x#a)'/></svg>", "the style text url("},
        {"<svg><path cursor='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path filter='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path marker-end='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path marker-mid='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path marker-start='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path mask='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path stroke='url(x#a)'/></svg>", "the style text url("},
        {"<svg><path><animate attributeName=fill by='url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=fill from='url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=fill to='url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=fill values='red;url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=mask values='/*;url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=mask values='\\;url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=cursor values='/*;url(x#a),auto'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=mask values='\";url(x#a);\"'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=mask values='&#x3000;url(x#a)'/></path></svg>", "the style text url("},
        {"<svg><path><animate attributeName=cursor values='red;&#x2003;&#x2028;url(x#a),auto'/></path></svg>", "the style text url("},
        {"<svg><feImage><animate attributeName=href values='#&#11;&#x3000;'/></feImage></svg>", "the element animate"},
        {"<svg><path mask='u\\72l(x#a)'/></svg>", "the style text url("},
        {"<svg><path mask='image-set(\"x\" 1x)'/></svg>", "the style text image-set("},
        {"<svg><path><animate attributeName=mask to='u\\72l(x#a)'/></path></svg>", "the style text url("},
        {"<link rel=stylesheet href=x>", "the element link"},
        {"<link rel='alternate\nStyleSheet' type='text/css; a=b' href=x>", "the element link"},
        {"<link rel=preload href=x as=image>", "the element link"},
        {"<link rel=preload imagesrcset='x 1x' as=image>", "the element link"},
        {"<link rel=prefetch href=x>", "the element link"},
        {"<iframe></iframe>", "the element iframe"},
        {"<frameset><frame></frameset>", "the element frame"},
        {"<object data=x></object>", "the element object"},
        {"<object type=text/plain></object>", "the element object"},
        {"<object classid=x></object>", "the element object"},
        {"<object><param name=src value=x></object>", "the element object"},
        {"<embed src=x>", "the element embed"},
        {"<embed type=x>", "the element embed"},
        {"<video src=x></video>", "the element video"},
        {"<video poster=x></video>", "the element video"},
        {"<audio><source src=x></audio>", "the element audio"},
        {"<video><track kind=metadata default src=x></video>", "the element track"},
        {"<audio><track><track kind='' default src='#a'></audio>", "the element track"},
        {"<input type=IMAGE src=x>", "the element input"},
        {"<html manifest=x>", "the attribute manifest"},
        {"<body onload='x()'>", "the attribute onload"},
        {"<p onanything=x>", "the attribute onanything"},
        {"<body background=x>", "the attribute background"},
        {"<table background=x></table>", "the attribute background"},
        {"<table><colgroup background=x></table>", "the attribute background"},
        {"<table><col background=x></table>", "the attribute background"},
        {"<table><thead background=x></table>", "the attribute background"},
        {"<table><tbody background=x></table>", "the attribute background"},
        {"<table><tfoot background=x></table>", "the attribute background"},
        {"<table><tr background=x></table>", "the attribute background"},
        {"<table><tr><td background=x></table>", "the attribute background"},
        {"<table><tr><th background=x></table>", "the attribute background"},
        {"<meta http-equiv=Refresh content=0>", "the http-equiv refresh"},
        {"<p style='background: URL(x)'>", "the style text url("},
        {"<p style='background: url&#40;x)'>", "the style text url("},
        {"<p style='background: \\75 r\\6c(x)'>", "the style text url("},
        {"<p style='background: url( \"x\" )'>", "the style text url("},
        {"<p style='background: url()'>", "the style text url("},
        {"<p style='background: url(\"\")'>", "the style text url("},
        {"<p style='background: image-set(x)'>", "the style text image-set("},
        {"<p style='background: -webkit-Image-Set(x)'>", "the style text image-set("},
        {"<p style='background: -Apple-image-set(\"x\" 1x)'>", "the style text image-set("},
        {"<style>@import 'x';</style>", "the style text @import"},
        {"<style type=''>@import 'x';</style>", "the style text @import"},
        {"<style type='Text&#15;css'>@import 'x';</style>", "the style text @import"},
        {"<svg><style type='text/css'>@import 'x';</style></svg>", "the style text @import"},
        {"<style>a {} @IMPORT 'x';</style>", "the style text @import"},
        {"<svg><style>a { fill: url(x) }</style></svg>", "the style text url("},
        {"<style>@Font-Face { font-family: a; src: URL(#a) }</style>", "the style text url("},
        {"<p><meta http-equiv=refresh content='0;url=x'><frameset></frameset>", "the http-equiv refresh"},
        {"<div><style>@import 'x';</style></div><frameset></frameset>", "the style text @import"},
        {"<p><link rel=stylesheet href=x><frameset></frameset>", "the element link"},
        {"<b><p><audio src=x></audio></b> <frameset></frameset>", "the element audio"},
        {"<p><svg><image href=x /></svg><frameset></frameset>", "the element image"},
        {"<p><title>a</title></p> <frameset></frameset>", "a title that a frameset removes"},
    };
    for (const auto& [html, reason] : documents) {
        Scene scene(html);
        ExpectEvents(Stopped([&] { scene.Load(html); }), "WKPageLoadHTMLString: a document with " + std::string(reason) + " not implemented", __LINE__);
        scene.Turn();
        RequireEvents(scene, "");
    }
    Scene scene("a frameset that replaces a body");
    scene.Load("<title>x</title><div><p><b> </b><title>y</title><meta name=a content=b><link rel=icon href=x><style>p { color: red }</style><video></video></div><frameset></frameset>");
    scene.Turn();
    Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
}

void TestDocumentsThatNeedNothing() {
    constexpr const char* documents[] = {
        "<svg viewBox='0 0 1 1'><use href='#a'/><rect id=a fill='url(#b)' style='fill: url( \"#b\" )'/><title>no</title></svg>",
        "<svg id='url(x#a)' class='url(x)'><path data-a='url(x)' d='url(x)' marker='url(x)' font-family='url(x)'/><title>url(x)</title></svg>",
        "<p fill='url(x#a)' mask='url(x)' to='url(x)'>a</p>",
        "<p style='quotes: other(\"x\")'>a</p>",
        "<style>@media print { a { fill: url(#b) } }</style>",
        "<svg><feImage/><feImage href='#a'/><feImage href='x#a'/><image href='' xlink:href=x /><image href=' '/><font-face-uri/></svg>",
        "<svg><use><set attributeName=href to='#a'/><animate attributeName=href values='#a; ; #b' dur=x /><set attributeName=xlink:href to='x#a'/><set attributeName=x to=x /></use></svg>",
        "<svg xmlns:xlink=x><use><set attributeName=xlink:href to='x#a'/></use></svg>",
        "<svg xlink='http://www.w3.org/1999/xlink'><use><set attributeName=xlink:href to='x#a'/></use></svg>",
        "<svg xmlns:xlink='http://www.w3.org/1999/xlink'><use xmlns:xlink=''><set attributeName=xlink:href to='x#a'/></use><use><set attributeName=xlink:href to='#a'/><set attributeName=xlink:title to=x /></use></svg>",
        "<html xmlns:xlink='http://www.w3.org/1999/xlink'><svg><use><set attributeName=xlink:href to='x#a'/></use></svg>",
        "<table background=' '><caption background=x></caption><tr><td></table><hr background=x>",
        "<math><mi>&alpha;</mi></math>",
        "<img><img src=' '><img alt=x><picture><img><source srcset=x></picture><p><source srcset=x><img></p>",
        "<picture><source srcset=x><p><img></p></picture><picture><source><source srcset=' '><img></picture>",
        "<link href=x><link rel=stylesheet><link rel=stylesheet href=' '><link rel=stylesheet disabled href=x><link rel=stylesheet type=text/plain href=x><link rel=stylesheet type='' href=x>",
        "<link rel=icon href=x><link rel='shortcut icon' href=x><link rel=canonical href=x><link rel=alternate href=x><link rel=dns-prefetch href=x>",
        "<script type=text/template><img src=x></script><script></script><noscript><img src=x></noscript>",
        "<template><img src=x><script>x()</script><p onclick=x><title>no</title></template>",
        "<svg><path d='\\' data-a='u\\72l(x)' font-family='\\61 image-set('/><text to=a>\\</text></svg><style>@font-face { src: local(a) }</style>",
        "<style>/* @font-face */ a { fill: url(#a) } b { content: '@font-face'; mask: url( '#a' ) }</style>",
        "<video><track default src=x><track kind=Captions default src=x><track kind=forced default src=x><track kind=subtitles default src=x></video>",
        "<video><track kind=metadata src=x><track kind=metadata default src=' '><p><track kind=metadata default src=x></p></video><track kind=metadata default src=x>",
        "<object></object><embed><video></video><audio><p></audio><body background=''>",
        "<svg><style type='Text/css'>@import 'x';</style><style type='text&#15;css'>@import 'x';</style></svg>",
        "<style type=text/other>@import 'x';</style><p style='color: red' title='url(x)' none=onload>",
        "<style>/* url(x) @import 'x'; image-set( */ a::before { content: 'url(x) @import'; color: \\72 ed }</style>",
        "<style>a { b: url(#x) url( '#x' ) url(\\23 x) url(x y) url('x\n'); c: xurl(x) url image-set importurl(x) }</style>",
        "<style>import 'x'; @media print { @important 'x'; }</style><p style='width: 50%\\9; content: \"\\201c\"'>",
        "<meta http-equiv=refresh><meta http-equiv=content-security-policy content=x><meta http-equiv=set-cookie content=x>",
        "<input><button></button><select><option>a</select><textarea></textarea>",
        "<form><input type=hidden><p></form>",
        "<form><input></form>",
        "<form action=x method=post><input autofocus required><input type=password><button>a</button><select><option>b</select><textarea>c</textarea></form>",
        "<select></select><form id=a></form><input form=a>",
    };
    for (const auto* html : documents) {
        Scene scene(html);
        scene.Load((std::string(html) + "<title>yes</title>").c_str());
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + kLoad);
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'yes'");
    }
}

void TestNeedsThatDifferByVersion() {
    constexpr std::uint32_t none = 0, webKit610 = 0x05500000, webKit613 = 0x08600000, webKit616 = 0x09000000;
    struct Document {
        const char* html;
        std::uint32_t version;
        const char* reason;
    };
    constexpr Document documents[] = {
        {"<div><template shadowrootmode=Open><img src=x></template></div>", webKit616, "the attribute shadowrootmode"},
        {"<p><template id=a shadowrootmode=closed></template></p>", webKit616, "the attribute shadowrootmode"},
        {"<div shadowrootmode=open><template shadowrootmode=x></template><template title=open></template></div>", none, nullptr},
        {"<head><template shadowrootmode=open><img src=x></template></head><table><template shadowrootmode=open></template></table>", none, nullptr},
        {"<a-b><template shadowrootmode=open></template></a-b>", webKit616, "the attribute shadowrootmode"},
        {"<link rel=ModulePreload href=x>", webKit616, "the element link"},
        {"<link rel=modulepreload as=IMAGE href=x>", webKit616, "the element link"},
        {"<link rel=modulepreload as=font href=x><link rel=modulepreload as=image href=x><link rel=modulepreload as=style href=x><link rel=modulepreload as=track href=x><link rel=modulepreload as=Fetch href=x>", none, nullptr},
        {"<link rel=modulepreload><link rel='modulepreload ' href=x>", none, nullptr},
        {"<video src></video>", webKit613, "the element video"},
        {"<audio src=' '></audio>", webKit613, "the element audio"},
        {"<template><video src=''></video></template><svg><audio src=''/></svg>", none, nullptr},
        {"<p style='background: url(#a)'>", webKit610, "the style text url("},
        {"<style>p { background: url( '#a' ) }</style>", webKit610, "the style text url("},
        {"<svg><path cursor='url(#a), auto'/></svg>", webKit610, "the style text url("},
        {"<svg><path><set attributeName=cursor to='url(#a), auto'/></path></svg>", webKit610, "the style text url("},
        {"<svg><path fill='url(#a)' mask='url(#a)'/></svg>", none, nullptr},
        {"<svg><path><animate attributeName=cursor values='/*;url(#a),auto'/></path></svg>", webKit610, "the style text url("},
        {"<style>a { b: u+furl(/*) } body { background: url(/z) }</style>", webKit610, "the style text url("},
        {"<style>a { b: U+furl(a\") } body { background: url(/z) }</style>", webKit610, "the style text url("},
        {"<p style='b: u+furl(/*); background: url(/z)'>", webKit610, "the style text url("},
        {"<form action=x><input type=hidden></form>", none, nullptr},
    };
    for (const auto version : {webKit610, webKit613, webKit616}) {
        const ProgramOf program(version);
        for (const auto& document : documents) {
            Scene scene(document.html);
            const auto load = [&] { scene.Load((std::string(document.html) + "<title>yes</title>").c_str()); };
            if (version == document.version) {
                ExpectEvents(Stopped(load), "WKPageLoadHTMLString: a document with " + std::string(document.reason) + " not implemented", __LINE__);
                continue;
            }
            load();
            scene.Turn();
            Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'yes'");
        }
    }
    const ProgramOf program(webKit616);
    for (const std::string host : {"article", "aside", "blockquote", "body", "div", "footer", "h1", "h2", "h3", "h4", "h5", "h6", "header", "main", "nav", "p", "section", "span"}) {
        Scene scene(host.c_str());
        const auto html = "<" + host + "><template shadowrootmode=open></template>";
        ExpectEvents(Stopped([&] { scene.Load(html.c_str()); }), "WKPageLoadHTMLString: a document with the attribute shadowrootmode not implemented", __LINE__);
    }
    for (const std::string parent : {"a", "address", "b", "button", "figure", "form", "li", "td", "template", "ul"}) {
        Scene scene(parent.c_str());
        scene.Load(("<title>yes</title><table><tr><td><" + parent + "><template shadowrootmode=open></template>").c_str());
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'yes'");
    }
}

void TestFormControlsOutsideWebKit613() {
    for (const std::uint32_t version : {0x05500000, 0x09000000}) {
        const ProgramOf program(version);
        for (const auto* html : {"<form><input></form>", "<form><button></button></form>", "<form><textarea></textarea></form>", "<select></select><form></form>"}) {
            Scene scene(html);
            ExpectEvents(Stopped([&] { scene.Load(html); }), "WKPageLoadHTMLString: a document with the element form not implemented", __LINE__);
        }
    }
}

std::string EventsOfParsing(Scene& scene) {
    scene.hooks[Commit] = [](Scene& at) { at.TakeEvents(); };
    scene.Turn();
    const auto events = scene.TakeEvents();
    return events.substr(0, events.find("\nparsed"));
}

void TestInsecureFormActions() {
    constexpr const char* https = "https://example.test/a";
    enum Security { Secure, Insecure, Uncertain };
    struct Form {
        const char* html;
        const char* address;
        Security security;
    };
    constexpr Form forms[] = {
        {"<form action=http://a.test/></form>", https, Insecure},
        {"<form action='\t\n HTTP://a.test/x '><input></form>", https, Insecure},
        {"<table><form action=http://a.test/><tr></table>", https, Insecure},
        {"<form action=mailto:a@b.test></form>", https, Insecure},
        {"<form action=ws://a.test/></form>", https, Insecure},
        {"<form action=xhttps://a.test/></form>", https, Insecure},
        {"<form action=file:///a></form>", https, Insecure},
        {"<form action=blob:http://a.test/1></form>", https, Uncertain},
        {"<base href=http://a.test/><form action=x></form>", https, Insecure},
        {"<base href=http://a.test/><form action='?'></form>", https, Insecure},
        {"<meta http-equiv=content-security-policy content=x><base href=https://a.test/><form action=x></form>", https, Secure},
        {"<meta http-equiv=content-security-policy content=x><base href=http://a.test/><form action=x></form>", https, Insecure},
        {"<meta http-equiv=content-security-policy content=\"base-uri 'none'\"><base href=http://a.test/><form action=x></form>", https, Secure},
        {"<meta http-equiv=content-security-policy content=\"base-uri 'self'\"><base href=http://a.test/><form action=x></form>", "blob:https://example.test/1", Uncertain},
        {"<base href=http://a.test/><form action=//b.test/x></form>", https, Insecure},
        {"<form action=http://a.test/></form>", "blob:https://example.test/1", Uncertain},
        {"<form action=http://a.test/></form>", "HTTPS://example.test:1234", Insecure},
        {"<form action=http://a.test/></form><form action=x></form>", https, Insecure},
        {"<form action=http://localhost/></form>", https, Insecure},
        {"<form action=http://127.0.0.1/></form>", https, Insecure},
        {"<form action=https://a.test/></form>", "blob:https://example.test/1", Secure},
        {"<form action=http://a.test/></form>", "http://example.test/a", Secure},
        {"<meta http-equiv=content-security-policy content=x><base href=http://a.test/><form action=x></form>", "http://example.test/a", Secure},
        {"<form action=http://a.test/></form>", "file:///a", Secure},
        {"<form action=http://a.test/></form>", "x", Secure},
        {"<form action=http://a.test/></form>", "https://a b/", Secure},
        {"<form action=http://a.test/></form>", nullptr, Secure},
        {"<form action=https://a.test/></form><form action=x><input></form><form action=//a.test/></form>", https, Secure},
        {"<form action=about:blank></form><form action=data:,x></form><form action=wss://a.test/></form>", https, Secure},
        {"<form action=' JavaScript:x()'></form><form action=http://></form><form action='http://a b/'></form>", https, Secure},
        {"<form action></form><form action=' \t'></form><form></form>", https, Secure},
        {"<base href=http://a.test/><form></form><form action=' '></form><form action=https:x></form>", https, Secure},
        {"<form action=x></form><base href=http://a.test/>", https, Secure},
        {"<base href=http://a.test/><form action=https://b.test/></form>", https, Secure},
        {"<meta http-equiv=content-security-policy content=x><form action=x></form>", https, Secure},
        {"<template><form action=http://a.test/></form></template>", https, Secure},
        {"<form><form action=http://a.test/></form></form>", https, Secure},
        {"<svg><form action=http://a.test/></form></svg><div action=http://a.test/></div>", https, Secure},
        {"<form data-action=http://a.test/><button formaction=http://a.test/></button><input type=submit formaction=http://a.test/></form>", https, Secure},
    };
    for (const std::uint32_t version : {0x05500000, 0x08600000, 0x09000000}) {
        const ProgramOf program(version);
        for (const auto& form : forms) {
            const bool hasControl = std::string_view(form.html).find("<input") != std::string_view::npos;
            if (hasControl && version != 0x08600000) continue;
            Scene scene(form.html);
            const auto load = [&] { scene.Load((std::string(form.html) + "<title>yes</title>").c_str(), form.address); };
            if (form.security == Uncertain) {
                ExpectEvents(Stopped(load), "WKPageLoadHTMLString: a document with a form action that may be insecure not implemented", __LINE__);
                continue;
            }
            load();
            const std::string_view address(form.address ? form.address : "");
            const bool usesNetwork = (address.starts_with("http") || address.starts_with("HTTPS")) && address.find(' ') == std::string_view::npos;
            const std::string states = std::string(form.security == Insecure ? " wSec dSec" : "") + (version == 0x05500000 ? " wTitle dTitle" : "") + (usesNetwork ? " wNet dNet" : "");
            ExpectEvents(EventsOfParsing(scene), states.empty() ? states : "\n." + states, __LINE__);
            Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'yes'");
        }
    }
}

void TestPreferencesDecideWhatStops() {
    constexpr const char* scripts = "<body onload=x><script>x()</script><noscript><title>off</title></noscript><title>on</title>";
    constexpr const char* refresh = "<meta http-equiv=refresh content=0><title>x</title>";
    const auto preferencesOf = [](const Scene& scene) { return WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)); };
    {
        Scene scene("scripts switched off");
        WKPreferencesSetJavaScriptEnabled(preferencesOf(scene), false);
        scene.Load(scripts);
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'off'");
        WKPreferencesSetJavaScriptEnabled(preferencesOf(scene), true);
        ExpectEvents(Stopped([&] { scene.Load(scripts); }), "WKPageLoadHTMLString: a document with the element script not implemented", __LINE__);
    }
    {
        Scene scene("scripts switched on before the commit");
        WKPreferencesSetJavaScriptEnabled(preferencesOf(scene), false);
        scene.Load(scripts);
        WKPreferencesSetJavaScriptEnabled(preferencesOf(scene), true);
        ExpectEvents(Stopped([&] { scene.Turn(); }), "NKWebKit page load: a document with the element script not implemented", __LINE__);
    }
    {
        Scene scene("scripts switched off before the commit");
        scene.Load("<noscript><title>off</title></noscript><title>on</title>");
        WKPreferencesSetJavaScriptEnabled(preferencesOf(scene), false);
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'off'");
    }
    Scene scene("http-equiv switched off");
    WKPreferencesSetHTTPEquivEnabled(preferencesOf(scene), false);
    scene.Load(refresh);
    scene.Turn();
    Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
    WKPreferencesSetHTTPEquivEnabled(preferencesOf(scene), true);
    ExpectEvents(Stopped([&] { scene.Load(refresh); }), "WKPageLoadHTMLString: a document with the http-equiv refresh not implemented", __LINE__);
}

void LoadBytes(const Scene& scene, std::string_view bytes, const char* type, const char* encoding) {
    const Owned data(WKDataCreate(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
    const Owned encodingName(encoding ? WKStringCreateWithUTF8CString(encoding) : nullptr);
    WKPageLoadData(scene.page, data.Get(), Text(type).Get(), encodingName.Get(), Address("https://example.test/a").Get());
}

void TestData() {
    constexpr std::pair<std::string_view, const char*> documents[] = {
        {"<title>\xc3\xa9</title>"sv, "utf-8"},
        {"\xef\xbb\xbf<title>\xc3\xa9</title>"sv, nullptr},
        {"<title>\xe9</title>"sv, "ISO-8859-1"},
        {"<title>\xe9</title>"sv, "cp819"},
        {"<title>\xc3\xa9</title>"sv, "Unicode-1-1-UTF-8"},
        {"<\0t\0i\0t\0l\0e\0>\0\xe9\0"sv, "ucs-2"},
        {"\0<\0t\0i\0t\0l\0e\0>\0\xe9"sv, "unicodeFFFE"},
        {"<\0?\0x\0>\0<\0t\0i\0t\0l\0e\0>\0\xe9\0"sv, nullptr},
        {"\0<\0?\0x\0>\0<\0t\0i\0t\0l\0e\0>\0\xe9"sv, nullptr},
        {"\xff\xfe<\0t\0i\0t\0l\0e\0>\0\xe9\0"sv, "utf-8"},
        {"\0<\0t\0i\0t\0l\0e\0>\0\xe9"sv, "utf-16be"},
        {"<title>&eacute;</title>"sv, nullptr},
        {"<title>\xe9</title>"sv, nullptr},
        {"<title>\xe9</title>"sv, "windows-1252"},
    };
    for (const auto& [bytes, encoding] : documents) {
        Scene scene("data");
        LoadBytes(scene, bytes, "text/html", encoding);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + kLoad);
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'\xc3\xa9'");
    }
    constexpr std::tuple<std::string_view, const char*, const char*> brokenTexts[] = {
        {"<title>a\xff\xc3</title>"sv, "utf-8", "a\xef\xbf\xbd\xef\xbf\xbd"},
        {"<title>\x80\x81\x9f</title>"sv, nullptr, "\xe2\x82\xac\xc2\x81\xc5\xb8"},
        {"<\0t\0i\0t\0l\0e\0>\0\0\xdc\x3d\xd8"sv, "utf-16", "\xef\xbf\xbd\xef\xbf\xbd"},
    };
    for (const auto& [bytes, encoding, title] : brokenTexts) {
        Scene scene("bytes that the encoding does not have");
        LoadBytes(scene, bytes, "text/html", encoding);
        scene.Turn();
        ExpectEvents(Quoted(Owned(WKPageCopyTitle(scene.page))), "'" + std::string(title) + "'", __LINE__);
    }
    for (const auto* encoding : {"utf-8", "utf-16", "latin1", static_cast<const char*>(nullptr)}) {
        Scene scene("empty data");
        LoadBytes(scene, {}, "text/html", encoding);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wNet dNet wNet dNet wCert dCert\ncommit\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    for (const auto bytes : {"\xef\xbb\xbf"sv, "\xff\xfe"sv}) {
        Scene scene("only a byte order mark");
        LoadBytes(scene, bytes, "text/html", nullptr);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    {
        Scene scene("a surrogate and a byte at the end");
        LoadBytes(scene, "<\0t\0i\0t\0l\0e\0>\0a\0\x3d\xd8\x01"sv, "text/html", "utf-16");
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'a\xef\xbf\xbd'");
    }
    for (const auto& [type, isMarkup] : {std::pair{"Text/HTML", true}, std::pair{"TEXT/Plain", false}, std::pair{"text\017html", true}, std::pair{"text\017Plain", false}}) {
        Scene scene("MIME type in other letters");
        LoadBytes(scene, "<title>x</title>", type, "utf-8");
        scene.Turn();
        const auto* frame = WKPageGetMainFrame(scene.page);
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == (isMarkup ? "'x'" : "''"));
        Require(Quoted(Owned(WKFrameCopyMIMEType(frame))) == "'" + std::string(type) + "'" && !WKFrameIsDisplayingMarkupDocument(frame));
    }
    for (const auto& [bytes, encoding] : {std::pair{"\x82\xa0"sv, "shift_jis"}, std::pair{"\xff\xc3"sv, "utf-8"}, std::pair{"caf\xe9"sv, static_cast<const char*>(nullptr)}}) {
        Scene scene("plain text in any encoding");
        LoadBytes(scene, bytes, "text/plain", encoding);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    Scene scene("data that stops");
    Require(Stopped([&] { LoadBytes(scene, "<p>", "text/html", "shift_jis"); }) == "WKPageLoadData: the encoding \"shift_jis\" not implemented");
    Require(Stopped([&] { LoadBytes(scene, "x", "image/png", nullptr); }) == "WKPageLoadData: the MIME type \"image/png\" not implemented");
    Require(Faults([&] { WKPageLoadData(scene.page, nullptr, Text("text/html").Get(), nullptr, nullptr); }));
    RequireEvents(scene, "");
}

void TestDeclaredEncodings() {
    const std::string longText(1024, 'x');
    const std::pair<std::string, const char*> documents[] = {
        {"<meta charset=shift_jis>", "shift_jis"},
        {"<meta charset=' EUC-JP '>", "EUC-JP"},
        {"<META HTTP-EQUIV=Content-Type CONTENT='text/html; charset=Big5'>", "Big5"},
        {"<meta http-equiv='content&#13;Type' content='charset=gbk'>", "gbk"},
        {"<meta content='charset; charset = \"koi8-r\"' http-equiv=content-type>", "koi8-r"},
        {"<meta http-equiv=content-type content=x content='charset=gbk'>", "gbk"},
        {"<body>" + longText.substr(7) + "<meta charset=gbk>", "gbk"},
        {"<head>" + longText + "<meta charset=gbk>", "gbk"},
        {"<meta charset=''><meta charset=gbk>", "gbk"},
        {"<?xml version='1.0' encoding=\"iso-2022-jp\"?><p>", "iso-2022-jp"},
        {"<meta http-equiv=content-type content='text/html; charset&#61;gbk'>", "gbk"},
        {"<meta charset=UTF-8><meta charset=gbk>", nullptr},
        {"<meta http-equiv=content-type content='charset=gbk' content=x>", nullptr},
        {"<meta content='charset=gbk'>", nullptr},
        {"<body>" + longText.substr(6) + "<meta charset=gbk>", nullptr},
        {"<meta charset=utf-16>", nullptr},
        {"<body>" + longText + "<meta charset=gbk>", nullptr},
        {"<p>" + longText + "</p><meta charset=gbk>", nullptr},
        {"<!-- <meta charset=gbk> --><title><meta charset=gbk></title>", nullptr},
        {"<meta name=description content='charset=gbk &amp;'>", nullptr},
        {"<meta http-equiv=content-type content='text/html; charset='>", nullptr},
        {"<?xml version='1.0'?><p encoding='gbk'>", nullptr},
        {"<?xml version='1.0' encoding=''?>", nullptr},
        {" <?xml version='1.0' encoding='gbk'?>", nullptr},
    };
    for (const auto& [html, encoding] : documents) {
        Scene scene(html.c_str());
        const auto load = [&] { LoadBytes(scene, html, "text/html", nullptr); };
        if (encoding) {
            ExpectEvents(Stopped(load), "WKPageLoadData: the encoding \"" + std::string(encoding) + "\" not implemented", __LINE__);
        } else {
            load();
            scene.Turn();
            Require(scene.TakeEvents().find("\nfinish") != std::string::npos);
        }
        LoadBytes(scene, html, "text/html", "utf-8");
        scene.Turn();
    }
}

void TestDefaultEncoding() {
    const auto run = [](const char* defaultEncoding, bool usesDetector, const char* html, const char* encoding) {
        Scene scene("default encoding");
        const auto* preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
        WKPreferencesSetDefaultTextEncodingName(preferences, Text(defaultEncoding).Get());
        WKPreferencesSetEncodingDetectorEnabled(preferences, usesDetector);
        LoadBytes(scene, html, "text/html", encoding);
        try {
            scene.Turn();
        } catch (const std::runtime_error& error) {
            return std::string(error.what());
        }
        return Quoted(Owned(WKPageCopyTitle(scene.page)));
    };
    Require(run("shift_jis", false, "<title>x</title>", nullptr) == "NKWebKit page load: the encoding \"shift_jis\" not implemented");
    Require(run("utf-16", false, "<title>x</title>", nullptr) == "NKWebKit page load: the encoding \"utf-16\" not implemented");
    Require(run("latin1", true, "<title>x</title>", nullptr) == "NKWebKit page load: the encoding detector not implemented");
    Require(run("utf-8", false, "<title>x</title>", nullptr) == "'x'");
    Require(run("", false, "<title>x</title>", nullptr) == "'x'");
    Require(run("shift_jis", true, "<title>x</title>", "utf-8") == "'x'");
    Require(run("shift_jis", true, "<meta charset=utf-8><title>x</title>", nullptr) == "'x'");

    Scene scene("new preferences of the page group");
    const Owned preferences(WKPreferencesCreate());
    WKPreferencesSetDefaultTextEncodingName(preferences.Get(), Text("shift_jis").Get());
    WKPageGroupSetPreferences(WKPageGetPageGroup(scene.page), preferences.Get());
    LoadBytes(scene, "<title>x</title>", "text/html", nullptr);
    Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: the encoding \"shift_jis\" not implemented");
}

void TestPolicy() {
    const auto open = [](Scene& scene, Scene::Hook hook, const char* address = "https://example.test/a") {
        scene.ListenToNavigation(true);
        scene.hooks[Policy] = std::move(hook);
        scene.Load("<title>x</title>", address);
    };
    const auto use = [](Scene& scene) { WKFramePolicyListenerUse(scene.listener); };
    const auto wait = [](Scene&) {};
    const std::string ignored = "\n. wLoad wAct wProg dProg dAct dLoad";
    const std::string failed = "\n. wNet dNet wNet dNet wLoad wAct wSec dSec dAct dLoad\nfail 'WebKitErrorDomain' 302 'Load request cancelled' 'H/a'\n. wProg dProg";
    {
        Scene scene("policy use", true);
        open(scene, use);
        Require(!scene.listener);
        scene.Turn();
        Require(scene.TakeEvents().starts_with(std::string(kLoadCall) + "\npolicy active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | frame finished url - prov - title '' type ''\n. wSec dSec\nstart"));
    }
    {
        Scene scene("policy ignore");
        open(scene, [](Scene& at) { WKFramePolicyListenerIgnore(at.listener); at.Add("answered"); });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\nanswered" + ignored);
        Require(PageText(scene.page) == "active - prov - comm - pend - title '' prog 0.00 | frame finished url - prov - title '' type ''");
    }
    {
        Scene scene("policy later");
        open(scene, wait);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy");
        WKFramePolicyListenerUse(scene.listener);
        WKFramePolicyListenerIgnore(scene.listener);
        RequireEvents(scene, "");
        scene.Turn();
        RequireEvents(scene, kLoad);
    }
    {
        Scene scene("policy later, ignored");
        open(scene, wait);
        scene.Turn();
        scene.TakeEvents();
        WKFramePolicyListenerIgnore(scene.listener);
        RequireEvents(scene, ignored);
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        Scene scene("policy later, after a new load");
        open(scene, wait, "https://example.test/1");
        scene.Turn();
        const Owned first(WKRetain(scene.listener));
        scene.TakeEvents();
        scene.Load("<title>x</title>", "https://example.test/2");
        scene.Turn();
        RequireEvents(scene, "\n. wAct dAct\npolicy");
        WKFramePolicyListenerUse(first.Get());
        scene.Turn();
        RequireEvents(scene, "");
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, kLoad);
    }
    {
        Scene scene("policy later, stopped before");
        open(scene, wait);
        scene.Turn();
        scene.TakeEvents();
        WKPageStopLoading(scene.page);
        scene.Turn();
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "");
        Require(Quoted(Owned(WKPageCopyPendingAPIRequestURL(scene.page)), nullptr) == "'H/a'");
    }
    {
        Scene scene("stop the frame before the answer");
        open(scene, wait);
        scene.Turn();
        scene.TakeEvents();
        WKFrameStopLoading(WKPageGetMainFrame(scene.page));
        scene.Turn();
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        Scene scene("stop the frame after use");
        const void* frame = nullptr;
        open(scene, [&frame](Scene& at) {
            frame = WKRetain(WKPageGetMainFrame(at.page));
            WKFramePolicyListenerUse(at.listener);
            WKFrameStopLoading(frame);
        });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\n. wSec dSec\nstart" + failed);
        const Owned old(frame);
        WKPageTerminate(scene.page);
        scene.TakeEvents();
        open(scene, [&old](Scene& at) {
            WKFramePolicyListenerUse(at.listener);
            WKFrameStopLoading(old.Get());
        });
        scene.Turn();
        Require(scene.TakeEvents().ends_with("\nfinish\n. wTitle dTitle"));
        WKPageClose(scene.page);
        WKFrameStopLoading(old.Get());
    }
    {
        Scene scene("stop after use");
        open(scene, [](Scene& at) { WKFramePolicyListenerUse(at.listener); WKPageStopLoading(at.page); });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\n. wSec dSec\nstart" + failed);
        Require(PageText(scene.page) == "active - prov - comm - pend - title '' prog 1.00 | frame finished url - prov - title '' type ''");
    }
    {
        Scene scene("load after use");
        open(scene, [](Scene& at) {
            WKFramePolicyListenerUse(at.listener);
            at.hooks[Policy] = [](Scene& next) { WKFramePolicyListenerUse(next.listener); };
            at.Load("<title>x</title>", "https://example.test/2");
        });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\n. wAct dAct wAct wSec dSec dAct\nstart" + failed
            + "\npolicy\n. wProg dProg wLoad wAct wSec dSec dAct dLoad\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle");
    }
    {
        Scene scene("policy answers that stop");
        open(scene, wait);
        scene.Turn();
        Require(Stopped([&] { WKFramePolicyListenerDownload(scene.listener); }) == "WKFramePolicyListenerDownload: a page load not implemented");
        scene.Load("<p>x");
        scene.Turn();
        Require(Stopped([&] { WKFramePolicyListenerUseInNewProcess(scene.listener); }) == "WKFramePolicyListenerUseInNewProcess: a page load not implemented");
    }
}

struct PolicyScene : Scene {
    using Scene::Scene;

    void Asked(const char* name, const void* pageRef, const void* frame, std::uint32_t type, std::uint32_t modifiers, std::int32_t button, const void* originatingFrame, const void* originalRequest, const void* request, const void* asked) {
        Require(pageRef == page && frame && frame == WKPageGetMainFrame(page) && type == navigationType && modifiers == 0 && button == -2);
        Require(WKGetTypeID(asked) == WKFramePolicyListenerGetTypeID() && request != originalRequest);
        if (listener) WKRelease(listener);
        listener = WKRetain(asked);
        const auto text = [](const void* ref) {
            const Owned url(WKURLRequestCopyURL(ref));
            Require(Quoted(Owned(WKURLRequestCopyHTTPMethod(ref))) == "'GET'");
            Require(Quoted(Owned(WKURLRequestCopyFirstPartyForCookies(ref)), nullptr) == Quoted(Owned(WKRetain(url.Get())), nullptr));
            return Quoted(Owned(WKRetain(url.Get())), nullptr);
        };
        Add(std::string(name) + " " + text(request) + (originalRequest ? " original " + text(originalRequest) : "") + (originatingFrame ? originatingFrame == frame ? " same frame" : " other frame" : ""));
        if (const auto hook = std::exchange(hooks[Policy], nullptr)) hook(*this);
        else WKFramePolicyListenerUse(listener);
    }

    void ListenToPolicy(int version, bool hasV0, bool hasV1, bool hasV2, bool hasUnable = true);

    std::uint32_t navigationType = 5;
};

PolicyScene& PolicySceneOf(const void* clientInfo) { return *const_cast<PolicyScene*>(static_cast<const PolicyScene*>(clientInfo)); }

void APS5_VABI DecideV0(const void* page, const void* frame, std::uint32_t type, std::uint32_t modifiers, std::int32_t button, const void* request, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    PolicySceneOf(clientInfo).Asked("v0", page, frame, type, modifiers, button, nullptr, nullptr, request, listener);
}

void APS5_VABI DecideV1(const void* page, const void* frame, std::uint32_t type, std::uint32_t modifiers, std::int32_t button, const void* originatingFrame, const void* request, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    PolicySceneOf(clientInfo).Asked("v1", page, frame, type, modifiers, button, originatingFrame, nullptr, request, listener);
}

void APS5_VABI DecideV2(const void* page, const void* frame, std::uint32_t type, std::uint32_t modifiers, std::int32_t button, const void* originatingFrame, const void* originalRequest, const void* request, const void* listener, const void* userData, const void* clientInfo) {
    Require(!userData);
    PolicySceneOf(clientInfo).Asked("v2", page, frame, type, modifiers, button, originatingFrame, originalRequest, request, listener);
}

void APS5_VABI UnusedResponseV0(const void*, const void*, const void*, const void*, const void*, const void*, const void*) { std::abort(); }
void APS5_VABI UnusedResponseV1(const void*, const void*, const void*, const void*, bool, const void*, const void*, const void*) { std::abort(); }

void PolicyScene::ListenToPolicy(int version, bool hasV0, bool hasV1, bool hasV2, bool hasUnable) {
    WKPagePolicyClientV2 client{};
    client.base = {version, this};
    client.decidePolicyForNewWindowAction = &Unused;
    client.decidePolicyForResponse_deprecatedForUseWithV0 = &UnusedResponseV0;
    client.decidePolicyForResponse = &UnusedResponseV1;
    if (hasUnable) client.unableToImplementPolicy = &Unused;
    if (hasV0) client.decidePolicyForNavigationAction_deprecatedForUseWithV0 = &DecideV0;
    if (hasV1) client.decidePolicyForNavigationAction_deprecatedForUseWithV1 = &DecideV1;
    if (hasV2) client.decidePolicyForNavigationAction = &DecideV2;
    WKPageSetPagePolicyClient(page, &client.base);
}

void TestPolicyClient() {
    const auto question = [](PolicyScene& scene) {
        scene.TakeEvents();
        scene.Load("<p>x", "https://example.test/a b");
        scene.Turn();
        const auto events = scene.TakeEvents();
        const auto start = events.find("\nv"), end = events.find("\n. ", start);
        Require(events.ends_with("finish") && events.find("policy") == std::string::npos);
        return start == std::string::npos ? "not asked" : events.substr(start + 1, end - start - 1);
    };
    {
        PolicyScene scene("policy client versions");
        scene.ListenToNavigation(true);
        scene.ListenToPolicy(2, false, false, true);
        Require(question(scene) == "v2 'H/a%20b' original 'H/a%20b' same frame");
        scene.ListenToPolicy(2, false, true, true);
        Require(question(scene) == "v1 'H/a%20b' same frame");
        scene.ListenToPolicy(2, true, true, true);
        Require(question(scene) == "v0 'H/a%20b'");
        scene.ListenToPolicy(1, false, true, true);
        Require(question(scene) == "v1 'H/a%20b' same frame");
        scene.ListenToPolicy(1, false, false, true);
        Require(question(scene) == "not asked");
        scene.ListenToPolicy(0, false, true, true);
        Require(question(scene) == "not asked");
        scene.ListenToPolicy(3, true, true, true);
        Require(question(scene) == "not asked");
        scene.ListenToPolicy(2, true, false, false);
        WKPageSetPagePolicyClient(scene.page, nullptr);
        Require(question(scene) == "not asked");
        Require(Faults([&] { scene.ListenToPolicy(-1, false, false, false); }));
        Require(Faults([&] { WKPageSetPagePolicyClient(scene.page, reinterpret_cast<const WKPageClientBase*>(8)); }));
    }
    {
        PolicyScene scene("policy client answers");
        scene.ListenToPolicy(2, false, false, true);
        scene.hooks[Policy] = [](Scene& at) { WKFramePolicyListenerIgnore(at.listener); at.Add("answered"); };
        scene.Load("<p>x");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\nv2 'H/a' original 'H/a' same frame\nanswered\n. wLoad wAct wProg dProg dAct dLoad");
        scene.hooks[Policy] = [](Scene& at) { WKPageSetPagePolicyClient(at.page, nullptr); };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, std::string(kNextLoadCall) + "\nv2 'H/a' original 'H/a' same frame");
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, kLoad);
        scene.ListenToPolicy(2, false, false, true);
        scene.hooks[Policy] = [](Scene& at) { WKPageClose(at.page); };
        scene.Load("<p>x");
        scene.Turn();
        Require(scene.TakeEvents().ends_with("\nv2 'H/a' original 'H/a' same frame"));
        scene.ListenToPolicy(2, false, false, true);
    }
}

void TestLoaderClient() {
    Scene scene("loader client");
    scene.ListenToFrames();
    scene.Load("<title>x</title>");
    scene.Turn();
    RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nframe start\n. wNet dNet wCert dCert\nframe commit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nframe finish\n. wTitle dTitle");

    scene.ListenToNavigation(true);
    scene.hooks[Policy] = [](Scene& at) { WKFramePolicyListenerUse(at.listener); WKPageStopLoading(at.page); };
    scene.Load("<title>x</title>", "https://example.test/2");
    scene.Turn();
    RequireEvents(scene, std::string(kNextLoadCall) + "\npolicy\nframe start\n. wNet dNet wNet dNet wLoad wAct dAct dLoad"
        "\nframe fail 'WebKitErrorDomain' 302 'Load request cancelled' 'H/2'\n. wProg dProg");

    WKPageSetPageLoaderClient(scene.page, nullptr);
    scene.ListenToNavigation();
    scene.Load("<title>x</title>", "https://example.test/3");
    scene.Turn();
    RequireEvents(scene, std::string(kNextLoadCall) + "\n. wNet dNet wTitle wCert dCert dTitle wNet dNet\nparsed\n. wProg dProg wLoad dLoad wTitle dTitle");
    WKPageTerminate(scene.page);
    RequireEvents(scene, "\n. wTitle wAct wSec wProg dProg dSec dAct dTitle");
}

void TestClientVersions() {
    Scene scene("client versions");
    WKPageNavigationClientV3 navigation{};
    navigation.didStartProvisionalNavigation = &Navigated<Start>;
    navigation.contextMenuDidCreateDownload = &Unused;
    for (const auto version : {0, 1, 2, 3, 4, 1000}) {
        navigation.base = {version, &scene};
        WKPageSetPageNavigationClient(scene.page, &navigation.base);
        scene.Load("");
        scene.Turn();
        Require((scene.TakeEvents().find("start") != std::string::npos) == (version <= 3));
    }
    navigation.base.version = -1;
    Require(Faults([&] { WKPageSetPageNavigationClient(scene.page, &navigation.base); }));
    Require(Faults([&] { WKPageSetPageNavigationClient(scene.page, reinterpret_cast<const WKPageClientBase*>(8)); }));

    WKPageLoaderClientV6 loader{};
    loader.navigationGestureDidEnd = &Unused;
    loader.base = {5, &scene};
    WKPageSetPageLoaderClient(scene.page, &loader.base);
    loader.base.version = 6;
    Require(Faults([&] { WKPageSetPageLoaderClient(scene.page, &loader.base); }));

    scene.ListenToFrames();
    scene.ListenToNavigation();
    loader.base.version = 7;
    WKPageSetPageLoaderClient(scene.page, &loader.base);
    scene.Load("");
    scene.Turn();
    const auto events = scene.TakeEvents();
    Require(events.find("start") == std::string::npos && events.find("\nparsed") != std::string::npos);

    WKPageSetPageStateClient(scene.page, nullptr);
    WKPageSetPageNavigationClient(scene.page, nullptr);
    scene.Load("<title>x</title>");
    scene.Turn();
    RequireEvents(scene, "");
    Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
}

void TestTryClose() {
    Scene scene("try close");
    Require(WKPageTryClose(scene.page));
    scene.Load("<p>text");
    scene.Turn();
    scene.TakeEvents();
    Require(WKPageTryClose(scene.page));
    scene.Turn();
    RequireEvents(scene, "");
    Require(PageText(scene.page).find("comm 'H/a'") != std::string::npos);
    Require(Stopped([&] { scene.Load("<body onunload='stay()'>"); }).starts_with("WKPageLoadHTMLString: a document with"));
    WKPageClose(scene.page);
    Require(WKPageTryClose(scene.page));
}

void TestClose() {
    {
        Scene scene("close at start", true);
        scene.hooks[Start] = [](Scene& at) { WKPageClose(at.page); };
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        Require(PageText(scene.page) == "active 'H/a' prov 'H/a' comm - pend - title '' prog 0.10 | no frame");
        Require(WKPageIsClosed(scene.page) && WKPageGetProcessIdentifier(scene.page) == 0 && !WKPageGetFocusedFrame(scene.page));
        scene.Load("<title>x</title>");
        WKPageStopLoading(scene.page);
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        Scene scene("close with an open question");
        scene.ListenToNavigation(true);
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        WKPageClose(scene.page);
        RequireEvents(scene, "");
        Require(PageText(scene.page) == "active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | no frame");
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "");
    }
    for (const bool usesLoaderClient : {false, true}) {
        Scene scene("close in a state callback");
        if (usesLoaderClient) scene.ListenToFrames();
        scene.stateHooks[SecurityChanged] = [](Scene& at) { WKPageClose(at.page); };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec");
    }
    for (const auto event : {Start, Commit, Parsed, Finish}) {
        Scene scene("release in a callback");
        scene.hooks[event] = [](Scene& at) { WKRelease(std::exchange(at.view, nullptr)); };
        scene.Load("<title>x</title>");
        scene.Turn();
        Require(scene.TakeEvents().ends_with(kEventNames[event]));
    }
    {
        Scene scene("release with work waiting");
        scene.ListenToNavigation(true);
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.Load("<title>x</title>");
        scene.TakeEvents();
        WKRelease(std::exchange(scene.view, nullptr));
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        Scene scene("page outlives its view");
        const Owned page(WKRetain(scene.page));
        const Owned inspector(WKRetain(WKPageGetInspector(scene.page)));
        Require(WKInspectorGetPage(inspector.Get()) == scene.page);
        WKRelease(std::exchange(scene.view, nullptr));
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + kLoad);
        Require(!WKPageGetFocusedFrame(scene.page) && WKPageGetMainFrame(scene.page));
        const Owned frame(WKRetain(WKPageGetMainFrame(scene.page)));
        const auto* history = WKPageGetBackForwardList(scene.page);
        auto& list = *const_cast<NKWebKit::BackForwardList*>(static_cast<const NKWebKit::BackForwardList*>(history));
        list.entries.push_back(NKWebKit::Make<NKWebKit::BackForwardListItem>());
        list.currentIndex = 0;
        Require(WKFrameIsMainFrame(frame.Get()) && WKBackForwardListGetCurrentItem(history));
        WKPageClose(scene.page);
        Require(!WKInspectorGetPage(inspector.Get()) && !WKFrameIsMainFrame(frame.Get()) && !WKBackForwardListGetCurrentItem(history));
    }
}

void TestStartOfAView() {
    constexpr std::pair<std::uint32_t, bool> programs[] = {
        {0, true},
        {1, false},
        {0x03200001, false},
        {0x04990000, false},
        {0x04ffffff, false},
        {0x05000000, true},
        {0x08000000, true},
        {0x09000000, true},
    };
    const auto isMainFrameFocused = [](const Scene& scene) {
        const auto* mainFrame = WKPageGetMainFrame(scene.page);
        const auto* focusedFrame = WKPageGetFocusedFrame(scene.page);
        Require(mainFrame && (!focusedFrame || focusedFrame == mainFrame));
        return focusedFrame != nullptr;
    };
    for (const auto& [sdkVersion, startsInUse] : programs) {
        const ProgramOf program(sdkVersion);
        {
            Scene scene("start of a view");
            const auto& view = *static_cast<const NKWebKit::View*>(static_cast<const NKWebKit::Object*>(scene.view));
            Require(view.isActive == startsInUse && view.isFocused == startsInUse && view.isVisible == startsInUse);
            scene.Load("<title>x</title>");
            scene.Turn();
            Require(isMainFrameFocused(scene) == startsInUse);
            WKViewSetActive(scene.view, true);
            WKViewSetVisible(scene.view, true);
            scene.Turn();
            Require(isMainFrameFocused(scene) == startsInUse);
            WKViewSetFocus(scene.view, true);
            scene.Turn();
            Require(isMainFrameFocused(scene));
            WKViewSetFocus(scene.view, false);
            scene.Turn();
            Require(isMainFrameFocused(scene));
        }
        for (const bool isFocused : {false, true}) {
            Scene scene("focus of a view at its first load");
            WKViewSetFocus(scene.view, !isFocused);
            WKViewSetFocus(scene.view, isFocused);
            scene.Load("");
            WKViewSetFocus(scene.view, false);
            scene.Turn();
            Require(isMainFrameFocused(scene) == isFocused);
        }
        {
            Scene scene("focus of a view for a moment after its first load call");
            WKViewSetFocus(scene.view, false);
            scene.Load("");
            WKViewSetFocus(scene.view, true);
            WKViewSetFocus(scene.view, false);
            scene.Turn();
            Require(isMainFrameFocused(scene));
        }
        {
            Scene first("focus of a view with a running process");
            Scene second("focus of a view with a running process", false, first.page);
            Scene third("focus of a view with a running process", false, first.page);
            WKViewSetFocus(second.view, false);
            WKViewSetFocus(third.view, true);
            WKViewSetFocus(third.view, false);
            third.Turn();
            Require(isMainFrameFocused(first) == startsInUse && isMainFrameFocused(second) == startsInUse && isMainFrameFocused(third));
        }
    }
}

std::string FrameAnswersOf(Scene& scene) {
    const auto* frame = WKPageGetMainFrame(scene.page);
    const auto address = Address("https://example.test/other");
    std::string answers;
    WKFrameGetMainResourceData(frame, &TakeAnswer, &answers);
    WKFrameGetResourceData(frame, address.Get(), &TakeAnswer, &answers);
    WKFrameGetWebArchive(frame, &TakeAnswer, &answers);
    WKPageGetSourceForFrame(scene.page, frame, &answers, &TakeAnswer);
    Require(answers.empty());
    scene.Turn();
    return answers;
}

void TestRelatedPages() {
    Scene first("first of two pages");
    Scene second("second of two pages", false, first.page);
    RequireEvents(first, "\n. swap");
    second.Turn();
    Require(WKPageGetMainFrame(first.page) && WKPageGetFocusedFrame(first.page) == WKPageGetMainFrame(first.page));
    Require(WKPageGetMainFrame(second.page) && WKPageGetFocusedFrame(second.page) == WKPageGetMainFrame(second.page));

    const Owned related(WKPageCopyRelatedPages(first.page));
    Require(WKArrayGetSize(related.Get()) == 1 && WKArrayGetItemAtIndex(related.Get(), 0) == second.page);
    Require(WKPageGetProcessIdentifier(first.page) == WKPageGetProcessIdentifier(second.page));
    const auto relatedPage = [&] {
        const Owned configuration(WKPageCopyPageConfiguration(second.page));
        return WKPageConfigurationGetRelatedPage(configuration.Get());
    };
    Require(relatedPage() == first.page);
    {
        Scene scene("not related");
        Require(ContentsOf(scene.page) == "''");
    }
    Require(ContentsOf(second.page) == "''" && FrameAnswersOf(second) == " data 0 data 0 data 0 ''");
    second.Load("<title>x</title>");
    second.Turn();
    RequireEvents(second, std::string(kNextLoadCall) + kLoad);
    const Owned frame(WKRetain(WKPageGetMainFrame(second.page)));
    WKPageClose(second.page);
    std::string answers;
    WKFrameGetMainResourceData(frame.Get(), &TakeAnswer, &answers);
    WKFrameGetResourceData(frame.Get(), Address("https://example.test/other").Get(), &TakeAnswer, &answers);
    WKFrameGetWebArchive(frame.Get(), &TakeAnswer, &answers);
    Require(answers == " null null null");
    Require(!relatedPage());
    const Owned remaining(WKPageCopyRelatedPages(first.page));
    Require(WKArrayGetSize(remaining.Get()) == 0 && WKPageGetProcessIdentifier(first.page) != 0);

    Scene third("closed before its frame exists", false, first.page);
    WKPageClose(third.page);
    third.Turn();
    Require(!WKPageGetMainFrame(third.page));
}

std::string UnitsOf(const void* stringRef) {
    std::vector<char> buffer(WKStringGetMaximumUTF8CStringSize(stringRef));
    return {buffer.data(), WKStringGetUTF8CString(stringRef, buffer.data(), buffer.size()) - 1};
}

struct Text8 {
    std::string text;
    int count = 0;
};

void APS5_VABI TakeText(const void* answer, const void* error, void* context) {
    Require(answer && !error);
    auto& taken = *static_cast<Text8*>(context);
    taken.text = UnitsOf(answer);
    ++taken.count;
}

void APS5_VABI TakeBytes(const void* answer, const void* error, void* context) {
    Require(answer && !error && WKGetTypeID(answer) == WKDataGetTypeID());
    auto& taken = *static_cast<Text8*>(context);
    taken.text.assign(reinterpret_cast<const char*>(WKDataGetBytes(answer)), WKDataGetSize(answer));
    ++taken.count;
}

void RequireSame(const Text8& taken, std::string_view expected, int line) {
    Check(taken.count == 1, line);
    ExpectEvents(taken.text, expected, line);
}

void TestSourceAndBytes() {
    constexpr std::tuple<std::string_view, const char*, std::string_view> documents[] = {
        {"<title>1</title><p>a"sv, nullptr, "<title>1</title><p>a"sv},
        {"<p>&amp;&eacute;"sv, nullptr, "<p>&amp;&eacute;"sv},
        {"<p>a\0b\r\n\r"sv, nullptr, "<p>a\0b\r\n\r"sv},
        {"<p>\xe9\x80"sv, nullptr, "<p>\xc3\xa9\xe2\x82\xac"sv},
        {"<p>\xff\xc3"sv, "utf-8", "<p>\xef\xbf\xbd\xef\xbf\xbd"sv},
        {"<meta charset=utf-8><p>\xc3\xa9"sv, nullptr, "<meta charset=utf-8><p>\xc3\xa9"sv},
        {"<meta charset=utf-16><p>\xc3\xa9"sv, nullptr, "<meta charset=utf-16><p>\xc3\xa9"sv},
        {"\xef\xbb\xbf<p>\xc3\xa9"sv, "latin1", "\xef\xbb\xbf<p>\xc3\xa9"sv},
        {"\xff\xfe<\0p\0>\0\xe9\0"sv, nullptr, "\xef\xbb\xbf<p>\xc3\xa9"sv},
        {"\xfe\xff\0<\0p\0>\0\xe9"sv, nullptr, "\xef\xbb\xbf<p>\xc3\xa9"sv},
        {"<\0p\0>\0\xe9\0"sv, "utf-16", "<p>\xc3\xa9"sv},
        {"\xef\xbb\xbf"sv, nullptr, "\xef\xbb\xbf"sv},
        {""sv, nullptr, ""sv},
        {"<\0?\0x\0m\0"sv, nullptr, "<?xm"sv},
        {"\0<\0?\0x\0m"sv, nullptr, "<?xm"sv},
        {"<\0?\0x\0m"sv, nullptr, "<\0?\0x\0m"sv},
    };
    for (const auto& [bytes, encoding, source] : documents) {
        Scene scene("source and bytes of a document");
        LoadBytes(scene, bytes, "text/html", encoding);
        scene.Turn();
        Text8 text;
        Text8 data;
        WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &text, &TakeText);
        WKFrameGetMainResourceData(WKPageGetMainFrame(scene.page), &TakeBytes, &data);
        scene.Turn();
        RequireSame(text, source, __LINE__);
        RequireSame(data, bytes, __LINE__);
    }
    constexpr std::pair<const char*, std::string_view> strings[] = {
        {"<p>~", "<p>~"sv},
        {"<p>\xc2\x80", "<\0p\0>\0\x80\0"sv},
        {"<p>\xe2\x82\xac", "<\0p\0>\0\xac\x20"sv},
        {"", ""sv},
    };
    for (const auto& [string, bytes] : strings) {
        Scene scene("source and bytes of a string");
        scene.Load(string);
        scene.Turn();
        Text8 text;
        Text8 data;
        WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &text, &TakeText);
        WKFrameGetMainResourceData(WKPageGetMainFrame(scene.page), &TakeBytes, &data);
        scene.Turn();
        RequireSame(text, string, __LINE__);
        RequireSame(data, bytes, __LINE__);
    }
    for (const bool related : {false, true}) {
        Scene first("source of a frame of another page");
        Scene second("source of a frame of another page", false, related ? first.page : nullptr);
        first.Load("<p>1");
        second.Load("<p>2");
        second.Turn();
        Text8 text;
        WKPageGetSourceForFrame(first.page, WKPageGetMainFrame(second.page), &text, &TakeText);
        first.Turn();
        RequireSame(text, related ? "<p>2" : "", __LINE__);
    }
    for (const bool usesDetector : {false, true}) {
        Scene scene("source of a plain text without an encoding");
        WKPreferencesSetEncodingDetectorEnabled(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), usesDetector);
        LoadBytes(scene, "\xe9", "text/plain", nullptr);
        scene.Turn();
        Text8 text;
        WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &text, &TakeText);
        Require(Stopped([&] { scene.Turn(); }) == (usesDetector ? "WKPageGetSourceForFrame: the encoding detector not implemented" : "no error"));
        Require(text.text == (usesDetector ? "" : "\xc3\xa9"));
    }
}

void TestDocumentOfAClosedPage() {
    Scene scene("the document of a closed page");
    Scene other("the document of a closed page", false, scene.page);
    LoadBytes(scene, "hello", "text/plain", nullptr);
    scene.Turn();
    const auto& loader = *static_cast<const NKWebKit::Page*>(scene.page)->loader;
    Require(loader.ShownDocument());
    std::string before;
    std::string after;
    WKPageGetContentsAsString(scene.page, &before, &TakeContents);
    WKPageClose(scene.page);
    WKPageGetContentsAsString(scene.page, &after, &TakeContents);
    scene.Turn();
    Require(before == "'hello'" && after == "'hello'" && !loader.ShownDocument());
}

void TestLoadsOfAClosedPage() {
    const auto countDocuments = [] { return NKWebKit::Dom::AllDocumentsMap().KeyCount(); };
    RunUntilIdle();
    const unsigned before = countDocuments();
    for (const bool waitsForTheClient : {false, true}) {
        Scene scene("a page closed while it loads");
        scene.ListenToNavigation(waitsForTheClient);
        scene.hooks[Start] = [](Scene& at) { WKPageClose(at.page); };
        scene.Load("<title>x</title>");
        Require(countDocuments() == before + 1);
        scene.Turn();
        Require(WKPageIsClosed(scene.page) != waitsForTheClient);
        WKPageClose(scene.page);
        scene.Turn();
        Require(countDocuments() == before);
    }
}

std::vector<NKWebKit::WebCoreAbi::Document*> AllDocuments() {
    using Traits = NKWebKit::Dom::DocumentsMapTraits;
    const auto range = _ZN7WebCore8Document12allDocumentsEv();
    std::vector<NKWebKit::WebCoreAbi::Document*> documents;
    for (const auto* entry = range.begin.position; entry != range.end.position; ++entry)
        if (!Traits::IsEmpty(*entry) && !Traits::IsDeleted(*entry)) documents.push_back(entry->document);
    return documents;
}

std::string TitleElementOf(const NKWebKit::WebCoreAbi::Document& document) {
    namespace Dom = NKWebKit::Dom;
    for (const Dom::Node* node = document.firstChild; node; node = Dom::NextInTree(*node, nullptr))
        if (Dom::HasElementName(*node, Dom::ElementName::HTML_title)) return NKWebKit::EncodeUtf8(Dom::UnitsOf(Dom::TextContent(*node, false).impl));
    return "no title";
}

void TestDocumentsAProgramCanFind() {
    const auto textOf = [](const NKWebKit::WtfAbi::String& string) { return NKWebKit::EncodeUtf8(NKWebKit::Dom::UnitsOf(string.impl)); };
    const ProgramOf program(0x06000000);
    Require(AllDocuments().empty());
    {
        Scene scene("the documents that a program can find");
        Require(AllDocuments().empty());
        LoadBytes(scene, "<title>caf\xe9</title><input autofocus>", "text/html", "latin1");
        scene.Turn();
        Require(AllDocuments().size() == 1);
        auto* document = AllDocuments().front();
        Require(TitleElementOf(*document) == "caf\xc3\xa9");
        Require(textOf(_ZNK7WebCore8Document6domainEv(document)) == "example.test");
        Require(textOf(_ZNK7WebCore8Document29originIdentifierForPasteboardEv(document)) == "https://example.test");
        Require(textOf(_ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(document)) == "windows-1252");
        Require(textOf(_ZNK7WebCore8Document11contentTypeEv(document)) == "text/html");
        const auto relative = NKWebKit::WtfAbi::MakeString(u"/x?\u00e9");
        const auto url = _ZNK7WebCore8Document11completeURLERKN3WTF6StringENS_22ScriptExecutionContext9ForceUTF8E(document, &relative, false);
        Require(NKWebKit::WtfAbi::EqualsLiteral(url.impl, "https://example.test/x?%E9"));
        Require(Stopped([&] { _ZN7WebCore8Document13activeElementEv(document); }) == "WebCore::TreeScope::focusedElementInScope not implemented");
        Require(Stopped([&] { _ZN7WebCore8Document19accessSVGExtensionsEv(document); }) == "WebCore::Page::isVisible not implemented");

        LoadBytes(scene, "hello", "text/plain", nullptr);
        scene.Turn();
        Require(AllDocuments().size() == 1);
        document = AllDocuments().front();
        Require(TitleElementOf(*document) == "no title" && textOf(_ZNK7WebCore8Document11contentTypeEv(document)) == "text/plain");
    }
    RunUntilIdle();
    Require(AllDocuments().empty());

    const auto typeOf = [&](const NKWebKit::Dom::Ref<NKWebKit::Dom::Document>& document) { return textOf(_ZNK7WebCore8Document11contentTypeEv(document.Get())); };
    NKWebKit::Dom::Ref<NKWebKit::Dom::Document> last;
    {
        Scene scene("the content type of a document that the page no longer shows");
        const auto load = [&](const std::function<void()>& beforeCommit = [] {}) {
            const auto before = AllDocuments();
            LoadBytes(scene, "hello", "text/plain", nullptr);
            auto after = AllDocuments();
            std::erase_if(after, [&](const auto* document) { return std::find(before.begin(), before.end(), document) != before.end(); });
            Require(after.size() == 1);
            const NKWebKit::Dom::Ref<NKWebKit::Dom::Document> loading(after.front());
            beforeCommit();
            scene.Turn();
            return loading;
        };
        const auto first = load();
        Require(typeOf(first) == "text/plain");
        const auto second = load();
        Require(typeOf(first) == "text/html" && typeOf(second) == "text/plain");
        const void* preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
        Require(typeOf(load([&] { WKPreferencesSetWebSecurityEnabled(preferences, false); })) == "text/html");
        Require(typeOf(load([&] { WKPageStopLoading(scene.page); })) == "text/html");
        WKPreferencesSetWebSecurityEnabled(preferences, true);
        const auto third = load();
        Require(typeOf(third) == "text/plain");
        WKPageTerminate(scene.page);
        Require(typeOf(third) == "text/html");
        scene.hooks[Commit] = [&](Scene&) {
            const auto plain = [&] { return std::ranges::count_if(AllDocuments(), [&](const auto* document) { return textOf(_ZNK7WebCore8Document11contentTypeEv(document)) == "text/plain"; }); };
            Require(plain() == 1);
            WKPageTerminate(scene.page);
            Require(plain() == 0);
        };
        Require(typeOf(load()) == "text/html");
        last = load();
        Require(typeOf(last) == "text/plain");
    }
    RunUntilIdle();
    Require(typeOf(last) == "text/html");

    const Scene::Hook drops[] = {
        [](Scene& scene) { WKPageStopLoading(scene.page); },
        [](Scene& scene) { LoadBytes(scene, "other", "text/plain", nullptr); },
        [](Scene& scene) { WKPageTerminate(scene.page); },
        [](Scene& scene) { WKPageClose(scene.page); },
        [](Scene& scene) { WKFramePolicyListenerIgnore(scene.listener); },
    };
    for (const bool isFirstLoad : {true, false}) {
        for (const auto& drop : drops) {
            Scene scene("the content type of a document that waits for a policy answer");
            if (!isFirstLoad) LoadBytes(scene, "shown", "text/plain", nullptr);
            scene.Turn();
            const auto before = AllDocuments();
            scene.ListenToNavigation(true);
            const void* listener = nullptr;
            scene.hooks[Policy] = [&](Scene& at) { listener = WKRetain(at.listener); };
            LoadBytes(scene, "hello", "text/plain", nullptr);
            scene.Turn();
            const Owned kept(listener);
            auto waiting = AllDocuments();
            std::erase_if(waiting, [&](const auto* document) { return std::ranges::count(before, document) != 0; });
            Require(waiting.size() == 1 && kept.Get());
            const NKWebKit::Dom::Ref<NKWebKit::Dom::Document> document(waiting.front());
            Require(typeOf(document) == "text/plain");
            drop(scene);
            scene.Turn();
            Require(typeOf(document) == "text/html");
        }
    }

    NKWebKit::Dom::Ref<NKWebKit::Dom::Document> loading;
    int moments = 0;
    const auto load = [&](Scene& scene, const char* text) {
        const auto before = AllDocuments();
        LoadBytes(scene, text, "text/plain", nullptr);
        auto after = AllDocuments();
        std::erase_if(after, [&](const auto* document) { return std::ranges::count(before, document) != 0; });
        Require(after.size() == 1);
        loading = NKWebKit::Dom::Ref<NKWebKit::Dom::Document>(after.front());
        scene.Turn();
    };
    const Scene::Hook isGivenUp = [&](Scene&) {
        Require(typeOf(loading) == "text/html");
        ++moments;
    };
    for (const Event event : {Policy, Start}) {
        Scene scene("the content type of a document while its load ends with the process");
        scene.ListenToNavigation(event == Policy);
        scene.hooks[event] = [&](Scene& at) {
            Require(typeOf(loading) == "text/plain");
            WKPageTerminate(at.page);
            isGivenUp(at);
        };
        load(scene, "ended");
    }
    Require(moments == 2);
    {
        Scene scene("the content type of a document while its load fails");
        scene.ListenToNavigation(true);
        scene.hooks[Policy] = [](Scene& at) {
            WKFramePolicyListenerUse(at.listener);
            WKPageStopLoading(at.page);
        };
        scene.hooks[Fail] = isGivenUp;
        load(scene, "stopped");
        Require(moments == 3);
    }
    {
        Scene scene("the content type of a document while the program decides about the next one");
        scene.ListenToNavigation(true);
        load(scene, "waits for an answer");
        Require(typeOf(loading) == "text/plain");
        const auto waiting = loading;
        scene.hooks[Policy] = [&](Scene& at) {
            Require(typeOf(waiting) == "text/html");
            ++moments;
            WKFramePolicyListenerUse(at.listener);
        };
        load(scene, "the next one");
        Require(moments == 4 && typeOf(loading) == "text/plain");
    }
    loading = {};
    RunUntilIdle();

    const auto encodingOf = [&](const char* defaultEncoding) {
        Scene scene("the encoding that a document gets by default");
        WKPreferencesSetDefaultTextEncodingName(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), Text(defaultEncoding).Get());
        LoadBytes(scene, "x", "text/plain", nullptr);
        scene.Turn();
        for (auto* document : AllDocuments()) if (document != last.Get()) return textOf(_ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(document));
        return std::string();
    };
    Require(encodingOf("utf-8") == "UTF-8" && encodingOf("latin1") == "windows-1252");
}

void TestInsecureContentOfAPage() {
    constexpr const char* insecure = "<title>x</title><form action=http://a.test/></form>";
    for (const std::uint32_t version : {0x05500000, 0x08600000, 0x09000000}) {
        const ProgramOf program(version);
        const std::string title = version == 0x05500000 ? "wTitle dTitle " : "";
        const std::string commit = version == 0x09000000 ? "\ncommit\n. " : " wCert dCert\ncommit\n. ";
        const std::string end = "\nparsed\n. wProg dProg wLoad dLoad\nfinish" + std::string(title.empty() ? "\n. wTitle dTitle" : "");
        const auto load = [&](Scene& scene, const char* html, const char* address) {
            scene.Load(html, address);
            scene.Turn();
            return scene.TakeEvents();
        };
        Scene scene("insecure content of one page after another");
        ExpectEvents(load(scene, insecure, "https://example.test/1"), kLoadCall + ("\n. wSec dSec\nstart\n. wNet dNet" + commit) + title + "wSec dSec wNet dNet" + end, __LINE__);
        const auto next = [&](const char* html, const char* address, const std::string& beforeStart, const std::string& atCommit, const std::string& whileParsing, int line) {
            const std::string certificate = version == 0x09000000 ? "" : "wCert ", certificateEnd = version == 0x09000000 ? "" : "dCert ";
            const std::string changes = "wTitle " + std::string(atCommit.empty() ? "" : "wSec ") + certificate + certificateEnd + (atCommit.empty() ? "" : "dSec ") + "dTitle";
            ExpectEvents(load(scene, html, address), kNextLoadCall + beforeStart + "\nstart\n. wNet dNet " + changes + "\ncommit\n. " + whileParsing + "wNet dNet" + end, line);
        };
        next(insecure, "https://example.test/2", "", "secure", title + "wSec dSec ", __LINE__);
        next("<form action=http://a.test/></form><title>x</title><form action=http://a.test/></form>", "https://example.test/3", "", "secure", "wSec dSec " + title, __LINE__);
        next("<title>x</title><form action=x></form>", "https://example.test/4", "", "secure", title, __LINE__);
        next("<title>x</title><form action=http://a.test/></form><frameset></frameset>", "https://example.test/5", "", "", title + "wSec dSec ", __LINE__);
        next(insecure, "http://example.test/6", "", "", title, __LINE__);
        next("<title>x</title>", "https://example.test/7", "\n. wSec dSec", "", title, __LINE__);
    }
    {
        const ProgramOf program(0x08600000);
        const std::pair<const char*, const char*> documents[] = {{"<form action=http://a.test/></form>", "\n. wNet dNet wSec dSec"}, {"<meta charset=utf-8><form action=http://a.test/></form>", "\n. wSec dSec wNet dNet"}};
        for (const auto& [document, events] : documents) {
            Scene scene(document);
            LoadBytes(scene, document, "text/html", nullptr);
            ExpectEvents(EventsOfParsing(scene), events, __LINE__);
        }
    }
    {
        const ProgramOf program(0x08600000);
        const auto load = [](Scene& scene, const char* html, const char* address) {
            scene.Load(html, address);
            scene.Turn();
            return scene.TakeEvents();
        };
        const std::string end = "\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle";
        Scene terminated("a new process after an insecure page");
        load(terminated, insecure, "https://example.test/1");
        WKPageTerminate(terminated.page);
        RequireEvents(terminated, "\nterminated\n. wTitle wAct wProg dProg dAct dTitle");
        ExpectEvents(load(terminated, "<title>x</title>", "https://example.test/2"), kLoadCall + ("\n. wSec dSec\nstart\n. wNet dNet wCert dCert\ncommit\n. wNet dNet" + end), __LINE__);

        Scene cancelled("a load that is cancelled on an insecure page");
        load(cancelled, insecure, "https://example.test/1");
        cancelled.ListenToNavigation(true);
        cancelled.hooks[Policy] = [](Scene& at) { WKFramePolicyListenerUse(at.listener); WKPageStopLoading(at.page); };
        ExpectEvents(load(cancelled, "<title>x</title>", "https://example.test/2"), kNextLoadCall + std::string("\npolicy\nstart\n. wNet dNet wNet dNet wLoad wAct dAct dLoad\nfail 'WebKitErrorDomain' 302 'Load request cancelled' 'H/2'\n. wProg dProg"), __LINE__);
        cancelled.ListenToNavigation();
        ExpectEvents(load(cancelled, "<title>x</title>", "https://example.test/3"), kNextLoadCall + ("\nstart\n. wNet dNet wTitle wSec wCert dCert dSec dTitle\ncommit\n. wNet dNet" + end), __LINE__);
    }
    {
        const ProgramOf program(0x05500000);
        for (const auto* titles : {"<title></title>", "<title></title><title>x</title>"}) {
            Scene scene("insecure content after an empty title that loses its place");
            scene.Load((std::string("<table><tr><td>") + titles + "<form action=http://a.test/></form></td></tr><title>y</title></table>").c_str());
            ExpectEvents(EventsOfParsing(scene), "\n. wSec dSec wTitle dTitle wNet dNet", __LINE__);
            Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'y'");
        }
    }
    {
        const ProgramOf program(0x08600000);
        Scene scene("a scheme that the program calls secure before the commit");
        scene.Load("<form action=secured:x></form><form action=other:x></form>");
        ExpectEvents(EventsOfParsing(scene), "\n. wSec dSec wNet dNet", __LINE__);
        WKContextRegisterURLSchemeAsSecure(WKPageGetContext(scene.page), Text("other").Get());
        scene.Load("<form action=secured:x></form><form action=other:x></form>", "https://example.test/2");
        WKContextRegisterURLSchemeAsSecure(WKPageGetContext(scene.page), Text("Secured").Get());
        ExpectEvents(EventsOfParsing(scene), "\n. wNet dNet", __LINE__);

        Scene waiting("a scheme that another context calls secure before the process starts");
        WKContextRegisterURLSchemeAsSecure(WKPageGetContext(scene.page), Text("another").Get());
        waiting.Load("<form action=another:x></form>");
        ExpectEvents(EventsOfParsing(waiting), "\n. wNet dNet", __LINE__);
        WKContextRegisterURLSchemeAsSecure(WKPageGetContext(scene.page), Text("late").Get());
        waiting.Load("<form action=late:x></form>", "https://example.test/2");
        ExpectEvents(EventsOfParsing(waiting), "\n. wSec dSec wNet dNet", __LINE__);
    }
    for (const std::uint32_t version : {0x08600000, 0x09000000}) {
        const ProgramOf program(version);
        Scene scene("a secure scheme that the program writes in capitals");
        WKContextRegisterURLSchemeAsSecure(WKPageGetContext(scene.page), Text("Capital").Get());
        scene.Load("<form action=capital:x></form>");
        ExpectEvents(EventsOfParsing(scene), version == 0x08600000 ? "\n. wNet dNet" : "\n. wSec dSec wNet dNet", __LINE__);
    }
    {
        const ProgramOf program(0x08600000);
        for (const std::u16string action : {u"http://1.2.3.4.5/", u"http://a.xn--a/", u"http://a.test/"}) {
            Scene scene("hosts that the parser may refuse");
            scene.Load(("<form action=" + std::string(action.begin(), action.end()) + "></form>").c_str());
            const bool isValid = NKWebKit::Dom::IsValid(NKWebKit::Dom::CompleteUrl(*AllDocuments().front(), NKWebKit::WtfAbi::MakeString(action), false));
            ExpectEvents(EventsOfParsing(scene), isValid ? "\n. wSec dSec wNet dNet" : "\n. wNet dNet", __LINE__);
        }
    }
}

NKWebKit::WebCoreAbi::Element* ElementOfThePage(const char16_t* id) {
    Require(AllDocuments().size() == 1);
    const auto name = NKWebKit::WtfAbi::MakeString(id);
    return _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE(&AllDocuments().front()->scope, &name);
}

void TestFormAProgramCanRead() {
    const ProgramOf program(0x06000000);
    Scene scene("the form of a loaded page");
    scene.Load("<form id=form action=x><label id=label for=name>n</label><input id=name size=7><select id=list><option>a<option>b</select><textarea id=text>c</textarea></form>");
    scene.Turn();
    Require(NKWebKit::WtfAbi::EqualsLiteral(_ZNK7WebCore15HTMLFormElement6actionEv(ElementOfThePage(u"form")).impl, "https://example.test/x"));
    Require(_ZNK7WebCore16HTMLLabelElement7controlEv(ElementOfThePage(u"label")).Get() == ElementOfThePage(u"name"));
    Require(_ZNK7WebCore16HTMLInputElement4sizeEv(ElementOfThePage(u"name")) == 7);
    Require(_ZNK7WebCore17HTMLSelectElement6lengthEv(ElementOfThePage(u"list")) == 2);
    Require(NKWebKit::WtfAbi::EqualsLiteral(_ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(ElementOfThePage(u"text")).impl, "c"));
}

void TestFormHeldAfterItsPage() {
    using HeldElement = NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Element>;
    const ProgramOf program(0x06000000);
    HeldElement form;
    HeldElement fieldset;
    HeldElement legend;
    const auto isStillTheOwner = [&] {
        return _ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == 1 && _ZNK7WebCore17HTMLLegendElement4formEv(legend.Get()) == form.Get();
    };
    {
        Scene scene("a form that a program holds longer than its page");
        scene.Load("<form id=x></form><fieldset id=s form=x><legend id=g></legend></fieldset>");
        scene.Turn();
        form = HeldElement(ElementOfThePage(u"x"));
        fieldset = HeldElement(ElementOfThePage(u"s"));
        legend = HeldElement(ElementOfThePage(u"g"));
        Require(isStillTheOwner());
    }
    RunUntilIdle();
    Require(!form->parentNode && !fieldset->parentNode);
    Require(isStillTheOwner());
}

void TestOriginOfALocalPage() {
    using Change = void (*)(const void* preferences, bool isOn);
    const auto originAfter = [](Change change) {
        Scene scene("the origin of a local page");
        const void* preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
        if (change) change(preferences, true);
        scene.Load("x", "file:///app0/x.html");
        scene.Turn();
        if (change) change(preferences, false);
        const auto& object = NKWebKit::Dom::SecurityOriginOf(*AllDocuments().front());
        const auto& origin = reinterpret_cast<const NKWebKit::WebCoreAbi::SecurityOrigin613&>(object);
        return NKWebKit::EncodeUtf8(NKWebKit::Dom::UnitsOf(_ZNK7WebCore14SecurityOrigin8toStringEv(&object).impl)) + (origin.universalAccess ? " universal" : "")
            + (origin.enforcesFilePathSeparation ? " separate" : "") + (origin.needsStorageAccessFromFileURLsQuirk ? " quirk " : " ") + std::to_string(static_cast<int>(origin.storageBlockingPolicy));
    };
    const ProgramOf program(0x06000000);
    Require(originAfter(nullptr) == "null separate quirk 0");
    Require(originAfter([](const void* preferences, bool isOn) { WKPreferencesSetFileAccessFromFileURLsAllowed(preferences, isOn); }) == "file:// quirk 0");
    Require(originAfter([](const void* preferences, bool isOn) { WKPreferencesSetUniversalAccessFromFileURLsAllowed(preferences, isOn); }) == "file:// universal quirk 0");
    Require(originAfter([](const void* preferences, bool isOn) { WKPreferencesSetWebSecurityEnabled(preferences, !isOn); }) == "file:// universal quirk 0");
    Require(originAfter([](const void* preferences, bool isOn) { WKPreferencesSetNeedsStorageAccessFromFileURLsQuirk(preferences, !isOn); }) == "null separate 0");
    Require(originAfter([](const void* preferences, bool isOn) { WKPreferencesSetStorageBlockingPolicy(preferences, isOn ? kWKBlockAllStorage : kWKBlockThirdPartyStorage); }) == "null separate quirk 2");
}

void FillFreedMemory() {
    std::vector<void*> blocks;
    for (std::size_t size = 16; size <= 1536; size += 8)
        for (int index = 0; index < 128; ++index) blocks.push_back(std::memset(_ZN3WTF10fastMallocEm(size), 0xaa, size));
    for (void* block : blocks) _ZN3WTF8fastFreeEPv(block);
}

void TestElementsThatExportsRead() {
    struct Export {
        std::string name;
        void* function;
    };
#define NamedExport(function) {#function, reinterpret_cast<void*>(&function)}
    const Export inputExports[] = {
        NamedExport(_ZN7WebCore16HTMLInputElement5filesEv),
        NamedExport(_ZN7WebCore16HTMLInputElement11selectColorEN3WTF10StringViewE),
        NamedExport(_ZNK7WebCore16HTMLInputElement5widthEv),
        NamedExport(_ZNK7WebCore16HTMLInputElement6heightEv),
        NamedExport(_ZNK7WebCore16HTMLInputElement11valueAsDateEv),
        NamedExport(_ZNK7WebCore16HTMLInputElement13valueAsNumberEv),
        NamedExport(_ZNK7WebCore16HTMLInputElement21autoFillButtonElementEv),
    };
#undef NamedExport
    const auto answerOf = [](const Export& input, NKWebKit::WebCoreAbi::Node* element) -> std::string {
        try {
            reinterpret_cast<std::uint64_t (APS5_VABI*)(void*)>(input.function)(element);
        } catch (const std::invalid_argument& error) {
            return error.what();
        }
        return "no error";
    };
    const ProgramOf program(0x06000000);
    FillFreedMemory();
    std::vector<std::size_t> sizes;
    {
        Scene scene("the elements that exports read");
        LoadBytes(scene, "<video></video><audio controls></audio><input><input type=image><p></p><svg><video/></svg>", "text/html", "latin1");
        scene.Turn();
        const auto* body = _ZNK7WebCore8Document4bodyEv(AllDocuments().front());
        for (auto* element = _ZNK7WebCore13ContainerNode17firstElementChildEv(body); element; element = _ZNK7WebCore4Node18nextElementSiblingEv(element)) {
            sizes.push_back(_ZN3WTF14fastMallocSizeEPKv(element));
            if (sizes.size() <= 2) Require(_ZNK7WebCore16HTMLMediaElement12networkStateEv(element) == 0 && _ZNK7WebCore16HTMLMediaElement5errorEv(element) == 0);
            if (sizes.size() == 3 || sizes.size() == 4)
                for (const auto& input : inputExports) ExpectEvents(answerOf(input, element), input.name + " requires an object with a delegate", __LINE__);
        }
    }
    Require(sizes == std::vector<std::size_t>({1416, 1344, 264, 264, 120, 120}));
}

void TestContentsOfPlainText() {
    constexpr std::tuple<std::string_view, const char*, std::string_view, std::string_view> documents[] = {
        {"hello"sv, nullptr, "hello"sv, "hello"sv},
        {"a\nb\n\nc\n"sv, nullptr, "a\nb\n\nc\n"sv, "a\nb\n\nc\n"sv},
        {"a\r\nb\rc\r\n\r\n"sv, nullptr, "a\nb\nc\n\n"sv, "a\r\nb\rc\r\n\r\n"sv},
        {"  a   b\tc  \n   "sv, nullptr, "  a   b\tc  \n   "sv, "  a   b\tc  \n   "sv},
        {"<b>x</b> &amp; &#65; <!-- c -->"sv, nullptr, "<b>x</b> &amp; &#65; <!-- c -->"sv, "<b>x</b> &amp; &#65; <!-- c -->"sv},
        {"\n\nx"sv, nullptr, "\n\nx"sv, "\n\nx"sv},
        {"\n"sv, nullptr, "\n"sv, "\n"sv},
        {"   "sv, nullptr, "   "sv, "   "sv},
        {"a\0b\0"sv, nullptr, "a\xef\xbf\xbd""b\xef\xbf\xbd"sv, "a\0b\0"sv},
        {"\xc3\xa9\xe2\x82\xac\xf0\x9d\x84\x9e"sv, "utf-8", "\xc3\xa9\xe2\x82\xac\xf0\x9d\x84\x9e"sv, "\xc3\xa9\xe2\x82\xac\xf0\x9d\x84\x9e"sv},
        {"\xef\xbb\xbf""ab"sv, "latin1", "ab"sv, "\xef\xbb\xbf""ab"sv},
        {"a\0b"sv, "utf-16le", "a\xef\xbf\xbd"sv, "a\xef\xbf\xbd"sv},
        {"caf\xe9 \x80"sv, nullptr, "caf\xc3\xa9 \xe2\x82\xac"sv, "caf\xc3\xa9 \xe2\x82\xac"sv},
        {"<meta charset=utf-8>\xc3\xa9"sv, nullptr, "<meta charset=utf-8>\xc3\x83\xc2\xa9"sv, "<meta charset=utf-8>\xc3\x83\xc2\xa9"sv},
        {"<\0?\0x\0m\0l\0"sv, nullptr, "<\xef\xbf\xbd?\xef\xbf\xbdx\xef\xbf\xbdm\xef\xbf\xbdl\xef\xbf\xbd"sv, "<\0?\0x\0m\0l\0"sv},
        {"\xc0\x80 \xe0\x80 \xf0\x80 \xf4\x90 \xf5\x80 \xed\xa0\x80"sv, "utf-8", "\xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd"sv, "\xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd"sv},
        {"\xf0\x9f\x98x\xf0\x9f\x98\x80\xe2\xc3\xa9"sv, "utf-8", "\xef\xbf\xbdx\xf0\x9f\x98\x80\xef\xbf\xbd\xc3\xa9"sv, "\xef\xbf\xbdx\xf0\x9f\x98\x80\xef\xbf\xbd\xc3\xa9"sv},
        {"\x3d\xd8\x3d\xd8\0\xde""a\0\0\xde"sv, "utf-16", "\xef\xbf\xbd\xf0\x9f\x98\x80""a\xef\xbf\xbd"sv, "\xef\xbf\xbd\xf0\x9f\x98\x80""a\xef\xbf\xbd"sv},
        {"a\0\x3d\xd8""b"sv, "utf-16", "a\xef\xbf\xbd"sv, "a\xef\xbf\xbd"sv},
        {"\0\xde\0\xde"sv, "utf-16", "\xef\xbf\xbd\xef\xbf\xbd"sv, "\xef\xbf\xbd\xef\xbf\xbd"sv},
        {"\xd8\x3d\0a\xd8\x3d\xde\0"sv, "utf-16be", "\xef\xbf\xbd""a\xf0\x9f\x98\x80"sv, "\xef\xbf\xbd""a\xf0\x9f\x98\x80"sv},
    };
    for (const auto& [bytes, encoding, contents, source] : documents) {
        Scene scene("contents of a plain text document");
        LoadBytes(scene, bytes, "text/plain", encoding);
        scene.Turn();
        Text8 answers[2];
        WKPageGetContentsAsString(scene.page, &answers[0], &TakeText);
        WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &answers[1], &TakeText);
        scene.Turn();
        RequireSame(answers[0], contents, __LINE__);
        RequireSame(answers[1], source, __LINE__);
    }
    Scene scene("contents of a long text");
    const std::string text = std::string(65535, 'y') + "\n" + std::string(10, 'z');
    WKPageLoadPlainTextString(scene.page, Text(text.c_str()).Get());
    scene.Turn();
    Text8 answer;
    WKPageGetContentsAsString(scene.page, &answer, &TakeText);
    scene.Turn();
    Require(answer.count == 1 && answer.text == text);
}

void TestContentQueries() {
    const auto ask = [](const Scene& scene, std::string& answers) {
        WKPageGetSelectionAsWebArchiveData(scene.page, &answers, &TakeAnswer);
        WKPageGetBytecodeProfile(scene.page, &answers, &TakeAnswer);
        WKPageGetSamplingProfilerOutput(scene.page, &answers, &TakeAnswer);
        WKPageGetContentsAsMHTMLData(scene.page, &answers, &TakeAnswer);
        Require(answers.empty());
    };
    const auto answersOf = [&](Scene& scene) {
        std::string answers;
        ask(scene, answers);
        scene.Turn();
        return answers;
    };
    const auto stopsForTree = [](const Scene& scene) {
        return Stopped([&] { WKPageRenderTreeExternalRepresentation(scene.page, nullptr, &TakeAnswer); }) == "WKPageRenderTreeExternalRepresentation not implemented";
    };
    {
        Scene scene("content queries of a page whose process ends");
        Require(answersOf(scene) == " null '' ''");
        scene.Load("<title>x</title>");
        scene.Turn();
        Require(answersOf(scene) == " data 0 '' ''" && stopsForTree(scene));
        Require(Stopped([&] { WKPageGetContentsAsString(scene.page, nullptr, &TakeAnswer); }) == "WKPageGetContentsAsString not implemented");
        WKPageGetContentsAsString(scene.page, nullptr, nullptr);
        WKPageRenderTreeExternalRepresentation(scene.page, nullptr, nullptr);
        std::string answers;
        ask(scene, answers);
        scene.hooks[Terminated] = [&answers](Scene&) { Require(answers == " null '' ''"); };
        WKPageTerminate(scene.page);
        Require(scene.hooks.at(Terminated) == nullptr);
        scene.Turn();
        Require(answers == " null '' ''" && answersOf(scene) == " null '' ''" && ContentsOf(scene.page) == "''");
    }
    {
        Scene scene("a load and a close in the answer of a terminated process");
        const auto terminateWith = [&scene](WKResultErrorFunction callback) {
            std::string atEnd;
            scene.Load("<title>x</title>");
            scene.Turn();
            scene.hooks[Terminated] = [&atEnd](Scene& at) { atEnd = PageText(at.page); };
            WKPageGetSelectionAsWebArchiveData(scene.page, &scene, callback);
            WKPageTerminate(scene.page);
            scene.hooks.clear();
            scene.TakeEvents();
            scene.Turn();
            Require(scene.TakeEvents().empty());
            return atEnd + "\n" + PageText(scene.page);
        };
        Require(terminateWith([](const void*, const void*, void* context) APS5_VABI { static_cast<Scene*>(context)->Load("<title>y</title>", "https://example.test/2"); })
            == "active 'H/2' prov - comm 'H/a' pend 'H/2' title 'x' prog 0.10 | no frame\nactive - prov - comm - pend - title '' prog 0.00 | no frame");
        Require(terminateWith([](const void*, const void*, void* context) APS5_VABI { WKPageClose(static_cast<Scene*>(context)->page); })
            == "\nactive 'H/a' prov - comm 'H/a' pend - title 'x' prog 1.00 | no frame");
    }
    {
        Scene scene("content queries of a starting process that ends");
        scene.Load("<title>x</title>");
        std::string answers;
        ask(scene, answers);
        WKPageTerminate(scene.page);
        scene.Turn();
        Require(answers.empty());
        scene.Load("<title>y</title>");
        Require(answers == " null '' ''");
        scene.Turn();
        Require(answers == " null '' ''" && PageText(scene.page).find("title 'y'") != std::string::npos);
    }
    {
        Scene scene("content queries of a starting process that ends while another page keeps it");
        Scene other("content queries of a starting process that ends while another page keeps it", false, scene.page);
        scene.Load("<title>x</title>");
        other.Load("<title>y</title>");
        std::string answers;
        ask(other, answers);
        WKPageTerminate(scene.page);
        scene.Turn();
        scene.Load("<title>z</title>");
        scene.Turn();
        Require(answers.empty());
        other.Load("<title>z</title>");
        Require(answers == " null '' ''");
        other.Turn();
        Require(answers == " null '' ''");
    }
    for (const bool loads : {false, true}) {
        Scene scene("an answer that throws when a process that never started goes away");
        scene.Load("<title>x</title>");
        int answers = 0;
        const auto answer = [](const void*, const void*, void* context) APS5_VABI {
            ++*static_cast<int*>(context);
            NotImplemented_nid_no_patch("the answer");
        };
        WKPageGetBytecodeProfile(scene.page, &answers, answer);
        WKPageTerminate(scene.page);
        if (loads) {
            scene.Turn();
            Require(Stopped([&] { scene.Load("<title>y</title>"); }) == "the answer not implemented");
        } else {
            Require(Stopped([&] {
                WKRelease(std::exchange(scene.view, nullptr));
                scene.Turn();
            }) == "the answer not implemented");
        }
        Require(answers == 1);
    }
    {
        Scene scene("content queries of a closed page");
        scene.Load("<title>x</title>");
        scene.Turn();
        std::string answers;
        WKPageGetSelectionAsWebArchiveData(scene.page, &answers, &TakeAnswer);
        WKPageClose(scene.page);
        ask(scene, answers);
        Require(ContentsOf(scene.page) == "''");
        Require(answers == " null null '' ''" && answersOf(scene) == " null '' ''" && ContentsOf(scene.page) == "''");
    }
    {
        Scene scene("content queries of a closed page whose process another page keeps");
        Scene other("content queries of a closed page whose process another page keeps", false, scene.page);
        WKPageClose(scene.page);
        std::string contents;
        WKPageGetContentsAsString(scene.page, &contents, &TakeContents);
        Require(stopsForTree(scene) && answersOf(scene) == " data 0 '' ''" && contents == "''");
        std::string answers;
        ask(scene, answers);
        WKPageGetContentsAsString(scene.page, &answers, &TakeAnswer);
        WKPageRenderTreeExternalRepresentation(scene.page, &answers, &TakeAnswer);
        scene.Turn();
        Require(answers.empty() && answersOf(other) == " data 0 '' ''");
        WKPageTerminate(other.page);
        Require(answers == " null '' '' '' ''" && ContentsOf(scene.page) == "''");
    }
    {
        Scene scene("a process that ends while a page of it closes");
        scene.Load("<title>x</title>");
        scene.Turn();
        Scene other("a process that ends while a page of it closes", false, scene.page);
        other.Turn();
        WKPageClose(scene.page);
        other.TakeEvents();
        WKPageTerminate(other.page);
        Require(other.TakeEvents().starts_with("\nterminated"));
    }
}

void APS5_VABI LogMessage(const void* page, const void* message, const void* description, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    Require(page == scene.page);
    scene.Add("log " + Quoted(Owned(WKRetain(message))) + " " + Quoted(Owned(WKRetain(description))));
}

void ListenToDiagnostics(Scene& scene, int version) {
    const WKPageDiagnosticLoggingClientV1 client{{{version, &scene}, &LogMessage, &Unused, &Unused}, &Unused};
    WKPageSetPageDiagnosticLoggingClient(scene.page, &client.base);
}

void ListenToLogs(Scene& scene, WKPageLogDiagnosticMessageCallback callback) {
    const WKPageDiagnosticLoggingClientV0 client{{0, &scene}, callback};
    WKPageSetPageDiagnosticLoggingClient(scene.page, &client.base);
}

template <void (APS5_VABI *TEnd)(const void*)>
void APS5_VABI LogAndEnd(const void* page, const void* message, const void* description, const void* clientInfo) {
    LogMessage(page, message, description, clientInfo);
    TEnd(page);
}

void TestPageEndedByItsLog() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        for (const bool closes : {false, true}) {
            const auto listen = [closes](Scene& scene) { ListenToLogs(scene, closes ? &LogAndEnd<&WKPageClose> : &LogAndEnd<&WKPageTerminate>); };
            const std::string logged = "\nlog 'telemetryPageLoad' 'canceledLessThan2Seconds'";
            Scene failed("page that ends in the log of a cancelled load");
            ListenToAlternateNavigation(failed);
            LoadAlternate(failed, "<p>one", nullptr, "https://gone.test/x");
            LoadAlternate(failed, "<p>two", nullptr, "https://gone.test/y");
            listen(failed);
            failed.Turn();
            const auto failure = failed.TakeEvents();
            Require(failure.find(logged) != std::string::npos && failure.find("\ncommit") == std::string::npos);

            Scene started("page that ends in the log of a start");
            started.Load("<p>one");
            started.hooks[Commit] = [](Scene& at) { WKPageTerminate(at.page); };
            started.Turn();
            started.Load("<p>two");
            started.TakeEvents();
            listen(started);
            started.Turn();
            const auto start = started.TakeEvents();
            Require(start.find(logged) != std::string::npos && start.find("\ncommit") == std::string::npos);
        }
    }
}

void TestDiagnosticLogging() {
    const std::string finished = "\nlog 'telemetryPageLoad' 'succeededLessThan2Seconds'\nlog 'telemetryPageLoad' 'occurred'";
    const std::string cancelled = "\nlog 'telemetryPageLoad' 'canceledLessThan2Seconds'\nlog 'telemetryPageLoad' 'occurred'";
    Scene scene("diagnostic logging");
    ListenToDiagnostics(scene, 1);
    scene.Load("<title>One</title>");
    scene.Turn();
    RequireEvents(scene, kLoadCall + std::string(kLoad).insert(std::string_view(kLoad).find("\n. wTitle"), finished));

    const auto logsOf = [](const std::string& events) {
        std::string logs;
        for (auto start = events.find("\nlog"); start != std::string::npos; start = events.find("\nlog", start + 1))
            logs += events.substr(start, events.find('\n', start + 1) - start);
        return logs;
    };
    ListenToDiagnostics(scene, 0);
    scene.hooks[Commit] = [](Scene& target) { target.Load("<p>two"); };
    scene.Load("<p>one");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()) == finished + finished);
    scene.hooks[Start] = [](Scene& target) { WKPageStopLoading(target.page); };
    scene.Load("<p>one");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()) == finished);
    ListenToAlternateNavigation(scene);
    LoadAlternate(scene, "<p>one", nullptr, "https://gone.test/x");
    LoadAlternate(scene, "<p>two", nullptr, "https://gone.test/x");
    scene.Turn();
    const auto alternateEvents = scene.TakeEvents();
    Require(alternateEvents.find(cancelled) < alternateEvents.find("\nfail"));
    Require(logsOf(alternateEvents) == cancelled + finished);
    scene.ListenToNavigation();

    ListenToDiagnostics(scene, 2);
    scene.Load("<p>one");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()).empty());
    ListenToDiagnostics(scene, 1);
    WKPageSetPageDiagnosticLoggingClient(scene.page, nullptr);
    scene.Load("<p>one");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()).empty());

    ListenToDiagnostics(scene, 1);
    scene.hooks[Commit] = [](Scene& target) { WKPageTerminate(target.page); };
    scene.Load("<p>one");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()).empty());
    scene.Load("<p>two");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()) == cancelled + finished);

    scene.hooks[Start] = [](Scene&) { std::this_thread::sleep_for(std::chrono::milliseconds(2100)); };
    const auto slowLoadStart = std::chrono::steady_clock::now();
    scene.Load("<p>one");
    scene.Turn();
    const auto slowLoadLogs = logsOf(scene.TakeEvents());
    const bool isSuspended = std::chrono::steady_clock::now() - slowLoadStart >= std::chrono::seconds(5);
    Require(slowLoadLogs == "\nlog 'telemetryPageLoad' 'succeededLessThan5Seconds'\nlog 'telemetryPageLoad' 'occurred'"
        || (isSuspended && slowLoadLogs == "\nlog 'telemetryPageLoad' 'succeededLessThan20Seconds'\nlog 'telemetryPageLoad' 'occurred'"));

    scene.hooks[Commit] = [](Scene& target) { WKPageClose(target.page); };
    scene.Load("<p>one");
    scene.Turn();
    Require(logsOf(scene.TakeEvents()) == cancelled);

    Scene web("diagnostic logging of the web process");
    ListenToDiagnostics(web, 1);
    WKPreferencesSetDiagnosticLoggingEnabled(WKPageGroupGetPreferences(WKPageGetPageGroup(web.page)), true);
    web.Load("<p>one");
    Require(Stopped([&] { web.Turn(); }) == "WKPageDiagnosticLoggingClient: messages of the web process not implemented");
}

struct Presentation {
    Scene& scene;
    std::string name;
    const Presentation* next = nullptr;

    void Ask() const { WKPageCallAfterNextPresentationUpdate(scene.page, const_cast<Presentation*>(this), &Presented); }

    static void APS5_VABI Presented(const void* error, void* context) {
        const auto& presentation = *static_cast<const Presentation*>(context);
        presentation.scene.Add(presentation.name + (error ? ErrorText(error) : ""));
        if (presentation.next) presentation.next->Ask();
    }
};

void APS5_VABI TaskRan(void* context) {
    static_cast<Scene*>(context)->Add("task");
}

void TestPresentation() {
    Scene scene("presentation");
    const Presentation one{scene, "one"};
    const Presentation two{scene, "two"};
    const Presentation both{scene, "both", &one};
    one.Ask();
    RequireEvents(scene, "\none '' 0 '' ''");
    scene.Load("<p>text");
    scene.Turn();
    scene.TakeEvents();

    one.Ask();
    RequireEvents(scene, "");
    scene.Turn();
    RequireEvents(scene, "\none");
    WKRunLoopCallOnMainThread(&TaskRan, &scene);
    one.Ask();
    two.Ask();
    scene.Turn();
    RequireEvents(scene, "\ntwo\ntask");
    both.Ask();
    scene.Turn();
    RequireEvents(scene, "\nboth");
    one.Ask();
    scene.Turn();
    RequireEvents(scene, "\none");

    one.Ask();
    WKPageTerminate(scene.page);
    scene.TakeEvents();
    two.Ask();
    scene.Turn();
    RequireEvents(scene, "\ntwo '' 0 '' ''");
    scene.Load("<p>text");
    scene.Turn();
    scene.TakeEvents();
    one.Ask();
    WKPageClose(scene.page);
    two.Ask();
    scene.Turn();
    RequireEvents(scene, "\ntwo '' 0 '' ''");

    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        Scene again("presentation asked for again");
        const Presentation first{again, "first"};
        const Presentation third{again, "third"};
        const Presentation second{again, "second", &third};
        again.Load("<p>text");
        again.Turn();
        again.TakeEvents();
        first.Ask();
        second.Ask();
        WKRunLoopCallOnMainThread(&TaskRan, &again);
        again.Turn();
        RequireEvents(again, version == 0x09000000u ? "\nsecond\ntask\nthird" : "\nsecond\ntask");
    }
}

void APS5_VABI StopTheLoop(void*) {
    WKRunLoopStopMain();
}

struct NestedLoop {
    Scene& scene;
    const Presentation& inside;

    void Run(const std::string& name) const {
        scene.Add(name);
        inside.Ask();
        WKRunLoopCallOnMainThread(&StopTheLoop, nullptr);
        WKRunLoopRunMain();
        scene.Add(name + " ends");
    }

    static void APS5_VABI InATask(void* context) { static_cast<const NestedLoop*>(context)->Run("loop"); }
    static void APS5_VABI InAnAnswer(const void* error, void* context) {
        Require(!error);
        static_cast<const NestedLoop*>(context)->Run("answer");
    }
};

void TestPresentationInANestedLoop() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        Scene scene("a presentation in a nested loop");
        Scene other("a presentation beside a nested loop", false, scene.page);
        for (auto* opened : {&scene, &other}) {
            opened->Load("<p>text");
            opened->Turn();
            opened->TakeEvents();
        }
        const Presentation inside{scene, "inside"};
        const Presentation behind{other, "behind"};
        NestedLoop nested{scene, inside};
        WKRunLoopCallOnMainThread(&NestedLoop::InATask, &nested);
        WKRunLoopCallOnMainThread(&TaskRan, &scene);
        scene.Turn();
        RequireEvents(scene, "\nloop\ninside\ntask\nloop ends");

        WKPageCallAfterNextPresentationUpdate(scene.page, &nested, &NestedLoop::InAnAnswer);
        const Presentation last{scene, "last"};
        behind.Ask();
        WKRunLoopCallOnMainThread(&TaskRan, &scene);
        WKRunLoopCallOnMainThread(&TaskRan, &other);
        scene.Turn();
        RequireEvents(scene, "\nanswer\ninside\ntask\nanswer ends");
        RequireEvents(other, "\ntask\nbehind");
        last.Ask();
        scene.Turn();
        RequireEvents(scene, "\nlast");
    }
}

std::string LivePages() {
    WKContextStatistics statistics{9, 9, 9};
    WKContextGetGlobalStatistics(&statistics);
    return std::to_string(statistics.wkViewCount) + " " + std::to_string(statistics.wkPageCount) + " " + std::to_string(statistics.wkFrameCount);
}

void TestFrameHandles() {
    Require(LivePages() == "0 0 0");
    Owned kept(nullptr);
    {
        const Scene first("frame handles");
        const Scene second("frame handles of another page");
        Require(LivePages() == "0 2 0");
        first.Load("<p>one");
        RunUntilIdle();
        const auto* frame = WKPageGetMainFrame(first.page);
        Require(LivePages() == "0 2 1" && !WKPageGetMainFrame(second.page));
        const Owned handle(WKFrameCreateFrameHandle(frame));
        Require(WKPageLookUpFrameFromHandle(first.page, handle.Get()) == frame && !WKPageLookUpFrameFromHandle(second.page, handle.Get()));
        second.Load("<p>two");
        RunUntilIdle();
        const Owned secondHandle(WKFrameCreateFrameHandle(WKPageGetMainFrame(second.page)));
        Require(LivePages() == "0 2 2" && !WKPageLookUpFrameFromHandle(second.page, handle.Get()));
        Require(WKPageLookUpFrameFromHandle(second.page, secondHandle.Get()) == WKPageGetMainFrame(second.page));

        WKPageTerminate(first.page);
        Require(LivePages() == "0 2 1" && !WKPageLookUpFrameFromHandle(first.page, handle.Get()));
        first.Load("<p>three");
        RunUntilIdle();
        Require(LivePages() == "0 2 2" && !WKPageLookUpFrameFromHandle(first.page, handle.Get()));

        kept = Owned(WKRetain(WKPageGetMainFrame(second.page)));
        WKPageClose(second.page);
        Require(LivePages() == "0 2 2" && !WKPageLookUpFrameFromHandle(second.page, secondHandle.Get()));
        Require(Faults([] { WKContextGetGlobalStatistics(nullptr); }));
    }
    RunUntilIdle();
    Require(LivePages() == "0 0 1");
    kept = Owned(nullptr);
    Require(LivePages() == "0 0 0");
}

void TestReleaseWithOpenQuestions() {
    struct Question {
        const void* page;
        std::string answers;
    };
    for (const std::uint32_t sdkVersion : {0x08000000, 0x09000000}) {
        const ProgramOf program(sdkVersion);
        {
            Scene scene("release with an open question");
            scene.Load("<title>x</title>");
            scene.Turn();
            std::string answers;
            WKPageGetSamplingProfilerOutput(scene.page, &answers, &TakeAnswer);
            WKRelease(std::exchange(scene.view, nullptr));
            Require(answers.empty());
            scene.Turn();
            Require(answers == " ''");
        }
        {
            Scene scene("release of a closed page whose process ended while it started");
            scene.Load("<title>x</title>");
            Question question{scene.page, {}};
            WKPageGetSamplingProfilerOutput(scene.page, &question, [](const void* answer, const void* error, void* context) APS5_VABI {
                auto& [page, answers] = *static_cast<Question*>(context);
                TakeAnswer(answer, error, &answers);
                WKRelease(WKRetain(page));
                WKPageTerminate(page);
                WKPageClose(page);
            });
            WKPageTerminate(scene.page);
            WKPageClose(scene.page);
            scene.Turn();
            Require(question.answers.empty());
            WKRelease(std::exchange(scene.view, nullptr));
            Require(question.answers == " ''");
        }
    }
}

void TestPageHeldInsideItsLastAnswer() {
    struct Question {
        const void* page;
        int answers;
    };
    using Ask = void (*)(const void* page, void* context, WKResultErrorFunction callback);
    constexpr Ask asks[] = {
        [](const void* page, void* context, WKResultErrorFunction callback) { WKPageGetBytecodeProfile(page, context, callback); },
        [](const void* page, void* context, WKResultErrorFunction callback) { WKPageGetSamplingProfilerOutput(page, context, callback); },
        [](const void* page, void* context, WKResultErrorFunction callback) { WKPageGetSourceForFrame(page, WKPageGetMainFrame(page), context, callback); },
        [](const void* page, void* context, WKResultErrorFunction callback) { WKPageGetContentsAsString(page, context, callback); },
    };
    for (const std::uint32_t sdkVersion : {0x03200001u, 0x06000000u, 0x09000000u}) {
        const ProgramOf program(sdkVersion);
        const bool asksRunningProcess = sdkVersion < 0x06000000;
        for (const auto ask : asks) {
            if (!asksRunningProcess && ask == asks[2]) continue;
            Scene scene("a page that is retained and released inside its last answer");
            WKPageLoadPlainTextString(scene.page, Text("x").Get());
            if (asksRunningProcess) scene.Turn();
            Question question{scene.page, 0};
            ask(scene.page, &question, [](const void*, const void*, void* context) APS5_VABI {
                auto& [page, answers] = *static_cast<Question*>(context);
                ++answers;
                WKRelease(WKRetain(page));
            });
            if (!asksRunningProcess) {
                WKPageTerminate(scene.page);
                WKPageClose(scene.page);
                scene.Turn();
            }
            Require(question.answers == 0);
            WKRelease(std::exchange(scene.view, nullptr));
            Require(question.answers == 1);
            scene.Turn();
            Require(question.answers == 1);
        }
    }
}

void TestTerminate() {
    {
        Scene scene("terminate", true);
        WKPageTerminate(scene.page);
        RequireEvents(scene, "");
        scene.Load("<title>x</title>");
        scene.Turn();
        WKPageSuspendActiveDOMObjectsAndAnimations(scene.page);
        const Owned frame(WKRetain(WKPageGetMainFrame(scene.page)));
        const Owned inspector(WKRetain(WKPageGetInspector(scene.page)));
        Require(WKFrameIsMainFrame(frame.Get()) && WKInspectorGetPage(inspector.Get()) == scene.page);
        const auto process = WKPageGetProcessIdentifier(scene.page);
        scene.TakeEvents();
        scene.hooks[Terminated] = [](Scene& at) { Require(!WKPageGetMainFrame(at.page) && !WKPageGetFocusedFrame(at.page)); };
        WKPageTerminate(scene.page);
        scene.Add("returned");
        RequireEvents(scene, R"(
terminated active 'H/a' prov - comm 'H/a' pend - title 'x' prog 1.00 | no frame
. wTitle wAct wSec wProg dProg dSec dAct dTitle
returned active - prov - comm - pend - title '' prog 0.00 | no frame)");
        Require(!WKFrameGetPage(frame.Get()) && !WKFrameIsMainFrame(frame.Get()));
        Require(WKPageGetInspector(scene.page) == inspector.Get() && !WKInspectorGetPage(inspector.Get()));
        Require(!WKPageIsClosed(scene.page) && WKPageGetProcessIdentifier(scene.page) == process);
        Require(!static_cast<const NKWebKit::Page*>(scene.page)->activeDOMObjectsAndAnimationsSuspended);
        Require(!WKPageHasVerticalScrollbar(scene.page) && WKPageIsPinnedToTopSide(scene.page) && WKPageGetPageCount(scene.page) == 0);
        Require(Stopped([&] { WKPageGetRenderTreeSize(scene.page); }) == "WKPageGetRenderTreeSize not implemented");
        Require(ContentsOf(scene.page) == "''");
        WKPageTerminate(scene.page);
        WKPageStopLoading(scene.page);
        scene.Turn();
        RequireEvents(scene, "");
        scene.snapshots = false;
        scene.Load("<title>x</title>");
        Require(WKPageGetProcessIdentifier(scene.page) == 0 && WKInspectorGetPage(inspector.Get()) == scene.page);
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + kLoad);
        Require(WKPageGetProcessIdentifier(scene.page) == process + 1);
        Require(WKFrameIsMainFrame(WKPageGetMainFrame(scene.page)) && !WKFrameIsMainFrame(frame.Get()));

        WKPageTerminate(scene.page);
        scene.Load("<title>x</title>", "https://example.test/a#x");
        scene.Turn();
        Require(scene.TakeEvents().ends_with(kLoad));
    }
    {
        Scene scene("terminate a document in pages");
        WKPageSetPaginationMode(scene.page, 1);
        scene.Load("<title>x</title>");
        scene.Turn();
        WKPageTerminate(scene.page);
        WKPageSetPaginationMode(scene.page, 0);
        const auto stops = [&] { return Stopped([&] { WKPageGetPageCount(scene.page); }) == "WKPageGetPageCount not implemented"; };
        Require(stops());
        scene.Load("<title>x</title>");
        scene.Turn();
        Require(scene.TakeEvents().ends_with(kLoad) && stops());
    }
    {
        Scene scene("inspector made after terminating");
        scene.Load("<title>x</title>");
        WKPageTerminate(scene.page);
        Require(!WKInspectorGetPage(WKPageGetInspector(scene.page)));
    }
    {
        Scene scene("terminate before the page decides");
        scene.Load("<title>x</title>");
        WKPageTerminate(scene.page);
        RequireEvents(scene, std::string(kLoadCall) + "\nterminated\n. wLoad wAct wProg dProg dAct dLoad");
        scene.Turn();
        RequireEvents(scene, "");
        Require(!WKPageGetMainFrame(scene.page) && WKPageGetProcessIdentifier(scene.page) == 0);
    }
    {
        Scene scene("terminate a process that has just been assigned");
        scene.stateHooks[ProcessesSwapped] = [](Scene& at) { WKPageTerminate(at.page); };
        scene.Load("<title>x</title>");
        RequireEvents(scene, "\n. swap\nterminated\n. wLoad wAct wProg dProg dAct dLoad");
        scene.Turn();
        RequireEvents(scene, "");
        Require(PageText(scene.page) == "active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | no frame");
        Require(WKPageGetProcessIdentifier(scene.page) == 0);
        scene.Load("<title>x</title>");
        scene.Turn();
        Require(scene.TakeEvents().ends_with(kLoad) && WKPageGetProcessIdentifier(scene.page) != 0);
    }
    {
        Scene scene("terminate with an open question");
        scene.ListenToNavigation(true);
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        WKPageTerminate(scene.page);
        RequireEvents(scene, "\n. wLoad wAct wProg dProg dAct dLoad\nterminated");
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "");
    }
    for (const auto event : {Start, Commit, Parsed, Finish}) {
        Scene scene("terminate in a callback");
        scene.hooks[event] = [](Scene& at) { WKPageTerminate(at.page); };
        scene.Load("<title>x</title>");
        scene.Turn();
        const auto events = scene.TakeEvents();
        Require(events.find("\n" + std::string(kEventNames[event]) + "\nterminated\n. ") != std::string::npos);
        Require(PageText(scene.page) == "active - prov - comm - pend - title '' prog 0.00 | no frame");
    }
    {
        Scene scene("load in the terminated callback");
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        scene.hooks[Terminated] = [](Scene& at) { at.Load("<title>x</title>", "https://example.test/2"); };
        WKPageTerminate(scene.page);
        scene.Turn();
        Require(scene.TakeEvents().ends_with("\nfinish\n. wTitle dTitle"));
        Require(PageText(scene.page) == "active 'H/2' prov - comm 'H/2' pend - title 'x' prog 1.00 | frame finished url 'H/2' prov - title 'x' type 'text/html'");
    }
    {
        Scene scene("terminate with a loader client");
        scene.ListenToFrames();
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        WKPageTerminate(scene.page);
        RequireEvents(scene, "\n. wTitle wAct wSec wProg dProg dSec dAct dTitle");
    }
    {
        Scene first("terminate a shared process");
        Scene second("terminate a shared process", false, first.page);
        Scene third("terminate a shared process", false, first.page);
        first.Turn();
        WKPageClose(third.page);
        first.TakeEvents();
        second.Load("<title>x</title>");
        second.Turn();
        first.Load("<title>x</title>");
        first.Turn();
        first.TakeEvents();
        second.TakeEvents();
        first.stateHooks[TitleChanged] = [&second](Scene&) { Require(PageText(second.page).starts_with("active 'H/a'")); };
        second.stateHooks[TitleChanged] = [&first](Scene&) { Require(PageText(first.page).starts_with("active - ")); };
        WKPageTerminate(third.page);
        Require(first.stateHooks[TitleChanged] == nullptr && second.stateHooks[TitleChanged] == nullptr);
        RequireEvents(first, "\nterminated\n. wTitle wAct wSec wProg dProg dSec dAct dTitle");
        RequireEvents(second, "\nterminated\n. wTitle wAct wSec wProg dProg dSec dAct dTitle");
        RequireEvents(third, "");
        Require(!WKPageGetMainFrame(first.page) && !WKPageGetMainFrame(second.page));

        second.Load("<title>x</title>");
        second.Turn();
        Require(WKPageGetProcessIdentifier(first.page) != 0 && WKPageGetProcessIdentifier(first.page) == WKPageGetProcessIdentifier(second.page));
        RequireEvents(first, "\n. swap");
        RequireEvents(second, std::string(kLoadCall) + kLoad);
    }
    {
        Scene first("load in the terminated callback of another page");
        Scene second("load in the terminated callback of another page", false, first.page);
        second.Load("<title>x</title>");
        second.Turn();
        second.TakeEvents();
        first.hooks[Terminated] = [&second](Scene&) { second.Load("<title>x</title>", "https://example.test/2"); };
        second.hooks[Terminated] = [](Scene& at) { Require(PageText(at.page).starts_with("active 'H/a' prov - comm 'H/a' pend -")); };
        WKPageTerminate(first.page);
        Require(second.hooks[Terminated] == nullptr && second.TakeEvents().starts_with("\n. swap\nterminated\n. "));
        second.Turn();
        Require(second.TakeEvents().ends_with("\nfinish\n. wTitle dTitle"));

        first.ListenToNavigation();
        first.hooks[Terminated] = [&second](Scene&) { WKPageSetPageNavigationClient(second.page, nullptr); };
        WKPageTerminate(second.page);
        Require(first.hooks[Terminated] == nullptr);
        Require(second.TakeEvents().find("terminated") == std::string::npos);
    }
}

std::uint64_t RelatedPages(const void* page) {
    return WKArrayGetSize(Owned(WKPageCopyRelatedPages(page)).Get());
}

struct EndedPages {
    explicit EndedPages(const char* name) : first(name), second(name, false, first.page), third(name, false, second.page) {
        WKPageTerminate(first.page);
        first.TakeEvents();
        second.TakeEvents();
        third.TakeEvents();
    }

    Scene first;
    Scene second;
    Scene third;
};

void TestCallsWhileAPageWaitsForAProcess() {
    {
        EndedPages pages("close the page that waits");
        auto& [first, second, third] = pages;
        first.stateHooks[ProcessesSwapped] = [&second](Scene&) { WKPageClose(second.page); };
        second.Load("<title>x</title>");
        RequireEvents(first, "\n. swap");
        RequireEvents(second, kNextLoadCall);
        Require(PageText(second.page) == "active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | no frame");
        Require(RelatedPages(first.page) == 0);
        WKRelease(std::exchange(second.view, nullptr));
        first.Load("<title>x</title>");
        first.Turn();
        RequireEvents(first, std::string(kNextLoadCall) + kLoad);
        WKPageTerminate(first.page);
    }
    {
        EndedPages pages("close the page between two others");
        auto& [first, second, third] = pages;
        first.stateHooks[ProcessesSwapped] = [&second](Scene&) { WKPageClose(second.page); };
        third.Load("<title>x</title>");
        third.Turn();
        RequireEvents(first, "\n. swap");
        RequireEvents(second, "");
        RequireEvents(third, std::string(kLoadCall) + kLoad);
        Require(RelatedPages(first.page) == 1 && RelatedPages(third.page) == 1);
    }
    {
        EndedPages pages("close the page that keeps the related page");
        auto& [first, second, third] = pages;
        const Owned inspector(WKRetain(WKPageGetInspector(first.page)));
        WKRelease(std::exchange(first.view, nullptr));
        first.stateHooks[ProcessesSwapped] = [&](Scene& at) {
            WKPageClose(second.page);
            Require(WKInspectorGetPage(inspector.Get()) == at.page);
        };
        second.Load("<title>x</title>");
        Require(first.stateHooks[ProcessesSwapped] == nullptr && !WKInspectorGetPage(inspector.Get()));
    }
    {
        EndedPages pages("terminate the related page");
        auto& [first, second, third] = pages;
        first.stateHooks[ProcessesSwapped] = [](Scene& at) { WKPageTerminate(at.page); };
        second.Load("<title>x</title>");
        second.Turn();
        RequireEvents(first, "\n. swap\nterminated");
        RequireEvents(second, kLoadCall);
        second.Load("<title>x</title>", "https://example.test/2");
        WKPageTerminate(second.page);
        second.Turn();
        RequireEvents(second, "\n. wAct dAct");
        Require(PageText(second.page) == "active 'H/2' prov - comm - pend 'H/2' title '' prog 0.10 | no frame");
        Require(RelatedPages(second.page) == 1);
    }
    {
        EndedPages pages("close the related page");
        auto& [first, second, third] = pages;
        first.stateHooks[ProcessesSwapped] = [](Scene& at) { WKPageClose(at.page); };
        second.Load("<title>x</title>");
        Require(RelatedPages(second.page) == 0);
        second.Turn();
        RequireEvents(first, "\n. swap");
        RequireEvents(second, std::string(kLoadCall) + kLoad);
        Require(WKPageGetProcessIdentifier(second.page) != 0);
        WKPageTerminate(second.page);
        RequireEvents(second, "\nterminated\n. wTitle wAct wSec wProg dProg dSec dAct dTitle");
    }
    for (const bool closes : {false, true}) {
        const char* name = closes ? "close the related page of a new view" : "terminate the related page of a new view";
        Scene first(name);
        first.stateHooks[ProcessesSwapped] = [closes](Scene& at) { closes ? WKPageClose(at.page) : WKPageTerminate(at.page); };
        Scene second(name, false, first.page);
        RequireEvents(first, closes ? "\n. swap" : "\n. swap\nterminated");
        second.Load("<title>x</title>");
        second.Turn();
        RequireEvents(first, closes ? "" : "\n. swap");
        RequireEvents(second, std::string(closes ? kNextLoadCall : kLoadCall) + kLoad);
    }
    {
        EndedPages pages("load the page that waits");
        auto& [first, second, third] = pages;
        const void* frame = nullptr;
        first.stateHooks[ProcessesSwapped] = [&](Scene& at) {
            second.Load("<title>x</title>");
            second.Turn();
            frame = WKPageGetMainFrame(second.page);
            WKPageClose(at.page);
        };
        second.Load("<title>x</title>", "https://example.test/2");
        RequireEvents(second, std::string(kLoadCall) + kLoad + " swap wLoad wAct wProg dProg dAct dLoad");
        second.Turn();
        Require(second.TakeEvents().ends_with("\nfinish\n. wTitle dTitle"));
        Require(frame && WKPageGetMainFrame(second.page) == frame && RelatedPages(second.page) == 0 && RelatedPages(first.page) == 1);
    }
    {
        EndedPages pages("move the page that waits");
        auto& [first, second, third] = pages;
        first.stateHooks[ProcessesSwapped] = [&](Scene& at) {
            third.Load("<title>x</title>");
            WKPageTerminate(at.page);
            at.Load("<title>x</title>");
        };
        second.Load("<title>x</title>");
        Require(RelatedPages(first.page) == 1 && RelatedPages(third.page) == 0);
        second.Turn();
        Require(second.TakeEvents().ends_with(kLoad));
    }
}

class LifetimeProbe final : public NKWebKit::ObjectOf<NKWebKit::ObjectType::Null> {
public:
    explicit LifetimeProbe(bool& ended) : ended(ended) {}
    ~LifetimeProbe() override { ended = true; }

private:
    bool& ended;
};

void TestListenerReplacedWhileItAnswers() {
    Scene scene("a listener replaced while it answers");
    scene.ListenToNavigation(true);
    scene.Load("<title>x</title>");
    scene.Turn();
    bool ended = false;
    auto* listener = static_cast<NKWebKit::FramePolicyListener*>(const_cast<void*>(std::exchange(scene.listener, nullptr)));
    listener->policies = NKWebKit::Make<LifetimeProbe>(ended);
    WKRelease(listener);
    scene.stateHooks[LoadingChanged] = [&ended](Scene& at) {
        at.Load("<title>x</title>", "https://example.test/2");
        at.Turn();
        Require(at.listener && !ended);
    };
    scene.TakeEvents();
    WKFramePolicyListenerIgnore(listener);
    Require(ended && !scene.stateHooks[LoadingChanged]);
    WKFramePolicyListenerUse(scene.listener);
    scene.Turn();
    Require(scene.TakeEvents().ends_with("\nfinish\n. wTitle dTitle"));
}

void TestProcesses() {
    for (const bool single : {false, true}) {
        currentScene = "web processes";
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreate());
        WKContextSetUsesSingleWebProcess(context.Get(), single);
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        const Owned first(WKViewCreate(configuration.Get()));
        const Owned second(WKViewCreate(configuration.Get()));
        const auto* page = WKViewGetPage(first.Get());
        const auto* other = WKViewGetPage(second.Get());
        const auto relatedPages = [&] { return WKArrayGetSize(Owned(WKPageCopyRelatedPages(page)).Get()); };
        Require(relatedPages() == 1);
        WKPageLoadPlainTextString(page, Text("x").Get());
        Require(relatedPages() == 0 && WKPageGetProcessIdentifier(other) == 0);
        WKPageLoadPlainTextString(other, Text("x").Get());
        Require(relatedPages() == (single ? 1u : 0u));
        RunUntilIdle();
        Require(WKPageGetProcessIdentifier(page) != 0 && WKPageGetProcessIdentifier(other) != 0);
        Require((WKPageGetProcessIdentifier(page) == WKPageGetProcessIdentifier(other)) == single);

        const auto last = WKPageGetProcessIdentifier(other);
        const Owned third(WKViewCreate(configuration.Get()));
        WKPageClose(page);
        WKPageClose(other);
        RunUntilIdle();
        WKPageLoadPlainTextString(WKViewGetPage(third.Get()), Text("x").Get());
        RunUntilIdle();
        const auto next = WKPageGetProcessIdentifier(WKViewGetPage(third.Get()));
        Require(next == last + 1);

        const Owned fourth(WKViewCreate(configuration.Get()));
        WKPageClose(WKViewGetPage(third.Get()));
        WKPageLoadPlainTextString(WKViewGetPage(fourth.Get()), Text("x").Get());
        RunUntilIdle();
        Require(WKPageGetProcessIdentifier(WKViewGetPage(fourth.Get())) == (single ? next : next + 1));
    }
    {
        currentScene = "pages without a process";
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        const Owned first(WKViewCreate(configuration.Get()));
        const auto store = NKWebKit::Make<NKWebKit::WebsiteDataStore>();
        WKPageConfigurationSetWebsiteDataStore(configuration.Get(), store.Get());
        const Owned second(WKViewCreate(configuration.Get()));
        const Owned related(WKPageCopyRelatedPages(WKViewGetPage(first.Get())));
        Require(WKArrayGetSize(related.Get()) == 0);
    }
}

constexpr const char* kLoadAfterPage = "\nstart\n. wNet dNet wTitle wCert dCert dTitle\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle";

void TestStateCallbacks() {
    const auto change = [](Scene& scene, bool terminates) {
        if (terminates) WKPageTerminate(scene.page);
        else scene.Load("<title>x</title>", "https://example.test/2");
        scene.Add("inside " + PageText(scene.page));
    };
    const auto changeAt = [&](Scene& scene, StateEvent state, bool terminates) {
        scene.hooks[Commit] = [=](Scene& at) {
            at.TakeEvents();
            at.stateHooks[state] = [=](Scene& next) { change(next, terminates); };
        };
        scene.Load("<title>x</title>");
        scene.Turn();
    };
    {
        Scene scene("load when the progress ends");
        changeAt(scene, ProgressChanged, false);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg
inside active 'H/a' prov - comm 'H/a' pend - title '' prog 1.00 | frame committed url 'H/a' prov - title '' type 'text/html'
. wAct wProg dProg dAct
finish
. wTitle dTitle)" + std::string(kLoadAfterPage));
    }
    {
        Scene scene("terminate when the progress ends");
        changeAt(scene, ProgressChanged, true);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg
terminated
inside active 'H/a' prov - comm 'H/a' pend - title '' prog 1.00 | no frame
. wLoad wAct wSec wProg dProg dSec dAct dLoad)");
    }
    {
        Scene scene("load when loading ends");
        changeAt(scene, LoadingChanged, false);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg wLoad dLoad
inside active 'H/a' prov - comm 'H/a' pend - title '' prog 1.00 | frame finished url 'H/a' prov - title '' type 'text/html'
. wLoad wAct wProg dProg dAct dLoad
finish
. wTitle dTitle)" + std::string(kLoadAfterPage));
    }
    {
        Scene scene("terminate when loading ends");
        changeAt(scene, LoadingChanged, true);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg wLoad dLoad
terminated
inside active 'H/a' prov - comm 'H/a' pend - title '' prog 1.00 | no frame
. wAct wSec wProg dProg dSec dAct
finish)");
    }
    {
        Scene scene("load when the title changes");
        changeAt(scene, TitleChanged, false);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg wLoad dLoad
finish
. wTitle dTitle
inside active 'H/a' prov - comm 'H/a' pend - title 'x' prog 1.00 | frame finished url 'H/a' prov - title 'x' type 'text/html'
. wLoad wAct wProg dProg dAct dLoad)" + std::string(kLoadAfterPage));
    }
    {
        Scene scene("load when the title is about to change");
        changeAt(scene, TitleChanging, false);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg wLoad dLoad
finish
. wTitle
inside active 'H/a' prov - comm 'H/a' pend - title '' prog 1.00 | frame finished url 'H/a' prov - title 'x' type 'text/html'
. dTitle)" + std::string(kLoadAfterPage));
    }
    {
        Scene scene("terminate when the title changes");
        changeAt(scene, TitleChanged, true);
        RequireEvents(scene, R"(
. wNet dNet
parsed
. wProg dProg wLoad dLoad
finish
. wTitle dTitle
terminated
inside active 'H/a' prov - comm 'H/a' pend - title 'x' prog 1.00 | no frame
. wTitle wAct wSec wProg dProg dSec dAct dTitle)");
    }
    for (const bool terminates : {false, true}) {
        Scene scene("change when the progress starts");
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        scene.stateHooks[ProgressChanged] = [&](Scene& first) {
            first.stateHooks[ProgressChanged] = [&](Scene& second) {
                second.stateHooks[ProgressChanged] = [&](Scene& third) { change(third, terminates); };
            };
        };
        scene.Load("<title>x</title>", "https://example.test/3");
        scene.Load("<title>x</title>", "https://example.test/4");
        RequireEvents(scene, std::string(kNextLoadCall) + " wAct dAct");
        scene.Turn();
        const std::string inside = "inside active 'H/a' prov - comm 'H/a' pend - title 'x' prog 0.10 | ";
        const std::string expected = terminates
            ? "\nterminated\n" + inside + "no frame\n. wTitle wAct wSec wProg dProg dSec dAct dTitle"
            : "\n" + inside + "frame finished url 'H/a' prov - title 'x' type 'text/html'\n. wLoad wAct dAct dLoad wAct dAct" + kLoadAfterPage + " wProg dProg wLoad wAct dAct dLoad" + kLoadAfterPage;
        RequireEvents(scene, std::string(kNextLoadCall) + " wProg dProg" + expected);
    }
    for (const bool terminates : {false, true}) {
        Scene scene("change when a load finishes");
        scene.hooks[Finish] = [&](Scene& at) {
            at.TakeEvents();
            change(at, terminates);
        };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, terminates
            ? "\nterminated\n. wAct wSec wProg dProg dSec dAct\ninside active - prov - comm - pend - title '' prog 0.00 | no frame"
            : "\n. wLoad wAct wProg dProg dAct dLoad\ninside active 'H/2' prov - comm 'H/a' pend 'H/2' title '' prog 0.10 | frame finished url 'H/a' prov - title '' type 'text/html'\n. wTitle dTitle"
                + std::string(kLoadAfterPage));
    }
}

void TestProcessSwapPreference() {
    for (const bool swaps : {false, true}) {
        currentScene = "process swap set by the last view";
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreate());
        const Owned preferences(WKPreferencesCreate());
        const Owned otherPreferences(WKPreferencesCreate());
        WKPreferencesSetProcessSwapOnNavigationEnabled(preferences.Get(), !swaps);
        WKPreferencesSetProcessSwapOnNavigationEnabled(otherPreferences.Get(), swaps);
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetPreferences(configuration.Get(), preferences.Get());
        const Owned view(WKViewCreate(configuration.Get()));
        const auto* page = WKViewGetPage(view.Get());
        WKPageLoadHTMLString(page, Text("<title>1</title>").Get(), Address("https://example.test/1").Get());
        RunUntilIdle();
        WKPageConfigurationSetPreferences(configuration.Get(), otherPreferences.Get());
        const Owned other(WKViewCreate(configuration.Get()));
        WKPageLoadHTMLString(page, Text("<title>2</title>").Get(), Address("https://other.test/2").Get());
        if (swaps) {
            Require(Stopped(&RunUntilIdle) == "WKFramePolicyListenerUse: a process swap on navigation not implemented");
        } else {
            RunUntilIdle();
            Require(Quoted(Owned(WKPageCopyTitle(page))) == "'2'");
        }
    }
}

constexpr const char* kSwapStop = "WKFramePolicyListenerUse: a process swap on navigation not implemented";

struct SwappingContext {
    explicit SwappingContext(bool single = false) {
        WKPreferencesSetProcessSwapOnNavigationEnabled(preferences.Get(), true);
        WKContextSetUsesSingleWebProcess(context.Get(), single);
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        WKPageConfigurationSetPreferences(configuration.Get(), preferences.Get());
    }

    Owned Open(const void* relatedPage = nullptr) const {
        WKPageConfigurationSetRelatedPage(configuration.Get(), relatedPage);
        return Owned(WKViewCreate(configuration.Get()));
    }

    Owned configuration{WKPageConfigurationCreate()};
    Owned context{WKContextCreate()};
    Owned preferences{WKPreferencesCreate()};
};

bool LoadSwapsProcess(const void* page, const char* address) {
    static int count = 0;
    const auto title = std::to_string(++count);
    const auto process = WKPageGetProcessIdentifier(page);
    WKPageLoadHTMLString(page, Text(("<title>" + title + "</title>").c_str()).Get(), Address(address).Get());
    const auto stop = Stopped(&RunUntilIdle);
    if (stop == kSwapStop) return true;
    Require(stop == "no error" && Quoted(Owned(WKPageCopyTitle(page))) == "'" + title + "'");
    Require(process == 0 || WKPageGetProcessIdentifier(page) == process);
    return false;
}

void Ignore(Scene& scene) { WKFramePolicyListenerIgnore(scene.listener); }
void Wait(Scene&) {}

struct ItemScene : PolicyScene {
    explicit ItemScene(const char* name, std::initializer_list<const char*> addresses = {"https://example.test/x", "https://example.test/y"}, const void* relatedPage = nullptr, bool watchesList = true)
        : PolicyScene(name, false, relatedPage) {
        if (watchesList) ListenToList(*this, &KeepItem<true>);
        else ListenToAlternateNavigation(*this);
        for (const auto* address : addresses) {
            LoadAlternate(*this, "", "https://example.test/", address);
            Turn();
        }
        ListenToPolicy(2, false, false, true, false);
        navigationType = 2;
        TakeEvents();
    }

    const void* Item(int offset) const { return WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(page), offset); }

    void Answer(Hook answer) { hooks[Policy] = std::move(answer); }
};

const std::string kGoneBack = "\nkeep 'H/y' '' 'H/y'\nlist +- now 0/1 forward 'H/x' '' 'H/x'\n. wBack wFwd dFwd dBack";
const std::string kReturned = "\nkeep 'H/x' '' 'H/x'\nlist +- now 1/0 back 'H/y' '' 'H/y'\n. wBack wFwd dFwd dBack";
const std::string kAskedForX = "\nv2 'H/x' original 'H/x' same frame";
constexpr const char* kFetchStop = "NKWebKit page load: the address of a back-forward list item not implemented";
const std::string kIgnored = "\n. wLoad wAct wProg dProg dAct dLoad";

void TestGoingToItems() {
    for (const auto version : {0x05000000u, 0x08000000u, 0x09000000u}) {
        const ProgramOf program(version);
        ItemScene scene("back and ignore");
        scene.Answer(&Ignore);
        WKPageGoBack(scene.page);
        RequireEvents(scene, kNextLoadCall);
        Require(PageText(scene.page).starts_with("active 'H/x' prov - comm 'H/' pend 'H/x'") && ListText(scene.page) == "1/0 back 'H/y' '' 'H/y'");
        scene.Turn();
        RequireEvents(scene, kGoneBack + kAskedForX + kIgnored + kReturned);
        Require(PageText(scene.page).starts_with("active 'H/y' prov - comm 'H/' pend -"));
    }
    {
        ItemScene scene("back and forward while the question is open");
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        scene.Turn();
        RequireEvents(scene, kNextLoadCall + kGoneBack + kAskedForX);
        scene.Answer(&Ignore);
        WKPageGoForward(scene.page);
        scene.Turn();
        RequireEvents(scene, "\n. wAct dAct" + kReturned + "\nlist +- now 1/0 back 'H/y' '' 'H/y'\nv2 'H/y' original 'H/y' same frame\n. wLoad wProg dProg dLoad\nlist +- now 1/0 back 'H/y' '' 'H/y'");
    }
    {
        ItemScene scene("back and stop at once");
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        WKPageStopLoading(scene.page);
        scene.Turn();
        RequireEvents(scene, kNextLoadCall + kGoneBack + kAskedForX + kReturned);
        WKFramePolicyListenerUse(scene.listener);
        scene.Turn();
        RequireEvents(scene, "");
        Require(PageText(scene.page).starts_with("active 'H/x' prov - comm 'H/' pend 'H/x'"));
    }
    {
        ItemScene scene("another page while the question is open");
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        scene.Turn();
        scene.TakeEvents();
        scene.navigationType = 5;
        scene.Answer(&Ignore);
        scene.Load("<p>x");
        scene.Turn();
        RequireEvents(scene, "\n. wAct dAct\nv2 'H/a' original 'H/a' same frame" + kIgnored);
        Require(ListText(scene.page) == "0/1 forward 'H/x' '' 'H/x'");
    }
    for (const auto version : {0x05000000u, 0x08000000u, 0x09000000u}) {
        const ProgramOf program(version);
        ItemScene scene("a load that stops while others wait for the list");
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        scene.Turn();
        scene.TakeEvents();
        scene.navigationType = 5;
        scene.Answer(&Ignore);
        WKPageStopLoading(scene.page);
        scene.Load("<p>x", "https://example.test/#x");
        scene.Load("<p>z", "https://example.test/z");
        Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: a fragment of the address the page shows not implemented");
        scene.Turn();
        Require(scene.TakeEvents().ends_with("\nv2 'H/z' original 'H/z' same frame" + kIgnored) && ListText(scene.page) == "1/0 back 'H/y' '' 'H/y'");
    }
    {
        ItemScene scene("back out of the start of a page");
        ListenToList(scene, &KeepItem<true>, true);
        scene.ListenToNavigation();
        scene.navigationType = 5;
        scene.hooks[FrameStart] = [&scene](Scene& started) {
            scene.navigationType = 2;
            scene.Answer(&Ignore);
            WKPageGoBack(started.page);
        };
        scene.Load("<title>new</title>");
        scene.Turn();
        const auto events = scene.TakeEvents();
        const auto keep = events.find("\nkeep 'H/y' 'new' 'H/y'\nlist +- now 0/1 forward 'H/x' '' 'H/x'");
        Require(keep != std::string::npos && events.find("dTitle") < keep);
        Require(events.ends_with("\nlist +- now 1/0 back 'H/y' 'new' 'H/y'\n. wBack wFwd dFwd dBack"));
    }
    {
        ItemScene scene("back and use");
        WKPageGoBack(scene.page);
        Require(Stopped([&] { scene.Turn(); }) == kFetchStop);

        const SwappingContext context;
        const auto view = context.Open();
        const auto* page = WKViewGetPage(view.Get());
        for (const char* address : {"https://other.test/x", "https://example.test/y"}) {
            WKPageLoadAlternateHTMLString(page, Text("").Get(), Address("https://example.test/").Get(), Address(address).Get());
            RunUntilIdle();
        }
        WKPageGoBack(page);
        Require(Stopped(&RunUntilIdle) == kFetchStop);
    }
    {
        ItemScene scene("alternate page for the item of the question");
        scene.Answer([](Scene& at) { LoadAlternate(at, "<title>gone</title>", "https://example.test/2", "https://example.test/x"); });
        WKPageGoBack(scene.page);
        scene.Turn();
        Require(ListText(scene.page) == "0/1 forward 'H/x' 'gone' 'H/x'");
        Require(PageText(scene.page).starts_with("active 'H/x' prov - comm 'H/2' pend - title 'gone'"));
        LoadAlternate(scene, "<title>again</title>", "https://example.test/3", "https://example.test/x");
        scene.Turn();
        Require(ListText(scene.page) == "0/1 forward 'H/x' 'again' 'H/x'");
        scene.TakeEvents();
        scene.Answer(&Ignore);
        WKPageGoForward(scene.page);
        scene.Turn();
        Require(scene.TakeEvents().ends_with("\nkeep 'H/y' '' 'H/y'\nlist +- now 0/1 forward 'H/x' 'again' 'H/x'\n. wBack wFwd dFwd dBack"));
        LoadAlternate(scene, "", "https://example.test/4", "https://example.test/z");
        scene.Turn();
        LoadAlternate(scene, "", "https://example.test/5", "https://example.test/z");
        scene.Turn();
        Require(ListText(scene.page) == "2/0 back 'H/z' '' 'H/z'");
    }
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        const auto keepsItem = [](ItemScene& scene, const Scene::Hook& between) {
            scene.Answer([](Scene& at) { LoadAlternate(at, "", "https://example.test/2", "https://example.test/x"); });
            WKPageGoBack(scene.page);
            scene.Turn();
            Require(ListText(scene.page) == "0/1 forward 'H/x' '' 'H/x'");
            between(scene);
            scene.Turn();
            scene.TakeEvents();
            LoadAlternate(scene, "", "https://example.test/3", "https://example.test/x");
            scene.Turn();
            const bool keeps = scene.TakeEvents().find("\nkeep") == std::string::npos;
            Require(ListText(scene.page) == (keeps ? "0/1 forward 'H/x' '' 'H/x'" : "1/0 back 'H/x' '' 'H/x'"));
            return keeps;
        };
        const auto between = [&](const char* name, const Scene::Hook& hook) {
            ItemScene scene(name);
            return keepsItem(scene, hook);
        };
        const auto alternate = [](const char* base) { return [base](Scene& at) { LoadAlternate(at, "", base, "https://example.test/x"); }; };
        Require(between("two alternate pages for an item", &Wait));
        Require(between("three alternate pages for an item", alternate("https://example.test/4")));
        Require(!between("alternate page with the address of its item", alternate("https://example.test/x")));
        Require(!between("stop between two alternate pages for an item", [](Scene& at) { WKPageStopLoading(at.page); }));
        Require(!between("ignored way forward between two alternate pages for an item", [](Scene& at) {
            at.hooks[Policy] = &Ignore;
            WKPageGoForward(at.page);
        }));
        const auto load = [](Scene& at) {
            static_cast<ItemScene&>(at).navigationType = 5;
            at.hooks[Policy] = &Wait;
            at.Load("", "https://example.test/5");
            at.Turn();
        };
        Require(between("alternate page for an item over an open question", load));
        Require(!between("alternate page for an item over the second open question", [&](Scene& at) {
            load(at);
            load(at);
        }));

        ItemScene moved("alternate page for the shown item while the list has moved on");
        moved.Answer([](Scene& at) { LoadAlternate(at, "", "https://example.test/2", "https://example.test/x"); });
        WKPageGoBack(moved.page);
        moved.Turn();
        moved.Answer(&Wait);
        WKPageGoForward(moved.page);
        moved.Turn();
        LoadAlternate(moved, "<title>new</title>", "https://example.test/3", "https://example.test/x");
        moved.Turn();
        Require(ListText(moved.page) == "1/0 back 'H/y' 'new' 'H/y'" && ItemText(moved.Item(-1)) == "'H/x' '' 'H/x'");

        ItemScene twice("alternate pages for both items over the question");
        twice.Answer(&Wait);
        WKPageGoBack(twice.page);
        twice.Turn();
        LoadAlternate(twice, "<title>one</title>", "https://example.test/2", "https://example.test/x");
        LoadAlternate(twice, "<title>two</title>", "https://example.test/3", "https://example.test/y");
        twice.Turn();
        Require(ListText(twice.page) == "0/1 forward 'H/x' 'two' 'H/x'" && ItemText(twice.Item(1)) == "'H/y' '' 'H/y'");
    }
    {
        ItemScene scene("another alternate page while the question is open");
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        scene.Turn();
        LoadAlternate(scene, "", "https://example.test/2", "https://example.test/z");
        scene.Turn();
        Require(scene.TakeEvents().find("\nkeep 'H/x' '' 'H/x'\nlist +'H/z' '' 'H/z' -'H/y' '' 'H/y' now 1/0 back 'H/z' '' 'H/z'") != std::string::npos);
    }
    {
        ItemScene scene("list that does not keep the item");
        ListenToList(scene, &KeepItem<false>);
        scene.Answer(&Ignore);
        WKPageGoBack(scene.page);
        scene.Turn();
        RequireEvents(scene, kNextLoadCall + std::string("\nkeep 'H/y' '' 'H/y'\nlist +- -'H/y' '' 'H/y' now 0/0 'H/x' '' 'H/x'\n. wBack dBack") + kAskedForX + kIgnored);
    }
    {
        ItemScene scene("list that drops the item before the one it moves to", {"https://example.test/x", "https://example.test/y", "https://example.test/z"});
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        scene.Turn();
        ListenToList(scene, &KeepItem<false>);
        scene.TakeEvents();
        WKFramePolicyListenerIgnore(scene.listener);
        scene.Turn();
        Require(scene.TakeEvents().ends_with("\nkeep 'H/y' '' 'H/y'\nlist +- -'H/y' '' 'H/y' now 1/0 back 'H/z' '' 'H/z'\n. wFwd dFwd"));
    }
    {
        ItemScene scene("to the current item");
        scene.Answer(&Ignore);
        WKPageGoToBackForwardListItem(scene.page, scene.Item(0));
        scene.Turn();
        RequireEvents(scene, "\n. wLoad wProg dProg dLoad\nlist +- now 1/0 back 'H/y' '' 'H/y'\nv2 'H/y' original 'H/y' same frame\nlist +- now 1/0 back 'H/y' '' 'H/y'");
        Require(PageText(scene.page).starts_with("active 'H/y' prov - comm 'H/' pend 'H/y'"));
    }
    {
        ItemScene scene("items of other pages");
        const Owned removed(WKRetain(scene.Item(-1)));
        WKBackForwardListClear(WKPageGetBackForwardList(scene.page));
        scene.TakeEvents();
        WKPageGoToBackForwardListItem(scene.page, removed.Get());
        scene.Turn();
        RequireEvents(scene, "\n. wLoad wAct wProg dProg dAct dLoad");
        Require(PageText(scene.page).starts_with("active 'H/x' prov - comm 'H/' pend 'H/x'"));

        const ItemScene stranger("item of a page of another process", {"https://example.test/x"});
        WKPageGoToBackForwardListItem(scene.page, stranger.Item(0));
        scene.Turn();
        RequireEvents(scene, "");
        const ItemScene relative("item of a page of the same process", {"https://example.test/x"}, scene.page);
        scene.Answer(&Ignore);
        WKPageGoToBackForwardListItem(scene.page, relative.Item(0));
        scene.Turn();
        RequireEvents(scene, kAskedForX + kIgnored + "\nlist +- now 0/0 'H/y' '' 'H/y'");
    }
    {
        ItemScene scene("back after the process ended");
        WKPageTerminate(scene.page);
        scene.TakeEvents();
        scene.navigationType = 5;
        scene.Answer(&Ignore);
        WKPageGoBack(scene.page);
        RequireEvents(scene, "\n. swap" + kGoneBack.substr(0, kGoneBack.find("\n. ")) + "\n. wBack wFwd dFwd dBack wLoad wAct wProg dProg dAct dLoad");
        scene.Turn();
        RequireEvents(scene, "\nlist +- now 0/1 forward 'H/x' '' 'H/x'" + kAskedForX);
        Require(PageText(scene.page).starts_with("active 'H/x' prov - comm - pend 'H/x'"));
        scene.TakeEvents();
        WKPageGoToBackForwardListItem(scene.page, scene.Item(1));
        Require(Stopped([&] { scene.Turn(); }) == kFetchStop);
    }
    {
        ItemScene scene("to the current item after the process ended");
        scene.navigationType = 5;
        WKPageTerminate(scene.page);
        scene.TakeEvents();
        scene.Answer(&Ignore);
        WKPageGoToBackForwardListItem(scene.page, scene.Item(0));
        RequireEvents(scene, "\n. swap wLoad wAct wProg dProg dAct dLoad");
        scene.Turn();
        RequireEvents(scene, "\nlist +- now 1/0 back 'H/y' '' 'H/y'\nv2 'H/y' original 'H/y' same frame");
    }
    {
        ItemScene scene("process that ends while the list is moved");
        ListenToList(scene, &LeaveProcessAndKeep);
        scene.ListenToNavigation();
        scene.navigationType = 5;
        WKPageGoBack(scene.page);
        scene.Turn();
        const auto events = scene.TakeEvents();
        Require(events.find(kAskedForX) == std::string::npos && events.find("\nv2 'H/new'") != std::string::npos);
        Require(ListText(scene.page) == "0/1 forward 'H/x' '' 'H/x'" && PageText(scene.page).starts_with("active 'H/new' prov - comm 'H/new' pend - title 'new'"));
    }
    {
        ItemScene scene("page closed while the list is moved");
        ItemScene relative("page of the same process as a closed one", {"https://example.test/x"}, scene.page);
        ListenToList(scene, &CloseAndKeep);
        WKPageGoBack(scene.page);
        relative.Answer(&Ignore);
        WKPageGoToBackForwardListItem(relative.page, relative.Item(0));
        scene.Turn();
        Require(scene.TakeEvents().find("\nlist") == std::string::npos && ListText(scene.page) == "0/0 -");
        Require(relative.TakeEvents().find(kAskedForX) != std::string::npos);
        WKPageGoBack(scene.page);
        WKPageGoToBackForwardListItem(scene.page, relative.Item(0));
        WKPageGoToBackForwardListItem(scene.page, nullptr);
        RequireEvents(scene, "");
        const ItemScene empty("page without a list", {});
        Require(Faults([&] { WKPageGoToBackForwardListItem(empty.page, relative.Item(0)); }));
    }
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        for (const bool launches : {false, true}) {
            ItemScene scene("page closed in the log of going back");
            if (launches) WKPageTerminate(scene.page);
            ListenToLogs(scene, &LogAndEnd<&WKPageClose>);
            scene.TakeEvents();
            WKPageGoBack(scene.page);
            scene.Turn();
            const auto events = scene.TakeEvents();
            Require(events.find("\nlog 'backNavigationDelta' '1'") != std::string::npos && events.find("\nkeep") == std::string::npos && events.find("\nlist") == std::string::npos);
            Require(ListText(scene.page) == "0/0 -");
        }
        {
            ItemScene scene("list cleared while it moves back");
            ListenToList(scene, &ClearAndKeep);
            scene.Answer(&Wait);
            WKPageGoBack(scene.page);
            scene.Turn();
            Require(scene.TakeEvents().find("\nlist +- now 0/0 'H/y' '' 'H/y'") != std::string::npos);
            Require(ListText(scene.page) == "0/0 'H/y' '' 'H/y'");
            ListenToList(scene, &KeepItem<true>);
            LoadAlternate(scene, "", "https://example.test/2", "https://example.test/z");
            scene.Turn();
            Require(ListText(scene.page) == "1/0 back 'H/z' '' 'H/z'");
        }
        {
            ItemScene scene("list cleared while it moves forward");
            scene.Answer([](Scene& at) { LoadAlternate(at, "", "https://example.test/2", "https://example.test/x"); });
            WKPageGoBack(scene.page);
            scene.Turn();
            Require(ListText(scene.page) == "0/1 forward 'H/x' '' 'H/x'");
            ListenToList(scene, &ClearAndKeep);
            WKPageGoForward(scene.page);
            Require(Faults([&] { scene.Turn(); }));
        }
        {
            ItemScene scene("list cleared on the way to its first entry", {"https://example.test/x", "https://example.test/y", "https://example.test/z"});
            ListenToList(scene, &ClearAndKeep);
            scene.Answer(&Wait);
            WKPageGoToBackForwardListItem(scene.page, scene.Item(-2));
            scene.Turn();
            Require(scene.TakeEvents().find("\nlist +- now 0/0 'H/z' '' 'H/z'") != std::string::npos);
            Require(ListText(scene.page) == "0/0 'H/z' '' 'H/z'");
        }
        {
            ItemScene scene("list cleared in the log of going back", {"https://example.test/x", "https://example.test/y", "https://example.test/z"});
            ListenToLogs(scene, &LogAndEnd<&ClearList>);
            WKPageGoBack(scene.page);
            Require(Faults([&] { scene.Turn(); }));
        }
    }
    {
        ItemScene scene("item with a page without an item on it");
        scene.navigationType = 5;
        scene.ListenToNavigation();
        scene.Load("<p>x");
        scene.Turn();
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, "", "https://example.test/2", "https://example.test/z");
        scene.Turn();
        WKPageGoBack(scene.page);
        Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: an item whose page the back-forward cache may hold not implemented");
    }
    {
        ItemScene scene("about item as the first page of a process", {"about:x", "https://example.test/y"});
        WKPageTerminate(scene.page);
        WKPageGoBack(scene.page);
        Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: an item with an about address as the first page of a process not implemented");
    }
    {
        ItemScene scene("log of going back");
        for (int index = 0; index < 11; ++index) {
            LoadAlternate(scene, "", "https://example.test/", ("https://example.test/" + std::to_string(index)).c_str());
            RunUntilIdle();
        }
        ListenToDiagnostics(scene, 1);
        scene.TakeEvents();
        for (const auto& [offset, delta] : {std::pair{-10, "10"}, {-11, "over10"}}) {
            scene.Answer(&Ignore);
            WKPageGoToBackForwardListItem(scene.page, scene.Item(offset));
            scene.Turn();
            const auto events = scene.TakeEvents();
            const auto log = "\nlog 'backNavigationDelta' '" + std::string(delta) + "'\nkeep 'H/10'";
            Require(events.find(log) != std::string::npos && events.find("\nlog") == events.rfind("\nlog"));
        }
        WKPreferencesSetDiagnosticLoggingEnabled(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), true);
        WKPageGoBack(scene.page);
        Require(Stopped([&] { scene.Turn(); }) == "WKPageDiagnosticLoggingClient: messages of the web process not implemented");
    }
}

void APS5_VABI RunTheLoopAtAListChange(const void* page, const void*, const void*, const void* clientInfo) {
    auto& scene = SceneOf(clientInfo);
    WKPageSetPageLoaderClient(page, nullptr);
    scene.Add("list");
    for (int turn = 0; turn < 10; ++turn) {
        WKRunLoopCallOnMainThread(&StopTheLoop, nullptr);
        WKRunLoopRunMain();
    }
    scene.Add("list ends");
}

void TestLoopInsideAMoveInTheList() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        ItemScene scene("a loop inside a move in the list", {"https://example.test/x", "https://example.test/y"}, nullptr, false);
        WKPageSetPageStateClient(scene.page, nullptr);
        WKPageLoaderClientV6 client{};
        client.base = {6, &scene};
        client.didChangeBackForwardList = &RunTheLoopAtAListChange;
        WKPageSetPageLoaderClient(scene.page, &client.base);
        scene.Answer(&Wait);
        WKPageGoBack(scene.page);
        LoadAlternate(scene, "<p>z", "https://example.test/", "https://example.test/z");
        scene.TakeEvents();
        scene.Turn();
        RequireEvents(scene, "\nlist\nlist ends" + kAskedForX + "\nparsed");
    }
}

void TestScales() {
    for (const auto version : {0x05000000u, 0x08000000u, 0x09000000u}) {
        const ProgramOf program(version);
        const double kept = version == 0x05000000u ? 2.0 : 1.0;
        Scene scene("scale of a page of the same address");
        ListenToAlternateNavigation(scene);
        const auto scaleAfter = [&scene](const std::function<void()>& load) {
            WKViewSetPageScaleFactor(scene.view, 2.0);
            load();
            scene.Turn();
            return WKPageGetScaleFactor(scene.page);
        };
        Require(scaleAfter([&] { LoadAlternate(scene, "", "https://example.test/1", "https://example.test/x"); }) == 1.0);
        Require(scaleAfter([&] { LoadAlternate(scene, "", "https://example.test/x", "https://example.test/y"); }) == kept);
        scene.ListenToNavigation();
        Require(scaleAfter([&] { scene.Load("", "https://example.test/x"); }) == kept);
        Require(scaleAfter([&] { scene.Load("", "https://example.test/1"); }) == 1.0);

        WKViewSetPageScaleFactor(scene.view, 2.0);
        WKViewSetViewScaleFactor(scene.view, 3.0);
        WKPageTerminate(scene.page);
        const bool hides = version == 0x05000000u;
        Require(WKViewGetPageScaleFactor(scene.view) == (hides ? 1.0 : 2.0) && WKViewGetViewScaleFactor(scene.view) == (hides ? 1.0 : 3.0));
        Require(WKPageGetScaleFactor(scene.page) == 2.0);
    }
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        const std::string atCommit = version == 0x05000000u ? "2 2" : "1 1";
        std::string scales;
        const auto note = [&scales](Scene& at) { scales += (scales.empty() ? "" : " ") + std::to_string(static_cast<int>(WKPageGetScaleFactor(at.page))); };
        const auto scalesOf = [&](Scene& scene, const std::function<void()>& load) {
            scales.clear();
            for (const auto event : {Commit, Parsed, Finish}) {
                if (!scene.hooks[event]) scene.hooks[event] = note;
            }
            load();
            scene.Turn();
            note(scene);
            return scales;
        };
        const auto set = [](double scale) { return [scale](Scene& at) { WKViewSetPageScaleFactor(at.view, scale); }; };

        const std::initializer_list<const char*> items = {"https://example.test/x", "https://example.test/y"};
        ItemScene scene("scale of alternate pages for an item", items, nullptr, false);
        const auto takeItem = [&] {
            scene.Answer([](Scene& at) { LoadAlternate(at, "", "https://example.test/2", "https://example.test/x"); });
            WKPageGoBack(scene.page);
        };
        set(2.0)(scene);
        Require(scalesOf(scene, takeItem) == atCommit + " 2 2" && ListText(scene.page) == "0/1 forward 'H/x' '' 'H/x'");
        set(3.0)(scene);
        Require(scalesOf(scene, [&] { LoadAlternate(scene, "", "https://example.test/3", "https://example.test/x"); }) == (version == 0x05000000u ? "3 3 3 3" : "1 1 3 3"));
        set(4.0)(scene);
        Require(scalesOf(scene, [&] { LoadAlternate(scene, "", "https://example.test/4", "https://example.test/z"); }) == "1 1 1 1");

        ItemScene late("scale set while an alternate page for an item is committed", items, nullptr, false);
        set(2.0)(late);
        late.hooks[Commit] = set(3.0);
        Require(scalesOf(late, [&] {
            late.Answer([](Scene& at) { LoadAlternate(at, "", "https://example.test/2", "https://example.test/x"); });
            WKPageGoBack(late.page);
        }) == "3 2 3");

        Scene plain("scale set while a page starts and is committed");
        plain.hooks[Start] = set(3.0);
        Require(scalesOf(plain, [&] { plain.Load("<p>one"); }) == "1 1 1 3");
        plain.hooks[Commit] = set(4.0);
        Require(scalesOf(plain, [&] { plain.Load("<p>two", "https://example.test/2"); }) == "1 1 4");

        Scene first("scale set while the first page is committed");
        first.hooks[Commit] = set(4.0);
        Require(scalesOf(first, [&] { first.Load("<p>one"); }) == "4 4 4");

        ItemScene ended("scale of an alternate page for an item in a new process", items, nullptr, false);
        ended.navigationType = 5;
        set(2.0)(ended);
        ended.Turn();
        WKPageTerminate(ended.page);
        set(5.0)(ended);
        Require(scalesOf(ended, [&] {
            ended.Answer([](Scene& at) { LoadAlternate(at, "", "https://example.test/2", "https://example.test/x"); });
            WKPageGoBack(ended.page);
        }) == (version == 0x05000000u ? "5 5 1 1" : "1 1 1 1"));
    }
}

void TestProcessSwapSites() {
    enum Swap : unsigned { Never = 0, In610 = 1, In613 = 2, In616 = 4, Since613 = In613 | In616, Always = In610 | Since613 };
    struct Case {
        std::vector<const char*> addresses;
        unsigned swaps;
    };
    const Case cases[] = {
        {{"https://a.test/1", "https://a.test/2"}, Never},
        {{"https://a.example.com/1", "https://b.example.com/2"}, Never},
        {{"http://a.test/1", "https://A.TEST:8080/2"}, Never},
        {{"https://a.test/1", "https://b.test/2"}, Always},
        {{"https://xa.test/1", "https://a.test/2"}, Always},
        {{"https://a.test./1", "https://a.test/2"}, Always},
        {{"https://one.co.uk/1", "https://two.co.uk/2"}, Always},
        {{"https://a.one.co.uk/1", "https://one.co.uk/2"}, Never},
        {{"https://co.uk/1", "https://one.co.uk/2"}, Always},
        {{"https://one.co.uk/1", "https://co.uk/2"}, Never},
        {{"https://10.0.0.1/1", "https://10.0.0.1/2"}, Never},
        {{"https://10.0.0.1/1", "https://10.0.0.2/2"}, Always},
        {{"http://localhost/1", "http://a.localhost/2"}, Always},
        {{"https://a.test/1", "about:blank"}, Never},
        {{"about:blank", "https://a.test/2"}, Never},
        {{"https://a.test/1", "data:text/html,x"}, Never},
        {{"data:text/html,x", "https://a.test/2"}, Always},
        {{"foo://x/1", "foo://y/2"}, In610},
        {{"foo://x/1", "bar://x/2"}, Never},
        {{"foo://x/1", "bar://y/2"}, Always},
        {{"file:///a", "https://a.test/2"}, Always},
        {{"https://a.test/1", "file:///a"}, Always},
        {{"https://a.test/1", "https://"}, Never},
        {{"https://", "https://a.test/2"}, Never},
        {{"https://a.test/1", "about:blank", "https://b.test/3"}, In616},
        {{"https://a.example.com/1", "about:blank", "https://b.example.com/3"}, Never},
        {{"file:///a", "about:blank", "https://a.test/3"}, In616},
        {{"about:blank", "https://a.test/2", "https://b.test/3"}, Always},
        {{"foo://x/1", "about:blank", "foo://y/3"}, In616},
        {{"file:///a", "about:blank", "https://a.test./3"}, Never},
        {{"https://a.test/1", "about:blank", "file:///b"}, Never},
        {{"https://a.test/1", "blob:https://a.test/2"}, Never},
        {{"https://a.test/1", "blob:https://b.test/2"}, Always},
        {{"https://a.test/1", "blob:https://a.test:81/2"}, Always},
        {{"http://a.test/1", "blob:https://a.test/2"}, Always},
        {{"blob:https://a.test/1", "https://a.test/2"}, Always},
    };
    for (std::size_t version = 0; version < std::size(kSdkVersions); ++version) {
        const ProgramOf program(kSdkVersions[version]);
        for (const auto& [addresses, swaps] : cases) {
            const auto name = std::string("process swap ") + std::to_string(version) + " from " + addresses[addresses.size() - 2] + " to " + addresses.back();
            currentScene = name.c_str();
            const SwappingContext context;
            const auto view = context.Open();
            const auto* page = WKViewGetPage(view.Get());
            for (std::size_t index = 0; index + 1 < addresses.size(); ++index) Require(!LoadSwapsProcess(page, addresses[index]));
            Require(LoadSwapsProcess(page, addresses.back()) == ((swaps >> version & 1) != 0));
        }
    }
}

std::u16string TitleUnits(const void* page) {
    const Owned title(WKPageCopyTitle(page));
    std::vector<unsigned short> units(title.Get() ? WKStringGetLength(title.Get()) : 0);
    if (!units.empty()) WKStringGetCharacters(title.Get(), units.data(), units.size());
    return {units.begin(), units.end()};
}

struct VersionedText {
    std::string_view bytes;
    const char* encoding;
    std::u16string_view in610;
    std::u16string_view later;
};

void TestDecodingByVersion() {
    constexpr VersionedText Cases[] = {
        {"<\0t\0i\0t\0l\0e\0>\0\x3d\xd8" "a\0"sv, "utf-16le", u"\xd83d" u"a", u"\xfffd" u"a"},
        {"<\0t\0i\0t\0l\0e\0>\0\0\xde" "a\0"sv, "utf-16le", u"\xde00" u"a", u"\xfffd" u"a"},
        {"\0<\0t\0i\0t\0l\0e\0>\0a\xd8\x3d"sv, "utf-16be", u"a\xd83d", u"a\xfffd"},
        {"<\0t\0i\0t\0l\0e\0>\0a\0="sv, "utf-16le", u"a", u"a\xfffd"},
        {"<\0t\0i\0t\0l\0e\0>\0\x3d\xd8\0\xde"sv, "utf-16le", u"\xd83d\xde00", u"\xd83d\xde00"},
        {"<title>a\xf0" "b"sv, "utf-8", u"a\xfffd", u"a\xfffd" u"b"},
        {"<title>a\xe2\xc3"sv, "utf-8", u"a\xfffd", u"a\xfffd\xfffd"},
        {"<title>a\xf0" "bcd"sv, "utf-8", u"a\xfffd" u"bcd", u"a\xfffd" u"bcd"},
        {"<title>a\xe2\x82\xe2"sv, "utf-8", u"a\xfffd\xfffd", u"a\xfffd\xfffd"},
        {"<title>a\xf0\x9f\x98"sv, "utf-8", u"a\xfffd", u"a\xfffd"},
        {"<meta http-equiv=content-type content='charset=utf-8' charset=latin1><title>\xc3\xa9"sv, nullptr, u"\xe9", u"\xc3\xa9"},
        {"<meta content='charset=latin1' charset=utf-8><title>\xc3\xa9"sv, nullptr, u"\xc3\xa9", u"\xe9"},
        {"<meta charset content='charset=utf-8' http-equiv=content-type><title>\xc3\xa9"sv, nullptr, u"\xe9", u"\xc3\xa9"},
        {"<meta charset content='charset=utf-8'><title>\xc3\xa9"sv, nullptr, u"\xc3\xa9", u"\xc3\xa9"},
        {"<meta http-equiv=content-type content='charset=utf-8' content=x><title>\xc3\xa9"sv, nullptr, u"\xe9", u"\xc3\xa9"},
        {"<meta charset=utf-8 http-equiv=content-type content='charset=latin1'><title>\xc3\xa9"sv, nullptr, u"\xe9", u"\xe9"},
    };
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        for (const VersionedText& test : Cases) {
            Scene scene("text that the versions decode in different ways");
            LoadBytes(scene, test.bytes, "text/html", test.encoding);
            scene.Turn();
            Require(TitleUnits(scene.page) == (version == 0x05000000 ? test.in610 : test.later));
        }
    }
}

void TestProcessSwapAfterTwoSites() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        currentScene = "process swap of a process that showed two sites";
        for (const char* address : {"https://a.test/4", "https://b.test/4"}) {
            const SwappingContext context;
            const Owned preferences(WKPreferencesCreate());
            WKPreferencesSetProcessSwapOnNavigationEnabled(preferences.Get(), false);
            WKPageConfigurationSetPreferences(context.configuration.Get(), preferences.Get());
            const auto view = context.Open();
            const auto* page = WKViewGetPage(view.Get());
            for (const char* earlier : {"https://a.test/1", "https://b.test/2", "about:blank"}) Require(!LoadSwapsProcess(page, earlier));
            WKPageConfigurationSetPreferences(context.configuration.Get(), context.preferences.Get());
            const auto other = context.Open();
            Require(LoadSwapsProcess(page, address) == (version == 0x09000000));
        }
    }
}

void TestProcessSwapOfRelatedPages() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        currentScene = "process swap of a related page";
        const auto swaps = [](const char* first, const char* address, bool isClosed) {
            const SwappingContext context;
            const auto view = context.Open();
            const auto* page = WKViewGetPage(view.Get());
            if (first) Require(!LoadSwapsProcess(page, first));
            const auto related = context.Open(page);
            Require(WKPageGetProcessIdentifier(page) == WKPageGetProcessIdentifier(WKViewGetPage(related.Get())));
            if (isClosed) WKPageClose(page);
            return LoadSwapsProcess(WKViewGetPage(related.Get()), address);
        };
        Require(!swaps(nullptr, "https://b.test/2", false));
        Require(!swaps("https://a.example.com/1", "https://b.example.com/2", false));
        Require(swaps("https://a.test/1", "https://b.test/2", false));
        Require(swaps("https://a.test/1", "https://b.test/2", true));

        const SwappingContext context;
        const auto view = context.Open();
        const auto* page = WKViewGetPage(view.Get());
        Require(!LoadSwapsProcess(page, "https://a.test/1"));
        const auto related = context.Open(page);
        Require(!LoadSwapsProcess(WKViewGetPage(related.Get()), "https://a.test/2") && !LoadSwapsProcess(page, "about:blank"));
        Require(LoadSwapsProcess(WKViewGetPage(related.Get()), "https://b.test/4"));

        const SwappingContext otherContext;
        const auto closed = otherContext.Open();
        Require(!LoadSwapsProcess(WKViewGetPage(closed.Get()), "https://a.test/1"));
        WKPageClose(WKViewGetPage(closed.Get()));
        RunUntilIdle();
        const auto late = otherContext.Open(WKViewGetPage(closed.Get()));
        Require(!LoadSwapsProcess(WKViewGetPage(late.Get()), "https://b.test/2"));
    }
}

void TestRelatedPageOfAnotherContext() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        currentScene = "related page of another context";
        const auto swaps = [](bool isFirst) {
            const SwappingContext first;
            const SwappingContext second;
            WKPreferencesSetProcessSwapOnNavigationEnabled((isFirst ? second : first).preferences.Get(), false);
            const auto view = first.Open();
            const auto* page = WKViewGetPage(view.Get());
            Require(!LoadSwapsProcess(page, "https://a.test/1"));
            const auto related = second.Open(page);
            const auto* relatedPage = WKViewGetPage(related.Get());
            Require(WKPageGetContext(relatedPage) == first.context.Get());
            if (LoadSwapsProcess(relatedPage, "https://b.test/2")) return true;
            WKPageClose(page);
            WKPageTerminate(relatedPage);
            WKPageLoadHTMLString(relatedPage, Text("<title>x</title>").Get(), Address("https://c.test/3").Get());
            RunUntilIdle();
            Require(Quoted(Owned(WKPageCopyTitle(relatedPage))) == "'x'" && WKPageGetContext(relatedPage) == first.context.Get());
            return false;
        };
        Require(swaps(true) && !swaps(false));
    }
}

void TestProcessSwapInASingleProcess() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        currentScene = "process swap in a context with a single process";
        const SwappingContext context(true);
        const auto view = context.Open();
        const auto* page = WKViewGetPage(view.Get());
        Require(!LoadSwapsProcess(page, "https://a.test/1") && !LoadSwapsProcess(page, "https://b.test/2"));

        const auto useInNewProcess = [](const void*, const void*, const void* listener, const void*, const void*) APS5_VABI { WKFramePolicyListenerUseInNewProcess(listener); };
        WKPageNavigationClientV0 client{};
        client.decidePolicyForNavigationAction = useInNewProcess;
        WKPageSetPageNavigationClient(page, &client.base);
        Require(!LoadSwapsProcess(page, "https://c.test/3"));
        WKContextSetUsesSingleWebProcess(context.context.Get(), false);
        WKPageLoadHTMLString(page, Text("<p>x").Get(), Address("https://c.test/4").Get());
        Require(Stopped(&RunUntilIdle) == "WKFramePolicyListenerUseInNewProcess: a page load not implemented");
    }
}

bool ForcesCompositing(const void* preferencesRef) {
    return static_cast<const NKWebKit::Preferences*>(preferencesRef)->GetBool(u"ForceCompositingMode");
}

void TestConfiguration() {
    currentScene = "configuration";
    const Owned configuration(WKPageConfigurationCreate());
    Require(Faults([&] { WKViewCreate(configuration.Get()); }));

    const Owned context(WKContextCreate());
    const Owned group(WKPageGroupCreateWithIdentifier(Text("group").Get()));
    WKPageConfigurationSetContext(configuration.Get(), context.Get());
    const Owned plain(WKViewCreate(configuration.Get()));
    const auto* defaultGroup = WKPageGetPageGroup(WKViewGetPage(plain.Get()));
    Require(defaultGroup && WKPageGetContext(WKViewGetPage(plain.Get())) == context.Get());
    Require(!ForcesCompositing(WKPageGroupGetPreferences(defaultGroup)));

    WKPageConfigurationSetPageGroup(configuration.Get(), group.Get());
    const Owned view(WKViewCreate(configuration.Get()));
    Require(WKPageGetPageGroup(WKViewGetPage(view.Get())) == group.Get());
    Require(ForcesCompositing(WKPageGroupGetPreferences(group.Get())));
    Require(!WKPageConfigurationGetPreferences(configuration.Get()));
    Require(WKGetTypeID(WKPageGetBackForwardList(WKViewGetPage(view.Get()))) == WKBackForwardListGetTypeID());

    const Owned bare(WKPageGroupCreateWithIdentifier(Text("bare").Get()));
    WKPageGroupSetPreferences(bare.Get(), nullptr);
    WKPageGroupSetPreferences(bare.Get(), nullptr);
    Require(!WKPageGroupGetPreferences(bare.Get()));
    WKPageConfigurationSetPageGroup(configuration.Get(), bare.Get());
    Require(Faults([&] { WKViewCreate(configuration.Get()); }));
    const Owned preferences(WKPreferencesCreate());
    WKPageConfigurationSetPreferences(configuration.Get(), preferences.Get());
    {
        const Owned own(WKViewCreate(configuration.Get()));
        const Owned replacement(WKPreferencesCreate());
        const auto usedPreferences = [&own] { return static_cast<const NKWebKit::Page*>(WKViewGetPage(own.Get()))->preferences.Get(); };
        WKPageGroupSetPreferences(bare.Get(), nullptr);
        Require(!WKPageGroupGetPreferences(bare.Get()) && usedPreferences() == preferences.Get());
        WKPageGroupSetPreferences(bare.Get(), replacement.Get());
        Require(usedPreferences() == replacement.Get());
        Require(Faults([&] { WKPageGroupSetPreferences(bare.Get(), nullptr); }));
        Require(WKPageGroupGetPreferences(bare.Get()) == replacement.Get());
    }
    WKPageGroupSetPreferences(bare.Get(), nullptr);
    Require(!WKPageGroupGetPreferences(bare.Get()));

    const auto* store = WKWebsiteDataStoreGetDefaultDataStore();
    Require(store && WKGetTypeID(store) == WKWebsiteDataStoreGetTypeID() && store == WKContextGetWebsiteDataStore(context.Get()));
}

void TestCallsThatStop() {
    {
        Scene scene("calls on a running page");
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        Require(Stopped([&] { WKPageGetRenderTreeSize(scene.page); }) == "WKPageGetRenderTreeSize not implemented");
        Require(Stopped([&] { WKPageHasVerticalScrollbar(scene.page); }) == "WKPageHasVerticalScrollbar not implemented");
        Require(Stopped([&] { WKPageIsPinnedToTopSide(scene.page); }) == "WKPageIsPinnedToTopSide not implemented");
        Require(Stopped([&] { WKPageGetContentsAsString(scene.page, nullptr, &TakeAnswer); }) == "WKPageGetContentsAsString not implemented");
        Require(Stopped([&] { WKPageSetCustomTextEncodingName(scene.page, Text("utf-8").Get()); }) == "WKPageSetCustomTextEncodingName not implemented");
        Require(WKPageGetPageCount(scene.page) == 0);
        WKPageSetPaginationMode(scene.page, 1);
        Require(Stopped([&] { WKPageGetPageCount(scene.page); }) == "WKPageGetPageCount not implemented");
        WKPageSetPaginationMode(scene.page, 0);
        Require(Stopped([] { WKViewPaint(); }) == "WKViewPaint not implemented");
        Require(Stopped([&] { scene.Load("<p>x", "javascript:x()"); }) == "WKPageLoadHTMLString: a javascript base address not implemented");
        RequireEvents(scene, "");
        scene.Load("<p>x", "https://example.test/a#x");
        Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: a fragment of the address the page shows not implemented");
    }
    {
        Scene scene("user scripts");
        WKPageGroupAddUserScript(WKPageGetPageGroup(scene.page), Text("x()").Get(), nullptr, nullptr, nullptr, 0, 0);
        scene.Load("<p>x");
        Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: user scripts not implemented");
    }
    for (const auto& [source, reason] : std::map<std::string, std::string>{{"@Import 'a.css';", "@import"}, {"p { background: URL(a.png) }", "url("},
             {"p { background: \\75rl(a.png) }", "url("}, {"p { background: image-set('a.png' 1x) }", "image-set("}, {"p { color: red }", ""}}) {
        Scene scene("user style sheets");
        const auto* group = WKPageGetPageGroup(scene.page);
        WKPageGroupAddUserStyleSheet(group, Text("p { color: red }").Get(), nullptr, nullptr, nullptr, 0);
        WKPageGroupAddUserStyleSheet(group, Text(source.c_str()).Get(), nullptr, nullptr, nullptr, 0);
        WKPageLoadPlainTextString(scene.page, Text("x").Get());
        ExpectEvents(Stopped([&] { scene.Turn(); }), reason.empty() ? "no error" : "NKWebKit page load: a user style sheet with the style text " + reason + " not implemented", __LINE__);
        if (reason.empty()) {
            Require(Stopped([&] { WKPageGetContentsAsString(scene.page, nullptr, &TakeAnswer); }) == "WKPageGetContentsAsString not implemented");
            continue;
        }
        WKPageGroupRemoveAllUserStyleSheets(group);
        WKPageLoadPlainTextString(scene.page, Text("x").Get());
        scene.Turn();
        Require(WKFrameGetFrameLoadState(WKPageGetMainFrame(scene.page)) == 2);
    }
    {
        Scene scene("rendering progress");
        WKPageNavigationClientV0 client{};
        client.base = {0, &scene};
        client.renderingProgressDidChange = &Unused;
        WKPageSetPageNavigationClient(scene.page, &client.base);
        scene.Load("<p>x");
        Require(Stopped([&] { scene.Turn(); }) == "WKPageNavigationClient renderingProgressDidChange not implemented");
    }
    {
        currentScene = "injected bundle";
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreateWithInjectedBundlePath(Text("/app0/bundle").Get()));
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        const Owned view(WKViewCreate(configuration.Get()));
        Require(Stopped([&] { WKPageLoadHTMLString(WKViewGetPage(view.Get()), Text("").Get(), nullptr); })
            == "WKPageLoadHTMLString: a context with an injected bundle not implemented");
    }
}

void TestNavigationClientBeforeAnUnreadablePage() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    Require(pages && VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous));
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    const auto pageSize = static_cast<std::size_t>(size);
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0));
    Require(pages != MAP_FAILED && mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    for (const std::uint32_t sdkVersion : {0x05000000U, 0x08000000U, 0x09000000U}) {
        const ProgramOf program(sdkVersion);
        for (const std::size_t callbacksAfterVersion2 : {1, 4}) {
            Scene scene("a navigation client before an unreadable page");
            WKPageNavigationClientV3 client{};
            client.base = {3, &scene};
            client.didStartProvisionalNavigation = &Navigated<Start>;
            const auto size = sizeof(WKPageNavigationClientV2) + callbacksAfterVersion2 * sizeof(WKPageUnusedCallback);
            auto* placed = pages + pageSize - size;
            std::memcpy(placed, &client, size);
            const auto set = [&] { WKPageSetPageNavigationClient(scene.page, reinterpret_cast<const WKPageClientBase*>(placed)); };
            const bool complete = sdkVersion < 0x06000000 || callbacksAfterVersion2 == 4;
            Require(Faults(set) != complete);
            scene.Load("");
            scene.Turn();
            const auto events = scene.TakeEvents();
            Require(events.find("start") != std::string::npos);
            Require((events.find("commit") == std::string::npos) == complete);
        }
    }
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE));
#else
    Require(munmap(pages, 2 * pageSize) == 0);
#endif
}

void TestTypesThatAFrameCanShow() {
    for (const std::uint32_t sdkVersion : {0x05000000U, 0x08000000U, 0x09000000U}) {
        const ProgramOf program(sdkVersion);
        const bool asksThePage = sdkVersion < 0x09000000;
        Scene scene("types that a frame can show");
        scene.Load("<title>x</title>");
        scene.Turn();
        const Owned frame(WKRetain(WKPageGetMainFrame(scene.page)));
        Require(WKFrameCanShowMIMEType(frame.Get(), Text("text/html").Get()) == asksThePage);
        Require(!WKFrameCanShowMIMEType(frame.Get(), Text("text/rtf").Get()));
        if (!asksThePage) Require(!WKFrameCanShowMIMEType(nullptr, nullptr));
        WKRelease(std::exchange(scene.view, nullptr));
        Require(!WKFrameCanShowMIMEType(frame.Get(), Text("text/html").Get()));
    }
}

void TestProgramOfWebKit616() {
    const ProgramOf program(0x09000000);
    const std::string load = "\n. wSec dSec\nstart\n. wNet dNet\ncommit\n. wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish\n. wTitle dTitle";
    const auto open = [](Scene& scene, Scene::Hook hook) {
        scene.ListenToNavigation(true);
        scene.hooks[Policy] = std::move(hook);
        scene.Load("<title>x</title>");
    };
    const auto use = [](Scene& scene) { WKFramePolicyListenerUse(scene.listener); };
    {
        Scene scene("no certificate information");
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, kLoadCall + load);
        Require(!WKFrameGetCertificateInfo(WKPageGetMainFrame(scene.page)));
    }
    {
        Scene scene("stop overtakes use");
        open(scene, [](Scene& at) { WKFramePolicyListenerUse(at.listener); WKPageStopLoading(at.page); });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy");
        Require(PageText(scene.page) == "active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | frame finished url - prov - title '' type ''");
        scene.hooks[Policy] = use;
        scene.Load("<title>x</title>", "https://example.test/2");
        scene.Turn();
        RequireEvents(scene, "\n. wAct dAct\npolicy" + load);
    }
    {
        Scene scene("stop a turn after use");
        open(scene, [](Scene& at) {
            WKFramePolicyListenerUse(at.listener);
            struct Stop {
                static void APS5_VABI Run(void* page) { WKPageStopLoading(page); }
            };
            WKRunLoopCallOnMainThread(&Stop::Run, const_cast<void*>(at.page));
        });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\n. wSec dSec\nstart\n. wNet dNet wNet dNet wLoad wAct wSec dSec dAct dLoad"
            "\nfail 'WebKitErrorDomain' 302 'Load request cancelled' 'H/a'\n. wProg dProg");
    }
    {
        Scene scene("load overtakes use");
        open(scene, [&use](Scene& at) {
            WKFramePolicyListenerUse(at.listener);
            at.hooks[Policy] = use;
            at.Load("<title>x</title>", "https://example.test/2");
        });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\n. wAct dAct\npolicy" + load);
        Require(PageText(scene.page).starts_with("active 'H/2'"));
    }
    {
        Scene scene("ignore does not wait");
        open(scene, [](Scene& at) { WKFramePolicyListenerIgnore(at.listener); });
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy\n. wLoad wAct wProg dProg dAct dLoad");
    }
    {
        Scene scene("stop the frame");
        open(scene, [](Scene& at) { WKFramePolicyListenerUse(at.listener); WKFrameStopLoading(WKPageGetMainFrame(at.page)); });
        scene.hooks[Start] = [](Scene& at) { WKFrameStopLoading(WKPageGetMainFrame(at.page)); };
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + "\npolicy" + load);
    }
    {
        Scene scene("stop overtakes an alternate page");
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, "<title>gone</title>", "https://example.test/base", "https://example.test/gone");
        WKPageStopLoading(scene.page);
        scene.Turn();
        RequireEvents(scene, kLoadCall + load);
        Require(PageText(scene.page).starts_with("active 'H/gone' prov - comm 'H/base' pend - title 'gone' prog 1.00"));
    }
    {
        Scene scene("load overtakes an alternate page");
        ListenToAlternateNavigation(scene);
        scene.hooks[Policy] = use;
        LoadAlternate(scene, "<title>gone</title>", "https://example.test/base", "https://example.test/gone");
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, std::string(kLoadCall) + " wAct dAct\npolicy\n. wAct wSec dSec dAct" + load.substr(load.find("\nstart")));
        Require(PageText(scene.page).starts_with("active 'H/gone' prov - comm 'H/base' pend - title 'gone' prog 1.00"));
    }
    {
        Scene scene("presentation without a process");
        const Presentation presentation{scene, "answer"};
        presentation.Ask();
        RequireEvents(scene, "\nanswer");
    }
    for (const bool closes : {false, true}) {
        Scene scene(closes ? "presentation of a closed page" : "presentation of an ended process");
        const Presentation inner{scene, "inner"};
        const Presentation outer{scene, "outer", &inner};
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        outer.Ask();
        scene.Turn();
        RequireEvents(scene, "\nouter\ninner");
        inner.Ask();
        outer.Ask();
        closes ? WKPageClose(scene.page) : WKPageTerminate(scene.page);
        RequireEvents(scene, std::string("\nouter\ninner") + (closes ? "" : "\nterminated\n. wTitle wAct wSec wProg dProg dSec dAct dTitle"));
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        Scene scene("long title of a back-forward item");
        ListenToAlternateNavigation(scene);
        LoadAlternate(scene, ("<title>" + std::string(1200, 'x') + "</title>").c_str(), "https://example.test/base", "https://example.test/gone");
        scene.Turn();
        Require(ListText(scene.page) == "0/0 'H/gone' '" + std::string(1000, 'x') + "' 'H/gone'");
    }
    {
        PolicyScene scene("a policy client upstream refuses");
        Require(Faults([&] { scene.ListenToPolicy(2, false, false, true); }));
        scene.ListenToPolicy(3, false, false, true);
    }
}

void TestPageOfAnyProgram() {
    constexpr std::string_view html = "<meta name=viewport content='width=320'><title>x</title><p>y";
    Scene scene("a page of a program of any WebKit");
    scene.Load(html.data());
    scene.Turn();
    Text8 text;
    Text8 data;
    WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &text, &TakeText);
    WKFrameGetMainResourceData(WKPageGetMainFrame(scene.page), &TakeBytes, &data);
    scene.Turn();
    RequireSame(text, html, __LINE__);
    RequireSame(data, html, __LINE__);
    Require(PageText(scene.page) == "active 'H/a' prov - comm 'H/a' pend - title 'x' prog 1.00 | frame finished url 'H/a' prov - title 'x' type 'text/html'");
    WKPageLoadPlainTextString(scene.page, Text("<b>").Get());
    scene.Turn();
    Require(ContentsOf(scene.page) == "'<b>'");
}

struct Asked {
    Scene& scene;
    const char* name;
    Scene::Hook hook = nullptr;

    void Ask(void (APS5_VABI *question)(const void*, void*, WKResultErrorFunction)) { question(scene.page, this, &Answered); }

    static void APS5_VABI Answered(const void* answer, const void* error, void* context) {
        const auto& asked = *static_cast<const Asked*>(context);
        std::string text;
        if (!answer) text = " null";
        else if (WKGetTypeID(answer) == WKDataGetTypeID()) text = " data " + std::to_string(WKDataGetSize(answer));
        else text = " " + Quoted(Owned(WKRetain(answer)));
        asked.scene.Add(asked.name + text + (error ? ErrorText(error) : ""));
        if (asked.hook) asked.hook(asked.scene);
    }
};

bool IsFrameOfEndedPage(const Scene& scene, const void* frame) {
    return frame == scene.listener && !WKFrameGetPage(frame) && FrameText(frame) == "frame committed url 'H/2' prov - title '' type 'text/html'"
        && PageText(scene.page) == "active - prov - comm - pend - title '' prog 0.00 | no frame";
}

void TestAnswersAtACommit() {
    const ProgramOf program(0x03200000);
    {
        currentScene = "an answer at a commit ends the process and loads an address of another site";
        const SwappingContext context;
        const auto closed = context.Open();
        const auto* closedPage = WKViewGetPage(closed.Get());
        Require(!LoadSwapsProcess(closedPage, "https://a.test/1"));
        const auto view = context.Open(closedPage);
        const auto* page = WKViewGetPage(view.Get());
        WKPageClose(closedPage);
        Require(!LoadSwapsProcess(page, "https://a.test/2"));

        WKPageNavigationClientV0 client{};
        client.didStartProvisionalNavigation = [](const void* started, const void*, const void*, const void*) APS5_VABI {
            WKPageSetPageNavigationClient(started, nullptr);
            WKPageGetSamplingProfilerOutput(started, const_cast<void*>(started), [](const void*, const void* error, void* asked) APS5_VABI {
                Require(error != nullptr);
                WKPageTerminate(asked);
                WKPageLoadHTMLString(asked, Text("<title>x</title>").Get(), Address("https://b.test/4").Get());
            });
        };
        WKPageSetPageNavigationClient(page, &client.base);
        const auto process = WKPageGetProcessIdentifier(page);
        WKPageLoadHTMLString(page, Text("<title>y</title>").Get(), Address("https://a.test/3").Get());
        Require(Stopped(&RunUntilIdle) == "no error" && Quoted(Owned(WKPageCopyTitle(page))) == "'x'");
        Require(WKPageGetProcessIdentifier(page) != 0 && WKPageGetProcessIdentifier(page) != process);
        Require(LoadSwapsProcess(page, "https://c.test/5"));
    }
    const std::string untilCommit = std::string(kNextLoadCall) + "\nstart\n. wNet dNet";
    const std::string afterEnd = "\n. wTitle wLoad wAct wSec wProg wNet wCert dCert dNet dProg dSec dAct dLoad dTitle";
    const auto terminate = [](Scene& at) { WKPageTerminate(at.page); };
    {
        Scene scene("the first of three answers at a commit ends the process");
        Asked bytecode{scene, "bytecode", terminate};
        Asked samples{scene, "samples"};
        Asked selection{scene, "selection"};
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        WKViewSetPageScaleFactor(scene.view, 2.0);
        scene.hooks[Start] = [&](Scene& at) {
            at.listener = WKRetain(WKPageGetMainFrame(at.page));
            bytecode.Ask(WKPageGetBytecodeProfile);
            samples.Ask(WKPageGetSamplingProfilerOutput);
            selection.Ask(WKPageGetSelectionAsWebArchiveData);
        };
        scene.hooks[Commit] = [](Scene& at) { Require(IsFrameOfEndedPage(at, at.listener)); };
        scene.Load("<title>y</title>", "https://example.test/2");
        scene.Turn();
        RequireEvents(scene, untilCommit + "\nbytecode '' '' 0 '' ''\nsamples '' '' 0 '' ''\nselection null '' 0 '' ''\nterminated" + afterEnd + "\ncommit");
        Require(!scene.hooks[Commit]);

        scene.hooks[Start] = [](Scene& at) { Require(WKViewGetPageScaleFactor(at.view) == 2.0); };
        scene.Load("<title>x</title>");
        scene.Turn();
        Require(!scene.hooks[Start] && WKViewGetPageScaleFactor(scene.view) == 1.0);
    }
    {
        Scene scene("the contents are asked for right before a commit");
        Asked contents{scene, "contents"};
        WKPageLoadPlainTextString(scene.page, Text("1").Get());
        scene.Turn();
        scene.TakeEvents();
        scene.hooks[Start] = [&](Scene&) { contents.Ask(WKPageGetContentsAsString); };
        WKPageLoadPlainTextString(scene.page, Text("2").Get());
        scene.Turn();
        RequireEvents(scene, "\n. wLoad wProg dProg dLoad\nstart\ncontents '' '' 0 '' ''\n. wCert dCert\ncommit\nparsed\n. wProg dProg wLoad dLoad\nfinish");
    }
    {
        Scene scene("a loader client learns of a commit after an answer that ends the process");
        Asked samples{scene, "samples", terminate};
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        scene.hooks[FrameStart] = [&](Scene& at) {
            at.listener = WKRetain(WKPageGetMainFrame(at.page));
            samples.Ask(WKPageGetSamplingProfilerOutput);
        };
        WKPageLoaderClientV0 client{};
        client.base.clientInfo = &scene;
        client.didStartProvisionalLoadForFrame = &FrameLoaded<FrameStart>;
        client.didCommitLoadForFrame = [](const void* page, const void* frame, const void*, const void* clientInfo) APS5_VABI {
            auto& at = SceneOf(clientInfo);
            Require(IsFrameOfEndedPage(at, frame));
            at.Happened(FrameCommit, page);
        };
        WKPageSetPageLoaderClient(scene.page, &client.base);
        scene.Load("<title>y</title>", "https://example.test/2");
        scene.Turn();
        RequireEvents(scene, std::string(kNextLoadCall) + "\nframe start\n. wNet dNet\nsamples '' '' 0 '' ''" + afterEnd + "\nframe commit");
    }
}

template <typename TCall>
std::string ErrorOf(TCall&& call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return "no error";
}

Scene::Hook Throwing(const char* error) {
    return [error](Scene&) { throw std::runtime_error(error); };
}

void TestCallbacksThatThrow() {
    const std::string endedPage = "active - prov - comm - pend - title '' prog 0.00 | no frame";
    const auto open = [](Scene& scene) {
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
    };
    const auto ask = [](Asked& first, Asked& second) {
        first.Ask(WKPageGetSamplingProfilerOutput);
        second.Ask(WKPageGetSamplingProfilerOutput);
    };
    for (const std::uint32_t sdkVersion : {0x05000000, 0x06000000, 0x09000000}) {
        const ProgramOf program(sdkVersion);
        const bool isOf610 = sdkVersion < 0x06000000;
        const std::string noAnswer = isOf610 ? " '' '' 0 '' ''" : " ''";
        const auto answers = "\none" + noAnswer + "\ntwo" + noAnswer;
        {
            Scene first("answers and a client throw while the process ends");
            Scene second("another page while the process ends", false, first.page);
            open(first);
            open(second);
            const Owned frame(WKRetain(WKPageGetMainFrame(second.page)));
            Asked one{first, "one", Throwing("one")};
            Asked two{first, "two"};
            Asked three{second, "one", Throwing("three")};
            Asked four{second, "two"};
            ask(one, two);
            ask(three, four);
            first.hooks[Terminated] = Throwing("terminated");
            first.stateHooks[TitleChanged] = Throwing("title");
            Require(ErrorOf([&] { WKPageTerminate(first.page); }) == "one");
            Require(first.TakeEvents().starts_with(answers + "\nterminated\n. wTitle") && second.TakeEvents().starts_with(answers));
            Require(PageText(first.page) == endedPage && PageText(second.page) == endedPage && !WKFrameGetPage(frame.Get()));
            Require(ErrorOf(&RunUntilIdle) == "no error");
            for (auto* scene : {&second, &first}) {
                open(*scene);
                Require(Quoted(Owned(WKPageCopyTitle(scene->page))) == "'x'");
            }
        }
        {
            Scene first("a state client throws while the process ends");
            Scene second("another page that waits for a policy", false, first.page);
            for (auto* scene : {&first, &second}) {
                scene->ListenToNavigation(true);
                open(*scene);
            }
            const Owned frame(WKRetain(WKPageGetMainFrame(second.page)));
            first.stateHooks[LoadingChanged] = Throwing("state");
            Require(ErrorOf([&] { WKPageTerminate(first.page); }) == "state");
            Require(PageText(first.page) == endedPage && PageText(second.page) == endedPage && !WKFrameGetPage(frame.Get()));
            Require(ErrorOf(&RunUntilIdle) == "no error");
        }
        for (const bool isReleased : {false, true}) {
            Scene kept("a page beside one that ends while an answer throws");
            Scene closed("an answer throws while the page ends", false, kept.page);
            open(kept);
            open(closed);
            Asked one{closed, "one", Throwing("one")};
            Asked two{closed, "two"};
            ask(one, two);
            const auto end = [&] { isReleased ? WKRelease(std::exchange(closed.view, nullptr)) : WKPageClose(closed.page); };
            const bool throwsAtOnce = isOf610 && !isReleased;
            Require(ErrorOf(end) == (throwsAtOnce ? "one" : "no error"));
            Require(RelatedPages(kept.page) == 0);
            Require(throwsAtOnce || ErrorOf(&RunUntilIdle) == "one");
            Require(ErrorOf(&RunUntilIdle) == "no error");
            RequireEvents(closed, answers);
            Require(ErrorOf([&] { WKPageTerminate(kept.page); }) == "no error" && PageText(kept.page) == endedPage);
        }
        {
            Scene scene("an answer throws at the release of the only page");
            open(scene);
            Asked one{scene, "one", Throwing("one")};
            Asked two{scene, "two"};
            ask(one, two);
            Require(ErrorOf([&] { WKRelease(std::exchange(scene.view, nullptr)); }) == "no error");
            Require(ErrorOf(&RunUntilIdle) == "one" && ErrorOf(&RunUntilIdle) == "no error");
            RequireEvents(scene, answers);
        }
        for (const bool isReleased : {false, true}) {
            if (isOf610) continue;
            Scene scene("an answer throws after the process ended while it started");
            scene.Load("<title>x</title>");
            Asked one{scene, "one", Throwing("one")};
            Asked two{scene, "two"};
            ask(one, two);
            WKPageTerminate(scene.page);
            scene.TakeEvents();
            if (isReleased) {
                Require(ErrorOf([&] { WKRelease(std::exchange(scene.view, nullptr)); }) == "no error" && ErrorOf(&RunUntilIdle) == "one");
                RequireEvents(scene, answers);
                continue;
            }
            scene.Turn();
            scene.stateHooks[ProcessesSwapped] = Throwing("swap");
            Require(ErrorOf([&] { scene.Load("<title>y</title>"); }) == "one");
            RequireEvents(scene, answers + "\n. " + kStateNames[ProcessesSwapped]);
            open(scene);
            Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
        }
        if (isOf610) {
            Scene scene("an answer throws at a commit");
            open(scene);
            Asked one{scene, "one", Throwing("one")};
            Asked two{scene, "two"};
            scene.hooks[Start] = [&](Scene&) { ask(one, two); };
            scene.Load("<title>y</title>", "https://example.test/2");
            Require(ErrorOf(&RunUntilIdle) == "one");
            Require(scene.TakeEvents().ends_with(answers));
            Require(FrameText(WKPageGetMainFrame(scene.page)) == "frame committed url 'H/2' prov - title '' type 'text/html'");
            Require(ErrorOf(&RunUntilIdle) == "no error" && scene.TakeEvents().ends_with("\nfinish"));
            Require(PageText(scene.page).starts_with("active 'H/2' prov - comm 'H/2' pend - title 'y' prog 1.00"));
        }
    }
}

void APS5_VABI ThrowAtAListChange(const void* page, const void*, const void*, const void*) {
    WKPageSetPageLoaderClient(page, nullptr);
    throw std::runtime_error("list");
}

void TestLoadAfterAMoveThatThrew() {
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        ItemScene scene("a load after a move in the list whose callback threw", {"https://example.test/x", "https://example.test/y"}, nullptr, false);
        WKPageLoaderClientV6 client{};
        client.base = {6, &scene};
        client.didChangeBackForwardList = &ThrowAtAListChange;
        WKPageSetPageLoaderClient(scene.page, &client.base);
        WKPageGoBack(scene.page);
        Require(ErrorOf(&RunUntilIdle) == "list" && ErrorOf(&RunUntilIdle) == "no error");
        scene.navigationType = 5;
        WKPageSetPageNavigationClient(scene.page, nullptr);
        WKPageLoadPlainTextString(scene.page, Text("z").Get());
        scene.Turn();
        Require(ContentsOf(scene.page) == "'z'");
    }
}

void APS5_VABI PresentedAndThrew(const void*, void* context) {
    static_cast<Scene*>(context)->Add("presented");
    throw std::runtime_error("presented");
}

void APS5_VABI LogAndThrow(const void* page, const void* message, const void* description, const void* clientInfo) {
    LogMessage(page, message, description, clientInfo);
    throw std::runtime_error("log");
}

void ThrowAtEveryFinish(Scene& scene) {
    scene.hooks[Finish] = &ThrowAtEveryFinish;
    throw std::runtime_error("finish");
}

void TestPageControlsAfterACallbackThrew() {
    const std::string endedPage = "active - prov - comm - pend - title '' prog 0.00 | no frame";
    const auto open = [](Scene& scene) {
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
    };
    for (const auto version : kSdkVersions) {
        const ProgramOf program(version);
        const bool answersAtTheEnd = version == 0x09000000u;
        const std::string presented = answersAtTheEnd ? "presented" : "no error";
        const auto load = [](Scene& scene, const std::string& name) { LoadAlternate(scene, "", "https://example.test/", ("https://example.test/" + name).c_str()); };
        const auto askAndThrow = [](Scene& scene) { WKPageCallAfterNextPresentationUpdate(scene.page, &scene, &PresentedAndThrew); };
        {
            Scene first("a presentation answer throws");
            Scene second("the presentation answer of another page");
            open(first);
            open(second);
            const Presentation behind{second, "behind"};
            askAndThrow(first);
            behind.Ask();
            Require(ErrorOf(&RunUntilIdle) == "presented" && ErrorOf(&RunUntilIdle) == "no error");
            RequireEvents(first, "\npresented");
            RequireEvents(second, "\nbehind");
        }
        for (const bool logs : {false, true}) {
            Scene kept("a page beside one that closes while a callback throws");
            Scene closed("a callback throws while the page closes", false, kept.page);
            open(kept);
            open(closed);
            const Owned inspector(WKRetain(WKPageGetInspector(closed.page)));
            if (logs) {
                ListenToLogs(closed, &LogAndThrow);
                closed.hooks[Commit] = [](Scene& at) { WKPageClose(at.page); };
                closed.Load("<title>y</title>", "https://example.test/2");
                Require(ErrorOf(&RunUntilIdle) == "log");
            } else {
                askAndThrow(closed);
                Require(ErrorOf([&] { WKPageClose(closed.page); }) == presented);
            }
            Require(WKPageIsClosed(closed.page) && !WKInspectorGetPage(inspector.Get()) && !WKPageGetMainFrame(closed.page));
            Require(RelatedPages(kept.page) == 0 && WKPageGetProcessIdentifier(closed.page) == 0);
            closed.TakeEvents();
            Require(ErrorOf(&RunUntilIdle) == "no error");
            RequireEvents(closed, "");
            open(kept);
            Require(Quoted(Owned(WKPageCopyTitle(kept.page))) == "'x'");
        }
        {
            Scene first("a presentation answer throws while the process ends");
            Scene second("another page while the presentation answer throws", false, first.page);
            open(first);
            open(second);
            askAndThrow(second);
            Require(ErrorOf([&] { WKPageTerminate(first.page); }) == presented);
            Require(PageText(first.page) == endedPage && PageText(second.page) == endedPage);
            for (auto* scene : {&first, &second}) {
                scene->TakeEvents();
                open(*scene);
                Require(Quoted(Owned(WKPageCopyTitle(scene->page))) == "'x'");
            }
        }
        {
            Scene scene("the finish of an alternate page for a failed load throws");
            ListenToAlternateNavigation(scene);
            ListenToLogs(scene, &LogMessage);
            scene.hooks[Fail] = [&](Scene& at) { load(at, "three"); };
            scene.hooks[Finish] = &ThrowAtEveryFinish;
            load(scene, "one");
            load(scene, "two");
            Require(ErrorOf(&RunUntilIdle) == "finish");
            for (auto error = ErrorOf(&RunUntilIdle); error != "no error"; error = ErrorOf(&RunUntilIdle))
                Require(error == "finish");
            Require(ListText(scene.page).ends_with("'H/three' '' 'H/three'"));
            scene.hooks.clear();
            scene.TakeEvents();
            load(scene, "four");
            scene.Turn();
            Require(ListText(scene.page).ends_with("'H/four' '' 'H/four'"));
            Require(scene.TakeEvents().find("'canceled") == std::string::npos);
        }
        {
            Scene scene("the failure of a load throws");
            ListenToAlternateNavigation(scene);
            scene.hooks[Fail] = Throwing("fail");
            load(scene, "one");
            load(scene, "two");
            Require(ErrorOf(&RunUntilIdle) == "fail" && ErrorOf(&RunUntilIdle) == "no error");
            load(scene, "three");
            load(scene, "four");
            scene.Turn();
            Require(ListText(scene.page).ends_with("'H/four' '' 'H/four'"));
        }
        {
            ItemScene scene("a message that stops before others that wait for the list");
            scene.Answer(&Ignore);
            WKPageGoBack(scene.page);
            scene.Load("", "https://example.test/#x");
            LoadAlternate(scene, "", "https://example.test/", "https://example.test/z");
            Require(Stopped([&] { scene.Turn(); }) == "NKWebKit page load: a fragment of the address the page shows not implemented");
            Require(ErrorOf(&RunUntilIdle) == "no error");
            Require(ListText(scene.page).find("'H/z'") != std::string::npos);
        }
    }
}

void TestAnswersAtAProcessStart() {
    const std::string answer = "\none ''";
    const auto openWithAnswer = [&](Scene& scene, Scene::Hook hook) {
        Asked one{scene, "one", std::move(hook)};
        scene.Load("<title>1</title>", "https://example.test/1");
        one.Ask(WKPageGetSamplingProfilerOutput);
        WKPageTerminate(scene.page);
        scene.TakeEvents();
        scene.Load("<title>3</title>", "https://example.test/3");
    };
    for (const std::uint32_t sdkVersion : {0x06000000, 0x09000000}) {
        const ProgramOf program(sdkVersion);
        {
            Scene scene("terminate inside an answer at a process start");
            openWithAnswer(scene, [](Scene& at) { WKPageTerminate(at.page); });
            RequireEvents(scene, answer + kLoadCall);
            scene.Turn();
            scene.Load("<title>4</title>", "https://example.test/4");
            WKPageTerminate(scene.page);
            scene.Turn();
            RequireEvents(scene, "\n. wAct dAct");
            Require(PageText(scene.page) == "active 'H/4' prov - comm - pend 'H/4' title '' prog 0.10 | no frame");
        }
        {
            Scene scene("load inside an answer at a process start");
            openWithAnswer(scene, [](Scene& at) { at.Load("<title>2</title>", "https://example.test/2"); });
            RequireEvents(scene, answer + kLoadCall + " swap wAct dAct");
            scene.Turn();
            Require(PageText(scene.page) == "active 'H/3' prov - comm 'H/3' pend - title '3' prog 1.00 | frame finished url 'H/3' prov - title '3' type 'text/html'");
        }
        {
            Scene scene("terminate and load inside an answer at a process start");
            openWithAnswer(scene, [](Scene& at) {
                WKPageTerminate(at.page);
                at.Load("<title>2</title>", "https://example.test/2");
            });
            RequireEvents(scene, answer + kLoadCall + " swap wAct dAct");
            scene.Turn();
            Require(PageText(scene.page) == "active 'H/3' prov - comm 'H/3' pend - title '3' prog 1.00 | frame finished url 'H/3' prov - title '3' type 'text/html'");
        }
        {
            Scene scene("close inside an answer at a process start");
            openWithAnswer(scene, [](Scene& at) { WKPageClose(at.page); });
            RequireEvents(scene, answer + kNextLoadCall);
            scene.Turn();
            RequireEvents(scene, "");
        }
    }
}

void TestProgramOfWebKit610() {
    const ProgramOf program(0x05000000);
    struct Questions {
        explicit Questions(Scene& scene) : text{scene, "text"}, tree{scene, "tree"}, bytecode{scene, "bytecode"}, samples{scene, "samples"}, selection{scene, "selection"} {}

        void AskForTexts() {
            text.Ask(WKPageGetContentsAsString);
            tree.Ask(WKPageRenderTreeExternalRepresentation);
        }

        void AskForOthers() {
            bytecode.Ask(WKPageGetBytecodeProfile);
            samples.Ask(WKPageGetSamplingProfilerOutput);
            selection.Ask(WKPageGetSelectionAsWebArchiveData);
        }

        Asked text, tree, bytecode, samples, selection;
    };
    const std::string noTexts = "\ntext '' '' 0 '' ''\ntree '' '' 0 '' ''";
    const std::string noOthers = "\nbytecode '' '' 0 '' ''\nsamples '' '' 0 '' ''\nselection null '' 0 '' ''";
    const std::string others = "\nbytecode ''\nsamples '' '' 0 '' ''\nselection data 0";
    {
        Scene scene("questions of a program of WebKit 610");
        Questions questions(scene);
        questions.AskForTexts();
        questions.AskForOthers();
        RequireEvents(scene, noTexts + noOthers);
        scene.Load("<title>x</title>");
        scene.hooks[Start] = [&](Scene&) { questions.AskForOthers(); };
        scene.Turn();
        const auto events = scene.TakeEvents();
        const auto ended = events.find("\nbytecode '' '' 0 '' ''\nsamples '' '' 0 '' ''\n");
        Require(ended != std::string::npos && ended < events.find("\ncommit") && events.find("\nselection data 0") != std::string::npos);
        questions.AskForOthers();
        RequireEvents(scene, "");
        scene.Turn();
        RequireEvents(scene, others);
        Require(Stopped([&] { questions.text.Ask(WKPageGetContentsAsString); }) == "WKPageGetContentsAsString not implemented");
        Require(Stopped([&] { questions.tree.Ask(WKPageRenderTreeExternalRepresentation); }) == "WKPageRenderTreeExternalRepresentation not implemented");

        Scene other("two pages of a process in a program of WebKit 610", false, scene.page);
        other.Turn();
        other.TakeEvents();
        Questions otherQuestions(other);
        questions.AskForOthers();
        otherQuestions.AskForOthers();
        other.hooks[Terminated] = [&scene](Scene& at) {
            Require(scene.events.ends_with("dTitle") && at.events.ends_with("\nterminated"));
        };
        WKPageTerminate(other.page);
        Require(other.hooks[Terminated] == nullptr);
        Require(scene.TakeEvents().starts_with(noOthers + "\nterminated\n. "));
        Require(other.TakeEvents().starts_with(noOthers + "\nterminated"));
        questions.AskForTexts();
        RequireEvents(scene, noTexts);
        scene.Turn();
        RequireEvents(scene, "");

        other.Load("<title>x</title>");
        other.Turn();
        other.TakeEvents();
        scene.hooks[Terminated] = [&other](Scene&) { other.Load("<title>x</title>", "https://example.test/2"); };
        other.hooks[Terminated] = [](Scene& at) { Require(PageText(at.page).starts_with("active 'H/2' prov - comm 'H/a' pend 'H/2'")); };
        WKPageTerminate(scene.page);
        other.Turn();
        Require(other.hooks[Terminated] == nullptr && PageText(other.page) == "active - prov - comm - pend - title '' prog 0.00 | no frame");
        RequireEvents(other, "\n. wLoad wAct wProg dProg dAct dLoad\nterminated\n. wTitle wLoad wAct wSec wProg dProg dSec dAct dLoad dTitle");
    }
    {
        Scene scene("questions about a document in a program of WebKit 610");
        Asked source{scene, "source"}, bytes{scene, "bytes"}, resource{scene, "resource"}, archive{scene, "archive"};
        scene.Load("<p>1");
        scene.Turn();
        scene.TakeEvents();
        const Owned frame(WKRetain(WKPageGetMainFrame(scene.page)));
        const Owned address = Address("https://example.test/a");
        const auto ask = [&] {
            WKPageGetSourceForFrame(scene.page, frame.Get(), &source, &Asked::Answered);
            WKFrameGetMainResourceData(frame.Get(), &Asked::Answered, &bytes);
            WKFrameGetResourceData(frame.Get(), address.Get(), &Asked::Answered, &resource);
            WKFrameGetWebArchive(frame.Get(), &Asked::Answered, &archive);
        };
        const std::string noAnswers = "\nsource '' '' 0 '' ''\nbytes null '' 0 '' ''\nresource null '' 0 '' ''\narchive null '' 0 '' ''";
        ask();
        RequireEvents(scene, "");
        scene.Turn();
        RequireEvents(scene, "\nsource '<p>1'\nbytes data 4\nresource data 0\narchive data 0");
        scene.Load("<p>23");
        scene.hooks[Start] = [&](Scene&) { ask(); };
        scene.Turn();
        const auto events = scene.TakeEvents();
        const auto ended = events.find("\nsource '' '' 0 '' ''");
        Require(ended != std::string::npos && ended < events.find("\ncommit"));
        Require(events.find("\nbytes data 5\nresource data 0\narchive data 0") != std::string::npos);
        ask();
        WKPageClose(scene.page);
        RequireEvents(scene, noAnswers);
        ask();
        RequireEvents(scene, noAnswers);
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        Scene scene("close with open questions in a program of WebKit 610");
        Questions questions(scene);
        scene.Load("<title>x</title>");
        scene.Turn();
        Scene other("a page beside a closed one", false, scene.page);
        scene.TakeEvents();
        questions.AskForOthers();
        WKPageClose(scene.page);
        RequireEvents(scene, noOthers);
        questions.AskForTexts();
        questions.AskForOthers();
        RequireEvents(scene, noTexts + noOthers);
        scene.Turn();
        RequireEvents(scene, "");
        Require(WKPageGetProcessIdentifier(other.page) != 0);
    }
    struct Release {
        const char* name;
        Scene::Hook use;
        std::string events;
        std::string eventsOfOther;
    };
    const Release releases[]{
        {"release with an open question", nullptr, "", ""},
        {"terminate in the answer at the release", [](Scene& at) { WKPageTerminate(at.page); }, "\nterminated", "\nterminated"},
        {"close in the answer at the release", [](Scene& at) { WKPageClose(at.page); }, "", ""},
        {"retain and release in the answer at the release", [](Scene& at) { WKRelease(WKRetain(at.page)); }, "", ""},
        {"load, ask and release a frame in the answer at the release", [](Scene& at) {
            at.Load("<title>y</title>", "https://example.test/2");
            Asked question{at, "question"};
            question.Ask(WKPageGetSamplingProfilerOutput);
            Require(!WKPageGetMainFrame(at.page) && !WKFrameGetPage(at.listener));
            WKRelease(std::exchange(at.listener, nullptr));
        }, "\nquestion '' '' 0 '' ''", ""},
    };
    for (const auto& release : releases) {
        Scene other(release.name);
        Scene scene(release.name, false, other.page);
        scene.Load("<title>x</title>");
        scene.Turn();
        scene.TakeEvents();
        other.TakeEvents();
        scene.listener = WKRetain(WKPageGetMainFrame(scene.page));
        Asked samples{scene, "samples", release.use};
        samples.Ask(WKPageGetSamplingProfilerOutput);
        WKRelease(std::exchange(scene.view, nullptr));
        RequireEvents(scene, "\nsamples '' '' 0 '' ''" + release.events);
        RequireEvents(other, release.eventsOfOther);
        scene.Turn();
        RequireEvents(scene, "");
    }
    {
        const std::string titleWhileParsing = "\n. wSec dSec\nstart\n. wNet dNet wCert dCert\ncommit\n. wTitle dTitle wNet dNet\nparsed\n. wProg dProg wLoad dLoad\nfinish";
        Scene scene("title and end of a load in a program of WebKit 610");
        scene.hooks[Commit] = [](Scene& at) { Require(Quoted(Owned(WKPageCopyTitle(at.page))) == "''"); };
        scene.hooks[Parsed] = [](Scene& at) { Require(Quoted(Owned(WKPageCopyTitle(at.page))) == "'x'"); };
        scene.Load("<title>x</title>");
        scene.Turn();
        RequireEvents(scene, kLoadCall + titleWhileParsing);
        scene.hooks[Finish] = [](Scene& at) {
            at.Load("<title>y</title>", "https://example.test/2");
            Require(at.events.ends_with("\nfinish"));
            Require(PageText(at.page).starts_with("active 'H/a'"));
        };
        scene.Load("<title>x</title>");
        scene.Turn();
        const auto events = scene.TakeEvents();
        Require(events.find("\nfinish\n. wLoad wAct wProg dProg dAct dLoad\nstart") != std::string::npos);
        Require(PageText(scene.page).starts_with("active 'H/2'"));
    }
    {
        const auto longText = std::string(1024, 'z');
        const std::pair<std::string, bool> documents[] = {
            {"<title>x</title><p>y", true},
            {"<title>x</title><p>" + longText, false},
            {"<title>x</title><p>" + longText.substr(20), true},
            {"<title>x</title><p>" + longText.substr(19), false},
            {"<title>x</title><!--" + longText + "-->", true},
            {"<title>x</title><meta charset=utf-8>", false},
            {"<?xml encoding='utf-8'?><title>x</title>", true},
            {"\xef\xbb\xbf<title>x</title>", false},
        };
        for (const auto& [document, isReadAtEnd] : documents) {
            Scene scene("title of data without an encoding in a program of WebKit 610");
            LoadBytes(scene, document, "text/html", nullptr);
            scene.Turn();
            const std::string order = isReadAtEnd ? "wNet dNet wTitle dTitle" : "wTitle dTitle wNet dNet";
            RequireEvents(scene, std::string(kLoadCall) + "\n. wSec dSec\nstart\n. wNet dNet wCert dCert\ncommit\n. " + order + "\nparsed\n. wProg dProg wLoad dLoad\nfinish");
        }
    }
    {
        EndedPages pages("the process of the last page ends at once");
        auto& [first, second, third] = pages;
        first.stateHooks[ProcessesSwapped] = [](Scene& at) { WKPageClose(at.page); };
        second.Load("<title>x</title>");
        second.Turn();
        RequireEvents(first, "\n. swap");
        RequireEvents(second, kLoadCall);
        Require(PageText(second.page) == "active 'H/a' prov - comm - pend 'H/a' title '' prog 0.10 | no frame");
    }
}

constexpr std::uint32_t kProgramsOfEachWebKit[] = {0x03200001, 0x06000000, 0x09000000};

void OnAnotherThread(const std::function<void()>& call) { std::thread(call).join(); }

unsigned CountDocuments() { return NKWebKit::Dom::AllDocumentsMap().KeyCount(); }

struct DocumentAnswers {
    explicit DocumentAnswers(const Scene& scene) : page(scene.page) {}

    static void APS5_VABI AskForSource(void* context) {
        auto& answers = *static_cast<DocumentAnswers*>(context);
        WKPageGetSourceForFrame(answers.page, WKPageGetMainFrame(answers.page), &answers.source, &TakeText);
    }

    static void APS5_VABI Ask(void* context) {
        auto& answers = *static_cast<DocumentAnswers*>(context);
        WKPageGetContentsAsString(answers.page, &answers.contents, &TakeText);
        AskForSource(context);
        WKFrameGetMainResourceData(WKPageGetMainFrame(answers.page), &TakeBytes, &answers.data);
    }

    void RequireShown(std::string_view text, std::string_view bytes, int line) const {
        RequireSame(contents, text, line);
        RequireSame(data, bytes, line);
    }

    const void* page;
    Text8 contents;
    Text8 source;
    Text8 data;
};

void TestQuestionsBeforeTheCommit() {
    struct Step {
        std::string_view bytes;
        const char* encoding;
        std::string_view text;
        std::string_view source;
        std::string_view sourceBeforeTheCommit;
    };
    constexpr Step steps[] = {
        {"\xc3\xa9"sv, "utf-8", "\xc3\xa9"sv, "\xc3\xa9"sv, "\xc3\x83\xc2\xa9"sv},
        {"\xe9xyz"sv, "latin1", "\xc3\xa9xyz"sv, "\xc3\xa9xyz"sv, "\xef\xbf\xbdxyz"sv},
        {"\xef\xbb\xbf" "1"sv, "utf-8", "1"sv, "\xef\xbb\xbf" "1"sv, "\xc3\xaf\xc2\xbb\xc2\xbf" "1"sv},
        {"\xff\xfe" "1\0"sv, nullptr, "1"sv, "\xef\xbb\xbf" "1"sv, "\xef\xbf\xbd\xef\xbf\xbd" "1\0"sv},
        {"12"sv, nullptr, "12"sv, "12"sv, "\xe3\x88\xb1"sv},
        {"3"sv, nullptr, "3"sv, "3"sv, "3"sv},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const bool isAnsweredByWayOfNetworkProcess = sdkVersion >= 0x09000000;
        Scene scene("questions between the policy answer and the commit");
        scene.ListenToNavigation(true);
        Step shown{};
        for (const auto& step : steps) {
            DocumentAnswers atOnce(scene), before(scene), after(scene);
            bool isCommitted = false;
            scene.hooks[Policy] = [&](Scene& at) {
                WKFramePolicyListenerUse(at.listener);
                if (!isAnsweredByWayOfNetworkProcess) return DocumentAnswers::Ask(&before);
                DocumentAnswers::Ask(&atOnce);
                WKRunLoopCallOnMainThread(&DocumentAnswers::Ask, &before);
            };
            scene.hooks[Commit] = [&](Scene&) {
                isCommitted = true;
                Require(before.contents.count == 1 && before.source.count == 1 && before.data.count == 1);
                DocumentAnswers::Ask(&after);
            };
            LoadBytes(scene, step.bytes, "text/plain", step.encoding);
            scene.Turn();
            Require(isCommitted);
            before.RequireShown(shown.text, shown.bytes, __LINE__);
            RequireSame(before.source, step.sourceBeforeTheCommit, __LINE__);
            after.RequireShown(step.text, step.bytes, __LINE__);
            RequireSame(after.source, step.source, __LINE__);
            if (isAnsweredByWayOfNetworkProcess) {
                atOnce.RequireShown(shown.text, shown.bytes, __LINE__);
                RequireSame(atOnce.source, shown.source, __LINE__);
            }
            shown = step;
        }
        DocumentAnswers stopped(scene);
        scene.hooks[Policy] = [&](Scene& at) {
            WKFramePolicyListenerUse(at.listener);
            WKPageStopLoading(at.page);
            DocumentAnswers::Ask(&stopped);
        };
        LoadBytes(scene, "4", "text/plain", nullptr);
        scene.Turn();
        stopped.RequireShown(shown.text, shown.bytes, __LINE__);
        RequireSame(stopped.source, shown.source, __LINE__);
    }
}

void TestSourceBeforeTheFirstCommit() {
    enum class Process { StartedByLoad, OfRelatedPage, StartedAgain };
    const auto run = [](std::uint32_t sdkVersion, Process process, const char* atCreation, const char* atLoad, const char* atAnswer) {
        const Owned preferences(WKPreferencesCreate());
        const auto setDefault = [&](const char* encoding) { WKPreferencesSetDefaultTextEncodingName(preferences.Get(), Text(encoding).Get()); };
        std::optional<Scene> related;
        if (process == Process::OfRelatedPage) related.emplace("the page whose process runs");
        setDefault(atCreation);
        Scene scene("the source before the first commit", false, related ? related->page : nullptr, preferences.Get());
        if (process == Process::StartedAgain) {
            WKPageLoadPlainTextString(scene.page, Text("x").Get());
            scene.Turn();
            WKPageTerminate(scene.page);
            scene.Turn();
        }
        setDefault(atLoad);
        scene.ListenToNavigation(true);
        DocumentAnswers answers(scene);
        scene.hooks[Policy] = [&](Scene& at) {
            setDefault(atAnswer);
            WKFramePolicyListenerUse(at.listener);
            if (sdkVersion < 0x09000000) DocumentAnswers::AskForSource(&answers);
            else WKRunLoopCallOnMainThread(&DocumentAnswers::AskForSource, &answers);
        };
        LoadBytes(scene, "\xc3\xa9", "text/plain", "utf-8");
        const auto stop = Stopped([&] { scene.Turn(); });
        return stop == "no error" ? answers.source.text : stop;
    };
    constexpr const char* asLatin1 = "\xc3\x83\xc2\xa9";
    constexpr const char* asUtf8 = "\xc3\xa9";
    constexpr const char* stops = "WKPageGetSourceForFrame: the encoding \"shift_jis\" not implemented";
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto process : {Process::StartedByLoad, Process::StartedAgain}) {
            Require(run(sdkVersion, process, "latin1", "latin1", "latin1") == asLatin1);
            Require(run(sdkVersion, process, "latin1", "utf-8", "utf-8") == asUtf8);
            Require(run(sdkVersion, process, "latin1", "utf-8", "latin1") == asUtf8);
            Require(run(sdkVersion, process, "utf-8", "latin1", "utf-8") == asLatin1);
            Require(run(sdkVersion, process, "latin1", "shift_jis", "latin1") == stops);
        }
        Require(run(sdkVersion, Process::OfRelatedPage, "latin1", "utf-8", "utf-8") == asLatin1);
        Require(run(sdkVersion, Process::OfRelatedPage, "utf-8", "latin1", "latin1") == asUtf8);
        Require(run(sdkVersion, Process::OfRelatedPage, "shift_jis", "latin1", "latin1") == stops);
    }
}

void TestPlainAsciiInEveryEncoding() {
    struct Case {
        const char* defaultEncoding;
        std::string_view bytes;
        const char* contents = nullptr;
        const char* stop = nullptr;
        bool usesDetector = false;
    };
    const Case cases[] = {
        {"shift_jis", "a\r\nb\rc\nd\t~\\\f|", "'a\nb\nc\nd\t~\\\f|'"},
        {"iso-2022-jp", "\r\r\n\n$B(J", "'\n\n\n$B(J'"},
        {"x-unknown", "a", "'a'"},
        {"euc-kr", "", "''"},
        {"latin1", "a\r\nb", "'a\nb'", nullptr, true},
        {"shift_jis", "a\r\nb", "'a\nb'", nullptr, true},
        {"shift_jis", "a\x82\xa0", nullptr, "the encoding \"shift_jis\""},
        {"shift_jis", "a\x7f", nullptr, "the encoding \"shift_jis\""},
        {"iso-2022-jp", "\x1b$B", nullptr, "the encoding \"iso-2022-jp\""},
        {"latin1", "caf\xe9", nullptr, "the encoding detector", true},
        {"UTF-16", "ab", nullptr, "the encoding \"UTF-16\""},
        {"unicodeFFFE", "ab", nullptr, "the encoding \"unicodeFFFE\""},
        {"ISO-2022-KR", "ab", nullptr, "the encoding \"ISO-2022-KR\""},
        {"hz-gb-2312", "ab", nullptr, "the encoding \"hz-gb-2312\""},
        {"replacement", "ab", nullptr, "the encoding \"replacement\"", true},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto& test : cases) {
            Scene scene("plain ASCII in every encoding");
            const auto* preferences = WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page));
            WKPreferencesSetDefaultTextEncodingName(preferences, Text(test.defaultEncoding).Get());
            WKPreferencesSetEncodingDetectorEnabled(preferences, test.usesDetector);
            LoadBytes(scene, test.bytes, "text/plain", nullptr);
            scene.Turn();
            std::string source;
            const auto askForSource = [&] {
                WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &source, &TakeContents);
                RunUntilIdle();
            };
            if (test.stop) {
                Require(Stopped([&] { ContentsOf(scene.page); }) == "WKPageGetContentsAsString: " + std::string(test.stop) + " not implemented");
                Require(Stopped(askForSource) == "WKPageGetSourceForFrame: " + std::string(test.stop) + " not implemented");
                continue;
            }
            ExpectEvents(ContentsOf(scene.page), test.contents, __LINE__);
            askForSource();
            ExpectEvents(source, "'" + std::string(test.bytes) + "'", __LINE__);
        }
        Scene scene("plain ASCII with a named encoding");
        LoadBytes(scene, "ab", "text/plain", "shift_jis");
        scene.Turn();
        Require(Stopped([&] { ContentsOf(scene.page); }) == "WKPageGetContentsAsString: the encoding \"shift_jis\" not implemented");
    }
}

void TestCallsFromAnotherThread() {
    const std::pair<const char*, Scene::Hook> calls[] = {
        {"html", [](Scene& scene) { scene.Load("<title>x</title>"); }},
        {"html without an address", [](Scene& scene) { scene.Load("<title>x</title>", nullptr); }},
        {"html with user data", [](Scene& scene) { WKPageLoadHTMLStringWithUserData(scene.page, Text("<title>x</title>").Get(), Address("http://example.test").Get(), nullptr); }},
        {"plain text", [](Scene& scene) { WKPageLoadPlainTextString(scene.page, Text("<title>x</title>").Get()); }},
        {"data", [](Scene& scene) { LoadBytes(scene, "<title>\xc3\xa9</title>", "text/html", "utf-8"); }},
        {"two loads", [](Scene& scene) { scene.Load("<title>1</title>", "https://example.test/1"); scene.Load("<title>2</title>", "https://example.test/2"); }},
        {"load and stop", [](Scene& scene) { scene.Load("<title>x</title>"); WKPageStopLoading(scene.page); }},
        {"stop inside the state client", [](Scene& scene) {
            scene.stateHooks[LoadingChanged] = [](Scene& at) { WKPageStopLoading(at.page); };
            scene.Load("<title>x</title>");
        }},
        {"load inside the state client", [](Scene& scene) {
            scene.stateHooks[LoadingChanged] = [](Scene& at) { at.Load("<title>2</title>", "https://example.test/2"); };
            scene.Load("<title>1</title>", "https://example.test/1");
        }},
        {"load and terminate", [](Scene& scene) { scene.Load("<title>x</title>"); WKPageTerminate(scene.page); }},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const bool isFirstLoad : {true, false}) {
            for (const auto& [name, call] : calls) {
                Scene expected(name), scene(name);
                for (auto* each : {&expected, &scene}) {
                    if (!isFirstLoad) each->Load("<title>0</title>", "https://example.test/0");
                    each->Turn();
                    each->TakeEvents();
                }
                const unsigned count = CountDocuments();
                OnAnotherThread([&] { call(scene); });
                Require(CountDocuments() == count);
                call(expected);
                RequireEvents(scene, expected.TakeEvents());
                Require(PageText(scene.page) == PageText(expected.page));
                scene.Turn();
                RequireEvents(scene, expected.TakeEvents());
                Require(PageText(scene.page) == PageText(expected.page));
            }
        }
    }
}

void APS5_VABI AddContents(const void* contents, const void* error, void* context) {
    static_cast<Scene*>(context)->Add("contents " + Quoted(Owned(WKRetain(contents))) + (error ? " with an error" : ""));
}

void RunNested() {
    struct Step {
        static void APS5_VABI Run(void* context) {
            if (--*static_cast<int*>(context)) WKRunLoopCallOnMainThread(&Run, context);
            else WKRunLoopStopMain();
        }
    };
    int turns = 20;
    WKRunLoopCallOnMainThread(&Step::Run, &turns);
    WKRunLoopRunMain();
}

void TestOrderOfMessagesFromAnotherThread() {
    const auto load = [](const Scene& scene, const char* text) { WKPageLoadPlainTextString(scene.page, Text(text).Get()); };
    const std::pair<const char*, Scene::Hook> calls[] = {
        {"load", [&](Scene& scene) { load(scene, "1"); }},
        {"two loads", [&](Scene& scene) { load(scene, "1"); load(scene, "2"); }},
        {"load and question", [&](Scene& scene) { load(scene, "1"); WKPageGetContentsAsString(scene.page, &scene, &AddContents); }},
        {"two loads and two questions", [&](Scene& scene) {
            for (const char* text : {"1", "2"}) {
                load(scene, text);
                WKPageGetContentsAsString(scene.page, &scene, &AddContents);
            }
        }},
        {"load and stop", [&](Scene& scene) { load(scene, "1"); WKPageStopLoading(scene.page); }},
        {"load, question and close", [&](Scene& scene) { load(scene, "1"); WKPageGetContentsAsString(scene.page, &scene, &AddContents); WKPageClose(scene.page); }},
    };
    const std::pair<const char*, Scene::Hook> callbacks[] = {
        {"nested loop", [](Scene&) { RunNested(); }},
        {"stop and nested loop", [](Scene& scene) { WKPageStopLoading(scene.page); RunNested(); }},
        {"question and nested loop", [](Scene& scene) { WKPageGetContentsAsString(scene.page, &scene, &AddContents); RunNested(); }},
        {"load and nested loop", [&](Scene& scene) { load(scene, "3"); RunNested(); }},
        {"loads of another thread and nested loop", [&](Scene& scene) { OnAnotherThread([&] { load(scene, "3"); load(scene, "4"); }); RunNested(); }},
        {"close and nested loop", [](Scene& scene) { WKPageClose(scene.page); RunNested(); }},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto event : {Start, Commit, Parsed}) {
            for (const auto& [callName, call] : calls) {
                for (const auto& [callbackName, callback] : callbacks) {
                    const auto name = std::string(callName) + ", " + callbackName;
                    Scene expected(name.c_str()), scene(name.c_str());
                    for (auto* each : {&expected, &scene}) {
                        each->hooks[event] = [&callback](Scene& at) {
                            at.Add("nested");
                            callback(at);
                            at.Add("returned");
                        };
                    }
                    call(expected);
                    expected.Turn();
                    OnAnotherThread([&] { call(scene); });
                    scene.Turn();
                    RequireEvents(scene, expected.TakeEvents());
                    Require(PageText(scene.page) == PageText(expected.page));
                }
            }
        }
    }
}

void TestCallbackThatWaitsForTheMainRunLoop() {
    const auto loadFirst = [](const Scene& scene) {
        WKPageSetPageStateClient(scene.page, nullptr);
        OnAnotherThread([&] { scene.Load("<p>1", "https://example.test/1"); });
    };
    const auto loadSecond = [](const Scene& scene) { scene.Load("<p>2", "https://example.test/2"); };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        Scene expected("a second load on the main thread");
        loadFirst(expected);
        loadSecond(expected);
        expected.Turn();

        Scene scene("a second load that waits inside its callback");
        loadFirst(scene);
        HeldCall held;
        WKPageStateClientV0 client{};
        client.base = {0, &held};
        client.didChangeActiveURL = [](const void* clientInfo) APS5_VABI { const_cast<HeldCall*>(static_cast<const HeldCall*>(clientInfo))->Hold(); };
        WKPageSetPageStateClient(scene.page, &client.base);
        Require(held.Run([&] { loadSecond(scene); }, [&scene] {
            scene.Turn();
            RequireEvents(scene, "");
        }));
        scene.Turn();
        RequireEvents(scene, expected.TakeEvents());
    }
}

void TestAnswersAndLoadsOfAnotherThread() {
    const std::pair<const char*, Scene::Hook> questions[] = {
        {"contents", [](Scene& scene) { WKPageGetContentsAsString(scene.page, &scene, &AddContents); }},
        {"source", [](Scene& scene) { WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &scene, &AddContents); }},
        {"samples", [](Scene& scene) { WKPageGetSamplingProfilerOutput(scene.page, &scene, &AddContents); }},
        {"three questions", [](Scene& scene) {
            for (int question = 0; question < 3; ++question) WKPageGetContentsAsString(scene.page, &scene, &AddContents);
        }},
        {"question and stop", [](Scene& scene) {
            WKPageGetContentsAsString(scene.page, &scene, &AddContents);
            WKPageStopLoading(scene.page);
        }},
    };
    const auto load = [](const Scene& scene, const char* text) { WKPageLoadPlainTextString(scene.page, Text(text).Get()); };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto event : {Start, Commit, Parsed, Finish}) {
            for (const auto& [name, ask] : questions) {
                Scene expected(name), scene(name);
                expected.hooks[event] = [&](Scene& at) {
                    ask(at);
                    load(at, "2");
                };
                scene.hooks[event] = [&](Scene& at) {
                    ask(at);
                    OnAnotherThread([&] { load(at, "2"); });
                };
                for (auto* each : {&expected, &scene}) {
                    load(*each, "1");
                    each->Turn();
                }
                Require(expected.events.find("\ncontents '") != std::string::npos);
                RequireEvents(scene, expected.TakeEvents());
            }
        }
        RunUntilIdle();
        const unsigned count = CountDocuments();
        Scene scene("a question of a page that another thread releases");
        load(scene, "1");
        scene.Turn();
        scene.TakeEvents();
        questions[0].second(scene);
        OnAnotherThread([&] { WKRelease(std::exchange(scene.view, nullptr)); });
        scene.Turn();
        RequireEvents(scene, sdkVersion < 0x06000000 ? "\ncontents '' with an error" : "\ncontents ''");
        Require(CountDocuments() == count);
    }
}

void TestCallsInsideAnswers() {
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const bool isBefore6 = sdkVersion < 0x06000000;
        const std::string ended = isBefore6 ? "\none '' '' 0 '' ''" : "\none ''";
        const auto play = [](const char* name, Scene::Hook hook, bool isTerminated) {
            Scene scene(name);
            WKPageLoadPlainTextString(scene.page, Text("x").Get());
            scene.Turn();
            scene.TakeEvents();
            Asked one{scene, "one", std::move(hook)};
            one.Ask(WKPageGetContentsAsString);
            if (isTerminated) WKPageTerminate(scene.page);
            scene.Turn();
            return scene.TakeEvents();
        };
        Require(play("a question inside an answer", [](Scene& at) { WKPageGetContentsAsString(at.page, &at, &AddContents); }, false) == "\none 'x'\ncontents 'x'");
        const auto terminated = play("the end of a process inside the answer that the end gives", [](Scene& at) { WKPageTerminate(at.page); }, true);
        Require(terminated.starts_with(ended + "\nterminated") && terminated.find("terminated") == terminated.rfind("terminated"));
        const auto frame = play("the main frame inside the answer that the end of a process gives", [](Scene& at) { at.Add(WKPageGetMainFrame(at.page) ? "frame" : "no frame"); }, true);
        Require(frame.starts_with(ended + (isBefore6 ? "\nno frame" : "\nframe") + "\nterminated"));
    }
}

void TestPolicyAnswersOfAnotherThread() {
    const std::pair<const char*, Scene::Hook> calls[] = {
        {"use", [](Scene& scene) { WKFramePolicyListenerUse(scene.listener); }},
        {"ignore", [](Scene& scene) { WKFramePolicyListenerIgnore(scene.listener); }},
        {"use and stop", [](Scene& scene) { WKFramePolicyListenerUse(scene.listener); WKPageStopLoading(scene.page); }},
        {"use and question", [](Scene& scene) { WKFramePolicyListenerUse(scene.listener); WKPageGetContentsAsString(scene.page, &scene, &AddContents); }},
        {"load inside the state client", [](Scene& scene) {
            scene.stateHooks[LoadingChanged] = [](Scene& at) { at.Load("<title>2</title>", "https://example.test/2"); };
            WKFramePolicyListenerIgnore(scene.listener);
        }},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto& [name, call] : calls) {
            Scene expected(name), scene(name);
            for (auto* each : {&expected, &scene}) {
                each->ListenToNavigation(true);
                WKPageLoadPlainTextString(each->page, Text("x").Get());
                each->Turn();
                each->TakeEvents();
            }
            OnAnotherThread([&] { call(scene); });
            call(expected);
            RequireEvents(scene, expected.TakeEvents());
            scene.Turn();
            RequireEvents(scene, expected.TakeEvents());
            Require(PageText(scene.page) == PageText(expected.page));
        }
    }
}

void TestSourceOfAFrameWhosePageWaits() {
    struct Pair {
        Pair() {
            for (auto* scene : {&first, &second}) {
                WKPageLoadPlainTextString(scene->page, Text("old").Get());
                scene->Turn();
                scene->ListenToNavigation(true);
                WKPageLoadPlainTextString(scene->page, Text("new").Get());
                scene->Turn();
            }
        }

        void Use(bool startsWithFirst) const {
            for (const bool isFirst : {startsWithFirst, !startsWithFirst}) WKFramePolicyListenerUse((isFirst ? first : second).listener);
        }

        void Ask(bool startsWithFirst) {
            for (const bool isFirst : {startsWithFirst, !startsWithFirst}) {
                const auto& [asked, shown] = isFirst ? std::tie(first, second) : std::tie(second, first);
                WKPageGetSourceForFrame(asked.page, WKPageGetMainFrame(shown.page), &sources[isFirst], &TakeText);
                WKPageGetContentsAsString(asked.page, &contents[isFirst], &TakeText);
            }
        }

        Scene first{"first page of a waiting pair"};
        Scene second{"second page of a waiting pair", false, first.page};
        Text8 sources[2];
        Text8 contents[2];
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const char* const source = sdkVersion == 0x09000000u ? "old" : "new";
        for (const bool usesFirst : {true, false}) {
            for (const bool asksFirst : {true, false}) {
                for (const bool asksThere : {true, false}) {
                    Pair expected, pair;
                    expected.Use(usesFirst);
                    expected.Ask(asksFirst);
                    RunUntilIdle();
                    OnAnotherThread([&] {
                        pair.Use(usesFirst);
                        if (asksThere) pair.Ask(asksFirst);
                    });
                    if (!asksThere) pair.Ask(asksFirst);
                    RunUntilIdle();
                    for (const int page : {0, 1}) {
                        RequireSame(expected.sources[page], source, __LINE__);
                        RequireSame(pair.sources[page], source, __LINE__);
                        RequireSame(pair.contents[page], expected.contents[page].text, __LINE__);
                    }
                }
            }
        }
    }
}

void TestSourceOfAFrameDuringALoad() {
    enum class During { Load, Callback, CallbackThatCloses };
    const auto play = [](During during, bool isThere) {
        Scene asking("page that asks another one");
        Scene shown("page that loads while another one asks", false, asking.page);
        for (auto* scene : {&asking, &shown}) {
            WKPageLoadPlainTextString(scene->page, Text("old").Get());
            scene->Turn();
            scene->TakeEvents();
        }
        const auto* frame = WKPageGetMainFrame(shown.page);
        Text8 source;
        const auto ask = [&] { WKPageGetSourceForFrame(asking.page, frame, &source, &TakeText); };
        std::atomic<int> step{0};
        const auto go = [&step](int next) {
            step = next;
            step.notify_all();
        };
        if (during != During::Load) {
            shown.stateHooks[LoadingChanged] = [&](Scene& scene) {
                if (isThere) {
                    go(1);
                    step.wait(1);
                } else {
                    ask();
                }
                if (during == During::CallbackThatCloses) WKPageClose(scene.page);
                if (!isThere) return;
                go(3);
                step.wait(3);
            };
        }
        const auto load = [&] {
            WKPageLoadPlainTextString(shown.page, Text("new").Get());
            if (during == During::Load) ask();
        };
        if (!isThere) {
            load();
        } else if (during == During::Load) {
            OnAnotherThread(load);
        } else {
            std::thread other(load);
            step.wait(0);
            ask();
            go(2);
            step.wait(2);
            RunUntilIdle();
            Require(!source.count);
            go(4);
            other.join();
        }
        RunUntilIdle();
        Require(source.count == 1 && !shown.stateHooks[LoadingChanged]);
        return source.text + asking.TakeEvents() + shown.TakeEvents() + "\n" + PageText(shown.page);
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto during : {During::Load, During::Callback, During::CallbackThatCloses}) {
            const auto expected = play(during, false);
            ExpectEvents(play(during, true), expected, __LINE__);
        }
    }
}

struct KeptListener {
    explicit KeptListener(const void* page) {
        WKPageNavigationClientV3 client{};
        client.base = {3, this};
        client.decidePolicyForNavigationAction = &Keep;
        WKPageSetPageNavigationClient(page, &client.base);
    }

    static void APS5_VABI Keep(const void*, const void*, const void* listener, const void*, const void* clientInfo) {
        const_cast<KeptListener*>(static_cast<const KeptListener*>(clientInfo))->listener = WKRetain(listener);
    }

    void Use() { WKFramePolicyListenerUse(Owned(std::exchange(listener, nullptr)).Get()); }

    const void* listener = nullptr;
};

void TestBlobsAllowedByAnotherThread() {
    currentScene = "blob allowed by another thread";
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const bool swaps : {false, true}) {
            const SwappingContext context;
            const auto view = context.Open();
            const auto* page = WKViewGetPage(view.Get());
            KeptListener kept(page);
            WKPageLoadHTMLString(page, Text("<title>1</title>").Get(), Address("https://a.test/1").Get());
            RunUntilIdle();
            kept.Use();
            RunUntilIdle();
            WKPageLoadHTMLString(page, Text("<title>2</title>").Get(), Address(swaps ? "blob:https://b.test/2" : "blob:https://a.test/2").Get());
            RunUntilIdle();
            std::string stop;
            OnAnotherThread([&] { stop = Stopped([&] { kept.Use(); }); });
            Require(stop == "no error");
            Require(Stopped(&RunUntilIdle) == (swaps ? kSwapStop : "no error"));
            RunUntilIdle();
            Require(Quoted(Owned(WKPageCopyTitle(page))) == (swaps ? "'1'" : "'2'"));
        }
    }
}

void TestQuestionsBehindAMoveInTheList() {
    for (const auto sdkVersion : kSdkVersions) {
        const ProgramOf program(sdkVersion);
        for (const bool loadsOther : {true, false}) {
            ItemScene scene(loadsOther ? "a question behind a move and another text" : "a question behind a move", {"https://example.test/x", "https://example.test/y"}, nullptr, false);
            WKPageSetPageStateClient(scene.page, nullptr);
            scene.Answer(&Wait);
            WKPageGoBack(scene.page);
            if (loadsOther) LoadAlternate(scene, "<p>z", "https://example.test/", "https://example.test/z");
            WKPageGetSourceForFrame(scene.page, WKPageGetMainFrame(scene.page), &scene, &AddContents);
            scene.TakeEvents();
            scene.Turn();
            const std::string asked = "\nv2 'H/x' original 'H/x' same frame", rest = "\ncommit\nparsed\nfinish";
            if (!loadsOther) RequireEvents(scene, asked + "\ncontents ''");
            else if (sdkVersion < 0x09000000) RequireEvents(scene, asked + "\nstart\ncontents '<p>z'" + rest);
            else RequireEvents(scene, asked + "\ncontents ''\nstart" + rest);
        }
    }
}

void APS5_VABI AddSource(const void* source, const void* error, void* context) {
    *static_cast<std::string*>(context) += Quoted(Owned(WKRetain(source))) + (error ? " error" : "") + "\n";
}

void HoldCallsOf(const Scene& scene, HeldCall& held) {
    WKPageStateClientV0 client{};
    client.base = {0, &held};
    client.didChangeActiveURL = [](const void* clientInfo) APS5_VABI { const_cast<HeldCall*>(static_cast<const HeldCall*>(clientInfo))->Hold(); };
    WKPageSetPageStateClient(scene.page, &client.base);
}

struct MovingScene : ItemScene {
    explicit MovingScene(const Scene& asking) : ItemScene("a page whose list moves while another page asks", {"https://example.test/x", "https://example.test/y"}, asking.page, false) {
        WKPageSetPageStateClient(page, nullptr);
        LoadAlternate(*this, "<p>shown", "https://example.test/", "https://example.test/shown");
        Turn();
        TakeEvents();
        Answer(&Wait);
    }

    void LoadNext() const { LoadAlternate(*this, "<p>next", "https://example.test/", "https://example.test/next"); }

    void AskThrough(const Scene& asking, std::string& sources) const { WKPageGetSourceForFrame(asking.page, frame.Get(), &sources, &AddSource); }

    const Owned frame{WKRetain(WKPageGetMainFrame(page))};
};

void TestQuestionsBehindAMoveOfAnotherPage() {
    struct End {
        void (*apply)(const Scene& scene);
        std::string_view sourceAfterwards;
    };
    const End ends[] = {
        {[](const Scene&) {}, "'<p>shown'\n'<p>shown'\n"},
        {[](const Scene& scene) { WKPageClose(scene.page); }, "'<p>shown'\n''\n"},
        {[](const Scene& scene) { WKPageTerminate(scene.page); }, "''\n''\n"},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto& [end, expected] : ends) {
            for (const bool loadsNext : {false, true}) {
                for (const bool isThere : {false, true}) {
                    const Scene asking("a page that asks for a frame whose list moves");
                    const MovingScene moving(asking);
                    std::string sources;
                    const auto call = [&] {
                        WKPageGoBack(moving.page);
                        if (loadsNext) moving.LoadNext();
                        moving.AskThrough(asking, sources);
                        end(moving);
                        moving.AskThrough(asking, sources);
                    };
                    if (isThere) OnAnotherThread(call);
                    else call();
                    RunUntilIdle();
                    const bool showsNext = loadsNext && &end == &ends[0].apply && sdkVersion < 0x09000000;
                    const bool hasErrors = &end == &ends[2].apply && sdkVersion < 0x06000000;
                    ExpectEvents(sources, showsNext ? "'<p>next'\n'<p>next'\n" : hasErrors ? "'' error\n'' error\n" : expected, __LINE__);
                }
            }
        }
    }
}

void TestQuestionsBehindAMoveOfAnotherThread() {
    const auto loadLast = [](const Scene& scene) { LoadAlternate(scene, "<p>last", "https://example.test/", "https://example.test/last"); };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const bool answersAfterTheLoad = sdkVersion < 0x09000000;
        std::string sources;
        const auto take = [&sources] {
            RunUntilIdle();
            return std::exchange(sources, {});
        };
        Scene asking("a page that asks while another thread calls");
        ListenToAlternateNavigation(asking);
        {
            HeldCall held;
            const MovingScene shown(asking);
            HoldCallsOf(shown, held);
            Require(held.Run([&shown] { WKPageGoBack(shown.page); }, [&] {
                shown.LoadNext();
                shown.AskThrough(asking, sources);
                ExpectEvents(take(), "", __LINE__);
            }));
            ExpectEvents(take(), answersAfterTheLoad ? "'<p>next'\n" : "'<p>shown'\n", __LINE__);
        }
        {
            HeldCall held;
            const MovingScene moving(asking), shown(asking);
            HoldCallsOf(shown, held);
            WKPageGoBack(moving.page);
            Require(held.Run([&shown] { shown.LoadNext(); }, [&] {
                loadLast(shown);
                shown.AskThrough(asking, sources);
                shown.LoadNext();
                ExpectEvents(take(), "", __LINE__);
            }));
            ExpectEvents(take(), answersAfterTheLoad ? "'<p>last'\n" : "'<p>shown'\n", __LINE__);
        }
        {
            HeldCall held;
            const MovingScene moving(asking), shown(asking);
            HoldCallsOf(shown, held);
            LoadAlternate(asking, "<p>asks", "https://example.test/", "https://example.test/asks");
            WKPageGoBack(moving.page);
            shown.AskThrough(asking, sources);
            Require(held.Run([&shown] { shown.LoadNext(); }, [&] {
                loadLast(shown);
                ExpectEvents(take(), "'<p>shown'\n", __LINE__);
            }));
            ExpectEvents(take(), "", __LINE__);
        }
        {
            HeldCall held;
            Scene caller("a page whose call another thread makes", false, asking.page);
            ListenToAlternateNavigation(caller);
            LoadAlternate(caller, "<p>calls", "https://example.test/", "https://example.test/calls");
            caller.Turn();
            const MovingScene moving(asking), shown(asking);
            HoldCallsOf(caller, held);
            WKPageGoBack(moving.page);
            shown.AskThrough(caller, sources);
            Require(held.Run([&] { loadLast(caller); }, [&] {
                WKPageGetSourceForFrame(caller.page, WKPageGetMainFrame(caller.page), &sources, &AddSource);
                ExpectEvents(take(), "", __LINE__);
            }));
            ExpectEvents(take(), answersAfterTheLoad ? "'<p>shown'\n'<p>last'\n" : "'<p>shown'\n'<p>calls'\n", __LINE__);
        }
        {
            HeldCall held;
            const MovingScene moving(asking), shown(asking);
            HoldCallsOf(shown, held);
            WKPageGoBack(moving.page);
            loadLast(shown);
            shown.AskThrough(asking, sources);
            Require(held.Run([&shown] { shown.LoadNext(); }, [&] { ExpectEvents(take(), answersAfterTheLoad ? "" : "'<p>shown'\n", __LINE__); }));
            ExpectEvents(take(), answersAfterTheLoad ? "'<p>last'\n" : "", __LINE__);
        }
        {
            HeldCall held;
            const MovingScene moving(asking), shown(asking);
            HoldCallsOf(shown, held);
            Require(held.Run([&shown] { shown.LoadNext(); }, [&] {
                shown.AskThrough(asking, sources);
                ExpectEvents(take(), "", __LINE__);
            }));
            WKPageGoBack(moving.page);
            loadLast(shown);
            shown.AskThrough(asking, sources);
            ExpectEvents(take(), answersAfterTheLoad ? "'<p>next'\n'<p>last'\n" : "'<p>shown'\n'<p>shown'\n", __LINE__);
        }
        HeldCall held;
        const MovingScene moving(asking), shown(asking);
        HoldCallsOf(shown, held);
        Require(held.Run([&shown] { shown.LoadNext(); }, [&] { loadLast(shown); }));
        WKPageGoBack(moving.page);
        shown.AskThrough(asking, sources);
        ExpectEvents(take(), answersAfterTheLoad ? "'<p>last'\n" : "'<p>shown'\n", __LINE__);
    }
}

void TestHoldThatEndsBetweenTwoMoves() {
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const bool answersAfterTheLoad = sdkVersion < 0x09000000;
        std::string sources;
        HeldCall held;
        const Scene asking("a page whose process three others use");
        const MovingScene moving(asking), movingToo(asking), shown(asking);
        HoldCallsOf(shown, held);
        const auto loadAndAsk = [&](const Scene& movingFirst, const char* text) {
            WKPageGoBack(movingFirst.page);
            LoadAlternate(shown, text, "https://example.test/", "https://example.test/other");
            shown.AskThrough(shown, sources);
        };
        loadAndAsk(moving, "<p>1");
        loadAndAsk(movingToo, "<p>2");
        Require(held.Run([&shown] { shown.LoadNext(); }, [] {
            WKRunLoopCallOnMainThread([](void*) APS5_VABI { WKRunLoopStopMain(); }, nullptr);
            WKRunLoopRunMain();
        }));
        RunUntilIdle();
        const std::string answers = answersAfterTheLoad ? "'<p>1'\n'<p>2'\n" : "'<p>shown'\n'<p>shown'\n";
        ExpectEvents(sources, answers, __LINE__);
        shown.AskThrough(shown, sources);
        RunUntilIdle();
        ExpectEvents(sources, answers + "'<p>next'\n", __LINE__);
    }
}

void TestPageThatClosesDuringAMove() {
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        std::string sources;
        HeldCall held;
        const Scene asking("a page that asks for a frame whose page closes");
        const MovingScene moving(asking), shown(asking);
        HoldCallsOf(moving, held);
        WKPageGoBack(moving.page);
        shown.AskThrough(asking, sources);
        WKPageClose(shown.page);
        Require(held.Run([&moving] { moving.LoadNext(); }, [&] {
            RunUntilIdle();
            ExpectEvents(sources, "", __LINE__);
        }));
        RunUntilIdle();
        ExpectEvents(sources, "'<p>shown'\n", __LINE__);
    }
}

void TestQuestionAfterACloseDuringAMove() {
    for (const std::uint32_t sdkVersion : {0x06000000u, 0x09000000u}) {
        const ProgramOf program(sdkVersion);
        for (const bool moves : {false, true}) {
            std::string contents;
            HeldCall held;
            const Scene asking("a page whose process two others use");
            const MovingScene moving(asking), shown(asking);
            HoldCallsOf(moving, held);
            if (moves) WKPageGoBack(moving.page);
            WKPageClose(shown.page);
            Require(held.Run([&moving] { moving.LoadNext(); }, [&] {
                RunUntilIdle();
                WKPageGetContentsAsString(shown.page, &contents, &TakeContents);
                RunUntilIdle();
            }));
            RunUntilIdle();
            ExpectEvents(contents, "", __LINE__);
            WKPageTerminate(moving.page);
            RunUntilIdle();
            ExpectEvents(contents, "''", __LINE__);
        }
    }
}

void TestQuestionAndCloseDuringACall() {
    for (const std::uint32_t sdkVersion : {0x06000000u, 0x09000000u}) {
        const ProgramOf program(sdkVersion);
        for (const bool asksFirst : {true, false}) {
            std::string contents;
            HeldCall held;
            const Scene other("a page that closes during a call of another thread");
            const Scene shown("a page that closes during a call of another thread", false, other.page);
            LoadBytes(shown, "hello", "text/plain", nullptr);
            RunUntilIdle();
            HoldCallsOf(shown, held);
            const auto ask = [&] { WKPageGetContentsAsString(shown.page, &contents, &TakeContents); };
            Require(held.Run([&shown] { LoadAlternate(shown, "<p>next", "https://example.test/", "https://example.test/next"); }, [&] {
                RunUntilIdle();
                if (asksFirst) ask();
                WKPageClose(shown.page);
                RunUntilIdle();
                if (!asksFirst) ask();
                RunUntilIdle();
            }));
            RunUntilIdle();
            ExpectEvents(contents, asksFirst ? "'hello'" : "", __LINE__);
            WKPageTerminate(other.page);
            RunUntilIdle();
            ExpectEvents(contents, asksFirst ? "'hello'" : "''", __LINE__);
        }
    }
}

void TestProcessThatEndsDuringAMove() {
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        std::string sources;
        const auto take = [&sources] {
            RunUntilIdle();
            return std::exchange(sources, {});
        };
        HeldCall movingCall, otherCall;
        const Scene asking("a page whose process three others use");
        const MovingScene moving(asking), other(asking), shown(asking);
        HoldCallsOf(moving, movingCall);
        HoldCallsOf(other, otherCall);
        WKPageGoBack(moving.page);
        shown.AskThrough(shown, sources);
        shown.AskThrough(other, sources);
        Require(movingCall.Run([&moving] { moving.LoadNext(); }, [&] {
            ExpectEvents(take(), "", __LINE__);
            WKPageTerminate(shown.page);
            ExpectEvents(take(), sdkVersion < 0x06000000 ? "'' error\n'' error\n" : "''\n''\n", __LINE__);
            shown.LoadNext();
            other.LoadNext();
            ExpectEvents(take(), "", __LINE__);
            Require(otherCall.Run([&other] { LoadAlternate(other, "<p>last", "https://example.test/", "https://example.test/last"); }, [&] {
                WKPageGetSourceForFrame(shown.page, WKPageGetMainFrame(other.page), &sources, &AddSource);
                ExpectEvents(take(), "", __LINE__);
                movingCall.Return();
                ExpectEvents(take(), "", __LINE__);
            }));
            ExpectEvents(take(), sdkVersion < 0x09000000 ? "'<p>last'\n" : "'<p>next'\n", __LINE__);
        }));
    }
}

void TestLoadAfterTheEndOfAProcess() {
    enum class End { BeforeTheQuestionArrives, BehindTheCall, BehindTheMove };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto end : {End::BeforeTheQuestionArrives, End::BehindTheCall, End::BehindTheMove}) {
            std::string ended, sources;
            HeldCall movingCall, firstCall, secondCall;
            const Scene first("a page that loads again while others of its old process wait");
            const MovingScene moving(first), other(first), shown(first);
            HoldCallsOf(moving, movingCall);
            HoldCallsOf(other, firstCall);
            const auto endProcess = [&] {
                WKPageTerminate(shown.page);
                RunUntilIdle();
            };
            const auto expectAnswer = [&] {
                shown.LoadNext();
                RunUntilIdle();
                Require(WKPageGetMainFrame(shown.page));
                WKPageGetSourceForFrame(shown.page, WKPageGetMainFrame(shown.page), &sources, &AddSource);
                RunUntilIdle();
                ExpectEvents(sources, "'<p>next'\n", __LINE__);
            };
            Require(firstCall.Run([&other] { other.LoadNext(); }, [&] {
                RunUntilIdle();
                other.AskThrough(other, ended);
                other.AskThrough(shown, ended);
                if (end == End::BeforeTheQuestionArrives) {
                    endProcess();
                    return expectAnswer();
                }
                RunUntilIdle();
                WKPageGoBack(moving.page);
                Require(movingCall.Run([&moving] { moving.LoadNext(); }, [&] {
                    RunUntilIdle();
                    if (end == End::BehindTheCall) endProcess();
                    firstCall.Return();
                    RunUntilIdle();
                    if (end == End::BehindTheCall) return expectAnswer();
                    endProcess();
                    HoldCallsOf(other, secondCall);
                    Require(secondCall.Run([&other] { LoadAlternate(other, "<p>last", "https://example.test/", "https://example.test/last"); }, [&] {
                        RunUntilIdle();
                        movingCall.Return();
                        RunUntilIdle();
                        expectAnswer();
                    }));
                }));
            }));
            RunUntilIdle();
        }
    }
}

void TestUnreachableAddressOfAnotherThread() {
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        Scene scene("an unreachable address of another thread");
        scene.Load("<p>1");
        scene.Turn();
        ListenToAlternateNavigation(scene);
        const auto shown = UnreachableText(scene.page);
        OnAnotherThread([&scene] { LoadAlternate(scene, "<p>2", "https://example.test/", "https://example.test/lost"); });
        Require(UnreachableText(scene.page) == shown);
        scene.Turn();
        Require(UnreachableText(scene.page) == "'H/lost'");
    }
}

struct ThreadPresentation {
    explicit ThreadPresentation(const Scene& scene) : page(scene.page) {}

    void Ask() { WKPageCallAfterNextPresentationUpdate(page, this, &Presented); }

    static void APS5_VABI Presented(const void* error, void* context) {
        auto& presentation = *static_cast<ThreadPresentation*>(context);
        presentation.answers += std::string(_ZN3WTF13isMainRunLoopEv() ? "main" : "other") + (error ? " error" : "");
        if (const auto hook = std::exchange(presentation.onAnswer, nullptr)) hook();
    }

    const void* page;
    std::string answers;
    std::function<void()> onAnswer;
};

void TestPresentationOfAnotherThread() {
    void (*const ends[])(Scene& scene) = {
        [](Scene& scene) { WKPageClose(scene.page); },
        [](Scene& scene) { WKPageTerminate(scene.page); },
        [](Scene& scene) { WKRelease(std::exchange(scene.view, nullptr)); },
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const bool answersAtTheEnd = sdkVersion >= 0x09000000;
        Scene scene("a presentation that another thread asks for");
        ThreadPresentation early(scene), first(scene), inside(scene);
        OnAnotherThread([&early] { early.Ask(); });
        Require(early.answers == (answersAtTheEnd ? "other" : "other error"));
        scene.Load("<p>1");
        scene.Turn();
        first.onAnswer = [&] { OnAnotherThread([&inside] { inside.Ask(); }); };
        OnAnotherThread([&first] { first.Ask(); });
        Require(first.answers.empty());
        scene.Turn();
        Require(first.answers == "main" && inside.answers == "main");

        for (const auto end : ends) {
            for (const auto& [asksOnMain, endsOnMain] : {std::pair{true, false}, std::pair{false, true}, std::pair{false, false}}) {
                Scene ended("a presentation of a page that ends");
                ended.Load("<p>1");
                ended.Turn();
                ThreadPresentation asked(ended);
                if (asksOnMain) asked.Ask();
                else OnAnotherThread([&asked] { asked.Ask(); });
                if (endsOnMain) end(ended);
                else OnAnotherThread([&] { end(ended); });
                Require(asked.answers.empty());
                ended.Turn();
                Require(asked.answers == (answersAtTheEnd ? "main" : ""));
            }
        }

        for (const bool asksOnMain : {true, false}) {
            Scene restarted("a presentation of a process that ends before the next load");
            restarted.Load("<p>1");
            restarted.Turn();
            ThreadPresentation asked(restarted), later(restarted);
            const auto restart = [&] {
                WKPageTerminate(restarted.page);
                restarted.Load("<p>2");
                later.Ask();
            };
            if (asksOnMain) asked.Ask();
            else OnAnotherThread([&asked] { asked.Ask(); });
            if (asksOnMain) OnAnotherThread(restart);
            else restart();
            Require(asked.answers.empty() && later.answers.empty());
            restarted.Turn();
            Require(asked.answers == (answersAtTheEnd ? "main" : "") && later.answers == "main");
        }

        for (const bool asksLastOnMain : {true, false}) {
            Scene both("two presentations asked for before the next one");
            both.Load("<p>1");
            both.Turn();
            ThreadPresentation replaced(both), last(both);
            if (asksLastOnMain) OnAnotherThread([&replaced] { replaced.Ask(); });
            else replaced.Ask();
            if (asksLastOnMain) last.Ask();
            else OnAnotherThread([&last] { last.Ask(); });
            both.Turn();
            both.Turn();
            Require(replaced.answers.empty() && last.answers == "main");
        }

        for (const bool asksOnMainToo : {true, false}) {
            Scene looping("a loop inside an answer that waits for the next presentation");
            looping.Load("<p>1");
            looping.Turn();
            ThreadPresentation outer(looping), ofThread(looping), ofMain(looping);
            auto& awaited = asksOnMainToo ? ofMain : ofThread;
            awaited.onAnswer = [] { WKRunLoopStopMain(); };
            outer.onAnswer = [&] {
                OnAnotherThread([&ofThread] { ofThread.Ask(); });
                if (asksOnMainToo) ofMain.Ask();
                WKRunLoopRunMain();
            };
            outer.Ask();
            looping.Turn();
            Require(outer.answers == "main" && awaited.answers == "main" && (!asksOnMainToo || ofThread.answers.empty()));
        }

        HeldCall held;
        Scene next("a presentation of the next process while a thread still ends the one before");
        next.Load("<p>1");
        next.Turn();
        ThreadPresentation ofEnded(next), ofNext(next);
        HoldCallsOf(next, held);
        ofEnded.Ask();
        Require(held.Run([&next] { WKPageTerminate(next.page); }, [&] {
            RunUntilIdle();
            next.Load("<p>2");
            ofNext.Ask();
            RunUntilIdle();
            Require(ofEnded.answers.empty() && ofNext.answers.empty());
        }));
        next.Turn();
        Require(ofEnded.answers == (answersAtTheEnd ? "main" : "") && ofNext.answers == "main");

        for (const bool restartsInside : {true, false}) {
            Scene again("a presentation asked for inside the last answer of a process");
            again.Load("<p>1");
            again.Turn();
            ThreadPresentation last(again), inside(again);
            last.onAnswer = [&] {
                if (restartsInside) again.Load("<p>2");
                inside.Ask();
            };
            last.Ask();
            if (restartsInside) WKPageTerminate(again.page);
            else OnAnotherThread([&again] {
                WKPageTerminate(again.page);
                again.Load("<p>2");
            });
            again.Turn();
            again.Turn();
            Require(last.answers == (answersAtTheEnd ? "main" : "") && inside.answers == last.answers);
        }
    }
}

void TestDuePresentationOfAHeldPage() {
    using Step = void (*)(Scene& scene, ThreadPresentation& next);
    const Step ask = [](Scene&, ThreadPresentation& next) { next.Ask(); };
    const Step askOnAnotherThread = [](Scene&, ThreadPresentation& next) { OnAnotherThread([&next] { next.Ask(); }); };
    const Step load = [](Scene& scene, ThreadPresentation&) { LoadAlternate(scene, "<p>3", "https://example.test/", "https://example.test/last"); };
    const Step terminate = [](Scene& scene, ThreadPresentation&) { WKPageTerminate(scene.page); };
    const Step close = [](Scene& scene, ThreadPresentation&) { WKPageClose(scene.page); };
    const Step release = [](Scene& scene, ThreadPresentation&) { WKRelease(std::exchange(scene.view, nullptr)); };
    const struct {
        Step insideTheAnswer;
        std::vector<Step> afterwards;
        bool isNextAnswered;
        bool isNextAnsweredAtTheEnd;
    } cases[] = {
        {nullptr, {ask}, true, false}, {nullptr, {askOnAnotherThread}, true, false}, {nullptr, {terminate}, false, false}, {nullptr, {close}, false, false},
        {nullptr, {askOnAnotherThread, terminate}, false, true}, {nullptr, {askOnAnotherThread, close}, false, true}, {load, {}, false, false}, {terminate, {}, false, false},
        {close, {}, false, false}, {release, {}, false, false},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto& [insideTheAnswer, afterwards, isNextAnswered, isNextAnsweredAtTheEnd] : cases) {
            HeldCall held;
            Scene scene("a due presentation while another thread is inside a call on the page");
            scene.Load("<p>1");
            scene.Turn();
            WKPageSetPageNavigationClient(scene.page, nullptr);
            ThreadPresentation due(scene), next(scene);
            if (insideTheAnswer) due.onAnswer = [&] { insideTheAnswer(scene, next); };
            HoldCallsOf(scene, held);
            Require(held.Run([&scene] { LoadAlternate(scene, "<p>2", "https://example.test/", "https://example.test/next"); }, [&] {
                RunUntilIdle();
                due.Ask();
                RunUntilIdle();
                Require(due.answers == "main");
                for (const Step step : afterwards) step(scene, next);
                RunUntilIdle();
            }));
            scene.Turn();
            scene.Turn();
            Require(due.answers == "main" && next.answers == (isNextAnswered || (isNextAnsweredAtTheEnd && sdkVersion >= 0x09000000) ? "main" : ""));
        }
    }
}

void TestListClearedByAnotherThread() {
    struct Cleared {
        const Scene& scene;
        HeldCall call{};
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        Scene scene("a list that another thread clears");
        ListenToAlternateNavigation(scene);
        for (const char* address : {"https://example.test/x", "https://example.test/y"}) {
            LoadAlternate(scene, "<p>1", "https://example.test/", address);
            scene.Turn();
        }
        scene.ListenToNavigation();
        Cleared cleared{scene};
        WKPageStateClientV0 client{};
        client.base = {0, &cleared};
        client.didChangeCanGoBack = [](const void* clientInfo) APS5_VABI {
            if (_ZN3WTF13isMainRunLoopEv()) return;
            auto& told = *const_cast<Cleared*>(static_cast<const Cleared*>(clientInfo));
            told.scene.Load("<p>2");
            told.call.Hold();
        };
        WKPageSetPageStateClient(scene.page, &client.base);
        ThreadPresentation presentation(scene);
        scene.TakeEvents();
        const auto clear = [&scene] { WKBackForwardListClear(WKPageGetBackForwardList(scene.page)); };
        Require(cleared.call.Run(clear, [&] {
            scene.Turn();
            presentation.Ask();
            scene.Turn();
            RequireEvents(scene, "");
            Require(presentation.answers == "main");
        }));
        scene.Turn();
        RequireEvents(scene, "\nstart\ncommit\nparsed\nfinish");
        Require(presentation.answers == "main");
        WKPageSetPageStateClient(scene.page, nullptr);
    }
}

void TestStopsOfAnotherThread() {
    const Scene::Hook calls[] = {
        [](Scene& scene) { scene.Load("<img src=a>"); },
        [](Scene& scene) { LoadBytes(scene, "<p>x", "text/html", "shift_jis"); },
    };
    for (const auto& call : calls) {
        Scene scene("stop of another thread");
        const auto expected = Stopped([&] { call(scene); });
        Require(expected != "no error" && expected != "another error");
        RequireEvents(scene, "");
        OnAnotherThread([&] { call(scene); });
        RequireEvents(scene, kLoadCall);
        Require(Stopped([&] { scene.Turn(); }) == expected);
        scene.Load("<title>x</title>");
        scene.Turn();
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
    }
    Scene scene("load behind a stop of another thread");
    const auto expected = Stopped([&] { calls[0](scene); });
    scene.stateHooks[LoadingChanged] = [](Scene& at) { at.Load("<title>x</title>"); };
    OnAnotherThread([&] { calls[0](scene); });
    Require(Stopped([&] { scene.Turn(); }) == expected);
    scene.Turn();
    Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
}

std::string_view AddressOfDocument(const Scene& scene) {
    const auto* address = NKWebKit::PageLoader::Of(scene.page, "a shown document").ShownDocument()->content.document->url.impl;
    return {static_cast<const char*>(address->data), address->length};
}

void TestDocumentsLeftByAnotherThread() {
    const std::pair<const char*, Scene::Hook> calls[] = {
        {"close", [](Scene& scene) { WKPageClose(scene.page); }},
        {"terminate", [](Scene& scene) { WKPageTerminate(scene.page); }},
        {"release", [](Scene& scene) { WKRelease(std::exchange(scene.view, nullptr)); }},
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const bool isWaitingForPolicy : {false, true}) {
            for (const auto& [name, call] : calls) {
                const unsigned count = CountDocuments();
                Scene scene(name);
                if (isWaitingForPolicy) scene.ListenToNavigation(true);
                OnAnotherThread([&] { scene.Load("<title>x</title>"); });
                scene.Turn();
                Require(CountDocuments() == count + 1 && (isWaitingForPolicy || AddressOfDocument(scene) == "https://example.test/a"));
                OnAnotherThread([&] {
                    if (scene.listener) WKRelease(std::exchange(scene.listener, nullptr));
                    call(scene);
                });
                Require(CountDocuments() == count + 1);
                const auto* loader = scene.view ? &NKWebKit::PageLoader::Of(scene.page, name) : nullptr;
                Require(isWaitingForPolicy || !loader || loader->ShownDocument());
                scene.Turn();
                Require(CountDocuments() == count && (!loader || !loader->ShownDocument()));
            }
        }
        const unsigned count = CountDocuments();
        Scene scene("terminate on the main thread");
        scene.Load("<title>x</title>", "https://example.test/b");
        scene.Turn();
        Require(CountDocuments() == count + 1);
        Require(AddressOfDocument(scene) == "https://example.test/b");
        WKPageTerminate(scene.page);
        Require(CountDocuments() == count);
    }
}

struct StateClientOfAnotherThread {
    explicit StateClientOfAnotherThread(const Scene& scene, const char* nested) : page(scene.page), nested(nested) {
        WKPageStateClientV0 stateClient{};
        stateClient.base = {0, this};
        stateClient.willChangeIsLoading = &WillChange;
        stateClient.didChangeIsLoading = &DidChange;
        WKPageSetPageStateClient(page, &stateClient.base);
        WKPageNavigationClientV3 navigationClient{};
        navigationClient.base = {3, this};
        navigationClient.decidePolicyForNavigationAction = &DecidePolicy;
        navigationClient.didStartProvisionalNavigation = &Start;
        WKPageSetPageNavigationClient(page, &navigationClient.base);
    }

    static StateClientOfAnotherThread& Of(const void* clientInfo) { return *const_cast<StateClientOfAnotherThread*>(static_cast<const StateClientOfAnotherThread*>(clientInfo)); }

    static void APS5_VABI WillChange(const void* clientInfo) {
        if (!_ZN3WTF13isMainRunLoopEv()) ++Of(clientInfo).openChanges;
    }

    static void APS5_VABI DidChange(const void* clientInfo) {
        if (_ZN3WTF13isMainRunLoopEv()) return;
        auto& client = Of(clientInfo);
        if (const auto* html = std::exchange(client.nested, nullptr)) WKPageLoadHTMLString(client.page, Text(html).Get(), nullptr);
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (!client.isOvertaken && std::chrono::steady_clock::now() < end) std::this_thread::yield();
        --client.openChanges;
    }

    static void APS5_VABI DecidePolicy(const void*, const void*, const void* listener, const void*, const void* clientInfo) {
        auto& client = Of(clientInfo);
        if (client.keepsListener && !client.listener) client.listener = WKRetain(listener);
        else WKFramePolicyListenerUse(listener);
    }

    static void APS5_VABI Start(const void*, const void*, const void*, const void* clientInfo) {
        auto& client = Of(clientInfo);
        ++client.starts;
        if (client.openChanges) client.isOvertaken = true;
    }

    int StopsDuring(const std::function<void()>& call) {
        std::atomic<bool> hasReturned{false};
        std::thread other([&] {
            call();
            hasReturned = true;
        });
        int stops = 0;
        for (bool isLast = false; !isLast;) {
            isLast = hasReturned;
            if (Stopped([] { RunUntilIdle(); }) == "no error") continue;
            ++stops;
            if (openChanges) isOvertaken = true;
        }
        other.join();
        return stops;
    }

    const void* page;
    const char* nested;
    const void* listener = nullptr;
    bool keepsListener = false;
    int starts = 0;
    std::atomic<int> openChanges{0};
    std::atomic<bool> isOvertaken{false};
};

void TestStateClientOfAnotherThread() {
    for (const auto& [nested, stops] : {std::pair{"<title>x</title>", 0}, std::pair{"<img src=a>", 1}}) {
        Scene scene("state client of another thread");
        StateClientOfAnotherThread client(scene, nested);
        Require(client.StopsDuring([&] { scene.Load("<title>x</title>", nullptr); }) == stops);
        RunUntilIdle();
        Require(!client.isOvertaken && !client.openChanges && client.starts > 0);
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
    }
    {
        Scene scene("policy answer of another thread");
        StateClientOfAnotherThread client(scene, "<title>x</title>");
        client.keepsListener = true;
        scene.Load("<title>ignored</title>", nullptr);
        RunUntilIdle();
        const Owned listener(client.listener);
        Require(listener.Get() && client.nested && client.StopsDuring([&] { WKFramePolicyListenerIgnore(listener.Get()); }) == 0);
        RunUntilIdle();
        Require(!client.isOvertaken && !client.openChanges && !client.nested && client.starts == 1);
        Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
    }
}

struct EndedByAnotherThread {
    EndedByAnotherThread(const void* page, std::atomic<int>& callbacksLeft) : page(page), callbacksLeft(callbacksLeft) {
        WKPageNavigationClientV3 client{};
        client.base = {3, this};
        client.webProcessDidTerminate = &LoadAgain;
        client.didStartProvisionalNavigation = &Start;
        WKPageSetPageNavigationClient(page, &client.base);
    }

    static void APS5_VABI LoadAgain(const void* page, std::uint32_t, const void* clientInfo) {
        auto& ended = *const_cast<EndedByAnotherThread*>(static_cast<const EndedByAnotherThread*>(clientInfo));
        WKPageLoadPlainTextString(page, Text("2").Get());
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (!ended.starts && std::chrono::steady_clock::now() < end) std::this_thread::yield();
        --ended.callbacksLeft;
    }

    static void APS5_VABI Start(const void*, const void*, const void*, const void* clientInfo) {
        auto& ended = *const_cast<EndedByAnotherThread*>(static_cast<const EndedByAnotherThread*>(clientInfo));
        if (ended.callbacksLeft) ended.isOvertaken = true;
        ++ended.starts;
    }

    const void* page;
    std::atomic<int>& callbacksLeft;
    std::atomic<int> starts{0};
    std::atomic<bool> isOvertaken{false};
};

void TestProcessesEndedByAnotherThread() {
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        Scene first("process ended by another thread");
        Scene second("process ended by another thread", false, first.page);
        for (const auto* scene : {&first, &second}) WKPageLoadPlainTextString(scene->page, Text("1").Get());
        RunUntilIdle();
        std::atomic<int> callbacksLeft{2};
        EndedByAnotherThread clients[] = {{first.page, callbacksLeft}, {second.page, callbacksLeft}};
        std::atomic<bool> hasReturned{false};
        std::thread other([&] {
            WKPageTerminate(first.page);
            hasReturned = true;
        });
        for (bool isLast = false; !isLast;) {
            isLast = hasReturned;
            RunUntilIdle();
        }
        other.join();
        Require(!callbacksLeft);
        for (const auto& client : clients) Require(client.starts == 1 && !client.isOvertaken && ContentsOf(client.page) == "'2'");
    }
}

#ifdef _WIN32

struct QuestionLocks {
    enum class State { Asks, Waits, Done };

    static void Change(State next) {
        state = next;
        state.notify_all();
    }

    static int Lock(pthread_mutex_t* mutex) {
        if (std::this_thread::get_id() == asking.load() && !held++) Pass();
        return lock(mutex);
    }

    static int Unlock(pthread_mutex_t* mutex) {
        const int result = unlock(mutex);
        if (std::this_thread::get_id() == asking.load() && !--held) Pass();
        return result;
    }

    static void Pass() {
        if (++count != pausedAt) return;
        Change(State::Waits);
        state.wait(State::Waits);
    }

    static void Install() {
        if (lock) return;
        Require(InspectorTest::ReplaceLibraryImport("pthread_mutex_lock", &Lock, lock) && InspectorTest::ReplaceLibraryImport("pthread_mutex_unlock", &Unlock, unlock));
    }

    static inline std::atomic<std::thread::id> asking;
    static inline std::atomic<State> state;
    static inline int held;
    static inline int count;
    static inline int pausedAt;
    static inline int (*lock)(pthread_mutex_t*);
    static inline int (*unlock)(pthread_mutex_t*);
};

#endif

void TestQuestionsWhileTheirPageEnds() {
#ifdef _WIN32
    using Locks = QuestionLocks;
    Locks::Install();
    const std::pair<const char*, Scene::Hook> endings[] = {
        {"terminate", [](Scene& scene) { WKPageTerminate(scene.page); }},
        {"terminate and load", [](Scene& scene) { WKPageTerminate(scene.page); WKPageLoadPlainTextString(scene.page, Text("2").Get()); scene.Turn(); }},
        {"close", [](Scene& scene) { WKPageClose(scene.page); scene.Turn(); }},
    };
    constexpr decltype(&WKPageGetContentsAsString) questions[] = {&WKPageGetContentsAsString, &WKPageGetSelectionAsWebArchiveData};
    static constexpr auto countAnswer = +[](const void*, const void*, void* context) APS5_VABI { ++*static_cast<int*>(context); };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const auto question : questions) {
            for (const auto& [name, end] : endings) {
                Locks::pausedAt = 0;
                do {
                    ++Locks::pausedAt;
                    Locks::count = 0;
                    Scene scene(name);
                    WKPageLoadPlainTextString(scene.page, Text("1").Get());
                    scene.Turn();
                    int answers = 0;
                    Locks::state = Locks::State::Asks;
                    std::thread other([&] {
                        Locks::asking = std::this_thread::get_id();
                        question(scene.page, &answers, countAnswer);
                        Locks::asking = std::thread::id();
                        Locks::Change(Locks::State::Done);
                    });
                    Locks::state.wait(Locks::State::Asks);
                    if (Locks::state == Locks::State::Waits) {
                        end(scene);
                        Locks::Change(Locks::State::Asks);
                    }
                    other.join();
                    scene.Turn();
                    Require(answers == 1);
                } while (Locks::count >= Locks::pausedAt);
                Require(Locks::pausedAt > 1 && !Locks::held);
            }
        }
    }
#endif
}

void TestContentsThatStopForAnotherThread() {
    constexpr const char* stop = "WKPageGetContentsAsString not implemented";
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        for (const bool isMarkup : {true, false}) {
            Scene scene("contents that stop for another thread");
            const auto* group = WKPageGetPageGroup(scene.page);
            const auto addStyle = [&] { WKPageGroupAddUserStyleSheet(group, Text("p { color: red }").Get(), nullptr, nullptr, nullptr, 0); };
            const auto ask = [&] { WKPageGetContentsAsString(scene.page, &scene, &AddContents); };
            if (isMarkup) scene.Load("<p>x");
            else WKPageLoadPlainTextString(scene.page, Text("x").Get());
            if (!isMarkup) addStyle();
            scene.Turn();
            scene.TakeEvents();
            Require(Stopped(ask) == stop);
            OnAnotherThread(ask);
            Require(Stopped([&] { scene.Turn(); }) == stop);
            scene.Turn();
            RequireEvents(scene, "");
            if (isMarkup) continue;

            OnAnotherThread(ask);
            WKPageGroupRemoveAllUserStyleSheets(group);
            scene.Turn();
            RequireEvents(scene, "\ncontents 'x'");
            ask();
            addStyle();
            Require(Stopped([&] { scene.Turn(); }) == stop);
            WKPageGroupRemoveAllUserStyleSheets(group);
            scene.Turn();
            RequireEvents(scene, "");

            const auto later = [](std::function<void()> task) {
                WKRunLoopCallOnMainThread([](void* context) APS5_VABI { (*std::unique_ptr<std::function<void()>>(static_cast<std::function<void()>*>(context)))(); }, new std::function<void()>(std::move(task)));
            };
            ask();
            later(addStyle);
            scene.Turn();
            RequireEvents(scene, "\ncontents 'x'");
            OnAnotherThread(ask);
            later([&] { WKPageGroupRemoveAllUserStyleSheets(group); });
            Require(Stopped([&] { scene.Turn(); }) == stop);
            scene.Turn();
            RequireEvents(scene, "");
        }
    }
}

struct ContentsCounter {
    static void APS5_VABI Take(const void* contents, const void* error, void* context) {
        Require(_ZN3WTF13isMainRunLoopEv() && contents);
        auto& counter = *static_cast<ContentsCounter*>(context);
        const auto text = Utf8(contents);
        Require(text.empty() || (!error && text.size() == 4000 && text.find_first_not_of(text[0]) == std::string::npos));
        if (!text.empty()) ++counter.answers;
        --counter.open;
    }

    std::atomic<int> open{0};
    int answers = 0;
};

void TestContentsDuringLoads() {
    const Owned texts[] = {Text(std::string(4000, 'a').c_str()), Text(std::string(4000, 'b').c_str())};
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        Scene scene("contents during loads");
        WKPageSetPageStateClient(scene.page, nullptr);
        WKPageSetPageNavigationClient(scene.page, nullptr);
        WKPageLoadPlainTextString(scene.page, texts[0].Get());
        RunUntilIdle();
        ContentsCounter counter;
        std::atomic<bool> isDone{false};
        std::thread other([&] {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
            while (std::chrono::steady_clock::now() < end) {
                if (counter.open > 50) {
                    std::this_thread::yield();
                    continue;
                }
                ++counter.open;
                WKPageGetContentsAsString(scene.page, &counter, &ContentsCounter::Take);
            }
            isDone = true;
        });
        for (int load = 1; !isDone; ++load) {
            WKPageLoadPlainTextString(scene.page, texts[load % 2].Get());
            RunUntilIdle();
        }
        other.join();
        RunUntilIdle();
        Require(!counter.open && counter.answers > 0);
    }
}

struct QuietScene : Scene {
    QuietScene() : Scene("loads of two threads") {
        WKPageSetPageStateClient(page, nullptr);
        WKPageNavigationClientV3 client{};
        client.base = {3, this};
        client.decidePolicyForNavigationAction = &DecideLater;
        WKPageSetPageNavigationClient(page, &client.base);
    }
    ~QuietScene() { Answer(); }

    static void APS5_VABI DecideLater(const void*, const void*, const void* listener, const void*, const void* clientInfo) {
        auto& scene = *const_cast<QuietScene*>(static_cast<const QuietScene*>(clientInfo));
        const Owned replaced(scene.waiting.exchange(WKRetain(listener)));
    }

    void Answer() {
        const Owned answered(waiting.exchange(nullptr));
        if (answered.Get()) WKFramePolicyListenerUse(answered.Get());
    }

    std::atomic<const void*> waiting{nullptr};
};

void TestLoadsOfTwoThreads() {
    constexpr const char* html = "<title>x</title><div class=a><p id=b><a href=c>d</a></p></div>";
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        QuietScene scenes[3];
        for (const auto& scene : scenes) scene.Load(html);
        std::atomic<int> turns{0};
        std::atomic<bool> isDone{false};
        std::thread other([&] {
            const auto waitForTurn = [&turns] {
                const int before = turns;
                while (turns < before + 2) std::this_thread::yield();
            };
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
            do {
                for (const int scene : {1, 2, 1, 2}) scenes[scene].Load(html);
                waitForTurn();
                for (const int scene : {1, 2}) scenes[scene].Answer();
                waitForTurn();
            } while (std::chrono::steady_clock::now() < end);
            isDone = true;
        });
        while (!isDone) {
            scenes[0].Load(html);
            RunUntilIdle();
            scenes[0].Answer();
            RunUntilIdle();
            ++turns;
        }
        other.join();
        RunUntilIdle();
        for (const auto& scene : scenes) Require(Quoted(Owned(WKPageCopyTitle(scene.page))) == "'x'");
    }
}

void TestManyLoadsOfAnotherThread() {
#ifdef _WIN32
    static std::atomic<std::size_t> allocations;
    static void* (*libraryNew)(std::size_t);
    static constexpr auto countedNew = +[](std::size_t size) {
        ++allocations;
        return libraryNew(size);
    };
    Require(InspectorTest::ReplaceLibraryImport("_Znwy", countedNew, libraryNew));
    const Owned text(Text("x"));
    const auto allocationsToDeliver = [&](int loads) {
        Scene scene("many loads of another thread");
        OnAnotherThread([&] {
            for (int count = 0; count < loads; ++count) WKPageLoadPlainTextString(scene.page, text.Get());
        });
        const std::size_t before = allocations;
        RunUntilIdle();
        return allocations - before;
    };
    const auto few = allocationsToDeliver(100);
    const auto many = allocationsToDeliver(400);
    Require(few > 100 && many < 5 * few);
#endif
}

void TestSchemesOfTheProcessThatALoadStarts() {
    constexpr const char* form = "<form action=blob:https://a.test/1></form><title>yes</title>";
    constexpr const char* stop = "WKPageLoadHTMLString: a document with a form action that may be insecure not implemented";
    const ProgramOf program(0x08600000);
    Scene running("a process older than the secure scheme");
    running.Load("<title>x</title>");
    running.Turn();
    const Owned configuration(WKPageConfigurationCreate());
    const Owned context(WKContextCreate());
    WKContextSetUsesSingleWebProcess(context.Get(), true);
    WKPageConfigurationSetContext(configuration.Get(), context.Get());
    const Owned first(WKViewCreate(configuration.Get())), second(WKViewCreate(configuration.Get()));
    WKPageLoadPlainTextString(WKViewGetPage(first.Get()), Text("x").Get());
    RunUntilIdle();
    Scene restarted("a page whose process starts again before the registration");
    Scene waiting("a page that joins the process of its related page again", false, restarted.page);
    restarted.Load("<title>x</title>");
    restarted.Turn();
    WKPageTerminate(restarted.page);
    restarted.Turn();
    restarted.Load("<title>x</title>");
    restarted.Turn();

    Scene registering("a context that calls blob secure");
    WKContextRegisterURLSchemeAsSecure(WKPageGetContext(registering.page), Text("blob").Get());
    ExpectEvents(Stopped([&] { running.Load(form); }), stop, __LINE__);
    Scene related("a page that joins the older process", false, running.page);
    ExpectEvents(Stopped([&] { related.Load(form); }), stop, __LINE__);
    ExpectEvents(Stopped([&] { WKPageLoadHTMLString(WKViewGetPage(second.Get()), Text(form).Get(), Address("https://example.test/a").Get()); }), stop, __LINE__);
    ExpectEvents(Stopped([&] { waiting.Load(form); }), stop, __LINE__);
    Scene starting("a page whose process starts after the registration");
    starting.Load(form);
    ExpectEvents(EventsOfParsing(starting), "\n. wNet dNet", __LINE__);
    Require(Quoted(Owned(WKPageCopyTitle(starting.page))) == "'yes'");
}

}  // namespace

void TestPresentationOfAProcessThatIsGone() {
#ifdef _WIN32
    using Locks = QuestionLocks;
    enum class Moment { BeforeTheTurn, AfterTheTurn, InsideTheNewAnswer };
    Locks::Install();
    constexpr int kBeforeTheProcessIsRead = 1;
    const auto runTurnsInside = [] {
        for (int turn = 0; turn < 3; ++turn) {
            WKRunLoopCallOnMainThread(&StopTheLoop, nullptr);
            WKRunLoopRunMain();
        }
    };
    for (const auto sdkVersion : kProgramsOfEachWebKit) {
        const ProgramOf program(sdkVersion);
        const std::string answerAtTheEnd = sdkVersion >= 0x09000000 ? "main" : "";
        for (const auto moment : {Moment::BeforeTheTurn, Moment::AfterTheTurn, Moment::InsideTheNewAnswer}) {
            Locks::pausedAt = 0;
            do {
                ++Locks::pausedAt;
                Locks::count = 0;
                Scene scene("a presentation that is asked for while the process changes");
                scene.Load("<p>1");
                scene.Turn();
                ThreadPresentation late(scene), next(scene);
                std::string nextBeforeLateEnds;
                ThreadPresentation replaced(scene), last(scene);
                replaced.Ask();
                OnAnotherThread([&last] { last.Ask(); });
                scene.Turn();
                Require(replaced.answers.empty() && last.answers == "main");
                Locks::state = Locks::State::Asks;
                std::thread other([&] {
                    Locks::asking = std::this_thread::get_id();
                    late.Ask();
                    Locks::asking = std::thread::id();
                    Locks::Change(Locks::State::Done);
                });
                const auto goOn = [&other] {
                    Locks::Change(Locks::State::Asks);
                    other.join();
                };
                Locks::state.wait(Locks::State::Asks);
                const bool isBetween = Locks::state == Locks::State::Waits;
                const bool isLate = isBetween && Locks::pausedAt > kBeforeTheProcessIsRead;
                if (isBetween) {
                    WKPageTerminate(scene.page);
                    scene.Load("<p>2");
                    if (isLate) {
                        late.onAnswer = [&] {
                            if (next.answers.empty()) runTurnsInside();
                            nextBeforeLateEnds = next.answers;
                        };
                    }
                    if (moment == Moment::InsideTheNewAnswer) {
                        next.onAnswer = [&] {
                            goOn();
                            runTurnsInside();
                        };
                    }
                    next.Ask();
                    if (moment != Moment::BeforeTheTurn) scene.Turn();
                }
                if (other.joinable()) goOn();
                scene.Turn();
                if (isLate) {
                    Require(next.answers == "main");
                    Require(late.answers == answerAtTheEnd && nextBeforeLateEnds == answerAtTheEnd);
                }
            } while (Locks::count >= Locks::pausedAt);
            Require(Locks::pausedAt > kBeforeTheProcessIsRead + 1 && !Locks::held);
        }

        Scene scene("a presentation that another one replaces before the process ends");
        scene.Load("<p>1");
        scene.Turn();
        ThreadPresentation first(scene), second(scene);
        first.Ask();
        OnAnotherThread([&second] { second.Ask(); });
        WKPageTerminate(scene.page);
        scene.Turn();
        Require(first.answers.empty() && second.answers == answerAtTheEnd);
    }
#endif
}

int main() {
    Require(ProcessParametersFixture::Install(processParameters.data(), processParameters.size()));
    Require(!_ZN3WTF13isMainRunLoopEv());
    WKRunLoopInitializeMain();
    Require(_ZN3WTF13isMainRunLoopEv());
    for (const std::uint32_t sdkVersion : {0x03200001u, 0x09000000u, 0x06000000u}) {
        const ProgramOf program(sdkVersion);
        TestPageOfAnyProgram();
    }
    TestFirstPage();
    TestSeveralLoads();
    TestAlternatePages();
    TestBackForwardList();
    TestListOwners();
    TestDocumentsThatNeedNothing();
    TestPlainPages();
    TestCertificateInfo();
    TestTitles();
    TestDocumentsThatStop();
    TestNeedsThatDifferByVersion();
    TestFormControlsOutsideWebKit613();
    TestInsecureFormActions();
    TestPreferencesDecideWhatStops();
    TestData();
    TestDeclaredEncodings();
    TestDefaultEncoding();
    TestPlainAsciiInEveryEncoding();
    TestPolicy();
    TestPolicyClient();
    TestLoaderClient();
    TestClientVersions();
    TestNavigationClientBeforeAnUnreadablePage();
    TestTryClose();
    TestClose();
    TestStartOfAView();
    TestRelatedPages();
    TestContentQueries();
    TestReleaseWithOpenQuestions();
    TestDiagnosticLogging();
    TestPageEndedByItsLog();
    TestPresentation();
    TestPresentationInANestedLoop();
    TestFrameHandles();
    TestPageHeldInsideItsLastAnswer();
    TestSourceAndBytes();
    TestQuestionsBeforeTheCommit();
    TestSourceBeforeTheFirstCommit();
    TestDocumentOfAClosedPage();
    TestLoadsOfAClosedPage();
    TestDocumentsAProgramCanFind();
    TestInsecureContentOfAPage();
    TestFormAProgramCanRead();
    TestFormHeldAfterItsPage();
    TestOriginOfALocalPage();
    TestContentsOfPlainText();
    TestElementsThatExportsRead();
    TestTerminate();
    TestCallsWhileAPageWaitsForAProcess();
    TestListenerReplacedWhileItAnswers();
    TestStateCallbacks();
    TestProcesses();
    TestGoingToItems();
    TestLoopInsideAMoveInTheList();
    TestScales();
    TestProcessSwapPreference();
    TestProcessSwapSites();
    TestProcessSwapAfterTwoSites();
    TestDecodingByVersion();
    TestProcessSwapOfRelatedPages();
    TestProcessSwapInASingleProcess();
    TestRelatedPageOfAnotherContext();
    TestConfiguration();
    TestTypesThatAFrameCanShow();
    TestProgramOfWebKit616();
    TestProgramOfWebKit610();
    TestAnswersAtACommit();
    TestCallbacksThatThrow();
    TestLoadAfterAMoveThatThrew();
    TestPageControlsAfterACallbackThrew();
    TestAnswersAtAProcessStart();
    TestCallsThatStop();
    TestCallsFromAnotherThread();
    TestOrderOfMessagesFromAnotherThread();
    TestCallbackThatWaitsForTheMainRunLoop();
    TestAnswersAndLoadsOfAnotherThread();
    TestCallsInsideAnswers();
    TestPolicyAnswersOfAnotherThread();
    TestSourceOfAFrameWhosePageWaits();
    TestSourceOfAFrameDuringALoad();
    TestBlobsAllowedByAnotherThread();
    TestQuestionsBehindAMoveInTheList();
    TestQuestionsBehindAMoveOfAnotherPage();
    TestQuestionsBehindAMoveOfAnotherThread();
    TestHoldThatEndsBetweenTwoMoves();
    TestPageThatClosesDuringAMove();
    TestQuestionAfterACloseDuringAMove();
    TestQuestionAndCloseDuringACall();
    TestProcessThatEndsDuringAMove();
    TestLoadAfterTheEndOfAProcess();
    TestUnreachableAddressOfAnotherThread();
    TestPresentationOfAnotherThread();
    TestDuePresentationOfAHeldPage();
    TestListClearedByAnotherThread();
    TestStopsOfAnotherThread();
    TestContentsThatStopForAnotherThread();
    TestContentsDuringLoads();
    TestDocumentsLeftByAnotherThread();
    TestStateClientOfAnotherThread();
    TestProcessesEndedByAnotherThread();
    TestQuestionsWhileTheirPageEnds();
    TestPresentationOfAProcessThatIsGone();
    TestLoadsOfTwoThreads();
    TestManyLoadsOfAnotherThread();
    TestSchemesOfTheProcessThatALoadStarts();
}
