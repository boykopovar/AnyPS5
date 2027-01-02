#include "prx/libScePad/include/InputMapping.hpp"
#include "prx/libScePad/include/KeyboardMouse.hpp"
#include "prx/libScePad/include/ToggleLatch.hpp"
#include "PadSimulation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using PadSimulation::At;
using PadSimulation::KeyEvent;
using PadSimulation::Sample;
using PadSimulation::Simulate;
using PadSimulation::TimedEvent;

constexpr double Polls[] = {33.0, 8.0, 1.0};

void check(bool condition, const std::string& reason) {
    if (!condition) throw std::runtime_error(reason);
}

Pad::InputConfiguration defaults() {
    return Pad::InputConfiguration{{Pad::InputMapping.begin(), Pad::InputMapping.end()}, {}};
}

Pad::InputConfiguration withSettings(const std::function<void(Pad::InputSettings&)>& change) {
    auto configuration = defaults();
    change(configuration.settings);
    return configuration;
}

double axis(std::uint8_t value) {
    return value < 128 ? (static_cast<double>(value) - 128.0) / 128.0 : (static_cast<double>(value) - 128.0) / 127.0;
}

double rightMagnitude(const Sample& sample) {
    return std::hypot(axis(sample.state.sticks[2]), axis(sample.state.sticks[3]));
}

double meanRightX(const std::vector<Sample>& samples, double fromMs, double toMs) {
    double sum = 0.0;
    int count = 0;
    for (const auto& sample : samples) {
        if (sample.ms <= fromMs || sample.ms > toMs) continue;
        sum += axis(sample.state.sticks[2]);
        ++count;
    }
    check(count > 0, "no samples in window");
    return sum / count;
}

double heldMeanRightX(const std::vector<Sample>& samples, double pollMs, double fromMs, double toMs) {
    double sum = 0.0;
    for (const auto& sample : samples) {
        if (sample.ms >= fromMs - 1e-9 && sample.ms < toMs - 1e-9) sum += axis(sample.state.sticks[2]) * pollMs;
    }
    return sum / (toMs - fromMs);
}

std::vector<TimedEvent> mouseOnThenMotion(double durationMs, double countsPerSecondX, double countsPerSecondY = 0.0) {
    std::vector<TimedEvent> events{PadSimulation::MouseModeAt(0.0, true)};
    PadSimulation::AppendMotion(events, 0.0, durationMs, countsPerSecondX, countsPerSecondY);
    return events;
}

double expectedDeflection(const Pad::InputSettings& settings, double normalizedSpeed) {
    const double clamped = std::min(normalizedSpeed, settings.mouseMaxSpeed);
    return settings.mouseDeadzoneOffset + (1.0 - settings.mouseDeadzoneOffset) * std::pow(std::min(clamped, 1.0), settings.mouseCurve);
}

void testCenteredWithoutMotion() {
    for (const double poll : Polls) {
        const auto samples = Simulate(defaults(), {PadSimulation::MouseModeAt(0.0, true)}, poll, 300.0);
        for (const auto& sample : samples) {
            check(sample.state.sticks[2] == 128 && sample.state.sticks[3] == 128, "a resting mouse leaves the stick centered");
        }
    }
}

void testSteadyDeflectionFollowsCurve(const Pad::InputConfiguration& configuration, const char* name) {
    const auto& settings = configuration.settings;
    for (const double speed : {0.05, 0.25, 0.5, 0.75, 0.95, 3.0}) {
        const double countsPerSecond = speed * Pad::MouseFullTiltCountsPerSecond / settings.mouseSensitivity;
        const double expected = expectedDeflection(settings, speed);
        for (const double poll : Polls) {
            const auto samples = Simulate(configuration, mouseOnThenMotion(600.0, countsPerSecond), poll, 600.0);
            const double measured = meanRightX(samples, 300.0, 600.0);
            if (std::abs(measured - expected) > 0.02) {
                throw std::runtime_error(std::string(name) + ": speed " + std::to_string(speed) + " at " + std::to_string(poll) + " ms polls gives " +
                    std::to_string(measured) + ", expected " + std::to_string(expected));
            }
        }
    }
}

void testDeflectionCurve() {
    testSteadyDeflectionFollowsCurve(defaults(), "defaults");
    testSteadyDeflectionFollowsCurve(withSettings([](auto& s) { s.mouseCurve = 2.0; s.mouseDeadzoneOffset = 0.1; s.mouseSensitivity = 2.0; }), "quadratic");
    testSteadyDeflectionFollowsCurve(withSettings([](auto& s) { s.mouseCurve = 0.5; s.mouseDeadzoneOffset = 0.0; }), "square root");
}

void testDeadzoneOffset() {
    const auto configuration = defaults();
    for (const double poll : Polls) {
        const auto samples = Simulate(configuration, mouseOnThenMotion(400.0, 40.0), poll, 400.0);
        bool moved = false;
        for (const auto& sample : samples) {
            const double magnitude = rightMagnitude(sample);
            if (magnitude == 0.0) continue;
            moved = true;
            check(magnitude >= configuration.settings.mouseDeadzoneOffset - 0.01, "the slowest movement still clears the deadzone offset at " + std::to_string(poll) + " ms polls");
        }
        check(moved, "slow movement moves the stick");
    }
    const auto samples = Simulate(withSettings([](auto& s) { s.mouseDeadzoneOffset = 0.0; }), mouseOnThenMotion(400.0, 40.0), 8.0, 400.0);
    check(meanRightX(samples, 200.0, 400.0) < 0.05, "without an offset slow movement stays small");
}

double centeredAfter(const std::vector<Sample>& samples, double stopMs) {
    double lastMoving = stopMs;
    double previous = 2.0;
    for (const auto& sample : samples) {
        if (sample.ms <= stopMs) continue;
        const double magnitude = rightMagnitude(sample);
        check(magnitude <= previous + 1e-9, "the stick never grows after the mouse stops");
        previous = magnitude;
        if (magnitude != 0.0) lastMoving = sample.ms;
    }
    return lastMoving - stopMs;
}

void testDecay() {
    const auto configuration = defaults();
    for (const double speed : {0.3, 1.0}) {
        for (const double poll : Polls) {
            const auto samples = Simulate(configuration, mouseOnThenMotion(300.0, speed * Pad::MouseFullTiltCountsPerSecond), poll, 600.0);
            const double tail = centeredAfter(samples, 300.0);
            check(tail < configuration.settings.mouseDecayMs + poll, "stick centered within decay plus one poll at " + std::to_string(poll) + " ms polls, took " + std::to_string(tail));
            check(samples.back().state.sticks[2] == 128 && samples.back().state.sticks[3] == 128, "stick returns exactly to center");
        }
    }
    const auto slow = withSettings([](auto& s) { s.mouseDecayMs = 120.0; });
    const auto samples = Simulate(slow, mouseOnThenMotion(300.0, Pad::MouseFullTiltCountsPerSecond), 1.0, 600.0);
    const double tail = centeredAfter(samples, 300.0);
    check(tail >= 100.0 && tail < 121.0, "a longer decay keeps the stick moving longer");
}

void testMaxSpeedClamp() {
    const auto configuration = defaults();
    constexpr double StopMs = 264.0;
    for (const double poll : Polls) {
        const auto flick = Simulate(configuration, mouseOnThenMotion(StopMs, 10.0 * Pad::MouseFullTiltCountsPerSecond), poll, 500.0);
        const auto full = Simulate(configuration, mouseOnThenMotion(StopMs, 1.5 * Pad::MouseFullTiltCountsPerSecond), poll, 500.0);
        check(flick[flick.size() / 3].state.sticks[2] == 255, "a fast flick reaches full tilt");
        check(centeredAfter(flick, StopMs) <= centeredAfter(full, StopMs) + 1e-9, "a flick faster than full tilt does not extend the tail");
        double flickSum = 0.0;
        double fullSum = 0.0;
        for (std::size_t index = 0; index < flick.size(); ++index) {
            if (flick[index].ms <= StopMs) continue;
            flickSum += rightMagnitude(flick[index]);
            fullSum += rightMagnitude(full[index]);
        }
        check(std::abs(flickSum - fullSum) <= 0.02 * std::max(1.0, fullSum), "the stick decays from a flick like from full tilt at " + std::to_string(poll) + " ms polls");
    }
    const auto headroom = withSettings([](auto& s) { s.mouseMaxSpeed = 3.0; });
    const auto flick = Simulate(headroom, mouseOnThenMotion(StopMs, 10.0 * Pad::MouseFullTiltCountsPerSecond), 1.0, 500.0);
    const auto full = Simulate(defaults(), mouseOnThenMotion(StopMs, 10.0 * Pad::MouseFullTiltCountsPerSecond), 1.0, 500.0);
    check(rightMagnitude(flick[275]) > rightMagnitude(full[275]), "a higher max speed lets a flick hold full tilt longer");
}

void testSmoothing() {
    const auto instant = Simulate(withSettings([](auto& s) { s.mouseSmoothingMs = 0.0; }), mouseOnThenMotion(100.0, Pad::MouseFullTiltCountsPerSecond / 2.0), 8.0, 100.0);
    check(std::abs(axis(instant[1].state.sticks[2]) - expectedDeflection(defaults().settings, 0.5)) < 0.02, "without smoothing the stick follows at once");
    const auto smoothed = Simulate(defaults(), mouseOnThenMotion(100.0, Pad::MouseFullTiltCountsPerSecond / 2.0), 1.0, 100.0);
    const double early = (axis(smoothed[9].state.sticks[2]) - 0.2) / 0.8;
    check(early > 0.5 * 0.55 && early < 0.5 * 0.72, "smoothing reaches about 63 percent after one time constant");
}

