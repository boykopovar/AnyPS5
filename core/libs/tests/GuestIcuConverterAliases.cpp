#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/ucnv.h"
#include "ucnv_io.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>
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
    std::fprintf(stderr, "ICU converter aliases: %s\n", message);
    std::abort();
}

template<class TCall>
void RequireRuntimeError(TCall call, const char* message) {
    errno = 71;
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    try {
        call();
    } catch (const std::runtime_error& error) {
        Require(std::strstr(error.what(), " called with an input the console module faults on") != nullptr, message);
        Require(NotImplementedCalls_nid_no_patch() == notImplemented, message);
        Require(errno == 71, "guest pointer failure preserves errno");
        return;
    }
    Require(false, message);
}

template<class TCall>
void RequireInvalidArgument(TCall call, const char* message) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, message);
}

std::string CheckedString(const char* source) {
    std::string result;
    for (;;) {
        char value = 0;
        Require(GuestCopyIn_nid_no_patch(&value, source + result.size(), sizeof(value)),
                "borrowed alias pointer is guest-readable");
        if (!value) return result;
        result.push_back(value);
    }
}

bool SameName(const char* actual, const char* expected) {
    if (!actual || !expected) return actual == expected;
    return std::strcmp(actual, expected) == 0;
}

void CheckParity(const char* alias, std::int32_t initial) {
    UErrorCode nativeStatus = static_cast<UErrorCode>(initial);
    const auto count = ucnv_countAliases(alias, &nativeStatus);
    std::vector<const char*> expected(count);
    if (U_SUCCESS(nativeStatus) && count != 0) ucnv_getAliases(alias, expected.data(), &nativeStatus);

    std::vector<const char*> actual(static_cast<std::size_t>(count) + 2,
                                    reinterpret_cast<const char*>(std::uintptr_t{0x1234}));
    std::int32_t guestStatus = initial;
    ucnv_getAliases_nid_postfix(alias, actual.data() + 1, &guestStatus);
    Require(guestStatus == static_cast<std::int32_t>(nativeStatus), "status matches pinned ICU");
    Require(actual.front() == reinterpret_cast<const char*>(std::uintptr_t{0x1234}) &&
            actual.back() == reinterpret_cast<const char*>(std::uintptr_t{0x1234}), "output canaries remain intact");
    for (std::size_t index = 0; index < count; ++index) {
        Require(CheckedString(actual[index + 1]) == expected[index], "alias value and order match pinned ICU");
        Require(CheckedString(expected[index]) == expected[index], "native alias storage is guest-readable");
    }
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

void Parity() {
    static_assert(std::is_same_v<decltype(&ucnv_getAliases_nid_postfix),
                  void (APS5_VABI*)(const char*, const char**, std::int32_t*)>);
    const std::string shortLimit(UCNV_MAX_CONVERTER_NAME_LENGTH - 1, 'a');
    const std::string exactLimit(UCNV_MAX_CONVERTER_NAME_LENGTH, 'a');
    const std::string pastLimit(UCNV_MAX_CONVERTER_NAME_LENGTH + 1, 'a');
    for (std::int32_t status : {0, -1, -128, 1, 15}) {
        CheckParity(nullptr, status);
        CheckParity("", status);
        CheckParity("UTF-8", status);
        CheckParity("u*T@f08", status);
        CheckParity("not-a-converter", status);
        CheckParity(shortLimit.c_str(), status);
        CheckParity(exactLimit.c_str(), status);
        CheckParity(pastLimit.c_str(), status);
    }
    if (const char* ambiguous = AmbiguousAlias())
        for (std::int32_t status : {0, static_cast<std::int32_t>(U_AMBIGUOUS_ALIAS_WARNING)}) CheckParity(ambiguous, status);
}

void CheckLookup(const char* alias, std::int32_t initial) {
    auto nativeStatus = static_cast<UErrorCode>(initial);
    UBool option = 44;
    const auto* expected = ucnv_io_getConverterName(alias, &option, &nativeStatus);
    auto status = initial;
    std::array<std::int8_t, 3> bytes{11, 44, 99};
    const auto* got = ucnv_io_getConverterName_nid_postfix(alias, &bytes[1], &status);
    Require(SameName(got, expected), "alias lookup name");
    Require(bytes.front() == 11 && bytes[1] == option && bytes.back() == 99, "alias lookup option byte");
    Require(status == static_cast<std::int32_t>(nativeStatus), "alias lookup status");
    if (got) Require(CheckedString(got) == expected, "borrowed converter name");
    status = initial;
    Require(SameName(ucnv_io_getConverterName_nid_postfix(alias, nullptr, &status), expected), "option omitted");
    Require(status == static_cast<std::int32_t>(nativeStatus), "status without option");
}

void Catalog() {
    const std::string longName(UCNV_MAX_CONVERTER_NAME_LENGTH, 'a');
    for (std::int32_t initial : {0, -128, -122, 1}) {
        auto nativeStatus = static_cast<UErrorCode>(initial);
        const auto count = ucnv_io_countKnownConverters(&nativeStatus);
        auto status = initial;
        Require(ucnv_io_countKnownConverters_nid_postfix(&status) == count, "alias catalog size");
        Require(status == static_cast<std::int32_t>(nativeStatus), "catalog status");
        for (const char* name : {static_cast<const char*>(nullptr), "", "UTF-8", "u*T@f08", "x-UTF-8",
                                 "EUC-JP", "missing-converter", longName.c_str()})
            CheckLookup(name, initial);
        if (const auto* ambiguous = AmbiguousAlias()) CheckLookup(ambiguous, initial);
    }
    UErrorCode status = U_ZERO_ERROR;
    UEnumeration* names = ucnv_openAllNames(&status);
    std::uint32_t visited = 0;
    while (const auto* name = uenum_next(names, nullptr, &status)) {
        CheckLookup(name, 0);
        ++visited;
    }
    uenum_close(names);
    Require(U_SUCCESS(status) && visited && visited == ucnv_io_countKnownConverters(&status), "whole catalog");
}

void GuestPointers() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    auto* pages = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr, "allocate guest pages");
#else
    const long configured = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = static_cast<std::size_t>(configured > 0 ? configured : 4096);
    void* mapping = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED, "allocate guest pages");
    auto* pages = static_cast<char*>(mapping);
