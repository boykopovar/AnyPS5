#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

constexpr int kUser = 0x10000000;

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "guest_pad_close_and_reconnect: line %d\n", line);
    std::abort();
}

#define Require(condition) RequireAt((condition), __LINE__)

int Open() {
    const int handle = scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);
    return handle;
}

PadData ReadState(int handle) {
    PadData data{};
    Require(scePadReadState(handle, &data) == PAD_OK);
    return data;
}

PadOutputState Output() {
    std::uint32_t seen = 0xffffffff;
    PadOutputState output{};
    Require(PadFetchOutputForPort_nid_postfix(0, &seen, &output));
    return output;
}

int ConnectedCount(int handle) {
    PadControllerInformation info{};
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    Require(ReadState(handle).connected_count == info.connectedCount);
    return info.connectedCount;
}

void TestCloseResetsSettings() {
    constexpr float kBelowDeadband = 0.01f;
    PadInputState motion;
    motion.hasMotion = true;
    motion.accel = {0.0f, 9.80665f, 0.0f};
    motion.gyro = {kBelowDeadband, 0.0f, 0.0f};

    int handle = Open();
    PadPublishInputForPort_nid_postfix(0, motion);
    Require(std::fabs(ReadState(handle).angular_velocity_x - kBelowDeadband) < 1e-6f);
    Require(scePadSetAngularVelocityDeadbandState(handle, true) == PAD_OK);
    Require(ReadState(handle).angular_velocity_x == 0.0f);
    Require(scePadSetVibrationMode(handle, 2) == PAD_OK);
    Require(scePadSetMotionSensorState(handle, false) == PAD_OK);
    Require(!Output().motionEnabled && Output().vibrationMode == 2);

    Require(scePadClose_nid_postfix(handle) == PAD_OK);
    Require(Output().motionEnabled && Output().vibrationMode == 0);
    Require(scePadClose_nid_postfix(handle) == PAD_ERROR_INVALID_HANDLE);

    PadData data{};
    PadControllerInformation info{};
    const PadVibrationParam vibration{1, 2};
    const PadLightBarParam lightBar{255, 255, 255};
    Require(scePadRead_nid_postfix(handle, &data, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadState(handle, &data) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadGetControllerInformation(handle, &info) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibration(handle, &vibration) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibrationForce(handle, &vibration) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBar(handle, &lightBar) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetMotionSensorState(handle, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTiltCorrectionState(handle, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadResetOrientation(handle) == PAD_ERROR_INVALID_HANDLE);

    handle = Open();
    Require(std::fabs(ReadState(handle).angular_velocity_x - kBelowDeadband) < 1e-6f);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);
}

void Reconnect() {
    PadSetPortConnected_nid_postfix(0, false);
    PadSetPortConnected_nid_postfix(0, true);
}

void TestConnectedCount() {
    int handle = Open();
    Require(ConnectedCount(handle) == 1);
    Require(ConnectedCount(handle) == 1);
    PadSetPortConnected_nid_postfix(0, false);
    Require(!ReadState(handle).connected && ConnectedCount(handle) == 1);
    PadSetPortConnected_nid_postfix(0, true);
    Require(ConnectedCount(handle) == 2);
    Reconnect();
    Require(ConnectedCount(handle) == 3);
    Reconnect();
    Reconnect();
    Require(ConnectedCount(handle) == 4);
    Require(scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_STANDARD, 0, nullptr) < 0);
    Require(ConnectedCount(handle) == 4);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);

    PadData internal{};
    Require(scePadGetDataInternal(0, &internal) == PAD_OK);
    Reconnect();
    handle = Open();
    Require(ConnectedCount(handle) == 1);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);

    Require(scePadGetDataInternal(0, &internal) == PAD_OK);
    PadSetPortConnected_nid_postfix(0, false);
    handle = Open();
    Require(ConnectedCount(handle) == 0);
    PadSetPortConnected_nid_postfix(0, true);
    Require(ConnectedCount(handle) == 1);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);
}

void TestCloseWhileReading() {
    std::atomic<bool> done{false};
    std::thread reader([&] {
        while (!done.load()) {
            PadData data{};
            const int count = scePadRead_nid_postfix(PAD_HANDLE_BASE, &data, 1);
            Require(count == 1 || count == PAD_ERROR_INVALID_HANDLE);
            const int state = scePadReadState(PAD_HANDLE_BASE, &data);
            Require(state == PAD_OK || state == PAD_ERROR_INVALID_HANDLE);
        }
    });
    for (int round = 0; round < 2000; ++round) Require(scePadClose_nid_postfix(Open()) == PAD_OK);
    done.store(true);
    reader.join();
}

void TestCloseWhileTurning() {
    PadInputState turning;
    turning.hasMotion = true;
    turning.accel = {0.0f, 9.80665f, 0.0f};
    turning.gyro = {0.0f, 30.0f, 0.0f};
    PadInputState still = turning;
    still.gyro = {0.0f, 0.0f, 0.0f};
    for (int round = 0; round < 2000; ++round) {
        PadPublishInputForPort_nid_postfix(0, turning);
        const int handle = Open();
        std::atomic<bool> started{false};
        std::thread reader([&] {
            PadData data{};
            int result = PAD_OK;
            while (result != PAD_ERROR_INVALID_HANDLE) {
                result = round % 2 == 0 ? scePadReadState(handle, &data) : scePadRead_nid_postfix(handle, &data, 1);
                started.store(true);
            }
        });
        while (!started.load()) std::this_thread::yield();
        Require(scePadClose_nid_postfix(handle) == PAD_OK);
        reader.join();
        PadPublishInputForPort_nid_postfix(0, still);
        const int reopened = Open();
        Require(ReadState(reopened).orientation_y == 0.0f);
        Require(scePadClose_nid_postfix(reopened) == PAD_OK);
    }
}

void TestCloseWhileChangingSettings() {
    for (int round = 0; round < 2000; ++round) {
        const int handle = Open();
        std::atomic<bool> started{false};
        std::thread setter([&] {
            int result = PAD_OK;
            while (result == PAD_OK) {
                result = scePadSetMotionSensorState(handle, false);
                started.store(true);
                if (result == PAD_OK) result = scePadSetVibrationMode(handle, 2);
            }
            Require(result == PAD_ERROR_INVALID_HANDLE);
        });
        while (!started.load()) std::this_thread::yield();
        Require(scePadClose_nid_postfix(handle) == PAD_OK);
        setter.join();
        Require(Output().motionEnabled && Output().vibrationMode == 0);
    }
}

}

int main() {
    Require(scePadInit_nid_postfix() == PAD_OK);
    TestCloseResetsSettings();
    TestConnectedCount();
    TestCloseWhileReading();
    TestCloseWhileTurning();
    TestCloseWhileChangingSettings();
    return 0;
}
