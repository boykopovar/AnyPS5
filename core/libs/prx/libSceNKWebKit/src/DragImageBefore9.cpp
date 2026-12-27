#include "prx/libSceNKWebKit/src/DragImageBefore9.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramColor.hpp"

#include <algorithm>
#include <new>
#include <type_traits>
#include <utility>

namespace NKWebKit::WebCoreAbi {
namespace {

using WtfAbi::Vector;

Image* Retained(Image* image) {
    if (image) {
        image->refCount.fetch_add(1, std::memory_order_relaxed);
    }
    return image;
}

template<typename T>
void AssignVector(Vector<T>& to, const Vector<T>& from) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (from.size > to.capacity) {
        to.clear();
        Vector<T> reserved(from.size);
        to.swap(reserved);
    }
    std::copy_n(from.buffer, from.size, to.buffer);
    to.size = from.size;
}

template<typename TData>
void AssignIndicatorData(TData& to, const TData& from) {
    to.selectionRectInRootViewCoordinates = from.selectionRectInRootViewCoordinates;
    to.textBoundingRectInRootViewCoordinates = from.textBoundingRectInRootViewCoordinates;
    to.contentImageWithoutSelectionRectInRootViewCoordinates = from.contentImageWithoutSelectionRectInRootViewCoordinates;
    AssignVector(to.textRectsInBoundingRectCoordinates, from.textRectsInBoundingRectCoordinates);
    to.contentImageScaleFactor = from.contentImageScaleFactor;
    _ZN7WebCore5ColoraSERKS0_(&to.estimatedBackgroundColor, from.estimatedBackgroundColor);
    to.presentationTransition = from.presentationTransition;
    to.options = from.options;
}

template<typename TData>
void ConstructIndicatorData(TData& to, const TData& from) {
    new (&to) TData();
    to.estimatedBackgroundColor = WebCore::InvalidColor();
    if constexpr (std::is_same_v<TData, TextIndicatorData>) {
        auto& rects = to.textRectsInBoundingRectCoordinates;
        rects = std::remove_reference_t<decltype(rects)>(from.textRectsInBoundingRectCoordinates.capacity);
    }
    AssignIndicatorData(to, from);
    to.contentImageWithHighlight.ptr = Retained(from.contentImageWithHighlight.ptr);
    to.contentImageWithoutSelection.ptr = Retained(from.contentImageWithoutSelection.ptr);
    to.contentImage.ptr = Retained(from.contentImage.ptr);
}

template<typename TData>
void DestroyIndicatorData(TData& data) {
    data.textRectsInBoundingRectCoordinates.clear();
    WebCore::Deref(data.estimatedBackgroundColor);
}

template<typename TOptional>
void AssignOptional(TOptional& to, const TOptional& from, auto construct, auto assign, auto destroy) {
    if (from.engaged) {
        (to.engaged ? assign : construct)(to.value, from.value);
    } else if (to.engaged) {
        destroy(to.value);
    }
    to.engaged = from.engaged;
}

template<typename TImage>
void CopyContents(TImage& to, const TImage& from) {
    using Data = decltype(to.m_indicatorData.value);
    using VisiblePath = decltype(to.m_visiblePath.value);
    AssignOptional(to.m_indicatorData, from.m_indicatorData, ConstructIndicatorData<Data>, AssignIndicatorData<Data>, DestroyIndicatorData<Data>);
    AssignOptional(to.m_visiblePath, from.m_visiblePath, ConstructPath<VisiblePath>, AssignPath<VisiblePath>, DestroyPath<VisiblePath>);
}

}  // namespace

template<typename TImage>
void ConstructDragImage(TImage& self, TImage& other) {
    new (&self) TImage();
    self.m_dragImageRef.ptr = std::exchange(other.m_dragImageRef.ptr, nullptr);
    CopyContents(self, other);
}

template<typename TImage>
void AssignDragImage(TImage& self, TImage& other) {
    CairoSurface* const surface = std::exchange(other.m_dragImageRef.ptr, nullptr);
    if (CairoSurface* const previous = std::exchange(self.m_dragImageRef.ptr, surface)) CairoSurfaceDestroy_nid_no_patch(previous);
    CopyContents(self, other);
}

template<typename TImage>
void DestroyDragImage(TImage& self) {
    if (std::exchange(self.m_visiblePath.engaged, false)) DestroyPath(self.m_visiblePath.value);
    if (std::exchange(self.m_indicatorData.engaged, false)) DestroyIndicatorData(self.m_indicatorData.value);
    if (CairoSurface* const surface = std::exchange(self.m_dragImageRef.ptr, nullptr)) CairoSurfaceDestroy_nid_no_patch(surface);
}

template void ConstructDragImage(DragImage610& self, DragImage610& other);
template void ConstructDragImage(DragImage613& self, DragImage613& other);
template void AssignDragImage(DragImage610& self, DragImage610& other);
template void AssignDragImage(DragImage613& self, DragImage613& other);
template void DestroyDragImage(DragImage610& self);
template void DestroyDragImage(DragImage613& self);

}  // namespace NKWebKit::WebCoreAbi
