#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/InspectorBackendDispatcherAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(NKWebKit::InspectorAbi::CallbackBase* self, const NKWebKit::WtfAbi::String& error);
void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBase7disableEv(NKWebKit::InspectorAbi::CallbackBase* self);
void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(NKWebKit::InspectorAbi::CallbackBase* self);
void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(NKWebKit::InspectorAbi::CallbackBase* self);
void APS5_VABI _ZN9Inspector17BackendDispatcher17sendPendingErrorsEv(NKWebKit::InspectorAbi::BackendDispatcher* self);
void APS5_VABI _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(NKWebKit::InspectorAbi::BackendDispatcher* self, NKWebKit::InspectorAbi::ProtocolErrorCode errorCode, const NKWebKit::WtfAbi::String& errorMessage);
void APS5_VABI _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(NKWebKit::InspectorAbi::BackendDispatcher* self, const NKWebKit::WtfAbi::String& domain, NKWebKit::InspectorAbi::SupplementalBackendDispatcher* dispatcher);
void APS5_VABI _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(NKWebKit::InspectorAbi::BackendDispatcher* self, const NKWebKit::WtfAbi::String& message);
void APS5_VABI _ZN9Inspector17BackendDispatcherD1Ev(NKWebKit::InspectorAbi::BackendDispatcher* self);
void APS5_VABI _ZN9Inspector17BackendDispatcherD2Ev(NKWebKit::InspectorAbi::BackendDispatcher* self);
void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(NKWebKit::InspectorAbi::SupplementalBackendDispatcher* self, NKWebKit::InspectorAbi::BackendDispatcher& backendDispatcher);
void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherD0Ev(NKWebKit::InspectorAbi::SupplementalBackendDispatcher* self);
void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherD1Ev(NKWebKit::InspectorAbi::SupplementalBackendDispatcher* self);
void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherD2Ev(NKWebKit::InspectorAbi::SupplementalBackendDispatcher* self);
bool APS5_VABI _ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(const NKWebKit::InspectorAbi::CallbackBase* self);
bool APS5_VABI _ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(const NKWebKit::InspectorAbi::BackendDispatcher* self);
bool APS5_VABI _ZNK9Inspector17BackendDispatcher8isActiveEv(const NKWebKit::InspectorAbi::BackendDispatcher* self);

}
