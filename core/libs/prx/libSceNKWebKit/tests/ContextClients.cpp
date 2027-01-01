#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/HeldCall.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit context client check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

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

std::string Utf8(const void* stringRef) {
    std::vector<char> buffer(WKStringGetMaximumUTF8CStringSize(stringRef));
    WKStringGetUTF8CString(stringRef, buffer.data(), buffer.size());
    return "'" + std::string(buffer.data()) + "'";
}

std::string Address(const void* urlRef) { return urlRef ? Utf8(Owned(WKURLCopyString(urlRef)).Get()) : "-"; }

void RunUntilIdle() {
    static int turns;
    turns = 100;
    struct Step {
        static void APS5_VABI Run(void* context) {
            if (--turns) WKRunLoopCallOnMainThread(&Run, context);
            else WKRunLoopStopMain();
        }
    };
    WKRunLoopCallOnMainThread(&Step::Run, nullptr);
    WKRunLoopRunMain();
}

class UserData final : public NKWebKit::ObjectOf<NKWebKit::ObjectType::Array> {
public:
    UserData() { ++alive; }
    ~UserData() override { --alive; }

    static inline int alive = 0;
};

struct Context {
    Context() : context(WKContextCreate()) {}

    void Add(const std::string& name) { events += name + "\n"; }

    void RequireEvents(std::string_view expected, int line) {
        const auto actual = std::exchange(events, {});
        if (actual == expected) return;
        std::fprintf(stderr, "libSceNKWebKit context client events differ at line %d\n--- expected\n%.*s\n--- actual\n%s\n", line,
            static_cast<int>(expected.size()), expected.data(), actual.c_str());
        std::abort();
    }

    std::string PageName(const void* page) const {
        for (std::size_t index = 0; index < pages.size(); ++index)
            if (pages[index] == page) return "p" + std::to_string(index);
        return "another page";
    }

    void ListenToConnections(int version = 0);
    void ListenToHistory(bool populates = true, int version = 0);
    void ListenToBundle(int version);

    Owned context;
    std::function<void()> launching;
    std::function<void()> closing;
    std::vector<const void*> pages;
    std::string events;
};

#define RequireEvents(target, expected) (target).RequireEvents(expected, __LINE__)

Context& ContextOf(const void* clientInfo) { return *const_cast<Context*>(static_cast<const Context*>(clientInfo)); }

void APS5_VABI Unused() { std::abort(); }

void APS5_VABI RedirectedByServer(const void*, const void*, const void*, const void*, const void*, const void*) { std::abort(); }

void APS5_VABI ConnectionClosed(const void* connection, const void* clientInfo) {
    auto& target = ContextOf(clientInfo);
    Require(WKGetTypeID(connection) == WKConnectionGetTypeID());
    std::string titles;
    for (const auto* page : target.pages) titles += " " + Utf8(Owned(WKPageCopyTitle(page)).Get());
    target.Add("closed" + titles);
    if (const auto closing = std::exchange(target.closing, nullptr)) closing();
}

void APS5_VABI ConnectionCreated(const void* context, const void* connection, const void* clientInfo) {
    auto& target = ContextOf(clientInfo);
    Require(context == target.context.Get() && WKGetTypeID(connection) == WKConnectionGetTypeID());
    std::string identifiers;
    for (const auto* page : target.pages) identifiers += WKPageGetProcessIdentifier(page) ? " 1" : " 0";
    target.Add("connection" + identifiers);
    const WKConnectionClientV0 client{{0, clientInfo}, &Unused, &ConnectionClosed};
    WKConnectionSetConnectionClient(connection, &client);
}

void APS5_VABI VisitedLinksWanted(const void* context, const void* clientInfo) {
    Require(context == ContextOf(clientInfo).context.Get());
    ContextOf(clientInfo).Add("populate");
}