void testSlowReportingMouse() {
    const double speed = 0.5 * Pad::MouseFullTiltCountsPerSecond;
    const double expected = expectedDeflection(defaults().settings, 0.5);
    for (const double reportHz : {125.0, 250.0, 1000.0}) {
        std::vector<TimedEvent> events{PadSimulation::MouseModeAt(0.0, true)};
        PadSimulation::AppendMotion(events, 0.0, 2000.0, speed, 0.0, reportHz);
        for (const double poll : {16.7, 8.3, 6.9, 1.0}) {
            const auto samples = Simulate(defaults(), events, poll, 2000.0);
            double low = 1.0;
            double high = 0.0;
            for (const auto& sample : samples) {
                if (sample.ms < 1000.0) continue;
                low = std::min(low, axis(sample.state.sticks[2]));
                high = std::max(high, axis(sample.state.sticks[2]));
            }
            check(high - low < 0.125, "a " + std::to_string(reportHz) + " Hz mouse at " + std::to_string(poll) + " ms polls wavers by " + std::to_string(high - low));
            check(std::abs((high + low) / 2.0 - expected) < 0.05, "a " + std::to_string(reportHz) + " Hz mouse at " + std::to_string(poll) + " ms polls stays around the expected tilt");
        }
    }
}

void testReportRateSmoothing() {
    for (const double reportHz : {125.0, 250.0, 1000.0}) {
        Pad::MouseStick mouse(defaults().settings);
        check(mouse.SmoothingMs() == defaults().settings.mouseSmoothingMs, "smoothing starts at the setting");
        const double periodSeconds = 1.0 / reportHz;
        for (int report = 0; report < static_cast<int>(reportHz); ++report) {
            mouse.Move(6, 0);
            mouse.Advance(periodSeconds);
        }
        check(std::abs(mouse.ReportRate() - reportHz) < 0.1 * reportHz, "measured " + std::to_string(mouse.ReportRate()) + " reports per second for a " + std::to_string(reportHz) + " Hz mouse");
        const double smoothing = mouse.SmoothingMs();
        check(std::abs(smoothing - std::max(10.0, 3000.0 / reportHz)) < 0.15 * smoothing, "smoothing " + std::to_string(smoothing) + " ms for a " + std::to_string(reportHz) + " Hz mouse");
    }
    Pad::MouseStick slow(defaults().settings);
    for (int step = 0; step < 40; ++step) {
        slow.Move(30, 0);
        slow.Advance(0.025);
    }
    check(std::abs(slow.ReportRate() - 40.0) < 2.0 && slow.SmoothingMs() == Pad::MouseSmoothingLimitMs, "smoothing for very slow reports stops at 30 ms");
    auto off = defaults().settings;
    off.mouseSmoothingMs = 0.0;
    Pad::MouseStick unsmoothed(off);
    for (int report = 0; report < 125; ++report) {
        unsmoothed.Move(6, 0);
        unsmoothed.Advance(0.008);
    }
    check(unsmoothed.SmoothingMs() == 0.0, "a smoothing of 0 stays off for a slow mouse");
    Pad::MouseStick single(defaults().settings);
    for (int report = 0; report < 125; ++report) {
        single.Move(1, 0);
        single.Advance(0.008);
    }
    check(single.ReportRate() == 0.0 && single.SmoothingMs() == defaults().settings.mouseSmoothingMs, "single-count reports are not taken for a slow mouse");
}

std::vector<TimedEvent> waveMotion(double base, double swing) {
    constexpr double Pi = 3.14159265358979323846;
    std::vector<TimedEvent> events{PadSimulation::MouseModeAt(0.0, true)};
    for (int segment = 0; segment < 200; ++segment) {
        const double speed = (base + swing * std::sin(2.0 * Pi * segment * 8.0 / 800.0)) * Pad::MouseFullTiltCountsPerSecond;
        PadSimulation::AppendMotion(events, segment * 8.0, 8.0, speed, 0.3 * speed);
    }
    PadSimulation::AppendMotion(events, 1700.0, 200.0, 250.0, -120.0);
    return events;
}

double integratedRightMagnitude(const std::vector<Sample>& samples, double pollMs) {
    double sum = 0.0;
    for (const auto& sample : samples) sum += rightMagnitude(sample) * pollMs / 1000.0;
    return sum;
}

void testPollRateIndependence() {
    for (const auto& [name, events] : {std::pair{"one-way wave", waveMotion(0.5, 0.3)}, std::pair{"back-and-forth wave", waveMotion(0.0, 0.6)}}) {
        std::vector<std::vector<Sample>> runs;
        for (const double poll : Polls) runs.push_back(Simulate(defaults(), events, poll, 2112.0));
        const double reference = integratedRightMagnitude(runs[2], Polls[2]);
        for (std::size_t run = 0; run < runs.size(); ++run) {
            const double integrated = integratedRightMagnitude(runs[run], Polls[run]);
            check(std::abs(integrated - reference) <= 0.02 * reference, std::string(name) + ": total deflection at " + std::to_string(Polls[run]) + " ms polls is " +
                std::to_string(integrated) + ", 1 ms gives " + std::to_string(reference));
            const double tolerance = 0.03 + 0.0025 * Polls[run];
            for (double window = 0.0; window + 264.0 <= 2112.0; window += 264.0) {
                const double mean = heldMeanRightX(runs[run], Polls[run], window, window + 264.0);
                const double expected = heldMeanRightX(runs[2], Polls[2], window, window + 264.0);
                check(std::abs(mean - expected) < tolerance, std::string(name) + ": held deflection at " + std::to_string(Polls[run]) + " ms polls from " +
                    std::to_string(window) + " ms is " + std::to_string(mean) + ", 1 ms gives " + std::to_string(expected));
            }
        }
    }
}

void testVerticalScale() {
    const auto configuration = withSettings([](auto& s) { s.mouseVerticalScale = 0.5; s.mouseDeadzoneOffset = 0.0; });
    const auto samples = Simulate(configuration, mouseOnThenMotion(300.0, 0.0, 0.8 * Pad::MouseFullTiltCountsPerSecond), 8.0, 300.0);
    const double y = axis(samples.back().state.sticks[3]);
    check(std::abs(y - 0.4) < 0.02, "vertical scale halves the vertical deflection");
}

void testMouseModeOff() {
    std::vector<TimedEvent> events;
    PadSimulation::AppendMotion(events, 0.0, 300.0, Pad::MouseFullTiltCountsPerSecond, 0.0);
    for (const auto& sample : Simulate(defaults(), events, 8.0, 300.0)) {
        check(sample.state.sticks[2] == 128, "motion without mouse mode leaves the stick alone");
    }
    events.insert(events.begin(), At(0.0, PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, true)));
    events.insert(events.begin() + 1, At(0.0, PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, false)));
    const auto samples = Simulate(defaults(), events, 8.0, 300.0);
    check(samples.back().state.sticks[2] == 255, "middle click turns mouse mode on");
}

void testKeyboardSticksUnchanged() {
    const std::vector<TimedEvent> events{
        At(0.0, KeyEvent(SDL_SCANCODE_W, true)),
        At(10.0, KeyEvent(SDL_SCANCODE_D, true)),
        At(20.0, KeyEvent(SDL_SCANCODE_A, true)),
        At(30.0, KeyEvent(SDL_SCANCODE_W, false)),
        At(30.0, KeyEvent(SDL_SCANCODE_D, false)),
        At(40.0, KeyEvent(SDL_SCANCODE_A, false))};
    const auto samples = Simulate(defaults(), events, 1.0, 50.0);
    check(samples[4].state.sticks[1] == 0 && samples[4].state.sticks[0] == 128, "W tilts the left stick fully up");
    check(samples[14].state.sticks[0] == 255, "D tilts the left stick fully right");
    check(samples[24].state.sticks[0] == 128, "A and D together cancel");
    check(samples[34].state.sticks[0] == 0 && samples[34].state.sticks[1] == 128, "A alone tilts fully left");
    check(samples[44].state.sticks[0] == 128, "released keys center the stick");
}

Pad::InputConfiguration withModifier(double scale) {
    auto configuration = defaults();
    configuration.bindings.push_back({SDL_SCANCODE_Z, Pad::MouseButton::None, Pad::InputControl::StickModifier});
    configuration.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::X2, Pad::InputControl::StickModifier});
    configuration.settings.stickModifierScale = scale;
    return configuration;
}

void testStickModifier() {
    const std::vector<TimedEvent> events{
        At(0.0, KeyEvent(SDL_SCANCODE_W, true)),
        At(10.0, KeyEvent(SDL_SCANCODE_Z, true)),
        At(20.0, KeyEvent(SDL_SCANCODE_D, true)),
        At(30.0, KeyEvent(SDL_SCANCODE_A, true)),
        At(40.0, KeyEvent(SDL_SCANCODE_Z, false)),
        At(50.0, KeyEvent(SDL_SCANCODE_A, false)),
        At(60.0, KeyEvent(SDL_SCANCODE_D, false)),
        At(70.0, PadSimulation::ButtonEvent(SDL_BUTTON_X2, true)),
        At(80.0, KeyEvent(SDL_SCANCODE_S, true)),
        At(90.0, PadSimulation::ButtonEvent(SDL_BUTTON_X2, false))};
    const auto samples = Simulate(withModifier(0.5), events, 1.0, 100.0);
    check(samples[4].state.sticks[1] == 0, "keys tilt fully before the modifier is held");
    check(samples[14].state.sticks[1] == 64 && samples[14].state.sticks[0] == 128, "the modifier halves the tilt of a held key");
    check(samples[24].state.sticks[0] == 192 && samples[24].state.sticks[1] == 64, "the modifier halves a second axis");
    check(samples[34].state.sticks[0] == 128, "opposite keys still cancel under the modifier");
    check(samples[44].state.sticks[1] == 0 && samples[44].state.sticks[0] == 128, "letting go of the modifier restores the full tilt");
    check(samples[74].state.sticks[1] == 64 && samples[74].state.sticks[0] == 128, "a modifier on a mouse button scales the held keys");
    check(samples[84].state.sticks[1] == 128, "opposite keys cancel under a mouse button modifier");
    check(samples[94].state.sticks[1] == 128, "opposite keys still cancel once the mouse button modifier is released");
    const auto alone = Simulate(withModifier(0.5), {At(0.0, KeyEvent(SDL_SCANCODE_Z, true))}, 1.0, 10.0);
    check(alone.back().state.sticks[0] == 128 && alone.back().state.sticks[1] == 128, "the modifier alone moves no stick");
    const auto quarter = Simulate(withModifier(0.25), {At(0.0, KeyEvent(SDL_SCANCODE_Z, true)), At(0.0, KeyEvent(SDL_SCANCODE_D, true))}, 1.0, 10.0);
    check(quarter.back().state.sticks[0] == 160, "the scale setting sets the tilt");
    const auto full = Simulate(withModifier(1.0), {At(0.0, KeyEvent(SDL_SCANCODE_Z, true)), At(0.0, KeyEvent(SDL_SCANCODE_D, true))}, 1.0, 10.0);
    check(full.back().state.sticks[0] == 255, "a scale of 1 tilts fully");
}

