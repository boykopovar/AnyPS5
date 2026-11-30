// Derived from Source/WebCore/platform/graphics/texmap/TextureMapperLayer.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/platform/graphics/texmap/TextureMapperLayer.h@e12a212a531aeddc11259e8515671cf5188e038d
/*
 Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)

 This library is free software; you can redistribute it and/or
 modify it under the terms of the GNU Library General Public
 License as published by the Free Software Foundation; either
 version 2 of the License, or (at your option) any later version.

 This library is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 Library General Public License for more details.

 You should have received a copy of the GNU Library General Public License
 along with this library; see the file COPYING.LIB.  If not, write to
 the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 Boston, MA 02110-1301, USA.
 */

#include "WebKitMember.hpp"
#include "prx/libSceNKWebKit/include/TextureMapperLayerStateExports.hpp"

using namespace NKWebKit::WebKitMember;
using namespace NKWebKit::LayerGeometry;

namespace {

namespace LayerMember {
constexpr std::size_t currentFilters = 72, state = 96;
}
namespace StateMember {
constexpr std::size_t pos = LayerMember::state + 0, anchorPoint = LayerMember::state + 8, boundsOrigin = LayerMember::state + 20,
    size = LayerMember::state + 28, transform = LayerMember::state + 48, childrenTransform = LayerMember::state + 176,
    opacity = LayerMember::state + 304, contentsRect = LayerMember::state + 308, contentsTileSize = LayerMember::state + 328,
    contentsTilePhase = LayerMember::state + 340, contentsClippingRect = LayerMember::state + 352;
}
constexpr std::size_t FilterOperationsSize = LayerMember::currentFilters + offsetof(Vector, size);

template<typename T> void Assign(void* layer, std::size_t member, const T* value) {
    Store(layer, member, Load<T>(value, 0));
}

}

extern "C" {

void APS5_VABI _ZN7WebCore18TextureMapperLayer11setPositionERKNS_10FloatPointE(void* self, const FloatPoint* position) {
    Assign(self, StateMember::pos, position);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer15setBoundsOriginERKNS_10FloatPointE(void* self, const FloatPoint* boundsOrigin) {
    Assign(self, StateMember::boundsOrigin, boundsOrigin);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer7setSizeERKNS_9FloatSizeE(void* self, const FloatSize* size) {
    Assign(self, StateMember::size, size);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer14setAnchorPointERKNS_12FloatPoint3DE(void* self, const FloatPoint3D* anchorPoint) {
    Assign(self, StateMember::anchorPoint, anchorPoint);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer12setTransformERKNS_20TransformationMatrixE(void* self, const TransformationMatrix* transform) {
    Assign(self, StateMember::transform, transform);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer20setChildrenTransformERKNS_20TransformationMatrixE(void* self, const TransformationMatrix* transform) {
    Assign(self, StateMember::childrenTransform, transform);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer15setContentsRectERKNS_9FloatRectE(void* self, const FloatRect* contentsRect) {
    Assign(self, StateMember::contentsRect, contentsRect);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer19setContentsTileSizeERKNS_9FloatSizeE(void* self, const FloatSize* size) {
    Assign(self, StateMember::contentsTileSize, size);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer20setContentsTilePhaseERKNS_9FloatSizeE(void* self, const FloatSize* phase) {
    Assign(self, StateMember::contentsTilePhase, phase);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer23setContentsClippingRectERKNS_16FloatRoundedRectE(void* self, const FloatRoundedRect* rect) {
    Assign(self, StateMember::contentsClippingRect, rect);
}

void APS5_VABI _ZN7WebCore18TextureMapperLayer10setOpacityEf(void* self, float opacity) {
    Store(self, StateMember::opacity, opacity);
}

float APS5_VABI _ZNK7WebCore18TextureMapperLayer7opacityEv(const void* self) {
    return Load<float>(self, StateMember::opacity);
}

bool APS5_VABI _ZNK7WebCore18TextureMapperLayer10hasFiltersEv(const void* self) {
    return Load<std::uint32_t>(self, FilterOperationsSize) != 0;
}

FloatRect APS5_VABI _ZNK7WebCore18TextureMapperLayer9layerRectEv(const void* self) {
    return FloatRect{FloatPoint{0, 0}, Load<FloatSize>(self, StateMember::size)};
}

TransformationMatrix APS5_VABI _ZNK7WebCore18TextureMapperLayer9transformEv(const void* self) {
    return Load<TransformationMatrix>(self, StateMember::transform);
}

}