void APS5_VABI NavigatedWithData(const void* context, const void* page, const void* data, const void* frame, const void* clientInfo) {
    auto& target = ContextOf(clientInfo);
    Require(context == target.context.Get() && frame && frame == WKPageGetMainFrame(page));
    const Owned request(WKNavigationDataCopyOriginalRequest(data));
    target.Add(target.PageName(page) + " data " + Utf8(Owned(WKNavigationDataCopyTitle(data)).Get()) + " " + Address(Owned(WKNavigationDataCopyURL(data)).Get()) + " "
        + Address(Owned(WKNavigationDataCopyNavigationDestinationURL(data)).Get()) + " " + Address(Owned(WKURLRequestCopyURL(request.Get())).Get()));
}

void APS5_VABI HistoryTitleChanged(const void* context, const void* page, const void* title, const void* url, const void* frame, const void* clientInfo) {
    auto& target = ContextOf(clientInfo);
    Require(context == target.context.Get() && frame && frame == WKPageGetMainFrame(page));
    const auto text = Utf8(title);
    target.Add(target.PageName(page) + " title " + (text.size() > 100 ? std::to_string(text.size() - 2) : text) + " " + Address(url));
}

const void* APS5_VABI UserDataWanted(const void* context, const void* clientInfo) {
    auto& target = ContextOf(clientInfo);
    Require(context == target.context.Get());
    target.Add("user data");
    if (const auto launching = std::exchange(target.launching, nullptr)) launching();
    return NKWebKit::ToRef(NKWebKit::Make<UserData>());
}

template <int TEvent>
void APS5_VABI StateChanged(const void* clientInfo) {
    constexpr const char* names[] = {"title", "url", "certificate", "swap"};
    ContextOf(clientInfo).Add(std::string(". ") + names[TEvent]);
}

template <int TEvent>
void APS5_VABI Navigated(const void* page, const void*, const void*, const void* clientInfo) {
    constexpr const char* names[] = {" start", " commit", " finish"};
    auto& target = ContextOf(clientInfo);
    target.Add(target.PageName(page) + names[TEvent]);
}

void Context::ListenToConnections(int version) {
    const WKContextConnectionClientV0 client{{version, this}, &ConnectionCreated};
    WKContextSetConnectionClient(context.Get(), &client.base);
}

void Context::ListenToHistory(bool populates, int version) {
    const WKContextHistoryClientV0 client{{version, this}, &NavigatedWithData, &Unused, &RedirectedByServer, &HistoryTitleChanged, populates ? &VisitedLinksWanted : nullptr};
    WKContextSetHistoryClient(context.Get(), &client.base);
}

void Context::ListenToBundle(int version) {
    WKContextInjectedBundleClientV2 client{};
    client.base = {version, this};
    client.didReceiveMessageFromInjectedBundle = &Unused;
    client.didReceiveSynchronousMessageFromInjectedBundle = &Unused;
    client.getInjectedBundleInitializationUserData = &UserDataWanted;
    client.didReceiveSynchronousMessageFromInjectedBundleWithListener = &Unused;
    WKContextSetInjectedBundleClient(context.Get(), &client.base);
}

struct Page {
    explicit Page(Context& context, const void* relatedPage = nullptr) {
        const Owned configuration(WKPageConfigurationCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.context.Get());
        WKPageConfigurationSetRelatedPage(configuration.Get(), relatedPage);
        view = Owned(WKViewCreate(configuration.Get()));
        page = WKViewGetPage(view.Get());
        context.pages.push_back(page);
    }

    void ListenToEvents(Context& context) const {
        WKPageStateClientV0 state{};
        state.base = {0, &context};
        state.willChangeTitle = &StateChanged<0>;
        state.willChangeActiveURL = &StateChanged<1>;
        state.willChangeCertificateInfo = &StateChanged<2>;
        state.didSwapWebProcesses = &StateChanged<3>;
        WKPageSetPageStateClient(page, &state.base);
        WKPageNavigationClientV3 navigation{};
        navigation.base = {3, &context};
        navigation.didStartProvisionalNavigation = &Navigated<0>;
        navigation.didCommitNavigation = &Navigated<1>;
        navigation.didFinishNavigation = &Navigated<2>;
        WKPageSetPageNavigationClient(page, &navigation.base);
    }

