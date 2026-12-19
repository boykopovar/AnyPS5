#include "prx/libSceMouse/libSceMouse.hpp"
#include "prx/libSceMouse/include/mouse_structs.h"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

namespace {

constexpr int32_t Stale = 0x5A5A5A5A;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "MOUSE_BOUNDS: %s\n", message);
    std::abort();
}

template <typename TCall>
bool ThrowsRuntime(TCall&& call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "page size");
    return static_cast<std::size_t>(size);
#endif
}

struct GuardSpan {
    std::uint8_t* base = nullptr;
    std::size_t page = 0;

    GuardSpan() : page(PageSize()) {
#ifdef _WIN32
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "guard VirtualAlloc");
        DWORD previous = 0;
        Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous) != 0, "guard VirtualProtect");
#else
        void* mapped = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "guard mmap");
        base = static_cast<std::uint8_t*>(mapped);
        Require(mprotect(base + page, page, PROT_NONE) == 0, "guard mprotect");
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "guard VirtualFree");
#else
        Require(munmap(base, page * 2) == 0, "guard munmap");
#endif
    }

    std::uint8_t* End() const { return base + page; }
};

struct ReadOnlyPage {
    std::uint8_t* base = nullptr;
    std::size_t page = 0;

    ReadOnlyPage(const void* data, std::size_t bytes) : page(PageSize()) {
        Require(bytes <= page, "readonly size");
#ifdef _WIN32
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "readonly VirtualAlloc");
        std::memcpy(base, data, bytes);
        DWORD previous = 0;
        Require(VirtualProtect(base, page, PAGE_READONLY, &previous) != 0, "readonly VirtualProtect");
#else
        void* mapped = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "readonly mmap");
        base = static_cast<std::uint8_t*>(mapped);
        std::memcpy(base, data, bytes);
        Require(mprotect(base, page, PROT_READ) == 0, "readonly mprotect");
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "readonly VirtualFree");
#else
        Require(munmap(base, page) == 0, "readonly munmap");
#endif
    }

    template <typename T>
    T* Ptr(std::size_t offset = 0) const {
        return reinterpret_cast<T*>(base + offset);
    }
};

void CheckOpenAndConfigBounds(const GuardSpan& span) {
    auto* guardOpenParam = reinterpret_cast<void*>(span.End() - 4);
    Require(sceMouseOpen(1, 0, 0, guardOpenParam) == MOUSE_ERROR_INVALID_ARG, "Open: guard param");

    const MouseOpenParam validParam{};
    const ReadOnlyPage roOpenParam(&validParam, sizeof(validParam));
    Require(sceMouseOpen(1, 0, 0, roOpenParam.Ptr<void>()) == MOUSE_HANDLE, "Open: readonly param");

    auto* guardConfig = reinterpret_cast<void*>(span.End() - 0x10);
    Require(sceMouseExtensionSetConfig(MOUSE_HANDLE, guardConfig) == MOUSE_ERROR_INVALID_ARG, "SetConfig: guard");

    std::array<std::uint8_t, 0x20> invalidConfig{};
    invalidConfig[5] = 1;
    const ReadOnlyPage roBadConfig(invalidConfig.data(), invalidConfig.size());
    Require(sceMouseExtensionSetConfig(MOUSE_HANDLE, roBadConfig.Ptr<void>()) == MOUSE_ERROR_INVALID_ARG, "SetConfig: trailing byte");

    const std::array<std::uint8_t, 0x20> zeroConfig{};
    const ReadOnlyPage roZeroConfig(zeroConfig.data(), zeroConfig.size());
    Require(sceMouseExtensionSetConfig(MOUSE_HANDLE, roZeroConfig.Ptr<void>()) == MOUSE_OK, "SetConfig: readonly zero");

    Require(sceMouseClose(MOUSE_HANDLE) == MOUSE_OK, "Open/Config: close");

    auto* exactParam = reinterpret_cast<MouseOpenParam*>(span.End() - sizeof(MouseOpenParam));
    *exactParam = MouseOpenParam{};
    Require(sceMouseOpen(1, 0, 0, exactParam) == MOUSE_HANDLE, "Open: exact param");
}

