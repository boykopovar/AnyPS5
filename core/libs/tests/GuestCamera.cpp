#include "prx/libSceCamera/libSceCamera.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr int ErrorParam = static_cast<int>(0x802E0000u);
constexpr int ErrorNotInit = static_cast<int>(0x802E0002u);
constexpr int ErrorNotOpen = static_cast<int>(0x802E0004u);
constexpr int ErrorFormatUnknown = static_cast<int>(0x802E0007u);
constexpr int ErrorNotConnected = static_cast<int>(0x802E0010u);
constexpr int MbisAccessDenied = static_cast<int>(0x809B0080u);
constexpr int MbisFatal = static_cast<int>(0x809B00FFu);
constexpr std::int32_t SystemUser = 0xFF;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Camera: %s\n", message);
        std::abort();
    }
}

template <typename TCall>
void RequireNotImplemented(TCall call, const std::string& name) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()) == name + " not implemented", "a declared camera function threw another error");
        return;
    }
    Require(false, "a declared camera function returned");
}

CameraStartParameter Start(std::uint32_t level0, std::uint32_t level1) {
    return {sizeof(CameraStartParameter), {level0, level1}, nullptr};
}

void CheckClosed() {
    const CameraStartParameter start = Start(1, 1);
    CameraFrameData frame{};
    frame.sizeThis = sizeof(CameraFrameData);
    for (const int handle : {0, -1}) {
        Require(sceCameraClose(handle) == ErrorParam, "closing non-positive handle must report PARAM");
        Require(sceCameraCloseByHandle(handle) == ErrorParam, "closing by non-positive handle must report PARAM");
        Require(sceCameraStart(handle, &start) == ErrorParam, "starting non-positive handle must report PARAM");
        Require(sceCameraStartByHandle(handle, &start) == ErrorParam, "starting by non-positive handle must report PARAM");
        Require(sceCameraStop(handle) == ErrorParam, "stopping non-positive handle must report PARAM");
        Require(sceCameraStopByHandle(handle) == ErrorParam, "stopping by non-positive handle must report PARAM");
        Require(sceCameraIsValidFrameData(handle, &frame) == ErrorParam, "validating non-positive handle must report PARAM");
    }
    Require(sceCameraClose(1) == ErrorNotOpen, "closing before any open must report NOT_OPEN");
    Require(sceCameraCloseByHandle(1) == ErrorNotOpen, "closing by handle before any open must report NOT_OPEN");
    Require(sceCameraStart(1, &start) == ErrorNotOpen, "starting before any open must report NOT_OPEN");
    Require(sceCameraStartByHandle(1, &start) == ErrorNotOpen, "starting by handle before any open must report NOT_OPEN");
    errno = 71;
    Require(sceCameraStart(1, reinterpret_cast<const CameraStartParameter*>(0x10)) == ErrorParam, "unmapped start parameter must be rejected before open");
    Require(sceCameraStartByHandle(1, reinterpret_cast<const CameraStartParameter*>(0x10)) == ErrorParam, "unmapped start parameter by handle must be rejected before open");
    Require(errno == 71, "preserve errno on unmapped start parameter");
    Require(sceCameraStop(1) == ErrorNotOpen, "stopping before any open must report NOT_OPEN");
    Require(sceCameraStopByHandle(1) == ErrorNotOpen, "stopping by handle before any open must report NOT_OPEN");
    Require(sceCameraIsValidFrameData(1, &frame) == ErrorNotOpen, "frame validity before any open must report NOT_OPEN");
    CameraConfig config{};
    config.sizeThis = sizeof(CameraConfig);
    Require(sceCameraGetConfig(1, &config) == ErrorNotOpen, "getting config before any open must report NOT_OPEN");
    Require(sceCameraGetConfig(0, &config) == ErrorParam, "getting config with handle 0 must be rejected");
    Require(sceCameraGetConfig(1, nullptr) == ErrorParam, "getting config with null pointer must be rejected");
    Require(sceCameraGetDeviceConfig(1, &config) == ErrorNotOpen, "getting device config before any open must report NOT_OPEN");
    Require(sceCameraGetDeviceConfig(0, &config) == ErrorParam, "getting device config with handle 0 must be rejected");
    Require(sceCameraGetDeviceConfig(1, nullptr) == ErrorParam, "getting device config with null pointer must be rejected");
    CameraAttribute attribute{};
    attribute.sizeThis = sizeof(CameraAttribute);
    attribute.channel = 1;
    Require(sceCameraGetAttribute(1, &attribute) == ErrorNotOpen, "reading attributes before any open must report NOT_OPEN");
    errno = 71;
    Require(sceCameraGetAttribute(1, reinterpret_cast<CameraAttribute*>(0x10)) == ErrorParam, "unmapped attribute pointer must report PARAM");
    Require(errno == 71, "errno preserved");
    std::uint32_t enable = 7;
    Require(sceCameraGetAutoExposureGain(1, 1, &enable, nullptr) == ErrorNotOpen, "reading auto exposure before any open must report NOT_OPEN");
    Require(sceCameraGetAutoExposureGain(0, 1, &enable, nullptr) == ErrorParam, "reading auto exposure with handle 0 must be rejected");
    Require(sceCameraGetAutoExposureGain(1, 3, &enable, nullptr) == ErrorParam, "reading auto exposure of both channels at once must be rejected");
    Require(sceCameraGetAutoExposureGain(1, 1, nullptr, nullptr) == ErrorParam, "reading auto exposure without an output must be rejected");
    Require(enable == 7, "a refused auto exposure read must leave the output alone");
    Require(sceCameraGetDeviceInfo(0, nullptr) == ErrorParam, "null device info must be rejected");
    errno = 71;
    Require(sceCameraGetDeviceInfo(0, reinterpret_cast<const CameraDeviceInfo*>(0x10)) == ErrorParam, "unmapped device info must be rejected");
    Require(errno == 71, "preserve errno on unmapped device info");
    Require(sceCameraGetCalibrationData(nullptr, nullptr) == ErrorParam, "null calibration param must be rejected");
    errno = 71;
    Require(sceCameraGetCalibrationData(reinterpret_cast<const CameraGetCalibrationDataParameter*>(0x10), reinterpret_cast<void*>(0x20)) == ErrorParam, "unmapped calibration param must be rejected");
    Require(errno == 71, "preserve errno on unmapped calibration param");
}

