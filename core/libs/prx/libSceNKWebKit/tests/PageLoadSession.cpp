#include "prx/libSceNKWebKit/src/SessionState.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <set>

namespace {

using namespace PageLoadServer;
using NKWebKit::SessionHistory;
using NKWebKit::SessionItem;

constexpr float kNoScale = 0.0f;
const std::string kFile = "file:///page/a.html";

SessionHistory SavedListOf(const Scene& scene) {
    const Owned saved(WKPageCopySessionState(scene.page, nullptr, nullptr));
    auto history = NKWebKit::ReadSessionState(*static_cast<const NKWebKit::Data*>(saved.Get()));
    Require(history.has_value());
    return *std::move(history);
}

std::string TextOf(const NKWebKit::SessionText& text) {
    const auto characters = NKWebKit::CharactersOf(text);
    return std::string(characters.begin(), characters.end());
}

std::string TextOf(const SessionItem& item) {
    const auto shorten = [](const std::string& address) { return address.starts_with(start) ? address.substr(start.size()) : address; };
    char numbers[32];
    std::snprintf(numbers, sizeof(numbers), " %.2f %d", static_cast<double>(item.mainFrame.pageScaleFactor), item.externalURLsPolicy);
    return TextOf(item.title) + ": " + shorten(TextOf(item.mainFrame.url)) + " from " + shorten(TextOf(item.mainFrame.originalURL)) + numbers;
}

std::string TextOf(const SessionHistory& history) {
    std::string text;
    for (const auto& item : history.items) text += TextOf(item) + "\n";
    return text;
}

void RequireNumbers(const SessionHistory& history) {
    std::set<std::uint64_t> items;
    std::set<std::int64_t> sequences;
    for (const auto& item : history.items) {
        Require(item.processIdentifier != 0 && item.processIdentifier == history.items.front().processIdentifier);
        Require(item.itemIdentifier != 0 && items.insert(item.itemIdentifier).second);
        for (const auto number : {item.mainFrame.itemSequenceNumber, item.mainFrame.documentSequenceNumber}) Require(number != 0 && sequences.insert(number).second);
    }
}

void SetScale(const Scene& scene, double scale) {
    WKViewSetPageScaleFactor(scene.view, scale);
    RunUntilIdle();
}

void TestSavedPages() {
    NetworkScene scene;
    scene.Run(kFile.c_str());
    SetScale(scene, 1.5);
    scene.RunURL("a.html");
    SetScale(scene, 2);
    scene.RunURL("moved");
    SetScale(scene, 1.25);
    scene.RunURL("b.html");
    const auto history = SavedListOf(scene);
    RequireText(TextOf(history), "A: " + kFile + " from " + kFile + " 1.50 0\nA: a.html from a.html 2.00 1\nA: a.html from moved 1.25 1\nB: b.html from b.html 0.00 1\n");
    Require(history.currentIndex == 3u);
    RequireNumbers(history);
}

void TestSavedErrorPages() {
    NetworkScene scene;
    server->Serve("gone", {{}});
    scene.RunURL("a.html");
    scene.RunURL("gone");
    scene.Run("file:///page/none.html");
    const auto history = SavedListOf(scene);
    RequireText(TextOf(history), "A: a.html from a.html 1.00 1\nNetwork Error: gone from gone 1.00 0\nNetwork Error: file:///page/none.html from file:///page/none.html 0.00 0\n");
    RequireNumbers(history);
}

void TestExternalAddresses() {
    void (*const loads[])(const void* page, const void* address) = {
        [](const void* page, const void* address) { WKPageLoadURLWithUserData(page, address, nullptr); },
        [](const void* page, const void* address) { WKPageLoadURL(page, address); },
        [](const void* page, const void* address) { WKPageLoadURLWithShouldOpenExternalURLsPolicy(page, address, false); },
        [](const void* page, const void* address) { WKPageLoadURLRequest(page, Owned(WKURLRequestCreateWithWKURL(address)).Get()); },
        [](const void* page, const void* address) { WKPageLoadURLRequestWithUserData(page, Owned(WKURLRequestCreateWithWKURL(address)).Get(), nullptr); },
        [](const void* page, const void* address) { WKPageLoadURLWithShouldOpenExternalURLsPolicy(page, address, true); },
    };
    NetworkScene scene;
    std::string policies;
    for (std::size_t index = 0; index < std::size(loads); ++index) {
        const Owned address(WKURLCreateWithUTF8CString((server->root + "a.html?" + std::to_string(index)).c_str()));
        loads[index](scene.page, address.Get());
        scene.RunUntil({"\nfinish"});
        scene.Take();
        policies += std::to_string(SavedListOf(scene).items.back().externalURLsPolicy);
    }
    RequireText(policies, "010102");
}

void LoadWithPolicy(NetworkScene& scene, const std::string& path, bool allowsExternal) {
    WKPageLoadURLWithShouldOpenExternalURLsPolicy(scene.page, Owned(WKURLCreateWithUTF8CString((server->root + path).c_str())).Get(), allowsExternal);
    scene.RunUntil({"\nfinish"});
    scene.Take();
}

void TestSameAddressWithAnotherTarget() {
    server->Serve("untitled.html", {PageOf("<p>a")});
    server->Serve("turn", {RedirectTo("/a.html"), RedirectTo("/a.html"), RedirectTo("/b.html"), RedirectTo("/untitled.html")});
    const auto load = [](NetworkScene& scene, bool allowsExternal) {
        LoadWithPolicy(scene, "turn", allowsExternal);
        auto history = SavedListOf(scene);
        Require(history.items.size() == 1);
        return std::move(history.items.front());
    };
    NetworkScene scene;
    const auto first = load(scene, true), same = load(scene, false), other = load(scene, false), untitled = load(scene, true);
    RequireText(TextOf(first), "A: a.html from turn 0.00 2");
    RequireText(TextOf(same), "A: a.html from turn 0.00 2");
    RequireText(TextOf(other), "B: b.html from turn 0.00 0");
    RequireText(TextOf(untitled), ": untitled.html from turn 0.00 0");
    Require(same.mainFrame.itemSequenceNumber == first.mainFrame.itemSequenceNumber && same.mainFrame.documentSequenceNumber == first.mainFrame.documentSequenceNumber);
    Require(other.mainFrame.itemSequenceNumber > first.mainFrame.documentSequenceNumber && other.mainFrame.documentSequenceNumber > other.mainFrame.itemSequenceNumber);
    Require(other.itemIdentifier == first.itemIdentifier && other.processIdentifier == first.processIdentifier);
    scene.RunURL("b.html");
    RequireText(TextOf(SavedListOf(scene)), ": untitled.html from turn 1.00 2\nB: b.html from b.html 0.00 1\n");
}

void ShowText(NetworkScene& scene, const std::string& address) {
    const Owned text(WKStringCreateWithUTF8CString("<title>A</title>")), addressRef(WKURLCreateWithUTF8CString(address.c_str()));
    WKPageLoadHTMLString(scene.page, text.Get(), addressRef.Get());
    scene.RunUntil({"\nfinish"});
    scene.Take();
}

void TestTextForTheOriginalAddress() {
    NetworkScene scene;
    scene.RunURL("moved");
    const auto first = SavedListOf(scene).items.front();
    ShowText(scene, server->root + "moved");
    const auto history = SavedListOf(scene);
    RequireText(TextOf(history), "A: moved from moved 0.00 0\n");
    const auto& frame = history.items.front().mainFrame;
    Require(frame.itemSequenceNumber > first.mainFrame.documentSequenceNumber && frame.documentSequenceNumber > frame.itemSequenceNumber);
    Require(history.items.front().itemIdentifier == first.itemIdentifier);
}

void ShowInsteadOf(const void* page, const char* title, const char* address) {
    const Owned text(WKStringCreateWithUTF8CString((std::string("<title>") + title + "</title>").c_str())), addressRef(WKURLCreateWithUTF8CString(address));
    WKPageLoadAlternateHTMLString(page, text.Get(), addressRef.Get(), addressRef.Get());
}

void TestPolicyOfTheLastPage() {
    static const auto load = [](NetworkScene& scene, bool allowsExternal) {
        WKPageLoadURLWithShouldOpenExternalURLsPolicy(scene.page, Owned(WKURLCreateWithUTF8CString((server->root + "a.html").c_str())).Get(), allowsExternal);
        scene.RunUntil({"\nfinish"});
        scene.Take();
    };
    const struct {
        void (*load)(NetworkScene& scene);
        const char* before;
        const char* after;
    } cases[] = {
        {[](NetworkScene& scene) { load(scene, false); }, "1", "1"},
        {[](NetworkScene& scene) { load(scene, false); load(scene, true); }, "0", "0"},
        {[](NetworkScene& scene) { ShowText(scene, server->root + "a.html"); }, "1", "1"},
        {[](NetworkScene& scene) { ShowText(scene, "http://text.test/"); }, "1", "1"},
        {[](NetworkScene& scene) { ShowText(scene, "http://text.test/"); load(scene, true); }, "1", "1"},
        {[](NetworkScene& scene) {
            ShowInsteadOf(scene.page, "A", (server->root + "a.html").c_str());
            scene.RunUntil({"\nfinish"});
            scene.Take();
        }, "1", "0"},
    };
    for (const auto& test : cases) {
        NetworkScene scene;
        scene.RunURL("a.html");
        test.load(scene);
        RequireText(TextOf(SavedListOf(scene)), std::string("A: a.html from a.html 0.00 ") + test.before + "\n");
        scene.RunURL("b.html");
        RequireText(TextOf(SavedListOf(scene)), std::string("A: a.html from a.html 1.00 ") + test.after + "\nB: b.html from b.html 0.00 1\n");
    }
}

void TestAlternatePageForAnItem() {
    NetworkScene scene;
    const auto wait = [&scene] {
        scene.RunUntil({"\nfinish"});
        scene.Take();
    };
    ShowInsteadOf(scene.page, "X", "http://x.test/");
    wait();
    SetScale(scene, 1.5);
    ShowInsteadOf(scene.page, "Y", "http://y.test/");
    wait();
    SetScale(scene, 2);
    RequireText(TextOf(SavedListOf(scene)), "X: http://x.test/ from http://x.test/ 1.50 0\nY: http://y.test/ from http://y.test/ 0.00 0\n");
    scene.onAction = [](Scene& asked, const void*) { ShowInsteadOf(asked.page, "Z", "http://x.test/"); };
    WKPageGoBack(scene.page);
    wait();
    const auto history = SavedListOf(scene);
    RequireText(TextOf(history), "Z: http://x.test/ from http://x.test/ 2.00 0\nY: http://y.test/ from http://y.test/ 2.00 0\n");
    Require(history.currentIndex == 0u);
}

const void* ListWithAFile() {
    NetworkScene scene;
    scene.Run(kFile.c_str());
    SetScale(scene, 1.5);
    scene.RunURL("moved");
    return WKPageCopySessionState(scene.page, nullptr, nullptr);
}

void TestRestoredList() {
    const std::string saved = "A: " + kFile + " from " + kFile + " 1.50 0\nA: a.html from moved 0.00 1\n";
    const Owned state(ListWithAFile());
    NetworkScene scene;
    RequireText(scene.Run(kFile.c_str(), "file:///page/in/"), "");
    scene.RunURL("b.html");
    WKPageRestoreFromSessionStateWithoutNavigation(scene.page, state.Get());
    RequireText(TextOf(SavedListOf(scene)), saved);
    Require(scene.Run("file:///page/a.html#x", "file:///page/in/").ends_with(" 1.00"));
    SetScale(scene, 2);
    scene.RunURL("b.html");
    const auto history = SavedListOf(scene);
    RequireText(TextOf(history), saved + "A: file:///page/a.html#x from file:///page/a.html#x 2.00 0\nB: b.html from b.html 0.00 1\n");
    Require(history.items[2].itemIdentifier != 0 && history.items[3].itemIdentifier != history.items[2].itemIdentifier);
}

struct RestoredScene : NetworkScene {
    RestoredScene() = default;
    explicit RestoredScene(const void* state) { Restore(state); }