int byteDistance(std::uint8_t value, int expected) {
    return std::abs(static_cast<int>(value) - expected);
}

void testKeyboardRamp() {
    auto configuration = withModifier(0.5);
    configuration.settings.keyboardRampMs = 100.0;
    const std::vector<TimedEvent> events{At(0.0, KeyEvent(SDL_SCANCODE_W, true)), At(150.0, KeyEvent(SDL_SCANCODE_W, false))};
    const auto samples = Simulate(configuration, events, 1.0, 400.0);
    check(byteDistance(samples[20].state.sticks[1], 102) <= 1, "a ramp of 100 ms is a fifth of the way after 20 ms");
    check(byteDistance(samples[50].state.sticks[1], 64) <= 1, "a ramp of 100 ms is halfway after 50 ms");
    check(samples[119].state.sticks[1] == 0, "a ramp ends at full tilt");
    for (std::size_t index = 2; index < 119; ++index) check(samples[index].state.sticks[1] <= samples[index - 1].state.sticks[1], "the stick only moves on while the key is held");
    check(byteDistance(samples[199].state.sticks[1], 64) <= 1, "letting go ramps back at the same speed");
    for (std::size_t index = 152; index < 259; ++index) check(samples[index].state.sticks[1] >= samples[index - 1].state.sticks[1], "the stick only moves back after the key is let go");
    check(samples[259].state.sticks[1] == 128 && samples[259].state.sticks[0] == 128, "the stick ends centered");
    const std::vector<TimedEvent> modified{At(0.0, KeyEvent(SDL_SCANCODE_Z, true)), At(0.0, KeyEvent(SDL_SCANCODE_W, true)), PadSimulation::ReleaseAt(80.0)};
    const auto scaled = Simulate(configuration, modified, 1.0, 120.0);
    check(byteDistance(scaled[20].state.sticks[1], 102) <= 1, "a ramp toward a modified tilt moves at the ramp speed");
    check(scaled[70].state.sticks[1] == 64, "a ramp toward a modified tilt stops at it");
    check(scaled[99].state.sticks[1] == 128, "releasing every key centers a ramped stick at once");
    const auto held = Simulate(configuration, {At(0.0, KeyEvent(SDL_SCANCODE_Z, true)), At(0.0, KeyEvent(SDL_SCANCODE_W, true))}, 1.0, 120.0);
    check(held[99].state.sticks[1] == 64, "a ramp stops at the modified tilt");
}

void testRampKeepsAdvanceReporting() {
    auto configuration = defaults();
    configuration.settings.keyboardRampMs = 100.0;
    Pad::KeyboardMouse keyboardMouse(configuration);
    const auto start = Pad::KeyboardMouse::Clock::now();
    keyboardMouse.Advance(start);
    check(!keyboardMouse.Advance(start + std::chrono::milliseconds(5)), "nothing moves while no key is held");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_W, true), start + std::chrono::milliseconds(10));
    check(keyboardMouse.Advance(start + std::chrono::milliseconds(20)), "a ramping stick asks for a new state");
    keyboardMouse.Advance(start + std::chrono::milliseconds(200));
    check(!keyboardMouse.Advance(start + std::chrono::milliseconds(210)), "a stick at its tilt asks for nothing");
}

void testTriggerRamp() {
    const auto r2 = static_cast<std::uint32_t>(Pad::PadButton::R2);
    const std::vector<TimedEvent> events{At(0.0, PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, true)), At(150.0, PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, false))};
    const auto instant = Simulate(defaults(), events, 1.0, 10.0);
    check(instant[0].state.analogButtonsR2 == 255 && (instant[0].state.buttons & r2) != 0, "without a ramp a press is full at once");
    auto configuration = defaults();
    configuration.settings.triggerRampMs = 100.0;
    const auto samples = Simulate(configuration, events, 1.0, 400.0);
    check(samples[0].state.analogButtonsR2 == 0 && (samples[0].state.buttons & r2) == 0, "a ramped press starts at 0");
    check(byteDistance(samples[50].state.analogButtonsR2, 128) <= 2 && (samples[50].state.buttons & r2) != 0, "a ramp of 100 ms is halfway after 50 ms");
    for (std::size_t index = 2; index < 119; ++index) check(samples[index].state.analogButtonsR2 >= samples[index - 1].state.analogButtonsR2, "the trigger only presses on while the button is held");
    check(samples[119].state.analogButtonsR2 == 255, "a ramp ends at a full press");
    check(byteDistance(samples[199].state.analogButtonsR2, 128) <= 2, "letting go ramps back at the same speed");
    check(samples[259].state.analogButtonsR2 == 0 && (samples[259].state.buttons & r2) == 0, "the trigger ends released");
    check(samples[119].state.analogButtonsL2 == 0, "the other trigger is left alone");
    Pad::KeyboardMouse keyboardMouse(configuration);
    const auto start = Pad::KeyboardMouse::Clock::now();
    keyboardMouse.Advance(start);
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, true), start);
    keyboardMouse.Advance(start + std::chrono::milliseconds(30));
    PadInputState controller;
    controller.analogButtonsR2 = 200;
    check(keyboardMouse.Compose(controller).analogButtonsR2 == 200, "a controller trigger above the ramp is passed on");
    controller.analogButtonsR2 = 10;
    check(byteDistance(keyboardMouse.Compose(controller).analogButtonsR2, 77) <= 1, "a ramp above a controller trigger is passed on");
    const auto l2 = static_cast<std::uint32_t>(Pad::PadButton::L2);
    for (bool mouseFirst : {false, true}) {
        for (bool sameBinding : {false, true}) {
            Pad::KeyboardMouse input(configuration);
            const auto send = [&](bool mouse, bool down, int ms) {
                input.HandleEvent(mouse ? PadSimulation::ButtonEvent(SDL_BUTTON_X1, down) : KeyEvent(SDL_SCANCODE_R, down), start + std::chrono::milliseconds(ms));
            };
            input.Advance(start);
            send(mouseFirst, true, 0);
            input.Advance(start + std::chrono::milliseconds(100));
            input.SetTriggerCapture(true);
            check(input.Compose({}).analogButtonsL2 == 255, "capture did not receive the full trigger");
            if (sameBinding) {
                send(mouseFirst, false, 100);
                input.SetTriggerCapture(true);
            }
            send(sameBinding ? mouseFirst : !mouseFirst, true, 125);
            input.SetTriggerCapture(false);
            const auto state = input.Compose({});
            check(byteDistance(state.analogButtonsL2, sameBinding ? 191 : 0) <= 1, "captured pressure did not stay with its binding");
            check(((state.buttons & l2) != 0) == sameBinding, "wrong trigger button at the press edge");
            if (!sameBinding) {
                input.Advance(start + std::chrono::milliseconds(225));
                send(!mouseFirst, false, 225);
                auto recaptured = input;
                recaptured.Advance(start + std::chrono::milliseconds(325));
                check(recaptured.Compose({}).analogButtonsL2 == 0, "released trigger did not return to zero");
                recaptured.SetTriggerCapture(true);
                recaptured.Advance(start + std::chrono::milliseconds(425));
                const auto full = recaptured.Compose({});
                check(full.analogButtonsL2 == 255 && (full.buttons & l2) != 0, "recapture did not rebuild full pressure");
                recaptured.HandleEvent(mouseFirst ? KeyEvent(SDL_SCANCODE_R, true) : PadSimulation::ButtonEvent(SDL_BUTTON_X1, true), start + std::chrono::milliseconds(425));
                recaptured.SetTriggerCapture(false);
                const auto rebuilt = recaptured.Compose({});
                check(rebuilt.analogButtonsL2 == 0 && (rebuilt.buttons & l2) == 0, "new trigger inherited rebuilt pressure");
                input.SetTriggerCapture(true);
                send(mouseFirst, false, 225);
                input.SetTriggerCapture(true);
                send(mouseFirst, true, 250);
                input.SetTriggerCapture(false);
                const auto again = input.Compose({});
                check(again.analogButtonsL2 == 0 && (again.buttons & l2) == 0, "recapture handed the other binding's ramp back to the first");
            }
        }
    }
}

void testMouseStickHandoff() {
    auto configuration = withModifier(0.25);
    configuration.settings.keyboardRampMs = 100.0;
    configuration.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::Left, Pad::InputControl::LeftStickLeft});
    const auto start = Pad::KeyboardMouse::Clock::time_point{};
    const auto at = [&](int ms) { return start + std::chrono::milliseconds(ms); };
    const auto sample = [&](Uint8 button, bool handoff) {
        Pad::KeyboardMouse input(configuration);
        input.HandleEvent(KeyEvent(SDL_SCANCODE_D, true), start);
        input.HandleEvent(PadSimulation::ButtonEvent(button, true), start);
        input.Advance(at(40));
        check(input.Compose(PadInputState{}).sticks[0] == (button == SDL_BUTTON_LEFT ? 128 : 160), "stick reaches its mouse-limited tilt");
        if (handoff) check(input.SetTitleReadsMouse(true, at(70)), "opening the mouse releases the stick binding");
        else input.HandleEvent(PadSimulation::ButtonEvent(button, false), at(70));
        input.Advance(at(90));
        return input.Compose(PadInputState{}).sticks[0];
    };
    const auto direction = sample(SDL_BUTTON_LEFT, false);
    check(direction == 153, "D ramps from center for 20 ms after releasing the opposing direction");
    check(sample(SDL_BUTTON_LEFT, true) == direction, "a mouse direction must oppose D until handoff");
    const auto modifier = sample(SDL_BUTTON_X2, false);
    check(modifier == 185, "D ramps from quarter tilt for 20 ms after releasing the modifier");
    check(sample(SDL_BUTTON_X2, true) == modifier, "a mouse modifier must limit D until handoff");
}

