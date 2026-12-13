#include "prx/libSceLibcInternal/include/MoneyPut.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

constexpr std::int32_t Left = 0x2;
constexpr std::int32_t Internal = 0x8;
constexpr std::int32_t ShowBase = 0x80;

int g_liveAllocations = 0;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal money_put: %s\n", message);
    std::abort();
}

template<typename Function> bool Throws(Function&& function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size == 0 ? 1 : size);
    if (pointer != nullptr) ++g_liveAllocations;
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (pointer == nullptr) return;
    --g_liveAllocations;
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
    if (pointer != nullptr) ++g_liveAllocations;
    return pointer;
}

void* APS5_VABI TestReallocate(void* pointer, std::size_t size) {
    if (pointer == nullptr) return TestAllocate(size);
    return std::realloc(pointer, size == 0 ? 1 : size);
}

void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return TestReallocate(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return *pointer != nullptr ? 0 : 12;
}

template<typename Element> struct OutStreambuf {
    GuestLocale::Streambuf buffer{};
    char* putNext = nullptr;
    char* putEnd = nullptr;
    std::basic_string<Element> accepted;
};

template<typename Element> int APS5_VABI Overflow(GuestLocale::Streambuf* buffer, int value) {
    reinterpret_cast<OutStreambuf<Element>*>(buffer)->accepted.push_back(static_cast<Element>(value));
    return value & (sizeof(Element) == 1 ? 0xff : 0xffff);
}

const GuestLocale::StreambufVtable g_narrowVtable{{}, Overflow<char>};
const GuestLocale::StreambufVtable g_wideVtable{{}, Overflow<char16_t>};

template<typename Element> void Reset(OutStreambuf<Element>& stream) {
    stream = OutStreambuf<Element>{};
    stream.buffer.vtable = sizeof(Element) == 1 ? &g_narrowVtable : &g_wideVtable;
    stream.buffer.putNext = &stream.putNext;
    stream.buffer.putEnd = &stream.putEnd;
}

GuestLocale::IosBase Stream(std::int32_t flags, std::int32_t width) {
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.width = width;
    ios.locale = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    return ios;
}

GuestLocale::MoneyPattern Pattern(const char* fields) {
    GuestLocale::MoneyPattern pattern{};
    std::memcpy(pattern.field, fields, sizeof(pattern.field));
    return pattern;
}

struct NarrowPunct {
    std::string grouping = "\3";
    std::string currency = "$";
    std::string positive;
    std::string negative = "-";
    int fraction = 2;
    const char* positivePattern = "+$vx";
    const char* negativePattern = "+$vx";

    GuestLocale::MpunctFacet<char> Facet() const {
        GuestLocale::MpunctFacet<char> facet{};
        facet.grouping = grouping.c_str();
        facet.decimalPoint = '.';
        facet.thousandsSep = ',';
        facet.currency = currency.c_str();
        facet.positiveSign = positive.c_str();
        facet.negativeSign = negative.c_str();
        facet.fractionDigits = fraction;
        facet.positivePattern = Pattern(positivePattern);
        facet.negativePattern = Pattern(negativePattern);
        return facet;
    }
};

std::string PutField(const NarrowPunct& punct, std::int32_t flags, std::int32_t width, bool negative, const char* digits) {
    GuestLocale::IosBase ios = Stream(flags, width);
    OutStreambuf<char> stream;
    Reset(stream);
    const GuestLocale::MpunctFacet<char> facet = punct.Facet();
    const GuestLocale::OutputIterator out = LibcInternalMoneyPutField_nid_no_patch(GuestLocale::OutputIterator{false, &stream.buffer}, &facet, &ios, '*', negative,
        digits, std::strlen(digits), '0');
    Require(!out.failed && out.buffer == &stream.buffer, "_Putmfld returns the iterator it wrote through");
    Require(ios.width == 0, "_Putmfld resets the stream width");
    return stream.accepted;
}

