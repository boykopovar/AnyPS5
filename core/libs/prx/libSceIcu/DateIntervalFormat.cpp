#include "prx/libSceIcu/BorrowedCalendar.hpp"
#include "prx/libSceIcu/DateIntervalFormatBackend.hpp"
#include "prx/libSceIcu/DateIntervalFormatInternal.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace {

namespace Backend = Icu::DateIntervalFormatBackend;

constexpr std::size_t PageBytes = 0x1000;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() {
        errno = saved;
    }
};

struct FormatterSlot {
    void* handle;
    std::mutex mutex;
    explicit FormatterSlot(void* formatter) : handle(formatter) {}
    FormatterSlot(const FormatterSlot&) = delete;
    FormatterSlot& operator=(const FormatterSlot&) = delete;
    ~FormatterSlot() {
        if (handle) {
            const int savedErrno = errno;
            Backend::Close(handle);
            errno = savedErrno;
        }
    }
};

struct ResultSlot {
    void* handle;
    const void* value = nullptr;
    std::mutex mutex;
    explicit ResultSlot(void* result, const void* formattedValue) : handle(result), value(formattedValue) {}
    ResultSlot(const ResultSlot&) = delete;
    ResultSlot& operator=(const ResultSlot&) = delete;
    ~ResultSlot() {
        if (handle) {
            const int savedErrno = errno;
            Backend::CloseResult(handle);
            errno = savedErrno;
        }
    }
};

std::mutex g_dateIntervalMutex;
std::unordered_map<const void*, std::shared_ptr<FormatterSlot>> g_openFormatters;
std::unordered_map<const void*, std::shared_ptr<ResultSlot>> g_openResults;

std::shared_ptr<FormatterSlot> AcquireFormatter(const void* formatter, const char* caller) {
    if (!formatter) GuestFault_nid_no_patch(caller);
    std::lock_guard lock(g_dateIntervalMutex);
    const auto it = g_openFormatters.find(formatter);
    if (it == g_openFormatters.end()) NotImplemented_nid_no_patch(caller);
    return it->second;
}

std::shared_ptr<ResultSlot> AcquireResult(const void* result, const char* caller) {
    std::lock_guard lock(g_dateIntervalMutex);
    const auto it = g_openResults.find(result);
    if (it == g_openResults.end()) NotImplemented_nid_no_patch(caller);
    return it->second;
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    if (!status) GuestFault_nid_no_patch(caller);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

template<typename TChar>
std::basic_string<TChar> ReadText(const TChar* source, std::int32_t length, const char* caller) {
    std::basic_string<TChar> text;
    if (length < -1) return text;
    TChar chunk[PageBytes / sizeof(TChar)];
    while (length < 0 || text.size() < static_cast<std::size_t>(length)) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size() * sizeof(TChar);
        std::size_t count = std::max<std::size_t>((PageBytes - address % PageBytes) / sizeof(TChar), 1);
        if (length >= 0) count = std::min(count, static_cast<std::size_t>(length) - text.size());
        if (!CopyIn(chunk, reinterpret_cast<const void*>(address), count * sizeof(TChar))) GuestFault_nid_no_patch(caller);
        const TChar* end = length < 0 ? std::find(chunk, chunk + count, TChar{}) : chunk + count;
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        if (length < 0 && end != chunk + count) break;
    }
    return text;
}

}

bool Icu::IsFormattedDateIntervalValue(const void* value) {
    if (!value) return false;
    std::lock_guard lock(g_dateIntervalMutex);
    for (const auto& [key, slot] : g_openResults) {
        static_cast<void>(key);
        if (slot && slot->value == value) return true;
    }
    return false;
}

extern "C" {

void APS5_VABI udtitvfmt_close_nid_postfix(UDateIntervalFormat* formatter) {
    if (!formatter) return;
    std::shared_ptr<FormatterSlot> slot;
    {
        std::lock_guard lock(g_dateIntervalMutex);
        const auto it = g_openFormatters.find(formatter);
        if (it == g_openFormatters.end()) NotImplemented_nid_no_patch(__func__);
        slot = std::move(it->second);
        g_openFormatters.erase(it);
    }
    std::lock_guard useLock(slot->mutex);
}

void APS5_VABI udtitvfmt_closeResult_nid_postfix(UFormattedDateInterval* result) {
    if (!result) return;
    std::shared_ptr<ResultSlot> slot;
    {
        std::lock_guard lock(g_dateIntervalMutex);
        const auto it = g_openResults.find(result);
        if (it == g_openResults.end()) NotImplemented_nid_no_patch(__func__);
        slot = std::move(it->second);
        g_openResults.erase(it);
    }
    std::lock_guard useLock(slot->mutex);
}

void APS5_VABI udtitvfmt_formatCalendarToResult_nid_postfix(const UDateIntervalFormat* formatter, UCalendar* fromCalendar,
                                                            UCalendar* toCalendar, UFormattedDateInterval* result,
                                                            std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!result) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return;
    }
    const auto resultSlot = AcquireResult(result, __func__);
    const auto formatterSlot = AcquireFormatter(formatter, __func__);
    const auto calendars = Icu::AcquireCalendarPair(fromCalendar, toCalendar, __func__);
    std::lock_guard formatterLock(formatterSlot->mutex);
    std::lock_guard resultLock(resultSlot->mutex);
    auto outgoing = incoming;
    const int savedErrno = errno;
    Backend::FormatCalendarToResult(formatterSlot->handle, calendars.first, calendars.second, resultSlot->handle,
                                    &outgoing);
    errno = savedErrno;
    WriteStatus(status, incoming, outgoing, __func__);
}