    void Restore(const void* state) { WKPageRestoreFromSessionStateWithoutNavigation(page, state); }

    void EndProcess() {
        WKPageTerminate(page);
        RunUntilIdle();
        Take();
    }

    std::string Go(int offset) {
        WKPageGoToBackForwardListItem(page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(page), offset));
        return Wait();
    }

    void Expect(const char* title, double scale) const {
        RequireText(TitleOf(*this), title);
        Require(WKPageGetScaleFactor(page) == scale);
    }
};

void TestLoadsOfARestoredList() {
    NetworkScene first;
    first.Run(kFile.c_str());
    SetScale(first, 1.5);
    first.RunURL("moved");
    SetScale(first, 2);
    first.RunURL("b.html");
    const Owned state(WKPageCopySessionState(first.page, nullptr, nullptr));

    RestoredScene scene(state.Get());
    RequirePart(scene.Reload(), "\ncommit | b.html - b.html - 0.50\n");
    scene.Expect("B", 1);
    SetScale(scene, 1.25);
    RequirePart(scene.Go(-1), "\naction | a.html - b.html a.html 0.10\n");
    scene.Expect("A", 2);
    RequireText(TextOf(SavedListOf(scene)), "A: " + kFile + " from " + kFile + " 1.50 0\nA: a.html from moved 2.00 1\nB: b.html from b.html 1.25 1\n");
    scene.EndProcess();
    scene.Go(-1);
    scene.Expect("A", 1.5);
    scene.EndProcess();
    scene.Go(2);
    scene.Expect("B", 1.25);
}

