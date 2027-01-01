#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <semaphore>
#include <set>
#include <source_location>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using NKWebKit::SessionHistory;
using NKWebKit::SessionText;
using NKWebKit::WebKitVersion;

struct Program {
    std::uint32_t sdkVersion;
    WebKitVersion webKitVersion;
};

constexpr Program kPrograms[] = {{0x05000000, WebKitVersion::V610}, {0x08000000, WebKitVersion::V613}, {0x09000000, WebKitVersion::V616}};
Program program;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Page session state check failed at line %u for SDK %08x\n", static_cast<unsigned>(location.line()), program.sdkVersion);
    std::abort();
}

void RequireText(const std::string& actual, const std::string& expected, std::source_location location = std::source_location::current()) {
    if (actual != expected) std::fprintf(stderr, "--- expected\n%s\n--- actual\n%s\n", expected.c_str(), actual.c_str());
    Require(actual == expected, location);
}

template<typename Call>
bool Faults(Call&& call) {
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
    ~Owned() {
        if (object) WKRelease(object);
    }
    const void* Get() const { return object; }

private:
    const void* object;
};

Owned Text(const char* text) {
    return Owned(WKStringCreateWithUTF8CString(text));
}

Owned Address(const char* address) {
    return Owned(WKURLCreateWithUTF8CString(address));
}

std::string Utf8(const Owned& string) {
    if (!string.Get()) return "null";
    std::vector<char> buffer(WKStringGetMaximumUTF8CStringSize(string.Get()));
    WKStringGetUTF8CString(string.Get(), buffer.data(), buffer.size());
    return buffer.data();
}

std::string AddressText(const Owned& url) {
    return url.Get() ? Utf8(Owned(WKURLCopyString(url.Get()))) : "null";
}

std::string ItemText(const void* item) {
    if (!item) return "none";
    return "'" + Utf8(Owned(WKBackForwardListItemCopyTitle(item))) + "' " + AddressText(Owned(WKBackForwardListItemCopyURL(item))) + " "
        + AddressText(Owned(WKBackForwardListItemCopyOriginalURL(item)));
}

std::string DescribeText(const SessionText& text) {
    if (const auto* const latin1 = std::get_if<std::string>(&text)) return "'" + *latin1 + "'";
    const auto* const utf16 = std::get_if<std::u16string>(&text);
    return utf16 ? "wide " + std::to_string(utf16->size()) : "null";
}

std::string Describe(const SessionHistory& history) {
    std::string text;
    for (const auto& item : history.items) {
        const auto& frame = item.mainFrame;
        text += DescribeText(item.title) + " " + DescribeText(frame.url) + " " + DescribeText(frame.originalURL) + " scale " + std::to_string(static_cast<int>(frame.pageScaleFactor * 10)) + "\n";
    }
    return text + "index " + (history.currentIndex ? std::to_string(*history.currentIndex) : "none") + " provisional " + DescribeText(history.provisionalURL);
}

void RunUntilIdle() {
    static int turns;
    turns = 100;
    struct Step {
        static void APS5_VABI Run(void*) {
            if (--turns) WKRunLoopCallOnMainThread(&Run, nullptr);
            else WKRunLoopStopMain();
        }
    };
    WKRunLoopCallOnMainThread(&Step::Run, nullptr);
    WKRunLoopRunMain();
}

std::vector<std::uint8_t> BytesOf(const void* data) {
    Require(WKGetTypeID(data) == WKDataGetTypeID());
    const auto* const bytes = WKDataGetBytes(data);
    return {bytes, bytes + WKDataGetSize(data)};
}

Owned DataOf(const std::vector<std::uint8_t>& bytes) {
    return Owned(WKDataCreate(bytes.data(), bytes.size()));
}

Owned DataOf(const SessionHistory& history) {
    return DataOf(NKWebKit::EncodeSessionHistory(history, program.webKitVersion));
}

struct Scene {
    Scene() {
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        view = WKViewCreate(configuration.Get());
        page = WKViewGetPage(view);
        WKPageStateClientV0 client{};
        client.base = {0, this};
        client.willChangeActiveURL = &Changed<0>;
        client.willChangeCanGoBack = &Changed<1>;
        client.didChangeCanGoBack = &Changed<2>;
        client.willChangeCanGoForward = &Changed<3>;
        client.didChangeCanGoForward = &Changed<4>;
        WKPageSetPageStateClient(page, &client.base);
    }

