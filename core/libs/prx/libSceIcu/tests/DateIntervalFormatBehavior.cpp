#include "prx/libSceIcu/ConstrainedFieldPosition.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libc/include/Api.hpp"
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

constexpr std::int32_t InvalidState = 27;
constexpr std::int32_t CalendarGregorian = 1;
constexpr std::int32_t DateCategory = 1;
constexpr double DayMillis = 86400000.0;
constexpr double Jan1_2024_Utc = 1704067200000.0;
constexpr double Jan3_2024_Utc = Jan1_2024_Utc + 2.0 * DayMillis;
constexpr double Feb2_2024_Utc = Jan1_2024_Utc + 32.0 * DayMillis;
constexpr double Jan1_2025_Utc = Jan1_2024_Utc + 366.0 * DayMillis;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU date interval format check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const std::exception&) {
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

std::u16string FormatText(const UFormattedDateInterval* result) {
    std::int32_t status = 0;
    const UFormattedValue* value = udtitvfmt_resultAsValue_nid_postfix(result, &status);
    Require(value != nullptr && status == 0);
    std::int32_t length = 0;
    const char16_t* text = ufmtval_getString_nid_postfix(value, &length, &status);
    Require(text != nullptr && status == 0 && length > 0);
    return std::u16string(text, static_cast<std::size_t>(length));
}

void CheckUnformattedResultAndPositions() {
    std::int32_t status = 0;
    auto* result = udtitvfmt_openResult_nid_postfix(&status);
    Require(result != nullptr && status == 0);
    const UFormattedValue* value = udtitvfmt_resultAsValue_nid_postfix(result, &status);
    Require(value != nullptr && status == 0);

    std::int32_t length = 999;
    Require(ufmtval_getString_nid_postfix(value, &length, &status) == nullptr);
    Require(status == InvalidState);

    status = 0;
    auto* formatter = udtitvfmt_open_nid_postfix("en_US", u"yMMMd", 5, u"UTC", 3, &status);
    Require(formatter != nullptr && status <= 0);
    status = 0;
    errno = 23;
    udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, Jan3_2024_Utc, result, &status);
    Require(errno == 23);
    Require(status == 0);

    const std::u16string formatted = FormatText(result);
    Require(formatted.find(u"Jan") != std::u16string::npos);
    Require(formatted.find(u"2024") != std::u16string::npos);

    status = 0;
    auto* position = ucfpos_open_nid_postfix(&status);
    Require(position != nullptr && status == 0);
    ucfpos_constrainCategory_nid_postfix(position, DateCategory, &status);
    Require(status == 0);
    int spans = 0;
    while (ufmtval_nextPosition_nid_postfix(value, position, &status)) {
        std::int32_t start = -1;
        std::int32_t limit = -1;
        ucfpos_getIndexes_nid_postfix(position, &start, &limit, &status);
        Require(status == 0 && start >= 0 && limit > start &&
                static_cast<std::size_t>(limit) <= formatted.size());
        ++spans;
    }
    Require(status == 0 && spans > 0);
    ucfpos_close_nid_postfix(position);

    udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, Feb2_2024_Utc, result, &status);
    Require(status == 0);
    const std::u16string crossMonth = FormatText(result);
    Require(crossMonth != formatted && crossMonth.find(u"Feb") != std::u16string::npos);

    udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, Jan1_2025_Utc, result, &status);
    Require(status == 0);
    const std::u16string crossYear = FormatText(result);
    Require(crossYear.find(u"2024") != std::u16string::npos && crossYear.find(u"2025") != std::u16string::npos);

    udtitvfmt_close_nid_postfix(formatter);
    udtitvfmt_closeResult_nid_postfix(result);
    RequireThrows([&] { udtitvfmt_close_nid_postfix(formatter); });
    RequireThrows([&] { udtitvfmt_closeResult_nid_postfix(result); });
    RequireThrows([&] { udtitvfmt_resultAsValue_nid_postfix(result, &status); });
}

