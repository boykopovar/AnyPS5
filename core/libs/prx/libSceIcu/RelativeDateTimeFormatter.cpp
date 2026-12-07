#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace {

constexpr std::int32_t StyleLong = 0;
constexpr std::int32_t StyleShort = 1;
constexpr std::int32_t StyleNarrow = 2;
constexpr std::int32_t StyleCount = 3;

constexpr std::int32_t UnitYear = 0;
constexpr std::int32_t UnitQuarter = 1;
constexpr std::int32_t UnitMonth = 2;
constexpr std::int32_t UnitWeek = 3;
constexpr std::int32_t UnitDay = 4;
constexpr std::int32_t UnitHour = 5;
constexpr std::int32_t UnitMinute = 6;
constexpr std::int32_t UnitSecond = 7;
constexpr std::int32_t UnitSunday = 8;
constexpr std::int32_t UnitCount = 15;

constexpr std::int32_t CapNone = 256;
constexpr std::int32_t CapMiddleOfSentence = 257;
constexpr std::int32_t CapBeginningOfSentence = 258;
constexpr std::int32_t CapUiListOrMenu = 259;
constexpr std::int32_t CapStandalone = 260;

constexpr std::int32_t MemoryAllocationError = 7;

struct RelativeDateTimeFormatterImpl {
    std::string locale;
    UNumberFormat* adoptedNumberFormat;
    std::int32_t width;
    std::int32_t capitalizationContext;
};

std::mutex formatterMutex;
std::unordered_set<RelativeDateTimeFormatterImpl*> liveFormatters;

bool Failure(const std::int32_t* status, const char* caller) {
    if (!status) throw std::runtime_error(caller);
    const int savedErrno = errno;
    std::int32_t value = 0;
    const bool ok = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::runtime_error(caller);
    return value > 0;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::runtime_error(caller);
}

std::string ReadGuestLocale(const char* locale, const char* caller) {
    if (!locale) return "en";
    std::string out;
    for (std::size_t i = 0; i < 157; ++i) {
        char ch = 0;
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(&ch, locale + i, sizeof(ch));
        errno = savedErrno;
        if (!ok) throw std::runtime_error(caller);
        if (ch == '\0') break;
        out.push_back(ch);
    }
    return out.empty() ? std::string("en") : out;
}

bool ValidCapitalizationContext(std::int32_t ctx) {
    return ctx == 0 || (ctx >= CapNone && ctx <= CapStandalone);
}

