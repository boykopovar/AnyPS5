#include "prx/libSceNKWebKit/src/FrameHandle.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"

extern "C" {

std::uint64_t APS5_VABI WKFrameHandleGetFrameID(const void* frameHandleRef) {
    return NKWebKit::Cast<NKWebKit::FrameHandle>(frameHandleRef, __func__)->frameID;
}

const void* APS5_VABI WKPageLookUpFrameFromHandle(const void* pageRef, const void* frameHandleRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const auto* handle = NKWebKit::Cast<NKWebKit::FrameHandle>(frameHandleRef, __func__);
    return page->mainFrame && page->mainFrame->frameID == handle->frameID ? page->mainFrame.Get() : nullptr;
}

const void* APS5_VABI WKFrameInfoCreateFrameHandleRef(const void* frameInfoRef) {
    const auto* info = NKWebKit::Cast<NKWebKit::FrameInfo>(frameInfoRef, __func__);
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::FrameHandle>(info->frameID));
}

}
