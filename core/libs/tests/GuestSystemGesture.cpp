#include "prx/libSceSystemGesture/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static bool SameRectangle(const SystemGestureRectangle& left, const SystemGestureRectangle& right) {
    return std::memcmp(&left, &right, sizeof(SystemGestureRectangle)) == 0;
}

template <typename TCall>
static bool Throws(TCall call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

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

static void TestTouchRecognizerInformation(std::int32_t handle, int invalidArgument, int invalidHandle) {
    constexpr std::int32_t gestureType = 2;
    const SystemGestureRectangle area{10.0f, 20.0f, 300.0f, 400.0f, {}};
    const SystemGestureRectangle moved{40.0f, 50.0f, 60.0f, 70.0f, {}};

    SystemGestureTouchRecognizer recognizer{};
    Require(sceSystemGestureCreateTouchRecognizer(handle, &recognizer, gestureType, &area, nullptr) == 0);

    SystemGestureTouchRecognizerInformation information;
    std::memset(&information, 0x5a, sizeof(information));
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, &information) == 0);
    Require(information.gesture_type == gestureType);
    Require(SameRectangle(information.rectangle, area));
    Require(information.updated_time == 0);
    Require(std::all_of(std::begin(information.reserve), std::end(information.reserve), [](std::uint8_t value) { return value == 0x5a; }));

    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &recognizer, &moved) == 0);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, &information) == 0);
    Require(information.gesture_type == gestureType);
    Require(SameRectangle(information.rectangle, moved));

    Require(sceSystemGestureGetTouchRecognizerInformation(handle + 1, &recognizer, &information) == invalidHandle);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, nullptr, &information) == invalidArgument);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, nullptr) == invalidArgument);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, reinterpret_cast<SystemGestureTouchRecognizerInformation*>(0x10)) == invalidArgument);
    errno = EDOM;
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, reinterpret_cast<const SystemGestureTouchRecognizer*>(0x10), &information) == invalidArgument && errno == EDOM);

    SystemGestureTouchRecognizer uncreated{};
    Require(Throws([&] { sceSystemGestureGetTouchRecognizerInformation(handle, &uncreated, &information); }));

    SystemGestureTouchRecognizer withoutRectangle{};
    Require(sceSystemGestureCreateTouchRecognizer(handle, &withoutRectangle, gestureType, nullptr, nullptr) == 0);
    Require(Throws([&] { sceSystemGestureGetTouchRecognizerInformation(handle, &withoutRectangle, &information); }));
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &withoutRectangle, &area) == 0);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &withoutRectangle, &information) == 0);
    Require(SameRectangle(information.rectangle, area));
}

static void TestRectangleGuestMemory(std::int32_t handle, int invalidArgument, int invalidHandle) {
#ifdef _WIN32
    SYSTEM_INFO hostInfo{};
    GetSystemInfo(&hostInfo);
    const std::size_t page = hostInfo.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto page = static_cast<std::size_t>(pageSize);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    const SystemGestureRectangle area{10.0f, 20.0f, 30.0f, 40.0f, {}};
    const SystemGestureRectangle moved{50.0f, 60.0f, 70.0f, 80.0f, {}};
    SystemGestureTouchRecognizer recognizer{};
    Require(sceSystemGestureCreateTouchRecognizer(handle, &recognizer, 2, &area, nullptr) == 0);
    const auto original = recognizer;
    for (const auto offset : {page, page - sizeof(SystemGestureRectangle) / 2}) {
        const auto* bad = reinterpret_cast<const SystemGestureRectangle*>(memory + offset);
        Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle + 1, &recognizer, bad) == invalidHandle);
        errno = EDOM;
        Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &recognizer, bad) == invalidArgument && errno == EDOM);
        Require(std::memcmp(&recognizer, &original, sizeof(original)) == 0);
    }
    auto* exactRectangle = reinterpret_cast<SystemGestureRectangle*>(memory + page - sizeof(moved));
    std::memcpy(exactRectangle, &moved, sizeof(moved));
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    errno = EDOM;
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &recognizer, exactRectangle) == 0 && errno == EDOM);
    Require(std::memcmp(exactRectangle, &moved, sizeof(moved)) == 0);
    SystemGestureTouchRecognizerInformation information{};
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, &information) == 0);
    Require(SameRectangle(information.rectangle, moved));
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    auto* exactRecognizer = reinterpret_cast<SystemGestureTouchRecognizer*>(memory + page - sizeof(recognizer));
    std::memcpy(exactRecognizer, &original, sizeof(original));
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    errno = EDOM;
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, exactRecognizer, &moved) == invalidArgument && errno == EDOM);
    Require(std::memcmp(exactRecognizer, &original, sizeof(original)) == 0);
    for (const auto offset : {page, page - sizeof(std::uint64_t)}) {
        errno = EDOM;
        Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, reinterpret_cast<SystemGestureTouchRecognizer*>(memory + offset), &moved) == invalidArgument && errno == EDOM);
        errno = EDOM;
        Require(sceSystemGestureGetTouchRecognizerInformation(handle, reinterpret_cast<const SystemGestureTouchRecognizer*>(memory + offset), &information) == invalidArgument && errno == EDOM);
    }
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, exactRecognizer, &moved) == 0);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, exactRecognizer, &information) == 0);
    Require(SameRectangle(information.rectangle, moved));
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}

