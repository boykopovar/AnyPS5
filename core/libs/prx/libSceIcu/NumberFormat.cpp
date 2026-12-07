#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "unicode/fpositer.h"
#include "unicode/ufieldpositer.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>

namespace {

constexpr std::int32_t FormatSymbolCount = 28;
constexpr std::int32_t FormatStyleCount = 17;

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
          roundingMode(0), minGroupingDigits(1) {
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
        symbols[8] = u"‰";
        symbols[9] = u"∞";
        symbols[10] = u"NaN";
        symbols[11] = u"+";
        symbols[12] = u"$";
        symbols[13] = u"USD";
        symbols[14] = u".";
        symbols[15] = u"×";
        for (int i = 16; i < 26; ++i) {
            symbols[i] = std::u16string(1, static_cast<char16_t>('0' + i - 16));
        }
        symbols[26] = u"¤";
        symbols[27] = u"¤¤";
    }

    void initializeForStyle() {
        if (style == 2 || style == 7 || style == 12 || style == 13 || style == 16) {
            maxFracDigits = 2;
            minFracDigits = 2;
        } else if (style == 3) {
            multiplier = 100;
            maxFracDigits = 0;
        } else if (style == 4) {
            maxFracDigits = 20;
        }
    }

    UNumberFormatImpl* clone() const {
        try {
            auto* copy = new UNumberFormatImpl(*this);
            return copy;
        } catch (const std::bad_alloc&) {
            return nullptr;
        }
    }
};

std::mutex formatMutex;
std::unordered_map<std::uintptr_t, UNumberFormatImpl*> formats;

std::string getDefaultLocale() {
    return "en_US";
}

std::string normalizeLocale(const char* locale) {
    if (!locale || !*locale) {
        return getDefaultLocale();
    }
    return std::string(locale);
}

std::u16string formatNumber(double number, const UNumberFormatImpl* fmt) {
    if (std::isnan(number)) {
        return fmt->symbols[10];
    }
    if (std::isinf(number)) {
        std::u16string result;
        if (number < 0) {
            result = fmt->negativePrefix;
        } else {
            result = fmt->positivePrefix;
        }
        result += fmt->symbols[9];
        if (number < 0) {
            result += fmt->negativeSuffix;
        } else {
            result += fmt->positiveSuffix;
        }
        return result;
    }

    bool negative = number < 0;
    number = std::abs(number);
    number *= fmt->multiplier;

    std::int64_t intPart = static_cast<std::int64_t>(number);
    std::int64_t fracPart = static_cast<std::int64_t>((number - intPart + 0.0000001) * 1000000000LL);

    std::u16string intStr;
    if (intPart == 0) {
        intStr = u"0";
    } else {
        while (intPart > 0) {
            intStr = static_cast<char16_t>('0' + intPart % 10) + intStr;
            intPart /= 10;
        }
    }

    while (static_cast<std::int32_t>(intStr.length()) < fmt->minIntDigits) {
        intStr = u"0" + intStr;
    }

    std::u16string result;
    if (negative) {
        result = fmt->negativePrefix;
    } else {
        result = fmt->positivePrefix;
    }

    if (fmt->groupingUsed && intStr.length() > fmt->groupingSize) {
        std::u16string grouped;
        std::int32_t pos = 0;
        for (std::int32_t i = intStr.length() - 1; i >= 0; --i, ++pos) {
            if (pos > 0 && pos % fmt->groupingSize == 0) {
                grouped = fmt->symbols[1] + grouped;
            }
            grouped = intStr[i] + grouped;
        }
        result += grouped;
    } else {
        result += intStr;
    }

    if (fmt->minFracDigits > 0 || fmt->maxFracDigits > 0 || fmt->decimalAlwaysShown) {
        result += fmt->symbols[0];

        std::u16string fracStr;
        std::int32_t targetDigits = std::max(fmt->minFracDigits,
            std::min(fmt->maxFracDigits, static_cast<std::int32_t>(9)));

        for (int i = 0; i < targetDigits; ++i) {
            fracPart = (fracPart * 10) / 1000000000LL;
            if (fracPart == 0 && i >= fmt->minFracDigits) break;
            fracStr += static_cast<char16_t>('0' + (fracPart % 10));
            fracPart = (fracPart % 1000000000LL);
        }

        result += fracStr;
    }

    if (negative) {
        result += fmt->negativeSuffix;
    } else {
        result += fmt->positiveSuffix;
    }

    return result;
}

