#pragma once

#include "prx/libSceNKWebKit/src/InspectorAgentAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector14InspectorAgent25evaluateForTestInFrontendERKN3WTF6StringE(NKWebKit::InspectorAbi::InspectorAgent* self, const NKWebKit::WtfAbi::String& script);
void APS5_VABI _ZN9Inspector14InspectorAgentC2ERNS_12AgentContextE(NKWebKit::InspectorAbi::InspectorAgent* self, NKWebKit::InspectorAbi::AgentContext& context);
void APS5_VABI _ZN9Inspector14InspectorAgentD0Ev(NKWebKit::InspectorAbi::InspectorAgent* self);
void APS5_VABI _ZN9Inspector14InspectorAgentD2Ev(NKWebKit::InspectorAbi::InspectorAgent* self);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent13targetCreatedERNS_15InspectorTargetE(NKWebKit::InspectorAbi::InspectorTargetAgent* self, NKWebKit::InspectorAbi::InspectorTarget& target);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent15targetDestroyedERNS_15InspectorTargetE(NKWebKit::InspectorAbi::InspectorTargetAgent* self, NKWebKit::InspectorAbi::InspectorTarget& target);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent16connectToTargetsEv(NKWebKit::InspectorAbi::InspectorTargetAgent* self);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent21disconnectFromTargetsEv(NKWebKit::InspectorAbi::InspectorTargetAgent* self);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent26didCommitProvisionalTargetERKN3WTF6StringES4_(NKWebKit::InspectorAbi::InspectorTargetAgent* self, const NKWebKit::WtfAbi::String& oldTargetId, const NKWebKit::WtfAbi::String& committedTargetId);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(NKWebKit::InspectorAbi::InspectorTargetAgent* self, NKWebKit::InspectorAbi::FrontendRouter* frontendRouter, NKWebKit::InspectorAbi::BackendDispatcher* backendDispatcher);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(NKWebKit::InspectorAbi::InspectorTargetAgent* self, NKWebKit::InspectorAbi::DisconnectReason reason);
void APS5_VABI _ZN9Inspector20InspectorTargetAgent31sendMessageFromTargetToFrontendERKN3WTF6StringES4_(NKWebKit::InspectorAbi::InspectorTargetAgent* self, const NKWebKit::WtfAbi::String& targetId, const NKWebKit::WtfAbi::String& message);
void APS5_VABI _ZN9Inspector20InspectorTargetAgentC1ERNS_14FrontendRouterERNS_17BackendDispatcherE(NKWebKit::InspectorAbi::InspectorTargetAgent* self, NKWebKit::InspectorAbi::FrontendRouter& frontendRouter, NKWebKit::InspectorAbi::BackendDispatcher& backendDispatcher);
void APS5_VABI _ZN9Inspector20InspectorTargetAgentC2ERNS_14FrontendRouterERNS_17BackendDispatcherE(NKWebKit::InspectorAbi::InspectorTargetAgent* self, NKWebKit::InspectorAbi::FrontendRouter& frontendRouter, NKWebKit::InspectorAbi::BackendDispatcher& backendDispatcher);
void APS5_VABI _ZN9Inspector20InspectorTargetAgentD0Ev(NKWebKit::InspectorAbi::InspectorTargetAgent* self);
void APS5_VABI _ZN9Inspector20InspectorTargetAgentD1Ev(NKWebKit::InspectorAbi::InspectorTargetAgent* self);
void APS5_VABI _ZN9Inspector20InspectorTargetAgentD2Ev(NKWebKit::InspectorAbi::InspectorTargetAgent* self);
NKWebKit::InspectorAbi::ConnectionType APS5_VABI _ZNK9Inspector20InspectorTargetAgent14connectionTypeEv(const NKWebKit::InspectorAbi::InspectorTargetAgent* self);
void APS5_VABI _ZThn16_N9Inspector14InspectorAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector14InspectorAgentD1Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector20InspectorTargetAgentD0Ev(void* handler);
void APS5_VABI _ZThn16_N9Inspector20InspectorTargetAgentD1Ev(void* handler);

}