static PadData TouchReport(std::uint64_t timestamp, std::initializer_list<std::array<std::uint16_t, 3>> touches) {
    PadData report{};
    report.timestamp = timestamp;
    for (const auto& touch : touches) {
        if (report.touch_data_touch_num == 0) {
            report.touch_data_touch0_id = static_cast<std::uint8_t>(touch[0]);
            report.touch_data_touch0_x = touch[1];
            report.touch_data_touch0_y = touch[2];
        } else {
            report.touch_data_touch1_id = static_cast<std::uint8_t>(touch[0]);
            report.touch_data_touch1_x = touch[1];
            report.touch_data_touch1_y = touch[2];
        }
        ++report.touch_data_touch_num;
    }
    return report;
}

static int UpdateWithReports(std::int32_t handle, const PadData* reports, std::int32_t count) {
    SystemGestureTouchPadData input{};
    input.pad_handle = 1;
    input.report_number = count;
    input.pad_data_buffer = reports;
    return sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, &input);
}

static void TestInputGuestMemory(std::int32_t handle, int invalidArgument, int invalidHandle) {
#ifdef _WIN32
    SYSTEM_INFO hostInfo{};
    GetSystemInfo(&hostInfo);
    const std::size_t page = hostInfo.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto page = static_cast<std::size_t>(pageSize);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    constexpr std::int32_t gestureType = 4;
    const SystemGestureRectangle area{10.0f, 20.0f, 30.0f, 40.0f, {}};
    SystemGestureTouchRecognizer recognizer{};
    std::memset(&recognizer, 0x5a, sizeof(recognizer));
    const auto untouched = recognizer;
    for (const auto offset : {page, page - sizeof(SystemGestureRectangle) / 2}) {
        const auto* bad = reinterpret_cast<const SystemGestureRectangle*>(memory + offset);
        Require(sceSystemGestureCreateTouchRecognizer(handle + 1, &recognizer, gestureType, bad, nullptr) == invalidHandle);
        errno = EDOM;
        Require(sceSystemGestureCreateTouchRecognizer(handle, &recognizer, gestureType, bad, nullptr) == invalidArgument && errno == EDOM);
        Require(std::memcmp(&recognizer, &untouched, sizeof(recognizer)) == 0);
    }
    auto* exactRectangle = reinterpret_cast<SystemGestureRectangle*>(memory + page - sizeof(area));
    std::memcpy(exactRectangle, &area, sizeof(area));
    errno = EDOM;
    Require(sceSystemGestureCreateTouchRecognizer(handle, &recognizer, gestureType, exactRectangle, nullptr) == 0 && errno == EDOM);
    SystemGestureTouchRecognizerInformation information{};
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, &information) == 0);
    Require(information.gesture_type == gestureType);
    Require(SameRectangle(information.rectangle, area));

    auto* exactRecognizer = reinterpret_cast<SystemGestureTouchRecognizer*>(memory + page - sizeof(recognizer));
    std::memcpy(exactRecognizer, &untouched, sizeof(untouched));
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    errno = EDOM;
    Require(sceSystemGestureCreateTouchRecognizer(handle, exactRecognizer, gestureType, &area, nullptr) == invalidArgument && errno == EDOM);
    Require(std::memcmp(exactRecognizer, &untouched, sizeof(untouched)) == 0);
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    Require(sceSystemGestureCreateTouchRecognizer(handle, exactRecognizer, gestureType + 1, &area, nullptr) == 0);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, exactRecognizer, &information) == 0);
    Require(information.gesture_type == gestureType + 1);
    Require(SameRectangle(information.rectangle, area));

    Require(sceSystemGestureInitializePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
    const PadData pressed = TouchReport(9100, {{6, 111, 222}});
    SystemGestureTouchPadData input{};
    input.pad_handle = 1;
    input.report_number = 1;
    input.pad_data_buffer = &pressed;
    for (const auto offset : {page, page - sizeof(SystemGestureTouchPadData) / 2}) {
        input.pad_data_buffer = &pressed;
        errno = EDOM;
        Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, reinterpret_cast<const SystemGestureTouchPadData*>(memory + offset)) == invalidArgument && errno == EDOM);
    }
    auto* exactInput = reinterpret_cast<SystemGestureTouchPadData*>(memory + page - sizeof(input));
    std::memcpy(exactInput, &input, sizeof(input));
    errno = EDOM;
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, exactInput) == 0 && errno == EDOM);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    for (const auto offset : {page, page - sizeof(PadData) / 2}) {
        input.pad_data_buffer = reinterpret_cast<const PadData*>(memory + offset);
        errno = EDOM;
        Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, &input) == invalidArgument && errno == EDOM);
    }
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    errno = EDOM;
    Require(Faults([&] { sceSystemGestureSetTouchAreaInformation(handle, memory + page); }, "sceSystemGestureSetTouchAreaInformation") && errno == EDOM);
    errno = EDOM;
    Require(Faults([&] { sceSystemGestureSetTouchAreaInformation(handle, memory + page - 16); }, "sceSystemGestureSetTouchAreaInformation") && errno == EDOM);
    auto* exactArea = memory + page - 32;
    std::memset(exactArea, 0x5a, 32);
    errno = EDOM;
    Require(sceSystemGestureSetTouchAreaInformation(handle, exactArea) == 0 && errno == EDOM);
    errno = EDOM;
    Require(sceSystemGestureSetTouchAreaInformation(handle + 1, memory + page) == invalidHandle && errno == EDOM);
    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}

