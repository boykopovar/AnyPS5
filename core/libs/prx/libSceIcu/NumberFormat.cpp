#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "fphdlimp.h"
#include "unicode/fpositer.h"
#include "unicode/ufieldpositer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr std::int32_t FormatSymbolCount = 28;
constexpr std::int32_t FormatStyleCount = 17;

constexpr std::int32_t StylePatternDecimal = 0;
constexpr std::int32_t StyleCurrency = 2;
constexpr std::int32_t StylePercent = 3;
constexpr std::int32_t StyleScientific = 4;
constexpr std::int32_t StyleCurrencyIso = 7;
constexpr std::int32_t StyleCurrencyAccounting = 12;
constexpr std::int32_t StyleCashCurrency = 13;
constexpr std::int32_t StyleCurrencyStandard = 16;

constexpr std::int32_t FieldInteger = 0;
constexpr std::int32_t FieldFraction = 1;
constexpr std::int32_t FieldDecimalSeparator = 2;
constexpr std::int32_t FieldGroupingSeparator = 6;
constexpr std::int32_t FieldCurrency = 7;
constexpr std::int32_t FieldPercent = 8;
constexpr std::int32_t FieldSign = 10;

constexpr std::int32_t AttrParseIntOnly = 0;
constexpr std::int32_t AttrGroupingUsed = 1;
constexpr std::int32_t AttrDecimalAlwaysShown = 2;
constexpr std::int32_t AttrMaxIntegerDigits = 3;
constexpr std::int32_t AttrMinIntegerDigits = 4;
constexpr std::int32_t AttrIntegerDigits = 5;
constexpr std::int32_t AttrMaxFractionDigits = 6;
constexpr std::int32_t AttrMinFractionDigits = 7;
constexpr std::int32_t AttrFractionDigits = 8;
constexpr std::int32_t AttrMultiplier = 9;
constexpr std::int32_t AttrGroupingSize = 10;
constexpr std::int32_t AttrRoundingMode = 11;
constexpr std::int32_t AttrMinimumGroupingDigits = 22;

constexpr std::int32_t TextPositivePrefix = 0;
constexpr std::int32_t TextPositiveSuffix = 1;
constexpr std::int32_t TextNegativePrefix = 2;
constexpr std::int32_t TextNegativeSuffix = 3;
constexpr std::int32_t TextPaddingCharacter = 4;
constexpr std::int32_t TextCurrencyCode = 5;

constexpr std::int32_t RoundHalfEven = 4;

struct GuestFieldPosition {
    std::int32_t field;
    std::int32_t beginIndex;
    std::int32_t endIndex;
};

struct FieldSpan {
    std::int32_t field;
    std::int32_t begin;
    std::int32_t end;
};

struct FormattedOutput {
    std::u16string text;
    std::vector<FieldSpan> fields;
};

struct UNumberFormatImpl {
    std::int32_t style;
    std::string locale;
    bool parseIntOnly;
    bool groupingUsed;
    bool decimalAlwaysShown;
    std::int32_t maxIntDigits;
    std::int32_t minIntDigits;
    std::int32_t maxFracDigits;
    std::int32_t minFracDigits;
    std::int32_t groupingSize;
    std::int32_t multiplier;
    std::int32_t roundingMode;
    std::int32_t minGroupingDigits;
    std::u16string positivePrefix;
    std::u16string positiveSuffix;
    std::u16string negativePrefix;
    std::u16string negativeSuffix;
    std::u16string paddingCharacter;
    std::u16string currencyCode;
    std::array<std::u16string, FormatSymbolCount> symbols;

    UNumberFormatImpl(std::int32_t s, const std::string& loc)
        : style(s), locale(loc), parseIntOnly(false), groupingUsed(true),
          decimalAlwaysShown(false), maxIntDigits(2000000000), minIntDigits(1),
          maxFracDigits(3), minFracDigits(0), groupingSize(3), multiplier(1),
          roundingMode(RoundHalfEven), minGroupingDigits(1),
          negativePrefix(u"-"), paddingCharacter(u" "), currencyCode(u"USD") {
        setDefaultSymbols();
        initializeForStyle();
    }

