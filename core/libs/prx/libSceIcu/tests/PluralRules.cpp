#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <string_view>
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

namespace UplrulesClose {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&uplrules_close_nid_postfix), void (APS5_VABI*)(UPluralRules*)>);

namespace {

void CheckNonNullThrows(UPluralRules* handle) {
    try {
        uplrules_close_nid_postfix(handle);
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()) == "uplrules_close_nid_postfix not implemented", "unexpected runtime_error message");
        return;
    }
    Require(false, "non-null handle did not throw");
}

}

void Run() {
    uplrules_close_nid_postfix(nullptr);
    uplrules_close_nid_postfix(nullptr);

    alignas(8) std::array<std::uint8_t, 64> storage;
    storage.fill(0xa5);
    CheckNonNullThrows(reinterpret_cast<UPluralRules*>(storage.data()));
    for (const std::uint8_t byte : storage) {
        Require(byte == 0xa5, "non-null close modified caller storage");
    }
    CheckNonNullThrows(reinterpret_cast<UPluralRules*>(static_cast<std::uintptr_t>(1)));
}

} // namespace UplrulesClose

namespace UplrulesOpenForType {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&uplrules_openForType_nid_postfix), UPluralRules* (APS5_VABI*)(const char*, std::int32_t, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t UnsupportedError = 16;

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    const std::array<std::int32_t, 3> usable{0, 1, -1};
    const std::array<std::int32_t, 3> beyond{2, 3, 0x7fffffff};

    for (const auto incoming : failing) {
        for (const auto type : usable) {
            std::int32_t status = incoming;
            Require(uplrules_openForType_nid_postfix("en", type, &status) == nullptr);
            Require(status == incoming);
        }

        for (const auto type : beyond) {
            std::int32_t status = incoming;
            Require(uplrules_openForType_nid_postfix("en", type, &status) == nullptr);
            Require(status == incoming);
        }
    }

    for (const auto incoming : passing) {
        for (const auto type : std::array<std::int32_t, 2>{0, 1}) {
            std::int32_t status = incoming;
            UPluralRules* rules = uplrules_openForType_nid_postfix("en", type, &status);
            if (rules != nullptr) {
                Require(status <= 0 || status == 2);
                uplrules_close_nid_postfix(rules);
            } else {
                Require(status == 2);
            }
        }

        for (const auto type : beyond) {
            std::int32_t status = incoming;
            Require(uplrules_openForType_nid_postfix("en", type, &status) == nullptr);
            Require(status == IllegalArgument);
        }
    }

    RequireThrows([&] { uplrules_openForType_nid_postfix("en", 0, nullptr); });
}

} // namespace UplrulesOpenForType

namespace PluralRulesGuestPointers {

void Run() {
    auto rejectsRuntime = [](auto&& call) {
        errno = 71;
        bool threw = false;
        try {
            call();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        IcuRecoveredTest::Require(threw && errno == 71);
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
    IcuRecoveredTest::Require(roPage != nullptr);
#else
    roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    IcuRecoveredTest::Require(roPage != MAP_FAILED);
#endif
    const std::int32_t zero = 0;
    const std::int32_t failing = 1;
    std::memcpy(roPage, &zero, sizeof(zero));
    std::memcpy(static_cast<char*>(roPage) + 16, &failing, sizeof(failing));
#ifdef _WIN32
    DWORD oldProtect = 0;
    IcuRecoveredTest::Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    IcuRecoveredTest::Require(mprotect(roPage, pageSize, PROT_READ) == 0);
#endif
    auto* roZero = static_cast<std::int32_t*>(roPage);
    auto* roFailing = reinterpret_cast<std::int32_t*>(static_cast<char*>(roPage) + 16);
    auto* badStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});

    rejectsRuntime([&] { uplrules_openForType_nid_postfix("en", 0, badStatus); });
    rejectsRuntime([&] { uplrules_openForType_nid_postfix("en", 2, roZero); });
    IcuRecoveredTest::Require(uplrules_openForType_nid_postfix("en", 2, roFailing) == nullptr);

#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
}

}

namespace UplrulesKeywordsAndSelect {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&uplrules_getKeywords_nid_postfix), UEnumeration* (APS5_VABI*)(const UPluralRules*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uplrules_selectWithFormat_nid_postfix),
                             std::int32_t (APS5_VABI*)(const UPluralRules*, double, const UNumberFormat*, char16_t*, std::int32_t, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::array<std::int32_t, 7> Failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
constexpr std::array<std::int32_t, 4> Passing{0, -128, -124, -1};

} // namespace