static SystemGesturePrimitiveTouchEvent SingleEvent(std::int32_t handle) {
    SystemGesturePrimitiveTouchEvent event;
    std::memset(&event, 0x5a, sizeof(event));
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle, 0, &event) == 0);
    return event;
}

static void TestPrimitiveTouchEvents(std::int32_t handle, int invalidArgument, int invalidHandle, int indexOutOfArray) {
    Require(sceSystemGestureInitializePrimitiveTouchRecognizer() == 0);

    const PadData pressed = TouchReport(1000, {{7, 480, 471}});
    Require(UpdateWithReports(handle, &pressed, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    SystemGesturePrimitiveTouchEvent event = SingleEvent(handle);
    Require(event.event_state == 1);
    Require(event.primitive_id == 7);
    Require(event.is_updated == 1);
    Require(event.pressed_position.x == 480.0f && event.pressed_position.y == 471.0f);
    Require(event.current_position.x == 480.0f && event.current_position.y == 471.0f);
    Require(event.delta_vector.x == 0.0f && event.delta_vector.y == 0.0f);
    Require(event.delta_time == 0 && event.elapsed_time == 0);

    const PadData moved = TouchReport(2000, {{7, 500, 480}});
    Require(UpdateWithReports(handle, &moved, 1) == 0);
    event = SingleEvent(handle);
    Require(event.event_state == 2);
    Require(event.is_updated == 1);
    Require(event.pressed_position.x == 480.0f && event.pressed_position.y == 471.0f);
    Require(event.current_position.x == 500.0f && event.current_position.y == 480.0f);
    Require(event.delta_vector.x == 20.0f && event.delta_vector.y == 9.0f);
    Require(event.delta_time == 1000 && event.elapsed_time == 1000);

    const PadData held = TouchReport(3000, {{7, 500, 480}});
    Require(UpdateWithReports(handle, &held, 1) == 0);
    event = SingleEvent(handle);
    Require(event.event_state == 2);
    Require(event.is_updated == 0);
    Require(event.delta_vector.x == 0.0f && event.delta_vector.y == 0.0f);
    Require(event.delta_time == 1000 && event.elapsed_time == 2000);

    const PadData released = TouchReport(4000, {});
    Require(UpdateWithReports(handle, &released, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    event = SingleEvent(handle);
    Require(event.event_state == 3);
    Require(event.is_updated == 1);
    Require(event.current_position.x == 500.0f && event.current_position.y == 480.0f);
    Require(event.delta_time == 1000 && event.elapsed_time == 3000);

    const PadData empty = TouchReport(5000, {});
    Require(UpdateWithReports(handle, &empty, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle, 0, &event) == indexOutOfArray);

    const PadData pair = TouchReport(6000, {{3, 100, 200}, {4, 300, 400}});
    Require(UpdateWithReports(handle, &pair, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 2);

    SystemGesturePrimitiveTouchEvent byId{};
    Require(sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(handle, 4, &byId) == 0);
    Require(byId.primitive_id == 4);
    Require(byId.current_position.x == 300.0f && byId.current_position.y == 400.0f);
    Require(sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(handle, 4, nullptr) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(handle, 4, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(0x10)) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(handle + 1, 4, &byId) == invalidHandle);
    Require(sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(handle, 9, &byId) == static_cast<int>(0x80890005));
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle + 1, 0, nullptr) == invalidArgument);

    std::array<SystemGesturePrimitiveTouchEvent, 2> events{};
    std::uint32_t reported = 7;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 1, &reported) == 0);
    Require(reported == 1);
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 0, &reported) == invalidArgument);
    Require(events[0].primitive_id == 3);
    reported = 7;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 2, &reported) == 0);
    Require(reported == 2 && events[1].primitive_id == 4);
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, nullptr, 2, &reported) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(0x10), 2, &reported) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 2, reinterpret_cast<uint32_t*>(0x10)) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle, 0, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(0x10)) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle, 2, &event) == indexOutOfArray);

    Require(UpdateWithReports(handle + 1, &pair, 1) == invalidHandle);
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, nullptr) == invalidArgument);
    SystemGestureTouchPadData withoutBuffer{};
    withoutBuffer.report_number = 1;
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, &withoutBuffer) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 2);

    const std::array<PadData, 2> sequence{TouchReport(7000, {{3, 110, 200}}), TouchReport(8000, {{3, 130, 210}})};
    Require(UpdateWithReports(handle, sequence.data(), 2) == invalidArgument);
    Require(UpdateWithReports(handle, sequence.data(), -1) == invalidArgument);
    Require(UpdateWithReports(handle, sequence.data(), 1) == 0);
    Require(UpdateWithReports(handle, sequence.data() + 1, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    event = SingleEvent(handle);
    Require(event.primitive_id == 3);
    Require(event.current_position.x == 130.0f && event.current_position.y == 210.0f);
    Require(event.delta_vector.x == 20.0f && event.delta_vector.y == 10.0f);

    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 0);

    const PadData backwardPressed = TouchReport(2000, {{8, 100, 120}});
    Require(UpdateWithReports(handle, &backwardPressed, 1) == 0);
    event = SingleEvent(handle);
    Require(event.event_state == 1 && event.delta_time == 0 && event.elapsed_time == 0);

    const PadData backwardMoved = TouchReport(1500, {{8, 110, 130}});
    Require(UpdateWithReports(handle, &backwardMoved, 1) == 0);
    event = SingleEvent(handle);
    Require(event.event_state == 2 && event.delta_time == 0 && event.elapsed_time == 0);

    const PadData forwardMoved = TouchReport(2500, {{8, 130, 150}});
    Require(UpdateWithReports(handle, &forwardMoved, 1) == 0);
    event = SingleEvent(handle);
    Require(event.event_state == 2 && event.delta_time == 1000 && event.elapsed_time == 500);

    const PadData backwardReleased = TouchReport(1800, {});
    Require(UpdateWithReports(handle, &backwardReleased, 1) == 0);
    event = SingleEvent(handle);
    Require(event.event_state == 3 && event.delta_time == 0 && event.elapsed_time == 0);

    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 0);

    Require(UpdateWithReports(handle, &pressed, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    Require(sceSystemGestureFinalizePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == static_cast<int>(0x80890003));
    Require(sceSystemGestureInitializePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
}

static void TestPrimitiveTouchEventOutputs(std::int32_t handle, int invalidArgument) {
    constexpr std::size_t eventSize = sizeof(SystemGesturePrimitiveTouchEvent);
#ifdef _WIN32
    SYSTEM_INFO hostInfo{};
    GetSystemInfo(&hostInfo);
    const std::size_t page = hostInfo.dwPageSize;
    auto* rwMemory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(rwMemory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(rwMemory + page, page, PAGE_NOACCESS, &previous) != 0);
    auto* roMemory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(roMemory != nullptr);
    std::memset(roMemory, 0x5a, page);
    Require(VirtualProtect(roMemory, page, PAGE_READONLY, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto page = static_cast<std::size_t>(pageSize);
    auto* rwMemory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(rwMemory != MAP_FAILED);
    Require(mprotect(rwMemory + page, page, PROT_NONE) == 0);
    auto* roMemory = static_cast<unsigned char*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(roMemory != MAP_FAILED);
    std::memset(roMemory, 0x5a, page);
    Require(mprotect(roMemory, page, PROT_READ) == 0);
#endif
    const auto allByte = [](const unsigned char* data, std::size_t size, unsigned char value) {
        return std::all_of(data, data + size, [value](unsigned char byte) { return byte == value; });
    };

    Require(sceSystemGestureInitializePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
    const PadData pair = TouchReport(12000, {{11, 100, 200}, {12, 300, 400}});
    Require(UpdateWithReports(handle, &pair, 1) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 2);

    std::array<SystemGesturePrimitiveTouchEvent, 2> events{};
    std::memset(events.data(), 0x5a, sizeof(events));
    const auto untouchedEvents = events;
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 2, reinterpret_cast<std::uint32_t*>(roMemory)) == invalidArgument && errno == EDOM);
    Require(std::memcmp(events.data(), untouchedEvents.data(), sizeof(events)) == 0);
    Require(allByte(roMemory, sizeof(std::uint32_t), 0x5a));

    auto* straddleCount = reinterpret_cast<std::uint32_t*>(rwMemory + page - 2);
    std::memset(rwMemory + page - 2, 0x5a, 2);
    std::memset(events.data(), 0x5a, sizeof(events));
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 2, straddleCount) == invalidArgument && errno == EDOM);
    Require(std::memcmp(events.data(), untouchedEvents.data(), sizeof(events)) == 0);
    Require(allByte(rwMemory + page - 2, 2, 0x5a));

    std::uint32_t count = 7;
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(roMemory), 2, &count) == invalidArgument && errno == EDOM);
    Require(count == 7);
    Require(allByte(roMemory, eventSize * 2, 0x5a));

    for (const std::size_t prefix : {std::size_t{16}, eventSize + 16}) {
        auto* straddleEvents = reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(rwMemory + page - prefix);
        std::memset(rwMemory + page - prefix, 0x5a, prefix);
        count = 7;
        errno = EDOM;
        Require(sceSystemGestureGetPrimitiveTouchEvents(handle, straddleEvents, 2, &count) == invalidArgument && errno == EDOM);
        Require(count == 7);
        Require(allByte(rwMemory + page - prefix, prefix, 0x5a));
    }

    auto* exactOneEvent = reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(rwMemory + page - eventSize);
    std::memset(exactOneEvent, 0x5a, eventSize);
    count = 7;
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, exactOneEvent, 1, &count) == 0 && errno == EDOM);
    Require(count == 1 && exactOneEvent[0].primitive_id == 11);

    auto* exactTwoEvents = reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(rwMemory + page - eventSize * 2);
    std::memset(exactTwoEvents, 0x5a, eventSize * 2);
    count = 7;
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, exactTwoEvents, 2, &count) == 0 && errno == EDOM);
    Require(count == 2 && exactTwoEvents[0].primitive_id == 11 && exactTwoEvents[1].primitive_id == 12);

    auto* exactCount = reinterpret_cast<std::uint32_t*>(rwMemory + page - sizeof(std::uint32_t));
    *exactCount = 7;
    std::memset(events.data(), 0x5a, sizeof(events));
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 2, exactCount) == 0 && errno == EDOM);
    Require(*exactCount == 2 && events[0].primitive_id == 11 && events[1].primitive_id == 12);

    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
    count = 7;
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(0x10), 2, &count) == 0 && errno == EDOM);
    Require(count == 0);

    std::memset(events.data(), 0x5a, sizeof(events));
    errno = EDOM;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, events.data(), 2, reinterpret_cast<std::uint32_t*>(roMemory)) == invalidArgument && errno == EDOM);
    Require(std::memcmp(events.data(), untouchedEvents.data(), sizeof(events)) == 0);

