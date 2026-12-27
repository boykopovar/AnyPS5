#include "prx/libSceIcu/CurrencyRegistry.hpp"
#include "prx/libSceIcu/DateTimePatternGeneratorBackend.hpp"
#include "unicode/udatpg.h"
#include "unicode/uloc.h"
#include <cstdint>

namespace Icu::DateTimePatternGeneratorBackend {

bool SetDefaultLocale(const char* locale) {
    UErrorCode status = U_ZERO_ERROR;
    uloc_setDefault(locale, &status);
    return U_SUCCESS(status);
}

void* Open(const char* locale, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const auto registrations = Icu::KeepCurrencyRegistrations();
    UDateTimePatternGenerator* generator = udatpg_open(locale, &local);
    *status = static_cast<std::int32_t>(local);
    return generator;
}

void Close(void* generator) {
    udatpg_close(static_cast<UDateTimePatternGenerator*>(generator));
}

bool KnownField(std::int32_t field, std::int32_t width) {
    return field >= UDATPG_ERA_FIELD && field < UDATPG_FIELD_COUNT && width >= UDATPG_WIDE && width <= UDATPG_NARROW;
}

std::int32_t GetBestPattern(void* generator, const char16_t* skeleton, std::int32_t length, std::int32_t options,
                            char16_t* bestPattern, std::int32_t capacity, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t result = udatpg_getBestPatternWithOptions(
        static_cast<UDateTimePatternGenerator*>(generator), skeleton, length,
        static_cast<UDateTimePatternMatchOptions>(options), bestPattern, capacity, &local);
    *status = static_cast<std::int32_t>(local);
    return result;
}

std::int32_t GetFieldDisplayName(const void* generator, std::int32_t field, std::int32_t width, char16_t* fieldName,
                                 std::int32_t capacity, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t result = udatpg_getFieldDisplayName(
        static_cast<const UDateTimePatternGenerator*>(generator), static_cast<UDateTimePatternField>(field),
        static_cast<UDateTimePGDisplayWidth>(width), fieldName, capacity, &local);
    *status = static_cast<std::int32_t>(local);
    return result;
}

std::int32_t GetSkeleton(const char16_t* pattern, std::int32_t length, char16_t* skeleton, std::int32_t capacity,
                         std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t result = udatpg_getSkeleton(nullptr, pattern, length, skeleton, capacity, &local);
    *status = static_cast<std::int32_t>(local);
    return result;
}

}