    void setDefaultSymbols() {
        symbols[0] = u".";
        symbols[1] = u",";
        symbols[2] = u";";
        symbols[3] = u"%";
        symbols[4] = u"0";
        symbols[5] = u"#";
        symbols[6] = u"-";
        symbols[7] = u"E";
        symbols[8] = u"\u2030";
        symbols[9] = u"\u221E";
        symbols[10] = u"NaN";
        symbols[11] = u"+";
        symbols[12] = u"$";
        symbols[13] = u"USD";
        symbols[14] = u".";
        symbols[15] = u"\u00D7";
        for (int i = 16; i < 26; ++i) {
            symbols[i] = std::u16string(1, static_cast<char16_t>('0' + i - 16));
        }
        symbols[26] = u"\u00A4";
        symbols[27] = u"\u00A4\u00A4";
    }

    void initializeForStyle() {
        if (style == StyleCurrency || style == StyleCurrencyIso ||
            style == StyleCurrencyAccounting || style == StyleCashCurrency ||
            style == StyleCurrencyStandard) {
            maxFracDigits = 2;
            minFracDigits = 2;
            positivePrefix = symbols[12];
            negativePrefix = symbols[6] + symbols[12];
        } else if (style == StylePercent) {
            multiplier = 100;
            maxFracDigits = 0;
            minFracDigits = 0;
            positiveSuffix = symbols[3];
            negativeSuffix = symbols[3];
        } else if (style == StyleScientific) {
            maxFracDigits = 6;
            minFracDigits = 0;
        }
    }

    void applyPattern(const std::u16string& pat) {
        if (pat.empty()) return;
        const std::size_t sep = pat.find(u';');
        const std::u16string pos = sep == std::u16string::npos ? pat : pat.substr(0, sep);
        std::size_t firstNum = std::u16string::npos;
        std::size_t lastNum = std::u16string::npos;
        for (std::size_t i = 0; i < pos.size(); ++i) {
            const char16_t ch = pos[i];
            if (ch == u'0' || ch == u'#' || ch == u'.' || ch == u',') {
                if (firstNum == std::u16string::npos) firstNum = i;
                lastNum = i;
            }
        }
        if (firstNum == std::u16string::npos) return;
        positivePrefix = pos.substr(0, firstNum);
        positiveSuffix = pos.substr(lastNum + 1);
        negativePrefix = symbols[6] + positivePrefix;
        negativeSuffix = positiveSuffix;
        if (positiveSuffix.find(u'%') != std::u16string::npos) {
            multiplier = 100;
        }

        const std::u16string body = pos.substr(firstNum, lastNum - firstNum + 1);
        const std::size_t dot = body.find(u'.');
        const std::u16string intPart = dot == std::u16string::npos ? body : body.substr(0, dot);
        const std::u16string fracPart = dot == std::u16string::npos ? std::u16string{} : body.substr(dot + 1);

        const std::size_t lastComma = intPart.rfind(u',');
        if (lastComma != std::u16string::npos) {
            groupingUsed = true;
            std::int32_t gSize = 0;
            for (std::size_t i = lastComma + 1; i < intPart.size(); ++i) {
                if (intPart[i] == u'0' || intPart[i] == u'#') ++gSize;
            }
            if (gSize > 0) groupingSize = gSize;
        } else {
            groupingUsed = false;
        }

        std::int32_t minInt = 0;
        for (char16_t ch : intPart) {
            if (ch == u'0') ++minInt;
        }
        minIntDigits = std::max<std::int32_t>(minInt, 1);

        std::int32_t minFrac = 0;
        std::int32_t maxFrac = 0;
        for (char16_t ch : fracPart) {
            if (ch == u'0') {
                ++minFrac;
                ++maxFrac;
            } else if (ch == u'#') {
                ++maxFrac;
            }
        }
        minFracDigits = minFrac;
        maxFracDigits = maxFrac;
    }

    UNumberFormatImpl* clone() const {
        try {
            return new UNumberFormatImpl(*this);
        } catch (const std::bad_alloc&) {
            return nullptr;
        }
    }
};

std::mutex formatMutex;
std::unordered_map<std::uintptr_t, UNumberFormatImpl*> formats;

std::string normalizeLocale(const char* locale) {
    if (!locale || !*locale) return "en_US";
    return std::string(locale);
}