#endif
    const std::int32_t success = 0;
    const std::int32_t failure = 1;
    std::memcpy(pages, &success, sizeof(success));
    std::memcpy(pages + 16, &failure, sizeof(failure));
    const std::int32_t warning = U_AMBIGUOUS_ALIAS_WARNING;
    std::memcpy(pages + 32, &warning, sizeof(warning));
    std::memcpy(pages + pageSize - 6, "UTF-8", 6);
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages, pageSize, PAGE_READONLY, &previous) != 0, "protect input page");
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "protect guard page");
#else
    Require(mprotect(pages, pageSize, PROT_READ) == 0, "protect input page");
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, "protect guard page");
#endif
    auto* readOnlySuccess = reinterpret_cast<std::int32_t*>(pages);
    auto* readOnlyFailure = reinterpret_cast<std::int32_t*>(pages + 16);
    auto* readOnlyWarning = reinterpret_cast<std::int32_t*>(pages + 32);
    auto* invalidStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    const auto* invalidAlias = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    auto** invalidOutput = reinterpret_cast<const char**>(std::uintptr_t{0x10});

    auto* noAccess = reinterpret_cast<std::int8_t*>(pages + pageSize);
    RequireInvalidArgument([&] { ucnv_io_countKnownConverters_nid_postfix(nullptr); }, "catalog null status");
    RequireInvalidArgument([&] { ucnv_io_getConverterName_nid_postfix(invalidAlias, noAccess, nullptr); },
                           "lookup null status");
    RequireRuntimeError([&] { ucnv_io_countKnownConverters_nid_postfix(invalidStatus); }, "catalog bad status");
    Require(!ucnv_io_getConverterName_nid_postfix(invalidAlias, noAccess, readOnlyFailure), "failed lookup");
    RequireRuntimeError([&] { ucnv_io_getConverterName_nid_postfix(invalidAlias, noAccess, readOnlySuccess); },
                        "lookup unreadable alias");
    Require(!ucnv_io_getConverterName_nid_postfix("missing", noAccess, readOnlySuccess), "miss skips option");
    RequireRuntimeError([&] { ucnv_io_getConverterName_nid_postfix("UTF-8", noAccess, readOnlySuccess); },
                        "lookup unwritable option");
    Require(ucnv_io_getConverterName_nid_postfix(pages + pageSize - 6, nullptr, readOnlyWarning),
            "lookup to page boundary leaves existing warning alone");
    RequireRuntimeError([&] { ucnv_io_getConverterName_nid_postfix(nullptr, nullptr, readOnlySuccess); },
                        "lookup error needs writable status");

    RequireInvalidArgument([&] { ucnv_getAliases_nid_postfix(invalidAlias, invalidOutput, nullptr); },
                           "null status throws before other pointers are read");
    RequireRuntimeError([&] { ucnv_getAliases_nid_postfix("UTF-8", nullptr, invalidStatus); },
                        "unreadable status throws");
    ucnv_getAliases_nid_postfix(invalidAlias, invalidOutput, readOnlyFailure);
    Require(*readOnlyFailure == failure, "prefailed read-only status returns before other pointers are read");
    RequireRuntimeError([&] { ucnv_getAliases_nid_postfix("UTF-8", nullptr, readOnlySuccess); },
                        "read-only status faults when ICU writes it, and a null alias array faults");

    UErrorCode probeStatus = U_ZERO_ERROR;
    const auto count = ucnv_countAliases("UTF-8", &probeStatus);
    std::int32_t boundaryStatus = 0;
    std::vector<const char*> aliases(static_cast<std::size_t>(count) + 2,
                                     reinterpret_cast<const char*>(std::uintptr_t{0x5678}));
    ucnv_getAliases_nid_postfix(pages + pageSize - 6, aliases.data() + 1, &boundaryStatus);
    Require(boundaryStatus == static_cast<std::int32_t>(probeStatus), "page-boundary alias status matches native");
    if (U_SUCCESS(probeStatus) && count != 0) {
        RequireRuntimeError([&] { ucnv_getAliases_nid_postfix(invalidAlias, aliases.data() + 1, &boundaryStatus); },
                            "unreadable alias throws after alias data is available");
        boundaryStatus = 0;
        RequireRuntimeError([&] { ucnv_getAliases_nid_postfix("UTF-8", invalidOutput, &boundaryStatus); },
                            "unwritable alias array throws without a partial write");
    } else {
        boundaryStatus = 0;
        ucnv_getAliases_nid_postfix(invalidAlias, invalidOutput, &boundaryStatus);
        Require(boundaryStatus == static_cast<std::int32_t>(probeStatus),
                "alias-data failure precedes input and output access");
    }
    if (const char* ambiguous = AmbiguousAlias()) {
        RequireRuntimeError([&] { ucnv_io_getConverterName_nid_postfix(ambiguous, nullptr, readOnlyWarning); },
                            "lookup writes even a repeated warning");
        RequireRuntimeError([&] { ucnv_countAliases_nid_postfix(ambiguous, readOnlyWarning); },
                            "count: ICU's write of the warning already in a read-only status faults");
        RequireRuntimeError([&] { ucnv_getAlias_nid_postfix(ambiguous, 0, readOnlyWarning); },
                            "alias: ICU's write of the warning already in a read-only status faults");
        RequireRuntimeError([&] { ucnv_getStandardName_nid_postfix(ambiguous, "IANA", readOnlyWarning); },
                            "standard: ICU's write of the warning already in a read-only status faults");
        UErrorCode countStatus = U_ZERO_ERROR;
        std::vector<const char*> output(ucnv_countAliases(ambiguous, &countStatus));
        RequireRuntimeError([&] { ucnv_getAliases_nid_postfix(ambiguous, output.data(), readOnlyWarning); },
                            "aliases: ICU's write of the warning already in a read-only status faults");
        Require(std::all_of(output.begin(), output.end(), [](const char* value) { return value == nullptr; }),
                "aliases: the status write faults before the alias array changes");
        std::int32_t writable = 0;
        RequireRuntimeError([&] { ucnv_getAliases_nid_postfix(ambiguous, nullptr, &writable); },
                            "aliases: a null alias array faults after the status write");
        Require(writable == static_cast<std::int32_t>(U_AMBIGUOUS_ALIAS_WARNING), "aliases: ICU writes the status before the alias array");
        UErrorCode nativeStatus = U_ZERO_ERROR;
        const auto nativeCount = ucnv_countAliases("UTF-8", &nativeStatus);
        Require(nativeStatus != U_ZERO_ERROR ||
                ucnv_countAliases_nid_postfix("UTF-8", readOnlyWarning) == nativeCount,
                "a read-only warning status is left alone when ICU does not write it");
    }

