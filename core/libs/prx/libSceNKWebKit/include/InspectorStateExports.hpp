#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void APS5_VABI _ZN9Inspector14ConsoleMessage14incrementCountEv(void* self);
std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage6sourceEv(const void* self);
bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv(const void* self);
bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent8isPausedEv(const void* self);
void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb(void* self, bool suppress);
void* APS5_VABI _ZN9Inspector24RemoteControllableTargetaSERKS0_(void* self, const void* other);
void* APS5_VABI _ZN9Inspector22RemoteInspectionTargetaSERKS0_(void* self, const void* other);

}
