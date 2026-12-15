#include "prx/libSceSystemGesture/include/InventoryExports.hpp"
#include "prx/libSceSystemGesture/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include <cerrno>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>

static constexpr int SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80890001);
static constexpr int SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE = static_cast<int>(0x80890006);
static constexpr int SCE_SYSTEM_GESTURE_ERROR_INDEX_OUT_OF_ARRAY = static_cast<int>(0x80890004);

namespace {

constexpr std::uint64_t RECOGNIZER_STATE_MAGIC = 0x41505335'47455354ULL;
constexpr std::size_t TOUCH_AREA_SIZE = 32;

struct RecognizerState {
    std::uint64_t magic;
    std::int32_t gestureType;
    std::uint32_t hasRectangle;
    SystemGestureRectangle rectangle;
};

static_assert(sizeof(RecognizerState) <= sizeof(SystemGestureTouchRecognizer));

bool loadRecognizerState(const SystemGestureTouchRecognizer* recognizer, RecognizerState& state) {
    return GuestCopyIn_nid_no_patch(&state, recognizer->reserve, sizeof(state));
}

constexpr std::int32_t TOUCH_STATE_BEGIN = 1;
constexpr std::int32_t TOUCH_STATE_ACTIVE = 2;
constexpr std::int32_t TOUCH_STATE_END = 3;

struct TrackedTouch {
    std::uint16_t primitiveId;
    std::int32_t eventState;
    bool isUpdated;
    bool sampled;
    SystemGestureVector2 pressedPosition;
    SystemGestureVector2 currentPosition;
    SystemGestureVector2 deltaVector;
    std::uint64_t pressedTime;
    std::uint64_t updatedTime;
    std::uint64_t deltaTime;
};

std::mutex primitiveTouchMutex;
struct GestureContext {
    std::int32_t handle = 0;
    std::array<TrackedTouch, 4> touches{};
    std::size_t touchCount = 0;
    std::array<std::uint8_t, TOUCH_AREA_SIZE> touchArea{};
    bool touchAreaConfigured = false;
};

std::array<GestureContext, 8> gestureContexts;
bool gestureInitialized = false;
std::uint16_t gestureGeneration = 0;

GestureContext* findGestureContext(std::int32_t gestureHandle) {
    if (gestureHandle == 0) return nullptr;
    const std::size_t index = static_cast<std::uint32_t>(gestureHandle) & 0xffu;
    if (index >= gestureContexts.size()) return nullptr;
    GestureContext& context = gestureContexts[index];
    return context.handle == gestureHandle ? &context : nullptr;
}

struct TouchSample {
    std::uint16_t primitiveId;
    SystemGestureVector2 position;
};

struct TouchSampleBatch {
    std::array<TouchSample, 2> items{};
    std::size_t count = 0;
};

TouchSampleBatch reportSamples(const PadData& report) {
    TouchSampleBatch batch;
    const std::uint8_t count = report.touch_data_touch_num;
    if (count > 0) {
        batch.items[batch.count++] = TouchSample{report.touch_data_touch0_id,
            SystemGestureVector2{static_cast<float>(report.touch_data_touch0_x), static_cast<float>(report.touch_data_touch0_y)}};
    }
    if (count > 1) {
        batch.items[batch.count++] = TouchSample{report.touch_data_touch1_id,
            SystemGestureVector2{static_cast<float>(report.touch_data_touch1_x), static_cast<float>(report.touch_data_touch1_y)}};
    }
    return batch;
}

void sampleReport(GestureContext& context, const PadData& report) {
    std::size_t kept = 0;
    for (std::size_t i = 0; i < context.touchCount; ++i) {
        if (context.touches[i].eventState == TOUCH_STATE_END) continue;
        context.touches[kept] = context.touches[i];
        context.touches[kept].sampled = false;
        context.touches[kept].isUpdated = false;
        ++kept;
    }
    context.touchCount = kept;
    const std::uint64_t time = report.timestamp;
    const TouchSampleBatch samples = reportSamples(report);
    for (std::size_t s = 0; s < samples.count; ++s) {
        const TouchSample& sample = samples.items[s];
        TrackedTouch* tracked = nullptr;
        for (std::size_t i = 0; i < context.touchCount; ++i) {
            if (context.touches[i].primitiveId == sample.primitiveId) {
                tracked = &context.touches[i];
                break;
            }
        }
        if (tracked == nullptr) {
            if (context.touchCount >= context.touches.size()) continue;
            TrackedTouch& touch = context.touches[context.touchCount++];
            touch = TrackedTouch{};
            touch.primitiveId = sample.primitiveId;
            touch.eventState = TOUCH_STATE_BEGIN;
            touch.isUpdated = true;
            touch.sampled = true;
            touch.pressedPosition = sample.position;
            touch.currentPosition = sample.position;
            touch.pressedTime = time;
            touch.updatedTime = time;
            continue;
        }
        const SystemGestureVector2 previous = tracked->currentPosition;
        tracked->deltaVector = SystemGestureVector2{sample.position.x - previous.x, sample.position.y - previous.y};
        tracked->currentPosition = sample.position;
        tracked->deltaTime = time >= tracked->updatedTime ? time - tracked->updatedTime : 0;
        tracked->isUpdated = tracked->eventState != TOUCH_STATE_ACTIVE || tracked->deltaVector.x != 0.0f || tracked->deltaVector.y != 0.0f;
        tracked->eventState = TOUCH_STATE_ACTIVE;
        tracked->sampled = true;
        tracked->updatedTime = time;
    }
    for (std::size_t i = 0; i < context.touchCount; ++i) {
        TrackedTouch& touch = context.touches[i];
        if (touch.sampled) continue;
        touch.deltaVector = SystemGestureVector2{0.0f, 0.0f};
        touch.deltaTime = time >= touch.updatedTime ? time - touch.updatedTime : 0;
        touch.eventState = TOUCH_STATE_END;
        touch.isUpdated = true;
        touch.updatedTime = time;
    }
}

SystemGesturePrimitiveTouchEvent buildPrimitiveTouchEvent(const TrackedTouch& touch) {
    SystemGesturePrimitiveTouchEvent event{};
    event.event_state = touch.eventState;
    event.primitive_id = touch.primitiveId;
    event.is_updated = touch.isUpdated ? 1 : 0;
    event.pressed_position = touch.pressedPosition;
    event.current_position = touch.currentPosition;
    event.delta_vector = touch.deltaVector;
    event.delta_time = touch.deltaTime;
    event.elapsed_time = touch.updatedTime >= touch.pressedTime ? touch.updatedTime - touch.pressedTime : 0;
    return event;
}

}