#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 3);
#endif
}


void NameQueries() {
    static_assert(std::is_same_v<decltype(&ucnv_countAvailable_nid_postfix), std::int32_t (APS5_VABI*)()>);
    static_assert(std::is_same_v<decltype(&ucnv_getAvailableName_nid_postfix),
                  const char* (APS5_VABI*)(std::int32_t)>);
    static_assert(std::is_same_v<decltype(&ucnv_countStandards_nid_postfix), std::uint16_t (APS5_VABI*)()>);
    static_assert(std::is_same_v<decltype(&ucnv_countAliases_nid_postfix),
                  std::uint16_t (APS5_VABI*)(const char*, std::int32_t*)>);
    static_assert(std::is_same_v<decltype(&ucnv_getAlias_nid_postfix),
                  const char* (APS5_VABI*)(const char*, std::uint16_t, std::int32_t*)>);
    static_assert(std::is_same_v<decltype(&ucnv_getStandardName_nid_postfix),
                  const char* (APS5_VABI*)(const char*, const char*, std::int32_t*)>);

    const auto available = ucnv_countAvailable();
    Require(ucnv_countAvailable_nid_postfix() == available, "available count matches pinned ICU");
    for (std::int32_t index : {-1, 0, 1, available - 1, available, available + 1})
        Require(SameName(ucnv_getAvailableName_nid_postfix(index), ucnv_getAvailableName(index)),
                "available name matches pinned ICU");
    Require(ucnv_countStandards_nid_postfix() == ucnv_countStandards(), "standard count matches pinned ICU");

    const std::string pastLimit(UCNV_MAX_CONVERTER_NAME_LENGTH + 1, 'a');
    const char* names[] = {nullptr, "", "UTF-8", "u*T@f08", "ISO-8859-1", "not-a-converter", pastLimit.c_str()};
    const char* standards[] = {nullptr, "", "MIME", "IANA", "WINDOWS", "not-a-standard"};
    for (std::int32_t initial : {0, -1, -128, 1, 15}) {
        for (const char* name : names) {
            UErrorCode nativeStatus = static_cast<UErrorCode>(initial);
            const auto count = ucnv_countAliases(name, &nativeStatus);
            std::int32_t guestStatus = initial;
            Require(ucnv_countAliases_nid_postfix(name, &guestStatus) == count &&
                    guestStatus == static_cast<std::int32_t>(nativeStatus), "alias count matches pinned ICU");
            for (std::uint16_t index : {std::uint16_t{0}, std::uint16_t{1}, count, std::uint16_t{0xffff}}) {
                nativeStatus = static_cast<UErrorCode>(initial);
                const char* expected = ucnv_getAlias(name, index, &nativeStatus);
                guestStatus = initial;
                const char* actual = ucnv_getAlias_nid_postfix(name, index, &guestStatus);
                Require(SameName(actual, expected) && guestStatus == static_cast<std::int32_t>(nativeStatus),
                        "alias matches pinned ICU");
                if (actual) Require(CheckedString(actual) == actual, "alias storage is guest-readable");
            }
            for (const char* standard : standards) {
                nativeStatus = static_cast<UErrorCode>(initial);
                const char* expected = ucnv_getStandardName(name, standard, &nativeStatus);
                guestStatus = initial;
                const char* actual = ucnv_getStandardName_nid_postfix(name, standard, &guestStatus);
                Require(SameName(actual, expected) && guestStatus == static_cast<std::int32_t>(nativeStatus),
                        "standard name matches pinned ICU");
                if (actual) Require(CheckedString(actual) == actual, "standard name storage is guest-readable");
            }
        }
    }

    const auto* invalid = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    auto* invalidStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    RequireInvalidArgument([&] { ucnv_countAliases_nid_postfix(invalid, nullptr); }, "count: null status throws");
    RequireInvalidArgument([&] { ucnv_getAlias_nid_postfix(invalid, 0, nullptr); }, "alias: null status throws");
    RequireInvalidArgument([&] { ucnv_getStandardName_nid_postfix(invalid, invalid, nullptr); },
                           "standard: null status throws");
    RequireRuntimeError([&] { ucnv_countAliases_nid_postfix("UTF-8", invalidStatus); }, "count: bad status throws");
    std::int32_t failed = 1;
    Require(ucnv_countAliases_nid_postfix(invalid, &failed) == 0 && failed == 1, "count: prefailed status returns");
    Require(!ucnv_getAlias_nid_postfix(invalid, 0, &failed) && failed == 1, "alias: prefailed status returns");
    Require(!ucnv_getStandardName_nid_postfix(invalid, invalid, &failed) && failed == 1,
            "standard: prefailed status returns");
    std::int32_t ok = 0;
    RequireRuntimeError([&] { ucnv_countAliases_nid_postfix(invalid, &ok); }, "count: unreadable alias throws");
    ok = 0;
    RequireRuntimeError([&] { ucnv_getAlias_nid_postfix(invalid, 0, &ok); }, "alias: unreadable alias throws");
    ok = 0;
    RequireRuntimeError([&] { ucnv_getStandardName_nid_postfix("UTF-8", invalid, &ok); },
                        "standard: unreadable standard throws");
    for (const char* name : {static_cast<const char*>(nullptr), ""}) {
        UErrorCode nativeStatus = U_ZERO_ERROR;
        const char* expected = ucnv_getStandardName(name, "IANA", &nativeStatus);
        ok = 0;
        Require(ucnv_getStandardName_nid_postfix(name, invalid, &ok) == expected &&
                ok == static_cast<std::int32_t>(nativeStatus), "standard: a null or empty name does not read the standard");
    }
}

}

int main() {
    Catalog();
    Parity();
    GuestPointers();
    NameQueries();
}