void testMouseTriggerHandoff() {
    auto configuration = defaults();
    configuration.settings.triggerRampMs = 100.0;
    const auto start = Pad::KeyboardMouse::Clock::time_point{};
    const auto at = [&](int ms) { return start + std::chrono::milliseconds(ms); };
    for (const bool captured : {false, true}) {
        Pad::KeyboardMouse input(configuration);
        if (captured) input.SetMouseMode(true, start);
        input.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, true), start);
        input.Advance(at(40));
        check(input.Compose(PadInputState{}).analogButtonsR2 == 102, "R2 ramps before the handoff");
        if (captured) {
            check(!input.SetTitleReadsMouse(true, at(40)), "capture keeps the mouse binding active");
            input.SetMouseMode(false, at(70));
        } else {
            check(input.SetTitleReadsMouse(true, at(70)), "opening the mouse releases the trigger binding");
        }
        check(byteDistance(input.Compose(PadInputState{}).analogButtonsR2, 179) <= 1, "R2 ramps up to the handoff");
        input.Advance(at(90));
        check(byteDistance(input.Compose(PadInputState{}).analogButtonsR2, 128) <= 1, "R2 ramps down from the handoff");
        input.Advance(at(150));
        check(input.Compose(PadInputState{}).analogButtonsR2 == 0, "R2 releases without another mouse event");
    }

    auto toggled = configuration;
    toggled.toggleButtons = static_cast<std::uint32_t>(Pad::PadButton::R2);
    Pad::KeyboardMouse latch(toggled);
    latch.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, true), start);
    latch.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, false), at(10));
    check(latch.SetTitleReadsMouse(true, at(70)), "the mouse-set R2 latch releases on handoff");
    latch.Advance(at(90));
    check(byteDistance(latch.Compose(PadInputState{}).analogButtonsR2, 128) <= 1, "R2 ramps until the mouse latch releases");

    configuration.bindings.push_back({SDL_SCANCODE_J, Pad::MouseButton::None, Pad::InputControl::Button, Pad::PadButton::R2, 0, 0, 0, Pad::InputMode::Turbo});
    const auto keyboardTrigger = [&](bool open) {
        Pad::KeyboardMouse input(configuration);
        input.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
        input.Advance(at(40));
        if (open) input.SetTitleReadsMouse(true, at(70));
        input.Advance(at(70));
        return input.Compose(PadInputState{}).analogButtonsR2;
    };
    check(keyboardTrigger(true) == keyboardTrigger(false), "a mouse handoff changes keyboard Turbo pressure");

    configuration.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::Left, Pad::InputControl::Button, Pad::PadButton::L2});
    const auto mixed = [&](bool handoff) {
        Pad::KeyboardMouse input(configuration);
        input.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
        input.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), start);
        input.Advance(at(40));
        if (handoff) input.SetTitleReadsMouse(true, at(70));
        else input.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, false), at(70));
        input.Advance(at(110));
        return input.Compose(PadInputState{});
    };
    const auto released = mixed(false);
    const auto transferred = mixed(true);
    check(byteDistance(transferred.analogButtonsL2, 77) <= 1, "the mouse trigger ramps down after handoff");
    check(transferred.analogButtonsR2 == released.analogButtonsR2, "handoff must not resample keyboard Turbo");
}

void testWheelPress() {
    const auto samples = Simulate(defaults(), {At(0.0, PadSimulation::WheelEvent(1))}, 1.0, 200.0);
    const auto up = static_cast<std::uint32_t>(Pad::PadButton::Up);
    check((samples[40].state.buttons & up) != 0, "wheel up presses Up");
    check((samples[120].state.buttons & up) == 0, "wheel press releases after its duration");
}


void testWheelTilt() {
    const auto left = static_cast<std::uint32_t>(Pad::PadButton::Left);
    const auto right = static_cast<std::uint32_t>(Pad::PadButton::Right);
    const auto up = static_cast<std::uint32_t>(Pad::PadButton::Up);
    const auto unbound = Simulate(defaults(), {At(0.0, PadSimulation::TiltEvent(1))}, 1.0, 40.0);
    check((unbound[20].state.buttons & (left | right | up)) == 0, "a wheel tilt presses nothing without a binding");
    auto configuration = defaults();
    configuration.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::None, Pad::InputControl::Button, Pad::PadButton::Left, 0, -1});
    configuration.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::None, Pad::InputControl::Button, Pad::PadButton::Right, 0, 1});
    const auto tilted = Simulate(configuration, {At(0.0, PadSimulation::TiltEvent(1)), At(40.0, PadSimulation::WheelEvent(1))}, 1.0, 200.0);
    check((tilted[20].state.buttons & right) != 0 && (tilted[20].state.buttons & (left | up)) == 0, "a right tilt presses only Right");
    check((tilted[60].state.buttons & (right | up)) == (right | up), "a vertical wheel step leaves the tilt held");
    check((tilted[100].state.buttons & right) == 0 && (tilted[100].state.buttons & up) != 0, "a tilt press releases after its duration");
    const auto reversed = Simulate(configuration, {At(0.0, PadSimulation::TiltEvent(1)), At(20.0, PadSimulation::TiltEvent(-1))}, 1.0, 60.0);
    check((reversed[40].state.buttons & left) != 0 && (reversed[40].state.buttons & right) == 0, "tilting the other way lets go of the first direction");
    const auto flipped = Simulate(configuration, {At(0.0, PadSimulation::TiltEvent(1, true))}, 1.0, 40.0);
    check((flipped[20].state.buttons & left) != 0 && (flipped[20].state.buttons & right) == 0, "a flipped wheel tilts the other way");
}

void testWheelFocusLoss() {
    const auto samples = Simulate(defaults(), {At(0.0, PadSimulation::WheelEvent(1)), At(10.0, KeyEvent(SDL_SCANCODE_W, true)), At(20.0, PadSimulation::FocusLostEvent())}, 1.0, 40.0);
    check(samples[15].state.sticks[1] == 0, "a held key tilts the stick");
    check(samples[30].state.sticks[1] == 128, "losing focus lets go of held keys");
    check((samples[30].state.buttons & static_cast<std::uint32_t>(Pad::PadButton::Up)) == 0, "losing focus lets go of the wheel press");
}

void testFocusLossReleasesMouse() {
    Pad::KeyboardMouse keyboardMouse(defaults());
    keyboardMouse.SetMouseMode(true);
    const auto requests = keyboardMouse.HandleEvent(PadSimulation::FocusLostEvent(), Pad::KeyboardMouse::Clock::now());
    check(requests.releaseMouse, "losing focus asks to release the captured mouse");
    keyboardMouse.SetMouseMode(false);
    check(!keyboardMouse.HandleEvent(PadSimulation::FocusLostEvent(), Pad::KeyboardMouse::Clock::now()).releaseMouse, "nothing to release without capture");
}

void testToggleLatch() {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    const auto square = static_cast<std::uint32_t>(Pad::PadButton::Square);
    Pad::ToggleLatch latch;
    check(!latch.Held(cross), "a new latch holds nothing");
    latch.Toggle(cross);
    check(latch.Held(cross), "the first toggle holds the button");
    latch.Toggle(cross);
    check(!latch.Held(cross), "the second toggle releases the button");
    latch.Toggle(cross);
    latch.Toggle(square);
    check(latch.Held(cross) && latch.Held(square), "each button keeps its own state");
    latch.Toggle(square);
    check(latch.Held(cross) && !latch.Held(square), "toggling one button leaves the other held");
    latch.Clear();
    check(!latch.Held(cross) && !latch.Held(square), "clearing releases every toggled button");
}

void testTurboBindings() {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    const auto start = Pad::KeyboardMouse::Clock::now();
    const auto turboKey = Pad::InputBinding{SDL_SCANCODE_J, Pad::MouseButton::None, Pad::InputControl::Button, Pad::PadButton::Cross, 0, 0, 0, Pad::InputMode::Turbo};
    auto turbo = defaults();
    turbo.bindings.push_back(turboKey);
    Pad::KeyboardMouse keyboardMouse(turbo);
    const auto buttonsAt = [&keyboardMouse](Pad::KeyboardMouse::Clock::time_point when) {
        keyboardMouse.Advance(when);
        return keyboardMouse.Compose(PadInputState{}).buttons;
    };

    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
    check((buttonsAt(start + std::chrono::milliseconds(10)) & cross) != 0, "a turbo key holds the button on in the first half of the period");
    check((buttonsAt(start + std::chrono::milliseconds(60)) & cross) == 0, "a turbo key lets the button off in the second half");
    check((buttonsAt(start + std::chrono::milliseconds(110)) & cross) != 0, "a turbo key pulses again at 10 Hz by default");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, false), start + std::chrono::milliseconds(120));
    check((buttonsAt(start + std::chrono::milliseconds(130)) & cross) == 0, "releasing a turbo key stops the pulse");

    auto slow = defaults();
    slow.settings.turboRateHz = 2;
    slow.bindings.push_back(turboKey);
    Pad::KeyboardMouse slowMouse(slow);
    slowMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
    slowMouse.Advance(start + std::chrono::milliseconds(200));
    check((slowMouse.Compose(PadInputState{}).buttons & cross) != 0, "TurboRateHz 2 keeps the button on for the first 250 ms");
    slowMouse.Advance(start + std::chrono::milliseconds(300));
    check((slowMouse.Compose(PadInputState{}).buttons & cross) == 0, "TurboRateHz 2 lets the button off for the next 250 ms");

    auto mixed = defaults();
    mixed.toggleButtons = cross;
    mixed.bindings.push_back(turboKey);
    Pad::KeyboardMouse mixedMouse(mixed);
    mixedMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
    mixedMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, false), start + std::chrono::milliseconds(10));
    mixedMouse.Advance(start + std::chrono::milliseconds(200));
    check((mixedMouse.Compose(PadInputState{}).buttons & cross) == 0, "a turbo key does not toggle the latch of a listed action");
}

