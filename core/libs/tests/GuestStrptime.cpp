#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestTime.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "Guest strptime test failed at line %u\n", location.line());
        std::abort();
    }
}

static void TestIsoDateTime() {
    GuestTm tm{};
    const char input[] = "2026-11-23 15:45:30";
    const char* rem = strptime_nid_postfix(input, "%Y-%m-%d %H:%M:%S", &tm);
    Require(rem != nullptr);
    Require(*rem == '\0');
    Require(tm.tm_year == 126);
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 23);
    Require(tm.tm_hour == 15);
    Require(tm.tm_min == 45);
    Require(tm.tm_sec == 30);
    Require(tm.tm_wday == 1);
    Require(tm.tm_yday == 326);

    GuestTm tmLeap{};
    const char inLeap[] = "2024-02-29 12:00:00";
    const char* remLeap = strptime_nid_postfix(inLeap, "%Y-%m-%d %H:%M:%S", &tmLeap);
    Require(remLeap != nullptr && *remLeap == '\0');
    Require(tmLeap.tm_year == 124);
    Require(tmLeap.tm_mon == 1);
    Require(tmLeap.tm_mday == 29);
    Require(tmLeap.tm_wday == 4);
    Require(tmLeap.tm_yday == 59);

    GuestTm tmMar{};
    const char* remMar = strptime_nid_postfix("2024-03-01", "%Y-%m-%d", &tmMar);
    Require(remMar != nullptr && *remMar == '\0');
    Require(tmMar.tm_wday == 5);
    Require(tmMar.tm_yday == 60);
}

static void TestMonthAndWeekdayNames() {
    GuestTm tm{};
    const char input[] = "Monday, 23 November 2026";
    const char* rem = strptime_nid_postfix(input, "%A, %d %B %Y", &tm);
    Require(rem != nullptr);
    Require(*rem == '\0');
    Require(tm.tm_wday == 1);
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 23);
    Require(tm.tm_year == 126);

    GuestTm tmShort{};
    const char inputShort[] = "mon, 23 nov 2026";
    rem = strptime_nid_postfix(inputShort, "%a, %d %b %Y", &tmShort);
    Require(rem != nullptr);
    Require(*rem == '\0');
    Require(tmShort.tm_wday == 1);
    Require(tmShort.tm_mon == 10);

    GuestTm tmUpper{};
    const char inputUpper[] = "SUNDAY 15 MAR 2026";
    rem = strptime_nid_postfix(inputUpper, "%a %d %b %Y", &tmUpper);
    Require(rem != nullptr);
    Require(*rem == '\0');
    Require(tmUpper.tm_wday == 0);
    Require(tmUpper.tm_mon == 2);
    Require(tmUpper.tm_mday == 15);
}

static void TestTwelveHourAmPm() {
    GuestTm tm{};
    const char in1[] = "12:00:00 AM";
    const char* rem = strptime_nid_postfix(in1, "%I:%M:%S %p", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 0);

    const char in2[] = "12:00:00 PM";
    rem = strptime_nid_postfix(in2, "%I:%M:%S %p", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 12);

    const char in3[] = "01:30:15 PM";
    rem = strptime_nid_postfix(in3, "%I:%M:%S %p", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 13);
    Require(tm.tm_min == 30);
    Require(tm.tm_sec == 15);

    const char in4[] = "11:59:59 PM";
    rem = strptime_nid_postfix(in4, "%r", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 23);
    Require(tm.tm_min == 59);
    Require(tm.tm_sec == 59);

    const char in5[] = "12";
    rem = strptime_nid_postfix(in5, "%I", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 12);

    const char in6[] = "PM 02";
    rem = strptime_nid_postfix(in6, "%p %I", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 14);

    const char in7[] = "AM 12";
    rem = strptime_nid_postfix(in7, "%p %I", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 0);

    const char in8[] = "PM 12";
    rem = strptime_nid_postfix(in8, "%p %I", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 12);
}