    void Load(const char* html, const char* address) const {
        const Owned url(address ? WKURLCreateWithUTF8CString(address) : nullptr);
        WKPageLoadHTMLString(page, Text(html).Get(), url.Get());
    }

    void LoadAlternate(const char* html, const char* address, const char* unreachable) const {
        const Owned url(address ? WKURLCreateWithUTF8CString(address) : nullptr);
        const Owned unreachableURL(WKURLCreateWithUTF8CString(unreachable));
        WKPageLoadAlternateHTMLString(page, Text(html).Get(), url.Get(), unreachableURL.Get());
    }

    Owned view{nullptr};
    const void* page = nullptr;
};

void TestLaunch() {
    Context context;
    context.ListenToConnections();
    context.ListenToHistory();
    context.ListenToBundle(1);
    const Page first(context);
    first.ListenToEvents(context);
    first.Load("<title>One</title>", "https://example.test/a");
    Require(!UserData::alive);
    RequireEvents(context, "user data\n. swap\n. url\n");
    RunUntilIdle();
    RequireEvents(context, "populate\nconnection 1\np0 start\n. certificate\np0 commit\n"
        "p0 finish\np0 title 'One' -\n. title\n");

    const Page second(context);
    second.Load("<p>two", "https://example.test/b");
    RequireEvents(context, "user data\n");
    RunUntilIdle();
    RequireEvents(context, "connection 1 1\n");

    const Page related(context, second.page);
    related.Load("<p>three", nullptr);
    RunUntilIdle();
    RequireEvents(context, "");

    WKPageTerminate(first.page);
    RequireEvents(context, "closed 'One' '' ''\n. title\n. url\n");
    WKPageTerminate(first.page);
    RequireEvents(context, "");
    first.Load("<p>again", "https://example.test/a");
    RequireEvents(context, "user data\n. swap\n. url\n");
    RunUntilIdle();
    RequireEvents(context, "connection 1 1 1\np0 start\n. certificate\np0 commit\np0 finish\n");

    WKContextSetConnectionClient(context.context.Get(), nullptr);
    WKPageTerminate(first.page);
    RequireEvents(context, "closed '' '' ''\n. url\n");
    context.ListenToBundle(0);
    first.Load("<p>again", "https://example.test/a");
    RequireEvents(context, ". swap\n. url\n");
    RunUntilIdle();
    RequireEvents(context, "p0 start\n. certificate\np0 commit\np0 finish\n");
    WKPageTerminate(first.page);
    RequireEvents(context, ". url\n");
}

void TestClosedPages() {
    Context context;
    context.ListenToConnections();
    {
        const Page page(context);
        page.Load("<p>one", nullptr);
        RunUntilIdle();
        RequireEvents(context, "connection 1\n");
        WKPageClose(page.page);
        RunUntilIdle();
        RequireEvents(context, "");
    }
    context.pages.clear();

    {
        const Page page(context);
        page.Load("<p>one", nullptr);
    }
    context.pages.clear();
    RunUntilIdle();
    RequireEvents(context, "connection\n");

    const Page page(context);
    page.Load("<p>one", nullptr);
    WKPageTerminate(page.page);
    RunUntilIdle();
    RequireEvents(context, "");
}

