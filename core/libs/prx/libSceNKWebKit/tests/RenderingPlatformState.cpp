#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/RenderingPlatformStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckCompositor() {
    GuestObject<32> compositor;
    GuestObject<192> renderView;
    int layer = 0;
    compositor.Put<void*>(16, renderView.Data());
    renderView.Put<void*>(160, &layer);
    Require(_ZNK7WebCore21RenderLayerCompositor15rootRenderLayerEv(compositor.Data()) == &layer);
}

void CheckLayers() {
    static GuestObject<2192> layer;
    auto before = layer;
    _ZN7WebCore24CoordinatedGraphicsLayer21invalidateCoordinatorEv(layer.Data());
    Require(layer.Get<void*>(1312) == nullptr && OnlyChanged(before, layer, 1312, 8));
    int content = 0;
    for (void* const image : {static_cast<void*>(nullptr), static_cast<void*>(&content)}) {
        for (void* const contentLayer : {static_cast<void*>(nullptr), static_cast<void*>(&content)}) {
            layer.Put(1984, image);
            layer.Put(2160, contentLayer);
            Require(_ZNK7WebCore24CoordinatedGraphicsLayer17usesContentsLayerEv(layer.Data()) == (image || contentLayer));
        }
    }

    GuestObject<144> graphicsLayer;
    auto untouched = graphicsLayer;
    _ZN7WebCore13GraphicsLayer12setZPositionEf(graphicsLayer.Data(), -1.5f);
    Require(graphicsLayer.Get<float>(132) == -1.5f && OnlyChanged(untouched, graphicsLayer, 132, 4));
}

void CheckWidget() {
    GuestObject<80> widget;
    const std::int32_t rect[4]{-1, 2, 30, 40};
    auto before = widget;
    _ZN7WebCore6Widget12setFrameRectERKNS_7IntRectE(widget.Data(), rect);
    Require(std::memcmp(widget.bytes.data() + 48, rect, sizeof(rect)) == 0 && OnlyChanged(before, widget, 48, 16));
}

void CheckResourceHandle() {
    GuestObject<24> handle, internal;
    int client = 0;
    handle.Put<void*>(16, internal.Data());
    internal.Put<void*>(8, &client);
    Require(_ZNK7WebCore14ResourceHandle6clientEv(handle.Data()) == &client);
    auto before = internal;
    _ZN7WebCore14ResourceHandle11clearClientEv(handle.Data());
    Require(_ZNK7WebCore14ResourceHandle6clientEv(handle.Data()) == nullptr && OnlyChanged(before, internal, 8, 8));
    RequireInvalidArgument([] { _ZNK7WebCore14ResourceHandle6clientEv(nullptr); });
}

void CheckDisplayItem() {
    for (const auto construct : {_ZN7WebCore11DisplayList20FillRectWithGradientC1ERKNS_9FloatRectERNS_8GradientE,
             _ZN7WebCore11DisplayList20FillRectWithGradientC2ERKNS_9FloatRectERNS_8GradientE}) {
        GuestObject<40> item;
        GuestObject<20> rect;
        GuestObject<16> gradient;
        for (std::size_t i = 0; i < 20; ++i) rect.bytes[i] = static_cast<unsigned char>(i);
        gradient.Put<std::uint32_t>(0, 1);
        construct(item.Data(), rect.Data(), gradient.Data());
        Require(std::memcmp(item.Data(), rect.Data(), 20) == 0);
        Require(item.Get<void*>(24) == gradient.Data() && gradient.Get<std::uint32_t>(0) == 2);
        for (std::size_t i = 20; i < 24; ++i) Require(item.bytes[i] == Untouched);
        Require(item.bytes[32] == Untouched);
    }
}

void CheckRegistry() {
    int function = 0;
    for (const auto construct : {_ZN7WebCore26MessagePortChannelRegistryC1EON3WTF8FunctionIFvRKNS_21MessagePortIdentifierENS1_16ObjectIdentifierINS_21ProcessIdentifierTypeEEEONS1_17CompletionHandlerIFvNS_26MessagePortChannelProvider11HasActivityEEEEEEE,
             _ZN7WebCore26MessagePortChannelRegistryC2EON3WTF8FunctionIFvRKNS_21MessagePortIdentifierENS1_16ObjectIdentifierINS_21ProcessIdentifierTypeEEEONS1_17CompletionHandlerIFvNS_26MessagePortChannelProvider11HasActivityEEEEEEE}) {
        GuestObject<32> registry;
        GuestObject<8> callback;
        callback.Put<void*>(0, &function);
        construct(registry.Data(), callback.Data());
        Require(registry.Get<void*>(0) == nullptr && registry.Get<void*>(8) == &function && registry.bytes[16] == Untouched);
        Require(callback.Get<void*>(0) == nullptr);
    }
}

void CheckValues() {
    GuestObject<16> provider, other;
    auto before = provider;
    Require(_ZN7WebCore17LibWebRTCProvideraSERKS0_(provider.Data(), other.Data()) == provider.Data());
    Require(provider.bytes == before.bytes);

    GuestObject<16> node;
    for (unsigned type = 0; type < 256; ++type) {
        node.Put(5, static_cast<std::uint8_t>(type));
        Require(_ZNK7WebCore6JSNode8nodeTypeERN3JSC14JSGlobalObjectE(node.Data(), nullptr) == (0xfffe000000000000ull | (type & 0x0f)));
    }
}

}

int main() {
    CheckCompositor();
    CheckLayers();
    CheckWidget();
    CheckResourceHandle();
    CheckDisplayItem();
    CheckRegistry();
    CheckValues();
}
