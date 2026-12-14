#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceKeyboard/include/Api.hpp"
#include "prx/libSceKeyboard/include/KeyboardState.hpp"
#include "prx/libSceKeyboard/include/keyboard_structs.h"
#include "prx/libSceUserService/UserService.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int InitialUserId = 0x10000000;
constexpr std::uint8_t Sentinel = 0xa5;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::abort();
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = EIO;
}

class ScopedHostWriteHook {
public:
    explicit ScopedHostWriteHook(void (*hook)(std::uintptr_t, std::size_t)) {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(hook);
    }

    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }

    ScopedHostWriteHook(const ScopedHostWriteHook&) = delete;
    ScopedHostWriteHook& operator=(const ScopedHostWriteHook&) = delete;
};

class GuardedPair {
public:
    unsigned char* base = nullptr;
    std::size_t page = 0;

    GuardedPair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc failed");
        DWORD previous = 0;
        Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard failed");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "sysconf page size failed");
        page = static_cast<std::size_t>(pageSize);
        void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "mmap failed");
        base = static_cast<unsigned char*>(mapping);
        Require(mprotect(base + page, page, PROT_NONE) == 0, "mprotect guard failed");
#endif
    }

    ~GuardedPair() {
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "VirtualFree failed");
#else
        Require(munmap(base, page * 2) == 0, "munmap failed");
#endif
    }

    GuardedPair(const GuardedPair&) = delete;
    GuardedPair& operator=(const GuardedPair&) = delete;

    void SetWritable(bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        const DWORD prot = writable ? PAGE_READWRITE : PAGE_READONLY;
        Require(VirtualProtect(base, page, prot, &previous) != 0, "VirtualProtect toggle failed");
#else
        const int prot = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
        Require(mprotect(base, page, prot) == 0, "mprotect toggle failed");
#endif
    }

    void FillWritable(std::uint8_t value) {
        SetWritable(true);
        std::memset(base, value, page);
    }

    bool CheckRange(std::size_t offset, std::size_t length, std::uint8_t value) const {
        for (std::size_t i = 0; i < length; ++i) {
            if (base[offset + i] != value) return false;
        }
        return true;
    }
};

template <typename T>
T* AtOffset(GuardedPair& pair, std::size_t offset) {
    return reinterpret_cast<T*>(pair.base + offset);
}

void TestPreInitReadState(GuardedPair& pair) {
    ScopedHostWriteHook hook(ClobberErrno);
    for (const std::size_t offset : {pair.page - 1, pair.page - sizeof(KeyboardData) + 1}) {
        pair.FillWritable(Sentinel);
        errno = ENOENT;
        Require(sceKeyboardReadState(KEYBOARD_HANDLE, AtOffset<KeyboardData>(pair, offset)) == KEYBOARD_ERROR_INVALID_ARG,
                "pre-init ReadState straddling");
        Require(errno == ENOENT, "pre-init ReadState straddling errno");
    }

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    errno = ENOENT;
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, AtOffset<KeyboardData>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
            "pre-init ReadState read-only");
    Require(errno == ENOENT, "pre-init ReadState read-only errno");
    Require(pair.CheckRange(0, sizeof(KeyboardData), Sentinel), "pre-init ReadState read-only untouched");
    pair.SetWritable(true);

    KeyboardData data{};
    std::memset(&data, Sentinel, sizeof(data));
    errno = ENOENT;
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, &data) == KEYBOARD_ERROR_NOT_INITIALIZED,
            "pre-init ReadState writable");
    Require(errno == ENOENT, "pre-init ReadState writable errno");
    Require(data.length == 1 && data.timestamp == 0 && !data.connected, "pre-init ReadState cleared fields");
}

