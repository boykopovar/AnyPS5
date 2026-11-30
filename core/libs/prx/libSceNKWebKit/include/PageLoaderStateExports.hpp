#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void* APS5_VABI _ZNK7WebCore11FrameLoader20activeDocumentLoaderEv(const void* self);
bool APS5_VABI _ZN7WebCore17FrameLoaderClient11allowScriptEb(void*, bool enabledPerSettings);
bool APS5_VABI _ZNK7WebCore23FrameLoaderStateMachine23committingFirstRealLoadEv(const void* self);
bool APS5_VABI _ZNK7WebCore23FrameLoaderStateMachine28creatingInitialEmptyDocumentEv(const void* self);
bool APS5_VABI _ZNK7WebCore23FrameLoaderStateMachine32isDisplayingInitialEmptyDocumentEv(const void* self);
bool APS5_VABI _ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv(const void* self);
bool APS5_VABI _ZNK7WebCore9FrameView14didFirstLayoutEv(const void* self);
void APS5_VABI _ZN7WebCore21InspectorFrontendHost16disconnectClientEv(void* self);
void APS5_VABI _ZN7WebCore21InspectorFrontendHostC1EPNS_23InspectorFrontendClientEPNS_4PageE(void* self, void* client, void* frontendPage);
void APS5_VABI _ZN7WebCore21InspectorFrontendHostC2EPNS_23InspectorFrontendClientEPNS_4PageE(void* self, void* client, void* frontendPage);
void APS5_VABI _ZN7WebCore20ScrollingCoordinator13pageDestroyedEv(void* self);

}