void testTurboPhaseBoundaries() {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    const auto start = Pad::KeyboardMouse::Clock::now();
    const auto turboKey = Pad::InputBinding{SDL_SCANCODE_J, Pad::MouseButton::None, Pad::InputControl::Button, Pad::PadButton::Cross, 0, 0, 0, Pad::InputMode::Turbo};
    for (int rate = 1; rate <= Pad::MaxTurboRateHz; ++rate) {
        auto configuration = defaults();
        configuration.settings.turboRateHz = rate;
        configuration.bindings.push_back(turboKey);
        Pad::KeyboardMouse keyboardMouse(configuration);
        keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
        for (int elapsedMs = 0; elapsedMs <= 1000; ++elapsedMs) {
            keyboardMouse.Advance(start + std::chrono::milliseconds(elapsedMs));
            const auto phase = (elapsedMs * rate) % 1000;
            const bool expected = phase < 500;
            check(((keyboardMouse.Compose(PadInputState{}).buttons & cross) != 0) == expected,
                  "turbo phase follows integer cycle boundaries at every supported rate");
        }
    }

    auto configuration = defaults();
    configuration.bindings.push_back(turboKey);
    Pad::KeyboardMouse keyboardMouse(configuration);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, false), start + std::chrono::milliseconds(37));
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_J, true), start + std::chrono::milliseconds(37));
    keyboardMouse.Advance(start + std::chrono::milliseconds(38));
    check((keyboardMouse.Compose(PadInputState{}).buttons & cross) != 0, "re-pressing turbo restarts its phase in the on half");
    keyboardMouse.Advance(start + std::chrono::milliseconds(87));
    check((keyboardMouse.Compose(PadInputState{}).buttons & cross) == 0, "re-pressed turbo turns off at its restarted half-cycle boundary");
    keyboardMouse.HandleEvent(PadSimulation::FocusLostEvent(), start + std::chrono::milliseconds(90));
    keyboardMouse.Advance(start + std::chrono::milliseconds(100));
    check((keyboardMouse.Compose(PadInputState{}).buttons & cross) == 0, "focus loss stops a turbo pulse");
}

void testToggleActions() {
    const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
    const auto circle = static_cast<std::uint32_t>(Pad::PadButton::Circle);
    const auto square = static_cast<std::uint32_t>(Pad::PadButton::Square);
    const auto now = Pad::KeyboardMouse::Clock::now();
    auto toggled = defaults();
    toggled.toggleButtons = cross | square;
    Pad::KeyboardMouse keyboardMouse(toggled);
    const auto buttons = [&keyboardMouse]() { return keyboardMouse.Compose(PadInputState{}).buttons; };

    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, true), now);
    check((buttons() & cross) != 0, "the first press of a toggled key holds the button");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, false), now);
    check((buttons() & cross) != 0, "releasing a toggled key keeps the button held");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, true), now);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, false), now);
    check((buttons() & cross) == 0, "the next press releases the toggled button");

    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_RETURN, true), now);
    check((buttons() & cross) != 0, "another key bound to the same action toggles the same state");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_RETURN, false), now);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, true), now);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, false), now);
    check((buttons() & cross) == 0, "both keys of the action share one toggle");

    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_C, true), now);
    check((buttons() & circle) != 0, "an action that is not listed is held");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_C, false), now);
    check((buttons() & circle) == 0, "an action that is not listed releases on key up");

    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, false), now);
    check((buttons() & square) != 0, "a toggled mouse button latches the button");
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, false), now);
    check((buttons() & square) == 0, "the next mouse press releases it");

    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, true), now);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, false), now);
    keyboardMouse.HandleEvent(PadSimulation::FocusLostEvent(), now);
    check((buttons() & cross) == 0, "losing focus releases the toggled buttons");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, true), now);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_SPACE, false), now);
    check((buttons() & cross) != 0, "a toggle after focus loss starts from released");
    keyboardMouse.Replace(toggled);
    check((buttons() & cross) == 0, "replacing the configuration releases the toggled buttons");

    auto shared = defaults();
    shared.toggleButtons = square | cross;
    shared.bindings.push_back({SDL_SCANCODE_J, Pad::MouseButton::None, Pad::InputControl::Button, Pad::PadButton::Square});
    keyboardMouse.Replace(shared);
    const auto click = [&] {
        keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
        keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, false), now);
    };
    const auto key = [&](SDL_Scancode code) {
        keyboardMouse.HandleEvent(KeyEvent(code, true), now);
        keyboardMouse.HandleEvent(KeyEvent(code, false), now);
    };
    key(SDL_SCANCODE_SPACE);
    click();
    check(buttons() == (square | cross), "mouse and key latches start active");
    check(keyboardMouse.SetTitleReadsMouse(true, now) && buttons() == cross, "mouse handoff releases only the mouse-set latch");
    keyboardMouse.SetTitleReadsMouse(false, now);
    click();
    key(SDL_SCANCODE_J);
    check(buttons() == cross, "the keyboard can unlatch the mouse action");
    key(SDL_SCANCODE_J);
    check(!keyboardMouse.SetTitleReadsMouse(true, now) && buttons() == (square | cross), "a shared action latched by the keyboard survives mouse handoff");
    keyboardMouse.SetMouseMode(true);
    click();
    click();
    keyboardMouse.SetMouseMode(false);
    check(buttons() == cross, "leaving mouse mode releases a mouse-set toggle");
}

void testShake() {
    const auto samples = Simulate(defaults(), {At(0.0, KeyEvent(SDL_SCANCODE_X, true)), At(200.0, KeyEvent(SDL_SCANCODE_X, false))}, 10.0, 300.0);
    const auto& first = samples[1].state;
    const auto& second = samples[6].state;
    check(first.hasMotion && second.hasMotion, "a held shake key reports motion");
    check(first.gyroSource == PadGyroSource::Simulated && second.gyroSource == PadGyroSource::Simulated, "the shake replaces the controller's gyro");
    check(std::fabs(first.accel[0]) == Pad::ShakeAcceleration && second.accel[0] == -first.accel[0], "the shake acceleration flips every half period");
    check(second.gyro[2] == -first.gyro[2] && std::fabs(first.gyro[2]) == Pad::ShakeAngularVelocity, "the shake angular velocity flips with it");
    check(!samples[25].state.hasMotion && samples[25].state.accel == PadInputState{}.accel, "releasing the shake key stops the motion");
    Pad::KeyboardMouse keyboardMouse(defaults());
    const auto now = Pad::KeyboardMouse::Clock::now();
    keyboardMouse.Advance(now);
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_X, true), now);
    check(keyboardMouse.Advance(now + Pad::ShakeHalfPeriod), "a held shake key keeps the state changing");
}

void testToggleRequests() {
    Pad::KeyboardMouse keyboardMouse(defaults());
    const auto now = Pad::KeyboardMouse::Clock::now();
    check(keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, true), now).toggleMouse, "middle click asks to toggle the mouse");
    check(!keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, false), now).toggleMouse, "releasing it asks for nothing");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F7, true), now).toggleMouse, "F7 asks to toggle the mouse");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F7, false), now).toggleMouse, "releasing F7 asks for nothing");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F11, true), now).toggleFullscreen, "F11 asks to toggle fullscreen");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F2, true), now).toggleBorderless, "F2 asks to toggle borderless");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F2, false), now).toggleBorderless, "releasing F2 asks for nothing");
    const auto overlay = keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F10, true), now);
    check(overlay.togglePerformanceOverlay && !overlay.toggleFullscreen, "F10 asks to toggle the performance overlay");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F10, false), now).togglePerformanceOverlay, "releasing F10 asks for nothing");
    const auto screenshot = keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F12, true), now);
    check(screenshot.screenshot && !screenshot.toggleFullscreen && !screenshot.togglePerformanceOverlay, "F12 asks for a screenshot");
    auto repeated = KeyEvent(SDL_SCANCODE_F12, true);
    repeated.key.repeat = 1;
    check(!keyboardMouse.HandleEvent(repeated, now).screenshot, "a repeated F12 asks for nothing");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F12, false), now).screenshot, "releasing F12 asks for nothing");
}

void testMouseModeShortcut() {
    Pad::KeyboardMouse keyboardMouse(defaults());
    check(std::string_view(keyboardMouse.MouseModeShortcut(false)) == "F7", "the default hint names F7");
    auto custom = defaults();
    std::erase_if(custom.bindings, [](const Pad::InputBinding& binding) { return binding.control == Pad::InputControl::ToggleMouse; });
    custom.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::Middle, Pad::InputControl::ToggleMouse});
    keyboardMouse.Replace(custom);
    check(std::string_view(keyboardMouse.MouseModeShortcut(false)) == "Middle click", "a mouse-only binding names the button");
    check(std::string_view(keyboardMouse.MouseModeShortcut(true)).empty(), "a guest mouse hides the unavailable mouse binding");
    keyboardMouse.SetMouseMode(true);
    check(std::string_view(keyboardMouse.MouseModeShortcut(true)) == "Middle click", "the mouse binding can turn off active capture");
    custom.bindings.push_back({SDL_SCANCODE_F4, Pad::MouseButton::None, Pad::InputControl::ToggleMouse});
    keyboardMouse.Replace(custom);
    check(std::string_view(keyboardMouse.MouseModeShortcut(true)) == "F4", "a reloaded keyboard binding supplies the hint");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F4, true), Pad::KeyboardMouse::Clock::now()).toggleMouse, "the hint names the actual toggle key");
    custom.bindings.back().key = SDL_SCANCODE_KP_MULTIPLY;
    keyboardMouse.Replace(custom);
    check(std::string_view(keyboardMouse.MouseModeShortcut(true)) == "Keypad multiply", "a key outside the overlay font uses a readable label");
}

