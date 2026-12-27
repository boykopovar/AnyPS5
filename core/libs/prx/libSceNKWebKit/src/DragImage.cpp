#include "prx/libcairo/include/Surface.hpp"
#include "prx/libSceNKWebKit/include/DragImageExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/src/DragImageBefore9.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramColor.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::WebCoreAbi::DragImage;
using NKWebKit::WebCoreAbi::DragImage610;
using NKWebKit::WebCoreAbi::DragImage613;
using NKWebKit::WebCoreAbi::Optional;
using Path = NKWebKit::WebCoreAbi::DragImagePath;
using NKWebKit::WebCoreAbi::TextIndicatorData;

DragImage* Checked(DragImage* self, const char* operation) {
    if (!self) throw std::invalid_argument(std::string("WebCore::DragImage::") + operation + ": null this");
    return self;
}

DragImage& Source(DragImage* other, const char* operation) {
    if (!other) throw std::invalid_argument(std::string("WebCore::DragImage::") + operation + ": null source");
    return *other;
}

template<typename TData>
bool IndicatorDataDestructible(const TData& data) {
    return !data.contentImageWithHighlight.ptr && !data.contentImageWithoutSelection.ptr && !data.contentImage.ptr
        && WebCore::IsReleasable(data.estimatedBackgroundColor);
}

void RequireComparable(const WebCore::Color& target, const WebCore::Color& source, const char* function) {
    if (!WebCore::IsOutOfLine(target) || !WebCore::IsOutOfLine(source)) return;
    static_cast<void>(WebCore::ReadStored(target, function));
    static_cast<void>(WebCore::ReadStored(source, function));
}

template<typename TPath>
bool PathDestructible(const TPath& path) {
    if constexpr (std::is_same_v<TPath, Path>) return path.index != 2 || path.impl == nullptr;
    return true;
}

template<typename TImage>
void RequireDestructible(const TImage& image, const char* function) {
    if (image.m_indicatorData.engaged && !IndicatorDataDestructible(image.m_indicatorData.value)) NotImplemented_nid_no_patch(function);
    if (image.m_visiblePath.engaged && !PathDestructible(image.m_visiblePath.value)) NotImplemented_nid_no_patch(function);
}

void AdoptIndicatorData(TextIndicatorData& to, TextIndicatorData& from) {
    to.selectionRectInRootViewCoordinates = from.selectionRectInRootViewCoordinates;
    to.textBoundingRectInRootViewCoordinates = from.textBoundingRectInRootViewCoordinates;
    to.contentImageWithoutSelectionRectInRootViewCoordinates = from.contentImageWithoutSelectionRectInRootViewCoordinates;
    to.textRectsInBoundingRectCoordinates.buffer = std::exchange(from.textRectsInBoundingRectCoordinates.buffer, nullptr);
    to.textRectsInBoundingRectCoordinates.capacity = std::exchange(from.textRectsInBoundingRectCoordinates.capacity, 0);
    to.textRectsInBoundingRectCoordinates.size = std::exchange(from.textRectsInBoundingRectCoordinates.size, 0);
    to.contentImageScaleFactor = from.contentImageScaleFactor;
    to.contentImageWithHighlight.ptr = std::exchange(from.contentImageWithHighlight.ptr, nullptr);
    to.contentImageWithoutSelection.ptr = std::exchange(from.contentImageWithoutSelection.ptr, nullptr);
    to.contentImage.ptr = std::exchange(from.contentImage.ptr, nullptr);
    _ZN7WebCore5ColoraSEOS0_(&to.estimatedBackgroundColor, std::move(from.estimatedBackgroundColor));
    to.presentationTransition = from.presentationTransition;
    to.options = from.options;
}

void AssignIndicatorData(TextIndicatorData& to, TextIndicatorData& from) {
    _ZN3WTF8fastFreeEPv(to.textRectsInBoundingRectCoordinates.buffer);
    AdoptIndicatorData(to, from);
}

void DestroyIndicatorData(TextIndicatorData& data) {
    data.textRectsInBoundingRectCoordinates.clear();
    WebCore::Deref(data.estimatedBackgroundColor);
}

void ConstructOptionalIndicator(Optional<TextIndicatorData>& to, Optional<TextIndicatorData>& from) {
    std::memset(&to.engaged, 0, sizeof(Optional<TextIndicatorData>) - offsetof(Optional<TextIndicatorData>, engaged));
    if (from.engaged) {
        to.value.estimatedBackgroundColor = WebCore::InvalidColor();
        AdoptIndicatorData(to.value, from.value);
        to.engaged = true;
    }
}

void AssignOptionalIndicator(Optional<TextIndicatorData>& to, Optional<TextIndicatorData>& from) {
    if (to.engaged == from.engaged) {
        if (to.engaged) AssignIndicatorData(to.value, from.value);
    } else if (from.engaged) {
        ConstructOptionalIndicator(to, from);
    } else {
        to.engaged = false;
        DestroyIndicatorData(to.value);
    }
}

void ConstructOptionalPath(Optional<Path>& to, Optional<Path>& from) {
    std::memset(&to.engaged, 0, sizeof(Optional<Path>) - offsetof(Optional<Path>, engaged));
    if (from.engaged) {
        if (from.value.index == 2) {
            to.value.impl = std::exchange(from.value.impl, nullptr);
        } else if (from.value.index == 1) {
            to.value.segment = from.value.segment;
        }
        to.value.index = from.value.index;
        to.engaged = true;
    }
}