static void TestAmPmAfterTwentyFourHour() {
    struct HourCase {
        const char* input;
        const char* format;
        int hour;
    };
    constexpr HourCase cases[] = {
        {"03:30 PM", "%H:%M %p", 15},
        {"03:30 AM", "%H:%M %p", 3},
        {"12:30 AM", "%H:%M %p", 0},
        {"12:30 PM", "%H:%M %p", 12},
        {"00:30 PM", "%H:%M %p", 12},
        {"00:30 AM", "%H:%M %p", 0},
        {"3:30pm", "%k:%M%p", 15},
        {"03:30 PM", "%R %p", 15},
        {"03:30:15 PM", "%T %p", 15},
        {"PM 15:30", "%p %H:%M", 15},
        {"03 PM 15", "%I %p %H", 15},
        {"15 03 PM", "%H %I %p", 15},
        {"15 03", "%H %I", 3},
        {"03 15", "%I %H", 15},
        {"15:30", "%H:%M", 15},
    };
    for (const HourCase& entry : cases) {
        GuestTm tm{};
        const char* rem = strptime_nid_postfix(entry.input, entry.format, &tm);
        Require(rem != nullptr && *rem == '\0');
        Require(tm.tm_hour == entry.hour);
    }
    for (const char* input : {"13:30 PM", "13:30 AM", "15:30 PM", "23:59 AM"}) {
        GuestTm tm{};
        tm.tm_hour = 7;
        Require(strptime_nid_postfix(input, "%H:%M %p", &tm) == nullptr);
        Require(tm.tm_hour == 7);
    }
}

static void TestTwoDigitYearAndCentury() {
    GuestTm tm{};
    const char in1[] = "99-05-10";
    const char* rem = strptime_nid_postfix(in1, "%y-%m-%d", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 99);
    Require(tm.tm_mon == 4);
    Require(tm.tm_mday == 10);

    const char in2[] = "26-05-10";
    rem = strptime_nid_postfix(in2, "%y-%m-%d", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 126);

    const char in3[] = "00-01-01";
    rem = strptime_nid_postfix(in3, "%y-%m-%d", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 100);

    const char in4[] = "19 85";
    rem = strptime_nid_postfix(in4, "%C %y", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 85);

    struct CenturyCase {
        int initialYear;
        int expectedYear;
    };
    constexpr CenturyCase cases[] = {
        {std::numeric_limits<int>::min(), 152},
        {-101, 199},
        {-100, 100},
        {-1, 199},
        {0, 100},
        {std::numeric_limits<int>::max(), 147},
    };
    const char century[] = "20!";
    for (const auto& c : cases) {
        GuestTm fields{1, 2, 3, 4, 5, c.initialYear, 6, 7, -1};
        Require(strptime_nid_postfix(century, "%C", &fields) == century + 2);
        Require(fields.tm_year == c.expectedYear);
        Require(fields.tm_sec == 1 && fields.tm_min == 2 && fields.tm_hour == 3);
        Require(fields.tm_mday == 4 && fields.tm_mon == 5);
        Require(fields.tm_wday == 6 && fields.tm_yday == 7 && fields.tm_isdst == -1);
    }

    const char in68[] = "68";
    rem = strptime_nid_postfix(in68, "%y", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 168);

    const char in69[] = "69";
    rem = strptime_nid_postfix(in69, "%y", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 69);

    GuestTm tmSpaceDay{};
    rem = strptime_nid_postfix(" 5", "%d", &tmSpaceDay);
    Require(rem != nullptr && *rem == '\0');
    Require(tmSpaceDay.tm_mday == 5);
}

static void TestCompoundFormats() {
    GuestTm tm{};
    const char inD[] = "11/23/26";
    const char* rem = strptime_nid_postfix(inD, "%D", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 23);
    Require(tm.tm_year == 126);

    const char inF[] = "2026-11-23";
    rem = strptime_nid_postfix(inF, "%F", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 126);
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 23);

    const char inT[] = "18:20:45";
    rem = strptime_nid_postfix(inT, "%T", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 18);
    Require(tm.tm_min == 20);
    Require(tm.tm_sec == 45);

    const char inR[] = "09:15";
    rem = strptime_nid_postfix(inR, "%R", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 9);
    Require(tm.tm_min == 15);
}

