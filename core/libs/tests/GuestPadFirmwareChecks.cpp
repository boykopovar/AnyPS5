#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

using ReadHistoryFn = int (APS5_VABI*)(std::int32_t, PadHistoryData*, std::uint32_t);
using OpenExt2Fn = int (APS5_VABI*)(std::int32_t, std::int32_t, const void*);

static void Require(bool value) { if (!value) std::abort(); }

template <typename Function, typename Export>
static Function As(Export function) {
    return reinterpret_cast<Function>(function);
}

static std::array<std::uint8_t, 0x80> DefaultExtendedRecord() {
    PadData defaults;
    std::memset(&defaults, 0, sizeof(defaults));
    defaults.left_stick_x = defaults.left_stick_y = defaults.right_stick_x = defaults.right_stick_y = 0x80;
    defaults.orientation_w = 1.0f;
    defaults.acceleration_y = 1.0f;
    std::array<std::uint8_t, 0x80> record{};
    std::memcpy(record.data(), &defaults, sizeof(defaults));
    return record;
}

static void RequireDefaultRecord(const std::array<std::uint8_t, 0x960>& buffer) {
    const auto expected = DefaultExtendedRecord();
    for (std::size_t index = 0; index < expected.size(); ++index) Require(buffer[index] == expected[index]);
    for (std::size_t index = expected.size(); index < buffer.size(); ++index) Require(buffer[index] == 0xab);
}

int main() {
    const auto readHistory = As<ReadHistoryFn>(&scePadReadHistory);
    const auto openExt2 = As<OpenExt2Fn>(&scePadOpenExt2);
    alignas(8) std::array<std::uint8_t, 0x960> buffer{};
    std::array<std::uint8_t, 0x10> param{};
    std::uint32_t capability = 7;
    std::uint64_t count = 7;
    std::uint64_t activeTime = 7;
    std::int32_t deviceId = 7;
    auto* data = buffer.data();

    Require(scePadGetDeviceInfo(0, reinterpret_cast<PadDeviceInfo*>(data)) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetCapability(0, &capability) == PAD_ERROR_NOT_INITIALIZED && capability == 7);
    Require(scePadGetVersionInfo(1, reinterpret_cast<PadVersionInfo*>(data)) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetIdleCount(1) == 0);
    Require(scePadGetControllerIdleCount(1, &count) == PAD_ERROR_NOT_INITIALIZED && count == 7);
    Require(scePadGetActiveTime(1, 0, &activeTime) == PAD_ERROR_NOT_INITIALIZED && activeTime == 7);
    Require(scePadSetPS4BcVibrationMode(0) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetInfoByPortType(1, reinterpret_cast<PadPortInfo*>(data)) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetInfoByPortType(0, reinterpret_cast<PadPortInfo*>(data)) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetInfoByPortType(2, nullptr) == PAD_ERROR_INVALID_ARG && scePadGetInfoByPortType(1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetDeviceId(1, &deviceId) == PAD_ERROR_NOT_INITIALIZED && deviceId == 7);
    Require(scePadReadStateExt(12345, nullptr) == PAD_ERROR_INVALID_ARG);
    buffer.fill(0xab);
    Require(scePadReadStateExt(12345, reinterpret_cast<PadDataExtended*>(data)) == PAD_ERROR_NOT_INITIALIZED);
    RequireDefaultRecord(buffer);
    Require(scePadGetExtensionUnitInfo(1, reinterpret_cast<PadExtensionUnitInfo*>(data)) == PAD_ERROR_NOT_INITIALIZED);
    Require(readHistory(1, reinterpret_cast<PadHistoryData*>(data), 0x960) == PAD_ERROR_NOT_INITIALIZED);
    Require(openExt2(0x10000000, 0x10, param.data()) == PAD_ERROR_NOT_INITIALIZED);

    Require(scePadInit_nid_postfix() == PAD_OK);
    Require(scePadGetDeviceInfo(0, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetCapability(0, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetVersionInfo(1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetControllerIdleCount(0, &count) == PAD_ERROR_INVALID_ARG && scePadGetControllerIdleCount(1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetActiveTime(1, 0, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetActiveTime(12345, 0, reinterpret_cast<std::uint64_t*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    activeTime = 7;
    Require(scePadGetActiveTime(12345, 0, &activeTime) == PAD_ERROR_INVALID_HANDLE && activeTime == 0);
    for (int type : {1, 3, 4, -1}) Require(scePadGetInfoByPortType(type, reinterpret_cast<PadPortInfo*>(data)) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetInfoByPortType(1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetDeviceId(1, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetDeviceId(12345, reinterpret_cast<std::int32_t*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadGetDeviceId(12345, &deviceId) == PAD_ERROR_INVALID_HANDLE && deviceId == -1);
    Require(scePadReadStateExt(12345, nullptr) == PAD_ERROR_INVALID_ARG);
    buffer.fill(0xab);
    Require(scePadReadStateExt(12345, reinterpret_cast<PadDataExtended*>(data)) == PAD_ERROR_INVALID_HANDLE);
    RequireDefaultRecord(buffer);
    errno = 71;
    Require(scePadReadStateExt(12345, reinterpret_cast<PadDataExtended*>(std::uintptr_t{0x10})) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadGetExtensionUnitInfo(1, nullptr) == PAD_ERROR_INVALID_ARG);
    for (std::uint32_t size : {0u, 0x48u, 0x958u, 0x961u}) Require(readHistory(1, reinterpret_cast<PadHistoryData*>(data), size) == PAD_ERROR_INVALID_ARG);
    Require(openExt2(0x10000000, 0x8, param.data()) == PAD_ERROR_INVALID_ARG && openExt2(0x10000000, 0x10, nullptr) == PAD_ERROR_INVALID_ARG);

    const int handle = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);
    Require(scePadReadStateExt(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    return 0;
}