void CheckOpen() {
    Require(sceCameraOpen(1, 0, 0, nullptr) == ErrorParam, "a user other than the system user must be rejected");
    Require(sceCameraOpen(SystemUser, 1, 0, nullptr) == ErrorParam, "a camera type other than 0 must be rejected");
    Require(sceCameraOpen(SystemUser, 0, 1, nullptr) == ErrorParam, "a camera index other than 0 must be rejected");
    Require(sceCameraOpen(SystemUser, 0, 0, nullptr) == 1, "the first open must return handle 1");
    Require(sceCameraOpen(SystemUser, 0, 0, nullptr) == 2, "the second open must return handle 2");
    Require(sceCameraGetMmapConnectedCount(nullptr) == ErrorParam, "null count must be rejected");
    errno = 71;
    Require(sceCameraGetMmapConnectedCount(reinterpret_cast<std::uint32_t*>(0x10)) == ErrorParam, "unmapped count must be rejected");
    Require(errno == 71, "preserve errno on unmapped count");
}

void CheckVideoSync(bool open) {
    const std::uint32_t option = 16;
    const std::uint32_t wrongOption = 8;
    CameraVideoSyncParameter param{16, 1, nullptr};
    Require(sceCameraSetVideoSync(0, &param) == ErrorParam && sceCameraSetVideoSync(-1, &param) == ErrorParam, "video sync must reject a non-positive handle");
    Require(sceCameraSetVideoSync(1, nullptr) == ErrorParam, "video sync must reject a null parameter");
    errno = 71;
    Require(sceCameraSetVideoSync(1, reinterpret_cast<const CameraVideoSyncParameter*>(0x10)) == ErrorParam, "video sync must reject an unreadable parameter");
    Require(errno == 71, "video sync must preserve errno");
    for (const CameraVideoSyncParameter refused : {CameraVideoSyncParameter{16, 0, &option}, CameraVideoSyncParameter{16, 2, nullptr}, CameraVideoSyncParameter{24, 0, nullptr}}) {
        Require(sceCameraSetVideoSync(1, &refused) == ErrorParam, "video sync must reject an option, a mode above 1 or a wrong size");
    }
    Require(sceCameraSetVideoSyncInternal(1, &param) == ErrorParam, "internal video sync must require an option");
    for (const CameraVideoSyncParameter refused : {CameraVideoSyncParameter{16, 2, &option}, CameraVideoSyncParameter{24, 0, &option}, CameraVideoSyncParameter{16, 0, &wrongOption}}) {
        Require(sceCameraSetVideoSyncInternal(1, &refused) == ErrorParam, "internal video sync must reject a mode above 1 or a wrong size");
    }
    Require(sceCameraSetVideoSyncInternal(0, &param) == ErrorParam && sceCameraSetVideoSyncInternal(1, nullptr) == ErrorParam, "internal video sync must reject a bad handle or parameter");
    const CameraVideoSyncParameter withOption{16, 0, &option};
    if (!open) {
        Require(sceCameraSetVideoSync(99, &param) == ErrorNotOpen, "video sync before open must report NOT_OPEN");
        Require(sceCameraSetVideoSyncInternal(99, &withOption) == ErrorNotOpen, "internal video sync before open must report NOT_OPEN");
        return;
    }
    Require(sceCameraSetVideoSync(99, &param) == ErrorNotConnected, "video sync while open with no camera must report NOT_CONNECTED");
    Require(sceCameraSetVideoSyncInternal(99, &withOption) == ErrorNotConnected, "internal video sync while open with no camera must report NOT_CONNECTED");
}