void CheckCursorAndDeviceIdBounds(const GuardSpan& span) {
    const int32_t sentinel = Stale;
    const ReadOnlyPage roInt(&sentinel, sizeof(sentinel));
    auto* guardCursor = reinterpret_cast<void*>(span.End() - 2);
    auto* exactCursor = reinterpret_cast<int32_t*>(span.End() - sizeof(int32_t));

    Require(sceMouseExtensionSetCursor(MOUSE_HANDLE, 1) == MOUSE_OK, "SetCursor: 1");
    Require(sceMouseExtensionGetCursor(MOUSE_HANDLE, guardCursor) == MOUSE_ERROR_INVALID_ARG, "GetCursor: guard");
    Require(sceMouseExtensionGetCursor(MOUSE_HANDLE, roInt.Ptr<void>()) == MOUSE_ERROR_INVALID_ARG, "GetCursor: readonly");
    Require(*roInt.Ptr<int32_t>() == Stale, "GetCursor: readonly intact");
    *exactCursor = Stale;
    Require(sceMouseExtensionGetCursor(MOUSE_HANDLE, exactCursor) == MOUSE_OK, "GetCursor: exact");
    Require(*exactCursor == 1, "GetCursor: exact value");

    auto* guardDeviceId = reinterpret_cast<int32_t*>(span.End() - 2);
    auto* exactDeviceId = reinterpret_cast<int32_t*>(span.End() - sizeof(int32_t));
    Require(sceMouseDebugGetDeviceId(MOUSE_HANDLE, guardDeviceId) == MOUSE_ERROR_INVALID_ARG, "DebugGetDeviceId: guard");
    Require(sceMouseDebugGetDeviceId(MOUSE_HANDLE, roInt.Ptr<int32_t>()) == MOUSE_ERROR_INVALID_ARG, "DebugGetDeviceId: readonly");
    Require(*roInt.Ptr<int32_t>() == Stale, "DebugGetDeviceId: readonly intact");

    *exactDeviceId = Stale;
    Require(sceMouseDebugGetDeviceId(999, exactDeviceId) == MOUSE_ERROR_INVALID_HANDLE, "DebugGetDeviceId: invalid handle");
    Require(*exactDeviceId == -1, "DebugGetDeviceId: invalid handle writes -1");

    *exactDeviceId = Stale;
    Require(sceMouseDebugGetDeviceId(MOUSE_HANDLE, exactDeviceId) == MOUSE_OK, "DebugGetDeviceId: exact valid");
    Require(*exactDeviceId == MOUSE_DEVICE_ID, "DebugGetDeviceId: exact valid value");
}

void CheckReadStateAndScalePositionBounds(const GuardSpan& span) {
    std::array<std::uint8_t, 0x40> filled{};
    filled.fill(0xA5);
    const ReadOnlyPage roState(filled.data(), filled.size());
    auto* guardState = reinterpret_cast<void*>(span.End() - 0x20);
    auto* exactState = span.End() - 0x40;

    Require(sceMouseExtensionReadState(999, guardState, 0x40) == MOUSE_ERROR_INVALID_ARG, "ReadState: guard");
    Require(sceMouseExtensionReadState(999, roState.Ptr<void>(), 0x40) == MOUSE_ERROR_INVALID_ARG, "ReadState: readonly");
    Require(roState.Ptr<std::uint8_t>()[0] == 0xA5 && roState.Ptr<std::uint8_t>()[0x3F] == 0xA5, "ReadState: readonly intact");

    std::memset(exactState, 0xA5, 0x40);
    Require(sceMouseExtensionReadState(999, exactState, 0x40) == MOUSE_ERROR_INVALID_HANDLE, "ReadState: exact invalid handle");
    for (std::size_t i = 0; i < 0x40; ++i) {
        Require(exactState[i] == 0, "ReadState: exact zeroed");
    }

    const std::uint16_t roPosVal = 100;
    const ReadOnlyPage roPos(&roPosVal, sizeof(roPosVal));
    auto* guardPos = reinterpret_cast<std::uint16_t*>(span.End() - 1);
    auto* exactPos = reinterpret_cast<std::uint16_t*>(span.End() - sizeof(std::uint16_t));

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);

    errno = 71;
    Require(sceMouseExtensionScalePosition(guardPos, 200) == MOUSE_ERROR_INVALID_ARG, "ScalePosition: guard");
    Require(errno == 71, "ScalePosition: guard errno");

    errno = 71;
    Require(sceMouseExtensionScalePosition(roPos.Ptr<std::uint16_t>(), 200) == MOUSE_ERROR_INVALID_ARG, "ScalePosition: readonly");
    Require(errno == 71, "ScalePosition: readonly errno");
    Require(*roPos.Ptr<std::uint16_t>() == 100, "ScalePosition: readonly intact");

    *exactPos = 100;
    errno = 71;
    Require(sceMouseExtensionScalePosition(exactPos, 100) == MOUSE_OK, "ScalePosition: exact");
    Require(errno == 71, "ScalePosition: exact errno");

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}