    ~Scene() {
        if (view) WKRelease(view);
    }

    template<int name>
    static void APS5_VABI Changed(const void* clientInfo) {
        constexpr const char* kNames[] = {"address ", "wBack ", "dBack ", "wForward ", "dForward "};
        const_cast<Scene*>(static_cast<const Scene*>(clientInfo))->events += kNames[name];
    }

    std::string TakeEvents() { return std::exchange(events, {}); }

    void Show(const char* html, const char* address) const {
        WKPageLoadAlternateHTMLString(page, Text(html).Get(), Address("https://example.test/base").Get(), Address(address).Get());
        RunUntilIdle();
    }

    void ShowThree() const {
        Show("<title>One</title>", "https://example.test/1");
        Show("<title>&#26085;&#26412;</title>", "https://example.test/2");
        Show("<title>Caf&eacute;</title>", "https://example.test/3");
    }

    SessionHistory Copy(void* context = nullptr, WKPageSessionStateFilterCallback filter = nullptr) const {
        return NKWebKit::DecodeSessionHistory(BytesOf(Owned(WKPageCopySessionState(page, context, filter)).Get()), program.webKitVersion).value();
    }

    void Restore(const SessionHistory& history) const { WKPageRestoreFromSessionStateWithoutNavigation(page, DataOf(history).Get()); }

    std::string ListText() const {
        const auto* const list = WKPageGetBackForwardList(page);
        return std::to_string(WKBackForwardListGetBackListCount(list)) + " " + std::to_string(WKBackForwardListGetForwardListCount(list)) + " can "
            + std::to_string(WKPageCanGoBack(page)) + " " + std::to_string(WKPageCanGoForward(page)) + "\nback " + ItemText(WKBackForwardListGetBackItem(list)) + "\ncurrent "
            + ItemText(WKBackForwardListGetCurrentItem(list)) + "\nforward " + ItemText(WKBackForwardListGetForwardItem(list));
    }

    const void* view;
    const void* page;
    std::string events;
};

constexpr const char* kEmptyList = "0 0 can 0 0\nback none\ncurrent none\nforward none";

SessionHistory SavedThree() {
    SessionHistory history;
    history.items.resize(3);
    const std::string addresses[] = {"https://example.test/a", "https://example.test/b", "https://example.test/c"};
    for (std::size_t i = 0; i < history.items.size(); ++i) {
        auto& item = history.items[i];
        item.processIdentifier = 7;
        item.itemIdentifier = i + 1;
        item.mainFrame.url = item.mainFrame.originalURL = addresses[i];
        item.mainFrame.itemSequenceNumber = static_cast<std::int64_t>(20 + i);
        item.mainFrame.documentSequenceNumber = static_cast<std::int64_t>(30 + i);
    }
    history.items[0].title = std::string("A");
    history.items[1].title = std::u16string(u"\u3042");
    history.items[2].mainFrame.originalURL = {};
    history.items[1].mainFrame.stateObject = NKWebKit::SessionBytes{1, 2, 3};
    history.items[1].mainFrame.scrollY = 40;
    history.items[1].mainFrame.children.resize(1);
    history.items[1].hasCachedPage = 1;
    history.currentIndex = 1;
    return history;
}

constexpr const char* kRestoredList = "1 1 can 1 1\nback 'A' https://example.test/a https://example.test/a\n"
                                      "current '\xe3\x81\x82' https://example.test/b https://example.test/b\nforward '' https://example.test/c null";

void TestCopyOfANewPage() {
    const Scene scene;
    RequireText(Describe(scene.Copy()), "index none provisional null");

    WKPageLoadAlternateHTMLString(scene.page, Text("x").Get(), Address("https://example.test/base").Get(), Address("https://example.test/1").Get());
    RequireText(Describe(scene.Copy()), "index none provisional 'https://example.test/1'");

    const Owned state(WKPageCopySessionState(scene.page, reinterpret_cast<void*>(1), nullptr));
    Require(WKGetTypeID(state.Get()) == WKSessionStateGetTypeID());
    Require(BytesOf(Owned(WKSessionStateCopyData(state.Get())).Get()) == BytesOf(Owned(WKPageCopySessionState(scene.page, nullptr, nullptr)).Get()));
    RunUntilIdle();
}

