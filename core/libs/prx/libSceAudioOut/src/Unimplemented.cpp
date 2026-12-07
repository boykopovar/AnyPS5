#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI sceAudioOutOpenEx(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSetSystemDebugState(void) {
    return 0;
}

int APS5_VABI sceAudioOutGetHandleStatusInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutGetSimulatedHandleStatusInfo2(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutChangeAppModuleState(void) {
    return 0;
}

int APS5_VABI sceAudioOutGetSimulatedHandleStatusInfo(void) {
    return static_cast<int>(0x809B00FF);
}

int APS5_VABI sceAudioOutGetSimulatedBusUsableStatusByBusType(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutAttachToApplicationByPid(void) {
    return 0;
}

int APS5_VABI sceAudioOutDetachFromApplicationByPid(void) {
    return 0;
}

int APS5_VABI sceAudioOutPtOpen(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutPtClose(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutPtGetLastOutputTime(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutExPtOpen(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutExPtClose(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutExPtGetLastOutputTime(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutExGetLastOutputTime(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutGetInfoOpenNum(void) {
    return 0;
}

int APS5_VABI sceAudioOutGetInfo(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetPadSpkVolume(std::int32_t, std::int32_t) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSetPadJackVolume(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetUsbVolume(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetCaesarVolume(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetHeadphoneOutMode(void) {
    return 0;
}

int APS5_VABI sceAudioOutGetFocusEnablePid(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetVolumeDown(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetChatBalance(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetRecMode(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetAllMute(void) {
    return 0;
}

int APS5_VABI sceAudioOutSetSparkEQ(void) {
    return 0;
}

int APS5_VABI sceAudioOutArbitrationInitialize(void) {
    return 0;
}

int APS5_VABI sceAudioOut2ArbitrationInitialize(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnable3DAudioByArbitration(void) {
    return 0;
}

int APS5_VABI sceAudioOutAssignHRTF(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnable3DAudioForUser(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnableMonoHpOutput(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnableTVVirtual(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnableTVCorrection(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnableVrControllerLowPowerMode(void) {
    return 0;
}

int APS5_VABI sceAudioOutEnableCinematicVrRotation(void) {
    return 0;
}

int APS5_VABI sceAudioOutCustomHrtfIsExist(void) {
    return 0;
}

int APS5_VABI sceAudioOutExConfigureOutputMode(void) {
    return 0;
}

int APS5_VABI sceAudioOutExSystemInfoIsSupportedAudioOutExMode(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutExGetSystemInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutExGetOutputInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSysConfigureOutputMode(void) {
    return 0;
}

int APS5_VABI sceAudioOutSysGetMonitorInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSysHdmiMonitorInfoIsSupportedAudioOutMode(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSysGetSystemInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOutSysGetOutputInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2MbusInit(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetPortConnections(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetConnections(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetPortStatuses(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetHeadphoneOutMode(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusUserLoginFor3DAudio(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetDeviceConnections(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetMorpheusParam(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetCaesarParam(void) {
    return 0;
}

int APS5_VABI sceAudioOut2MbusSetSparkParam(void) {
    return 0;
}

int APS5_VABI sceAudioOut2AllAudioMainToHeadphoneForDiag(void) {
    return 0;
}

int APS5_VABI sceAudioOut2LoPortGetStateEx(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2ReportRegisterHandler(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2ReportUnregisterHandler(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2GetTvCorrectionInfo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2GetIpcHandle(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2SetDebugHeadphoneMode(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2DebugStateCtrl(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2PortRegister(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2PortUnregister(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioOut2GetHrtfIdForCronos(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAudioDeviceControlGet_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("tKumjQSzhys", sceAudioDeviceControlGet_nid_no_patch);

int APS5_VABI sceAudioDeviceControlSet_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("5ChfcHOf3SM", sceAudioDeviceControlSet_nid_no_patch);
}
