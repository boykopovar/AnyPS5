#include "SceTypes.hpp"
#include "GuardedBuffer.hpp"
#include "prx/libScePad/include/ControllerAssignment.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

static_assert(sizeof(PadTouchPadInformation) == 8);
static_assert(offsetof(PadTouchPadInformation, pixelDensity) == 0);
static_assert(offsetof(PadTouchPadInformation, resolution) == 4);

static_assert(sizeof(PadStickInformation) == 2);
static_assert(offsetof(PadStickInformation, deadZoneLeft) == 0);
static_assert(offsetof(PadStickInformation, deadZoneRight) == 1);

static_assert(sizeof(PadControllerInformation) == 28);
static_assert(offsetof(PadControllerInformation, touchPadInfo) == 0);
static_assert(offsetof(PadControllerInformation, stickInfo) == 8);
static_assert(offsetof(PadControllerInformation, connectionType) == 10);
static_assert(offsetof(PadControllerInformation, connectedCount) == 11);
static_assert(offsetof(PadControllerInformation, connected) == 12);
static_assert(offsetof(PadControllerInformation, pad) == 13);
static_assert(offsetof(PadControllerInformation, deviceClass) == 16);
static_assert(offsetof(PadControllerInformation, reserve) == 20);

static_assert(sizeof(PadDeviceClassExtendedInformation) == 20);
static_assert(offsetof(PadDeviceClassExtendedInformation, deviceClass) == 0);

static void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

