#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <sys/socket.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <cerrno>
#endif
#include "prx/libkernel/Socket/include/HostInterfaces.hpp"
#include "prx/libkernel/Socket/include/SocketError.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace GuestSockets {
namespace {

void AddAddress(HostInterface& owner, const sockaddr* address) {
    if (address == nullptr || address->sa_family != AF_INET) return;
    std::uint32_t bits;
    std::memcpy(&bits, &reinterpret_cast<const sockaddr_in*>(address)->sin_addr, sizeof(bits));
    owner.addresses.push_back(bits);
}

}

#ifdef _WIN32
int ReadHostInterfaces(std::vector<HostInterface>& interfaces) {
    constexpr int errorNoMemory = 12;
    constexpr int errorNoBuffers = 55;
    const ULONG options = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 0;
    std::vector<std::uint8_t> storage;
    ULONG result = GetAdaptersAddresses(AF_UNSPEC, options, nullptr, nullptr, &size);
    for (unsigned calls = 1; result == ERROR_BUFFER_OVERFLOW && calls < 4; ++calls) {
        storage.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, options, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data()), &size);
    }
    if (result == ERROR_NO_DATA || result == ERROR_ADDRESS_NOT_ASSOCIATED) return 0;
    if (result == ERROR_BUFFER_OVERFLOW) return errorNoBuffers;
    if (result == ERROR_NOT_ENOUGH_MEMORY) return errorNoMemory;
    if (result != NO_ERROR) throw std::runtime_error("IP_MULTICAST_IF: GetAdaptersAddresses failed with " + std::to_string(result));
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data()); adapter; adapter = adapter->Next) {
        HostInterface entry;
        entry.index = adapter->IfIndex ? adapter->IfIndex : adapter->Ipv6IfIndex;
        entry.multicast = adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK || !(adapter->Flags & IP_ADAPTER_NO_MULTICAST);
        for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) AddAddress(entry, unicast->Address.lpSockaddr);
        interfaces.push_back(std::move(entry));
    }
    return 0;
}
#else
int ReadHostInterfaces(std::vector<HostInterface>& interfaces) {
    ifaddrs* host = nullptr;
    if (::getifaddrs(&host) != 0) return GuestErrorFromHost(errno);
    for (auto* item = host; item; item = item->ifa_next) {
        const std::uint32_t index = if_nametoindex(item->ifa_name);
        if (index == 0) continue;
        auto owner = std::find_if(interfaces.begin(), interfaces.end(), [index](const HostInterface& candidate) { return candidate.index == index; });
        if (owner == interfaces.end()) {
            interfaces.push_back({index, (item->ifa_flags & (IFF_MULTICAST | IFF_LOOPBACK)) != 0, {}});
            owner = interfaces.end() - 1;
        }
        AddAddress(*owner, item->ifa_addr);
    }
    ::freeifaddrs(host);
    return 0;
}
#endif

}
