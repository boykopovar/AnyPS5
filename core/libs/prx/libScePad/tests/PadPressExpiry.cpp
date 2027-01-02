#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadInputTypes.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <string_view>

namespace {
constexpr auto L2 = static_cast<std::uint32_t>(Pad::PadButton::L2);
constexpr auto R2 = static_cast<std::uint32_t>(Pad::PadButton::R2);
constexpr auto Cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
constexpr auto Circle = static_cast<std::uint32_t>(Pad::PadButton::Circle);
constexpr auto TouchPad = static_cast<std::uint32_t>(Pad::PadButton::TouchPad);
constexpr std::uint32_t HighestLatched = 0x40000000;

struct ExpiryCase {
    std::uint64_t interval;
    std::uint64_t expiry;
};

constexpr ExpiryCase Cases[] = {
    {1000, 100000}, {66666, 100000}, {66667, 100000}, {66668, 100002},
    {99999, 149998}, {100000, 150000}, {100001, 150001}, {200000, 300000},
    {333332, 499998}, {333333, 499999}, {333334, 500000}, {333335, 500000},
    {500000, 500000}, {2000000, 500000}
};

std::uint64_t nowUs = 1000000;
unsigned failures = 0;

void Publish(std::uint32_t buttons, std::uint8_t r2 = 0, std::uint8_t l2 = 0, bool intercepted = false, int port = 0) {
    PadInputState state;
    state.buttons = buttons;
    state.analogButtonsR2 = r2;
    state.analogButtonsL2 = l2;
    state.intercepted = intercepted;
    PadPublishInputForPort_nid_postfix(port, state);
}

void Tap(std::uint32_t buttons, std::uint8_t r2 = 0, std::uint8_t l2 = 0, int port = 0) {
    Publish(buttons, r2, l2, false, port);
    Publish(0, 0, 0, false, port);
}

void Expect(const char* name, std::uint32_t buttons, unsigned r2 = 0, unsigned l2 = 0, int port = 0) {
    const auto data = Pad::ReadState(port);
    if (data.buttons == buttons && data.analog_buttons_r2 == r2 && data.analog_buttons_l2 == l2) return;
    ++failures;
    std::fprintf(stderr, "%s: expected buttons %x, R2 %u, L2 %u; got %x, %u, %u\n", name, buttons, r2, l2,
        data.buttons, data.analog_buttons_r2, data.analog_buttons_l2);
}

void CheckReplayOrigin() {
    Publish(Circle);
    nowUs += 300000;
    Publish(0);
    nowUs += 100000;
    PadData samples[8]{};
    if (Pad::Read(samples, 8) != 2 || samples[0].buttons != Cross || samples[1].buttons != Cross) {
        ++failures;
        std::fprintf(stderr, "queued input advanced replay before the first read\n");
    }
    Expect("first replay read", Cross);
    nowUs += 149999;
    Expect("before replay release", Cross);
    Publish(Circle);
    ++nowUs;
    Publish(0);
    Expect("at replay release", 0);
    if (Pad::Read(samples, 8) != 2 || samples[0].buttons != Cross || samples[1].buttons != 0) {
        ++failures;
        std::fprintf(stderr, "buffered input lost the replay release boundary\n");
    }
}

void Begin(std::uint64_t interval = 1000) {
    nowUs += 1000000;
    Publish(0);
    PadData drained[64]{};
    Pad::Read(drained, 64);
    Pad::ReadState();
    nowUs += interval;
    Pad::ReadState();
}

void CheckMotionResume() {
    PadInputState moving;
    moving.hasMotion = true;
    moving.gyro[1] = 1.0f;
    for (int port : {2, 3}) {
        Pad::SetConnected(port, false);
        Pad::SetConnected(port, true);
        Pad::ResetOrientation(port);
        PadPublishInputForPort_nid_postfix(port, moving);
    }
    nowUs += 30000;
    for (int port : {2, 3}) {
        if (Pad::ReadState(port).orientation_y <= 0.0f) {
            ++failures;
            std::fprintf(stderr, "port %d did not rotate before motion was disabled\n", port);
        }
        Pad::SetMotionEnabled(port, false);
    }
    nowUs += 100000;
    Pad::ReadState(3);
    for (int port : {2, 3}) {
        Pad::SetMotionEnabled(port, true);
        const auto resumed = Pad::ReadState(port);
        if (resumed.orientation_y != 0.0f || resumed.orientation_w != 1.0f || resumed.angular_velocity_y != 1.0f) {
            ++failures;
            std::fprintf(stderr, "port %d resumed with orientation y %f and gyro y %f\n", port, resumed.orientation_y, resumed.angular_velocity_y);
        }
    }
    nowUs += 10000;
    Pad::SetMotionEnabled(2, true);
    const auto first = Pad::ReadState(2);
    const auto second = Pad::ReadState(3);
    if (first.orientation_y <= 0.0f || first.orientation_y != second.orientation_y) {
        ++failures;
        std::fprintf(stderr, "a repeated enable changed motion integration\n");
    }
}

void CheckStaleMotionReplay(bool sameTime) {
    PadInputState idle;
    idle.sticks[0] = 180;
    for (int port : {2, 3}) {
        Pad::SetConnected(port, false);
        Pad::SetConnected(port, true);
        Pad::ReadState(port);
    }
    if (sameTime) nowUs += 50000;
    for (int port : {2, 3}) {
        PadPublishInputForPort_nid_postfix(port, idle);
    }
    if (!sameTime) nowUs += 10000;
    auto moving = idle;
    moving.hasMotion = true;
    moving.gyro[1] = 1.0f;
    for (int port : {2, 3}) {
        PadPublishInputForPort_nid_postfix(port, moving);
        Pad::ReadState(port);
    }
    if (!sameTime) nowUs += 50000;
    const auto before = Pad::ReadState(2);
    Pad::ReadState(3);
    for (int capacity : {1, 2}) {
        const int port = capacity + 1;
        PadData samples[2]{};
        const int count = Pad::Read(samples, capacity, port);
        const auto after = Pad::ReadState(port);
        if (count != capacity || samples[capacity - 1].angular_velocity_y != 1.0f ||
            (capacity == 2 && (samples[0].orientation_w != 1.0f || samples[0].orientation_y != 0.0f ||
                samples[0].angular_velocity_y != 0.0f || samples[0].acceleration_y != 1.0f)) ||
            before.orientation_y <= 0.0f || after.orientation_y != before.orientation_y || after.orientation_w != before.orientation_w) {
            ++failures;
            std::fprintf(stderr, "motion replay with capacity %d: count %d, orientation y %f -> %f\n",
                capacity, count, before.orientation_y, after.orientation_y);
        }
    }
    if (!sameTime) nowUs += 10000;
    PadPublishInputForPort_nid_postfix(2, idle);
    PadData latest{};
    if (Pad::Read(&latest, 1, 2) != 1 || latest.orientation_y != 0.0f || latest.orientation_w != 1.0f) {
        ++failures;
        std::fprintf(stderr, "new idle sample should reset motion when drained\n");
    }
    const auto reset = Pad::ReadState(2);
    nowUs += 10000;
    if (reset.orientation_y != 0.0f || reset.orientation_w != 1.0f || Pad::ReadState(3).orientation_y <= before.orientation_y) {
        ++failures;
        std::fprintf(stderr, "loss of motion should reset only the affected port\n");
    }
}

float TiltLeft(float degrees, float gravity, std::uint64_t interval, std::uint64_t duration, bool roll) {
    constexpr float radian = std::numbers::pi_v<float> / 180.0f;
    const float sine = 9.80665f * gravity * std::sin(degrees * radian);
    const float up = 9.80665f * gravity * std::cos(degrees * radian);
    PadInputState tilted;
    tilted.hasMotion = true;
    tilted.accel = {roll ? sine : 0.0f, up, roll ? 0.0f : sine};
    PadPublishInputForPort_nid_postfix(0, tilted);
    Pad::SetTiltCorrection(0, true);
    Pad::ResetOrientation(0);
    PadData data = Pad::ReadState(0);
    for (std::uint64_t passed = 0; passed < duration; passed += interval) {
        nowUs += interval;
        data = Pad::ReadState(0);
    }
    const float turned = 2.0f * std::atan2(roll ? data.orientation_z : -data.orientation_x, data.orientation_w) / radian;
    return degrees - turned;
}

void CheckTiltCorrection() {
    const auto expect = [](const char* name, float left, float expected, float tolerance) {
        if (std::fabs(left - expected) <= tolerance) return;
        ++failures;
        std::fprintf(stderr, "%s: %f degrees left, expected %f\n", name, left, expected);
    };
    for (const bool roll : {false, true}) {
        expect("one report", TiltLeft(20.0f, 1.0f, 4000, 4000, roll), 19.6f, 0.01f);
        expect("a large tilt", TiltLeft(120.0f, 1.0f, 4000, 4000, roll), 117.6f, 0.01f);
        for (const std::uint64_t interval : {4000, 16000, 32000}) {
            expect("0.128 seconds", TiltLeft(20.0f, 1.0f, interval, 128000, roll), 10.48f, 0.05f);
        }
        expect("a small error", TiltLeft(0.5f, 1.0f, 4000, 1000000, roll), 0.5f, 0.001f);
        for (const float gravity : {0.93f, 1.07f}) {
            expect("close to gravity", TiltLeft(20.0f, gravity, 4000, 4000, roll), 19.6f, 0.01f);
        }
        for (const float gravity : {0.0f, 0.91f, 1.09f, 2.0f}) {
            expect("moved by hand", TiltLeft(20.0f, gravity, 4000, 1000000, roll), 20.0f, 0.001f);
        }
    }
    Pad::SetTiltCorrection(0, false);
    PadPublishInputForPort_nid_postfix(0, PadInputState{});
}

void CheckBoundaries() {
    for (const auto& [interval, expiry] : Cases) {
        for (const std::uint64_t late : {0, 1}) {
            const auto before = failures;
            Begin(interval);
            Tap(R2 | L2, 201, 87);
            nowUs += expiry / 2;
            Tap(Cross);
            nowUs += expiry - expiry / 2 + late;
            Expect("trigger press at its expiry", late ? Cross : Cross | R2 | L2, late ? 0 : 201, late ? 0 : 87);
            Expect("trigger press after it was read", 0);

            Begin(interval);
            Tap(Cross);
            nowUs += expiry / 2;
            Tap(L2, 0, 124);
            nowUs += expiry - expiry / 2 + late;
            Expect("button press at its expiry", late ? L2 : L2 | Cross, 0, 124);
            if (failures != before) {
                std::fprintf(stderr, "read interval %llu us, %llu us after the press\n",
                    static_cast<unsigned long long>(interval), static_cast<unsigned long long>(expiry + late));
            }
        }
    }
}

void CheckScriptDialog() {
    const auto origin = nowUs;
    Expect("script start", 0);
    nowUs = origin + 120000;
    PadInputState dialog{};
    PadApplyInjectedInput_nid_postfix(&dialog);
    if (dialog.buttons != Cross) {
        ++failures;
        std::fprintf(stderr, "dialog expected Cross, got %x\n", dialog.buttons);
    }
    Publish(0, 0, 0, true);
    Publish(0);
    nowUs = origin + 370000;
    PadData samples[2]{};
    if (Pad::Read(samples, 2) != 2 || samples[1].buttons != Circle) {
        ++failures;
        std::fprintf(stderr, "buffered read after dialog expected only Circle, got %x\n", samples[1].buttons);
    }
    Expect("overlapping scripted hold after dialog", Circle);
    nowUs = origin + 460000;
    Expect("new scripted press after an unsampled release", Cross);
}

void CheckPhysicalTimeline() {
    const auto origin = nowUs;
    Expect("script start", 0);
    nowUs = origin + 120000;
    PadInputState dialog{};
    PadApplyInjectedInput_nid_postfix(&dialog);
    nowUs = origin + 150000;
    Publish(static_cast<std::uint32_t>(Pad::PadButton::Triangle));
    nowUs = origin + 160000;
    Publish(0);
    nowUs = origin + 455000;
    Pad::ReadState();
    nowUs = origin + 460000;
    PadData samples[8]{};
    const int count = Pad::Read(samples, 8);
    for (int i = 0; i < count; ++i)
        std::fprintf(stderr, "sample %d at %llu buttons %x\n", i, static_cast<unsigned long long>(samples[i].timestamp - origin), samples[i].buttons);
    const auto triangle = static_cast<std::uint32_t>(Pad::PadButton::Triangle);
    if (count != 3 || samples[0].timestamp != origin + 150000 || samples[0].buttons != triangle ||
        samples[1].timestamp != origin + 160000 || samples[1].buttons != 0 ||
        samples[2].timestamp != origin + 460000 || samples[2].buttons != Cross) {
        ++failures;
        std::fprintf(stderr, "physical timeline was not preserved with room for current script state\n");
    }
}

void CheckPhysicalCapacity(int capacity) {
    const auto origin = nowUs;
    Expect("script start", 0);
    nowUs = origin + 120000;
    PadInputState dialog{};
    PadApplyInjectedInput_nid_postfix(&dialog);
    nowUs = origin + 150000;
    Publish(static_cast<std::uint32_t>(Pad::PadButton::Triangle));
    nowUs = origin + 160000;
    Publish(0);
    nowUs = origin + 455000;
    Pad::ReadState();
    nowUs = origin + 460000;
    PadData samples[2]{};
    const int count = Pad::Read(samples, capacity);
    const auto triangle = static_cast<std::uint32_t>(Pad::PadButton::Triangle);
    if (count != capacity) {
        ++failures;
        std::fprintf(stderr, "capacity %d: expected %d samples, got %d\n", capacity, capacity, count);
        return;
    }
    for (int i = 1; i < count; ++i) {
        if (samples[i].timestamp < samples[i - 1].timestamp) {
            ++failures;
            std::fprintf(stderr, "capacity %d: timestamps went backwards at %d\n", capacity, i);
        }
    }
    const auto expectedButtons = capacity == 1 ? (triangle | Cross) : Cross;
    if (samples[count - 1].timestamp != origin + 460000 || samples[count - 1].buttons != expectedButtons) {
        ++failures;
        std::fprintf(stderr, "capacity %d: final sample mismatch\n", capacity);
    }
    if (capacity == 2 && (samples[0].timestamp != origin + 150000 || samples[0].buttons != triangle)) {
        ++failures;
        std::fprintf(stderr, "capacity 2: first sample mismatch\n");
    }
}

void CheckCommandTimestamps() {
    constexpr auto path = "pad-cmd-times.commands";
    auto* file = std::fopen(path, "w");
    if (!file) {
        ++failures;
        return;
    }
    std::fclose(file);
    const auto origin = nowUs;
    Expect("command start", 0);
    file = std::fopen(path, "w");
    if (!file) {
        ++failures;
        return;
    }
    std::fprintf(file, "APS5_PAD_TIMELINE 1 1 1\n210 50 %u\n", Cross);
    std::fclose(file);
    const auto started = origin + 100000;
    nowUs = started;
    Expect("command armed", 0);
    nowUs = started + 300000;
    Pad::ReadState();
    nowUs = started + 310000;
    PadData samples[8]{};
    const int count = Pad::Read(samples, 8);
    if (count != 3 || samples[0].timestamp != started + 210000 || samples[0].buttons != Cross ||
        samples[1].timestamp != started + 260000 || samples[1].buttons != 0 ||
        samples[2].timestamp != started + 310000 || samples[2].buttons != 0) {
        ++failures;
        std::fprintf(stderr, "command timestamps shifted after ReadState: count %d", count);
        for (int i = 0; i < count; ++i) {
            std::fprintf(stderr, " [%d: t=%llu b=%x]", i, static_cast<unsigned long long>(samples[i].timestamp - started), samples[i].buttons);
        }
        std::fprintf(stderr, "\n");
    }

    file = std::fopen(path, "w");
    if (!file) {
        ++failures;
        return;
    }
    constexpr unsigned left = 0x200000, right = 0x400000;
    std::fprintf(file, "APS5_PAD_TIMELINE 1 2 4\n0 100 %u\n100 100 %u\n200 50 %u\n300 50 %u\n",
        left, left | Circle, left | right, left);
    std::fclose(file);
    nowUs += 100000;
    PadInputState dialog{};
    PadApplyInjectedInput_nid_postfix(&dialog);
    Publish(0, 0, 0, true);
    nowUs += 10000;
    Pad::ReadState();
    Publish(0);
    const auto check = [](const char* label, unsigned buttons, unsigned x) {
        const auto data = Pad::ReadState();
        if (data.buttons != buttons || data.touch_data_touch_num != (x != 0) || data.touch_data_touch0_x != x) {
            ++failures;
            std::fprintf(stderr, "%s: buttons %x contacts %u x %u\n", label, data.buttons,
                data.touch_data_touch_num, data.touch_data_touch0_x);
        }
    };
    nowUs += 10000;
    check("held half after dialog", 0, 0);
    nowUs += 90000;
    check("adjacent hold with fresh button", Circle, 0);
    nowUs += 100000;
    check("fresh opposite half", TouchPad, kTouchPadWidth * 3 / 4);
    nowUs += 100000;
    check("new press after unsampled gap", TouchPad, kTouchPadWidth / 4);

    Begin();
    file = std::fopen(path, "w");
    if (!file) {
        ++failures;
        return;
    }
    std::fprintf(file, "APS5_PAD_TIMELINE 1 3 2\n10 30 %u\n100 50 %u\n", left, left);
    std::fclose(file);
    nowUs += 100000;
    const auto origin3 = nowUs;
    Expect("arm separated touches", 0);
    nowUs += 20000;
    Publish(Circle);
    nowUs += 10000;
    Publish(0);
    nowUs += 5000;
    if (Pad::Read(samples, 1) != 1 || samples[0].timestamp != origin3 + 10000 || samples[0].buttons != TouchPad) {
        ++failures;
        std::fprintf(stderr, "first touch missing before capture\n");
    }
    nowUs = origin3 + 110000;
    PadApplyInjectedInput_nid_postfix(&dialog);
    const int queued = Pad::Read(samples, 8);
    for (int i = 0; i < 2; ++i) {
        if (queued <= i || samples[i].timestamp != origin3 + 20000 + i * 10000 ||
            samples[i].buttons != (TouchPad | (i == 0 ? Circle : 0u)) ||
            samples[i].touch_data_touch_num != 1 || samples[i].touch_data_touch0_x != kTouchPadWidth / 4) {
            ++failures;
            std::fprintf(stderr, "earlier touch lost from queued sample %d\n", i);
        }
    }
}

void CheckMixedDialog() {
    constexpr auto path = "pad-mixed.commands";
    auto* file = std::fopen(path, "w");
    if (!file) {
        ++failures;
        return;
    }
    std::fclose(file);
    const auto origin = nowUs;
    Expect("mixed start", 0);
    file = std::fopen(path, "w");
    if (!file) {
        ++failures;
        return;
    }
    std::fprintf(file, "APS5_PAD_TIMELINE 1 1 2\n80 51 %u\n131 180 %u\n", Cross, Cross | Circle);
    std::fclose(file);
    nowUs = origin + 120000;
    PadInputState dialog{};
    PadApplyInjectedInput_nid_postfix(&dialog);
    if (dialog.buttons != (Cross | Circle)) {
        ++failures;
        std::fprintf(stderr, "mixed dialog expected both buttons, got %x\n", dialog.buttons);
    }
    nowUs = origin + 350000;
    Expect("only Circle had a gap between script and command", Circle);
    nowUs = origin + 450000;
    Expect("Cross returned to the script without a gap", 0);
    nowUs = origin + 550000;
    PadData samples[8]{};
    const int count = Pad::Read(samples, 8);
    if (count != 4 || samples[count - 1].buttons != Cross) {
        ++failures;
        std::fprintf(stderr, "expected three command edges followed by a fresh scripted Cross\n");
    }
    bool circle = false;
    for (int index = 0; index + 1 < count; ++index) {
        circle |= (samples[index].buttons & Circle) != 0;
        if (samples[index].buttons & Cross) {
            ++failures;
            std::fprintf(stderr, "buffered command replayed a captured Cross\n");
        }
    }
    if (!circle) {
        ++failures;
        std::fprintf(stderr, "buffered command lost the new Circle press\n");
    }
}

void CheckInteractions() {
    Tap(R2, 189);
    nowUs += 100001;
    Expect("expired before the first read", 0);

    Begin();
    Tap(R2, 225);
    nowUs += 60000;
    Tap(Cross);
    nowUs += 60000;
    Publish(0, 8);
    Expect("live trigger pressure after the latched press expired", Cross, 8);

    Begin();
    Tap(HighestLatched);
    nowUs += 60000;
    Tap(Cross);
    nowUs += 60000;
    Expect("highest latched button", Cross);

    Begin();
    Tap(R2, 200);
    nowUs += (std::uint64_t{1} << 32) + 1;
    Expect("idle time over 32 bits", 0);

    Begin();
    Tap(R2, 222);
    nowUs += 80000;
    Tap(Cross);
    nowUs += 45000;
    Tap(R2, 39);
    Expect("trigger pressed again after expiry", R2 | Cross, 39);

    Begin();
    Publish(R2, 210);
    nowUs += 80000;
    Publish(R2 | Cross, 73);
    nowUs += 60000;
    Publish(R2, 73);
    Expect("held trigger", R2 | Cross, 73);

    Begin();
    Tap(R2, 222);
    nowUs += 70000;
    Tap(Cross);
    Publish(0, 0, 0, true);
    Publish(0);
    Expect("intercepted input", 0);

    Begin();
    Tap(R2, 224);
    nowUs += 77000;
    Tap(Cross);
    PadData samples[64]{};
    const int count = Pad::Read(samples, 64);
    if (count != 4 || samples[0].buttons != R2 || samples[0].analog_buttons_r2 != 224 || samples[1].buttons != 0 ||
        samples[2].buttons != Cross || samples[3].buttons != 0) {
        ++failures;
        std::fprintf(stderr, "buffered read: got %d samples\n", count);
    }
    Expect("press already returned by a buffered read", 0);

    Begin();
    Tap(R2, 199);
    nowUs += 70000;
    Tap(Circle, 0, 0, 1);
    nowUs += 49000;
    Expect("expired press on port 0", 0);
    Expect("recent press on port 1", Circle, 0, 0, 1);
}

PadInputState Touching(bool left, bool right, std::uint32_t buttons = 0, PadTouchPoint first = {}, PadTouchPoint second = {}) {
    PadInputState state;
    state.touchLeft = left;
    state.touchRight = right;
    state.buttons = buttons;
    state.touch = {first, second};
    return state;
}

PadData ExpectTouch(const char* name, std::uint32_t buttons, unsigned count, unsigned x = 0, unsigned y = 0) {
    const auto data = Pad::ReadState(0);
    if (data.buttons == buttons && data.touch_data_touch_num == count && data.touch_data_touch0_x == x && data.touch_data_touch0_y == y) return data;
    ++failures;
    std::fprintf(stderr, "%s: expected buttons %x and %u contacts at %u,%u; got %x, %u at %u,%u\n", name, buttons, count, x, y,
        data.buttons, data.touch_data_touch_num, data.touch_data_touch0_x, data.touch_data_touch0_y);
    return data;
}

void CheckCachedGyroBias() {
    constexpr float degree = 0.017453292f;
    for (int port : {2, 3}) {
        Pad::SetConnected(port, false);
        Pad::SetConnected(port, true);
    }
    const auto start = nowUs;
    PadInputState sample;
    sample.hasMotion = true;
    PadInputState controller;
    for (int tick = 0; tick <= 100; ++tick) {
        const auto at = start + tick * 10000;
        if (tick >= 91 && tick <= 98) {
            nowUs = at - 1000;
            PadPublishInputForPort_nid_postfix(3, controller.TakeForPublication());
        }
        nowUs = at;
        sample.gyro[0] = (tick < 50 ? 4.0f : 5.995f) * degree;
        controller = sample;
        PadPublishInputForPort_nid_postfix(2, sample);
        PadPublishInputForPort_nid_postfix(3, controller.TakeForPublication());
    }
    const float control = Pad::ReadState(2).angular_velocity_x / degree;
    const float replay = Pad::ReadState(3).angular_velocity_x / degree;
    if (!(control > 0.98f && control < 1.0f && replay == control)) {
        ++failures;
        std::fprintf(stderr, "expected matching corrected gyro near 0.988 deg/s, got %f and %f with cached input\n", control, replay);
    }

    nowUs += 1000;
    auto pressed = controller.TakeForPublication();
    pressed.buttons = Cross;
    PadPublishInputForPort_nid_postfix(3, pressed);
    const auto cached = Pad::ReadState(3);
    if (cached.buttons != Cross || cached.angular_velocity_x / degree != control) {
        ++failures;
        std::fprintf(stderr, "cached gyro should preserve the correction and deliver Cross\n");
    }

    for (int tick = 101; tick <= 201; ++tick) {
        nowUs = start + tick * 10000;
        controller = sample;
        PadPublishInputForPort_nid_postfix(3, controller.TakeForPublication());
    }
    const auto settled = Pad::ReadState(3);
    if (settled.buttons != 0 || settled.angular_velocity_x != 0.0f) {
        ++failures;
        std::fprintf(stderr, "identical fresh samples should learn the full offset and release Cross\n");
    }
}

void CheckShortDrag() {
    for (int finger : {0, 1}) {
        const auto publish = [finger](std::uint16_t y) {
            nowUs += 10000;
            PadInputState state;
            state.touch[finger] = {true, 400, y, 0};
            PadPublishInputForPort_nid_postfix(0, state);
        };
        for (bool readStart : {false, true}) {
            for (int capacity : {1, 2, 3}) {
                Begin();
                PadData samples[5]{};
                publish(10);
                int count = readStart ? Pad::Read(samples, 1) : 0;
                publish(900);
                nowUs += 10000;
                Publish(0);
                while (count < 3) {
                    const int received = Pad::Read(samples + count, capacity);
                    if (received <= 0) break;
                    count += received;
                    if (samples[count - 1].touch_data_touch_num == 0) break;
                }
                if (count != 3 || samples[0].touch_data_touch_num != 1 || samples[0].touch_data_touch0_y != 10 ||
                    samples[1].touch_data_touch_num != 1 || samples[1].touch_data_touch0_y != 900 ||
                    samples[0].touch_data_touch0_id != samples[1].touch_data_touch0_id || samples[2].touch_data_touch_num != 0) {
                    ++failures;
                    std::fprintf(stderr, "short drag on finger %d, start read %d, capacity %d returned %d samples\n", finger, readStart, capacity, count);
                }
            }
        }
        Begin();
        Publish(Cross);
        publish(10);
        publish(900);
        PadData button{};
        if (Pad::Read(&button, 1) != 1 || button.buttons != Cross) {
            ++failures;
            std::fprintf(stderr, "missing button before drag\n");
        }
        nowUs += 10000;
        Publish(0);
        PadData drag[3]{};
        if (Pad::Read(drag, 3) != 3 || drag[0].touch_data_touch0_y != 10 || drag[1].touch_data_touch0_y != 900 ||
            drag[2].touch_data_touch_num != 0) {
            ++failures;
            std::fprintf(stderr, "short drag lost behind a button on finger %d\n", finger);
        }

        Begin();
        for (std::uint16_t y = 0; y < 300; y += 3) {
            publish(y);
            publish(y + 1);
            publish(y + 2);
            PadData sample{};
            if (Pad::Read(&sample, 1) != 1 || sample.touch_data_touch_num != 1 || sample.touch_data_touch0_y != y + 2) {
                ++failures;
                std::fprintf(stderr, "short drag fell behind a moving finger\n");
                break;
            }
        }
    }
}

void CheckContactIds() {
    constexpr PadTouchPoint first{true, 400, 500, 0};
    constexpr PadTouchPoint next{true, 1500, 300, 0};
    Begin();
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, first));
    const auto before = ExpectTouch("first stroke", 0, 1, 400, 500);
    Publish(0);
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, next));
    const auto after = ExpectTouch("second stroke", 0, 1, 1500, 300);
    PadData samples[3]{};
    if (Pad::Read(samples, 3) != 3 || samples[1].touch_data_touch_num != 0 || before.touch_data_touch0_id == after.touch_data_touch0_id ||
        samples[0].touch_data_touch0_id != before.touch_data_touch0_id || samples[2].touch_data_touch0_id != after.touch_data_touch0_id) {
        ++failures;
        std::fprintf(stderr, "stroke ids: state and buffered reads must agree on distinct strokes\n");
    }

    const auto held = ExpectTouch("resting finger", 0, 1, 1500, 300);
    for (int i = 0; i < 128; ++i) {
        PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, next, first));
        const auto pair = ExpectTouch("second finger down", 0, 2, 1500, 300);
        if (pair.touch_data_touch0_id != held.touch_data_touch0_id || pair.touch_data_touch1_id == pair.touch_data_touch0_id) {
            ++failures;
            std::fprintf(stderr, "contact ids: held finger changed id or shared it with tap %d\n", i);
            break;
        }
        PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, next));
        ExpectTouch("second finger up", 0, 1, 1500, 300);
    }
}

