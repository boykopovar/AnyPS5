#include "prx/libSceNKWebKit/include/JscExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Jsc.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <utility>
#include <vector>

namespace {

std::vector<std::uint8_t> UnsharedBytes(const NKWebKit::OpaqueJSContext* context, NKWebKit::OpaqueJSValue* array, const char* function) {
    JSValue buffer = JS_GetTypedArrayBuffer(context->qctx, array->qval, nullptr, nullptr, nullptr);
    if (JS_IsException(buffer)) {
        JS_FreeValue(context->qctx, JS_GetException(context->qctx));
        return {};
    }
    const bool shared = !JS_IsArrayBuffer(buffer);
    JS_FreeValue(context->qctx, buffer);
    if (shared) GuestFault_nid_no_patch(function);
    const std::size_t length = JSObjectGetTypedArrayByteLength(context, array, nullptr);
    if (!length) return {};
    const auto* bytes = static_cast<const std::uint8_t*>(JSObjectGetTypedArrayBytesPtr(context, array, nullptr)) + JSObjectGetTypedArrayByteOffset(context, array, nullptr);
    return {bytes, bytes + length};
}

}  // namespace

extern "C" {

const void* APS5_VABI WKBundleCreateWKDataFromUInt8Array(const void* bundleRef, const void* contextRef, const void* dataRef) {
    NKWebKit::Cast<NKWebKit::Bundle>(bundleRef, __func__);
    const auto* context = static_cast<const NKWebKit::OpaqueJSContext*>(contextRef);
    auto* value = static_cast<NKWebKit::OpaqueJSValue*>(const_cast<void*>(dataRef));
    if (!context || JSValueGetTypedArrayType(context, value, nullptr) != NKWebKit::kJSTypedArrayTypeUint8Array) GuestFault_nid_no_patch(__func__);
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Data>(UnsharedBytes(context, value, __func__)));
}

void APS5_VABI WKBundleGarbageCollectJavaScriptObjects(const void* bundleRef) {
    JSGarbageCollect(NKWebKit::Cast<NKWebKit::Bundle>(bundleRef, __func__)->context);
}

void APS5_VABI WKBundleGarbageCollectJavaScriptObjectsOnAlternateThreadForDebugging(const void* bundleRef, bool waitUntilDone) {
    (void)waitUntilDone;
    JSGarbageCollect(NKWebKit::Cast<NKWebKit::Bundle>(bundleRef, __func__)->context);
}

const void* APS5_VABI WKBundleNodeHandleCreate(const void* contextRef, const void* objectRef) {
    (void)contextRef;
    if (!objectRef) GuestFault_nid_no_patch(__func__);
    return nullptr;
}

}
