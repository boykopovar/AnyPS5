#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <stdexcept>

namespace {

bool Failure(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    const int savedErrno = errno;
    std::int32_t value = 0;
    const bool ok = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(caller) + ": unreadable status");
    return value > 0;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(caller) + ": unwritable status");
}

}

extern "C" {

void APS5_VABI ureldatefmt_close_nid_postfix(URelativeDateTimeFormatter* reldatefmt) {
    if (!reldatefmt) {
        return;
    }
    Icu::RelativeDateTimeFormatterClose(reldatefmt);
}

std::int32_t APS5_VABI ureldatefmt_format_nid_postfix(const URelativeDateTimeFormatter* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if (!reldatefmt || (result == nullptr ? resultCapacity != 0 : resultCapacity < 0)) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    return Icu::RelativeDateTimeFormatterFormat(reldatefmt, offset, unit, result, resultCapacity, status);
}

std::int32_t APS5_VABI ureldatefmt_formatNumeric_nid_postfix(const URelativeDateTimeFormatter* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if (!reldatefmt || (result == nullptr ? resultCapacity != 0 : resultCapacity < 0)) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    return Icu::RelativeDateTimeFormatterFormatNumeric(reldatefmt, offset, unit, result, resultCapacity, status);
}

URelativeDateTimeFormatter* APS5_VABI ureldatefmt_open_nid_postfix(const char* locale, UNumberFormat* nfToAdopt, std::int32_t width, std::int32_t capitalizationContext, std::int32_t* status) {
    if (Failure(status, __func__)) return nullptr;
    return static_cast<URelativeDateTimeFormatter*>(Icu::RelativeDateTimeFormatterOpen(locale, nfToAdopt, width, capitalizationContext, status));
}

}