void TestProvisionalAddresses() {
    const std::pair<const char*, const char*> addresses[] = {
        {"HTTPS://Example.test/a b", "'https://example.test/a%20b'"},
        {"no address", "'no address'"},
        {"\xe3\x81\x82", "wide 1"},
    };
    for (const auto& [address, saved] : addresses) {
        const Scene scene;
        WKPageLoadAlternateHTMLString(scene.page, Text("x").Get(), Address("https://example.test/base").Get(), Address(address).Get());
        RequireText(Describe(scene.Copy()), std::string("index none provisional ") + saved);
        WKPageClose(scene.page);
        RunUntilIdle();
    }

    const Scene scene;
    auto history = SavedThree();
    history.items[0].mainFrame.url = std::string("HTTPS://Example.test/a b");
    scene.Restore(history);
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetBackItem(WKPageGetBackForwardList(scene.page)));
    Require(DescribeText(scene.Copy().items[0].mainFrame.url) == "'HTTPS://Example.test/a b'");
    Require(DescribeText(scene.Copy().provisionalURL) == "'https://example.test/a%20b'");
    WKPageClose(scene.page);
    RunUntilIdle();
}

void TestCopyOfShownPages() {
    const Scene scene;
    scene.ShowThree();
    const auto history = scene.Copy();
    RequireText(Describe(history), "'One' 'https://example.test/1' 'https://example.test/1' scale 10\nwide 2 'https://example.test/2' 'https://example.test/2' scale 10\n"
                                   "'Caf\xe9' 'https://example.test/3' 'https://example.test/3' scale 0\nindex 2 provisional null");

    std::set<std::uint64_t> itemIdentifiers;
    std::int64_t lastSequenceNumber = 0;
    for (const auto& item : history.items) {
        const auto& frame = item.mainFrame;
        Require(item.processIdentifier != 0 && item.processIdentifier == history.items[0].processIdentifier);
        Require(item.itemIdentifier != 0 && itemIdentifiers.insert(item.itemIdentifier).second);
        Require(frame.itemSequenceNumber > lastSequenceNumber && frame.documentSequenceNumber > frame.itemSequenceNumber);
        lastSequenceNumber = frame.documentSequenceNumber;
        Require(frame.shouldRestoreScrollPosition == 1 && !item.hasCachedPage && !item.stateObject && !frame.form);
    }

    WKViewSetPageScaleFactor(scene.view, 1.5);
    RunUntilIdle();
    scene.Show("<title>Four</title>", "https://example.test/4");
    const auto scaled = scene.Copy();
    Require(scaled.items[1].mainFrame.pageScaleFactor == 1.0f && scaled.items[2].mainFrame.pageScaleFactor == 1.5f && scaled.items[3].mainFrame.pageScaleFactor == 0.0f);
}

struct Filter {
    static bool APS5_VABI Ask(const void* page, const void* type, const void* value, void* context) {
        auto& filter = *static_cast<Filter*>(context);
        Require(page == filter.page);
        const bool isItem = WKStringIsEqualToUTF8CString(type, "SessionBackForwardListItem");
        Require(isItem || WKStringIsEqualToUTF8CString(type, "SessionHistoryURL"));
        filter.questions += isItem ? "item " + ItemText(value) + "\n" : "url " + (value ? Utf8(Owned(WKURLCopyString(value))) : "null") + "\n";
        if (filter.duringNextQuestion) std::exchange(filter.duringNextQuestion, nullptr)();
        const bool isKept = !filter.answers.empty() && filter.answers.front() == '1';
        filter.answers.erase(0, 1);
        return isKept;
    }

    std::string Copy(const Scene& scene, const char* newAnswers) {
        page = scene.page;
        answers = newAnswers;
        questions.clear();
        return Describe(scene.Copy(this, &Ask));
    }

    const void* page = nullptr;
    std::string answers;
    std::string questions;
    std::function<void()> duringNextQuestion;
};

