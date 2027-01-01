#include "prx/libSceMouse/include/Api.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libSceMouse/include/mouse_structs.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

struct AbsoluteRecord {
    std::uint64_t timestamp;
    std::uint8_t connected;
    std::uint8_t padding[3];
    std::uint32_t buttons;
    std::uint16_t x;
    std::uint16_t y;
    std::int32_t wheel;
    std::int32_t tilt;
    std::uint8_t reserved[12];
};
static_assert(sizeof(AbsoluteRecord) == 40);

using SetValueFn = int (APS5_VABI*)(std::int32_t, std::int32_t);
using ReadAbsoluteFn = int (APS5_VABI*)(std::int32_t, AbsoluteRecord*, std::int32_t);

template <typename Function>
Function Resolve(const char* name) {
#ifdef _WIN32
    void* symbol = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("libSceMouse.prx"), name));
#else
    void* symbol = dlsym(RTLD_DEFAULT, name);
#endif
    if (!symbol) {
        std::fprintf(stderr, "%s is not exported by libSceMouse\n", name);
        std::abort();
    }
    return reinterpret_cast<Function>(symbol);
}

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "mouse absolute position: %s\n", what);
    std::abort();
}

void Motion(std::int32_t x, std::int32_t y) {
    MouseInputEvent event{};
    event.x = x;
    event.y = y;
    MousePublishInput_nid_no_patch(event);
}

void Button(std::uint32_t button, bool pressed) {
    MouseInputEvent event{};
    event.button = button;
    event.pressed = pressed;
    MousePublishInput_nid_no_patch(event);
}

struct GuardedPages {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE, PAGE_NOACCESS));
        Require(base != nullptr, "guarded VirtualAlloc reserve failed");
        Require(VirtualAlloc(base, pageSize, MEM_COMMIT, PAGE_READWRITE) == base, "guarded VirtualAlloc commit failed");
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapping = mmap(nullptr, pageSize * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "guarded mmap failed");
        base = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(base, pageSize, PROT_READ | PROT_WRITE) == 0, "guarded mprotect failed");
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    void SetWritable(bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0, "guarded VirtualProtect failed");
#else
        Require(mprotect(base, pageSize, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0, "guarded mprotect failed");
#endif
    }

    template <typename T>
    T* AtEnd(std::size_t bytesBeforeBoundary) const {
        return reinterpret_cast<T*>(base + pageSize - bytesBeforeBoundary);
    }

    bool HasByte(std::size_t offset, std::size_t bytes, std::uint8_t value) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (base[offset + i] != value) return false;
        }
        return true;
    }
};

bool HasUntouchedGap(const AbsoluteRecord& record) {
    for (const std::uint8_t byte : record.padding) {
        if (byte != 0xA5) return false;
    }
    for (const std::uint8_t byte : record.reserved) {
        if (byte != 0xA5) return false;
    }
    return true;
}

void CheckCancelledRelativeMotion(ReadAbsoluteFn readAbsolute, AbsoluteRecord (&records)[64]) {
    MouseData relative[MOUSE_MAX_DATA_NUM]{};
    Button(1, true);
    Button(1, false);
    for (int i = 0; i < MOUSE_MAX_DATA_NUM; ++i) {
        Motion(1, 1);
        Motion(-1, -1);
    }
    Motion(5, 2);
    Require(sceMouseRead(MOUSE_HANDLE, relative, MOUSE_MAX_DATA_NUM) == 3 &&
                relative[0].buttons == 1 && relative[1].buttons == 0 && relative[1].x_axis == 0 &&
                relative[2].buttons == 0 && relative[2].x_axis == 5 && relative[2].y_axis == 2,
            "cancelled motion displaced a click or delayed the latest delta");
    Require(readAbsolute(MOUSE_HANDLE, records, MOUSE_MAX_DATA_NUM) == MOUSE_MAX_DATA_NUM &&
                records[MOUSE_MAX_DATA_NUM - 3].x == 1 && records[MOUSE_MAX_DATA_NUM - 2].x == 0 &&
                records[MOUSE_MAX_DATA_NUM - 1].x == 5,
            "relative cancellation changed individual absolute samples");

    Motion(1, 0);
    Motion(-1, 0);
    MouseInputEvent wheel{};
    wheel.wheel = 2;
    wheel.tilt = -1;
    MousePublishInput_nid_no_patch(wheel);
    Motion(3, 0);
    MouseInputEvent reset{};
    reset.resetButtons = true;
    MousePublishInput_nid_no_patch(reset);
    Motion(INT32_MAX, INT32_MIN);
    Motion(1, -1);
    Require(sceMouseRead(MOUSE_HANDLE, relative, MOUSE_MAX_DATA_NUM) == 5 &&
                relative[0].x_axis == 0 && relative[1].wheel == 2 && relative[1].tilt == -1 &&
                relative[2].x_axis == 3 && relative[3].x_axis == 0 &&
                relative[4].x_axis == INT32_MAX && relative[4].y_axis == INT32_MIN,
            "motion crossed a wheel or reset report or failed to saturate");
}

