#pragma once

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/NetworkTransfer.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/ProtectionSpace.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace NKWebKit {

using Login = NetworkAbi::Credential;

bool HasLogin(const Login& login);

struct SignInArea {
    std::string host;
    int port = 0;
    ProtectionSpaceServerType serverType = ProtectionSpaceServerType::HTTP;
    std::optional<std::u16string> realm;
    ProtectionSpaceAuthenticationScheme scheme = ProtectionSpaceAuthenticationScheme::Default;

    bool operator==(const SignInArea&) const = default;

    static SignInArea OfServer(const RequestURL& address, const HttpResponse& response);
    static SignInArea OfProxy(const RequestURL& proxy, const HttpResponse& response);
    std::int64_t Methods() const;
    Retained<ProtectionSpace> ToObject() const;
};

class SessionLogins {
public:
    Login Get(const WtfAbi::URL& address) const;
    Login Get(const SignInArea& area) const;
    void Set(const Login& login, const WtfAbi::URL& address);
    void Set(const Login& login, const SignInArea& area, const WtfAbi::URL& address);
    void Remove(const SignInArea& area);
    void Clear();

private:
    std::shared_ptr<void> storage;
};

class LoadSignIn {
public:
    void Start(SessionLogins& logins, const WebCoreAbi::OwnedUrl& address);
    void Redirect(const SessionLogins& logins, const WebCoreAbi::OwnedUrl& address, bool isSameOrigin);
    bool AnswerFromKnownLogins(SessionLogins& logins, const SignInArea& area, const WtfAbi::URL& address);
    void Use(const Login& login, const SignInArea& area);
    void UseProxy(const SignInArea& area) { sent.methods = area.Methods(); }
    int Failures() const { return failures; }
    const RequestLogin& Sent() const { return sent; }

private:
    void useAtOnce(const Login& login);

    Login named{WtfAbi::String(), WtfAbi::String()};
    Login initial;
    RequestLogin sent;
    int failures = 0;
};

}  // namespace NKWebKit
