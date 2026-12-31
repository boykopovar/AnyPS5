#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"

namespace {

using namespace PageLoadServer;

void TestFormAfterAPageAtTheSameAddress() {
    const auto page = PageOf("<title>Back</title>");
    const auto form = TypeAndOrigin("null");
    const auto questionsAfter = [&page](int firstStatus, int secondStatus) {
        server->Serve("send", {MovedTo("/back", firstStatus)});
        server->Serve("back", {MovedTo("/back", secondStatus), page});
        FormScene scene("send", PostOf());
        scene.ListenToRequests();
        const auto events = scene.Go(-1);
        Require(CountOf(events, "\naction 2 send of send from send of send") == 1);
        return CountOf(events, "\naction 2 back of back from ");
    };
    Require(questionsAfter(302, 307) == 2);
    RequireText(TakeText(), PostText("send", form) + GetText("back", OriginAfterAForm("null")) + PostText("back", form));
    Require(questionsAfter(307, 302) == 2);
    RequireText(TakeText(), PostText("send", form) + PostText("back", form) + GetText("back", OriginAfterAForm("null")));
    Require(questionsAfter(307, 307) == 1);
    RequireText(TakeText(), PostText("send", form) + PostText("back", form) + PostText("back", form));
}

void TestFurtherRedirects() {
    const auto referrer = server->root + "form.html", origin = server->root.substr(0, server->root.size() - 1);
    const auto headers = "Referer: " + referrer + "\n", form = headers + TypeAndOrigin(origin);
    server->Serve("again", {MovedTo("/a.html", 307)});
    server->Serve("read", {MovedTo("/a.html", 302)});

    server->Serve("send", {MovedTo("/again", 302)});
    FormScene readThenSent("send", PostOf(SavedText(referrer)));
    RequireText(readThenSent.Send(), PostText("send", form) + GetText("again", headers + OriginAfterAForm(origin)) + PostText("a.html", form));

    server->Serve("send", {MovedTo("/read", 307)});
    FormScene sentThenRead("send", PostOf(SavedText(referrer)));
    RequireText(sentThenRead.Send(), PostText("send", form) + PostText("read", form) + GetText("a.html", headers + OriginAfterAForm(origin)));

    server->Serve("send", {MovedTo(AddressOnLocalhost("a.html"), 307)});
    FormScene sentToOther("send", PostOf(SavedText(referrer)));
    RequireText(sentToOther.Send(), PostText("send", form) + PostText("a.html", headers + "Content-Type: " + kFormType + "\n", "Origin: null\n"));
    RequireText(sentToOther.ReloadAgain(), PostText("a.html", headers + TypeAndOrigin("null")));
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

void TestMethodInTheQuestionAboutTheResponse() {
    const auto expect = [](const std::string& path, bool isPost, bool hasV0) {
        const auto question = std::string(hasV0 ? "v0 " : "v1 ") + "a.html text/html for a.html of a.html" + (isPost ? " by POST" : "") + (hasV0 ? " |" : " shown |");
        FormScene scene(path, PostOf());
        scene.ListenToPolicy(hasV0, !hasV0);
        RequirePart(scene.Go(-1), question);
        RequirePart(scene.Reload(), question);
    };
    expect("a.html", true, true);
    expect("a.html", true, false);
    for (const int status : {302, 307}) {
        server->Serve("send", {MovedTo("/a.html", status)});
        expect("send", status == 307, status == 307);
    }
}

void TestMethodInTheHistory() {
    for (const int status : {302, 307}) {
        server->Serve("send", {MovedTo("/a.html", status)});
        FormScene scene("send", PostOf());
        scene.EndProcess();
        scene.ListenToHistory();
        RequirePart(scene.Go(-1), "\nnavigated a.html from send by POST |");
        const Owned state(WKPageCopySessionState(scene.page, nullptr, nullptr));
        WKPageRestoreFromSessionState(scene.page, state.Get());
        RunUntilIdle();
        RequirePart(scene.Take(), "\nnavigated a.html from a.html by POST |");
    }
}

}  // namespace

int main() {
    RunNetworkTests({&TestFormAfterAPageAtTheSameAddress, &TestFurtherRedirects, &TestReferrerPoliciesOfRedirects, &TestPolicyOfAnEarlierRedirect, &TestSitesOfRequests, &TestRedirectedForms, &TestMethodInTheQuestionAboutTheResponse, &TestMethodInTheHistory});
}