void testShowPadStatus() {
    const auto now = Pad::KeyboardMouse::Clock::now();
    Pad::KeyboardMouse keyboardMouse(defaults());
    const auto pressed = keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F9, true), now);
    check(pressed.showPadStatus, "F9 asks to show the pad status");
    check(!pressed.toggleFullscreen && !pressed.togglePerformanceOverlay && !pressed.screenshot && !pressed.toggleMouse, "F9 asks for more than the pad status");
    check(keyboardMouse.Compose(PadInputState{}).buttons == 0, "F9 presses a pad button");
    auto repeated = KeyEvent(SDL_SCANCODE_F9, true);
    repeated.key.repeat = 1;
    check(!keyboardMouse.HandleEvent(repeated, now).showPadStatus, "a repeated F9 asks again");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F9, false), now).showPadStatus, "releasing F9 asks for the pad status");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F9, true), now).showPadStatus, "pressing F9 again does not ask again");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F9, false), now);
    for (const auto key : {SDL_SCANCODE_F10, SDL_SCANCODE_F11, SDL_SCANCODE_F12, SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F6, SDL_SCANCODE_F5}) {
        check(!keyboardMouse.HandleEvent(KeyEvent(key, true), now).showPadStatus, "another function key asks for the pad status");
        keyboardMouse.HandleEvent(KeyEvent(key, false), now);
    }
    check(!keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, true), now).showPadStatus, "a mouse button asks for the pad status");
    auto moved = defaults();
    std::erase_if(moved.bindings, [](const Pad::InputBinding& binding) { return binding.control == Pad::InputControl::ShowPadStatus; });
    moved.bindings.push_back({SDL_SCANCODE_F4, Pad::MouseButton::None, Pad::InputControl::ShowPadStatus});
    Pad::KeyboardMouse rebound(moved);
    check(!rebound.HandleEvent(KeyEvent(SDL_SCANCODE_F9, true), now).showPadStatus, "the old key still asks after a rebind");
    check(rebound.HandleEvent(KeyEvent(SDL_SCANCODE_F4, true), now).showPadStatus, "the new key does not ask after a rebind");
    auto shared = defaults();
    shared.bindings.push_back({SDL_SCANCODE_F10, Pad::MouseButton::None, Pad::InputControl::ShowPadStatus});
    Pad::KeyboardMouse conflicting(shared);
    const auto both = conflicting.HandleEvent(KeyEvent(SDL_SCANCODE_F10, true), now);
    check(both.showPadStatus && both.togglePerformanceOverlay, "a key shared with the overlay does not do both");
}

void testVolumeUpRequest() {
    auto configuration = defaults();
    configuration.bindings.push_back(Pad::InputBinding{SDL_SCANCODE_F5, Pad::MouseButton::None, Pad::InputControl::VolumeUp});
    Pad::KeyboardMouse keyboardMouse(configuration);
    const auto now = Pad::KeyboardMouse::Clock::now();
    const auto down = keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F5, true), now);
    check(down.volumeUp && !down.toggleFullscreen && !down.togglePerformanceOverlay && !down.screenshot, "a bound key asks for volume up");
    auto repeated = KeyEvent(SDL_SCANCODE_F5, true);
    repeated.key.repeat = 1;
    check(!keyboardMouse.HandleEvent(repeated, now).volumeUp, "a repeated key asks for nothing");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F5, false), now).volumeUp, "releasing the key asks for nothing");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F5, true), now).volumeUp, "pressing it again asks again");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F5, false), now);
    const auto state = keyboardMouse.Compose(PadInputState{});
    check(state.buttons == PadInputState{}.buttons && state.sticks == PadInputState{}.sticks, "the key never reaches the title's pad state");
}

void testVolumeDownRequest() {
    auto configuration = defaults();
    configuration.bindings.push_back(Pad::InputBinding{SDL_SCANCODE_F6, Pad::MouseButton::None, Pad::InputControl::VolumeDown});
    Pad::KeyboardMouse keyboardMouse(configuration);
    const auto now = Pad::KeyboardMouse::Clock::now();
    const auto down = keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F6, true), now);
    check(down.volumeDown && !down.toggleFullscreen && !down.togglePerformanceOverlay && !down.screenshot, "a bound key asks for volume down");
    auto repeated = KeyEvent(SDL_SCANCODE_F6, true);
    repeated.key.repeat = 1;
    check(!keyboardMouse.HandleEvent(repeated, now).volumeDown, "a repeated key asks for nothing");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F6, false), now).volumeDown, "releasing the key asks for nothing");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F6, true), now).volumeDown, "pressing it again asks again");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F6, false), now);
    const auto state = keyboardMouse.Compose(PadInputState{});
    check(state.buttons == PadInputState{}.buttons && state.sticks == PadInputState{}.sticks, "the key never reaches the title's pad state");
}

void testToggleMuteRequest() {
    auto configuration = defaults();
    configuration.bindings.push_back(Pad::InputBinding{SDL_SCANCODE_F8, Pad::MouseButton::None, Pad::InputControl::ToggleMute});
    Pad::KeyboardMouse keyboardMouse(configuration);
    const auto now = Pad::KeyboardMouse::Clock::now();
    const auto down = keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F8, true), now);
    check(down.toggleMute && !down.toggleFullscreen && !down.togglePerformanceOverlay && !down.screenshot, "a bound key asks for toggle mute");
    auto repeated = KeyEvent(SDL_SCANCODE_F8, true);
    repeated.key.repeat = 1;
    check(!keyboardMouse.HandleEvent(repeated, now).toggleMute, "a repeated key asks for nothing");
    check(!keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F8, false), now).toggleMute, "releasing the key asks for nothing");
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F8, true), now).toggleMute, "pressing it again asks again");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F8, false), now);
    const auto state = keyboardMouse.Compose(PadInputState{});
    check(state.buttons == PadInputState{}.buttons && state.sticks == PadInputState{}.sticks, "the key never reaches the title's pad state");
}

void testVolumeDownDefaultKey() {
    Pad::KeyboardMouse keyboardMouse(defaults());
    const auto now = Pad::KeyboardMouse::Clock::now();
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F5, true), now).volumeDown, "F5 asks for VolumeDown with the built-in bindings");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F5, false), now);
    const auto state = keyboardMouse.Compose(PadInputState{});
    check(state.buttons == PadInputState{}.buttons && state.sticks == PadInputState{}.sticks, "F5 does not reach the title's pad state");
}

void testVolumeUpDefaultKey() {
    Pad::KeyboardMouse keyboardMouse(defaults());
    const auto now = Pad::KeyboardMouse::Clock::now();
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F6, true), now).volumeUp, "F6 asks for VolumeUp with the built-in bindings");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F6, false), now);
    const auto state = keyboardMouse.Compose(PadInputState{});
    check(state.buttons == PadInputState{}.buttons && state.sticks == PadInputState{}.sticks, "F6 does not reach the title's pad state");
}

void testToggleMuteDefaultKey() {
    Pad::KeyboardMouse keyboardMouse(defaults());
    const auto now = Pad::KeyboardMouse::Clock::now();
    check(keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F8, true), now).toggleMute, "F8 asks for ToggleMute with the built-in bindings");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_F8, false), now);
    const auto state = keyboardMouse.Compose(PadInputState{});
    check(state.buttons == PadInputState{}.buttons && state.sticks == PadInputState{}.sticks, "F8 does not reach the title's pad state");
}

void testDefaultL2() {
    const auto l2 = static_cast<std::uint32_t>(Pad::PadButton::L2);
    const auto r2 = static_cast<std::uint32_t>(Pad::PadButton::R2);
    const auto now = Pad::KeyboardMouse::Clock::now();
    for (const auto& [name, press, release] : {
             std::tuple{"R", KeyEvent(SDL_SCANCODE_R, true), KeyEvent(SDL_SCANCODE_R, false)},
             std::tuple{"mouse button 4", PadSimulation::ButtonEvent(SDL_BUTTON_X1, true), PadSimulation::ButtonEvent(SDL_BUTTON_X1, false)}}) {
        Pad::KeyboardMouse keyboardMouse(defaults());
        keyboardMouse.HandleEvent(press, now);
        const auto held = keyboardMouse.Compose(PadInputState{});
        check((held.buttons & l2) != 0 && held.analogButtonsL2 == 255, std::string(name) + " presses L2 fully");
        check((held.buttons & r2) == 0 && held.analogButtonsR2 == 0, std::string(name) + " leaves R2 alone");
        keyboardMouse.HandleEvent(release, now);
        const auto released = keyboardMouse.Compose(PadInputState{});
        check((released.buttons & l2) == 0 && released.analogButtonsL2 == 0, std::string(name) + " released lets go of L2");
    }
}

