#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "unicode/ucnv.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU converter standards: %s\n", message);
    std::abort();
}

void Compare(std::uint16_t index, std::int32_t initial) {
    auto nativeStatus = static_cast<UErrorCode>(initial);
    const char* native = ucnv_getStandard(index, &nativeStatus);
    std::int32_t guestStatus = initial;
    const char* guest = ucnv_getStandard_nid_postfix(index, &guestStatus);
    Require(guestStatus == static_cast<std::int32_t>(nativeStatus), "status matches bundled ICU");
    Require((native == nullptr) == (guest == nullptr), "null result matches bundled ICU");
    if (native) Require(std::strcmp(guest, native) == 0, "standard name matches bundled ICU");
}

template<class TCall>
void RequiresInvalidArgument(TCall call, const char* message) {
    bool threw = false;
    try {
        call();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, message);
}

template<class TCall>
void RequiresGuestFaultKeepingErrno(TCall call, const char* message) {
    errno = 71;
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    bool faulted = false;
    try {
        call();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    Require(faulted && errno == 71 && NotImplementedCalls_nid_no_patch() == notImplemented, message);
}

void Parity() {
    static_assert(std::is_same_v<decltype(&ucnv_getStandard_nid_postfix),
                                 const char* (APS5_VABI*)(std::uint16_t, std::int32_t*)>);
    const auto count = ucnv_countStandards();
    const std::array<std::uint16_t, 5> indices{
        0,
        1,
        static_cast<std::uint16_t>(count > 0 ? count - 1 : 0),
        static_cast<std::uint16_t>(count),
        std::numeric_limits<std::uint16_t>::max(),
    };
    for (const auto index : indices) for (const std::int32_t initial : {0, -1, -128}) Compare(index, initial);
    for (const std::int32_t initial : {1, 15, std::numeric_limits<std::int32_t>::max()}) {
        std::int32_t status = initial;
        Require(!ucnv_getStandard_nid_postfix(0, &status), "preexisting failure returns null");
        Require(status == initial, "preexisting failure remains unchanged");
    }
    if (count > 0) {
        std::int32_t status = 0;
        const char* first = ucnv_getStandard_nid_postfix(0, &status);
        Require(first && status <= 0, "available standard succeeds");
        std::int32_t repeatedStatus = 0;
        Require(ucnv_getStandard_nid_postfix(0, &repeatedStatus) == first && repeatedStatus == status,
                "standard name has stable storage");
    }
    RequiresInvalidArgument([&] { ucnv_getStandard_nid_postfix(0, nullptr); }, "null status throws");
}

void GuestPointers() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    auto* page = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(page != nullptr, "allocate guest pointer page");
#else
    const long configuredPageSize = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
    void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED, "allocate guest pointer page");
    auto* page = static_cast<char*>(mapping);
#endif
    const std::int32_t zero = 0;
    const std::int32_t failing = 1;
    std::memcpy(page, &zero, sizeof(zero));
    std::memcpy(page + 16, &failing, sizeof(failing));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect status page");
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0, "protect status page");
#endif
    auto* readOnlyZero = reinterpret_cast<std::int32_t*>(page);
    auto* readOnlyFailing = reinterpret_cast<std::int32_t*>(page + 16);
    auto* unreadable = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    RequiresGuestFaultKeepingErrno([&] { ucnv_getStandard_nid_postfix(0, unreadable); },
                                   "unreadable status faults and keeps errno");
    auto nativeStatus = U_ZERO_ERROR;
    ucnv_getStandard(0, &nativeStatus);
    if (nativeStatus != U_ZERO_ERROR) {
        RequiresGuestFaultKeepingErrno([&] { ucnv_getStandard_nid_postfix(0, readOnlyZero); },
                                       "read-only status that ICU writes faults and keeps errno");
    } else {
        Require(ucnv_getStandard_nid_postfix(0, readOnlyZero) != nullptr, "read-only status that ICU leaves alone works");
    }
    Require(!ucnv_getStandard_nid_postfix(0, readOnlyFailing), "read-only failing status returns immediately");
    Require(*readOnlyFailing == failing, "read-only failing status remains unchanged");
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, pageSize);
#endif
}

std::uintptr_t g_expectedAddress = 0;
std::size_t g_expectedBytes = 0;
std::size_t g_hostWriteHits = 0;

void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedAddress && bytes == g_expectedBytes) ++g_hostWriteHits;
    errno = EIO;
}

void HostWriteGuard() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    void* mapping = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(mapping != nullptr, "allocate host write page");
#else
    const long configuredPageSize = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
    void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED, "allocate host write page");
#endif
    auto* status = static_cast<std::int32_t*>(mapping);
    *status = 0;
    auto nativeStatus = static_cast<UErrorCode>(0);
    const char* expected = ucnv_getStandard(0, &nativeStatus);
    g_expectedAddress = reinterpret_cast<std::uintptr_t>(status);
    g_expectedBytes = sizeof(*status);
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    errno = 71;
    const char* name = ucnv_getStandard_nid_postfix(0, status);
    const int savedErrno = errno;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require((name == nullptr) == (expected == nullptr) && *status == static_cast<std::int32_t>(nativeStatus), "host write guard matches bundled ICU");
    Require(savedErrno == 71, "host write guard preserves errno");
    const std::size_t expectedHits = static_cast<std::int32_t>(nativeStatus) != 0 ? 1 : 0;
    Require(g_hostWriteHits == expectedHits, "ucnv_getStandard enters HostWrite only to write the status");
#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapping, pageSize);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            *status = 0;
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
            const char* watchedName = ucnv_getStandard_nid_postfix(0, status);
            Require((watchedName == nullptr) == (expected == nullptr) && *status == static_cast<std::int32_t>(nativeStatus), "tracked arena page passes HostWrite check");
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapping, pageSize);
    }
    munmap(mapping, pageSize);
#else
    VirtualFree(mapping, 0, MEM_RELEASE);
#endif
}

}

int main() {
    Parity();
    GuestPointers();
    HostWriteGuard();
}