void AppendPrefixWithFields(FormattedOutput& out, const std::u16string& prefix, bool negative, const UNumberFormatImpl* fmt) {
    if (prefix.empty()) return;
    const std::int32_t start = static_cast<std::int32_t>(out.text.size());
    out.text += prefix;
    if (negative) {
        const std::size_t minusPos = prefix.find(fmt->symbols[6]);
        if (minusPos != std::u16string::npos && !fmt->symbols[6].empty()) {
            out.fields.push_back({FieldSign, start + static_cast<std::int32_t>(minusPos),
                                  start + static_cast<std::int32_t>(minusPos + fmt->symbols[6].size())});
        }
    }
    if (!fmt->symbols[12].empty()) {
        const std::size_t curPos = prefix.find(fmt->symbols[12]);
        if (curPos != std::u16string::npos) {
            out.fields.push_back({FieldCurrency, start + static_cast<std::int32_t>(curPos),
                                  start + static_cast<std::int32_t>(curPos + fmt->symbols[12].size())});
        }
    }
}

void AppendSuffixWithFields(FormattedOutput& out, const std::u16string& suffix, const UNumberFormatImpl* fmt) {
    if (suffix.empty()) return;
    const std::int32_t start = static_cast<std::int32_t>(out.text.size());
    out.text += suffix;
    if (!fmt->symbols[3].empty()) {
        const std::size_t pctPos = suffix.find(fmt->symbols[3]);
        if (pctPos != std::u16string::npos) {
            out.fields.push_back({FieldPercent, start + static_cast<std::int32_t>(pctPos),
                                  start + static_cast<std::int32_t>(pctPos + fmt->symbols[3].size())});
        }
    }
}

FormattedOutput FormatParts(bool negative, std::string intDigits, std::string fracDigits, const UNumberFormatImpl* fmt) {
    FormattedOutput out;
    AppendPrefixWithFields(out, negative ? fmt->negativePrefix : fmt->positivePrefix, negative, fmt);

    while (intDigits.size() > 1 && intDigits[0] == '0') intDigits.erase(0, 1);
    if (intDigits.empty()) intDigits = "0";
    const std::int32_t minInt = std::max<std::int32_t>(fmt->minIntDigits, 0);
    if (static_cast<std::int32_t>(intDigits.size()) < minInt) {
        intDigits.insert(0, static_cast<std::size_t>(minInt) - intDigits.size(), '0');
    }
    if (fmt->maxIntDigits > 0 && static_cast<std::int32_t>(intDigits.size()) > fmt->maxIntDigits) {
        intDigits.erase(0, intDigits.size() - static_cast<std::size_t>(fmt->maxIntDigits));
    }

    const std::int32_t intBegin = static_cast<std::int32_t>(out.text.size());
    const std::int32_t gSize = fmt->groupingSize;
    const bool doGroup = fmt->groupingUsed && gSize > 0 &&
                         static_cast<std::int32_t>(intDigits.size()) >= gSize + std::max<std::int32_t>(fmt->minGroupingDigits, 1);
    if (doGroup) {
        const std::size_t total = intDigits.size();
        for (std::size_t i = 0; i < total; ++i) {
            if (i > 0 && (total - i) % static_cast<std::size_t>(gSize) == 0) {
                const std::int32_t sepBegin = static_cast<std::int32_t>(out.text.size());
                out.text += fmt->symbols[1];
                out.fields.push_back({FieldGroupingSeparator, sepBegin, static_cast<std::int32_t>(out.text.size())});
            }
            out.text.push_back(static_cast<char16_t>(intDigits[i]));
        }
    } else {
        for (char c : intDigits) out.text.push_back(static_cast<char16_t>(c));
    }
    out.fields.push_back({FieldInteger, intBegin, static_cast<std::int32_t>(out.text.size())});

    const std::int32_t minFrac = std::max<std::int32_t>(fmt->minFracDigits, 0);
    const std::int32_t maxFrac = std::max<std::int32_t>(fmt->maxFracDigits, minFrac);
    if (static_cast<std::int32_t>(fracDigits.size()) > maxFrac) {
        fracDigits.resize(static_cast<std::size_t>(maxFrac));
    }
    while (static_cast<std::int32_t>(fracDigits.size()) > minFrac && !fracDigits.empty() && fracDigits.back() == '0') {
        fracDigits.pop_back();
    }
    while (static_cast<std::int32_t>(fracDigits.size()) < minFrac) {
        fracDigits.push_back('0');
    }

    if (!fracDigits.empty() || fmt->decimalAlwaysShown) {
        const std::int32_t decBegin = static_cast<std::int32_t>(out.text.size());
        out.text += fmt->symbols[0];
        out.fields.push_back({FieldDecimalSeparator, decBegin, static_cast<std::int32_t>(out.text.size())});
        if (!fracDigits.empty()) {
            const std::int32_t fracBegin = static_cast<std::int32_t>(out.text.size());
            for (char c : fracDigits) out.text.push_back(static_cast<char16_t>(c));
            out.fields.push_back({FieldFraction, fracBegin, static_cast<std::int32_t>(out.text.size())});
        }
    }

    AppendSuffixWithFields(out, negative ? fmt->negativeSuffix : fmt->positiveSuffix, fmt);
    return out;
}

