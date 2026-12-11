#include "prx/libSceLibcInternal/libSceLibcInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIwE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosRight = 0x4;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosScientific = 0x800;
constexpr std::int32_t IosFixed = 0x1000;
constexpr std::int32_t IosHexFloat = 0x1800;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "num facet extensions: %s\n", message);
    std::exit(1);
}

void* g_hugeGrouping = nullptr;
bool g_hugeGroupingFreed = false;

void* APS5_VABI TestHeapAllocate(std::size_t bytes) { return std::malloc(bytes); }
void APS5_VABI TestHeapFree(void* pointer) {
    if (pointer != nullptr && pointer == g_hugeGrouping) g_hugeGroupingFreed = true;
    std::free(pointer);
}
void* APS5_VABI TestHeapCalloc(std::size_t count, std::size_t bytes) { return std::calloc(count, bytes); }
void* APS5_VABI TestHeapReallocate(void* pointer, std::size_t bytes) { return std::realloc(pointer, bytes); }
void* APS5_VABI TestHeapAlign(std::size_t, std::size_t bytes) { return std::malloc(bytes); }
void* APS5_VABI TestHeapRealign(void* pointer, std::size_t bytes, std::size_t) { return std::realloc(pointer, bytes); }
int APS5_VABI TestHeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    *pointer = std::malloc(bytes);
    return *pointer == nullptr ? 12 : 0;
}

void RegisterHeap() {
    static std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&TestHeapAllocate);
    heapApi[1] = reinterpret_cast<void*>(&TestHeapFree);
    heapApi[2] = reinterpret_cast<void*>(&TestHeapCalloc);
    heapApi[3] = reinterpret_cast<void*>(&TestHeapReallocate);
    heapApi[4] = reinterpret_cast<void*>(&TestHeapAlign);
    heapApi[5] = reinterpret_cast<void*>(&TestHeapRealign);
    heapApi[6] = reinterpret_cast<void*>(&TestHeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
}

struct CaptureStreambuf {
    GuestLocale::Streambuf buffer;
    std::u16string accepted;
};

int APS5_VABI CaptureOverflow(GuestLocale::Streambuf* self, int element) {
    reinterpret_cast<CaptureStreambuf*>(self)->accepted += static_cast<char16_t>(element);
    return element;
}

const GuestLocale::StreambufVtable g_captureVtable{{}, CaptureOverflow};
char* g_noBuffer = nullptr;

CaptureStreambuf MakeCapture() {
    return CaptureStreambuf{{&g_captureVtable, {}, &g_noBuffer, {}, &g_noBuffer}, {}};
}

std::string Narrow(const std::u16string& text) {
    std::string result;
    for (const char16_t element : text) result += static_cast<char>(element);
    return result;
}

GuestLocale::IosBase MakeIos(std::int32_t flags, std::int32_t width, GuestLocale::Implementation** locale) {
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.precision = 6;
    ios.width = width;
    ios.locale = locale;
    return ios;
}

void APS5_VABI TestFacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI TestFacetRelease(GuestLocale::Facet*) { return nullptr; }
const GuestLocale::FacetVtable g_testFacetVtable{TestFacetNop, TestFacetNop, TestFacetNop, TestFacetRelease};

char APS5_VABI CharDecimal(const GuestLocale::NumpunctFacet* self) { return self->decimalPoint; }
char APS5_VABI CharThousands(const GuestLocale::NumpunctFacet* self) { return self->thousandsSep; }
GuestLocale::String* APS5_VABI CharGrouping(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self) { return LibcAssignCString_nid_no_patch(result, self->grouping); }
GuestLocale::String* APS5_VABI CharFalsename(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self) { return LibcAssignCString_nid_no_patch(result, self->falsename); }
GuestLocale::String* APS5_VABI CharTruename(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self) { return LibcAssignCString_nid_no_patch(result, self->truename); }
const GuestLocale::NumpunctVtable g_charNumpunctVtable{g_testFacetVtable, CharDecimal, CharThousands, CharGrouping, CharFalsename, CharTruename};

GuestLocale::String* APS5_VABI HugeGrouping(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) {
    g_hugeGrouping = _Znwm_nid_postfix(32);
    *result = {};
    result->pointer = static_cast<char*>(g_hugeGrouping);
    result->size = std::string().max_size() + 1;
    result->capacity = 31;
    return result;
}
const GuestLocale::NumpunctVtable g_hugeNumpunctVtable{g_testFacetVtable, CharDecimal, CharThousands, HugeGrouping, CharFalsename, CharTruename};

