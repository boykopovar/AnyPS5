#pragma once

#include "SceTypes.hpp"
#include "../src/LayerGeometry.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void APS5_VABI _ZN7WebCore18TextureMapperLayer11setPositionERKNS_10FloatPointE(void* self, const NKWebKit::LayerGeometry::FloatPoint* position);
void APS5_VABI _ZN7WebCore18TextureMapperLayer15setBoundsOriginERKNS_10FloatPointE(void* self, const NKWebKit::LayerGeometry::FloatPoint* boundsOrigin);
void APS5_VABI _ZN7WebCore18TextureMapperLayer7setSizeERKNS_9FloatSizeE(void* self, const NKWebKit::LayerGeometry::FloatSize* size);
void APS5_VABI _ZN7WebCore18TextureMapperLayer14setAnchorPointERKNS_12FloatPoint3DE(void* self, const NKWebKit::LayerGeometry::FloatPoint3D* anchorPoint);
void APS5_VABI _ZN7WebCore18TextureMapperLayer12setTransformERKNS_20TransformationMatrixE(void* self, const NKWebKit::LayerGeometry::TransformationMatrix* transform);
void APS5_VABI _ZN7WebCore18TextureMapperLayer20setChildrenTransformERKNS_20TransformationMatrixE(void* self, const NKWebKit::LayerGeometry::TransformationMatrix* transform);
void APS5_VABI _ZN7WebCore18TextureMapperLayer15setContentsRectERKNS_9FloatRectE(void* self, const NKWebKit::LayerGeometry::FloatRect* contentsRect);
void APS5_VABI _ZN7WebCore18TextureMapperLayer19setContentsTileSizeERKNS_9FloatSizeE(void* self, const NKWebKit::LayerGeometry::FloatSize* size);
void APS5_VABI _ZN7WebCore18TextureMapperLayer20setContentsTilePhaseERKNS_9FloatSizeE(void* self, const NKWebKit::LayerGeometry::FloatSize* phase);
void APS5_VABI _ZN7WebCore18TextureMapperLayer23setContentsClippingRectERKNS_16FloatRoundedRectE(void* self, const NKWebKit::LayerGeometry::FloatRoundedRect* rect);
void APS5_VABI _ZN7WebCore18TextureMapperLayer10setOpacityEf(void* self, float opacity);
float APS5_VABI _ZNK7WebCore18TextureMapperLayer7opacityEv(const void* self);
bool APS5_VABI _ZNK7WebCore18TextureMapperLayer10hasFiltersEv(const void* self);
NKWebKit::LayerGeometry::FloatRect APS5_VABI _ZNK7WebCore18TextureMapperLayer9layerRectEv(const void* self);
NKWebKit::LayerGeometry::TransformationMatrix APS5_VABI _ZNK7WebCore18TextureMapperLayer9transformEv(const void* self);

}