FormattedOutput FormatDoubleValue(double number, const UNumberFormatImpl* fmt) {
    FormattedOutput out;
    if (std::isnan(number)) {
        out.text = fmt->symbols[10];
        return out;
    }
    const bool negative = std::signbit(number) != 0;
    if (std::isinf(number)) {
        AppendPrefixWithFields(out, negative ? fmt->negativePrefix : fmt->positivePrefix, negative, fmt);
        out.text += fmt->symbols[9];
        AppendSuffixWithFields(out, negative ? fmt->negativeSuffix : fmt->positiveSuffix, fmt);
        return out;
    }

    double value = std::fabs(number) * static_cast<double>(fmt->multiplier);
    const std::int32_t minFrac = std::max<std::int32_t>(fmt->minFracDigits, 0);
    const std::int32_t maxFrac = std::clamp(std::max<std::int32_t>(fmt->maxFracDigits, minFrac), 0, 15);
    char buffer[128]{};
    std::snprintf(buffer, sizeof(buffer), "%.*f", maxFrac, value);
    std::string raw(buffer);
    const std::size_t dot = raw.find('.');
    std::string intDigits = dot == std::string::npos ? raw : raw.substr(0, dot);
    std::string fracDigits = dot == std::string::npos ? std::string{} : raw.substr(dot + 1);
    return FormatParts(negative, std::move(intDigits), std::move(fracDigits), fmt);
}

FormattedOutput FormatDecimalString(const char* number, std::int32_t length, const UNumberFormatImpl* fmt) {
    std::string numStr;
    if (length == -1) {
        numStr = number;
    } else if (length > 0) {
        numStr.assign(number, static_cast<std::size_t>(length));
    }
    bool negative = false;
    std::size_t start = 0;
    if (!numStr.empty() && numStr[0] == '-') {
        negative = true;
        start = 1;
    } else if (!numStr.empty() && numStr[0] == '+') {
        start = 1;
    }
    const std::string body = numStr.substr(start);
    const std::size_t dot = body.find('.');
    std::string intDigits = dot == std::string::npos ? body : body.substr(0, dot);
    std::string fracDigits = dot == std::string::npos ? std::string{} : body.substr(dot + 1);
    return FormatParts(negative, std::move(intDigits), std::move(fracDigits), fmt);
}

bool WriteFieldPosition(UFieldPosition* position, const FormattedOutput& out) {
    if (!position) return true;
    GuestFieldPosition guestPos{};
    if (!GuestCopyIn_nid_no_patch(&guestPos, position, sizeof(guestPos))) return false;
    guestPos.beginIndex = 0;
    guestPos.endIndex = 0;
    for (const auto& span : out.fields) {
        if (span.field == guestPos.field) {
            guestPos.beginIndex = span.begin;
            guestPos.endIndex = span.end;
            break;
        }
    }
    const GuestArena::HostWrite posAccess(position, sizeof(guestPos));
    if (!posAccess.Open() || !GuestWritable_nid_no_patch(position, sizeof(guestPos))) return false;
    return GuestCopyOut_nid_no_patch(position, &guestPos, sizeof(guestPos));
}

void PopulateFieldPositionIterator(UFieldPositionIterator* fpositer, const FormattedOutput& out, std::int32_t* status) {
    if (!fpositer) return;
    UErrorCode err = U_ZERO_ERROR;
    icu::FieldPositionIteratorHandler handler(reinterpret_cast<icu::FieldPositionIterator*>(fpositer), err);
    for (const auto& span : out.fields) {
        handler.addAttribute(span.field, span.begin, span.end);
    }
    if (U_FAILURE(err)) *status = err;
}

