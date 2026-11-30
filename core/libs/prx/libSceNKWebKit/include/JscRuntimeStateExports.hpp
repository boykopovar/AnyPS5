#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

bool APS5_VABI _ZN3JSC11MarkedBlock13areMarksStaleEv(const void* self);
bool APS5_VABI _ZN3JSC11MarkedBlock6Handle13areMarksStaleEv(const void* self);
std::uint64_t APS5_VABI _ZN3JSC11FuzzerAgent13getPredictionEPNS_9CodeBlockERKNS_10CodeOriginEm(void*, void*, const void*, std::uint64_t prediction);
void* APS5_VABI _ZN3JSC6JSCell9getObjectEv(void* self);
void* APS5_VABI _ZN3JSC13RuntimeMethod15createPrototypeERNS_2VMERNS_14JSGlobalObjectE(void*, const void* globalObject);
void* APS5_VABI _ZN3JSC8Bindings13RuntimeObject15createPrototypeERNS_2VMERNS_14JSGlobalObjectE(void*, const void* globalObject);

}
