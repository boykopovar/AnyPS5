#include "prx/libSceNKWebKit/tests/PageLoadRestoredScene.hpp"

#include <algorithm>

namespace {

using namespace PageLoadServer;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::SessionForm;
using NKWebKit::SessionFormElement;
using NKWebKit::SessionText;
using NKWebKit::WebKitVersion;

const std::string kFormType = "application/x-www-form-urlencoded";

SessionFormElement DataOf(std::string_view text) { return {.data = {text.begin(), text.end()}}; }

SessionItem EntryOf(SessionText referrer, std::optional<SessionForm> form) {
    SessionItem entry;
    entry.mainFrame.referrer = std::move(referrer);
    entry.mainFrame.form = std::move(form);
    return entry;
}

SessionItem PostOf(SessionText referrer = {}) { return EntryOf(std::move(referrer), SessionForm{SavedText(kFormType), {DataOf("a=1")}}); }

std::string FormOf(const SessionItem& item) {
    const auto& form = item.mainFrame.form;
    if (!form) return "no form";
    std::string text = TextOf(form->contentType);
    for (const auto& element : form->elements) text += " [" + std::string(element.data.begin(), element.data.end()) + "]";
    return text;
}

std::string TakeText() {
    std::string text;
    for (const auto& request : server->TakeRequests()) {
        std::string_view rest = request;
        const auto headers = rest.find("\r\n\r\n");
        for (std::string_view lines = rest.substr(0, headers + 2); !lines.empty();) {
            const auto end = lines.find("\r\n");
            const auto line = lines.substr(0, end);
            const auto name = line.substr(0, line.find(':'));
            const bool isSameForAll = name == "Host" || name == "Accept-Encoding" || name == "Accept" || name == "Upgrade-Insecure-Requests" || name.starts_with("Sec-Fetch-");
            if (name == "User-Agent") text += "User-Agent\n";
            else if (!isSameForAll) text += std::string(line) + "\n";
            lines.remove_prefix(end + 2);
        }
        text += "[" + std::string(rest.substr(headers + 4)) + "]\n";
    }
    return text;
}

std::string PostText(const std::string& path, const std::string& headers, const std::string& lastHeaders = "") {
    return "POST /" + path + " HTTP/1.1\n" + headers + "User-Agent\n" + lastHeaders + "Content-Length: 3\n[a=1]\n";
}

std::string GetText(const std::string& path, const std::string& headers = "") {
    return "GET /" + path + " HTTP/1.1\n" + headers + "User-Agent\n[]\n";
}

std::string OriginAfterAForm(const std::string& origin) { return ProgramWebKitVersion() == WebKitVersion::V610 ? "Origin: " + origin + "\n" : ""; }

std::string TypeAndOrigin(const std::string& origin) { return "Content-Type: " + kFormType + "\nOrigin: " + origin + "\n"; }

struct FormScene : ShortListScene {
    FormScene(const std::string& path, SessionItem entry) : ShortListScene(server->root + path, std::move(entry)) { TakeText(); }

    std::string Send() {
        Go(-1);
        return TakeText();
    }

    std::string ReloadAgain() {
        Reload();
        return TakeText();
    }