void TestFilter() {
    const Scene scene;
    scene.Restore(SavedThree());
    const std::string a = "'A' 'https://example.test/a' 'https://example.test/a' scale 0\n";
    const std::string b = "wide 1 'https://example.test/b' 'https://example.test/b' scale 0\n";
    const std::string c = "null 'https://example.test/c' null scale 0\n";
    const std::string end = " provisional null";
    Filter filter;
    RequireText(filter.Copy(scene, "111111"), a + b + c + "index 1" + end);
    RequireText(filter.questions, "item 'A' https://example.test/a https://example.test/a\nurl https://example.test/a\n"
                                  "item '\xe3\x81\x82' https://example.test/b https://example.test/b\nurl https://example.test/b\nitem '' https://example.test/c null\nurl null\n");
    RequireText(filter.Copy(scene, "01111"), b + c + "index 0" + end);
    RequireText(filter.Copy(scene, "101111"), b + c + "index 0" + end);
    RequireText(filter.Copy(scene, "111110"), a + b + "index 1" + end);
    RequireText(filter.Copy(scene, "11011"), a + c + "index 0" + end);
    RequireText(filter.Copy(scene, "0011"), c + "index 0" + end);
    RequireText(filter.Copy(scene, "000"), "index none" + end);
    RequireText(filter.questions, "item 'A' https://example.test/a https://example.test/a\nitem '\xe3\x81\x82' https://example.test/b https://example.test/b\nitem '' https://example.test/c null\n");

    const auto context = reinterpret_cast<std::uintptr_t>(&filter) | 1;
    filter.answers = "000";
    const Owned state(WKPageCopySessionState(scene.page, reinterpret_cast<void*>(context), &Filter::Ask));
    Require(WKGetTypeID(state.Get()) == WKSessionStateGetTypeID());
}

void TestRestore() {
    Scene scene;
    const auto saved = SavedThree();
    scene.Restore(saved);
    RequireText(scene.TakeEvents(), "wBack wForward dForward dBack ");
    RequireText(scene.ListText(), kRestoredList);

    auto copied = scene.Copy();
    auto expected = saved;
    for (std::size_t i = 0; i < copied.items.size(); ++i) {
        Require(copied.items[i].itemIdentifier != 0 && copied.items[i].itemIdentifier != saved.items[i].itemIdentifier);
        expected.items[i].processIdentifier = copied.items[i].processIdentifier;
        expected.items[i].itemIdentifier = copied.items[i].itemIdentifier;
    }
    Require(copied.items[0].itemIdentifier != copied.items[1].itemIdentifier && copied.items[1].itemIdentifier != copied.items[2].itemIdentifier);
    Require(BytesOf(DataOf(copied).Get()) == BytesOf(DataOf(expected).Get()));

    RunUntilIdle();
    RequireText(scene.TakeEvents(), "");
    Require(!Owned(WKPageCopyActiveURL(scene.page)).Get());

    const Scene other;
    const Owned state(WKPageCopySessionState(scene.page, reinterpret_cast<void*>(1), nullptr));
    WKPageRestoreFromSessionStateWithoutNavigation(other.page, state.Get());
    RequireText(other.ListText(), kRestoredList);
}

void TestStatesThatChangeNothing() {
    Scene scene;
    scene.Restore(SavedThree());
    scene.TakeEvents();
    auto withoutIndex = SavedThree();
    withoutIndex.items.pop_back();
    withoutIndex.currentIndex.reset();
    scene.Restore(withoutIndex);
    auto cut = BytesOf(DataOf(SavedThree()).Get());
    cut.pop_back();
    WKPageRestoreFromSessionStateWithoutNavigation(scene.page, DataOf(cut).Get());
    RequireText(scene.TakeEvents(), "");
    RequireText(scene.ListText(), kRestoredList);

    WKPageClose(scene.page);
    scene.TakeEvents();
    scene.Restore(SavedThree());
    RequireText(scene.TakeEvents(), "wBack wForward dForward dBack ");
    RequireText(scene.ListText(), kEmptyList);
    RequireText(Describe(scene.Copy()), "index none provisional null");
    auto pastTheEnd = SavedThree();
    pastTheEnd.currentIndex = 9;
    scene.Restore(pastTheEnd);
    RequireText(scene.ListText(), kEmptyList);
}

