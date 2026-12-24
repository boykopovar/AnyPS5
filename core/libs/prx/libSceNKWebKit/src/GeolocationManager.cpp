#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool CopyInProvider(const NKWebKit::WKGeolocationProviderBase* source, NKWebKit::WKGeolocationProviderBase& out) {
    if (!source) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    if (sizeof(out) - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(out));
    return GuestReadable_nid_no_patch(source, sizeof(out)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(out));
}

}

extern "C" {

const void* APS5_VABI WKContextGetGeolocationManager(const void* contextRef) {
    const auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    if (!pool->geolocationManager) {
        pool->geolocationManager = NKWebKit::Make<NKWebKit::GeolocationManager>();
    }
    return pool->geolocationManager.Get();
}

void APS5_VABI WKGeolocationManagerSetProvider(const void* managerRef, const NKWebKit::WKGeolocationProviderBase* provider) {
    auto* manager = NKWebKit::Cast<NKWebKit::GeolocationManager>(managerRef, __func__);
    if (provider) {
        NKWebKit::WKGeolocationProviderBase copy{};
        if (!CopyInProvider(provider, copy))
            throw std::invalid_argument("WKGeolocationManagerSetProvider: unreadable provider");
        manager->provider = copy;
        manager->hasProvider = true;
    } else {
        manager->provider = {0, nullptr};
        manager->hasProvider = false;
    }
}

void APS5_VABI WKGeolocationManagerProviderDidChangePosition(const void* managerRef, const void* positionRef) {
    auto* manager = NKWebKit::Cast<NKWebKit::GeolocationManager>(managerRef, __func__);
    auto* pos = NKWebKit::Cast<NKWebKit::GeolocationPosition>(positionRef, __func__);
    manager->lastPosition = NKWebKit::Retained<NKWebKit::Object>::Share(pos);
    manager->hasError = false;
    manager->lastErrorMessage.clear();
}

void APS5_VABI WKGeolocationManagerProviderDidFailToDeterminePosition(const void* managerRef) {
    auto* manager = NKWebKit::Cast<NKWebKit::GeolocationManager>(managerRef, __func__);
    manager->hasError = true;
    manager->lastErrorMessage.clear();
}

void APS5_VABI WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage(const void* managerRef, const void* errorMessageRef) {
    auto* manager = NKWebKit::Cast<NKWebKit::GeolocationManager>(managerRef, __func__);
    const NKWebKit::String* str = errorMessageRef ? NKWebKit::Cast<NKWebKit::String>(errorMessageRef, __func__) : nullptr;
    manager->hasError = true;
    if (str) {
        manager->lastErrorMessage = str->characters;
    } else {
        manager->lastErrorMessage.clear();
    }
}

}