std::uint16_t APS5_VABI WideDecimal(const GuestLocale::WideNumpunctFacet* self) { return self->decimalPoint; }
std::uint16_t APS5_VABI WideThousands(const GuestLocale::WideNumpunctFacet* self) { return self->thousandsSep; }
GuestLocale::String* APS5_VABI WideGrouping(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self) { return LibcAssignCString_nid_no_patch(result, self->grouping); }
GuestLocale::String* APS5_VABI WideFalsename(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self) { return LibcAssignWideCString_nid_no_patch(result, self->falsename); }
GuestLocale::String* APS5_VABI WideTruename(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self) { return LibcAssignWideCString_nid_no_patch(result, self->truename); }
const std::uint16_t g_wideFalse[] = {'f', 'a', 'l', 's', 'e', 0};
const std::uint16_t g_wideTrue[] = {'t', 'r', 'u', 'e', 0};
const GuestLocale::WideNumpunctVtable g_wideNumpunctVtable{g_testFacetVtable, WideDecimal, WideThousands, WideGrouping, WideFalsename, WideTruename};

std::string PutChar(GuestLocale::IosBase& ios, char fill, const std::string& digits, std::size_t before, std::size_t after, std::size_t trailing) {
    auto capture = MakeCapture();
    GuestLocale::Facet facet{};
    const auto out = _ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcmmmm_nid_postfix(
        &facet, GuestLocale::OutputIterator{false, &capture.buffer}, &ios, fill, digits.c_str(), before, after, trailing, digits.size());
    Require(!out.failed && out.buffer == &capture.buffer, "char _Fput returns the output iterator");
    return Narrow(capture.accepted);
}

std::u16string PutWide(GuestLocale::IosBase& ios, char16_t fill, const std::string& digits, std::size_t before, std::size_t after, std::size_t trailing) {
    auto capture = MakeCapture();
    GuestLocale::Facet facet{};
    const auto out = _ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_FputES3_RSt8ios_basewPKcmmmm_nid_postfix(
        &facet, GuestLocale::OutputIterator{false, &capture.buffer}, &ios, fill, digits.c_str(), before, after, trailing, digits.size());
    Require(!out.failed && out.buffer == &capture.buffer, "wide _Fput returns the output iterator");
    return capture.accepted;
}

std::string PutLibcDouble(GuestLocale::IosBase& ios, char fill, double value) {
    GuestLocale::Facet* facet = nullptr;
    _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&facet, nullptr);
    Require(facet != nullptr, "num_put<char>::_Getcat creates a facet");
    auto capture = MakeCapture();
    reinterpret_cast<const GuestLocale::NumPutVtable*>(facet->vtable)->putDouble(facet, GuestLocale::OutputIterator{false, &capture.buffer}, &ios, fill, value);
    _ZdlPv_nid_postfix(facet);
    return Narrow(capture.accepted);
}

std::string Format(const char* format, double value) {
    char digits[128];
    const int count = std::snprintf(digits, sizeof(digits), format, 6, value);
    return std::string(digits, static_cast<std::size_t>(count));
}

void CompareWithOneSize(GuestLocale::Implementation** locale, std::int32_t flags, const char* format, double value, std::int32_t width, const char* message) {
    auto expectedIos = MakeIos(flags, width, locale);
    const std::string expected = PutLibcDouble(expectedIos, '*', value);
    auto actualIos = MakeIos(flags, width, locale);
    const std::string actual = PutChar(actualIos, '*', Format(format, value), 0, 0, 0);
    Require(actual == expected, message);
    Require(actualIos.width == 0, "_Fput resets the width");
}

