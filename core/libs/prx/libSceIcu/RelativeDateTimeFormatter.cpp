#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/NumberFormat.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/RelativeDateTimeFormatterBackend.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace {

constexpr std::int32_t BufferOverflowError = 15;
constexpr std::int32_t StringNotTerminatedWarning = -124;
constexpr std::int32_t StackBufferCapacity = 256;
constexpr std::size_t MaxLocaleBytes = 256;

struct FormatterSlot {
    void* handle;
    std::mutex mutex;
    explicit FormatterSlot(void* fmt) : handle(fmt) {}
    ~FormatterSlot() {
        if (handle) Icu::RelativeDateTimeFormatterBackend::Close(handle);
    }
};

std::mutex g_formattersMutex;
std::uintptr_t g_nextFormatterToken = 0x10000;
std::unordered_map<const void*, std::shared_ptr<FormatterSlot>> g_openFormatters;

std::shared_ptr<FormatterSlot> AcquireFormatter(const void* token) {
    if (!token) return nullptr;
    std::lock_guard lock(g_formattersMutex);
    const auto it = g_openFormatters.find(token);
    return it == g_openFormatters.end() ? nullptr : it->second;
}

std::shared_ptr<FormatterSlot> UnregisterFormatter(const void* token) {
    if (!token) return nullptr;
    std::lock_guard lock(g_formattersMutex);
    const auto it = g_openFormatters.find(token);
    if (it == g_openFormatters.end()) return nullptr;
    auto slot = std::move(it->second);
    g_openFormatters.erase(it);
    return slot;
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
    std::int32_t value = 0;
    if (!status || !CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming) return;
    if (!CopyOut(status, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
}

void WriteFormattedStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming && outgoing != StringNotTerminatedWarning) return;
    if (!CopyOut(status, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
}

bool ReadGuestLocale(const char* locale, char (&out)[MaxLocaleBytes], const char* caller) {
    if (!locale) {
        const char* defaultLocale = Icu::DefaultLocaleName();
        const std::size_t defaultLen = std::strlen(defaultLocale);
        if (defaultLen >= MaxLocaleBytes) return false;
        std::memcpy(out, defaultLocale, defaultLen + 1);
        return true;
    }
    constexpr std::size_t PageBytes = 0x1000;
    const auto base = reinterpret_cast<std::uintptr_t>(locale);
    std::size_t offset = 0;
    while (offset < MaxLocaleBytes) {
        if (offset > ~std::uintptr_t{0} - base) GuestFault_nid_no_patch(caller);
        const std::uintptr_t address = base + offset;
        const std::size_t toPageEnd = PageBytes - (address % PageBytes);
        const std::size_t count = std::min(toPageEnd, MaxLocaleBytes - offset);
        if (!CopyIn(out + offset, reinterpret_cast<const char*>(address), count)) GuestFault_nid_no_patch(caller);
        if (std::memchr(out + offset, 0, count) != nullptr) return true;
        offset += count;
    }
    return false;
}

void CopyFormattedOutput(char16_t* destination, std::int32_t capacity, const char16_t* hostBuffer,
                         std::int32_t length, std::int32_t outgoingStatus, const char* caller) {
    if (!destination || capacity <= 0) return;
    if (outgoingStatus > 0) return;
    std::int32_t toCopy = 0;
    if (outgoingStatus == StringNotTerminatedWarning || length >= capacity) {
        toCopy = capacity;
    } else if (length >= 0) {
        toCopy = length + 1;
    }
    if (toCopy > 0 && !CopyOut(destination, hostBuffer, static_cast<std::size_t>(toCopy) * sizeof(char16_t))) {
        GuestFault_nid_no_patch(caller);
    }
}

URelativeDateTimeFormatter* PublishFormatter(std::shared_ptr<FormatterSlot> slot, std::int32_t* status,
                                             std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    const void* token = nullptr;
    if (slot) {
        std::lock_guard lock(g_formattersMutex);
        token = reinterpret_cast<const void*>(g_nextFormatterToken);
        g_nextFormatterToken += 16;
        g_openFormatters.emplace(token, slot);
    }
    try {
        WriteStatus(status, incoming, outgoing, caller);
    } catch (...) {
        if (token) {
            std::lock_guard lock(g_formattersMutex);
            g_openFormatters.erase(token);
        }
        throw;
    }
    return const_cast<URelativeDateTimeFormatter*>(reinterpret_cast<const URelativeDateTimeFormatter*>(token));
}

template<typename Fn>
std::int32_t RunFormattedQuery(char16_t* destination, std::int32_t capacity, std::int32_t incoming,
                               std::int32_t& outgoing, const char* caller, Fn&& fn) {
    if (capacity == 0) {
        outgoing = incoming;
        return fn(nullptr, 0, &outgoing);
    }
    char16_t stackBuffer[StackBufferCapacity]{};
    const std::int32_t probeCapacity = std::min(capacity, StackBufferCapacity);
    std::int32_t probeStatus = incoming;
    const std::int32_t len = fn(stackBuffer, probeCapacity, &probeStatus);
    const bool needRetry = capacity > StackBufferCapacity &&
        (probeStatus == BufferOverflowError || probeStatus == StringNotTerminatedWarning || len >= StackBufferCapacity);
    if (!needRetry) {
        outgoing = probeStatus;
        CopyFormattedOutput(destination, capacity, stackBuffer, len, outgoing, caller);
        return len;
    }
    const std::size_t hostCapacity = static_cast<std::size_t>(
        std::min<std::int64_t>(capacity, static_cast<std::int64_t>(len) + 1));
    std::vector<char16_t> hostBuffer(hostCapacity);
    outgoing = incoming;
    const std::int32_t fullLen = fn(hostBuffer.data(), static_cast<std::int32_t>(hostCapacity), &outgoing);
    CopyFormattedOutput(destination, capacity, hostBuffer.data(), fullLen, outgoing, caller);
    return fullLen;
}

}

extern "C" {

void APS5_VABI ureldatefmt_close_nid_postfix(URelativeDateTimeFormatter* reldatefmt) {
    if (!reldatefmt) return;
    auto slot = UnregisterFormatter(reldatefmt);
    if (!slot) throw std::invalid_argument("ureldatefmt_close: invalid formatter");
    std::lock_guard slotLock(slot->mutex);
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
    if (!formatter) GuestFault_nid_no_patch(__func__);
    const auto slot = AcquireFormatter(formatter);
    if (!slot) throw std::invalid_argument("ureldatefmt_format: invalid formatter");

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        len = RunFormattedQuery(result, resultCapacity, incoming, outgoing, __func__,
                                [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                                    return Icu::RelativeDateTimeFormatterBackend::Format(
                                        slot->handle, offset, unit, buf, cap, st);
                                });
    }
    WriteFormattedStatus(status, incoming, outgoing, __func__);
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
    if (!formatter) GuestFault_nid_no_patch(__func__);
    const auto slot = AcquireFormatter(formatter);
    if (!slot) throw std::invalid_argument("ureldatefmt_formatNumeric: invalid formatter");

    std::int32_t outgoing = incoming;
    std::int32_t len = 0;
    {
        std::lock_guard slotLock(slot->mutex);
        len = RunFormattedQuery(result, resultCapacity, incoming, outgoing, __func__,
                                [&](char16_t* buf, std::int32_t cap, std::int32_t* st) {
                                    return Icu::RelativeDateTimeFormatterBackend::FormatNumeric(
                                        slot->handle, offset, unit, buf, cap, st);
                                });
    }
    WriteFormattedStatus(status, incoming, outgoing, __func__);
    return len;
}

URelativeDateTimeFormatter* APS5_VABI ureldatefmt_open_nid_postfix(const char* locale, UNumberFormat* formatter,
                                                                   std::int32_t width, std::int32_t context,
                                                                   std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;

    char hostLocale[MaxLocaleBytes]{};
    if (!ReadGuestLocale(locale, hostLocale, __func__)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    std::int32_t outgoing = incoming;
    void* rawOpened = nullptr;
    const auto openWith = [&](void* numberFormat) {
        const bool adopts = numberFormat != nullptr &&
            Icu::RelativeDateTimeFormatterBackend::AdoptsNumberFormat(hostLocale, width, context);
        rawOpened = Icu::RelativeDateTimeFormatterBackend::Open(hostLocale, numberFormat, width, context, &outgoing);
        return adopts;
    };
    if (formatter == nullptr) {
        openWith(nullptr);
    } else if (!Icu::AdoptNumberFormat(formatter, openWith)) {
        GuestFault_nid_no_patch(__func__);
    }
    auto slot = rawOpened ? std::make_shared<FormatterSlot>(rawOpened) : nullptr;
    return PublishFormatter(slot, status, incoming, outgoing, __func__);
}

}
