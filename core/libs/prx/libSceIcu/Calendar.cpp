#include "prx/libSceIcu/CalendarBackend.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace {

namespace Backend = Icu::CalendarBackend;

constexpr std::int32_t AttributeCount = 5;
constexpr std::int32_t FieldCount = 23;
constexpr std::int32_t GregorianType = 1;
constexpr std::size_t LocaleCapacity = 258;
constexpr std::size_t GregorianKeywordLength = sizeof("@calendar=gregorian") - 1;

struct CalendarSlot {
    void* handle;
    std::mutex mutex;
    explicit CalendarSlot(void* calendar) : handle(calendar) {}
    ~CalendarSlot() { Backend::Close(handle); }
};

struct LockedCalendar {
    std::shared_ptr<CalendarSlot> slot;
    std::unique_lock<std::mutex> lock;
};

std::mutex g_calendarsMutex;
std::unordered_map<const void*, std::shared_ptr<CalendarSlot>> g_calendars;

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
    Icu::RequireStatus(status);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller);
}

template<class TChar>
std::basic_string<TChar> ReadText(const TChar* source, std::int32_t length, const char* caller) {
    constexpr std::size_t PageBytes = 0x1000;
    std::basic_string<TChar> text;
    TChar chunk[PageBytes / sizeof(TChar)];
    while (length < 0 || text.size() < static_cast<std::size_t>(length)) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size() * sizeof(TChar);
        std::size_t count = std::max<std::size_t>((PageBytes - address % PageBytes) / sizeof(TChar), 1);
        if (length >= 0) count = std::min(count, static_cast<std::size_t>(length) - text.size());
        if (!CopyIn(chunk, reinterpret_cast<const void*>(address), count * sizeof(TChar))) GuestFault_nid_no_patch(caller);
        const TChar* end = length < 0 ? std::find(chunk, chunk + count, TChar{}) : chunk + count;
        text.append(chunk, static_cast<std::size_t>(end - chunk));
        if (end != chunk + count) break;
    }
    return text;
}

std::string ReadLocale(const char* locale, const char* caller) {
    return locale ? ReadText(locale, -1, caller) : std::string(Icu::DefaultLocaleName());
}

void RequireResources(std::initializer_list<const char*> names, const char* caller) {
    if (!Backend::HasResources(names)) NotImplemented_nid_no_patch(caller);
}

void RequireHostZoneResources([[maybe_unused]] const char* caller) {
#ifdef _WIN32
    RequireResources({"windowsZones"}, caller);
#endif
}

LockedCalendar Acquire(const UCalendar* calendar, const char* caller) {
    if (!calendar) GuestFault_nid_no_patch(caller);
    std::shared_ptr<CalendarSlot> slot;
    {
        const std::lock_guard lock(g_calendarsMutex);
        const auto found = g_calendars.find(calendar);
        if (found != g_calendars.end()) slot = found->second;
    }
    if (!slot) NotImplemented_nid_no_patch(caller);
    std::unique_lock lock(slot->mutex);
    return {std::move(slot), std::move(lock)};
}

std::shared_ptr<CalendarSlot> Unregister(const void* calendar) {
    const std::lock_guard lock(g_calendarsMutex);
    const auto found = g_calendars.find(calendar);
    if (found == g_calendars.end()) return nullptr;
    auto slot = std::move(found->second);
    g_calendars.erase(found);
    return slot;
}

UCalendar* Publish(void* calendar, std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (calendar) {
        auto slot = std::make_shared<CalendarSlot>(calendar);
        const std::lock_guard lock(g_calendarsMutex);
        g_calendars.emplace(calendar, std::move(slot));
    }
    try {
        WriteStatus(status, incoming, outgoing, caller);
    } catch (...) {
        if (calendar) Unregister(calendar);
        throw;
    }
    return static_cast<UCalendar*>(calendar);
}

}

