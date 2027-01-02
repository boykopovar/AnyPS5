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
    RunNetworkTests({&TestFormAfterAPageAtTheSameAddress, &TestFurtherRedirects, &TestRedirectedForms, &TestMethodInTheQuestionAboutTheResponse, &TestMethodInTheHistory});
}
