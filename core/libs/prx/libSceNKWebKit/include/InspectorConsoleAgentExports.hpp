#pragma once

#include "prx/libSceNKWebKit/src/InspectorConsoleAgentAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector21InspectorConsoleAgent13discardValuesEv(NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(NKWebKit::InspectorAbi::InspectorConsoleAgent* self, NKWebKit::InspectorAbi::DisconnectReason reason);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgent5resetEv(NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgentC1ERNS_12AgentContextE(NKWebKit::InspectorAbi::InspectorConsoleAgent* self, NKWebKit::InspectorAbi::AgentContext& context);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgentC2ERNS_12AgentContextE(NKWebKit::InspectorAbi::InspectorConsoleAgent* self, NKWebKit::InspectorAbi::AgentContext& context);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgentD0Ev(NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgentD1Ev(NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgentD2Ev(NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
bool APS5_VABI _ZNK9Inspector21InspectorConsoleAgent22developerExtrasEnabledEv(const NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
bool APS5_VABI _ZNK9Inspector21InspectorConsoleAgent7enabledEv(const NKWebKit::InspectorAbi::InspectorConsoleAgent* self);
void APS5_VABI _ZThn16_N9Inspector21InspectorConsoleAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector21InspectorConsoleAgentD1Ev(void* handler);

}