void CheckSystemCalls(bool open) {
    std::array<std::uint8_t, 0x100> calib{};
    std::array<std::uint8_t, 0x40> info{};
    const std::uint8_t value = 0;
    Require(sceCameraSetCalibData(1, nullptr, 0, info.data()) == ErrorParam && sceCameraSetCalibData(1, calib.data(), 0, nullptr) == ErrorParam, "calibration data must reject a null buffer");
    Require(sceCameraSetCalibDataForEve(3, nullptr, 0, info.data()) == ErrorParam && sceCameraSetCalibDataForEve(3, calib.data(), 0, nullptr) == ErrorParam, "Eve calibration data must reject a null buffer");
    Require(sceCameraSetCalibDataForEve(1, calib.data(), 0, info.data()) == ErrorParam, "Eve calibration data must reject an id other than 3");
    Require(sceCameraGetCalibDataFromDevice(1, nullptr) == ErrorParam, "device calibration must reject a null buffer");
    Require(sceCameraSetRegister(1, 0, nullptr, 1) == ErrorParam, "a register write must reject null data");
    Require(sceCameraSetRegister(1, 0, &value, 13) == ErrorParam, "a register write must reject more than 12 bytes");
    for (const std::uint32_t device : {0u, 3u, 0x31u, 0xABu, 0x100u}) {
        Require(sceCameraSetRegister(device, 0, &value, 1) == ErrorParam, "a register write must reject an unknown device");
    }
    Require(sceCameraSetTrackerMode(2) == ErrorParam && sceCameraSetTrackerMode(UINT32_MAX) == ErrorParam, "a tracker mode above 1 must be rejected");
    Require(sceCameraSetDebugStop(2) == ErrorParam && sceCameraSetDebugStop(UINT32_MAX) == ErrorParam, "a debug stop above 1 must be rejected");
    Require(sceCameraSetDebugStop(0) == 0 && sceCameraSetDebugStop(1) == 0, "debug stop 0 and 1 must answer 0");
    Require(sceCameraSetForceActivate(0) == ErrorParam && sceCameraSetForceActivate(-1) == ErrorParam, "force activate must reject a non-positive handle");
    Require(sceCameraOpenByModuleId(1, 0, 0, nullptr, 0) == ErrorParam, "open by module must reject a user other than the system user");
    Require(sceCameraOpenByModuleId(SystemUser, 1, 0, nullptr, 0) == ErrorParam && sceCameraOpenByModuleId(SystemUser, 0, 1, nullptr, 0) == ErrorParam, "open by module must reject a type or index other than 0");
    CheckVideoSync(open);
    Require(sceCameraSetTrackerMode(0) == ErrorNotConnected, "tracker mode without a camera must report NOT_CONNECTED");
    Require(sceCameraSetRegister(0xFF, 0, &value, 12) == ErrorNotConnected, "register write without a camera must report NOT_CONNECTED");
    Require(sceCameraSetRegister(0x16, 0, &value, -1) == ErrorNotConnected, "register write with negative size without a camera must report NOT_CONNECTED");
    Require(sceCameraOpenByModuleId(SystemUser, 0, 0, nullptr, 1) == ErrorNotConnected, "open by module without a camera must report NOT_CONNECTED");
    if (!open) {
        Require(sceCameraSetCalibData(2, calib.data(), 0, info.data()) == ErrorNotInit, "calibration data before open must report NOT_INIT before the id");
        Require(sceCameraSetCalibData(1, calib.data(), 0, info.data()) == ErrorNotInit, "calibration data before open must report NOT_INIT");
        Require(sceCameraSetCalibDataForEve(3, calib.data(), 0, info.data()) == ErrorNotInit, "Eve calibration data before open must report NOT_INIT");
        Require(sceCameraInitializeRegistryCalibData() == ErrorNotInit, "registry calibration before open must report NOT_INIT");
        Require(sceCameraGetCalibDataFromDevice(1, calib.data()) == ErrorNotInit, "device calibration before open must report NOT_INIT");
        Require(sceCameraSetForceActivate(1) == ErrorNotOpen, "force activate before open must report NOT_OPEN");
        return;
    }
    {
        bool forceThrew = false;
        try {
            static_cast<void>(sceCameraSetForceActivate(1));
        } catch (const std::runtime_error&) {
            forceThrew = true;
        }
        Require(forceThrew, "force activate on an open handle must throw");
    }
    Require(sceCameraSetCalibData(2, calib.data(), 0, info.data()) == ErrorParam, "calibration data while open must reject an id other than 1");
    Require(sceCameraSetCalibData(1, calib.data(), 0, info.data()) == ErrorNotConnected, "calibration data while open with no camera must report NOT_CONNECTED");
    Require(sceCameraSetCalibDataForEve(3, calib.data(), 0, info.data()) == ErrorNotConnected, "Eve calibration data while open with no camera must report NOT_CONNECTED");
    Require(sceCameraInitializeRegistryCalibData() == ErrorNotConnected, "registry calibration while open with no camera must report NOT_CONNECTED");
    Require(sceCameraGetCalibDataFromDevice(1, calib.data()) == ErrorNotConnected, "device calibration while open must report NOT_CONNECTED");
    for (const std::uint8_t byte : calib) Require(byte == 0, "a refused device calibration must not write the buffer");
}

