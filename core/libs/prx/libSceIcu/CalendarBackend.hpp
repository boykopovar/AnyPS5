#pragma once
#include <cstdint>
#include <initializer_list>

struct UEnumeration;

namespace Icu::CalendarBackend {

bool HasResources(std::initializer_list<const char*> names);
void* Open(const char16_t* zone, std::int32_t zoneLength, const char* locale, std::int32_t type, std::int32_t* status);
void* Clone(const void* calendar, std::int32_t* status);
void Close(void* calendar);
std::int32_t Get(const void* calendar, std::int32_t field, std::int32_t* status);
std::int32_t GetAttribute(const void* calendar, std::int32_t attribute);
std::int32_t GetDayOfWeekType(const void* calendar, std::int32_t dayOfWeek, std::int32_t* status);
void SetMillis(void* calendar, double millis, std::int32_t* status);
void SetGregorianChange(void* calendar, double date, std::int32_t* status);
UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status,
                                        const char* caller);

}