    SessionItem SavedEntry() const { return SavedListOf(*this).items[0]; }
};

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

SessionFormElement FileOf(const std::string& name, std::int64_t start = 0, std::optional<std::int64_t> length = std::nullopt) {
    return {.kind = SessionFormElement::Kind::File, .filePath = SavedText("/page/" + name), .fileStart = start, .fileLength = length, .fileModificationTime = 1.5};
}

SessionItem PostWith(std::vector<SessionFormElement> elements) { return EntryOf({}, SessionForm{SavedText(kFormType), std::move(elements)}); }

std::string PostTextWith(const std::string& body) {
    return "POST /a.html HTTP/1.1\n" + TypeAndOrigin("null") + "User-Agent\nContent-Length: " + std::to_string(body.size()) + "\n[" + body + "]\n";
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

void TestFormsWithFiles() {
    const Folder folder;
    const std::string file = "<title>A</title><p>a", large = "<p>" + std::string(200'000, 'x') + "<title>End</title>";
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616;
    const SessionFormElement blob{.kind = SessionFormElement::Kind::Blob, .blobURL = SavedText("blob:null/1")};
    struct Case {
        std::vector<SessionFormElement> elements;
        std::string body;
    };
    for (const auto& entry : {
             Case{{DataOf("x"), FileOf("a.html"), DataOf("y")}, "x" + file + "y"},
             Case{{DataOf("x"), FileOf("a.html", 3, 4), DataOf("y")}, "x" + file.substr(0, 5)},
             Case{{DataOf("x"), FileOf("a.html", 3), DataOf("y")}, "x" + file + "y"},
             Case{{FileOf("a.html"), FileOf("a.html")}, file + file},
             Case{{DataOf("x"), FileOf("long.html"), DataOf("y")}, "x" + large + "y"},
             Case{{DataOf("x"), FileOf("empty.html"), DataOf("y")}, "xy"},
             Case{{FileOf("a.html")}, is616 ? file : ""},
             Case{{DataOf("x"), blob, DataOf("y")}, "xy"},
             Case{{blob}, ""},
         }) {
        FormScene scene("a.html", PostWith(entry.elements));
        RequireText(scene.Send(), PostTextWith(entry.body));
        RequireText(scene.ReloadAgain(), PostTextWith(entry.body));
    }
}

void TestSavedFormsWithFiles() {
    const Folder folder;
    const auto kindOf = [](const FormScene& scene) { return scene.SavedEntry().mainFrame.form->elements.at(1).kind; };
    FormScene scene("a.html", PostWith({DataOf("x"), FileOf("a.html", 3, 4)}));
    Require(kindOf(scene) == SessionFormElement::Kind::File);
    scene.Send();
    Require(kindOf(scene) == (ProgramWebKitVersion() == WebKitVersion::V616 ? SessionFormElement::Kind::File : SessionFormElement::Kind::Data));
    const auto file = scene.SavedEntry().mainFrame.form->elements.at(1);
    RequireText(TextOf(file.filePath), "/page/a.html");
    Require(file.fileStart == 3 && file.fileLength == 4 && file.fileModificationTime == 1.5);
}

void TestFilesThatCannotBeSent() {
    const Folder folder;
    struct Case {
        SessionFormElement file;
        std::string error;
    };
    for (const auto& entry : {Case{FileOf("missing.html"), "42"}, Case{FileOf("in"), "42"}, Case{FileOf("a.html", 0, 100), "26"}}) {
        FormScene scene("a.html", PostWith({DataOf("x"), entry.file, DataOf("y")}));
        WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
        scene.RunUntil({"\nfail CurlErrorDomain "});
        RequirePart(scene.Take(), "\nfail CurlErrorDomain " + entry.error + " ");
        TakeText();
    }
}

void TestFurtherRedirects() {
    const auto redirectTo = [](const std::string& address, int status) { return PageOf("", "Location: " + address + "\r\n", std::to_string(status) + " Moved"); };
    const auto referrer = server->root + "form.html", origin = server->root.substr(0, server->root.size() - 1);
    const auto headers = "Referer: " + referrer + "\n", form = headers + TypeAndOrigin(origin);
    server->Serve("again", {redirectTo("/a.html", 307)});
    server->Serve("read", {redirectTo("/a.html", 302)});

    server->Serve("send", {redirectTo("/again", 302)});
    FormScene readThenSent("send", PostOf(SavedText(referrer)));
    RequireText(readThenSent.Send(), PostText("send", form) + GetText("again", headers + OriginAfterAForm(origin)) + PostText("a.html", form));

    server->Serve("send", {redirectTo("/read", 307)});
    FormScene sentThenRead("send", PostOf(SavedText(referrer)));
    RequireText(sentThenRead.Send(), PostText("send", form) + PostText("read", form) + GetText("a.html", headers + OriginAfterAForm(origin)));

    server->Serve("send", {redirectTo(AddressOnLocalhost("a.html"), 307)});
    FormScene sentToOther("send", PostOf(SavedText(referrer)));
    RequireText(sentToOther.Send(), PostText("send", form) + PostText("a.html", headers + "Content-Type: " + kFormType + "\n", "Origin: null\n"));
    RequireText(sentToOther.ReloadAgain(), PostText("a.html", headers + TypeAndOrigin("null")));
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

void TestReferrerPoliciesOfRedirects() {
    const auto origin = server->root.substr(0, server->root.size() - 1), referrer = server->root + "form.html";
    struct Policy {
        std::string headers;
        std::string referrer;
        std::string referrerOnOtherHost;
    };
    const auto policyOf = [](const std::string& value) { return "Referrer-Policy: " + value + "\r\n"; };
    for (const auto& policy : {
             Policy{policyOf("no-referrer"), "", ""},
             Policy{policyOf("no-referrer-when-downgrade"), referrer, referrer},
             Policy{policyOf("same-origin"), referrer, ""},
             Policy{policyOf("Origin"), server->root, server->root},
             Policy{policyOf("strict-origin"), server->root, server->root},
             Policy{policyOf("origin-when-cross-origin"), referrer, server->root},
             Policy{policyOf("strict-origin-when-cross-origin"), referrer, server->root},
             Policy{policyOf("unsafe-url"), referrer, referrer},
             Policy{policyOf("no-referrer, origin , other"), server->root, server->root},
             Policy{policyOf("no-referrer") + policyOf("other"), "", ""},
             Policy{policyOf("never"), referrer, referrer},
             Policy{"", referrer, referrer},
         }) {
        for (const bool isOtherHost : {false, true}) {
            server->Serve("send", {PageOf("", "Location: " + (isOtherHost ? AddressOnLocalhost("a.html") : "/a.html") + "\r\n" + policy.headers, "302 Found")});
            FormScene scene("send", EntryOf(SavedText(referrer), std::nullopt));
            const auto& expected = isOtherHost ? policy.referrerOnOtherHost : policy.referrer;
            RequireText(scene.Send(), GetText("send", "Referer: " + referrer + "\n") + GetText("a.html", expected.empty() ? "" : "Referer: " + expected + "\n"));
            RequireText(TextOf(scene.SavedEntry().mainFrame.referrer), expected);
        }
    }
}

void TestPolicyOfAnEarlierRedirect() {
    const auto referrer = server->root + "form.html", header = "Referer: " + referrer + "\n";
    server->Serve("send", {PageOf("", "Location: /again\r\nReferrer-Policy: same-origin\r\n", "302 Found")});
    server->Serve("again", {PageOf("", "Location: " + AddressOnLocalhost("a.html") + "\r\n", "302 Found")});
    FormScene scene("send", EntryOf(SavedText(referrer), std::nullopt));
    RequireText(scene.Send(), GetText("send", header) + GetText("again", header) + GetText("a.html"));
}

void TestSitesOfRequests() {
    const auto sites = [] {
        constexpr std::string_view kName = "\r\nSec-Fetch-Site: ";
        std::string names;
        for (const auto& request : server->TakeRequests()) {
            const auto start = request.find(kName);
            if (start != std::string::npos) names += request.substr(start + kName.size(), request.find("\r\n", start + 2) - start - kName.size()) + " ";
        }
        return names;
    };
    const auto expect = [&sites](const std::string& path, const std::string& referrer, const std::string& expected) {
        FormScene scene(path, EntryOf(referrer.empty() ? SessionText() : SavedText(referrer), std::nullopt));
        scene.Go(-1);
        RequireText(sites(), ProgramWebKitVersion() == WebKitVersion::V616 ? expected : "");
    };
    const auto other = AddressOnLocalhost("");
    const auto redirectTo = [](const std::string& path, const std::string& address) { server->Serve(path, {PageOf("", "Location: " + address + "\r\n", "302 Found")}); };
    redirectTo("near", "/a.html");
    redirectTo("away", other + "a.html");
    redirectTo("round", other + "home");
    redirectTo("home", server->root + "a.html");
    redirectTo("further", other + "there");
    redirectTo("there", other + "a.html");
    expect("a.html", "", "none ");
    expect("a.html", "http://site.test/", "same-origin ");
    expect("near", "http://site.test/", "same-origin same-origin ");
    expect("away", "http://site.test/", "same-origin cross-site ");
    expect("round", "http://site.test/", "same-origin cross-site cross-site ");
    expect("further", "http://site.test/", "same-origin cross-site cross-site ");
    expect("round", "", "none none none ");
    expect("near", "https://site.test/", "same-origin none ");
}

void TestRedirectedForms() {
    const auto referrer = server->root + "form.html", origin = server->root.substr(0, server->root.size() - 1);
    const auto headers = "Referer: " + referrer + "\n";
    for (const int status : {301, 302, 303, 307, 308}) {
        const bool staysAForm = status > 303;
        server->Serve("send", {PageOf("", "Location: /a.html\r\n", std::to_string(status) + " Moved")});
        FormScene scene("send", PostOf(SavedText(referrer)));
        const auto request = PostText("send", headers + TypeAndOrigin(origin)) + (staysAForm ? PostText("a.html", headers + TypeAndOrigin(origin)) : GetText("a.html", headers + OriginAfterAForm(origin)));
        RequireText(scene.Send(), request);
        const auto entry = scene.SavedEntry();
        RequireText(FormOf(entry), staysAForm ? kFormType + " [a=1]" : "no form");
        RequireText(TextOf(entry.mainFrame.referrer), referrer);
        scene.ListenToRequests();
        RequirePart(scene.Reload(), staysAForm ? "action 4 " : "action 3 ");
    }
}

}  // namespace

int main() {
    RunNetworkTests({&TestFormOfARestoredEntry, &TestSameAddressWithoutAForm, &TestFailedFormIsSentAgain, &TestFormWhoseAnswerBreaksOff, &TestFormsWithFiles, &TestSavedFormsWithFiles, &TestFilesThatCannotBeSent, &TestFurtherRedirects, &TestRestoreThatLoads, &TestReferrerPoliciesOfRedirects, &TestPolicyOfAnEarlierRedirect, &TestSitesOfRequests, &TestJoinedData, &TestEmptyForms, &TestLargeForms, &TestSavedReferrer, &TestRedirectedForms});
}
