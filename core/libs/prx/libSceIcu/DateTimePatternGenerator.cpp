#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdint>

extern "C" {

void APS5_VABI udatpg_close_nid_postfix(UDateTimePatternGenerator* dtpg) {
    if (!dtpg) {
        return;
    }
    Icu::DateTimePatternGeneratorClose(dtpg);
}

std::int32_t APS5_VABI udatpg_getBestPattern_nid_postfix(UDateTimePatternGenerator* dtpg, const char16_t* skeleton, std::int32_t length,
                                                         char16_t* bestPattern, std::int32_t capacity, std::int32_t* status) {
    if (Icu::Failure(status)) {
        return 0;
    }
    if (!dtpg || (!skeleton && length != 0)) {
        *status = Icu::IllegalArgument;
        return 0;
    }
    return Icu::DateTimePatternGeneratorGetBestPattern(dtpg, skeleton, length, bestPattern, capacity, status);
}

std::int32_t APS5_VABI udatpg_getBestPatternWithOptions_nid_postfix(
    UDateTimePatternGenerator* dtpg,
    const char16_t* skeleton,
    std::int32_t length,
    UDateTimePatternMatchOptions options,
    char16_t* bestPattern,
    std::int32_t capacity,
    std::int32_t* pErrorCode) {
    if (Icu::Failure(pErrorCode)) {
        return 0;
    }
    if (!dtpg || (!skeleton && length != 0)) {
        *pErrorCode = Icu::IllegalArgument;
        return 0;
    }
    return Icu::DateTimePatternGeneratorGetBestPatternWithOptions(dtpg, skeleton, length, options, bestPattern, capacity, pErrorCode);
}

std::int32_t APS5_VABI udatpg_getFieldDisplayName_nid_postfix(const UDateTimePatternGenerator* dtpg,
                                                                        std::int32_t field,
                                                                        std::int32_t width,
                                                                        char16_t* fieldName,
                                                                        std::int32_t capacity,
                                                                        std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if (!dtpg || (fieldName == nullptr ? capacity != 0 : capacity < 0)) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    return Icu::DateTimePatternGeneratorGetFieldDisplayName(dtpg, field, width, fieldName, capacity, status);
}

std::int32_t APS5_VABI udatpg_getSkeleton_nid_postfix(UDateTimePatternGenerator* dtpg, const char16_t* pattern, std::int32_t length,
                                                     char16_t* skeleton, std::int32_t capacity, std::int32_t* errorCode) {
    if (Icu::Failure(errorCode)) return 0;
    if (!dtpg || (!pattern && length != 0)) {
        *errorCode = Icu::IllegalArgument;
        return 0;
    }
    return Icu::DateTimePatternGeneratorGetSkeleton(dtpg, pattern, length, skeleton, capacity, errorCode);
}

UDateTimePatternGenerator* APS5_VABI udatpg_open_nid_postfix(const char* locale, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return static_cast<UDateTimePatternGenerator*>(Icu::DateTimePatternGeneratorOpen(locale, status));
}

}