std::string FormatOffsetNumber(double absOffset) {
    if (std::isnan(absOffset)) return "NaN";
    if (std::isinf(absOffset)) return "∞";
    char buf[64]{};
    const double rounded = std::round(absOffset);
    if (std::fabs(absOffset - rounded) < 1e-9 && absOffset < 1e15) {
        std::snprintf(buf, sizeof(buf), "%.0f", rounded);
        return std::string(buf);
    }
    std::snprintf(buf, sizeof(buf), "%.3f", absOffset);
    std::string s(buf);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

const char* UnitName(std::int32_t unit, std::int32_t width, bool plural) {
    static constexpr std::array<const char*, UnitCount> longSingular = {
        "year", "quarter", "month", "week", "day", "hour", "minute", "second",
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
    };
    static constexpr std::array<const char*, UnitCount> longPlural = {
        "years", "quarters", "months", "weeks", "days", "hours", "minutes", "seconds",
        "Sundays", "Mondays", "Tuesdays", "Wednesdays", "Thursdays", "Fridays", "Saturdays"
    };
    static constexpr std::array<const char*, UnitCount> shortSingular = {
        "yr.", "qtr.", "mo.", "wk.", "day", "hr.", "min.", "sec.",
        "Sun.", "Mon.", "Tue.", "Wed.", "Thu.", "Fri.", "Sat."
    };
    static constexpr std::array<const char*, UnitCount> shortPlural = {
        "yr.", "qtrs.", "mo.", "wk.", "days", "hr.", "min.", "sec.",
        "Sun.", "Mon.", "Tue.", "Wed.", "Thu.", "Fri.", "Sat."
    };
    static constexpr std::array<const char*, UnitCount> narrowUnit = {
        "yr.", "qtr.", "mo.", "wk.", "d", "h", "m", "s",
        "Su", "M", "Tu", "W", "Th", "F", "Sa"
    };
    if (width == StyleShort) return plural ? shortPlural[unit] : shortSingular[unit];
    if (width == StyleNarrow) return narrowUnit[unit];
    return plural ? longPlural[unit] : longSingular[unit];
}

std::string ApplyCapitalization(std::string text, std::int32_t ctx) {
    if (!text.empty() && (ctx == CapBeginningOfSentence || ctx == CapUiListOrMenu || ctx == CapStandalone)) {
        text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    }
    return text;
}

std::string FormatNumericText(const RelativeDateTimeFormatterImpl* impl, double offset, std::int32_t unit) {
    const bool past = std::signbit(offset) != 0;
    const double absVal = std::fabs(offset);
    const bool plural = std::fabs(absVal - 1.0) > 1e-9;
    const std::string num = FormatOffsetNumber(absVal);
    const char* name = UnitName(unit, impl->width, plural);
    std::string out;
    if (impl->width == StyleNarrow && unit >= UnitDay && unit <= UnitSecond) {
        out = past ? (num + name + " ago") : ("in " + num + name);
    } else {
        out = past ? (num + " " + name + " ago") : ("in " + num + " " + name);
    }
    return ApplyCapitalization(std::move(out), impl->capitalizationContext);
}

std::string FormatNamedOrNumericText(const RelativeDateTimeFormatterImpl* impl, double offset, std::int32_t unit) {
    const bool isZero = offset == 0.0;
    const bool isMinusOne = offset == -1.0;
    const bool isPlusOne = offset == 1.0;
    if (isZero || isMinusOne || isPlusOne) {
        if (unit == UnitDay) {
            const char* word = isMinusOne ? "yesterday" : (isZero ? "today" : "tomorrow");
            return ApplyCapitalization(word, impl->capitalizationContext);
        }
        if (unit == UnitSecond && isZero) {
            return ApplyCapitalization("now", impl->capitalizationContext);
        }
        if (unit == UnitYear || unit == UnitQuarter || unit == UnitMonth || unit == UnitWeek || unit >= UnitSunday) {
            const char* prefix = isMinusOne ? "last " : (isZero ? "this " : "next ");
            return ApplyCapitalization(std::string(prefix) + UnitName(unit, impl->width, false), impl->capitalizationContext);
        }
    }
    return FormatNumericText(impl, offset, unit);
}

std::int32_t WriteResult(const std::string& text, char16_t* result, std::int32_t resultCapacity, std::int32_t* status, const char* caller) {
    std::u16string u16;
    u16.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char b0 = static_cast<unsigned char>(text[i]);
        if (b0 < 0x80u) {
            u16.push_back(static_cast<char16_t>(b0));
            ++i;
        } else if (b0 == 0xe2u && i + 2 < text.size() &&
                   static_cast<unsigned char>(text[i + 1]) == 0x88u &&
                   static_cast<unsigned char>(text[i + 2]) == 0x9eu) {
            u16.push_back(u'\u221e');
            i += 3;
        } else {
            u16.push_back(static_cast<char16_t>(b0));
            ++i;
        }
    }
    const std::int32_t total = static_cast<std::int32_t>(u16.size());
    if (result && resultCapacity > 0) {
        const std::size_t bytes = static_cast<std::size_t>(resultCapacity) * sizeof(char16_t);
        const int savedErrno = errno;
        const GuestArena::HostWrite access(result, bytes);
        const bool writable = access.Open() && GuestWritable_nid_no_patch(result, bytes);
        errno = savedErrno;
        if (!writable) throw std::runtime_error(caller);
        const std::int32_t toCopy = std::min(total, resultCapacity);
        if (toCopy > 0) {
            const int savedCopyErrno = errno;
            const bool copied = GuestCopyOut_nid_no_patch(result, u16.data(), static_cast<std::size_t>(toCopy) * sizeof(char16_t));
            errno = savedCopyErrno;
            if (!copied) throw std::runtime_error(caller);
        }
        if (total < resultCapacity) {
            const char16_t nul = 0;
            const int savedNulErrno = errno;
            const bool nulOk = GuestCopyOut_nid_no_patch(result + total, &nul, sizeof(nul));
            errno = savedNulErrno;
            if (!nulOk) throw std::runtime_error(caller);
        }
    }
    if (total > resultCapacity) {
        WriteStatus(status, Icu::BufferOverflow, caller);
    } else if (total == resultCapacity) {
        WriteStatus(status, Icu::NotTerminated, caller);
    }
    return total;
}

