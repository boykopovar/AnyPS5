#include "SceTypes.hpp"
#include "ProcessParametersFixture.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string_view>

namespace {

constexpr int kInvalidArg = static_cast<int>(0x80920001u);
constexpr int kInvalidHandle = static_cast<int>(0x80920003u);
constexpr int kNotInitialized = static_cast<int>(0x80920005u);
constexpr std::uint8_t kFill = 0x5a;
constexpr std::size_t kDeviceInformationSize = 0x20;
constexpr int kFirstUser = 0x10000000;
constexpr int kFirstPort = 0;
constexpr int kSecondPort = 1;
constexpr std::uintptr_t kUnmappedAddress = 0x10;
constexpr int kCallerErrno = 71;
constexpr std::uint32_t kLastSdkWithThreeVibrationModes = 0x07ffffff;
constexpr std::uint32_t kFirstSdkWithFiveVibrationModes = 0x08000000;

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

void SetCompiledSdkVersion(std::uint32_t version) {
    Require(ProcessParametersFixture::SetCompiledSdkVersion(version));
}

template <std::size_t Size>
bool Filled(const std::array<std::uint8_t, Size>& bytes) {
    for (std::uint8_t byte : bytes) {
        if (byte != kFill) return false;
    }
    return true;
}

bool RestRecord(const std::array<std::uint8_t, sizeof(PadVrControllerData)>& bytes) {
    std::array<std::uint8_t, sizeof(PadVrControllerData)> expected{};
    expected[4] = 0x80;
    expected[5] = 0x80;
    const float one = 1.0f;
    std::memcpy(expected.data() + 0x18, &one, sizeof(one));
    return bytes == expected;
}

std::array<std::uint8_t, 120> Effects(std::uint8_t mask) {
    std::array<std::uint8_t, 120> effects{};
    effects[0] = mask;
    return effects;
}

std::array<std::uint8_t, 56> VrEffect(std::uint32_t mode, std::initializer_list<std::uint8_t> values) {
    std::array<std::uint8_t, 56> effect{};
    std::memcpy(effect.data(), &mode, sizeof(mode));
    std::size_t index = 8;
    for (std::uint8_t value : values) effect[index++] = value;
    return effect;
}

void RequireAnswers(int handle, int status) {
    Require(scePadVrControllerSetVibration(handle, 0) == status);
    Require(scePadVrControllerSetVibration(handle, 0xff) == status);

    for (std::uint32_t mode : {0u, 6u, 0xffffffffu}) {
        Require(scePadVrControllerSetVibrationMode(handle, mode) == kInvalidArg);
    }
    for (std::uint32_t mode : {1u, 2u, 3u}) {
        Require(scePadVrControllerSetVibrationMode(handle, mode) == status);
    }

    std::array<std::uint8_t, sizeof(PadVrControllerData) * 2> samples{};
    samples.fill(kFill);
    auto* data = reinterpret_cast<PadVrControllerData*>(samples.data());
    Require(scePadVrControllerRead(handle, nullptr, 1) == kInvalidArg);
    for (std::int32_t count : {-1, 0, 65}) {
        Require(scePadVrControllerRead(handle, data, count) == kInvalidArg);
    }
    for (std::int32_t count : {1, 2, 64}) {
        Require(scePadVrControllerRead(handle, data, count) == status);
    }
    Require(Filled(samples));

    std::array<std::uint8_t, sizeof(PadVrControllerData)> state{};
    state.fill(kFill);
    Require(scePadVrControllerReadState(handle, nullptr) == kInvalidArg);
    Require(scePadVrControllerReadState(handle, reinterpret_cast<PadVrControllerData*>(state.data())) == status);
    Require(RestRecord(state));

    std::array<std::uint8_t, sizeof(PadTriggerEffectStateInformation)> trigger{};
    trigger.fill(kFill);
    auto* states = reinterpret_cast<PadTriggerEffectStateInformation*>(trigger.data());
    Require(scePadVrControllerGetTriggerEffectState(handle, handle, nullptr) == kInvalidArg);
    Require(scePadVrControllerGetTriggerEffectStates(handle, handle, nullptr) == kInvalidArg);
    Require(scePadVrControllerGetTriggerEffectState(handle, handle, states) == status);
    Require(scePadVrControllerGetTriggerEffectStates(handle, handle, states) == status);
    Require(Filled(trigger));

    Require(scePadVrControllerSetTriggerEffects(handle, handle, nullptr) == kInvalidArg);
    for (std::uint8_t mask : {0, 4, 0xff}) {
        const auto effects = Effects(mask);
        Require(scePadVrControllerSetTriggerEffects(handle, handle, reinterpret_cast<const PadVrTriggerEffects*>(effects.data())) == kInvalidArg);
    }
    for (std::uint8_t mask : {1, 2, 3}) {
        const auto effects = Effects(mask);
        Require(scePadVrControllerSetTriggerEffects(handle, handle, reinterpret_cast<const PadVrTriggerEffects*>(effects.data())) == status);
    }

    const auto setVrTriggerEffect = [handle](const std::array<std::uint8_t, 56>& bytes) {
        return scePadVrControllerSetTriggerEffect(handle, reinterpret_cast<const PadVrTriggerEffect*>(bytes.data()));
    };
    Require(scePadVrControllerSetTriggerEffect(handle, nullptr) == kInvalidArg);
    errno = kCallerErrno;
    Require(scePadVrControllerSetTriggerEffect(handle, reinterpret_cast<const PadVrTriggerEffect*>(kUnmappedAddress)) == kInvalidArg);
    Require(errno == kCallerErrno);
    for (const auto& bytes : {VrEffect(7, {}), VrEffect(1, {10, 1}), VrEffect(1, {0, 9}), VrEffect(2, {2, 8, 9}), VrEffect(5, {0, 9, 0, 1})}) {
        Require(setVrTriggerEffect(bytes) == kInvalidArg);
    }
    Require(setVrTriggerEffect(VrEffect(0, {})) == status);
    for (const auto& bytes : {VrEffect(1, {3, 5}), VrEffect(2, {2, 8, 8}), VrEffect(3, {9, 8}), VrEffect(4, {8, 8, 8, 8, 8, 8, 8, 8, 8, 8}), VrEffect(5, {0, 9, 1, 8}), VrEffect(6, {10, 3, 4, 5, 6, 7, 8, 8, 8, 8, 8})}) {
        Require(setVrTriggerEffect(bytes) == status);
    }
}

struct DeviceInformation {
    std::array<std::uint8_t, kDeviceInformationSize> record;
    std::array<std::uint8_t, kDeviceInformationSize> guard;