std::int32_t WriteU16Output(const std::u16string& text, char16_t* result, std::int32_t resultLength, std::int32_t* status) {
    const std::int32_t totalLength = static_cast<std::int32_t>(text.size());
    if (result && resultLength > 0) {
        const std::size_t bytes = static_cast<std::size_t>(resultLength) * sizeof(char16_t);
        const GuestArena::HostWrite access(result, bytes);
        if (!access.Open() || !GuestWritable_nid_no_patch(result, bytes)) {
            *status = Icu::IllegalArgument;
            return -1;
        }
        const std::int32_t copyLength = std::min(totalLength, resultLength);
        if (copyLength > 0 && !GuestCopyOut_nid_no_patch(result, text.data(), static_cast<std::size_t>(copyLength) * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return -1;
        }
    }
    Icu::Terminate(result, resultLength, totalLength, status);
    return totalLength;
}

}

extern "C" {

UNumberFormat* APS5_VABI unum_clone_nid_postfix(const UNumberFormat* fmt, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if (!fmt) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }

    auto* copy = it->second->clone();
    if (!copy) {
        *status = U_MEMORY_ALLOCATION_ERROR;
        return nullptr;
    }

    formats[reinterpret_cast<std::uintptr_t>(copy)] = copy;
    return reinterpret_cast<UNumberFormat*>(copy);
}

void APS5_VABI unum_close_nid_postfix(UNumberFormat* fmt) {
    if (!fmt) return;

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        NotImplemented_nid_no_patch(__func__);
    }
    delete it->second;
    formats.erase(it);
}

std::int32_t APS5_VABI unum_formatDecimal_nid_postfix(const UNumberFormat* fmt, const char* number, std::int32_t length,
                                                      char16_t* result, std::int32_t resultLength, UFieldPosition* position,
                                                      std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if ((result == nullptr && resultLength != 0) || resultLength < 0 || !fmt || !number || length < -1) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const FormattedOutput formatted = FormatDecimalString(number, length, it->second);
    if (!WriteFieldPosition(position, formatted)) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    return WriteU16Output(formatted.text, result, resultLength, status);
}

std::int32_t APS5_VABI unum_formatDouble_nid_postfix(const UNumberFormat* fmt, double number, char16_t* result,
                                                     std::int32_t resultLength, UFieldPosition* position,
                                                     std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if (!fmt || (result == nullptr && resultLength != 0) || resultLength < 0) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const FormattedOutput formatted = FormatDoubleValue(number, it->second);
    if (!WriteFieldPosition(position, formatted)) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    return WriteU16Output(formatted.text, result, resultLength, status);
}

std::int32_t APS5_VABI unum_formatDoubleForFields_nid_postfix(const UNumberFormat* fmt, double number, char16_t* result,
                                                              std::int32_t resultLength, UFieldPositionIterator* fpositer,
                                                              std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if ((result == nullptr ? resultLength != 0 : resultLength < 0) || !fmt) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const FormattedOutput formatted = FormatDoubleValue(number, it->second);
    PopulateFieldPositionIterator(fpositer, formatted, status);
    if (*status > 0) return -1;
    return WriteU16Output(formatted.text, result, resultLength, status);
}

std::int32_t APS5_VABI unum_getSymbol_nid_postfix(const UNumberFormat* fmt, std::int32_t symbol, char16_t* buffer,
                                                  std::int32_t size, std::int32_t* status) {
    if (status == nullptr) return 0;
    if (Icu::Failure(status)) return 0;
    if (fmt == nullptr || symbol < 0 || symbol >= FormatSymbolCount || (buffer == nullptr && size != 0) || size < 0) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    const std::int32_t len = WriteU16Output(it->second->symbols[symbol], buffer, size, status);
    return len < 0 ? 0 : len;
}

UNumberFormat* APS5_VABI unum_open_nid_postfix(std::int32_t style, const char16_t* pattern, std::int32_t patternLength,
                                               const char* locale, UParseError*, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if (style < 0 || style >= FormatStyleCount) {
        *status = Icu::UnsupportedError;
        return nullptr;
    }
    if (patternLength < -1) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }

    const std::string localeStr = normalizeLocale(locale);
    try {
        auto fmt = std::make_unique<UNumberFormatImpl>(style, localeStr);
        if (pattern != nullptr && (style == StylePatternDecimal || patternLength != 0)) {
            std::u16string patStr = patternLength == -1 ? std::u16string(pattern)
                                                        : std::u16string(pattern, static_cast<std::size_t>(patternLength));
            fmt->applyPattern(patStr);
        }
        UNumberFormatImpl* raw = fmt.release();
        const std::lock_guard lock(formatMutex);
        formats[reinterpret_cast<std::uintptr_t>(raw)] = raw;
        return reinterpret_cast<UNumberFormat*>(raw);
    } catch (const std::bad_alloc&) {
        *status = U_MEMORY_ALLOCATION_ERROR;
        return nullptr;
    }
}

