#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <array>
#include <cstdint>
#include <cstddef>
#include <atomic>
#include <cerrno>
#include <ctime>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <langinfo.h>
#include <locale.h>
#endif

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestTime.hpp"
#include "prx/libc/include/GuestTimeZoneName.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include "prx/libc/include/SonyCrt.hpp"

extern "C" char* tzname_nid_postfix[2];
extern "C" int64_t timezone_nid_postfix;

namespace {

std::atomic<ClockGetresFn_nid_no_patch> registeredClockGetres{nullptr};

bool ReadRealtimeMicroseconds(std::int64_t& micros) {
#ifdef _WIN32
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    const std::uint64_t ticks = (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    micros = static_cast<std::int64_t>(ticks / 10) - 11644473600000000LL;
#else
    timespec now{};
    if (::clock_gettime(CLOCK_REALTIME, &now) != 0) return false;
    micros = static_cast<std::int64_t>(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
#endif
    return true;
}

constexpr const char* WEEKDAY_NAMES[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
constexpr const char* MONTH_NAMES[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
constexpr std::size_t ASCTIME_SIZE = sizeof("Sun Jan-2147483648 -2147483648:-2147483648:-2147483648     -2147481748\n");
constexpr std::int64_t SECONDS_PER_DAY = 86400;
constexpr std::int64_t DAYS_FROM_MARCH_TO_YEAR_END = 306;
constexpr std::int64_t CALENDAR_CYCLE_YEARS = 400;

std::int64_t calendarCycles(std::int64_t value, std::int64_t cycle) {
    return value >= 0 ? value / cycle : -((-(value + 1)) / cycle + 1);
}

std::int64_t utcSeconds(const std::tm& time) {
    const std::int64_t years = calendarCycles(time.tm_mon, 12);
    const std::int64_t month = time.tm_mon - years * 12 + 1;
    const std::int64_t year = std::int64_t{time.tm_year} + 1900 + years - (month <= 2 ? 1 : 0);
    const std::int64_t era = calendarCycles(year, CALENDAR_CYCLE_YEARS);
    const std::int64_t yearOfEra = year - era * CALENDAR_CYCLE_YEARS;
    const std::int64_t dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5;
    const std::int64_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    const std::int64_t days = era * 146097 + dayOfEra - 719468 + time.tm_mday - 1;
    return days * SECONDS_PER_DAY + std::int64_t{time.tm_hour} * 3600 + std::int64_t{time.tm_min} * 60 + time.tm_sec;
}

#if defined(_WIN32) || defined(__APPLE__)
constexpr std::int64_t CALENDAR_CYCLE_SECONDS = 146097 * SECONDS_PER_DAY;
#ifdef _WIN32
constexpr int HOST_ORDINARY_FIRST_YEAR = 70;
constexpr int HOST_ORDINARY_LAST_YEAR = 1100;
constexpr std::int64_t HOST_FIRST_SECOND = 0;
constexpr std::int64_t HOST_LAST_SECOND = 32535215999;
#else
constexpr int HOST_ORDINARY_FIRST_YEAR = 0;
constexpr int HOST_ORDINARY_LAST_YEAR = std::numeric_limits<int>::max();
constexpr std::int64_t HOST_FIRST_SECOND = -2208988800;
constexpr std::int64_t HOST_LAST_SECOND = std::numeric_limits<std::int64_t>::max();
#endif

#ifdef __APPLE__
bool timeOfLocalSeconds(std::int64_t local, std::int64_t& time) {
    if (local < std::numeric_limits<std::int64_t>::min() + SECONDS_PER_DAY) return false;
    time = local;
    for (int step = 0; step < 4; ++step) {
        const std::time_t probe = static_cast<std::time_t>(time);
        std::tm fields{};
        if (localtime_r(&probe, &fields) == nullptr) return false;
        const std::int64_t next = local - fields.tm_gmtoff;
        if (next == time) return true;
        time = next;
    }
    return true;
}
#endif

#endif

void copyCalendarFields(const std::tm& host, GuestTm& guest) {
    guest.tm_sec = host.tm_sec;
    guest.tm_min = host.tm_min;
    guest.tm_hour = host.tm_hour;
    guest.tm_mday = host.tm_mday;
    guest.tm_mon = host.tm_mon;
    guest.tm_year = host.tm_year;
    guest.tm_wday = host.tm_wday;
    guest.tm_yday = host.tm_yday;
    guest.tm_isdst = host.tm_isdst;
}

std::tm toHostTm(const GuestTm& guest) {
    std::tm host{};
    host.tm_sec = guest.tm_sec;
    host.tm_min = guest.tm_min;
    host.tm_hour = guest.tm_hour;
    host.tm_mday = guest.tm_mday;
    host.tm_mon = guest.tm_mon;
    host.tm_year = guest.tm_year;
    host.tm_wday = guest.tm_wday;
    host.tm_yday = guest.tm_yday;
    host.tm_isdst = guest.tm_isdst;
    return host;
}

bool isLeapYear(std::int64_t year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

bool utcCalendarFields(std::int64_t time, GuestTm& result) {
    std::int64_t days = time / SECONDS_PER_DAY;
    std::int64_t secondOfDay = time % SECONDS_PER_DAY;
    if (secondOfDay < 0) {
        secondOfDay += SECONDS_PER_DAY;
        --days;
    }
    const std::int64_t shifted = days + 719468;
    const std::int64_t era = (shifted >= 0 ? shifted : shifted - 146096) / 146097;
    const std::int64_t dayOfEra = shifted - era * 146097;
    const std::int64_t yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const std::int64_t dayOfMarchYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const std::int64_t marchMonth = (5 * dayOfMarchYear + 2) / 153;
    const std::int64_t month = marchMonth < 10 ? marchMonth + 3 : marchMonth - 9;
    const std::int64_t year = yearOfEra + era * 400 + (month <= 2 ? 1 : 0);
    const std::int64_t tmYear = year - 1900;
    if (tmYear < std::numeric_limits<int>::min() || tmYear > std::numeric_limits<int>::max()) return false;
    result.tm_sec = static_cast<int>(secondOfDay % 60);
    result.tm_min = static_cast<int>(secondOfDay / 60 % 60);
    result.tm_hour = static_cast<int>(secondOfDay / 3600);
    result.tm_mday = static_cast<int>(dayOfMarchYear - (153 * marchMonth + 2) / 5 + 1);
    result.tm_mon = static_cast<int>(month - 1);
    result.tm_year = static_cast<int>(tmYear);
    result.tm_wday = static_cast<int>((days % 7 + 11) % 7);
    result.tm_yday = static_cast<int>(month <= 2
        ? dayOfMarchYear - DAYS_FROM_MARCH_TO_YEAR_END
        : dayOfMarchYear + 59 + (isLeapYear(year) ? 1 : 0));
    result.tm_isdst = 0;
    return true;
}

bool copyTimerIn(const int64_t* timer, std::int64_t& value) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, timer, sizeof(value));
    errno = copied ? savedErrno : EFAULT;
    return copied;
}

GuestTm* copyTmOut(GuestTm* result, const GuestTm& value) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(result, &value, sizeof(value));
    errno = copied ? savedErrno : EFAULT;
    return copied ? result : nullptr;
}

}

#ifdef __linux__
#include <cstdlib>

namespace {

const bool timeZoneFixed = [] {
    const int savedErrno = errno;
    if (std::getenv("TZ") == nullptr) ::setenv("TZ", ":/etc/localtime", 0);
    ::tzset();
    errno = savedErrno;
    return true;
}();

}  // namespace
#endif

namespace {

bool setHostZone(const char* zone) {
#ifdef _WIN32
    return _putenv_s("TZ", zone == nullptr ? "" : zone) == 0;
#else
    return zone == nullptr ? ::unsetenv("TZ") == 0 : ::setenv("TZ", zone, 1) == 0;
#endif
}

const char* hostZoneFor(const char* guest) {
#ifdef _WIN32
    return guest != nullptr && guest[0] == 0 ? "UTC0" : guest;
#else
    return guest == nullptr ? ":/etc/localtime" : guest;
#endif
}

std::recursive_mutex& zoneMutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

char** HostZoneNames();
char* GuestZoneName(int index);
#ifdef _WIN32
void refreshGuestZoneNames();
#endif

void applyGuestZone() {
    static bool initialized = false;
    static bool present = false;
    static std::string current;
    if (!initialized) {
        const char* host = std::getenv("TZ");
        present = host != nullptr;
        if (present) current = host;
        initialized = true;
    }
    std::string guest;
    const bool guestPresent = CopyGuestEnvironment_nid_no_patch("TZ", guest);
    if (guestPresent == present && (!guestPresent || current == guest)) return;
    if (!setHostZone(hostZoneFor(guestPresent ? guest.c_str() : nullptr))) throw std::runtime_error("tzset: the host rejected the guest TZ");
    present = guestPresent;
    current = guest;
#ifdef _WIN32
    _tzset();
    refreshGuestZoneNames();
#else
    ::tzset();
#endif
    tzname_nid_postfix[0] = GuestZoneName(0);
    tzname_nid_postfix[1] = GuestZoneName(1);
}

int& zoneDepth() {
    static thread_local int depth = 0;
    return depth;
}

class ZoneScope {
public:
    ZoneScope() : lock(zoneMutex()) {
        if (zoneDepth() == 0) {
            applyGuestZone();
#ifdef _WIN32
            SonyRefreshHostZone_nid_no_patch();
#endif
        }
        ++zoneDepth();
    }

    ~ZoneScope() { --zoneDepth(); }

    ZoneScope(const ZoneScope&) = delete;
    ZoneScope& operator=(const ZoneScope&) = delete;

private:
    std::lock_guard<std::recursive_mutex> lock;
};

}  // namespace

namespace {

constexpr const char* WEEKDAY_FULL_NAMES[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
constexpr const char* MONTH_FULL_NAMES[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September",
    "October", "November", "December"};
constexpr int YEAR_BASE = 1900;

template<typename TChar>
struct FormatBuffer {
    TChar* cursor;
    std::size_t remaining;
    bool full = false;
    bool failed = false;
    std::size_t offset = 0;
    std::size_t written = 0;
};

template<typename TChar>
void markWritten(FormatBuffer<TChar>& buffer, std::size_t length) {
    buffer.written = std::max(buffer.written, buffer.offset + length);
}

template<typename TChar>
void addPiece(FormatBuffer<TChar>& buffer, const TChar* text, std::size_t length) {
    if (buffer.full || buffer.failed) return;
    if (length > buffer.remaining) {
        buffer.full = true;
        return;
    }
    std::memcpy(buffer.cursor, text, length * sizeof(TChar));
    markWritten(buffer, length);
    buffer.cursor += length;
    buffer.remaining -= length;
    buffer.offset += length;
}

template<typename TChar>
void addText(FormatBuffer<TChar>& buffer, const char* text) {
    if (buffer.full || buffer.failed) return;
    if constexpr (std::is_same_v<TChar, char>) {
        addPiece(buffer, text, std::strlen(text));
    } else {
        if (buffer.remaining == 0) return;
        unsigned char state[16]{};
        const char* source = text;
        const std::size_t required = mbsrtowcs_nid_postfix(nullptr, &source, 0, state);
        if (required == static_cast<std::size_t>(-1)) {
            buffer.failed = true;
            return;
        }
        std::memset(state, 0, sizeof(state));
        source = text;
        const std::size_t length = mbsrtowcs_nid_postfix(buffer.cursor, &source, buffer.remaining, state);
        if (length == static_cast<std::size_t>(-1)) {
            buffer.failed = true;
            return;
        }
        markWritten(buffer, std::min(length + 1, buffer.remaining));
        if (required <= buffer.remaining) {
            buffer.cursor += length;
            buffer.remaining -= length;
            buffer.offset += length;
        }
    }
}

int clampedField(std::int64_t value, int modulus) {
    return value < 0 ? 0 : static_cast<int>(value % modulus);
}

template<typename TChar>
void addNumber(FormatBuffer<TChar>& buffer, std::int64_t value, int modulus, const char* format) {
    char text[16];
    std::snprintf(text, sizeof(text), format, clampedField(value, modulus));
    addText(buffer, text);
}

const char* tableName(int index, const char* const* names, const char* const* shortNames, int count) {
    const auto field = static_cast<std::int32_t>(static_cast<std::uint32_t>(index) * 2u + (names == shortNames ? 0u : 1u));
    if (field < 0) return shortNames[0];
    if (field >= 2 * count) return "";
    return field % 2 == 0 ? shortNames[field / 2] : names[field / 2];
}

int twoDigitYear(std::int64_t year) {
    return static_cast<int>((year % 100 + 100) % 100);
}

int wrapped(std::int64_t value) {
    return static_cast<int>(static_cast<std::uint32_t>(value));
}

int weekOfYear(const GuestTm& time, int shift) {
    return wrapped(static_cast<std::int64_t>(time.tm_yday) + 7 - wrapped(static_cast<std::int64_t>(time.tm_wday) + shift) % 7) / 7;
}

struct IsoWeek {
    int year;
    int week;
};

bool isoLeapYear(int year) {
    return year % 4 == 0 && (year % 100 != 0 || year / 400 == 100 || year / 400 == -300);
}

bool midweek(int weekday) {
    return weekday >= 2 && weekday <= 4;
}

IsoWeek isoWeek(const GuestTm& time) {
    const int leap = isoLeapYear(time.tm_year) ? 1 : 0;
    const int span = wrapped(static_cast<std::int64_t>(time.tm_wday) - time.tm_yday);
    const int firstWeekday = wrapped(static_cast<std::int64_t>(span) + 371) % 7;
    const int nextFirstWeekday = (leap + firstWeekday + 365) % 7;
    const int nextYear = wrapped(static_cast<std::int64_t>(time.tm_year) + 1);
    if (midweek(nextFirstWeekday) && wrapped(static_cast<std::int64_t>(time.tm_yday) - leap) >= 366 - nextFirstWeekday) return {nextYear, 1};
    const int mondayWeekday = wrapped(static_cast<std::int64_t>(time.tm_wday) + 6) % 7;
    const int week = wrapped(static_cast<std::int64_t>(time.tm_yday) - mondayWeekday + 7) / 7 + (midweek(firstWeekday) ? 1 : 0);
    if (week < 0) return {nextYear, 1};
    if (week > 0) return {time.tm_year, week};
    const int previousYear = wrapped(static_cast<std::int64_t>(time.tm_year) - 1);
    const int previousLeap = isoLeapYear(previousYear) ? 1 : 0;
    const int previousFirstWeekday = wrapped(static_cast<std::int64_t>(span) + 13 - previousLeap) % 7;
    if (midweek((previousLeap + previousFirstWeekday + 365) % 7)) return {previousYear, 0};
    const int lastWeekday = wrapped(static_cast<std::int64_t>(span) + 13) % 7;
    return {previousYear, (372 + previousLeap - lastWeekday) / 7 + (midweek(previousFirstWeekday) ? 1 : 0)};
}

template<typename TChar, typename TFormat>
void formatTime(FormatBuffer<TChar>& buffer, TFormat&& format, const GuestTm& time, bool localePattern = false);

struct ConversionFormats {
    std::string dateTime;
    std::string date;
    std::string clock;
};

const ConversionFormats& cConversionFormats() {
    static const ConversionFormats formats{"%a %b %e %H:%M:%S %Y", "%m/%d/%y", "%H:%M:%S"};
    return formats;
}

const ConversionFormats& hostConversionFormats() {
    static const ConversionFormats formats = [] {
        ConversionFormats result = cConversionFormats();
#ifndef _WIN32
        locale_t host = newlocale(LC_TIME_MASK, "", static_cast<locale_t>(0));
        if (host != static_cast<locale_t>(0)) {
            result.dateTime = nl_langinfo_l(D_T_FMT, host);
            result.date = nl_langinfo_l(D_FMT, host);
            result.clock = nl_langinfo_l(T_FMT, host);
            freelocale(host);
        }
#endif
        return result;
    }();
    return formats;
}

const ConversionFormats& conversionFormats() {
    const char* requested = std::getenv("ANYPS5_TIME_FORMAT");
    return requested != nullptr && std::string_view(requested) == "host" ? hostConversionFormats() : cConversionFormats();
}

template<typename TChar>
void addZoneOffset(FormatBuffer<TChar>& buffer, const GuestTm& time) {
    std::int64_t east = -timezone_nid_postfix + (time.tm_isdst > 0 ? 3600 : 0);
    const char sign = east < 0 ? '-' : '+';
    if (east < 0) east = -east;
    char text[32];
    std::snprintf(text, sizeof(text), "%c%02lld%02lld", sign, static_cast<long long>(east / 3600), static_cast<long long>(east / 60 % 60));
    addText(buffer, text);
}

template<typename TChar, typename TFormatChar>
bool addConversion(FormatBuffer<TChar>& buffer, TFormatChar conversion, const GuestTm& time) {
    const std::int64_t year = static_cast<std::int64_t>(time.tm_year) + YEAR_BASE;
    switch (conversion) {
    case 'a': addText(buffer, tableName(time.tm_wday, WEEKDAY_NAMES, WEEKDAY_NAMES, 7)); return true;
    case 'A': addText(buffer, tableName(time.tm_wday, WEEKDAY_FULL_NAMES, WEEKDAY_NAMES, 7)); return true;
    case 'b':
    case 'h': addText(buffer, tableName(time.tm_mon, MONTH_NAMES, MONTH_NAMES, 12)); return true;
    case 'B': addText(buffer, tableName(time.tm_mon, MONTH_FULL_NAMES, MONTH_NAMES, 12)); return true;
    case 'c': formatTime(buffer, conversionFormats().dateTime.c_str(), time, true); return true;
    case 'C': addNumber(buffer, time.tm_year / 100 + YEAR_BASE / 100, 100, "%02d"); return true;
    case 'd': addNumber(buffer, time.tm_mday, 100, "%02d"); return true;
    case 'D': formatTime(buffer, "%m/%d/%y", time); return true;
    case 'x': formatTime(buffer, conversionFormats().date.c_str(), time, true); return true;
    case 'e': addNumber(buffer, time.tm_mday, 100, "%2d"); return true;
    case 'F': formatTime(buffer, "%Y-%m-%d", time); return true;
    case 'g': addNumber(buffer, twoDigitYear(isoWeek(time).year), 100, "%02d"); return true;
    case 'G': addNumber(buffer, static_cast<std::int64_t>(isoWeek(time).year) + YEAR_BASE, 10000, "%04d"); return true;
    case 'H': addNumber(buffer, time.tm_hour, 100, "%02d"); return true;
    case 'I': addNumber(buffer, (static_cast<std::int64_t>(time.tm_hour) + 11) % 12 + 1, 100, "%02d"); return true;
    case 'j': addNumber(buffer, static_cast<std::int64_t>(time.tm_yday) + 1, 1000, "%03d"); return true;
    case 'm': addNumber(buffer, static_cast<std::int64_t>(time.tm_mon) + 1, 100, "%02d"); return true;
    case 'M': addNumber(buffer, time.tm_min, 100, "%02d"); return true;
    case 'n': addText(buffer, "\n"); return true;
    case 'p': addText(buffer, time.tm_hour < 12 ? "AM" : "PM"); return true;
    case 'r': formatTime(buffer, "%I:%M:%S %p", time); return true;
    case 'R': formatTime(buffer, "%H:%M", time); return true;
    case 'S': addNumber(buffer, time.tm_sec, 100, "%02d"); return true;
    case 't': addText(buffer, "\t"); return true;
    case 'T': formatTime(buffer, "%H:%M:%S", time); return true;
    case 'X': formatTime(buffer, conversionFormats().clock.c_str(), time, true); return true;
    case 'u': addNumber(buffer, time.tm_wday == 0 ? 7 : time.tm_wday, 10, "%d"); return true;
    case 'U': addNumber(buffer, weekOfYear(time, 7), 100, "%02d"); return true;
    case 'V': addNumber(buffer, isoWeek(time).week, 100, "%02d"); return true;
    case 'w': addNumber(buffer, time.tm_wday, 10, "%d"); return true;
    case 'W': addNumber(buffer, weekOfYear(time, 6), 100, "%02d"); return true;
    case 'y': addNumber(buffer, twoDigitYear(year), 100, "%02d"); return true;
    case 'Y': addNumber(buffer, year, 10000, "%04d"); return true;
    case 'z': addZoneOffset(buffer, time); return true;
    case 'Z': {
        const char* name = tzname_nid_postfix[time.tm_isdst > 0 ? 1 : 0];
        addText(buffer, name != nullptr ? name : "");
        return true;
    }
    case '%': addText(buffer, "%"); return true;
    default: return false;
    }
}

template<typename TFormatChar>
bool addWideConversion(FormatBuffer<std::uint16_t>& buffer, TFormatChar conversion, const GuestTm& time) {
    std::string text(64, '\0');
    for (;;) {
        FormatBuffer<char> expanded{text.data(), text.size()};
        if (!addConversion(expanded, conversion, time)) return false;
        if (!expanded.full && expanded.remaining != 0) {
            *expanded.cursor = '\0';
            addText(buffer, text.c_str());
            return true;
        }
        if (text.size() > text.max_size() / 2) throw std::length_error("wcsftime conversion exceeds string capacity");
        text.resize(text.size() * 2);
    }
}

template<typename TChar, typename TFormat>
void formatTime(FormatBuffer<TChar>& buffer, TFormat&& format, const GuestTm& time, bool localePattern) {
    using TFormatChar = std::remove_cvref_t<decltype(format[0])>;
    for (std::size_t index = 0; !buffer.full && !buffer.failed && format[index] != '\0'; ++index) {
        if (format[index] != '%' || format[index + 1] == '\0') {
            const TChar literal = format[index];
            addPiece(buffer, &literal, 1);
            continue;
        }
        ++index;
        if (localePattern) {
            if (format[index] == '-' && (format[index + 1] == 'd' || format[index + 1] == 'e' || format[index + 1] == 'm')) {
                const auto field = format[++index] == 'm' ? static_cast<std::int64_t>(time.tm_mon) + 1 : time.tm_mday;
                addNumber(buffer, field, 100, "%d");
                continue;
            }
            if (format[index] == 'k' || format[index] == 'l') {
                const auto hour = format[index] == 'k' ? time.tm_hour : (static_cast<std::int64_t>(time.tm_hour) + 11) % 12 + 1;
                addNumber(buffer, hour, 100, "%2d");
                continue;
            }
        }
        if (format[index] == 'E' || format[index] == 'O') {
            if (format[index + 1] == '\0') {
                if constexpr (std::is_same_v<TFormatChar, char>) GuestFault_nid_no_patch("strftime");
                throw std::invalid_argument("strftime: the format ends after an E or O modifier");
            }
            ++index;
        }
        const TFormatChar conversion = format[index];
        if constexpr (std::is_same_v<TChar, char>) {
            if (!addConversion(buffer, conversion, time)) {
                const char unknown[] = {'%', conversion};
                addPiece(buffer, unknown, sizeof(unknown));
            }
        } else if (!addWideConversion(buffer, conversion, time)) {
            const TChar unknown[] = {'%', conversion};
            const std::size_t length = buffer.remaining < 2 ? buffer.remaining : 2;
            std::memcpy(buffer.cursor, unknown, length * sizeof(TChar));
            markWritten(buffer, length);
            if (buffer.remaining >= 2) {
                buffer.cursor += 2;
                buffer.remaining -= 2;
                buffer.offset += 2;
            }
        }
    }
}

std::size_t formatGuestTime(char* destination, std::size_t size, const char* format, const GuestTm& time) {
    const std::size_t capacity = std::min<std::size_t>(size, std::size_t{1} << 20);
    const auto local = std::make_unique_for_overwrite<char[]>(capacity + 1);
    FormatBuffer<char> buffer{local.get(), capacity};
    if (format == nullptr) {
        formatTime(buffer, "%c", time);
    } else {
        GuestSourceWindow<char, 256> source(format, SIZE_MAX, "strftime: unreadable format");
        formatTime(buffer, source, time);
    }
    const bool fits = !buffer.full && buffer.remaining != 0;
    if (fits) *buffer.cursor = '\0';
    const auto length = static_cast<std::size_t>(buffer.cursor - local.get());
    if (!GuestCopyOut_nid_no_patch(destination, local.get(), length + (fits ? 1 : 0))) return 0;
    return fits ? length : 0;
}

char** HostZoneNames() {
#ifdef _WIN32
    _tzset();
    return _tzname;
#else
    const int savedErrno = errno;
    ::tzset();
    errno = savedErrno;
    return ::tzname;
#endif
}

#ifdef _WIN32
std::array<std::string, 2>& guestZoneNamesUtf8() {
    static std::array<std::string, 2> names;
    return names;
}

bool& guestZoneNamesInitialized() {
    static bool initialized = false;
    return initialized;
}

void refreshGuestZoneNames() {
    char** names = HostZoneNames();
    auto& utf8Names = guestZoneNamesUtf8();
    for (std::size_t index = 0; index < utf8Names.size(); ++index) {
        const auto converted = GuestTimeZoneNameToUtf8(names[index], CP_ACP);
        if (utf8Names[index] != converted) utf8Names[index] = converted;
    }
    guestZoneNamesInitialized() = true;
}
#endif

char* GuestZoneName(int index) {
    static char unnamed[] = "   ";
    char** names = HostZoneNames();
#ifdef _WIN32
    if (!guestZoneNamesInitialized()) refreshGuestZoneNames();
    auto& utf8Names = guestZoneNamesUtf8();
    const bool daylightSaving = _daylight != 0;
    if (index >= 0 && index < 2) {
        if (index == 1 && !daylightSaving) return unnamed;
        return utf8Names[static_cast<std::size_t>(index)].data();
    }
#else
    const bool daylightSaving = ::daylight != 0;
#endif
    return index == 1 && !daylightSaving ? unnamed : names[index];
}
}

int GuestZoneIsDst_nid_no_patch(std::string_view name) {
    const ZoneScope zone;
    for (int index = 0; index < 2; ++index) {
        const char* candidate = GuestZoneName(index);
        if (candidate != nullptr && name == candidate) return index;
    }
    return -1;
}

std::string GuestLocale::FormatTimeConversion(const GuestTm& time, const char* format, char conversion) {
    std::optional<ZoneScope> zone;
    if (conversion == 'z' || conversion == 'Z' ||
        ((conversion == 'c' || conversion == 'x' || conversion == 'X') &&
         &conversionFormats() != &cConversionFormats())) {
        zone.emplace();
        tzset_nid_postfix();
    }

    std::string text(64, '\0');
    for (;;) {
        FormatBuffer<char> buffer{text.data(), text.size()};
        formatTime(buffer, format, time);
        if (!buffer.full) {
            text.resize(buffer.offset);
            return text;
        }
        if (text.size() > text.max_size() / 2) throw std::length_error("time_put conversion exceeds string capacity");
        text.resize(text.size() * 2);
    }
}

extern "C" {

char* tzname_nid_postfix[2] = {GuestZoneName(0), GuestZoneName(1)};
int64_t timezone_nid_postfix = 0;
int daylight_nid_postfix = 0;

void APS5_VABI tzset_nid_postfix(void) {
    const ZoneScope zone;
#ifdef _WIN32
    refreshGuestZoneNames();
#endif
    tzname_nid_postfix[0] = GuestZoneName(0);
    tzname_nid_postfix[1] = GuestZoneName(1);
    const int64_t now = libc_time_nid_postfix(nullptr);
    GuestTm universal{};
    GuestTm local{};
    gmtime_s_nid_postfix(&now, &universal);
    universal.tm_isdst = 0;
    localtime_s_nid_postfix(&now, &local);

    daylight_nid_postfix = local.tm_isdst >= 0 ? 1 : 0;
    timezone_nid_postfix = static_cast<int64_t>(libc_difftime_nid_postfix(libc_mktime_nid_postfix(&universal), libc_mktime_nid_postfix(&local)));
}

void RegisterClockGetres_nid_no_patch(ClockGetresFn_nid_no_patch fn) {
    registeredClockGetres.store(fn, std::memory_order_release);
}

int APS5_VABI timespec_getres_nid_postfix(KernelTimespec* result, int base) {
    if (base != 1) return 0;
    const auto clockGetres = registeredClockGetres.load(std::memory_order_acquire);
    if (clockGetres == nullptr) throw std::runtime_error("timespec_getres: libkernel has not registered clock_getres");
    return clockGetres(0, result) == 0 ? 1 : 0;
}

int64_t APS5_VABI libc_time_nid_postfix(int64_t* timer) {
    const auto t = static_cast<int64_t>(std::time(nullptr));
    if (timer != nullptr && !GuestCopyOut_nid_no_patch(timer, &t, sizeof(t))) {
        errno = EFAULT;
        return -1;
    }
    return t;
}

int64_t APS5_VABI time_nid_no_patch(int64_t* timer) {
    return libc_time_nid_postfix(timer);
}

int64_t APS5_VABI time_nid_postfix(int64_t* timer) {
    return time_nid_no_patch(timer);
}

int64_t APS5_VABI _Xtime_get_ticks_nid_no_patch() {
    std::int64_t micros{};
    ReadRealtimeMicroseconds(micros);
    return micros;
}

int64_t APS5_VABI _Xtime_get_ticks_nid_postfix() {
    return _Xtime_get_ticks_nid_no_patch();
}

std::int64_t APS5_VABI _ZNSt8__sce_v26chrono12steady_clock13now_v1_compatEv_nid_postfix() {
    std::int64_t micros{};
    if (!ReadRealtimeMicroseconds(micros)) throw std::runtime_error("steady_clock::now_v1_compat: host realtime read failed");
    return micros;
}

std::int64_t APS5_VABI _ZNSt3__16chrono12system_clock3nowEv_nid_postfix() noexcept {
    std::int64_t micros{};
    if (!ReadRealtimeMicroseconds(micros)) std::terminate();
    return micros;
}

std::int64_t APS5_VABI _ZNSt3__16chrono12system_clock9to_time_tERKNS0_10time_pointIS1_NS0_8durationIxNS_5ratioILl1ELl1000000EEEEEEE_nid_postfix(const std::int64_t* microseconds) {
    std::int64_t value{};
    if (!GuestCopyIn_nid_no_patch(&value, microseconds, sizeof(value))) throw std::invalid_argument("system_clock::to_time_t: unreadable time point");
    return value / 1000000;
}

std::int64_t APS5_VABI _ZNSt3__16chrono12system_clock11from_time_tEl_nid_postfix(std::int64_t seconds) noexcept {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(seconds) * 1000000u);
}

int APS5_VABI timespec_get_nid_postfix(KernelTimespec* ts, int base) {
    if (ts == nullptr || base != TIME_UTC) return 0;
#ifdef _WIN32
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    const uint64_t hundredNs = ((static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) - 116444736000000000ULL;
    KernelTimespec now{};
    now.tv_sec = static_cast<std::int64_t>(hundredNs / 10000000ULL);
    now.tv_nsec = static_cast<std::int64_t>((hundredNs % 10000000ULL) * 100ULL);
#else
    timespec host{};
    if (clock_gettime(CLOCK_REALTIME, &host) != 0) return 0;
    KernelTimespec now{};
    now.tv_sec = host.tv_sec;
    now.tv_nsec = host.tv_nsec;
#endif
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(ts, &now, sizeof(now));
    errno = savedErrno;
    return copied ? TIME_UTC : 0;
}

double APS5_VABI libc_difftime_nid_postfix(int64_t time1, int64_t time0) {
    if (time1 >= time0) return static_cast<double>(static_cast<uint64_t>(time1) - static_cast<uint64_t>(time0));
    return -static_cast<double>(static_cast<uint64_t>(time0) - static_cast<uint64_t>(time1));
}

double APS5_VABI difftime_nid_no_patch(int64_t time1, int64_t time0) {
    return libc_difftime_nid_postfix(time1, time0);
}

double APS5_VABI difftime_nid_postfix(int64_t time1, int64_t time0) {
    return difftime_nid_no_patch(time1, time0);
}

GuestTm* APS5_VABI libc_gmtime_nid_postfix(const int64_t* timer) {
    static thread_local GuestTm result;
    if (timer == nullptr || gmtime_s_nid_postfix(timer, &result) == nullptr) return nullptr;
    result.tm_isdst = 0;
    return &result;
}

GuestTm* APS5_VABI libc_localtime_nid_postfix(const int64_t* timer) {
    static thread_local GuestTm result;
    if (timer == nullptr) return nullptr;
    return localtime_s_nid_postfix(timer, &result);
}

GuestTm* APS5_VABI localtime_nid_no_patch(const int64_t* timer) {
    return libc_localtime_nid_postfix(timer);
}

GuestTm* APS5_VABI localtime_nid_postfix(const int64_t* timer) {
    return localtime_nid_no_patch(timer);
}

GuestTm* APS5_VABI localtime_s_nid_no_patch(const int64_t* timer, GuestTm* result) {
    if (timer == nullptr || result == nullptr) {
        SonyInvokeConstraintHandler("localtime_s: bad argument", nullptr, EINVAL);
        return nullptr;
    }
    std::int64_t seconds = 0;
    if (!copyTimerIn(timer, seconds)) return nullptr;
    GuestTm local{};
    const int callerError = errno;
    const ZoneScope zone;
    std::tm host{};
#ifdef _WIN32
    const std::int64_t cycles = seconds >= 0 && seconds <= HOST_LAST_SECOND ? 0 : calendarCycles(seconds, CALENDAR_CYCLE_SECONDS);
    const std::int64_t offset = seconds % CALENDAR_CYCLE_SECONDS;
    const std::time_t t = static_cast<std::time_t>(cycles == 0 ? seconds : offset < 0 ? offset + CALENDAR_CYCLE_SECONDS : offset);
    if (localtime_s(&host, &t) != 0) {
        errno = callerError;
        return nullptr;
    }
    const std::int64_t year = host.tm_year + cycles * CALENDAR_CYCLE_YEARS;
    if (year < std::numeric_limits<int>::min() || year > std::numeric_limits<int>::max()) {
        errno = callerError;
        return nullptr;
    }
    host.tm_year = static_cast<int>(year);
    copyCalendarFields(host, local);
#else
    const std::time_t t = static_cast<std::time_t>(seconds);
    if (localtime_r(&t, &host) == nullptr) {
        errno = callerError;
        return nullptr;
    }
    copyCalendarFields(host, local);
#endif
    errno = callerError;
    return copyTmOut(result, local);
}

GuestTm* APS5_VABI localtime_s_nid_postfix(const std::int64_t* timer, GuestTm* result) {
    return localtime_s_nid_no_patch(timer, result);
}

GuestTm* APS5_VABI gmtime_s_nid_no_patch(const int64_t* timer, GuestTm* result) {
    if (timer == nullptr || result == nullptr) {
        SonyInvokeConstraintHandler("gmtime_s: bad argument", nullptr, EINVAL);
        return nullptr;
    }
    std::int64_t seconds = 0;
    if (!copyTimerIn(timer, seconds)) return nullptr;
    GuestTm local{};
    if (!utcCalendarFields(seconds, local)) return nullptr;
    local.tm_isdst = -1;
    return copyTmOut(result, local);
}

GuestTm* APS5_VABI gmtime_s_nid_postfix(const int64_t* timer, GuestTm* result) {
    return gmtime_s_nid_no_patch(timer, result);
}

GuestTm* APS5_VABI gmtime_nid_no_patch(const int64_t* timer) {
    return libc_gmtime_nid_postfix(timer);
}

GuestTm* APS5_VABI gmtime_nid_postfix(const int64_t* timer) {
    return gmtime_nid_no_patch(timer);
}

int64_t APS5_VABI libc_mktime_nid_postfix(GuestTm* timeptr) {
    GuestTm guest{};
    if (timeptr == nullptr || !GuestCopyIn_nid_no_patch(&guest, timeptr, sizeof(guest))) {
        errno = EFAULT;
        return -1;
    }
    const ZoneScope zone;
    std::tm host = toHostTm(guest);
    if (host.tm_isdst > 0) {
        const auto local = utcSeconds(host);
        GuestTm early{};
        GuestTm late{};
        constexpr std::int64_t searchSeconds = 12 * 2629746 + SECONDS_PER_DAY;
        constexpr std::int64_t cycleSeconds = 146097 * SECONDS_PER_DAY;
        const auto searchable = [&](std::int64_t time) {
            return utcCalendarFields(time - searchSeconds, early) && utcCalendarFields(time + searchSeconds, late);
        };
        const std::int64_t probe = searchable(local) ? local : local + (local < 0 ? cycleSeconds : -cycleSeconds);
        if (searchable(probe)) {
            const int saved = *__error_nid_postfix();
            const auto guess = SonyHostZoneAt_nid_no_patch(probe);
            const auto zone = SonyHostZoneAt_nid_no_patch(probe - guess.standardEast - guess.daylight);
            const auto daylight = SonyHostDaylightAmount_nid_no_patch(probe - zone.standardEast - zone.daylight);
            *__error_nid_postfix() = saved;
            if (daylight == 0) host.tm_isdst = -1;
        }
    }
    host.tm_wday = -1;
    int64_t moved = 0;
#if defined(_WIN32) || defined(__APPLE__)
    const bool ordinary = host.tm_year > HOST_ORDINARY_FIRST_YEAR && host.tm_year < HOST_ORDINARY_LAST_YEAR && host.tm_mon >= 0 && host.tm_mon < 12
        && host.tm_mday >= 1 && host.tm_mday <= 31 && host.tm_hour >= 0 && host.tm_hour < 24 && host.tm_min >= 0 && host.tm_min < 60
        && host.tm_sec >= 0 && host.tm_sec <= 60;
    constexpr std::int64_t firstOrdinary = HOST_FIRST_SECOND + SECONDS_PER_DAY;
    const std::int64_t approximate = ordinary ? firstOrdinary : utcSeconds(host);
#ifdef __APPLE__
    if (approximate < firstOrdinary) {
        std::int64_t time = 0;
        GuestTm normalized{};
        if (!timeOfLocalSeconds(approximate, time) || localtime_s_nid_postfix(&time, &normalized) == nullptr) return -1;
        if (!GuestCopyOut_nid_no_patch(timeptr, &normalized, sizeof(normalized))) {
            errno = EFAULT;
            return -1;
        }
        return time;
    }
#endif
    if (!ordinary || approximate < firstOrdinary || approximate > HOST_LAST_SECOND - SECONDS_PER_DAY) {
        if (approximate < firstOrdinary || approximate > HOST_LAST_SECOND - SECONDS_PER_DAY)
            moved = calendarCycles(approximate - firstOrdinary, CALENDAR_CYCLE_SECONDS) * CALENDAR_CYCLE_SECONDS;
        GuestTm window{};
        if (!utcCalendarFields(approximate - moved, window)) return -1;
        window.tm_isdst = host.tm_isdst;
        host = toHostTm(window);
        host.tm_wday = -1;
    }
#endif
    const std::time_t t = std::mktime(&host);
    if (t == static_cast<std::time_t>(-1) && host.tm_wday == -1) return -1;
    const int64_t time = static_cast<int64_t>(t) + moved;
    GuestTm normalized{};
    if (localtime_s_nid_postfix(&time, &normalized) == nullptr) return -1;
    if (!GuestCopyOut_nid_no_patch(timeptr, &normalized, sizeof(normalized))) {
        errno = EFAULT;
        return -1;
    }
    return time;
}

int64_t APS5_VABI mktime_nid_no_patch(GuestTm* timeptr) {
    return libc_mktime_nid_postfix(timeptr);
}

int64_t APS5_VABI mktime_nid_postfix(GuestTm* timeptr) {
    return mktime_nid_no_patch(timeptr);
}

int64_t APS5_VABI timelocal_nid_postfix(GuestTm* timeptr) {
    const int unknownDaylight = -1;
    if (timeptr != nullptr && !GuestCopyOut_nid_no_patch(&timeptr->tm_isdst, &unknownDaylight, sizeof(unknownDaylight))) {
        errno = EFAULT;
        return -1;
    }
    return libc_mktime_nid_postfix(timeptr);
}

size_t APS5_VABI libc_strftime_nid_postfix(char* str, size_t count, const char* format, const GuestTm* timeptr) {
    if (timeptr == nullptr) throw std::invalid_argument("strftime: null time");
    GuestTm time{};
    if (!GuestCopyIn_nid_no_patch(&time, timeptr, sizeof(time))) throw std::invalid_argument("strftime: unreadable time");
    const ZoneScope zone;
    tzset_nid_postfix();

    return formatGuestTime(str, count, format, time);
}

char* APS5_VABI asctime_r_nid_postfix(const GuestTm* timeptr, char* buffer) {
    if (buffer == nullptr) throw std::invalid_argument("asctime_r: null buffer");
    std::array<char, 26> output{};
    if (timeptr == nullptr) {
        errno = EINVAL;
        std::memcpy(output.data(), "??? ??? ?? ??:??:?? ????\n", sizeof("??? ??? ?? ??:??:?? ????\n"));
    } else {
        GuestTm time{};
        if (!GuestCopyIn_nid_no_patch(&time, timeptr, offsetof(GuestTm, tm_yday))) {
            errno = EFAULT;
            return nullptr;
        }
        const std::int64_t year = static_cast<std::int64_t>(time.tm_year) + YEAR_BASE;
        std::snprintf(output.data(), output.size(), "%s %s%3d %02d:%02d:%02d %04d\n", tableName(time.tm_wday, WEEKDAY_NAMES, WEEKDAY_NAMES, 7), tableName(time.tm_mon, MONTH_NAMES, MONTH_NAMES, 12),
            clampedField(time.tm_mday, 100), clampedField(time.tm_hour, 100), clampedField(time.tm_min, 100), clampedField(time.tm_sec, 100), clampedField(year, 10000));
    }
    if (!GuestCopyOut_nid_no_patch(buffer, output.data(), std::strlen(output.data()) + 1)) {
        errno = EFAULT;
        return nullptr;
    }
    return buffer;
}

char* APS5_VABI asctime_nid_postfix(const GuestTm* timeptr) {
    static thread_local char result[ASCTIME_SIZE];
    return asctime_r_nid_postfix(timeptr, result);
}

char* APS5_VABI ctime_nid_postfix(const int64_t* timer) {
    if (const GuestTm* local = localtime_nid_postfix(timer)) return asctime_nid_postfix(local);
    static thread_local char unknown[26];
    std::memcpy(unknown, "??? ??? ?? ??:??:?? ????\n", sizeof(unknown));
    errno = EINVAL;
    return unknown;
}

size_t APS5_VABI strftime_nid_no_patch(char* str, size_t count, const char* format, const GuestTm* timeptr) {
    return libc_strftime_nid_postfix(str, count, format, timeptr);
}

size_t APS5_VABI strftime_nid_postfix(char* str, size_t count, const char* format, const GuestTm* timeptr) {
    return strftime_nid_no_patch(str, count, format, timeptr);
}

size_t APS5_VABI wcsftime_nid_postfix(std::uint16_t* str, size_t count, const std::uint16_t* format, const GuestTm* timeptr) {
    if (format == nullptr) throw std::invalid_argument("wcsftime: null format");
    if (timeptr == nullptr) throw std::invalid_argument("wcsftime: null time");
    if (str == nullptr) {
        if (count != 0) GuestFault_nid_no_patch(__func__);
        return 0;
    }
    const int callerError = errno;
    GuestTm time{};
    if (!GuestCopyIn_nid_no_patch(&time, timeptr, sizeof(time))) throw std::invalid_argument("wcsftime: unreadable time");
    const ZoneScope zone;
    tzset_nid_postfix();
    const std::size_t capacity = std::min<std::size_t>(count, std::size_t{1} << 20);
    const auto local = std::make_unique_for_overwrite<std::uint16_t[]>(capacity + 1);
    FormatBuffer<std::uint16_t> buffer{local.get(), capacity};
    GuestSourceWindow<std::uint16_t, 256> source(format, SIZE_MAX / sizeof(std::uint16_t), "wcsftime: unreadable format");
    formatTime(buffer, source, time);
    const bool fits = !buffer.failed && !buffer.full && buffer.remaining != 0;
    if (fits) {
        *buffer.cursor = 0;
        markWritten(buffer, 1);
    }
    const int resultError = buffer.failed ? errno : callerError;
    const bool copied = GuestCopyOut_nid_no_patch(str, local.get(), buffer.written * sizeof(std::uint16_t));
    errno = resultError;
    return copied && fits ? buffer.offset : 0;
}

static std::atomic<std::uint64_t (APS5_VABI*)()> g_monotonicTimeSource{nullptr};

void LibcSetMonotonicTimeSource_nid_no_patch(std::uint64_t (APS5_VABI* source)()) {
    g_monotonicTimeSource.store(source, std::memory_order_release);
}

std::int64_t APS5_VABI _ZNSt3__16chrono12steady_clock3nowEv_nid_postfix() noexcept {
    if (const auto source = g_monotonicTimeSource.load(std::memory_order_acquire)) {
        return static_cast<std::int64_t>(source());
    }
#ifdef _WIN32
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#else
    timespec now{};
    if (::clock_gettime(CLOCK_MONOTONIC, &now) != 0) std::terminate();
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(now.tv_sec) * 1000000000ULL + now.tv_nsec);
#endif
}

static std::atomic<std::uint64_t (APS5_VABI*)()> g_processTimeSource{nullptr};
static const auto g_libcLoad = std::chrono::steady_clock::now();

void LibcSetProcessTimeSource_nid_no_patch(std::uint64_t (APS5_VABI* source)()) {
    g_processTimeSource.store(source);
}

int64_t APS5_VABI clock_nid_postfix() {
    if (const auto source = g_processTimeSource.load()) return static_cast<int64_t>(source());
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - g_libcLoad).count();
}

int APS5_VABI ctime_s_nid_postfix(char* buffer, std::size_t size, const std::int64_t* time) {
    return SonyCtimeS(buffer, size, time);
}

int APS5_VABI asctime_s_nid_postfix(char* buffer, std::size_t size, const GuestTm* time) {
    return SonyAsctimeS(buffer, size, time);
}

}