void TestPostInitReadState(GuardedPair& pair) {
    ScopedHostWriteHook hook(ClobberErrno);
    const std::array<std::size_t, 3> straddleOffsets{
        pair.page - 1,
        pair.page - sizeof(KeyboardData) / 2,
        pair.page - sizeof(KeyboardData) + 1,
    };
    for (const int handle : {KEYBOARD_HANDLE, KEYBOARD_SECOND_PORT_HANDLE, 42}) {
        for (const std::size_t offset : straddleOffsets) {
            pair.FillWritable(Sentinel);
            errno = ERANGE;
            Require(sceKeyboardReadState(handle, AtOffset<KeyboardData>(pair, offset)) == KEYBOARD_ERROR_INVALID_ARG,
                    "post-init ReadState straddling");
            Require(errno == ERANGE, "post-init ReadState straddling errno");
        }
        pair.FillWritable(Sentinel);
        pair.SetWritable(false);
        errno = ERANGE;
        Require(sceKeyboardReadState(handle, AtOffset<KeyboardData>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
                "post-init ReadState read-only");
        Require(errno == ERANGE, "post-init ReadState read-only errno");
        Require(pair.CheckRange(0, sizeof(KeyboardData), Sentinel), "post-init ReadState read-only untouched");
        pair.SetWritable(true);
    }

    KeyboardData invalidOut{};
    std::memset(&invalidOut, Sentinel, sizeof(invalidOut));
    errno = ERANGE;
    Require(sceKeyboardReadState(42, &invalidOut) == KEYBOARD_ERROR_INVALID_HANDLE, "post-init ReadState invalid handle");
    Require(errno == ERANGE, "post-init ReadState invalid handle errno");
    Require(invalidOut.length == 1 && invalidOut.timestamp == 0, "post-init ReadState invalid handle cleared");

    KeyboardData secondOut{};
    std::memset(&secondOut, Sentinel, sizeof(secondOut));
    errno = ERANGE;
    Require(sceKeyboardReadState(KEYBOARD_SECOND_PORT_HANDLE, &secondOut) == KEYBOARD_OK, "post-init ReadState second port");
    Require(errno == ERANGE, "post-init ReadState second port errno");
    Require(secondOut.length == 1, "post-init ReadState second port length");
}

void TestReadBounds(GuardedPair& pair) {
    KeyboardInputEvent event{};
    event.keyCode = 0x04;
    event.pressed = true;
    KeyboardPublishInput_nid_postfix(event);
    event.keyCode = 0x05;
    event.pressed = true;
    KeyboardPublishInput_nid_postfix(event);

    KeyboardData untouched[2]{};
    std::memset(untouched, Sentinel, sizeof(untouched));
    KeyboardData expected[2]{};
    std::memset(expected, Sentinel, sizeof(expected));
    for (const std::int32_t badNum : {0, -1, KEYBOARD_MAX_DATA_NUM + 1}) {
        Require(sceKeyboardRead(KEYBOARD_HANDLE, untouched, badNum) == KEYBOARD_ERROR_INVALID_ARG,
                "Read invalid num");
        Require(std::memcmp(untouched, expected, sizeof(untouched)) == 0, "Read invalid num untouched");
    }

    for (const std::size_t offset : {pair.page - 1, pair.page - sizeof(KeyboardData) + 1}) {
        pair.FillWritable(Sentinel);
        Require(sceKeyboardRead(KEYBOARD_HANDLE, AtOffset<KeyboardData>(pair, offset), 1) == KEYBOARD_ERROR_INVALID_ARG,
                "Read num=1 straddling");
    }

    const std::size_t twoOffset = pair.page - sizeof(KeyboardData) - 1;
    pair.FillWritable(Sentinel);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, AtOffset<KeyboardData>(pair, twoOffset), 2) == KEYBOARD_ERROR_INVALID_ARG,
            "Read num=2 straddling");

    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, AtOffset<KeyboardData>(pair, 0), 1) == KEYBOARD_ERROR_INVALID_ARG,
            "Read num=1 read-only");
    Require(pair.CheckRange(0, sizeof(KeyboardData), Sentinel), "Read num=1 read-only untouched");
    Require(sceKeyboardRead(KEYBOARD_HANDLE, AtOffset<KeyboardData>(pair, 0), 2) == KEYBOARD_ERROR_INVALID_ARG,
            "Read num=2 read-only");
    Require(pair.CheckRange(0, sizeof(KeyboardData) * 2, Sentinel), "Read num=2 read-only untouched");
    Require(sceKeyboardRead(KEYBOARD_SECOND_PORT_HANDLE, AtOffset<KeyboardData>(pair, 0), 1) == 0,
            "Read second port read-only returns 0");
    Require(pair.CheckRange(0, sizeof(KeyboardData), Sentinel), "Read second port read-only untouched");
    pair.SetWritable(true);

    KeyboardData out[2]{};
    Require(sceKeyboardRead(KEYBOARD_HANDLE, out, 2) == 2, "Read drained both queued events");
    Require(out[0].key_code[0] == 0x04 && out[1].key_code[0] == 0x04 && out[1].key_code[1] == 0x05,
            "Read preserved queued event payload");
}

