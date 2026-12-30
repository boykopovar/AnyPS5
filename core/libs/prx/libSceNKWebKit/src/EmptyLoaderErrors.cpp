#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/EmptyLoaderErrorExports.hpp"
#include "prx/libSceNKWebKit/src/ResourceErrorLayout.hpp"

using NKWebKit::WebCoreAbi::ResourceErrorType;

namespace {

void* EmptyError(void* result, ResourceErrorType type = ResourceErrorType::Null) {
    return NKWebKit::NetworkAbi::ConstructProgramError(result, [=](auto& error) { error.type = type; });
}

}  // namespace

extern "C" {

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient12blockedErrorERKNS_15ResourceRequestE(void* result, const void*, const void*) {
    return EmptyError(result);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient14cancelledErrorERKNS_15ResourceRequestE(void* result, const void*, const void*) {
    return EmptyError(result, ResourceErrorType::Cancellation);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient18cannotShowURLErrorERKNS_15ResourceRequestE(void* result, const void*, const void*) {
    return EmptyError(result);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient21fileDoesNotExistErrorERKNS_16ResourceResponseE(void* result, const void*, const void*) {
    return EmptyError(result);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient23cannotShowMIMETypeErrorERKNS_16ResourceResponseE(void* result, const void*, const void*) {
    return EmptyError(result);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient25pluginWillHandleLoadErrorERKNS_16ResourceResponseE(void* result, const void*, const void*) {
    return EmptyError(result);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient28blockedByContentBlockerErrorERKNS_15ResourceRequestE(void* result, const void*, const void*) {
    return EmptyError(result);
}

void* APS5_VABI _ZNK7WebCore22EmptyFrameLoaderClient31interruptedForPolicyChangeErrorERKNS_15ResourceRequestE(void* result, const void*, const void*) {
    return EmptyError(result);
}

}
