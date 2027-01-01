#include "prx/libScePad/include/PadState.hpp"
#include "prx/libScePad/include/PadAudioHapticQueue.hpp"
#include "prx/libScePad/include/PadGyroBias.hpp"
#include "prx/libScePad/include/PadHapticBuffer.hpp"
#include "prx/libScePad/include/PadRumbleIntensity.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/InputCommandFile.hpp"
#include "prx/libScePad/include/PadRecording.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <cstdio>
#include <memory>
#include <utility>
#include "prx/libScePad/include/InputScript.hpp"

namespace {
    struct Quat { float w = 1.0f, x = 0.0f, y = 0.0f, z = 0.0f; };
    constexpr std::uint64_t kLatchExpiry = 100000;
    constexpr std::uint64_t kLatchExpiryLimit = 500000;
    constexpr std::uint32_t kInterceptedButton = 0x80000000;
    std::uint64_t scriptTimestamp = 0;
    std::uint32_t injectedHeldThroughCapture = 0;
    std::uint64_t injectedHeldAt = 0;
    std::uint32_t pendingCapture = 0;
    std::mutex hapticMutex;
    std::condition_variable hapticReady;
    PadHapticBuffer haptics;
    std::atomic<bool> hapticStreamOpen{false};
    std::atomic<std::uint64_t> clockAdvance{0};

    std::uint64_t PadTime() { return sceKernelGetProcessTime() + clockAdvance.load(std::memory_order_relaxed); }

    struct QueuedInput {
        PadInputState input;
        std::uint64_t timestamp = 0;
        bool passed = false;
        bool motionRead = false;
    };
    constexpr std::size_t kQueueCapacity = 64;

    struct PadSlot {
        PadInputState state;
        PadOutputState output;
        std::array<std::uint8_t, 2> liveTriggerEffects{};
        std::array<std::uint8_t, 2> liveTriggerStatuses{};
        bool liveTriggerStatusValid = false;
        std::deque<QueuedInput> queue;
        PadInputState queueBase;
        bool queueBaseRead = true;
        bool queueBaseMotionRead = false;
        Quat orientation;
        std::uint64_t lastFuseTime = 0;
        bool tiltCorrection = false;
        bool angularVelocityDeadband = false;
        std::uint8_t nextTouchId = 0;
        PadGyroBias gyroBias;
        std::array<float, 3> appliedGyroBias{};
        bool gyroBiasCorrection = true;
        std::chrono::steady_clock::time_point audioHapticEnd{};
        std::array<std::uint8_t, 2> audioHapticRumble{};
        PadAudioHapticQueue legacyHaptics;
        std::uint64_t timestamp = 0;
        std::uint64_t lastInputAt = 0;
        bool injectedActive = false;
        std::uint32_t pressedSinceRead = 0;
        std::uint8_t pressedAnalogL2 = 0;
        std::uint8_t pressedAnalogR2 = 0;
        std::array<std::uint64_t, 32> pressedAt{};
        std::array<PadTouchPoint, 2> pressedTouch{};
        bool pressedTouchKey = false;
        std::optional<std::uint64_t> pressedClickAt;
        std::uint64_t lastReadAt = 0;
        std::uint64_t readInterval = 0;
        bool connected = false;
        bool usb = false;
        bool newConnection = true;
        std::uint8_t connectedCount = 0;
    };

    bool PlayerInput(const PadInputState& input) {
        constexpr int deadZone = 13;
        return input.buttons != 0 || input.analogButtonsL2 != 0 || input.analogButtonsR2 != 0 || input.touchLeft || input.touchRight ||
            input.touch[0].active || input.touch[1].active ||
            std::any_of(input.sticks.begin(), input.sticks.end(), [](std::uint8_t axis) { return std::abs(axis - 128) > deadZone; });
    }

    std::mutex stateMutex;
    std::array<std::atomic_bool, PAD_MAX_CONTROLLERS> opened{};
    std::array<PadSlot, PAD_MAX_CONTROLLERS> slots = [] {
        std::array<PadSlot, PAD_MAX_CONTROLLERS> initialSlots{};
        initialSlots[0].connected = true;
        return initialSlots;
    }();
    std::exception_ptr failure;
    std::atomic<bool> initialized{false};
    Pad::InputScript* Script();
    constexpr float kAngularVelocityDeadband = 0.017453292f;

    bool RefreshAudioHaptics(PadSlot& slot) {
        if (std::chrono::steady_clock::now() >= slot.audioHapticEnd) slot.audioHapticRumble = {};
        const auto legacy = slot.legacyHaptics.Read(sceKernelGetProcessTime());
        const auto large = std::max(slot.audioHapticRumble[0], legacy[0]);
        const auto small = std::max(slot.audioHapticRumble[1], legacy[1]);
        if (slot.output.audioVibrationLarge == large && slot.output.audioVibrationSmall == small) return false;
        slot.output.audioVibrationLarge = large;
        slot.output.audioVibrationSmall = small;
        return true;
    }

    void normalize(Quat& q) {
        const float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        if (n < 1e-6f) { q = Quat{}; return; }
        q.w /= n; q.x /= n; q.y /= n; q.z /= n;
    }

    void turn(Quat& q, float w, float x, float y, float z) {
        const Quat from = q;
        q.w = from.w * w - from.x * x - from.y * y - from.z * z;
        q.x = from.x * w + from.w * x + from.y * z - from.z * y;
        q.y = from.y * w + from.w * y - from.x * z + from.z * x;
        q.z = from.z * w + from.w * z + from.x * y - from.y * x;
        normalize(q);
    }

    void correctTilt(Quat& q, float dt, const std::array<float, 3>& accel) {
        constexpr float kGravity = 9.80665f;
        constexpr float kRestingRange = 0.08f * kGravity;
        constexpr float kSmallestSine = 0.01f;
        constexpr float kReportTime = 0.004f;
        constexpr float kLeftPerReport = 0.98f;
        const float force = std::sqrt(accel[0] * accel[0] + accel[1] * accel[1] + accel[2] * accel[2]);
        if (std::fabs(force - kGravity) >= kRestingRange) return;
        const float ax = accel[0] / force, ay = accel[1] / force, az = accel[2] / force;
        const float ux = 2.0f * (q.x * q.y + q.w * q.z);
        const float uy = q.w * q.w - q.x * q.x + q.y * q.y - q.z * q.z;
        const float uz = 2.0f * (q.y * q.z - q.w * q.x);
        const float x = ay * uz - az * uy;
        const float y = az * ux - ax * uz;
        const float z = ax * uy - ay * ux;
        const float sine = std::sqrt(x * x + y * y + z * z);
        if (sine <= kSmallestSine) return;
        const float error = std::atan2(sine, ax * ux + ay * uy + az * uz);
        const float half = 0.5f * error * (1.0f - std::pow(kLeftPerReport, dt / kReportTime));
        const float scale = std::sin(half) / sine;
        turn(q, std::cos(half), x * scale, y * scale, z * scale);
    }

