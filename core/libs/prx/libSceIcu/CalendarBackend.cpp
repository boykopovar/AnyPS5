#include "prx/libSceIcu/CalendarBackend.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "unicode/simpletz.h"
#include "unicode/timezone.h"
#include "unicode/ucal.h"
#include "unicode/udata.h"
#include "unicode/uloc.h"
#include "unicode/ures.h"
#include "uresimp.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>

namespace Icu::CalendarBackend {

namespace {

constexpr std::int32_t LocaleCapacity = 258;
constexpr const char* UnknownZone = UCAL_UNKNOWN_ZONE_ID;
constexpr const char* LocalTimePath = "/etc/localtime";

bool HasResource(const char* package, const char* name) {
    UErrorCode status = U_ZERO_ERROR;
    UDataMemory* memory = udata_open(package, "res", name, &status);
    if (U_FAILURE(status)) return false;
    udata_close(memory);
    ures_close(ures_openDirect(package, name, &status));
    return U_SUCCESS(status);
}

bool HasRootEntry(const char* package, const char* path) {
    if (!HasResource(package, "root")) return false;
    UErrorCode status = U_ZERO_ERROR;
    UResourceBundle* root = ures_openDirect(package, "root", &status);
    ures_close(ures_getByKeyWithFallback(root, path, nullptr, &status));
    ures_close(root);
    return U_SUCCESS(status);
}

bool IsSystemZone(const icu::TimeZone* zone) {
    icu::UnicodeString id;
    return zone && zone->getDynamicClassID() != icu::SimpleTimeZone::getStaticClassID() &&
           zone->getID(id) != icu::UnicodeString(UnknownZone);
}

std::string ZoneFromPath(const std::string& path) {
    std::error_code error;
    const auto target = std::filesystem::canonical(path, error).generic_string();
    if (error) return error == std::errc::no_such_file_or_directory && path == LocalTimePath ? "Etc/UTC" : "";
    constexpr std::string_view Directory = "/zoneinfo/";
    const auto position = target.rfind(Directory);
    if (position == std::string::npos) return "";
    return target.substr(position + Directory.size());
}

std::unique_ptr<icu::TimeZone> DetectZone(const char* setting) {
#ifdef _WIN32
    if (!setting) return std::unique_ptr<icu::TimeZone>(icu::TimeZone::detectHostTimeZone());
#endif
    std::string zone = setting ? setting : LocalTimePath;
    if (zone.starts_with(':')) zone.erase(0, 1);
    if (zone.empty() || zone == "UTC0") zone = "Etc/UTC";
    if (zone.starts_with('/')) zone = ZoneFromPath(zone);
    for (const std::string_view prefix : {"posix/", "right/"}) {
        if (zone.starts_with(prefix)) zone.erase(0, prefix.size());
    }
    return std::unique_ptr<icu::TimeZone>(icu::TimeZone::createTimeZone(icu::UnicodeString::fromUTF8(zone)));
}

template<class TAction>
auto Call(std::int32_t* status, TAction action) {
    struct Result {
        std::int32_t* target;
        UErrorCode local;
        ~Result() { *target = static_cast<std::int32_t>(local); }
    } result{status, static_cast<UErrorCode>(*status)};
    return action(&result.local);
}

}

bool HasResources(std::initializer_list<const char*> names) {
    for (const char* name : names) {
        if (!HasResource(nullptr, name)) return false;
    }
    return true;
}

bool HasCalendarNames() {
    return HasRootEntry(nullptr, "calendar/gregorian/monthNames");
}

bool HasZoneNames() {
    return HasRootEntry(U_ICUDATA_NAME U_TREE_SEPARATOR_STRING "zone", "zoneStrings/gmtFormat") &&
           HasRootEntry(nullptr, "NumberElements/default");
}

bool HasLikelySubtags() {
    char result[ULOC_FULLNAME_CAPACITY];
    UErrorCode status = U_ZERO_ERROR;
    uloc_addLikelySubtags("en", result, sizeof(result), &status);
    return U_SUCCESS(status);
}

bool UseHostZone(const char* setting) {
    static std::mutex mutex;
    static bool adopted = false;
    const std::lock_guard lock(mutex);
    if (adopted) return true;
    auto zone = DetectZone(setting);
    if (!IsSystemZone(zone.get())) return false;
    icu::TimeZone::adoptDefault(zone.release());
    adopted = true;
    return true;
}

void UseDefaultLocale(const char* locale) {
    if (std::strcmp(uloc_getDefault(), locale) == 0) return;
    UErrorCode status = U_ZERO_ERROR;
    uloc_setDefault(locale, &status);
}

void* Open(const char16_t* zone, std::int32_t zoneLength, const char* locale, std::int32_t type, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) -> void* {
        if (type == UCAL_GREGORIAN) {
            char identifier[LocaleCapacity];
            const auto length = std::strlen(locale);
            if (length >= sizeof(identifier)) {
                *local = U_ILLEGAL_ARGUMENT_ERROR;
                return nullptr;
            }
            std::memcpy(identifier, locale, length + 1);
            uloc_setKeywordValue("calendar", "gregorian", identifier, LocaleCapacity, local);
            if (U_FAILURE(*local)) return nullptr;
        }
        return ucal_open(zone, zoneLength, locale, static_cast<UCalendarType>(type), local);
    });
}

