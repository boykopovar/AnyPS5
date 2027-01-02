#pragma once

#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

namespace PageLoadServer {

using SignInAnswer = std::function<void(const void* listener)>;

inline SignInAnswer Use(const char* user, const char* password, std::uint32_t persistence = 1) {
    return [=](const void* listener) {
        const Owned userRef(WKStringCreateWithUTF8CString(user)), passwordRef(WKStringCreateWithUTF8CString(password));
        WKAuthenticationDecisionListenerUseCredential(listener, Owned(WKCredentialCreate(userRef.Get(), passwordRef.Get(), persistence)).Get());
    };
}

inline void Cancel(const void* listener) { WKAuthenticationDecisionListenerCancel(listener); }
inline void Reject(const void* listener) { WKAuthenticationDecisionListenerRejectProtectionSpaceAndContinue(listener); }

inline std::string AreaText(const void* space) {
    Require(WKGetTypeID(space) == WKProtectionSpaceGetTypeID());
    Require(WKProtectionSpaceGetReceivesCredentialSecurely(space) == (WKProtectionSpaceGetAuthenticationScheme(space) == 3) && !WKProtectionSpaceCopyCertificateInfo(space));
    const auto port = std::to_string(WKProtectionSpaceGetPort(space));
    return TextOf(Owned(WKProtectionSpaceCopyHost(space))) + (server->root.find(":" + port + "/") == std::string::npos ? ":" + port : "") + " '" + TextOf(Owned(WKProtectionSpaceCopyRealm(space))) + "' "
        + std::to_string(WKProtectionSpaceGetServerType(space)) + " " + std::to_string(WKProtectionSpaceGetAuthenticationScheme(space)) + (WKProtectionSpaceGetIsProxy(space) ? " proxy" : "");
}

struct SignInScene : NetworkScene {
    explicit SignInScene(const void* dataStore, bool asks = true) : NetworkScene(WKContextCreate(), nullptr, dataStore) {
        if (asks) ListenToChallenges();
    }
    SignInScene(const void* dataStore, const SignInScene& other) : NetworkScene(WKRetain(other.context.Get()), nullptr, dataStore) { ListenToChallenges(); }
    SignInScene(const SignInScene& related, bool asks) : NetworkScene(&related) {
        if (asks) ListenToChallenges();
    }
    ~SignInScene() { Forget(); }

    static SignInScene& Of(const void* clientInfo) { return static_cast<SignInScene&>(SceneOf(clientInfo)); }

    void ListenToChallenges(bool canAsk = true, bool tellsCommit = false) {
        WKPageNavigationClientV3 client{};
        client.base = {3, static_cast<Scene*>(this)};
        client.didStartProvisionalNavigation = &Started;
        client.didReceiveServerRedirectForProvisionalNavigation = &Redirected;
        client.decidePolicyForNavigationResponse = &DecideResponse;
        if (tellsCommit) client.didCommitNavigation = &Committed;
        client.didFinishNavigation = &Finished;
        client.didFailProvisionalNavigation = &Failed;
        client.didFailNavigation = &Broken;
        client.canAuthenticateAgainstProtectionSpace = [](const void* page, const void* space, const void* clientInfo) APS5_VABI {
            auto& scene = Of(clientInfo);
            Require(page == scene.page);
            scene.asked = AreaText(space);
            return scene.maySignIn;
        };
        if (canAsk) client.didReceiveAuthenticationChallenge = [](const void* page, const void* challenge, const void* clientInfo) APS5_VABI {
            auto& scene = Of(clientInfo);
            Require(page == scene.page && WKGetTypeID(challenge) == WKAuthenticationChallengeGetTypeID());
            Require(WKAuthenticationChallengeIsForMainResource(challenge) && WKAuthenticationChallengeIsInMainFrame(challenge));
            const auto* const proposed = WKAuthenticationChallengeGetProposedCredential(challenge);
            Require(TextOf(Owned(WKCredentialCopyUser(proposed))).empty());
            const auto area = AreaText(WKAuthenticationChallengeGetProtectionSpace(challenge));
            Require(std::exchange(scene.asked, {}) == area);
            scene.Add("sign " + AddressOf(Owned(WKAuthenticationChallengCopyRequestURL(challenge))) + " " + area + " after " + std::to_string(WKAuthenticationChallengeGetPreviousFailureCount(challenge)));
            const auto* const listener = WKAuthenticationChallengeGetDecisionListener(challenge);
            Require(!scene.answers.empty());
            const auto answer = std::move(scene.answers.front());
            scene.answers.pop_front();
            if (answer) answer(listener);
            else scene.kept.push_back(WKRetain(listener));
        };
        WKPageSetPageNavigationClient(page, &client.base);
    }

