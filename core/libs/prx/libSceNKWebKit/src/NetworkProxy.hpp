#pragma once

#include "prx/libSceNKWebKit/src/RequestAddress.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace NKWebKit {

constexpr std::int64_t kAnyAuthentication = ~(std::int64_t{1} << 4);

struct NetworkProxy {
    std::string address;
    std::string ignoredHosts;
    std::int64_t authentication = kAnyAuthentication;
};

std::optional<std::uint16_t> PortOf(const RequestURL& url);
NetworkProxy CustomNetworkProxy(const std::string& address, std::string ignoredHosts);
void SignInToProxy(NetworkProxy& proxy, const std::string& user, const std::string& password);
std::int64_t StrongestProxyAuthentication(std::int64_t available);

}  // namespace NKWebKit
