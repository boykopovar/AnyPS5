#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

extern "C" {

NKWebKit::RectValue APS5_VABI WKBundleNodeHandleGetElementBounds(const void* nodeHandleRef) {
    const auto* handle = NKWebKit::Cast<NKWebKit::BundleNodeHandle>(nodeHandleRef, __func__);
    return handle->elementBounds;
}

NKWebKit::RectValue APS5_VABI WKBundleNodeHandleGetHTMLInputElementAutoFillButtonBounds(const void* nodeHandleRef) {
    (void)nodeHandleRef;
    return {{0.0, 0.0}, {0.0, 0.0}};
}

NKWebKit::RectValue APS5_VABI WKBundleNodeHandleGetRenderRect(const void* nodeHandleRef, bool* isReplaced) {
    (void)nodeHandleRef;
    (void)isReplaced;
    return {{0.0, 0.0}, {0.0, 0.0}};
}

}
