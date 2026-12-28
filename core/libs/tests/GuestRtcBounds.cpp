#include "prx/libSceRtc/include/Rtc.hpp"
#include "SceTypes.hpp"
#include "ProcessParametersFixture.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrInvalidPointer = static_cast<int>(0x80B50002u);
constexpr int kErrInvalidValue = static_cast<int>(0x80B50003u);
constexpr int kErrBadParse = static_cast<int>(0x80B50007u);
constexpr int kErrInvalidYear = static_cast<int>(0x80B50008u);
constexpr int kErrInvalidMonth = static_cast<int>(0x80B50009u);
constexpr int kErrInvalidDay = static_cast<int>(0x80B5000Au);
constexpr int kErrInvalidHour = static_cast<int>(0x80B5000Bu);
constexpr int kErrInvalidMinute = static_cast<int>(0x80B5000Cu);
constexpr int kErrInvalidSecond = static_cast<int>(0x80B5000Du);
constexpr int kErrInvalidMicrosecond = static_cast<int>(0x80B5000Eu);
constexpr int kErrSetConfInvalid = static_cast<int>(0x80020016u);
constexpr std::uint64_t kMaxTick = 315537897599999999ull;

void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "GuestRtcBounds check failed at line %d\n", line);
        std::abort();
    }
}

#define CHECK(expr) Check((expr), __LINE__)

template<typename TCall>
bool Faults(TCall call, const char* function = nullptr) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string_view message(error.what());
        return message.find("faults on") != std::string_view::npos &&
            (function == nullptr || message.starts_with(std::string(function) + " called with"));
    }
    return false;
}

