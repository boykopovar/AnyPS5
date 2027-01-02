#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace {

constexpr std::uint32_t loadStateFinished = 2;

bool IsLoading(const NKWebKit::BundleFrame& frame) {
    return frame.loadState != loadStateFinished
        || std::any_of(frame.childFrames.begin(), frame.childFrames.end(), [](const auto& child) { return IsLoading(*child); });
}

}  // namespace

namespace NKWebKit {

BundleFrame::~BundleFrame() {
    for (const auto& child : childFrames) child->Detach();
}

void BundleFrame::Detach() {
    for (const auto& child : std::exchange(childFrames, {})) child->Detach();
    parentFrame = nullptr;
    page = nullptr;
    name.clear();
    loadState = loadStateFinished;
    pendingUnloadCount = 0;
    url = nullptr;
    provisionalURL = nullptr;
    securityOrigin = nullptr;
}

}  // namespace NKWebKit

extern "C" {

const void* APS5_VABI WKBundleFrameCopyChildFrames(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    std::vector<NKWebKit::Retained<NKWebKit::Object>> children;
    children.reserve(frame->childFrames.size());
    for (const auto& child : frame->childFrames) children.push_back(NKWebKit::Retained<NKWebKit::Object>::Share(child.Get()));
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Array>(std::move(children)));
}

const void* APS5_VABI WKBundleFrameCopyName(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(frame->name));
}

const void* APS5_VABI WKBundleFrameCopyProvisionalURL(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return frame->provisionalURL ? NKWebKit::ToRef(frame->provisionalURL) : nullptr;
}

const void* APS5_VABI WKBundleFrameCopySecurityOrigin(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return frame->securityOrigin ? NKWebKit::ToRef(frame->securityOrigin) : nullptr;
}

const void* APS5_VABI WKBundleFrameCopyURL(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return frame->url ? NKWebKit::ToRef(frame->url) : nullptr;
}

const void* APS5_VABI WKBundleFrameForJavaScriptContext(const void* contextRef) {
    if (!contextRef) GuestFault_nid_no_patch(__func__);
    return nullptr;
}

std::uint32_t APS5_VABI WKBundleFrameGetFrameLoadState(const void* frameRef) {
    return NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__)->loadState;
}

const void* APS5_VABI WKBundleFrameGetPage(const void* frameRef) {
    return NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__)->page;
}

const void* APS5_VABI WKBundleFrameGetParentFrame(const void* frameRef) {
    return NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__)->parentFrame;
}

std::uint32_t APS5_VABI WKBundleFrameGetPendingUnloadCount(const void* frameRef) {
    return NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__)->pendingUnloadCount;
}

bool APS5_VABI WKBundleFrameIsMainFrame(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return frame->page && !frame->parentFrame;
}

void APS5_VABI WKBundleFrameStopLoading(const void* frameRef) {
    if (IsLoading(*NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__))) NotImplemented_nid_no_patch(__func__);
}

}
