#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"

#include <algorithm>

namespace {

using namespace PageLoadServer;

void TestFormOfARestoredEntry() {
    const auto request = PostText("a.html", TypeAndOrigin("null"));
    FormScene scene("a.html", PostOf());
    scene.ListenToRequests();
    RequirePart(scene.Go(-1), "action 2 a.html of a.html from a.html of a.html");
    RequireText(TakeText(), request);
    scene.Expect("A", 1.5);
    RequireText(FormOf(scene.SavedEntry()), kFormType + " [a=1]");
    RequirePart(scene.Reload(), "action 4 a.html of a.html from a.html of a.html");
    RequireText(TakeText(), request);
}

void TestSameAddressWithoutAForm() {
    FormScene scene("a.html", PostOf());
    scene.Send();
    scene.RunURL("a.html");
    RequireText(TakeText(), GetText("a.html"));
    RequireText(FormOf(scene.SavedEntry()), "no form");
}

void TestFailedFormIsSentAgain() {
    server->Serve("gone", {Reply{}});
    FormScene scene("gone", PostOf());
    scene.ListenToRequests();
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    scene.RunUntil({"\nfail CurlErrorDomain 52 "});
    const auto events = scene.Take();
    RequirePart(events, " 302 'Load request cancelled' gone");
    RequirePart(events, "action 4 gone of gone from gone of gone");
    RequirePart(events, "\nfail ");
    const auto request = PostText("gone", TypeAndOrigin("null"));
    RequireText(TakeText(), request + request);
}

void TestFormWhoseAnswerBreaksOff() {
    server->Serve("half", {PartOf("<title>Half</title>", false)});
    FormScene scene("half", PostOf());
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    scene.RunUntil({"\nbroken "});
    RequirePart(scene.Take(), "\nbroken WebKitErrorDomain 302 'Load request cancelled' half");
    const auto request = PostText("half", TypeAndOrigin("null"));
    RequireText(TakeText(), request);
    WKPageReload(scene.page);
    scene.RunUntil({"\nbroken "});
    RequirePart(scene.Take(), "\nbroken CurlErrorDomain 18 ");
    RequireText(TakeText(), request);
}

void TestRefusedForms() {
    const auto useThenIgnore = [](Scene& scene, const void* listener) {
        scene.onAction = [](Scene&, const void* second) { WKFramePolicyListenerIgnore(second); };
        WKFramePolicyListenerUse(listener);
    };
    const auto request = PostText("send", TypeAndOrigin("null"));
    server->Serve("send", {MovedTo("/a.html", 307)});
    FormScene redirected("send", PostOf());
    redirected.onAction = useThenIgnore;
    RequirePart(redirected.Go(-1), "\nfail WebKitErrorDomain 102 ");
    RequireText(TakeText(), request);

    std::optional<Owned> kept;
    const auto useThenKeep = [&kept](Scene& scene, const void* listener) {
        scene.onAction = [&kept](Scene&, const void* second) { kept.emplace(WKRetain(second)); };
        WKFramePolicyListenerUse(listener);
    };
    enum class Answer { Accepted, Refused, Ignored };
    for (const auto answer : {Answer::Accepted, Answer::Refused, Answer::Ignored}) {
        const bool isAccepted = answer == Answer::Accepted;
        server->Serve("send", {Reply{}, PageOf("<title>Sent</title>")});
        FormScene again("send", PostOf());
        again.ListenToState();
        if (answer == Answer::Refused) again.onAction = useThenIgnore;
        if (answer == Answer::Ignored) again.onAction = useThenKeep;
        WKPageGoToBackForwardListItem(again.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(again.page), -1));
        again.RunUntil({isAccepted ? "\nfinish" : "\nfail "});
        RunUntilIdle();
        if (answer == Answer::Ignored) WKPageStopLoading(again.page);
        RunUntilIdle();
        const auto events = again.Take();
        const auto failure = events.find("\nfail WebKitErrorDomain 302 'Load request cancelled' send");
        Require(failure != std::string::npos && CountOf(events.substr(0, failure), "\nnetwork") == 2);
        Require(CountOf(events, "\nnetwork") == (isAccepted ? 4 : 2));
        RequireText(TakeText(), isAccepted ? request + request : request);
        RequireText(TitleOf(again), isAccepted ? "Sent" : "B");
    }
}

