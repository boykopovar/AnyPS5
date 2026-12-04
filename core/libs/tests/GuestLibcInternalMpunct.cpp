#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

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

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal mpunct: %s\n", message);
    std::abort();
}

std::string ReadNarrow(const GuestLocale::String& string) {
    const char* data = string.capacity > 15 ? string.pointer : string.buffer;
    return {data, string.size};
}

std::u16string ReadWide(const GuestLocale::String& string) {
    const char* data = string.capacity > 7 ? string.pointer : string.buffer;
    std::u16string text(string.size, u'\0');
    std::memcpy(text.data(), data, string.size * sizeof(char16_t));
    return text;
}

template<typename Fn> void ExpectInvalidArgument(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, message);
}

}

extern "C" {
char APS5_VABI _ZNKSt7_MpunctIcE16do_decimal_pointEv_nid_postfix(const MpunctFacet<char>* self);
char APS5_VABI _ZNKSt7_MpunctIcE16do_thousands_sepEv_nid_postfix(const MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE11do_groupingEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE14do_curr_symbolEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE16do_positive_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE16do_negative_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<char>* self);
int APS5_VABI _ZNKSt7_MpunctIcE14do_frac_digitsEv_nid_postfix(const MpunctFacet<char>* self);
MoneyPattern APS5_VABI _ZNKSt7_MpunctIcE13do_pos_formatEv_nid_postfix(const MpunctFacet<char>* self);
MoneyPattern APS5_VABI _ZNKSt7_MpunctIcE13do_neg_formatEv_nid_postfix(const MpunctFacet<char>* self);

std::uint16_t APS5_VABI _ZNKSt7_MpunctIwE16do_decimal_pointEv_nid_postfix(const MpunctFacet<std::uint16_t>* self);
std::uint16_t APS5_VABI _ZNKSt7_MpunctIwE16do_thousands_sepEv_nid_postfix(const MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE11do_groupingEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE14do_curr_symbolEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE16do_positive_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE16do_negative_signEv_nid_postfix(GuestLocale::String* result, const MpunctFacet<std::uint16_t>* self);
int APS5_VABI _ZNKSt7_MpunctIwE14do_frac_digitsEv_nid_postfix(const MpunctFacet<std::uint16_t>* self);
MoneyPattern APS5_VABI _ZNKSt7_MpunctIwE13do_pos_formatEv_nid_postfix(const MpunctFacet<std::uint16_t>* self);
MoneyPattern APS5_VABI _ZNKSt7_MpunctIwE13do_neg_formatEv_nid_postfix(const MpunctFacet<std::uint16_t>* self);
}

int main() {
    MpunctFacet<char> narrow{};
    narrow.grouping = "\x03\x02";
    narrow.decimalPoint = ',';
    narrow.thousandsSep = '.';
    narrow.currency = "EUR";
    narrow.positiveSign = "+";
    narrow.negativeSign = "-";
    narrow.fractionDigits = 2;
    narrow.positivePattern = {{1, 2, 3, 4}};
    narrow.negativePattern = {{4, 3, 2, 1}};
    narrow.international = false;

    Require(_ZNKSt7_MpunctIcE16do_decimal_pointEv_nid_postfix(&narrow) == ',', "char do_decimal_point");
    Require(_ZNKSt7_MpunctIcE16do_thousands_sepEv_nid_postfix(&narrow) == '.', "char do_thousands_sep");
    Require(_ZNKSt7_MpunctIcE14do_frac_digitsEv_nid_postfix(&narrow) == 2, "char do_frac_digits");

    MoneyPattern pos = _ZNKSt7_MpunctIcE13do_pos_formatEv_nid_postfix(&narrow);
    MoneyPattern neg = _ZNKSt7_MpunctIcE13do_neg_formatEv_nid_postfix(&narrow);
    Require(std::memcmp(pos.field, narrow.positivePattern.field, 4) == 0, "char do_pos_format");
    Require(std::memcmp(neg.field, narrow.negativePattern.field, 4) == 0, "char do_neg_format");

    GuestLocale::String s{};
    Require(_ZNKSt7_MpunctIcE11do_groupingEv_nid_postfix(&s, &narrow) == &s && ReadNarrow(s) == "\x03\x02", "char do_grouping");
    Require(_ZNKSt7_MpunctIcE14do_curr_symbolEv_nid_postfix(&s, &narrow) == &s && ReadNarrow(s) == "EUR", "char do_curr_symbol");
    Require(_ZNKSt7_MpunctIcE16do_positive_signEv_nid_postfix(&s, &narrow) == &s && ReadNarrow(s) == "+", "char do_positive_sign");
    Require(_ZNKSt7_MpunctIcE16do_negative_signEv_nid_postfix(&s, &narrow) == &s && ReadNarrow(s) == "-", "char do_negative_sign");

    const std::uint16_t wideCurr[] = {u'U', u'S', u'D', 0};
    const std::uint16_t widePlus[] = {u'+', 0};
    const std::uint16_t wideMinus[] = {u'-', 0};
    MpunctFacet<std::uint16_t> wide{};
    wide.grouping = "\x03";
    wide.decimalPoint = u'.';
    wide.thousandsSep = u',';
    wide.currency = wideCurr;
    wide.positiveSign = widePlus;
    wide.negativeSign = wideMinus;
    wide.fractionDigits = 3;
    wide.positivePattern = {{2, 1, 4, 3}};
    wide.negativePattern = {{3, 4, 1, 2}};
    wide.international = true;

    Require(_ZNKSt7_MpunctIwE16do_decimal_pointEv_nid_postfix(&wide) == u'.', "wchar_t do_decimal_point");
    Require(_ZNKSt7_MpunctIwE16do_thousands_sepEv_nid_postfix(&wide) == u',', "wchar_t do_thousands_sep");
    Require(_ZNKSt7_MpunctIwE14do_frac_digitsEv_nid_postfix(&wide) == 3, "wchar_t do_frac_digits");

    MoneyPattern wpos = _ZNKSt7_MpunctIwE13do_pos_formatEv_nid_postfix(&wide);
    MoneyPattern wneg = _ZNKSt7_MpunctIwE13do_neg_formatEv_nid_postfix(&wide);
    Require(std::memcmp(wpos.field, wide.positivePattern.field, 4) == 0, "wchar_t do_pos_format");
    Require(std::memcmp(wneg.field, wide.negativePattern.field, 4) == 0, "wchar_t do_neg_format");

    Require(_ZNKSt7_MpunctIwE11do_groupingEv_nid_postfix(&s, &wide) == &s && ReadNarrow(s) == "\x03", "wchar_t do_grouping");
    Require(_ZNKSt7_MpunctIwE14do_curr_symbolEv_nid_postfix(&s, &wide) == &s && ReadWide(s) == u"USD", "wchar_t do_curr_symbol");
    Require(_ZNKSt7_MpunctIwE16do_positive_signEv_nid_postfix(&s, &wide) == &s && ReadWide(s) == u"+", "wchar_t do_positive_sign");
    Require(_ZNKSt7_MpunctIwE16do_negative_signEv_nid_postfix(&s, &wide) == &s && ReadWide(s) == u"-", "wchar_t do_negative_sign");

    ExpectInvalidArgument([] { _ZNKSt7_MpunctIcE16do_decimal_pointEv_nid_postfix(nullptr); }, "null char facet");
    ExpectInvalidArgument([] { _ZNKSt7_MpunctIwE16do_decimal_pointEv_nid_postfix(nullptr); }, "null wchar_t facet");

    return 0;
}
