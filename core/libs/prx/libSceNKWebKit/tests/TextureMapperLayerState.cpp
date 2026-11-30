#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/TextureMapperLayerStateExports.hpp"

using namespace NKWebKit::Tests;
using namespace NKWebKit::LayerGeometry;

namespace {

using Layer = GuestObject<432>;

template<class T> void CheckSetter(void (APS5_VABI* set)(void*, const T*), std::size_t offset) {
    GuestObject<sizeof(T)> value;
    for (std::size_t i = 0; i < sizeof(T); ++i) value.bytes[i] = static_cast<unsigned char>(i + 1);
    Layer layer;
    auto before = layer;
    set(layer.Data(), static_cast<const T*>(value.Data()));
    Require(std::memcmp(layer.bytes.data() + offset, value.Data(), sizeof(T)) == 0);
    Require(OnlyChanged(before, layer, offset, sizeof(T)));
    RequireInvalidArgument([set, &value] { set(nullptr, static_cast<const T*>(value.Data())); });
}

void CheckSetters() {
    CheckSetter<FloatPoint>(_ZN7WebCore18TextureMapperLayer11setPositionERKNS_10FloatPointE, 96);
    CheckSetter<FloatPoint3D>(_ZN7WebCore18TextureMapperLayer14setAnchorPointERKNS_12FloatPoint3DE, 104);
    CheckSetter<FloatPoint>(_ZN7WebCore18TextureMapperLayer15setBoundsOriginERKNS_10FloatPointE, 116);
    CheckSetter<FloatSize>(_ZN7WebCore18TextureMapperLayer7setSizeERKNS_9FloatSizeE, 124);
    CheckSetter<TransformationMatrix>(_ZN7WebCore18TextureMapperLayer12setTransformERKNS_20TransformationMatrixE, 144);
    CheckSetter<TransformationMatrix>(_ZN7WebCore18TextureMapperLayer20setChildrenTransformERKNS_20TransformationMatrixE, 272);
    CheckSetter<FloatRect>(_ZN7WebCore18TextureMapperLayer15setContentsRectERKNS_9FloatRectE, 404);
}

template<class T> void CheckLateSetter(void (APS5_VABI* set)(void*, const T*), std::size_t offset) {
    GuestObject<sizeof(T)> value;
    for (std::size_t i = 0; i < sizeof(T); ++i) value.bytes[i] = static_cast<unsigned char>(i + 1);
    GuestObject<528> layer;
    auto before = layer;
    set(layer.Data(), static_cast<const T*>(value.Data()));
    Require(std::memcmp(layer.bytes.data() + offset, value.Data(), sizeof(T)) == 0);
    Require(OnlyChanged(before, layer, offset, sizeof(T)));
}

void CheckContentsSetters() {
    CheckLateSetter<FloatSize>(_ZN7WebCore18TextureMapperLayer19setContentsTileSizeERKNS_9FloatSizeE, 424);
    CheckLateSetter<FloatSize>(_ZN7WebCore18TextureMapperLayer20setContentsTilePhaseERKNS_9FloatSizeE, 436);
    CheckLateSetter<FloatRoundedRect>(_ZN7WebCore18TextureMapperLayer23setContentsClippingRectERKNS_16FloatRoundedRectE, 448);
}

void CheckAccessors() {
    Layer layer;
    auto before = layer;
    _ZN7WebCore18TextureMapperLayer10setOpacityEf(layer.Data(), 0.25f);
    Require(layer.Get<float>(400) == 0.25f && OnlyChanged(before, layer, 400, 4));
    Require(_ZNK7WebCore18TextureMapperLayer7opacityEv(layer.Data()) == 0.25f);

    layer.Put<std::uint32_t>(84, 0);
    Require(!_ZNK7WebCore18TextureMapperLayer10hasFiltersEv(layer.Data()));
    layer.Put<std::uint32_t>(84, 2);
    Require(_ZNK7WebCore18TextureMapperLayer10hasFiltersEv(layer.Data()));

    layer.Put(124, FloatSize{true, false, 640, 360});
    const FloatRect rect = _ZNK7WebCore18TextureMapperLayer9layerRectEv(layer.Data());
    Require(rect.location.x == 0 && rect.location.y == 0);
    Require(rect.size.hasIntrinsicWidth && !rect.size.hasIntrinsicHeight && rect.size.width == 640 && rect.size.height == 360);

    TransformationMatrix expected{};
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column) expected.matrix[row][column] = row * 4 + column;
    layer.Put(144, expected);
    const TransformationMatrix actual = _ZNK7WebCore18TextureMapperLayer9transformEv(layer.Data());
    Require(std::memcmp(&actual, &expected, sizeof(expected)) == 0);
}

}

int main() {
    CheckSetters();
    CheckContentsSetters();
    CheckAccessors();
}
