#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>

namespace NKWebKit::WebCoreAbi {

struct CurlAuthenticationChallenge;

enum CurlProtectionSpaceServerType : std::uint32_t {
    CurlProtectionSpaceServerHTTP = 1,
    CurlProtectionSpaceServerHTTPS = 2,
    CurlProtectionSpaceServerFTP = 3,
    CurlProtectionSpaceServerFTPS = 4,
    CurlProtectionSpaceProxyHTTP = 5,
    CurlProtectionSpaceProxyHTTPS = 6,
    CurlProtectionSpaceProxyFTP = 7,
    CurlProtectionSpaceProxySOCKS = 8,
};

enum CurlProtectionSpaceAuthenticationScheme : std::uint32_t {
    CurlProtectionSpaceAuthenticationSchemeHTTPBasic = 2,
    CurlProtectionSpaceAuthenticationSchemeHTTPDigest = 3,
    CurlProtectionSpaceAuthenticationSchemeNTLM = 5,
    CurlProtectionSpaceAuthenticationSchemeNegotiate = 6,
    CurlProtectionSpaceAuthenticationSchemeUnknown = 100,
};

static_assert(sizeof(CurlProtectionSpaceServerType) == 4);
static_assert(sizeof(CurlProtectionSpaceAuthenticationScheme) == 4);

}

extern "C" {

NKWebKit::WebCoreAbi::CurlProtectionSpaceServerType APS5_VABI _ZN7WebCore23AuthenticationChallenge32protectionSpaceServerTypeFromURIERKN3WTF3URLEb(NKWebKit::WebCoreAbi::CurlAuthenticationChallenge* self, const NKWebKit::WtfAbi::URL* url, bool isForProxy);
NKWebKit::WebCoreAbi::CurlProtectionSpaceAuthenticationScheme APS5_VABI _ZN7WebCore23AuthenticationChallenge32authenticationSchemeFromCurlAuthEl(NKWebKit::WebCoreAbi::CurlAuthenticationChallenge* self, std::int64_t curlAuth);

}