    void fuse(PadSlot& slot, float dt, const std::array<float, 3>& accel, const std::array<float, 3>& gyro) {
        turn(slot.orientation, 1.0f, 0.5f * gyro[0] * dt, 0.5f * gyro[1] * dt, 0.5f * gyro[2] * dt);
        if (slot.tiltCorrection) correctTilt(slot.orientation, dt, accel);
    }

    void encodeZones(std::uint8_t* dst, std::uint8_t mode, const std::uint8_t* strengths, int count, std::uint8_t frequency) {
        std::uint16_t zones = 0;
        std::uint32_t packed = 0;
        for (int i = 0; i < count && i < 10; ++i) {
            const std::uint8_t s = strengths[i];
            if (s == 0 || s > 8) continue;
            zones |= static_cast<std::uint16_t>(1u << i);
            packed |= static_cast<std::uint32_t>(s - 1) << (i * 3);
        }
        if (zones == 0 || (mode == 0x26 && frequency == 0)) { dst[0] = 0x05; return; }
        dst[0] = mode;
        dst[1] = static_cast<std::uint8_t>(zones & 0xFF);
        dst[2] = static_cast<std::uint8_t>(zones >> 8);
        std::memcpy(dst + 3, &packed, 4);
        dst[9] = frequency;
    }

    std::uint8_t maxOf(const std::uint8_t* v, int n) {
        std::uint8_t m = 0;
        for (int i = 0; i < n; ++i) m = std::max(m, v[i]);
        return m;
    }

    std::uint8_t scaleStrength(std::uint8_t s) {
        return s == 0 ? 0 : static_cast<std::uint8_t>(std::min(255, 32 * std::min<int>(s, 8)));
    }

    std::int32_t triggerState(std::uint8_t effect, std::uint8_t status) {
        switch (effect) {
            case 1:
            case 4:
                return status == 0 ? 1 : status == 1 ? 2 : 0;
            case 2:
                return status == 0 ? 3 : status == 1 ? 4 : status == 2 ? 5 : 0;
            case 3:
                return status == 0 ? 6 : status == 1 ? 7 : 0;
            default:
                return 0;
        }
    }
}

void Pad::Initialize() {
    std::lock_guard lock(stateMutex);
    if (failure) std::rethrow_exception(failure);
    Script();
    if (!initialized.load(std::memory_order_relaxed)) {
        const std::uint64_t now = PadTime();
        for (std::size_t i = 0; i < slots.size(); ++i) {
            slots[i].timestamp = now;
            slots[i].lastFuseTime = now;
            slots[i].queue.clear();
            slots[i].queueBase = slots[i].state;
            slots[i].pressedSinceRead = 0;
            slots[i].pressedClickAt.reset();
            slots[i].lastReadAt = 0;
            slots[i].readInterval = 0;
        }
    }
    for (auto& slot : slots) {
        slot.liveTriggerEffects.fill(0);
        slot.liveTriggerStatuses.fill(0);
        slot.liveTriggerStatusValid = false;
    }
    initialized.store(true, std::memory_order_release);
}

bool Pad::IsInitialized() {
    return initialized.load(std::memory_order_acquire);
}

namespace {
void InjectSticks(std::array<std::uint8_t, 4>& sticks, const Pad::InputCommandFile::Input& injected) {
    if (!injected.hasSticks) return;
    for (int stick = 0; stick < 2; ++stick) {
        if ((injected.stickMask & (1u << stick)) == 0) continue;
        sticks[stick * 2] = injected.sticks[stick * 2];
        sticks[stick * 2 + 1] = injected.sticks[stick * 2 + 1];
    }
}

std::uint8_t CountConnection(PadSlot& slot) {
    if (slot.connected && slot.newConnection) {
        slot.newConnection = false;
        ++slot.connectedCount;
    }
    return slot.connectedCount;
}

struct FusedMotion {
    std::array<float, 3> accel;
    std::array<float, 3> gyro;
    Quat orientation;
};

FusedMotion FuseMotion(PadSlot& slot, const PadInputState& state, std::uint64_t fuseTime) {
    const bool live = state.hasMotion && slot.output.motionEnabled;
    const std::array<float, 3> rest{0.0f, 9.80665f, 0.0f};
    const std::array<float, 3>& accel = live ? state.accel : rest;
    std::array<float, 3> gyro = live ? state.gyro : std::array<float, 3>{0.0f, 0.0f, 0.0f};
    if (slot.angularVelocityDeadband) {
        for (float& axis : gyro) {
            if (axis < kAngularVelocityDeadband && axis > -kAngularVelocityDeadband) axis = 0.0f;
        }
    }
    const bool replay = &state == &slot.queueBase && slot.queueBaseMotionRead && fuseTime == slot.lastFuseTime;
    if (replay || fuseTime < slot.lastFuseTime) return {accel, gyro, live ? slot.orientation : Quat{}};
    if (live) {
        float dt = slot.lastFuseTime != 0 ? static_cast<float>(fuseTime - slot.lastFuseTime) * 1e-6f : 0.0f;
        dt = std::min(dt, 0.1f);
        if (dt > 0.0f) fuse(slot, dt, accel, gyro);
    } else {
        slot.orientation = Quat{};
    }
    slot.lastFuseTime = fuseTime;
    return {accel, gyro, slot.orientation};
}

void FillContacts(PadData& data, const std::array<PadTouchPoint, 2>& contacts) {
    for (const auto& contact : contacts) {
        if (!contact.active) continue;
        if (data.touch_data_touch_num == 0) {
            data.touch_data_touch0_x = contact.x; data.touch_data_touch0_y = contact.y; data.touch_data_touch0_id = contact.id;
        } else {
            data.touch_data_touch1_x = contact.x; data.touch_data_touch1_y = contact.y; data.touch_data_touch1_id = contact.id;
        }
        ++data.touch_data_touch_num;
    }
}

void FillData(PadData& data, PadSlot& slot, const PadInputState& state, std::uint64_t changeTime, std::uint64_t fuseTime, const Pad::InputCommandFile::Input& injected, int port) {
    std::memset(&data, 0, sizeof(data));
    const bool intercepted = state.intercepted;
    data.buttons = intercepted ? kInterceptedButton : state.buttons | injected.buttons;
    auto sticks = state.sticks;
    if (!intercepted) InjectSticks(sticks, injected);
    data.left_stick_x = sticks[0];
    data.left_stick_y = sticks[1];
    data.right_stick_x = sticks[2];
    data.right_stick_y = sticks[3];
    const auto trigger = [&](std::uint8_t analog, std::uint32_t bit) -> std::uint8_t {
        return !intercepted && ((injected.buttons & bit) != 0 || (analog == 0 && (state.buttons & bit) != 0)) ? 255 : analog;
    };
    data.analog_buttons_l2 = trigger(state.analogButtonsL2, 0x100);
    data.analog_buttons_r2 = trigger(state.analogButtonsR2, 0x200);

    const auto [accel, gyro, orientation] = FuseMotion(slot, state, fuseTime);
    data.orientation_x = orientation.x;
    data.orientation_y = orientation.y;
    data.orientation_z = orientation.z;
    data.orientation_w = orientation.w;
    constexpr float kGravity = 9.80665f;
    data.acceleration_x = accel[0] / kGravity;
    data.acceleration_y = accel[1] / kGravity;
    data.acceleration_z = accel[2] / kGravity;
    data.angular_velocity_x = gyro[0];
    data.angular_velocity_y = gyro[1];
    data.angular_velocity_z = gyro[2];

    data.connected = slot.connected;
    data.connected_count = CountConnection(slot);
    data.timestamp = changeTime;

    const bool injectedContact = !intercepted && injected.hasTouch;
    if (!injectedContact) {
        FillContacts(data, state.touch);
    } else if (injected.touchActive) {
        data.touch_data_touch_num = 1;
        data.touch_data_touch0_x = injected.touchX;
        data.touch_data_touch0_y = injected.touchY;
        data.touch_data_touch0_id = injected.touchId;
    }
    const bool injectedTouch = injected.touchLeft || injected.touchRight;
    if (!intercepted && !injectedContact && data.touch_data_touch_num == 0 && (state.touchLeft || state.touchRight || injectedTouch)) {
        data.buttons |= 0x100000;
        data.touch_data_touch_num = 1;
        data.touch_data_touch0_x = state.touchRight || injected.touchRight ? kTouchPadWidth * 3 / 4 : kTouchPadWidth / 4;
        data.touch_data_touch0_y = kTouchPadHeight / 2;
        data.touch_data_touch0_id = 0;
    }
}

bool WithdrawnPort(int port, const PadSlot& slot) {
    return port == 0 && !slot.connected;
}

void FillWithdrawnData(PadData& data, PadSlot& slot) {
    std::memset(&data, 0, sizeof(data));
    data.orientation_w = 1.0f;
    data.timestamp = slot.timestamp;
    data.connected_count = CountConnection(slot);
}

bool InjectedActivity(const Pad::InputCommandFile::Input& injected) {
    PadInputState input;
    input.buttons = injected.buttons;
    InjectSticks(input.sticks, injected);
    input.touchLeft = injected.touchLeft;
    input.touchRight = injected.touchRight;
    input.touch[0].active = injected.hasTouch && injected.touchActive;
    return PlayerInput(input);
}

Pad::InputCommandFile& InjectedCommands() {
    static Pad::InputCommandFile commands([] {
#ifdef _WIN32
        const auto* path = _wgetenv(L"APS5_PAD_INPUT_FILE");
#else
        const auto* path = std::getenv("APS5_PAD_INPUT_FILE");
#endif
        return path ? std::filesystem::path(path) : std::filesystem::path{};
    }());
    return commands;
}

std::uint64_t EnvironmentNumber(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') return 0;
    std::uint64_t result = 0;
    const std::string_view text(value);
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
        std::fprintf(stderr, "%s must be a non-negative integer, not '%s'\n", name, value);
        std::fflush(stderr);
        std::exit(1);
    }
    return result;
}

