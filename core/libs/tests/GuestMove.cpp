#include "prx/libSceMove/include/Api.hpp"
#include "ProcessParametersFixture.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool value) { if (!value) std::abort(); }

constexpr int kOk = 0;
constexpr int kNoControllerConnected = 1;
constexpr int kNotInit = static_cast<int>(0x80EE0001);
constexpr int kAlreadyInit = static_cast<int>(0x80EE0002);
constexpr int kInvalidArg = static_cast<int>(0x80EE0003);
constexpr int kInvalidHandle = static_cast<int>(0x80EE0004);
constexpr int kMaxCombined = static_cast<int>(0x80EE0005);
constexpr int kInvalidPort = static_cast<int>(0x80EE0006);
constexpr int kAlreadyOpened = static_cast<int>(0x80EE0007);
constexpr std::int32_t kUserId = 0x10000000;
constexpr std::int32_t kInvalidUserId = -1;
constexpr std::int32_t kFirstHandle = 0x30B0100;
constexpr std::int32_t kHandleStep = 0x100;
constexpr std::uint8_t kFill = 0x5A;
constexpr std::uint32_t kLastSdkAllowingNullData = 0x03ffffff;
constexpr std::uint32_t kFirstSdkRequiringData = 0x04000000;

alignas(16) std::array<std::byte, 0x40> process{};

void InstallProcessParameters() {
    const std::uint64_t size = process.size();
    const std::uint32_t magic = 0x4942524f;
    std::memcpy(process.data(), &size, sizeof(size));
    std::memcpy(process.data() + 8, &magic, sizeof(magic));
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
}

void SetCompiledSdkVersion(std::uint32_t version) {
    std::memcpy(process.data() + 0x10, &version, sizeof(version));
}

struct Buffer {
    std::uint8_t bytes[128];

    Buffer() { std::memset(bytes, kFill, sizeof(bytes)); }

    bool Untouched() const {
        for (std::uint8_t byte : bytes) {
            if (byte != kFill) return false;
        }
        return true;
    }
};