void TestFilterThatChangesThePage() {
    const std::string a = "'A' 'https://example.test/a' 'https://example.test/a' scale 0\n";
    const std::string b = "wide 1 'https://example.test/b' 'https://example.test/b' scale 0\n";
    const std::string end = " provisional null";
    Filter filter;
    {
        const Scene scene;
        scene.Restore(SavedThree());
        filter.duringNextQuestion = [&] { WKPageClose(scene.page); };
        RequireText(filter.Copy(scene, "111111"), a + "index 0" + end);
        RequireText(scene.ListText(), kEmptyList);
    }
    {
        const Scene scene;
        scene.Restore(SavedThree());
        auto shorter = SavedThree();
        shorter.items.erase(shorter.items.begin());
        shorter.items.pop_back();
        shorter.currentIndex = 0;
        filter.duringNextQuestion = [&] { scene.Restore(shorter); };
        RequireText(filter.Copy(scene, "111111"), a + "index 0" + end);
        RequireText(Describe(scene.Copy()), b + "index 0" + end);
        filter.duringNextQuestion = [&] { scene.Restore(SavedThree()); };
        RequireText(filter.Copy(scene, "011111"), b + "null 'https://example.test/c' null scale 0\nindex 0" + end);
    }
    Scene scene;
    scene.Restore(SavedThree());
    filter.duringNextQuestion = [&] { WKRelease(std::exchange(scene.view, nullptr)); };
    RequireText(filter.Copy(scene, "111111"), a + b + "null 'https://example.test/c' null scale 0\nindex 1" + end);
    RunUntilIdle();
}

struct RestoringClient {
    template<bool isKept>
    static bool APS5_VABI Ask(const void* page, const void*, const void* clientInfo) {
        auto& client = *const_cast<RestoringClient*>(static_cast<const RestoringClient*>(clientInfo));
        ++client.questions;
        WKPageRestoreFromSessionStateWithoutNavigation(page, DataOf(client.restored).Get());
        return isKept;
    }

    RestoringClient(const Scene& scene, SessionHistory history, bool keeps) : restored(std::move(history)) {
        WKPageLoaderClientV6 client{};
        client.base = {6, this};
        client.shouldKeepCurrentBackForwardListItemInList = keeps ? &Ask<true> : &Ask<false>;
        WKPageSetPageLoaderClient(scene.page, &client.base);
    }

    SessionHistory restored;
    int questions = 0;
};

void TestRestoreInsideTheQuestionAboutAnItem() {
    SessionHistory nothing;
    nothing.currentIndex = 0;
    auto pastTheEnd = SavedThree();
    pastTheEnd.currentIndex = 3;
    for (const auto& restored : {nothing, pastTheEnd}) {
        for (const bool keeps : {true, false}) {
            const Scene loading;
            loading.Restore(SavedThree());
            const RestoringClient loadingClient(loading, restored, keeps);
            Require(Faults([&] { loading.Show("<title>One</title>", "https://example.test/1"); }));
            Require(loadingClient.questions == 1);
            WKPageSetPageLoaderClient(loading.page, nullptr);
            RunUntilIdle();
        }
        const Scene going;
        going.Restore(SavedThree());
        const RestoringClient goingClient(going, restored, false);
        Require(Faults([&] { WKPageGoToBackForwardListItem(going.page, WKBackForwardListGetForwardItem(WKPageGetBackForwardList(going.page))); }));
        Require(goingClient.questions == 1);
        WKPageSetPageLoaderClient(going.page, nullptr);
        RunUntilIdle();
    }

    for (const bool keeps : {true, false}) {
        const Scene going;
        going.Restore(SavedThree());
        const RestoringClient goingClient(going, SavedThree(), keeps);
        Require(Faults([&] { WKPageGoBack(going.page); }) == !keeps);
        Require(goingClient.questions == 1);
        if (keeps) RequireText(going.ListText(), "0 2 can 0 1\nback none\ncurrent 'A' https://example.test/a https://example.test/a\n"
                                                 "forward '\xe3\x81\x82' https://example.test/b https://example.test/b");
        WKPageSetPageLoaderClient(going.page, nullptr);
        RunUntilIdle();
    }

    const Scene scene;
    scene.Restore(SavedThree());
    const RestoringClient client(scene, SavedThree(), true);
    scene.Show("<title>One</title>", "https://example.test/1");
    RequireText(scene.ListText(), "2 1 can 1 1\nback '\xe3\x81\x82' https://example.test/b https://example.test/b\n"
                                  "current 'One' https://example.test/1 https://example.test/1\nforward '' https://example.test/c null");
    WKPageSetPageLoaderClient(scene.page, nullptr);
}