Pad::InputScript* Script() {
    static const std::unique_ptr<Pad::InputScript> script = [] () -> std::unique_ptr<Pad::InputScript> {
#ifdef _WIN32
        const auto* pathValue = _wgetenv(L"APS5_PAD_SCRIPT");
        const auto* liveValue = _wgetenv(L"APS5_PAD_SCRIPT_LIVE");
#else
        const auto* pathValue = std::getenv("APS5_PAD_SCRIPT");
        const auto* liveValue = std::getenv("APS5_PAD_SCRIPT_LIVE");
#endif
        const std::filesystem::path path = pathValue ? std::filesystem::path(pathValue) : std::filesystem::path{};
        const std::filesystem::path live = liveValue ? std::filesystem::path(liveValue) : std::filesystem::path{};
        if (path.empty() && live.empty()) return nullptr;
        auto created = std::make_unique<Pad::InputScript>();
        if (!path.empty()) {
            try {
                created->SetScript(Pad::InputScript::ParseFile(path));
            } catch (const std::runtime_error& error) {
                std::fprintf(stderr, "%s\n", error.what());
                std::fflush(stderr);
                std::exit(1);
            }
        }
        created->SetLoopMs(EnvironmentNumber("APS5_PAD_SCRIPT_LOOP_MS"));
        if (!live.empty()) created->SetLive(live);
        return created;
    }();
    return script.get();
}

Pad::InputScript::Frame scriptFrame;
std::uint64_t scriptSampleAt = 0;
std::uint64_t forwardedAt = 0;

void MergeScriptFrame(Pad::InputCommandFile::Input& injected, std::uint32_t buttons = ~0u) {
    injected.buttons |= scriptFrame.buttons & buttons;
    if (scriptFrame.hasSticks && !injected.hasSticks) {
        injected.hasSticks = true;
        injected.sticks = scriptFrame.sticks;
        injected.stickMask = scriptFrame.stickMask;
    }
}

Pad::InputCommandFile::Input InjectedInput(std::uint64_t now, bool titleRead = false) {
    static Pad::InputCommandFile::Input lastInjected;
    auto* script = Script();
    std::uint32_t held = 0;
    if (script && injectedHeldThroughCapture) {
        held = script->HeldUntil(scriptSampleAt, now, injectedHeldThroughCapture,
            [](std::uint64_t at, std::uint64_t span, std::uint32_t button) { return InjectedCommands().ExtendHold(at, span, button, true); });
    }
    auto injected = InjectedCommands().Poll(now);
    if (!titleRead || slots[0].state.intercepted) InjectedCommands().Capture(now);
    if (script) {
        if (titleRead) script->Start(now);
        Pad::InputScript::Report report;
        const auto frame = script->Sample(now, &report);
        for (const auto& fired : report.fired) {
            std::fprintf(stderr, "[pad-script] t=%llu %s hold %llu\n", static_cast<unsigned long long>(fired.elapsedMs), fired.label.c_str(), static_cast<unsigned long long>(fired.holdMs));
        }
        for (const auto& error : report.errors) std::fprintf(stderr, "%s\n", error.c_str());
        if (!report.fired.empty() || !report.errors.empty()) std::fflush(stderr);
        static Pad::InputCommandFile::Input lastScripted;
        scriptFrame = frame;
        scriptSampleAt = now;
        Pad::InputCommandFile::Input scripted;
        MergeScriptFrame(scripted);
        if (scripted != lastScripted) {
            lastScripted = scripted;
            scriptTimestamp = now;
        }
        MergeScriptFrame(injected);
    }
    if (injected != lastInjected) {
        lastInjected = injected;
        slots[0].timestamp = now;
    }
    if (!titleRead) return injected;
    pendingCapture |= injectedHeldThroughCapture;
    if (slots[0].state.intercepted) injectedHeldThroughCapture = injected.buttons;
    else {
        injectedHeldThroughCapture &= InjectedCommands().HeldThrough(injectedHeldAt, now) | (held & injected.buttons);
        if (held & injected.buttons) InjectedCommands().Capture(now, held & injected.buttons);
    }
    injectedHeldAt = now;
    injected.buttons &= ~injectedHeldThroughCapture;
    const bool active = !WithdrawnPort(0, slots[0]) && !slots[0].state.intercepted && InjectedActivity(injected);
    if (active || slots[0].injectedActive) slots[0].lastInputAt = now;
    slots[0].injectedActive = active;
    return injected;
}