extern "C" {

int APS5_VABI sceSystemGestureAppendTouchRecognizer(int32_t gestureHandle, SystemGestureTouchRecognizer* recognizer) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureClose(int32_t gestureHandle) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    context->touchCount = 0;
    context->touchArea = {};
    context->touchAreaConfigured = false;
    context->handle = 0;
    return 0;
}

int APS5_VABI sceSystemGestureCreateTouchRecognizer(int32_t gestureHandle, SystemGestureTouchRecognizer* recognizer, int32_t type, const SystemGestureRectangle* rectangle, const void* param) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    (void)param;
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    RecognizerState state{};
    state.magic = RECOGNIZER_STATE_MAGIC;
    state.gestureType = type;
    state.hasRectangle = rectangle ? 1 : 0;
    const int savedErrno = errno;
    if (rectangle) {
        SystemGestureRectangle localRectangle{};
        const bool readRectangle = GuestCopyIn_nid_no_patch(&localRectangle, rectangle, sizeof(localRectangle));
        errno = savedErrno;
        if (!readRectangle) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
        state.rectangle = localRectangle;
    }
    const bool written = GuestCopyOut_nid_no_patch(recognizer, &state, sizeof(state));
    errno = savedErrno;
    if (!written) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureFinalizePrimitiveTouchRecognizer(void) {
    std::lock_guard lock(primitiveTouchMutex);
    gestureInitialized = false;
    return 0;
}