void RequireListThatEndsBeforeItsIndex(const Scene& scene, const char* expected, std::source_location location = std::source_location::current()) {
    const auto* const list = WKPageGetBackForwardList(scene.page);
    const auto text = std::to_string(WKBackForwardListGetBackListCount(list)) + " " + std::to_string(WKBackForwardListGetForwardListCount(list)) + " can "
        + std::to_string(WKPageCanGoBack(scene.page)) + " " + std::to_string(WKPageCanGoForward(scene.page)) + "\nback " + ItemText(WKBackForwardListGetBackItem(list))
        + "\nforward " + ItemText(WKBackForwardListGetForwardItem(list)) + "\nbefore " + ItemText(WKBackForwardListGetItemAtIndex(list, -1));
    RequireText(text, expected, location);
    Require(!WKBackForwardListGetItemAtIndex(list, -4), location);
    Require(WKArrayGetSize(Owned(WKBackForwardListCopyForwardListWithLimit(list, 0)).Get()) == 0, location);
    Require(Faults([&] { WKBackForwardListGetCurrentItem(list); }), location);
    for (const int index : {0, 1}) Require(Faults([&] { WKBackForwardListGetItemAtIndex(list, index); }), location);
    for (const std::uint32_t limit : {1u, 4294967295u}) Require(Faults([&] { WKRelease(WKBackForwardListCopyForwardListWithLimit(list, limit)); }), location);
}

void TestIndexOfARestoredList() {
    Scene scene;
    SessionHistory empty;
    empty.currentIndex = 0;
    scene.Restore(empty);
    RequireListThatEndsBeforeItsIndex(scene, "0 4294967295 can 0 0\nback none\nforward none\nbefore none");
    WKBackForwardListClear(WKPageGetBackForwardList(scene.page));
    Require(WKBackForwardListGetForwardListCount(WKPageGetBackForwardList(scene.page)) == 4294967295u);
    RequireText(Describe(scene.Copy()), "index none provisional null");

    auto history = SavedThree();
    history.currentIndex = 3;
    scene.Restore(history);
    RequireText(scene.TakeEvents(), "wBack dBack ");
    constexpr const char* kThreeBeforeTheIndex = "3 4294967295 can 1 0\nback '' https://example.test/c null\nforward none\nbefore '' https://example.test/c null";
    RequireListThatEndsBeforeItsIndex(scene, kThreeBeforeTheIndex);
    Require(Faults([&] { WKBackForwardListClear(WKPageGetBackForwardList(scene.page)); }));
    Require(scene.Copy().currentIndex == 2);

    history.currentIndex = 4;
    Require(Faults([&] { scene.Restore(history); }));
    RequireListThatEndsBeforeItsIndex(scene, kThreeBeforeTheIndex);
}

void TestPageAfterARestoredItem() {
    const Scene scene;
    scene.Restore(SavedThree());
    scene.Show("<title>New</title>", "https://example.test/new");
    RequireText(scene.ListText(), "2 0 can 1 0\nback '\xe3\x81\x82' https://example.test/b https://example.test/b\ncurrent 'New' https://example.test/new https://example.test/new\nforward none");
    const auto history = scene.Copy();
    Require(history.items.size() == 3 && history.items[1].mainFrame.scrollY == 40 && history.items[1].mainFrame.stateObject);
}

std::binary_semaphore threadIsDone(0);
bool threadCameBack;

void HoldThread(int) {
    threadIsDone.release();
    while (true) std::this_thread::sleep_for(std::chrono::hours(1));
}