Pad::InputCommandFile::Input InjectedTitleInput(std::uint64_t now) {
    auto* script = Script();
    if (InjectedCommands().Empty() && !script) return {};
    return InjectedInput(now, true);
}

std::filesystem::path EnvironmentPath(const wchar_t* wide, const char* narrow) {
#ifdef _WIN32
    static_cast<void>(narrow);
    const auto* path = _wgetenv(wide);
#else
    static_cast<void>(wide);
    const auto* path = std::getenv(narrow);
#endif
    return path ? std::filesystem::path(path) : std::filesystem::path{};
}

auto& PadReplay() {
    static std::optional<std::pair<Pad::RecordingPlayer, std::filesystem::path>> replay;
    if (!replay) {
        auto path = EnvironmentPath(L"APS5_PAD_REPLAY", "APS5_PAD_REPLAY");
        if (!path.empty()) path = std::filesystem::absolute(path);
        replay.emplace(Pad::RecordingPlayer(path), std::move(path));
    }
    return *replay;
}

void ApplyRecording(PadData& data, std::uint64_t now) {
    static std::optional<std::uint64_t> recordedAt;
    auto& [player, replayPath] = PadReplay();
    static std::optional<Pad::RecordingWriter> writer;
    if (!writer) {
        auto path = EnvironmentPath(L"APS5_PAD_RECORD", "APS5_PAD_RECORD");
        if (!replayPath.empty() && !path.empty()) {
            std::error_code error;
            if (std::filesystem::exists(path, error) && std::filesystem::exists(replayPath, error) && std::filesystem::equivalent(path, replayPath, error)) {
                throw std::runtime_error("APS5_PAD_RECORD and APS5_PAD_REPLAY refer to the same file: '" + path.string() + "'");
            }
            if (error) {
                throw std::runtime_error("APS5_PAD_RECORD: cannot compare '" + path.string() + "' with APS5_PAD_REPLAY: " + error.message());
            }
        }
        writer.emplace(path);
    }
    static const bool reported = !writer->Active() && LibcRunReportEnabled_nid_no_patch();
    static const bool active = player.Active() || writer->Active() || reported;
    if (!active) return;
    if (const auto replayed = player.At(now); replayed && (data.buttons & kInterceptedButton) == 0) {
        data.buttons = replayed->buttons;
        data.left_stick_x = replayed->sticks[0];
        data.left_stick_y = replayed->sticks[1];
        data.right_stick_x = replayed->sticks[2];
        data.right_stick_y = replayed->sticks[3];
        data.analog_buttons_l2 = replayed->triggers[0];
        data.analog_buttons_r2 = replayed->triggers[1];
    }
    if (recordedAt && now < *recordedAt) return;
    recordedAt = now;
    const Pad::RecordedState state{data.buttons, {data.left_stick_x, data.left_stick_y, data.right_stick_x, data.right_stick_y}, {data.analog_buttons_l2, data.analog_buttons_r2}};
    if (writer->Active()) writer->Record(now, state);
    if (!reported) return;
    static Pad::RecordingClock reportClock;
    static bool headerSent = false;
    const auto sample = reportClock.Next(now, state);
    if (!sample) return;
    std::string text;
    if (!headerSent) {
        text.append(Pad::RecordingHeader);
        text.push_back('\n');
        headerSent = true;
    }
    text += Pad::FormatRecordedSample(*sample);
    LibcRunReportPadInput_nid_no_patch(text.data(), text.size());
}

PadTouchPoint TouchKeyContact(bool right) {
    return {true, static_cast<std::uint16_t>(right ? kTouchPadWidth * 3 / 4 : kTouchPadWidth / 4), kTouchPadHeight / 2, 0};
}

std::uint64_t LatchExpiry(const PadSlot& slot) {
    return std::clamp(slot.readInterval + slot.readInterval / 2, kLatchExpiry, kLatchExpiryLimit);
}

bool NeedsFreshScriptFrame(std::uint64_t at, const Pad::InputCommandFile::Input& change, std::uint32_t captured) {
    const auto check = scriptFrame.buttons & captured & ~injectedHeldThroughCapture & ~change.buttons;
    if (!check || at >= scriptSampleAt) return false;
    const auto held = Script()->HeldUntil(at, scriptSampleAt, check,
        [](std::uint64_t time, std::uint64_t span, std::uint32_t button) { return InjectedCommands().ExtendHold(time, span, button, false); });
    return held != check;
}

void FillBufferedSample(PadData& data, PadSlot& slot, const PadInputState& state, std::uint64_t at, const Pad::InputCommandFile::Input& change, int port, std::uint32_t captured, bool current) {
    auto input = change;
    const auto check = scriptFrame.buttons & captured & ~injectedHeldThroughCapture & ~input.buttons;
    auto mask = ~0u;
    auto sampleAt = std::max(at, forwardedAt);
    if (check && at < scriptSampleAt) {
        const auto held = Script()->HeldUntil(at, scriptSampleAt, check,
            [](std::uint64_t time, std::uint64_t span, std::uint32_t button) { return InjectedCommands().ExtendHold(time, span, button, false); });
        if (!current) mask &= ~(check & ~held);
        else if (held != check) {
            forwardedAt = scriptSampleAt;
            sampleAt = scriptSampleAt;
        }
    }
    MergeScriptFrame(input, mask);
    input.buttons &= ~injectedHeldThroughCapture;
    const auto emittedAt = mask == ~0u ? std::max(sampleAt, scriptTimestamp) : sampleAt;
    if (emittedAt > forwardedAt) forwardedAt = emittedAt;
    FillData(data, slot, state, emittedAt, at, input, port);
    ApplyRecording(data, PadReplay().first.Active() ? at : emittedAt);
}
}

static bool SameContacts(const PadInputState& left, const PadInputState& right) {
    return left.buttons == right.buttons && left.touchLeft == right.touchLeft && left.touchRight == right.touchRight &&
        left.touch[0].active == right.touch[0].active && left.touch[1].active == right.touch[1].active && left.intercepted == right.intercepted;
}

