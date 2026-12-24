#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceInetStatInit();
void APS5_VABI sceInetStatTerm();
int APS5_VABI sceNetConnSwitcherStop();
int APS5_VABI sceNetCtlApCpUnregisterCallback();
int APS5_VABI libSceNetCtlUnknown_1PGApDf96ao_nid_no_patch();
int APS5_VABI libSceNetCtlUnknown_1mrTXfVGn_plus_g_nid_no_patch();
int APS5_VABI libSceNetCtlUnknown_2Ny2lzU3o9w_nid_no_patch();
int APS5_VABI libSceNetCtlUnknown_3cNKxJXXYYk_nid_no_patch();
int APS5_VABI sceNetCtlApCpRegisterCallback();
int APS5_VABI libSceNetCtlUnknown_BSERkV_minus_a9e8_nid_no_patch();
int APS5_VABI sceNetCtlApCpStartWithRetry();
int APS5_VABI sceNetCtlApCpGetInfo();
int APS5_VABI libSceNetCtlUnknown_KUdWtCC6w_minus_0_nid_no_patch();
int APS5_VABI libSceNetCtlUnknown_QnQ4RBu546Y_nid_no_patch();
int APS5_VABI sceNetCtlApCpCheckCallback();
int APS5_VABI sceNetCtlApCpGetResult();
int APS5_VABI sceNetCtlApCpClearEvent();
int APS5_VABI sceNetCtlApCpGetState();
int APS5_VABI libSceNetCtlUnknown_sngJX5nUjVM_nid_no_patch();
int APS5_VABI sceNetCtlApCpGetConnectInfo();

}