void CheckGuardedAbsoluteReads(ReadAbsoluteFn readAbsolute, AbsoluteRecord (&records)[64]) {
    GuardedPages guarded;
    std::memset(guarded.base, 0xA5, guarded.pageSize);

    MouseInputEvent connection{};
    connection.connectionChange = true;
    connection.connected = false;
    MousePublishInput_nid_no_patch(connection);
    errno = EINVAL;
    Require(readAbsolute(MOUSE_HANDLE, reinterpret_cast<AbsoluteRecord*>(0x10), 1) == MOUSE_ERROR_INVALID_ARG && errno == EINVAL,
            "disconnected read to unmapped pointer did not return INVALID_ARG preserving errno");
    guarded.SetWritable(false);
    errno = EACCES;
    Require(readAbsolute(MOUSE_HANDLE, reinterpret_cast<AbsoluteRecord*>(guarded.base), 1) == MOUSE_ERROR_INVALID_ARG && errno == EACCES &&
                guarded.HasByte(0, sizeof(AbsoluteRecord), 0xA5),
            "disconnected read wrote or accepted read-only output");
    guarded.SetWritable(true);
    errno = EDOM;
    Require(readAbsolute(MOUSE_HANDLE, guarded.AtEnd<AbsoluteRecord>(sizeof(AbsoluteRecord) - 4), 1) == MOUSE_ERROR_INVALID_ARG && errno == EDOM &&
                guarded.HasByte(guarded.pageSize - (sizeof(AbsoluteRecord) - 4), sizeof(AbsoluteRecord) - 4, 0xA5),
            "disconnected read partially wrote across page boundary");
    connection.connected = true;
    MousePublishInput_nid_no_patch(connection);
    Require(readAbsolute(MOUSE_HANDLE, records, 4) == 1 && records[0].connected == 1 && records[0].x == 100 && records[0].y == 100,
            "reconnecting after guarded disconnected read failed");

    Motion(12, 8);
    Button(1, true);
    Motion(5, -3);

    errno = EINVAL;
    Require(readAbsolute(MOUSE_HANDLE, reinterpret_cast<AbsoluteRecord*>(0x10), 4) == MOUSE_ERROR_INVALID_ARG && errno == EINVAL,
            "connected read to unmapped pointer did not return INVALID_ARG preserving errno");

    guarded.SetWritable(false);
    errno = EACCES;
    Require(readAbsolute(MOUSE_HANDLE, reinterpret_cast<AbsoluteRecord*>(guarded.base), 4) == MOUSE_ERROR_INVALID_ARG && errno == EACCES &&
                guarded.HasByte(0, sizeof(AbsoluteRecord) * 4, 0xA5),
            "connected read wrote or accepted read-only output");
    guarded.SetWritable(true);

    errno = EDOM;
    Require(readAbsolute(MOUSE_HANDLE, guarded.AtEnd<AbsoluteRecord>(sizeof(AbsoluteRecord)), 4) == MOUSE_ERROR_INVALID_ARG && errno == EDOM &&
                guarded.HasByte(guarded.pageSize - sizeof(AbsoluteRecord), sizeof(AbsoluteRecord), 0xA5),
            "connected multi-record read partially wrote across page boundary");

    constexpr std::size_t SplitBytes = sizeof(AbsoluteRecord) - sizeof(AbsoluteRecord::wheel) - sizeof(AbsoluteRecord::tilt) - sizeof(AbsoluteRecord::reserved);
    errno = ERANGE;
    Require(readAbsolute(MOUSE_HANDLE, guarded.AtEnd<AbsoluteRecord>(SplitBytes), 1) == MOUSE_ERROR_INVALID_ARG && errno == ERANGE &&
                guarded.HasByte(guarded.pageSize - SplitBytes, SplitBytes, 0xA5),
            "connected single-record read partially wrote head bytes when body crossed page boundary");

    std::memset(records, 0xA5, sizeof(records));
    Require(readAbsolute(MOUSE_HANDLE, records, 4) == 3, "failed guarded reads consumed queued absolute samples");
    Require(records[0].x == 112 && records[0].y == 108 && records[0].buttons == 0 && HasUntouchedGap(records[0]),
            "first recovered absolute record or padding/reserved was corrupted");
    Require(records[1].x == 112 && records[1].y == 108 && records[1].buttons == 1 && HasUntouchedGap(records[1]),
            "second recovered absolute record or padding/reserved was corrupted");
    Require(records[2].x == 117 && records[2].y == 105 && records[2].buttons == 1 && HasUntouchedGap(records[2]),
            "third recovered absolute record or padding/reserved was corrupted");
    Require(readAbsolute(MOUSE_HANDLE, records, 4) == 0, "queue was not drained after valid absolute read");
}

}

