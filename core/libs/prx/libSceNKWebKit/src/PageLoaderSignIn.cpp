// Derived from WebKit/WebKit/Source/WebKit/NetworkProcess/curl/NetworkDataTaskCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from WebKit/WebKit/Source/WebKit/Shared/Authentication/AuthenticationManager.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010, 2013 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/PageLoader.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace NKWebKit {

namespace {

using Decision = AuthenticationDecisionListener::Decision;

struct SignInAnswer {
    std::u16string user;
    std::u16string password;
    std::uint32_t persistence = 0;
};

SignInAnswer AnswerOf(const Object* object) {
    if (!object) return {};
    const auto& credential = static_cast<const Credential&>(*object);
    return {credential.user, credential.password, credential.persistence};
}

Login LoginOf(const SignInAnswer& answer) {
    const auto stringOf = [](const std::u16string& text) { return WtfAbi::String(_ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()))); };
    return {stringOf(answer.user), stringOf(answer.password), static_cast<WebCoreAbi::CredentialPersistence>(answer.persistence)};
}

bool IsKept(const Login& login) {
    return login.persistence == WebCoreAbi::CredentialPersistenceForSession || login.persistence == WebCoreAbi::CredentialPersistencePermanent;
}

}  // namespace

void PageLoader::sendWhileOpen(Message message) const {
    Link::Dispatch(link, [link = link, message = std::move(message)] {
        if (!link->page || link->page->isClosed) return;
        const auto protectedPage = Retained<Page>::Share(link->page);
        message(*protectedPage->loader);
    });
}

bool PageLoader::networkSignIn(const Load& load, const HttpResponse& response) {
    if (response.statusCode == 401 && response.serverAuthentication) {
        const auto address = ParseURL(load->request.address);
        const auto area = SignInArea::OfServer(address, response);
        const int failures = load->signIn.Failures();
        if (load->signIn.AnswerFromKnownLogins(networkSession().Logins(), area, address.url)) networkSend(load);
        else networkAskForLogin({0, load, response, area, failures, false});
        return true;
    }
    if (response.statusCode == 407 && response.proxyAuthentication) {
        networkAskForLogin({0, load, response, SignInArea::OfProxy(ParseURL(networkProcess().Proxy().address), response), 0, true});
        return true;
    }
    return false;
}

void PageLoader::networkAskForLogin(SignInQuestion question) {
    const bool isAsked = std::ranges::find(openSignIns, question.area, &SignInQuestion::area) != openSignIns.end();
    question.identifier = ++lastSignIn;
    openSignIns.push_back(question);
    if (!isAsked) sendWhileOpen([question = std::move(question)](PageLoader& loader) { loader.didReceiveSignInQuestion(question); });
}

void PageLoader::didReceiveSignInQuestion(const SignInQuestion& question) {
    const auto challenge = Make<AuthenticationChallenge>();
    challenge->requestURL = question.load->request.address;
    challenge->previousFailureCount = question.failures;
    challenge->protectionSpace = question.area.ToObject();
    challenge->isForMainResource = true;
    challenge->isInMainFrame = true;
    const auto listener = challenge->decisionListener;
    listener->completionHandler = [link = link, identifier = question.identifier](Decision decision, const Object* credential) {
        Link::Dispatch(link, [link, identifier, decision, answer = AnswerOf(credential)] {
            if (!link->page || link->page->isClosed) return;
            const auto protectedPage = Retained<Page>::Share(link->page);
            protectedPage->loader->networkReceiveSignInAnswer(identifier, decision, LoginOf(answer));
        });
    };
    const auto client = navigationClient;
    if (loaderClient) return listener->Answer(Decision::RejectProtectionSpace);
    if (client.canAuthenticateAgainstProtectionSpace && !client.canAuthenticateAgainstProtectionSpace(&page, question.area.ToObject().Get(), client.base.clientInfo))
        return listener->Answer(Decision::RejectProtectionSpace);
    if (!client.didReceiveAuthenticationChallenge) return listener->Answer(Decision::RejectProtectionSpace);
    client.didReceiveAuthenticationChallenge(&page, challenge.Get(), client.base.clientInfo);
}

void PageLoader::networkReceiveSignInAnswer(std::uint64_t identifier, Decision decision, const Login& login) {
    const auto asked = std::ranges::find(openSignIns, identifier, &SignInQuestion::identifier);
    if (asked == openSignIns.end()) return;
    const auto isAnswered = [area = asked->area](const SignInQuestion& question) { return question.area == area; };
    std::vector<SignInQuestion> answered;
    std::ranges::copy_if(openSignIns, std::back_inserter(answered), isAnswered);
    std::erase_if(openSignIns, isAnswered);
    for (const auto& question : answered) networkUseSignInAnswer(question, decision, login);
}

void PageLoader::networkUseSignInAnswer(const SignInQuestion& question, Decision decision, const Login& login) {
    const auto& load = question.load;
    if (provisionalLoad != load) return;
    if (decision == Decision::Cancel) return networkFinishTransfer(load, ProgramWebKitVersion() == WebKitVersion::V616 ? CancelledError() : RefusedSignInError(question.isOfProxy));
    if (decision != Decision::UseCredential || !HasLogin(login)) return networkShowResponse(load, question.response);
    if (question.isOfProxy) {
        networkProcess().SignInToProxy(login);
        load->signIn.UseProxy(question.area);
    } else {
        if (IsKept(login)) networkSession().Logins().Set(login, question.area, ParseURL(load->request.address).url);
        load->signIn.Use(login, question.area);
    }
    networkSend(load);
}

}  // namespace NKWebKit