void CheckTimeZoneAndLocales() {
    std::int32_t status = 0;
    auto* utcFmt = udtitvfmt_open_nid_postfix("en_US", u"jm", -1, u"UTC", -1, &status);
    Require(utcFmt != nullptr && status <= 0);
    status = 0;
    auto* nyFmt = udtitvfmt_open_nid_postfix("en_US", u"jm", -1, u"America/New_York", -1, &status);
    Require(nyFmt != nullptr && status <= 0);
    status = 0;
    auto* resUtc = udtitvfmt_openResult_nid_postfix(&status);
    auto* resNy = udtitvfmt_openResult_nid_postfix(&status);
    Require(resUtc != nullptr && resNy != nullptr && status == 0);

    udtitvfmt_formatToResult_nid_postfix(utcFmt, Jan1_2024_Utc, Jan1_2024_Utc + 3600000.0, resUtc, &status);
    Require(status == 0);
    udtitvfmt_formatToResult_nid_postfix(nyFmt, Jan1_2024_Utc, Jan1_2024_Utc + 3600000.0, resNy, &status);
    Require(status == 0);
    Require(FormatText(resUtc) != FormatText(resNy));

    status = 0;
    uloc_setDefault_nid_postfix("ja_JP", &status);
    Require(status == 0);
    auto* defaultLocaleFmt = udtitvfmt_open_nid_postfix(nullptr, u"yMMMd", -1, nullptr, 0, &status);
    Require(defaultLocaleFmt != nullptr && status <= 0);
    status = 0;
    udtitvfmt_formatToResult_nid_postfix(defaultLocaleFmt, Jan1_2024_Utc, Jan3_2024_Utc, resUtc, &status);
    Require(status == 0);
    Require(FormatText(resUtc).find(u"2024\u5e74") != std::u16string::npos);

    status = 0;
    uloc_setDefault_nid_postfix(nullptr, &status);
    Require(status == 0);
    udtitvfmt_close_nid_postfix(defaultLocaleFmt);
    udtitvfmt_close_nid_postfix(utcFmt);
    udtitvfmt_close_nid_postfix(nyFmt);
    udtitvfmt_closeResult_nid_postfix(resUtc);
    udtitvfmt_closeResult_nid_postfix(resNy);
}

void CheckCalendarFormatting() {
    std::int32_t status = 0;
    auto* formatter = udtitvfmt_open_nid_postfix("en_US", u"yMMMd", -1, u"UTC", -1, &status);
    Require(formatter != nullptr && status <= 0);
    status = 0;
    auto* fromCal = ucal_open_nid_postfix(u"UTC", 3, "en_US", CalendarGregorian, &status);
    Require(fromCal != nullptr && status <= 0);
    status = 0;
    auto* toCal = ucal_open_nid_postfix(u"UTC", 3, "en_US", CalendarGregorian, &status);
    Require(toCal != nullptr && status <= 0);

    status = 0;
    ucal_setMillis_nid_postfix(fromCal, Jan1_2024_Utc, &status);
    Require(status == 0);
    ucal_setMillis_nid_postfix(toCal, Jan3_2024_Utc, &status);
    Require(status == 0);

    auto* directResult = udtitvfmt_openResult_nid_postfix(&status);
    auto* calResult = udtitvfmt_openResult_nid_postfix(&status);
    Require(directResult != nullptr && calResult != nullptr && status == 0);

    udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, Jan3_2024_Utc, directResult, &status);
    Require(status == 0);
    udtitvfmt_formatCalendarToResult_nid_postfix(formatter, fromCal, toCal, calResult, &status);
    Require(status == 0);
    Require(FormatText(calResult) == FormatText(directResult));

    udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, Jan1_2024_Utc, directResult, &status);
    Require(status == 0);
    udtitvfmt_formatCalendarToResult_nid_postfix(formatter, fromCal, fromCal, calResult, &status);
    Require(status == 0);
    Require(FormatText(calResult) == FormatText(directResult));

    RequireThrows([&] { udtitvfmt_formatCalendarToResult_nid_postfix(formatter, nullptr, toCal, calResult, &status); });
    RequireThrows([&] { udtitvfmt_formatCalendarToResult_nid_postfix(formatter, fromCal, nullptr, calResult, &status); });
    RequireThrows([&] { udtitvfmt_formatCalendarToResult_nid_postfix(nullptr, fromCal, toCal, calResult, &status); });

    ucal_close_nid_postfix(toCal);
    RequireThrows([&] { udtitvfmt_formatCalendarToResult_nid_postfix(formatter, fromCal, toCal, calResult, &status); });

    ucal_close_nid_postfix(fromCal);
    udtitvfmt_close_nid_postfix(formatter);
    udtitvfmt_closeResult_nid_postfix(directResult);
    udtitvfmt_closeResult_nid_postfix(calResult);
}