static void TestLocalZoneNames() {
    Require(setenv_nid_postfix("TZ", "EST5EDT", 1) == 0);
    GuestTm tm{};
    const char* rem = strptime_nid_postfix("2026-11-01 01:30 EDT", "%F %R %Z", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 1 && tm.tm_min == 30 && tm.tm_isdst == 1);

    rem = strptime_nid_postfix("2026-11-01 01:30 EST", "%F %R %Z", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 1 && tm.tm_min == 30 && tm.tm_isdst == 0);

    Require(setenv_nid_postfix("TZ", "PST8PDT", 1) == 0);
    rem = strptime_nid_postfix("PDT", "%Z", &tm);
    Require(rem != nullptr && *rem == '\0' && tm.tm_isdst == 1);

    tm.tm_isdst = -1;
    rem = strptime_nid_postfix("EST", "%Z", &tm);
    Require(rem != nullptr && *rem == '\0' && tm.tm_isdst == -1);

#ifndef _WIN32
    Require(setenv_nid_postfix("TZ", "<+1030>-10:30<+11>-11,M10.1.0,M4.1.0", 1) == 0);
    tm.tm_hour = 1;
    tm.tm_min = 30;
    tm.tm_isdst = 0;
    char formatted[32]{};
    Require(strftime_nid_postfix(formatted, sizeof(formatted), "%R %Z!", &tm) == 12);
    Require(std::strcmp(formatted, "01:30 +1030!") == 0);
    tm = {};
    tm.tm_isdst = -1;
    rem = strptime_nid_postfix(formatted, "%R %Z", &tm);
    Require(rem != nullptr && std::strcmp(rem, "!") == 0);
    Require(tm.tm_hour == 1 && tm.tm_min == 30 && tm.tm_isdst == 0);
    rem = strptime_nid_postfix("+11", "%Z", &tm);
    Require(rem != nullptr && *rem == '\0' && tm.tm_isdst == 1);
    Require(strptime_nid_postfix("+10", "%Z", &tm) == nullptr);
    Require(strptime_nid_postfix("-1030", "%Z", &tm) == nullptr);
    Require(strptime_nid_postfix("+1100", "%Z", &tm) == nullptr);
    Require(setenv_nid_postfix("TZ", "<-03>3", 1) == 0);
    rem = strptime_nid_postfix("-03", "%Z", &tm);
    Require(rem != nullptr && *rem == '\0' && tm.tm_isdst == 0);
#endif
}

static void TestTimezone() {
    Require(setenv_nid_postfix("TZ", "UTC-2", 1) == 0);
    tzset_nid_postfix();
    struct Case {
        const char* input;
        const char* format;
        std::int64_t expected;
    };
    constexpr Case cases[] = {
        {"2026-11-23 07:08:09 +0200", "%Y-%m-%d %H:%M:%S %z", 1795410489},
        {"2026-11-23 07:08:09 +02:tail", "%Y-%m-%d %H:%M:%S %z:tail", 1795410489},
        {"2026-11-23 07:08:09 -0500", "%Y-%m-%d %H:%M:%S %z", 1795435689},
        {"2026-11-23 07:08:09 +03:30", "%Y-%m-%d %H:%M:%S %z", 1795405089},
        {"2026-11-23 07:08:09 Z", "%Y-%m-%d %H:%M:%S %z", 1795417689},
        {"2026-11-23 07:08:09 UTC", "%Y-%m-%d %H:%M:%S %Z", 1795417689},
        {"2026-11-23 07:08:09 GMT", "%Y-%m-%d %H:%M:%S %Z", 1795417689},
        {"+0200 2026-11-23 07:08:09 PM", "%z %Y-%m-%d %I:%M:%S %p", 1795453689},
        {"2026-01-01 00:30:00 +0100", "%Y-%m-%d %H:%M:%S %z", 1767223800},
    };
    for (const Case& test : cases) {
        GuestTm expected{};
        Require(localtime_r_nid_postfix(&test.expected, &expected) != nullptr);
        GuestTm tm{};
        const char* rem = strptime_nid_postfix(test.input, test.format, &tm);
        Require(rem != nullptr && *rem == '\0');
        Require(std::memcmp(&tm, &expected, sizeof(tm)) == 0);
    }

    GuestTm partial{};
    partial.tm_year = 126;
    partial.tm_mday = 1;
    const char trailing[] = "+02:";
    Require(strptime_nid_postfix(trailing, "%z", &partial) == trailing + 3);
    const char separator[] = "-05:tail";
    Require(strptime_nid_postfix(separator, "%z", &partial) == separator + 3);
    const char minutes[] = "+02:30tail";
    Require(strptime_nid_postfix(minutes, "%z", &partial) == minutes + 6);
    Require(strptime_nid_postfix("+02:3", "%z", &partial) == nullptr);
    Require(strptime_nid_postfix("+02:60", "%z", &partial) == nullptr);

    GuestTm named{};
    const char* rem = strptime_nid_postfix("2026-11-23 07:08:09 CET", "%Y-%m-%d %H:%M:%S %Z", &named);
    Require(rem != nullptr && *rem == '\0');
    Require(named.tm_mday == 23 && named.tm_hour == 7 && named.tm_min == 8 && named.tm_sec == 9);
}