void CheckSpeedAndHand(SetValueFn setMode, ReadAbsoluteFn readAbsolute) {
    AbsoluteRecord records[64];
    Require(sceMouseOpen(1, 0, 0, nullptr) == MOUSE_HANDLE && readAbsolute(MOUSE_HANDLE, records, 64) == 1, "open for the speed failed");
    const auto moved = [&](std::int32_t dx, std::int32_t dy) {
        Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 500, 500) == MOUSE_OK, "reset for the speed failed");
        Motion(dx, dy);
        Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1, "the motion was not read");
        return std::pair<int, int>(records[0].x - 500, records[0].y - 500);
    };
    Require(moved(20, -3) == std::pair(20, -3), "the default speed changed the motion");
    struct { std::uint32_t speed; int one, two, five, sixteen; } const steps[]{
        {0, 1, 1, 2, 8}, {1, 1, 2, 2, 8}, {2, 1, 2, 5, 8}, {3, 1, 2, 5, 8}, {4, 1, 2, 5, 16},
        {5, 1, 4, 10, 32}, {6, 2, 4, 10, 32}, {7, 1, 8, 20, 64}, {8, 4, 8, 20, 64}};
    for (const auto& step : steps) {
        Require(sceMouseSetPointerSpeed(MOUSE_HANDLE, step.speed) == MOUSE_OK, "a speed was refused");
        Require(moved(1, -1) == std::pair(step.one, -step.one) && moved(2, -5) == std::pair(step.two, -step.five) && moved(-16, 16) == std::pair(-step.sixteen, step.sixteen),
                "a pointer speed did not scale the motion as firmware 13.42 does");
    }
    Require(sceMouseSetPointerSpeed(MOUSE_HANDLE, 8) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 500, 500) == MOUSE_OK, "set the fastest speed");
    Motion(10, 0);
    Require(sceMouseSetPointerSpeed(MOUSE_HANDLE, 4) == MOUSE_OK, "return to the default speed");
    Motion(10, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 2) == 2 && records[0].x == 540 && records[1].x == 550, "a speed changed motion from before it was set");
    Require(setMode(MOUSE_HANDLE, 1) == MOUSE_OK, "the precision mode was refused");
    for (const auto& [speed, distance] : {std::pair(4u, 247), std::pair(8u, 495), std::pair(0u, 24)}) {
        Require(sceMouseClose(MOUSE_HANDLE) == MOUSE_OK && sceMouseOpen(1, 0, 0, nullptr) == MOUSE_HANDLE && readAbsolute(MOUSE_HANDLE, records, 64) == 1, "reopen for the curve failed");
        Require(setMode(MOUSE_HANDLE, 1) == MOUSE_OK && sceMouseSetPointerSpeed(MOUSE_HANDLE, speed) == MOUSE_OK, "set the curve speed");
        Require(moved(100, 0) == std::pair(distance, 0), "a pointer speed did not scale the precise curve");
    }
    Require(sceMouseClose(MOUSE_HANDLE) == MOUSE_OK && sceMouseOpen(1, 0, 0, nullptr) == MOUSE_HANDLE && readAbsolute(MOUSE_HANDLE, records, 64) == 1, "reopen for the hand failed");
    Require(moved(20, 0) == std::pair(20, 0), "an open kept the speed of the closed handle");
    Button(1, true);
    Require(sceMouseSetHandType(MOUSE_HANDLE, 1) == MOUSE_OK, "the left hand was refused");
    Motion(1, 0);
    Button(4, true);
    Button(1, false);
    Button(2, true);
    Require(readAbsolute(MOUSE_HANDLE, records, 64) == 5, "the button samples were not read");
    Require(records[0].buttons == 1 && records[1].buttons == 2 && records[2].buttons == 6 && records[3].buttons == 4 && records[4].buttons == 5, "the left hand did not swap the two main buttons");
    Button(2, false);
    Button(4, false);
    Require(sceMouseSetHandType(MOUSE_HANDLE, 0) == MOUSE_OK && sceMouseClose(MOUSE_HANDLE) == MOUSE_OK, "close after the hand failed");
}