void testTitleReadsMouse() {
    const auto square = static_cast<std::uint32_t>(Pad::PadButton::Square);
    const auto r2 = static_cast<std::uint32_t>(Pad::PadButton::R2);
    const auto up = static_cast<std::uint32_t>(Pad::PadButton::Up);
    const auto down = static_cast<std::uint32_t>(Pad::PadButton::Down);
    const auto wheelDirections = up | down;
    auto now = Pad::KeyboardMouse::Clock::now();
    {
        auto config = defaults();
        config.bindings.push_back({SDL_SCANCODE_UNKNOWN, Pad::MouseButton::Left, Pad::InputControl::Button, Pad::PadButton::Cross, 0, 0, 0, Pad::InputMode::Turbo});
        const auto cross = static_cast<std::uint32_t>(Pad::PadButton::Cross);
        Pad::KeyboardMouse held(config);
        held.SetViewport(960, 540);
        held.SetMouseTouchpad(true);
        held.HandleEvent(KeyEvent(SDL_SCANCODE_W, true), now);
        held.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
        held.HandleEvent(PadSimulation::WheelEvent(1), now);
        const auto before = held.Compose(PadInputState{});
        check((before.buttons & (square | cross | up)) == (square | cross | up) && before.touch[0].active, "mouse bindings were not active before the title opened the mouse");
        check(held.SetTitleReadsMouse(true, now), "the mouse release was not reported to the pad");
        check(!held.SetTitleReadsMouse(true, now), "a repeated open poll reported another mouse release");
        const auto opened = held.Compose(PadInputState{});
        check((opened.buttons & (square | cross | up)) == 0 && !opened.touch[0].active, "opening the mouse left the pad holding mouse bindings");
        check(opened.sticks[1] == 0, "opening the mouse released a held keyboard binding");
        held.Advance(now + std::chrono::seconds(1));
        check((held.Compose(PadInputState{}).buttons & cross) == 0, "a mouse Turbo binding resumed after the title opened the mouse");
    }
    Pad::KeyboardMouse keyboardMouse(defaults());
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & square) != 0, "a left click presses Square while the title does not read the mouse");
    keyboardMouse.SetTitleReadsMouse(true, now);
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, false), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & square) == 0, "releasing a button pressed before the title read the mouse left Square held");
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_RIGHT, true), now);
    const auto clicked = keyboardMouse.Compose(PadInputState{});
    check((clicked.buttons & (square | r2)) == 0 && clicked.analogButtonsR2 == 0, "a click while the title reads the mouse pressed a pad button");
    keyboardMouse.HandleEvent(PadSimulation::WheelEvent(1), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & wheelDirections) == 0, "wheel up pressed a pad direction while the title reads the mouse");
    keyboardMouse.HandleEvent(PadSimulation::WheelEvent(-1), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & wheelDirections) == 0, "wheel down pressed a pad direction while the title reads the mouse");
    check(!keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, true), now).toggleMouse, "a middle click while the title reads the mouse asked to toggle mouse mode");
    keyboardMouse.HandleEvent(KeyEvent(SDL_SCANCODE_W, true), now);
    check(keyboardMouse.Compose(PadInputState{}).sticks[1] == 0, "keys stopped reaching the pad while the title reads the mouse");
    keyboardMouse.SetMouseMode(true);
    keyboardMouse.Advance(now);
    for (int step = 1; step <= 40; ++step) {
        now += std::chrono::milliseconds(8);
        keyboardMouse.HandleEvent(PadSimulation::MotionEvent(200, 0), now);
        keyboardMouse.Advance(now);
    }
    check(keyboardMouse.Compose(PadInputState{}).sticks[2] > 128, "motion in mouse mode did not tilt the right stick while the title reads the mouse");
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & square) != 0, "a left click in mouse mode did not press Square while the title reads the mouse");
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, false), now);
    keyboardMouse.HandleEvent(PadSimulation::WheelEvent(-1), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & down) != 0, "wheel down in mouse mode did not press Down while the title reads the mouse");
    check(keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, true), now).toggleMouse, "a middle click in mouse mode did not ask to leave mouse mode while the title reads the mouse");
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_MIDDLE, false), now);
    keyboardMouse.HandleEvent(PadSimulation::ButtonEvent(SDL_BUTTON_LEFT, true), now);
    keyboardMouse.SetMouseMode(false);
    const auto handedOff = keyboardMouse.Compose(PadInputState{});
    check((handedOff.buttons & square) == 0, "returning mouse control to the title left a pad button held");
    check((handedOff.buttons & wheelDirections) == 0, "returning mouse control to the title left a wheel pulse active");
    check(handedOff.sticks[1] == 0, "returning mouse control to the title released the held keyboard stick binding");
    keyboardMouse.SetTitleReadsMouse(false, now);
    keyboardMouse.SetMouseMode(true);
    keyboardMouse.HandleEvent(PadSimulation::WheelEvent(1), now);
    check((keyboardMouse.Compose(PadInputState{}).buttons & up) != 0, "wheel bindings did not resume after the title stopped reading the mouse");
    for (int step = 1; step <= 40; ++step) {
        now += std::chrono::milliseconds(8);
        keyboardMouse.HandleEvent(PadSimulation::MotionEvent(200, 0), now);
        keyboardMouse.Advance(now);
    }
    check(keyboardMouse.Compose(PadInputState{}).sticks[2] > 128, "motion in mouse mode no longer tilts the stick once the title stops reading the mouse");
}

void testMouseStickTarget() {
    auto configuration = defaults();
    check(configuration.settings.mouseControlsRightStick, "mouse must target right stick by default");
    const auto now = Pad::KeyboardMouse::Clock::now();
    PadInputState controller{};
    controller.sticks = {40, 75, 60, 90};
    Pad::KeyboardMouse keyboardMouseRight(configuration);
    keyboardMouseRight.SetMouseMode(true);
    keyboardMouseRight.Advance(now);
    keyboardMouseRight.HandleEvent(PadSimulation::MotionEvent(100, 50), now);
    keyboardMouseRight.Advance(now + std::chrono::milliseconds(10));
    const auto stateRight = keyboardMouseRight.Compose(controller);
    check(stateRight.sticks[0] == 40, "mouse must preserve left stick X when targeting right stick");
    check(stateRight.sticks[1] == 75, "mouse must preserve left stick Y when targeting right stick");
    check(stateRight.sticks[2] > 128, "mouse must tilt right stick X when targeting right stick");
    check(stateRight.sticks[3] > 128, "mouse must tilt right stick Y when targeting right stick");
    configuration.settings.mouseControlsRightStick = false;
    Pad::KeyboardMouse keyboardMouseLeft(configuration);
    keyboardMouseLeft.SetMouseMode(true);
    keyboardMouseLeft.Advance(now);
    keyboardMouseLeft.HandleEvent(PadSimulation::MotionEvent(100, 50), now);
    keyboardMouseLeft.Advance(now + std::chrono::milliseconds(10));
    const auto stateLeft = keyboardMouseLeft.Compose(controller);
    check(stateLeft.sticks[0] > 128, "mouse must tilt left stick X when targeting left stick");
    check(stateLeft.sticks[1] > 128, "mouse must tilt left stick Y when targeting left stick");
    check(stateLeft.sticks[2] == 60, "mouse must preserve right stick X when targeting left stick");
    check(stateLeft.sticks[3] == 90, "mouse must preserve right stick Y when targeting left stick");
}

void testRestingMouseKeepsControllerStick() {
    const auto now = Pad::KeyboardMouse::Clock::now();
    PadInputState controller{};
    controller.sticks = {40, 75, 255, 0};
    for (const bool right : {true, false}) {
        auto configuration = defaults();
        configuration.settings.mouseControlsRightStick = right;
        const std::size_t offset = right ? 2 : 0;
        Pad::KeyboardMouse keyboardMouse(configuration);
        keyboardMouse.SetMouseMode(true);
        keyboardMouse.Advance(now);
        keyboardMouse.Advance(now + std::chrono::milliseconds(10));
        const auto resting = keyboardMouse.Compose(controller);
        check(resting.sticks == controller.sticks, "a resting mouse in mouse mode must keep the controller sticks");
        keyboardMouse.HandleEvent(PadSimulation::MotionEvent(-100, 50), now + std::chrono::milliseconds(10));
        keyboardMouse.Advance(now + std::chrono::milliseconds(20));
        const auto moving = keyboardMouse.Compose(controller);
        check(moving.sticks[offset] < 128 && moving.sticks[offset + 1] > 128, "a moving mouse must drive its target stick");
        check(moving.sticks[2 - offset] == controller.sticks[2 - offset] && moving.sticks[3 - offset] == controller.sticks[3 - offset],
            "a moving mouse must keep the other controller stick");
    }
}

void testPadChordRequests() {
    auto configuration = defaults();
    configuration.bindings.push_back(Pad::InputBinding{SDL_SCANCODE_UNKNOWN, Pad::MouseButton::None, Pad::InputControl::Screenshot, Pad::PadButton::None, 0, 0,
        static_cast<std::uint32_t>(Pad::PadButton::Options) | static_cast<std::uint32_t>(Pad::PadButton::R1)});
    Pad::KeyboardMouse keyboardMouse(configuration);
    const auto options = static_cast<std::uint32_t>(Pad::PadButton::Options);
    const auto r1 = static_cast<std::uint32_t>(Pad::PadButton::R1);
    check(!keyboardMouse.PadChordRequests(options).screenshot, "one button of a chord does not fire it");
    check(keyboardMouse.PadChordRequests(options | r1).screenshot, "the full chord fires once it is held");
    check(!keyboardMouse.PadChordRequests(options | r1).screenshot, "a held chord does not fire again");
    check(!keyboardMouse.PadChordRequests(0).screenshot, "releasing the chord does not fire");
    check(keyboardMouse.PadChordRequests(options | r1 | static_cast<std::uint32_t>(Pad::PadButton::Cross)).screenshot, "extra buttons do not block a chord");
}

}

void testMouseTouchpad() {
    Pad::KeyboardMouse keyboard(defaults());
    keyboard.SetViewport(960, 540);
    const PadInputState idle{};
    auto press = [&](int x, int y, Uint8 button, Uint32 type, std::chrono::steady_clock::time_point now) {
        SDL_Event event{};
        event.type = type;
        event.button.button = button;
        event.button.x = x;
        event.button.y = y;
        keyboard.HandleEvent(event, now);
    };
    auto move = [&](int x, int y, std::chrono::steady_clock::time_point now) {
        SDL_Event event{};
        event.type = SDL_MOUSEMOTION;
        event.motion.x = x;
        event.motion.y = y;
        keyboard.HandleEvent(event, now);
    };
    const auto now = std::chrono::steady_clock::now();
    keyboard.SetMouseTouchpad(false);
    press(480, 270, SDL_BUTTON_LEFT, SDL_MOUSEBUTTONDOWN, now);
    check(!keyboard.Compose(idle).touch[0].active, "the mouse does not touch the pad unless the touchpad option is on");
    press(480, 270, SDL_BUTTON_LEFT, SDL_MOUSEBUTTONUP, now);
    keyboard.SetMouseTouchpad(true);
    press(480, 270, SDL_BUTTON_LEFT, SDL_MOUSEBUTTONDOWN, now);
    const auto pressed = keyboard.Compose(idle).touch[0];
    check(pressed.active && pressed.x == 960 && pressed.y == 540, "a left press at the middle of a 960x540 window touches the middle of the pad");
    move(0, 0, now);
    const auto dragged = keyboard.Compose(idle).touch[0];
    check(dragged.active && dragged.x == 0 && dragged.y == 0, "a drag moves the touch point with the cursor");
    press(5000, -10, SDL_BUTTON_LEFT, SDL_MOUSEBUTTONDOWN, now);
    const auto clamped = keyboard.Compose(idle).touch[0];
    check(clamped.active && clamped.x == 1918 && clamped.y == 0, "a press outside the window is clamped to the pad edge");
    press(5000, -10, SDL_BUTTON_LEFT, SDL_MOUSEBUTTONUP, now);
    check(!keyboard.Compose(idle).touch[0].active, "releasing the left button lifts the touch point");
    press(480, 270, SDL_BUTTON_LEFT, SDL_MOUSEBUTTONDOWN, now);
    SDL_Event lost{};
    lost.type = SDL_WINDOWEVENT;
    lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    keyboard.HandleEvent(lost, now);
    check(!keyboard.Compose(idle).touch[0].active, "losing the window focus lifts a touch point the mouse holds");
}