struct GuardBuffer {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    GuardBuffer() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        CHECK(base != nullptr);
        DWORD oldProtect = 0;
        CHECK(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long sz = sysconf(_SC_PAGESIZE);
        CHECK(sz > 0);
        pageSize = static_cast<std::size_t>(sz);
        base = static_cast<std::uint8_t*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        CHECK(base != MAP_FAILED);
        CHECK(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardBuffer() {
#ifdef _WIN32
        if (base) VirtualFree(base, 0, MEM_RELEASE);
#else
        if (base && base != MAP_FAILED) munmap(base, 2 * pageSize);
#endif
    }

    std::uint8_t* Tail(std::size_t readableBytes) const {
        return base + pageSize - readableBytes;
    }

    std::uint8_t* GuardStart() const {
        return base + pageSize;
    }
};

void SetupTitleDir() {
    const auto dir = std::filesystem::temp_directory_path() / ("rtc-bounds-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir / "app0" / "sce_sys");
    std::filesystem::current_path(dir);
    struct Entry {
        std::uint16_t key;
        std::uint16_t format;
        std::uint32_t length;
        std::uint32_t maximum;
        std::uint32_t offset;
    };
    const std::uint32_t header[5] = {0x46535000u, 0x0101u, 52u, 72u, 2u};
    const Entry entries[2] = {{0u, 0x0204u, 8u, 8u, 0u}, {6u, 0x0204u, 10u, 12u, 8u}};
    std::ofstream file("app0/sce_sys/param.sfo", std::ios::binary);
    file.write(reinterpret_cast<const char*>(header), sizeof(header));
    file.write(reinterpret_cast<const char*>(entries), sizeof(entries));
    file << std::string("TITLE\0TITLE_ID\0\0\0\0\0\0", 20)
         << std::string("Example\0", 8)
         << std::string("TESTAPP00\0\0\0", 12);
}

void TestFieldBoundsAndPrecedence() {
    CHECK(sceRtcIsLeapYear(0) == kErrInvalidYear);
    CHECK(sceRtcIsLeapYear(-400) == kErrInvalidYear);
    CHECK(sceRtcIsLeapYear(1900) == 0);
    CHECK(sceRtcIsLeapYear(2000) == 1);
    CHECK(sceRtcIsLeapYear(2024) == 1);

    CHECK(sceRtcGetDaysInMonth(0, 1) == kErrInvalidYear);
    CHECK(sceRtcGetDaysInMonth(0, 0) == kErrInvalidYear);
    CHECK(sceRtcGetDaysInMonth(2024, 0) == kErrInvalidMonth);
    CHECK(sceRtcGetDaysInMonth(2024, 13) == kErrInvalidMonth);
    CHECK(sceRtcGetDaysInMonth(2100, 2) == 28);
    CHECK(sceRtcGetDaysInMonth(2400, 2) == 29);

    CHECK(sceRtcGetDayOfWeek(0, 0, 1) == kErrInvalidMonth);
    CHECK(sceRtcGetDayOfWeek(10000, 1, 1) == kErrInvalidYear);
    CHECK(sceRtcGetDayOfWeek(0, 1, 1) == kErrInvalidYear);
    CHECK(sceRtcGetDayOfWeek(2024, 13, 1) == kErrInvalidMonth);
    CHECK(sceRtcGetDayOfWeek(2024, 2, 0) == kErrInvalidDay);
    CHECK(sceRtcGetDayOfWeek(2024, 2, 30) == kErrInvalidDay);
    CHECK(sceRtcGetDayOfWeek(2023, 2, 29) == kErrInvalidDay);
    CHECK(sceRtcGetDayOfWeek(2024, 4, 31) == kErrInvalidDay);

    const RtcDateTime validEdge{9999, 12, 31, 23, 59, 59, 999999u};
    CHECK(sceRtcCheckValid(&validEdge) == 0);
    const RtcDateTime minValid{1, 1, 1, 0, 0, 0, 0u};
    CHECK(sceRtcCheckValid(&minValid) == 0);

    {
        RtcDateTime d = minValid;
        d.year = 0;
        d.month = 0;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidYear);
        d.year = 10000;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidYear);
    }
    {
        RtcDateTime d = minValid;
        d.month = 0;
        d.day = 0;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidMonth);
        d.month = 13;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidMonth);
    }
    {
        RtcDateTime d{2024, 2, 0, 24, 60, 60, 1000000u};
        CHECK(sceRtcCheckValid(&d) == kErrInvalidDay);
        d = {2024, 2, 30, 0, 0, 0, 0};
        CHECK(sceRtcCheckValid(&d) == kErrInvalidDay);
        d = {2024, 4, 31, 0, 0, 0, 0};
        CHECK(sceRtcCheckValid(&d) == kErrInvalidDay);
    }
    {
        RtcDateTime d{2024, 1, 1, 24, 60, 60, 1000000u};
        CHECK(sceRtcCheckValid(&d) == kErrInvalidHour);
        d.hour = 23;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidMinute);
        d.minute = 59;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidSecond);
        d.second = 59;
        CHECK(sceRtcCheckValid(&d) == kErrInvalidMicrosecond);
    }
}

