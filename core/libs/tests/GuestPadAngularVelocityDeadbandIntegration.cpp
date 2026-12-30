#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <thread>

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

void TestPreInitializationBounds() {
    for (int handle : {-1000, -100, -2, -1, 0, 1, 2, 3, 4, 10, 32, 33, 100, PAD_REMOTE_HANDLE, PAD_SPECIAL_HANDLE, 9999}) {
        for (bool enable : {false, true}) {
            Require(scePadSetAngularVelocityDeadbandState(handle, enable) == PAD_ERROR_NOT_INITIALIZED);
            Require(scePadSetAngularVelocityBiasCorrectionState(handle, enable) == PAD_ERROR_NOT_INITIALIZED);
        }
    }

    PadData data{};
    Require(scePadReadState(1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadState(1, &data) == PAD_ERROR_NOT_INITIALIZED);
}

void TestPostInitializationUnopenedHandleBounds() {
    Require(scePadInit_nid_postfix() == PAD_OK);

    for (int handle : {-1000, -100, -2, -1, 0, 1, 2, 3, 4, 10, 32, 33, 100, PAD_REMOTE_HANDLE, PAD_SPECIAL_HANDLE, 9999}) {
        for (bool enable : {false, true}) {
            Require(scePadSetAngularVelocityDeadbandState(handle, enable) == PAD_ERROR_INVALID_HANDLE);
            Require(scePadSetAngularVelocityBiasCorrectionState(handle, enable) == PAD_ERROR_INVALID_HANDLE);
        }
    }

    PadData data{};
    Require(scePadReadState(1, &data) == PAD_ERROR_INVALID_HANDLE);
}

void TestThresholdPerAxisAndOrientationIntegration() {
    const int handle0 = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle0 == 1);

    Require(scePadSetAngularVelocityDeadbandState(handle0, false) == PAD_OK);
    Require(scePadResetOrientation(handle0) == PAD_OK);

    PadInputState subThreshold{};
    subThreshold.hasMotion = true;
    subThreshold.accel = {0.0f, 9.80665f, 0.0f};
    subThreshold.gyro = {0.010f, 0.012f, -0.014f};
    PadPublishInputForPort_nid_postfix(0, subThreshold);

    PadData data{};
    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.010f);
    Require(data.angular_velocity_y == 0.012f);
    Require(data.angular_velocity_z == -0.014f);

    Require(scePadSetAngularVelocityDeadbandState(handle0, true) == PAD_OK);
    Require(scePadResetOrientation(handle0) == PAD_OK);

    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.0f);
    Require(data.angular_velocity_y == 0.0f);
    Require(data.angular_velocity_z == 0.0f);
    Require(data.orientation_w == 1.0f);
    Require(data.orientation_x == 0.0f);
    Require(data.orientation_y == 0.0f);
    Require(data.orientation_z == 0.0f);

    subThreshold.gyro = {0.017453290f, -0.017453290f, 0.005f};
    PadPublishInputForPort_nid_postfix(0, subThreshold);
    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.0f);
    Require(data.angular_velocity_y == 0.0f);
    Require(data.angular_velocity_z == 0.0f);
    Require(data.orientation_w == 1.0f);

    PadInputState boundary{};
    boundary.hasMotion = true;
    boundary.accel = {0.0f, 9.80665f, 0.0f};
    boundary.gyro = {0.017453292f, -0.017453292f, 0.0f};
    PadPublishInputForPort_nid_postfix(0, boundary);
    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.017453292f);
    Require(data.angular_velocity_y == -0.017453292f);
    Require(data.angular_velocity_z == 0.0f);

    PadInputState mixedAxes{};
    mixedAxes.hasMotion = true;
    mixedAxes.accel = {0.0f, 9.80665f, 0.0f};
    mixedAxes.gyro = {0.005f, 0.080f, -0.008f};
    PadPublishInputForPort_nid_postfix(0, mixedAxes);
    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.0f);
    Require(data.angular_velocity_y == 0.080f);
    Require(data.angular_velocity_z == 0.0f);

    Require(scePadSetAngularVelocityDeadbandState(handle0, false) == PAD_OK);
    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.005f);
    Require(data.angular_velocity_y == 0.080f);
    Require(data.angular_velocity_z == -0.008f);

    for (int invalidHandle : {-100, -1, 0, 2, 3, 4, 32, 33, PAD_REMOTE_HANDLE, PAD_SPECIAL_HANDLE, 9999}) {
        Require(scePadSetAngularVelocityDeadbandState(invalidHandle, true) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityDeadbandState(invalidHandle, false) == PAD_ERROR_INVALID_HANDLE);
    }
}

