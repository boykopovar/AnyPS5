#include "prx/libSceIcu/CurrencyRegistry.hpp"
#include "prx/libSceIcu/RelativeDateTimeFormatterBackend.hpp"
#include "unicode/brkiter.h"
#include "unicode/locid.h"
#include "unicode/udisplaycontext.h"
#include "unicode/ureldatefmt.h"
#include <cstdint>
#include <memory>

namespace Icu::RelativeDateTimeFormatterBackend {

void* Open(const char* locale, void* nfToAdopt, std::int32_t width, std::int32_t capitalizationContext,
           std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const auto registrations = Icu::KeepCurrencyRegistrations();
    URelativeDateTimeFormatter* fmt = ureldatefmt_open(
        locale, static_cast<UNumberFormat*>(nfToAdopt), static_cast<UDateRelativeDateTimeFormatterStyle>(width),
        static_cast<UDisplayContext>(capitalizationContext), &local);
    *status = static_cast<std::int32_t>(local);
    return fmt;
}

bool AdoptsNumberFormat(const char* locale, std::int32_t width, std::int32_t capitalizationContext) {
    if (width < 0 || width >= UDAT_STYLE_COUNT) return false;
    if ((capitalizationContext >> 8) != UDISPCTX_TYPE_CAPITALIZATION) return false;
    if (capitalizationContext != UDISPCTX_CAPITALIZATION_FOR_BEGINNING_OF_SENTENCE) return true;
    UErrorCode status = U_ZERO_ERROR;
    const std::unique_ptr<icu::BreakIterator> sentences(
        icu::BreakIterator::createSentenceInstance(icu::Locale(locale), status));
    return U_SUCCESS(status);
}

void Close(void* formatter) {
    ureldatefmt_close(static_cast<URelativeDateTimeFormatter*>(formatter));
}

std::int32_t Format(const void* formatter, double offset, std::int32_t unit, char16_t* result,
                    std::int32_t resultCapacity, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t len = ureldatefmt_format(
        static_cast<const URelativeDateTimeFormatter*>(formatter), offset, static_cast<URelativeDateTimeUnit>(unit),
        result, resultCapacity, &local);
    *status = static_cast<std::int32_t>(local);
    return len;
}

std::int32_t FormatNumeric(const void* formatter, double offset, std::int32_t unit, char16_t* result,
                           std::int32_t resultCapacity, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t len = ureldatefmt_formatNumeric(
        static_cast<const URelativeDateTimeFormatter*>(formatter), offset, static_cast<URelativeDateTimeUnit>(unit),
        result, resultCapacity, &local);
    *status = static_cast<std::int32_t>(local);
    return len;
}

}