void CheckTouchpad() {
    constexpr PadTouchPoint finger{true, 400, 500, 0};
    constexpr PadTouchPoint other{true, 1500, 300, 0};
    const auto tap = [](const PadInputState& pressed) {
        Begin();
        PadPublishInputForPort_nid_postfix(0, pressed);
        nowUs += 50000;
        Publish(0);
    };
    tap(Touching(true, false));
    ExpectTouch("left half key", TouchPad, 1, kTouchPadWidth / 4, kTouchPadHeight / 2);
    ExpectTouch("left half key after it was read", 0, 0);
    tap(Touching(false, true));
    ExpectTouch("right half key", TouchPad, 1, kTouchPadWidth * 3 / 4, kTouchPadHeight / 2);
    tap(Touching(false, false, TouchPad, finger));
    ExpectTouch("click with a finger", TouchPad, 1, 400, 500);
    ExpectTouch("click after it was read", 0, 0);
    tap(Touching(false, false, TouchPad, finger, other));
    const auto both = ExpectTouch("click with two fingers", TouchPad, 2, 400, 500);
    if (both.touch_data_touch1_x != 1500 || both.touch_data_touch1_y != 300 || both.touch_data_touch1_id == both.touch_data_touch0_id) {
        ++failures;
        std::fprintf(stderr, "click with two fingers: the second contact is wrong\n");
    }
    tap(Touching(true, false));
    nowUs += 60000;
    ExpectTouch("half key read after it expired", 0, 0);

    Begin();
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, finger));
    const auto resting = ExpectTouch("resting finger", 0, 1, 400, 500);
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, TouchPad, finger));
    Publish(0);
    const auto clicked = ExpectTouch("click of a resting finger", TouchPad, 1, 400, 500);
    if (clicked.touch_data_touch0_id != resting.touch_data_touch0_id) {
        ++failures;
        std::fprintf(stderr, "click of a resting finger: the contact changed its id\n");
    }

    Begin();
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, finger));
    const auto earlier = ExpectTouch("finger before it lifts", 0, 1, 400, 500);
    Publish(0);
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, TouchPad, other));
    Publish(0);
    const auto later = ExpectTouch("click of the next finger", TouchPad, 1, 1500, 300);
    if (later.touch_data_touch0_id == earlier.touch_data_touch0_id) {
        ++failures;
        std::fprintf(stderr, "click of the next finger: it kept the id of the finger that lifted\n");
    }

    Begin();
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, TouchPad, finger));
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, other));
    ExpectTouch("finger that moved after its click", TouchPad, 1, 1500, 300);

    Begin();
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, other));
    PadPublishInputForPort_nid_postfix(0, Touching(true, false, 0, other));
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, other));
    ExpectTouch("half key with a finger on the other half", 0, 1, 1500, 300);

    tap(Touching(true, false));
    PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, other));
    ExpectTouch("finger that lands after a half key", 0, 1, 1500, 300);

    Begin();
    PadPublishInputForPort_nid_postfix(0, Touching(true, false, 0, other));
    PadPublishInputForPort_nid_postfix(0, Touching(true, false, TouchPad, other));
    PadPublishInputForPort_nid_postfix(0, Touching(true, false, 0, other));
    ExpectTouch("click of a finger while a half key is held", TouchPad, 1, 1500, 300);

    for (const bool expired : {false, true}) {
        tap(Touching(false, false, TouchPad, finger));
        if (expired) nowUs += 60000;
        PadPublishInputForPort_nid_postfix(0, Touching(true, false));
        PadPublishInputForPort_nid_postfix(0, Touching(false, false, 0, other));
        ExpectTouch(expired ? "expired click before a half key" : "click before a half key", expired ? 0 : TouchPad, 1, 1500, 300);
    }

    Begin();
    Publish(0, 0, 0, true);
    PadPublishInputForPort_nid_postfix(0, Touching(true, false));
    Publish(0);
    ExpectTouch("half key held through captured input", 0, 0);
}
}

