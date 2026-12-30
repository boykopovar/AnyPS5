#include "prx/libSceKeyboard/include/Api.hpp"
#include "prx/libSceKeyboard/include/keyboard_structs.h"
#include "prx/libSceKeyboard/include/KeyboardState.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libSceVideoOut/include/KeyboardInput.hpp"
#include "SDL_events.h"
#include "SDL_keyboard.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int InitialUserId = 0x10000000;

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: keyboard assertion failed\n", location.file_name(), location.line());
    std::abort();
}

class GuardedOutput {
public:
    unsigned char* data = nullptr;
    std::size_t page = 0;

    GuardedOutput() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        data = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(data + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0);
        page = static_cast<std::size_t>(pageSize);
        auto* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        data = static_cast<unsigned char*>(mapping);
        Require(mprotect(data + page, page, PROT_NONE) == 0);
#endif
    }

    void ProtectFirstReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(data, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, page, PROT_READ) == 0);
#endif
    }

    ~GuardedOutput() {
#ifdef _WIN32
        Require(VirtualFree(data, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(data, page * 2) == 0);
#endif
    }

    GuardedOutput(const GuardedOutput&) = delete;
    GuardedOutput& operator=(const GuardedOutput&) = delete;
};

static void CheckGuardedOutputs() {
    GuardedOutput memory;
    KeyboardInputEvent event{};
    event.keyCode = 0x05;
    event.pressed = true;
    KeyboardPublishInput_nid_postfix(event);
    event.pressed = false;
    KeyboardPublishInput_nid_postfix(event);

    auto* unmapped = reinterpret_cast<KeyboardData*>(std::uintptr_t{1});
    auto* crossing = reinterpret_cast<KeyboardData*>(memory.data + memory.page - sizeof(KeyboardData));
    const int previousErrno = errno;
    errno = ERANGE;
    Require(sceKeyboardRead(KEYBOARD_HANDLE, unmapped, 2) == KEYBOARD_ERROR_INVALID_ARG && errno == ERANGE);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, crossing, 2) == KEYBOARD_ERROR_INVALID_ARG && errno == ERANGE);
    KeyboardData output[2]{};
    Require(sceKeyboardRead(KEYBOARD_HANDLE, output, 2) == 2);
    Require(output[0].key_code[0] == 0x05 && output[1].key_code[0] == 0);
    Require(output[0].timestamp <= output[1].timestamp);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, output, 1) == 0);

    Require(sceKeyboardReadState(KEYBOARD_HANDLE, unmapped) == KEYBOARD_ERROR_INVALID_ARG && errno == ERANGE);
    memory.ProtectFirstReadOnly();
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, reinterpret_cast<KeyboardData*>(memory.data)) == KEYBOARD_ERROR_INVALID_ARG && errno == ERANGE);
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, output) == KEYBOARD_OK);
    Require(output[0].connected && output[0].key_code[0] == 0);
    errno = previousErrno;
}

static SDL_Event KeyEvent(Uint32 type, SDL_Scancode scancode, Uint16 mod = 0, Uint8 repeat = 0) {
    SDL_Event event{};
    event.type = type;
    event.key.windowID = 7;
    event.key.repeat = repeat;
    event.key.keysym.scancode = scancode;
    event.key.keysym.mod = mod;
    return event;
}

static std::uint16_t Char(std::uint32_t led, std::uint32_t modifierKey, std::uint16_t keyCode, std::int32_t arrange = KEYBOARD_ARRANGEMENT_101) {
    KeyboardCharData data{};
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, arrange, led, modifierKey, keyCode, &data) == KEYBOARD_OK);
    Require(data.processed ? data.char_code != 0 : data.char_code == keyCode);
    Require(data.length == (data.processed ? 1 : 0));
    return data.processed ? data.char_code : 0;
}

static std::uint16_t Jis(std::uint32_t modifierKey, std::uint16_t keyCode, std::uint32_t led = 0) {
    return Char(led, modifierKey, keyCode, KEYBOARD_ARRANGEMENT_106);
}