static void TestWhitespaceAndRemainder() {
    GuestTm tm{};
    const char input[] = "2026-11-23   extra trailing text";
    const char* rem = strptime_nid_postfix(input, "%Y-%m-%d", &tm);
    Require(rem != nullptr);
    Require(std::strcmp(rem, "   extra trailing text") == 0);
    Require(tm.tm_year == 126);

    const char inputSpace[] = "2026 \t\n 11 \t 23";
    rem = strptime_nid_postfix(inputSpace, "%Y %m %d", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 126);
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 23);

    rem = strptime_nid_postfix("\t7 Mar 2025, 11:22", "%e %b %Y", &tm);
    Require(rem != nullptr && std::strcmp(rem, ", 11:22") == 0);
    Require(tm.tm_mday == 7 && tm.tm_mon == 2 && tm.tm_year == 125);
    Require(strptime_nid_postfix("\t 7", "%e", &tm) == nullptr);
}

static void TestModifiersAndEscapes() {
    GuestTm tm{};
    const char input[] = "100% 2026-11-23";
    const char* rem = strptime_nid_postfix(input, "100%% %EY-%Om-%Od", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 126);
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 23);
}

static void TestInvalidAndNullInputs() {
    GuestTm tm{};
    Require(strptime_nid_postfix(nullptr, "%Y", &tm) == nullptr);
    Require(strptime_nid_postfix("2026", nullptr, &tm) == nullptr);
    Require(strptime_nid_postfix("2026", "%Y", nullptr) == nullptr);

    Require(strptime_nid_postfix("not-a-number", "%Y-%m-%d", &tm) == nullptr);
    Require(strptime_nid_postfix("2026-13-01", "%Y-%m-%d", &tm) == nullptr);
    Require(strptime_nid_postfix("2026-11-32", "%Y-%m-%d", &tm) == nullptr);
    Require(strptime_nid_postfix("2026-11-23 25:00:00", "%Y-%m-%d %H:%M:%S", &tm) == nullptr);
    Require(strptime_nid_postfix("2026-11-23 12:60:00", "%Y-%m-%d %H:%M:%S", &tm) == nullptr);
    Require(strptime_nid_postfix("2026-11-23 12:00:61", "%Y-%m-%d %H:%M:%S", &tm) == nullptr);
    Require(strptime_nid_postfix("2026-11-23", "%Y/%m/%d", &tm) == nullptr);
    Require(strptime_nid_postfix("+20261124", "%Y%m%d", &tm) == nullptr);
    Require(strptime_nid_postfix("-20261124", "%Y%m%d", &tm) == nullptr);
    Require(strptime_nid_postfix("123", "%q", &tm) == nullptr);
}

static void TestYearDayDate() {
    struct Case {
        const char* input;
        const char* format;
        int year;
        int mon;
        int mday;
        int yday;
        int wday;
    };
    constexpr Case cases[] = {
        {"2024 060", "%Y %j", 124, 1, 29, 59, 4},
        {"24 060", "%y %j", 124, 1, 29, 59, 4},
        {"2023 365", "%Y %j", 123, 11, 31, 364, 0},
        {"2024 366", "%Y %j", 124, 11, 31, 365, 2},
        {"2023 366", "%Y %j", 124, 0, 1, 0, 1},
        {"2024 001 5", "%Y %j %w", 124, 0, 1, 0, 5},
        {"2024 03 061", "%Y %m %j", 124, 2, 1, 60, 5},
        {"2024 100 07", "%Y %j %d", 124, 3, 7, 99, 2},
    };
    for (const Case& c : cases) {
        GuestTm tm{};
        const char* rem = strptime_nid_postfix(c.input, c.format, &tm);
        Require(rem != nullptr && *rem == '\0');
        Require(tm.tm_year == c.year);
        Require(tm.tm_mon == c.mon);
        Require(tm.tm_mday == c.mday);
        Require(tm.tm_yday == c.yday);
        Require(tm.tm_wday == c.wday);
    }

    GuestTm tmNoYear{};
    tmNoYear.tm_mon = 7;
    tmNoYear.tm_mday = 9;
    tmNoYear.tm_wday = 3;
    const char* rem = strptime_nid_postfix("060", "%j", &tmNoYear);
    Require(rem != nullptr && *rem == '\0');
    Require(tmNoYear.tm_yday == 59);
    Require(tmNoYear.tm_mon == 7 && tmNoYear.tm_mday == 9 && tmNoYear.tm_wday == 3);
}