void TestPortSlotDeadbandPersistenceAndMultiControllerIsolation() {
    const int handle0 = 1;
    const int handle1 = scePadOpen_nid_postfix(0x10000001, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle1 == 2);

    Require(scePadSetAngularVelocityDeadbandState(handle0, true) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(handle1, false) == PAD_OK);

    PadInputState subThreshold{};
    subThreshold.hasMotion = true;
    subThreshold.accel = {0.0f, 9.80665f, 0.0f};
    subThreshold.gyro = {0.011f, -0.013f, 0.009f};
    PadPublishInputForPort_nid_postfix(0, subThreshold);
    PadPublishInputForPort_nid_postfix(1, subThreshold);

    PadData data0{};
    PadData data1{};
    Require(scePadReadState(handle0, &data0) == PAD_OK);
    Require(data0.angular_velocity_x == 0.0f);
    Require(data0.angular_velocity_y == 0.0f);
    Require(data0.angular_velocity_z == 0.0f);

    Require(scePadReadState(handle1, &data1) == PAD_OK);
    Require(data1.angular_velocity_x == 0.011f);
    Require(data1.angular_velocity_y == -0.013f);
    Require(data1.angular_velocity_z == 0.009f);

    Require(scePadSetAngularVelocityDeadbandState(handle0, false) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(handle1, true) == PAD_OK);

    Require(scePadReadState(handle0, &data0) == PAD_OK);
    Require(data0.angular_velocity_x == 0.011f);
    Require(data0.angular_velocity_y == -0.013f);
    Require(data0.angular_velocity_z == 0.009f);

    Require(scePadReadState(handle1, &data1) == PAD_OK);
    Require(data1.angular_velocity_x == 0.0f);
    Require(data1.angular_velocity_y == 0.0f);
    Require(data1.angular_velocity_z == 0.0f);
}

