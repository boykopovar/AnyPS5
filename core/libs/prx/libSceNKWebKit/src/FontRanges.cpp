#include "prx/libSceNKWebKit/include/FontRangesExports.hpp"

#include <cstddef>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::ExternalResourceDownloadPolicy;
using NKWebKit::WebCoreAbi::FontAccessor;
using NKWebKit::WebCoreAbi::FontRanges;

constexpr std::size_t FontAccessorFontSlot = 2;

using FontAccessorFontFunction = const WebCore::Font* (APS5_VABI*)(const FontAccessor*, ExternalResourceDownloadPolicy);

}

extern "C" {

const WebCore::Font* APS5_VABI _ZNK7WebCore10FontRanges17fontForFirstRangeEv(const FontRanges* self) {
    if (!self) throw std::invalid_argument("null WebCore::FontRanges");
    if (!self->size || !self->buffer) throw std::out_of_range("empty WebCore::FontRanges");
    const FontAccessor* accessor = self->buffer[0].fontAccessor;
    if (!accessor) throw std::invalid_argument("null WebCore::FontAccessor");
    if (!accessor->vtable) throw std::invalid_argument("null WebCore::FontAccessor vtable");
    const auto fontFunction = reinterpret_cast<FontAccessorFontFunction>(const_cast<void*>(accessor->vtable[FontAccessorFontSlot]));
    if (!fontFunction) throw std::invalid_argument("null WebCore::FontAccessor::font");
    const WebCore::Font* font = fontFunction(accessor, ExternalResourceDownloadPolicy::Forbid);
    if (!font) throw std::runtime_error("null WebCore::Font from WebCore::FontRanges::fontForFirstRange");
    return font;
}

}