void AssignOptionalPath(Optional<Path>& to, Optional<Path>& from) {
    if (to.engaged == from.engaged) {
        if (!to.engaged) {
            return;
        }
        if (to.value.index == from.value.index) {
            if (from.value.index == 1) {
                to.value.segment = from.value.segment;
            } else if (from.value.index == 2) {
                to.value.impl = std::exchange(from.value.impl, nullptr);
            }
            return;
        }
        ConstructOptionalPath(to, from);
        return;
    }
    if (from.engaged) {
        ConstructOptionalPath(to, from);
    } else {
        to.engaged = false;
    }
}

void ConstructDefault(DragImage* self, const char* function) {
    auto* image = Checked(self, "DragImage");
    NKWebKit::RequireWebKitFrom610(function);
    NKWebKit::WithProgramLayout<DragImage610, DragImage613, DragImage>([&]<typename TImage>(std::type_identity<TImage>) {
        new (&NKWebKit::CheckedGuest(reinterpret_cast<TImage*>(image), function)) TImage();
    });
}

void MoveInto(DragImage& target, DragImage& source) {
    new (&target) DragImage();
    target.m_dragImageRef.ptr = std::exchange(source.m_dragImageRef.ptr, nullptr);
    ConstructOptionalIndicator(target.m_indicatorData, source.m_indicatorData);
    ConstructOptionalPath(target.m_visiblePath, source.m_visiblePath);
}

void MoveConstruct(DragImage* self, DragImage* other, const char* function) {
    auto* target = Checked(self, "DragImage");
    auto& source = Source(other, "DragImage");
    NKWebKit::RequireWebKitFrom610(function);
    NKWebKit::WithProgramLayout<DragImage610, DragImage613, DragImage>([&]<typename TImage>(std::type_identity<TImage>) {
        auto& to = NKWebKit::CheckedGuest(reinterpret_cast<TImage*>(target), function);
        auto& from = NKWebKit::CheckedGuest(reinterpret_cast<TImage*>(&source), function);
        if constexpr (std::is_same_v<TImage, DragImage>) {
            MoveInto(to, from);
        } else {
            const auto& indicator = from.m_indicatorData;
            if (indicator.engaged && !WebCore::IsReleasable(indicator.value.estimatedBackgroundColor)) GuestFault_nid_no_patch(function);
            ConstructDragImage(to, from);
        }
    });
}

void DestroyDragImage(DragImage& image) {
    if (image.m_visiblePath.engaged) {
        image.m_visiblePath.engaged = false;
    }
    if (image.m_indicatorData.engaged) {
        image.m_indicatorData.engaged = false;
        DestroyIndicatorData(image.m_indicatorData.value);
    }
    if (image.m_dragImageRef.ptr) {
        CairoSurfaceDestroy_nid_no_patch(image.m_dragImageRef.ptr);
        image.m_dragImageRef.ptr = nullptr;
    }
}

void Destroy(DragImage* self, const char* function) {
    auto* image = Checked(self, "~DragImage");
    NKWebKit::RequireWebKitFrom610(function);
    NKWebKit::WithProgramLayout<DragImage610, DragImage613, DragImage>([&]<typename TImage>(std::type_identity<TImage>) {
        auto& stored = NKWebKit::CheckedGuest(reinterpret_cast<TImage*>(image), function);
        RequireDestructible(stored, function);
        DestroyDragImage(stored);
    });
}

void AssignDragImage(DragImage& target, DragImage& source) {
    auto* adopted = std::exchange(source.m_dragImageRef.ptr, nullptr);
    if (auto* previous = std::exchange(target.m_dragImageRef.ptr, adopted)) {
        CairoSurfaceDestroy_nid_no_patch(previous);
    }
    AssignOptionalIndicator(target.m_indicatorData, source.m_indicatorData);
    AssignOptionalPath(target.m_visiblePath, source.m_visiblePath);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore9DragImageC1EOS0_(DragImage* self, DragImage* other) {
    MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore9DragImageC1Ev(DragImage* self) {
    ConstructDefault(self, __func__);
}

void APS5_VABI _ZN7WebCore9DragImageC2EOS0_(DragImage* self, DragImage* other) {
    MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore9DragImageC2Ev(DragImage* self) {
    ConstructDefault(self, __func__);
}

void APS5_VABI _ZN7WebCore9DragImageD1Ev(DragImage* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN7WebCore9DragImageD2Ev(DragImage* self) {
    Destroy(self, __func__);
}

DragImage& APS5_VABI _ZN7WebCore9DragImageaSEOS0_(DragImage* self, DragImage* other) {
    auto& target = *Checked(self, "operator=");
    auto& source = Source(other, "operator=");
    if (&target == &source) {
        return target;
    }
    const char* const function = __func__;
    NKWebKit::RequireWebKitFrom610(function);
    NKWebKit::WithProgramLayout<DragImage610, DragImage613, DragImage>([&]<typename TImage>(std::type_identity<TImage>) {
        auto& to = NKWebKit::CheckedGuest(reinterpret_cast<TImage*>(&target), function);
        auto& from = NKWebKit::CheckedGuest(reinterpret_cast<TImage*>(&source), function);
        RequireDestructible(to, function);
        if constexpr (!std::is_same_v<TImage, DragImage>) RequireDestructible(from, function);
        if (to.m_indicatorData.engaged && from.m_indicatorData.engaged) {
            RequireComparable(to.m_indicatorData.value.estimatedBackgroundColor, from.m_indicatorData.value.estimatedBackgroundColor, function);
        }
        AssignDragImage(to, from);
    });
    return target;
}

}
