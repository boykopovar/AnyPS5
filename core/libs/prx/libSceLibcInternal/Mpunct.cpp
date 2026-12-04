#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

struct MoneyPattern {
    char field[4];
};

template<typename Text> struct MpunctFacet {
    GuestLocale::Facet base;
    const char* grouping;
    Text decimalPoint;
    Text thousandsSep;
    const Text* currency;
    const Text* positiveSign;
    const Text* negativeSign;
    std::int32_t fractionDigits;
    MoneyPattern positivePattern;
    MoneyPattern negativePattern;
    bool international;
};

static_assert(sizeof(MoneyPattern) == 4);
static_assert(offsetof(MpunctFacet<char>, grouping) == 0x10);
static_assert(offsetof(MpunctFacet<char>, decimalPoint) == 0x18);
static_assert(offsetof(MpunctFacet<char>, thousandsSep) == 0x19);
static_assert(offsetof(MpunctFacet<char>, currency) == 0x20);
static_assert(offsetof(MpunctFacet<char>, positiveSign) == 0x28);
static_assert(offsetof(MpunctFacet<char>, negativeSign) == 0x30);
static_assert(offsetof(MpunctFacet<char>, fractionDigits) == 0x38);
static_assert(offsetof(MpunctFacet<char>, positivePattern) == 0x3c);
static_assert(offsetof(MpunctFacet<char>, negativePattern) == 0x40);
static_assert(offsetof(MpunctFacet<char>, international) == 0x44);

static_assert(offsetof(MpunctFacet<std::uint16_t>, thousandsSep) == 0x1a);
static_assert(offsetof(MpunctFacet<std::uint16_t>, currency) == 0x20);
static_assert(offsetof(MpunctFacet<std::uint16_t>, fractionDigits) == 0x38);
static_assert(offsetof(MpunctFacet<std::uint16_t>, international) == 0x44);

template<typename Text> MpunctFacet<Text> ReadMpunct(const MpunctFacet<Text>* self, const char* name) {
    if (self == nullptr) throw std::invalid_argument(name);
    MpunctFacet<Text> facet{};
    if (!GuestCopyIn_nid_no_patch(&facet, self, sizeof(facet))) throw std::invalid_argument(name);
    return facet;
}

}

extern "C" {

char APS5_VABI _ZNKSt7_MpunctIcE16do_decimal_pointEv_nid_postfix(const MpunctFacet<char>* self) {
    return ReadMpunct(self, "_Mpunct<char>: null facet").decimalPoint;
}

char APS5_VABI _ZNKSt7_MpunctIcE16do_thousands_sepEv_nid_postfix(const MpunctFacet<char>* self) {
    return ReadMpunct(self, "_Mpunct<char>: null facet").thousandsSep;
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE11do_groupingEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self) {
    return LibcAssignCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<char>: null facet").grouping);
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE14do_curr_symbolEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self) {
    return LibcAssignCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<char>: null facet").currency);
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE16do_positive_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self) {
    return LibcAssignCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<char>: null facet").positiveSign);
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE16do_negative_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self) {
    return LibcAssignCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<char>: null facet").negativeSign);
}

int APS5_VABI _ZNKSt7_MpunctIcE14do_frac_digitsEv_nid_postfix(const MpunctFacet<char>* self) {
    return ReadMpunct(self, "_Mpunct<char>: null facet").fractionDigits;
}

MoneyPattern APS5_VABI _ZNKSt7_MpunctIcE13do_pos_formatEv_nid_postfix(const MpunctFacet<char>* self) {
    return ReadMpunct(self, "_Mpunct<char>: null facet").positivePattern;
}

MoneyPattern APS5_VABI _ZNKSt7_MpunctIcE13do_neg_formatEv_nid_postfix(const MpunctFacet<char>* self) {
    return ReadMpunct(self, "_Mpunct<char>: null facet").negativePattern;
}

std::uint16_t APS5_VABI _ZNKSt7_MpunctIwE16do_decimal_pointEv_nid_postfix(const MpunctFacet<std::uint16_t>* self) {
    return ReadMpunct(self, "_Mpunct<wchar_t>: null facet").decimalPoint;
}

std::uint16_t APS5_VABI _ZNKSt7_MpunctIwE16do_thousands_sepEv_nid_postfix(const MpunctFacet<std::uint16_t>* self) {
    return ReadMpunct(self, "_Mpunct<wchar_t>: null facet").thousandsSep;
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE11do_groupingEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self) {
    return LibcAssignCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<wchar_t>: null facet").grouping);
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE14do_curr_symbolEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self) {
    return LibcAssignWideCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<wchar_t>: null facet").currency);
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE16do_positive_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self) {
    return LibcAssignWideCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<wchar_t>: null facet").positiveSign);
}

GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE16do_negative_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self) {
    return LibcAssignWideCString_nid_no_patch(result, ReadMpunct(self, "_Mpunct<wchar_t>: null facet").negativeSign);
}

int APS5_VABI _ZNKSt7_MpunctIwE14do_frac_digitsEv_nid_postfix(const MpunctFacet<std::uint16_t>* self) {
    return ReadMpunct(self, "_Mpunct<wchar_t>: null facet").fractionDigits;
}

MoneyPattern APS5_VABI _ZNKSt7_MpunctIwE13do_pos_formatEv_nid_postfix(const MpunctFacet<std::uint16_t>* self) {
    return ReadMpunct(self, "_Mpunct<wchar_t>: null facet").positivePattern;
}

MoneyPattern APS5_VABI _ZNKSt7_MpunctIwE13do_neg_formatEv_nid_postfix(const MpunctFacet<std::uint16_t>* self) {
    return ReadMpunct(self, "_Mpunct<wchar_t>: null facet").negativePattern;
}

}
