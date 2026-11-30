#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void* APS5_VABI _ZNK3JSC8Bindings10RootObject12globalObjectEv(const void* self);
void* APS5_VABI _ZN3JSC17DebuggerCallFrame11callerFrameEv(void** result, const void* self);
void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC1ERKS1_(void* self, const void* other);
void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC2ERKS1_(void* self, const void* other);
bool APS5_VABI _ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(void* self, const void*);
void APS5_VABI _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(void* self, std::uint8_t state);

}