void CheckStart() {
    CameraStartParameter start = Start(1, 1);
    Require(sceCameraStart(0, &start) == ErrorParam, "handle 0 must be rejected");
    Require(sceCameraStart(1, nullptr) == ErrorParam, "a null start parameter must be rejected");
    errno = 71;
    Require(sceCameraStart(1, reinterpret_cast<const CameraStartParameter*>(0x10)) == ErrorParam, "unmapped start parameter must be rejected while open");
    Require(sceCameraStartByHandle(1, reinterpret_cast<const CameraStartParameter*>(0x10)) == ErrorParam, "unmapped start parameter by handle must be rejected while open");
    Require(errno == 71, "preserve errno on unmapped start parameter while open");
    start.sizeThis = 16;
    Require(sceCameraStart(1, &start) == ErrorParam, "a start parameter of the wrong size must be rejected");
    start = Start(0, 0);
    Require(sceCameraStart(1, &start) == ErrorFormatUnknown, "two empty format levels must be rejected");
    start = Start(0x10, 1);
    Require(sceCameraStart(1, &start) == ErrorFormatUnknown, "a format level above 0xF must be rejected");
    start = Start(0xF, 0);
    Require(sceCameraStart(1, &start) == ErrorNotConnected, "format level 0xF must be accepted on the first level");
    start = Start(0, 0xF);
    Require(sceCameraStart(1, &start) == ErrorNotConnected, "format level 0xF must be accepted on the second level");
    start = Start(1, 0);
    Require(sceCameraStart(1, &start) == ErrorNotConnected, "starting without a device must report NOT_CONNECTED");
    Require(sceCameraStartByHandle(0, &start) == ErrorParam, "starting by handle 0 must be rejected");
    Require(sceCameraStartByHandle(1, &start) == 0, "starting by handle must succeed while a handle is open");
    Require(sceCameraStop(0) == ErrorParam, "stopping handle 0 must be rejected");
    Require(sceCameraStop(1) == 0, "stopping an open handle must succeed");
    Require(sceCameraStopByHandle(1) == 0, "stopping by handle must succeed");
}