#ifdef _WIN32
    Require(VirtualFree(rwMemory, 0, MEM_RELEASE) != 0);
    Require(VirtualFree(roMemory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(rwMemory, page * 2) == 0);
    Require(munmap(roMemory, page) == 0);
#endif
}

static void TestCreateTouchRecognizer(std::int32_t handle, int invalidArgument, int invalidHandle) {
    constexpr std::int32_t gestureType = 5;
    const SystemGestureRectangle area{1.0f, 2.0f, 3.0f, 4.0f, {}};
    SystemGestureTouchRecognizer recognizer{};
    std::memset(&recognizer, 0x5a, sizeof(recognizer));
    SystemGestureTouchRecognizer untouched = recognizer;
    Require(sceSystemGestureCreateTouchRecognizer(handle + 1, &recognizer, gestureType, &area, nullptr) == invalidHandle);
    Require(std::memcmp(&recognizer, &untouched, sizeof(recognizer)) == 0);
    Require(sceSystemGestureCreateTouchRecognizer(handle, nullptr, gestureType, &area, nullptr) == invalidArgument);
    Require(sceSystemGestureCreateTouchRecognizer(handle + 1, nullptr, gestureType, &area, nullptr) == invalidHandle);
    Require(std::memcmp(&recognizer, &untouched, sizeof(recognizer)) == 0);
    Require(sceSystemGestureGetTouchEventsCount(handle, &recognizer) == 0);
    Require(sceSystemGestureGetTouchEventsCount(handle + 1, &recognizer) == invalidHandle);
}

