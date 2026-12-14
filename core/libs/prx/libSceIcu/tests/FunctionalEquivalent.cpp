#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "uresimp.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(std::is_same_v<
    decltype(&ures_getFunctionalEquivalent_nid_postfix),
    std::int32_t (APS5_VABI*)(char*, std::int32_t, const char*, const char*, const char*, const char*, std::int8_t*, std::int8_t, std::int32_t*)>);

namespace {

void Require(bool condition) {
    if (!condition) std::abort();
}

}

int main() {
    char buffer[64]{};
    std::int8_t available = 0;

    bool threw = false;
    try {
        ures_getFunctionalEquivalent_nid_postfix(buffer, sizeof(buffer), nullptr, "calendar", "calendar", "en_US", &available, 0, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    std::int32_t incomingFailure = 1;
    Require(ures_getFunctionalEquivalent_nid_postfix(buffer, sizeof(buffer), nullptr, "calendar", "calendar", "en_US", &available, 0, &incomingFailure) == 0);
    Require(incomingFailure == 1);

    std::int32_t status = 0;
    Require(ures_getFunctionalEquivalent_nid_postfix(nullptr, 8, nullptr, "calendar", "calendar", "en_US", &available, 0, &status) == 0);
    Require(status == 1);

    status = 0;
    Require(ures_getFunctionalEquivalent_nid_postfix(buffer, -1, nullptr, "calendar", "calendar", "en_US", &available, 0, &status) == 0);
    Require(status == 1);

    std::array<char, 64> actual{};
    std::array<char, 64> expected{};
    std::int8_t actualAvail = -1;
    std::int8_t expectedAvail = -1;
    std::int32_t actualStatus = 0;
    UErrorCode expectedStatus = U_ZERO_ERROR;

    const auto actualLen = ures_getFunctionalEquivalent_nid_postfix(
        actual.data(), static_cast<std::int32_t>(actual.size()), nullptr, "calendar", "calendar", "en_US@calendar=gregorian", &actualAvail, 0, &actualStatus);
    const auto expectedLen = ures_getFunctionalEquivalent(
        expected.data(), static_cast<std::int32_t>(expected.size()), nullptr, "calendar", "calendar", "en_US@calendar=gregorian", &expectedAvail, 0, &expectedStatus);

    Require(actualLen == expectedLen);
    Require(actualStatus == static_cast<std::int32_t>(expectedStatus));
    Require(actualAvail == expectedAvail);
    Require(std::memcmp(actual.data(), expected.data(), actual.size()) == 0);

    std::int32_t preflightStatus = 0;
    std::int8_t preflightAvail = -1;
    const auto preflightLen = ures_getFunctionalEquivalent_nid_postfix(
        nullptr, 0, nullptr, "calendar", "calendar", "en_US@calendar=gregorian", &preflightAvail, 0, &preflightStatus);
    Require(preflightLen == expectedLen);
    Require(preflightAvail == expectedAvail);

    std::int32_t defaultStatus = 0;
    uloc_setDefault_nid_postfix("de_DE@calendar=gregorian", &defaultStatus);
    Require(defaultStatus <= 0);
    std::array<char, 64> defaultActual{};
    std::array<char, 64> explicitActual{};
    std::int8_t defaultAvail = -1;
    std::int8_t explicitAvail = -1;
    std::int32_t defaultCallStatus = 0;
    std::int32_t explicitCallStatus = 0;
    const auto defaultLen = ures_getFunctionalEquivalent_nid_postfix(
        defaultActual.data(), static_cast<std::int32_t>(defaultActual.size()), nullptr, "calendar", "calendar", nullptr, &defaultAvail, 0, &defaultCallStatus);
    const auto explicitLen = ures_getFunctionalEquivalent_nid_postfix(
        explicitActual.data(), static_cast<std::int32_t>(explicitActual.size()), nullptr, "calendar", "calendar", "de_DE@calendar=gregorian", &explicitAvail, 0, &explicitCallStatus);
    Require(defaultLen == explicitLen);
    Require(defaultCallStatus == explicitCallStatus);
    Require(defaultAvail == explicitAvail);
    Require(std::memcmp(defaultActual.data(), explicitActual.data(), defaultActual.size()) == 0);
    defaultStatus = 0;
    uloc_setDefault_nid_postfix(nullptr, &defaultStatus);

    static int hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t, std::size_t) {
        ++hostWriteHits;
        errno = 99;
    });
    hostWriteHits = 0;
    errno = 71;
    actualStatus = 0;
    actualAvail = -1;
    Require(ures_getFunctionalEquivalent_nid_postfix(
        actual.data(), static_cast<std::int32_t>(actual.size()), nullptr, "calendar", "calendar", "en_US@calendar=gregorian", &actualAvail, 0, &actualStatus) == expectedLen);
    Require(hostWriteHits >= 3);
    Require(errno == 71);

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t roSize = sysInfo.dwPageSize;
    void* const roPage = VirtualAlloc(nullptr, roSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(roPage != nullptr);
    *static_cast<std::int32_t*>(roPage) = 0;
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, roSize, PAGE_READONLY, &oldProtect) != 0);
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    Require(rawPageSize > 0);
    const std::size_t roSize = static_cast<std::size_t>(rawPageSize);
    void* const roPage = mmap(nullptr, roSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(roPage != MAP_FAILED);
    *static_cast<std::int32_t*>(roPage) = 0;
    Require(mprotect(roPage, roSize, PROT_READ) == 0);
#endif
    for (int testCase = 0; testCase < 3; ++testCase) {
        bool rejected = false;
        hostWriteHits = 0;
        errno = 71;
        status = 0;
        available = 0;
        try {
            if (testCase == 0) {
                ures_getFunctionalEquivalent_nid_postfix(buffer, sizeof(buffer), nullptr, "calendar", "calendar", "en_US", &available, 0, static_cast<std::int32_t*>(roPage));
            } else if (testCase == 1) {
                ures_getFunctionalEquivalent_nid_postfix(static_cast<char*>(roPage), 16, nullptr, "calendar", "calendar", "en_US", &available, 0, &status);
            } else {
                ures_getFunctionalEquivalent_nid_postfix(buffer, sizeof(buffer), nullptr, "calendar", "calendar", "en_US", static_cast<std::int8_t*>(roPage), 0, &status);
            }
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        Require(rejected && hostWriteHits > 0 && errno == 71);
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifdef _WIN32
    Require(VirtualFree(roPage, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(roPage, roSize) == 0);
#endif
    return 0;
}