void TestSpecialAndRemotePortBehavior() {
    const int special = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special == PAD_SPECIAL_HANDLE);

    Require(scePadSetAngularVelocityDeadbandState(special, true) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(special, false) == PAD_OK);

    Require(scePadClose_nid_postfix(special) == PAD_OK);

    Require(scePadSetAngularVelocityDeadbandState(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(special, false) == PAD_ERROR_INVALID_HANDLE);

    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote == PAD_REMOTE_HANDLE);

    Require(scePadSetAngularVelocityDeadbandState(remote, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(remote, false) == PAD_ERROR_INVALID_HANDLE);

    Require(scePadClose_nid_postfix(remote) == PAD_OK);

    Require(scePadSetAngularVelocityDeadbandState(remote, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(remote, false) == PAD_ERROR_INVALID_HANDLE);
}

void TestClosedStandardHandleBehavior() {
    const int handle0 = 1;
    const int handle1 = 2;

    Require(scePadClose_nid_postfix(handle1) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(handle1, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(handle1, false) == PAD_ERROR_INVALID_HANDLE);

    for (int invalid : {-100, -1, 0, 3, 4, 10, 32, 33, 9999}) {
        Require(scePadSetAngularVelocityDeadbandState(invalid, true) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityDeadbandState(invalid, false) == PAD_ERROR_INVALID_HANDLE);
    }

    Require(scePadClose_nid_postfix(handle0) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(handle0, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(handle0, false) == PAD_ERROR_INVALID_HANDLE);

    Require(scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr) == handle0);
    Require(scePadOpen_nid_postfix(0x10000001, PAD_PORT_TYPE_STANDARD, 0, nullptr) == handle1);
}

bool Corrected(const PadData& data) {
    return std::fabs(data.angular_velocity_x) < 0.003f && std::fabs(data.angular_velocity_y) < 0.003f && std::fabs(data.angular_velocity_z) < 0.003f;
}

bool Uncorrected(const PadData& data) {
    return data.angular_velocity_x > 0.028f && data.angular_velocity_y < -0.018f && data.angular_velocity_z > 0.008f;
}

PadData ReadResting(int port, int handle, bool simulated, int sample) {
    PadInputState resting{};
    resting.hasMotion = true;
    resting.accel = {0.0f, 9.80665f, 0.0f};
    if (simulated) resting.gyroSource = PadGyroSource::Simulated;
    const float noise = sample % 2 == 0 ? 0.001f : -0.001f;
    resting.gyro = {0.030f + noise, -0.020f + noise, 0.010f - noise};
    PadPublishInputForPort_nid_postfix(port, resting);
    PadData data{};
    Require(scePadReadState(handle, &data) == PAD_OK);
    return data;
}

bool StaysUncorrected(int port, int handle, bool simulated) {
    constexpr auto window = std::chrono::milliseconds(1200);
    constexpr auto longestGap = std::chrono::milliseconds(200);
    auto before = std::chrono::steady_clock::now();
    auto lastBefore = before;
    auto started = before;
    const auto end = before + std::chrono::seconds(10);
    for (int sample = 0; before < end; ++sample) {
        before = std::chrono::steady_clock::now();
        if (!Uncorrected(ReadResting(port, handle, simulated, sample))) return false;
        const auto now = std::chrono::steady_clock::now();
        if (sample == 0 || now - lastBefore > longestGap) started = now;
        if (now - started >= window) return true;
        lastBefore = before;
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
    return false;
}

bool BecomesCorrected(int port, int handle) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (int sample = 0; std::chrono::steady_clock::now() < end; ++sample) {
        if (Corrected(ReadResting(port, handle, false, sample))) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
    return false;
}

void TestCorrectionOfSimulatedMotion(int port, int handle) {
    PadInputState shake{};
    shake.hasMotion = true;
    shake.accel = {30.0f, 9.80665f, 0.0f};
    shake.gyro = {0.0f, 0.0f, 6.0f};
    shake.gyroSource = PadGyroSource::Simulated;
    PadData data{};
    Require(scePadRead_nid_postfix(handle, &data, 1) >= 0);
    PadPublishInputForPort_nid_postfix(port, shake);
    PadData buffered{};
    Require(scePadRead_nid_postfix(handle, &buffered, 1) == 1);
    Require(scePadReadState(handle, &data) == PAD_OK);
    for (const PadData& read : {buffered, data}) {
        Require(read.angular_velocity_x == 0.0f && read.angular_velocity_y == 0.0f && read.angular_velocity_z == 6.0f);
    }

    PadInputState mouse{};
    mouse.hasMotion = true;
    mouse.gyro = {0.030f, 0.980f, 0.010f};
    mouse.gyroSource = PadGyroSource::ControllerAndSimulated;
    PadPublishInputForPort_nid_postfix(port, mouse);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(std::fabs(data.angular_velocity_x) < 0.003f && std::fabs(data.angular_velocity_y - 1.0f) < 0.003f && std::fabs(data.angular_velocity_z) < 0.003f);

    mouse.gyroSource = PadGyroSource::Simulated;
    PadPublishInputForPort_nid_postfix(port, mouse);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.030f && data.angular_velocity_y == 0.980f && data.angular_velocity_z == 0.010f);
    Require(Corrected(ReadResting(port, handle, false, 0)));
}

void TestQueuedSamplesKeepTheirCorrection(int port, int handle) {
    std::array<PadData, 64> samples{};
    Require(scePadRead_nid_postfix(handle, samples.data(), 64) >= 0);
    PadInputState resting{};
    resting.hasMotion = true;
    for (int sample = 0; sample < 4; ++sample) {
        resting.gyro = {0.030f, -0.020f, sample % 2 == 0 ? 0.0105f : 0.0095f};
        PadPublishInputForPort_nid_postfix(port, resting);
    }
    resting.deviceKind = 2;
    resting.gyro = {0.030f, -0.020f, 0.010f};
    PadPublishInputForPort_nid_postfix(port, resting);
    Require(scePadRead_nid_postfix(handle, samples.data(), 64) == 5);
    for (int sample = 0; sample < 4; ++sample) Require(Corrected(samples[sample]));
    Require(Uncorrected(samples[4]));
}

void TestCloseResetsBiasCorrection(int port, int handle) {
    Require(BecomesCorrected(port, handle));
    Require(scePadSetAngularVelocityBiasCorrectionState(handle, false) == PAD_OK);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);
    Require(scePadSetAngularVelocityBiasCorrectionState(handle, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadOpen_nid_postfix(0x10000000 + port, PAD_PORT_TYPE_STANDARD, 0, nullptr) == handle);
    Require(Uncorrected(ReadResting(port, handle, false, 0)));
    Require(BecomesCorrected(port, handle));
}

void TestBiasCorrectionBehavior() {
    const int handle0 = 1;
    const int handle1 = 2;
    PadSetPortConnected_nid_postfix(0, false);
    PadSetPortConnected_nid_postfix(0, true);
    Require(StaysUncorrected(0, handle0, true));
    Require(Uncorrected(ReadResting(0, handle0, false, 0)));
    Require(BecomesCorrected(0, handle0));
    TestCorrectionOfSimulatedMotion(0, handle0);

    Require(scePadSetAngularVelocityBiasCorrectionState(handle1, false) == PAD_OK);
    PadSetPortConnected_nid_postfix(1, false);
    PadSetPortConnected_nid_postfix(1, true);
    Require(StaysUncorrected(1, handle1, false));
    PadData data{};
    Require(scePadReadState(handle0, &data) == PAD_OK);
    Require(Corrected(data));
    Require(scePadSetAngularVelocityBiasCorrectionState(handle1, true) == PAD_OK);
    Require(BecomesCorrected(1, handle1));
    Require(scePadSetAngularVelocityBiasCorrectionState(handle1, false) == PAD_OK);
    Require(scePadReadState(handle1, &data) == PAD_OK);
    Require(Corrected(data));
    Require(scePadSetAngularVelocityBiasCorrectionState(handle1, true) == PAD_OK);
    PadSetPortConnected_nid_postfix(1, false);
    PadSetPortConnected_nid_postfix(1, true);
    PadInputState reconnected{};
    reconnected.hasMotion = true;
    reconnected.gyro = {0.030f, -0.020f, 0.010f};
    PadPublishInputForPort_nid_postfix(1, reconnected);
    Require(scePadReadState(handle1, &data) == PAD_OK);
    Require(Uncorrected(data));

    TestQueuedSamplesKeepTheirCorrection(0, handle0);
    TestCloseResetsBiasCorrection(1, handle1);

    for (int invalid : {-100, -1, 0, 3, 4, 32, 33, 9999}) {
        Require(scePadSetAngularVelocityBiasCorrectionState(invalid, false) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityBiasCorrectionState(invalid, true) == PAD_ERROR_INVALID_HANDLE);
    }
}

} // namespace

int main() {
    TestPreInitializationBounds();
    TestPostInitializationUnopenedHandleBounds();
    TestThresholdPerAxisAndOrientationIntegration();
    TestPortSlotDeadbandPersistenceAndMultiControllerIsolation();
    TestSpecialAndRemotePortBehavior();
    TestClosedStandardHandleBehavior();
    TestBiasCorrectionBehavior();
    return 0;
}