    PadVrControllerDeviceInformation* Reset() {
        record.fill(kFill);
        guard.fill(kFill);
        return reinterpret_cast<PadVrControllerDeviceInformation*>(record.data());
    }
};

void RequireDeviceInformationRefused(int handle, int status) {
    DeviceInformation information{};
    Require(scePadVrControllerGetDeviceInformation(handle, nullptr) == kInvalidArg);
    Require(scePadVrControllerGetDeviceInformation(handle, information.Reset()) == status);
    Require(Filled(information.record));
    Require(Filled(information.guard));
}

void RequireDisconnectedDevice(int handle, std::uint8_t connectedCount = 0) {
    DeviceInformation information{};
    std::array<std::uint8_t, kDeviceInformationSize> expected{};
    expected[6] = connectedCount;
    Require(scePadVrControllerGetDeviceInformation(handle, nullptr) == kInvalidArg);
    Require(scePadVrControllerGetDeviceInformation(handle, information.Reset()) == PAD_OK);
    Require(information.record == expected);
    Require(Filled(information.guard));
    errno = kCallerErrno;
    Require(scePadVrControllerGetDeviceInformation(handle, reinterpret_cast<PadVrControllerDeviceInformation*>(kUnmappedAddress)) == kInvalidArg);
    Require(errno == kCallerErrno);
}

void RequireConnectedDeviceThrows(int handle) {
    DeviceInformation information{};
    Require(scePadVrControllerGetDeviceInformation(handle, nullptr) == kInvalidArg);
    bool named = false;
    try {
        scePadVrControllerGetDeviceInformation(handle, information.Reset());
    } catch (const std::runtime_error& error) {
        named = std::string_view(error.what()).find("scePadVrControllerGetDeviceInformation") != std::string_view::npos;
    }
    Require(named);
    Require(Filled(information.record));
    Require(Filled(information.guard));
}

void TestVibrationModeBySdk(int handle) {
    SetCompiledSdkVersion(kLastSdkWithThreeVibrationModes);
    Require(scePadVrControllerSetVibrationMode(handle, 3) == kInvalidHandle);
    Require(scePadVrControllerSetVibrationMode(handle, 4) == kInvalidArg);
    Require(scePadVrControllerSetVibrationMode(handle, 5) == kInvalidArg);

    SetCompiledSdkVersion(kFirstSdkWithFiveVibrationModes);
    Require(scePadVrControllerSetVibrationMode(handle, 4) == kInvalidHandle);
    Require(scePadVrControllerSetVibrationMode(handle, 5) == kInvalidHandle);
    Require(scePadVrControllerSetVibrationMode(handle, 6) == kInvalidArg);
}

}

