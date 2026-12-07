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

bool EqualsU16(const char16_t* actual, std::int32_t len, const char16_t* expected) {
    std::int32_t expectedLen = 0;
    while (expected[expectedLen] != 0) ++expectedLen;
    if (len != expectedLen) return false;
    for (std::int32_t i = 0; i < len; ++i) {
        if (actual[i] != expected[i]) return false;
    }
    return actual[len] == 0;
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
    bool threw = false;
    try {
        ureldatefmt_close_nid_postfix(foreign);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw, "foreign handle throws runtime_error");
    for (const auto byte : storage) {
        Require(byte == 0xa5, "foreign handle memory is untouched");
    }

    std::int32_t status = 0;
    auto* fmt = ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, &status);
    Require(fmt != nullptr && status == 0);
    ureldatefmt_close_nid_postfix(fmt);
}

}

namespace UreldatefmtFormat {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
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
    RequireThrows([&] { ureldatefmt_format_nid_postfix(foreign, 0.0, 0, destination, 8, nullptr); });

    std::int32_t status = 0;
    auto* fmt = ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, &status);
    Require(fmt != nullptr && status == 0);

    char16_t buf[64]{};
    Require(ureldatefmt_format_nid_postfix(fmt, -1.0, 4, buf, 64, &status) == 9 && status == 0 && EqualsU16(buf, 9, u"yesterday"));
    Require(ureldatefmt_format_nid_postfix(fmt, 0.0, 4, buf, 64, &status) == 5 && status == 0 && EqualsU16(buf, 5, u"today"));
    Require(ureldatefmt_format_nid_postfix(fmt, 1.0, 4, buf, 64, &status) == 8 && status == 0 && EqualsU16(buf, 8, u"tomorrow"));
    Require(ureldatefmt_format_nid_postfix(fmt, 0.0, 7, buf, 64, &status) == 3 && status == 0 && EqualsU16(buf, 3, u"now"));
    Require(ureldatefmt_format_nid_postfix(fmt, -1.0, 3, buf, 64, &status) == 9 && status == 0 && EqualsU16(buf, 9, u"last week"));
    Require(ureldatefmt_format_nid_postfix(fmt, 1.0, 8, buf, 64, &status) == 11 && status == 0 && EqualsU16(buf, 11, u"next Sunday"));
    Require(ureldatefmt_format_nid_postfix(fmt, -3.0, 4, buf, 64, &status) == 10 && status == 0 && EqualsU16(buf, 10, u"3 days ago"));
    Require(ureldatefmt_format_nid_postfix(fmt, 2.0, 5, buf, 64, &status) == 10 && status == 0 && EqualsU16(buf, 10, u"in 2 hours"));

    status = 0;
    Require(ureldatefmt_format_nid_postfix(fmt, 2.0, 5, nullptr, 0, &status) == 10 && status == 15);
    status = 0;
    Require(ureldatefmt_format_nid_postfix(fmt, 2.0, 5, buf, 10, &status) == 10 && status == -124);
    status = 0;
    Require(ureldatefmt_format_nid_postfix(fmt, 2.0, 5, nullptr, 4, &status) == 0 && status == 1);
    status = 0;
    Require(ureldatefmt_format_nid_postfix(fmt, 2.0, 99, buf, 64, &status) == 0 && status == 1);

    ureldatefmt_close_nid_postfix(fmt);
}

}

namespace UreldatefmtOpen {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ureldatefmt_open_nid_postfix), URelativeDateTimeFormatter* (APS5_VABI*)(const char*, UNumberFormat*, std::int32_t, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, &status) == nullptr && status == 1);

    status = 0;
    Require(ureldatefmt_open_nid_postfix("en", nullptr, 3, 0, &status) == nullptr && status == 1);
    status = 0;
    Require(ureldatefmt_open_nid_postfix("en", nullptr, 0, 301, &status) == nullptr && status == 1);

    status = 0;
    auto* cap = ureldatefmt_open_nid_postfix(nullptr, nullptr, 1, 258, &status);
    Require(cap != nullptr && status == 0);
    char16_t buf[64]{};
    Require(ureldatefmt_format_nid_postfix(cap, -1.0, 4, buf, 64, &status) == 9 && status == 0 && EqualsU16(buf, 9, u"Yesterday"));
    ureldatefmt_close_nid_postfix(cap);

    RequireThrows([&] { ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, nullptr); });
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

    rejectsRuntime([&] { ureldatefmt_format_nid_postfix(nullptr, 0.0, 0, nullptr, 1, badStatus); });
    rejectsRuntime([&] { ureldatefmt_format_nid_postfix(nullptr, 0.0, 0, nullptr, 1, roZero); });
    IcuRecoveredTest::Require(ureldatefmt_format_nid_postfix(nullptr, 0.0, 0, buffer, 2, roFailing) == 0);

    rejectsRuntime([&] { ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, badStatus); });
    IcuRecoveredTest::Require(ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, roFailing) == nullptr);

#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
}

}

namespace UreldatefmtFormatNumeric {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ureldatefmt_formatNumeric_nid_postfix),
                             std::int32_t (APS5_VABI*)(const URelativeDateTimeFormatter*, double, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 0;
    auto* fmt = ureldatefmt_open_nid_postfix("en", nullptr, 0, 0, &status);
    Require(fmt != nullptr && status == 0);

    char16_t buf[64]{};
    Require(ureldatefmt_formatNumeric_nid_postfix(fmt, -1.0, 4, buf, 64, &status) == 9 && status == 0 && EqualsU16(buf, 9, u"1 day ago"));
    Require(ureldatefmt_formatNumeric_nid_postfix(fmt, 1.0, 4, buf, 64, &status) == 8 && status == 0 && EqualsU16(buf, 8, u"in 1 day"));
    Require(ureldatefmt_formatNumeric_nid_postfix(fmt, -0.0, 7, buf, 64, &status) == 13 && status == 0 && EqualsU16(buf, 13, u"0 seconds ago"));
    Require(ureldatefmt_formatNumeric_nid_postfix(fmt, 0.0, 7, buf, 64, &status) == 12 && status == 0 && EqualsU16(buf, 12, u"in 0 seconds"));
    ureldatefmt_close_nid_postfix(fmt);

    status = 0;
    auto* narrow = ureldatefmt_open_nid_postfix("en", nullptr, 2, 0, &status);
    Require(narrow != nullptr && status == 0);
    Require(ureldatefmt_formatNumeric_nid_postfix(narrow, -5.0, 7, buf, 64, &status) == 6 && status == 0 && EqualsU16(buf, 6, u"5s ago"));
    Require(ureldatefmt_formatNumeric_nid_postfix(narrow, 5.0, 7, buf, 64, &status) == 5 && status == 0 && EqualsU16(buf, 5, u"in 5s"));
    ureldatefmt_close_nid_postfix(narrow);

    RequireThrows([&] { ureldatefmt_formatNumeric_nid_postfix(nullptr, 2.0, 7, buf, 8, nullptr); });
}

}

void CheckIcuRelativeDateTimeFormatter() {
    UreldatefmtClose::Run();
    UreldatefmtFormat::Run();
    UreldatefmtFormatNumeric::Run();
    UreldatefmtOpen::Run();
    RelativeDateTimeFormatterGuestPointers::Run();
}