static void TestNotInitialized(std::int32_t handle) {
    constexpr int notInitialized = static_cast<int>(0x80890003);
    SystemGestureTouchRecognizer recognizer{};
    SystemGestureRectangle rectangle{};
    SystemGestureTouchEvent event{};
    SystemGesturePrimitiveTouchEvent primitive{};
    SystemGestureTouchRecognizerInformation information{};
    SystemGestureTouchPadData input{};
    std::uint32_t count = 7;
    Require(sceSystemGestureFinalizePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureOpen(0, nullptr) == notInitialized);
    Require(sceSystemGestureOpen(1, nullptr) == notInitialized);
    Require(sceSystemGestureClose(handle) == notInitialized);
    Require(sceSystemGestureCreateTouchRecognizer(handle, &recognizer, 0, &rectangle, nullptr) == notInitialized);
    Require(sceSystemGestureAppendTouchRecognizer(handle, &recognizer) == notInitialized);
    Require(sceSystemGestureRemoveTouchRecognizer(handle, &recognizer) == notInitialized);
    Require(sceSystemGestureResetTouchRecognizer(handle, &recognizer) == notInitialized);
    Require(sceSystemGestureUpdateTouchRecognizer(handle, &recognizer) == notInitialized);
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &recognizer, &rectangle) == notInitialized);
    Require(sceSystemGestureUpdateAllTouchRecognizer(handle) == notInitialized);
    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == notInitialized);
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, &input) == notInitialized);
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(0, nullptr) == notInitialized);
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle, 0, &primitive) == notInitialized);
    Require(sceSystemGestureGetPrimitiveTouchEventByPrimitiveID(handle, 0, &primitive) == notInitialized);
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, &primitive, 1, &count) == notInitialized);
    Require(count == 7);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == notInitialized);
    Require(sceSystemGestureGetTouchEventByEventID(handle, &recognizer, 0, &event) == notInitialized);
    Require(sceSystemGestureGetTouchEventByIndex(handle, &recognizer, 0, &event) == notInitialized);
    Require(sceSystemGestureGetTouchEvents(handle, &recognizer, &event, 1, &count) == notInitialized);
    Require(count == 7);
    Require(sceSystemGestureGetTouchEventsCount(handle, &recognizer) == notInitialized);
    Require(sceSystemGestureGetTouchRecognizerInformation(handle, &recognizer, &information) == notInitialized);
    Require(sceSystemGestureInitializePrimitiveTouchRecognizer() == 0);
}

