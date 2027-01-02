#pragma once

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/WtfRefPtr.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::WebCoreAbi {

struct Image;

struct ImageVtable {
    const void* destroy;
    void (APS5_VABI* destroyAndFree)(Image* self);
};

struct Image {
    const ImageVtable* vtable;
    std::atomic<std::uint32_t> refCount;
};

static_assert(offsetof(ImageVtable, destroyAndFree) == 8);
static_assert(offsetof(Image, refCount) == 8);

inline Image* Retained(Image* image) {
    if (image) image->refCount.fetch_add(1, std::memory_order_relaxed);
    return image;
}

inline void Replace(WtfAbi::RefPtr<Image>& reference, Image* image) {
    Image* const previous = std::exchange(reference.ptr, image);
    if (!previous || previous->refCount.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    previous->refCount.store(1, std::memory_order_relaxed);
    previous->vtable->destroyAndFree(previous);
}

inline bool IsReleasable(const WtfAbi::RefPtr<Image>& reference) {
    Image* const image = reference.ptr;
    if (!image) return true;
    return reinterpret_cast<std::uintptr_t>(image) % alignof(Image) == 0 && IsWritableGuest(image, sizeof(Image)) && GuestReadable_nid_no_patch(image->vtable, sizeof(ImageVtable));
}

template<typename TData>
bool HoldsReleasableImages(const TData& data) {
    return IsReleasable(data.contentImageWithHighlight) && IsReleasable(data.contentImageWithoutSelection) && IsReleasable(data.contentImage);
}

template<typename TData>
void ReleaseImages(TData& data) {
    Replace(data.contentImage, nullptr);
    Replace(data.contentImageWithoutSelection, nullptr);
    Replace(data.contentImageWithHighlight, nullptr);
}

}  // namespace NKWebKit::WebCoreAbi
