#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

unsigned APS5_VABI _ZNK9Inspector14ConsoleMessage13argumentCountEv(const void* self);
bool APS5_VABI _ZNK9Inspector18InjectedScriptBase10hasNoValueEv(const void* self);
bool APS5_VABI _ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(const void* self);
void APS5_VABI _ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(void* self, std::uint8_t);
void APS5_VABI _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(void* self);
void* APS5_VABI _ZNK9Inspector15ScriptArguments12globalObjectEv(const void* self);

}
