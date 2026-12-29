#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace {

using namespace PageLoadServer;

void TestOpenQuestions() {
    server->Serve("moved", {RedirectTo("/b.html")});
    const auto interrupted = [](const std::string& address) { return "\nfail WebKitErrorDomain 102 'Frame load interrupted' " + address + " | "; };
    const Scene::Answer wait = [](Scene&, const void*) {}, stop = [](Scene& at, const void*) { WKPageStopLoading(at.page); };
    const Scene::Answer load = [](Scene& at, const void*) { static_cast<NetworkScene&>(at).LoadURL("a.html"); }, file = [](Scene& at, const void*) { at.Load("file:///page/a.html"); };
    for (const bool isRedirect : {false, true}) {
        const auto ask = [isRedirect](NetworkScene& scene, const Scene::Answer& answer) {
            if (isRedirect) scene.onAction = [answer](Scene& at, const void* listener) {
                at.onAction = answer;
                WKFramePolicyListenerUse(listener);
            };
            else scene.onResponse = answer;
            scene.LoadURL(isRedirect ? "moved" : "b.html");
            scene.RunUntil({isRedirect ? "\naction | b.html b.html" : "\nresponse shown"});
        };
        for (const auto& answer : {stop, wait}) {
            NetworkScene scene;
            ask(scene, answer);
            WKPageStopLoading(scene.page);
            scene.RunUntil({"\nfail"});
            Require(scene.Take().ends_with(interrupted("b.html") + "- - - - 0.10"));
            WKFramePolicyListenerUse(scene.listeners.back());
            RunUntilIdle();
            RequireText(scene.Take(), "");
        }
        {
            NetworkScene scene;
            ask(scene, wait);
            scene.Take();
            server->TakeRequests();
            WKPageTerminate(scene.page);
            RunUntilIdle();
            RequireText(scene.Take(), "");
            WKFramePolicyListenerUse(scene.listeners.back());
            RunUntilIdle();
            RequireText(scene.Take(), "");
            RequirePart(scene.RunURL("a.html"), ShownAs("a.html", "0.50"));
            Require(TitleOf(scene) == "A" && server->TakeRequests().size() == 1);
        }
        if (isRedirect) {
            server->Serve("silent", {{"", true}});
            server->Serve("quiet", {RedirectTo("/silent")});
            NetworkScene scene;
            scene.LoadURL("quiet");
            scene.RunUntil({"\nredirect | silent"});
            WKPageStopLoading(scene.page);
            RunUntilIdle();
            Require(scene.Take().ends_with("\nfail WebKitErrorDomain 302 'Load request cancelled' silent | - - - - 0.10"));
        }
        for (const auto& [answer, isLate] : {std::pair{load, false}, std::pair{file, false}, std::pair{wait, true}}) {
            NetworkScene scene;
            ask(scene, answer);
            if (isLate) scene.LoadURL("a.html");
            scene.RunUntil({"\nfinish"});
            const auto events = scene.Take();
            RequirePart(events, interrupted("b.html"));
            Require(events.find("\nfail") == events.rfind("\nfail") && TitleOf(scene) == "A");
        }
    }
}

}  // namespace

int main() {
    RunNetworkTests({&TestOpenQuestions});
}
