#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestTime.hpp"
#include "prx/libSceLibcInternal/libSceLibcInternal.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

static_assert(std::is_same_v<decltype(&_CStrftime_nid_postfix),
                             size_t (APS5_VABI*)(char*, size_t, const char*, const GuestTm*, const GuestLocale::TimeInfo*)>);

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "check failed at line %d\n", line);
        std::abort();
    }
}
#define REQUIRE(value) Require((value), __LINE__)

template <typename TAction>
bool Rejects(TAction action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

GuestTm MakeTime() {
    GuestTm time{};
    time.tm_year = 120;
    time.tm_mon = 0;
    time.tm_mday = 1;
    time.tm_hour = 12;
    time.tm_min = 34;
    time.tm_sec = 56;
    time.tm_wday = 3;
    time.tm_yday = 0;
    return time;
}

const GuestLocale::TimeInfo* DefaultNames() {
    return _Getptimes_nid_postfix();
}

void Check(const char* format, const GuestLocale::TimeInfo* names, const char* expected) {
    const GuestTm time = MakeTime();
    char buffer[128];
    std::memset(buffer, '#', sizeof(buffer));
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), format, &time, names);
    REQUIRE(length == std::strlen(expected));
    REQUIRE(std::strcmp(buffer, expected) == 0);
}

void TestFormats() {
    const GuestTm time = MakeTime();
    char buffer[64];
    char expected[64];
    std::memset(buffer, '#', sizeof(buffer));
    std::memset(expected, '#', sizeof(expected));

    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y-%m-%d", &time, DefaultNames());
    const size_t expectedLength = strftime_nid_postfix(expected, sizeof(expected), "%Y-%m-%d", &time);
    REQUIRE(length == 10);
    REQUIRE(length == expectedLength);
    REQUIRE(std::memcmp(buffer, "2020-01-01", 11) == 0);
    REQUIRE(std::memcmp(buffer, expected, sizeof(buffer)) == 0);

    std::memset(buffer, '#', sizeof(buffer));
    std::memset(expected, '#', sizeof(expected));
    const size_t clockLength = _CStrftime_nid_postfix(buffer, sizeof(buffer), "%H:%M:%S", &time, DefaultNames());
    const size_t clockExpected = strftime_nid_postfix(expected, sizeof(expected), "%H:%M:%S", &time);
    REQUIRE(clockLength == 8);
    REQUIRE(clockLength == clockExpected);
    REQUIRE(std::memcmp(buffer, "12:34:56", 9) == 0);
    REQUIRE(std::memcmp(buffer, expected, sizeof(buffer)) == 0);
}

