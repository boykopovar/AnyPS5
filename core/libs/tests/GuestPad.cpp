#include "prx/libScePad/include/Pad.hpp"
#include "ProcessParametersFixture.hpp"
#include <cerrno>
#include "prx/libScePad/include/PadInputTypes.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libScePad/include/InputCommandFile.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <vector>
#include <set>
#include <stdexcept>
#include <atomic>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>

static void Require(bool value) { if (!value) std::abort(); }

template <typename TCall>
static bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

static void CheckTrackerLightBar(int handle) {
    std::uint32_t sequence = 0;
    PadOutputState snapshot;
    PadFetchOutput_nid_postfix(&sequence, &snapshot);
    const PadLightBarParam color{0x12, 0x34, 0x56};
    Require(scePadSetLightBarForTracker(handle + 1, &color) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBarForTracker(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(!PadFetchOutput_nid_postfix(&sequence, &snapshot));
    Require(scePadSetLightBarForTracker(handle, &color) == PAD_OK);
    Require(PadFetchOutput_nid_postfix(&sequence, &snapshot));
    Require(snapshot.lightBarValid && snapshot.lightBar[0] == 0x12 && snapshot.lightBar[1] == 0x34 && snapshot.lightBar[2] == 0x56);
}

static void CheckGetInfoGuestOutput() {
    Require(scePadGetInfo_nid_postfix(nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 91;
    Require(scePadGetInfo_nid_postfix(reinterpret_cast<PadInfo*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 91);
    PadInfo info{};
    Require(scePadGetInfo_nid_postfix(&info) == PAD_OK);
    Require(info.maxConnectCount == PAD_MAX_CONTROLLERS);
}

static void CheckInputCommandReplacement() {
    const auto path = std::filesystem::temp_directory_path() / ("anyps5-pad-replace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    const auto write = [&](const char* command) { std::ofstream(path) << command; };
    write("1 8192 1\n");
    Pad::InputCommandFile commands(path);
    write("APS5_PAD_TIMELINE 1 2 1\n0 300 8192\n");
    Require(commands.Buttons(1000000) == 0x2000);
    Require(commands.TakeTransitions(1000000).empty());
    write("APS5_PAD_TIMELINE 1 3 1\n200 40 8192\n");
    Require(commands.Buttons(1100000) == 0);
    const auto released = commands.TakeTransitions(1500000);
    Require(released.size() == 3);
    Require(released[0].first == 1100000 && released[0].second.buttons == 0);
    Require(released[1].first == 1300000 && released[1].second.buttons == 0x2000);
    Require(released[2].first == 1340000 && released[2].second.buttons == 0);
    write("APS5_PAD_TIMELINE 1 4 1\n0 300 8192\n");
    Require(commands.Buttons(1600000) == 0x2000);
    const auto pressed = commands.TakeTransitions(1650000);
    Require(pressed.size() == 1 && pressed[0].first == 1600000 && pressed[0].second.buttons == 0x2000);
    write("5 8192 100\n");
    Require(commands.Buttons(1700000) == 0x2000);
    const auto held = commands.TakeTransitions(1900000);
    Require(held.size() == 1 && held[0].first == 1800000 && held[0].second.buttons == 0);
    write("APS5_PAD_TIMELINE 1 6 1\n0 300 8192\n");
    Require(commands.Buttons(2000000) == 0x2000);
    Require(commands.TakeTransitions(2000000).empty());
    write("APS5_PAD_TIMELINE 1 7 1\n100 40 8192\n");
    Require(commands.Buttons(2300000) == 0);
    const auto boundary = commands.TakeTransitions(2500000);
    Require(boundary.size() == 3);
    Require(boundary[0].first == 2300000 && boundary[0].second.buttons == 0);
    Require(boundary[1].first == 2400000 && boundary[1].second.buttons == 0x2000);
    Require(boundary[2].first == 2440000 && boundary[2].second.buttons == 0);
}

static void CheckInputCommands() {
    const auto path = std::filesystem::temp_directory_path() / ("anyps5-pad-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    const auto write = [&](const char* command) { std::ofstream(path) << command << '\n'; };
    write("1 16384 200");
    Pad::InputCommandFile commands(path);
    Require(commands.Buttons(1000) == 0);
    write("2 16384 200");
    Require(commands.Buttons(101000) == 0x4000);
    Require(commands.Buttons(300999) == 0x4000);
    Require(commands.Buttons(301000) == 0);
    Require(commands.Buttons(401000) == 0);
    write("3 8192 5001");
    Require(commands.Buttons(501000) == 0);
    write("-3 8192 300");
    Require(commands.Buttons(601000) == 0);
    write("3 1 300");
    Require(commands.Buttons(701000) == 0);
    write("3 8192 300 trailing");
    Require(commands.Buttons(801000) == 0);
    write("3 8192 300");
    Require(commands.Buttons(901000) == 0x2000);
    write("4 0 1");
    Require(commands.Buttons(1001000) == 0);
    write("2 16384 200");
    Require(commands.Buttons(1101000) == 0);
    write("5 0 300 0 128 255 64");
    const auto tilted = commands.Poll(1201000);
    Require(tilted.buttons == 0 && tilted.hasSticks);
    Require(tilted.sticks[0] == 0 && tilted.sticks[1] == 128 && tilted.sticks[2] == 255 && tilted.sticks[3] == 64);
    Require(!commands.Poll(1501000).hasSticks);
    write("6 16384 300");
    const auto pressed = commands.Poll(1601000);
    Require(pressed.buttons == 0x4000 && !pressed.hasSticks);
    const Pad::InputCommandFile::Input none;
    write("7 16384 300 128 128");
    Require(commands.Poll(1901000) == none);
    write("7 16384 300 128 128 128 256");
    Require(commands.Poll(2001000) == none);
    write("7 16384 300 128 128 128 128 128");
    Require(commands.Poll(2101000) == none);
    write("7 16384 300 128 128 128 up");
    Require(commands.Poll(2201000) == none);
    write("7 16384 300 +");
    Require(commands.Poll(2301000) == none);
    write("7 16384 300 4294967296");
    Require(commands.Poll(2401000) == none);
    write("7 16384 300 128 128 128 128x");
    Require(commands.Poll(2501000) == none);
    write("7 8192 300 1 2 3 4");
    const auto accepted = commands.Poll(2601000);
    Require(accepted.buttons == 0x2000 && accepted.hasSticks && accepted.sticks[3] == 4);
    write("8 2097152 300");
    const auto left = commands.Poll(3001000);
    Require(left.buttons == 0 && left.touchLeft && !left.touchRight && !left.hasSticks);
    write("9 4210688 300");
    const auto right = commands.Poll(3401000);
    Require(right.buttons == 0x4000 && !right.touchLeft && right.touchRight);
    write("10 8388608 300");
    Require(commands.Poll(3801000) == none);
    write("10 0 5000 touch(1919,942,127,1)");
    const auto contact = commands.Poll(3901000);
    Require(contact.hasTouch && contact.touchActive && contact.touchX == 1919 && contact.touchY == 942 && contact.touchId == 127);
    Require(contact.buttons == 0 && !contact.touchLeft && !contact.touchRight);
    Require(commands.Poll(4001000) == contact);
    write("11 0 5000 1 2 3 4 touch(0,0,127,1)");
    const auto moved = commands.Poll(4101000);
    Require(moved.hasTouch && moved.touchActive && moved.touchX == 0 && moved.touchY == 0 && moved.touchId == contact.touchId);
    Require(moved.hasSticks && moved.sticks[3] == 4);
    write("12 0 5000 touch(0,0,127,0)");
    const auto lifted = commands.Poll(4201000);
    Require(lifted.hasTouch && !lifted.touchActive && lifted.touchId == 127 && lifted.buttons == 0);
    std::uint64_t poll = 4301000;
    for (const char* invalid : {"touch(1920,0,0,1)", "touch(0,1080,0,1)", "touch(0,0,128,1)",
            "touch(0,0,0,2)", "touch(-1,0,0,1)", "touch(0,0,0)", "touch(0,0,0,1,1)",
            "touch(0,,0,1)", "touch(0,0,0,1)x", "touch(0,0,0,1) trailing"}) {
        std::ofstream(path) << "13 0 5000 " << invalid << '\n';
        Require(commands.Poll(poll) == lifted);
        poll += 100000;
    }
    Require(commands.Poll(9201000) == none);
    std::filesystem::remove(path);
    Require(commands.Buttons(9301000) == 0);
    Pad::InputCommandFile disabled(std::filesystem::path{});
    Require(disabled.Buttons(0) == 0);
}

static float SettleOrientationW(int port = 0) {
    float w = 1.0f;
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        w = Pad::ReadState(port).orientation_w;
    }
    return w;
}

static void CheckTiltCorrectionStartsOff(int port, int handle) {
    PadInputState tilted;
    tilted.hasMotion = true;
    tilted.accel = {9.80665f, 0.0f, 0.0f};
    PadPublishInputForPort_nid_postfix(port, tilted);
    Require(scePadResetOrientation(handle) == PAD_OK);
    Require(SettleOrientationW(port) == 1.0f);
    PadPublishInputForPort_nid_postfix(port, PadInputState{});
}

static void CheckTiltCorrection(int handle) {
    PadInputState tilted;
    tilted.hasMotion = true;
    tilted.accel = {9.80665f, 0.0f, 0.0f};
    PadPublishInput_nid_postfix(tilted);
    Require(scePadSetTiltCorrectionState(handle + 1, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTiltCorrectionState(handle, false) == PAD_OK);
    Require(scePadResetOrientation(handle) == PAD_OK);
    Require(SettleOrientationW() == 1.0f);
    Require(scePadSetTiltCorrectionState(handle, true) == PAD_OK);
    Require(SettleOrientationW() < 0.999f);
    PadPublishInput_nid_postfix(PadInputState{});
}

static void CheckResetOrientationStartsFromReset(int handle) {
    Require(scePadSetTiltCorrectionState(handle, false) == PAD_OK);
    Require(scePadSetAngularVelocityBiasCorrectionState(handle, false) == PAD_OK);
    PadInputState turning;
    turning.hasMotion = true;
    turning.accel = {0.0f, 9.80665f, 0.0f};
    turning.gyro = {0.0f, 0.0f, 2.0f};
    PadPublishInput_nid_postfix(turning);
    PadData data{};
    Require(scePadReadState(handle, &data) == PAD_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(scePadResetOrientation(handle) == PAD_OK);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(std::fabs(data.orientation_z) < 0.025f && data.orientation_w > 0.999f);
    PadPublishInput_nid_postfix(PadInputState{});
    Require(scePadResetOrientation(handle) == PAD_OK);
    Require(scePadSetTiltCorrectionState(handle, true) == PAD_OK);
}

static void CheckAngularVelocityDeadband(int handle) {
    PadInputState moving;
    moving.hasMotion = true;
    moving.accel = {0.0f, 9.80665f, 0.0f};
    moving.gyro = {0.01f, 0.0175f, -0.017f};
    PadPublishInput_nid_postfix(moving);
    PadData data{};
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.01f && data.angular_velocity_y == 0.0175f && data.angular_velocity_z == -0.017f);
    Require(scePadSetAngularVelocityDeadbandState(handle, true) == PAD_OK);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.0f && data.angular_velocity_y == 0.0175f && data.angular_velocity_z == 0.0f);
    Require(scePadSetAngularVelocityDeadbandState(handle, false) == PAD_OK);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.01f && data.angular_velocity_z == -0.017f);
    PadPublishInput_nid_postfix(PadInputState{});
    for (const int invalidHandle : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadSetAngularVelocityDeadbandState(invalidHandle, true) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityDeadbandState(invalidHandle, false) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityBiasCorrectionState(invalidHandle, false) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityBiasCorrectionState(invalidHandle, true) == PAD_ERROR_INVALID_HANDLE);
    }
    Require(scePadSetAngularVelocityBiasCorrectionState(handle, false) == PAD_OK);
}

static void CheckStickDeadZones(int handle) {
    errno = 71;
    Require(scePadGetControllerInformation(handle, reinterpret_cast<PadControllerInformation*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    PadControllerInformation info{};
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    Require(info.stickInfo.deadZoneLeft == 13 && info.stickInfo.deadZoneRight == 13);
}

static void CheckTouchContact(int handle) {
    Require(scePadReadState(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadReadState(handle, reinterpret_cast<PadData*>(std::uintptr_t{0x10})) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadRead_nid_postfix(handle, nullptr, 1) == PAD_ERROR_INVALID_ARG);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadReadState(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadRead_nid_postfix(invalid, nullptr, 1) == PAD_ERROR_INVALID_ARG);
        PadData invalidData{};
        Require(scePadReadState(invalid, &invalidData) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadRead_nid_postfix(invalid, &invalidData, 1) == PAD_ERROR_INVALID_HANDLE);
    }
    PadInputState touch;
    touch.buttons = static_cast<std::uint32_t>(Pad::PadButton::TouchPad);
    touch.touch[0] = {true, 960, 471, 0};
    PadPublishInput_nid_postfix(touch);
    PadData stateData{};
    Require(scePadReadState(handle, &stateData) == PAD_OK);
    Require((stateData.buttons & static_cast<std::uint32_t>(Pad::PadButton::TouchPad)) != 0);
    Require(stateData.touch_data_touch_num == 1);
    Require(stateData.touch_data_touch0_x == 960);
    Require(stateData.touch_data_touch0_y == 471);
    const auto data = Pad::ReadState();
    Require((data.buttons & static_cast<std::uint32_t>(Pad::PadButton::TouchPad)) != 0);
    Require(data.touch_data_touch_num == 1);
    Require(data.touch_data_touch0_x == 960);
    Require(data.touch_data_touch0_y == 471);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
}

static void CheckTouchpadBoundsAndGyroClampingAudit(int handle) {
    PadControllerInformation info{};
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    Require(info.touchPadInfo.resolution.x == kTouchPadWidth);
    Require(info.touchPadInfo.resolution.y == kTouchPadHeight);
    Require(info.touchPadInfo.resolution.x == 1920);
    Require(info.touchPadInfo.resolution.y == 1080);
    Require(info.touchPadInfo.pixelDensity == 44.86f);

    for (const auto& [x, y] : {
            std::pair<std::uint16_t, std::uint16_t>{0, 0},
            std::pair<std::uint16_t, std::uint16_t>{kTouchPadWidth - 1, 0},
            std::pair<std::uint16_t, std::uint16_t>{0, kTouchPadHeight - 1},
            std::pair<std::uint16_t, std::uint16_t>{kTouchPadWidth - 1, kTouchPadHeight - 1},
            std::pair<std::uint16_t, std::uint16_t>{kTouchPadWidth / 2, kTouchPadHeight / 2},
            std::pair<std::uint16_t, std::uint16_t>{1, 1},
            std::pair<std::uint16_t, std::uint16_t>{1918, 1078}}) {
        PadInputState touchState;
        touchState.touch[0] = {true, x, y, 0};
        PadPublishInput_nid_postfix(touchState);
        PadData sample{};
        Require(scePadReadState(handle, &sample) == PAD_OK);
        Require(sample.touch_data_touch_num == 1);
        Require(sample.touch_data_touch0_x == x);
        Require(sample.touch_data_touch0_y == y);
    }

    PadInputState dualTouch;
    dualTouch.touch[0] = {true, 0, 0, 0};
    dualTouch.touch[1] = {true, kTouchPadWidth - 1, kTouchPadHeight - 1, 0};
    PadPublishInput_nid_postfix(dualTouch);
    PadData dualSample{};
    Require(scePadReadState(handle, &dualSample) == PAD_OK);
    Require(dualSample.touch_data_touch_num == 2);
    Require(dualSample.touch_data_touch0_x == 0 && dualSample.touch_data_touch0_y == 0);
    Require(dualSample.touch_data_touch1_x == kTouchPadWidth - 1 && dualSample.touch_data_touch1_y == kTouchPadHeight - 1);
    const auto firstId0 = dualSample.touch_data_touch0_id;
    const auto firstId1 = dualSample.touch_data_touch1_id;
    Require(firstId0 != firstId1);

    dualTouch.touch[0] = {true, 100, 200, 0};
    dualTouch.touch[1] = {true, 1800, 900, 0};
    PadPublishInput_nid_postfix(dualTouch);
    Require(scePadReadState(handle, &dualSample) == PAD_OK);
    Require(dualSample.touch_data_touch_num == 2);
    Require(dualSample.touch_data_touch0_x == 100 && dualSample.touch_data_touch0_y == 200);
    Require(dualSample.touch_data_touch1_x == 1800 && dualSample.touch_data_touch1_y == 900);
    Require(dualSample.touch_data_touch0_id == firstId0);
    Require(dualSample.touch_data_touch1_id == firstId1);

    dualTouch.touch[0] = {false, 0, 0, 0};
    PadPublishInput_nid_postfix(dualTouch);
    PadData singleRemaining{};
    Require(scePadReadState(handle, &singleRemaining) == PAD_OK);
    Require(singleRemaining.touch_data_touch_num == 1);
    Require(singleRemaining.touch_data_touch0_x == 1800 && singleRemaining.touch_data_touch0_y == 900);
    Require(singleRemaining.touch_data_touch0_id == firstId1);

    dualTouch.touch[1] = {false, 0, 0, 0};
    PadPublishInput_nid_postfix(dualTouch);
    PadData liftedSample{};
    Require(scePadReadState(handle, &liftedSample) == PAD_OK);
    Require(liftedSample.touch_data_touch_num == 0);

    for (std::uint8_t cycle = 0; cycle < 130; ++cycle) {
        PadInputState tap;
        tap.touch[0] = {true, 500, 600, 0};
        PadPublishInput_nid_postfix(tap);
        PadData tapSample{};
        Require(scePadReadState(handle, &tapSample) == PAD_OK);
        Require(tapSample.touch_data_touch_num == 1);
        Require(tapSample.touch_data_touch0_id <= 0x7F);
        tap.touch[0] = {false, 0, 0, 0};
        PadPublishInput_nid_postfix(tap);
        Require(scePadReadState(handle, &tapSample) == PAD_OK);
        Require(tapSample.touch_data_touch_num == 0);
    }

    PadInputState virtualBoth;
    virtualBoth.touchLeft = true;
    virtualBoth.touchRight = true;
    PadPublishInput_nid_postfix(virtualBoth);
    PadData virtualData{};
    Require(scePadReadState(handle, &virtualData) == PAD_OK);
    Require(virtualData.touch_data_touch_num == 1);
    Require(virtualData.touch_data_touch0_x == kTouchPadWidth * 3 / 4);
    Require(virtualData.touch_data_touch0_y == kTouchPadHeight / 2);

    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();

    constexpr float deadband = 0.017453292f;
    Require(scePadSetAngularVelocityDeadbandState(handle, true) == PAD_OK);

    for (const float subThreshold : {0.0f, 0.001f, 0.01f, 0.017f, deadband - 1e-5f, -0.001f, -0.01f, -0.017f, -deadband + 1e-5f}) {
        PadInputState gyroState;
        gyroState.hasMotion = true;
        gyroState.accel = {0.0f, 9.80665f, 0.0f};
        gyroState.gyro = {subThreshold, 0.0f, 0.0f};
        PadPublishInput_nid_postfix(gyroState);
        PadData gyroSample{};
        Require(scePadReadState(handle, &gyroSample) == PAD_OK);
        Require(gyroSample.angular_velocity_x == 0.0f);

        gyroState.gyro = {0.0f, subThreshold, 0.0f};
        PadPublishInput_nid_postfix(gyroState);
        Require(scePadReadState(handle, &gyroSample) == PAD_OK);
        Require(gyroSample.angular_velocity_y == 0.0f);

        gyroState.gyro = {0.0f, 0.0f, subThreshold};
        PadPublishInput_nid_postfix(gyroState);
        Require(scePadReadState(handle, &gyroSample) == PAD_OK);
        Require(gyroSample.angular_velocity_z == 0.0f);

        gyroState.gyro = {subThreshold, subThreshold, subThreshold};
        PadPublishInput_nid_postfix(gyroState);
        Require(scePadReadState(handle, &gyroSample) == PAD_OK);
        Require(gyroSample.angular_velocity_x == 0.0f && gyroSample.angular_velocity_y == 0.0f && gyroSample.angular_velocity_z == 0.0f);
    }

    for (const float aboveThreshold : {deadband + 1e-4f, 0.02f, 0.1f, 1.0f, 5.0f, -deadband - 1e-4f, -0.02f, -0.1f, -1.0f, -5.0f}) {
        PadInputState gyroState;
        gyroState.hasMotion = true;
        gyroState.accel = {0.0f, 9.80665f, 0.0f};
        gyroState.gyro = {aboveThreshold, aboveThreshold, aboveThreshold};
        PadPublishInput_nid_postfix(gyroState);
        PadData gyroSample{};
        Require(scePadReadState(handle, &gyroSample) == PAD_OK);
        Require(gyroSample.angular_velocity_x == aboveThreshold);
        Require(gyroSample.angular_velocity_y == aboveThreshold);
        Require(gyroSample.angular_velocity_z == aboveThreshold);
    }

    Require(scePadSetAngularVelocityDeadbandState(handle, false) == PAD_OK);
    for (const float subThreshold : {0.005f, 0.01f, 0.015f, -0.005f, -0.01f, -0.015f}) {
        PadInputState gyroState;
        gyroState.hasMotion = true;
        gyroState.accel = {0.0f, 9.80665f, 0.0f};
        gyroState.gyro = {subThreshold, -subThreshold, subThreshold};
        PadPublishInput_nid_postfix(gyroState);
        PadData gyroSample{};
        Require(scePadReadState(handle, &gyroSample) == PAD_OK);
        Require(gyroSample.angular_velocity_x == subThreshold);
        Require(gyroSample.angular_velocity_y == -subThreshold);
        Require(gyroSample.angular_velocity_z == subThreshold);
    }

    for (const auto& [gx, gy, gz] : {
            std::array<float, 3>{10.0f, -10.0f, 15.0f},
            std::array<float, 3>{-25.0f, 30.0f, -35.0f},
            std::array<float, 3>{50.0f, -50.0f, 50.0f},
            std::array<float, 3>{-100.0f, 100.0f, -100.0f}}) {
        PadInputState extremeMotion;
        extremeMotion.hasMotion = true;
        extremeMotion.accel = {0.0f, 9.80665f, 0.0f};
        extremeMotion.gyro = {gx, gy, gz};
        PadPublishInput_nid_postfix(extremeMotion);
        PadData sample{};
        Require(scePadReadState(handle, &sample) == PAD_OK);
        Require(sample.angular_velocity_x == gx);
        Require(sample.angular_velocity_y == gy);
        Require(sample.angular_velocity_z == gz);
        const float norm = sample.orientation_w * sample.orientation_w +
            sample.orientation_x * sample.orientation_x +
            sample.orientation_y * sample.orientation_y +
            sample.orientation_z * sample.orientation_z;
        Require(std::isfinite(sample.orientation_w) && std::isfinite(sample.orientation_x) &&
            std::isfinite(sample.orientation_y) && std::isfinite(sample.orientation_z));
        Require(std::abs(norm - 1.0f) < 1e-3f);
    }

    Require(scePadSetMotionSensorState(handle, false) == PAD_OK);
    PadInputState motionDisabled;
    motionDisabled.hasMotion = true;
    motionDisabled.accel = {0.0f, 9.80665f, 0.0f};
    motionDisabled.gyro = {10.0f, 20.0f, 30.0f};
    PadPublishInput_nid_postfix(motionDisabled);
    PadData disabledSample{};
    Require(scePadReadState(handle, &disabledSample) == PAD_OK);
    Require(disabledSample.angular_velocity_x == 0.0f);
    Require(disabledSample.angular_velocity_y == 0.0f);
    Require(disabledSample.angular_velocity_z == 0.0f);
    Require(disabledSample.orientation_w == 1.0f);
    Require(disabledSample.orientation_x == 0.0f && disabledSample.orientation_y == 0.0f && disabledSample.orientation_z == 0.0f);

    Require(scePadSetMotionSensorState(handle, true) == PAD_OK);
    PadPublishInput_nid_postfix(PadInputState{});
    Require(scePadResetOrientation(handle) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(handle, false) == PAD_OK);
}

static void CheckTouchPadInformation(int handle) {
    PadControllerInformation info;
    std::memset(&info, 0x5a, sizeof(info));
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    Require(info.touchPadInfo.resolution.x == kTouchPadWidth);
    Require(info.touchPadInfo.resolution.y == kTouchPadHeight);
    Require(info.touchPadInfo.pixelDensity == 44.86f);
    Require(info.stickInfo.deadZoneLeft == 13 && info.stickInfo.deadZoneRight == 13);
    Require(info.connected && info.connectedCount == 1);
    Require(scePadGetControllerInformation(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadGetControllerInformation(invalid, &info) == PAD_ERROR_INVALID_HANDLE);
    }
}

static void CheckExtControllerInformation(int handle) {
    constexpr int notPermitted = static_cast<int>(0x80920101);
    std::array<std::uint8_t, 256> extended{};
    Require(scePadGetExtControllerInformation(handle, extended.data()) == notPermitted);
    Require(scePadGetExtControllerInformation(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadGetExtControllerInformation(invalid, extended.data()) == PAD_ERROR_INVALID_HANDLE);
    }
    const int special = scePadOpen_nid_postfix(0x20000099, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);
    extended.fill(0x5a);
    Require(scePadGetExtControllerInformation(special, extended.data()) == PAD_OK);
    for (std::size_t i = 0; i < 0x2c; ++i) Require(extended[i] == 0);
    for (std::size_t i = 0x2c; i < extended.size(); ++i) Require(extended[i] == 0x5a);
    errno = 71;
    Require(scePadGetExtControllerInformation(special, reinterpret_cast<void*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
}

static bool LightBarValid() {
    std::uint32_t seen = 0;
    PadOutputState state;
    Require(PadFetchOutput_nid_postfix(&seen, &state));
    return state.lightBarValid;
}

static void CheckHandleQueries(int user, int handle) {
    constexpr int notConnected = static_cast<int>(0x80920007);
    const int closed = handle + 1;
    const int special = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);
    Require(scePadIsValidHandle(handle, PAD_PORT_TYPE_STANDARD));
    Require(!scePadIsValidHandle(handle, PAD_PORT_TYPE_SPECIAL));
    Require(scePadIsValidHandle(special, PAD_PORT_TYPE_SPECIAL));
    Require(!scePadIsValidHandle(special, PAD_PORT_TYPE_STANDARD));
    Require(!scePadIsValidHandle(closed, PAD_PORT_TYPE_STANDARD));
    Require(!scePadIsValidHandle(0, PAD_PORT_TYPE_STANDARD));

    float value = 1.0f;
    Require(scePadGetMotionTimerUnit(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetMotionTimerUnit(handle, reinterpret_cast<float*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadGetMotionTimerUnit(closed, &value) == PAD_ERROR_INVALID_HANDLE && value == 0.0f);
    value = 1.0f;
    Require(scePadGetMotionTimerUnit(handle, &value) == notConnected && value == 0.0f);
    value = 1.0f;
    Require(scePadGetMotionTimerUnit(special, &value) == notConnected && value == 0.0f);

    PadMotionSensorPosition position{1.0f, 2.0f, 3.0f};
    Require(scePadGetMotionSensorPosition(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetMotionSensorPosition(closed, &position) == PAD_ERROR_INVALID_HANDLE);
    for (const int invalid : {-1, 0, 9999}) {
        Require(scePadGetMotionSensorPosition(invalid, &position) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadGetMotionSensorPosition(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadGetMotionSensorPosition(handle, &position) == notConnected);
    Require(position.x == 1.0f && position.y == 2.0f && position.z == 3.0f);

    float radius = 1.0f;
    Require(scePadGetSphereRadius(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetSphereRadius(handle, &radius) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadGetSphereRadius(special, &radius) == notConnected && radius == 1.0f);

    std::uint64_t address = 7;
    Require(scePadGetBluetoothAddress(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetBluetoothAddress(closed, &address) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadGetBluetoothAddress(handle, &address) == notConnected && address == 7);

    std::array<std::uint8_t, 0x80> leonardo{};
    std::array<std::uint8_t, 0x20> unique;
    unique.fill(0xaa);
    leonardo[0x5c] = 0x13;
    Require(scePadParseUniqueDataLeonardo(handle, nullptr, reinterpret_cast<PadLeonardoUniqueData*>(unique.data())) == PAD_ERROR_INVALID_ARG);
    Require(scePadParseUniqueDataLeonardo(handle, reinterpret_cast<const PadLeonardoData*>(leonardo.data()), nullptr) == PAD_ERROR_INVALID_ARG);
    Require(unique[0] == 0xaa);
    Require(scePadParseUniqueDataLeonardo(handle, reinterpret_cast<const PadLeonardoData*>(leonardo.data()), reinterpret_cast<PadLeonardoUniqueData*>(unique.data())) == PAD_ERROR_INVALID_HANDLE);
    for (std::size_t i = 0; i < unique.size(); ++i) Require(unique[i] == (i < 0x18 ? 0 : 0xaa));

    const PadLightBarParam color{10, 20, 30};
    Require(scePadSetLightBar(handle, &color) == PAD_OK && LightBarValid());
    Require(scePadResetLightBarAllByPortType(3) == PAD_ERROR_INVALID_ARG);
    Require(scePadResetLightBarAllByPortType(PAD_PORT_TYPE_SPECIAL) == PAD_OK && LightBarValid());
    Require(scePadResetLightBarAllByPortType(PAD_PORT_TYPE_STANDARD) == PAD_OK && !LightBarValid());
    Require(scePadSetLightBar(handle, &color) == PAD_OK && LightBarValid());
    Require(scePadResetLightBarAll() == PAD_OK && !LightBarValid());
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(!scePadIsValidHandle(special, PAD_PORT_TYPE_SPECIAL));
}

static void CheckSetParameterGuestMemory(int handle) {
    errno = 91;
    Require(Faults([&] { scePadSetVibration(handle, reinterpret_cast<const PadVibrationParam*>(0x10)); }, "scePadSetVibration"));
    Require(errno == 91);
    errno = 92;
    Require(Faults([&] { scePadSetVibrationForce(handle, reinterpret_cast<const PadVibrationParam*>(0x10)); }, "scePadSetVibrationForce"));
    Require(errno == 92);
    errno = 93;
    Require(Faults([&] { scePadSetLightBar(handle, reinterpret_cast<const PadLightBarParam*>(0x10)); }, "scePadSetLightBar"));
    Require(errno == 93);
    errno = 94;
    Require(Faults([&] { scePadSetVolumeGain(handle, reinterpret_cast<const PadVolumeGain*>(0x10)); }, "scePadSetVolumeGain"));
    Require(errno == 94);
    PadDeviceClassData classData;
    std::memset(&classData, 0xaa, sizeof(classData));
    errno = 95;
    Require(Faults([&] { scePadDeviceClassParseData(handle, reinterpret_cast<const PadData*>(0x10), &classData); }, "scePadDeviceClassParseData"));
    Require(errno == 95);
    for (std::size_t index = 0; index < sizeof(classData); ++index) {
        Require(reinterpret_cast<const std::uint8_t*>(&classData)[index] == 0xaa);
    }
    const PadData padData{};
    errno = 96;
    Require(Faults([&] { scePadDeviceClassParseData(handle, &padData, reinterpret_cast<PadDeviceClassData*>(0x10)); }, "scePadDeviceClassParseData"));
    Require(errno == 96);
    const PadVibrationParam vibration{9, 10};
    const PadLightBarParam color{11, 12, 13};
    const PadVolumeGain gain{14, 15, 0, 16};
    Require(scePadSetVibration(handle, &vibration) == PAD_OK);
    Require(scePadSetVibrationForce(handle, &vibration) == PAD_OK);
    Require(scePadSetLightBar(handle, &color) == PAD_OK && LightBarValid());
    Require(scePadSetVolumeGain(handle, &gain) == PAD_OK);
    PadDeviceClassData parsed{};
    Require(scePadDeviceClassParseData(handle, &padData, &parsed) == PAD_OK);
    Require(parsed.deviceClass == PAD_DEVICE_CLASS_STANDARD && !parsed.dataValid);
}

static void CheckVirtualTouchContact(int handle) {
    PadInputState left;
    left.touchLeft = true;
    PadPublishInput_nid_postfix(left);
    PadData leftState{};
    Require(scePadReadState(handle, &leftState) == PAD_OK);
    Require(leftState.touch_data_touch_num == 1);
    Require(leftState.touch_data_touch0_x == kTouchPadWidth / 4);
    Require(leftState.touch_data_touch0_y == kTouchPadHeight / 2);
    const auto leftData = Pad::ReadState();
    Require(leftData.touch_data_touch_num == 1);
    Require(leftData.touch_data_touch0_x == kTouchPadWidth / 4);
    Require(leftData.touch_data_touch0_y == kTouchPadHeight / 2);

    PadInputState right;
    right.touchRight = true;
    PadPublishInput_nid_postfix(right);
    PadData rightState{};
    Require(scePadReadState(handle, &rightState) == PAD_OK);
    Require(rightState.touch_data_touch_num == 1);
    Require(rightState.touch_data_touch0_x == kTouchPadWidth * 3 / 4);
    Require(rightState.touch_data_touch0_y == kTouchPadHeight / 2);
    const auto rightData = Pad::ReadState();
    Require(rightData.touch_data_touch_num == 1);
    Require(rightData.touch_data_touch0_x == kTouchPadWidth * 3 / 4);
    Require(rightData.touch_data_touch0_y == kTouchPadHeight / 2);

    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
}

static void CheckPartialTrigger() {
    PadInputState partial;
    partial.buttons = static_cast<std::uint32_t>(Pad::PadButton::L2) | static_cast<std::uint32_t>(Pad::PadButton::R2);
    partial.analogButtonsL2 = 1;
    partial.analogButtonsR2 = 73;
    PadPublishInput_nid_postfix(partial);
    const auto data = Pad::ReadState();
    Require(data.buttons == partial.buttons);
    Require(data.analog_buttons_l2 == 1 && data.analog_buttons_r2 == 73);
    PadInputState digital;
    digital.buttons = static_cast<std::uint32_t>(Pad::PadButton::L2);
    PadPublishInput_nid_postfix(digital);
    Require(Pad::ReadState().analog_buttons_l2 == 255);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
}

static void CheckReadQueue(int handle) {
    PadData drained[64]{};
    scePadRead_nid_postfix(handle, drained, 64);
    PadInputState pressed;
    pressed.buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(PadInputState{});
    PadData data[4]{};
    Require(scePadRead_nid_postfix(handle, data, 4) == 2);
    Require((data[0].buttons & pressed.buttons) != 0);
    Require((data[1].buttons & pressed.buttons) == 0);
    Require(data[0].timestamp <= data[1].timestamp);
    Require(scePadRead_nid_postfix(handle, data, 4) == 1);
    Require(data[0].buttons == 0);
    errno = 71;
    Require(scePadRead_nid_postfix(handle, reinterpret_cast<PadData*>(std::uintptr_t{0x10}), 4) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
}

static void CheckTapBetweenReads() {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
    PadInputState pressed;
    pressed.buttons = cross;
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(PadInputState{});
    Require((Pad::ReadState().buttons & cross) != 0);
    Require((Pad::ReadState().buttons & cross) == 0);
    PadPublishInput_nid_postfix(pressed);
    Require((Pad::ReadState().buttons & cross) != 0);
    Require((Pad::ReadState().buttons & cross) != 0);
    PadPublishInput_nid_postfix(PadInputState{});
    Require((Pad::ReadState().buttons & cross) == 0);
}

static void CheckCaptureHidesEarlierInput() {
    constexpr std::uint32_t intercepted = 0x80000000u;
    PadInputState pressed;
    pressed.buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadInputState captured;
    captured.intercepted = true;
    PadData drained[64]{};
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
    Pad::Read(drained, 64, 0);
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(captured);
    Require(Pad::ReadState().buttons == intercepted);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
    Pad::Read(drained, 64, 0);
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(captured);
    PadData data[64]{};
    const int count = Pad::Read(data, 64, 0);
    Require(count >= 1);
    for (int index = 0; index < count; ++index) Require(data[index].buttons == intercepted);
    Require(Pad::ReadState().buttons == intercepted);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::ReadState();
    Pad::Read(drained, 64, 0);
}

static bool ReadTwiceWithin(int handle, std::chrono::milliseconds limit) {
    PadData data{};
    const auto start = std::chrono::steady_clock::now();
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(scePadReadState(handle, &data) == PAD_OK);
    return std::chrono::steady_clock::now() - start < limit;
}

static void CheckLatchedPressLifetime(int handle) {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    const auto circle = static_cast<std::uint32_t>(Pad::PadButton::Circle);
    PadInputState pressed;
    PadData data{};
    PadData drained[64]{};
    scePadRead_nid_postfix(handle, drained, 64);
    pressed.buttons = cross;
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(PadInputState{});
    Require(scePadRead_nid_postfix(handle, drained, 64) >= 1);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require((data.buttons & cross) == 0);
    while (!ReadTwiceWithin(handle, std::chrono::milliseconds(50))) {}
    pressed.buttons = cross;
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(PadInputState{});
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require((data.buttons & cross) == 0);
    bool readInTime = false;
    for (int attempt = 0; attempt < 50 && !readInTime; ++attempt) {
        const bool closeReads = ReadTwiceWithin(handle, std::chrono::milliseconds(50));
        pressed.buttons = cross;
        PadPublishInput_nid_postfix(pressed);
        PadPublishInput_nid_postfix(PadInputState{});
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        pressed.buttons = circle;
        const auto tap = std::chrono::steady_clock::now();
        PadPublishInput_nid_postfix(pressed);
        PadPublishInput_nid_postfix(PadInputState{});
        Require(scePadReadState(handle, &data) == PAD_OK);
        readInTime = closeReads && std::chrono::steady_clock::now() - tap < std::chrono::milliseconds(50);
    }
    if (!readInTime) {
        std::fputs("released circle tap was not read within 50 ms of a close read pair in 50 attempts\n", stderr);
        std::abort();
    }
    Require((data.buttons & cross) == 0);
    Require((data.buttons & circle) != 0);
}

static void CheckIndependentPressExpiry(int handle) {
    const auto r2 = static_cast<std::uint32_t>(Pad::PadButton::R2);
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (!ReadTwiceWithin(handle, std::chrono::milliseconds(50))) continue;
        PadInputState trigger;
        trigger.buttons = r2;
        trigger.analogButtonsR2 = 200;
        PadInputState button;
        button.buttons = cross;
        const auto first = std::chrono::steady_clock::now();
        PadPublishInput_nid_postfix(trigger);
        PadPublishInput_nid_postfix(PadInputState{});
        std::this_thread::sleep_for(std::chrono::milliseconds(65));
        const auto second = std::chrono::steady_clock::now();
        PadPublishInput_nid_postfix(button);
        PadPublishInput_nid_postfix(PadInputState{});
        std::this_thread::sleep_for(std::chrono::milliseconds(65));
        PadData data{};
        Require(scePadReadState(handle, &data) == PAD_OK);
        if (second - first >= std::chrono::milliseconds(100) || std::chrono::steady_clock::now() - second >= std::chrono::milliseconds(100)) continue;
        Require((data.buttons & (r2 | cross)) == cross);
        Require(data.analog_buttons_r2 == 0);
        return;
    }
    std::abort();
}

static void CheckLatchedPressAtSlowReads(int handle) {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadInputState pressed;
    pressed.buttons = cross;
    PadData data{};
    auto secondRead = std::chrono::steady_clock::now();
    do {
        Require(scePadReadState(handle, &data) == PAD_OK);
        std::this_thread::sleep_for(std::chrono::milliseconds(170));
        secondRead = std::chrono::steady_clock::now();
        Require(scePadReadState(handle, &data) == PAD_OK);
        PadPublishInput_nid_postfix(pressed);
        PadPublishInput_nid_postfix(PadInputState{});
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        Require(scePadReadState(handle, &data) == PAD_OK);
    } while (std::chrono::steady_clock::now() - secondRead > std::chrono::milliseconds(250));
    Require((data.buttons & cross) != 0);
    PadPublishInput_nid_postfix(pressed);
    PadPublishInput_nid_postfix(PadInputState{});
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require((data.buttons & cross) == 0);
}

static void CheckLatchedPressPerPort() {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadInputState pressed;
    pressed.buttons = cross;
    PadData data{};
    auto secondRead = std::chrono::steady_clock::now();
    do {
        Pad::ReadState(0);
        Pad::ReadState(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(170));
        secondRead = std::chrono::steady_clock::now();
        Pad::ReadState(0);
        Pad::ReadState(1);
        PadPublishInputForPort_nid_postfix(0, pressed);
        PadPublishInputForPort_nid_postfix(0, PadInputState{});
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        data = Pad::ReadState(0);
    } while (std::chrono::steady_clock::now() - secondRead > std::chrono::milliseconds(250));
    Require((data.buttons & cross) != 0);
}

static PadData DefaultPadData() {
    PadData data;
    std::memset(&data, 0, sizeof(data));
    data.left_stick_x = data.left_stick_y = data.right_stick_x = data.right_stick_y = 0x80;
    data.orientation_w = 1.0f;
    data.acceleration_y = 1.0f;
    return data;
}

static bool HoldsDefaults(const PadData& data) {
    const PadData defaults = DefaultPadData();
    return std::memcmp(&data, &defaults, sizeof(data)) == 0;
}

static void CheckReadStateHandle(int handle) {
    PadData data{};
    Require(scePadReadState(0, &data) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadState(handle + 1, &data) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadRead_nid_postfix(0, &data, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(scePadRead_nid_postfix(handle, nullptr, 1) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(handle, &data, 0) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(handle, &data, -1) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadState(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(0, nullptr, 1) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(0, &data, 0) == PAD_ERROR_INVALID_ARG);
    PadData many[65]{};
    Require(scePadRead_nid_postfix(handle, many, 65) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(0, many, 65) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(handle, many, 64) >= 0);
    std::memset(&data, 0x5a, sizeof(data));
    Require(scePadReadState(0, &data) == PAD_ERROR_INVALID_HANDLE && HoldsDefaults(data));
}

static void CheckSpecialPort(int user, int handle) {
    constexpr int noHandle = static_cast<int>(0x80920008);
    constexpr int alreadyOpened = static_cast<int>(0x80920004);
    const int special = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0 && special != handle);
    Require(scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr) == alreadyOpened);
    Require(scePadGetHandle(user, PAD_PORT_TYPE_SPECIAL, 0) == special);
    Require(scePadGetHandle(user, 0, 0) == handle);
    PadData data[2];
    std::memset(data, 0xff, sizeof(data));
    Require(scePadRead_nid_postfix(special, nullptr, 1) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(special, data, 0) == PAD_ERROR_INVALID_ARG);
    Require(scePadRead_nid_postfix(special, data, 2) == 1);
    Require(!data[0].connected && data[0].connected_count == 0 && data[0].buttons == 0 && data[0].timestamp == 0);
    Require(data[0].left_stick_x == 0x80 && data[0].left_stick_y == 0x80 && data[0].right_stick_x == 0x80 && data[0].right_stick_y == 0x80);
    Require(data[0].analog_buttons_l2 == 0 && data[0].orientation_x == 0.0f && data[0].orientation_w == 1.0f);
    Require(data[0].acceleration_x == 0.0f && data[0].acceleration_y == 1.0f && data[0].acceleration_z == 0.0f && data[0].touch_data_touch_num == 0);
    Require(data[1].buttons == 0xffffffff);
    std::memset(data, 0xff, sizeof(data[0]));
    Require(scePadReadState(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadState(special, data) == PAD_OK);
    Require(!data[0].connected && data[0].connected_count == 0 && data[0].buttons == 0);
    Require(data[0].left_stick_x == 0x80 && data[0].orientation_w == 1.0f && data[0].acceleration_y == 1.0f);
    PadControllerInformation info;
    std::memset(&info, 0xff, sizeof(info));
    Require(scePadGetControllerInformation(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetControllerInformation(special, &info) == PAD_OK);
    Require(!info.connected && info.connectedCount == 0 && info.deviceClass == 0);
    PadDeviceClassData classData;
    std::memset(&classData, 0xff, sizeof(classData));
    Require(scePadDeviceClassParseData(special, data, &classData) == PAD_OK);
    Require(!classData.dataValid && classData.deviceClass == 0);
    PadDeviceClassExtendedInformation extended;
    std::memset(&extended, 0xff, sizeof(extended));
    Require(scePadDeviceClassGetExtendedInformation(special, &extended) == PAD_OK);
    Require(extended.deviceClass == -1 && extended.reserved[0] == 0);
    Require(scePadDeviceClassGetExtendedInformation(handle, &extended) == PAD_OK);
    errno = 71;
    Require(scePadDeviceClassGetExtendedInformation(handle, reinterpret_cast<PadDeviceClassExtendedInformation*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(extended.deviceClass == 0);
    std::int32_t specialType = -1;
    Require(scePadGetControllerType(special, &specialType) == PAD_OK);
    Require(specialType == PAD_CONTROLLER_TYPE_UNKNOWN);
    const PadVibrationParam vibration{0, 0};
    const PadLightBarParam lightBar{0, 0, 255};
    Require(scePadSetVibration(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetVibration(special, &vibration) == PAD_OK);
    Require(scePadSetLightBar(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetLightBar(special, &lightBar) == PAD_OK);
    Require(scePadResetLightBar(special) == PAD_OK);
    Require(scePadSetMotionSensorState(special, true) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(special, true) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(special, false) == PAD_OK);
    for (const int invalidHandle : {-9999, -100, -2, -1, 0, special + 1, 9999}) {
        Require(scePadSetAngularVelocityDeadbandState(invalidHandle, true) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetAngularVelocityDeadbandState(invalidHandle, false) == PAD_ERROR_INVALID_HANDLE);
    }
    Require(scePadSetVibrationMode(special, 1) == PAD_OK);
    Require(scePadSetVibrationMode(special, 4) == PAD_OK);
    Require(scePadSetVibrationMode(special, 6) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetTiltCorrectionState(special, true) == PAD_OK);
    Require(scePadResetOrientation(special) == PAD_OK);
    Require(scePadReadState(handle, data) == PAD_OK);
    Require(data[0].connected);
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    Require(info.connected && info.connectedCount == 1);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadGetHandle(user, PAD_PORT_TYPE_SPECIAL, 0) == noHandle);
    Require(scePadClose_nid_postfix(special) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibrationMode(special, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibrationMode(special, 0) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetAngularVelocityDeadbandState(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(special, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadRead_nid_postfix(special, data, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadState(special, data) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadGetControllerInformation(special, &info) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibration(special, &vibration) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibration(special, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalidHandle : {-1, -2, -100}) {
        Require(scePadSetVibration(invalidHandle, &vibration) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetVibration(invalidHandle, nullptr) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadSetLightBar(special, &lightBar) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadResetLightBar(special) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetMotionSensorState(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTiltCorrectionState(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadResetOrientation(special) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadGetControllerType(special, &specialType) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadDeviceClassParseData(special, data, &classData) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadDeviceClassGetExtendedInformation(special, &extended) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadDisableVibration(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadDisableTriggerEffect(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadIsLightBarBaseBrightnessControllable(special) == PAD_ERROR_INVALID_HANDLE);
    Require(!scePadIsValidHandle(special, PAD_PORT_TYPE_SPECIAL));
    for (const int invalidHandle : {-1, 0, 12345, PAD_SPECIAL_HANDLE + PAD_SPECIAL_HANDLE_COUNT}) {
        Require(scePadClose_nid_postfix(invalidHandle) == PAD_ERROR_INVALID_HANDLE);
        Require(!scePadIsValidHandle(invalidHandle, PAD_PORT_TYPE_STANDARD));
        Require(!scePadIsValidHandle(invalidHandle, PAD_PORT_TYPE_SPECIAL));
    }
    Require(scePadGetHandle(user, 0, 0) == handle);
    Require(scePadReadState(handle, data) == PAD_OK);
    const int other = user + 1;
    const int first = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    const int second = scePadOpen_nid_postfix(other, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(first > 0 && second > 0 && first != second && second != handle);
    Require(scePadGetHandle(user, PAD_PORT_TYPE_SPECIAL, 0) == first);
    Require(scePadGetHandle(other, PAD_PORT_TYPE_SPECIAL, 0) == second);
    Require(scePadOpen_nid_postfix(other, PAD_PORT_TYPE_SPECIAL, 0, nullptr) == alreadyOpened);
    Require(scePadClose_nid_postfix(first) == PAD_OK);
    Require(scePadGetHandle(user, PAD_PORT_TYPE_SPECIAL, 0) == noHandle);
    Require(scePadGetHandle(other, PAD_PORT_TYPE_SPECIAL, 0) == second);
    Require(scePadRead_nid_postfix(first, data, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadRead_nid_postfix(second, data, 1) == 1);
    Require(!data[0].connected);
    const int again = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(again > 0 && again != second);
    Require(scePadGetHandle(user, PAD_PORT_TYPE_SPECIAL, 0) == again);
    Require(scePadClose_nid_postfix(again) == PAD_OK);
    Require(scePadClose_nid_postfix(second) == PAD_OK);
    Require(scePadGetHandle(other, PAD_PORT_TYPE_SPECIAL, 0) == noHandle);
    std::array<int, 16> handles{};
    for (int i = 0; i < 16; ++i) {
        handles[i] = scePadOpen_nid_postfix(user + i, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
        Require(handles[i] > 0 && handles[i] != handle && (i == 0 || handles[i] != handles[i - 1]));
    }
    Require(scePadOpen_nid_postfix(user + 16, PAD_PORT_TYPE_SPECIAL, 0, nullptr) == static_cast<int>(0x809b0081));
    Require(scePadGetHandle(user + 16, PAD_PORT_TYPE_SPECIAL, 0) == noHandle);
    Require(scePadGetHandle(user + 15, PAD_PORT_TYPE_SPECIAL, 0) == handles[15]);
    for (int i = 0; i < 16; ++i) Require(scePadClose_nid_postfix(handles[i]) == PAD_OK);
    Require(scePadGetHandle(user + 15, PAD_PORT_TYPE_SPECIAL, 0) == noHandle);
    Require(scePadGetHandle(user, 0, 0) == handle);
}

static void CheckHeldSampleTimes(int handle) {
    PadData samples[64]{};
    scePadRead_nid_postfix(handle, samples, 64);
    PadInputState held;
    held.buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    held.sticks[0] = 200;
    PadPublishInput_nid_postfix(held);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    PadData first{}, second{};
    Require(scePadReadState(handle, &first) == PAD_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    Require(scePadReadState(handle, &second) == PAD_OK);
    Require(first.buttons == held.buttons && second.buttons == held.buttons);
    Require(first.left_stick_x == 200 && second.left_stick_x == 200);
    if (second.timestamp <= first.timestamp) {
        std::fputs("scePadReadState returned a stale timestamp for held input\n", stderr);
        std::abort();
    }
    Require(scePadRead_nid_postfix(handle, samples, 64) == 1);
    Require(samples[0].buttons == held.buttons && samples[0].timestamp <= first.timestamp);
    Require(scePadRead_nid_postfix(handle, &first, 1) == 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    Require(scePadRead_nid_postfix(handle, &second, 1) == 1);
    Require(first.buttons == held.buttons && second.buttons == held.buttons);
    Require(first.left_stick_x == 200 && second.left_stick_x == 200);
    if (second.timestamp <= first.timestamp) {
        std::fputs("scePadRead returned a stale timestamp for held input\n", stderr);
        std::abort();
    }
    PadPublishInput_nid_postfix(PadInputState{});
}

static void CheckRemoteController(int handle) {
    bool remote = true;
    Require(scePadIsRemoteController(handle + 1, &remote) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadIsRemoteController(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(remote);
    errno = 71;
    Require(scePadIsRemoteController(handle, reinterpret_cast<bool*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadIsRemoteController(handle, &remote) == PAD_OK);
    Require(!remote);
}

static void CheckTrackerDevices(int handle) {
    for (const int candidate : {handle, handle + 1}) {
        Require(!scePadIsDS4Connected(candidate));
        Require(!scePadIsBlasterConnected(candidate));
        Require(!scePadIsMoveConnected(candidate));
    }
}

static void CheckSystemRemote(int handle) {
    constexpr int noHandle = static_cast<int>(0x80920008);
    Require(scePadGetHandle(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0) == noHandle);
    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote > 0 && remote != handle);
    Require(scePadGetHandle(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0) == remote);
    Require(scePadGetHandle(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 1) == noHandle);
    PadData drained[64]{};
    scePadRead_nid_postfix(handle, drained, 64);
    PadInputState pressed;
    pressed.buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadPublishInput_nid_postfix(pressed);
    PadData data{};
    data.buttons = ~0u;
    data.connected = true;
    Require(scePadReadState(remote, &data) == PAD_OK);
    Require(data.buttons == 0 && !data.connected);
    Require(scePadReadState(remote, nullptr) == PAD_ERROR_INVALID_ARG);
    PadData queued[4]{};
    queued[0].connected = true;
    Require(scePadRead_nid_postfix(remote, queued, 4) == 1);
    Require(queued[0].buttons == 0 && !queued[0].connected);
    PadLightBarParam lightBar{1, 2, 3};
    Require(scePadSetLightBar(remote, &lightBar) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require((data.buttons & pressed.buttons) != 0 && data.connected);
    PadPublishInput_nid_postfix(PadInputState{});
    scePadRead_nid_postfix(handle, drained, 64);
    Require(scePadClose_nid_postfix(remote) == PAD_OK);
    Require(scePadGetHandle(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0) == noHandle);
    Require(scePadReadState(remote, &data) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadState(handle, &data) == PAD_OK);
}

static void CheckIsValidHandle(int user, int handle) {
    Require(scePadIsValidHandle(handle, PAD_PORT_TYPE_STANDARD));
    for (const int type : {PAD_PORT_TYPE_SPECIAL, PAD_PORT_TYPE_REMOTE, 1, 3, 4, 5, -1}) Require(!scePadIsValidHandle(handle, type));
    for (const int other : {handle + 1, PAD_HANDLE_BASE + PAD_MAX_CONTROLLERS, 0, -1, INT_MIN, INT_MAX, PAD_SPECIAL_HANDLE}) {
        Require(!scePadIsValidHandle(other, PAD_PORT_TYPE_STANDARD));
    }
    Require(scePadClose_nid_postfix(INT_MIN) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadClose_nid_postfix(INT_MAX) == PAD_ERROR_INVALID_HANDLE);
    const std::uint8_t extParam[16]{};
    Require(scePadOpenExt(INT_MIN, PAD_PORT_TYPE_STANDARD, 0, extParam) == PAD_ERROR_INVALID_ARG);
    const int special = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special >= PAD_SPECIAL_HANDLE);
    Require(scePadIsValidHandle(special, PAD_PORT_TYPE_SPECIAL) && !scePadIsValidHandle(special, PAD_PORT_TYPE_STANDARD));
    Require(!scePadIsValidHandle(special + 1, PAD_PORT_TYPE_SPECIAL));
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(!scePadIsValidHandle(special, PAD_PORT_TYPE_SPECIAL));
    Require(!scePadIsValidHandle(PAD_REMOTE_HANDLE, PAD_PORT_TYPE_REMOTE));
    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote == PAD_REMOTE_HANDLE);
    Require(scePadIsValidHandle(remote, PAD_PORT_TYPE_REMOTE) && !scePadIsValidHandle(remote, PAD_PORT_TYPE_STANDARD));
    Require(scePadClose_nid_postfix(remote) == PAD_OK);
    Require(!scePadIsValidHandle(remote, PAD_PORT_TYPE_REMOTE));
}

static PadOutputState OutputOf(int port) {
    std::uint32_t seen = 0xffffffffu;
    PadOutputState output;
    Require(PadFetchOutputForPort_nid_postfix(port, &seen, &output));
    return output;
}

static bool LightBarIs(int port, bool valid, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const PadOutputState output = OutputOf(port);
    return output.lightBarValid == valid && output.lightBar[0] == r && output.lightBar[1] == g && output.lightBar[2] == b;
}

static void CheckLightBarResets(int user, int handle) {
    const PadLightBarParam color{10, 20, 30};
    const auto setBoth = [&] {
        Require(scePadSetLightBar(handle, &color) == PAD_OK);
        Pad::SetLightBar(2, true, 40, 50, 60);
        Require(LightBarIs(0, true, 10, 20, 30) && LightBarIs(2, true, 40, 50, 60));
    };
    const auto openPortReset = [] { return LightBarIs(0, false, 0, 0, 0) && LightBarIs(2, true, 40, 50, 60); };
    setBoth();
    Require(scePadResetLightBarAll() == PAD_OK && openPortReset());
    Require(scePadResetLightBarAll() == PAD_OK && openPortReset());
    setBoth();
    const int special = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special >= PAD_SPECIAL_HANDLE);
    for (const std::uint32_t type : {1u, 2u}) Require(scePadResetLightBarAllByPortType(type) == PAD_OK);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    for (const std::uint32_t type : {3u, 4u, 5u, 6u, 16u, 0xffu, 0xffffffffu}) Require(scePadResetLightBarAllByPortType(type) == PAD_ERROR_INVALID_ARG);
    Require(LightBarIs(0, true, 10, 20, 30) && LightBarIs(2, true, 40, 50, 60));
    Require(scePadResetLightBarAllByPortType(PAD_PORT_TYPE_STANDARD) == PAD_OK && openPortReset());
    Pad::SetLightBar(2, false, 0, 0, 0);
    const PadLightBarParam lightOff{0, 0, 0};
    const PadLightBarParam lightFull{255, 255, 255};
    const PadLightBarParam red{255, 0, 0};
    const PadLightBarParam green{0, 255, 0};
    const PadLightBarParam blue{0, 0, 255};
    const PadLightBarParam mixed{128, 64, 192};
    Require(scePadSetLightBar(handle, &lightOff) == PAD_OK && LightBarIs(0, true, 0, 0, 0));
    Require(scePadSetLightBar(handle, &red) == PAD_OK && LightBarIs(0, true, 255, 0, 0));
    Require(scePadSetLightBar(handle, &green) == PAD_OK && LightBarIs(0, true, 0, 255, 0));
    Require(scePadSetLightBar(handle, &blue) == PAD_OK && LightBarIs(0, true, 0, 0, 255));
    Require(scePadSetLightBar(handle, &lightFull) == PAD_OK && LightBarIs(0, true, 255, 255, 255));
    Require(scePadSetLightBar(handle, &mixed) == PAD_OK && LightBarIs(0, true, 128, 64, 192));
    Require(scePadSetLightBar(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadSetLightBar(invalid, &mixed) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetLightBar(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadResetLightBar(handle) == PAD_OK && LightBarIs(0, false, 0, 0, 0));
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadResetLightBar(invalid) == PAD_ERROR_INVALID_HANDLE);
    }
    Require(scePadIsLightBarBaseBrightnessControllable(handle) == 1);
    Require(scePadSetLightBarBaseBrightness(handle, 100) == PAD_OK);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadIsLightBarBaseBrightnessControllable(invalid) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetLightBarBaseBrightness(invalid, 100) == PAD_ERROR_INVALID_HANDLE);
    }
}

static bool VibrationIs(int port, std::uint8_t large, std::uint8_t small) {
    const PadOutputState output = OutputOf(port);
    return output.vibrationLarge == large && output.vibrationSmall == small;
}

static void CheckVibrationForce(int user, int handle) {
    const PadVibrationParam strong{70, 80};
    const PadVibrationParam weak{5, 6};
    Require(scePadSetVibrationForce(handle, &strong) == PAD_OK && VibrationIs(0, 70, 80));
    Require(scePadSetVibration(handle, &weak) == PAD_OK && VibrationIs(0, 5, 6));
    Require(scePadSetVibrationForce(handle, &weak) == scePadSetVibration(handle, &weak) && VibrationIs(0, 5, 6));
    Require(scePadSetVibrationForce(handle, nullptr) == PAD_ERROR_INVALID_ARG && VibrationIs(0, 5, 6));
    for (const int other : {handle + 1, 0x999, -1}) Require(scePadSetVibrationForce(other, nullptr) == PAD_ERROR_INVALID_ARG);
    const int special = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special >= PAD_SPECIAL_HANDLE);
    Require(scePadSetVibrationForce(special, &strong) == PAD_OK && VibrationIs(0, 5, 6));
    Require(scePadSetVibrationForce(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadSetVibration(special, &strong) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetVibration(special, nullptr) == PAD_ERROR_INVALID_ARG);
    const PadVibrationParam off{0, 0};
    Require(scePadSetVibrationForce(handle, &off) == PAD_OK && VibrationIs(0, 0, 0));
    const PadVibrationParam minVib{0, 0};
    const PadVibrationParam maxVib{255, 255};
    const PadVibrationParam asymmetric1{0, 255};
    const PadVibrationParam asymmetric2{255, 0};
    const PadVibrationParam mixedVib{128, 64};
    Require(scePadSetVibration(handle, &minVib) == PAD_OK && VibrationIs(0, 0, 0));
    Require(scePadSetVibration(handle, &maxVib) == PAD_OK && VibrationIs(0, 255, 255));
    Require(scePadSetVibration(handle, &asymmetric1) == PAD_OK && VibrationIs(0, 0, 255));
    Require(scePadSetVibration(handle, &asymmetric2) == PAD_OK && VibrationIs(0, 255, 0));
    Require(scePadSetVibration(handle, &mixedVib) == PAD_OK && VibrationIs(0, 128, 64));
    Require(scePadSetVibration(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalidHandle : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadSetVibration(invalidHandle, &mixedVib) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetVibration(invalidHandle, nullptr) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadDisableVibration(handle, true) == PAD_OK && VibrationIs(0, 0, 0));
    Require(scePadDisableVibration(handle, false) == PAD_OK);
    for (const int invalidHandle : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadDisableVibration(invalidHandle, true) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetVibrationMode(invalidHandle, 1) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetVibrationMode(invalidHandle, 0) == PAD_ERROR_INVALID_ARG);
        Require(scePadSetVibrationMode(invalidHandle, -1) == PAD_ERROR_INVALID_ARG);
    }
    for (const auto& [large, small] : {
            std::pair<std::uint8_t, std::uint8_t>{1, 1},
            std::pair<std::uint8_t, std::uint8_t>{127, 128},
            std::pair<std::uint8_t, std::uint8_t>{254, 255},
            std::pair<std::uint8_t, std::uint8_t>{255, 254}}) {
        const PadVibrationParam param{large, small};
        Require(scePadSetVibration(handle, &param) == PAD_OK && VibrationIs(0, large, small));
    }
    for (const int validMode : {1, 2, 3, 4, 5}) {
        Require(scePadSetVibrationMode(handle, validMode) == PAD_OK && OutputOf(0).vibrationMode == validMode);
    }
    for (const int invalidMode : {-999, -1, 0, 6, 7, 100, 0x7fffffff}) {
        Require(scePadSetVibrationMode(handle, invalidMode) == PAD_ERROR_INVALID_ARG);
    }
}

static bool TriggerIs(int trigger, bool valid, std::uint32_t mode, const std::array<std::uint8_t, 11>& effect, std::uint8_t fallback) {
    const PadOutputState output = OutputOf(0);
    const PadTriggerRequest& request = output.trigger[trigger];
    return request.valid == valid && request.mode == mode && std::memcmp(request.effect, effect.data(), effect.size()) == 0 && request.fallback == fallback;
}

static void CheckRapidTriggerTransitions(int handle) {
    std::array<std::uint8_t, 120> param{};
    const auto setCommand = [&](int trigger, std::uint32_t mode, const std::array<std::uint8_t, 11>& data) {
        std::memcpy(param.data() + 8 + 56 * trigger, &mode, sizeof(mode));
        std::copy(data.begin(), data.end(), param.begin() + 16 + 56 * trigger);
    };

    const std::array<std::uint8_t, 11> feedback{3, 6};
    const std::array<std::uint8_t, 11> weapon{2, 6, 7};
    const std::array<std::uint8_t, 11> bow{1, 2, 3, 4, 5, 6, 7, 8, 8, 8};
    const std::array<std::uint8_t, 11> gallop{2, 7, 2, 8};
    const std::array<std::uint8_t, 11> machine{25, 1, 2, 3, 4, 5, 6, 7, 8, 8};
    const std::array<std::uint8_t, 11> vibration{0, 4, 40};
    const std::array<std::uint8_t, 11> off{};

    for (int cycle = 0; cycle < 50; ++cycle) {
        param[0] = 0x01;
        setCommand(0, 1, feedback);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        Require(OutputOf(0).trigger[0].valid && OutputOf(0).trigger[0].mode == 1 && OutputOf(0).trigger[0].effect[0] == 0x21);

        param[0] = 0x02;
        setCommand(1, 2, weapon);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        Require(OutputOf(0).trigger[1].valid && OutputOf(0).trigger[1].mode == 2 && OutputOf(0).trigger[1].effect[0] == 0x25);

        param[0] = 0x01;
        setCommand(0, 4, bow);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        Require(OutputOf(0).trigger[0].valid && OutputOf(0).trigger[0].mode == 4 && OutputOf(0).trigger[0].effect[0] == 0x21);

        param[0] = 0x02;
        setCommand(1, 5, gallop);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        Require(OutputOf(0).trigger[1].valid && OutputOf(0).trigger[1].mode == 5 && OutputOf(0).trigger[1].effect[0] == 0x22);

        param[0] = 0x03;
        setCommand(0, 6, machine);
        setCommand(1, 3, vibration);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        Require(OutputOf(0).trigger[0].valid && OutputOf(0).trigger[0].mode == 6 && OutputOf(0).trigger[0].effect[0] == 0x26 && OutputOf(0).trigger[0].effect[9] == 25);
        Require(OutputOf(0).trigger[1].valid && OutputOf(0).trigger[1].mode == 3 && OutputOf(0).trigger[1].effect[0] == 0x26 && OutputOf(0).trigger[1].effect[9] == 40);

        param[0] = 0x03;
        setCommand(0, 0, off);
        setCommand(1, 0, off);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        Require(!OutputOf(0).trigger[0].valid && OutputOf(0).trigger[0].effect[0] == 0x05);
        Require(!OutputOf(0).trigger[1].valid && OutputOf(0).trigger[1].effect[0] == 0x05);
    }

    for (std::uint32_t badMode = 7; badMode <= 256; ++badMode) {
        param[0] = 0x01;
        setCommand(0, badMode, {});
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);

        param[0] = 0x02;
        setCommand(1, badMode, {});
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);

        param[0] = 0x03;
        setCommand(0, badMode, {});
        setCommand(1, badMode, {});
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
    }

    for (const std::uint8_t badMask : {0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x0c, 0x55, 0xaa, 0xff}) {
        param[0] = badMask;
        setCommand(0, 1, feedback);
        setCommand(1, 1, feedback);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
    }

    param[0] = 0x03;
    setCommand(0, 1, feedback);
    setCommand(1, 2, weapon);
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
    Require(OutputOf(0).trigger[0].valid && OutputOf(0).trigger[0].mode == 1);
    Require(OutputOf(0).trigger[1].valid && OutputOf(0).trigger[1].mode == 2);

    param[0] = 0x03;
    setCommand(0, 0, off);
    setCommand(1, 0, off);
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
    Require(!OutputOf(0).trigger[0].valid && !OutputOf(0).trigger[1].valid);
}

static void CheckTriggerEffect(int user, int handle) {
    PadTriggerEffectStateInformation info{};
    Require(scePadGetTriggerEffectState(0, &info) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadGetTriggerEffectState(0, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetTriggerEffectState(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetTriggerEffectState(handle, reinterpret_cast<PadTriggerEffectStateInformation*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadGetTriggerEffectState(handle, &info) == PAD_OK);
    std::array<std::uint8_t, 120> param{};
    const auto command = [&](int trigger, std::uint32_t mode, const std::array<std::uint8_t, 3>& data) {
        std::memcpy(param.data() + 8 + 56 * trigger, &mode, sizeof(mode));
        std::copy(data.begin(), data.end(), param.begin() + 16 + 56 * trigger);
    };
    const std::array<std::uint8_t, 11> weapon{0x25, 0x24, 0x00, 0x07};
    const std::array<std::uint8_t, 11> feedback{0x21, 0x80, 0x03, 0x00, 0x00, 0x40, 0x12};
    const std::array<std::uint8_t, 11> off{0x05};
    const std::array<std::uint8_t, 11> feedbackMin{0x21, 0xff, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::array<std::uint8_t, 11> feedbackMax{0x21, 0x00, 0x02, 0x00, 0x00, 0x00, 0x38, 0x00, 0x00, 0x00, 0x00};
    const std::array<std::uint8_t, 11> weaponMin{0x25, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::array<std::uint8_t, 11> weaponMax{0x25, 0x80, 0x01, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::array<std::uint8_t, 11> vibrationMidFreq{0x26, 0xfc, 0x03, 0x00, 0x49, 0x92, 0x24, 0x00, 0x00, 0x80, 0x00};
    Require(scePadSetTriggerEffect(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    param[0] = 0x1;
    for (const int other : {handle + 1, 0x999, -1}) Require(scePadSetTriggerEffect(other, param.data()) == PAD_ERROR_INVALID_HANDLE);
    param[0] = 0x0;
    for (const int other : {handle + 1, 0x999, -1}) Require(scePadSetTriggerEffect(other, param.data()) == PAD_ERROR_INVALID_ARG);
    param[0] = 0x1;
    for (const int other : {handle + 1, 0x999, -1}) Require(scePadSetTriggerEffect(other, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const std::uint8_t invalidMask : {0x00, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x0c, 0xff}) {
        param[0] = invalidMask;
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
    }
    param[0] = 0x1;
    command(0, 7, {0, 0, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
    command(0, 0, {0, 0, 0});
    param[0] = 0x2;
    command(1, 7, {0, 0, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
    command(1, 0, {0, 0, 0});
    param[0] = 0;
    command(0, 0xb65951b8u, {0, 0, 0});
    command(1, 0xffffffffu, {0, 0, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG && TriggerIs(0, false, 0, {}, 0) && TriggerIs(1, false, 0, {}, 0));
    command(1, 0, {0, 0, 0});
    param[0] = 0x2;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 0, {}, 0) && TriggerIs(1, false, 0, off, 0));
    command(0, 0, {0, 0, 0});
    command(0, 2, {2, 5, 8});
    command(1, 1, {7, 3, 0});
    param[0] = 0x1;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 2, weapon, 255) && TriggerIs(1, false, 0, off, 0));
    command(0, 0, {0, 0, 0});
    param[0] = 0x2;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 2, weapon, 255) && TriggerIs(1, true, 1, feedback, 96));
    command(1, 0, {0, 0, 0});
    param[0] = 0x3;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 0, off, 0) && TriggerIs(1, false, 0, off, 0));
    for (const std::uint8_t freq : {1, 10, 25, 40, 100, 255}) {
        command(0, 3, {0, 4, freq});
        param[0] = 0x1;
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
        const auto trig0 = OutputOf(0).trigger[0];
        Require(trig0.valid && trig0.mode == 3 && trig0.effect[0] == 0x26 && trig0.effect[9] == freq && trig0.fallback == 128);
    }
    command(0, 3, {0, 4, 0});
    param[0] = 0x1;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
    const auto zeroFreq = OutputOf(0).trigger[0];
    Require(!zeroFreq.valid && zeroFreq.mode == 3 && zeroFreq.effect[0] == 0x05 && zeroFreq.fallback == 0);
    command(0, 0, {0, 0, 0});
    param[0] = 0x1;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK);
    const int special = scePadOpen_nid_postfix(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special >= PAD_SPECIAL_HANDLE);
    command(0, 2, {2, 5, 8});
    Require(scePadSetTriggerEffect(special, param.data()) == PAD_OK && TriggerIs(0, false, 0, off, 0));
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadGetTriggerEffectState(special, &info) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTriggerEffect(special, param.data()) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTriggerEffect(special, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadDisableTriggerEffect(special, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadDisableTriggerEffect(special, false) == PAD_ERROR_INVALID_HANDLE);
    const std::array<std::uint8_t, 11> vibration{0x26, 0xfc, 0x03, 0x00, 0x49, 0x92, 0x24, 0x00, 0x00, 0x28, 0x00};
    const std::array<std::uint8_t, 11> vibrationMaxFreq{0x26, 0xfc, 0x03, 0x00, 0x49, 0x92, 0x24, 0x00, 0x00, 0xff, 0x00};
    const std::array<std::uint8_t, 11> vibrationMinFreq{0x26, 0xfc, 0x03, 0x00, 0x49, 0x92, 0x24, 0x00, 0x00, 0x01, 0x00};
    command(0, 3, {2, 5, 40});
    param[0] = 0x1;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 3, vibration, 160));
    command(0, 3, {2, 5, 255});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 3, vibrationMaxFreq, 160));
    command(0, 3, {2, 5, 1});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 3, vibrationMinFreq, 160));
    command(0, 3, {2, 5, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 3, off, 0));
    command(0, 3, {2, 5, 128});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 3, vibrationMidFreq, 160));
    command(1, 3, {2, 5, 40});
    param[0] = 0x2;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 3, vibration, 160));
    command(1, 3, {2, 5, 255});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 3, vibrationMaxFreq, 160));
    command(1, 3, {2, 5, 128});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 3, vibrationMidFreq, 160));
    command(1, 3, {2, 5, 1});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 3, vibrationMinFreq, 160));
    command(1, 3, {2, 5, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, false, 3, off, 0));
    command(0, 1, {0, 1, 0});
    param[0] = 0x1;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 1, feedbackMin, 32));
    command(0, 1, {9, 8, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 1, feedbackMax, 255));
    command(1, 1, {0, 1, 0});
    param[0] = 0x2;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 1, feedbackMin, 32));
    command(1, 1, {9, 8, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 1, feedbackMax, 255));
    command(0, 2, {2, 3, 1});
    param[0] = 0x1;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 2, weaponMin, 32));
    command(0, 2, {7, 8, 8});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 2, weaponMax, 255));
    command(1, 2, {2, 3, 1});
    param[0] = 0x2;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 2, weaponMin, 32));
    command(1, 2, {7, 8, 8});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(1, true, 2, weaponMax, 255));
    command(0, 1, {0, 1, 0});
    command(1, 3, {2, 5, 40});
    param[0] = 0x3;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 1, feedbackMin, 32) && TriggerIs(1, true, 3, vibration, 160));
    command(0, 2, {2, 3, 1});
    command(1, 1, {9, 8, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 2, weaponMin, 32) && TriggerIs(1, true, 1, feedbackMax, 255));
    command(0, 3, {2, 5, 255});
    command(1, 0, {0, 0, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, true, 3, vibrationMaxFreq, 160) && TriggerIs(1, false, 0, off, 0));
    command(0, 0, {0, 0, 0});
    command(1, 2, {7, 8, 8});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 0, off, 0) && TriggerIs(1, true, 2, weaponMax, 255));
    command(0, 0, {50, 60, 70});
    command(1, 0, {80, 90, 100});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 0, off, 0) && TriggerIs(1, false, 0, off, 0));
    for (const auto& data : {
            std::array<std::uint8_t, 3>{2, 9, 40},
            std::array<std::uint8_t, 3>{10, 5, 40},
            std::array<std::uint8_t, 3>{10, 0, 0}}) {
        command(0, 3, data);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG && TriggerIs(0, false, 0, off, 0));
    }
    for (const auto& data : {
            std::array<std::uint8_t, 3>{1, 5, 8},
            std::array<std::uint8_t, 3>{8, 9, 8},
            std::array<std::uint8_t, 3>{5, 5, 8},
            std::array<std::uint8_t, 3>{2, 5, 9}}) {
        command(0, 2, data);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG && TriggerIs(0, false, 0, off, 0));
    }
    for (const auto& data : {
            std::array<std::uint8_t, 3>{10, 3, 0},
            std::array<std::uint8_t, 3>{7, 9, 0}}) {
        command(0, 1, data);
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG && TriggerIs(0, false, 0, off, 0));
    }
    command(0, 3, {2, 0, 40});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 3, off, 0));
    command(0, 2, {2, 5, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 2, off, 0));
    command(0, 1, {7, 0, 0});
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 1, off, 0));
    command(0, 0, {0, 0, 0});
    command(1, 0, {0, 0, 0});
    param[0] = 0x3;
    Require(scePadSetTriggerEffect(handle, param.data()) == PAD_OK && TriggerIs(0, false, 0, off, 0) && TriggerIs(1, false, 0, off, 0));
    for (const std::uint32_t invalidMode : {7u, 8u, 9u, 10u, 100u, 0xffffffffu}) {
        param[0] = 0x1;
        command(0, invalidMode, {0, 0, 0});
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
        param[0] = 0x2;
        command(0, 0, {0, 0, 0});
        command(1, invalidMode, {0, 0, 0});
        Require(scePadSetTriggerEffect(handle, param.data()) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadDisableTriggerEffect(handle, true) == PAD_OK);
    Require(scePadDisableTriggerEffect(handle, false) == PAD_OK);
    for (const int invalidHandle : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadDisableTriggerEffect(invalidHandle, true) == PAD_ERROR_INVALID_HANDLE);
    }
    CheckRapidTriggerTransitions(handle);
}