void TestTickAndFormatBounds() {
    RtcTick validTick{63844806896789000ull};
    RtcTick outTick{0x123456789abcdef0ull};
    RtcDateTime outDate{77, 7, 7, 7, 7, 7, 7};
    char text[64]{};

    CHECK(sceRtcSetConf(0, 0, -60, 0) == 0);
    ResetGuestTimezone_nid_no_patch();

    const RtcTick overMax{kMaxTick + 1};
    CHECK(sceRtcConvertUtcToLocalTime(&overMax, &outTick) == kErrInvalidValue);
    CHECK(outTick.tick == 0x123456789abcdef0ull);
    CHECK(sceRtcConvertLocalTimeToUtc(&overMax, &outTick) == kErrInvalidValue);
    CHECK(outTick.tick == 0x123456789abcdef0ull);
    CHECK(sceRtcConvertUtcToLocalTime(nullptr, &outTick) == kErrInvalidPointer);
    CHECK(sceRtcConvertUtcToLocalTime(&validTick, nullptr) == kErrInvalidPointer);
    CHECK(sceRtcConvertLocalTimeToUtc(nullptr, &outTick) == kErrInvalidPointer);
    CHECK(sceRtcConvertLocalTimeToUtc(&validTick, nullptr) == kErrInvalidPointer);

    const RtcTick zeroTick{0};
    RtcDateTime clockOut = outDate;
    CHECK(sceRtcGetCurrentClock(&clockOut, std::numeric_limits<int>::min()) == kErrInvalidValue);
    CHECK(clockOut.year == 77);
    const RtcTick beforeUnixEpoch{62135596800000000ull - 1};
    CHECK(sceRtcSetCurrentTick(&beforeUnixEpoch) == kErrInvalidValue);
    CHECK(sceRtcSetCurrentNetworkTick(&beforeUnixEpoch) == kErrInvalidValue);
    CHECK(sceRtcSetCurrentAdNetworkTick(&beforeUnixEpoch) == kErrInvalidValue);
    CHECK(sceRtcSetCurrentDebugNetworkTick(&beforeUnixEpoch) == kErrInvalidValue);

#ifdef _WIN32
    _putenv_s("TZ", "UTC0");
    _tzset();
#else
    setenv("TZ", "UTC0", 1);
    tzset();
#endif

    CHECK(sceRtcFormatRFC3339(text, &validTick, -1440) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339(text, &validTick, 1440) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339LocalTime(text, &overMax) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339Precise(text, &validTick, -1440, 0) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339Precise(text, &validTick, 1440, 0) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339Precise(text, &validTick, 0, -1) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339Precise(text, &validTick, 0, 7) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339PreciseLocalTime(text, &validTick, -1) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339PreciseLocalTime(text, &validTick, 7) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC3339PreciseLocalTime(text, &overMax, 0) == kErrInvalidYear);
    CHECK(sceRtcFormatRFC2822(text, &validTick, -1440) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC2822(text, &validTick, 1440) == kErrInvalidValue);
    CHECK(sceRtcFormatRFC2822LocalTime(text, &overMax) == kErrInvalidValue);

    CHECK(sceRtcSetTime_t(nullptr, -1) == kErrInvalidValue);
    CHECK(sceRtcSetTime_t(&outDate, -1) == kErrInvalidValue);
    CHECK(outDate.year == 77);
    CHECK(sceRtcConvertTime_tToDateTime(0, nullptr) == kErrInvalidPointer);
    CHECK(sceRtcConvertTime_tToDateTime(-1, nullptr) == kErrInvalidValue);

    CHECK(sceRtcSetConf(0, 0, 0, -2) == kErrSetConfInvalid);
    CHECK(sceRtcSetConf(0, 0, 0, std::numeric_limits<int>::min()) == kErrSetConfInvalid);

    CHECK(sceRtcCompareTick(&validTick, &validTick) == 0);
    CHECK(sceRtcCompareTick(&zeroTick, &overMax) == -1);
    CHECK(sceRtcCompareTick(&overMax, &zeroTick) == 1);
    const RtcTick highBit{1ull << 63};
    const RtcTick hundred{100};
    CHECK(sceRtcCompareTick(&highBit, &hundred) == 1);
    CHECK(sceRtcCompareTick(nullptr, &validTick) == kErrInvalidPointer);
    CHECK(sceRtcCompareTick(&validTick, nullptr) == kErrInvalidPointer);

    RtcTick parsed{999};
    for (const char* bad : {
            "",
            "2024",
            "2024-02-29 12:34:56Z",
            "2024-02-29T12:34:56",
            "2024-02-29T12:34:56+2",
            "2024-02-29T12:34:56+0100",
            "abcd-02-29T12:34:56Z",
        }) {
        parsed.tick = 999;
        CHECK(sceRtcParseRFC3339(&parsed, bad) == kErrBadParse);
        CHECK(parsed.tick == 999);
    }
    parsed.tick = 999;
    CHECK(sceRtcParseRFC3339(&parsed, "2024-02-29T23:59:60Z") == 0);
    CHECK(parsed.tick == 999);
    parsed.tick = 4000000000ull;
    CHECK(sceRtcParseRFC3339(&parsed, "2024-02-29T23:59:60+01:00") == 0);
    CHECK(parsed.tick == 400000000ull);

    parsed.tick = 999;
    CHECK(sceRtcParseRFC3339(&parsed, "2023-02-29T12:00:00Z") == kErrInvalidDay);
    CHECK(parsed.tick == 999);

    for (const char* badDate : {
            "",
            "Funday, 01 Jan 2024 00:00:00 +0000",
            "Mon, 99 XXX 2024 00:00:00 +0000",
            "Mon, 01 Jan 2024 26:00:00 +0000",
            "Mon, 01 Jan 2024 00:00:00 J",
            "Mon Jan  1 00:00 2024",
        }) {
        parsed.tick = 999;
        CHECK(sceRtcParseDateTime(&parsed, badDate) == kErrBadParse);
        CHECK(parsed.tick == 999);
    }

    RtcTick jan31{63842256000000000ull};
    RtcTick monthOut{111};
    CHECK(sceRtcTickAddMonths(&monthOut, &jan31, 1) == 0);
    RtcDateTime monthDate{};
    CHECK(sceRtcSetTick(&monthDate, &monthOut) == 0);
    CHECK(monthDate.year == 2024 && monthDate.month == 2 && monthDate.day == 29);

    RtcTick yearCheck{111};
    CHECK(sceRtcTickAddYears(&yearCheck, &jan31, 9000) == 0);
    CHECK(yearCheck.tick == 111);
    CHECK(sceRtcTickAddYears(&yearCheck, &jan31, -3000) == 0);
    CHECK(yearCheck.tick == 111);

    CHECK(sceRtcTickAddTicks(nullptr, &jan31, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddTicks(&monthOut, nullptr, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddMonths(nullptr, &jan31, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddMonths(&monthOut, nullptr, 1) == kErrInvalidPointer);
}

void TestGuardPageBoundaries() {
    GuardBuffer guard;
    const RtcDateTime validDate{2024, 2, 29, 12, 34, 56, 789000u};
    const RtcTick validTick{63844806896789000ull};

    auto* partialDateRead = reinterpret_cast<RtcDateTime*>(guard.Tail(sizeof(RtcDateTime) - 1));
    std::memcpy(partialDateRead, &validDate, sizeof(RtcDateTime) - 1);
    auto* partialDateWrite = reinterpret_cast<RtcDateTime*>(guard.Tail(sizeof(RtcDateTime) - 1));
    std::memset(partialDateWrite, 0x33, sizeof(RtcDateTime) - 1);

    auto* partialTickRead = reinterpret_cast<RtcTick*>(guard.Tail(sizeof(RtcTick) - 1));
    std::memcpy(partialTickRead, &validTick, sizeof(RtcTick) - 1);
    auto* partialTickWrite = reinterpret_cast<RtcTick*>(guard.Tail(sizeof(RtcTick) - 1));
    std::memset(partialTickWrite, 0x44, sizeof(RtcTick) - 1);

    auto* partialU64Write = reinterpret_cast<std::uint64_t*>(guard.Tail(sizeof(std::uint64_t) - 1));
    auto* partialI64Write = reinterpret_cast<std::int64_t*>(guard.Tail(sizeof(std::int64_t) - 1));
    auto* partialU32Write = reinterpret_cast<std::uint32_t*>(guard.Tail(sizeof(std::uint32_t) - 1));
    auto* partialTextWrite = reinterpret_cast<char*>(guard.Tail(8));
    std::memset(partialTextWrite, 'z', 8);

    GuardBuffer textGuard;
    const char prefix[] = "2024-02-29T12:34";
    auto* unterminatedText = reinterpret_cast<char*>(textGuard.Tail(sizeof(prefix) - 1));
    std::memcpy(unterminatedText, prefix, sizeof(prefix) - 1);

    RtcTick outTick{555};
    RtcDateTime outDate{};
    std::int64_t outSeconds = 0;
    std::uint64_t outWin32 = 0;
    std::uint32_t outDos = 0;

    CHECK(Faults([&] { sceRtcCheckValid(partialDateRead); }));
    CHECK(Faults([&] { sceRtcTickAddTicks(partialTickWrite, &validTick, 1); }));
    errno = 79;
    CHECK(sceRtcGetTick(partialDateRead, &outTick) == kErrInvalidPointer);
    CHECK(sceRtcGetTick(&validDate, partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcSetTick(partialDateWrite, &validTick) == kErrInvalidPointer);
    CHECK(sceRtcSetTick(&outDate, partialTickRead) == kErrInvalidPointer);
    CHECK(sceRtcConvertDateTimeToTick(partialDateRead, &outTick) == kErrInvalidPointer);
    CHECK(sceRtcConvertDateTimeToTick(&validDate, partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcConvertTickToDateTime(partialTickRead, &outDate) == kErrInvalidPointer);
    CHECK(sceRtcConvertTickToDateTime(&validTick, partialDateWrite) == kErrInvalidPointer);

    CHECK(sceRtcGetCurrentTick(partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcGetCurrentNetworkTick(partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcGetCurrentRawNetworkTick(partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcGetCurrentAdNetworkTick(partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcGetCurrentDebugNetworkTick(partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcSetCurrentTick(partialTickRead) == kErrInvalidPointer);
    CHECK(sceRtcSetCurrentNetworkTick(partialTickRead) == kErrInvalidPointer);
    CHECK(sceRtcSetCurrentAdNetworkTick(partialTickRead) == kErrInvalidPointer);
    CHECK(sceRtcSetCurrentDebugNetworkTick(partialTickRead) == kErrInvalidPointer);

    CHECK(sceRtcGetCurrentClock(partialDateWrite, 0) == kErrInvalidPointer);
    CHECK(Faults([&] { sceRtcGetCurrentClockLocalTime(partialDateWrite); }, "sceRtcGetCurrentClockLocalTime"));
    CHECK(sceRtcGetCurrentClockUtc(partialDateWrite) == kErrInvalidPointer);

    CHECK(sceRtcConvertUtcToLocalTime(partialTickRead, &outTick) == kErrInvalidPointer);
    CHECK(sceRtcConvertUtcToLocalTime(&validTick, partialTickWrite) == kErrInvalidPointer);
    CHECK(sceRtcConvertLocalTimeToUtc(partialTickRead, &outTick) == kErrInvalidPointer);
    CHECK(sceRtcConvertLocalTimeToUtc(&validTick, partialTickWrite) == kErrInvalidPointer);
    CHECK(Faults([&] { sceRtcCompareTick(partialTickRead, &validTick); }, "sceRtcCompareTick"));
    CHECK(Faults([&] { sceRtcCompareTick(&validTick, partialTickRead); }, "sceRtcCompareTick"));

    CHECK(sceRtcGetTime_t(partialDateRead, &outSeconds) == kErrInvalidPointer);
    CHECK(sceRtcGetTime_t(&validDate, partialI64Write) == kErrInvalidPointer);
    CHECK(sceRtcSetTime_t(partialDateWrite, 1000) == kErrInvalidPointer);
    CHECK(sceRtcGetWin32FileTime(partialDateRead, &outWin32) == kErrInvalidPointer);
    CHECK(sceRtcGetWin32FileTime(&validDate, partialU64Write) == kErrInvalidPointer);
    CHECK(sceRtcSetWin32FileTime(partialDateWrite, 0) == kErrInvalidPointer);
    CHECK(sceRtcGetDosTime(partialDateRead, &outDos) == kErrInvalidPointer);
    CHECK(sceRtcGetDosTime(&validDate, partialU32Write) == kErrInvalidPointer);
    CHECK(sceRtcSetDosTime(partialDateWrite, 0) == kErrInvalidPointer);

    CHECK(Faults([&] { sceRtcFormatRFC3339(partialTextWrite, &validTick, 0); }, "sceRtcFormatRFC3339"));
    CHECK(Faults([&] { sceRtcFormatRFC3339LocalTime(partialTextWrite, &validTick); }, "sceRtcFormatRFC3339LocalTime"));
    CHECK(sceRtcFormatRFC3339Precise(partialTextWrite, &validTick, 0, 3) == kErrInvalidPointer);
    CHECK(sceRtcFormatRFC3339PreciseLocalTime(partialTextWrite, &validTick, 3) == kErrInvalidPointer);
    CHECK(Faults([&] { sceRtcFormatRFC2822(partialTextWrite, &validTick, 0); }, "sceRtcFormatRFC2822"));
    CHECK(Faults([&] { sceRtcFormatRFC2822LocalTime(partialTextWrite, &validTick); }, "sceRtcFormatRFC2822LocalTime"));

    char validText[64]{};
    CHECK(Faults([&] { sceRtcFormatRFC3339(validText, partialTickRead, 0); }, "sceRtcFormatRFC3339"));
    CHECK(Faults([&] { sceRtcFormatRFC3339(validText, partialTickRead, 1440); }, "sceRtcFormatRFC3339"));
    CHECK(Faults([&] { sceRtcFormatRFC3339LocalTime(validText, partialTickRead); }, "sceRtcFormatRFC3339LocalTime"));
    CHECK(sceRtcFormatRFC3339Precise(validText, partialTickRead, 0, 3) == kErrInvalidPointer);
    CHECK(Faults([&] { sceRtcFormatRFC2822(validText, partialTickRead, 0); }, "sceRtcFormatRFC2822"));
    CHECK(sceRtcFormatRFC2822(validText, partialTickRead, 1440) == kErrInvalidValue);
    CHECK(Faults([&] { sceRtcFormatRFC2822LocalTime(validText, partialTickRead); }, "sceRtcFormatRFC2822LocalTime"));

    outTick.tick = 555;
    CHECK(sceRtcParseRFC3339(&outTick, unterminatedText) == kErrInvalidPointer);
    CHECK(sceRtcParseRFC3339(&outTick, reinterpret_cast<const char*>(textGuard.GuardStart())) == kErrInvalidPointer);
    CHECK(sceRtcParseRFC3339(partialTickWrite, "2024-02-29T12:34:56Z") == kErrInvalidPointer);
    CHECK(sceRtcParseDateTime(&outTick, unterminatedText) == kErrInvalidPointer);
    CHECK(sceRtcParseDateTime(&outTick, reinterpret_cast<const char*>(textGuard.GuardStart())) == kErrInvalidPointer);
    CHECK(sceRtcParseDateTime(partialTickWrite, "Thu, 29 Feb 2024 12:34:56 +0000") == kErrInvalidPointer);
    CHECK(outTick.tick == 555);

    CHECK(sceRtcTickAddTicks(&outTick, partialTickRead, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddMicroseconds(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddSeconds(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddMinutes(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddHours(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddDays(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddWeeks(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddMonths(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddMonths(&outTick, partialTickRead, 1) == kErrInvalidPointer);
    CHECK(sceRtcTickAddYears(partialTickWrite, &validTick, 1) == kErrInvalidPointer);
    CHECK(errno == 79);
}

}

int main() {
    static std::array<std::byte, 64> process{};
    CHECK(ProcessParametersFixture::Install(process.data(), process.size()));
    const std::uint32_t sdkVersion = 0x03000000u;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    SetupTitleDir();

    TestFieldBoundsAndPrecedence();
    TestTickAndFormatBounds();
    TestGuardPageBoundaries();
    return 0;
}
