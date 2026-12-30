#include "prx/libSceNKWebKit/include/UserAgentExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PasteboardModel.hpp"

namespace {

const void* CopyStandardUserAgent(const std::optional<std::u16string>& applicationName) {
    const auto name = NKWebKit::WebCoreAbi::CreateGuestString(applicationName.value_or(std::u16string()));
    const NKWebKit::WtfAbi::String version;
    const auto userAgent = _ZN7WebCore17standardUserAgentERKN3WTF6StringES3_(&name, &version);
    return NKWebKit::ToCopiedStringRef(NKWebKit::WebCoreAbi::CopyGuestString(userAgent));
}

}  // namespace

extern "C" {

const void* APS5_VABI WKPageCopyUserAgent(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (page->customUserAgent && !page->customUserAgent->empty()) return NKWebKit::ToCopiedStringRef(page->customUserAgent);
    return CopyStandardUserAgent(page->applicationNameForUserAgent);
}

const void* APS5_VABI WKPageCopyStandardUserAgentWithApplicationName(const void* applicationName) {
    return CopyStandardUserAgent(NKWebKit::OptionalString(applicationName, __func__));
}

}