void testMouseTouchpadDragAdvances() {
    Pad::KeyboardMouse keyboard(defaults());
    keyboard.SetViewport(960, 540);
    keyboard.SetMouseTouchpad(true);
    const PadInputState idle{};
    const auto start = Pad::KeyboardMouse::Clock::now();
    const auto at = [&](int ms) { return start + std::chrono::milliseconds(ms); };
    auto button = [&](Uint32 type, int x, int y, int ms) {
        SDL_Event event{};
        event.type = type;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.x = x;
        event.button.y = y;
        keyboard.HandleEvent(event, at(ms));
    };
    auto move = [&](int x, int y, int ms) {
        SDL_Event event{};
        event.type = SDL_MOUSEMOTION;
        event.motion.x = x;
        event.motion.y = y;
        event.motion.xrel = 1;
        keyboard.HandleEvent(event, at(ms));
    };
    keyboard.Advance(at(0));
    move(100, 100, 1);
    check(!keyboard.Advance(at(10)), "a cursor moved without a press asks for no new state");
    button(SDL_MOUSEBUTTONDOWN, 480, 270, 11);
    check(keyboard.Advance(at(20)), "a press that touches the pad asks for a new state");
    check(!keyboard.Advance(at(30)), "a touch that stays still asks for no new state");
    const std::uint16_t expected[] = {1080, 1200, 1320, 1440};
    for (int step = 0; step < 4; ++step) {
        move(540 + step * 60, 270, 31 + step * 10);
        check(keyboard.Advance(at(40 + step * 10)), "each frame of a drag asks for a new state");
        const auto point = keyboard.Compose(idle).touch[0];
        check(point.active && point.x == expected[step] && point.y == 540, "each frame of a drag gives the cursor's place on the pad");
    }
    move(720, 270, 71);
    check(!keyboard.Advance(at(80)), "motion that keeps the touch point in place asks for no new state");
    button(SDL_MOUSEBUTTONUP, 720, 270, 81);
    check(keyboard.Advance(at(90)), "lifting the touch asks for a new state");
    check(!keyboard.Compose(idle).touch[0].active, "the lifted touch is gone");
    move(10, 10, 91);
    check(!keyboard.Advance(at(100)), "a cursor moved after the lift asks for no new state");
    button(SDL_MOUSEBUTTONDOWN, 0, 0, 101);
    keyboard.Advance(at(110));
    keyboard.HandleEvent(PadSimulation::FocusLostEvent(), at(111));
    check(keyboard.Advance(at(120)), "a touch lifted by a focus loss asks for a new state");
    keyboard.SetMouseTouchpad(false);
    button(SDL_MOUSEBUTTONDOWN, 480, 270, 121);
    move(600, 300, 122);
    check(!keyboard.Advance(at(130)), "with the touchpad option off a drag asks for no new state");
}

void testMouseGyro() {
    Pad::KeyboardMouse keyboard(defaults());
    const auto start = std::chrono::steady_clock::now();
    const auto near = [](double value, double expected) { return std::abs(value - expected) < 1e-4; };
    keyboard.SetMouseGyro(true);
    keyboard.SetMouseMode(true);
    keyboard.Advance(start);
    SDL_Event motion{};
    motion.type = SDL_MOUSEMOTION;
    const auto drag = [&](int right, int down, int ms, const PadInputState& controller) {
        motion.motion.xrel = right;
        motion.motion.yrel = down;
        keyboard.HandleEvent(motion, start);
        keyboard.Advance(start + std::chrono::milliseconds(ms));
        return keyboard.Compose(controller);
    };
    const auto turned = [&](const PadInputState& state, double pitch, double yaw, double roll) {
        return state.hasMotion && near(state.gyro[0], pitch) && near(state.gyro[1], yaw) && near(state.gyro[2], roll);
    };
    check(turned(drag(10, 0, 10, PadInputState{}), 0.0, -1.0, 0.0), "a drag to the right turns the pad right about its y axis");
    check(turned(drag(0, -10, 20, PadInputState{}), 1.0, 0.0, 0.0), "a drag up tilts the pad up about its x axis");
    check(turned(drag(10, -5, 30, PadInputState{}), 0.5, -1.0, 0.0), "a mouse drag in mouse mode turns the gyro by counts per second");
    PadInputState controller;
    controller.hasMotion = true;
    controller.gyro = {0.25f, -0.5f, 0.75f};
    check(keyboard.Compose(PadInputState{}).gyroSource == PadGyroSource::Simulated, "a mouse drag without controller motion is all simulated");
    const auto added = drag(10, -5, 40, controller);
    check(turned(added, 0.75, -1.5, 0.75), "a mouse drag adds to the controller's own rotation about the same axes");
    check(added.gyroSource == PadGyroSource::ControllerAndSimulated, "a mouse drag keeps the controller's share of the gyro");
    PadInputState shaken = controller;
    shaken.gyroSource = PadGyroSource::Simulated;
    check(keyboard.Compose(shaken).gyroSource == PadGyroSource::Simulated, "a mouse drag over simulated motion stays all simulated");
    keyboard.Advance(start + std::chrono::milliseconds(50));
    check(!keyboard.Compose(PadInputState{}).hasMotion, "a still mouse leaves the gyro idle");
    keyboard.SetMouseGyro(false);
    keyboard.HandleEvent(motion, start);
    keyboard.Advance(start + std::chrono::milliseconds(60));
    check(!keyboard.Compose(PadInputState{}).hasMotion, "the gyro option off leaves the mouse off the gyro");

    motion.motion.xrel = 10;
    motion.motion.yrel = 0;
    Pad::KeyboardMouse pending(defaults());
    pending.SetMouseGyro(true);
    pending.SetMouseMode(true);
    pending.Advance(start);
    pending.HandleEvent(motion, start + std::chrono::milliseconds(1));
    pending.SetMouseMode(false);
    pending.SetMouseMode(true);
    check(!pending.Compose(PadInputState{}).hasMotion, "leaving capture discards pending mouse gyro counts");
    PadInputState physical;
    physical.hasMotion = true;
    physical.gyro = {0.25f, -0.5f, 0.75f};
    const auto handedBack = pending.Compose(physical);
    check(handedBack.hasMotion && handedBack.gyroSource == PadGyroSource::Controller && handedBack.gyro == physical.gyro, "discarding mouse motion leaves physical controller gyro data unchanged");

    Pad::KeyboardMouse sampled(defaults());
    sampled.SetMouseGyro(true);
    sampled.SetMouseMode(true);
    sampled.Advance(start);
    sampled.HandleEvent(motion, start);
    sampled.Advance(start + std::chrono::milliseconds(10));
    check(turned(sampled.Compose(PadInputState{}), 0.0, -1.0, 0.0), "a sampled mouse rate is active before capture ends");
    sampled.SetMouseMode(false);
    sampled.SetMouseMode(true);
    check(!sampled.Compose(PadInputState{}).hasMotion, "leaving capture discards the previously sampled mouse gyro rate");
    sampled.HandleEvent(motion, start + std::chrono::milliseconds(10));
    sampled.Advance(start + std::chrono::milliseconds(20));
    check(turned(sampled.Compose(PadInputState{}), 0.0, -1.0, 0.0), "fresh mouse counts contribute again after recapture");

    sampled.HandleEvent(PadSimulation::FocusLostEvent(), start + std::chrono::milliseconds(21));
    check(!sampled.Compose(PadInputState{}).hasMotion, "focus loss discards the sampled mouse gyro rate");
    sampled.HandleEvent(motion, start + std::chrono::milliseconds(21));
    sampled.Advance(start + std::chrono::milliseconds(30));
    check(turned(sampled.Compose(PadInputState{}), 0.0, -1.0, 0.0), "fresh motion after focus loss is measured from the next sample interval");
}

int main() {
    try {
        const std::pair<const char*, std::function<void()>> tests[] = {
            {"centered without motion", testCenteredWithoutMotion},
            {"deflection curve", testDeflectionCurve},
            {"deadzone offset", testDeadzoneOffset},
            {"decay", testDecay},
            {"max speed clamp", testMaxSpeedClamp},
            {"smoothing", testSmoothing},
            {"slow reporting mouse", testSlowReportingMouse},
            {"report rate smoothing", testReportRateSmoothing},
            {"poll rate independence", testPollRateIndependence},
            {"vertical scale", testVerticalScale},
            {"mouse touchpad", testMouseTouchpad},
            {"mouse touchpad drag advances", testMouseTouchpadDragAdvances},
            {"mouse gyro", testMouseGyro},
            {"mouse mode off", testMouseModeOff},
            {"keyboard sticks unchanged", testKeyboardSticksUnchanged},
            {"stick modifier", testStickModifier},
            {"keyboard ramp", testKeyboardRamp},
            {"trigger ramp", testTriggerRamp},
            {"ramp keeps advance reporting", testRampKeepsAdvanceReporting},
            {"mouse stick handoff", testMouseStickHandoff},
            {"mouse trigger handoff", testMouseTriggerHandoff},
            {"wheel press", testWheelPress},
            {"wheel tilt", testWheelTilt},
            {"wheel and keys on focus loss", testWheelFocusLoss},
            {"focus loss releases the mouse", testFocusLossReleasesMouse},
            {"toggle latch", testToggleLatch},
            {"toggle actions", testToggleActions},
            {"turbo bindings", testTurboBindings},
            {"turbo phase boundaries", testTurboPhaseBoundaries},
            {"shake", testShake},
            {"toggle requests", testToggleRequests},
            {"mouse mode shortcut", testMouseModeShortcut},
            {"show pad status", testShowPadStatus},
            {"volume up request", testVolumeUpRequest},
            {"volume down request", testVolumeDownRequest},
            {"toggle mute request", testToggleMuteRequest},
            {"VolumeDown default key", testVolumeDownDefaultKey},
            {"VolumeUp default key", testVolumeUpDefaultKey},
            {"ToggleMute default key", testToggleMuteDefaultKey},
            {"default L2", testDefaultL2},
            {"title reads the mouse", testTitleReadsMouse},
            {"mouse stick target", testMouseStickTarget},
            {"resting mouse keeps controller stick", testRestingMouseKeepsControllerStick},
            {"pad chord requests", testPadChordRequests}
        };
        for (const auto& [name, test] : tests) {
            test();
            std::printf("pad_keyboard_mouse: %s passed\n", name);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "pad_keyboard_mouse: %s\n", error.what());
        return 1;
    }
    return 0;
}
