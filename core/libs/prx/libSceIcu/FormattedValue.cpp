#include "prx/libSceIcu/ConstrainedFieldPosition.hpp"
#include "prx/libSceIcu/DateIntervalFormatInternal.hpp"
#include "prx/libSceIcu/FormattedValueBackend.hpp"
#include "prx/libSceIcu/ListFormatterInternal.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>

namespace {

constexpr std::int32_t InvalidFormat = 3;
constexpr std::int32_t FormattedValueMagic = 0x55465600;
constexpr std::int32_t ConstrainedFieldPositionMagic = 0x55434600;

bool CopyIn(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, size);
    errno = savedErrno;
    return ok;
}

bool CopyOut(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, size);
    errno = savedErrno;
    return ok;
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    if (!CopyOut(status, &value, sizeof(value))) GuestFault_nid_no_patch(caller);
}

}

extern "C" {

const char16_t* APS5_VABI ufmtval_getString_nid_postfix(const UFormattedValue* ufmtval, std::int32_t* pLength, std::int32_t* ec) {
    const auto incoming = ReadStatus(ec, __func__);
    if (incoming > 0) return nullptr;
    if (!ufmtval) {
        WriteStatus(ec, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    std::int32_t magic = 0;
    if (!CopyIn(&magic, ufmtval, sizeof(magic))) GuestFault_nid_no_patch(__func__);
    if (magic != FormattedValueMagic) {
        WriteStatus(ec, InvalidFormat, __func__);
        return nullptr;
    }
    if (!Icu::IsFormattedListValue(ufmtval) && !Icu::IsFormattedDateIntervalValue(ufmtval)) GuestFault_nid_no_patch(__func__);
    auto outgoing = incoming;
    std::int32_t length = 0;
    const char16_t* text = Icu::FormattedValueBackend::GetString(ufmtval, &length, &outgoing);
    if (outgoing > 0) {
        WriteStatus(ec, outgoing, __func__);
        return nullptr;
    }
    if (pLength && !CopyOut(pLength, &length, sizeof(length))) GuestFault_nid_no_patch(__func__);
    if (outgoing != incoming) WriteStatus(ec, outgoing, __func__);
    return text;
}

std::int8_t APS5_VABI ufmtval_nextPosition_nid_postfix(const UFormattedValue* ufmtval, UConstrainedFieldPosition* ucfpos, std::int32_t* ec) {
    const auto incoming = ReadStatus(ec, __func__);
    if (incoming > 0) return 0;
    if (!ufmtval) {
        WriteStatus(ec, Icu::IllegalArgument, __func__);
        return 0;
    }
    std::int32_t magic = 0;
    if (!CopyIn(&magic, ufmtval, sizeof(magic))) GuestFault_nid_no_patch(__func__);
    if (magic != FormattedValueMagic) {
        WriteStatus(ec, InvalidFormat, __func__);
        return 0;
    }
    if (!ucfpos) {
        WriteStatus(ec, Icu::IllegalArgument, __func__);
        return 0;
    }
    if (!CopyIn(&magic, ucfpos, sizeof(magic))) GuestFault_nid_no_patch(__func__);
    if (magic != ConstrainedFieldPositionMagic) {
        WriteStatus(ec, InvalidFormat, __func__);
        return 0;
    }
    if (!Icu::IsFormattedListValue(ufmtval) && !Icu::IsFormattedDateIntervalValue(ufmtval)) GuestFault_nid_no_patch(__func__);
    auto outgoing = incoming;
    const auto found = Icu::NextFieldPosition(ufmtval, ucfpos, &outgoing, __func__);
    if (outgoing != incoming) WriteStatus(ec, outgoing, __func__);
    return found;
}

}
