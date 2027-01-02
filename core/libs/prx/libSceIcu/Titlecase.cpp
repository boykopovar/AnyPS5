#include "prx/libSceIcu/Titlecase.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "unicode/ubrk.h"
#include "unicode/ustring.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace {

constexpr std::size_t LocaleNameLimit = 65536;

}

extern "C" {

std::int32_t APS5_VABI u_strToTitle_nid_postfix(char16_t* destination, std::int32_t capacity, const char16_t* source,
                                                std::int32_t length, void* iterator, const char* locale, std::int32_t* error) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t incoming = U_ZERO_ERROR;
    if (!GuestCopyIn_nid_no_patch(&incoming, error, sizeof(incoming))) GuestFault_nid_no_patch(__func__);
    auto status = static_cast<UErrorCode>(incoming);
    std::string name;
    if (U_SUCCESS(status)) {
        if (!locale) name = Icu::DefaultLocaleName();
        else if (CopyGuestString_nid_no_patch(locale, LocaleNameLimit, name) != 0) GuestFault_nid_no_patch(__func__);
    }
    const auto result = u_strToTitle(destination, capacity, source, length, static_cast<UBreakIterator*>(iterator), name.c_str(), &status);
    const auto outgoing = static_cast<std::int32_t>(status);
    if (outgoing != incoming && !GuestCopyOut_nid_no_patch(error, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(__func__);
    return result;
}

}