extern "C" {

UCalendar* APS5_VABI ucal_clone_nid_postfix(const UCalendar* cal, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    const auto calendar = Acquire(cal, __func__);
    auto outgoing = incoming;
    void* clone = Backend::Clone(calendar.slot->handle, &outgoing);
    return Publish(clone, status, incoming, outgoing, __func__);
}

void APS5_VABI ucal_close_nid_postfix(UCalendar* cal) {
    if (!cal) {
        return;
    }
    const auto slot = Unregister(cal);
    if (!slot) NotImplemented_nid_no_patch(__func__);
    const std::lock_guard lock(slot->mutex);
}

std::int32_t APS5_VABI ucal_get_nid_postfix(const UCalendar* cal, UCalendarDateFields field, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    const auto calendar = Acquire(cal, __func__);
    if (field < 0 || field >= FieldCount) NotImplemented_nid_no_patch(__func__);
    auto outgoing = incoming;
    const auto value = Backend::Get(calendar.slot->handle, field, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
    return value;
}

std::int32_t APS5_VABI ucal_getAttribute_nid_postfix(const UCalendar* cal, std::int32_t attr) {
    if (attr < 0 || attr >= AttributeCount) return -1;
    return Backend::GetAttribute(Acquire(cal, __func__).slot->handle, attr);
}

std::int32_t APS5_VABI ucal_getCanonicalTimeZoneID_nid_postfix(
    const char16_t* id,
    std::int32_t len,
    char16_t* result,
    std::int32_t resultCapacity,
    std::int8_t* isSystemID,
    std::int32_t* status) {
    if (!status || *status > 0) {
        return 0;
    }
    if (isSystemID) {
        *isSystemID = 0;
    }
    if (!id || len == 0 || !result || resultCapacity <= 0) {
        *status = Icu::IllegalArgument;
        return 0;
    }
    NotImplemented_nid_no_patch(__func__);
}

std::int32_t APS5_VABI ucal_getDayOfWeekType_nid_postfix(const UCalendar* cal, std::int32_t dayOfWeek, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    const auto calendar = Acquire(cal, __func__);
    auto outgoing = incoming;
    const auto type = Backend::GetDayOfWeekType(calendar.slot->handle, dayOfWeek, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
    return type;
}

std::int32_t APS5_VABI ucal_getDefaultTimeZone_nid_postfix(char16_t*, std::int32_t, std::int32_t* ec) {
    if (!ec || *ec > 0) return 0;
    NotImplemented_nid_no_patch(__func__);
}

UEnumeration* APS5_VABI ucal_getKeywordValuesForLocale_nid_postfix(const char*, const char* locale, std::int8_t commonlyUsed, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0) return nullptr;
    RequireResources({"langInfo", "supplementalData"}, __func__);
    return Backend::GetKeywordValuesForLocale(ReadLocale(locale, __func__).c_str(), commonlyUsed, status, __func__);
}

std::int32_t APS5_VABI ucal_getTimeZoneDisplayName_nid_postfix(const void*, std::int32_t, const char*, char16_t*,
                                                               std::int32_t, std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    NotImplemented_nid_no_patch(__func__);
}

UCalendar* APS5_VABI ucal_open_nid_postfix(const char16_t* zoneId, std::int32_t length, const char* locale, std::int32_t calendarType, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    RequireResources({"root", "keyTypeData", "langInfo", "supplementalData", "zoneinfo64"}, __func__);
    if (!zoneId) RequireHostZoneResources(__func__);
    std::u16string zone;
    if (zoneId) zone = ReadText(zoneId, length, __func__);
    const auto localeText = ReadLocale(locale, __func__);
    if (calendarType == GregorianType) {
        if (localeText.size() >= LocaleCapacity) {
            WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
            return nullptr;
        }
        if (localeText.size() + GregorianKeywordLength >= LocaleCapacity) NotImplemented_nid_no_patch(__func__);
    }
    auto outgoing = incoming;
    void* calendar = Backend::Open(zoneId ? zone.c_str() : nullptr, static_cast<std::int32_t>(zone.size()),
                                   localeText.c_str(), calendarType, &outgoing);
    return Publish(calendar, status, incoming, outgoing, __func__);
}

UEnumeration* APS5_VABI ucal_openTimeZoneIDEnumeration_nid_postfix(std::int32_t, const char*, const std::int32_t*, std::int32_t* ec) {
    if (Icu::Failure(ec)) return nullptr;
    NotImplemented_nid_no_patch(__func__);
}

UEnumeration* APS5_VABI ucal_openTimeZones_nid_postfix(std::int32_t* ec) {
    if (Icu::Failure(ec)) return nullptr;
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI ucal_setGregorianChange_nid_postfix(UCalendar* cal, UDate date, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!cal) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return;
    }
    const auto calendar = Acquire(cal, __func__);
    if (std::isnan(date)) NotImplemented_nid_no_patch(__func__);
    auto outgoing = incoming;
    Backend::SetGregorianChange(calendar.slot->handle, date, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
}

void APS5_VABI ucal_setMillis_nid_postfix(UCalendar* cal, UDate dateTime, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    const auto calendar = Acquire(cal, __func__);
    if (std::isnan(dateTime)) NotImplemented_nid_no_patch(__func__);
    auto outgoing = incoming;
    Backend::SetMillis(calendar.slot->handle, dateTime, &outgoing);
    WriteStatus(status, incoming, outgoing, __func__);
}

}
