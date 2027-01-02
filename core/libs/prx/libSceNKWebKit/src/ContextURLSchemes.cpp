#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/UrlSchemes.hpp"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace {

struct SharedSchemes {
    std::mutex mutex;
    NKWebKit::UrlSchemes schemes;
};

SharedSchemes& Shared() {
    static auto& shared = *new SharedSchemes;
    return shared;
}

void AddOnce(std::vector<std::string>& schemes, const std::string& scheme) {
    if (std::ranges::find(schemes, scheme) == schemes.end()) schemes.push_back(scheme);
}

void RegisterScheme(const void* contextRef, const void* urlSchemeRef, std::vector<std::string> NKWebKit::ProcessPool::*member, const char* func,
    std::vector<std::string> NKWebKit::UrlSchemes::*programMember = nullptr) {
    auto* context = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, func);
    const std::string scheme = NKWebKit::Cast<NKWebKit::String>(urlSchemeRef, func)->Utf8();
    AddOnce(context->*member, scheme);
    if (!programMember) return;
    auto& shared = Shared();
    const std::lock_guard lock(shared.mutex);
    AddOnce(shared.schemes.*programMember, scheme);
}

}  // namespace

NKWebKit::UrlSchemes NKWebKit::SchemesOfProgram() {
    auto& shared = Shared();
    const std::lock_guard lock(shared.mutex);
    return shared.schemes;
}

extern "C" {

void APS5_VABI WKContextRegisterURLSchemeAsBypassingContentSecurityPolicy(const void* contextRef, const void* urlSchemeRef) {
    RegisterScheme(contextRef, urlSchemeRef, &NKWebKit::ProcessPool::bypassingCSPSchemes, __func__, &NKWebKit::UrlSchemes::bypassingCSP);
}

void APS5_VABI WKContextRegisterURLSchemeAsCachePartitioned(const void* contextRef, const void* urlSchemeRef) {
    RegisterScheme(contextRef, urlSchemeRef, &NKWebKit::ProcessPool::cachePartitionedSchemes, __func__);
}

void APS5_VABI WKContextRegisterURLSchemeAsCanDisplayOnlyIfCanRequest(const void* contextRef, const void* urlSchemeRef) {
    RegisterScheme(contextRef, urlSchemeRef, &NKWebKit::ProcessPool::canDisplayOnlyIfCanRequestSchemes, __func__);
}

void APS5_VABI WKContextRegisterURLSchemeAsEmptyDocument(const void* contextRef, const void* urlSchemeRef) {
    RegisterScheme(contextRef, urlSchemeRef, &NKWebKit::ProcessPool::emptyDocumentSchemes, __func__);
}

void APS5_VABI WKContextRegisterURLSchemeAsSecure(const void* contextRef, const void* urlSchemeRef) {
    RegisterScheme(contextRef, urlSchemeRef, &NKWebKit::ProcessPool::secureSchemes, __func__, &NKWebKit::UrlSchemes::secure);
}

}