constexpr const char* kContinue = "HTTP/1.1 100 Continue\r\n\r\n";

SessionItem LargePost() { return EntryOf({}, SessionForm{SavedText(kFormType), {DataOf(std::string(3'000'000, 'x'))}}); }

void TestConnectionThatEndsBeforeAnAnswer() {
    server->Serve("send", {Reply{.text = kContinue, .skipsBody = true}});
    FormScene scene("send", LargePost());
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    scene.RunUntil({"\nfail CurlErrorDomain "});
    const auto events = scene.Take();
    RequirePart(events, " 302 'Load request cancelled' send");
    Require(CountOf(events, "\nresponse not shown") == (ProgramWebKitVersion() == WebKitVersion::V616 ? 0 : 2));
    Require(server->TakeRequests().size() == 2);
}

void TestShownEntry() {
    FormScene scene("a.html", PostOf());
    const auto sent = scene.Send();
    scene.Go(0);
    RequireText(TakeText(), sent);
}

void TestEndsWhileAFormIsSent() {
    const std::string cancelled = "\nfail WebKitErrorDomain 302 'Load request cancelled' send";
    for (const auto end : {&WKPageStopLoading, &WKPageClose, &WKPageTerminate, &WKPageReload}) {
        server->Serve("send", {Reply{.text = kContinue, .rest = " ", .skipsBody = true}});
        FormScene scene("send", LargePost());
        const auto waiting = server->waitingAnswers.load();
        WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
        while (server->waitingAnswers == waiting) RunUntilIdle();
        end(scene.page);
        if (end == &WKPageReload) scene.RunUntil({"\nfinish"});
        RunUntilIdle();
        Require(CountOf(scene.Take(), cancelled) == (end == &WKPageStopLoading || end == &WKPageReload));
        server->SendRest();
        RunUntilIdle();
        RequireText(scene.Take(), "");
        Require(CountOf(TakeText(), "POST ") == 1);
    }
}

void TestRestoreThatLoads() {
    auto history = ShortListOf(server->root + "a.html", PostOf(), 0);
    const auto restore = [&history](NetworkScene& scene) { WKPageRestoreFromSessionState(scene.page, NKWebKit::EncodeSessionState(history).Get()); };
    NetworkScene entry;
    server->TakeRequests();
    restore(entry);
    RequirePart(entry.Wait(), "\nfinish");
    RequireText(TakeText(), PostText("a.html", TypeAndOrigin("null")));

    history.provisionalURL = SavedText(server->root + "b.html");
    NetworkScene provisional;
    restore(provisional);
    RequirePart(provisional.Wait(), "\nfinish");
    RequireText(TakeText(), GetText("b.html"));
    Require(SavedListOf(provisional).items.size() == 2);

    NetworkScene empty;
    history = {};
    restore(empty);
    RunUntilIdle();
    RequireText(empty.Take() + TakeText(), "");
}

void TestJoinedData() {
    auto entry = PostOf();
    entry.mainFrame.form->elements = {DataOf("a="), DataOf(""), DataOf("1")};
    FormScene scene("a.html", entry);
    RequireText(scene.Send(), PostText("a.html", TypeAndOrigin("null")));
    RequireText(FormOf(scene.SavedEntry()), kFormType + " [a=1]");
}

void TestEmptyForms() {
    FormScene typed("a.html", EntryOf({}, SessionForm{SavedText(kFormType), {}}));
    RequireText(typed.Send(), "POST /a.html HTTP/1.1\n" + TypeAndOrigin("null") + "User-Agent\nContent-Length: 0\n[]\n");
    FormScene untyped("a.html", EntryOf({}, SessionForm{{}, {DataOf("a=1")}}));
    RequireText(untyped.Send(), PostText("a.html", "Content-Type:\nOrigin: null\n"));
}

void TestLargeForms() {
    constexpr std::size_t kLargestWithoutQuestion = 1048576;
    for (const bool asksFirst : {false, true}) {
        const std::string body(kLargestWithoutQuestion + asksFirst, 'x');
        FormScene scene("a.html", EntryOf({}, SessionForm{SavedText(kFormType), {DataOf(body)}}));
        const auto request = scene.Send();
        Require((request.find("Expect: 100-continue\n") != std::string::npos) == asksFirst);
        Require(request.ends_with("[" + body + "]\n"));
    }
}

