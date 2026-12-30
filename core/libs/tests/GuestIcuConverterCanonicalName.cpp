#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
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

using GuestCall = const char* (APS5_VABI*)(const char*, const char*, std::int32_t*);
static_assert(std::is_same_v<decltype(&ucnv_getCanonicalName), GuestCall>);

}

#include "unicode/ucnv.h"

namespace {

constexpr auto HostGetCanonicalName = &ucnv_getCanonicalName;

}

#undef ucnv_getCanonicalName

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU converter canonical name: %s\n", message);
    std::abort();
}

template<class TCall>
bool Faults(TCall call) {
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), " called with an input the console module faults on") != nullptr &&
               NotImplementedCalls_nid_no_patch() == notImplemented;
    }
    return false;
}

bool Equal(const char* left, const char* right) {
    return (!left && !right) || (left && right && std::strcmp(left, right) == 0);
}

void Compare(const char* alias, const char* standard, std::int32_t initial) {
    UErrorCode nativeStatus = static_cast<UErrorCode>(initial);
    const char* native = HostGetCanonicalName(alias, standard, &nativeStatus);
    std::array<std::int32_t, 3> guestStatus{71, initial, 73};
    const char* guest = ucnv_getCanonicalName(alias, standard, &guestStatus[1]);
    Require(Equal(native, guest), "result differs from pinned ICU");
    Require(guestStatus[1] == static_cast<std::int32_t>(nativeStatus), "status differs from pinned ICU");
    Require(guestStatus[0] == 71 && guestStatus[2] == 73, "status write changed canaries");
}

void DefinedInputs() {
    for (std::int32_t status : {0, -128, 1}) {
        Compare(nullptr, "IANA", status);
        Compare("", nullptr, status);
        Compare("UTF-8", nullptr, status);
        Compare("", "", status);
        Compare("UTF-8", "IANA", status);
        Compare("ibm-1208", "IBM", status);
        Compare("no-such-alias", "no-such-standard", status);
        const std::string longAlias(256, 'x');
        const std::string longStandard(256, 'y');
        Compare(longAlias.c_str(), longStandard.c_str(), status);
    }
}

void PointerOrder() {
    auto* invalidText = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    std::int32_t failed = 1;
    Require(ucnv_getCanonicalName(invalidText, invalidText, &failed) == nullptr, "failed status returns null");
    Require(failed == 1, "failed status remains unchanged");
    UErrorCode availability = U_ZERO_ERROR;
    HostGetCanonicalName("", "", &availability);
    std::int32_t status = 0;
    Require(ucnv_getCanonicalName("", invalidText, &status) == nullptr, "empty alias does not read standard");
    Require(status == static_cast<std::int32_t>(availability), "empty alias status matches pinned ICU");
    status = 0;
    if (U_FAILURE(availability)) {
        Require(ucnv_getCanonicalName(invalidText, invalidText, &status) == nullptr, "missing data returns null before strings");
        Require(status == static_cast<std::int32_t>(availability), "missing-data status matches pinned ICU");
    } else {
        Require(Faults([&] { ucnv_getCanonicalName(invalidText, "IANA", &status); }),
                "unreadable alias faults when alias data is available");
        status = 0;
        Require(Faults([&] { ucnv_getCanonicalName("UTF-8", invalidText, &status); }),
                "unreadable standard faults when alias data is available");
    }
    Require(Faults([] { ucnv_getCanonicalName("UTF-8", "IANA", reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10})); }),
            "unreadable status faults");
    Require(Faults([] { ucnv_getCanonicalName("UTF-8", "IANA", nullptr); }), "null status faults");
}

const char* AmbiguousAlias() {
    UErrorCode status = U_ZERO_ERROR;
    UEnumeration* names = ucnv_openAllNames(&status);
    const char* found = nullptr;
    while (U_SUCCESS(status) && !found) {
        const char* name = uenum_next(names, nullptr, &status);
        if (!name) break;
        UErrorCode aliasStatus = U_ZERO_ERROR;
        const auto count = ucnv_countAliases(name, &aliasStatus);
        for (std::uint16_t alias = 0; U_SUCCESS(aliasStatus) && !found && alias < count; ++alias) {
            const char* candidate = ucnv_getAlias(name, alias, &aliasStatus);
            UErrorCode probe = U_ZERO_ERROR;
            if (U_SUCCESS(aliasStatus) && candidate) ucnv_countAliases(candidate, &probe);
            if (probe == U_AMBIGUOUS_ALIAS_WARNING) found = candidate;
        }
    }
    uenum_close(names);
    return found;
}

void ReadOnlyWarning() {
    const char* ambiguous = AmbiguousAlias();
    if (!ambiguous) return;
    for (const char* standard : {static_cast<const char*>(nullptr), "IANA"})
        Compare(ambiguous, standard, U_AMBIGUOUS_ALIAS_WARNING);
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    auto* page = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(page != nullptr, "allocate status page");
#else
    const long configured = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = static_cast<std::size_t>(configured > 0 ? configured : 4096);
    void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED, "allocate status page");
    auto* page = static_cast<char*>(mapping);
#endif
    const std::int32_t warning = U_AMBIGUOUS_ALIAS_WARNING;
    std::memcpy(page, &warning, sizeof(warning));
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0, "protect status page");
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0, "protect status page");
#endif
    auto* status = reinterpret_cast<std::int32_t*>(page);
    Require(Faults([&] { ucnv_getCanonicalName(ambiguous, nullptr, status); }),
            "ICU's write of the warning already in a read-only status faults without a standard");
    Require(Faults([&] { ucnv_getCanonicalName(ambiguous, "IANA", status); }),
            "ICU's write of the warning already in a read-only status faults with a standard");
    UErrorCode nativeStatus = U_ZERO_ERROR;
    const char* native = HostGetCanonicalName("UTF-8", "IANA", &nativeStatus);
    Require(nativeStatus != U_ZERO_ERROR || Equal(ucnv_getCanonicalName("UTF-8", "IANA", status), native),
            "a read-only warning status is left alone when ICU does not write it");
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, pageSize);
#endif
}

}

int main() {
    DefinedInputs();
    PointerOrder();
    ReadOnlyWarning();
}