static void MarkPassedSamples(PadSlot& slot, const std::vector<std::pair<std::uint64_t, Pad::InputCommandFile::Input>>& changes, std::size_t wanted) {
    auto& queue = slot.queue;
    std::size_t waiting = static_cast<std::size_t>(std::ranges::count(queue, false, &QueuedInput::passed)) + changes.size();
    std::size_t change = 0;
    bool known = slot.queueBaseRead;
    for (std::size_t index = 0; index + 1 < queue.size() && waiting > wanted; ++index) {
        while (change < changes.size() && changes[change].first < queue[index].timestamp) ++change;
        known = known && SameContacts(slot.queueBase, queue[index].input);
        const bool followed = change == changes.size() || changes[change].first >= queue[index + 1].timestamp;
        if (queue[index].passed || !followed || (!known && !SameContacts(queue[index].input, queue[index + 1].input))) continue;
        queue[index].passed = true;
        --waiting;
    }
}

void Pad::ReadState(int port, PadData& data) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) throw std::invalid_argument("Pad: invalid port");
    std::lock_guard lock(stateMutex);
    if (failure) std::rethrow_exception(failure);
    if (!initialized.load(std::memory_order_relaxed)) throw std::runtime_error("Pad: read before initialization");
    const std::uint64_t now = PadTime();
    const auto injected = port == 0 ? InjectedTitleInput(now) : Pad::InputCommandFile::Input{};
    auto& slot = slots[port];
    const bool withdrawn = WithdrawnPort(port, slot);
    if (withdrawn) FillWithdrawnData(data, slot);
    else {
        FillData(data, slot, slot.state, now, now, injected, port);
        for (auto it = slot.queue.rbegin(); it != slot.queue.rend() && it->timestamp == now && !it->motionRead; ++it) {
            it->motionRead = true;
        }
    }
    if (!withdrawn && !slot.state.intercepted && slot.pressedSinceRead != 0) {
        const auto expiry = LatchExpiry(slot);
        for (auto bits = slot.pressedSinceRead; bits != 0; bits &= bits - 1) {
            const auto index = std::countr_zero(bits);
            if (now - slot.pressedAt[index] > expiry) slot.pressedSinceRead &= ~(1u << index);
        }
        const bool clicked = slot.pressedClickAt && now - *slot.pressedClickAt <= expiry;
        if (slot.pressedTouchKey && !clicked && (injected.hasTouch || data.touch_data_touch_num != 0)) slot.pressedSinceRead &= ~0x100000u;
        data.buttons |= slot.pressedSinceRead;
        if (slot.pressedSinceRead & 0x100u) data.analog_buttons_l2 = std::max(data.analog_buttons_l2, slot.pressedAnalogL2);
        if (slot.pressedSinceRead & 0x200u) data.analog_buttons_r2 = std::max(data.analog_buttons_r2, slot.pressedAnalogR2);
        if ((slot.pressedSinceRead & 0x100000u) && !injected.hasTouch && data.touch_data_touch_num == 0) FillContacts(data, slot.pressedTouch);
    }
    slot.pressedSinceRead = 0;
    slot.pressedClickAt.reset();
    if (slot.lastReadAt != 0) slot.readInterval = now - slot.lastReadAt;
    slot.lastReadAt = now;
    if (port == 0 && !withdrawn) {
        if (!InjectedCommands().Empty()) {
            const auto delivered = forwardedAt;
            for (const auto& change : InjectedCommands().PendingTransitions(now)) {
                PadData pending;
                FillBufferedSample(pending, slot, slot.state, change.first, change.second, port, pendingCapture, false);
            }
            forwardedAt = delivered;
        }
        ApplyRecording(data, now);
    }
}

PadData Pad::ReadState(int port) {
    PadData data;
    ReadState(port, data);
    return data;
}

int Pad::Read(PadData* data, int num, int port) {
    if (data == nullptr || num <= 0) throw std::invalid_argument("Pad: invalid read buffer");
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) throw std::invalid_argument("Pad: invalid port");
    std::lock_guard lock(stateMutex);
    if (failure) std::rethrow_exception(failure);
    if (!initialized.load(std::memory_order_relaxed)) throw std::runtime_error("Pad: read before initialization");
    auto& slot = slots[port];
    slot.pressedSinceRead = 0;
    slot.pressedClickAt.reset();
    const std::uint64_t now = PadTime();
    const auto injected = port == 0 ? InjectedTitleInput(now) : Pad::InputCommandFile::Input{};
    const bool hasCommands = port == 0 && !InjectedCommands().Empty();
    const auto captured = port == 0 ? std::exchange(pendingCapture, 0u) : 0u;
    if (WithdrawnPort(port, slot)) {
        if (hasCommands) InjectedCommands().TakeTransitions(now);
        slot.queue.clear();
        FillWithdrawnData(data[0], slot);
        return 1;
    }
    if (slot.queue.empty()) {
        if (hasCommands) {
            const auto changes = InjectedCommands().TakeTransitions(now);
            const bool currentIsLastChange = num > 1 && !changes.empty() && changes.back().second == InjectedCommands().Reported() && !PadReplay().first.Active();
            const std::size_t limit = static_cast<std::size_t>(num) - (currentIsLastChange ? 0 : 1);
            const std::size_t first = changes.size() > limit ? changes.size() - limit : 0;
            int count = 0;
            for (std::size_t index = first; index < changes.size(); ++index) {
                FillBufferedSample(data[count], slot, slot.state, changes[index].first, changes[index].second, port, captured, count + 1 == num);
                ++count;
            }
            if (count == num) {
                FuseMotion(slot, slot.state, now);
                return count;
            }
            FillData(data[count], slot, slot.state, now, now, injected, port);
            ApplyRecording(data[count], now);
            return count + 1;
        }
        FillData(data[0], slot, slot.state, now, now, injected, port);
        if (port == 0) ApplyRecording(data[0], now);
        return 1;
    }
    const auto changes = hasCommands ? InjectedCommands().PendingTransitions(now == std::numeric_limits<std::uint64_t>::max() ? now : now + 1) : std::vector<std::pair<std::uint64_t, Pad::InputCommandFile::Input>>{};
    auto current = hasCommands ? InjectedCommands().Reported() : Pad::InputCommandFile::Input{};
    MarkPassedSamples(slot, changes, static_cast<std::size_t>(num));
    std::size_t taken = 0;
    int count = 0;
    while (count < num && (!slot.queue.empty() || taken < changes.size())) {
        std::uint64_t at = 0;
        if (taken < changes.size() && (slot.queue.empty() || changes[taken].first < slot.queue.front().timestamp)) {
            at = changes[taken].first;
            current = changes[taken++].second;
        } else {
            at = slot.queue.front().timestamp;
            slot.queueBase = slot.queue.front().input;
            slot.queueBaseRead = true;
            slot.queueBaseMotionRead = slot.queue.front().motionRead;
            const bool passed = slot.queue.front().passed;
            slot.queue.pop_front();
            if (passed) {
                FuseMotion(slot, slot.queueBase, at);
                continue;
            }
        }
        const bool last = slot.queue.empty() && taken == changes.size();
        const bool appendCurrent = port == 0 && last && count + 1 < num && NeedsFreshScriptFrame(at, current, captured);
        if (port == 0) {
            FillBufferedSample(data[count], slot, slot.queueBase, at, current, port, captured, count + 1 == num || (last && !appendCurrent));
        } else {
            FillData(data[count], slot, slot.queueBase, at, at, current, port);
        }
        ++count;
        if (appendCurrent) {
            FillData(data[count], slot, slot.state, now, now, injected, port);
            ApplyRecording(data[count], now);
            ++count;
        }
    }
    if (hasCommands) InjectedCommands().TakeTransitions(now, taken);
    return count;
}

