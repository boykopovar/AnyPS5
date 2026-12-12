#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

extern "C" {
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt10moneypunctIcLb0EE2idE_nid_postfix;
extern std::uint64_t _ZNSt10moneypunctIcLb1EE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t Left = 0x2;
constexpr std::int32_t Internal = 0x8;
constexpr std::int32_t ShowBase = 0x80;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "char money_put: %s\n", message);
    std::abort();
}

template <typename Function>
bool Throws(Function&& function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

struct NarrowStream {
    GuestLocale::Streambuf buffer{};
    char* putNext = nullptr;
    char* putEnd = nullptr;
    std::string accepted;
    bool fail = false;
};

int APS5_VABI NarrowOverflow(GuestLocale::Streambuf* self, int character) {
    auto* stream = reinterpret_cast<NarrowStream*>(self);
    if (stream->fail) return -1;
    stream->accepted.push_back(static_cast<char>(character));
    return character & 0xff;
}

const GuestLocale::StreambufVtable g_narrowVtable{{}, NarrowOverflow};

void BindNarrow(NarrowStream& stream, bool fail = false) {
    stream.buffer.vtable = &g_narrowVtable;
    stream.buffer.putNext = &stream.putNext;
    stream.buffer.putEnd = &stream.putEnd;
    stream.fail = fail;
}

void APS5_VABI FacetNop(GuestLocale::Facet*) {}
void APS5_VABI FacetDelete(GuestLocale::Facet*) {}
void APS5_VABI FacetRetain(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI FacetRelease(GuestLocale::Facet*) { return nullptr; }

bool g_widenZero = false;

char WidenOne(char character) {
    return g_widenZero && character == '0' ? 'O' : character;
}

char APS5_VABI Widen(const GuestLocale::Facet*, char character) {
    return WidenOne(character);
}

const char* APS5_VABI WidenRange(const GuestLocale::Facet*, const char* first, const char* last, char* destination) {
    for (; first != last; ++first, ++destination) *destination = WidenOne(*first);
    return last;
}

const GuestLocale::CtypeVtable g_ctypeVtable{
    {FacetNop, FacetDelete, FacetRetain, FacetRelease},
    {nullptr, nullptr, nullptr, nullptr},
    Widen,
    WidenRange,
    nullptr,
    nullptr};

using MpunctText = GuestLocale::String* (APS5_VABI*)(GuestLocale::String* result, const GuestLocale::Facet* self);

struct CharMpunctVtable {
    GuestLocale::FacetVtable facet;
    char (APS5_VABI *decimalPoint)(const GuestLocale::Facet* self);
    char (APS5_VABI *thousandsSep)(const GuestLocale::Facet* self);
    MpunctText grouping;
    MpunctText currencySymbol;
    MpunctText positiveSign;
    MpunctText negativeSign;
    int (APS5_VABI *fractionDigits)(const GuestLocale::Facet* self);
    GuestLocale::MoneyPattern (APS5_VABI *positiveFormat)(const GuestLocale::Facet* self);
    GuestLocale::MoneyPattern (APS5_VABI *negativeFormat)(const GuestLocale::Facet* self);
};

struct Punctuation {
    char decimalPoint;
    char thousandsSep;
    std::string grouping;
    std::string symbol;
    std::string positiveSign;
    std::string negativeSign;
    int fractionDigits;
    std::array<char, 4> positiveFormat;
    std::array<char, 4> negativeFormat;
};

struct TestMpunct {
    GuestLocale::Facet base;
    const Punctuation* fields;
};

const Punctuation& Fields(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const TestMpunct*>(self)->fields;
}

GuestLocale::MoneyPattern Pattern(const std::array<char, 4>& fields) {
    GuestLocale::MoneyPattern pattern{};
    std::memcpy(pattern.field, fields.data(), sizeof(pattern.field));
    return pattern;
}

char APS5_VABI PunctDecimalPoint(const GuestLocale::Facet* self) { return Fields(self).decimalPoint; }
char APS5_VABI PunctThousandsSep(const GuestLocale::Facet* self) { return Fields(self).thousandsSep; }
GuestLocale::String* APS5_VABI PunctGrouping(GuestLocale::String* result, const GuestLocale::Facet* self) { return LibcAssignCString_nid_no_patch(result, Fields(self).grouping.c_str()); }
GuestLocale::String* APS5_VABI PunctSymbol(GuestLocale::String* result, const GuestLocale::Facet* self) { return LibcAssignCString_nid_no_patch(result, Fields(self).symbol.c_str()); }
GuestLocale::String* APS5_VABI PunctPositiveSign(GuestLocale::String* result, const GuestLocale::Facet* self) { return LibcAssignCString_nid_no_patch(result, Fields(self).positiveSign.c_str()); }
GuestLocale::String* APS5_VABI PunctNegativeSign(GuestLocale::String* result, const GuestLocale::Facet* self) { return LibcAssignCString_nid_no_patch(result, Fields(self).negativeSign.c_str()); }
int APS5_VABI PunctFractionDigits(const GuestLocale::Facet* self) { return Fields(self).fractionDigits; }
GuestLocale::MoneyPattern APS5_VABI PunctPositiveFormat(const GuestLocale::Facet* self) { return Pattern(Fields(self).positiveFormat); }
GuestLocale::MoneyPattern APS5_VABI PunctNegativeFormat(const GuestLocale::Facet* self) { return Pattern(Fields(self).negativeFormat); }

const CharMpunctVtable g_mpunctVtable{
    {FacetNop, FacetDelete, FacetRetain, FacetRelease},
    PunctDecimalPoint, PunctThousandsSep, PunctGrouping, PunctSymbol, PunctPositiveSign, PunctNegativeSign,
    PunctFractionDigits, PunctPositiveFormat, PunctNegativeFormat};

Punctuation g_local{',', '.', "\3", "EUR", "", "-", 2, {'+', 'v', ' ', '$'}, {'+', 'v', ' ', '$'}};
const Punctuation g_international{'.', ',', "", "EUR ", "", "()", 2, {'+', '$', 'v', 'x'}, {'+', '$', 'v', 'x'}};

struct Locale {
    GuestLocale::Facet ctype{};
    TestMpunct local{};
    TestMpunct international{};
    std::vector<GuestLocale::Facet*> facets;
    GuestLocale::Implementation implementation{};
    GuestLocale::Implementation* pointer = nullptr;
};

void Build(Locale& locale, bool withMoneypunct) {
    const std::uint64_t ctypeId = _ZNSt5ctypeIcE2idE_nid_postfix;
    const std::uint64_t localId = _ZNSt10moneypunctIcLb0EE2idE_nid_postfix;
    const std::uint64_t internationalId = _ZNSt10moneypunctIcLb1EE2idE_nid_postfix;
    locale.ctype = GuestLocale::Facet{&g_ctypeVtable.facet, 1, 0};
    locale.local = TestMpunct{{&g_mpunctVtable.facet, 1, 0}, &g_local};
    locale.international = TestMpunct{{&g_mpunctVtable.facet, 1, 0}, &g_international};
    locale.facets.assign((withMoneypunct ? std::max({ctypeId, localId, internationalId}) : ctypeId) + 1, nullptr);
    locale.facets[ctypeId] = &locale.ctype;
    if (withMoneypunct) {
        locale.facets[localId] = &locale.local.base;
        locale.facets[internationalId] = &locale.international.base;
    }
    locale.implementation = GuestLocale::Implementation{{nullptr, 1, 0}, locale.facets.data(), locale.facets.size(), 0, false, "C"};
    locale.pointer = &locale.implementation;
}

using PutLongDouble = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, bool, GuestLocale::IosBase*, char, long double);
using PutDigits = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, bool, GuestLocale::IosBase*, char, const GuestLocale::String*);
using PutField = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, bool, GuestLocale::IosBase*, char, bool, GuestLocale::String*, char);

