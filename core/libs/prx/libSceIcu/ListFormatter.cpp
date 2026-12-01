#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdint>

extern "C" {

void APS5_VABI ulistfmt_close_nid_postfix(UListFormatter* listfmt) {
    if (!listfmt) return;
    Icu::ListFormatterClose(listfmt);
}

void APS5_VABI ulistfmt_closeResult_nid_postfix(UFormattedList* result) {
    if (!result) return;
    Icu::ListFormatterCloseResult(result);
}

std::int32_t APS5_VABI ulistfmt_format_nid_postfix(const UListFormatter* listfmt, const char16_t* const strings[],
                                                   const std::int32_t* stringLengths, std::int32_t stringCount, char16_t* result,
                                                   std::int32_t resultCapacity, std::int32_t* status) {
    if (Icu::Failure(status)) return -1;
    if ((result == nullptr) ? resultCapacity != 0 : resultCapacity < 0) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    if (!listfmt || stringCount < 0 || (strings == nullptr && stringCount > 0)) {
        *status = Icu::IllegalArgument;
        return -1;
    }
    return Icu::ListFormatterFormat(listfmt, strings, stringLengths, stringCount, result, resultCapacity, status);
}

void APS5_VABI ulistfmt_formatStringsToResult_nid_postfix(const UListFormatter* listfmt, const char16_t* const strings[],
                                                          const std::int32_t* stringLengths, std::int32_t stringCount, UFormattedList* uresult,
                                                          std::int32_t* status) {
    if (Icu::Failure(status)) return;
    if (!listfmt || !uresult || stringCount < 0 || (strings == nullptr && stringCount > 0)) {
        *status = Icu::IllegalArgument;
        return;
    }
    Icu::ListFormatterFormatStringsToResult(listfmt, strings, stringLengths, stringCount, uresult, status);
}

UListFormatter* APS5_VABI ulistfmt_openForType_nid_postfix(const char* locale, UListFormatterType type, UListFormatterWidth width,
                                                           std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return static_cast<UListFormatter*>(Icu::ListFormatterOpenForType(locale, type, width, status));
}

UFormattedList* APS5_VABI ulistfmt_openResult_nid_postfix(std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return static_cast<UFormattedList*>(Icu::ListFormatterOpenResult(status));
}

const UFormattedValue* APS5_VABI ulistfmt_resultAsValue_nid_postfix(const UFormattedList* result, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    if (!result) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    return static_cast<const UFormattedValue*>(Icu::ListFormatterResultAsValue(result, status));
}

}
