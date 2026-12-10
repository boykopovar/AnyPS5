#include "prx/libSceCamera/include/Api.hpp"
#include <cstdint>
#include <cerrno>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

#include "prx/libSceCamera/include/Camera.hpp"

namespace {

int CheckAudioDataBuffer(const void* data) {
    if (!data) return SCE_CAMERA_ERROR_PARAM;
    std::uint8_t probe = 0;
    const bool readable = GuestCopyIn_nid_no_patch(&probe, data, sizeof(probe));
    return readable ? 0 : SCE_CAMERA_ERROR_PARAM;
}

constexpr std::int32_t SCE_USER_SERVICE_USER_ID_SYSTEM = 0xFF;
constexpr std::uint32_t VIDEO_SYNC_PARAMETER_SIZE = 16;
constexpr std::uint32_t VIDEO_SYNC_MODE_OPTION_SIZE = 16;
constexpr std::uint32_t VIDEO_SYNC_MODE_COUNT = 2;
constexpr std::int32_t CALIB_DATA_ID = 1;
constexpr std::int32_t CALIB_DATA_ID_FOR_EVE = 3;
constexpr std::int32_t REGISTER_DATA_SIZE_LIMIT = 13;
constexpr std::uint32_t TWO_STATE_LIMIT = 2;

bool RegisterDevice(std::uint32_t deviceId) {
    switch (deviceId) {
    case 0x1:
    case 0x2:
    case 0x16:
    case 0x30:
    case 0xAC:
    case 0xFF:
        return true;
    default:
        return false;
    }
}

int CheckVideoSync(std::int32_t handle, const CameraVideoSyncParameter* param, bool optionRequired, CameraVideoSyncParameter& local) {
    if (handle <= 0 || !param) return SCE_CAMERA_ERROR_PARAM;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&local, param, sizeof(local));
    errno = savedErrno;
    if (!copied) return SCE_CAMERA_ERROR_PARAM;
    if ((local.modeOption != nullptr) != optionRequired) return SCE_CAMERA_ERROR_PARAM;
    if (local.videoSyncMode >= VIDEO_SYNC_MODE_COUNT || local.sizeThis != VIDEO_SYNC_PARAMETER_SIZE) return SCE_CAMERA_ERROR_PARAM;
    return 0;
}

}