void CheckInvalidInputsAndPointers() {
    std::int32_t status = 0;
    auto* formatter = udtitvfmt_open_nid_postfix("en_US", u"yMMMd", -1, u"UTC", -1, &status);
    Require(formatter != nullptr && status <= 0);
    status = 0;
    auto* result = udtitvfmt_openResult_nid_postfix(&status);
    Require(result != nullptr && status == 0);

    const auto* badLocale = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    const auto* badText = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    RequireThrows([&] { udtitvfmt_open_nid_postfix(badLocale, u"yMMMd", -1, nullptr, 0, &status); });
    RequireThrows([&] { udtitvfmt_open_nid_postfix("en_US", badText, 5, nullptr, 0, &status); });
    RequireThrows([&] { udtitvfmt_open_nid_postfix("en_US", u"yMMMd", -1, badText, 3, &status); });
    RequireThrows([&] { udtitvfmt_formatToResult_nid_postfix(nullptr, Jan1_2024_Utc, Jan3_2024_Utc, result, &status); });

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
    std::memcpy(roPage, &zero, sizeof(zero));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(roPage, pageSize, PROT_READ) == 0);
#endif
    auto* roZero = static_cast<std::int32_t*>(roPage);
    RequireThrows([&] { udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, Jan3_2024_Utc, nullptr, roZero); });
    RequireThrows([&] { udtitvfmt_resultAsValue_nid_postfix(nullptr, roZero); });

#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
    udtitvfmt_close_nid_postfix(formatter);
    udtitvfmt_closeResult_nid_postfix(result);
}

void CheckDefaultZoneBeforeCalendar() {
    Require(setenv_nid_postfix("TZ", "America/New_York", 1) == 0);
    std::int32_t status = 0;
    auto* defaultFmt = udtitvfmt_open_nid_postfix("en_US", u"jm", -1, nullptr, 0, &status);
    Require(defaultFmt != nullptr && status <= 0);
    status = 0;
    auto* nyFmt = udtitvfmt_open_nid_postfix("en_US", u"jm", -1, u"America/New_York", -1, &status);
    Require(nyFmt != nullptr && status <= 0);
    status = 0;
    auto* utcFmt = udtitvfmt_open_nid_postfix("en_US", u"jm", -1, u"UTC", -1, &status);
    Require(utcFmt != nullptr && status <= 0);
    status = 0;
    auto* resDefault = udtitvfmt_openResult_nid_postfix(&status);
    auto* resNy = udtitvfmt_openResult_nid_postfix(&status);
    auto* resUtc = udtitvfmt_openResult_nid_postfix(&status);
    Require(resDefault != nullptr && resNy != nullptr && resUtc != nullptr && status == 0);
    udtitvfmt_formatToResult_nid_postfix(defaultFmt, Jan1_2024_Utc, Jan1_2024_Utc + 3600000.0, resDefault, &status);
    Require(status == 0);
    udtitvfmt_formatToResult_nid_postfix(nyFmt, Jan1_2024_Utc, Jan1_2024_Utc + 3600000.0, resNy, &status);
    Require(status == 0);
    udtitvfmt_formatToResult_nid_postfix(utcFmt, Jan1_2024_Utc, Jan1_2024_Utc + 3600000.0, resUtc, &status);
    Require(status == 0);
    const std::u16string defaultText = FormatText(resDefault);
    Require(defaultText == FormatText(resNy));
    Require(defaultText != FormatText(resUtc));
    udtitvfmt_close_nid_postfix(defaultFmt);
    udtitvfmt_close_nid_postfix(nyFmt);
    udtitvfmt_close_nid_postfix(utcFmt);
    udtitvfmt_closeResult_nid_postfix(resDefault);
    udtitvfmt_closeResult_nid_postfix(resNy);
    udtitvfmt_closeResult_nid_postfix(resUtc);
    unsetenv_nid_postfix("TZ");
}

void CheckConcurrency() {
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) {
        workers.emplace_back([i] {
            std::int32_t status = 0;
            auto* formatter = udtitvfmt_open_nid_postfix("en_US", u"yMMMd", -1, u"UTC", -1, &status);
            Require(formatter != nullptr && status <= 0);
            status = 0;
            auto* result = udtitvfmt_openResult_nid_postfix(&status);
            Require(result != nullptr && status == 0);
            for (int iter = 0; iter < 10; ++iter) {
                const double toDate = Jan1_2024_Utc + static_cast<double>(1 + ((i + iter) % 5)) * DayMillis;
                udtitvfmt_formatToResult_nid_postfix(formatter, Jan1_2024_Utc, toDate, result, &status);
                Require(status == 0);
                Require(!FormatText(result).empty());
            }
            udtitvfmt_closeResult_nid_postfix(result);
            udtitvfmt_close_nid_postfix(formatter);
        });
    }
    for (auto& worker : workers) worker.join();
}

}

int main() {
    CheckDefaultZoneBeforeCalendar();
    CheckUnformattedResultAndPositions();
    CheckTimeZoneAndLocales();
    CheckCalendarFormatting();
    CheckInvalidInputsAndPointers();
    CheckConcurrency();
    return 0;
}
