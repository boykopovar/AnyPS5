#pragma once

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/NetworkProxy.hpp"
#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"
#include "prx/libSceNKWebKit/src/SignIn.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>

namespace NKWebKit {

constexpr std::uint64_t kDefaultNetworkSession = 1;

[[nodiscard]] std::unique_lock<std::recursive_mutex> LockNetworkState();

enum class CookieAcceptPolicy : std::uint8_t { Always, Never, OnlyFromMainDocumentDomain, ExclusivelyFromMainDocumentDomain };

struct NetworkSessionSettings {
    std::uint64_t identifier = kDefaultNetworkSession;
    bool isPersistent = true;
    std::u16string cookieFile;
    NetworkProxy proxy;
    std::string additionalRootCertificates;
};

class NetworkSession {
public:
    explicit NetworkSession(const NetworkSessionSettings& settings);

    WebCoreAbi::SessionCookieJar& Cookies();
    void DeleteAllCookies();
    SessionLogins& Logins() { return logins; }

    CookieAcceptPolicy acceptPolicy = CookieAcceptPolicy::Always;

private:
    std::shared_ptr<WebCoreAbi::SessionCookieJar> cookies;
    SessionLogins logins;
    bool isOpen = false;
};

class NetworkProcess {
public:
    NetworkSession* Session(std::uint64_t identifier);
    void AddSession(const NetworkSessionSettings& settings);
    void RemoveSession(std::uint64_t identifier) { sessions.erase(identifier); }
    void SetAcceptPolicy(std::uint64_t identifier, CookieAcceptPolicy policy);
    void SetProxy(std::uint64_t identifier, const NetworkProxy& custom);
    void SetAdditionalRootCertificates(std::uint64_t identifier, const std::string& certificates);
    void DidReceiveResponse(std::uint64_t identifier, const std::string& address, const HttpResponse& response);
    void SignInToProxy(const Login& login);
    void ClearLogins();
    const NetworkProxy& Proxy() const { return proxy; }
    const std::string& AdditionalRootCertificates() const { return additionalRootCertificates; }

private:
    void addRootCertificates(const std::string& certificates);

    std::map<std::uint64_t, NetworkSession> sessions;
    NetworkProxy proxy;
    std::string additionalRootCertificates;
};

class NetworkProcessProxy {
public:
    using Message = std::function<void(NetworkProcess& process)>;

    static NetworkProcessProxy& Default();

    NetworkProcessProxy();

    std::shared_ptr<NetworkProcess> Process() const;
    bool HasSession(std::uint64_t identifier) const;
    void AddSession(const NetworkSessionSettings& settings);
    void RemoveSession(std::uint64_t identifier);
    void Send(Message message) const;

private:
    std::shared_ptr<NetworkProcess> process;
    std::unordered_set<std::uint64_t> sessions;
};

}  // namespace NKWebKit
