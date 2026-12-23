#include "prx/libSceIcu/CalendarBackend.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "unicode/ucal.h"
#include "unicode/udata.h"
#include <cstdint>

namespace Icu::CalendarBackend {

namespace {

bool HasResource(const char* package, const char* name) {
    UErrorCode status = U_ZERO_ERROR;
    UDataMemory* memory = udata_open(package, "res", name, &status);
    if (U_FAILURE(status)) return false;
    udata_close(memory);
    return true;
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

bool HasZoneNames() {
    return HasResource(U_ICUDATA_NAME U_TREE_SEPARATOR_STRING "zone", "root");
}

void* Open(const char16_t* zone, std::int32_t zoneLength, const char* locale, std::int32_t type, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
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