static void TestCompactDate() {
    GuestTm tm{};
    const char input[] = "20261124";
    const char* rem = strptime_nid_postfix(input, "%Y%m%d", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_year == 126);
    Require(tm.tm_mon == 10);
    Require(tm.tm_mday == 24);
}

static void TestSpacePaddedHours() {
    GuestTm tm{};
    const char* rem = strptime_nid_postfix(" 5:07", "%k:%M", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 5);
    Require(tm.tm_min == 7);

    rem = strptime_nid_postfix("00:15", "%k:%M", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 0);
    Require(tm.tm_min == 15);

    rem = strptime_nid_postfix("23", "%k", &tm);
    Require(rem != nullptr && *rem == '\0');
    Require(tm.tm_hour == 23);

    GuestTm tm12{};
    rem = strptime_nid_postfix(" 7:30 PM", "%l:%M %p", &tm12);
    Require(rem != nullptr && *rem == '\0');
    Require(tm12.tm_hour == 19);
    Require(tm12.tm_min == 30);

    rem = strptime_nid_postfix("12:05 AM", "%l:%M %p", &tm12);
    Require(rem != nullptr && *rem == '\0');
    Require(tm12.tm_hour == 0);
    Require(tm12.tm_min == 5);

    Require(strptime_nid_postfix("24", "%k", &tm) == nullptr);
    Require(strptime_nid_postfix("0", "%l", &tm) == nullptr);
    Require(strptime_nid_postfix("13", "%l", &tm) == nullptr);
}

static void TestWeekNumbers() {
    GuestTm tmU{};
    const char* rem = strptime_nid_postfix("2026-01-3", "%Y-%U-%w", &tmU);
    Require(rem != nullptr && *rem == '\0');
    Require(tmU.tm_year == 126);
    Require(tmU.tm_mon == 0);
    Require(tmU.tm_mday == 7);
    Require(tmU.tm_yday == 6);
    Require(tmU.tm_wday == 3);

    GuestTm tmU0{};
    rem = strptime_nid_postfix("2026-00-5", "%Y-%U-%w", &tmU0);
    Require(rem != nullptr && *rem == '\0');
    Require(tmU0.tm_year == 126);
    Require(tmU0.tm_mon == 0);
    Require(tmU0.tm_mday == 2);
    Require(tmU0.tm_yday == 1);
    Require(tmU0.tm_wday == 5);

    GuestTm tmW{};
    rem = strptime_nid_postfix("2026-01-1", "%Y-%W-%u", &tmW);
    Require(rem != nullptr && *rem == '\0');
    Require(tmW.tm_year == 126);
    Require(tmW.tm_mon == 0);
    Require(tmW.tm_mday == 5);
    Require(tmW.tm_yday == 4);
    Require(tmW.tm_wday == 1);

    GuestTm tmW0{};
    rem = strptime_nid_postfix("2026-00-4", "%Y-%W-%u", &tmW0);
    Require(rem != nullptr && *rem == '\0');
    Require(tmW0.tm_year == 126);
    Require(tmW0.tm_mon == 0);
    Require(tmW0.tm_mday == 1);
    Require(tmW0.tm_yday == 0);
    Require(tmW0.tm_wday == 4);

    GuestTm tmStandalone{};
    rem = strptime_nid_postfix("53", "%U", &tmStandalone);
    Require(rem != nullptr && *rem == '\0');
    rem = strptime_nid_postfix("53", "%W", &tmStandalone);
    Require(rem != nullptr && *rem == '\0');

    GuestTm tmYearZero{};
    rem = strptime_nid_postfix("0000-01-0", "%Y-%U-%w", &tmYearZero);
    Require(rem != nullptr && *rem == '\0');
    Require(tmYearZero.tm_year == -1900);
    Require(tmYearZero.tm_mon == 0);
    Require(tmYearZero.tm_mday == 2);
    Require(tmYearZero.tm_yday == 1);
    Require(tmYearZero.tm_wday == 0);

    GuestTm tmYearZeroWeek0{};
    rem = strptime_nid_postfix("0000-00-6", "%Y-%U-%w", &tmYearZeroWeek0);
    Require(rem != nullptr && *rem == '\0');
    Require(tmYearZeroWeek0.tm_year == -1900);
    Require(tmYearZeroWeek0.tm_mon == 0);
    Require(tmYearZeroWeek0.tm_mday == 1);
    Require(tmYearZeroWeek0.tm_yday == 0);
    Require(tmYearZeroWeek0.tm_wday == 6);

    GuestTm tmU53Valid{};
    rem = strptime_nid_postfix("2023-53-0", "%Y-%U-%w", &tmU53Valid);
    Require(rem != nullptr && *rem == '\0');
    Require(tmU53Valid.tm_year == 123);
    Require(tmU53Valid.tm_mon == 11);
    Require(tmU53Valid.tm_mday == 31);
    Require(tmU53Valid.tm_yday == 364);
    Require(tmU53Valid.tm_wday == 0);

    GuestTm tmUWeek0NoWday{};
    rem = strptime_nid_postfix("2024-00", "%Y-%U", &tmUWeek0NoWday);
    Require(rem != nullptr && *rem == '\0');
    Require(tmUWeek0NoWday.tm_year == 124);
    Require(tmUWeek0NoWday.tm_mon == 0);
    Require(tmUWeek0NoWday.tm_mday == 1);
    Require(tmUWeek0NoWday.tm_yday == 0);
    Require(tmUWeek0NoWday.tm_wday == 1);

    Require(strptime_nid_postfix("2023-00-0", "%Y-%U-%w", &tmU) == nullptr);
    Require(strptime_nid_postfix("2023-00", "%Y-%U", &tmU) == nullptr);
    Require(strptime_nid_postfix("2023-53-1", "%Y-%U-%w", &tmU) == nullptr);
    Require(strptime_nid_postfix("2026-53", "%Y-%U", &tmU) == nullptr);
    Require(strptime_nid_postfix("2026-53-0", "%Y-%U-%w", &tmU) == nullptr);
    Require(strptime_nid_postfix("2024-53-3", "%Y-%W-%u", &tmW) == nullptr);
    Require(strptime_nid_postfix("2026-00-1", "%Y-%U-%w", &tmU) == nullptr);
    Require(strptime_nid_postfix("2024-00-1", "%Y-%W-%u", &tmW) == nullptr);
    Require(strptime_nid_postfix("54", "%U", &tmU) == nullptr);
    Require(strptime_nid_postfix("54", "%W", &tmW) == nullptr);
}