void TestAccessOfARestoredFile() {
    const std::string address = "file:///page/in/b.html";
    NetworkScene first;
    first.Run(address.c_str(), "file:///page/in/");
    const Owned state(WKPageCopySessionState(first.page, nullptr, nullptr));
    for (const bool mayReadTheFile : {false, true}) {
        RestoredScene scene;
        if (mayReadTheFile) scene.Run(address.c_str(), "file:///page/in/");
        scene.Restore(state.Get());
        if (mayReadTheFile) scene.Go(0);
        else scene.Reload();
        scene.Expect("B", 1);
        NetworkScene other(&scene);
        const auto events = other.Run("file:///page/a.html", "file:///page/in/");
        if (mayReadTheFile) RequireText(events, "");
        else Require(events.ends_with("\nfinish | file:///page/a.html - file:///page/a.html - 1.00"));
    }
}

void TestReloadAfterARestore() {
    NetworkScene first;
    first.RunURL("a.html");
    const Owned state(WKPageCopySessionState(first.page, nullptr, nullptr));
    RestoredScene scene;
    scene.RunURL("b.html");
    scene.Restore(state.Get());
    scene.Reload();
    scene.Expect("B", 1);
    RequireText(TextOf(SavedListOf(scene)), "A: a.html from a.html 0.00 1\n");
    scene.EndProcess();
    scene.Reload();
    scene.Expect("A", 1);
}