int APS5_VABI sceSystemGestureGetPrimitiveTouchEventByIndex(int32_t gestureHandle, uint32_t index, SystemGesturePrimitiveTouchEvent* event) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!event) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    const auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (index >= context->touchCount) return SCE_SYSTEM_GESTURE_ERROR_INDEX_OUT_OF_ARRAY;
    const SystemGesturePrimitiveTouchEvent ev = buildPrimitiveTouchEvent(context->touches[index]);
    const bool copied = GuestCopyOut_nid_no_patch(event, &ev, sizeof(ev));
    if (!copied) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(int32_t gestureHandle, uint16_t primitiveId, SystemGesturePrimitiveTouchEvent* event) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!event) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    const auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    const TrackedTouch* tracked = nullptr;
    for (std::size_t i = 0; i < context->touchCount; ++i) {
        if (context->touches[i].primitiveId == primitiveId) {
            tracked = &context->touches[i];
            break;
        }
    }
    if (!tracked) return static_cast<int>(0x80890005);
    const SystemGesturePrimitiveTouchEvent ev = buildPrimitiveTouchEvent(*tracked);
    const bool copied = GuestCopyOut_nid_no_patch(event, &ev, sizeof(ev));
    if (!copied) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureGetPrimitiveTouchEvents(int32_t gestureHandle, SystemGesturePrimitiveTouchEvent* eventBuffer, uint32_t capacityOfBuffer, uint32_t* numberOfEvent) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!eventBuffer || !capacityOfBuffer || !numberOfEvent) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    const auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    const std::uint32_t reported = static_cast<std::uint32_t>(std::min<std::size_t>(context->touchCount, capacityOfBuffer));
    std::uint32_t originalNumberOfEvent = 0;
    const int savedErrno = errno;
    if (!GuestCopyIn_nid_no_patch(&originalNumberOfEvent, numberOfEvent, sizeof(originalNumberOfEvent))) {
        errno = savedErrno;
        return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    }
    if (reported > 0) {
        std::array<SystemGesturePrimitiveTouchEvent, 4> events;
        for (std::uint32_t i = 0; i < reported; ++i) events[i] = buildPrimitiveTouchEvent(context->touches[i]);
        if (!GuestCopyOut_nid_no_patch(eventBuffer, events.data(), sizeof(SystemGesturePrimitiveTouchEvent) * reported)) {
            errno = savedErrno;
            return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
        }
    }
    if (!GuestCopyOut_nid_no_patch(numberOfEvent, &reported, sizeof(reported))) {
        errno = savedErrno;
        return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    }
    errno = savedErrno;
    return 0;
}

int APS5_VABI sceSystemGestureGetPrimitiveTouchEventsCount(int32_t gestureHandle) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    const auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    return static_cast<int>(context->touchCount);
}

int APS5_VABI sceSystemGestureGetTouchEventByEventID(int32_t gestureHandle, const SystemGestureTouchRecognizer* recognizer, uint32_t eventId, SystemGestureTouchEvent* event) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    (void)eventId;
    (void)event;
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return SCE_SYSTEM_GESTURE_ERROR_INDEX_OUT_OF_ARRAY;
}

int APS5_VABI sceSystemGestureGetTouchEventByIndex(int32_t gestureHandle, const SystemGestureTouchRecognizer* recognizer, uint32_t index, SystemGestureTouchEvent* event) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    (void)index;
    (void)event;
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return SCE_SYSTEM_GESTURE_ERROR_INDEX_OUT_OF_ARRAY;
}

int APS5_VABI sceSystemGestureGetTouchEvents(int32_t gestureHandle, const SystemGestureTouchRecognizer* recognizer, SystemGestureTouchEvent* eventBuffer, uint32_t capacityOfBuffer, uint32_t* numberOfEvent) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    (void)recognizer;
    (void)eventBuffer;
    (void)capacityOfBuffer;
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!numberOfEvent) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    const std::uint32_t count = 0;
    const bool copied = GuestCopyOut_nid_no_patch(numberOfEvent, &count, sizeof(count));
    if (!copied) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureGetTouchEventsCount(int32_t gestureHandle, const SystemGestureTouchRecognizer* recognizer) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    (void)recognizer;
    return findGestureContext(gestureHandle) != nullptr ? 0 : SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
}

int APS5_VABI sceSystemGestureGetTouchRecognizerInformation(int32_t gestureHandle, const SystemGestureTouchRecognizer* recognizer, SystemGestureTouchRecognizerInformation* information) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer || !information) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    RecognizerState state{};
    if (!loadRecognizerState(recognizer, state)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    if (state.magic != RECOGNIZER_STATE_MAGIC)
        throw std::runtime_error(std::string(__func__) + ": recognizer was not created by sceSystemGestureCreateTouchRecognizer");
    if (!state.hasRectangle)
        throw std::runtime_error(std::string(__func__) + ": recognizer was created without a rectangle");
    SystemGestureTouchRecognizerInformation info{};
    const int savedErrno = errno;
    if (!GuestCopyIn_nid_no_patch(&info, information, sizeof(info))) {
        errno = savedErrno;
        return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    }
    info.gesture_type = state.gestureType;
    info.rectangle = state.rectangle;
    info.updated_time = 0;
    if (!GuestCopyOut_nid_no_patch(information, &info, sizeof(info))) {
        errno = savedErrno;
        return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    }
    errno = savedErrno;
    return 0;
}

