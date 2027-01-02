#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "ResourceCacheManager check failed at line %u\n", location.line());
        std::abort();
    }
}

void APS5_VABI CountAnswer(const void*, const void*, void* context) {
    ++*static_cast<int*>(context);
}

void RequireNothingHappens(const void* manager) {
    const auto protocol = NKWebKit::String::FromUtf8("https");
    const auto host = NKWebKit::String::FromUtf8("example.org");
    const void* origin = WKSecurityOriginCreate(protocol.Get(), host.Get(), 443);
    int answers = 0;
    for (std::uint32_t caches = 0; caches < 2; ++caches) {
        WKResourceCacheManagerClearCacheForAllOrigins(manager, caches);
        WKResourceCacheManagerClearCacheForOrigin(manager, origin, caches);
        WKResourceCacheManagerClearCacheForOrigin(manager, nullptr, caches);
        WKResourceCacheManagerGetCacheOrigins(manager, &answers, &CountAnswer);
    }
    WKResourceCacheManagerGetCacheOrigins(manager, nullptr, nullptr);
    WKRelease(origin);
    Require(answers == 0);
}

}

int main() {
    const auto* manager = WKContextGetResourceCacheManager(nullptr);
    Require(manager && manager == WKWebsiteDataStoreGetDefaultDataStore());
    Require(WKGetTypeID(manager) == WKWebsiteDataStoreGetTypeID() && WKResourceCacheManagerGetTypeID() == 0);
    RequireNothingHappens(manager);
    RequireNothingHappens(nullptr);
    Require(WKGetTypeID(manager) == WKWebsiteDataStoreGetTypeID());
    return 0;
}