void TestGetConnectionBounds(GuardedPair& pair) {
    for (const int handle : {KEYBOARD_HANDLE, KEYBOARD_SECOND_PORT_HANDLE}) {
        Require(sceKeyboardGetConnection(handle, AtOffset<bool>(pair, pair.page)) == KEYBOARD_ERROR_INVALID_ARG,
                "GetConnection guard page");
        pair.FillWritable(Sentinel);
        pair.SetWritable(false);
        Require(sceKeyboardGetConnection(handle, AtOffset<bool>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
                "GetConnection read-only");
        Require(pair.CheckRange(0, sizeof(bool), Sentinel), "GetConnection read-only untouched");
        pair.SetWritable(true);
    }

    bool firstConnected = false;
    bool secondConnected = true;
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &firstConnected) == KEYBOARD_OK && firstConnected,
            "GetConnection primary port true");
    Require(sceKeyboardGetConnection(KEYBOARD_SECOND_PORT_HANDLE, &secondConnected) == KEYBOARD_OK && !secondConnected,
            "GetConnection second port false");
}

void TestGetKey2CharBounds(GuardedPair& pair) {
    const std::array<std::size_t, 3> offsets{
        pair.page - 1,
        pair.page - 10,
        pair.page - sizeof(KeyboardCharData) + 1,
    };
    struct ArrangementCase {
        std::int32_t arrange;
        std::uint16_t keyCode;
        std::uint16_t expectedChar;
    };
    const std::array<ArrangementCase, 2> cases{{
        {KEYBOARD_ARRANGEMENT_101, 0x04, 'a'},
        {KEYBOARD_ARRANGEMENT_106, 0x89, 0x00A5},
    }};

    for (const int handle : {KEYBOARD_HANDLE, KEYBOARD_SECOND_PORT_HANDLE}) {
        for (const auto& item : cases) {
            for (const std::size_t offset : offsets) {
                pair.FillWritable(Sentinel);
                Require(sceKeyboardGetKey2Char(handle, item.arrange, 0, 0, item.keyCode,
                                               AtOffset<KeyboardCharData>(pair, offset)) == KEYBOARD_ERROR_INVALID_ARG,
                        "GetKey2Char straddling");
            }
            pair.FillWritable(Sentinel);
            pair.SetWritable(false);
            Require(sceKeyboardGetKey2Char(handle, item.arrange, 0, 0, item.keyCode,
                                           AtOffset<KeyboardCharData>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
                    "GetKey2Char read-only");
            Require(pair.CheckRange(0, sizeof(KeyboardCharData), Sentinel), "GetKey2Char read-only untouched");
            pair.SetWritable(true);

            KeyboardCharData valid{};
            Require(sceKeyboardGetKey2Char(handle, item.arrange, 0, 0, item.keyCode, &valid) == KEYBOARD_OK,
                    "GetKey2Char valid");
            Require(valid.processed && valid.length == 1 && valid.char_code == item.expectedChar,
                    "GetKey2Char valid output");
        }
    }

    for (const std::size_t offset : offsets) {
        pair.FillWritable(Sentinel);
        Require(sceKeyboardGetKey2Char(42, KEYBOARD_ARRANGEMENT_101, 0, 0, 0x04,
                                       AtOffset<KeyboardCharData>(pair, offset)) == KEYBOARD_ERROR_INVALID_HANDLE,
                "GetKey2Char invalid handle straddling");
        Require(pair.CheckRange(offset, pair.page - offset, Sentinel), "GetKey2Char invalid handle untouched");
    }
}

void TestDebugGetDeviceIdBounds(GuardedPair& pair) {
    const std::array<std::size_t, 2> offsets{pair.page - 1, pair.page - 3};

    for (const std::size_t offset : offsets) {
        pair.FillWritable(Sentinel);
        Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, AtOffset<std::int32_t>(pair, offset)) == KEYBOARD_ERROR_INVALID_ARG,
                "DebugGetDeviceId connected straddling");
    }
    pair.FillWritable(Sentinel);
    pair.SetWritable(false);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, AtOffset<std::int32_t>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
            "DebugGetDeviceId connected read-only");
    Require(pair.CheckRange(0, sizeof(std::int32_t), Sentinel), "DebugGetDeviceId connected read-only untouched");
    pair.SetWritable(true);

    std::int32_t id = 0;
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &id) == KEYBOARD_OK && id == KEYBOARD_DEVICE_ID,
            "DebugGetDeviceId connected valid");

    {
        ScopedHostWriteHook hook(ClobberErrno);
        for (const int handle : {42, KEYBOARD_SECOND_PORT_HANDLE}) {
            for (const std::size_t offset : offsets) {
                pair.FillWritable(Sentinel);
                errno = EAGAIN;
                Require(sceKeyboardDebugGetDeviceId(handle, AtOffset<std::int32_t>(pair, offset)) == KEYBOARD_ERROR_INVALID_ARG,
                        "DebugGetDeviceId invalid handle straddling");
                Require(errno == EAGAIN, "DebugGetDeviceId invalid handle straddling errno");
            }
            pair.FillWritable(Sentinel);
            pair.SetWritable(false);
            errno = EAGAIN;
            Require(sceKeyboardDebugGetDeviceId(handle, AtOffset<std::int32_t>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
                    "DebugGetDeviceId invalid handle read-only");
            Require(errno == EAGAIN, "DebugGetDeviceId invalid handle read-only errno");
            Require(pair.CheckRange(0, sizeof(std::int32_t), Sentinel),
                    "DebugGetDeviceId invalid handle read-only untouched");
            pair.SetWritable(true);

            id = 0;
            errno = EAGAIN;
            Require(sceKeyboardDebugGetDeviceId(handle, &id) == KEYBOARD_ERROR_INVALID_HANDLE && id == -1,
                    "DebugGetDeviceId invalid handle valid buffer");
            Require(errno == EAGAIN, "DebugGetDeviceId invalid handle valid errno");
        }

        Require(sceKeyboardDisconnectAll() == KEYBOARD_OK, "DisconnectAll");
        for (const std::size_t offset : offsets) {
            pair.FillWritable(Sentinel);
            errno = EAGAIN;
            Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, AtOffset<std::int32_t>(pair, offset)) == KEYBOARD_ERROR_INVALID_ARG,
                    "DebugGetDeviceId disconnected straddling");
            Require(errno == EAGAIN, "DebugGetDeviceId disconnected straddling errno");
        }
        pair.FillWritable(Sentinel);
        pair.SetWritable(false);
        errno = EAGAIN;
        Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, AtOffset<std::int32_t>(pair, 0)) == KEYBOARD_ERROR_INVALID_ARG,
                "DebugGetDeviceId disconnected read-only");
        Require(errno == EAGAIN, "DebugGetDeviceId disconnected read-only errno");
        Require(pair.CheckRange(0, sizeof(std::int32_t), Sentinel),
                "DebugGetDeviceId disconnected read-only untouched");
        pair.SetWritable(true);

        id = 0;
        errno = EAGAIN;
        Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &id) == KEYBOARD_ERROR_INVALID_HANDLE && id == -1,
                "DebugGetDeviceId disconnected valid buffer");
        Require(errno == EAGAIN, "DebugGetDeviceId disconnected valid errno");
    }
}

}

int main() {
    GuardedPair pair;
    TestPreInitReadState(pair);

    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_OK, "sceUserServiceInitialize");
    Require(sceKeyboardInit() == KEYBOARD_OK, "sceKeyboardInit");
    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_OK, "user service init");
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE, "sceKeyboardOpen primary");
    Require(sceKeyboardOpen(InitialUserId, 0, 1, nullptr) == KEYBOARD_SECOND_PORT_HANDLE, "sceKeyboardOpen secondary");
    KeyboardData initial{};
    Require(sceKeyboardRead(KEYBOARD_HANDLE, &initial, 1) == 1, "drain initial snapshot");

    TestPostInitReadState(pair);
    TestReadBounds(pair);
    TestGetConnectionBounds(pair);
    TestGetKey2CharBounds(pair);
    TestDebugGetDeviceIdBounds(pair);

    Require(sceKeyboardClose(KEYBOARD_SECOND_PORT_HANDLE) == KEYBOARD_OK, "sceKeyboardClose secondary");
    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK, "sceKeyboardClose primary");
    return 0;
}