void CheckFrames() {
    CameraFrameData frame{};
    frame.sizeThis = sizeof(CameraFrameData);
    frame.status[0] = 1;
    frame.status[1] = 1;
    Require(sceCameraIsValidFrameData(1, &frame) == 1, "frame data with both statuses at 1 must be valid");
    Require(sceCameraGetFrameData(1, nullptr) == ErrorParam, "a null frame must be rejected");
    Require(sceCameraGetFrameData(1, &frame) == ErrorNotOpen, "no frame may be read without a device");
    Require(frame.status[0] == UINT32_MAX && frame.status[1] == UINT32_MAX, "a failed read must mark both statuses -1");
    Require(sceCameraIsValidFrameData(1, &frame) == 0, "frame data from a failed read must be invalid");
    frame.status[0] = 1;
    Require(sceCameraIsValidFrameData(1, &frame) == 0, "frame data with only the first status at 1 must be invalid");
    frame.sizeThis = sizeof(CameraFrameData) + 1;
    Require(sceCameraGetFrameData(1, &frame) == ErrorParam, "an oversized frame must be rejected");
    Require(frame.status[0] == UINT32_MAX, "an oversized frame must still have its statuses reset");
    Require(sceCameraIsValidFrameData(1, &frame) == ErrorParam, "validating an oversized frame must be rejected");
    frame.sizeThis = sizeof(CameraFrameData);
    Require(sceCameraGetFrameData(0, &frame) == ErrorParam, "reading handle 0 must be rejected");
    Require(sceCameraIsValidFrameData(0, &frame) == ErrorParam, "validating handle 0 must be rejected");
    Require(sceCameraIsValidFrameData(1, nullptr) == ErrorParam, "validating a null frame must be rejected");
    errno = 71;
    Require(sceCameraIsValidFrameData(1, reinterpret_cast<const CameraFrameData*>(0x10)) == ErrorParam, "validating unreadable frame rejected");
    Require(errno == 71, "errno preserved");
    Require(sceCameraGetFrameData(1, reinterpret_cast<CameraFrameData*>(0x10)) == ErrorParam, "unwritable frame data must be rejected");
    Require(errno == 71, "caller errno must be preserved on unwritable frame data");
}