void CheckDriverExports(const GuardSpan& span) {
    std::array<std::uint8_t, 5> param{};
    std::array<std::uint8_t, 16> out{};
    Require(sceMouseVirtualDeviceAddDevice(nullptr, out.data()) == MOUSE_ERROR_INVALID_ARG, "AddDevice: null param");
    Require(sceMouseVirtualDeviceAddDevice(param.data(), nullptr) == MOUSE_ERROR_INVALID_ARG, "AddDevice: null out");
    param[4] = 1;
    Require(sceMouseVirtualDeviceAddDevice(param.data(), out.data()) == static_cast<int>(0x803B0001u), "AddDevice: nonzero byte 4");
    param[4] = 0;
    Require(sceMouseVirtualDeviceAddDevice(reinterpret_cast<const void*>(span.End() - 2), out.data()) == MOUSE_ERROR_INVALID_ARG, "AddDevice: guard param");
    Require(ThrowsRuntime([&] { sceMouseVirtualDeviceAddDevice(param.data(), out.data()); }), "AddDevice: valid reaches the HID driver");
    Require(ThrowsRuntime([] { sceMouseVirtualDeviceDeleteDevice(1); }), "DeleteDevice: valid reaches the HID driver");
    Require(sceMouseVirtualDeviceGetCursor(1, nullptr) == MOUSE_ERROR_INVALID_ARG, "GetCursor: null cursor");
    Require(ThrowsRuntime([&] { sceMouseVirtualDeviceGetCursor(1, out.data()); }), "GetCursor: valid reaches the HID driver");

    Require(sceMouseDisconnectAll() == MOUSE_OK, "DisconnectAll: initialized");
    std::int32_t deviceId = Stale;
    Require(sceMouseDebugGetDeviceId(MOUSE_HANDLE, &deviceId) == MOUSE_OK && deviceId == -1, "DisconnectAll: disconnected");
    MouseInputEvent reconnect{};
    reconnect.connectionChange = true;
    reconnect.connected = true;
    MousePublishInput_nid_no_patch(reconnect);
    deviceId = Stale;
    Require(sceMouseDebugGetDeviceId(MOUSE_HANDLE, &deviceId) == MOUSE_OK && deviceId == MOUSE_DEVICE_ID, "DisconnectAll: reconnect");
}

}

int main() {
    Require(sceMouseDisconnectAll() == MOUSE_ERROR_NOT_INITIALIZED, "DisconnectAll: uninitialized");
    Require(sceMouseVirtualDeviceAddDevice(nullptr, nullptr) == MOUSE_ERROR_NOT_INITIALIZED, "AddDevice: uninitialized");
    Require(sceMouseVirtualDeviceDeleteDevice(1) == MOUSE_ERROR_NOT_INITIALIZED, "DeleteDevice: uninitialized");
    Require(sceMouseVirtualDeviceGetCursor(1, nullptr) == MOUSE_ERROR_NOT_INITIALIZED, "GetCursor: uninitialized");
    Require(sceMouseInit() == MOUSE_OK, "Init");
    const GuardSpan span;
    CheckOpenAndConfigBounds(span);
    CheckCursorAndDeviceIdBounds(span);
    CheckReadStateAndScalePositionBounds(span);
    CheckDriverExports(span);
    Require(sceMouseClose(MOUSE_HANDLE) == MOUSE_OK, "Close");
    std::puts("Mouse bounds tests passed");
    return 0;
}