int APS5_VABI sceSystemGestureInitializePrimitiveTouchRecognizer() {
    std::lock_guard lock(primitiveTouchMutex);
    gestureInitialized = true;
    return 0;
}

int32_t APS5_VABI sceSystemGestureOpen(int32_t inputType, const void* param) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (inputType != 0 || param) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    for (std::size_t index = 0; index < gestureContexts.size(); ++index) {
        auto& context = gestureContexts[index];
        if (context.handle != 0) continue;
        ++gestureGeneration;
        if (gestureGeneration == 0) gestureGeneration = 1;
        context.touchCount = 0;
        context.touchArea = {};
        context.touchAreaConfigured = false;
        context.handle = static_cast<std::int32_t>(1191182336u + (static_cast<std::uint32_t>(gestureGeneration) << 8) + index);
        return context.handle;
    }
    return static_cast<int>(0x8089000A);
}

int APS5_VABI sceSystemGestureRemoveTouchRecognizer(int32_t gestureHandle, SystemGestureTouchRecognizer* recognizer) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureResetPrimitiveTouchRecognizer(int32_t gestureHandle) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    context->touchCount = 0;
    return 0;
}

int APS5_VABI sceSystemGestureResetTouchRecognizer(int32_t gestureHandle, SystemGestureTouchRecognizer* recognizer) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureUpdateAllTouchRecognizer(int32_t gestureHandle) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    return 0;
}

int APS5_VABI sceSystemGestureUpdatePrimitiveTouchRecognizer(int32_t gestureHandle, const SystemGestureTouchPadData* input) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!input) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    SystemGestureTouchPadData localInput{};
    const int savedErrno = errno;
    const bool readInput = GuestCopyIn_nid_no_patch(&localInput, input, sizeof(localInput));
    errno = savedErrno;
    if (!readInput || !localInput.pad_data_buffer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (localInput.report_number < 0 || localInput.report_number > 1) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    if (localInput.report_number == 1) {
        PadData report{};
        const bool readReport = GuestCopyIn_nid_no_patch(&report, localInput.pad_data_buffer, sizeof(report));
        errno = savedErrno;
        if (!readReport) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
        sampleReport(*context, report);
    }
    return 0;
}

int APS5_VABI sceSystemGestureUpdateTouchRecognizer(int32_t gestureHandle, SystemGestureTouchRecognizer* recognizer) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceSystemGestureUpdateTouchRecognizerRectangle(int32_t gestureHandle, SystemGestureTouchRecognizer* recognizer, const SystemGestureRectangle* rectangle) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!findGestureContext(gestureHandle)) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    if (!recognizer) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    if (!rectangle) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    RecognizerState state{};
    const int savedErrno = errno;
    const bool readState = GuestCopyIn_nid_no_patch(&state, recognizer, sizeof(state));
    errno = savedErrno;
    if (!readState) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    if (state.magic == RECOGNIZER_STATE_MAGIC) {
        SystemGestureRectangle localRectangle{};
        const bool readRectangle = GuestCopyIn_nid_no_patch(&localRectangle, rectangle, sizeof(localRectangle));
        errno = savedErrno;
        if (!readRectangle) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
        state.hasRectangle = 1;
        state.rectangle = localRectangle;
        const bool written = GuestCopyOut_nid_no_patch(recognizer, &state, sizeof(state));
        errno = savedErrno;
        if (!written) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    }
    return 0;
}

int APS5_VABI sceSystemGestureDebugGetVersion() {
    return 0x6a00;
}

}

extern "C" {

int APS5_VABI sceSystemGestureSetTouchAreaInformation(int32_t gestureHandle, const void* information) {
    std::lock_guard lock(primitiveTouchMutex);
    if (!gestureInitialized) return static_cast<int>(0x80890003);
    if (!information) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    auto* context = findGestureContext(gestureHandle);
    if (!context) return SCE_SYSTEM_GESTURE_ERROR_INVALID_HANDLE;
    std::array<std::uint8_t, TOUCH_AREA_SIZE> touchArea{};
    const bool readArea = GuestCopyIn_nid_no_patch(touchArea.data(), information, touchArea.size());
    if (!readArea) return SCE_SYSTEM_GESTURE_ERROR_INVALID_ARGUMENT;
    context->touchArea = touchArea;
    context->touchAreaConfigured = true;
    return 0;
}

}
