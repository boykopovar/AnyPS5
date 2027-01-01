#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

extern "C" {

bool APS5_VABI WKBundlePageCanShowMIMEType(const void* pageRef, const void* mimeTypeRef) {
    NKWebKit::Cast<NKWebKit::BundlePage>(pageRef, __func__);
    const auto* text = NKWebKit::Cast<NKWebKit::String>(mimeTypeRef, __func__);
    if (!text || text->null || text->characters.empty()) {
        return false;
    }
    NKWebKit::WtfAbi::String wtfMime;
    _ZN3WTF6StringC1EPKDsj(&wtfMime, text->characters.data(), static_cast<unsigned>(text->characters.size()));
    return _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(wtfMime);
}

bool APS5_VABI WKBundlePageCanHandleRequest(const void* requestRef) {
    const auto* request = NKWebKit::CastOrNull<NKWebKit::URLRequest>(requestRef, __func__);
    if (!request || !request->url) return false;
    const auto schemeRef = NKWebKit::Retained<NKWebKit::Object>::Adopt(static_cast<NKWebKit::Object*>(const_cast<void*>(WKURLCopyScheme(request->url.Get()))));
    const auto& scheme = NKWebKit::Cast<NKWebKit::String>(schemeRef.Get(), __func__)->characters;
    NKWebKit::WtfAbi::String wtfScheme;
    _ZN3WTF6StringC1EPKDsj(&wtfScheme, scheme.data(), static_cast<unsigned>(scheme.size()));
    return _ZN7WebCore20LegacySchemeRegistry34shouldLoadURLSchemeAsEmptyDocumentERKN3WTF6StringE(wtfScheme) || scheme == u"blob";
}

}