const PutLongDouble DoPutLongDouble = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix;
const PutDigits DoPutDigits = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basecRKSs_nid_postfix;
const PutField PutMoneyField = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE8_PutmfldES3_bRSt8ios_basecbSsc_nid_postfix;

template <typename Call>
std::string Run(Locale& locale, std::int32_t flags, std::int32_t width, Call&& call) {
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.width = width;
    ios.locale = &locale.pointer;
    NarrowStream stream;
    BindNarrow(stream);
    const GuestLocale::OutputIterator out = call(GuestLocale::OutputIterator{false, &stream.buffer}, &ios);
    Require(!out.failed && out.buffer == &stream.buffer, "do_put returns the iterator it wrote through");
    Require(ios.width == 0, "do_put resets the stream width");
    return stream.accepted;
}

std::string PutUnits(Locale& locale, bool international, std::int32_t flags, std::int32_t width, long double units) {
    return Run(locale, flags, width, [&](GuestLocale::OutputIterator out, GuestLocale::IosBase* ios) {
        return DoPutLongDouble(nullptr, out, international, ios, '*', units);
    });
}

std::string PutText(Locale& locale, bool international, std::int32_t flags, const char* digits) {
    GuestLocale::String text{};
    LibcAssignCString_nid_no_patch(&text, digits);
    std::string result = Run(locale, flags, 0, [&](GuestLocale::OutputIterator out, GuestLocale::IosBase* ios) {
        return DoPutDigits(nullptr, out, international, ios, '*', &text);
    });
    if (text.capacity > GuestLocale::StringInlineCapacity) LibcReleaseStringStorage_nid_no_patch(&text);
    return result;
}

