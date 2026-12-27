#include "prx/libSceIcu/CurrencyRegistry.hpp"
#include "prx/libSceIcu/NumberFormatBackend.hpp"
#include "unicode/decimfmt.h"
#include "unicode/numfmt.h"
#include "unicode/rbnf.h"
#include "unicode/unum.h"
#include <cstdint>
#include <cstring>

namespace Icu::NumberFormatBackend {

static_assert(sizeof(ParseErrorData) == sizeof(UParseError));
static_assert(sizeof(FieldPositionData) == sizeof(UFieldPosition));

void* Open(std::int32_t style, const char16_t* pattern, std::int32_t patternLength, const char* locale,
           ParseErrorData* parseError, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    UParseError hostParseError{};
    UParseError* parseErrorPtr = nullptr;
    if (parseError) {
        std::memcpy(&hostParseError, parseError, sizeof(hostParseError));
        parseErrorPtr = &hostParseError;
    }
    const auto registrations = Icu::KeepCurrencyRegistrations();
    UNumberFormat* fmt = unum_open(static_cast<UNumberFormatStyle>(style), pattern, patternLength, locale,
                                   parseErrorPtr, &local);
    if (fmt) {
        const auto* nf = reinterpret_cast<const icu::NumberFormat*>(fmt);
        if (!dynamic_cast<const icu::DecimalFormat*>(nf) && !dynamic_cast<const icu::RuleBasedNumberFormat*>(nf)) {
            unum_close(fmt);
            fmt = nullptr;
            local = U_UNSUPPORTED_ERROR;
        }
    }
    if (parseError) {
        std::memcpy(parseError, &hostParseError, sizeof(hostParseError));
    }
    *status = static_cast<std::int32_t>(local);
    return fmt;
}

void Close(void* fmt) {
    unum_close(static_cast<UNumberFormat*>(fmt));
}

void* Clone(const void* fmt, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const auto registrations = Icu::KeepCurrencyRegistrations();
    UNumberFormat* cloned = unum_clone(static_cast<const UNumberFormat*>(fmt), &local);
    *status = static_cast<std::int32_t>(local);
    return cloned;
}

std::int32_t FormatDouble(const void* fmt, double number, char16_t* result, std::int32_t resultLength,
                          FieldPositionData* position, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    UFieldPosition hostPos{};
    UFieldPosition* posPtr = nullptr;
    if (position) {
        std::memcpy(&hostPos, position, sizeof(hostPos));
        posPtr = &hostPos;
    }
    const std::int32_t len = unum_formatDouble(static_cast<const UNumberFormat*>(fmt), number, result, resultLength,
                                               posPtr, &local);
    if (position) {
        std::memcpy(position, &hostPos, sizeof(hostPos));
    }
    *status = static_cast<std::int32_t>(local);
    return len;
}

std::int32_t FormatDoubleForFields(const void* fmt, double number, char16_t* result, std::int32_t resultLength,
                                   void* fpositer, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t len = unum_formatDoubleForFields(
        static_cast<const UNumberFormat*>(fmt), number, result, resultLength,
        static_cast<UFieldPositionIterator*>(fpositer), &local);
    *status = static_cast<std::int32_t>(local);
    return len;
}

std::int32_t FormatDecimal(const void* fmt, const char* number, std::int32_t length, char16_t* result,
                           std::int32_t resultLength, FieldPositionData* position, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    UFieldPosition hostPos{};
    UFieldPosition* posPtr = nullptr;
    if (position) {
        std::memcpy(&hostPos, position, sizeof(hostPos));
        posPtr = &hostPos;
    }
    const auto registrations = Icu::KeepCurrencyRegistrations();
    const std::int32_t len = unum_formatDecimal(static_cast<const UNumberFormat*>(fmt), number, length, result,
                                                resultLength, posPtr, &local);
    if (position) {
        std::memcpy(position, &hostPos, sizeof(hostPos));
    }
    *status = static_cast<std::int32_t>(local);
    return len;
}

std::int32_t GetSymbol(const void* fmt, std::int32_t symbol, char16_t* buffer, std::int32_t size,
                       std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t len = unum_getSymbol(static_cast<const UNumberFormat*>(fmt),
                                            static_cast<UNumberFormatSymbol>(symbol), buffer, size, &local);
    *status = static_cast<std::int32_t>(local);
    return len;
}

std::int32_t GetTextAttribute(const void* fmt, std::int32_t tag, char16_t* result, std::int32_t resultLength,
                              std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t len = unum_getTextAttribute(static_cast<const UNumberFormat*>(fmt),
                                                   static_cast<UNumberFormatTextAttribute>(tag), result, resultLength,
                                                   &local);
    *status = static_cast<std::int32_t>(local);
    return len;
}

void SetAttribute(void* fmt, std::int32_t attr, std::int32_t newValue) {
    const auto registrations = Icu::KeepCurrencyRegistrations();
    unum_setAttribute(static_cast<UNumberFormat*>(fmt), static_cast<UNumberFormatAttribute>(attr), newValue);
}

void SetTextAttribute(void* fmt, std::int32_t tag, const char16_t* newValue, std::int32_t newValueLength,
                      std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const auto registrations = Icu::KeepCurrencyRegistrations();
    unum_setTextAttribute(static_cast<UNumberFormat*>(fmt), static_cast<UNumberFormatTextAttribute>(tag),
                          newValue, newValueLength, &local);
    *status = static_cast<std::int32_t>(local);
}

}