std::u16string formatDecimal(const char* number, std::int32_t length, const UNumberFormatImpl* fmt) {
    if (!number) {
        return fmt->symbols[10];
    }

    std::string numStr;
    if (length == -1) {
        numStr = number;
    } else {
        numStr.assign(number, length);
    }

    bool negative = !numStr.empty() && numStr[0] == '-';
    std::size_t dotPos = numStr.find('.');

    std::u16string result;
    if (negative) {
        result = fmt->negativePrefix;
    } else {
        result = fmt->positivePrefix;
    }

    std::string intPart;
    std::string fracPart;

    if (dotPos == std::string::npos) {
        intPart = negative ? numStr.substr(1) : numStr;
    } else {
        intPart = negative ? numStr.substr(1, dotPos - 1) : numStr.substr(0, dotPos);
        fracPart = numStr.substr(dotPos + 1);
    }

    while (intPart.length() > 1 && intPart[0] == '0') {
        intPart.erase(0, 1);
    }

    if (intPart.empty()) intPart = "0";

    std::u16string intUStr;
    for (char c : intPart) {
        intUStr += static_cast<char16_t>(c);
    }

    while (static_cast<std::int32_t>(intUStr.length()) < fmt->minIntDigits) {
        intUStr = u"0" + intUStr;
    }

    if (fmt->groupingUsed && intUStr.length() > static_cast<std::size_t>(fmt->groupingSize)) {
        std::u16string grouped;
        std::int32_t pos = 0;
        for (std::int32_t i = intUStr.length() - 1; i >= 0; --i, ++pos) {
            if (pos > 0 && pos % fmt->groupingSize == 0) {
                grouped = fmt->symbols[1] + grouped;
            }
            grouped = intUStr[i] + grouped;
        }
        result += grouped;
    } else {
        result += intUStr;
    }

    if (!fracPart.empty() || fmt->decimalAlwaysShown || fmt->minFracDigits > 0) {
        result += fmt->symbols[0];

        std::u16string fracUStr;
        for (std::size_t i = 0; i < static_cast<std::size_t>(fmt->maxFracDigits) && i < fracPart.length(); ++i) {
            fracUStr += static_cast<char16_t>(fracPart[i]);
        }

        while (static_cast<std::int32_t>(fracUStr.length()) < fmt->minFracDigits) {
            fracUStr += u"0";
        }

        result += fracUStr;
    }

    if (negative) {
        result += fmt->negativeSuffix;
    } else {
        result += fmt->positiveSuffix;
    }

    return result;
}

void WriteStatus(std::int32_t* destination, std::int32_t previous, std::int32_t value) {
    if (value != previous && destination && !GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) {
        NotImplemented_nid_no_patch("unum: GuestCopyOut failed");
    }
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

    std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(copy);
    formats[addr] = copy;
    return reinterpret_cast<UNumberFormat*>(copy);
}