void TestPolicyOfAReload() {
    server->Serve("away", {PageOf("<title>One</title>"), RedirectTo("/b.html")});
    RestoredScene scene;
    LoadWithPolicy(scene, "away", true);
    scene.Reload();
    RequireText(TextOf(SavedListOf(scene)), "B: b.html from away 1.00 2\n");
}

void TestPolicyThatAnEndedProcessDidNotSend() {
    server->Serve("untitled.html", {PageOf("<p>a")});
    server->Serve("turn", {RedirectTo("/a.html"), RedirectTo("/untitled.html")});
    RestoredScene scene;
    LoadWithPolicy(scene, "turn", false);
    LoadWithPolicy(scene, "turn", true);
    scene.EndProcess();
    scene.Reload();
    scene.RunURL("b.html");
    RequireText(TextOf(SavedListOf(scene)), ": untitled.html from turn 1.00 0\nB: b.html from b.html 0.00 1\n");
}

struct ShortListScene : RestoredScene {
    ShortListScene(const std::string& address, SessionItem entry = {}) {
        SessionHistory history{{std::move(entry), {}}, 1};
        for (std::int64_t i = 0; i < 2; ++i) {
            auto& item = history.items[i];
            item.processIdentifier = 1;
            item.itemIdentifier = i + 1;
            item.externalURLsPolicy = 1;
            auto& frame = item.mainFrame;
            frame.url = frame.originalURL = TextFrom(i ? server->root + "b.html" : address);
            frame.itemSequenceNumber = 2 * i + 1;
            frame.documentSequenceNumber = 2 * i + 2;
            frame.pageScaleFactor = 1.5f;
        }
        Restore(NKWebKit::EncodeSessionState(history).Get());
        Reload();
    }

    static NKWebKit::SessionText TextFrom(const std::string& text) { return NKWebKit::ToSessionText({text.begin(), text.end()}); }

    void ExpectNumbersOfFirst(bool areKept) const {
        const auto history = SavedListOf(*this);
        Require((history.items[0].mainFrame.itemSequenceNumber == 1) == areKept && (history.items[0].mainFrame.documentSequenceNumber == 2) == areKept);
        Require(history.items[1].mainFrame.itemSequenceNumber == 3 && history.items[1].mainFrame.documentSequenceNumber == 4);
    }
};

void TestRestoredEntryWithoutAnAddress() {
    ShortListScene scene("");
    const auto events = scene.Go(-1);
    Require(events.find("action") == std::string::npos && events.find("fail") == std::string::npos);
    RequirePart(events, "\nstart |   b.html - 0.10\n");
    RequirePart(events, "\ncommit | about:blank - about:blank - 0.10\n");
    Require(WKFrameIsDisplayingMarkupDocument(WKPageGetMainFrame(scene.page)));
    scene.Expect("", 1.5);
    RequireText(TextOf(SavedListOf(scene)), ": about:blank from about:blank 1.50 1\nB: b.html from b.html 1.50 1\n");
    scene.ExpectNumbersOfFirst(false);
}

