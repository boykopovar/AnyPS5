#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>

extern "C" {

const void* APS5_VABI WKBundleFrameCopyCounterValue(const void* frameRef, const void* nodeHandleRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    NKWebKit::Cast<NKWebKit::BundleNodeHandle>(nodeHandleRef, __func__);
    return frame->counterValue ? NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(frame->counterValue->characters))
                               : NKWebKit::ToRef(NKWebKit::String::FromUtf8(""));
}

const void* APS5_VABI WKBundleFrameCopyInnerText(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return frame->innerText ? NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(frame->innerText->characters))
                            : NKWebKit::ToRef(NKWebKit::String::FromUtf8(""));
}

const void* APS5_VABI WKBundleFrameCopyLayerTreeAsText(const void* frameRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    return frame->layerTreeAsText ? NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(frame->layerTreeAsText->characters))
                                  : NKWebKit::ToRef(NKWebKit::String::FromUtf8(""));
}

const void* APS5_VABI WKBundleFrameCopyMIMETypeForResourceWithURL(const void* frameRef, const void* urlRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    NKWebKit::Cast<NKWebKit::URL>(urlRef, __func__);
    return frame->mimeTypeForResource ? NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(frame->mimeTypeForResource->characters))
                                      : NKWebKit::ToRef(NKWebKit::String::FromUtf8(""));
}

const void* APS5_VABI WKBundleFrameCopySuggestedFilenameForResourceWithURL(const void* frameRef, const void* urlRef) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    NKWebKit::Cast<NKWebKit::URL>(urlRef, __func__);
    return frame->suggestedFilenameForResource
        ? NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(frame->suggestedFilenameForResource->characters))
        : NKWebKit::ToRef(NKWebKit::String::FromUtf8(""));
}

bool APS5_VABI WKBundleFrameGetDocumentBackgroundColor(const void* frameRef, double* red, double* green, double* blue, double* alpha) {
    const auto* frame = NKWebKit::Cast<NKWebKit::BundleFrame>(frameRef, __func__);
    if (!red || !green || !blue || !alpha) {
        throw std::invalid_argument(std::string(__func__) + ": null pointer argument");
    }
    double values[4];
    if (frame->hasDocumentBackgroundColor) {
        for (std::size_t index = 0; index < 4; ++index) values[index] = frame->documentBackgroundColor[index];
    } else {
        for (std::size_t index = 0; index < 4; ++index) values[index] = 1.0;
    }
    double* const outputs[4] = {red, green, blue, alpha};
    for (double* const output : outputs) {
        if (!GuestWritable_nid_no_patch(output, sizeof(double)))
            throw std::invalid_argument(std::string(__func__) + ": unwritable pointer argument");
    }
    for (std::size_t index = 0; index < 4; ++index) {
        const int savedErrno = errno;
        const GuestArena::HostWrite write(outputs[index], sizeof(double));
        const bool written = write.Open() && GuestCopyOut_nid_no_patch(outputs[index], &values[index], sizeof(double));
        errno = savedErrno;
        if (!written) throw std::invalid_argument(std::string(__func__) + ": unwritable pointer argument");
    }
    return frame->hasDocumentBackgroundColor;
}

}
