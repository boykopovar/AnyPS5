#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"

#include <filesystem>
#include <limits>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

using namespace PageLoadServer;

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

void TestImpossibleLengths() {
    const Folder folder;
    constexpr auto kSmallest = std::numeric_limits<std::int64_t>::min(), kLargest = std::numeric_limits<std::int64_t>::max();
    const auto send = [](std::int64_t length) {
        FormScene scene("a.html", PostWith({DataOf("x"), FileOf("a.html", 0, length), DataOf("y")}));
        const auto request = scene.Send();
        scene.Expect("A", 1.5);
        return request;
    };
    for (const auto length : {std::int64_t{-5}, kSmallest, kLargest}) RequireText(send(length), PostTextWith(""));
    RequireText(send(-1), PostTextWith("x<title>A</title><p>ay"));
    FormScene whole("a.html", PostWith({DataOf("x"), FileOf("a.html", 0, -1)}));
    Require(whole.SavedEntry().mainFrame.form->elements[1].fileLength == -1);
    whole.Send();
    Require(!whole.SavedEntry().mainFrame.form->elements[1].fileLength);
}

void TestCopiedStatesWithFiles() {
    const Folder folder;
    const auto whole = PostTextWith("x<title>A</title><p>ay");
    FormScene scene("a.html", PostWith({DataOf("x"), FileOf("a.html"), DataOf("y")}));
    RequireText(scene.Send(), whole);
    const Owned state(WKPageCopySessionState(scene.page, reinterpret_cast<void*>(1), nullptr));
    RestoredScene restored(state.Get());
    restored.Go(0);
    RequireText(TakeText(), ProgramWebKitVersion() == WebKitVersion::V616 ? whole : PostTextWith("xy"));
    scene.EndProcess();
    RequireText(scene.ReloadAgain(), whole);
}

SessionFormElement FileAt(const std::string& path) { return {.kind = SessionFormElement::Kind::File, .filePath = SavedText(path)}; }

std::string BodyWith(const std::string& path) {
    FormScene scene("a.html", PostWith({DataOf("x"), FileAt(path), DataOf("y")}));
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    scene.RunUntil({"\nfail CurlErrorDomain ", "\nfinish"});
    const auto events = scene.Take();
    const auto requests = server->TakeRequests();
    if (events.find("\nfail CurlErrorDomain 42 ") != std::string::npos) return "42";
    RequirePart(events, "\nfinish");
    return requests.at(0).substr(requests[0].find("\r\n\r\n") + 4);
}

void TestFilesOutsideTheGuestFolders() {
    const Folder folder;
    RequireText(BodyWith("/page/./in/../a.html"), "x<title>A</title><p>ay");
    RequireText(BodyWith(std::filesystem::absolute(folder.root / "a.html").string()), "42");
    RequireText(BodyWith("page/a.html"), "42");
}

void TestFilesBehindALink() {
    const Folder folder;
    const std::filesystem::path other = folder.root.string() + "-other", link = folder.root / "out";
    std::filesystem::create_directories(other);
    Link(link, other);
    for (const auto& path : {other, folder.root / "in"}) std::ofstream(path / "module.html.guest.prx") << "<title>Module</title>";
    std::ofstream(other / "a.html") << "<title>Other</title>";
    const auto titleOf = [](const std::string& path) {
        ShortListScene scene("file://" + path);
        const auto events = scene.Go(-1);
        return TitleOf(scene) + (events.find("\nfail CurlErrorDomain 37 ") == std::string::npos ? "" : " 37");
    };
    for (const std::string path : {"/page/out/a.html", "/page/out/module.html", "/page/out/module.html.guest.prx"}) {
        RequireText(BodyWith(path), "42");
        RequireText(titleOf(path), "Network Error 37");
    }
    RequireText(BodyWith("/page/in/module.html"), "x<title>Module</title>y");
    RequireText(titleOf("/page/in/module.html"), "Module");
    std::filesystem::remove(link);
    std::filesystem::remove_all(other);
}

void TestDevicesInForms() {
    std::vector<std::string> paths{"/dev/urandom", "/page/../dev/null"};
#ifndef _WIN32
    const Folder folder;
    Require(::mkfifo((folder.root / "pipe").c_str(), 0600) == 0);
    paths.emplace_back("/page/pipe");
    ::alarm(10);
#endif
    for (const auto& path : paths) {
        FormScene scene("a.html", PostWith({DataOf("x"), FileAt(path)}));
        WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
        RequirePart(Stopped([] { RunUntilIdle(); }), "a form with the device " + path);
        RequireText(TakeText(), "");
    }
#ifndef _WIN32
    ::alarm(0);
#endif
}

}  // namespace

int main() {
    RunNetworkTests({&TestFormsWithFiles, &TestSavedFormsWithFiles, &TestFilesThatCannotBeSent, &TestImpossibleLengths, &TestCopiedStatesWithFiles, &TestFilesOutsideTheGuestFolders, &TestFilesBehindALink, &TestDevicesInForms});
}