void TestEntryWithoutAnAddressAsFirstPage() {
    ShortListScene scene("");
    scene.EndProcess();
    SwapOnNavigation(scene);
    scene.ListenToHistory();
    const auto events = scene.Go(-1);
    RequirePart(events, "\ncommit | about:blank - about:blank - 0.10\n");
    Require(events.find("navigated") == std::string::npos && events.find("redirected") == std::string::npos);
    RequirePart(scene.Go(1), "\ncommit | b.html - b.html - 0.50\n");
}

void TestPolicyOfAPageThatIsLeftForAnEntry() {
    ShortListScene scene(server->root + "a.html");
    LoadWithPolicy(scene, "b.html", false);
    RequirePart(scene.Go(-1), "\nfinish");
    const auto history = SavedListOf(scene);
    Require(history.items[0].externalURLsPolicy == 1 && history.items[1].externalURLsPolicy == 1);
}

void TestEntriesWhosePageIsNotCached() {
    server->Serve("gone", {Reply{}});
    ShortListScene scene(server->root + "gone");
    RequirePart(scene.Go(0), "\nfinish");
    RequirePart(scene.Go(0), "\nfinish");
    RequirePart(scene.Go(-1), "\nfail");
    scene.Go(1);
    scene.Expect("B", 1.5);
}

void TestRestoredEntriesWithBadAddresses() {
    const std::string title = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? "" : "Network Error";
    for (const std::string address : {"http://[", "x.html"}) {
        ShortListScene scene(address);
        SetScale(scene, 2);
        const auto events = scene.Go(-1);
        RequirePart(events, "\naction | " + address + " - b.html " + address + " 0.10\n");
        RequirePart(events, " 101 ");
        scene.Expect(title.c_str(), 2);
        RequireText(TextOf(SavedListOf(scene)), title + ": " + address + " from " + address + " 2.00 1\nB: b.html from b.html 2.00 1\n");
        scene.ExpectNumbersOfFirst(true);
    }
}

void TestSavedValuesOfRestoredEntries() {
    SessionItem entry;
    entry.mainFrame.referrer = ShortListScene::TextFrom("http://from.test/");
    entry.mainFrame.target = ShortListScene::TextFrom("t");
    entry.mainFrame.documentState = {ShortListScene::TextFrom("f")};
    entry.mainFrame.stateObject = entry.stateObject = NKWebKit::SessionBytes{1, 2};
    entry.mainFrame.children.resize(1);
    for (const bool isRedirected : {false, true}) {
        const std::string address = isRedirected ? "moved" : "a.html";
        ShortListScene scene(server->root + address, entry);
        scene.Go(-1);
        scene.Expect("A", 1.5);
        const auto first = SavedListOf(scene).items[0];
        RequireText(TextOf(first), "A: a.html from " + address + " 1.50 1");
        RequireText(TextOf(first.mainFrame.referrer), "http://from.test/");
        RequireText(TextOf(first.mainFrame.target), isRedirected ? "" : "t");
        Require(first.mainFrame.stateObject.has_value() != isRedirected && first.stateObject.has_value() != isRedirected);
        Require(first.mainFrame.documentState.empty() == isRedirected && first.mainFrame.children.empty() == isRedirected);
        scene.ExpectNumbersOfFirst(!isRedirected);
    }
}

void TestRestoredEntryWithAForm() {
    SessionItem entry;
    entry.mainFrame.form.emplace();
    ShortListScene scene(server->root + "a.html", entry);
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: an item with form data not implemented");
}

}  // namespace

int main() {
    RunNetworkTests({&TestSavedPages, &TestSavedErrorPages, &TestExternalAddresses, &TestSameAddressWithAnotherTarget, &TestTextForTheOriginalAddress, &TestPolicyOfTheLastPage, &TestAlternatePageForAnItem, &TestRestoredList, &TestLoadsOfARestoredList, &TestAccessOfARestoredFile, &TestReloadAfterARestore,
        &TestPolicyOfAReload, &TestPolicyThatAnEndedProcessDidNotSend, &TestRestoredEntryWithoutAnAddress, &TestEntryWithoutAnAddressAsFirstPage, &TestPolicyOfAPageThatIsLeftForAnEntry, &TestEntriesWhosePageIsNotCached, &TestRestoredEntriesWithBadAddresses, &TestSavedValuesOfRestoredEntries, &TestRestoredEntryWithAForm});
}