template <typename TCall>
bool Throws(TCall call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void RequireNotInit(std::int32_t handle) {
    Buffer buffer;
    std::int32_t count = -7;
    Require(sceMoveOpen(kUserId, 0, 0) == kNotInit);
    Require(sceMoveClose(handle) == kNotInit);
    Require(sceMoveGetDeviceInfo(handle, buffer.bytes) == kNotInit);
    Require(sceMoveGetExtensionPortInfo(handle, buffer.bytes) == kNotInit);
    Require(sceMoveReadStateLatest(handle, buffer.bytes) == kNotInit);
    Require(sceMoveReadStateRecent(handle, 0, buffer.bytes, &count) == kNotInit);
    SetCompiledSdkVersion(kLastSdkAllowingNullData);
    Require(sceMoveReadStateRecent(handle, 0, nullptr, &count) == kNotInit);
    SetCompiledSdkVersion(kFirstSdkRequiringData);
    Require(sceMoveSetVibration(handle, 0xFF) == kNotInit);
    Require(sceMoveSetLightSphere(handle, 0xFF, 0, 0) == kNotInit);
    Require(sceMoveResetLightSphere(handle) == kNotInit);
    std::uint64_t address = 0x5a5a5a5a5a5a5a5a;
    std::uint32_t deviceId = 0x5a5a5a5a;
    Require(sceMoveGetBluetoothAddress(handle, &address) == kNotInit);
    Require(sceMoveGetBluetoothAddress(handle, nullptr) == kNotInit);
    Require(sceMoveGetCalibrationInfo(handle, buffer.bytes) == kNotInit);
    Require(sceMoveGetCalibrationInfo(handle, nullptr) == kNotInit);
    Require(sceMoveGetDeviceId(handle, &deviceId) == kNotInit);
    Require(sceMoveGetDeviceId(handle, nullptr) == kNotInit);
    Require(sceMoveIsReproductionModel(handle) == kNotInit);
    Require(sceMoveIsValidHandle(handle) == 0);
    Require(sceMoveReadStateRecentForTracker(handle, 0, buffer.bytes, nullptr) == kNotInit);
    Require(sceMoveSetCalibrationMode(handle, 1) == kNotInit);
    Require(address == 0x5a5a5a5a5a5a5a5a && deviceId == 0x5a5a5a5a);
    Require(sceMoveSetExtensionPortOutput(handle, nullptr) == kNotInit);
    Require(sceMoveSetLightSphereForTracker(handle, 0, 0, 0) == kNotInit);
    Require(sceMoveWriteCalibrationInfo(handle, nullptr) == kNotInit);
    Require(sceMoveTerm() == kNotInit);
    Require(buffer.Untouched());
    Require(count == -7);
}

void RequireUnknownHandle(std::int32_t handle) {
    Buffer buffer;
    std::int32_t count = -7;
    Require(sceMoveClose(handle) == kInvalidHandle);
    Require(sceMoveGetDeviceInfo(handle, buffer.bytes) == kInvalidHandle);
    Require(sceMoveGetExtensionPortInfo(handle, buffer.bytes) == kInvalidHandle);
    Require(sceMoveReadStateLatest(handle, buffer.bytes) == kInvalidHandle);
    Require(sceMoveReadStateRecent(handle, 0, buffer.bytes, &count) == kInvalidHandle);
    Require(count == 0);
    count = -7;
    Require(sceMoveSetVibration(handle, 0xFF) == kInvalidHandle);
    Require(sceMoveSetLightSphere(handle, 0xFF, 0, 0) == kInvalidHandle);
    Require(sceMoveResetLightSphere(handle) == kInvalidHandle);
    Require(sceMoveGetDeviceInfo(handle, nullptr) == kInvalidArg);
    Require(sceMoveGetExtensionPortInfo(handle, nullptr) == kInvalidArg);
    Require(sceMoveReadStateLatest(handle, nullptr) == kInvalidArg);
    Require(sceMoveReadStateRecent(handle, -1, buffer.bytes, &count) == kInvalidArg);
    Require(sceMoveReadStateRecent(handle, 0, buffer.bytes, nullptr) == kInvalidArg);
    std::uint64_t address = 0x5a5a5a5a5a5a5a5a;
    std::uint32_t deviceId = 0x5a5a5a5a;
    Require(sceMoveGetBluetoothAddress(handle, &address) == kInvalidHandle);
    Require(sceMoveGetBluetoothAddress(handle, nullptr) == kInvalidArg);
    Require(sceMoveGetCalibrationInfo(handle, buffer.bytes) == kInvalidHandle);
    Require(sceMoveGetCalibrationInfo(handle, nullptr) == kInvalidArg);
    Require(sceMoveGetDeviceId(handle, &deviceId) == kInvalidHandle);
    Require(sceMoveGetDeviceId(handle, nullptr) == kInvalidArg);
    Require(sceMoveSetCalibrationMode(handle, 1) == kInvalidHandle);
    Require(sceMoveIsValidHandle(handle) == 0);
    Require(address == 0x5a5a5a5a5a5a5a5a && deviceId == 0x5a5a5a5a);
    Require(buffer.Untouched());
    Require(count == -7);
}

}

