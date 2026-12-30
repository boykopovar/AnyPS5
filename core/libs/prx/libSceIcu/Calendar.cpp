#include "prx/libSceIcu/BorrowedCalendar.hpp"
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
#include <vector>

namespace {

namespace Backend = Icu::CalendarBackend;

constexpr std::int32_t AttributeCount = 5;
constexpr std::int32_t FieldCount = 23;
constexpr std::int32_t AnyZoneType = 0;
constexpr std::int32_t InitialTextCapacity = 256;

struct CalendarSlot {
    void* handle;
    const bool borrowed;
    std::mutex mutex;
    explicit CalendarSlot(void* calendar, bool ownedElsewhere = false) : handle(calendar), borrowed(ownedElsewhere) {}
    ~CalendarSlot() {
        if (!borrowed) Backend::Close(handle);
    }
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

std::string AdoptGuestLocale() {
    std::string locale = Icu::DefaultLocaleName();
    Backend::UseDefaultLocale(locale.c_str());
    return locale;
}

void RequireResources(std::initializer_list<const char*> names, const char* caller) {
    if (!Backend::HasResources(names)) NotImplemented_nid_no_patch(caller);
}

void RequireLikelySubtags(const char* caller) {
    if (!Backend::HasLikelySubtags()) NotImplemented_nid_no_patch(caller);
}

std::shared_ptr<CalendarSlot> Find(const void* calendar) {
    const std::lock_guard lock(g_calendarsMutex);
    const auto found = g_calendars.find(calendar);
    return found == g_calendars.end() ? nullptr : found->second;
}

LockedCalendar Acquire(const UCalendar* calendar, const char* caller) {
    if (!calendar) GuestFault_nid_no_patch(caller);
    auto slot = Find(calendar);
    if (!slot) NotImplemented_nid_no_patch(caller);
    std::unique_lock lock(slot->mutex);
    if (!slot->handle) NotImplemented_nid_no_patch(caller);
    return {std::move(slot), std::move(lock)};
}

std::shared_ptr<CalendarSlot> Unregister(const void* calendar, bool borrowed = false) {
    const std::lock_guard lock(g_calendarsMutex);
    const auto found = g_calendars.find(calendar);
    if (found == g_calendars.end() || found->second->borrowed != borrowed) return nullptr;
    auto slot = std::move(found->second);
    g_calendars.erase(found);
    return slot;
}

UCalendar* Publish(void* calendar, std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (calendar) {
        std::unique_ptr<void, void (*)(void*)> owner(calendar, Backend::Close);
        auto slot = std::make_shared<CalendarSlot>(calendar);
        owner.release();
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

UEnumeration* PublishEnumeration(UEnumeration* enumeration, std::int32_t* status, std::int32_t incoming, std::int32_t outgoing,
                                 const char* caller) {
    try {
        WriteStatus(status, incoming, outgoing, caller);
    } catch (...) {
        if (enumeration) uenum_close_nid_postfix(enumeration);
        throw;
    }
    return enumeration;
}

template<class TAction>
std::int32_t WriteText(char16_t* result, std::int32_t capacity, std::int32_t incoming, std::int32_t& outgoing,
                       const char* caller, TAction action) {
    outgoing = incoming;
    if (!result || capacity <= 0) {
        char16_t unused = 0;
        return action(result ? &unused : nullptr, capacity, &outgoing);
    }
    std::vector<char16_t> text(static_cast<std::size_t>(std::min(capacity, InitialTextCapacity)));
    std::int32_t length = action(text.data(), static_cast<std::int32_t>(text.size()), &outgoing);
    if (length >= static_cast<std::int32_t>(text.size()) && static_cast<std::int32_t>(text.size()) < capacity) {
        text.resize(static_cast<std::size_t>(std::min<std::int64_t>(capacity, std::int64_t{length} + 1)));
        outgoing = incoming;
        length = action(text.data(), static_cast<std::int32_t>(text.size()), &outgoing);
    }
    if (outgoing <= 0 && length <= capacity) {
        const auto units = static_cast<std::size_t>(length < capacity ? length + 1 : length);
        CopyOut(result, text.data(), units * sizeof(char16_t), caller);
    }
    return length;
}

UEnumeration* OpenZoneEnumeration(std::int32_t zoneType, const char* region, const std::int32_t* rawOffset,
                                  std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return nullptr;
    RequireResources({"zoneinfo64"}, caller);
    if (zoneType != AnyZoneType) RequireResources({"timezoneTypes"}, caller);
    std::string regionText;
    if (region) regionText = ReadText(region, -1, caller);
    std::int32_t offset = 0;
    if (rawOffset && !CopyIn(&offset, rawOffset, sizeof(offset))) GuestFault_nid_no_patch(caller);
    auto outgoing = incoming;
    auto* enumeration = Backend::OpenTimeZoneIDEnumeration(zoneType, region ? regionText.c_str() : nullptr,
                                                           rawOffset ? &offset : nullptr, &outgoing, caller);
    return PublishEnumeration(enumeration, status, incoming, outgoing, caller);
}

}

void Icu::ShareBorrowedCalendar(const void* calendar) {
    auto slot = std::make_shared<CalendarSlot>(const_cast<void*>(calendar), true);
    const std::lock_guard lock(g_calendarsMutex);
    g_calendars.try_emplace(calendar, std::move(slot));
}

std::unique_lock<std::mutex> Icu::LockBorrowedCalendar(const void* calendar) {
    const auto slot = Find(calendar);
    return slot ? std::unique_lock(slot->mutex) : std::unique_lock<std::mutex>();
}

void Icu::RetireBorrowedCalendar(const void* calendar) {
    const auto slot = Unregister(calendar, true);
    if (!slot) return;
    const std::lock_guard lock(slot->mutex);
    slot->handle = nullptr;
}

Icu::BorrowedCalendarPair Icu::AcquireCalendarPair(const void* first, const void* second, const char* caller) {
    if (!first || !second) GuestFault_nid_no_patch(caller);
    std::shared_ptr<CalendarSlot> firstSlot;
    std::shared_ptr<CalendarSlot> secondSlot;
    {
        const std::lock_guard lock(g_calendarsMutex);
        const auto firstIt = g_calendars.find(first);
        const auto secondIt = g_calendars.find(second);
        if (firstIt != g_calendars.end()) firstSlot = firstIt->second;
        if (secondIt != g_calendars.end()) secondSlot = secondIt->second;
    }
    if (!firstSlot || !secondSlot) NotImplemented_nid_no_patch(caller);
    BorrowedCalendarPair pair;
    if (firstSlot.get() == secondSlot.get()) {
        std::unique_lock firstLock(firstSlot->mutex);
        if (!firstSlot->handle) NotImplemented_nid_no_patch(caller);
        pair.first = firstSlot->handle;
        pair.second = firstSlot->handle;
        pair.firstOwner = std::move(firstSlot);
        pair.firstLock = std::move(firstLock);
        return pair;
    }
    std::unique_lock<std::mutex> firstLock;
    std::unique_lock<std::mutex> secondLock;
    if (firstSlot.get() < secondSlot.get()) {
        firstLock = std::unique_lock<std::mutex>(firstSlot->mutex);
        secondLock = std::unique_lock<std::mutex>(secondSlot->mutex);
    } else {
        secondLock = std::unique_lock<std::mutex>(secondSlot->mutex);
        firstLock = std::unique_lock<std::mutex>(firstSlot->mutex);
    }
    if (!firstSlot->handle || !secondSlot->handle) NotImplemented_nid_no_patch(caller);
    pair.first = firstSlot->handle;
    pair.second = secondSlot->handle;
    pair.firstOwner = std::move(firstSlot);
    pair.secondOwner = std::move(secondSlot);
    pair.firstLock = std::move(firstLock);
    pair.secondLock = std::move(secondLock);
    return pair;
}

void Icu::RequireHostZone(const char* caller) {
#ifdef _WIN32
    RequireResources({"windowsZones"}, caller);
#endif
    std::string setting;
    const bool present = CopyGuestEnvironment_nid_no_patch("TZ", setting);
    if (!Backend::UseHostZone(present ? setting.c_str() : nullptr)) NotImplemented_nid_no_patch(caller);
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
    if (!status) return 0;
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    std::int8_t systemID = 0;
    if (isSystemID) CopyOut(isSystemID, &systemID, sizeof(systemID), __func__);
    if (!id || len == 0 || !result || resultCapacity <= 0) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return 0;
    }
    RequireResources({"zoneinfo64", "timezoneTypes"}, __func__);
    const auto text = ReadText(id, len, __func__);
    std::int32_t outgoing = incoming;
    const auto length = WriteText(result, resultCapacity, incoming, outgoing, __func__,
                                  [&](char16_t* buffer, std::int32_t capacity, std::int32_t* local) {
                                      return Backend::GetCanonicalTimeZoneID(text.c_str(), len < 0 ? -1 : len, buffer,
                                                                             capacity, &systemID, local);
                                  });
    if (isSystemID && systemID) CopyOut(isSystemID, &systemID, sizeof(systemID), __func__);
    WriteStatus(status, incoming, outgoing, __func__);
    return length;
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

std::int32_t APS5_VABI ucal_getDefaultTimeZone_nid_postfix(char16_t* result, std::int32_t resultCapacity, std::int32_t* ec) {
    if (!ec) return 0;
    const auto incoming = ReadStatus(ec, __func__);
    if (incoming > 0) return 0;
    RequireResources({"zoneinfo64"}, __func__);
    Icu::RequireHostZone(__func__);
    std::int32_t outgoing = incoming;
    const auto length = WriteText(result, resultCapacity, incoming, outgoing, __func__, Backend::GetDefaultTimeZone);
    WriteStatus(ec, incoming, outgoing, __func__);
    return length;
}

UEnumeration* APS5_VABI ucal_getKeywordValuesForLocale_nid_postfix(const char*, const char* locale, std::int8_t commonlyUsed, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    RequireResources({"langInfo", "supplementalData"}, __func__);
    RequireLikelySubtags(__func__);
    auto outgoing = incoming;
    auto* enumeration = Backend::GetKeywordValuesForLocale(ReadLocale(locale, __func__).c_str(), commonlyUsed, &outgoing, __func__);
    return PublishEnumeration(enumeration, status, incoming, outgoing, __func__);
}

std::int32_t APS5_VABI ucal_getTimeZoneDisplayName_nid_postfix(const void* cal, std::int32_t type, const char* locale,
                                                               char16_t* result, std::int32_t resultLength,
                                                               std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    const auto calendar = Acquire(static_cast<const UCalendar*>(cal), __func__);
    RequireResources({"langInfo", "metaZones", "numberingSystems", "timezoneTypes", "zoneinfo64"}, __func__);
    if (!Backend::HasZoneNames()) NotImplemented_nid_no_patch(__func__);
    RequireLikelySubtags(__func__);
    const auto requested = locale ? ReadText(locale, -1, __func__) : std::string();
    const std::lock_guard localeLock(Icu::hostDefaultLocaleMutex);
    const auto guestLocale = AdoptGuestLocale();
    const auto& localeText = locale ? requested : guestLocale;
    std::int32_t outgoing = incoming;
    const auto length = WriteText(result, resultLength, incoming, outgoing, __func__,
                                  [&](char16_t* buffer, std::int32_t capacity, std::int32_t* local) {
                                      return Backend::GetTimeZoneDisplayName(calendar.slot->handle, type,
                                                                             localeText.c_str(), buffer, capacity, local);
                                  });
    WriteStatus(status, incoming, outgoing, __func__);
    return length;
}

UCalendar* APS5_VABI ucal_open_nid_postfix(const char16_t* zoneId, std::int32_t length, const char* locale, std::int32_t calendarType, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    RequireResources({"keyTypeData", "langInfo", "supplementalData", "zoneinfo64"}, __func__);
    if (!Backend::HasCalendarNames()) NotImplemented_nid_no_patch(__func__);
    RequireLikelySubtags(__func__);
    if (!zoneId) Icu::RequireHostZone(__func__);
    std::u16string zone;
    if (zoneId) zone = ReadText(zoneId, length, __func__);
    const auto requested = locale ? ReadText(locale, -1, __func__) : std::string();
    auto outgoing = incoming;
    void* calendar = nullptr;
    {
        const std::lock_guard localeLock(Icu::hostDefaultLocaleMutex);
        const auto guestLocale = AdoptGuestLocale();
        calendar = Backend::Open(zoneId ? zone.c_str() : nullptr, static_cast<std::int32_t>(zone.size()),
                                 (locale ? requested : guestLocale).c_str(), calendarType, &outgoing);
    }
    return Publish(calendar, status, incoming, outgoing, __func__);
}

UEnumeration* APS5_VABI ucal_openTimeZoneIDEnumeration_nid_postfix(std::int32_t zoneType, const char* region, const std::int32_t* rawOffset, std::int32_t* ec) {
    return OpenZoneEnumeration(zoneType, region, rawOffset, ec, __func__);
}

UEnumeration* APS5_VABI ucal_openTimeZones_nid_postfix(std::int32_t* ec) {
    return OpenZoneEnumeration(AnyZoneType, nullptr, nullptr, ec, __func__);
}

void APS5_VABI ucal_setGregorianChange_nid_postfix(UCalendar* cal, UDate date, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!cal) {
        WriteStatus(status, incoming, Icu::IllegalArgument, __func__);
        return;
    }
    const auto calendar = Acquire(cal, __func__);
    if (std::isnan(date) && Backend::SupportsGregorianChange(calendar.slot->handle)) NotImplemented_nid_no_patch(__func__);
    auto outgoing = incoming;
    {
        const std::lock_guard localeLock(Icu::hostDefaultLocaleMutex);
        AdoptGuestLocale();
        Backend::SetGregorianChange(calendar.slot->handle, date, &outgoing);
    }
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