static void TestIsoWeekDate() {
    GuestTm tmPrevYear{};
    const char* rem = strptime_nid_postfix("2026-W01-1", "%G-W%V-%u", &tmPrevYear);
    Require(rem != nullptr && *rem == '\0');
    Require(tmPrevYear.tm_year == 125);
    Require(tmPrevYear.tm_mon == 11);
    Require(tmPrevYear.tm_mday == 29);
    Require(tmPrevYear.tm_yday == 362);
    Require(tmPrevYear.tm_wday == 1);

    GuestTm tmSameYear{};
    rem = strptime_nid_postfix("26-W01-4", "%g-W%V-%u", &tmSameYear);
    Require(rem != nullptr && *rem == '\0');
    Require(tmSameYear.tm_year == 126);
    Require(tmSameYear.tm_mon == 0);
    Require(tmSameYear.tm_mday == 1);
    Require(tmSameYear.tm_yday == 0);
    Require(tmSameYear.tm_wday == 4);

    GuestTm tmNextYear{};
    rem = strptime_nid_postfix("2020-W53-5", "%G-W%V-%u", &tmNextYear);
    Require(rem != nullptr && *rem == '\0');
    Require(tmNextYear.tm_year == 121);
    Require(tmNextYear.tm_mon == 0);
    Require(tmNextYear.tm_mday == 1);
    Require(tmNextYear.tm_yday == 0);
    Require(tmNextYear.tm_wday == 5);

    GuestTm tmCentury{};
    rem = strptime_nid_postfix("19 85-W01-1", "%C %g-W%V-%u", &tmCentury);
    Require(rem != nullptr && *rem == '\0');
    Require(tmCentury.tm_year == 84);
    Require(tmCentury.tm_mon == 11);
    Require(tmCentury.tm_mday == 31);
    Require(tmCentury.tm_wday == 1);

    GuestTm tmDefaultWday{};
    rem = strptime_nid_postfix("2026-W02", "%G-W%V", &tmDefaultWday);
    Require(rem != nullptr && *rem == '\0');
    Require(tmDefaultWday.tm_year == 126);
    Require(tmDefaultWday.tm_mon == 0);
    Require(tmDefaultWday.tm_mday == 5);
    Require(tmDefaultWday.tm_wday == 1);

    GuestTm tmStandalone{};
    rem = strptime_nid_postfix("2026 99 12", "%G %g %V", &tmStandalone);
    Require(rem != nullptr && *rem == '\0');

    GuestTm tmYearZeroIso{};
    rem = strptime_nid_postfix("0000-W01-1", "%G-W%V-%u", &tmYearZeroIso);
    Require(rem != nullptr && *rem == '\0');
    Require(tmYearZeroIso.tm_year == -1900);
    Require(tmYearZeroIso.tm_mon == 0);
    Require(tmYearZeroIso.tm_mday == 3);
    Require(tmYearZeroIso.tm_yday == 2);
    Require(tmYearZeroIso.tm_wday == 1);

    rem = strptime_nid_postfix("0000-W01", "%G-W%V", &tmYearZeroIso);
    Require(rem != nullptr && *rem == '\0');
    Require(tmYearZeroIso.tm_year == -1900);
    Require(tmYearZeroIso.tm_mon == 0);
    Require(tmYearZeroIso.tm_mday == 3);
    Require(tmYearZeroIso.tm_yday == 2);
    Require(tmYearZeroIso.tm_wday == 1);

    GuestTm tmPriorCalendarYearIso{};
    rem = strptime_nid_postfix("2019-W01", "%G-W%V", &tmPriorCalendarYearIso);
    Require(rem != nullptr && *rem == '\0');
    Require(tmPriorCalendarYearIso.tm_year == 118);
    Require(tmPriorCalendarYearIso.tm_mon == 11);
    Require(tmPriorCalendarYearIso.tm_mday == 31);
    Require(tmPriorCalendarYearIso.tm_yday == 364);
    Require(tmPriorCalendarYearIso.tm_wday == 1);

    GuestTm tmIsoWeek53Valid{};
    rem = strptime_nid_postfix("2026-W53-4", "%G-W%V-%u", &tmIsoWeek53Valid);
    Require(rem != nullptr && *rem == '\0');
    Require(tmIsoWeek53Valid.tm_year == 126);
    Require(tmIsoWeek53Valid.tm_mon == 11);
    Require(tmIsoWeek53Valid.tm_mday == 31);
    Require(tmIsoWeek53Valid.tm_yday == 364);
    Require(tmIsoWeek53Valid.tm_wday == 4);

    Require(strptime_nid_postfix("2021-W53-1", "%G-W%V-%u", &tmPrevYear) == nullptr);
    Require(strptime_nid_postfix("2019-W53", "%G-W%V", &tmPrevYear) == nullptr);
    Require(strptime_nid_postfix("0000-W53-1", "%G-W%V-%u", &tmPrevYear) == nullptr);
    Require(strptime_nid_postfix("2026-W00-1", "%G-W%V-%u", &tmPrevYear) == nullptr);
    Require(strptime_nid_postfix("2026-W54-1", "%G-W%V-%u", &tmPrevYear) == nullptr);
}

