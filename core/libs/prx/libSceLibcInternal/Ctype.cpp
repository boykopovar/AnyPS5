#include "prx/libSceLibcInternal/include/Ctype.hpp"
#include "prx/libSceLibcInternal/include/RuntimeInternals.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/WideCharacterFacets.hpp"
#include <cstdint>

extern "C" {

std::uint16_t APS5_VABI _ZNKSt5ctypeIwE10do_tolowerEw_nid_postfix(const GuestLocale::Facet* self, std::uint16_t character) {
    return LibcWideCtypeTolower_nid_no_patch(self, character);
}

const std::uint16_t* APS5_VABI _ZNKSt5ctypeIwE10do_tolowerEPwPKw_nid_postfix(const GuestLocale::Facet* self, std::uint16_t* first, const std::uint16_t* last) {
    return LibcWideCtypeTolowerRange_nid_no_patch(self, first, last);
}

std::uint16_t APS5_VABI _ZNKSt5ctypeIwE8do_widenEc_nid_postfix(const GuestLocale::Facet* self, char character) {
    return LibcWideCtypeWiden_nid_no_patch(self, character);
}

const char* APS5_VABI _ZNKSt5ctypeIwE8do_widenEPKcS2_Pw_nid_postfix(const GuestLocale::Facet* self, const char* first, const char* last, std::uint16_t* destination) {
    return LibcWideCtypeWidenRange_nid_no_patch(self, first, last, destination);
}

char APS5_VABI _ZNKSt5ctypeIwE9do_narrowEwc_nid_postfix(const GuestLocale::Facet* self, std::uint16_t character, char fallback) {
    return LibcWideCtypeNarrow_nid_no_patch(self, character, fallback);
}

const std::uint16_t* APS5_VABI _ZNKSt5ctypeIwE9do_narrowEPKwS2_cPc_nid_postfix(const GuestLocale::Facet* self, const std::uint16_t* first, const std::uint16_t* last, char fallback, char* destination) {
    return LibcWideCtypeNarrowRange_nid_no_patch(self, first, last, fallback, destination);
}

const short* APS5_VABI _Getctyptab_nid_postfix() {
    return _Getpctype_nid_no_patch();
}

}