void TestConnectionThatThrowsWhenItCloses() {
    Context context;
    context.ListenToConnections();
    const Page page(context);
    page.Load("<title>One</title>", "https://example.test/a");
    RunUntilIdle();
    context.closing = [] { throw std::runtime_error("closing"); };
    page.ListenToEvents(context);
    std::string error;
    try {
        WKPageTerminate(page.page);
    } catch (const std::runtime_error& thrown) {
        error = thrown.what();
    }
    Require(error == "closing" && !WKPageGetMainFrame(page.page));
    RequireEvents(context, "connection 1\nclosed 'One'\n. title\n. url\n");
    page.Load("<title>Two</title>", "https://example.test/b");
    RunUntilIdle();
    RequireEvents(context, ". swap\n. url\nconnection 1\np0 start\n. certificate\np0 commit\np0 finish\n. title\n");
}

void TestLaunchOfAnotherThread() {
    Context context;
    context.ListenToConnections();
    context.ListenToHistory();
    context.ListenToBundle(1);
    const Page page(context);
    HeldCall held;
    context.launching = [&held] { held.Hold(); };
    Require(held.Run([&page] { page.Load("<p>one", "https://example.test/a"); }, [&context] {
        RunUntilIdle();
        RequireEvents(context, "user data\n");
    }));
    RunUntilIdle();
    RequireEvents(context, "populate\nconnection 1\n");
}

void TestLaunchOutlivesTheContext() {
    static int created;
    created = 0;
    const Owned configuration(WKPageConfigurationCreate());
    const auto* context = WKContextCreate();
    WKContextConnectionClientV0 client{};
    client.base = {0, context};
    client.didCreateConnection = [](const void* contextRef, const void*, const void* clientInfo) APS5_VABI {
        Require(contextRef == clientInfo && WKGetTypeID(contextRef) == WKContextGetTypeID());
        ++created;
    };
    WKContextSetConnectionClient(context, &client.base);
    WKPageConfigurationSetContext(configuration.Get(), context);
    WKRelease(context);
    const auto* view = WKViewCreate(configuration.Get());
    WKPageConfigurationSetContext(configuration.Get(), nullptr);
    WKPageLoadHTMLString(WKViewGetPage(view), Text("<p>one").Get(), nullptr);
    WKRelease(view);
    RunUntilIdle();
    Require(created == 1);
}

void TestPageClosedWhileTheUserDataIsAsked() {
    Context context;
    context.ListenToBundle(1);
    const Page page(context);
    page.ListenToEvents(context);
    context.launching = [&] { WKPageClose(page.page); };
    page.Load("<p>one", nullptr);
    RequireEvents(context, "user data\n. url\n");
    RunUntilIdle();
    RequireEvents(context, "");
    Require(!WKPageGetProcessIdentifier(page.page));
}

void TestHistory() {
    Context context;
    context.ListenToHistory();
    const Page page(context);
    page.LoadAlternate("<title>a</title>", "https://example.test/a", "https://gone.test/x");
    RunUntilIdle();
    RequireEvents(context, "populate\np0 data '' 'https://example.test/a' 'https://example.test/a' 'https://example.test/a'\np0 title 'a' 'https://gone.test/x'\n");
    page.LoadAlternate("<title>c</title>", "https://example.test/b", "https://gone.test/y");
    RunUntilIdle();
    RequireEvents(context, "p0 data '' 'https://example.test/b' 'https://example.test/b' 'https://example.test/b'\np0 title 'c' 'https://gone.test/y'\n");
    page.Load("<title>c</title>", "https://example.test/b");
    RunUntilIdle();
    RequireEvents(context, "p0 title 'c' -\n");
    page.LoadAlternate("<title>c</title>", "https://gone.test/y", "https://gone.test/z");
    RunUntilIdle();
    RequireEvents(context, "p0 title 'c' 'https://gone.test/z'\n");
    page.LoadAlternate("<p>no title", nullptr, "https://gone.test/w");
    RunUntilIdle();
    RequireEvents(context, "p0 data '' 'about:blank' 'about:blank' 'about:blank'\n");
    page.Load(("<title>" + std::string(1200, 'x') + "</title>").c_str(), nullptr);
    RunUntilIdle();
    RequireEvents(context, "p0 title 1200 -\n");
    Require(WKStringGetLength(Owned(WKPageCopyTitle(page.page)).Get()) == 1000);

    WKContextSetHistoryClient(context.context.Get(), nullptr);
    page.Load("<title>c</title>", "https://example.test/new");
    RunUntilIdle();
    RequireEvents(context, "");

    Context late;
    const Page before(late);
    before.Load("<title>c</title>", "https://example.test/b");
    RunUntilIdle();
    late.ListenToHistory();
    const Page after(late);
    after.Load("<title>c</title>", "https://example.test/b");
    RunUntilIdle();
    RequireEvents(late, "p1 title 'c' -\n");
}