void CheckField() {
    NarrowPunct punct;
    Require(PutField(punct, 0, 0, false, "123456") == "1,234.56", "groups the integer digits and places the decimal point");
    Require(PutField(punct, ShowBase, 0, false, "123456") == "$1,234.56", "shows the currency symbol with showbase");
    Require(PutField(punct, ShowBase, 0, true, "123456") == "-$1,234.56", "puts the negative sign where the pattern says");
    Require(PutField(punct, 0, 0, false, "5") == "0.05", "pads a short value with leading zeros");
    Require(PutField(punct, 0, 0, false, "") == "0.00", "pads an empty value");
    Require(PutField(punct, 0, 0, false, "12") == "0.12", "puts a leading zero before a value of exactly the fraction size");
    Require(PutField(punct, 0, 12, false, "123456") == "****1,234.56", "pads on the left by default");
    Require(PutField(punct, Left, 12, false, "123456") == "1,234.56****", "pads on the right for left");
    Require(PutField(punct, Internal, 12, false, "123456") == "****1,234.56", "pads in front when the pattern has no internal place");
    Require(PutField(punct, 0, 4, false, "123456") == "1,234.56", "does not truncate to the width");
    Require(PutField(punct, 0, -5, false, "123456") == "1,234.56", "ignores a negative width");

    NarrowPunct parentheses;
    parentheses.negative = "()";
    Require(PutField(parentheses, ShowBase, 0, true, "123456") == "($1,234.56)", "puts the rest of a multi-character sign at the end");
    Require(PutField(parentheses, ShowBase, 14, true, "123456") == "***($1,234.56)", "counts the whole sign in the fill");

    NarrowPunct spaced;
    spaced.positivePattern = "$ vx";
    Require(PutField(spaced, ShowBase | Internal, 14, false, "123456") == "$*****1,234.56", "puts internal fill at the space field");
    Require(PutField(spaced, ShowBase, 14, false, "123456") == "****$*1,234.56", "writes the fill character for a space field");
    Require(PutField(spaced, ShowBase | Left, 14, false, "123456") == "$*1,234.56****", "writes trailing fill for left");

    NarrowPunct indian;
    indian.grouping = "\3\2";
    indian.fraction = 0;
    Require(PutField(indian, 0, 0, false, "123456789") == "12,34,56,789", "repeats the last group size");
    Require(PutField(indian, 0, 0, false, "1") == "1", "puts a single digit without a decimal point");

    NarrowPunct ungrouped;
    ungrouped.grouping = std::string(1, static_cast<char>(CHAR_MAX));
    Require(PutField(ungrouped, 0, 0, false, "1234567") == "12345.67", "does not group for CHAR_MAX");
    ungrouped.grouping = "";
    Require(PutField(ungrouped, 0, 0, false, "1234567") == "12345.67", "does not group for an empty grouping");
    ungrouped.grouping = std::string("\3") + static_cast<char>(CHAR_MAX);
    Require(PutField(ungrouped, 0, 0, false, "1234567890") == "12345,678.90", "stops grouping at CHAR_MAX");

    NarrowPunct negativeFraction;
    negativeFraction.fraction = -1;
    Require(PutField(negativeFraction, 0, 0, false, "1234") == "123.4", "uses the magnitude of a negative fraction count");

    NarrowPunct trailing;
    trailing.positive = "+";
    trailing.positivePattern = "v$x+";
    Require(PutField(trailing, ShowBase, 0, false, "1") == "0.01$+", "follows a pattern that ends with the sign");
    Require(g_liveAllocations == 0, "_Putmfld leaves no allocation");
}