int main() {
    constexpr int invalidArgument = static_cast<int>(0x80890001);
    constexpr int invalidHandle = static_cast<int>(0x80890006);
    Require(sceSystemGestureOpen(0, nullptr) == static_cast<int>(0x80890003));
    Require(sceSystemGestureSetTouchAreaInformation(0, nullptr) == static_cast<int>(0x80890003));
    Require(sceSystemGestureGetTouchEventsCount(0, nullptr) == static_cast<int>(0x80890003));
    Require(sceSystemGestureInitializePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureOpen(1, nullptr) == invalidArgument);
    const std::int32_t handle = sceSystemGestureOpen(0, nullptr);

    std::array<unsigned char, 32> touchArea;
    touchArea.fill(0x5a);
    const auto originalTouchArea = touchArea;
    Require(sceSystemGestureSetTouchAreaInformation(handle, touchArea.data()) == 0);
    Require(touchArea == originalTouchArea);
    Require(sceSystemGestureSetTouchAreaInformation(handle, nullptr) == invalidArgument);
    Require(sceSystemGestureSetTouchAreaInformation(handle + 1, touchArea.data()) == invalidHandle);

    std::array<unsigned char, 64> buffer;
    buffer.fill(0x5a);
    const auto original = buffer;
    std::uint32_t count = 7;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(buffer.data()), 4, &count) == 0);
    Require(count == 0);
    Require(buffer == original);

    count = 7;
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(buffer.data()), 4, nullptr) == invalidArgument);
    Require(sceSystemGestureGetPrimitiveTouchEvents(handle + 1, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(buffer.data()), 4, &count) == invalidHandle);
    Require(count == 7);

    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 0);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle + 1) == invalidHandle);

    constexpr int indexOutOfArray = static_cast<int>(0x80890004);
    SystemGestureTouchRecognizer recognizer{};
    SystemGestureRectangle rectangle{};
    Require(sceSystemGestureGetTouchEventsCount(handle + 1, &recognizer) == invalidHandle);
    Require(sceSystemGestureGetTouchEventsCount(handle, &recognizer) == 0);
    count = 7;
    Require(sceSystemGestureGetTouchEvents(handle, &recognizer, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data()), 4, &count) == 0 && count == 0);
    Require(sceSystemGestureGetTouchEvents(handle, &recognizer, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data()), 4, nullptr) == invalidArgument);
    Require(sceSystemGestureGetTouchEvents(handle, &recognizer, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data()), 4, reinterpret_cast<uint32_t*>(0x10)) == invalidArgument);
    Require(sceSystemGestureGetTouchEvents(handle + 1, &recognizer, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data()), 4, &count) == invalidHandle);
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle, 0, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(buffer.data())) == indexOutOfArray);
    Require(sceSystemGestureGetPrimitiveTouchEventByIndex(handle + 1, 0, reinterpret_cast<SystemGesturePrimitiveTouchEvent*>(buffer.data())) == invalidHandle);
    Require(sceSystemGestureGetTouchEventByIndex(handle, &recognizer, 0, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data())) == indexOutOfArray);
    Require(sceSystemGestureGetTouchEventByIndex(handle + 1, &recognizer, 0, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data())) == invalidHandle);
    Require(sceSystemGestureGetTouchEventByIndex(handle, nullptr, 0, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data())) == invalidArgument);
    Require(sceSystemGestureGetTouchEventByEventID(handle, &recognizer, 0, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data())) == indexOutOfArray);
    Require(sceSystemGestureGetTouchEventByEventID(handle + 1, &recognizer, 0, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data())) == invalidHandle);
    Require(sceSystemGestureGetTouchEventByEventID(handle, nullptr, 0, reinterpret_cast<SystemGestureTouchEvent*>(buffer.data())) == invalidArgument);
    Require(buffer == original);

    Require(sceSystemGestureAppendTouchRecognizer(handle, &recognizer) == 0);
    Require(sceSystemGestureRemoveTouchRecognizer(handle, &recognizer) == 0);
    Require(sceSystemGestureResetTouchRecognizer(handle, &recognizer) == 0);
    Require(sceSystemGestureUpdateTouchRecognizer(handle, &recognizer) == 0);
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &recognizer, &rectangle) == 0);
    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle) == 0);
    Require(sceSystemGestureUpdateAllTouchRecognizer(handle) == 0);
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle, nullptr) == invalidArgument);
    Require(sceSystemGestureAppendTouchRecognizer(handle, nullptr) == invalidArgument);
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, &recognizer, nullptr) == invalidArgument);
    Require(sceSystemGestureAppendTouchRecognizer(handle + 1, &recognizer) == invalidHandle);
    Require(sceSystemGestureRemoveTouchRecognizer(handle, nullptr) == invalidArgument);
    Require(sceSystemGestureResetTouchRecognizer(handle, nullptr) == invalidArgument);
    Require(sceSystemGestureUpdateTouchRecognizer(handle, nullptr) == invalidArgument);
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle, nullptr, &rectangle) == invalidArgument);
    Require(sceSystemGestureRemoveTouchRecognizer(handle + 1, &recognizer) == invalidHandle);
    Require(sceSystemGestureResetTouchRecognizer(handle + 1, &recognizer) == invalidHandle);
    Require(sceSystemGestureUpdateTouchRecognizer(handle + 1, &recognizer) == invalidHandle);
    Require(sceSystemGestureUpdateTouchRecognizerRectangle(handle + 1, &recognizer, &rectangle) == invalidHandle);
    Require(sceSystemGestureResetPrimitiveTouchRecognizer(handle + 1) == invalidHandle);
    Require(sceSystemGestureUpdateAllTouchRecognizer(handle + 1) == invalidHandle);
    Require(sceSystemGestureUpdatePrimitiveTouchRecognizer(handle + 1, nullptr) == invalidArgument);

    Require(sceSystemGestureDebugGetVersion() == 0x6a00);
    TestTouchRecognizerInformation(handle, invalidArgument, invalidHandle);
    TestRectangleGuestMemory(handle, invalidArgument, invalidHandle);
    TestInputGuestMemory(handle, invalidArgument, invalidHandle);
    TestPrimitiveTouchEvents(handle, invalidArgument, invalidHandle, indexOutOfArray);
    TestCreateTouchRecognizer(handle, invalidArgument, invalidHandle);
    std::array<std::int32_t, 7> otherHandles{};
    for (auto& otherHandle : otherHandles) {
        otherHandle = sceSystemGestureOpen(0, nullptr);
        Require(otherHandle > 0 && otherHandle != handle);
        Require(sceSystemGestureGetPrimitiveTouchEventsCount(otherHandle) == 0);
    }
    Require(sceSystemGestureOpen(0, nullptr) == static_cast<int>(0x8089000A));
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == 1);
    Require(sceSystemGestureSetTouchAreaInformation(otherHandles[0], touchArea.data()) == 0);
    Require(sceSystemGestureClose(otherHandles[0]) == 0);
    Require(sceSystemGestureSetTouchAreaInformation(otherHandles[0], touchArea.data()) == invalidHandle);
    Require(sceSystemGestureClose(otherHandles[0]) == invalidHandle);
    const auto replacement = sceSystemGestureOpen(0, nullptr);
    Require(replacement > 0 && replacement != otherHandles[0]);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(otherHandles[0]) == invalidHandle);
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(replacement) == 0);
    Require(sceSystemGestureSetTouchAreaInformation(replacement, touchArea.data()) == 0);
    Require(sceSystemGestureClose(replacement) == 0);
    Require(sceSystemGestureSetTouchAreaInformation(replacement, touchArea.data()) == invalidHandle);
    for (std::size_t index = 1; index < otherHandles.size(); ++index) Require(sceSystemGestureClose(otherHandles[index]) == 0);
    TestNotInitialized(handle);
    TestPrimitiveTouchEventOutputs(handle, invalidArgument);
    Require(sceSystemGestureClose(handle) == 0);
    Require(sceSystemGestureFinalizePrimitiveTouchRecognizer() == 0);
    Require(sceSystemGestureSetTouchAreaInformation(handle, touchArea.data()) == static_cast<int>(0x80890003));
    Require(sceSystemGestureOpen(0, nullptr) == static_cast<int>(0x80890003));
    Require(sceSystemGestureClose(handle) == static_cast<int>(0x80890003));
    Require(sceSystemGestureGetPrimitiveTouchEventsCount(handle) == static_cast<int>(0x80890003));
    Require(sceSystemGestureAppendTouchRecognizer(handle, &recognizer) == static_cast<int>(0x80890003));
    Require(sceSystemGestureFinalizePrimitiveTouchRecognizer() == 0);
    return 0;
}
