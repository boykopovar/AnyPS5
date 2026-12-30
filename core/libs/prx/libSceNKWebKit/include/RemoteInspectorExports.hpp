#pragma once

#include "prx/libSceNKWebKit/src/RemoteInspectorAbi.hpp"

extern "C" {

void APS5_VABI JSRemoteInspectorDisableAutoStart();
void APS5_VABI _ZN9Inspector15RemoteInspector11setupFailedEj(NKWebKit::InspectorAbi::RemoteInspector* self, unsigned targetIdentifier);
void APS5_VABI _ZN9Inspector15RemoteInspector12stopInternalENS0_10StopSourceE(NKWebKit::InspectorAbi::RemoteInspector* self, NKWebKit::InspectorAbi::StopSource);
void APS5_VABI _ZN9Inspector15RemoteInspector12updateTargetEPNS_24RemoteControllableTargetE(NKWebKit::InspectorAbi::RemoteInspector* self, NKWebKit::InspectorAbi::RemoteControllableTarget* target);
void APS5_VABI _ZN9Inspector15RemoteInspector13startDisabledEv();
void APS5_VABI _ZN9Inspector15RemoteInspector14registerTargetEPNS_24RemoteControllableTargetE(NKWebKit::InspectorAbi::RemoteInspector* self, NKWebKit::InspectorAbi::RemoteControllableTarget* target);
void APS5_VABI _ZN9Inspector15RemoteInspector14setupCompletedEj(NKWebKit::InspectorAbi::RemoteInspector* self, unsigned);
void APS5_VABI _ZN9Inspector15RemoteInspector15pushListingsNowEv(NKWebKit::InspectorAbi::RemoteInspector* self);
bool APS5_VABI _ZN9Inspector15RemoteInspector15updateTargetMapEPNS_24RemoteControllableTargetE(NKWebKit::InspectorAbi::RemoteInspector* self, NKWebKit::InspectorAbi::RemoteControllableTarget* target);
void APS5_VABI _ZN9Inspector15RemoteInspector16pushListingsSoonEv(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspector16unregisterTargetEPNS_24RemoteControllableTargetE(NKWebKit::InspectorAbi::RemoteInspector* self, NKWebKit::InspectorAbi::RemoteControllableTarget* target);
void APS5_VABI _ZN9Inspector15RemoteInspector19sendMessageToRemoteEjRKN3WTF6StringE(NKWebKit::InspectorAbi::RemoteInspector* self, unsigned, const NKWebKit::WtfAbi::String&);
void APS5_VABI _ZN9Inspector15RemoteInspector19sendMessageToTargetEjPKc(NKWebKit::InspectorAbi::RemoteInspector* self, unsigned, const char*);
void APS5_VABI _ZN9Inspector15RemoteInspector19updateTargetListingERKNS_24RemoteControllableTargetE(NKWebKit::InspectorAbi::RemoteInspector* self, const NKWebKit::InspectorAbi::RemoteControllableTarget& target);
void APS5_VABI _ZN9Inspector15RemoteInspector19updateTargetListingEj(NKWebKit::InspectorAbi::RemoteInspector* self, unsigned targetIdentifier);
void APS5_VABI _ZN9Inspector15RemoteInspector24updateClientCapabilitiesEv(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(NKWebKit::InspectorAbi::RemoteInspector* self);
unsigned APS5_VABI _ZN9Inspector15RemoteInspector29nextAvailableTargetIdentifierEv(NKWebKit::InspectorAbi::RemoteInspector* self);
bool APS5_VABI _ZN9Inspector15RemoteInspector29waitingForAutomaticInspectionEj(NKWebKit::InspectorAbi::RemoteInspector* self, unsigned);
void APS5_VABI _ZN9Inspector15RemoteInspector34updateAutomaticInspectionCandidateEPNS_22RemoteInspectionTargetE(NKWebKit::InspectorAbi::RemoteInspector* self, NKWebKit::InspectorAbi::RemoteInspectionTarget* target);
void APS5_VABI _ZN9Inspector15RemoteInspector4stopEv(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspector5startEv(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspector6ClientC2ERKS1_(NKWebKit::InspectorAbi::RemoteInspectorClient* self, const NKWebKit::InspectorAbi::RemoteInspectorClient*);
void APS5_VABI _ZN9Inspector15RemoteInspector6ClientC2Ev(NKWebKit::InspectorAbi::RemoteInspectorClient* self);
void APS5_VABI _ZN9Inspector15RemoteInspector6ClientD0Ev(NKWebKit::InspectorAbi::RemoteInspectorClient*);
void APS5_VABI _ZN9Inspector15RemoteInspectorC1Ev(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspectorC2Ev(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspectorD0Ev(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspectorD1Ev(NKWebKit::InspectorAbi::RemoteInspector* self);
void APS5_VABI _ZN9Inspector15RemoteInspectorD2Ev(NKWebKit::InspectorAbi::RemoteInspector* self);
NKWebKit::InspectorAbi::RemoteInspectorServer& APS5_VABI _ZN9Inspector21RemoteInspectorServer9singletonEv();
void APS5_VABI _ZN9Inspector22RemoteAutomationTarget11setIsPairedEb(NKWebKit::InspectorAbi::RemoteAutomationTarget* self, bool paired);
void APS5_VABI _ZN9Inspector22RemoteAutomationTargetC2Ev(NKWebKit::InspectorAbi::RemoteAutomationTarget* self);
void APS5_VABI _ZN9Inspector22RemoteAutomationTargetD0Ev(NKWebKit::InspectorAbi::RemoteAutomationTarget*);
void APS5_VABI _ZN9Inspector22RemoteAutomationTargetD1Ev(NKWebKit::InspectorAbi::RemoteAutomationTarget* self);
void APS5_VABI _ZN9Inspector22RemoteAutomationTargetD2Ev(NKWebKit::InspectorAbi::RemoteAutomationTarget* self);
void APS5_VABI _ZN9Inspector22RemoteInspectionTarget30unpauseForInitializedInspectorEv(NKWebKit::InspectorAbi::RemoteInspectionTarget* self);
void APS5_VABI _ZN9Inspector22RemoteInspectionTargetC2ERKS0_(NKWebKit::InspectorAbi::RemoteInspectionTarget* self, const NKWebKit::InspectorAbi::RemoteInspectionTarget* other);
void APS5_VABI _ZN9Inspector22RemoteInspectionTargetC2Ev(NKWebKit::InspectorAbi::RemoteInspectionTarget* self);
void APS5_VABI _ZN9Inspector22RemoteInspectionTargetD1Ev(NKWebKit::InspectorAbi::RemoteInspectionTarget* self);
void APS5_VABI _ZN9Inspector22RemoteInspectionTargetD2Ev(NKWebKit::InspectorAbi::RemoteInspectionTarget* self);
NKWebKit::InspectorAbi::RemoteInspectionTarget& APS5_VABI _ZN9Inspector22RemoteInspectionTargetaSERKS0_(NKWebKit::InspectorAbi::RemoteInspectionTarget* self, const NKWebKit::InspectorAbi::RemoteInspectionTarget* other);
void APS5_VABI _ZN9Inspector24RemoteControllableTarget4initEv(NKWebKit::InspectorAbi::RemoteControllableTarget* self);
void APS5_VABI _ZN9Inspector24RemoteControllableTarget6updateEv(NKWebKit::InspectorAbi::RemoteControllableTarget* self);
void APS5_VABI _ZN9Inspector24RemoteControllableTargetC2ERKS0_(NKWebKit::InspectorAbi::RemoteControllableTarget* self, const NKWebKit::InspectorAbi::RemoteControllableTarget* other);
void APS5_VABI _ZN9Inspector24RemoteControllableTargetC2Ev(NKWebKit::InspectorAbi::RemoteControllableTarget* self);
void APS5_VABI _ZN9Inspector24RemoteControllableTargetD0Ev(NKWebKit::InspectorAbi::RemoteControllableTarget*);
void APS5_VABI _ZN9Inspector24RemoteControllableTargetD1Ev(NKWebKit::InspectorAbi::RemoteControllableTarget* self);
void APS5_VABI _ZN9Inspector24RemoteControllableTargetD2Ev(NKWebKit::InspectorAbi::RemoteControllableTarget* self);
NKWebKit::InspectorAbi::RemoteControllableTarget& APS5_VABI _ZN9Inspector24RemoteControllableTargetaSERKS0_(NKWebKit::InspectorAbi::RemoteControllableTarget* self, const NKWebKit::InspectorAbi::RemoteControllableTarget* other);
NKWebKit::JsonAbi::RefPtr<NKWebKit::JsonAbi::Object> APS5_VABI _ZNK9Inspector15RemoteInspector16listingForTargetERKNS_24RemoteControllableTargetE(const NKWebKit::InspectorAbi::RemoteInspector*, const NKWebKit::InspectorAbi::RemoteControllableTarget& target);
bool APS5_VABI _ZNK9Inspector15RemoteInspector21hasActiveDebugSessionEv(const NKWebKit::InspectorAbi::RemoteInspector* self);
NKWebKit::JsonAbi::RefPtr<NKWebKit::JsonAbi::Object> APS5_VABI _ZNK9Inspector15RemoteInspector26listingForInspectionTargetERKNS_22RemoteInspectionTargetE(const NKWebKit::InspectorAbi::RemoteInspector*, const NKWebKit::InspectorAbi::RemoteInspectionTarget& target);
NKWebKit::WtfAbi::String APS5_VABI _ZNK9Inspector15RemoteInspector6Client11browserNameEv(const NKWebKit::InspectorAbi::RemoteInspectorClient*);
NKWebKit::WtfAbi::String APS5_VABI _ZNK9Inspector15RemoteInspector6Client14browserVersionEv(const NKWebKit::InspectorAbi::RemoteInspectorClient*);
bool APS5_VABI _ZNK9Inspector15RemoteInspector7enabledEv(const NKWebKit::InspectorAbi::RemoteInspector* self);
bool APS5_VABI _ZNK9Inspector22RemoteAutomationTarget8isPairedEv(const NKWebKit::InspectorAbi::RemoteAutomationTarget* self);
bool APS5_VABI _ZNK9Inspector22RemoteInspectionTarget20remoteControlAllowedEv(const NKWebKit::InspectorAbi::RemoteInspectionTarget* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK9Inspector22RemoteInspectionTarget3urlEv(const NKWebKit::InspectorAbi::RemoteInspectionTarget*);
NKWebKit::WtfAbi::String APS5_VABI _ZNK9Inspector22RemoteInspectionTarget4nameEv(const NKWebKit::InspectorAbi::RemoteInspectionTarget*);

}