void Pad::SetVibration(int port, std::uint8_t large, std::uint8_t small) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    if (output.vibrationLarge == large && output.vibrationSmall == small) return;
    output.vibrationLarge = large;
    output.vibrationSmall = small;
    ++output.sequence;
}

void Pad::SetVibration(std::uint8_t large, std::uint8_t small) {
    SetVibration(0, large, small);
}

void Pad::SetVibrationMode(int port, int mode) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    if (output.vibrationMode == mode) return;
    output.vibrationMode = mode;
    ++output.sequence;
}

void Pad::SetVibrationMode(int mode) {
    SetVibrationMode(0, mode);
}

void Pad::SetAudioOutPath(int port, int path) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    if (output.audioOutPath == path) return;
    output.audioOutPath = path;
    ++output.sequence;
}

void Pad::SetVolumeGain(int port, std::uint8_t speaker, std::uint8_t headset, std::uint8_t mic) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    if (output.volumeGainValid && output.speakerVolume == speaker && output.headsetVolume == headset && output.micGain == mic) return;
    output.volumeGainValid = true;
    output.speakerVolume = speaker;
    output.headsetVolume = headset;
    output.micGain = mic;
    ++output.sequence;
}

void Pad::SetLightBar(int port, bool valid, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    output.lightBarValid = valid;
    output.lightBar[0] = r;
    output.lightBar[1] = g;
    output.lightBar[2] = b;
    ++output.sequence;
}

void Pad::SetLightBar(bool valid, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    SetLightBar(0, valid, r, g, b);
}

void Pad::SetTriggerCommand(int port, int trigger, const std::uint8_t* command) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS || trigger < 0 || trigger > 1 || command == nullptr) return;
    std::uint32_t mode = 0;
    std::memcpy(&mode, command, 4);
    const std::uint8_t* p = command + 8;
    PadTriggerRequest req;
    req.mode = mode;
    req.effect[0] = 0x05;
    switch (mode) {
        case 1: {
            std::uint8_t strengths[10] = {};
            if (p[0] <= 9 && p[1] >= 1 && p[1] <= 8) for (int i = p[0]; i < 10; ++i) strengths[i] = p[1];
            encodeZones(req.effect, 0x21, strengths, 10, 0);
            req.fallback = scaleStrength(p[1]);
            break;
        }
        case 2: {
            if (p[0] >= 2 && p[0] <= 7 && p[1] > p[0] && p[1] <= 8 && p[2] >= 1 && p[2] <= 8) {
                const std::uint16_t zones = static_cast<std::uint16_t>((1u << p[0]) | (1u << p[1]));
                req.effect[0] = 0x25;
                req.effect[1] = static_cast<std::uint8_t>(zones & 0xFF);
                req.effect[2] = static_cast<std::uint8_t>(zones >> 8);
                req.effect[3] = static_cast<std::uint8_t>(p[2] - 1);
            }
            req.fallback = scaleStrength(p[2]);
            break;
        }
        case 3: {
            std::uint8_t strengths[10] = {};
            if (p[0] <= 9 && p[1] >= 1 && p[1] <= 8) for (int i = p[0]; i < 10; ++i) strengths[i] = p[1];
            encodeZones(req.effect, 0x26, strengths, 10, p[2]);
            req.fallback = scaleStrength(p[1]);
            break;
        }
        case 4:
            encodeZones(req.effect, 0x21, p, 10, 0);
            req.fallback = scaleStrength(maxOf(p, 10));
            break;
        case 5: {
            if (p[0] <= 8 && p[1] > p[0] && p[1] <= 9 && p[2] >= 1 && p[2] <= 8 && p[3] >= 1 && p[3] <= 8) {
                const std::uint16_t zones = static_cast<std::uint16_t>((1u << p[0]) | (1u << p[1]));
                req.effect[0] = 0x22;
                req.effect[1] = static_cast<std::uint8_t>(zones & 0xFF);
                req.effect[2] = static_cast<std::uint8_t>(zones >> 8);
                req.effect[3] = static_cast<std::uint8_t>((p[2] - 1) | ((p[3] - 1) << 3));
            }
            req.fallback = scaleStrength(std::max(p[2], p[3]));
            break;
        }
        case 6:
            encodeZones(req.effect, 0x26, p + 1, 10, p[0]);
            req.fallback = p[0] == 0 ? 0 : scaleStrength(maxOf(p + 1, 10));
            break;
        default: break;
    }
    req.valid = req.effect[0] != 0x05;
    if (!req.valid) req.fallback = 0;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    output.trigger[trigger] = req;
    output.triggerTouched[trigger] = true;
    ++output.sequence;
}

void Pad::SetTriggerCommand(int trigger, const std::uint8_t* command) {
    SetTriggerCommand(0, trigger, command);
}

void Pad::SetTriggerEffectsDisabled(int port, bool disabled) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    if (output.triggerDisabled == disabled) return;
    output.triggerDisabled = disabled;
    ++output.sequence;
}

void Pad::SetTriggerEffectsDisabled(bool disabled) {
    SetTriggerEffectsDisabled(0, disabled);
}

void Pad::ResetOrientation(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    slots[port].orientation = Quat{};
    slots[port].lastFuseTime = std::max(slots[port].lastFuseTime, static_cast<std::uint64_t>(sceKernelGetProcessTime()));
}

void Pad::SetTiltCorrection(int port, bool enabled) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    slots[port].tiltCorrection = enabled;
}

void Pad::SetTiltCorrection(bool enabled) {
    SetTiltCorrection(0, enabled);
}

void Pad::SetAngularVelocityDeadband(int port, bool enabled) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    slots[port].angularVelocityDeadband = enabled;
}

void Pad::SetAngularVelocityDeadband(bool enabled) {
    SetAngularVelocityDeadband(0, enabled);
}

void Pad::SetAngularVelocityBiasCorrection(int port, bool enabled) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    slots[port].gyroBiasCorrection = enabled;
}

void Pad::SetMotionEnabled(int port, bool enabled) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& output = slots[port].output;
    if (output.motionEnabled == enabled) return;
    output.motionEnabled = enabled;
    ++output.sequence;
}

void Pad::SetMotionEnabled(bool enabled) {
    SetMotionEnabled(0, enabled);
}

