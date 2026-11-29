#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "unicode/ubrk.h"
#include <cstdint>

namespace {

bool ValidBreakType(std::int32_t type) {
    return type >= static_cast<std::int32_t>(UBRK_CHARACTER) &&
           type < static_cast<std::int32_t>(UBRK_COUNT);
}

UBreakIterator* OpenBreakIterator(std::int32_t type, const char* locale,
                                  const char16_t* text, std::int32_t textLength,
                                  std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if (!ValidBreakType(type) || (text == nullptr && textLength > 0) || textLength < -1) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }

    const char* resolvedLocale = locale ? locale : Icu::DefaultLocaleName();
    auto icuStatus = static_cast<UErrorCode>(*status);
    UBreakIterator* iterator = ubrk_open(
        static_cast<UBreakIteratorType>(type),
        resolvedLocale,
        reinterpret_cast<const UChar*>(text),
        textLength,
        &icuStatus);
    *status = static_cast<std::int32_t>(icuStatus);
    return iterator;
}

void CloseBreakIterator(UBreakIterator* bi) {
    if (bi) ubrk_close(bi);
}

void SetBreakText(UBreakIterator* bi, const char16_t* text, std::int32_t textLength, std::int32_t* status) {
    if (Icu::Failure(status)) return;
    if (!bi || (text == nullptr && textLength > 0) || textLength < -1) {
        *status = Icu::IllegalArgument;
        return;
    }

    auto icuStatus = static_cast<UErrorCode>(*status);
    ubrk_setText(bi, reinterpret_cast<const UChar*>(text), textLength, &icuStatus);
    *status = static_cast<std::int32_t>(icuStatus);
}

void SetBreakUText(UBreakIterator* bi, UText* text, std::int32_t* status) {
    if (Icu::Failure(status)) return;
    if (!bi || !text) {
        *status = Icu::IllegalArgument;
        return;
    }

    auto icuStatus = static_cast<UErrorCode>(*status);
    ubrk_setUText(bi, text, &icuStatus);
    *status = static_cast<std::int32_t>(icuStatus);
}

std::int32_t CurrentBreak(const UBreakIterator* bi) {
    return bi ? ubrk_current(bi) : UBRK_DONE;
}

std::int32_t NextBreak(UBreakIterator* bi) {
    return bi ? ubrk_next(bi) : UBRK_DONE;
}

std::int32_t PreviousBreak(UBreakIterator* bi) {
    return bi ? ubrk_previous(bi) : UBRK_DONE;
}

std::int32_t FirstBreak(UBreakIterator* bi) {
    return bi ? ubrk_first(bi) : UBRK_DONE;
}

std::int32_t LastBreak(UBreakIterator* bi) {
    return bi ? ubrk_last(bi) : UBRK_DONE;
}

std::int32_t PrecedingBreak(UBreakIterator* bi, std::int32_t offset) {
    return bi ? ubrk_preceding(bi, offset) : UBRK_DONE;
}

std::int32_t FollowingBreak(UBreakIterator* bi, std::int32_t offset) {
    return bi ? ubrk_following(bi, offset) : UBRK_DONE;
}

const char* GetAvailableBreakLocale(std::int32_t index) {
    return ubrk_getAvailable(index);
}

std::int32_t CountAvailableBreakLocales() {
    return ubrk_countAvailable();
}

std::int8_t IsBreakBoundary(UBreakIterator* bi, std::int32_t offset) {
    return (bi && ubrk_isBoundary(bi, offset)) ? 1 : 0;
}

std::int32_t GetBreakRuleStatus(UBreakIterator* bi) {
    return bi ? ubrk_getRuleStatus(bi) : 0;
}

}

#undef ubrk_close
#undef ubrk_countAvailable
#undef ubrk_current
#undef ubrk_first
#undef ubrk_following
#undef ubrk_getAvailable
#undef ubrk_getRuleStatus
#undef ubrk_isBoundary
#undef ubrk_last
#undef ubrk_next
#undef ubrk_open
#undef ubrk_preceding
#undef ubrk_previous
#undef ubrk_setText
#undef ubrk_setUText


extern "C" {

void APS5_VABI ubrk_close(UBreakIterator* bi) {
    CloseBreakIterator(bi);
}

std::int32_t APS5_VABI ubrk_countAvailable() {
    return CountAvailableBreakLocales();
}

std::int32_t APS5_VABI ubrk_current(const UBreakIterator* bi) {
    return CurrentBreak(bi);
}

std::int32_t APS5_VABI ubrk_first(UBreakIterator* bi) {
    return FirstBreak(bi);
}

std::int32_t APS5_VABI ubrk_following(UBreakIterator* bi, std::int32_t offset) {
    return FollowingBreak(bi, offset);
}

const char* APS5_VABI ubrk_getAvailable(std::int32_t index) {
    return GetAvailableBreakLocale(index);
}

std::int32_t APS5_VABI ubrk_getRuleStatus(UBreakIterator* bi) {
    return GetBreakRuleStatus(bi);
}

std::int8_t APS5_VABI ubrk_isBoundary(UBreakIterator* bi, std::int32_t offset) {
    return IsBreakBoundary(bi, offset);
}

std::int32_t APS5_VABI ubrk_last(UBreakIterator* bi) {
    return LastBreak(bi);
}

std::int32_t APS5_VABI ubrk_next(UBreakIterator* bi) {
    return NextBreak(bi);
}

UBreakIterator* APS5_VABI ubrk_open(std::int32_t type, const char* locale,
                                  const char16_t* text, std::int32_t textLength,
                                  std::int32_t* status) {
    return OpenBreakIterator(type, locale, text, textLength, status);
}

std::int32_t APS5_VABI ubrk_preceding(UBreakIterator* bi, std::int32_t offset) {
    return PrecedingBreak(bi, offset);
}

std::int32_t APS5_VABI ubrk_previous(UBreakIterator* bi) {
    return PreviousBreak(bi);
}

void APS5_VABI ubrk_setText(UBreakIterator* bi, const char16_t* text, std::int32_t textLength, std::int32_t* status) {
    SetBreakText(bi, text, textLength, status);
}

void APS5_VABI ubrk_setUText(UBreakIterator* bi, UText* text, std::int32_t* status) {
    SetBreakUText(bi, text, status);
}

}
