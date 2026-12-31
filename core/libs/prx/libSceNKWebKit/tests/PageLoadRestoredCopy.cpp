#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"

namespace {

using namespace PageLoadServer;

const void* CopyOf(const Scene& scene) { return WKPageCopySessionState(scene.page, nullptr, nullptr); }

std::string StayedOn(const std::string& address, const std::string& name) {
    const auto shown = " - " + address + " ";
    return "\nnavigated " + address + " from " + address + " | " + address + shown + address + " 0.10\nwithin " + name + " | " + address + shown + "- 1.00";
}

struct CopyScene : RestoredScene {
    explicit CopyScene(std::initializer_list<const char*> addresses) {
        ListenToHistory();
        hearsMovesInDocument = true;
        Listen();
        for (const auto* address : addresses) RunURL(address);
        server->TakeRequests();
    }

    std::string RestoreAndLoad(const void* state) {
        WKPageRestoreFromSessionState(page, state);
        RunUntilIdle();
        return Take();
    }

    void ExpectList(const std::string& items, bool canGoBack, bool canGoForward) const {
        RequireText(ItemsOf(*this), items);
        Require(WKPageCanGoBack(page) == canGoBack && WKPageCanGoForward(page) == canGoForward);
    }
};

void TestCopyOfTheShownPage() {
    CopyScene scene({"a.html", "b.html"});
    const Owned state(CopyOf(scene));
    scene.ListenToState();
    for (int i = 0; i < 2; ++i) {
        const auto stayed = StayedOn("b.html", "3 of a navigation");
        RequireText(scene.RestoreAndLoad(state.Get()), "\nloading" + stayed.substr(0, stayed.find("\nwithin")) + "\nloading" + stayed.substr(stayed.find("\nwithin")));
        scene.Expect("B", 1);
        scene.ExpectList("1 b.html from b.html", true, false);
        RequireText(TextOf(SavedListOf(scene).items[1].title), "B");
    }
    Require(server->TakeRequests().empty());
    RequirePart(scene.Go(0), "\nfinish");
    RequirePart(scene.Go(-1), "\nfinish");
    Require(server->TakeRequests().size() == 2);
}

void TestCopyWithoutALoad() {
    CopyScene scene({"a.html", "b.html"});
    const Owned state(CopyOf(scene));
    scene.Restore(state.Get());
    scene.Go(-1);
    scene.Restore(state.Get());
    server->TakeRequests();
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    RunUntilIdle();
    RequireText(scene.Take(), StayedOn("a.html", "3 of a navigation"));
    scene.Expect("A", 1);
    scene.ExpectList("0 a.html from a.html", false, true);
    Require(server->TakeRequests().empty());
    RequirePart(scene.Go(1), "\nfinish");
    scene.Expect("B", 1);
}

void TestSameStateTwiceInAnotherPage() {
    CopyScene first({"a.html", "b.html"});
    const Owned state(CopyOf(first));
    CopyScene scene({});
    WKPageRestoreFromSessionState(scene.page, state.Get());
    RequirePart(scene.Wait(), "\nfinish");
    Require(server->TakeRequests().size() == 1);
    RequireText(scene.RestoreAndLoad(state.Get()), StayedOn("b.html", "3 of a navigation"));
    Require(server->TakeRequests().empty());
    scene.Reload();
    Require(server->TakeRequests().size() == 1);
    scene.EndProcess();
    WKPageRestoreFromSessionState(scene.page, state.Get());
    RequirePart(scene.Wait(), "\nfinish");
    Require(server->TakeRequests().size() == 1);
}

void TestCopyOfAForm() {
    FormScene scene("a.html", PostOf());
    const auto sent = scene.Send();
    auto history = SavedListOf(scene);
    history.items[0].mainFrame.form->elements = {DataOf("a="), DataOf("1")};
    WKPageRestoreFromSessionState(scene.page, NKWebKit::EncodeSessionState(history).Get());
    RunUntilIdle();
    RequireText(scene.Take(), "");
    RequireText(TakeText(), "");
    RequireText(FormOf(scene.SavedEntry()), kFormType + " [a=1]");
    RequireText(scene.ReloadAgain(), sent);
    scene.Go(0);
    RequireText(TakeText(), sent);
}

void TestScaleOfACopy() {
    CopyScene scene({"a.html", "b.html"});
    const Owned unscaled(CopyOf(scene));
    auto history = SavedListOf(scene);
    history.items[1].mainFrame.pageScaleFactor = 2;
    scene.RestoreAndLoad(NKWebKit::EncodeSessionState(history).Get());
    scene.Expect("B", 2);
    WKViewSetPageScaleFactor(scene.view, 3);
    scene.RestoreAndLoad(unscaled.Get());
    scene.Expect("B", 3);
}

void TestCopyWhileAnotherLoadWaits() {
    server->Serve("silent", {{.staysOpen = true}});
    CopyScene scene({"a.html", "b.html"});
    const Owned state(CopyOf(scene));
    scene.LoadURL("silent");
    scene.RunUntil({"\nstart"});
    scene.Take();
    scene.RestoreAndLoad(state.Get());
    scene.ExpectList("1 b.html from b.html", true, false);
    WKPageStopLoading(scene.page);
    RunUntilIdle();
    RequirePart(scene.Take(), "\nfail WebKitErrorDomain 302 'Load request cancelled' silent");
    scene.ExpectList("1 b.html from b.html", true, false);
}

void TestCopyBeforeAnotherLoadFinishes() {
    server->Serve("slow", {{"", true, PageOf("<title>Slow</title>").text}});
    CopyScene scene({"a.html", "b.html"});
    const Owned state(CopyOf(scene));
    scene.LoadURL("slow");
    scene.RunUntil({"\nstart"});
    while (server->TakeRequests().empty()) RunUntilIdle();
    scene.Take();
    RequirePart(scene.RestoreAndLoad(state.Get()), "\nwithin 3 of ");
    server->SendRest();
    const auto told = scene.Wait();
    RequirePart(told, "\nfinish");
    const bool replacesEntry = Program() >= ProgramSdk::Sdk900;
    Require((told.find("\nnavigated slow") == std::string::npos) == replacesEntry);
    scene.ExpectList(replacesEntry ? "1 slow from slow" : "2 slow from slow", true, false);
    scene.Expect("Slow", 1);
    Require(SavedListOf(scene).items.back().mainFrame.pageScaleFactor == 0);
}

void TestCopyWhileAQuestionIsOpen() {
    CopyScene scene({"a.html", "b.html"});
    const Owned state(CopyOf(scene));
    const void* kept = nullptr;
    scene.onAction = [&kept](Scene&, const void* listener) { kept = listener; };
    scene.LoadURL("page");
    scene.RunUntil({"\naction"});
    scene.Take();
    RequireText(scene.RestoreAndLoad(state.Get()), StayedOn("b.html", "3 of a navigation"));
    WKFramePolicyListenerUse(kept);
    RequirePart(scene.Wait(), "\nfinish");
    scene.ExpectList("2 page from page", true, false);
}

void TestCopyOfAnErrorPage() {
    server->Serve("gone", {{}});
    CopyScene scene({"a.html", "gone"});
    const Owned state(CopyOf(scene));
    RequirePart(scene.RestoreAndLoad(state.Get()), "\nnavigated gone from gone | gone - gone gone 0.10\nwithin 3 of ");
    scene.Expect("Network Error", 1);
    scene.ExpectList("1 gone from gone", true, false);
    Require(server->TakeRequests().empty());
}

void TestCopyWithAStateObjectAndAChild() {
    CopyScene scene({"a.html", "b.html"});
    auto history = SavedListOf(scene);
    history.items[1].mainFrame.children.emplace_back();
    history.items[1].mainFrame.stateObject.emplace();
    RequireText(scene.RestoreAndLoad(NKWebKit::EncodeSessionState(history).Get()), StayedOn("b.html", "3 of a navigation"));
    Require(server->TakeRequests().empty());
}

void TestCopiesThatAreNoCopies() {
    CopyScene scene({"a.html", "b.html"});
    const auto history = SavedListOf(scene);
    auto withChild = history;
    withChild.items[1].mainFrame.children.emplace_back();
    WKPageRestoreFromSessionState(scene.page, NKWebKit::EncodeSessionState(withChild).Get());
    RequirePart(scene.Wait(), "\nfinish");
    Require(server->TakeRequests().size() == 1);

    CopyScene other({"a.html", "b.html"});
    auto moved = SavedListOf(other);
    moved.items[1].mainFrame.url = SavedText(server->root + "a.html");
    WKPageRestoreFromSessionState(other.page, NKWebKit::EncodeSessionState(moved).Get());
    Require(Stopped(&RunUntilIdle) == "NKWebKit page load: a copy of the item that is shown with another address not implemented");
}

}  // namespace

int main() {
    RunNetworkTests({&TestCopyOfTheShownPage, &TestCopyWithoutALoad, &TestSameStateTwiceInAnotherPage, &TestCopyOfAForm, &TestScaleOfACopy, &TestCopyWhileAnotherLoadWaits, &TestCopyBeforeAnotherLoadFinishes, &TestCopyWhileAQuestionIsOpen, &TestCopyOfAnErrorPage, &TestCopyWithAStateObjectAndAChild, &TestCopiesThatAreNoCopies});
}
