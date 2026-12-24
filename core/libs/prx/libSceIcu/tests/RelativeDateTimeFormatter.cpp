#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/General.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <source_location>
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

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MissingResource = 2;
constexpr std::int32_t CapitalizationNone = 256;
constexpr std::int32_t CapitalizationBeginningOfSentence = 258;

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    IcuRecoveredTest::Require(faulted && NotImplementedCalls_nid_no_patch() == notImplemented, location);
}

template<typename TAction>
void RequireInvalidHandle(TAction action, std::source_location location = std::source_location::current()) {
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    IcuRecoveredTest::Require(rejected && NotImplementedCalls_nid_no_patch() == notImplemented, location);
}

}

namespace UreldatefmtClose {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&ureldatefmt_close_nid_postfix), void (APS5_VABI*)(URelativeDateTimeFormatter*)>);

void Run() {
    ureldatefmt_close_nid_postfix(nullptr);
    ureldatefmt_close_nid_postfix(nullptr);

    alignas(8) std::array<std::uint8_t, 64> storage;
    storage.fill(0xa5);
    auto* foreign = reinterpret_cast<URelativeDateTimeFormatter*>(storage.data());
    RequireInvalidHandle([&] { ureldatefmt_close_nid_postfix(foreign); });
    for (const auto byte : storage) {
        Require(byte == 0xa5, "foreign handle memory is untouched");
    }

    std::int32_t status = 0;
    auto* opened = ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, &status);
    Require(opened != nullptr && status <= 0);
    ureldatefmt_close_nid_postfix(opened);
    RequireInvalidHandle([&] { ureldatefmt_close_nid_postfix(opened); });
}

}

namespace UreldatefmtFormat {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&ureldatefmt_format_nid_postfix), std::int32_t (APS5_VABI*)(const URelativeDateTimeFormatter*, double, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 5> failing{1, 2, 7, 15, 16};
    const auto storage = Filler();
    const auto destination = reinterpret_cast<char16_t*>(const_cast<std::uint32_t*>(storage.data()));
    const auto foreign = reinterpret_cast<URelativeDateTimeFormatter*>(const_cast<std::uint32_t*>(storage.data()));

    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(ureldatefmt_format_nid_postfix(foreign, -3.5, 0, destination, 8, &status) == 0);
        Require(status == incoming);
    }
    Require(Unchanged(storage));
    RequireFault([&] { ureldatefmt_format_nid_postfix(foreign, 0.0, 0, destination, 8, nullptr); });

    std::int32_t status = 0;
    Require(ureldatefmt_format_nid_postfix(foreign, 2.0, 5, nullptr, 4, &status) == 0 && status == IllegalArgument);
    status = 0;
    Require(ureldatefmt_format_nid_postfix(foreign, 2.0, 5, destination, -1, &status) == 0 && status == IllegalArgument);

    status = 0;
    RequireInvalidHandle([&] { ureldatefmt_format_nid_postfix(foreign, -1.0, 4, destination, 8, &status); });
    Require(status == 0 && Unchanged(storage));
    RequireFault([&] { ureldatefmt_format_nid_postfix(nullptr, -1.0, 4, destination, 8, &status); });
    Require(status == 0 && Unchanged(storage));
}

}

namespace UreldatefmtOpen {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ureldatefmt_open_nid_postfix), URelativeDateTimeFormatter* (APS5_VABI*)(const char*, UNumberFormat*, std::int32_t, std::int32_t, std::int32_t*)>);