void Run() {
    const auto storage = Filler();
    const auto rules = reinterpret_cast<const UPluralRules*>(storage.data());
    const auto format = reinterpret_cast<const UNumberFormat*>(storage.data());
    char16_t buffer[8]{};
    for (const auto incoming : Failing) {
        std::int32_t status = incoming;
        Require(uplrules_getKeywords_nid_postfix(rules, &status) == nullptr);
        Require(uplrules_getKeywords_nid_postfix(nullptr, &status) == nullptr);
        Require(uplrules_selectWithFormat_nid_postfix(rules, 1.0, format, buffer, 8, &status) == 0);
        Require(uplrules_selectWithFormat_nid_postfix(nullptr, 1.0, nullptr, nullptr, -1, &status) == 0);
        Require(status == incoming);
    }
    for (const auto incoming : Passing) {
        std::int32_t status = incoming;
        Require(uplrules_getKeywords_nid_postfix(nullptr, &status) == nullptr);
        Require(status == IllegalArgument);
        const auto illegal = [&](const UPluralRules* target, const UNumberFormat* number, char16_t* keyword, std::int32_t capacity) {
            status = incoming;
            Require(uplrules_selectWithFormat_nid_postfix(target, 1.0, number, keyword, capacity, &status) == 0);
            Require(status == IllegalArgument);
        };
        illegal(nullptr, format, buffer, 8);
        illegal(rules, nullptr, buffer, 8);
        illegal(rules, format, nullptr, 1);
        illegal(rules, format, nullptr, -1);
        illegal(rules, format, buffer, -1);
        status = incoming;
        RequireThrows([&] { uplrules_getKeywords_nid_postfix(rules, &status); });
        RequireThrows([&] { uplrules_selectWithFormat_nid_postfix(rules, 1.0, format, buffer, 8, &status); });
        RequireThrows([&] { uplrules_selectWithFormat_nid_postfix(rules, 1.0, format, nullptr, 0, &status); });
        RequireThrows([&] { uplrules_selectWithFormat_nid_postfix(rules, 1.0, format, buffer, 0, &status); });
        Require(status == incoming);
    }
    RequireThrows([&] { uplrules_getKeywords_nid_postfix(rules, nullptr); });
    RequireThrows([&] { uplrules_selectWithFormat_nid_postfix(rules, 1.0, format, buffer, 8, nullptr); });
    for (const auto unit : buffer) Require(unit == 0);
    Require(Unchanged(storage));

    std::int32_t status = 0;
    UPluralRules* realRules = uplrules_openForType_nid_postfix("en", 0, &status);
    if (realRules != nullptr && status <= 0) {
        UEnumeration* keywords = uplrules_getKeywords_nid_postfix(realRules, &status);
        Require(keywords != nullptr && status <= 0);
        const std::int32_t count = uenum_count_nid_postfix(keywords, &status);
        Require(count == 2 && status <= 0);
        std::int32_t len = 0;
        const char* first = uenum_next_nid_postfix(keywords, &len, &status);
        Require(first != nullptr && std::string_view(first, static_cast<std::size_t>(len)) == "one" && status <= 0);
        const char* second = uenum_next_nid_postfix(keywords, &len, &status);
        Require(second != nullptr && std::string_view(second, static_cast<std::size_t>(len)) == "other" && status <= 0);
        Require(uenum_next_nid_postfix(keywords, &len, &status) == nullptr && status <= 0);
        uenum_close_nid_postfix(keywords);
        uplrules_close_nid_postfix(realRules);
        RequireThrows([&] { uplrules_close_nid_postfix(realRules); });
    } else if (realRules != nullptr) {
        Require(status == 2);
        uplrules_close_nid_postfix(realRules);
    } else {
        Require(status == 2);
    }
}

} // namespace UplrulesKeywordsAndSelect

namespace PluralRulesHeap {

void* APS5_VABI Allocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    std::free(memory);
}

} // namespace PluralRulesHeap

void CheckIcuPluralRules() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(nullptr, PluralRulesHeap::Allocate, PluralRulesHeap::Reallocate,
                                     PluralRulesHeap::Release, &status);
    IcuRecoveredTest::Require(status == 0, "install a guest allocator for keyword enumerations");
    UplrulesClose::Run();
    UplrulesKeywordsAndSelect::Run();
    UplrulesOpenForType::Run();
    PluralRulesGuestPointers::Run();
    u_cleanup_nid_postfix();
}