int main() {
    InstallProcessParameters();
    SetCompiledSdkVersion(kFirstSdkRequiringData);
    RequireNotInit(kFirstHandle);

    Require(sceMoveInit() == kOk);
    Require(sceMoveInit() == kAlreadyInit);

    RequireUnknownHandle(0);
    RequireUnknownHandle(-1);
    RequireUnknownHandle(kFirstHandle);

    Require(sceMoveOpen(kInvalidUserId, 0, 0) == kInvalidPort);
    Require(sceMoveOpen(kInvalidUserId, 0, 1) == kInvalidPort);
    Require(sceMoveOpen(kUserId, 1, 0) == kInvalidPort);
    Require(sceMoveOpen(kUserId, -1, 0) == kInvalidPort);

    const std::int32_t first = sceMoveOpen(kUserId, 0, 0);
    const std::int32_t second = sceMoveOpen(kUserId, 0, 1);
    Require(first == kFirstHandle);
    Require(second == kFirstHandle + kHandleStep);
    Require(sceMoveOpen(kUserId, 0, 0) == kAlreadyOpened);
    Require(sceMoveOpen(kUserId, 0, 1) == kAlreadyOpened);
    Require(sceMoveOpen(kUserId + 1, 0, 2) == kInvalidPort);

    Require(sceMoveGetDeviceInfo(first, nullptr) == kInvalidArg);
    Require(sceMoveGetExtensionPortInfo(first, nullptr) == kInvalidArg);
    Require(sceMoveReadStateLatest(first, nullptr) == kInvalidArg);

    Buffer buffer;
    std::int32_t count = -7;
    std::uint64_t address = 0x5a5a5a5a5a5a5a5a;
    std::uint32_t deviceId = 0x5a5a5a5a;
    Require(sceMoveReadStateRecent(first, -1, buffer.bytes, &count) == kInvalidArg);
    Require(sceMoveReadStateRecent(first, 0, nullptr, &count) == kInvalidArg);
    Require(sceMoveReadStateRecent(first, 0, buffer.bytes, nullptr) == kInvalidArg);

    SetCompiledSdkVersion(kLastSdkAllowingNullData);
    Require(sceMoveReadStateRecent(first, 0, nullptr, &count) == kNoControllerConnected);
    Require(sceMoveReadStateRecent(first, -1, nullptr, &count) == kInvalidArg);
    Require(sceMoveReadStateRecent(first, 0, nullptr, nullptr) == kInvalidArg);
    Require(sceMoveReadStateRecent(first + 1, 0, nullptr, &count) == kInvalidHandle);
    Require(count == 0);
    count = -7;
    SetCompiledSdkVersion(kFirstSdkRequiringData);
    Require(sceMoveReadStateRecent(first, 0, nullptr, &count) == kInvalidArg);

    Require(sceMoveGetDeviceInfo(first, buffer.bytes) == kNoControllerConnected);
    Require(sceMoveGetExtensionPortInfo(first, buffer.bytes) == kNoControllerConnected);
    Require(sceMoveReadStateLatest(first, buffer.bytes) == kNoControllerConnected);
    Require(sceMoveReadStateRecent(first, 0, buffer.bytes, &count) == kNoControllerConnected);
    Require(buffer.Untouched());
    Require(count == -7);

    Require(sceMoveSetVibration(first, 0xFF) == kNoControllerConnected);
    Require(sceMoveSetLightSphere(first, 0, 0xFF, 0) == kNoControllerConnected);
    Require(sceMoveResetLightSphere(first) == kOk);
    Require(sceMoveIsValidHandle(first) == 1);
    Require(sceMoveIsValidHandle(second) == 1);
    Require(sceMoveIsValidHandle(first + 1) == 0);
    Require(sceMoveSetCalibrationMode(first, 1) == kOk);
    Require(sceMoveSetCalibrationMode(first, -5) == kOk);
    Require(sceMoveGetBluetoothAddress(first, nullptr) == kInvalidArg);
    Require(sceMoveGetBluetoothAddress(first, reinterpret_cast<uint64_t*>(0x10)) == kInvalidArg);
    Require(sceMoveGetCalibrationInfo(first, nullptr) == kInvalidArg);
    Require(sceMoveGetDeviceId(first, nullptr) == kInvalidArg);
    Require(sceMoveGetDeviceId(first, reinterpret_cast<uint32_t*>(0x10)) == kInvalidArg);
    Require(sceMoveReadStateRecent(first, 0, buffer.bytes, reinterpret_cast<int32_t*>(0x10)) == kInvalidArg);
    Require(sceMoveGetBluetoothAddress(first, &address) == kNoControllerConnected && address == 0x5a5a5a5a5a5a5a5a);
    Require(sceMoveGetCalibrationInfo(first, buffer.bytes) == kNoControllerConnected && buffer.Untouched());
    Require(sceMoveGetDeviceId(first, &deviceId) == kNoControllerConnected && deviceId == 0x5a5a5a5a);

    Require(sceMoveSetLightSphereForTracker(first, 0, 0xFF, 0) == kNoControllerConnected);
    Require(sceMoveSetLightSphereForTracker(first + 1, 0, 0xFF, 0) == kInvalidHandle);
    Require(sceMoveReadStateRecentForTracker(first, -1, buffer.bytes, &count) == kInvalidArg);
    Require(sceMoveReadStateRecentForTracker(first, 0, buffer.bytes, nullptr) == kInvalidArg);
    count = -7;
    Require(sceMoveReadStateRecentForTracker(first + 1, 0, buffer.bytes, &count) == kInvalidHandle);
    Require(count == 0);
    count = -7;
    Require(sceMoveReadStateRecentForTracker(first, 0, buffer.bytes, &count) == kNoControllerConnected && buffer.Untouched());
    Require(sceMoveSetExtensionPortOutput(first, nullptr) == kInvalidArg);
    Require(sceMoveSetExtensionPortOutput(first + 1, buffer.bytes) == kInvalidHandle);
    Require(sceMoveSetExtensionPortOutput(first, buffer.bytes) == kNoControllerConnected && buffer.Untouched());
    Require(sceMoveWriteCalibrationInfo(first, nullptr) == kInvalidArg);
    Require(sceMoveWriteCalibrationInfo(first + 1, buffer.bytes) == kInvalidHandle);
    Require(sceMoveWriteCalibrationInfo(first, buffer.bytes) == kNoControllerConnected && buffer.Untouched());
    Require(sceMoveIsReproductionModel(first + 1) == kInvalidPort);
    Require(sceMoveIsReproductionModel(0) == kInvalidPort);
    Require(sceMoveIsReproductionModel(first) == 0);
    Require(sceMoveIsReproductionModel(second) == 0);

    Require(sceMoveClose(first) == kOk);
    RequireUnknownHandle(first);
    Require(sceMoveIsReproductionModel(first) == kInvalidPort);
    const std::int32_t reopened = sceMoveOpen(kUserId, 0, 0);
    Require(reopened == kFirstHandle + 2 * kHandleStep);
    Require(sceMoveIsReproductionModel(reopened) == 0);
    Require(sceMoveClose(reopened) == kOk);
    Require(sceMoveIsReproductionModel(reopened) == kInvalidPort);
    Require(sceMoveSetVibration(second, 0) == kNoControllerConnected);
    Require(sceMoveTerm() == kOk);

    RequireNotInit(second);

    Require(sceMoveInit() == kOk);
    RequireUnknownHandle(second);
    const std::int32_t third = sceMoveOpen(kUserId, 0, 0);
    Require(third == kFirstHandle + 3 * kHandleStep);
    Require(sceMoveClose(third) == kOk);

    SetCompiledSdkVersion(kLastSdkAllowingNullData);
    std::array<std::int32_t, 8> slots{};
    int slotIndex = 0;
    for (int t = 0; t < 2; ++t) {
        for (int i = 0; i < 4; ++i) {
            slots[slotIndex++] = sceMoveOpen(kUserId, t, i);
        }
    }
    for (const auto h : slots) Require(h > 0);
    Require(sceMoveOpen(kUserId, 0, 0) == kAlreadyOpened);
    Require(sceMoveOpen(kUserId + 1, 0, 4) == kInvalidPort);
    Require(sceMoveOpen(kUserId, 2, 0) == kMaxCombined);
    for (const auto h : slots) Require(sceMoveClose(h) == kOk);
    SetCompiledSdkVersion(kFirstSdkRequiringData);

    Require(sceMoveTerm() == kOk);
}
