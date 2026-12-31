#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <sys/socket.h>
#endif

#include "common/DnsOverride.hpp"

#include <new>

struct Curl_addrinfo;

extern "C" int CurlHostGetaddrinfoEx_nid_no_patch(const char* node, const char* service, const addrinfo* hints, Curl_addrinfo** result);

extern "C" int CurlGetaddrinfoEx_nid_no_patch(const char* node, const char* service, const addrinfo* hints, Curl_addrinfo** result) {
    if (!node) return CurlHostGetaddrinfoEx_nid_no_patch(node, service, hints, result);
    try {
        return CurlHostGetaddrinfoEx_nid_no_patch(DnsOverride::LookupNode(node).c_str(), service, hints, result);
    } catch (const std::bad_alloc&) {
        *result = nullptr;
        return EAI_MEMORY;
    }
}