std::int32_t APS5_VABI unum_getTextAttribute_nid_postfix(const UNumberFormat* fmt, std::int32_t tag, char16_t* result,
                                                         std::int32_t resultLength, std::int32_t* status) {
    if (Icu::Failure(status)) return 0;
    if (!fmt || (result == nullptr && resultLength != 0) || resultLength < 0) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    const auto* impl = it->second;
    const std::u16string* attrValue = nullptr;
    switch (tag) {
        case TextPositivePrefix: attrValue = &impl->positivePrefix; break;
        case TextPositiveSuffix: attrValue = &impl->positiveSuffix; break;
        case TextNegativePrefix: attrValue = &impl->negativePrefix; break;
        case TextNegativeSuffix: attrValue = &impl->negativeSuffix; break;
        case TextPaddingCharacter: attrValue = &impl->paddingCharacter; break;
        case TextCurrencyCode: attrValue = &impl->currencyCode; break;
        default:
            *status = Icu::UnsupportedError;
            return 0;
    }

    const std::int32_t len = WriteU16Output(*attrValue, result, resultLength, status);
    return len < 0 ? 0 : len;
}

void APS5_VABI unum_setAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t attr, std::int32_t newValue) {
    if (!fmt) return;

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) return;

    auto* impl = it->second;
    switch (attr) {
        case AttrParseIntOnly: impl->parseIntOnly = (newValue != 0); break;
        case AttrGroupingUsed: impl->groupingUsed = (newValue != 0); break;
        case AttrDecimalAlwaysShown: impl->decimalAlwaysShown = (newValue != 0); break;
        case AttrMaxIntegerDigits: impl->maxIntDigits = std::max<std::int32_t>(newValue, 0); break;
        case AttrMinIntegerDigits: impl->minIntDigits = std::max<std::int32_t>(newValue, 0); break;
        case AttrIntegerDigits:
            impl->minIntDigits = std::max<std::int32_t>(newValue, 0);
            impl->maxIntDigits = std::max<std::int32_t>(newValue, 0);
            break;
        case AttrMaxFractionDigits: impl->maxFracDigits = std::max<std::int32_t>(newValue, 0); break;
        case AttrMinFractionDigits: impl->minFracDigits = std::max<std::int32_t>(newValue, 0); break;
        case AttrFractionDigits:
            impl->minFracDigits = std::max<std::int32_t>(newValue, 0);
            impl->maxFracDigits = std::max<std::int32_t>(newValue, 0);
            break;
        case AttrMultiplier: impl->multiplier = newValue; break;
        case AttrGroupingSize: impl->groupingSize = std::max<std::int32_t>(newValue, 0); break;
        case AttrRoundingMode: impl->roundingMode = newValue; break;
        case AttrMinimumGroupingDigits: impl->minGroupingDigits = std::max<std::int32_t>(newValue, 1); break;
        default: break;
    }
}

void APS5_VABI unum_setTextAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t tag, const char16_t* newValue,
                                                 std::int32_t newValueLength, std::int32_t* status) {
    if (!status || *status > 0) return;
    if (!fmt || newValueLength < -1) {
        *status = Icu::IllegalArgument;
        return;
    }

    std::u16string value;
    if (newValue) {
        if (newValueLength == -1) {
            value = newValue;
        } else if (newValueLength > 0) {
            value.assign(newValue, static_cast<std::size_t>(newValueLength));
        }
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return;
    }

    auto* impl = it->second;
    switch (tag) {
        case TextPositivePrefix: impl->positivePrefix = value; break;
        case TextPositiveSuffix: impl->positiveSuffix = value; break;
        case TextNegativePrefix: impl->negativePrefix = value; break;
        case TextNegativeSuffix: impl->negativeSuffix = value; break;
        case TextPaddingCharacter: impl->paddingCharacter = value; break;
        case TextCurrencyCode: impl->currencyCode = value; break;
        default:
            *status = Icu::UnsupportedError;
            break;
    }
}

}