namespace {
void ForgetGyroBias(PadSlot& slot) {
    slot.gyroBias = PadGyroBias{};
    slot.appliedGyroBias = {};
}

void LearnGyroBias(PadSlot& slot, const PadInputState& input) {
    if (input.deviceKind != slot.state.deviceKind) ForgetGyroBias(slot);
    if (input.hasMotion && slot.output.motionEnabled && input.gyroSource == PadGyroSource::CachedController) return;
    if (!input.hasMotion || input.gyroSource != PadGyroSource::Controller || !slot.output.motionEnabled) {
        slot.gyroBias.Skip();
        return;
    }
    if (slot.gyroBias.Add(input.gyro, sceKernelGetProcessTime()) && slot.gyroBiasCorrection) slot.appliedGyroBias = slot.gyroBias.Value();
}
}

static void EndInjectedActivity(PadSlot& slot) {
    if (!slot.injectedActive) return;
    slot.injectedActive = false;
    slot.lastInputAt = PadTime();
}

void Pad::SetConnected(int port, bool connected) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& slot = slots[port];
    if (slot.connected == connected) return;
    const bool intercepted = port != 0 && slot.state.intercepted;
    slot.queue.clear();
    slot.connected = connected;
    if (connected) {
        slot.newConnection = true;
        return;
    }
    EndInjectedActivity(slot);
    if (PlayerInput(slot.state)) slot.lastInputAt = PadTime();
    slot.state = PadInputState{};
    slot.state.intercepted = intercepted;
    slot.timestamp = PadTime();
    slot.pressedSinceRead = 0;
    slot.pressedAnalogL2 = 0;
    slot.pressedAnalogR2 = 0;
    slot.orientation = Quat{};
    slot.lastFuseTime = 0;
    ForgetGyroBias(slot);
}

PadConnection Pad::Connection(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return {};
    std::lock_guard lock(stateMutex);
    return {slots[port].connected, CountConnection(slots[port])};
}

std::uint64_t Pad::IdleTime() {
    std::lock_guard lock(stateMutex);
    const std::uint64_t now = PadTime();
    std::uint64_t lastInputAt = 0;
    for (const auto& slot : slots) lastInputAt = std::max(lastInputAt, PlayerInput(slot.state) || slot.injectedActive ? now : slot.lastInputAt);
    return now - std::min(now, lastInputAt);
}

bool Pad::IsPortOpen(int port) {
    return port >= 0 && port < PAD_MAX_CONTROLLERS && opened[port];
}

bool Pad::OpenPort(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return false;
    std::lock_guard lock(stateMutex);
    if (opened[port]) return false;
    slots[port].connectedCount = 0;
    slots[port].newConnection = true;
    opened[port] = true;
    return true;
}

void Pad::ClosePort(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    const PadSlot defaults;
    SetTiltCorrection(port, defaults.tiltCorrection);
    SetAngularVelocityDeadband(port, defaults.angularVelocityDeadband);
    SetAngularVelocityBiasCorrection(port, defaults.gyroBiasCorrection);
    SetMotionEnabled(port, defaults.output.motionEnabled);
    SetVibrationMode(port, defaults.output.vibrationMode);
    ResetOrientation(port);
    std::lock_guard lock(stateMutex);
    ForgetGyroBias(slots[port]);
    slots[port].connectedCount = 0;
    slots[port].newConnection = true;
    opened[port] = false;
}

bool Pad::IsConnected(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return false;
    std::lock_guard lock(stateMutex);
    return slots[port].connected;
}

bool Pad::IsUsb(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return false;
    std::lock_guard lock(stateMutex);
    return slots[port].usb;
}

extern "C" void PadPublishInputForPort_nid_postfix(int port, const PadInputState& published) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    if (failure) std::rethrow_exception(failure);
    auto& slot = slots[port];
    auto input = published;
    if (PlayerInput(slot.state) || PlayerInput(input)) slot.lastInputAt = PadTime();
    LearnGyroBias(slot, input);
    if (input.gyroSource != PadGyroSource::Simulated) {
        for (std::size_t axis = 0; axis < input.gyro.size(); ++axis) input.gyro[axis] -= slot.appliedGyroBias[axis];
    }
    for (std::size_t i = 0; i < input.touch.size(); ++i) {
        auto& contact = input.touch[i];
        if (!contact.active) continue;
        if (slot.state.touch[i].active) {
            contact.id = slot.state.touch[i].id;
        } else {
            const auto& other = slot.state.touch[1 - i];
            if (other.active && (slot.nextTouchId & 0x7F) == other.id) ++slot.nextTouchId;
            contact.id = static_cast<std::uint8_t>(slot.nextTouchId++ & 0x7F);
        }
    }
    if (slot.state.buttons == input.buttons && slot.state.sticks == input.sticks &&
        slot.state.analogButtonsL2 == input.analogButtonsL2 && slot.state.analogButtonsR2 == input.analogButtonsR2 &&
        slot.state.touchLeft == input.touchLeft && slot.state.touchRight == input.touchRight &&
        slot.state.hasMotion == input.hasMotion && slot.state.accel == input.accel && slot.state.gyro == input.gyro &&
        slot.state.touch == input.touch && slot.state.deviceKind == input.deviceKind && slot.state.intercepted == input.intercepted) return;
    slot.timestamp = PadTime();
    if (input.intercepted) {
        EndInjectedActivity(slot);
        slot.pressedSinceRead = 0;
        slot.pressedClickAt.reset();
        slot.pressedAnalogL2 = 0;
        slot.pressedAnalogR2 = 0;
        if (!slot.state.intercepted) slot.queue.clear();
    } else {
        std::uint32_t pressed = input.buttons & ~slot.state.buttons;
        const bool touching = input.touch[0].active || input.touch[1].active;
        if (!touching && !slot.state.intercepted && ((input.touchLeft && !slot.state.touchLeft) || (input.touchRight && !slot.state.touchRight))) pressed |= 0x100000u;
        if (pressed != 0) {
            for (auto bits = pressed; bits != 0; bits &= bits - 1) slot.pressedAt[std::countr_zero(bits)] = slot.timestamp;
            slot.pressedSinceRead |= pressed;
            if (pressed & 0x100u) slot.pressedAnalogL2 = input.analogButtonsL2;
            if (pressed & 0x200u) slot.pressedAnalogR2 = input.analogButtonsR2;
            if (pressed & 0x100000u) {
                slot.pressedTouch = input.touch;
                slot.pressedTouchKey = !touching && (input.touchLeft || input.touchRight);
                if (slot.pressedTouchKey) slot.pressedTouch[0] = TouchKeyContact(input.touchRight);
                else slot.pressedClickAt = slot.timestamp;
            }
        }
    }
    if (slot.queue.empty()) {
        slot.queueBase = input.intercepted ? input : slot.state;
        slot.queueBaseRead = !input.intercepted;
        slot.queueBaseMotionRead = false;
    }
    slot.state = input;
    if (slot.queue.size() == kQueueCapacity) {
        slot.queueBase = slot.queue.front().input;
        slot.queueBaseRead = false;
        slot.queueBaseMotionRead = slot.queue.front().motionRead;
        slot.queue.pop_front();
    }
    slot.queue.push_back({input, slot.timestamp});
}

