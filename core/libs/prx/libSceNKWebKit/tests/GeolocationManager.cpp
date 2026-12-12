#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "GeolocationManager check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireInvalidArgument(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* Guard() const { return base + pageSize; }
};

}

int main() {
    const void* contextRef = WKContextCreate();
    Require(contextRef != nullptr);

    const void* mgrRef = WKContextGetGeolocationManager(contextRef);
    Require(mgrRef != nullptr);
    Require(WKContextGetGeolocationManager(contextRef) == mgrRef);
    RequireInvalidArgument([] { WKContextGetGeolocationManager(nullptr); });

    const auto* mgr = NKWebKit::Cast<NKWebKit::GeolocationManager>(mgrRef, "test");

    NKWebKit::WKGeolocationProviderBase provider{1, nullptr};
    WKGeolocationManagerSetProvider(mgrRef, &provider);
    Require(mgr->hasProvider);

    GuardedPages pages;
    const auto* guardProvider = reinterpret_cast<const NKWebKit::WKGeolocationProviderBase*>(pages.Guard());
    const auto* straddlingProvider = reinterpret_cast<const NKWebKit::WKGeolocationProviderBase*>(pages.Guard() - sizeof(std::uint32_t));
    errno = EAGAIN;
    RequireInvalidArgument([&] { WKGeolocationManagerSetProvider(mgrRef, guardProvider); });
    RequireInvalidArgument([&] { WKGeolocationManagerSetProvider(mgrRef, straddlingProvider); });
    Require(mgr->hasProvider && mgr->provider.version == 1 && mgr->provider.clientInfo == nullptr);

    auto pos = NKWebKit::Make<NKWebKit::GeolocationPosition>(
        0.0, 37.7749, -122.4194, 10.0,
        false, 0.0, false, 0.0, false, 0.0, false, 0.0, false, 0.0);
    const void* posRef = NKWebKit::ToRef(pos);

    WKGeolocationManagerProviderDidChangePosition(mgrRef, posRef);
    Require(mgr->lastPosition.Get() == pos.Get());
    Require(!mgr->hasError);

    RequireInvalidArgument([&] { WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage(mgrRef, posRef); });
    Require(!mgr->hasError && mgr->lastErrorMessage.empty());
    Require(errno == EAGAIN);

    RequireInvalidArgument([&] { WKGeolocationManagerProviderDidChangePosition(mgrRef, nullptr); });
    Require(mgr->lastPosition.Get() == pos.Get());
    Require(!mgr->hasError);

    WKGeolocationManagerProviderDidFailToDeterminePosition(mgrRef);
    Require(mgr->hasError);

    auto errStr = NKWebKit::String::FromUtf8("Position unavailable");
    const void* errRef = NKWebKit::ToRef(errStr);
    WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage(mgrRef, errRef);
    Require(mgr->hasError);
    Require(!mgr->lastErrorMessage.empty());

    RequireInvalidArgument([&] { WKGeolocationManagerProviderDidChangePosition(mgrRef, nullptr); });
    Require(mgr->lastPosition.Get() == pos.Get());
    Require(mgr->hasError);
    Require(!mgr->lastErrorMessage.empty());

    WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage(mgrRef, nullptr);

    WKGeolocationManagerSetProvider(mgrRef, nullptr);
    Require(!mgr->hasProvider);

    RequireInvalidArgument([] { WKGeolocationManagerSetProvider(nullptr, nullptr); });
    RequireInvalidArgument([&] { WKGeolocationManagerProviderDidChangePosition(nullptr, posRef); });
    RequireInvalidArgument([] { WKGeolocationManagerProviderDidFailToDeterminePosition(nullptr); });
    RequireInvalidArgument([] { WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage(nullptr, nullptr); });

    WKRelease(errRef);
    WKRelease(posRef);
    WKRelease(contextRef);
    return 0;
}
