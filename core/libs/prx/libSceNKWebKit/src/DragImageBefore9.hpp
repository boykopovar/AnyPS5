#pragma once

#include "prx/libSceNKWebKit/src/DragImageAbi.hpp"
#include "prx/libSceNKWebKit/src/PathAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct Image {
    const void* vtable;
    std::atomic<std::uint32_t> refCount;
};

static_assert(offsetof(Image, refCount) == 8);

struct TextIndicatorData613 {
    WebCore::FloatRect613 selectionRectInRootViewCoordinates;
    WebCore::FloatRect613 textBoundingRectInRootViewCoordinates;
    WebCore::FloatRect613 contentImageWithoutSelectionRectInRootViewCoordinates;
    WtfAbi::Vector<WebCore::FloatRect613> textRectsInBoundingRectCoordinates;
    float contentImageScaleFactor{1.0f};
    WtfAbi::RefPtr<Image> contentImageWithHighlight;
    WtfAbi::RefPtr<Image> contentImageWithoutSelection;
    WtfAbi::RefPtr<Image> contentImage;
    WebCore::Color estimatedBackgroundColor;
    TextIndicatorPresentationTransition presentationTransition{TextIndicatorPresentationTransition::None};
    OptionSetTextIndicatorOption options;
};

template<typename T>
struct FlagFirstOptional {
    bool engaged{false};
    T value;
};

struct DragImage610 {
    WtfAbi::RefPtr<CairoSurface> m_dragImageRef;
    FlagFirstOptional<TextIndicatorData> m_indicatorData;
    FlagFirstOptional<Path610> m_visiblePath;
};

struct DragImage613 {
    WtfAbi::RefPtr<CairoSurface> m_dragImageRef;
    Optional<TextIndicatorData613> m_indicatorData;
    Optional<Path> m_visiblePath;
};

static_assert(sizeof(DragImage610) == 168);
static_assert(offsetof(DragImage610, m_dragImageRef) == 0);
static_assert(offsetof(DragImage610, m_indicatorData) == 8);
static_assert(offsetof(FlagFirstOptional<TextIndicatorData>, value) == 8);
static_assert(offsetof(DragImage610, m_visiblePath) == 128);
static_assert(offsetof(FlagFirstOptional<Path610>, value) == 8);
static_assert(std::is_standard_layout_v<DragImage610>);
static_assert(sizeof(TextIndicatorData613) == 128);
static_assert(offsetof(TextIndicatorData613, textRectsInBoundingRectCoordinates) == 64);
static_assert(offsetof(TextIndicatorData613, contentImageScaleFactor) == 80);
static_assert(offsetof(TextIndicatorData613, contentImageWithHighlight) == 88);
static_assert(offsetof(TextIndicatorData613, contentImageWithoutSelection) == 96);
static_assert(offsetof(TextIndicatorData613, contentImage) == 104);
static_assert(offsetof(TextIndicatorData613, estimatedBackgroundColor) == 112);
static_assert(offsetof(TextIndicatorData613, presentationTransition) == 120);
static_assert(offsetof(TextIndicatorData613, options) == 122);
static_assert(sizeof(Optional<TextIndicatorData613>) == 136);
static_assert(offsetof(Optional<TextIndicatorData613>, engaged) == 128);
static_assert(sizeof(Optional<Path>) == 40);
static_assert(offsetof(Optional<Path>, engaged) == 32);
static_assert(sizeof(DragImage613) == 184);
static_assert(offsetof(DragImage613, m_dragImageRef) == 0);
static_assert(offsetof(DragImage613, m_indicatorData) == 8);
static_assert(offsetof(DragImage613, m_visiblePath) == 144);
static_assert(std::is_standard_layout_v<DragImage613>);

template<typename TImage>
void ConstructDragImage(TImage& self, TImage& other);
template<typename TImage>
void AssignDragImage(TImage& self, TImage& other);
template<typename TImage>
void DestroyDragImage(TImage& self);

}  // namespace NKWebKit::WebCoreAbi
