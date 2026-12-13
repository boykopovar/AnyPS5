#pragma once

#include "SceTypes.hpp"
#include <cstdint>

extern "C" {

int APS5_VABI libSceVideoOutUnknown__minus_7inAKRfvfE_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_24GHCH4jyzU_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_9jqDAT2tPAg_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_DFNafp_plus_tWs8_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_G0FPxnpizUc_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_JpVPYbAVxRQ_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_KEOpdUvfQHQ_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_koLWa3yaO_minus_8_nid_no_patch();

int APS5_VABI sceVideoOutLatencyMeasureSetStartPointAuto();
int APS5_VABI sceVideoOutSetDrrMonitorCapability();
int APS5_VABI sceVideoOutSysAddFlipEvent();
int APS5_VABI sceVideoOutSysDeleteFlipEvent();
int APS5_VABI sceVideoOutSysSetBusTransfer();

int APS5_VABI sceVideoOutDebugLatencyMeasureGetLatestLatency();
int APS5_VABI sceVideoOutGetHandleByBus();
int APS5_VABI sceVideoOutPostProcessorAddCallback();
int APS5_VABI sceVideoOutPostProcessorRemoveCallback();
int APS5_VABI sceVideoOutSetContentDynamicRange(std::uint32_t range, void* record);
int APS5_VABI sceVideoOutSysCursorSetSize();
int APS5_VABI sceVideoOutSysGetCursorInfo();
int APS5_VABI sceVideoOutSysGetMonitorInfo();
int APS5_VABI sceVideoOutSysGetOutputStatusEx();
int APS5_VABI sceVideoOutSysOpenPostProcessor();
int APS5_VABI sceVideoOutSysSetDrrPeg();
int APS5_VABI sceVideoOutSysSetDrrPegRefreshRate();
int APS5_VABI sceVideoOutSysSetVrrSetting();

int APS5_VABI libSceVideoOutUnknown__plus_ZuoGRI_plus_U_minus_g_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_96hq3WwT3DE_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_B8siTU85n8M_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_IkyDS23qu4g_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_gQwfLPPIZQ8_nid_no_patch();
int APS5_VABI libSceVideoOutUnknown_rJmjlPlreu4_nid_no_patch();

int APS5_VABI sceVideoOutGetFlipStatusNative(int handle, void* status);
int APS5_VABI sceVideoOutSysLatencyMeasureGetLatestLatency();

}