std::u16string PutWideField(std::int32_t flags, std::int32_t width, bool negative, const char16_t* digits) {
    const std::u16string grouping;
    const std::u16string currency = u"EUR";
    const std::u16string negativeSign = u"-";
    const std::u16string positiveSign;
    GuestLocale::MpunctFacet<std::uint16_t> facet{};
    const char groups[] = "\3";
    facet.grouping = groups;
    facet.decimalPoint = u',';
    facet.thousandsSep = u'.';
    facet.currency = reinterpret_cast<const std::uint16_t*>(currency.c_str());
    facet.positiveSign = reinterpret_cast<const std::uint16_t*>(positiveSign.c_str());
    facet.negativeSign = reinterpret_cast<const std::uint16_t*>(negativeSign.c_str());
    facet.fractionDigits = 2;
    facet.positivePattern = Pattern("+v $");
    facet.negativePattern = Pattern("+v $");
    GuestLocale::IosBase ios = Stream(flags, width);
    OutStreambuf<char16_t> stream;
    Reset(stream);
    const std::u16string value(digits);
    const GuestLocale::OutputIterator out = LibcInternalWideMoneyPutField_nid_no_patch(GuestLocale::OutputIterator{false, &stream.buffer}, &facet, &ios, u'_',
        negative, reinterpret_cast<const std::uint16_t*>(value.data()), value.size(), u'0');
    Require(!out.failed, "wide _Putmfld keeps the iterator good");
    Require(ios.width == 0, "wide _Putmfld resets the stream width");
    return stream.accepted;
}

void CheckWideField() {
    Require(PutWideField(ShowBase, 0, false, u"1234567") == u"12.345,67_EUR", "wide _Putmfld groups and adds the symbol after a space");
    Require(PutWideField(ShowBase, 0, true, u"1234567") == u"-12.345,67_EUR", "wide _Putmfld puts the sign");
    Require(PutWideField(ShowBase | Internal, 16, false, u"1234567") == u"12.345,67____EUR", "wide _Putmfld puts internal fill at the space");
    Require(PutWideField(0, 0, false, u"7") == u"0,07_", "wide _Putmfld writes the fill for the space without a symbol");
    Require(g_liveAllocations == 0, "wide _Putmfld leaves no allocation");
}

GuestLocale::String NarrowString(const char* text) {
    GuestLocale::String value{};
    value.size = std::strlen(text);
    if (value.size <= GuestLocale::StringInlineCapacity) {
        value.capacity = GuestLocale::StringInlineCapacity;
        std::memcpy(value.buffer, text, value.size + 1);
    } else {
        value.capacity = value.size;
        value.pointer = const_cast<char*>(text);
    }
    return value;
}

GuestLocale::String WideString(const std::u16string& text) {
    GuestLocale::String value{};
    value.size = text.size();
    constexpr std::size_t inlineCapacity = sizeof(value.buffer) / sizeof(char16_t) - 1;
    if (value.size <= inlineCapacity) {
        value.capacity = inlineCapacity;
        std::memcpy(value.buffer, text.c_str(), (value.size + 1) * sizeof(char16_t));
    } else {
        value.capacity = value.size;
        value.pointer = reinterpret_cast<char*>(const_cast<char16_t*>(text.c_str()));
    }
    return value;
}

std::string PutUnits(std::int32_t flags, std::int32_t width, long double units, bool international = false) {
    GuestLocale::IosBase ios = Stream(flags, width);
    OutStreambuf<char> stream;
    Reset(stream);
    const GuestLocale::OutputIterator out = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix(nullptr,
        GuestLocale::OutputIterator{false, &stream.buffer}, international, &ios, '*', units);
    Require(!out.failed, "do_put(long double) keeps the iterator good");
    Require(ios.width == 0, "do_put(long double) resets the stream width");
    return stream.accepted;
}

std::string PutDigits(std::int32_t flags, std::int32_t width, const char* digits, bool international = false) {
    GuestLocale::IosBase ios = Stream(flags, width);
    OutStreambuf<char> stream;
    Reset(stream);
    const GuestLocale::String value = NarrowString(digits);
    const GuestLocale::OutputIterator out = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basecRKSs_nid_postfix(nullptr,
        GuestLocale::OutputIterator{false, &stream.buffer}, international, &ios, '*', &value);
    Require(!out.failed, "do_put(string) keeps the iterator good");
    return stream.accepted;
}