template<typename Call>
bool EndsOnAnotherThread(Call call) {
    threadCameBack = false;
    const auto previous = std::signal(SIGABRT, &HoldThread);
    std::thread thread([call] {
        call();
        threadCameBack = true;
        threadIsDone.release();
    });
    threadIsDone.acquire();
    std::signal(SIGABRT, previous);
    if (threadCameBack) thread.join();
    else thread.detach();
    return !threadCameBack;
}

void TestAnotherThread() {
    const Scene empty;
    const auto* const emptyPage = empty.page;
    SessionHistory nothing;
    const Owned withoutIndex = DataOf(nothing);
    nothing.currentIndex = 0;
    const Owned withoutItems = DataOf(nothing);
    const Owned three = DataOf(SavedThree());
    Require(EndsOnAnotherThread([&] { WKPageRestoreFromSessionStateWithoutNavigation(emptyPage, three.Get()); }));
    RequireText(empty.ListText(), kEmptyList);
    Require(!EndsOnAnotherThread([&] { WKPageRestoreFromSessionStateWithoutNavigation(emptyPage, withoutItems.Get()); }));
    Require(WKBackForwardListGetForwardListCount(WKPageGetBackForwardList(emptyPage)) == 4294967295u);

    const Scene scene;
    const auto* const page = scene.page;
    scene.Restore(SavedThree());
    Require(EndsOnAnotherThread([&] { WKPageRestoreFromSessionStateWithoutNavigation(page, withoutItems.Get()); }));
    Require(!EndsOnAnotherThread([&] { WKPageRestoreFromSessionStateWithoutNavigation(page, withoutIndex.Get()); }));
    RequireText(scene.ListText(), kRestoredList);

    const void* copy = nullptr;
    const bool ends = EndsOnAnotherThread([&] { copy = WKPageCopySessionState(page, nullptr, nullptr); });
    Require(ends == (program.webKitVersion != WebKitVersion::V610));
    if (!ends) Require(BytesOf(Owned(copy).Get()) == BytesOf(Owned(WKPageCopySessionState(page, nullptr, nullptr)).Get()));
}

void TestStateOfData() {
    Require(!WKSessionStateCreateFromData(nullptr) && !WKSessionStateCopyData(nullptr));
    const auto bytes = BytesOf(DataOf(SavedThree()).Get());
    const Owned state(WKSessionStateCreateFromData(DataOf(bytes).Get()));
    Require(WKGetTypeID(state.Get()) == WKSessionStateGetTypeID());
    Require(BytesOf(Owned(WKSessionStateCopyData(state.Get())).Get()) == bytes);
    for (std::size_t size = 0; size < bytes.size(); ++size) Require(!WKSessionStateCreateFromData(DataOf(std::vector(bytes.begin(), bytes.begin() + size)).Get()));

    const std::pair<SessionText, SessionText> addresses[] = {
        {std::string("HTTPS://Example.test"), std::string("https://example.test/")},
        {std::u16string(u"https://example.test/a b"), std::string("https://example.test/a%20b")},
        {std::string("no address"), std::string("no address")},
        {std::u16string(u"\u3042"), std::u16string(u"\u3042")},
        {std::string(), std::string()},
        {{}, {}},
    };
    for (const auto& [saved, read] : addresses) {
        SessionHistory history;
        history.provisionalURL = saved;
        const Owned withAddress(WKSessionStateCreateFromData(DataOf(history).Get()));
        history.provisionalURL = read;
        Require(BytesOf(Owned(WKSessionStateCopyData(withAddress.Get())).Get()) == BytesOf(DataOf(history).Get()));
    }
}

void TestProgram() {
    ProgramSdkVersion::Set(program.sdkVersion);
    TestStateOfData();
    TestCopyOfANewPage();
    TestProvisionalAddresses();
    TestCopyOfShownPages();
    TestFilter();
    TestFilterThatChangesThePage();
    TestRestoreInsideTheQuestionAboutAnItem();
    TestRestore();
    TestStatesThatChangeNothing();
    TestIndexOfARestoredList();
    TestPageAfterARestoredItem();
    TestAnotherThread();
    RunUntilIdle();
}

}  // namespace

int main() {
    for (const auto& next : kPrograms) {
        program = next;
        TestProgram();
    }
    program = kPrograms[0];
    TestProgram();
    return 0;
}