void CheckLongDouble(Locale& locale) {
    Require(PutUnits(locale, false, ShowBase, 0, 123456.0L) == "1.234,56*EUR", "long double: grouping, decimal point, space and symbol");
    Require(PutUnits(locale, false, ShowBase, 0, -123456.0L) == "-1.234,56*EUR", "long double: negative sign");
    Require(PutUnits(locale, false, 0, 0, 123456789.0L) == "1.234.567,89*", "long double: repeated last group, no symbol without showbase");
    Require(PutUnits(locale, false, 0, 0, 5.0L) == "0,05*", "long double: pads the fraction with zeros");
    Require(PutUnits(locale, false, 0, 0, 0.4L) == "0,00*", "long double: rounds to whole units");
    Require(PutUnits(locale, false, 0, 0, 12.7L) == "0,13*", "long double: rounds to the nearest unit");
    Require(PutUnits(locale, false, ShowBase, 16, 123456.0L) == "****1.234,56*EUR", "long double: right adjustment by default");
    Require(PutUnits(locale, false, ShowBase | Left, 16, 123456.0L) == "1.234,56*EUR****", "long double: left adjustment");
    Require(PutUnits(locale, false, ShowBase | Internal, 16, 123456.0L) == "1.234,56*****EUR", "long double: internal fill at the space field");
    Require(PutUnits(locale, false, ShowBase, 4, 123456.0L) == "1.234,56*EUR", "long double: a width below the length adds no fill");
    Require(PutUnits(locale, true, ShowBase, 0, -1234567.0L) == "(EUR 12345.67)", "long double: international facet, two-character sign");
    Require(PutUnits(locale, true, 0, 0, 1234567.0L) == "12345.67", "long double: international facet without grouping");
    g_widenZero = true;
    Require(PutUnits(locale, false, 0, 0, 5.0L) == "O,O5*", "long double: digits and padding come from ctype<char>::widen");
    g_widenZero = false;
    g_local.fractionDigits = -2;
    Require(PutUnits(locale, false, 0, 0, 5.0L) == "0,05*", "long double: a negative frac_digits counts by its magnitude");
    g_local.fractionDigits = 0;
    Require(PutUnits(locale, false, 0, 0, 1234.0L) == "1.234*", "long double: no decimal point without fraction digits");
    g_local.fractionDigits = 2;
}