extern "C" {

int APS5_VABI sceCameraIsAttached(int32_t index) {
    if (index < 0 || index > 1) return SCE_CAMERA_ERROR_PARAM;
    return 0;
}

int APS5_VABI sceCameraGetDeviceIDWithoutOpen(void) {
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraInitializeRegistryCalibData(void) {
    if (!Camera::IsOpen()) return SCE_CAMERA_ERROR_NOT_INIT;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraGetConnectedDeviceAndDriverMode(void* info) {
    if (info == nullptr) return SCE_CAMERA_ERROR_PARAM;
    std::uint32_t sizeThis = 0;
    if (!GuestCopyIn_nid_no_patch(&sizeThis, info, sizeof(sizeThis))) return SCE_CAMERA_ERROR_PARAM;
    if (sizeThis != 16) return SCE_CAMERA_ERROR_PARAM;
    const std::uint32_t values[4] = {16u, 0u, 0u, 2u};
    if (!GuestCopyOut_nid_no_patch(info, values, sizeof(values))) return SCE_CAMERA_ERROR_PARAM;
    return 0;
}

int APS5_VABI sceCameraSetTrackerMode(std::uint32_t mode) {
    if (mode >= TWO_STATE_LIMIT) return SCE_CAMERA_ERROR_PARAM;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraGetCalibDataForEve(std::int32_t id) {
    if (id != 2 && id != 3) return SCE_CAMERA_ERROR_PARAM;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraIsConnectedForSystem(std::int32_t handle) {
    if (handle <= 0) return SCE_CAMERA_ERROR_PARAM;
    return 0;
}

int APS5_VABI sceCameraSetRegister(std::uint32_t deviceId, std::uint32_t, const void* data, std::int32_t size) {
    if (!data || size >= REGISTER_DATA_SIZE_LIMIT || !RegisterDevice(deviceId)) return SCE_CAMERA_ERROR_PARAM;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraSetVideoSyncInternal(std::int32_t handle, const CameraVideoSyncParameter* param) {
    CameraVideoSyncParameter local{};
    if (const int error = CheckVideoSync(handle, param, true, local)) return error;
    std::uint32_t optionSize = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&optionSize, local.modeOption, sizeof(optionSize));
    errno = savedErrno;
    if (!copied || optionSize != VIDEO_SYNC_MODE_OPTION_SIZE) return SCE_CAMERA_ERROR_PARAM;
    if (!Camera::IsOpen()) return SCE_CAMERA_ERROR_NOT_OPEN;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraSetAttributeInternal(void) {
    return 0;
}

int APS5_VABI sceCameraGetCalibDataFromDeviceForEve(std::int32_t id) {
    if (id != 2 && id != 3) return SCE_CAMERA_ERROR_PARAM;
    return SCE_CAMERA_ERROR_NOT_INIT;
}

int APS5_VABI sceCameraGetVrCaptureInfo(void) {
    return SCE_CAMERA_ERROR_PARAM;
}

int APS5_VABI sceCameraSetCalibDataForEve(std::int32_t id, const void* calibData, std::uint64_t, const void* info) {
    if (!calibData || !info || id != CALIB_DATA_ID_FOR_EVE) return SCE_CAMERA_ERROR_PARAM;
    if (!Camera::IsOpen()) return SCE_CAMERA_ERROR_NOT_INIT;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraSetCalibData(std::int32_t id, const void* calibData, std::uint64_t, const void* info) {
    if (!calibData || !info) return SCE_CAMERA_ERROR_PARAM;
    if (!Camera::IsOpen()) return SCE_CAMERA_ERROR_NOT_INIT;
    if (id != CALIB_DATA_ID) return SCE_CAMERA_ERROR_PARAM;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraSetProcessFocusByHandle(std::int32_t) {
    return 0;
}

int APS5_VABI sceCameraAccGetData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceCameraAudioClose(void) {
    return 0;
}

int APS5_VABI sceCameraChangeAppModuleState(std::int32_t appModuleId) {
    if (appModuleId == 0) return SCE_CAMERA_ERROR_MBIS_ACCESS_DENIED;
    return SCE_CAMERA_ERROR_MBIS_FATAL;
}

int APS5_VABI sceCameraOpenByModuleId(std::int32_t userId, std::int32_t type, std::int32_t index, void*, std::int32_t) {
    if (userId != SCE_USER_SERVICE_USER_ID_SYSTEM || type != 0 || index != 0) return SCE_CAMERA_ERROR_PARAM;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCamera2GetCalibrationData(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceCameraAudioGetData(void* data) {
    return CheckAudioDataBuffer(data);
}

int APS5_VABI sceCameraGetCalibData(void) {
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraWaitForEveReady(void) {
    return 0;
}

int APS5_VABI sceCameraAudioGetData2(void* data) {
    return CheckAudioDataBuffer(data);
}

int APS5_VABI sceCameraSetAppModuleFocus(std::int32_t, void*) {
    return SCE_CAMERA_ERROR_MBIS_ACCESS_DENIED;
}

int APS5_VABI sceCameraGetDeviceID(void) {
    if (Camera::IsOpen()) NotImplemented_nid_no_patch(__func__);
    return SCE_CAMERA_ERROR_NOT_INIT;
}

int APS5_VABI sceCameraSetForceActivate(std::int32_t handle) {
    if (handle == 0 || handle < 0) return SCE_CAMERA_ERROR_PARAM;
    if (Camera::IsOpen(handle)) throw std::runtime_error("sceCameraSetForceActivate open handle");
    return SCE_CAMERA_ERROR_NOT_OPEN;
}

int APS5_VABI sceCameraSetProcessFocus(std::int32_t, void*) {
    return 0;
}

int APS5_VABI sceCameraDeviceOpen(void) {
    return 0;
}

int APS5_VABI sceCameraSetUacModeInternal(void) {
    return 0;
}

int APS5_VABI sceCameraGetRegister(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceCameraRemoveAppModuleFocus(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceCameraWaitForLukeReady(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceCameraSetDebugStop(std::uint32_t stop) {
    return stop >= TWO_STATE_LIMIT ? SCE_CAMERA_ERROR_PARAM : 0;
}

int APS5_VABI sceCameraIsConfigChangeDone(void) {
    return 0;
}

int APS5_VABI sceCameraSetVideoSync(std::int32_t handle, const CameraVideoSyncParameter* param) {
    CameraVideoSyncParameter local{};
    if (const int error = CheckVideoSync(handle, param, false, local)) return error;
    if (!Camera::IsOpen()) return SCE_CAMERA_ERROR_NOT_OPEN;
    return SCE_CAMERA_ERROR_NOT_CONNECTED;
}

int APS5_VABI sceCameraAudioReset(void) {
    return 0;
}
}
