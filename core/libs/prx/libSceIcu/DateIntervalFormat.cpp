#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdint>

extern "C" {

void APS5_VABI udtitvfmt_close_nid_postfix(UDateIntervalFormat* formatter) {
    if (!formatter) return;
    Icu::DateIntervalClose(formatter);
}

void APS5_VABI udtitvfmt_closeResult_nid_postfix(UFormattedDateInterval* result) {
    if (!result) return;
    Icu::DateIntervalCloseResult(result);
}

void APS5_VABI udtitvfmt_formatCalendarToResult_nid_postfix(const UDateIntervalFormat* formatter, UCalendar* fromCalendar, UCalendar* toCalendar, UFormattedDateInterval* result, std::int32_t* status) {
    if (Icu::Failure(status)) return;
    if (!formatter || !fromCalendar || !toCalendar || !result) {
        *status = Icu::IllegalArgument;
        return;
    }
    Icu::DateIntervalFormatCalendarToResult(formatter, fromCalendar, toCalendar, result, status);
}

void APS5_VABI udtitvfmt_formatToResult_nid_postfix(const UDateIntervalFormat* formatter, double fromDate, double toDate, UFormattedDateInterval* result, std::int32_t* status) {
    if (Icu::Failure(status)) return;
    if (!formatter || !result) {
        *status = Icu::IllegalArgument;
        return;
    }
    Icu::DateIntervalFormatToResult(formatter, fromDate, toDate, result, status);
}

UDateIntervalFormat* APS5_VABI udtitvfmt_open_nid_postfix(const char* locale, const char16_t* skeleton, std::int32_t skeletonLength, const char16_t* tzID, std::int32_t tzIDLength, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if ((!skeleton ? skeletonLength != 0 : skeletonLength < -1) || (!tzID ? tzIDLength != 0 : tzIDLength < -1)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    return static_cast<UDateIntervalFormat*>(Icu::DateIntervalOpen(locale, skeleton, skeletonLength, tzID, tzIDLength, status));
}

UFormattedDateInterval* APS5_VABI udtitvfmt_openResult_nid_postfix(std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return static_cast<UFormattedDateInterval*>(Icu::DateIntervalOpenResult(status));
}

const UFormattedValue* APS5_VABI udtitvfmt_resultAsValue_nid_postfix(const UFormattedDateInterval* result, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if (!result) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    return static_cast<const UFormattedValue*>(Icu::DateIntervalResultAsValue(result, status));
}

}
