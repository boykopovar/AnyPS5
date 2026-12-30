#pragma once

#include <cstdint>
#include <string>

namespace NKWebKit {

constexpr std::int64_t kAnyProxyAuthentication = ~(std::int64_t{1} << 4);

struct NetworkProxy {
    std::string address;
    std::string ignoredHosts;
    std::int64_t authentication = kAnyProxyAuthentication;
};

NetworkProxy CustomNetworkProxy(const std::string& address, std::string ignoredHosts);
std::int64_t StrongestProxyAuthentication(std::int64_t available);

}  // namespace NKWebKit
