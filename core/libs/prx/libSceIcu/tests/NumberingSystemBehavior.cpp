#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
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

constexpr std::int32_t UnsupportedError = 16;
constexpr std::int32_t UsingFallbackWarning = -128;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU numbering system check failed at line %u\n", location.line());
    std::abort();
}

void* APS5_VABI TestAllocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI TestReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI TestRelease(const void*, void* memory) {
    std::free(memory);
}

template<typename TException = std::exception, typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const TException&) {
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

void CheckOpenLocale() {
    struct Case {
        const char* locale;
        const char* expectedName;
        std::int8_t expectedAlgorithmic;
        bool allowFallbackWarning;
    };
    const std::array<Case, 8> cases{{
        {"en", "latn", 0, false},
        {"en_US", "latn", 0, false},
        {"en@numbers=hanidec", "hanidec", 0, false},
        {"en@numbers=arab", "arab", 0, false},
        {"en@numbers=roman", "roman", 1, false},
        {"ar_EG@numbers=native", "arab", 0, false},
        {"zh_TW@numbers=traditional", "hant", 1, false},
        {"", "latn", 0, true},
    }};
    for (const auto& entry : cases) {
        std::int32_t status = 0;
        errno = 23;
        auto* system = unumsys_open_nid_postfix(entry.locale, &status);
        Require(errno == 23);
        if (!system || !(status == 0 || (entry.allowFallbackWarning && status == UsingFallbackWarning))) {
            std::fprintf(stderr, "open('%s') -> ptr=%p status=%d\n", entry.locale, static_cast<void*>(system), status);
            std::abort();
        }
        const char* name = unumsys_getName_nid_postfix(system);
        if (!name || std::string_view(name) != entry.expectedName) {
            std::fprintf(stderr, "open('%s') name='%s' expected='%s' status=%d\n", entry.locale, name ? name : "(null)",
                         entry.expectedName, status);
            std::abort();
        }
        Require(unumsys_isAlgorithmic_nid_postfix(system) == entry.expectedAlgorithmic);
        unumsys_close_nid_postfix(system);
    }

    std::int32_t unknownStatus = 0;
    Require(unumsys_open_nid_postfix("en@numbers=notarealnumsys", &unknownStatus) == nullptr);
    Require(unknownStatus == UnsupportedError);
}

void CheckGuestDefaultLocale() {
    std::int32_t status = 0;
    uloc_setDefault_nid_postfix("en_US@numbers=arab", &status);
    Require(status == 0);
    auto* arab = unumsys_open_nid_postfix(nullptr, &status);
    Require(arab != nullptr && status <= 0);
    Require(std::string_view(unumsys_getName_nid_postfix(arab)) == "arab");
    Require(unumsys_isAlgorithmic_nid_postfix(arab) == 0);
    unumsys_close_nid_postfix(arab);

    status = 0;
    uloc_setDefault_nid_postfix("en_US@numbers=hanidec", &status);
    Require(status == 0);
    auto* hanidec = unumsys_open_nid_postfix(nullptr, &status);
    Require(hanidec != nullptr && status <= 0);
    Require(std::string_view(unumsys_getName_nid_postfix(hanidec)) == "hanidec");
    Require(unumsys_isAlgorithmic_nid_postfix(hanidec) == 0);
    unumsys_close_nid_postfix(hanidec);

    status = 0;
    uloc_setDefault_nid_postfix(nullptr, &status);
    Require(status == 0);
}

void CheckOpenByName() {
    struct Case {
        const char* name;
        std::int8_t expectedAlgorithmic;
    };
    for (const auto& entry : std::array<Case, 5>{{
             {"latn", 0},
             {"arab", 0},
             {"fullwide", 0},
             {"hanidec", 0},
             {"roman", 1},
         }}) {
        std::int32_t status = 0;
        errno = 37;
        auto* system = unumsys_openByName_nid_postfix(entry.name, &status);
        Require(errno == 37);
        Require(system != nullptr && status == 0);
        const char* actual = unumsys_getName_nid_postfix(system);
        Require(actual != nullptr && std::string_view(actual) == entry.name);
        Require(unumsys_isAlgorithmic_nid_postfix(system) == entry.expectedAlgorithmic);
        unumsys_close_nid_postfix(system);
    }

    for (const char* invalid : {static_cast<const char*>(nullptr), "", "xyz", "default", "native", "traditional"}) {
        std::int32_t status = 0;
        Require(unumsys_openByName_nid_postfix(invalid, &status) == nullptr);
        Require(status == UnsupportedError);
    }
}

void CheckAvailableNames() {
    std::int32_t status = 0;
    errno = 41;
    UEnumeration* enumeration = unumsys_openAvailableNames_nid_postfix(&status);
    Require(errno == 41);
    Require(enumeration != nullptr && status == 0);

    const std::int32_t count = uenum_count_nid_postfix(enumeration, &status);
    Require(status == 0 && count > 10);

    std::vector<std::string> asciiNames;
    for (;;) {
        std::int32_t len = -1;
        const char* next = uenum_next_nid_postfix(enumeration, &len, &status);
        Require(status == 0);
        if (!next) break;
        Require(len > 0);
        asciiNames.emplace_back(next, static_cast<std::size_t>(len));
    }
    Require(static_cast<std::int32_t>(asciiNames.size()) == count);
    Require(std::find(asciiNames.begin(), asciiNames.end(), "latn") != asciiNames.end());
    Require(std::find(asciiNames.begin(), asciiNames.end(), "arab") != asciiNames.end());
    Require(std::find(asciiNames.begin(), asciiNames.end(), "hanidec") != asciiNames.end());
    Require(std::find(asciiNames.begin(), asciiNames.end(), "roman") != asciiNames.end());

    uenum_reset_nid_postfix(enumeration, &status);
    Require(status == 0);
    std::size_t index = 0;
    for (;;) {
        std::int32_t len = -1;
        const char16_t* unext = uenum_unext_nid_postfix(enumeration, &len, &status);
        Require(status == 0);
        if (!unext) break;
        Require(index < asciiNames.size());
        std::string converted;
        for (std::int32_t i = 0; i < len; ++i) converted.push_back(static_cast<char>(unext[i]));
        Require(converted == asciiNames[index++]);
    }
    Require(index == asciiNames.size());
    uenum_close_nid_postfix(enumeration);

    for (const std::string& name : asciiNames) {
        std::int32_t openStatus = 0;
        auto* system = unumsys_openByName_nid_postfix(name.c_str(), &openStatus);
        Require(system != nullptr && openStatus == 0);
        Require(std::string_view(unumsys_getName_nid_postfix(system)) == name);
        unumsys_close_nid_postfix(system);
    }
}

void CheckLifecycleAndPointers() {
    std::int32_t status = 0;
    auto* system = unumsys_openByName_nid_postfix("roman", &status);
    Require(system != nullptr && status == 0);
    unumsys_close_nid_postfix(system);
    RequireThrows([&] { unumsys_close_nid_postfix(system); });
    RequireThrows([&] { unumsys_getName_nid_postfix(system); });
    RequireThrows([&] { unumsys_isAlgorithmic_nid_postfix(system); });

    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
#endif
    void* roPage = nullptr;
#ifdef _WIN32
    roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(roPage != nullptr);
#else
    roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(roPage != MAP_FAILED);
#endif
    const std::int32_t zero = 0;
    const std::int32_t failing = 1;
    std::memcpy(roPage, &zero, sizeof(zero));
    std::memcpy(static_cast<char*>(roPage) + 16, &failing, sizeof(failing));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(roPage, pageSize, PROT_READ) == 0);
#endif
    auto* roZero = static_cast<std::int32_t*>(roPage);
    auto* roFailing = reinterpret_cast<std::int32_t*>(static_cast<char*>(roPage) + 16);
    auto* badStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    const auto* badText = reinterpret_cast<const char*>(std::uintptr_t{0x10});

    Require(unumsys_open_nid_postfix(badText, roFailing) == nullptr);
    Require(unumsys_openByName_nid_postfix(badText, roFailing) == nullptr);
    Require(unumsys_openAvailableNames_nid_postfix(roFailing) == nullptr);

    RequireThrows<GuestFaultError>([&] { unumsys_open_nid_postfix("en", nullptr); });
    RequireThrows<GuestFaultError>([&] { unumsys_openByName_nid_postfix("latn", nullptr); });
    RequireThrows<GuestFaultError>([&] { unumsys_openAvailableNames_nid_postfix(nullptr); });
    RequireThrows<GuestFaultError>([&] { unumsys_open_nid_postfix("en", badStatus); });
    RequireThrows<GuestFaultError>([&] { unumsys_openByName_nid_postfix("latn", badStatus); });
    RequireThrows<GuestFaultError>([&] { unumsys_openAvailableNames_nid_postfix(badStatus); });
    RequireThrows<GuestFaultError>([&] { unumsys_open_nid_postfix(badText, &status); });
    RequireThrows<GuestFaultError>([&] { unumsys_openByName_nid_postfix(badText, &status); });
    RequireThrows<GuestFaultError>([&] { unumsys_openByName_nid_postfix("xyz", roZero); });
    RequireThrows<GuestFaultError>([&] { unumsys_open_nid_postfix("en@numbers=xyz", roZero); });

#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
}

void CheckConcurrency() {
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) {
        workers.emplace_back([] {
            for (int iter = 0; iter < 16; ++iter) {
                std::int32_t status = 0;
                auto* ns = unumsys_openByName_nid_postfix(iter % 2 == 0 ? "latn" : "roman", &status);
                Require(ns != nullptr && status == 0);
                Require(unumsys_getName_nid_postfix(ns) != nullptr);
                Require(unumsys_isAlgorithmic_nid_postfix(ns) == (iter % 2));
                unumsys_close_nid_postfix(ns);

                auto* names = unumsys_openAvailableNames_nid_postfix(&status);
                Require(names != nullptr && status == 0);
                Require(uenum_count_nid_postfix(names, &status) > 10 && status == 0);
                uenum_close_nid_postfix(names);
            }
        });
    }
    for (auto& worker : workers) worker.join();
}

}

int main() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(nullptr, TestAllocate, TestReallocate, TestRelease, &status);
    Require(status == 0);
    CheckOpenLocale();
    CheckGuestDefaultLocale();
    CheckOpenByName();
    CheckAvailableNames();
    CheckLifecycleAndPointers();
    CheckConcurrency();
    u_cleanup_nid_postfix();
    return 0;
}