static void TestEpochSeconds() {
    const std::int64_t samples[] = {0, 1700000000, -86400};
    for (std::int64_t epoch : samples) {
        GuestTm expected{};
        Require(localtime_r_nid_postfix(&epoch, &expected) != nullptr);

        char input[32]{};
        std::snprintf(input, sizeof(input), "%lld", static_cast<long long>(epoch));

        GuestTm tm{};
        const char* rem = strptime_nid_postfix(input, "%s", &tm);
        Require(rem != nullptr && *rem == '\0');
        Require(tm.tm_year == expected.tm_year);
        Require(tm.tm_mon == expected.tm_mon);
        Require(tm.tm_mday == expected.tm_mday);
        Require(tm.tm_hour == expected.tm_hour);
        Require(tm.tm_min == expected.tm_min);
        Require(tm.tm_sec == expected.tm_sec);
        Require(tm.tm_wday == expected.tm_wday);
        Require(tm.tm_yday == expected.tm_yday);
        Require(tm.tm_isdst == expected.tm_isdst);

        std::snprintf(input, sizeof(input), "%12lld,", static_cast<long long>(epoch));
        GuestTm padded{};
        Require(strptime_nid_postfix(input, "%s", &padded) == input + 12);
        Require(std::memcmp(&padded, &expected, sizeof(padded)) == 0);
    }

    GuestTm tmOverride{};
    const char* rem = strptime_nid_postfix("1700000000 04", "%s %H", &tmOverride);
    Require(rem != nullptr && *rem == '\0');
    Require(tmOverride.tm_hour == 4);

    GuestTm tmEpochDate{};
    rem = strptime_nid_postfix("0 2024-06-15", "%s %F", &tmEpochDate);
    Require(rem != nullptr && *rem == '\0');
    Require(tmEpochDate.tm_year == 124);
    Require(tmEpochDate.tm_mon == 5);
    Require(tmEpochDate.tm_mday == 15);
    Require(tmEpochDate.tm_wday == 6);
    Require(tmEpochDate.tm_yday == 166);

    GuestTm tmEpochExplicitWday{};
    rem = strptime_nid_postfix("0 2024-01-01 3", "%s %F %w", &tmEpochExplicitWday);
    Require(rem != nullptr && *rem == '\0');
    Require(tmEpochExplicitWday.tm_year == 124);
    Require(tmEpochExplicitWday.tm_wday == 3);
    Require(tmEpochExplicitWday.tm_yday == 0);

    GuestTm tmEpochExplicitYday{};
    rem = strptime_nid_postfix("0 2024-06-15 100", "%s %F %j", &tmEpochExplicitYday);
    Require(rem != nullptr && *rem == '\0');
    Require(tmEpochExplicitYday.tm_year == 124);
    Require(tmEpochExplicitYday.tm_wday == 6);
    Require(tmEpochExplicitYday.tm_yday == 99);

    GuestTm tmEpochIsoWeek{};
    rem = strptime_nid_postfix("0 2024-W02-1", "%s %G-W%V-%u", &tmEpochIsoWeek);
    Require(rem != nullptr && *rem == '\0');
    Require(tmEpochIsoWeek.tm_year == 124);
    Require(tmEpochIsoWeek.tm_mon == 0);
    Require(tmEpochIsoWeek.tm_mday == 8);
    Require(tmEpochIsoWeek.tm_wday == 1);
    Require(tmEpochIsoWeek.tm_yday == 7);

    GuestTm tmNegEpochIsoWeekNoon{};
    rem = strptime_nid_postfix("-62198712000 01", "%s %V", &tmNegEpochIsoWeekNoon);
    Require(rem != nullptr && *rem == '\0');
    Require(tmNegEpochIsoWeekNoon.tm_year == -1901);
    Require(tmNegEpochIsoWeekNoon.tm_mon == 0);
    Require(tmNegEpochIsoWeekNoon.tm_mday == 4);
    Require(tmNegEpochIsoWeekNoon.tm_wday == 1);
    Require(tmNegEpochIsoWeekNoon.tm_yday == 3);

    const std::int64_t negEpochMidnight = -62198755200;
    GuestTm negEpochBase{};
    Require(localtime_r_nid_postfix(&negEpochMidnight, &negEpochBase) != nullptr);
    GuestTm tmNegEpochIsoWeek{};
    rem = strptime_nid_postfix("-62198755200 01", "%s %V", &tmNegEpochIsoWeek);
    Require(rem != nullptr && *rem == '\0');
    Require(tmNegEpochIsoWeek.tm_wday == 1);
    if (negEpochBase.tm_year == -1901) {
        Require(tmNegEpochIsoWeek.tm_year == -1901);
        Require(tmNegEpochIsoWeek.tm_mon == 0);
        Require(tmNegEpochIsoWeek.tm_mday == 4);
        Require(tmNegEpochIsoWeek.tm_yday == 3);
    } else {
        Require(negEpochBase.tm_year == -1902);
        Require(tmNegEpochIsoWeek.tm_year == -1903);
        Require(tmNegEpochIsoWeek.tm_mon == 11);
        Require(tmNegEpochIsoWeek.tm_mday == 29);
        Require(tmNegEpochIsoWeek.tm_yday == 362);
    }

    GuestTm tmBad{};
    Require(strptime_nid_postfix("99999999999999999999", "%s", &tmBad) == nullptr);
    Require(strptime_nid_postfix("abc", "%s", &tmBad) == nullptr);
    Require(strptime_nid_postfix("  - 1", "%s", &tmBad) == nullptr);
}

int main() {
    TestIsoDateTime();
    TestMonthAndWeekdayNames();
    TestTwelveHourAmPm();
    TestAmPmAfterTwentyFourHour();
    TestTwoDigitYearAndCentury();
    TestCompoundFormats();
    TestLocalZoneNames();
    TestTimezone();
    TestWhitespaceAndRemainder();
    TestModifiersAndEscapes();
    TestCompactDate();
    TestYearDayDate();
    TestSpacePaddedHours();
    TestWeekNumbers();
    TestIsoWeekDate();
    TestEpochSeconds();
    TestInvalidAndNullInputs();
    return 0;
}
