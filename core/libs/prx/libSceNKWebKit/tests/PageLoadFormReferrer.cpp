#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"

namespace {

using namespace PageLoadServer;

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

}  // namespace

int main() {
    RunNetworkTests({&TestReferrerPoliciesOfRedirects, &TestPolicyOfAnEarlierRedirect, &TestSitesOfRequests});
}