static void CheckInvalidKeys(bool opened) {
    constexpr std::uint16_t invalidKeys[] = {0, 1, 2, 3, 232, 255, 256, 65535};
    for (const auto key : invalidKeys) {
        for (const auto handle : {KEYBOARD_HANDLE, 42}) {
            KeyboardCharData data;
            std::memset(&data, 0xa5, sizeof(data));
            unsigned char before[sizeof(data)];
            std::memcpy(before, &data, sizeof(data));
            Require(sceKeyboardGetKey2Char(handle, KEYBOARD_ARRANGEMENT_101, 0, 0, key, &data) == KEYBOARD_ERROR_INVALID_ARG);
            Require(std::memcmp(&data, before, sizeof(data)) == 0);
            Require(sceKeyboardGetKey2Char(handle, KEYBOARD_ARRANGEMENT_106, KEYBOARD_LED_KANA, 0, key, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
        }
    }
    for (const auto key : {std::uint16_t{4}, std::uint16_t{231}}) {
        KeyboardCharData data{};
        const auto expected = opened ? KEYBOARD_OK : KEYBOARD_ERROR_INVALID_HANDLE;
        Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, KEYBOARD_ARRANGEMENT_101, 0, 0, key, &data) == expected);
    }
}

static void CheckUnconvertedKeys() {
    constexpr std::uint16_t unconvertedKeys[] = {0x29, 0x39, 0x3a, 0x4f, 0x59, 0x88, 0xe0, 0xe7};
    for (const auto arrange : {KEYBOARD_ARRANGEMENT_101, KEYBOARD_ARRANGEMENT_106}) {
        for (const auto key : unconvertedKeys) {
            KeyboardCharData data{};
            Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, arrange, 0, 0, key, &data) == KEYBOARD_OK);
            Require(!data.processed && data.char_code == key);
        }
    }
}

static void CheckKanaLed() {
    for (const auto arrange : {KEYBOARD_ARRANGEMENT_101, KEYBOARD_ARRANGEMENT_106}) {
        for (const auto modifier : {std::uint8_t{0}, std::uint8_t{KEYBOARD_MOD_LEFT_SHIFT}, std::uint8_t{KEYBOARD_MOD_RIGHT_SHIFT}}) {
            for (const auto led : {std::uint8_t{0}, std::uint8_t{KEYBOARD_LED_NUM_LOCK | KEYBOARD_LED_CAPS_LOCK}}) {
                for (std::uint16_t key = 4; key <= 231; ++key) {
                    KeyboardCharData withoutKana{};
                    KeyboardCharData withKana{};
                    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, arrange, led, modifier, key, &withoutKana) == KEYBOARD_OK);
                    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, arrange, led | KEYBOARD_LED_KANA, modifier, key, &withKana) == KEYBOARD_OK);
                    Require(withKana.processed == withoutKana.processed);
                    Require(withKana.length == withoutKana.length && withKana.char_code == withoutKana.char_code);
                }
            }
        }
    }
}

static void CheckHistoryWrap() {
    for (std::uint16_t key = 0x04; key < 0x04 + 20; ++key) {
        KeyboardInputEvent event{};
        event.keyCode = key;
        event.pressed = true;
        KeyboardPublishInput_nid_postfix(event);
        event.pressed = false;
        KeyboardPublishInput_nid_postfix(event);
    }

    KeyboardData data[16]{};
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 5) == 5);
    Require(data[5].timestamp == 0);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data + 5, 7) == 7);
    Require(data[12].timestamp == 0);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data + 12, 4) == 4);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    for (int index = 0; index < 16; ++index) {
        Require(data[index].connected && data[index].length == 1);
        Require(data[index].key_code[0] == (index % 2 == 0 ? 0x10 + index / 2 : 0));
        if (index > 0) Require(data[index - 1].timestamp <= data[index].timestamp);
    }
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, data) == KEYBOARD_OK);
    Require(data[0].connected && data[0].length == 1 && data[0].key_code[0] == 0);
}