void Run() {
    auto* fakeNumFmt = reinterpret_cast<UNumberFormat*>(std::uintptr_t{0x1000});

    std::int32_t status = 1;
    Require(ureldatefmt_open_nid_postfix("en", fakeNumFmt, 0, CapitalizationNone, &status) == nullptr && status == 1);

    status = 0;
    RequireFault([&] { ureldatefmt_open_nid_postfix("en", fakeNumFmt, 0, CapitalizationNone, &status); });
    Require(status == 0);

    status = 0;
    Require(ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, &status) == nullptr && status == IllegalArgument);

    status = 0;
    Require(ureldatefmt_open_nid_postfix("en", nullptr, 3, CapitalizationNone, &status) == nullptr &&
            (status == IllegalArgument || status == MissingResource));

    status = 0;
    auto* unknownContext = ureldatefmt_open_nid_postfix("en", nullptr, 0, 301, &status);
    Require(unknownContext != nullptr && status <= 0);
    ureldatefmt_close_nid_postfix(unknownContext);

    status = 0;
    auto* sentence = ureldatefmt_open_nid_postfix(nullptr, nullptr, 1, CapitalizationBeginningOfSentence, &status);
    Require(sentence != nullptr && status <= 0);
    ureldatefmt_close_nid_postfix(sentence);

    char oversizedLocale[300]{};
    std::memset(oversizedLocale, 'a', sizeof(oversizedLocale) - 1);
    status = 0;
    Require(ureldatefmt_open_nid_postfix(oversizedLocale, nullptr, 0, CapitalizationNone, &status) == nullptr);
    Require(status == IllegalArgument);

    RequireThrows([&] { ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, nullptr); });
}

}

namespace RelativeDateTimeFormatterGuestPointers {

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
    char16_t buffer[2] = {u'a', u'b'};

    RequireFault([&] { ureldatefmt_format_nid_postfix(nullptr, 0.0, 0, nullptr, 1, badStatus); });
    RequireFault([&] { ureldatefmt_format_nid_postfix(nullptr, 0.0, 0, nullptr, 1, roZero); });
    IcuRecoveredTest::Require(ureldatefmt_format_nid_postfix(nullptr, 0.0, 0, buffer, 2, roFailing) == 0);

    rejectsRuntime([&] { ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, badStatus); });
    std::int32_t localeStatus = 0;
    RequireFault([&] {
        ureldatefmt_open_nid_postfix(reinterpret_cast<const char*>(std::uintptr_t{0x10}), nullptr, 0,
                                     CapitalizationNone, &localeStatus);
    });
    IcuRecoveredTest::Require(localeStatus == 0);
    IcuRecoveredTest::Require(ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, roFailing) == nullptr);

    void* pages = nullptr;
#ifdef _WIN32
    pages = VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    IcuRecoveredTest::Require(pages != nullptr);
#else
    pages = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    IcuRecoveredTest::Require(pages != MAP_FAILED);
#endif
    auto* unterminated = static_cast<char*>(pages) + pageSize - 2;
    std::memcpy(unterminated, "en", 2);
#ifdef _WIN32
    IcuRecoveredTest::Require(
        VirtualProtect(static_cast<char*>(pages) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
    IcuRecoveredTest::Require(mprotect(static_cast<char*>(pages) + pageSize, pageSize, PROT_NONE) == 0);
#endif
    RequireFault([&] { ureldatefmt_open_nid_postfix(unterminated, nullptr, 0, CapitalizationNone, &localeStatus); });
    IcuRecoveredTest::Require(localeStatus == 0);

#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
    munmap(roPage, pageSize);
#endif
}

}

namespace UreldatefmtFormatNumeric {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&ureldatefmt_formatNumeric_nid_postfix),
                             std::int32_t (APS5_VABI*)(const URelativeDateTimeFormatter*, double, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 0;
    char16_t buf[64]{};
    Require(ureldatefmt_formatNumeric_nid_postfix(nullptr, 1.0, 4, nullptr, 4, &status) == 0 && status == IllegalArgument);

    status = 0;
    RequireFault([&] { ureldatefmt_formatNumeric_nid_postfix(nullptr, -1.0, 4, buf, 64, &status); });
    Require(status == 0);

    const auto storage = IcuRecoveredTest::Filler();
    const auto foreign = reinterpret_cast<const URelativeDateTimeFormatter*>(storage.data());
    RequireInvalidHandle([&] { ureldatefmt_formatNumeric_nid_postfix(foreign, -1.0, 4, buf, 64, &status); });
    Require(status == 0 && IcuRecoveredTest::Unchanged(storage));

    RequireFault([&] { ureldatefmt_formatNumeric_nid_postfix(nullptr, 2.0, 7, buf, 8, nullptr); });
}

}

void CheckIcuRelativeDateTimeFormatter() {
    UreldatefmtClose::Run();
    UreldatefmtFormat::Run();
    UreldatefmtFormatNumeric::Run();
    UreldatefmtOpen::Run();
    RelativeDateTimeFormatterGuestPointers::Run();
}