void TestHistoryOfARelatedPage() {
    Context first;
    Context second;
    first.ListenToHistory();
    second.ListenToHistory();
    const Page page(first);
    const Page related(second, page.page);
    related.Load("<title>c</title>", "https://example.test/b");
    RunUntilIdle();
    RequireEvents(first, "populate\nanother page title 'c' -\n");
    RequireEvents(second, "");
}

void TestVisitedLinks() {
    Context context;
    const Page waiting(context);
    const Page loaded(context);
    loaded.Load("<p>one", nullptr);
    RunUntilIdle();
    const auto addsVisitedLinks = [&] {
        std::string flags;
        for (const auto* page : context.pages) flags += WKPageGetAddsVisitedLinks(page) ? '1' : '0';
        return flags;
    };
    Require(addsVisitedLinks() == "11");
    context.ListenToHistory(false);
    Require(addsVisitedLinks() == "00");
    const Page added(context);
    Require(addsVisitedLinks() == "001");
    context.ListenToHistory();
    Require(addsVisitedLinks() == "111");
    context.ListenToHistory(true, 1);
    Require(addsVisitedLinks() == "000");
    WKPageSetAddsVisitedLinks(waiting.page, true);
    WKPageTerminate(loaded.page);
    WKContextSetHistoryClient(context.context.Get(), nullptr);
    Require(addsVisitedLinks() == "000");
    context.ListenToHistory();
    Require(addsVisitedLinks() == "101");
    RequireEvents(context, "");
}

void TestVersions() {
    Context context;
    context.ListenToConnections(1);
    context.ListenToHistory(true, 1);
    context.ListenToBundle(3);
    const Page page(context);
    page.Load("<title>a</title>", nullptr);
    RunUntilIdle();
    RequireEvents(context, "");
    context.ListenToBundle(2);
    WKPageTerminate(page.page);
    page.Load("<title>a</title>", nullptr);
    RequireEvents(context, "user data\n");
    RunUntilIdle();

    const auto faults = [](auto&& call) {
        try {
            call();
        } catch (const GuestFaultError&) {
            return true;
        }
        return false;
    };
    const auto* contextRef = context.context.Get();
    const WKContextClientBase negative{-1, nullptr};
    const auto* unreadable = reinterpret_cast<const WKContextClientBase*>(0x10);
    Require(faults([&] { WKContextSetConnectionClient(contextRef, &negative); }) && faults([&] { WKContextSetConnectionClient(contextRef, unreadable); }));
    Require(faults([&] { WKContextSetHistoryClient(contextRef, &negative); }) && faults([&] { WKContextSetHistoryClient(contextRef, unreadable); }));
    Require(faults([&] { WKContextSetInjectedBundleClient(contextRef, &negative); }) && faults([&] { WKContextSetInjectedBundleClient(contextRef, unreadable); }));
}

}  // namespace

int main() {
    WKRunLoopInitializeMain();
    TestLaunch();
    TestClosedPages();
    TestConnectionThatThrowsWhenItCloses();
    TestLaunchOfAnotherThread();
    TestLaunchOutlivesTheContext();
    TestPageClosedWhileTheUserDataIsAsked();
    TestHistory();
    TestHistoryOfARelatedPage();
    TestVisitedLinks();
    TestVersions();
    return 0;
}
