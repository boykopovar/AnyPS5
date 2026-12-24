#pragma once
#include <cstdint>
#include <initializer_list>

struct UEnumeration;

namespace Icu::CalendarBackend {

bool HasResources(std::initializer_list<const char*> names);
bool HasCalendarNames();
bool HasZoneNames();
bool HasLikelySubtags();
bool UseHostZone(const char* setting);
void UseDefaultLocale(const char* locale);
bool SupportsGregorianChange(const void* calendar);
void* Open(const char16_t* zone, std::int32_t zoneLength, const char* locale, std::int32_t type, std::int32_t* status);
void* Clone(const void* calendar, std::int32_t* status);
void Close(void* calendar);
std::int32_t Get(const void* calendar, std::int32_t field, std::int32_t* status);
std::int32_t GetAttribute(const void* calendar, std::int32_t attribute);
std::int32_t GetDayOfWeekType(const void* calendar, std::int32_t dayOfWeek, std::int32_t* status);
void SetMillis(void* calendar, double millis, std::int32_t* status);
void SetGregorianChange(void* calendar, double date, std::int32_t* status);
std::int32_t GetTimeZoneDisplayName(const void* calendar, std::int32_t type, const char* locale, char16_t* result,
                                    std::int32_t capacity, std::int32_t* status);
std::int32_t GetDefaultTimeZone(char16_t* result, std::int32_t capacity, std::int32_t* status);
std::int32_t GetCanonicalTimeZoneID(const char16_t* id, std::int32_t length, char16_t* result, std::int32_t capacity,
                                    std::int8_t* isSystemID, std::int32_t* status);
UEnumeration* OpenTimeZoneIDEnumeration(std::int32_t zoneType, const char* region, const std::int32_t* rawOffset,
                                        std::int32_t* status, const char* caller);
UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status,
                                        const char* caller);

}
