#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"

extern "C" {
const void* APS5_VABI WKErrorCopyWKErrorDomain() {
    return NKWebKit::ToRef(NKWebKit::String::FromUtf8("WebKitErrorDomain"));
}

const void* APS5_VABI WKErrorCopyDomain(const void* errorRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(NKWebKit::Cast<NKWebKit::Error>(errorRef, __func__)->domain));
}

const void* APS5_VABI WKErrorCopyFailingURL(const void* errorRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::URL>(NKWebKit::Cast<NKWebKit::Error>(errorRef, __func__)->failingURL));
}

const void* APS5_VABI WKErrorCopyLocalizedDescription(const void* errorRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(NKWebKit::Cast<NKWebKit::Error>(errorRef, __func__)->description));
}

std::int32_t APS5_VABI WKErrorGetErrorCode(const void* errorRef) {
    return NKWebKit::Cast<NKWebKit::Error>(errorRef, __func__)->code;
}

}