int main() {
    const auto setSize = Resolve<SetValueFn>("sceMouseSetAbsoluteVirtualScreenSize");
    const auto setMode = Resolve<SetValueFn>("sceMouseSetAbsoluteHighPrecisionMode");
    const auto readAbsolute = Resolve<ReadAbsoluteFn>("sceMouseReadAbsolutePosition");
    AbsoluteRecord records[64];

    Require(setSize(MOUSE_HANDLE, 9) == MOUSE_ERROR_NOT_INITIALIZED, "the screen size before initialization did not return NOT_INITIALIZED first");
    Require(setMode(MOUSE_HANDLE, 1) == MOUSE_ERROR_NOT_INITIALIZED, "the precision mode before initialization did not return NOT_INITIALIZED");
    Require(readAbsolute(MOUSE_HANDLE, nullptr, 0) == MOUSE_ERROR_NOT_INITIALIZED, "a read before initialization did not return NOT_INITIALIZED first");
    Require(sceMouseInit() == MOUSE_OK, "initialization failed");
    Require(setSize(MOUSE_HANDLE, 4) == MOUSE_ERROR_INVALID_ARG && setSize(MOUSE_HANDLE, -1) == MOUSE_ERROR_INVALID_ARG, "a size past 3 was not refused before the handle");
    Require(setSize(MOUSE_HANDLE, 1) == MOUSE_ERROR_INVALID_HANDLE, "the screen size of a closed handle was set");
    Require(setMode(MOUSE_HANDLE, 1) == MOUSE_ERROR_INVALID_HANDLE, "the precision mode of a closed handle was set");
    Require(readAbsolute(MOUSE_HANDLE, nullptr, 1) == MOUSE_ERROR_INVALID_ARG && readAbsolute(MOUSE_HANDLE, records, 0) == MOUSE_ERROR_INVALID_ARG && readAbsolute(MOUSE_HANDLE, records, 65) == MOUSE_ERROR_INVALID_ARG, "a bad read was not refused before the handle");
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == MOUSE_ERROR_INVALID_HANDLE, "a closed handle was read");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 5000, 0) == MOUSE_ERROR_INVALID_HANDLE, "a reset with a bad handle and a bad position did not return INVALID_HANDLE");

    Require(sceMouseOpen(1, 0, 0, nullptr) == MOUSE_HANDLE, "open failed");
    std::memset(records, 0xA5, sizeof(records));
    Require(readAbsolute(MOUSE_HANDLE, records, 64) == 1, "the sample queued at open was not read");
    Require(records[0].connected == 1 && records[0].x == 0 && records[0].y == 0, "the position does not start at the top-left corner");
    Require(records[0].padding[0] == 0xA5 && records[0].padding[2] == 0xA5 && records[0].reserved[0] == 0xA5 && records[0].reserved[11] == 0xA5, "bytes the console leaves alone were written");
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 0, "a read with no samples returned a record");

    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 1920, 0) == MOUSE_ERROR_INVALID_ARG, "x 1920 was taken at 1920x1080");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 1000, 500) == MOUSE_OK, "the reset failed");
    Require(setSize(MOUSE_HANDLE, 3) == MOUSE_OK, "the size 3840x2160 was refused");
    Button(1, true);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 2000 && records[0].y == 1000 && records[0].buttons == 1, "the position was not scaled to 3840x2160");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 3839, 2159) == MOUSE_OK, "the corner of 3840x2160 was refused");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 2000, 1000) == MOUSE_OK, "the reset at 3840x2160 failed");
    Require(setSize(MOUSE_HANDLE, 0) == MOUSE_OK, "the size 1280x720 was refused");
    Button(1, false);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 666 && records[0].y == 333 && records[0].buttons == 0, "the position was not scaled to 1280x720 with truncation");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 1280, 0) == MOUSE_ERROR_INVALID_ARG, "x 1280 was taken at 1280x720");

    Require(setSize(MOUSE_HANDLE, 1) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "returning to 1920x1080 failed");
    Motion(5, -3);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 105 && records[0].y == 97, "motion did not move the position one for one");
    Motion(-5000, 5000);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 0 && records[0].y == 1079, "the position was not clamped to the screen");
    MouseInputEvent wheel{};
    wheel.wheel = 2;
    wheel.tilt = -1;
    MousePublishInput_nid_no_patch(wheel);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].wheel == 2 && records[0].tilt == -1, "the wheel and tilt were not copied");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "the reset before the merge checks failed");
    Motion(1, 0);
    Motion(2, 0);
    Motion(4, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 3) == 3 && records[0].x == 101 && records[1].x == 103 && records[2].x == 107, "three samples read with num 3 did not give one record each");
    Motion(1, 0);
    Motion(2, 0);
    Motion(4, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 114, "three samples read with num 1 did not share one record with all their motion");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "the reset before the discarded record check failed");
    Motion(10, 0);
    Button(1, true);
    Motion(20, 0);
    Button(1, false);
    Motion(30, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 160 && records[0].buttons == 0,
            "motion from records discarded by num 1 did not move the absolute pointer");

    Require(setMode(MOUSE_HANDLE, 0x100) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "the precision mode was refused");
    Motion(1, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 101, "mode 0x100 did not keep its low byte 0, which is off");
    Require(setMode(MOUSE_HANDLE, 1) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "turning high precision on failed");
    Motion(1, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 100, "a delta of 1 moved a whole pixel in high precision");
    Motion(1, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 101, "the kept fraction was not added to the next delta");
    Motion(10, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 111, "a delta of 10 did not follow the curve");
    Motion(100, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 359 && records[0].y == 100, "a delta of 100 did not follow the curve");

    MouseData relative[64];
    const auto reopen = [&](const char* what) {
        Require(sceMouseClose(MOUSE_HANDLE) == MOUSE_OK && sceMouseOpen(1, 0, 0, nullptr) == MOUSE_HANDLE, what);
        Require(readAbsolute(MOUSE_HANDLE, records, 64) == 1 && sceMouseRead(MOUSE_HANDLE, relative, 64) == 1, what);
    };
    reopen("reopening for the relative cancellation check failed");
    CheckCancelledRelativeMotion(readAbsolute, records);
    reopen("reopening for the queued precision check failed");
    Require(setMode(MOUSE_HANDLE, 1) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "turning high precision on failed");
    for (int i = 0; i < 10; ++i) Motion(1, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 105, "ten queued deltas of 1 did not each go through the curve");
    reopen("reopening for the incremental precision check failed");
    Require(setMode(MOUSE_HANDLE, 1) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "turning high precision on failed");
    for (int i = 0; i < 10; ++i) {
        Motion(1, 0);
        Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1, "a delta read on its own gave no record");
    }
    Require(records[0].x == 105, "ten deltas of 1 read one at a time did not end where the queued ones did");

    Require(setMode(MOUSE_HANDLE, 0) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 0, 100) == MOUSE_OK, "the edge reset failed");
    Motion(-5, 0);
    Motion(5, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 5, "queued motion at the left edge was not clamped per sample");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 0, 100) == MOUSE_OK, "the edge reset failed");
    Motion(-5, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 0, "motion past the left edge was not clamped");
    Motion(5, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 5, "motion read one at a time at the edge did not end where the queued motion did");

    const auto fillAbsoluteQueue = [&](bool readEach) {
        Motion(-5, 2);
        if (readEach) Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1, "the first motion report was not read");
        for (int i = 0; i < MOUSE_MAX_DATA_NUM + 7; ++i) {
            Motion(1, 1);
            if (readEach) Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1, "a motion report was not read");
        }
    };
    for (int mode = 0; mode <= 1; ++mode) {
        reopen("reopening for the incremental queue check failed");
        Require(setMode(MOUSE_HANDLE, mode) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 0, 100) == MOUSE_OK,
                "preparing the incremental queue check failed");
        fillAbsoluteQueue(true);
        const auto incremental = records[0];
        reopen("reopening for the queued motion check failed");
        Require(setMode(MOUSE_HANDLE, mode) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 0, 100) == MOUSE_OK,
                "preparing the queued motion check failed");
        fillAbsoluteQueue(false);
        Require(readAbsolute(MOUSE_HANDLE, records, MOUSE_MAX_DATA_NUM) == MOUSE_MAX_DATA_NUM,
                "the absolute report queue did not keep its capacity");
        Require(records[MOUSE_MAX_DATA_NUM - 1].x == incremental.x && records[MOUSE_MAX_DATA_NUM - 1].y == incremental.y,
                "motion from evicted reports did not move the absolute pointer");
    }

    reopen("reopening for the reset after overflow check failed");
    fillAbsoluteQueue(false);
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 50, 50) == MOUSE_OK, "the reset after overflow failed");
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 &&
                records[0].x == 50 + MOUSE_MAX_DATA_NUM && records[0].y == 50 + MOUSE_MAX_DATA_NUM,
            "evicted motion changed the reset position");

    reopen("reopening for the disconnect after overflow check failed");
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "the reset before overflow failed");
    fillAbsoluteQueue(false);
    MouseInputEvent overflowConnection{};
    overflowConnection.connectionChange = true;
    overflowConnection.connected = false;
    MousePublishInput_nid_no_patch(overflowConnection);
    overflowConnection.connected = true;
    MousePublishInput_nid_no_patch(overflowConnection);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 100 && records[0].y == 100,
            "a reconnect applied evicted motion before a successful read");

    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "the reset before the size check failed");
    Motion(10, 0);
    Require(setSize(MOUSE_HANDLE, 3) == MOUSE_OK && readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 210 && records[0].y == 200, "a queued sample was not applied at the size in force when it was read");
    Require(setSize(MOUSE_HANDLE, 1) == MOUSE_OK && sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "returning to 1920x1080 failed");
    Motion(10, 0);
    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 50, 50) == MOUSE_OK && readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 60 && records[0].y == 50, "a queued sample did not move the position a later reset set");

    Require(sceMouseRead(MOUSE_HANDLE, relative, 64) >= 0, "draining sceMouseRead failed");
    Motion(7, 0);
    Require(sceMouseRead(MOUSE_HANDLE, relative, 1) == 1 && relative[0].x_axis == 7, "sceMouseRead did not get the motion");
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 67, "a relative read took the sample from the absolute reads");
    Motion(3, 0);
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == 1 && records[0].x == 70, "the absolute read missed the motion");
    Require(sceMouseRead(MOUSE_HANDLE, relative, 1) == 1 && relative[0].x_axis == 3, "an absolute read took the sample from sceMouseRead");

    Require(sceMouseResetAbsolutePosition(MOUSE_HANDLE, 100, 100) == MOUSE_OK, "reset before disconnect failed");
    Motion(20, 0);
    MouseInputEvent disconnect{};
    disconnect.connectionChange = true;
    disconnect.connected = false;
    MousePublishInput_nid_no_patch(disconnect);
    std::memset(records, 0xA5, sizeof(records));
    Require(readAbsolute(MOUSE_HANDLE, records, 4) == 1, "a disconnected mouse did not return one record");
    const AbsoluteRecord zero{};
    Require(std::memcmp(&records[0], &zero, sizeof(zero)) == 0 && records[1].connected == 0xA5, "a disconnected mouse did not return one zeroed record");

    disconnect.connected = true;
    MousePublishInput_nid_no_patch(disconnect);
    Require(readAbsolute(MOUSE_HANDLE, records, 4) == 1 && records[0].connected == 1 && records[0].x == 100 && records[0].y == 100,
            "a reconnected mouse replayed absolute motion from before disconnection");

    Motion(15, 0);
    disconnect.connected = false;
    MousePublishInput_nid_no_patch(disconnect);
    disconnect.connected = true;
    MousePublishInput_nid_no_patch(disconnect);
    Require(readAbsolute(MOUSE_HANDLE, records, 4) == 1 && records[0].connected == 1 && records[0].x == 100 && records[0].y == 100,
            "a reconnect before reading replayed stale absolute motion");

    CheckGuardedAbsoluteReads(readAbsolute, records);

    Require(sceMouseClose(MOUSE_HANDLE) == MOUSE_OK, "close failed");
    Require(readAbsolute(MOUSE_HANDLE, records, 1) == MOUSE_ERROR_INVALID_HANDLE, "a closed handle was read");
    CheckSpeedAndHand(setMode, readAbsolute);
    std::puts("mouse absolute position tests passed");
    return 0;
}
