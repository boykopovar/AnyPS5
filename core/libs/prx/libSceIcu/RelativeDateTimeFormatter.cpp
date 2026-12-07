#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/RelativeDateTimeFormatterBackend.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

constexpr std::int32_t BufferOverflowError = 15;
constexpr std::int32_t StringNotTerminatedWarning = -124;

std::mutex g_formattersMutex;
std::unordered_set<const void*> g_openFormatters;

void RegisterFormatter(const void* formatter) {
    if (!formatter) return;
    std::lock_guard lock(g_formattersMutex);
    g_openFormatters.insert(formatter);
}

bool IsRegisteredFormatter(const void* formatter) {
    if (!formatter) return false;
    std::lock_guard lock(g_formattersMutex);
    return g_openFormatters.contains(formatter);
}

bool UnregisterFormatter(const void* formatter) {
    if (!formatter) return false;
    std::lock_guard lock(g_formattersMutex);
    return g_openFormatters.erase(formatter) > 0;
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) NotImplemented_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming) return;
    if (!CopyOut(status, &outgoing, sizeof(outgoing))) NotImplemented_nid_no_patch(caller);
}

std::string ReadGuestLocale(const char* locale, const char* caller) {
    if (!locale) return Icu::DefaultLocaleName();
    std::string text;
    for (;;) {
        char chunk[0x1000];
        const auto address = reinterpret_cast<std::uintptr_t>(locale) + text.size();
        const std::size_t count = sizeof(chunk) - (address % sizeof(chunk));
        if (!CopyIn(chunk, reinterpret_cast<const char*>(address), count)) NotImplemented_nid_no_patch(caller);
        const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, end ? static_cast<std::size_t>(end - chunk) : count);
        if (end) return text;
    }
}

void CopyFormattedOutput(char16_t* destination, std::int32_t capacity, const std::vector<char16_t>& hostBuffer,
                         std::int32_t length, std::int32_t outgoingStatus, const char* caller) {
    if (!destination || capacity <= 0) return;
    if (outgoingStatus > 0 && outgoingStatus != BufferOverflowError) return;
    std::int32_t toCopy = 0;
    if (outgoingStatus == BufferOverflowError || outgoingStatus == StringNotTerminatedWarning || length >= capacity) {
        toCopy = capacity;
    } else if (length >= 0) {
        toCopy = length + 1;
    }
    if (toCopy > 0 && !CopyOut(destination, hostBuffer.data(), static_cast<std::size_t>(toCopy) * sizeof(char16_t))) {
        NotImplemented_nid_no_patch(caller);
    }
}

}

extern "C" {

void APS5_VABI ureldatefmt_close_nid_postfix(URelativeDateTimeFormatter* reldatefmt) {
    if (!reldatefmt) return;
    if (!UnregisterFormatter(reldatefmt)) NotImplemented_nid_no_patch(__func__);
    Icu::RelativeDateTimeFormatterBackend::Close(reldatefmt);
}

std::int32_t APS5_VABI ureldatefmt_format_nid_postfix(const URelativeDateTimeFormatter* formatter, double offset,
                                                      std::int32_t unit, char16_t* result,
                                                      std::int32_t resultCapacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    if ((result == nullptr) ? resultCapacity != 0 : resultCapacity < 0) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }
    if (!IsRegisteredFormatter(formatter)) NotImplemented_nid_no_patch(__func__);

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(resultCapacity, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::RelativeDateTimeFormatterBackend::Format(
        formatter, offset, unit, resultCapacity > 0 ? hostBuffer.data() : nullptr, resultCapacity, &outgoing);
    CopyFormattedOutput(result, resultCapacity, hostBuffer, len, outgoing, __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

std::int32_t APS5_VABI ureldatefmt_formatNumeric_nid_postfix(const URelativeDateTimeFormatter* formatter,
                                                             double offset, std::int32_t unit, char16_t* result,
                                                             std::int32_t resultCapacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    if ((result == nullptr) ? resultCapacity != 0 : resultCapacity < 0) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }
    if (!IsRegisteredFormatter(formatter)) NotImplemented_nid_no_patch(__func__);

    std::vector<char16_t> hostBuffer(static_cast<std::size_t>(std::max<std::int32_t>(resultCapacity, 0)));
    std::int32_t outgoing = incoming;
    const std::int32_t len = Icu::RelativeDateTimeFormatterBackend::FormatNumeric(
        formatter, offset, unit, resultCapacity > 0 ? hostBuffer.data() : nullptr, resultCapacity, &outgoing);
    CopyFormattedOutput(result, resultCapacity, hostBuffer, len, outgoing, __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return len;
}

URelativeDateTimeFormatter* APS5_VABI ureldatefmt_open_nid_postfix(const char* locale, UNumberFormat* formatter,
                                                                   std::int32_t width, std::int32_t context,
                                                                   std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (formatter != nullptr) NotImplemented_nid_no_patch(__func__);

    const std::string hostLocale = ReadGuestLocale(locale, __func__);
    std::int32_t outgoing = incoming;
    void* opened = Icu::RelativeDateTimeFormatterBackend::Open(hostLocale.c_str(), nullptr, width, context, &outgoing);
    if (opened) RegisterFormatter(opened);
    WriteStatus(status, incoming, outgoing, __func__);
    return static_cast<URelativeDateTimeFormatter*>(opened);
}

}