void TestFourSizeFput() {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;

    CompareWithOneSize(classic, IosFixed, "%.*f", 1234567.25, 0, "fixed matches one-size _Fput");
    CompareWithOneSize(classic, IosScientific, "%.*e", -0.000123, 0, "scientific matches one-size _Fput");
    CompareWithOneSize(classic, 0, "%.*g", 42.0, 0, "general without a point matches one-size _Fput");
    CompareWithOneSize(classic, IosFixed | IosRight, "%.*f", -2.5, 16, "right fill matches one-size _Fput");
    CompareWithOneSize(classic, IosFixed | IosLeft, "%.*f", -2.5, 16, "left fill matches one-size _Fput");
    CompareWithOneSize(classic, IosFixed | IosInternal, "%.*f", -2.5, 16, "internal fill matches one-size _Fput");

    auto ios = MakeIos(IosFixed, 0, classic);
    Require(PutChar(ios, '*', "-1.25", 3, 2, 4) == "-1000.00250000", "zeros before and after the point and trailing");
    ios = MakeIos(IosScientific, 0, classic);
    Require(PutChar(ios, '*', "1.5e+10", 0, 1, 2) == "1.0500e+10", "trailing zeros go before the exponent");
    ios = MakeIos(0, 0, classic);
    Require(PutChar(ios, '*', "12e5", 2, 7, 9) == "1200e5", "without a point only the zeros before it are added");
    ios = MakeIos(IosHexFloat | IosInternal, 16, classic);
    Require(PutChar(ios, '*', "-0x1.8p+3", 0, 1, 2) == "-0x****1.0800p+3", "hexfloat prefix and p exponent");
    ios = MakeIos(IosFixed | IosInternal, 10, classic);
    Require(PutChar(ios, '*', "0x1.8", 0, 0, 0) == "*****0x1.8", "0x is part of the prefix only for hexfloat");

    GuestLocale::NumpunctFacet charPunct{{&g_charNumpunctVtable.facet, 1, 0}, "\3", ';', ',', "false", "true"};
    std::vector<GuestLocale::Facet*> charFacets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
    charFacets[_ZNSt8numpunctIcE2idE_nid_postfix] = &charPunct.base;
    GuestLocale::Implementation charLocale{{nullptr, 1, 0}, charFacets.data(), charFacets.size(), 0, false, "C"};
    GuestLocale::Implementation* charLocalePointer = &charLocale;
    CompareWithOneSize(&charLocalePointer, IosFixed, "%.*f", -1234567.5, 0, "grouped fixed matches one-size _Fput");
    CompareWithOneSize(&charLocalePointer, IosFixed | IosInternal, "%.*f", 9876.5, 20, "grouped internal fill matches one-size _Fput");
    ios = MakeIos(IosFixed, 0, &charLocalePointer);
    Require(PutChar(ios, '*', "12.5", 4, 0, 0) == "120,000;5", "grouping counts the zeros before the point");
    ios = MakeIos(0, 0, &charLocalePointer);
    Require(PutChar(ios, '*', "inf", 3, 0, 0) == "inf,000", "grouping applies to a field without digits before the point");

    auto wideIos = MakeIos(IosFixed | IosInternal, 12, classic);
    Require(PutWide(wideIos, u'#', "-1.25", 3, 2, 4) == u"-1000.00250000", "wide zeros before and after the point and trailing");
    wideIos = MakeIos(IosFixed | IosInternal, 8, classic);
    Require(PutWide(wideIos, u'#', "-1.5", 0, 0, 0) == u"-####1.5", "wide internal fill");
    Require(wideIos.width == 0, "wide _Fput resets the width");

    GuestLocale::WideNumpunctFacet widePunct{{&g_wideNumpunctVtable.facet, 1, 0}, "\2\1", u',', u'_', g_wideFalse, g_wideTrue};
    std::vector<GuestLocale::Facet*> wideFacets(_ZNSt8numpunctIwE2idE_nid_postfix + 1);
    wideFacets[_ZNSt8numpunctIwE2idE_nid_postfix] = &widePunct.base;
    GuestLocale::Implementation wideLocale{{nullptr, 1, 0}, wideFacets.data(), wideFacets.size(), 0, false, "C"};
    GuestLocale::Implementation* wideLocalePointer = &wideLocale;
    wideIos = MakeIos(IosFixed | IosLeft, 14, &wideLocalePointer);
    Require(PutWide(wideIos, u'#', "-123.5", 1, 1, 0) == u"-1_2_30,05####", "wide grouping and decimal point");
}

void TestGroupingReleasedWhenHostCopyThrows() {
    GuestLocale::NumpunctFacet punct{{&g_hugeNumpunctVtable.facet, 1, 0}, "", '.', ',', "false", "true"};
    std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
    facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &punct.base;
    GuestLocale::Implementation locale{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
    GuestLocale::Implementation* localePointer = &locale;
    auto ios = MakeIos(IosFixed, 0, &localePointer);
    bool threw = false;
    try {
        PutChar(ios, '*', "1.5", 1, 0, 0);
    } catch (const std::length_error&) {
        threw = true;
    }
    Require(threw, "a grouping too long for the host string throws");
    Require(g_hugeGroupingFreed, "the guest grouping string is released when the host copy throws");
}

void TestCountBeyondReadableDigits() {
    auto ios = MakeIos(IosFixed, 0, &_ZSt21_sceLibcClassicLocale_nid_postfix);
    auto capture = MakeCapture();
    GuestLocale::Facet facet{};
    const char digits[] = "1.5";
    bool threw = false;
    try {
        _ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcmmmm_nid_postfix(
            &facet, GuestLocale::OutputIterator{false, &capture.buffer}, &ios, '*', digits, 0, 0, 0, std::string().max_size() + 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    } catch (const std::exception&) {
    }
    Require(threw, "a digit count beyond the readable buffer throws std::invalid_argument before the host copy is allocated");
    Require(capture.accepted.empty(), "a rejected digit buffer writes nothing");
}

}

int main() {
    RegisterHeap();
    TestFourSizeFput();
    TestGroupingReleasedWhenHostCopyThrows();
    TestCountBeyondReadableDigits();
    std::puts("num facet extensions tests passed");
    return 0;
}
