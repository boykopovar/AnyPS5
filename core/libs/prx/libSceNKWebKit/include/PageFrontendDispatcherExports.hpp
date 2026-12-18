#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/PageFrontendDispatcherAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(NKWebKit::InspectorAbi::PageFrontendDispatcher* self, const NKWebKit::WtfAbi::String* frameId);
void APS5_VABI _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(NKWebKit::InspectorAbi::PageFrontendDispatcher* self, double timestamp);
void APS5_VABI _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(NKWebKit::InspectorAbi::PageFrontendDispatcher* self, const NKWebKit::WtfAbi::String* frameId);
void APS5_VABI _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(NKWebKit::InspectorAbi::PageFrontendDispatcher* self, const NKWebKit::WtfAbi::String* frameId);
void APS5_VABI _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(NKWebKit::InspectorAbi::PageFrontendDispatcher* self, double timestamp);
void APS5_VABI _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(NKWebKit::InspectorAbi::PageFrontendDispatcher* self, const NKWebKit::WtfAbi::String* frameId, double delay);

}