void TestSavedReferrer() {
    const auto referrer = server->root + "form.html", origin = server->root.substr(0, server->root.size() - 1);
    FormScene form("a.html", PostOf(SavedText(referrer)));
    const auto request = PostText("a.html", "Referer: " + referrer + "\n" + TypeAndOrigin(origin));
    RequireText(form.Send(), request);
    RequireText(form.ReloadAgain(), request);
    FormScene page("a.html", EntryOf(SavedText(referrer), std::nullopt));
    RequireText(page.Send(), GetText("a.html", "Referer: " + referrer + "\n"));
    const std::string site = "http://site.test/";
    FormScene lengthy("a.html", EntryOf(SavedText(site + std::string(4096, 'x')), std::nullopt));
    RequireText(lengthy.Send(), GetText("a.html", "Referer: " + (ProgramWebKitVersion() == WebKitVersion::V610 ? site.substr(0, site.size() - 1) : site) + "\n"));
}

void TestControlCharactersInHeaders() {
    const std::string type = "text/plain", added = "X-Added: 1";
    const auto origin = server->root.substr(0, server->root.size() - 1), referrer = server->root + "form.html";
    for (const auto& control : {std::string("\r"), std::string("\n"), std::string("\r\n"), std::string(1, '\0')}) {
        for (const bool isAtEnd : {false, true}) {
            const auto with = [&](const std::string& value) { return SavedText(value + control + (isAtEnd ? "" : added)); };
            FormScene scene("a.html", EntryOf(with(referrer), SessionForm{with(type), {DataOf("a=1")}}));
            RequireText(scene.Send(), PostText("a.html", "Referer: " + referrer + "\nContent-Type: " + type + "\nOrigin: " + origin + "\n"));
        }
        const auto before = [&](const std::string& value) { return SavedText(control + value); };
        FormScene scene("a.html", EntryOf(before(referrer), SessionForm{before(type), {DataOf("a=1")}}));
        RequireText(scene.Send(), PostText("a.html", "Origin: " + origin + "\n"));
    }
}

void TestLineBreaksInTheUserAgentAndACookie() {
    server->Serve("cookie", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: a=1\rX-Added: 1; Path=/\r\n")});
    for (const auto* lineBreak : {"\r", "\n", "\r\n"}) {
        server->TakeRequests();
        NetworkScene scene;
        WKPreferencesSetNeedsSiteSpecificQuirks(WKPageGroupGetPreferences(WKPageGetPageGroup(scene.page)), false);
        WKPageSetCustomUserAgent(scene.page, Owned(WKStringCreateWithUTF8CString((std::string("agent") + lineBreak + "X-Added: 1").c_str())).Get());
        scene.RunURL("cookie");
        scene.RunURL("a.html");
        const auto requests = server->TakeRequests();
        Require(requests.size() == 2);
        for (const auto& request : requests) {
            RequirePart(request, "\r\nUser-Agent: agent\r\n");
            RequireText(request.substr(std::min(request.find("X-Added"), request.size())), "");
        }
        RequirePart(requests[1], "\r\nCookie: a=1\r\n");
    }
    server->Serve("expired", {PageOf("", "Content-Type: text/html\r\nSet-Cookie: a=; Max-Age=0; Path=/\r\n")});
    NetworkScene scene;
    scene.RunURL("expired");
    scene.RunURL("a.html");
    Require(server->TakeRequests().back().find("\r\nCookie: ") == std::string::npos);
}

}  // namespace

int main() {
    RunNetworkTests({&TestRefusedForms, &TestConnectionThatEndsBeforeAnAnswer, &TestShownEntry, &TestEndsWhileAFormIsSent, &TestFormOfARestoredEntry, &TestSameAddressWithoutAForm, &TestFailedFormIsSentAgain, &TestFormWhoseAnswerBreaksOff, &TestRestoreThatLoads, &TestJoinedData, &TestEmptyForms, &TestLargeForms, &TestSavedReferrer, &TestControlCharactersInHeaders, &TestLineBreaksInTheUserAgentAndACookie});
}
