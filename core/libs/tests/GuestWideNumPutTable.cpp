#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIwE2idE_nid_postfix;
extern std::uintptr_t _ZTVSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix[14];
}

namespace {

using GuestLocale::Facet;
using GuestLocale::IosBase;
using GuestLocale::OutputIterator;
using GuestLocale::String;
using GuestLocale::WideNumpunctFacet;

template<typename Value> using Put = OutputIterator (APS5_VABI*)(const Facet*, OutputIterator, IosBase*, std::uint16_t, Value);

struct Table {
    GuestLocale::FacetVtable facet;
    Put<bool> putBool;
    Put<std::int64_t> putLong;
    Put<std::uint64_t> putUnsignedLong;
    Put<std::int64_t> putLongLong;
    Put<std::uint64_t> putUnsignedLongLong;
    Put<double> putDouble;
    Put<long double> putLongDouble;
    Put<const void*> putPointer;
};

static_assert(sizeof(Table) == 12 * sizeof(std::uintptr_t));

struct TestStreambuf {
    GuestLocale::Streambuf buffer;
    std::u16string accepted;
    std::size_t capacity;
};

void Require(bool condition, const char* text, int line) {
    if (!condition) throw std::runtime_error("line " + std::to_string(line) + ": " + text);
}
#define REQUIRE(condition) Require((condition), #condition, __LINE__)

int APS5_VABI Overflow(GuestLocale::Streambuf* self, int character) {
    auto* stream = reinterpret_cast<TestStreambuf*>(self);
    if (stream->accepted.size() >= stream->capacity) return -1;
    stream->accepted += static_cast<char16_t>(character);
    return character;
}

const GuestLocale::StreambufVtable g_streambufVtable{{}, Overflow};

void APS5_VABI Nothing(Facet*) {}
Facet* APS5_VABI ReleaseNothing(Facet*) { return nullptr; }
std::uint16_t APS5_VABI DecimalPoint(const WideNumpunctFacet*) { return 0x066b; }
std::uint16_t APS5_VABI ThousandsSep(const WideNumpunctFacet*) { return 0x202f; }

String* APS5_VABI Grouping(String* result, const WideNumpunctFacet*) {
    *result = {};
    result->buffer[0] = 3;
    result->size = 1;
    result->capacity = 15;
    return result;
}

String* APS5_VABI Falsename(String* result, const WideNumpunctFacet*) { return LibcAssignWideCString_nid_no_patch(result, reinterpret_cast<const std::uint16_t*>(u"\u043d\u0435\u0442")); }
String* APS5_VABI Truename(String* result, const WideNumpunctFacet*) { return LibcAssignWideCString_nid_no_patch(result, reinterpret_cast<const std::uint16_t*>(u"affirmative")); }
const GuestLocale::WideNumpunctVtable g_punctVtable{{Nothing, Nothing, Nothing, ReleaseNothing}, DecimalPoint, ThousandsSep, Grouping, Falsename, Truename};

const char* APS5_VABI WidenRange(const Facet*, const char* first, const char* last, std::uint16_t* destination) {
    for (; first != last; ++first) *destination++ = static_cast<std::uint16_t>(*first + 0xfee0);
    return last;
}

template<typename Value> std::u16string Print(Put<Value> put, const Facet* facet, GuestLocale::Implementation** locale, std::int32_t flags, std::int32_t precision, std::int32_t width, Value value, std::size_t room = 64) {
    std::uint16_t storage[64]{};
    char* next = reinterpret_cast<char*>(storage);
    char* end = reinterpret_cast<char*>(storage + room);
    TestStreambuf stream{{&g_streambufVtable, {}, &next, {}, &end}, {}, 64};
    IosBase ios{};
    ios.flags = flags;
    ios.precision = precision;
    ios.width = width;
    ios.locale = locale;
    const OutputIterator out = put(facet, {false, &stream.buffer}, &ios, u'\u2007', value);
    REQUIRE(!out.failed && out.buffer == &stream.buffer && ios.width == 0);
    std::u16string text(static_cast<std::size_t>(next - reinterpret_cast<char*>(storage)) / 2, u'\0');
    std::memcpy(text.data(), storage, text.size() * 2);
    REQUIRE(room == 64 ? stream.accepted.empty() : text.size() == room);
    return text + stream.accepted;
}

void CheckClassic(const Table& table, const Facet* facet) {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    REQUIRE(Print(table.putBool, facet, classic, 0, 6, 0, true) == u"1");
    REQUIRE(Print(table.putBool, facet, classic, 0x8002, 6, 7, true) == u"true\u2007\u2007\u2007");
    REQUIRE(Print(table.putLong, facet, classic, 0x408, 6, 5, std::int64_t{-42}) == u"-\u2007\u200742");
    REQUIRE(Print(table.putLong, facet, classic, 0, 6, 0, std::int64_t{1234567}) == u"1234567");
    REQUIRE(Print(table.putUnsignedLong, facet, classic, 0x2c8, 6, 6, std::uint64_t{255}) == u"0X\u2007\u2007FF");
    REQUIRE(Print(table.putLongLong, facet, classic, 0x2, 6, 0, std::numeric_limits<std::int64_t>::min()) == u"-9223372036854775808");
    REQUIRE(Print(table.putUnsignedLongLong, facet, classic, 0x20, 6, 0, std::numeric_limits<std::uint64_t>::max()) == u"1777777777777777777777");
    REQUIRE(Print(table.putDouble, facet, classic, 0, 6, 0, 1234567.891) == u"1.23457e+06");
    REQUIRE(Print(table.putDouble, facet, classic, 0xa00, 3, 12, -0.000123) == u"\u2007\u2007-1.230E-04");
    REQUIRE(Print(table.putDouble, facet, classic, 0, 6, 0, std::numeric_limits<double>::infinity()) == u"inf");
    REQUIRE(Print(table.putLongDouble, facet, classic, 0x1000, 2, 0, -2.25L) == u"-2.25");
    REQUIRE(Print(table.putPointer, facet, classic, 0, 6, 6, reinterpret_cast<const void*>(0x1234)) == u"\u2007\u20071234");
    REQUIRE(Print(table.putLong, facet, classic, 0, 6, 0, std::int64_t{1234567}, 3) == u"1234567");
}

void CheckOwnFacets(const Table& table, const Facet* facet) {
    Print(table.putLong, facet, &_ZSt21_sceLibcClassicLocale_nid_postfix, 0, 6, 0, std::int64_t{1});
    const std::size_t punctId = _ZNSt8numpunctIwE2idE_nid_postfix;
    const std::size_t ctypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    REQUIRE(punctId != 0 && punctId < 64 && ctypeId != 0 && ctypeId < 64);
    WideNumpunctFacet punct{};
    punct.base.vtable = &g_punctVtable.facet;
    GuestLocale::WideCtypeVtable ctypeVtable{};
    ctypeVtable.widenMethods[1] = reinterpret_cast<const void*>(&WidenRange);
    Facet ctype{&ctypeVtable.facet, 0, 0};
    Facet* facets[64]{};
    facets[punctId] = &punct.base;
    GuestLocale::Implementation locale{};
    locale.facets = facets;
    locale.facetCount = 64;
    GuestLocale::Implementation* pointer = &locale;
    REQUIRE(Print(table.putLong, facet, &pointer, 0, 6, 0, std::int64_t{-1234567}) == u"-1\u202f234\u202f567");
    REQUIRE(Print(table.putDouble, facet, &pointer, 0x1000, 1, 0, 1234567.5) == u"1\u202f234\u202f567\u066b5");
    REQUIRE(Print(table.putBool, facet, &pointer, 0x8000, 6, 0, true) == u"affirmative");
    REQUIRE(Print(table.putBool, facet, &pointer, 0x8000, 6, 5, false) == u"\u2007\u2007\u043d\u0435\u0442");
    facets[ctypeId] = &ctype;
    REQUIRE(Print(table.putDouble, facet, &pointer, 0x1000, 1, 0, 1234.5) == u"\uff11\u202f\uff12\uff13\uff14\u066b\uff15");
}

void CheckFailures(const Table& table, const Facet* facet) {
    IosBase ios{};
    ios.locale = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    char* none = nullptr;
    TestStreambuf stream{{&g_streambufVtable, {}, &none, {}, &none}, {}, 2};
    REQUIRE(table.putLong(facet, {false, &stream.buffer}, &ios, u' ', 1234).failed && stream.accepted == u"12");
    REQUIRE(table.putLong(facet, {false, nullptr}, &ios, u' ', 1).failed);
}

}

int main() {
    try {
        ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
        const auto& slots = _ZTVSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix;
        for (std::size_t slot = 2; slot < 14; ++slot) REQUIRE(slots[slot] != 0);
        const auto& table = *reinterpret_cast<const Table*>(&slots[2]);
        auto* facet = static_cast<Facet*>(_Znwm_nid_postfix(sizeof(Facet)));
        *facet = {&table.facet, 0, 0};
        table.facet.retain(facet);
        REQUIRE(facet->references == 1);
        REQUIRE(table.facet.release(facet) == facet && facet->references == 0);
        CheckClassic(table, facet);
        CheckOwnFacets(table, facet);
        CheckFailures(table, facet);
        table.facet.deleteObject(facet);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
