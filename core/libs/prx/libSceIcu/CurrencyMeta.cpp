#include "prx/libSceIcu/CurrencyMeta.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "unicode/ucurr.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>

namespace {

using Code = std::array<char16_t, 5>;

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    const int savedErrno = errno;
    std::int32_t value = 0;
    const bool ok = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

char16_t ReadUnit(const char16_t* source, std::size_t index, const char* caller) {
    const int savedErrno = errno;
    char16_t unit = 0;
    const bool ok = GuestCopyIn_nid_no_patch(&unit, source + index, sizeof(unit));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
    return unit;
}

const char16_t* ReadCode(const char16_t* currency, Code& code, const char* caller) {
    if (!currency) return nullptr;
    code[0] = ReadUnit(currency, 0, caller);
    if (code[0]) {
        code[1] = ReadUnit(currency, 1, caller);
        code[2] = ReadUnit(currency, 2, caller);
    }
    return code.data();
}

std::int32_t FractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0;
    if (usage != UCURR_USAGE_STANDARD && usage != UCURR_USAGE_CASH) {
        WriteStatus(status, Icu::UnsupportedError, caller);
        return 0;
    }
    Code code{};
    const auto* local = ReadCode(currency, code, caller);
    auto result = static_cast<UErrorCode>(incoming);
    const int savedErrno = errno;
    const auto digits = ucurr_getDefaultFractionDigitsForUsage(local, usage == UCURR_USAGE_CASH ? UCURR_USAGE_CASH : UCURR_USAGE_STANDARD, &result);
    errno = savedErrno;
    WriteStatus(status, result, caller);
    return digits;
}

double RoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0.0;
    Code code{};
    const auto* local = ReadCode(currency, code, caller);
    auto result = static_cast<UErrorCode>(incoming);
    const bool supported = usage == UCURR_USAGE_STANDARD || usage == UCURR_USAGE_CASH;
    const int savedErrno = errno;
    auto increment = ucurr_getRoundingIncrementForUsage(local, usage == UCURR_USAGE_CASH ? UCURR_USAGE_CASH : UCURR_USAGE_STANDARD, &result);
    errno = savedErrno;
    if (!supported && U_SUCCESS(result)) {
        result = U_UNSUPPORTED_ERROR;
        increment = 0.0;
    }
    WriteStatus(status, result, caller);
    return increment;
}

}

extern "C" {

std::int32_t APS5_VABI ucurr_getDefaultFractionDigits_nid_postfix(const char16_t* currency, std::int32_t* status) {
    return FractionDigits(currency, UCURR_USAGE_STANDARD, status, __func__);
}

std::int32_t APS5_VABI ucurr_getDefaultFractionDigitsForUsage_nid_postfix(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return FractionDigits(currency, usage, status, __func__);
}

double APS5_VABI ucurr_getRoundingIncrement_nid_postfix(const char16_t* currency, std::int32_t* status) {
    return RoundingIncrement(currency, UCURR_USAGE_STANDARD, status, __func__);
}

double APS5_VABI ucurr_getRoundingIncrementForUsage_nid_postfix(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return RoundingIncrement(currency, usage, status, __func__);
}

std::int32_t APS5_VABI ucurr_getNumericCode_nid_postfix(const char16_t* currency) {
    if (!currency) return 0;
    Code code{};
    for (std::size_t index = 0; index < code.size() - 1; ++index) {
        code[index] = ReadUnit(currency, index, __func__);
        if (!code[index]) break;
    }
    const int savedErrno = errno;
    const auto numeric = ucurr_getNumericCode(code.data());
    errno = savedErrno;
    return numeric;
}

}
