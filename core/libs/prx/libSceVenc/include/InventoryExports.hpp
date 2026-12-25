#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceVencUnmapMemory(void* encoder, const void* region);
int APS5_VABI sceVencSetSliceSizeControlConfig(void* encoder, const void* config);
int APS5_VABI libSceVencUnknown_B5iyzWMm_plus_DY_nid_no_patch(void* encoder, const void* config);
int APS5_VABI libSceVencUnknown_Vm5uPoERWmg_nid_no_patch(void* encoder, const void* config);
int APS5_VABI sceVencSetLongTermReferenceConfig(void* encoder, const void* config);
int APS5_VABI sceVencSetTemporalSvcConfig(void* encoder, const void* config);
int APS5_VABI sceVencGetCoded(void* encoder, void* output);
bool APS5_VABI sceVencHasCapability(int type);

}