void CheckClose() {
    Require(sceCameraClose(0) == ErrorParam, "closing handle 0 must be rejected");
    Require(sceCameraClose(-1) == ErrorParam, "closing negative handle must be rejected");
    Require(sceCameraCloseByHandle(0) == ErrorParam, "closing by handle 0 must be rejected");
    Require(sceCameraCloseByHandle(-1) == ErrorParam, "closing by negative handle must be rejected");
    Require(sceCameraStopByHandle(0) == ErrorParam, "stopping by handle 0 must be rejected");
    Require(sceCameraStopByHandle(-1) == ErrorParam, "stopping by negative handle must be rejected");
    const CameraStartParameter start = Start(1, 1);
    CameraFrameData frame{};
    frame.sizeThis = sizeof(frame);
    frame.status[0] = frame.status[1] = 1;
    for (const int handle : {99, 1}) {
        if (handle == 1) Require(sceCameraClose(1) == 0, "closing the first handle must succeed");
        Require(sceCameraClose(handle) == ErrorNotOpen, "a stale or fabricated handle must not close another session");
        Require(sceCameraCloseByHandle(handle) == ErrorNotOpen, "close by handle must reject a stale or fabricated handle");
        Require(sceCameraStart(handle, &start) == ErrorNotOpen, "start must reject a stale or fabricated handle");
        Require(sceCameraStartByHandle(handle, &start) == ErrorNotOpen, "start by handle must reject a stale or fabricated handle");
        Require(sceCameraStop(handle) == ErrorNotOpen, "stop must reject a stale or fabricated handle");
        Require(sceCameraStopByHandle(handle) == ErrorNotOpen, "stop by handle must reject a stale or fabricated handle");
        Require(sceCameraIsValidFrameData(handle, &frame) == ErrorNotOpen, "frame validation must reject a stale or fabricated handle");
        Require(sceCameraSetForceActivate(handle) == ErrorNotOpen, "force activate must reject a stale or fabricated handle");
        Require(sceCameraStop(2) == 0, "the second session must remain open");
    }
    const int third = sceCameraOpen(SystemUser, 0, 0, nullptr);
    Require(third > 2, "opening after a close must not reuse a live or stale handle");
    Require(sceCameraCloseByHandle(2) == 0, "closing the second handle must succeed");
    Require(sceCameraStop(third) == 0, "closing the second handle must preserve the third");
    Require(sceCameraClose(third) == 0, "closing the third handle must succeed");
    const int reopened = sceCameraOpen(SystemUser, 0, 0, nullptr);
    Require(reopened > third, "reopening must not revive a stale handle");
    Require(sceCameraClose(third) == ErrorNotOpen, "a stale handle must not close the reopened session");
    Require(sceCameraClose(reopened) == 0, "closing the reopened handle must succeed");
}

}

void CheckMbusAndInertAnswers() {
    Require(sceCameraChangeAppModuleState(0) == MbisAccessDenied, "change module state 0 must answer MBIS_ACCESS_DENIED");
    for (const std::int32_t id : {1, 2, 3, -1}) {
        Require(sceCameraChangeAppModuleState(id) == MbisFatal, "change module state must answer MBIS_FATAL for a non-zero id");
    }
    unsigned char buffer[16];
    for (unsigned char& byte : buffer) byte = 0xA5;
    Require(sceCameraSetAppModuleFocus(0, buffer) == MbisAccessDenied, "app module focus 0 must answer MBIS_ACCESS_DENIED");
    Require(sceCameraSetAppModuleFocus(1, buffer) == MbisAccessDenied, "app module focus 1 must answer MBIS_ACCESS_DENIED");
    Require(sceCameraSetAppModuleFocus(1, nullptr) == MbisAccessDenied, "app module focus must not read its second argument");
    bool untouched = true;
    for (unsigned char byte : buffer) untouched = untouched && byte == 0xA5;
    Require(untouched, "app module focus must write nothing");
    Require(sceCameraWaitForEveReady() == 0, "waiting for Eve must answer 0");
    Require(sceCameraSetUacModeInternal() == 0, "the UAC mode setter must answer 0");
    Require(sceCameraSetProcessFocus(0, buffer) == 0, "process focus must answer 0");
    Require(sceCameraSetProcessFocusByHandle(0) == 0, "process focus by handle must answer 0");
}