int main() {
    constexpr int errorNotInitialized = static_cast<int>(0x80920005u);
    constexpr int errorInvalidArg = -2137915391;
    constexpr int errorInvalidHandle = -2137915389;
    constexpr int errorDeviceNotConnected = static_cast<int>(0x80920007u);
    constexpr int errorAlreadyOpened = static_cast<int>(0x80920004u);
    constexpr int errorNotPermitted = static_cast<int>(0x80920101u);

    PadControllerInformation preInfo{};
    for (int handle : {-9999, -1, 0, 1, 2, 0x10, 0x20, 9999}) {
        Require(scePadGetControllerInformation(handle, &preInfo) == errorNotInitialized);
        Require(scePadGetControllerInformation(handle, nullptr) == errorNotInitialized);
    }

    int preType = -1;
    Require(scePadGetControllerType(1, &preType) == errorNotInitialized && preType == -1);
    Require(scePadGetControllerType(1, nullptr) == errorNotInitialized);
    Require(scePadGetControllerType(-1, &preType) == errorNotInitialized);

    Require(scePadIsSupportedAudioFunction(1) == errorNotInitialized);
    Require(scePadIsSupportedAudioFunction(-1) == errorNotInitialized);

    std::uint64_t preBaddr = 0;
    Require(scePadGetBluetoothAddress(1, &preBaddr) == errorNotInitialized);
    Require(scePadGetBluetoothAddress(1, nullptr) == errorNotInitialized);

    std::array<std::uint8_t, 64> unitBuf{};
    Require(scePadGetExtensionUnitInfo(1, reinterpret_cast<PadExtensionUnitInfo*>(unitBuf.data())) == errorNotInitialized);
    Require(scePadGetExtensionUnitInfo(1, nullptr) == errorNotInitialized);

    std::uint32_t preAcc = 999;
    Require(scePadGetAccessibilityControllerState(1, &preAcc) == errorNotInitialized && preAcc == 999);
    Require(scePadGetAccessibilityControllerState(1, nullptr) == errorNotInitialized);

    GuardedBuffer prefix;
    std::memset(prefix.At(7), 0, 7);
    prefix.ReadOnly();
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, prefix.At(6)) == errorNotInitialized);
    const std::array<std::uint8_t, 16> extParam{};
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr) == errorNotInitialized);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, extParam.data()) == errorNotInitialized);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_STANDARD, 0, extParam.data()) == errorNotInitialized);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 1, extParam.data()) == errorNotInitialized);
    Require(scePadOpenExt(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, extParam.data()) == errorNotInitialized);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_STANDARD, 0, reinterpret_cast<const void*>(0x10)) == errorNotInitialized);

    std::array<std::uint8_t, 0x10> ext2Param{};
    Require(scePadOpenExt2(0x10000000, 0x10, ext2Param.data()) == errorNotInitialized);

    std::uint32_t preCap = 0;
    Require(scePadGetCapability(0, &preCap) == errorNotInitialized);

    Require(scePadEnableExtensionPort(true) == PAD_OK);
    Require(scePadEnableExtensionPort(false) == PAD_OK);

    Require(scePadInit_nid_postfix() == PAD_OK);

    Require(scePadEnableExtensionPort(true) == PAD_OK);
    Require(scePadEnableExtensionPort(false) == PAD_OK);

    for (int handle : {-9999, -1, 0, 1, 0x20, 9999}) {
        std::array<std::uint8_t, 64> extCheckBuf{};
        Require(scePadGetExtControllerInformation(handle, nullptr) == errorInvalidArg);
        Require(scePadGetExtControllerInformation(handle, extCheckBuf.data()) == errorInvalidHandle);
    }

    Require(scePadGetExtensionUnitInfo(1, nullptr) == errorInvalidArg);
    bool threwExtensionUnit = false;
    try {
        scePadGetExtensionUnitInfo(1, reinterpret_cast<PadExtensionUnitInfo*>(unitBuf.data()));
    } catch (const std::runtime_error&) {
        threwExtensionUnit = true;
    }
    Require(threwExtensionUnit);

    bool threwExtensionReport = false;
    try {
        scePadSetExtensionReport(1, nullptr);
    } catch (const std::runtime_error&) {
        threwExtensionReport = true;
    }
    Require(threwExtensionReport);

    Require(scePadGetCapability(0, nullptr) == errorInvalidArg);
    bool threwCapability = false;
    try {
        std::uint32_t c = 0;
        scePadGetCapability(0, &c);
    } catch (const std::runtime_error&) {
        threwCapability = true;
    }
    Require(threwCapability);

    bool threwLicense = false;
    try {
        scePadGetLicenseControllerInformation(1, nullptr);
    } catch (const std::runtime_error&) {
        threwLicense = true;
    }
    Require(threwLicense);

    errno = 71;
    const int readOnlyExt = scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, prefix.At(7));
    Require(readOnlyExt >= PAD_EXT_HANDLE);
    Require(errno == 71);
    Require(scePadClose_nid_postfix(readOnlyExt) == PAD_OK);
    const std::array<std::uint8_t, 7> acrossSignBit{0, 0, 0xff, 0x7f, 0, 0x80, 1};
    const std::array<std::uint8_t, 16> singleProduct{0xff, 0xff, 0x34, 0x12, 0x34, 0x12, 3, 0xff};
    const std::array<std::uint8_t, 16> acrossByteBoundary{0, 0, 0xff, 0, 0, 1, 2};
    for (const std::uint8_t* valid : {acrossSignBit.data(), singleProduct.data(), acrossByteBoundary.data()}) {
        const int ext = scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, valid);
        Require(ext >= PAD_EXT_HANDLE);
        Require(scePadClose_nid_postfix(ext) == PAD_OK);
    }
    Require(scePadOpenExt(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, extParam.data()) == errorInvalidArg);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_VR_FIRST, 0, extParam.data()) == errorInvalidArg);
    for (const int type : {PAD_PORT_TYPE_STANDARD, PAD_PORT_TYPE_SPECIAL}) {
        Require(scePadOpenExt(0x10000000, type, 0, nullptr) == errorInvalidArg);
        Require(scePadOpenExt(0x10000000, type, 1, extParam.data()) == errorInvalidArg);
        Require(scePadOpenExt(0x10000000, type, -1, extParam.data()) == errorInvalidArg);
        auto invalid = singleProduct;
        invalid[2] = 0x35;
        Require(scePadOpenExt(0x10000000, type, 0, invalid.data()) == errorInvalidArg);
        invalid[2] = 0;
        invalid[3] = 0x80;
        Require(scePadOpenExt(0x10000000, type, 0, invalid.data()) == errorInvalidArg);
        invalid = extParam;
        for (const int kind : {4, 255}) {
            invalid[6] = static_cast<std::uint8_t>(kind);
            Require(scePadOpenExt(0x10000000, type, 0, invalid.data()) == errorInvalidArg);
        }
        errno = 71;
        Require(scePadOpenExt(0x10000000, type, 0, prefix.At(6)) == errorInvalidArg);
        Require(errno == 71);
        Require(scePadOpenExt(0x10000000, type, 0, reinterpret_cast<const void*>(0x10)) == errorInvalidArg);
        Require(errno == 71);
    }
    const int extSpecial = scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, extParam.data());
    Require(extSpecial >= PAD_EXT_HANDLE);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, extParam.data()) == errorAlreadyOpened);
    Require(scePadClose_nid_postfix(extSpecial) == PAD_OK);
    const int extStandard = scePadOpenExt(0x10000000, PAD_PORT_TYPE_STANDARD, 0, extParam.data());
    Require(extStandard >= PAD_EXT_HANDLE);
    Require(extStandard != PAD_HANDLE_BASE);
    Require(scePadOpenExt(0x10000000, PAD_PORT_TYPE_STANDARD, 0, extParam.data()) == errorAlreadyOpened);
    Require(scePadClose_nid_postfix(extStandard) == PAD_OK);

    Require(scePadOpenExt2(0x10000000, 0x08, ext2Param.data()) == errorInvalidArg);
    Require(scePadOpenExt2(0x10000000, 0x10, nullptr) == errorInvalidArg);
    bool threwOpenExt2 = false;
    try {
        scePadOpenExt2(0x10000000, 0x10, ext2Param.data());
    } catch (const std::runtime_error&) {
        threwOpenExt2 = true;
    }
    Require(threwOpenExt2);

    const int standard = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(standard > 0);

    const int special = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);

    Require(scePadIsValidHandle(standard, PAD_PORT_TYPE_STANDARD));
    Require(!scePadIsValidHandle(standard, PAD_PORT_TYPE_SPECIAL));
    Require(scePadIsValidHandle(special, PAD_PORT_TYPE_SPECIAL));
    Require(!scePadIsValidHandle(special, PAD_PORT_TYPE_STANDARD));

    Require(scePadGetControllerInformation(standard, nullptr) == errorInvalidArg);
    Require(scePadGetControllerInformation(special, nullptr) == errorInvalidArg);

    PadSetPortConnected_nid_postfix(0, true);
    PadControllerInformation standardInfo{};
    std::memset(&standardInfo, 0xaa, sizeof(standardInfo));
    Require(scePadGetControllerInformation(standard, &standardInfo) == PAD_OK);
    Require(standardInfo.touchPadInfo.pixelDensity == 44.86f);
    Require(standardInfo.touchPadInfo.resolution.x == kTouchPadWidth);
    Require(standardInfo.touchPadInfo.resolution.y == kTouchPadHeight);
    Require(standardInfo.stickInfo.deadZoneLeft == 13);
    Require(standardInfo.stickInfo.deadZoneRight == 13);
    Require(standardInfo.connectionType == PAD_CONNECTION_TYPE_LOCAL);
    Require(standardInfo.connectedCount == 1);
    Require(standardInfo.connected == true);
    Require(standardInfo.deviceClass == PAD_DEVICE_CLASS_STANDARD);
    Require(standardInfo.pad[0] == 0 && standardInfo.pad[1] == 0 && standardInfo.pad[2] == 0);
    for (std::size_t i = 0; i < sizeof(standardInfo.reserve); ++i) {
        Require(standardInfo.reserve[i] == 0);
    }

    PadSetPortConnected_nid_postfix(0, false);
    std::memset(&standardInfo, 0x55, sizeof(standardInfo));
    Require(scePadGetControllerInformation(standard, &standardInfo) == PAD_OK);
    Require(!standardInfo.connected);
    Require(standardInfo.connectedCount == 1);
    Require(standardInfo.deviceClass == PAD_DEVICE_CLASS_STANDARD);
    Require(standardInfo.touchPadInfo.pixelDensity == 44.86f);
    Require(standardInfo.touchPadInfo.resolution.x == kTouchPadWidth);
    Require(standardInfo.touchPadInfo.resolution.y == kTouchPadHeight);
    Require(standardInfo.stickInfo.deadZoneLeft == 13);
    Require(standardInfo.stickInfo.deadZoneRight == 13);
    PadSetPortConnected_nid_postfix(0, true);

    PadControllerInformation specialInfo{};
    std::memset(&specialInfo, 0xff, sizeof(specialInfo));
    Require(scePadGetControllerInformation(special, &specialInfo) == PAD_OK);
    const PadControllerInformation zeroExpected{};
    Require(std::memcmp(&specialInfo, &zeroExpected, sizeof(PadControllerInformation)) == 0);

    Require(scePadGetControllerType(standard, nullptr) == errorInvalidArg);
    Require(scePadGetControllerType(special, nullptr) == errorInvalidArg);
    Require(scePadGetControllerType(-1, nullptr) == errorInvalidArg);

    int ctrlType = -1;
    Require(scePadGetControllerType(-1, &ctrlType) == errorInvalidHandle);
    Require(scePadGetControllerType(standard, &ctrlType) == PAD_OK && ctrlType == PAD_CONTROLLER_TYPE_DUAL_SENSE);
    ctrlType = -1;
    Require(scePadGetControllerType(special, &ctrlType) == PAD_OK && ctrlType == PAD_CONTROLLER_TYPE_UNKNOWN);

    Require(!scePadIsDS4Connected(standard));
    Require(!scePadIsBlasterConnected(standard));
    Require(!scePadIsMoveConnected(standard));
    Require(!scePadIsDS4Connected(special));
    Require(!scePadIsBlasterConnected(special));
    Require(!scePadIsMoveConnected(special));
    Require(!scePadIsDS4Connected(-1));
    Require(!scePadIsBlasterConnected(0));
    Require(!scePadIsMoveConnected(9999));

    Require(scePadIsRemoteController(-1, nullptr) == errorInvalidArg);
    Require(scePadIsRemoteController(standard, nullptr) == errorInvalidArg);
    bool remoteFlag = true;
    Require(scePadIsRemoteController(standard, &remoteFlag) == PAD_OK && !remoteFlag);
    remoteFlag = true;
    Require(scePadIsRemoteController(special, &remoteFlag) == PAD_OK && !remoteFlag);

    Require(scePadIsLightBarBaseBrightnessControllable(-1) == errorInvalidHandle);
    Require(scePadIsLightBarBaseBrightnessControllable(standard) == 1);
    Require(scePadIsLightBarBaseBrightnessControllable(special) == 0);

    Require(scePadIsSupportedAudioFunction(-1) == errorInvalidHandle);
    Require(scePadIsSupportedAudioFunction(special) == errorDeviceNotConnected);
    Require(scePadIsSupportedAudioFunction(standard) == 1);
    PadSetPortConnected_nid_postfix(0, false);
    Require(scePadIsSupportedAudioFunction(standard) == errorDeviceNotConnected);
    PadSetPortConnected_nid_postfix(0, true);
    Require(scePadIsSupportedAudioFunction(standard) == 1);

    PadDeviceClassExtendedInformation devClassInfo{};
    Require(scePadDeviceClassGetExtendedInformation(-1, &devClassInfo) == errorInvalidHandle);
    Require(scePadDeviceClassGetExtendedInformation(standard, nullptr) == errorInvalidArg);
    Require(scePadDeviceClassGetExtendedInformation(standard, &devClassInfo) == PAD_OK);
    Require(devClassInfo.deviceClass == PAD_DEVICE_CLASS_STANDARD);
    Require(scePadDeviceClassGetExtendedInformation(special, &devClassInfo) == PAD_OK);
    Require(devClassInfo.deviceClass == -1);

    PadData sampleData{};
    sampleData.connected = true;
    PadDeviceClassData classParsed{};
    Require(scePadDeviceClassParseData(-1, &sampleData, &classParsed) == errorInvalidHandle);
    Require(scePadDeviceClassParseData(standard, nullptr, &classParsed) == errorInvalidArg);
    Require(scePadDeviceClassParseData(standard, &sampleData, nullptr) == errorInvalidArg);
    Require(scePadDeviceClassParseData(standard, &sampleData, &classParsed) == PAD_OK);
    Require(classParsed.deviceClass == PAD_DEVICE_CLASS_STANDARD && classParsed.dataValid);
    sampleData.connected = false;
    Require(scePadDeviceClassParseData(standard, &sampleData, &classParsed) == PAD_OK);
    Require(!classParsed.dataValid);
    Require(scePadDeviceClassParseData(special, &sampleData, &classParsed) == PAD_OK);
    Require(classParsed.deviceClass == 0 && !classParsed.dataValid);

    Require(scePadGetExtControllerInformation(-1, nullptr) == errorInvalidArg);
    Require(scePadGetExtControllerInformation(standard, nullptr) == errorInvalidArg);
    Require(scePadGetExtControllerInformation(special, nullptr) == errorInvalidArg);

    std::array<std::uint8_t, 64> extBuf{};
    extBuf.fill(0xee);
    Require(scePadGetExtControllerInformation(standard, extBuf.data()) == errorNotPermitted);
    for (std::uint8_t b : extBuf) {
        Require(b == 0xee);
    }

    extBuf.fill(0xee);
    Require(scePadGetExtControllerInformation(special, extBuf.data()) == PAD_OK);
    for (std::size_t i = 0; i < 0x2c; ++i) {
        Require(extBuf[i] == 0);
    }
    for (std::size_t i = 0x2c; i < extBuf.size(); ++i) {
        Require(extBuf[i] == 0xee);
    }

    std::uint32_t acc = 888;
    Require(scePadGetAccessibilityControllerState(standard, nullptr) == errorInvalidArg);
    Require(scePadGetAccessibilityControllerState(-1, &acc) == errorInvalidHandle);
    Require(scePadGetAccessibilityControllerState(standard, &acc) == PAD_OK && acc == 0);
    acc = 888;
    Require(scePadGetAccessibilityControllerState(special, &acc) == PAD_OK && acc == 0);

    std::uint64_t baddr = 0;
    Require(scePadGetBluetoothAddress(standard, nullptr) == errorInvalidArg);
    Require(scePadGetBluetoothAddress(-1, &baddr) == errorInvalidHandle);
    Require(scePadGetBluetoothAddress(standard, &baddr) == errorDeviceNotConnected);
    Require(scePadGetBluetoothAddress(special, &baddr) == errorDeviceNotConnected);

    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadClose_nid_postfix(special) == errorInvalidHandle);
    Require(scePadGetControllerInformation(special, &specialInfo) == errorInvalidHandle);
    Require(scePadGetExtControllerInformation(special, extBuf.data()) == errorInvalidHandle);
    Require(scePadGetControllerType(special, &ctrlType) == errorInvalidHandle);
    Require(scePadIsLightBarBaseBrightnessControllable(special) == errorInvalidHandle);
    Require(scePadIsRemoteController(special, &remoteFlag) == errorInvalidHandle);
    Require(scePadGetAccessibilityControllerState(special, &acc) == errorInvalidHandle);

    Require(scePadClose_nid_postfix(standard) == PAD_OK);
    Require(scePadGetControllerInformation(standard, &standardInfo) == errorInvalidHandle);
    Require(scePadGetControllerType(standard, &ctrlType) == errorInvalidHandle);
    Require(scePadIsLightBarBaseBrightnessControllable(standard) == errorInvalidHandle);
    Require(scePadGetExtControllerInformation(standard, extBuf.data()) == errorInvalidHandle);
    Require(scePadGetBluetoothAddress(standard, &baddr) == errorInvalidHandle);

    Pad::ControllerAssignment assignment;
    const std::array<bool, Pad::ControllerAssignmentSlots> noneOccupied{};
    Require(assignment.SelectSlot("SN-A", noneOccupied) == 0);
    assignment.Connect(0, "SN-A");
    Require(assignment.SelectSlot("SN-B", noneOccupied) == 1);
    assignment.Connect(1, "SN-B");
    Require(assignment.SelectSlot("SN-C", noneOccupied) == 2);
    assignment.Connect(2, "SN-C");
    Require(assignment.SelectSlot("SN-D", noneOccupied) == 3);
    assignment.Connect(3, "SN-D");
    Require(assignment.SelectSlot("SN-E", noneOccupied) == -1);
    assignment.Disconnect(0);
    Require(assignment.SelectSlot("SN-E", noneOccupied) == 0);

    Pad::ControllerAssignment configuredAssignment(Pad::ControllerSerials{"SN-CFG", "", "", ""});
    configuredAssignment.Connect(0, "SN-OTHER");
    Require(configuredAssignment.SelectSlot("SN-CFG", noneOccupied) == -1);
    Require(configuredAssignment.SelectSlot("SN-NEW", noneOccupied) == 1);
    configuredAssignment.Disconnect(0);
    Require(configuredAssignment.SelectSlot("SN-CFG", noneOccupied) == 0);

    return 0;
}