void APS5_VABI udtitvfmt_formatToResult_nid_postfix(const UDateIntervalFormat* formatter, double fromDate, double toDate,
                                                    UFormattedDateInterval* result, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!result) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return;
    }
    const auto resultSlot = AcquireResult(result, __func__);
    const auto formatterSlot = AcquireFormatter(formatter, __func__);
    std::lock_guard formatterLock(formatterSlot->mutex);
    std::lock_guard resultLock(resultSlot->mutex);
    auto outgoing = incoming;
    const int savedErrno = errno;
    Backend::FormatToResult(formatterSlot->handle, fromDate, toDate, resultSlot->handle, &outgoing);
    errno = savedErrno;
    WriteStatus(status, incoming, outgoing, __func__);
}

UDateIntervalFormat* APS5_VABI udtitvfmt_open_nid_postfix(const char* locale, const char16_t* skeleton,
                                                          std::int32_t skeletonLength, const char16_t* tzID,
                                                          std::int32_t tzIDLength, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if ((!skeleton ? skeletonLength != 0 : skeletonLength < -1) || (!tzID ? tzIDLength != 0 : tzIDLength < -1)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    const std::string requestedLocale = locale ? ReadText(locale, -1, __func__) : std::string();
    const std::u16string hostSkeleton = skeleton ? ReadText(skeleton, skeletonLength, __func__) : std::u16string();
    const std::u16string hostTz = tzID ? ReadText(tzID, tzIDLength, __func__) : std::u16string();
    if (!tzID) {
        ErrnoGuard zoneErrno;
        Icu::RequireHostZone(__func__);
    }
    std::shared_ptr<FormatterSlot> slot;
    auto outgoing = incoming;
    {
        std::lock_guard localeLock(Icu::hostDefaultLocaleMutex);
        const std::string guestDefault = Icu::DefaultLocaleName();
        const int savedErrno = errno;
        const bool setOk = Backend::UseDefaultLocale(guestDefault.c_str());
        if (!setOk) {
            errno = savedErrno;
            NotImplemented_nid_no_patch(__func__);
        }
        std::unique_ptr<void, void (*)(void*)> opened(
            Backend::Open((locale ? requestedLocale : guestDefault).c_str(),
                          skeleton ? hostSkeleton.data() : nullptr, skeletonLength,
                          tzID ? hostTz.data() : nullptr, tzIDLength, &outgoing),
            Backend::Close);
        errno = savedErrno;
        if (opened) {
            slot = std::make_shared<FormatterSlot>(opened.get());
            opened.release();
        }
    }
    WriteStatus(status, incoming, outgoing, __func__);
    if (!slot || !slot->handle) return nullptr;
    void* const raw = slot->handle;
    std::lock_guard lock(g_dateIntervalMutex);
    g_openFormatters.emplace(raw, std::move(slot));
    return static_cast<UDateIntervalFormat*>(raw);
}

UFormattedDateInterval* APS5_VABI udtitvfmt_openResult_nid_postfix(std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto outgoing = incoming;
    const int savedErrno = errno;
    std::unique_ptr<void, void (*)(void*)> opened(Backend::OpenResult(&outgoing), Backend::CloseResult);
    std::int32_t valueStatus = 0;
    const void* value = opened ? Backend::ResultAsValue(opened.get(), &valueStatus) : nullptr;
    errno = savedErrno;
    std::shared_ptr<ResultSlot> slot;
    if (opened) {
        slot = std::make_shared<ResultSlot>(opened.get(), value);
        opened.release();
    }
    WriteStatus(status, incoming, outgoing, __func__);
    if (!slot || !slot->handle) return nullptr;
    void* const raw = slot->handle;
    std::lock_guard lock(g_dateIntervalMutex);
    g_openResults.emplace(raw, std::move(slot));
    return static_cast<UFormattedDateInterval*>(raw);
}

const UFormattedValue* APS5_VABI udtitvfmt_resultAsValue_nid_postfix(const UFormattedDateInterval* result,
                                                                     std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (!result) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    const auto slot = AcquireResult(result, __func__);
    std::lock_guard resultLock(slot->mutex);
    auto outgoing = incoming;
    const int savedErrno = errno;
    const void* value = Backend::ResultAsValue(slot->handle, &outgoing);
    errno = savedErrno;
    WriteStatus(status, incoming, outgoing, __func__);
    return static_cast<const UFormattedValue*>(value);
}

}
