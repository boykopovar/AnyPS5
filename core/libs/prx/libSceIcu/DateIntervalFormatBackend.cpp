#include "prx/libSceIcu/DateIntervalFormatBackend.hpp"
#include "unicode/ucal.h"
#include "unicode/udateintervalformat.h"
#include "unicode/uloc.h"
#include <cstdint>

namespace Icu::DateIntervalFormatBackend {

bool UseDefaultLocale(const char* locale) {
    UErrorCode status = U_ZERO_ERROR;
    uloc_setDefault(locale, &status);
    return U_SUCCESS(status);
}

void* Open(const char* locale, const char16_t* skeleton, std::int32_t skeletonLength, const char16_t* tzID,
           std::int32_t tzIDLength, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    void* formatter = udtitvfmt_open(locale, skeleton, skeletonLength, tzID, tzIDLength, &local);
    *status = static_cast<std::int32_t>(local);
    return formatter;
}

void Close(void* formatter) {
    udtitvfmt_close(static_cast<UDateIntervalFormat*>(formatter));
}

void* OpenResult(std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    void* result = udtitvfmt_openResult(&local);
    *status = static_cast<std::int32_t>(local);
    return result;
}

void CloseResult(void* result) {
    udtitvfmt_closeResult(static_cast<UFormattedDateInterval*>(result));
}

const void* ResultAsValue(const void* result, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const void* value = udtitvfmt_resultAsValue(static_cast<const UFormattedDateInterval*>(result), &local);
    *status = static_cast<std::int32_t>(local);
    return value;
}

void FormatToResult(const void* formatter, double fromDate, double toDate, void* result, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    udtitvfmt_formatToResult(static_cast<const UDateIntervalFormat*>(formatter), fromDate, toDate,
                             static_cast<UFormattedDateInterval*>(result), &local);
    *status = static_cast<std::int32_t>(local);
}

void FormatCalendarToResult(const void* formatter, void* fromCalendar, void* toCalendar, void* result,
                            std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    udtitvfmt_formatCalendarToResult(static_cast<const UDateIntervalFormat*>(formatter),
                                     static_cast<UCalendar*>(fromCalendar), static_cast<UCalendar*>(toCalendar),
                                     static_cast<UFormattedDateInterval*>(result), &local);
    *status = static_cast<std::int32_t>(local);
}

}
