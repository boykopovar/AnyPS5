#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/IndicatorImage.hpp"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

class CountedImage {
public:
    using Image = NKWebKit::WebCoreAbi::Image;

    explicit CountedImage(std::uint32_t references) : m_image{&Table, references} {}

    Image* Get() { return &m_image; }
    std::uint32_t References() const { return m_image.refCount; }

    static bool WereDestroyed(std::initializer_list<const Image*> expected) { return std::ranges::equal(std::exchange(destroyed, {}), expected); }

private:
    static void APS5_VABI DestroyAndFree(Image* self) {
        destroyed.push_back(self->refCount == 1 ? self : nullptr);
        self->refCount = 0;
    }

    static constexpr NKWebKit::WebCoreAbi::ImageVtable Table{nullptr, &DestroyAndFree};
    static inline std::vector<const Image*> destroyed;

    Image m_image;
};

template<typename TData>
void HoldImages(TData& data, CountedImage& withHighlight, CountedImage& withoutSelection, CountedImage& content) {
    data.contentImageWithHighlight.ptr = withHighlight.Get();
    data.contentImageWithoutSelection.ptr = withoutSelection.Get();
    data.contentImage.ptr = content.Get();
}

template<typename TData>
bool HoldsImages(const TData& data, const NKWebKit::WebCoreAbi::Image* withHighlight, const NKWebKit::WebCoreAbi::Image* withoutSelection, const NKWebKit::WebCoreAbi::Image* content) {
    return data.contentImageWithHighlight.ptr == withHighlight && data.contentImageWithoutSelection.ptr == withoutSelection && data.contentImage.ptr == content;
}
