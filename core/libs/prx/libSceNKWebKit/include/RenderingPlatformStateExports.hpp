#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void* APS5_VABI _ZNK7WebCore21RenderLayerCompositor15rootRenderLayerEv(const void* self);
void APS5_VABI _ZN7WebCore24CoordinatedGraphicsLayer21invalidateCoordinatorEv(void* self);
bool APS5_VABI _ZNK7WebCore24CoordinatedGraphicsLayer17usesContentsLayerEv(const void* self);
void APS5_VABI _ZN7WebCore13GraphicsLayer12setZPositionEf(void* self, float position);
void APS5_VABI _ZN7WebCore6Widget12setFrameRectERKNS_7IntRectE(void* self, const void* rect);
void APS5_VABI _ZN7WebCore14ResourceHandle11clearClientEv(void* self);
void* APS5_VABI _ZNK7WebCore14ResourceHandle6clientEv(const void* self);
void APS5_VABI _ZN7WebCore11DisplayList20FillRectWithGradientC1ERKNS_9FloatRectERNS_8GradientE(void* self, const void* rect, void* gradient);
void APS5_VABI _ZN7WebCore26MessagePortChannelRegistryC1EON3WTF8FunctionIFvRKNS_21MessagePortIdentifierENS1_16ObjectIdentifierINS_21ProcessIdentifierTypeEEEONS1_17CompletionHandlerIFvNS_26MessagePortChannelProvider11HasActivityEEEEEEE(void* self, void* callback);
void APS5_VABI _ZN7WebCore11DisplayList20FillRectWithGradientC2ERKNS_9FloatRectERNS_8GradientE(void* self, const void* rect, void* gradient);
void APS5_VABI _ZN7WebCore26MessagePortChannelRegistryC2EON3WTF8FunctionIFvRKNS_21MessagePortIdentifierENS1_16ObjectIdentifierINS_21ProcessIdentifierTypeEEEONS1_17CompletionHandlerIFvNS_26MessagePortChannelProvider11HasActivityEEEEEEE(void* self, void* callback);
void* APS5_VABI _ZN7WebCore17LibWebRTCProvideraSERKS0_(void* self, const void*);
std::uint64_t APS5_VABI _ZNK7WebCore6JSNode8nodeTypeERN3JSC14JSGlobalObjectE(const void* self, void*);

}