static void CheckClosedLockState() {
    KeyboardInput input;
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_CAPSLOCK, KMOD_CAPS), 7);
    input.HandleEvent(KeyEvent(SDL_KEYUP, SDL_SCANCODE_CAPSLOCK, KMOD_CAPS), 7);
    for (const bool caps : {false, true}) {
        Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK);
        const Uint16 mod = caps ? KMOD_CAPS : 0;
        input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_CAPSLOCK, mod), 7);
        input.HandleEvent(KeyEvent(SDL_KEYUP, SDL_SCANCODE_CAPSLOCK, mod), 7);
        input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_LSHIFT, mod | KMOD_LSHIFT), 7);
        input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_A, mod | KMOD_LSHIFT), 7);

        Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE);
        KeyboardData sample{};
        KeyboardData state{};
        Require(sceKeyboardRead(KEYBOARD_HANDLE, &sample, 1) == 1);
        Require(sceKeyboardRead(KEYBOARD_HANDLE, &sample, 1) == 0);
        Require(sceKeyboardReadState(KEYBOARD_HANDLE, &state) == KEYBOARD_OK);
        for (const auto& data : {sample, state}) {
            Require(data.led == (caps ? KEYBOARD_LED_CAPS_LOCK : 0));
            Require(data.connected && data.length == 1 && data.key_code[0] == 0 && data.modifier_key == 0);
        }
        input.HandleEvent(KeyEvent(SDL_KEYUP, SDL_SCANCODE_A, mod | KMOD_LSHIFT), 7);
        input.HandleEvent(KeyEvent(SDL_KEYUP, SDL_SCANCODE_LSHIFT, mod), 7);
        Require(sceKeyboardRead(KEYBOARD_HANDLE, &sample, 1) == 0);
    }
    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK);
    Require(sceKeyboardDisconnectAll() == KEYBOARD_OK);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_A), 7);
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE);
    KeyboardData state{};
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, &state) == KEYBOARD_OK);
    Require(!state.connected && state.led == KEYBOARD_LED_CAPS_LOCK);
    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK);
}

