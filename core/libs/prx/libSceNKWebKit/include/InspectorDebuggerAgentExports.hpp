#pragma once

#include "prx/libSceNKWebKit/src/InspectorDebuggerAgentAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent11addListenerERNS0_8ListenerE(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, void* listener);
bool APS5_VABI _ZN9Inspector22InspectorDebuggerAgent12assertPausedERN3WTF6StringE(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, NKWebKit::WtfAbi::String& errorString);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent14removeListenerERNS0_8ListenerE(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, void* listener);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent17clearPauseDetailsEv(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent19failedToParseSourceERKN3WTF6StringES4_iiS4_(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, const NKWebKit::WtfAbi::String& url, const NKWebKit::WtfAbi::String& data, int firstLine, int errorLine, const NKWebKit::WtfAbi::String& errorMessage);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent20setPauseOnAssertionsERN3WTF6StringEb(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, NKWebKit::WtfAbi::String& errorString, bool enabled);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, bool suppress);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent21breakpointActionSoundEi(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self, int identifier);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent24clearAsyncStackTraceDataEv(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgentD0Ev(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgentD1Ev(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgentD2Ev(NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv(const NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent27pauseOnNextStatementEnabledEv(const NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent7enabledEv(const NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent8isPausedEv(const NKWebKit::InspectorAbi::InspectorDebuggerAgent* self);
void APS5_VABI _ZThn16_N9Inspector22InspectorDebuggerAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector22InspectorDebuggerAgentD1Ev(void* handler);
void APS5_VABI _ZThn24_N9Inspector22InspectorDebuggerAgentD0Ev(void* client);
void APS5_VABI _ZThn24_N9Inspector22InspectorDebuggerAgentD1Ev(void* client);

}