const RelativeDateTimeFormatterImpl* LookupFormatter(const URelativeDateTimeFormatter* handle) {
    if (!handle) return nullptr;
    const std::lock_guard lock(formatterMutex);
    auto* ptr = reinterpret_cast<RelativeDateTimeFormatterImpl*>(const_cast<URelativeDateTimeFormatter*>(handle));
    return liveFormatters.contains(ptr) ? ptr : nullptr;
}

}

extern "C" {

void APS5_VABI ureldatefmt_close_nid_postfix(URelativeDateTimeFormatter* reldatefmt) {
    if (!reldatefmt) return;
    RelativeDateTimeFormatterImpl* impl = nullptr;
    {
        const std::lock_guard lock(formatterMutex);
        auto* ptr = reinterpret_cast<RelativeDateTimeFormatterImpl*>(reldatefmt);
        if (!liveFormatters.erase(ptr)) throw std::runtime_error(__func__);
        impl = ptr;
    }
    if (impl->adoptedNumberFormat) {
        unum_close_nid_postfix(impl->adoptedNumberFormat);
    }
    delete impl;
}

std::int32_t APS5_VABI ureldatefmt_format_nid_postfix(const URelativeDateTimeFormatter* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if ((result == nullptr ? resultCapacity != 0 : resultCapacity < 0) || unit < 0 || unit >= UnitCount) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    const RelativeDateTimeFormatterImpl* impl = LookupFormatter(reldatefmt);
    if (!impl) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    const std::string text = FormatNamedOrNumericText(impl, offset, unit);
    return WriteResult(text, result, resultCapacity, status, __func__);
}

std::int32_t APS5_VABI ureldatefmt_formatNumeric_nid_postfix(const URelativeDateTimeFormatter* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if ((result == nullptr ? resultCapacity != 0 : resultCapacity < 0) || unit < 0 || unit >= UnitCount) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    const RelativeDateTimeFormatterImpl* impl = LookupFormatter(reldatefmt);
    if (!impl) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    const std::string text = FormatNumericText(impl, offset, unit);
    return WriteResult(text, result, resultCapacity, status, __func__);
}

URelativeDateTimeFormatter* APS5_VABI ureldatefmt_open_nid_postfix(const char* locale, UNumberFormat* nfToAdopt, std::int32_t width, std::int32_t capitalizationContext, std::int32_t* status) {
    if (Failure(status, __func__)) {
        if (nfToAdopt) unum_close_nid_postfix(nfToAdopt);
        return nullptr;
    }
    if (width < 0 || width >= StyleCount || !ValidCapitalizationContext(capitalizationContext)) {
        if (nfToAdopt) unum_close_nid_postfix(nfToAdopt);
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    const std::string localeStr = ReadGuestLocale(locale, __func__);
    auto* impl = new (std::nothrow) RelativeDateTimeFormatterImpl{localeStr, nfToAdopt, width, capitalizationContext};
    if (!impl) {
        if (nfToAdopt) unum_close_nid_postfix(nfToAdopt);
        WriteStatus(status, MemoryAllocationError, __func__);
        return nullptr;
    }
    const std::lock_guard lock(formatterMutex);
    liveFormatters.insert(impl);
    return reinterpret_cast<URelativeDateTimeFormatter*>(impl);
}

}