static void CheckAccessibilityControllerState(int handle) {
    std::uint32_t state = 7;
    Require(scePadGetAccessibilityControllerState(handle + 1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetAccessibilityControllerState(handle + 1, &state) == PAD_ERROR_INVALID_HANDLE);
    Require(state == 7);
    errno = 71;
    Require(scePadGetAccessibilityControllerState(handle, reinterpret_cast<std::uint32_t*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    Require(scePadGetAccessibilityControllerState(handle, &state) == PAD_OK);
    Require(state == 0);
    Require(scePadGetAccessibilityControllerState(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadGetAccessibilityControllerState(invalid, &state) == PAD_ERROR_INVALID_HANDLE);
    }
}

static void CheckControllerType(int handle) {
    std::int32_t type = -1;
    Require(scePadGetControllerType(handle + 1, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetControllerType(handle + 1, &type) == PAD_ERROR_INVALID_HANDLE);
    Require(type == -1);
    Require(scePadGetControllerType(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetControllerType(handle, reinterpret_cast<std::int32_t*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    alignas(16) std::int32_t typeBuffer[3] = {-1, -1, -1};
    Require(scePadGetControllerType(handle, &typeBuffer[1]) == PAD_OK);
    Require(typeBuffer[0] == -1 && typeBuffer[1] == PAD_CONTROLLER_TYPE_DUAL_SENSE && typeBuffer[2] == -1);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadGetControllerType(invalid, &type) == PAD_ERROR_INVALID_HANDLE);
    }
    bool remote = true;
    Require(scePadIsRemoteController(handle, &remote) == 0 && !remote);
    Require(scePadIsRemoteController(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadIsRemoteController(invalid, &remote) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadIsRemoteController(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
    }
}
static void CheckControllerQueries(int handle) {
    int busType = -1;
    int jack = -1;
    PadContainerIdInformation container{};
    Require(scePadGetParticularMode() == 0);
    Require(scePadSetParticularMode(true) == PAD_OK);
    Require(scePadGetParticularMode() == 1);
    Require(scePadSetParticularMode(false) == PAD_OK);
    Require(scePadGetParticularMode() == 0);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadGetControllerBusType(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadGetJackState(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadGetContainerIdInformation(invalid, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadGetControllerBusType(invalid, &busType) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadGetJackState(invalid, &jack) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadIsControllerUpdateRequired(invalid) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadGetContainerIdInformation(invalid, &container) == PAD_ERROR_INVALID_HANDLE);
    }
    Require(busType == -1 && jack == -1 && container.size == 0);
    Require(scePadGetControllerBusType(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetControllerBusType(handle, &busType) == PAD_OK);
    Require(busType == PAD_CONNECT_TYPE_BLUETOOTH);
    Require(scePadGetJackState(handle, &jack) == PAD_OK);
    Require(jack == 0);
    Require(scePadIsControllerUpdateRequired(handle) == 0);
    std::memset(&container, 0x5a, sizeof(container));
    Require(scePadGetContainerIdInformation(handle, &container) == PAD_OK);
    Require(container.size == 0 && container.id[0] == '\0');
}


static void CheckInjectedState(const std::filesystem::path& path) {
    PadInputState physical;
    physical.buttons = 0x2000;
    physical.analogButtonsR2 = 73;
    physical.sticks[0] = 42;
    PadPublishInput_nid_postfix(physical);
    const auto before = Pad::ReadState();
    std::ofstream(path) << "1 16640 300\n";
    PadData pressed{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        pressed = Pad::ReadState();
        if ((pressed.buttons & 0x4000) != 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < deadline);
    Require(pressed.buttons == (0x2000 | 0x4000 | 0x100));
    Require(pressed.analog_buttons_l2 == 255 && pressed.analog_buttons_r2 == 73);
    Require(pressed.left_stick_x == 42 && pressed.timestamp > before.timestamp);
    std::this_thread::sleep_for(std::chrono::milliseconds(310));
    const auto released = Pad::ReadState();
    Require(released.buttons == 0x2000 && released.analog_buttons_l2 == 0);
    Require(released.timestamp > pressed.timestamp);
    physical.sticks[3] = 17;
    PadPublishInput_nid_postfix(physical);
    const auto still = Pad::ReadState();
    std::ofstream(path) << "2 0 300 200 0 128 128\n";
    PadData moved{};
    const auto stickDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        moved = Pad::ReadState();
        if (moved.left_stick_x == 200) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < stickDeadline);
    Require(moved.left_stick_x == 200 && moved.left_stick_y == 0);
    Require(moved.right_stick_x == 128 && moved.right_stick_y == 128);
    Require(moved.buttons == 0x2000 && moved.timestamp > still.timestamp);
    std::this_thread::sleep_for(std::chrono::milliseconds(310));
    const auto centred = Pad::ReadState();
    Require(centred.left_stick_x == 42 && centred.right_stick_y == 17);
    Require(centred.timestamp > moved.timestamp);
    for (const auto& [command, x] : {std::pair{"3 2097152 300\n", kTouchPadWidth / 4}, std::pair{"4 4194304 300\n", kTouchPadWidth * 3 / 4}}) {
        std::ofstream(path) << command;
        PadData touched{};
        const auto touchDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do {
            touched = Pad::ReadState();
            if (touched.touch_data_touch_num != 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < touchDeadline);
        Require(touched.touch_data_touch_num == 1 && touched.touch_data_touch0_x == x && touched.touch_data_touch0_y == kTouchPadHeight / 2);
        Require(touched.buttons == (0x2000 | 0x100000));
        std::this_thread::sleep_for(std::chrono::milliseconds(310));
        const auto lifted = Pad::ReadState();
        Require(lifted.touch_data_touch_num == 0 && lifted.buttons == 0x2000);
    }
    bool contactActive = false;
    const auto touchCommand = [&](const char* command, int x, int y, int id, bool active) {
        std::ofstream(path) << command << '\n';
        PadData touched{};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do {
            touched = Pad::ReadState();
            if (contactActive && active) Require(touched.touch_data_touch_num == 1 && touched.touch_data_touch0_id == id);
            if (touched.touch_data_touch_num == (active ? 1 : 0) &&
                (!active || (touched.touch_data_touch0_x == x && touched.touch_data_touch0_y == y && touched.touch_data_touch0_id == id))) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < deadline);
        Require(touched.touch_data_touch_num == (active ? 1 : 0));
        if (active) Require(touched.touch_data_touch0_x == x && touched.touch_data_touch0_y == y && touched.touch_data_touch0_id == id);
        Require(touched.buttons == 0x2000);
        contactActive = active;
        return touched;
    };
    const auto start = touchCommand("5 0 5000 touch(1919,942,127,1)", 1919, 942, 127, true);
    const auto turn = touchCommand("6 0 5000 touch(0,942,127,1)", 0, 942, 127, true);
    Require(turn.timestamp > start.timestamp);
    const auto end = touchCommand("7 0 5000 touch(0,0,127,1)", 0, 0, 127, true);
    Require(end.timestamp > turn.timestamp);
    const auto lifted = touchCommand("8 0 5000 touch(0,0,127,0)", 0, 0, 127, false);
    Require(lifted.timestamp > end.timestamp);
    physical.buttons = 0x2000 | 0x100000;
    physical.touch[0] = {true, 400, 500, 0};
    PadPublishInput_nid_postfix(physical);
    physical.buttons = 0x2000;
    physical.touch[0] = {};
    PadPublishInput_nid_postfix(physical);
    const auto clicked = Pad::ReadState();
    Require(clicked.buttons == (0x2000 | 0x100000) && clicked.touch_data_touch_num == 0);
    physical.touchLeft = true;
    PadPublishInput_nid_postfix(physical);
    physical.touchLeft = false;
    PadPublishInput_nid_postfix(physical);
    const auto halfKey = Pad::ReadState();
    Require(halfKey.buttons == 0x2000 && halfKey.touch_data_touch_num == 0);
    touchCommand("9 0 150 touch(960,471,0,1)", 960, 471, 0, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    Require(Pad::ReadState().touch_data_touch_num == 0);
    PadPublishInput_nid_postfix(PadInputState{});
}

static void CheckInjectedQueueTimes(const std::filesystem::path& path) {
    PadData drained[64]{};
    Pad::Read(drained, 64);
    PadInputState physical;
    physical.buttons = 0x2000;
    PadPublishInput_nid_postfix(physical);
    const auto before = Pad::ReadState();
    std::ofstream(path) << "10 16384 300\n";
    PadData pressed{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        pressed = Pad::ReadState();
        if ((pressed.buttons & 0x4000) != 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (std::chrono::steady_clock::now() < deadline);
    Require(pressed.buttons == 0x6000 && pressed.timestamp > before.timestamp);
    PadData queued[64]{};
    Require(Pad::Read(queued, 64) == 2);
    Require(queued[0].buttons == 0x2000 && queued[0].timestamp <= before.timestamp);
    Require(queued[1].buttons == pressed.buttons && queued[1].timestamp > queued[0].timestamp && queued[1].timestamp <= pressed.timestamp);
    physical.sticks[0] = 130;
    PadPublishInput_nid_postfix(physical);
    const auto moved = Pad::ReadState();
    std::this_thread::sleep_for(std::chrono::milliseconds(310));
    const auto released = Pad::ReadState();
    Require(released.buttons == 0x2000 && released.timestamp > pressed.timestamp);
    Require(Pad::Read(queued, 64) == 2);
    Require(queued[0].buttons == 0x6000 && queued[0].left_stick_x == 130 && queued[0].timestamp <= moved.timestamp);
    Require(queued[1].buttons == released.buttons && queued[1].left_stick_x == 130);
    Require(queued[1].timestamp > queued[0].timestamp && queued[1].timestamp <= released.timestamp);
    PadPublishInput_nid_postfix(PadInputState{});
}

static void CheckInjectedTimelineBetweenReads(const std::filesystem::path& path) {
    PadData samples[64]{};
    Pad::Read(samples, 64);
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 11 3\n0 40 8192\n80 40 8192\n160 40 8192\n";
    PadData first{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        first = Pad::ReadState();
        if ((first.buttons & 0x2000) != 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } while (std::chrono::steady_clock::now() < deadline);
    Require((first.buttons & 0x2000) != 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const int count = Pad::Read(samples, 6);
    Require(count == 6);
    int presses = 0;
    std::uint32_t previous = 0;
    for (int index = 0; index < count; ++index) {
        if ((samples[index].buttons & 0x2000) != 0 && (previous & 0x2000) == 0) ++presses;
        previous = samples[index].buttons;
        if (index > 0) Require(samples[index].timestamp >= samples[index - 1].timestamp);
    }
    Require(presses == 3);
    Require((samples[count - 1].buttons & 0x2000) == 0);
    Require(Pad::Read(samples, 64) == 1 && (samples[0].buttons & 0x2000) == 0);
}

static PadData WaitForInjectedButton(std::uint32_t button) {
    PadData state{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        state = Pad::ReadState();
        if ((state.buttons & button) != 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } while (std::chrono::steady_clock::now() < deadline);
    Require((state.buttons & button) != 0);
    return state;
}

static int CountPresses(const PadData* samples, int count, std::uint32_t button) {
    int presses = 0;
    std::uint32_t previous = 0;
    for (int index = 0; index < count; ++index) {
        if ((samples[index].buttons & button) != 0 && (previous & button) == 0) ++presses;
        previous = samples[index].buttons;
    }
    return presses;
}

static void CheckInjectedTimelineReplacedBetweenReads(const std::filesystem::path& path) {
    PadData samples[64]{};
    Pad::Read(samples, 64);
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 12 2\n0 40 8192\n80 40 8192\n";
    WaitForInjectedButton(0x2000);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::ofstream(path) << "13 32768 300\n";
    WaitForInjectedButton(0x8000);
    const int count = Pad::Read(samples, 64);
    Require(CountPresses(samples, count, 0x2000) == 2);
    Require((samples[count - 1].buttons & 0x8000) != 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(310));
    Pad::Read(samples, 64);
}

static void CheckInjectedTimelineSkipsUnchangedBoundaries(const std::filesystem::path& path) {
    PadData samples[64]{};
    Pad::Read(samples, 64);
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 14 3\n0 40 8192\n80 40 0\n160 40 0\n";
    WaitForInjectedButton(0x2000);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const int count = Pad::Read(samples, 4);
    Require(count == 3);
    Require(CountPresses(samples, count, 0x2000) == 1 && (samples[count - 1].buttons & 0x2000) == 0);
}

static void CheckInjectedTimelineWithQueuedPhysicalInput(const std::filesystem::path& path) {
    PadData samples[64]{};
    Pad::Read(samples, 64);
    PadInputState physical;
    physical.sticks[0] = 200;
    PadPublishInput_nid_postfix(physical);
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 16 2\n0 40 8192\n80 40 8192\n";
    WaitForInjectedButton(0x2000);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    physical.sticks[0] = 60;
    PadPublishInput_nid_postfix(physical);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require((Pad::ReadState().buttons & 0x2000) == 0);
    Require(Pad::Read(samples, 1) == 1);
    Require(samples[0].left_stick_x == 200 && (samples[0].buttons & 0x2000) == 0);
    const int count = Pad::Read(samples + 1, 63) + 1;
    Require(CountPresses(samples, count, 0x2000) == 2);
    bool moved = false;
    for (int index = 1; index < count; ++index) {
        Require(samples[index].timestamp >= samples[index - 1].timestamp);
        if (samples[index].left_stick_x == 60) moved = true;
        else Require(!moved && samples[index].left_stick_x == 200);
    }
    Require(moved && (samples[count - 1].buttons & 0x2000) == 0);
    Require(Pad::Read(samples, 64) == 1 && (samples[0].buttons & 0x2000) == 0 && samples[0].left_stick_x == 60);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::Read(samples, 64);
}

static void CheckCaptureHidesEarlierInjectedInput(const std::filesystem::path& path) {
    constexpr std::uint32_t intercepted = 0x80000000u;
    PadData samples[64]{};
    PadInputState pressed;
    pressed.buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadInputState captured;
    captured.intercepted = true;
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::Read(samples, 64);
    PadPublishInput_nid_postfix(pressed);
    std::ofstream(path) << "17 8192 40\n";
    WaitForInjectedButton(0x2000);
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    PadPublishInput_nid_postfix(captured);
    const int count = Pad::Read(samples, 64);
    Require(count >= 3);
    Require(samples[1].timestamp - samples[0].timestamp == 40000);
    for (int index = 0; index < count; ++index) Require(samples[index].buttons == intercepted);
    PadPublishInput_nid_postfix(PadInputState{});
    Pad::Read(samples, 64);
}

static void CheckBufferedDialogPress(const std::filesystem::path& path) {
    constexpr std::uint32_t cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    PadData samples[64]{};
    Pad::Read(samples, 64);
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 18 3\n0 250 16384\n250 100 24576\n400 40 16384\n";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
        PadInputState dialog{};
        PadApplyInjectedInput_nid_postfix(&dialog);
        if ((dialog.buttons & cross) != 0) break;
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PadInputState captured{};
    captured.intercepted = true;
    PadPublishInput_nid_postfix(captured);
    Pad::Read(samples, 64);
    PadPublishInput_nid_postfix(PadInputState{});
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const int count = Pad::Read(samples, 64);
    Require(count >= 5 && samples[0].buttons == 0);
    Require(CountPresses(samples, count, cross) == 1);
    Require(CountPresses(samples, count, 0x2000) == 1);
    Require(samples[count - 2].buttons == cross && samples[count - 1].buttons == 0);
}

static std::vector<std::pair<std::uint64_t, std::uint32_t>> RecordedButtons(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<std::pair<std::uint64_t, std::uint32_t>> samples;
    std::string line;
    std::getline(file, line);
    while (std::getline(file, line)) {
        const auto space = line.find(' ');
        Require(space != std::string::npos);
        samples.emplace_back(std::stoull(line.substr(0, space)), static_cast<std::uint32_t>(std::stoul(line.substr(space + 1), nullptr, 16)));
    }
    return samples;
}

static void CheckInjectedRecordingKeepsChangeTimes(const std::filesystem::path& path, const std::filesystem::path& recording) {
    PadData samples[64]{};
    Pad::Read(samples, 64);
    const std::size_t before = RecordedButtons(recording).size();
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 15 3\n0 40 8192\n80 40 8192\n160 40 8192\n";
    WaitForInjectedButton(0x2000);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    Require((Pad::ReadState().buttons & 0x2000) == 0);
    const int count = Pad::Read(samples, 64);
    Require(CountPresses(samples, count, 0x2000) == 3);
    const auto recorded = RecordedButtons(recording);
    Require(recorded.size() > before);
    int presses = 0;
    std::uint32_t previous = before > 0 ? recorded[before - 1].second : 0;
    for (std::size_t index = before; index < recorded.size(); ++index) {
        if (index > 0) Require(recorded[index].first > recorded[index - 1].first);
        if ((recorded[index].second & 0x2000) != 0 && (previous & 0x2000) == 0) ++presses;
        previous = recorded[index].second;
    }
    Require(presses == 3 && (previous & 0x2000) == 0);
}

void CheckConcurrentSpecialOpens() {
    constexpr int threads = 8;
    for (int round = 0; round < 200; ++round) {
        std::array<int, threads> handles{};
        std::atomic<int> ready{0};
        std::vector<std::thread> workers;
        for (int index = 0; index < threads; ++index) {
            workers.emplace_back([&, index] {
                ready.fetch_add(1);
                while (ready.load() < threads) std::this_thread::yield();
                handles[index] = scePadOpen_nid_postfix(0x20000000 + index, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
            });
        }
        for (auto& worker : workers) worker.join();
        const std::set<int> distinct(handles.begin(), handles.end());
        Require(distinct.size() == threads);
        for (const auto handle : handles) {
            Require(handle >= 0);
            Require(scePadClose_nid_postfix(handle) == PAD_OK);
        }
    }
}

static void CheckPortZeroWithdrawn() {
    constexpr int user = 0x10000000;
    constexpr int noHandle = static_cast<int>(0x80920008);
    const bool wasOpen = scePadGetHandle(user, 0, 0) != noHandle;
    const int handle = wasOpen ? scePadGetHandle(user, 0, 0) : scePadOpen_nid_postfix(user, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);
    PadInputState pressed;
    pressed.buttons = 0x4000;
    PadSetPortConnected_nid_postfix(0, true);
    PadPublishInput_nid_postfix(pressed);
    PadData data[2];
    std::memset(data, 0xff, sizeof(data));
    Require(scePadReadState(handle, data) == PAD_OK);
    Require(data[0].connected && (data[0].buttons & 0x4000) != 0);
    PadSetPortConnected_nid_postfix(0, false);
    std::memset(data, 0xff, sizeof(data));
    Require(scePadReadState(handle, data) == PAD_OK);
    Require(!data[0].connected && data[0].buttons == 0 && data[0].analog_buttons_l2 == 0 && data[0].analog_buttons_r2 == 0);
    Require(data[0].left_stick_x == 0 && data[0].left_stick_y == 0 && data[0].right_stick_x == 0 && data[0].right_stick_y == 0);
    Require(data[0].orientation_w == 1.0f && data[0].touch_data_touch_num == 0);
    PadControllerInformation controllerInfo;
    std::memset(&controllerInfo, 0xff, sizeof(controllerInfo));
    Require(scePadGetControllerInformation(handle, &controllerInfo) == PAD_OK);
    Require(!controllerInfo.connected && controllerInfo.connectedCount == data[0].connected_count && data[0].connected_count != 0);
    PadInfo info;
    std::memset(&info, 0xff, sizeof(info));
    Require(scePadGetInfo_nid_postfix(&info) == PAD_OK);
    std::uint8_t expected = 0;
    for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        if (Pad::IsConnected(port)) ++expected;
    }
    Require(info.connectedCount[0] == expected);
    if (expected == 0) Require(info.padTypeInfo[0].status == 0);
    PadPublishInput_nid_postfix(pressed);
    std::memset(data, 0xff, sizeof(data));
    Require(scePadRead_nid_postfix(handle, data, 2) == 1);
    Require(!data[0].connected && data[0].buttons == 0);
    PadSetPortConnected_nid_postfix(0, true);
    std::memset(data, 0xff, sizeof(data));
    Require(scePadReadState(handle, data) == PAD_OK);
    Require(data[0].connected && (data[0].buttons & 0x4000) != 0);
    if (!wasOpen) Require(scePadClose_nid_postfix(handle) == PAD_OK);
}

static void CheckShortReadsReturnNewestInput(int handle) {
    PadData drained[64]{};
    PadData sample{};
    PadInputState moving;
    moving.hasMotion = true;
    const auto publish = [&moving](int reports) {
        for (int report = 0; report < reports; ++report) {
            moving.gyro[1] += 0.01f;
            ++moving.sticks[0];
            PadPublishInput_nid_postfix(moving);
        }
    };
    scePadRead_nid_postfix(handle, drained, 64);
    for (int frame = 0; frame < 40; ++frame) {
        publish(3);
        Require(scePadRead_nid_postfix(handle, &sample, 1) == 1);
        Require(sample.left_stick_x == moving.sticks[0]);
    }

    moving.sticks[0] = 0;
    publish(5);
    PadData several[3]{};
    Require(scePadRead_nid_postfix(handle, several, 3) == 3);
    for (int index = 0; index < 3; ++index) Require(several[index].left_stick_x == index + 3);

    const PadInputState released = moving;
    std::array<PadInputState, 6> contacts{};
    contacts.fill(released);
    contacts[0].buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    contacts[1].touchLeft = true;
    contacts[2].touchRight = true;
    contacts[3].touch[0].active = true;
    contacts[4].touch[1].active = true;
    contacts[5].intercepted = true;
    const auto touched = [](const PadData& data) { return data.buttons != 0 || data.touch_data_touch_num != 0; };
    for (const auto& contact : contacts) {
        for (const int held : {3, 70}) {
            publish(4);
            moving = contact;
            publish(held);
            Require(scePadRead_nid_postfix(handle, &sample, 1) == 1);
            Require(touched(sample) && sample.left_stick_x == moving.sticks[0]);
            moving = released;
            publish(2);
            Require(scePadRead_nid_postfix(handle, &sample, 1) == 1);
            Require(!touched(sample) && sample.left_stick_x == moving.sticks[0]);

            moving = contact;
            publish(held);
            moving = released;
            publish(2);
            Require(scePadRead_nid_postfix(handle, &sample, 1) == 1);
            Require(touched(sample));
            Require(scePadRead_nid_postfix(handle, &sample, 1) == 1);
            Require(!touched(sample) && sample.left_stick_x == moving.sticks[0]);
        }
    }
    PadPublishInput_nid_postfix(PadInputState{});
    scePadRead_nid_postfix(handle, drained, 64);
}

static void CheckShortReadsKeepTheRotation(int handle) {
    PadData drained[64]{};
    PadData sample{};
    Require(scePadSetMotionSensorState(handle, true) == PAD_OK);
    Require(scePadResetOrientation(handle) == PAD_OK);
    scePadRead_nid_postfix(handle, drained, 64);
    for (const float rate : {1.0f, 1.01f, 1.02f, 0.0f}) {
        PadInputState turning;
        turning.hasMotion = true;
        turning.gyro = {0.0f, 0.0f, rate};
        PadPublishInput_nid_postfix(turning);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    Require(scePadRead_nid_postfix(handle, &sample, 1) == 1);
    Require(sample.angular_velocity_z == 0.0f && sample.orientation_z > 0.01f);
    Require(scePadSetMotionSensorState(handle, false) == PAD_OK);
}

static void CheckQueuedMotionSampleTimes(int handle) {
    PadData drained[64]{};
    PadData queued[4]{};
    Require(scePadSetMotionSensorState(handle, true) == PAD_OK);
    Require(scePadResetOrientation(handle) == PAD_OK);
    scePadRead_nid_postfix(handle, drained, 64);
    for (int i = 0; i < 4; ++i) {
        PadInputState moving;
        moving.hasMotion = true;
        moving.gyro = {0.0f, 0.0f, 1.0f + 0.01f * static_cast<float>(i)};
        PadPublishInput_nid_postfix(moving);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    Require(scePadRead_nid_postfix(handle, queued, 4) == 4);
    Require(std::fabs(queued[3].orientation_z - queued[1].orientation_z) > 1e-4f);
    Require(scePadSetMotionSensorState(handle, false) == PAD_OK);
}

static void RequireReadCountMatchesInformation(int handle) {
    PadControllerInformation info{};
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    PadData data{};
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(data.connected == info.connected && data.connected_count == info.connectedCount);
}

static void CheckSecondPortConnection(int user) {
    PadControllerInformation info{};
    constexpr int noHandle = static_cast<int>(0x80920008);
    const bool firstWasOpen = scePadGetHandle(user, 0, 0) != noHandle;
    const int first = firstWasOpen ? scePadGetHandle(user, 0, 0) : scePadOpen_nid_postfix(user, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(first > 0);
    const int second = scePadOpen_nid_postfix(user + 1, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(second > 0);
    PadSetPortConnected_nid_postfix(1, false);
    Require(scePadGetControllerInformation(second, &info) == PAD_OK && !info.connected && info.connectedCount == 0);
    RequireReadCountMatchesInformation(first);
    RequireReadCountMatchesInformation(second);
    PadSetPortConnected_nid_postfix(1, true);
    Require(scePadGetControllerInformation(second, &info) == PAD_OK && info.connected && info.connectedCount == 1);
    RequireReadCountMatchesInformation(first);
    RequireReadCountMatchesInformation(second);
    PadSetPortConnected_nid_postfix(1, false);
    Require(scePadClose_nid_postfix(second) == PAD_OK);
    if (!firstWasOpen) Require(scePadClose_nid_postfix(first) == PAD_OK);
}

static void CheckSecondPortReconnect(int user) {
    constexpr int port = 1;
    const int handle = scePadOpen_nid_postfix(user + port, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);
    PadInputState oldInput;
    oldInput.buttons = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    oldInput.sticks[0] = 255;
    oldInput.touch[0] = {true, 300, 240, 0};
    PadSetPortConnected_nid_postfix(port, true);
    PadPublishInputForPort_nid_postfix(port, oldInput);
    PadSetPortConnected_nid_postfix(port, false);
    PadPublishInputForPort_nid_postfix(port, PadInputState{});
    PadSetPortConnected_nid_postfix(port, true);

    PadData state{};
    Require(scePadReadState(handle, &state) == PAD_OK);
    Require(state.connected && state.buttons == 0 && state.left_stick_x == 128 && state.touch_data_touch_num == 0);
    PadData samples[4]{};
    Require(scePadRead_nid_postfix(handle, samples, 4) == 1);
    Require(samples[0].connected && samples[0].buttons == 0 && samples[0].left_stick_x == 128 && samples[0].touch_data_touch_num == 0);

    PadInputState replacement;
    replacement.buttons = static_cast<std::uint32_t>(Pad::PadButton::Circle);
    replacement.sticks[0] = 8;
    PadPublishInputForPort_nid_postfix(port, oldInput);
    PadSetPortConnected_nid_postfix(port, false);
    PadPublishInputForPort_nid_postfix(port, PadInputState{});
    PadSetPortConnected_nid_postfix(port, true);
    PadPublishInputForPort_nid_postfix(port, replacement);
    PadSetPortConnected_nid_postfix(port, true);
    Require(scePadRead_nid_postfix(handle, samples, 4) == 1);
    Require(samples[0].connected && samples[0].buttons == replacement.buttons && samples[0].left_stick_x == 8);
    PadSetPortConnected_nid_postfix(port, false);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);
}

int main() {
    Require(ProcessParametersFixture::SetCompiledSdkVersion(0x08000000));
    CheckInputCommands();
    CheckInputCommandReplacement();
    std::uint32_t accessibilityState = 7;
    Require(scePadGetAccessibilityControllerState(PAD_HANDLE, nullptr) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetAccessibilityControllerState(PAD_HANDLE, &accessibilityState) == PAD_ERROR_NOT_INITIALIZED);
    Require(accessibilityState == 7);
    std::int32_t controllerType = -1;
    Require(scePadGetControllerType(PAD_HANDLE, nullptr) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetControllerType(PAD_HANDLE, &controllerType) == PAD_ERROR_NOT_INITIALIZED);
    Require(controllerType == -1);
    float earlyUnit = 1.0f;
    PadMotionSensorPosition earlyPosition{1.0f, 2.0f, 3.0f};
    float earlyRadius = 1.0f;
    std::uint64_t earlyAddress = 7;
    std::array<std::uint8_t, 0x80> earlyLeonardo{};
    std::array<std::uint8_t, 0x20> earlyUnique;
    earlyUnique.fill(0xaa);
    Require(scePadGetMotionTimerUnit(PAD_HANDLE, nullptr) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetMotionTimerUnit(PAD_HANDLE, &earlyUnit) == PAD_ERROR_NOT_INITIALIZED && earlyUnit == 1.0f);
    Require(scePadGetMotionSensorPosition(PAD_HANDLE, &earlyPosition) == PAD_ERROR_NOT_INITIALIZED && earlyPosition.x == 1.0f && earlyPosition.y == 2.0f && earlyPosition.z == 3.0f);
    Require(scePadGetSphereRadius(PAD_HANDLE, &earlyRadius) == PAD_ERROR_NOT_INITIALIZED && earlyRadius == 1.0f);
    Require(scePadGetBluetoothAddress(PAD_HANDLE, &earlyAddress) == PAD_ERROR_NOT_INITIALIZED && earlyAddress == 7);
    Require(scePadParseUniqueDataLeonardo(PAD_HANDLE, reinterpret_cast<const PadLeonardoData*>(earlyLeonardo.data()), reinterpret_cast<PadLeonardoUniqueData*>(earlyUnique.data())) == PAD_ERROR_NOT_INITIALIZED && earlyUnique[0] == 0xaa);
    Require(scePadUnknown_n3kSX62fgNo() == static_cast<int>(0x80920005));
    Require(scePadSetConnection(PAD_HANDLE, false) == PAD_ERROR_NOT_INITIALIZED);
    Require(!scePadIsValidHandle(PAD_HANDLE, PAD_PORT_TYPE_STANDARD));
    const PadVibrationParam earlyVibration{1, 2};
    for (const PadVibrationParam* param : {static_cast<const PadVibrationParam*>(nullptr), &earlyVibration}) Require(scePadSetVibrationForce(PAD_HANDLE, param) == PAD_ERROR_NOT_INITIALIZED);
    Pad::SetLightBar(0, true, 1, 2, 3);
    Require(scePadResetLightBarAll() == PAD_OK && LightBarIs(0, true, 1, 2, 3));
    Require(scePadResetLightBarAllByPortType(3) == PAD_ERROR_INVALID_ARG && scePadResetLightBarAllByPortType(PAD_PORT_TYPE_STANDARD) == PAD_OK && LightBarIs(0, true, 1, 2, 3));
    Pad::SetLightBar(0, false, 0, 0, 0);
    const auto path = std::filesystem::temp_directory_path() / ("anyps5-pad-state-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    };
    auto commandPath = path;
    commandPath += std::filesystem::path(u8"-žluťoučký-漢字");
    Cleanup cleanup{commandPath};
    auto recordingPath = path;
    recordingPath += ".aps5pad";
    Cleanup recordingCleanup{recordingPath};
#ifdef _WIN32
    Require(_wputenv_s(L"APS5_PAD_INPUT_FILE", commandPath.c_str()) == 0);
    Require(_wputenv_s(L"APS5_PAD_RECORD", recordingPath.c_str()) == 0);
#else
    Require(setenv("APS5_PAD_INPUT_FILE", commandPath.string().c_str(), 1) == 0);
    Require(setenv("APS5_PAD_RECORD", recordingPath.string().c_str(), 1) == 0);
#endif
    {
        std::uint32_t sequence = 0;
        PadOutputState snapshot;
        Pad::SetVibration(12, 34);
        PadSubmitAudioHaptics_nid_postfix(100, 150);
        Require(PadFetchOutput_nid_postfix(&sequence, &snapshot));
        Require(snapshot.audioVibrationLarge == 100 && snapshot.audioVibrationSmall == 150);
        Require(snapshot.vibrationLarge == 12 && snapshot.vibrationSmall == 34);
        PadQueueLegacyAudioHaptics_nid_postfix(1, 0, ~std::uint64_t{0}, 200, 20);
        Require(PadFetchOutput_nid_postfix(&sequence, &snapshot));
        Require(snapshot.audioVibrationLarge == 200 && snapshot.audioVibrationSmall == 150);
        PadClearLegacyAudioHaptics_nid_postfix(1);
        Require(PadFetchOutput_nid_postfix(&sequence, &snapshot));
        Require(snapshot.audioVibrationLarge == 100 && snapshot.audioVibrationSmall == 150);
        Require(snapshot.vibrationLarge == 12 && snapshot.vibrationSmall == 34);
        PadSubmitAudioHaptics_nid_postfix(0, 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        Require(PadFetchOutput_nid_postfix(&sequence, &snapshot));
        Require(snapshot.audioVibrationLarge == 0 && snapshot.audioVibrationSmall == 0);
        Require(snapshot.vibrationLarge == 12 && snapshot.vibrationSmall == 34);
        Pad::SetVibration(0, 0);
    }
    constexpr int noHandle = static_cast<int>(0x80920008);
    constexpr int invalidUserId = static_cast<int>(0x809b0001);
    constexpr int user = 0x10000000;

    for (const int type : {PAD_PORT_TYPE_STANDARD, 1, PAD_PORT_TYPE_SPECIAL}) {
        Require(scePadGetHandle(user, type, 0) == PAD_ERROR_NOT_INITIALIZED);
        for (const int anyUser : {user, -1}) Require(scePadOpen_nid_postfix(anyUser, type, 0, nullptr) == PAD_ERROR_NOT_INITIALIZED);
    }
    constexpr int earlyPad = PAD_HANDLE;
    Require(scePadClose_nid_postfix(earlyPad) == PAD_ERROR_NOT_INITIALIZED);
    PadData earlyPadData{};
    Require(scePadRead_nid_postfix(0x999, &earlyPadData, 1) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadRead_nid_postfix(earlyPad, &earlyPadData, 1) == PAD_ERROR_NOT_INITIALIZED);
    for (const int earlyHandle : {earlyPad, 0x999}) {
        Require(scePadRead_nid_postfix(earlyHandle, nullptr, 1) == PAD_ERROR_NOT_INITIALIZED);
        Require(scePadRead_nid_postfix(earlyHandle, &earlyPadData, 0) == PAD_ERROR_NOT_INITIALIZED);
        Require(scePadRead_nid_postfix(earlyHandle, nullptr, 0) == PAD_ERROR_NOT_INITIALIZED);
    }
    Require(scePadReadState(earlyPad, &earlyPadData) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadReadState(0x999, &earlyPadData) == PAD_ERROR_NOT_INITIALIZED);
    for (const int earlyHandle : {earlyPad, 0x999}) {
        std::memset(&earlyPadData, 0x5a, sizeof(earlyPadData));
        Require(scePadReadState(earlyHandle, &earlyPadData) == PAD_ERROR_NOT_INITIALIZED && HoldsDefaults(earlyPadData));
    }
    Require(scePadReadState(0x999, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadState(earlyPad, nullptr) == PAD_ERROR_INVALID_ARG);
    PadSetPortConnected_nid_postfix(1, true);
    Require(scePadInit_nid_postfix() == 0);
    CheckConcurrentSpecialOpens();
    Require(scePadGetHandle(user, 0, 0) == noHandle);
    for (const int invalidUser : {-1, 0, 0x10000005}) Require(scePadGetHandle(invalidUser, 0, 0) == noHandle);
    Require(scePadOpen_nid_postfix(user, 1, 0, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadOpen_nid_postfix(user, 0, 1, nullptr) == static_cast<int>(0x809b0003));
    for (const int negativeUser : {-1, -2, -100, -2147483647 - 1}) {
        for (const int type : {0, 2}) Require(scePadOpen_nid_postfix(negativeUser, type, 0, nullptr) == invalidUserId);
        Require(scePadOpen_nid_postfix(negativeUser, 0, 1, nullptr) == invalidUserId);
        Require(scePadOpen_nid_postfix(negativeUser, 1, 0, nullptr) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadOpen_nid_postfix(0, PAD_PORT_TYPE_SPECIAL, 0, nullptr) == noHandle);
    for (const int type : {5, 6, 16, 0xff, -1}) Require(scePadOpen_nid_postfix(user, type, 0, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetHandle(user, 0, 0) == noHandle);
    const unsigned char wheel[16]{0xb7, 0x0e, 0x04, 0x0e, 0x08, 0x6e, 0x01};
    const int wheelHandle = scePadOpenExt(user, PAD_PORT_TYPE_SPECIAL, 0, wheel);
    Require(wheelHandle >= PAD_EXT_HANDLE);
    Require(scePadOpenExt(user, PAD_PORT_TYPE_SPECIAL, 0, wheel) == static_cast<int>(0x80920004));
    Require(scePadClose_nid_postfix(wheelHandle) == PAD_OK);
    Require(scePadOpenExt(user, PAD_PORT_TYPE_SPECIAL, 1, wheel) == PAD_ERROR_INVALID_ARG);
    Require(scePadOpenExt(user, PAD_PORT_TYPE_SPECIAL, 0, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadGetHandle(user, 0, 0) == noHandle);
    CheckGetInfoGuestOutput();
    PadInfo initInfo{};
    Require(scePadGetInfo_nid_postfix(&initInfo) == PAD_OK);
    Require(initInfo.connectedCount[0] == 2);
    Require(initInfo.padTypeInfo[0].connectPort == 0);
    Require(initInfo.padTypeInfo[1].connectPort == 1);
    PadSetPortConnected_nid_postfix(1, false);
    Require(scePadUnknown_n3kSX62fgNo() == PAD_OK);
    const int handle = scePadOpen_nid_postfix(user, 0, 0, nullptr);
    Require(handle > 0);
    Require(scePadUnknown_n3kSX62fgNo() == PAD_OK);
    Require(scePadGetHandle(user, 0, 0) == handle);
    for (const int invalidUser : {-1, 0, 0x10000005}) Require(scePadGetHandle(invalidUser, 0, 0) == noHandle);
    CheckSpecialPort(user, handle);
    CheckTiltCorrectionStartsOff(0, handle);
    CheckTiltCorrection(handle);
    CheckAngularVelocityDeadband(handle);
    CheckResetOrientationStartsFromReset(handle);
    CheckTouchContact(handle);
    CheckTouchpadBoundsAndGyroClampingAudit(handle);
    CheckHandleQueries(user, handle);
    CheckVirtualTouchContact(handle);
    CheckTouchPadInformation(handle);
    CheckSetParameterGuestMemory(handle);
    CheckStickDeadZones(handle);
    CheckExtControllerInformation(handle);
    CheckPartialTrigger();
    CheckReadQueue(handle);
    CheckShortReadsReturnNewestInput(handle);
    CheckShortReadsKeepTheRotation(handle);
    CheckQueuedMotionSampleTimes(handle);
    CheckTapBetweenReads();
    CheckCaptureHidesEarlierInput();
    CheckLatchedPressLifetime(handle);
    CheckIndependentPressExpiry(handle);
    CheckLatchedPressAtSlowReads(handle);
    CheckLatchedPressPerPort();
    CheckReadStateHandle(handle);
    CheckHeldSampleTimes(handle);
    CheckRemoteController(handle);
    CheckTrackerDevices(handle);
    CheckAccessibilityControllerState(handle);
    CheckIsValidHandle(user, handle);
    CheckLightBarResets(user, handle);
    CheckVibrationForce(user, handle);
    CheckTriggerEffect(user, handle);
    CheckControllerType(handle);
    CheckTrackerLightBar(handle);
    CheckControllerQueries(handle);
    CheckInjectedState(commandPath);
    CheckInjectedQueueTimes(commandPath);
    CheckInjectedTimelineBetweenReads(commandPath);
    CheckInjectedTimelineReplacedBetweenReads(commandPath);
    CheckInjectedTimelineSkipsUnchangedBoundaries(commandPath);
    CheckInjectedRecordingKeepsChangeTimes(commandPath, recordingPath);
    CheckInjectedTimelineWithQueuedPhysicalInput(commandPath);
    CheckCaptureHidesEarlierInjectedInput(commandPath);
    CheckBufferedDialogPress(commandPath);
    PadLightBarParam lightBar{255, 128, 64};
    Require(scePadSetLightBar(handle, &lightBar) == PAD_OK);
    Require(scePadSetLightBar(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetLightBar(handle + 1, &lightBar) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadResetLightBar(handle) == PAD_OK);
    Require(scePadResetLightBar(handle + 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetMotionSensorState(handle, true) == PAD_OK);
    Require(scePadSetMotionSensorState(handle, false) == PAD_OK);
    Require(scePadSetMotionSensorState(handle, true) == PAD_OK);
    for (const int invalid : {-9999, -100, -2, -1, 0, handle + 1, 9999}) {
        Require(scePadSetMotionSensorState(invalid, true) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetMotionSensorState(invalid, false) == PAD_ERROR_INVALID_HANDLE);
    }
    Require(scePadSetVibrationMode(handle, 1) == 0);
    Require(scePadSetVibrationMode(handle, 2) == 0);
    Require(scePadSetVibrationMode(handle, 3) == 0);
    Require(scePadSetVibrationMode(handle, 4) == 0);
    Require(scePadSetVibrationMode(handle, 5) == 0);
    Require(scePadSetVibrationMode(handle, 6) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetVibrationMode(handle, -1) == PAD_ERROR_INVALID_ARG);
    CheckSystemRemote(handle);
    Require(scePadGetHandle(user, 16, 0) == noHandle);
    Require(scePadGetHandle(user, 0, 1) == noHandle);
    Require(scePadClose_nid_postfix(handle) == 0);
    Require(scePadGetHandle(user, 0, 0) == noHandle);
    Require(!scePadIsValidHandle(handle, PAD_PORT_TYPE_STANDARD));
    Require(scePadSetLightBar(handle, &lightBar) == PAD_ERROR_INVALID_HANDLE);
    Pad::SetLightBar(0, true, 255, 128, 64);
    Require(scePadResetLightBarAll() == PAD_OK && LightBarIs(0, true, 255, 128, 64));
    Require(scePadResetLightBar(handle) == PAD_ERROR_INVALID_HANDLE && LightBarIs(0, true, 255, 128, 64));
    Require(scePadSetAngularVelocityDeadbandState(handle, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityBiasCorrectionState(handle, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadOpen_nid_postfix(user, 0, 0, nullptr) == handle);
    Require(scePadResetLightBar(handle) == PAD_OK && LightBarIs(0, false, 0, 0, 0));
    Require(scePadUnknown_n3kSX62fgNo() == PAD_OK);
    Require(scePadSetVibrationTriggerEffectWeakWhileEmbeddedMicInUse(true) == 0);
    Require(scePadSetAngularVelocityDeadbandState(handle, false) == 0);
    Require(scePadSetAngularVelocityDeadbandState(handle + 1, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(handle + 1, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityBiasCorrectionState(handle, false) == PAD_OK);
    Require(scePadSetAngularVelocityBiasCorrectionState(handle + 1, false) == PAD_ERROR_INVALID_HANDLE);
    PadInfo info{};
    Require(scePadGetInfo_nid_postfix(&info) == PAD_OK);
    Require(info.maxConnectCount == PAD_MAX_CONTROLLERS);
    Require(info.connectedCount[0] == 1);
    Require(info.padTypeInfo[0].connectPort == 0);

    const int user2 = 0x10000001;
    Require(scePadGetHandle(user2, 0, 0) == noHandle);
    const int handle2 = scePadOpen_nid_postfix(user2, 0, 0, nullptr);
    Require(handle2 == PAD_HANDLE_BASE + 1);
    Require(scePadGetHandle(user2, 0, 0) == handle2);
    Require(scePadIsValidHandle(handle2, PAD_PORT_TYPE_STANDARD) && scePadIsValidHandle(handle, PAD_PORT_TYPE_STANDARD));

    PadInputState p2Input{};
    p2Input.buttons = static_cast<std::uint32_t>(Pad::PadButton::Triangle);
    PadPublishInputForPort_nid_postfix(1, p2Input);
    PadData p2Data{};
    Require(scePadReadState(handle2, &p2Data) == 0);
    Require((p2Data.buttons & static_cast<std::uint32_t>(Pad::PadButton::Triangle)) != 0);

    Require(scePadSetVibrationMode(handle2, 1) == 0);
    std::uint32_t p2AccessState = 7;
    Require(scePadGetAccessibilityControllerState(handle2, &p2AccessState) == PAD_OK);
    Require(p2AccessState == 0);
    std::int32_t p2Type = -1;
    Require(scePadGetControllerType(handle2, &p2Type) == PAD_OK);
    Require(p2Type == PAD_CONTROLLER_TYPE_DUAL_SENSE);
    Require(scePadDisableVibration(handle2, true) == PAD_OK);
    Require(scePadDisableVibration(handle2 + 99, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadDisableTriggerEffect(handle2, true) == PAD_OK);
    Require(scePadDisableTriggerEffect(handle2 + 99, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadIsLightBarBaseBrightnessControllable(handle2) == 1);
    Require(scePadIsLightBarBaseBrightnessControllable(handle2 + 99) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBarBaseBrightness(handle2, 1) == PAD_OK);
    Require(scePadSetLightBarBaseBrightness(handle2 + 99, 1) == PAD_ERROR_INVALID_HANDLE);
    const int special = scePadOpen_nid_postfix(user2, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);
    Require(scePadIsLightBarBaseBrightnessControllable(special) == 0);
    Require(scePadSetLightBarBaseBrightness(special, 1) == PAD_OK);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadIsLightBarBaseBrightnessControllable(special) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBarBaseBrightness(special, 1) == PAD_ERROR_INVALID_HANDLE);

    PadSetPortConnected_nid_postfix(1, true);
    Require(scePadGetInfo_nid_postfix(&info) == PAD_OK);
    Require(info.connectedCount[0] == 2);
    Require(info.padTypeInfo[0].connectPort == 0);
    Require(info.padTypeInfo[1].connectPort == 1);
    PadSetPortConnected_nid_postfix(1, false);
    Require(scePadGetInfo_nid_postfix(&info) == PAD_OK);
    Require(info.connectedCount[0] == 1);
    Require(info.padTypeInfo[0].connectPort == 0);

    const PadVibrationParam vibZero{0, 0};
    const PadVibrationParam vibFull{255, 255};
    const PadVibrationParam vibMixed{128, 64};
    Require(scePadSetVibration(handle2, &vibZero) == PAD_OK);
    Require(scePadSetVibration(handle2, &vibFull) == PAD_OK);
    Require(scePadSetVibration(handle2, &vibMixed) == PAD_OK);
    Require(scePadSetVibration(handle2 + 99, &vibMixed) == PAD_ERROR_INVALID_HANDLE);
    for (const int invalidHandle : {-1, -2, -100, -9999}) {
        Require(scePadSetVibration(invalidHandle, &vibMixed) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetVibration(invalidHandle, nullptr) == PAD_ERROR_INVALID_ARG);
    }
    Require(scePadSetVibration(handle2 + 99, nullptr) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetVibration(handle2, nullptr) == PAD_ERROR_INVALID_ARG);

    const PadLightBarBlinkingParameter blinkParam{};
    Require(scePadSetLightBarBlinking(handle2 + 99, &blinkParam) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBarBlinking(-1, &blinkParam) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBarBlinking(handle2, nullptr) == PAD_ERROR_INVALID_ARG);
    const PadLightBarParam lightOff{0, 0, 0};
    const PadLightBarParam lightFull{255, 255, 255};
    const PadLightBarParam lightColor{100, 150, 200};
    Require(scePadSetLightBar(handle2, &lightOff) == PAD_OK);
    Require(scePadSetLightBar(handle2, &lightFull) == PAD_OK);
    Require(scePadSetLightBar(handle2, &lightColor) == PAD_OK);
    Require(scePadSetLightBar(handle2 + 99, &lightColor) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBar(-1, &lightColor) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetLightBar(handle2, nullptr) == PAD_ERROR_INVALID_ARG);

    const std::array<std::uint8_t, 120> triggerZero{};
    const std::array<std::uint8_t, 120> triggerOff{0x3};
    Require(scePadSetTriggerEffect(handle2, triggerZero.data()) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetTriggerEffect(handle2, triggerOff.data()) == PAD_OK);
    Require(scePadSetTriggerEffect(handle2 + 99, triggerZero.data()) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetTriggerEffect(-1, triggerZero.data()) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetTriggerEffect(handle2 + 99, triggerOff.data()) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTriggerEffect(-1, triggerOff.data()) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTriggerEffect(handle2, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadSetTriggerEffect(handle2, reinterpret_cast<const void*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);

    PadInputState p0MotionSample{};
    p0MotionSample.hasMotion = true;
    p0MotionSample.accel = {0.0f, 9.80665f, 0.0f};
    p0MotionSample.gyro = {0.5f, 0.5f, 0.5f};
    PadPublishInputForPort_nid_postfix(0, p0MotionSample);
    Require(scePadSetMotionSensorState(handle, true) == PAD_OK);

    PadInputState p2MotionSample{};
    p2MotionSample.hasMotion = true;
    p2MotionSample.accel = {4.903325f, 9.80665f, 0.0f};
    p2MotionSample.gyro = {0.1f, 0.2f, -0.3f};
    PadPublishInputForPort_nid_postfix(1, p2MotionSample);

    Require(scePadSetMotionSensorState(handle2, true) == PAD_OK);
    PadData p2DataMotion{};
    Require(scePadReadState(handle2, &p2DataMotion) == PAD_OK);
    Require(p2DataMotion.angular_velocity_x == 0.1f && p2DataMotion.angular_velocity_y == 0.2f && p2DataMotion.angular_velocity_z == -0.3f);
    Require(p2DataMotion.acceleration_x > 0.49f && p2DataMotion.acceleration_x < 0.51f);

    std::uint32_t p2Seq = 0;
    PadOutputState p2Out{};
    PadFetchOutputForPort_nid_postfix(1, &p2Seq, &p2Out);

    Require(scePadSetMotionSensorState(handle2, false) == PAD_OK);
    Require(PadFetchOutputForPort_nid_postfix(1, &p2Seq, &p2Out));
    Require(p2Out.motionEnabled == false);
    Require(scePadSetMotionSensorState(handle2, false) == PAD_OK);
    Require(!PadFetchOutputForPort_nid_postfix(1, &p2Seq, &p2Out));
    Require(scePadReadState(handle2, &p2DataMotion) == PAD_OK);
    Require(p2DataMotion.angular_velocity_x == 0.0f && p2DataMotion.angular_velocity_y == 0.0f && p2DataMotion.angular_velocity_z == 0.0f);
    Require(p2DataMotion.acceleration_x == 0.0f);

    PadData p0DataMotion{};
    Require(scePadReadState(handle, &p0DataMotion) == PAD_OK);
    Require(p0DataMotion.angular_velocity_x == 0.5f && p0DataMotion.angular_velocity_y == 0.5f && p0DataMotion.angular_velocity_z == 0.5f);

    Require(scePadSetMotionSensorState(handle2, true) == PAD_OK);
    Require(PadFetchOutputForPort_nid_postfix(1, &p2Seq, &p2Out));
    Require(p2Out.motionEnabled == true);
    Require(scePadSetMotionSensorState(handle2, true) == PAD_OK);
    Require(!PadFetchOutputForPort_nid_postfix(1, &p2Seq, &p2Out));
    Require(scePadReadState(handle2, &p2DataMotion) == PAD_OK);
    Require(p2DataMotion.angular_velocity_x == 0.1f && p2DataMotion.angular_velocity_y == 0.2f && p2DataMotion.angular_velocity_z == -0.3f);

    Require(scePadSetMotionSensorState(handle2 + 99, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetMotionSensorState(-1, true) == PAD_ERROR_INVALID_HANDLE);

    PadPublishInputForPort_nid_postfix(0, PadInputState{});
    PadPublishInputForPort_nid_postfix(1, PadInputState{});

    CheckTiltCorrectionStartsOff(1, handle2);

    PadInputState tilted2;
    tilted2.hasMotion = true;
    tilted2.accel = {9.80665f, 0.0f, 0.0f};
    PadPublishInputForPort_nid_postfix(1, tilted2);

    Require(scePadSetTiltCorrectionState(handle2, false) == PAD_OK);
    Require(scePadResetOrientation(handle2) == PAD_OK);
    Require(SettleOrientationW(1) == 1.0f);

    Require(scePadSetTiltCorrectionState(handle2, true) == PAD_OK);
    Require(SettleOrientationW(1) < 0.999f);

    PadPublishInputForPort_nid_postfix(1, PadInputState{});

    Require(SettleOrientationW(0) == 1.0f);

    Require(scePadSetTiltCorrectionState(handle2 + 99, true) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetTiltCorrectionState(-1, true) == PAD_ERROR_INVALID_HANDLE);

    Require(scePadResetOrientation(handle2) == PAD_OK);
    Require(scePadResetOrientation(handle2 + 99) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadResetOrientation(-1) == PAD_ERROR_INVALID_HANDLE);

    Require(scePadClose_nid_postfix(handle2) == 0);
    Require(scePadGetHandle(user2, 0, 0) == noHandle);
    Require(!scePadIsValidHandle(handle2, PAD_PORT_TYPE_STANDARD));
    Require(scePadSetAngularVelocityDeadbandState(handle2, false) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadSetAngularVelocityDeadbandState(handle2 + 1, false) == PAD_ERROR_INVALID_HANDLE);
    CheckPortZeroWithdrawn();
    CheckSecondPortConnection(user);
    CheckSecondPortReconnect(user);
}