extern "C" std::uint64_t APS5_VABI sceKernelGetProcessTime() { return nowUs; }
extern "C" bool LibcRunReportEnabled_nid_no_patch() noexcept { return false; }
extern "C" void LibcRunReportPadInput_nid_no_patch(const char*, unsigned long long) noexcept {}

int main(int argc, char** argv) {
    Pad::Initialize();
    if (argc == 2 && std::string_view(argv[1]) == "replay") {
        CheckReplayOrigin();
        return failures == 0 ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "commands") {
        CheckCommandTimestamps();
        return failures == 0 ? 0 : 1;
    }
    if (argc == 4) { CheckPhysicalTimeline(); return failures == 0 ? 0 : 1; }
    if (argc == 5) {
        CheckPhysicalCapacity(std::string_view(argv[4]) == "cap1" ? 1 : 2);
        return failures == 0 ? 0 : 1;
    }
    if (argc == 2 || argc == 3) {
        if (argc == 3) CheckMixedDialog();
        else CheckScriptDialog();
        return failures == 0 ? 0 : 1;
    }
    CheckMotionResume();
    CheckStaleMotionReplay(false);
    CheckStaleMotionReplay(true);
    CheckTiltCorrection();
    CheckInteractions();
    CheckBoundaries();
    CheckTouchpad();
    CheckContactIds();
    CheckShortDrag();
    CheckCachedGyroBias();
    return failures == 0 ? 0 : 1;
}