extern "C" void PadPublishInput_nid_postfix(const PadInputState& input) {
    PadPublishInputForPort_nid_postfix(0, input);
}

extern "C" void PadApplyInjectedInput_nid_postfix(PadInputState* state) {
    if (state == nullptr) return;
    std::lock_guard lock(stateMutex);
    const auto injected = InjectedInput(PadTime());
    injectedHeldThroughCapture |= injected.buttons;
    injectedHeldAt = PadTime();
    state->buttons |= injected.buttons;
    InjectSticks(state->sticks, injected);
}

extern "C" void PadReportInputFailure_nid_postfix(std::exception_ptr error) {
    if (!error) throw std::invalid_argument("Pad: missing input failure");
    std::lock_guard lock(stateMutex);
    if (!failure) failure = error;
}

extern "C" bool PadFetchOutputForPort_nid_postfix(int port, std::uint32_t* seenSequence, PadOutputState* out) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return false;
    std::lock_guard lock(stateMutex);
    auto& slot = slots[port];
    if (RefreshAudioHaptics(slot)) ++slot.output.sequence;
    if (seenSequence == nullptr || out == nullptr || *seenSequence == slot.output.sequence) return false;
    *seenSequence = slot.output.sequence;
    *out = slot.output;
    if (out->triggerDisabled) {
        for (auto& trigger : out->trigger) trigger.fallback = 0;
    }
    return true;
}

extern "C" bool PadFetchOutput_nid_postfix(std::uint32_t* seenSequence, PadOutputState* out) {
    return PadFetchOutputForPort_nid_postfix(0, seenSequence, out);
}

extern "C" void PadPublishTriggerStatus_nid_postfix(int port, std::uint8_t leftEffect, std::uint8_t leftStatus, std::uint8_t rightEffect, std::uint8_t rightStatus) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& slot = slots[port];
    if (slot.liveTriggerStatusValid && slot.liveTriggerEffects[0] == leftEffect && slot.liveTriggerStatuses[0] == leftStatus &&
        slot.liveTriggerEffects[1] == rightEffect && slot.liveTriggerStatuses[1] == rightStatus) return;
    slot.liveTriggerEffects[0] = leftEffect;
    slot.liveTriggerEffects[1] = rightEffect;
    slot.liveTriggerStatuses[0] = leftStatus;
    slot.liveTriggerStatuses[1] = rightStatus;
    slot.liveTriggerStatusValid = true;
}

extern "C" void PadClearTriggerStatus_nid_postfix(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& slot = slots[port];
    slot.liveTriggerEffects.fill(0);
    slot.liveTriggerStatuses.fill(0);
    slot.liveTriggerStatusValid = false;
}

extern "C" void PadGetTriggerEffectState_nid_postfix(int port, std::int32_t* states) {
    if (states == nullptr || port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    auto& slot = slots[port];
    if (!slot.liveTriggerStatusValid) {
        states[0] = 0;
        states[1] = 0;
        return;
    }
    states[0] = triggerState(slot.liveTriggerEffects[0], slot.liveTriggerStatuses[0]);
    states[1] = triggerState(slot.liveTriggerEffects[1], slot.liveTriggerStatuses[1]);
}

extern "C" void PadSubmitAudioHapticsForPort_nid_postfix(int port, std::uint8_t large, std::uint8_t small) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    if (large == 0 && small == 0) return;
    const auto now = std::chrono::steady_clock::now();
    auto& slot = slots[port];
    if (now >= slot.audioHapticEnd) slot.audioHapticRumble = {};
    slot.audioHapticRumble[0] = std::max(slot.audioHapticRumble[0], large);
    slot.audioHapticRumble[1] = std::max(slot.audioHapticRumble[1], small);
    slot.audioHapticEnd = now + std::chrono::milliseconds(80);
    static_cast<void>(RefreshAudioHaptics(slot));
    ++slot.output.sequence;
}

extern "C" void PadQueueLegacyAudioHaptics_nid_postfix(int source, std::uint64_t begin, std::uint64_t end, std::uint8_t large, std::uint8_t small) {
    std::lock_guard lock(stateMutex);
    slots[0].legacyHaptics.Queue(source, begin, end, large, small);
    if (RefreshAudioHaptics(slots[0])) ++slots[0].output.sequence;
}

extern "C" void PadClearLegacyAudioHaptics_nid_postfix(int source) {
    std::lock_guard lock(stateMutex);
    slots[0].legacyHaptics.Clear(source);
    if (RefreshAudioHaptics(slots[0])) ++slots[0].output.sequence;
}

extern "C" void PadSubmitAudioHaptics_nid_postfix(std::uint8_t large, std::uint8_t small) {
    PadSubmitAudioHapticsForPort_nid_postfix(0, large, small);
}

extern "C" void PadSetPortConnected_nid_postfix(int port, bool connected) {
    Pad::SetConnected(port, connected);
}

extern "C" void PadSetPortUsb_nid_postfix(int port, bool usb) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) return;
    std::lock_guard lock(stateMutex);
    slots[port].usb = usb;
}

extern "C" void PadSetHapticStreamOpen_nid_postfix(bool open) {
    {
        std::lock_guard lock(hapticMutex);
        haptics.Clear();
        hapticStreamOpen.store(open);
    }
    hapticReady.notify_all();
}

extern "C" bool PadHapticStreamOpen_nid_postfix() {
    return hapticStreamOpen.load();
}

extern "C" void PadSubmitHapticFrames_nid_postfix(const float* left, const float* right, std::size_t stride, std::uint32_t frames, std::uint32_t rate) {
    if (left == nullptr || right == nullptr || !hapticStreamOpen.load()) return;
    {
        std::lock_guard lock(hapticMutex);
        if (!hapticStreamOpen.load()) return;
        haptics.Push(left, right, stride, frames, rate, Pad::RumblePercent());
    }
    hapticReady.notify_all();
}

extern "C" bool PadWaitTakeHapticBlock_nid_postfix(std::int8_t* block, std::uint32_t timeoutMs) {
    if (block == nullptr) return false;
    std::unique_lock lock(hapticMutex);
    hapticReady.wait_for(lock, std::chrono::milliseconds(timeoutMs), [] {
        return !hapticStreamOpen.load() || haptics.Frames() >= PadHapticBuffer::BlockFrames;
    });
    if (!hapticStreamOpen.load()) return false;
    return haptics.Take(std::span<std::int8_t, PadHapticBuffer::BlockFrames * 2>(block, PadHapticBuffer::BlockFrames * 2));
}

extern "C" void PadAdvanceClockForTests_nid_postfix(std::uint64_t micros) {
    clockAdvance.fetch_add(micros, std::memory_order_relaxed);
}

extern "C" bool PadScriptActive_nid_postfix() {
    return Script() != nullptr;
}