    void Forget() {
        for (const auto* listener : std::exchange(kept, {})) WKRelease(listener);
    }

    std::string Visit(const std::string& address, std::deque<SignInAnswer> given = {}) {
        return Summary(std::move(given), [&] { LoadURL(address); });
    }

    std::string VisitAgain(decltype(&WKPageReload) reload, std::deque<SignInAnswer> given = {}) {
        return Summary(std::move(given), [&] { reload(page); });
    }

    std::string VisitItem(int offset, std::deque<SignInAnswer> given = {}) {
        WKPageTerminate(page);
        RunUntilIdle();
        return Summary(std::move(given), [&] { WKPageGoToBackForwardListItem(page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(page), offset)); });
    }

    std::string Summary(std::deque<SignInAnswer> given, const std::function<void()>& load) {
        Take();
        answers = std::move(given);
        server->TakeRequests();
        load();
        const auto reached = Wait();
        Require(answers.empty());
        std::string summary;
        for (std::size_t start = 1, end = 0; end != std::string::npos; start = end + 1) {
            end = reached.find('\n', start);
            const auto line = reached.substr(start, reached.find(" | ", start) - start);
            if (line.starts_with("sign ") || line.starts_with("fail ") || line == "redirect") summary += line + "\n";
        }
        lastRequests = server->TakeRequests();
        return summary + TextOfRequests(lastRequests) + TitleOf(*this);
    }

    static std::string Requests() { return TextOfRequests(server->TakeRequests()); }

    static std::string TextOfRequests(const std::vector<std::string>& requests) {
        std::string text;
        for (const auto& request : requests) {
            const auto target = request.find(' ') + 1;
            text += request.substr(target, request.find(" HTTP/") - target);
            for (const auto* const name : {"Authorization", "Proxy-Authorization"}) {
                const auto login = LineOf(request, name);
                if (login == "-") continue;
                text += " " + (login.starts_with("Digest ") ? login.substr(0, login.find(',')) : login);
            }
            text += "\n";
        }
        return text;
    }

    void LoadUntilAsked(const std::string& address) {
        answers = {nullptr};
        LoadURL(address);
        RunUntil({"\nsign "});
        Require(kept.size() == 1);
    }

    std::deque<SignInAnswer> answers;
    std::vector<std::string> lastRequests;
    std::vector<const void*> kept;
    std::string asked;
    bool maySignIn = true;
};

inline const std::string& Known() {
    static const auto& text = *new const std::string(" Basic " + Base64Of("name:word"));
    return text;
}

inline Reply Refusal(const std::string& challenges, const std::string& more = "") {
    return PageOf("<title>Refused</title>", "Content-Type: text/html\r\n" + challenges + more, "401 Unauthorized");
}

inline std::string BasicOf(const std::string& realm) { return "WWW-Authenticate: Basic realm=\"" + realm + "\"\r\n"; }
inline std::string DigestOf(const std::string& realm) { return "WWW-Authenticate: Digest realm=\"" + realm + "\", nonce=\"abc123\", qop=\"auth\", algorithm=MD5\r\n"; }
inline std::string AskedIn(const std::string& address, const std::string& realm, int failures = 0) { return "sign " + address + " 127.0.0.1 '" + realm + "' 1 2 after " + std::to_string(failures) + "\n"; }

inline void ServeRefused(const std::string& path, const std::string& realm, int refusals = 1) {
    std::deque<Reply> list(static_cast<std::size_t>(refusals), Refusal(BasicOf(realm)));
    list.push_back(PageOf("<title>In</title>"));
    server->Serve(path, std::move(list));
}

inline std::string CancelText(const std::string& address, bool isOfProxy = false) {
    if (Program() == ProgramSdk::Sdk900) return "fail WebKitErrorDomain 302 'Load request cancelled' " + address + "\n";
    return "fail CurlErrorDomain " + std::string(isOfProxy ? "5 'Could not resolve proxy name' " : "6 'Could not resolve hostname' ") + address + "\n";
}

struct Store {
    Owned reference{WKWebsiteDataStoreCreateNonPersistentDataStore()};
    const void* Get() const { return reference.Get(); }
};

}  // namespace PageLoadServer