void* Clone(const void* calendar, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucal_clone(static_cast<const UCalendar*>(calendar), local); });
}

void Close(void* calendar) {
    ucal_close(static_cast<UCalendar*>(calendar));
}

std::int32_t Get(const void* calendar, std::int32_t field, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucal_get(static_cast<const UCalendar*>(calendar), static_cast<UCalendarDateFields>(field), local);
    });
}

std::int32_t GetAttribute(const void* calendar, std::int32_t attribute) {
    return ucal_getAttribute(static_cast<const UCalendar*>(calendar), static_cast<UCalendarAttribute>(attribute));
}

std::int32_t GetDayOfWeekType(const void* calendar, std::int32_t dayOfWeek, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return static_cast<std::int32_t>(ucal_getDayOfWeekType(static_cast<const UCalendar*>(calendar),
                                                               static_cast<UCalendarDaysOfWeek>(dayOfWeek), local));
    });
}

void SetMillis(void* calendar, double millis, std::int32_t* status) {
    Call(status, [&](UErrorCode* local) { ucal_setMillis(static_cast<UCalendar*>(calendar), millis, local); });
}

bool SupportsGregorianChange(const void* calendar) {
    UErrorCode status = U_ZERO_ERROR;
    ucal_getGregorianChange(static_cast<const UCalendar*>(calendar), &status);
    return U_SUCCESS(status);
}

void SetGregorianChange(void* calendar, double date, std::int32_t* status) {
    Call(status, [&](UErrorCode* local) { ucal_setGregorianChange(static_cast<UCalendar*>(calendar), date, local); });
}

std::int32_t GetTimeZoneDisplayName(const void* calendar, std::int32_t type, const char* locale, char16_t* result,
                                    std::int32_t capacity, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucal_getTimeZoneDisplayName(static_cast<const UCalendar*>(calendar),
                                           static_cast<UCalendarDisplayNameType>(type), locale, result, capacity, local);
    });
}

std::int32_t GetDefaultTimeZone(char16_t* result, std::int32_t capacity, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucal_getDefaultTimeZone(result, capacity, local); });
}

std::int32_t GetCanonicalTimeZoneID(const char16_t* id, std::int32_t length, char16_t* result, std::int32_t capacity,
                                    std::int8_t* isSystemID, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucal_getCanonicalTimeZoneID(id, length, result, capacity, isSystemID, local);
    });
}

UEnumeration* OpenTimeZoneIDEnumeration(std::int32_t zoneType, const char* region, const std::int32_t* rawOffset,
                                        std::int32_t* status, const char* caller) {
    return Icu::OpenHostEnumeration(
        status,
        [&](UErrorCode* local) {
            return ucal_openTimeZoneIDEnumeration(static_cast<USystemTimeZoneType>(zoneType), region, rawOffset, local);
        },
        caller);
}

UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status,
                                        const char* caller) {
    return Icu::OpenHostEnumeration(
        status,
        [&](UErrorCode* local) { return ucal_getKeywordValuesForLocale("calendar", locale, commonlyUsed, local); },
        caller);
}

}