void CheckClassicLocale() {
    Require(PutUnits(0, 0, 1234.0L) == "1234", "do_put(long double) prints whole units in the C locale");
    Require(PutUnits(0, 0, -1234.0L) == "-1234", "do_put(long double) prints the C locale negative sign");
    Require(PutUnits(0, 0, 3.5L) == "4", "do_put(long double) rounds to whole units");
    Require(PutUnits(0, 0, -0.0L) == "-0", "do_put(long double) keeps the minus that %.0Lf prints for negative zero");
    Require(PutUnits(0, 0, 0.4L, true) == "0", "do_put(long double) works for the international moneypunct");
    Require(PutUnits(Internal, 8, -1234.0L) == "-***1234", "do_put(long double) puts internal fill after the C locale sign");
    Require(PutUnits(0, 8, -1234.0L) == "***-1234", "do_put(long double) pads on the left by default");
    Require(PutUnits(Left, 8, 1234.0L) == "1234****", "do_put(long double) pads on the right for left");
    const std::string scaled = PutUnits(0, 0, 1e36L);
    Require(scaled.size() >= 36 && scaled.compare(scaled.size() - 10, 10, "0000000000") == 0, "do_put(long double) appends ten zeros per scaled step");
    Require(PutDigits(0, 0, "-00123abc") == "-00123", "do_put(string) keeps the sign and the leading digits");
    Require(PutDigits(0, 0, "12-3") == "12", "do_put(string) stops at a later minus sign");
    Require(PutDigits(0, 0, "") == "0", "do_put(string) puts 0 for an empty string");
    Require(PutDigits(0, 0, "-") == "-0", "do_put(string) puts -0 for a lone minus sign");
    Require(PutDigits(0, 0, "x12") == "0", "do_put(string) puts 0 when no digit leads");
    Require(PutDigits(0, 0, "123456789012345678901234567890") == "123456789012345678901234567890", "do_put(string) reads a heap string");
    Require(PutDigits(0, 0, "7", true) == "7", "do_put(string) works for the international moneypunct");

    GuestLocale::IosBase ios = Stream(0, 6);
    OutStreambuf<char> stream;
    Reset(stream);
    const GuestLocale::String value = NarrowString("42");
    const GuestLocale::OutputIterator out = _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE8_PutmfldES3_bRSt8ios_basecbSsc_nid_postfix(nullptr,
        GuestLocale::OutputIterator{false, &stream.buffer}, false, &ios, '#', true, &value, '0');
    Require(!out.failed && stream.accepted == "###-42" && ios.width == 0, "_Putmfld formats a digit string with the stream moneypunct");

    Require(Throws([] {
        _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basecRKSs_nid_postfix(nullptr, GuestLocale::OutputIterator{false, nullptr},
            false, nullptr, '*', nullptr);
    }), "do_put(string) rejects a null stream");
    Require(g_liveAllocations == 0, "the classic locale moneypunct is released");
}

void CheckWideExports() {
    GuestLocale::IosBase ios = Stream(0, 0);
    OutStreambuf<char16_t> stream;
    Reset(stream);
    GuestLocale::OutputIterator out = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(nullptr,
        GuestLocale::OutputIterator{false, &stream.buffer}, false, &ios, u'*', -98765.0L);
    Require(!out.failed && stream.accepted == u"-98765", "wide do_put(long double) widens the digits");

    Reset(stream);
    const std::u16string longDigits = u"-1234567890abc";
    const GuestLocale::String heap = WideString(longDigits);
    out = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(nullptr,
        GuestLocale::OutputIterator{false, &stream.buffer}, true, &ios, u'*', &heap);
    Require(!out.failed && stream.accepted == u"-1234567890", "wide do_put(string) reads a heap string");

    Reset(stream);
    ios.width = 5;
    ios.flags = Left;
    const GuestLocale::String inlined = WideString(u"12");
    out = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(nullptr,
        GuestLocale::OutputIterator{false, &stream.buffer}, false, &ios, u'.', false, &inlined, u'0');
    Require(!out.failed && stream.accepted == u"12..." && ios.width == 0, "wide _Putmfld pads an inline string");
    Require(g_liveAllocations == 0, "the wide classic locale moneypunct is released");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckField();
    CheckWideField();
    CheckClassicLocale();
    CheckWideExports();
    std::puts("libc internal money_put checks passed");
    return 0;
}