int main() {
    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_OK);
    KeyboardData data[16]{};
    KeyboardCharData charData{};
    bool connected = false;
    std::int32_t deviceId = 0;
    unsigned char clearedState[sizeof(KeyboardData)]{};
    clearedState[offsetof(KeyboardData, length)] = 1;
    Require(sceKeyboardReadState(42, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    std::memset(data, 0xa5, sizeof(data[0]));
    Require(sceKeyboardReadState(42, data) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(std::memcmp(data, clearedState, sizeof(data[0])) == 0);
    Require(sceKeyboardRead(42, nullptr, 0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &deviceId) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardOpen(1, 0, 0, nullptr) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardConnectPort(0, 0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardDebugGetDeviceId(0, nullptr) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardDeviceOpen(0, 0, 0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardDisconnectDevice(0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardDisconnectPort(0, 0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardGetDeviceInfo(0, nullptr) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardGetHandle(0, 0, 0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardMbusInit() == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardSetProcessFocus(nullptr) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardSetProcessPrivilege(0) == KEYBOARD_ERROR_NOT_INITIALIZED);
    Require(sceKeyboardInit() == KEYBOARD_OK);
    Require(sceKeyboardInit() == KEYBOARD_OK);
    std::memset(data, 0xa5, sizeof(data[0]));
    Require(sceKeyboardReadState(42, data) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(std::memcmp(data, clearedState, sizeof(data[0])) == 0);
    CheckInvalidKeys(false);
    Require(sceKeyboardOpen(1, 0, 2, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardOpen(1, 0, -1, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardOpen(1, 1, 0, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardOpen(1, 1, 1, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardOpen(0, 0, 1, nullptr) == KEYBOARD_ERROR_UNKNOWN_USER);
    Require(sceKeyboardOpen(-1, 0, 1, nullptr) == KEYBOARD_ERROR_INVALID_USER_ID);
    Require(sceKeyboardClose(KEYBOARD_SECOND_PORT_HANDLE) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardGetConnection(KEYBOARD_SECOND_PORT_HANDLE, &connected) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, KEYBOARD_ARRANGEMENT_101, 0, 0, 0x04, &charData) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, 2, 0, 0, 0x04, &charData) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, KEYBOARD_ARRANGEMENT_101, 0, 0, 0x04, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetKey2Char(0x7fff, 2, 0, 0, 0x04, &charData) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetKey2Char(0x7fff, KEYBOARD_ARRANGEMENT_106, 0, 0, 0x04, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardOpen(-1, 0, 0, nullptr) == KEYBOARD_ERROR_INVALID_USER_ID);
    Require(sceKeyboardOpen(0, 0, 0, nullptr) == KEYBOARD_ERROR_UNKNOWN_USER);
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 0) == KEYBOARD_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId + 1, 0, 0) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 1, 0) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 1) == KEYBOARD_ERROR_NO_HANDLE);
    CheckInvalidKeys(true);
    CheckUnconvertedKeys();
    CheckKanaLed();
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_ERROR_ALREADY_OPENED);
    Require(sceKeyboardOpen(InitialUserId, 0, 1, nullptr) == KEYBOARD_SECOND_PORT_HANDLE);
    Require(sceKeyboardOpen(InitialUserId, 0, 1, nullptr) == KEYBOARD_ERROR_ALREADY_OPENED);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 1) == KEYBOARD_SECOND_PORT_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId + 1, 0, 1) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 1, 1) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 0) == KEYBOARD_HANDLE);
    bool secondConnected = true;
    Require(sceKeyboardGetConnection(KEYBOARD_SECOND_PORT_HANDLE, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetConnection(KEYBOARD_SECOND_PORT_HANDLE, &secondConnected) == KEYBOARD_OK && !secondConnected);
    KeyboardData secondData{};
    secondData.connected = true;
    secondData.key_code[0] = 0x04;
    Require(sceKeyboardRead(KEYBOARD_SECOND_PORT_HANDLE, nullptr, 1) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardRead(KEYBOARD_SECOND_PORT_HANDLE, &secondData, 1) == 0 && secondData.connected && secondData.key_code[0] == 0x04);
    Require(sceKeyboardReadState(KEYBOARD_SECOND_PORT_HANDLE, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    const int secondPortErrno = errno;
    errno = ERANGE;
    Require(sceKeyboardReadState(KEYBOARD_SECOND_PORT_HANDLE, reinterpret_cast<KeyboardData*>(std::uintptr_t{1})) == KEYBOARD_ERROR_INVALID_ARG && errno == ERANGE);
    errno = secondPortErrno;
    Require(sceKeyboardReadState(KEYBOARD_SECOND_PORT_HANDLE, &secondData) == KEYBOARD_OK && !secondData.connected && secondData.length == 1 && secondData.key_code[0] == 0);
    Require(sceKeyboardGetKey2Char(KEYBOARD_SECOND_PORT_HANDLE, KEYBOARD_ARRANGEMENT_101, 0, 0, 0x04, &charData) == KEYBOARD_OK && charData.char_code == 'a');
    std::int32_t secondDeviceId = 0;
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_SECOND_PORT_HANDLE, &secondDeviceId) == KEYBOARD_ERROR_INVALID_HANDLE && secondDeviceId == -1);
    Require(sceKeyboardClose(KEYBOARD_SECOND_PORT_HANDLE) == KEYBOARD_OK);
    Require(sceKeyboardClose(KEYBOARD_SECOND_PORT_HANDLE) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 1) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 0) == KEYBOARD_HANDLE);
    Require(sceKeyboardReadState(KEYBOARD_SECOND_PORT_HANDLE, &secondData) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_OK && connected);
    Require(sceKeyboardGetConnection(42, &connected) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_OK && connected);
    Require(sceKeyboardRead(42, data, 1) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardRead(42, nullptr, 1) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardRead(42, data, 0) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardRead(42, data, 17) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardReadState(42, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardReadState(42, data) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, nullptr, 1) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 17) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1);
    Require(data[0].connected && data[0].length == 1 && data[0].key_code[0] == 0 && data[0].modifier_key == 0);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    CheckGuardedOutputs();

    KeyboardInput input;
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_A), 8);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_LSHIFT, KMOD_NUM), 7);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_A, KMOD_NUM | KMOD_LSHIFT), 7);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_A, KMOD_NUM | KMOD_LSHIFT, 1), 7);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_RETURN, KMOD_NUM | KMOD_LSHIFT), 7);
    input.HandleEvent(KeyEvent(SDL_KEYUP, SDL_SCANCODE_A, KMOD_NUM | KMOD_LSHIFT), 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 16) == 4);
    Require(data[0].length == 1 && data[0].key_code[0] == 0 && data[0].modifier_key == 2 && data[0].led == KEYBOARD_LED_NUM_LOCK);
    Require(data[1].length == 1 && data[1].key_code[0] == 0x04);
    Require(data[2].length == 2 && data[2].key_code[0] == 0x04 && data[2].key_code[1] == 0x28);
    Require(data[3].length == 1 && data[3].key_code[0] == 0x28 && data[3].modifier_key == 2);
    Require(data[0].timestamp <= data[3].timestamp);
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, data) == KEYBOARD_OK);
    Require(data[0].connected && data[0].length == 1 && data[0].key_code[0] == 0x28 && data[0].modifier_key == 2);

    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_CAPSLOCK, KMOD_NUM | KMOD_CAPS | KMOD_LSHIFT), 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1);
    Require(data[0].led == (KEYBOARD_LED_NUM_LOCK | KEYBOARD_LED_CAPS_LOCK));

    SDL_Event window{};
    window.type = SDL_WINDOWEVENT;
    window.window.windowID = 7;
    window.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(window, 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1);
    Require(data[0].connected && data[0].length == 1 && data[0].key_code[0] == 0 && data[0].modifier_key == 0);
    input.HandleEvent(KeyEvent(SDL_KEYDOWN, SDL_SCANCODE_B), 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    window.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(window, 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    window.window.event = SDL_WINDOWEVENT_CLOSE;
    input.HandleEvent(window, 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && !data[0].connected && data[0].length == 1 && data[0].key_code[0] == 0);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_OK && !connected);
    window.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(window, 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && data[0].connected);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_OK && connected);

    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardDebugGetDeviceId(42, &deviceId) == KEYBOARD_ERROR_INVALID_HANDLE && deviceId == -1);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &deviceId) == KEYBOARD_OK && deviceId == KEYBOARD_DEVICE_ID);
    window.window.event = SDL_WINDOWEVENT_CLOSE;
    input.HandleEvent(window, 7);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &deviceId) == KEYBOARD_ERROR_INVALID_HANDLE && deviceId == -1);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && !data[0].connected);
    window.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(window, 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && data[0].connected);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &deviceId) == KEYBOARD_OK && deviceId == KEYBOARD_DEVICE_ID);

    for (std::uint16_t key = 0x04; key < 0x04 + 20; ++key) {
        KeyboardInputEvent press{};
        press.keyCode = key;
        press.pressed = true;
        KeyboardPublishInput_nid_postfix(press);
    }
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 16) == 16);
    Require(data[15].length == 16 && data[15].key_code[15] == 0x13);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);

    Require(Char(0, 0, 0x04) == 'a' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x1d) == 'Z');
    Require(Char(KEYBOARD_LED_CAPS_LOCK, 0, 0x04) == 'A' && Char(KEYBOARD_LED_CAPS_LOCK, KEYBOARD_MOD_RIGHT_SHIFT, 0x04) == 'a');
    Require(Char(KEYBOARD_LED_CAPS_LOCK, 0, 0x1e) == '1' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x1e) == '!');
    Require(Char(0, 0, 0x27) == '0' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x27) == ')');
    Require(Char(0, 0, 0x28) == '\n' && Char(0, 0, 0x2a) == '\b' && Char(0, 0, 0x2b) == '\t' && Char(0, 0, 0x2c) == ' ');
    Require(Char(0, 0, 0x29) == 0 && Char(0, 0, 0x3a) == 0 && Char(0, 0, 0xe1) == 0);
    Require(Char(0, 0, 0x31) == '\\' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x31) == '|');
    Require(Char(0, 0, 0x34) == '\'' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x34) == '"');
    Require(Char(0, 0, 0x38) == '/' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x38) == '?');
    Require(Char(0, 0, 0x59) == 0 && Char(KEYBOARD_LED_NUM_LOCK, 0, 0x59) == '1');
    Require(Char(KEYBOARD_LED_NUM_LOCK, 0, 0x62) == '0' && Char(KEYBOARD_LED_NUM_LOCK, 0, 0x63) == '.');
    Require(Char(0, 0, 0x54) == '/' && Char(0, 0, 0x57) == '+' && Char(0, 0, 0x58) == '\n');
    Require(Char(0, 0, 0x32) == '\\' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x32) == '|');
    Require(Char(0, 0, 0x64) == '\\' && Char(0, KEYBOARD_MOD_LEFT_SHIFT, 0x64) == '|');
    Require(Char(0, 0, 0x87) == 0 && Char(0, 0, 0x89) == 0);

    constexpr std::uint32_t shift = KEYBOARD_MOD_LEFT_SHIFT;
    Require(Jis(0, 0x04) == 'a' && Jis(shift, 0x04) == 'A' && Jis(KEYBOARD_MOD_RIGHT_SHIFT, 0x04, KEYBOARD_LED_CAPS_LOCK) == 'a');
    Require(Jis(0, 0x1e) == '1' && Jis(shift, 0x1e) == '!' && Jis(shift, 0x1f) == '"' && Jis(shift, 0x23) == '&');
    Require(Jis(shift, 0x24) == '\'' && Jis(shift, 0x25) == '(' && Jis(shift, 0x26) == ')' && Jis(0, 0x27) == '0' && Jis(shift, 0x27) == 0);
    Require(Jis(0, 0x28) == '\n' && Jis(0, 0x29) == 0 && Jis(0, 0x2a) == '\b' && Jis(0, 0x2b) == '\t' && Jis(shift, 0x2c) == ' ');
    Require(Jis(0, 0x2d) == '-' && Jis(shift, 0x2d) == '=' && Jis(0, 0x2e) == '^' && Jis(shift, 0x2e) == '~');
    Require(Jis(0, 0x2f) == '@' && Jis(shift, 0x2f) == '`' && Jis(0, 0x30) == '[' && Jis(shift, 0x30) == '{');
    Require(Jis(0, 0x31) == ']' && Jis(shift, 0x31) == '}' && Jis(0, 0x32) == ']' && Jis(shift, 0x32) == '}');
    Require(Jis(0, 0x33) == ';' && Jis(shift, 0x33) == '+' && Jis(0, 0x34) == ':' && Jis(shift, 0x34) == '*');
    Require(Jis(0, 0x35) == 0 && Jis(shift, 0x35) == 0 && Jis(0, 0x36) == ',' && Jis(shift, 0x37) == '>' && Jis(shift, 0x38) == '?');
    Require(Jis(0, 0x87) == '\\' && Jis(shift, 0x87) == '_' && Jis(0, 0x89) == 0x00A5 && Jis(shift, 0x89) == '|');
    Require(Jis(0, 0x59, KEYBOARD_LED_NUM_LOCK) == '1' && Jis(0, 0x59) == 0 && Jis(0, 0x55) == '*' && Jis(0, 0xe1) == 0);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, KEYBOARD_ARRANGEMENT_101, 0, 0, 0x04, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, KEYBOARD_ARRANGEMENT_106, 0, 0, 0x04, nullptr) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, 2, 0, 0, 0x04, &charData) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetKey2Char(KEYBOARD_HANDLE, KEYBOARD_ARRANGEMENT_101, 0, 0, 0x04, reinterpret_cast<KeyboardCharData*>(1)) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, reinterpret_cast<bool*>(1)) == KEYBOARD_ERROR_INVALID_ARG);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, reinterpret_cast<std::int32_t*>(1)) == KEYBOARD_ERROR_INVALID_ARG);

    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK);
    Require(sceKeyboardGetConnection(KEYBOARD_HANDLE, &connected) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, data) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_ERROR_INVALID_HANDLE);
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 0) == KEYBOARD_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId + 1, 0, 0) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 1, 0) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 1) == KEYBOARD_ERROR_NO_HANDLE);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && data[0].length == 1 && data[0].key_code[0] == 0);
    Require(data[0].connected);
    CheckHistoryWrap();
    KeyboardInputEvent pressed{};
    pressed.keyCode = 0x04;
    pressed.pressed = true;
    KeyboardPublishInput_nid_postfix(pressed);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && data[0].key_code[0] == 0x04);
    Require(sceKeyboardDisconnectAll() == KEYBOARD_OK);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && !data[0].connected && data[0].length == 1 && data[0].key_code[0] == 0);
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, data) == KEYBOARD_OK && !data[0].connected && data[0].key_code[0] == 0);
    Require(sceKeyboardDisconnectAll() == KEYBOARD_OK);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    pressed.keyCode = 0x05;
    KeyboardPublishInput_nid_postfix(pressed);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 0);
    window.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(window, 7);
    window.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(window, 7);
    Require(sceKeyboardRead(KEYBOARD_HANDLE, data, 1) == 1 && data[0].connected);
    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK);
    Require(sceKeyboardDebugGetDeviceId(KEYBOARD_HANDLE, &deviceId) == KEYBOARD_ERROR_INVALID_HANDLE && deviceId == -1);
    Require(sceKeyboardGetHandle(InitialUserId, 0, 0) == KEYBOARD_ERROR_NO_HANDLE);

    CheckClosedLockState();

    bool threwConnect = false;
    try {
        sceKeyboardConnectPort(0, 0);

    } catch (const std::runtime_error&) {
        threwConnect = true;
    }
    Require(threwConnect);
}
