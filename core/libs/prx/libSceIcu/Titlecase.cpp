#include "prx/libSceIcu/Titlecase.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "unicode/ubrk.h"
#include "unicode/ustring.h"
#include <cstdint>

extern "C" {

std::int32_t APS5_VABI u_strToTitle_nid_postfix(char16_t* destination, std::int32_t capacity, const char16_t* source,
                                                std::int32_t length, void* iterator, const char* locale, std::int32_t* error) {
    if (!error) APS5_INVALID_ARG_EX;
    auto status = static_cast<UErrorCode>(*error);
    if (!locale && U_SUCCESS(status)) locale = Icu::DefaultLocaleName();
    auto result = u_strToTitle(destination, capacity, source, length, static_cast<UBreakIterator*>(iterator), locale, &status);
    *error = status;
    return result;
}

}