void APS5_VABI unum_close_nid_postfix(UNumberFormat* fmt) {
    if (!fmt) {
        return;
    }

    const std::lock_guard lock(formatMutex);
    std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(fmt);
    auto it = formats.find(addr);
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
    if ((result == nullptr && resultLength != 0) || resultLength < 0) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    if (!fmt || !number) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    auto formatted = formatDecimal(number, length, it->second);
    std::int32_t totalLength = formatted.length();

    if (position) {
        const GuestArena::HostWrite posAccess(position, sizeof(*position));
        if (!posAccess.Open() || !GuestWritable_nid_no_patch(position, sizeof(*position))) {
            *status = Icu::IllegalArgument;
            return -1;
        }
    }

    if (result) {
        std::int32_t copyLength = std::min(static_cast<std::int32_t>(formatted.length()), resultLength);
        if (!GuestCopyOut_nid_no_patch(result, formatted.data(), copyLength * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return -1;
        }
    }

    Icu::Terminate(result, resultLength, totalLength, status);
    return totalLength;
}

std::int32_t APS5_VABI unum_formatDouble_nid_postfix(const UNumberFormat* fmt, double number, char16_t* result,
                                                     std::int32_t resultLength, UFieldPosition* position,
                                                     std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if (!fmt || !result || resultLength < 0) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    auto formatted = formatNumber(number, it->second);
    std::int32_t totalLength = formatted.length();

    if (position) {
        const GuestArena::HostWrite posAccess(position, sizeof(*position));
        if (!posAccess.Open() || !GuestWritable_nid_no_patch(position, sizeof(*position))) {
            *status = Icu::IllegalArgument;
            return -1;
        }
    }

    std::int32_t copyLength = std::min(static_cast<std::int32_t>(formatted.length()), resultLength);
    if (!GuestCopyOut_nid_no_patch(result, formatted.data(), copyLength * sizeof(char16_t))) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    Icu::Terminate(result, resultLength, totalLength, status);
    return totalLength;
}

std::int32_t APS5_VABI unum_formatDoubleForFields_nid_postfix(const UNumberFormat* fmt, double number, char16_t* result,
                                                              std::int32_t resultLength, UFieldPositionIterator* fpositer,
                                                              std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if (result == nullptr ? resultLength != 0 : resultLength < 0) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    if (!fmt) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return -1;
    }

    auto formatted = formatNumber(number, it->second);
    std::int32_t totalLength = formatted.length();

    if (result) {
        std::int32_t copyLength = std::min(static_cast<std::int32_t>(formatted.length()), resultLength);
        if (!GuestCopyOut_nid_no_patch(result, formatted.data(), copyLength * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return -1;
        }
    }

    Icu::Terminate(result, resultLength, totalLength, status);
    return totalLength;
}

std::int32_t APS5_VABI unum_getSymbol_nid_postfix(const UNumberFormat* fmt, std::int32_t symbol, char16_t* buffer,
                                                  std::int32_t size, std::int32_t* status) {
    if (status == nullptr) return 0;
    if (Icu::Failure(status)) return 0;
    if (fmt == nullptr || symbol < 0 || symbol >= FormatSymbolCount) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) {
        *status = Icu::IllegalArgument;
        return 0;
    }

    const auto& sym = it->second->symbols[symbol];
    std::int32_t totalLength = sym.length();

    if (buffer && size > 0) {
        const GuestArena::HostWrite bufAccess(buffer, size * sizeof(char16_t));
        if (!bufAccess.Open() || !GuestWritable_nid_no_patch(buffer, size * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return 0;
        }

        std::int32_t copyLength = std::min(static_cast<std::int32_t>(sym.length()), size);
        if (!GuestCopyOut_nid_no_patch(buffer, sym.data(), copyLength * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return 0;
        }

        Icu::Terminate(buffer, size, totalLength, status);
    }

    return totalLength;
}

UNumberFormat* APS5_VABI unum_open_nid_postfix(std::int32_t style, const char16_t* pattern, std::int32_t patternLength,
                                               const char* locale, UParseError* parseError, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if (style < 0 || style >= FormatStyleCount) {
        *status = Icu::UnsupportedError;
        return nullptr;
    }

    std::string localeStr = normalizeLocale(locale);

    try {
        auto* fmt = new UNumberFormatImpl(style, localeStr);
        const std::lock_guard lock(formatMutex);
        std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(fmt);
        formats[addr] = fmt;
        return reinterpret_cast<UNumberFormat*>(fmt);
    } catch (const std::bad_alloc&) {
        *status = U_MEMORY_ALLOCATION_ERROR;
        return nullptr;
    }
}

std::int32_t APS5_VABI unum_getTextAttribute_nid_postfix(const UNumberFormat* fmt, std::int32_t tag, char16_t* result,
                                                         std::int32_t resultLength, std::int32_t* status) {
    if (Icu::Failure(status)) return 0;
    if (!fmt) {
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
        case 0: attrValue = &impl->positivePrefix; break;
        case 1: attrValue = &impl->positiveSuffix; break;
        case 2: attrValue = &impl->negativePrefix; break;
        case 3: attrValue = &impl->negativeSuffix; break;
        case 4: attrValue = &impl->paddingCharacter; break;
        case 5: attrValue = &impl->currencyCode; break;
        default:
            *status = Icu::UnsupportedError;
            return 0;
    }

    std::int32_t totalLength = attrValue->length();

    if (result && resultLength > 0) {
        const GuestArena::HostWrite resultAccess(result, resultLength * sizeof(char16_t));
        if (!resultAccess.Open() || !GuestWritable_nid_no_patch(result, resultLength * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return 0;
        }

        std::int32_t copyLength = std::min(static_cast<std::int32_t>(attrValue->length()), resultLength);
        if (!GuestCopyOut_nid_no_patch(result, attrValue->data(), copyLength * sizeof(char16_t))) {
            *status = Icu::IllegalArgument;
            return 0;
        }

        Icu::Terminate(result, resultLength, totalLength, status);
    }

    return totalLength;
}

void APS5_VABI unum_setAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t attr, std::int32_t newValue) {
    if (!fmt) return;

    const std::lock_guard lock(formatMutex);
    auto it = formats.find(reinterpret_cast<std::uintptr_t>(fmt));
    if (it == formats.end()) return;

    auto* impl = it->second;

    switch (attr) {
        case 0: impl->parseIntOnly = (newValue != 0); break;
        case 1: impl->groupingUsed = (newValue != 0); break;
        case 2: impl->decimalAlwaysShown = (newValue != 0); break;
        case 3: impl->maxIntDigits = newValue; break;
        case 4: impl->minIntDigits = newValue; break;
        case 5: impl->maxFracDigits = newValue; break;
        case 6: impl->minFracDigits = newValue; break;
        case 10: impl->groupingSize = newValue; break;
        case 20: impl->multiplier = newValue; break;
        case 22: impl->minGroupingDigits = newValue; break;
        default: break;
    }
}

void APS5_VABI unum_setTextAttribute_nid_postfix(UNumberFormat* fmt, std::int32_t tag, const char16_t* newValue,
                                                 std::int32_t newValueLength, std::int32_t* status) {
    if (!fmt || !status) return;
    if (*status > 0) return;

    std::u16string value;
    if (newValue) {
        if (newValueLength == -1) {
            value = newValue;
        } else if (newValueLength > 0) {
            value.assign(newValue, newValueLength);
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
        case 0: impl->positivePrefix = value; break;
        case 1: impl->positiveSuffix = value; break;
        case 2: impl->negativePrefix = value; break;
        case 3: impl->negativeSuffix = value; break;
        case 4: impl->paddingCharacter = value; break;
        case 5: impl->currencyCode = value; break;
        default:
            *status = Icu::UnsupportedError;
            break;
    }
}

}
