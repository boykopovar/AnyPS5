#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidFormat = 3;
constexpr std::int32_t BufferOverflow = 15;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU constrained field position: %s\n", message);
    std::abort();
}

template<class F>
bool Rejects(F call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void Defaults() {
    std::int32_t error = Success;
    auto* position = ucfpos_open_nid_postfix(&error);
    Require(position && error == Success, "open");
    Require(ucfpos_getCategory_nid_postfix(position, &error) == 0 && ucfpos_getField_nid_postfix(position, &error) == 0, "undefined category and field");
    std::int32_t start = -1, limit = -1;
    ucfpos_getIndexes_nid_postfix(position, &start, &limit, &error);
    Require(start == 0 && limit == 0 && error == Success, "empty indexes");
    ucfpos_close_nid_postfix(position);
    error = BufferOverflow;
    position = ucfpos_open_nid_postfix(&error);
    Require(position && error == BufferOverflow, "open ignores an incoming error");
    ucfpos_close_nid_postfix(position);
    position = ucfpos_open_nid_postfix(nullptr);
    Require(position != nullptr, "open accepts a null error pointer");
    ucfpos_close_nid_postfix(position);
}

void Constraints() {
    std::int32_t error = Success;
    auto* position = ucfpos_open_nid_postfix(&error);
    ucfpos_constrainCategory_nid_postfix(position, 5, &error);
    Require(ucfpos_getCategory_nid_postfix(position, &error) == 5 && ucfpos_getField_nid_postfix(position, &error) == 0, "category constraint");
    ucfpos_constrainField_nid_postfix(position, 7, 3, &error);
    Require(ucfpos_getCategory_nid_postfix(position, &error) == 7 && ucfpos_getField_nid_postfix(position, &error) == 3, "field constraint");
    ucfpos_constrainCategory_nid_postfix(position, -9, &error);
    Require(ucfpos_getCategory_nid_postfix(position, &error) == -9 && ucfpos_getField_nid_postfix(position, &error) == 3, "a category constraint keeps the field");
    Require(error == Success, "constraints succeed");
    error = IllegalArgument;
    ucfpos_constrainField_nid_postfix(position, 1, 1, &error);
    ucfpos_constrainCategory_nid_postfix(position, 1, &error);
    Require(ucfpos_getCategory_nid_postfix(position, &error) == 0 && ucfpos_getField_nid_postfix(position, &error) == 0, "a set error returns defaults");
    std::int32_t start = 11, limit = 12;
    ucfpos_getIndexes_nid_postfix(position, &start, &limit, &error);
    Require(start == 11 && limit == 12 && error == IllegalArgument, "a set error leaves indexes untouched");
    error = Success;
    Require(ucfpos_getCategory_nid_postfix(position, &error) == -9 && ucfpos_getField_nid_postfix(position, &error) == 3, "a set error changes nothing");
    ucfpos_close_nid_postfix(position);
}

void Handles() {
    std::int32_t error = Success;
    Require(ucfpos_getCategory_nid_postfix(nullptr, &error) == 0 && error == IllegalArgument, "null handle");
    error = Success;
    ucfpos_constrainCategory_nid_postfix(nullptr, 4, &error);
    Require(error == IllegalArgument, "null handle constraint");
    alignas(8) std::array<std::uint8_t, 64> foreign{};
    auto* forged = reinterpret_cast<UConstrainedFieldPosition*>(foreign.data());
    error = Success;
    Require(ucfpos_getField_nid_postfix(forged, &error) == 0 && error == InvalidFormat, "foreign memory is rejected");
    error = Success;
    std::int32_t start = 21, limit = 22;
    ucfpos_getIndexes_nid_postfix(forged, &start, &limit, &error);
    Require(start == 21 && limit == 22 && error == InvalidFormat, "foreign memory indexes");
    ucfpos_close_nid_postfix(nullptr);
    ucfpos_close_nid_postfix(forged);
    auto* position = ucfpos_open_nid_postfix(&error);
    Require(Rejects([&] { ucfpos_getCategory_nid_postfix(position, nullptr); }), "null error pointer");
    Require(Rejects([&] { ucfpos_constrainField_nid_postfix(position, 1, 2, nullptr); }), "null error pointer in a constraint");
    error = Success;
    Require(Rejects([&] { ucfpos_getIndexes_nid_postfix(position, nullptr, &start, &error); }), "null start output");
    Require(Rejects([&] { ucfpos_getIndexes_nid_postfix(position, &start, nullptr, &error); }), "null limit output");
    ucfpos_close_nid_postfix(position);
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == sizeof(std::int32_t)) ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void GuestPointers() {
    const ScopedHostWriteHook hostWriteHook;
    auto rejectsRuntime = [](auto&& call) {
        errno = 71;
        const auto notImplemented = NotImplementedCalls_nid_no_patch();
        try {
            call();
        } catch (const std::runtime_error& error) {
            Require(std::strstr(error.what(), " called with an input the console module faults on") != nullptr,
                    "faulted guest pointer reports a guest fault");
            Require(NotImplementedCalls_nid_no_patch() == notImplemented, "faulted guest pointer did not reach NotImplemented_nid_no_patch");
            Require(errno == 71, "errno preserved across rejected guest pointer");
            return;
        }
        Require(false, "faulted guest pointer did not throw runtime_error");
    };
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
#endif
    void* roPage = nullptr;
#ifdef _WIN32
    roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(roPage != nullptr, "VirtualAlloc failed");
#else
    roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(roPage != MAP_FAILED, "mmap failed");
#endif
    const std::int32_t zero = 0;
    const std::int32_t existingErr = BufferOverflow;
    std::memcpy(roPage, &zero, sizeof(zero));
    std::memcpy(static_cast<char*>(roPage) + 16, &existingErr, sizeof(existingErr));
    std::memset(static_cast<char*>(roPage) + 64, 0, 64);
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0, "VirtualProtect failed");
#else
    Require(mprotect(roPage, pageSize, PROT_READ) == 0, "mprotect failed");
#endif
    auto* roErrorZero = static_cast<std::int32_t*>(roPage);
    auto* roErrorFailing = reinterpret_cast<std::int32_t*>(static_cast<char*>(roPage) + 16);
    auto* roForeign = reinterpret_cast<UConstrainedFieldPosition*>(static_cast<char*>(roPage) + 64);
    auto* badHandle = reinterpret_cast<UConstrainedFieldPosition*>(std::uintptr_t{0x10});
    auto* badInt = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});

    std::int32_t error = Success;
    auto* position = ucfpos_open_nid_postfix(&error);
    Require(position != nullptr, "open valid");
    ucfpos_constrainField_nid_postfix(position, 4, 2, &error);

    for (auto* ignoredError : {badInt, roErrorZero}) {
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(ignoredError);
        g_expectedHostWriteHits = 0;
        auto* ignored = ucfpos_open_nid_postfix(ignoredError);
        Require(ignored != nullptr && g_expectedHostWriteHits == 0, "open does not touch the error unless allocation fails");
        ucfpos_close_nid_postfix(ignored);
    }
    rejectsRuntime([&] { ucfpos_close_nid_postfix(badHandle); });
    rejectsRuntime([&] { ucfpos_getCategory_nid_postfix(position, badInt); });
    rejectsRuntime([&] { ucfpos_getCategory_nid_postfix(badHandle, &error); });
    rejectsRuntime([&] { ucfpos_getCategory_nid_postfix(nullptr, roErrorZero); });
    rejectsRuntime([&] { ucfpos_getCategory_nid_postfix(roForeign, roErrorZero); });
    Require(ucfpos_getCategory_nid_postfix(position, roErrorFailing) == 0, "failing ro error short-circuits");
    rejectsRuntime([&] { ucfpos_getField_nid_postfix(badHandle, &error); });
    rejectsRuntime([&] { ucfpos_constrainCategory_nid_postfix(badHandle, 1, &error); });
    rejectsRuntime([&] { ucfpos_constrainField_nid_postfix(badHandle, 1, 2, &error); });
    std::int32_t start = 11;
    std::int32_t limit = 22;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(badInt);
    g_expectedHostWriteHits = 0;
    rejectsRuntime([&] { ucfpos_getIndexes_nid_postfix(position, badInt, &limit, &error); });
    Require(g_expectedHostWriteHits == 1, "getIndexes bad start opens HostWrite");
    Require(limit == 22, "limit preserved on bad start");
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(badInt);
    g_expectedHostWriteHits = 0;
    rejectsRuntime([&] { ucfpos_getIndexes_nid_postfix(position, &start, badInt, &error); });
    Require(g_expectedHostWriteHits == 1, "getIndexes bad limit opens HostWrite");
    Require(start == 11, "start preserved on bad limit");
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roErrorZero);
    g_expectedHostWriteHits = 0;
    rejectsRuntime([&] { ucfpos_getIndexes_nid_postfix(position, roErrorZero, &limit, &error); });
    Require(g_expectedHostWriteHits == 1, "getIndexes ro start opens HostWrite");
    Require(limit == 22, "limit preserved on ro start");
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roErrorZero);
    g_expectedHostWriteHits = 0;
    rejectsRuntime([&] { ucfpos_getIndexes_nid_postfix(position, &start, roErrorZero, &error); });
    Require(g_expectedHostWriteHits == 1, "getIndexes ro limit opens HostWrite");
    Require(start == 11, "start preserved on ro limit");

    errno = EBUSY;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&error);
    g_expectedHostWriteHits = 0;
    auto* opened = ucfpos_open_nid_postfix(&error);
    Require(opened != nullptr && g_expectedHostWriteHits == 0 && errno == EBUSY, "open leaves the error alone and preserves host errno");
    std::int32_t outStart = -1;
    std::int32_t outLimit = -1;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&outStart);
    g_expectedHostWriteHits = 0;
    ucfpos_getIndexes_nid_postfix(opened, &outStart, &outLimit, &error);
    Require(outStart == 0 && outLimit == 0 && g_expectedHostWriteHits == 2 && errno == EBUSY, "getIndexes opens HostWrite and preserves host errno");
    ucfpos_close_nid_postfix(opened);

    ucfpos_close_nid_postfix(position);
#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
}

}

int main() {
    Defaults();
    Constraints();
    Handles();
    GuestPointers();
    return 0;
}