void CheckDigits(Locale& locale) {
    Require(PutText(locale, false, ShowBase, "123456") == "1.234,56*EUR", "string: digits");
    Require(PutText(locale, false, 0, "-123456") == "-1.234,56*", "string: leading minus");
    Require(PutText(locale, false, 0, "12a34") == "0,12*", "string: stops at the first non-digit");
    Require(PutText(locale, false, 0, "") == "0,00*", "string: an empty string is zero");
    Require(PutText(locale, false, 0, "-") == "-0,00*", "string: a lone minus is negative zero");
    Require(PutText(locale, false, 0, "1-2") == "0,01*", "string: a later minus ends the digits");
    Require(PutText(locale, true, ShowBase, "-1234567") == "(EUR 12345.67)", "string: international facet");
    Require(PutText(locale, false, 0, "12345678901234567890123") == "123.456.789.012.345.678.901,23*", "string: digits beyond the inline buffer");
}

void CheckField(Locale& locale) {
    GuestLocale::String value{};
    LibcAssignCString_nid_no_patch(&value, "42");
    const std::string positive = Run(locale, 0, 0, [&](GuestLocale::OutputIterator out, GuestLocale::IosBase* ios) {
        return PutMoneyField(nullptr, out, false, ios, '#', false, &value, '0');
    });
    Require(positive == "0,42#", "_Putmfld formats the digits it is given");
    const std::string negative = Run(locale, 0, 0, [&](GuestLocale::OutputIterator out, GuestLocale::IosBase* ios) {
        return PutMoneyField(nullptr, out, false, ios, '#', true, &value, '0');
    });
    Require(negative == "-0,42#", "_Putmfld uses the negative sign and format");
}

void CheckErrors(Locale& locale) {
    Locale withoutMoneypunct;
    Build(withoutMoneypunct, false);
    Require(Throws([&] { PutUnits(withoutMoneypunct, false, 0, 0, 1.0L); }), "a locale without moneypunct<char, false> throws");
    Require(Throws([&] { PutUnits(withoutMoneypunct, true, 0, 0, 1.0L); }), "a locale without moneypunct<char, true> throws");
    NarrowStream stream;
    BindNarrow(stream);
    GuestLocale::IosBase noLocale{};
    Require(Throws([&] { DoPutLongDouble(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, false, &noLocale, '*', 1.0L); }), "a stream without a locale throws");
    GuestLocale::IosBase ios{};
    ios.locale = &locale.pointer;
    Require(Throws([&] { DoPutDigits(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, false, &ios, '*', nullptr); }), "a null digit string throws");
    Require(Throws([&] { PutMoneyField(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, false, &ios, '*', false, nullptr, '0'); }), "_Putmfld with a null value throws");
    NarrowStream failing;
    BindNarrow(failing, true);
    ios.width = 10;
    const GuestLocale::OutputIterator out = DoPutLongDouble(nullptr, GuestLocale::OutputIterator{false, &failing.buffer}, false, &ios, '*', 5.0L);
    Require(out.failed, "a failing overflow marks the iterator failed");
    Require(ios.width == 0, "the width is reset after a failing overflow");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    const std::uint64_t savedCtype = _ZNSt5ctypeIcE2idE_nid_postfix;
    const std::uint64_t savedLocal = _ZNSt10moneypunctIcLb0EE2idE_nid_postfix;
    const std::uint64_t savedInternational = _ZNSt10moneypunctIcLb1EE2idE_nid_postfix;
    if (_ZNSt5ctypeIcE2idE_nid_postfix == 0) _ZNSt5ctypeIcE2idE_nid_postfix = 1;
    _ZNSt10moneypunctIcLb0EE2idE_nid_postfix = _ZNSt5ctypeIcE2idE_nid_postfix + 1;
    _ZNSt10moneypunctIcLb1EE2idE_nid_postfix = _ZNSt5ctypeIcE2idE_nid_postfix + 2;
    Locale locale;
    Build(locale, true);
    CheckLongDouble(locale);
    CheckDigits(locale);
    CheckField(locale);
    CheckErrors(locale);
    _ZNSt5ctypeIcE2idE_nid_postfix = savedCtype;
    _ZNSt10moneypunctIcLb0EE2idE_nid_postfix = savedLocal;
    _ZNSt10moneypunctIcLb1EE2idE_nid_postfix = savedInternational;
    std::puts("libc internal char money_put checks passed");
    return 0;
}