void TestShortBuffer() {
    const GuestTm time = MakeTime();
    char buffer[8];
    std::memset(buffer, '#', sizeof(buffer));
    REQUIRE(_CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y-%m-%d", &time, DefaultNames()) == 0);
}

void TestZeroCount() {
    const GuestTm time = MakeTime();
    REQUIRE(_CStrftime_nid_postfix(nullptr, 0, "%Y", &time, DefaultNames()) == 0);
}

void TestNullTime() {
    char buffer[32];
    REQUIRE(Rejects([&] { (void)_CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y", nullptr, DefaultNames()); }));
}

void TestNullNames() {
    const GuestTm time = MakeTime();
    char buffer[32];
    REQUIRE(Rejects([&] { (void)_CStrftime_nid_postfix(buffer, sizeof(buffer), "%Y", &time, nullptr); }));
}

void TestDefaultTable() {
    Check("%c", DefaultNames(), "Wed Jan  1 12:34:56 2020");
    Check("%x", DefaultNames(), "01/01/20");
    Check("%X", DefaultNames(), "12:34:56");
    Check("%Ec", DefaultNames(), "Wed Jan  1 12:34:56 2020");
    Check("%Ex", DefaultNames(), "01/01/20");
    Check("%EX", DefaultNames(), "12:34:56");
    Check("%a|%A|%b|%B|%h|%p", DefaultNames(), "Wed|Wednesday|Jan|January|Jan|PM");
    Check("%%c", DefaultNames(), "%c");
    Check("%c|%x|%X", DefaultNames(), "Wed Jan  1 12:34:56 2020|01/01/20|12:34:56");
    const GuestTm time = MakeTime();
    char buffer[128];
    std::memset(buffer, '#', sizeof(buffer));
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), nullptr, &time, DefaultNames());
    REQUIRE(length == std::strlen("Wed Jan  1 12:34:56 2020"));
    REQUIRE(std::strcmp(buffer, "Wed Jan  1 12:34:56 2020") == 0);
}

void TestCustomTable() {
    static constexpr char amPm[] = ":AA:PP";
    static constexpr char days[] = ":D0:D1:D2:D3:D4:D5:D6:D7:D8:D9:D10:D11:D12:D13";
    static constexpr char abbreviatedDays[] = ":Xx:Xday:Yy:Yday:Zz:Zday:Ww:Wday:Vv:Vday:Uu:Uday:Tt:Tday";
    static constexpr char fullDays[] = ":Fx:Fxday:Fy:Fyday:Fz:Fzday:Fw:Fwday:Fv:Fvday:Fu:Fuday:Ft:Ftday";
    static constexpr char months[] = ":M0:M1:M2:M3:M4:M5:M6:M7:M8:M9:M10:M11:M12:M13:M14:M15:M16:M17:M18:M19:M20:M21:M22:M23";
    static constexpr char abbreviatedMonths[] = ":Ja:Janua:Fe:Febru:Mr:March:Ap:April:My:May:Jn:June:Jl:July:Au:August:Se:Sept:Oc:Octo:No:Nov:De:Dec";
    static constexpr char fullMonths[] = ":Fja:Fjanua:Ffe:Ffebru:Fmr:Fmarch:Fap:Fapril:Fmy:Fmay:Fjn:Fjune:Fjl:Fjuly:Fau:Faugust:Fse:Fsept:Foc:Focto:Fno:Fnov:Fde:Fdec";
    static constexpr char formats[] = "|SHARED-C|SHARED-X|SHARED-T|SHARED-R";
    static constexpr char dateTimeFormat[] = "|%Y/%m/%d|DT1|DT2|DT3";
    static constexpr char dateFormat[] = "|DF0|%d.%m.%Y|DF2|DF3";
    static constexpr char timeFormat[] = "|TF0|TF1|%H.%M|TF3";
    static constexpr char timeFormatAmPm[] = "|TR0|TR1|TR2|%I:%M %p";
    static constexpr char eraFormats[] = "|SHARED-EC|SHARED-EX|SHARED-ET|SHARED-ER";
    static constexpr char eraDateTimeFormat[] = "|ERA %Y|EDT1|EDT2|EDT3";
    static constexpr char eraDateFormat[] = "|EDF0|ERA-D|EDF2|EDF3";
    static constexpr char eraTimeFormat[] = "|ETF0|ETF1|ERA-T|ETF3";
    static constexpr char eraTimeFormatAmPm[] = "|ETR0|ETR1|ETR2|ERA-R";
    GuestLocale::TimeInfo names{};
    names.amPm = amPm;
    names.days = days;
    names.abbreviatedDays = abbreviatedDays;
    names.fullDays = fullDays;
    names.months = months;
    names.abbreviatedMonths = abbreviatedMonths;
    names.fullMonths = fullMonths;
    names.formats = formats;
    names.dateTimeFormat = dateTimeFormat;
    names.dateFormat = dateFormat;
    names.timeFormat = timeFormat;
    names.timeFormatAmPm = timeFormatAmPm;
    names.eraFormats = eraFormats;
    names.eraDateTimeFormat = eraDateTimeFormat;
    names.eraDateFormat = eraDateFormat;
    names.eraTimeFormat = eraTimeFormat;
    names.eraTimeFormatAmPm = eraTimeFormatAmPm;
    Check("%c", &names, "2020/01/01");
    Check("%x", &names, "01.01.2020");
    Check("%X", &names, "12.34");
    Check("%r", &names, "12:34 PP");
    Check("%Ec", &names, "ERA 2020");
    Check("%Ex", &names, "ERA-D");
    Check("%EX", &names, "ERA-T");
    Check("%Er", &names, "ERA-R");
    Check("%a|%A|%b|%B|%h|%p", &names, "Ww|Fwday|Ja|Fjanua|Ja|PP");
    const GuestTm time = MakeTime();
    char buffer[64];
    std::memset(buffer, '#', sizeof(buffer));
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), nullptr, &time, &names);
    REQUIRE(length == std::strlen("2020/01/01"));
    REQUIRE(std::strcmp(buffer, "2020/01/01") == 0);

    static constexpr char trailingPercentDateTime[] = "|%|%m|%H|%I";
    names.dateTimeFormat = trailingPercentDateTime;
    Check("%cY", &names, "%Y");
}

void TestOutOfRangeNames() {
    GuestTm time = MakeTime();
    time.tm_wday = 2147483647;
    time.tm_mon = -2147483647 - 1;
    char buffer[32];
    std::memset(buffer, '#', sizeof(buffer));
    const size_t length = _CStrftime_nid_postfix(buffer, sizeof(buffer), "%a|%A|%b|%B", &time, DefaultNames());
    REQUIRE(length == 19);
    REQUIRE(std::strcmp(buffer, "Sun|Sun|Jan|January") == 0);
}

void TestUnreadableFormat() {
    const GuestTm time = MakeTime();
    char buffer[32];
    REQUIRE(Rejects([&] { (void)_CStrftime_nid_postfix(buffer, sizeof(buffer), reinterpret_cast<const char*>(0x10), &time, DefaultNames()); }));
}

void TestLongLiteralFormat() {
    const GuestTm time = MakeTime();
    const std::string format(65536, 'A');
    std::string buffer(65537, '#');
    const size_t length = _CStrftime_nid_postfix(buffer.data(), buffer.size(), format.c_str(), &time, DefaultNames());
    REQUIRE(length == 65536);
    REQUIRE(buffer[65536] == '\0');
    REQUIRE(buffer.compare(0, 65536, format) == 0);
}

}

int main() {
    TestFormats();
    TestShortBuffer();
    TestZeroCount();
    TestNullTime();
    TestNullNames();
    TestDefaultTable();
    TestCustomTable();
    TestOutOfRangeNames();
    TestUnreadableFormat();
    TestLongLiteralFormat();
    std::puts("guest libc internal cstrftime tests passed");
    return 0;
}