int main() {
    SetCompiledSdkVersion(kFirstSdkWithFiveVibrationModes);

    for (int handle : {-1, 0, 1, PAD_REMOTE_HANDLE, PAD_SPECIAL_HANDLE, 0x3710704, 0x3770705}) {
        RequireAnswers(handle, kNotInitialized);
        RequireDeviceInformationRefused(handle, kNotInitialized);
    }

    Require(scePadInit_nid_postfix() == PAD_OK);

    const int standard = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(standard == PAD_HANDLE_BASE);
    const int special = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special == PAD_SPECIAL_HANDLE);
    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote == PAD_REMOTE_HANDLE);

    for (int handle : {standard, special, remote, -1, 0, 9999, 0x3710704, 0x3770705}) {
        RequireAnswers(handle, kInvalidHandle);
    }

    for (int handle : {-1, 0, 9999, PAD_HANDLE_BASE + kSecondPort, 0x3710704, 0x3770705}) {
        RequireDeviceInformationRefused(handle, kInvalidHandle);
    }
    RequireDisconnectedDevice(special);
    RequireDisconnectedDevice(remote);
    PadSetPortConnected_nid_postfix(kFirstPort, true);
    RequireConnectedDeviceThrows(standard);
    PadData state{};
    Require(scePadReadState(standard, &state) == PAD_OK && state.connected_count == 1);
    PadSetPortConnected_nid_postfix(kFirstPort, false);
    RequireDisconnectedDevice(standard, 1);
    const int second = scePadOpen_nid_postfix(kFirstUser + kSecondPort, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(second == PAD_HANDLE_BASE + kSecondPort);
    RequireDisconnectedDevice(second);
    PadSetPortConnected_nid_postfix(kSecondPort, true);
    RequireConnectedDeviceThrows(second);
    PadSetPortConnected_nid_postfix(kSecondPort, false);
    Require(scePadClose_nid_postfix(second) == PAD_OK);

    TestVibrationModeBySdk(standard);
    TestVibrationModeBySdk(0x3710704);

    Require(scePadClose_nid_postfix(remote) == PAD_OK);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadClose_nid_postfix(standard) == PAD_OK);
    RequireDeviceInformationRefused(remote, kInvalidHandle);
    RequireDeviceInformationRefused(special, kInvalidHandle);
    RequireDeviceInformationRefused(standard, kInvalidHandle);
    return 0;
}
