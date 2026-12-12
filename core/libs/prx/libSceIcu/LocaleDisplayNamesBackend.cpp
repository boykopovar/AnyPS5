#include "prx/libSceIcu/LocaleDisplayNamesBackend.hpp"
#include "unicode/uldnames.h"
#include <cstdint>
#include <vector>

namespace Icu::LocaleDisplayNamesBackend {

void* OpenForContext(const char* locale, const std::int32_t* contexts, std::int32_t length, std::int32_t* status) {
    std::vector<UDisplayContext> known;
    for (std::int32_t index = 0; index < length; ++index) {
        const auto value = static_cast<std::uint32_t>(contexts[index]);
        if ((value >> 8) <= UDISPCTX_TYPE_SUBSTITUTE_HANDLING) known.push_back(static_cast<UDisplayContext>(value));
    }
    auto local = static_cast<UErrorCode>(*status);
    ULocaleDisplayNames* names = uldn_openForContext(locale, known.data(), static_cast<std::int32_t>(known.size()), &local);
    *status = static_cast<std::int32_t>(local);
    return names;
}

void Close(void* names) {
    uldn_close(static_cast<ULocaleDisplayNames*>(names));
}

std::int32_t LocaleDisplayName(const void* names, const char* locale, char16_t* result, std::int32_t maxResultSize,
                               std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t length = uldn_localeDisplayName(static_cast<const ULocaleDisplayNames*>(names), locale, result,
                                                       maxResultSize, &local);
    *status = static_cast<std::int32_t>(local);
    return length;
}

std::int32_t ScriptDisplayName(const void* names, const char* script, char16_t* result, std::int32_t maxResultSize,
                               std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t length = uldn_scriptDisplayName(static_cast<const ULocaleDisplayNames*>(names), script, result,
                                                       maxResultSize, &local);
    *status = static_cast<std::int32_t>(local);
    return length;
}

std::int32_t RegionDisplayName(const void* names, const char* region, char16_t* result, std::int32_t maxResultSize,
                               std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t length = uldn_regionDisplayName(static_cast<const ULocaleDisplayNames*>(names), region, result,
                                                       maxResultSize, &local);
    *status = static_cast<std::int32_t>(local);
    return length;
}

std::int32_t KeyValueDisplayName(const void* names, const char* key, const char* value, char16_t* result,
                                 std::int32_t maxResultSize, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const std::int32_t length = uldn_keyValueDisplayName(static_cast<const ULocaleDisplayNames*>(names), key, value,
                                                         result, maxResultSize, &local);
    *status = static_cast<std::int32_t>(local);
    return length;
}

}