int main() {
    Require(sceCameraIsAttached(0) == 0, "camera 0 must be reported as not attached");
    Require(sceCameraIsAttached(1) == 0, "camera 1 must be reported as not attached");
    Require(sceCameraIsAttached(2) == ErrorParam, "camera index 2 must be rejected");
    Require(sceCameraIsAttached(-1) == ErrorParam, "a negative camera index must be rejected");
    Require(sceCameraGetDeviceID() == ErrorNotInit, "the device id must report NOT_INIT before opening");
    Require(sceCameraGetDeviceIDWithoutOpen() == ErrorNotConnected, "the device id without open must report NOT_CONNECTED");
    Require(sceCameraGetCalibData() == ErrorNotConnected, "calibration data must report NOT_CONNECTED before opening");
    Require(sceCameraIsConfigChangeDone() == 0, "a finished configuration change is reported before opening");
    Require(sceCameraIsConnectedForSystem(0) == ErrorParam, "a zero handle must not be reported as connected");
    Require(sceCameraIsConnectedForSystem(-1) == ErrorParam, "a negative handle must not be reported as connected");
    Require(sceCameraIsConnectedForSystem(1) == 0 && sceCameraIsConnectedForSystem(5) == 0, "any positive handle is reported before opening");
    Require(sceCameraGetCalibDataForEve(0) == ErrorParam && sceCameraGetCalibDataForEve(4) == ErrorParam, "an unsupported eve id must be rejected");
    Require(sceCameraGetCalibDataForEve(2) == ErrorNotConnected && sceCameraGetCalibDataForEve(3) == ErrorNotConnected, "a supported eve id must report NOT_CONNECTED");
    Require(sceCameraGetCalibDataFromDeviceForEve(0) == ErrorParam, "an unsupported device eve id must be rejected");
    Require(sceCameraGetCalibDataFromDeviceForEve(2) == ErrorNotInit && sceCameraGetCalibDataFromDeviceForEve(3) == ErrorNotInit, "a supported device eve id must report NOT_INIT");
    Require(sceCameraGetVrCaptureInfo() == ErrorParam, "vr capture info must be refused before opening");
    {
        alignas(std::uint32_t) std::array<std::uint8_t, 64> mode{};
        for (auto& byte : mode) byte = 0x5A;
        Require(sceCameraGetConnectedDeviceAndDriverMode(nullptr) == ErrorParam, "a null device mode must be rejected");
        std::uint32_t wrongVersion = 12u;
        std::memcpy(mode.data(), &wrongVersion, sizeof(wrongVersion));
        Require(sceCameraGetConnectedDeviceAndDriverMode(mode.data()) == ErrorParam, "a wrong struct version must be rejected");
        for (std::size_t i = 4; i < mode.size(); ++i) Require(mode[i] == 0x5A, "a rejected device mode must not be written");
        std::uint32_t version = 16u;
        std::memcpy(mode.data(), &version, sizeof(version));
        Require(sceCameraGetConnectedDeviceAndDriverMode(mode.data()) == 0, "the connected device mode answers before opening");
        const std::uint32_t expected[4] = {16u, 0u, 0u, 2u};
        for (std::size_t i = 0; i < 4; ++i) {
            std::uint32_t field = 0;
            std::memcpy(&field, mode.data() + 4 * i, sizeof(field));
            Require(field == expected[i], "the device mode fields must match the console");
        }
        for (std::size_t i = 16; i < mode.size(); ++i) Require(mode[i] == 0x5A, "the device mode write must stay within sixteen bytes");
    }
    CheckClosed();
    CheckSystemCalls(false);
    CheckOpen();
    CheckSystemCalls(true);
    RequireNotImplemented([] { sceCameraGetDeviceID(); }, "sceCameraGetDeviceID");
    CheckStart();
    CheckFrames();
    CheckClose();
    CheckMbusAndInertAnswers();
    Require(sceCameraGetCalibData() == ErrorNotConnected, "calibration data must report NOT_CONNECTED after closing");
    return 0;
}
