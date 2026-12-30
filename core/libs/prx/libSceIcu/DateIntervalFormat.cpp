#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>

namespace {

bool Failure(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    const int savedErrno = errno;
    std::int32_t value = 0;
    const bool ok = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!ok) NotImplemented_nid_no_patch(caller);
    return value > 0;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) NotImplemented_nid_no_patch(caller);
}

} // namespace

extern "C" {

void APS5_VABI udtitvfmt_close_nid_postfix(UDateIntervalFormat* formatter) {
    if (!formatter) return;
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI udtitvfmt_closeResult_nid_postfix(UFormattedDateInterval* result) {
    if (!result) return;
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI udtitvfmt_formatCalendarToResult_nid_postfix(const UDateIntervalFormat*, UCalendar*, UCalendar*, UFormattedDateInterval* result, std::int32_t* status) {
    if (Failure(status, __func__)) return;
    if (!result) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return;
    }
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI udtitvfmt_formatToResult_nid_postfix(const UDateIntervalFormat*, double, double, UFormattedDateInterval* result, std::int32_t* status) {
    if (Failure(status, __func__)) return;
    if (!result) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return;
    }
    NotImplemented_nid_no_patch(__func__);
}

UDateIntervalFormat* APS5_VABI udtitvfmt_open_nid_postfix(const char*, const char16_t* skeleton, std::int32_t skeletonLength, const char16_t* tzID, std::int32_t tzIDLength, std::int32_t* status) {
    if (Failure(status, __func__)) return nullptr;
    if ((!skeleton ? skeletonLength != 0 : skeletonLength < -1) || (!tzID ? tzIDLength != 0 : tzIDLength < -1)) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    NotImplemented_nid_no_patch(__func__);
}

UFormattedDateInterval* APS5_VABI udtitvfmt_openResult_nid_postfix(std::int32_t* status) {
    if (Failure(status, __func__)) return nullptr;
    NotImplemented_nid_no_patch(__func__);
}

const UFormattedValue* APS5_VABI udtitvfmt_resultAsValue_nid_postfix(const UFormattedDateInterval* result, std::int32_t* status) {
    if (Failure(status, __func__)) return nullptr;
    if (!result) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    NotImplemented_nid_no_patch(__func__);
}

}
