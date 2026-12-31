#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <typeinfo>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxIosBase;
using GuestLocale::LibcxxLocale;
using GuestLocale::LibcxxNumPutVtable;
using GuestLocale::LibcxxPutMethod;

constexpr std::uint32_t BoolAlpha = 0x1;
constexpr std::uint32_t Dec = 0x2;
constexpr std::uint32_t Fixed = 0x4;
constexpr std::uint32_t Hex = 0x8;
constexpr std::uint32_t Internal = 0x10;
constexpr std::uint32_t Left = 0x20;
constexpr std::uint32_t Oct = 0x40;
constexpr std::uint32_t Right = 0x80;
constexpr std::uint32_t Scientific = 0x100;
constexpr std::uint32_t ShowBase = 0x200;
constexpr std::uint32_t ShowPoint = 0x400;
constexpr std::uint32_t ShowPos = 0x800;
constexpr std::uint32_t Uppercase = 0x4000;
constexpr int Eof = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

void RequireText(const std::string& actual, const char* expected, std::source_location location = std::source_location::current()) {
    if (actual == expected) return;
    std::fprintf(stderr, "check failed at line %u: got \"%s\", expected \"%s\"\n", location.line(), actual.c_str(), expected);
    std::abort();
}

struct Buffer : LibcxxStreambuf {
    Buffer() : LibcxxStreambuf{} {}

    std::int64_t budget{std::numeric_limits<std::int64_t>::max()};
    int xsputnCalls{};
    int overflowCalls{};
    int syncCalls{};
    std::string sent;
};

int APS5_VABI Sync(void* self) {
    auto* const buffer = static_cast<Buffer*>(self);
    ++buffer->syncCalls;
    return 0;
}

std::int64_t APS5_VABI Xsputn(LibcxxStreambuf* self, const char* data, std::int64_t count) {
    auto* const buffer = static_cast<Buffer*>(self);
    ++buffer->xsputnCalls;
    const auto accepted = std::min(count, buffer->budget);
    buffer->budget -= accepted;
    buffer->sent.append(data, static_cast<std::size_t>(accepted));
    return accepted;
}

int APS5_VABI Overflow(void* self, int value) {
    auto* const buffer = static_cast<Buffer*>(self);
    ++buffer->overflowCalls;
    if (buffer->budget == 0) return Eof;
    --buffer->budget;
    buffer->sent += static_cast<char>(value);
    return value;
}

const LibcxxStreambufVtable bufferVtable{.sync = Sync, .xsputn = Xsputn, .overflow = Overflow};

const LibcxxNumPutVtable& LibcVtable() {
    return *reinterpret_cast<const LibcxxNumPutVtable*>(LibcxxNumPutFacet_nid_no_patch()->vtable);
}

void APS5_VABI FailFacetCall(LibcxxFacet*) {
    std::abort();
}

void APS5_VABI KeepFacet(LibcxxFacet*) {}

struct TestCtype {
    LibcxxFacet base;
    char from;
    char to;
    int widenCalls;
    int rangeCalls;
};

char Map(const TestCtype* ctype, char value) {
    return value == ctype->from ? ctype->to : value;
}

char APS5_VABI CtypeWiden(const LibcxxFacet* self, char value) {
    auto* const ctype = const_cast<TestCtype*>(reinterpret_cast<const TestCtype*>(self));
    ++ctype->widenCalls;
    return Map(ctype, value);
}

const char* APS5_VABI CtypeWidenRange(const LibcxxFacet* self, const char* first, const char* last, char* destination) {
    auto* const ctype = const_cast<TestCtype*>(reinterpret_cast<const TestCtype*>(self));
    ++ctype->rangeCalls;
    for (; first != last; ++first, ++destination) *destination = Map(ctype, *first);
    return last;
}

const void* const ctypeVtable[11]{
    reinterpret_cast<const void*>(&FailFacetCall), reinterpret_cast<const void*>(&FailFacetCall), reinterpret_cast<const void*>(&KeepFacet),
    nullptr, nullptr, nullptr, nullptr,
    reinterpret_cast<const void*>(&CtypeWiden), reinterpret_cast<const void*>(&CtypeWidenRange), nullptr, nullptr,
};

struct TestNumpunct {
    LibcxxFacet base;
    char decimalPoint;
    char thousandsSep;
    std::string grouping;
    std::string truename;
    std::string falsename;
};

void* MakeString(void* result, const std::string& text) {
    auto* const words = static_cast<std::uint64_t*>(result);
    std::memset(result, 0, 24);
    if (text.size() < 23) {
        auto* const bytes = static_cast<unsigned char*>(result);
        bytes[0] = static_cast<unsigned char>(text.size() << 1);
        std::memcpy(bytes + 1, text.data(), text.size());
        return result;
    }
    const auto capacity = (text.size() + 16) & ~std::size_t{15};
    auto* const data = static_cast<char*>(_Znwm_nid_postfix(capacity));
    std::memcpy(data, text.c_str(), text.size() + 1);
    words[0] = capacity | 1;
    words[1] = text.size();
    words[2] = reinterpret_cast<std::uintptr_t>(data);
    return result;
}

const TestNumpunct* Punct(const LibcxxFacet* self) {
    return reinterpret_cast<const TestNumpunct*>(self);
}

char APS5_VABI DecimalPoint(const LibcxxFacet* self) {
    return Punct(self)->decimalPoint;
}

char APS5_VABI ThousandsSep(const LibcxxFacet* self) {
    return Punct(self)->thousandsSep;
}

void* APS5_VABI GroupingOf(void* result, const LibcxxFacet* self) {
    return MakeString(result, Punct(self)->grouping);
}

void* APS5_VABI TruenameOf(void* result, const LibcxxFacet* self) {
    return MakeString(result, Punct(self)->truename);
}

void* APS5_VABI FalsenameOf(void* result, const LibcxxFacet* self) {
    return MakeString(result, Punct(self)->falsename);
}

const void* const numpunctVtable[8]{
    reinterpret_cast<const void*>(&FailFacetCall), reinterpret_cast<const void*>(&FailFacetCall), reinterpret_cast<const void*>(&KeepFacet),
    reinterpret_cast<const void*>(&DecimalPoint), reinterpret_cast<const void*>(&ThousandsSep), reinterpret_cast<const void*>(&GroupingOf),
    reinterpret_cast<const void*>(&TruenameOf), reinterpret_cast<const void*>(&FalsenameOf),
};

const LibcxxLocale& Classic() {
    return *_ZNSt3__16locale7classicEv_nid_postfix();
}

std::int64_t IdOf(GuestLocale::LibcxxLocaleId& id) {
    return _ZNSt3__16locale2id5__getEv_nid_postfix(&id);
}

LibcxxLocale Install(const LibcxxLocale& source, LibcxxFacet* facet, GuestLocale::LibcxxLocaleId& id) {
    LibcxxLocale locale{};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&locale, &source, facet, IdOf(id));
    return locale;
}

struct PunctuatedLocale {
    TestCtype ctype{{reinterpret_cast<const GuestLocale::LibcxxFacetVtable*>(ctypeVtable), -1}, '-', '~', 0, 0};
    TestNumpunct numpunct{{reinterpret_cast<const GuestLocale::LibcxxFacetVtable*>(numpunctVtable), -1}, ',', '.', "\3", "oui", "a falsename longer than twenty-two"};
    LibcxxLocale withCtype{};
    LibcxxLocale locale{};

    PunctuatedLocale() {
        withCtype = Install(Classic(), &ctype.base, _ZNSt3__15ctypeIcE2idE_nid_postfix);
        locale = Install(withCtype, &numpunct.base, _ZNSt3__18numpunctIcE2idE_nid_postfix);
    }

    ~PunctuatedLocale() {
        _ZNSt3__16localeD1Ev_nid_postfix(&locale);
        _ZNSt3__16localeD1Ev_nid_postfix(&withCtype);
    }

    PunctuatedLocale(const PunctuatedLocale&) = delete;
    PunctuatedLocale& operator=(const PunctuatedLocale&) = delete;
};

struct Output {
    std::string text;
    std::int64_t width;
    bool failed;
};

const LibcxxLocale* currentLocale = nullptr;

void InitBuffer(Buffer& buffer) {
    buffer.vtable = &bufferVtable;
}

LibcxxIosBase MakeIos(Buffer* buffer, std::uint32_t flags, std::int64_t width, std::int64_t precision) {
    LibcxxIosBase ios{};
    ios.flags = flags;
    ios.width = width;
    ios.precision = precision;
    ios.buffer = static_cast<LibcxxStreambuf*>(buffer);
    ios.locale = currentLocale != nullptr ? *currentLocale : Classic();
    return ios;
}

template <typename TValue>
Output Put(LibcxxPutMethod<TValue> LibcxxNumPutVtable::*slot, TValue value, std::uint32_t flags, std::int64_t width = 0, char fill = '*', std::int64_t precision = 6) {
    Buffer buffer;
    InitBuffer(buffer);
    auto ios = MakeIos(&buffer, flags, width, precision);
    const LibcxxFacet* facet = LibcxxNumPutFacet_nid_no_patch();
    LibcxxStreambuf* const out = (LibcVtable().*slot)(facet, &buffer, &ios, fill, value);
    Require(out == nullptr || out == &buffer);
    return {buffer.sent, ios.width, out == nullptr};
}

template <typename TValue>
void Expect(LibcxxPutMethod<TValue> LibcxxNumPutVtable::*slot, TValue value, std::uint32_t flags, const char* expected, std::int64_t width = 0, char fill = '*', std::int64_t precision = 6,
    std::source_location location = std::source_location::current()) {
    const auto output = Put(slot, value, flags, width, fill, precision);
    RequireText(output.text, expected, location);
    Require(output.width == 0 && !output.failed, location);
}

void ExpectLong(std::int64_t value, std::uint32_t flags, const char* expected, std::int64_t width = 0, std::source_location location = std::source_location::current()) {
    Expect(&LibcxxNumPutVtable::putLong, value, flags, expected, width, '*', 6, location);
}

void ExpectDouble(double value, std::uint32_t flags, const char* expected, std::int64_t precision = 6, std::int64_t width = 0,
    std::source_location location = std::source_location::current()) {
    Expect(&LibcxxNumPutVtable::putDouble, value, flags, expected, width, '*', precision, location);
}

void TestIntegers() {
    ExpectLong(0, Dec, "0");
    ExpectLong(-42, Dec, "-42");
    ExpectLong(std::numeric_limits<std::int64_t>::min(), Dec, "-9223372036854775808");
    ExpectLong(42, Dec | ShowPos, "+42");
    ExpectLong(42, 0, "42");
    ExpectLong(255, Hex, "ff");
    ExpectLong(255, Hex | ShowBase, "0xff");
    ExpectLong(255, Hex | ShowBase | Uppercase, "0XFF");
    ExpectLong(255, Hex | ShowPos, "ff");
    ExpectLong(8, Oct | ShowBase, "010");
    ExpectLong(8, Oct | ShowPos, "10");
    ExpectLong(0, Oct | ShowBase, "0");
    ExpectLong(0, Hex | ShowBase, "0");
    ExpectLong(-1, Hex, "ffffffffffffffff");
    ExpectLong(-1, Hex | Oct, "-1");
    ExpectLong(-1, Hex | Dec, "-1");
    Expect(&LibcxxNumPutVtable::putLongLong, std::int64_t{-5}, Dec | ShowPos, "-5");
    Expect(&LibcxxNumPutVtable::putLongLong, std::int64_t{5}, Dec | ShowPos, "+5");
    Expect(&LibcxxNumPutVtable::putUnsignedLong, std::numeric_limits<std::uint64_t>::max(), Dec, "18446744073709551615");
    Expect(&LibcxxNumPutVtable::putUnsignedLong, std::uint64_t{5}, Dec | ShowPos, "5");
    Expect(&LibcxxNumPutVtable::putUnsignedLong, std::numeric_limits<std::uint64_t>::max(), Oct | ShowBase, "01777777777777777777777");
    Expect(&LibcxxNumPutVtable::putUnsignedLongLong, std::uint64_t{0xbeef}, Hex | Uppercase, "BEEF");
}

void TestPadding() {
    ExpectLong(42, Dec, "****42", 6);
    ExpectLong(42, Dec | Right, "****42", 6);
    ExpectLong(42, Dec | Left, "42****", 6);
    ExpectLong(-42, Dec | Internal, "-***42", 6);
    ExpectLong(42, Dec | Internal, "***42", 5);
    ExpectLong(42, Dec | Internal | ShowPos, "+**42", 5);
    ExpectLong(-42, Dec | Left, "-42***", 6);
    ExpectLong(255, Hex | ShowBase | Internal, "0x****ff", 8);
    ExpectLong(255, Hex | ShowBase | Left, "0xff****", 8);
    ExpectLong(12345, Dec, "12345", 2);
    ExpectLong(12345, Dec, "12345", 5);
    ExpectLong(12345, Dec, "12345", -3);
    Expect(&LibcxxNumPutVtable::putLong, std::int64_t{7}, Dec, "  7", 3, ' ');
    ExpectDouble(-1.5, Internal, "-****1.5", 6, 8);
    ExpectDouble(1.5, Left, "1.5***", 6, 6);
    ExpectDouble(1.0, Fixed | Scientific | Internal, "0x****1p+0", 6, 10);
    Expect(&LibcxxNumPutVtable::putPointer, reinterpret_cast<const void*>(std::uintptr_t{0x1234}), 0, "******1234", 10);
    Expect(&LibcxxNumPutVtable::putPointer, reinterpret_cast<const void*>(std::uintptr_t{0x1234}), Left, "1234******", 10);
}

std::uint64_t recordedValue = 0;
int recordedCalls = 0;

LibcxxStreambuf* APS5_VABI RecordUnsignedLong(const LibcxxFacet*, LibcxxStreambuf* out, LibcxxIosBase*, char fill, std::uint64_t value) {
    ++recordedCalls;
    recordedValue = value * 100 + static_cast<unsigned char>(fill);
    return out;
}

void TestBool() {
    Expect(&LibcxxNumPutVtable::putBool, true, Dec, "1");
    Expect(&LibcxxNumPutVtable::putBool, false, Dec, "0");
    Expect(&LibcxxNumPutVtable::putBool, true, Dec, "**1", 3);
    Expect(&LibcxxNumPutVtable::putBool, true, Dec | ShowPos, "1");

    auto output = Put(&LibcxxNumPutVtable::putBool, true, BoolAlpha);
    RequireText(output.text, "true");
    output = Put(&LibcxxNumPutVtable::putBool, false, BoolAlpha | Uppercase);
    RequireText(output.text, "false");
    output = Put(&LibcxxNumPutVtable::putBool, true, BoolAlpha | Right, 8);
    RequireText(output.text, "true");
    Require(output.width == 8 && !output.failed);

    LibcxxNumPutVtable vtable = LibcVtable();
    vtable.putUnsignedLong = RecordUnsignedLong;
    const LibcxxFacet derived{&vtable.facet, 0};
    Buffer buffer;
    InitBuffer(buffer);
    auto ios = MakeIos(&buffer, Hex, 0, 6);
    Require(vtable.putBool(&derived, &buffer, &ios, '#', true) == &buffer);
    Require(recordedCalls == 1 && recordedValue == 100 + '#' && buffer.sent.empty());
    ios.flags = BoolAlpha;
    Require(vtable.putBool(&derived, &buffer, &ios, '#', true) == &buffer);
    Require(recordedCalls == 1 && buffer.sent == "true");

    Buffer area;
    InitBuffer(area);
    char storage[2]{};
    area.putStart = storage;
    area.putCurrent = storage;
    area.putEnd = storage + 2;
    ios = MakeIos(&area, BoolAlpha, 0, 6);
    Require(LibcVtable().putBool(LibcxxNumPutFacet_nid_no_patch(), &area, &ios, ' ', false) == &area);
    Require(std::memcmp(storage, "fa", 2) == 0 && area.putCurrent == storage + 2 && area.sent == "lse" && area.overflowCalls == 3);
}

void TestFloating() {
    ExpectDouble(3.14159265, 0, "3.14159");
    ExpectDouble(1e20, 0, "1e+20");
    ExpectDouble(1e20, Uppercase, "1E+20");
    ExpectDouble(0.0001, 0, "0.0001");
    ExpectDouble(0.00001, 0, "1e-05");
    ExpectDouble(1234.5678, 0, "1.23e+03", 3);
    ExpectDouble(2.7, 0, "3", 0);
    ExpectDouble(3.14159, Fixed, "3.14", 2);
    ExpectDouble(2.7, Fixed, "3", 0);
    ExpectDouble(2.7, Fixed | ShowPoint, "3.", 0);
    ExpectDouble(1234.56, Scientific, "1.235e+03", 3);
    ExpectDouble(1234.56, Scientific | Uppercase, "1.235E+03", 3);
    ExpectDouble(1.5, ShowPos, "+1.5");
    ExpectDouble(2.0, ShowPoint, "2.00000");
    ExpectDouble(1.0, Fixed | Scientific, "0x1p+0", 2);
    ExpectDouble(0.5, Fixed | Scientific | Uppercase, "0X1P-1");
    ExpectDouble(0.5, Fixed, "0.500000000000000000000000000000", 30);
    ExpectDouble(std::numeric_limits<double>::infinity(), Fixed, "inf");
    ExpectDouble(std::numeric_limits<double>::infinity(), Fixed | Uppercase, "INF");
    ExpectDouble(-std::numeric_limits<double>::infinity(), 0, "-inf");
    ExpectDouble(std::numeric_limits<double>::quiet_NaN(), 0, "nan");
    Expect(&LibcxxNumPutVtable::putLongDouble, 1.5L, 0, "1.5");
    Expect(&LibcxxNumPutVtable::putLongDouble, 2.25L, Fixed, "2.250", 0, '*', 3);
}

void TestPunctuation() {
    PunctuatedLocale punctuated;
    currentLocale = &punctuated.locale;
    ExpectLong(1234567, Dec, "1.234.567");
    ExpectLong(123, Dec, "123");
    ExpectLong(1234, Dec, "1.234");
    ExpectLong(-1234567, Dec, "~1.234.567");
    Require(punctuated.ctype.rangeCalls == 0 && punctuated.ctype.widenCalls > 0);
    ExpectLong(-1234567, Dec | Internal, "~**1.234.567", 12);
    ExpectLong(-1234567, Dec | Left, "~1.234.567**", 12);
    ExpectLong(0xabcdef, Hex | ShowBase, "0xabc.def");
    ExpectDouble(1234567.25, Fixed, "1.234.567,25", 2);
    ExpectDouble(-0.5, 0, "~0,5");
    ExpectDouble(1e20, 0, "1e+20");
    ExpectDouble(12345.0, Fixed | Scientific, "0x1,81c8p+13");

    auto output = Put(&LibcxxNumPutVtable::putBool, true, BoolAlpha);
    RequireText(output.text, "oui");
    output = Put(&LibcxxNumPutVtable::putBool, false, BoolAlpha);
    RequireText(output.text, "a falsename longer than twenty-two");

    punctuated.numpunct.grouping = "\1\2";
    ExpectLong(123456, Dec, "1.23.45.6");
    punctuated.numpunct.grouping = std::string("\2\0", 2);
    ExpectLong(123456, Dec, "1234.56");
    punctuated.numpunct.grouping = "\2";
    ExpectDouble(123456.5, Fixed, "12.34.56,5", 1);

    punctuated.numpunct.grouping.clear();
    punctuated.ctype.widenCalls = 0;
    ExpectLong(-1234567, Dec, "~1234567");
    Require(punctuated.ctype.rangeCalls > 0 && punctuated.ctype.widenCalls == 0);
    ExpectDouble(-1234.5, Fixed, "~1234,5", 1);

    punctuated.ctype.from = 'a';
    punctuated.ctype.to = 'A';
    Expect(&LibcxxNumPutVtable::putPointer, reinterpret_cast<const void*>(std::uintptr_t{0xab}), 0, "Ab");
    currentLocale = nullptr;
}

void TestSingleFacetLocales() {
    PunctuatedLocale facets;
    auto numpunctOnly = Install(Classic(), &facets.numpunct.base, _ZNSt3__18numpunctIcE2idE_nid_postfix);
    currentLocale = &numpunctOnly;
    ExpectDouble(1234.5, Fixed, "1.234,50", 2);
    ExpectLong(-1234, Dec, "-1.234");
    auto ctypeOnly = Install(Classic(), &facets.ctype.base, _ZNSt3__15ctypeIcE2idE_nid_postfix);
    currentLocale = &ctypeOnly;
    ExpectLong(-1234, Dec, "~1234");
    ExpectDouble(-0.5, 0, "~0.5");
    currentLocale = nullptr;
    _ZNSt3__16localeD1Ev_nid_postfix(&ctypeOnly);
    _ZNSt3__16localeD1Ev_nid_postfix(&numpunctOnly);
}

struct ReplacingNumpunct {
    TestNumpunct punct;
    LibcxxIosBase* ios;
    bool released;
    bool usedAfterRelease;
};

ReplacingNumpunct* Replacing(const LibcxxFacet* self) {
    return const_cast<ReplacingNumpunct*>(reinterpret_cast<const ReplacingNumpunct*>(self));
}

void APS5_VABI MarkReleased(LibcxxFacet* self) {
    Replacing(self)->released = true;
}

void* APS5_VABI ReplacingGrouping(void* result, const LibcxxFacet* self) {
    auto* const facet = Replacing(self);
    LibcxxLocale old = facet->ios->locale;
    _ZNSt3__16localeC1ERKS0__nid_postfix(&facet->ios->locale, &Classic());
    _ZNSt3__16localeD1Ev_nid_postfix(&old);
    return MakeString(result, facet->punct.grouping);
}

char APS5_VABI ReplacingThousandsSep(const LibcxxFacet* self) {
    auto* const facet = Replacing(self);
    if (facet->released) facet->usedAfterRelease = true;
    return facet->punct.thousandsSep;
}

const void* const replacingVtable[8]{
    reinterpret_cast<const void*>(&FailFacetCall), reinterpret_cast<const void*>(&FailFacetCall), reinterpret_cast<const void*>(&MarkReleased),
    reinterpret_cast<const void*>(&DecimalPoint), reinterpret_cast<const void*>(&ReplacingThousandsSep), reinterpret_cast<const void*>(&ReplacingGrouping),
    reinterpret_cast<const void*>(&TruenameOf), reinterpret_cast<const void*>(&FalsenameOf),
};

void TestLocaleHeldWhileFormatting() {
    ReplacingNumpunct facet{{{reinterpret_cast<const GuestLocale::LibcxxFacetVtable*>(replacingVtable), -1}, ',', '.', "\3", "true", "false"}, nullptr, false, false};
    Buffer buffer;
    InitBuffer(buffer);
    auto ios = MakeIos(&buffer, Dec, 0, 6);
    ios.locale = Install(Classic(), &facet.punct.base, _ZNSt3__18numpunctIcE2idE_nid_postfix);
    facet.ios = &ios;
    LibcxxStreambuf* const out = LibcVtable().putLong(LibcxxNumPutFacet_nid_no_patch(), &buffer, &ios, '*', 1234567);
    Require(out == &buffer && !facet.usedAfterRelease && facet.released);
    RequireText(buffer.sent, "1.234.567");
    _ZNSt3__16localeD1Ev_nid_postfix(&ios.locale);
}

void TestFailures() {
    Buffer buffer;
    InitBuffer(buffer);
    buffer.budget = 2;
    auto ios = MakeIos(&buffer, Dec, 8, 6);
    const auto* facet = LibcxxNumPutFacet_nid_no_patch();
    Require(LibcVtable().putLong(facet, &buffer, &ios, '*', 12345) == nullptr);
    Require(buffer.sent == "**" && ios.width == 8);

    buffer = Buffer{};
    InitBuffer(buffer);
    buffer.budget = 2;
    ios = MakeIos(&buffer, Dec | Left, 8, 6);
    Require(LibcVtable().putDouble(facet, &buffer, &ios, '*', 1.25) == nullptr);
    Require(buffer.sent == "1." && ios.width == 8);

    buffer = Buffer{};
    InitBuffer(buffer);
    ios = MakeIos(&buffer, Dec, 8, 6);
    Require(LibcVtable().putLong(facet, nullptr, &ios, '*', 1) == nullptr);
    Require(buffer.xsputnCalls == 0 && ios.width == 8);

    buffer.budget = 2;
    ios.flags = BoolAlpha;
    Require(LibcVtable().putBool(facet, &buffer, &ios, '*', true) == nullptr);
    Require(buffer.sent == "tr" && buffer.overflowCalls == 3);
}

void TestFacetObject() {
    auto* const facet = LibcxxNumPutFacet_nid_no_patch();
    Require(facet == LibcxxNumPutFacet_nid_no_patch());
    const auto* const addressPoint = reinterpret_cast<const std::byte*>(facet->vtable);
    std::ptrdiff_t offsetToTop;
    const LibcException::TypeRecord* type;
    std::memcpy(&offsetToTop, addressPoint - 2 * sizeof(void*), sizeof(offsetToTop));
    std::memcpy(&type, addressPoint - sizeof(void*), sizeof(type));
    Require(offsetToTop == 0 && type != nullptr && type->base == &_ZTINSt3__16locale5facetE_nid_postfix);
    Require(std::strcmp(type->name, "NSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEEE") == 0);
    facet->vtable->destroy(facet);
    for (const auto release : {facet->vtable->deleteObject, facet->vtable->onZeroShared}) {
        bool thrown = false;
        try {
            release(facet);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        Require(thrown);
    }
}

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t UnitBuffered = 0x2000;

struct BasicIos {
    LibcxxIosBase base;
    void* tie;
    int fill;
};

static_assert(offsetof(BasicIos, fill) == 0x90 && sizeof(BasicIos) == 0x98);

struct Stream {
    const std::intptr_t* vptr{};
    unsigned char gap[0x18]{};
    BasicIos ios{};
    std::intptr_t vtable[3]{};
};

void InitStream(Stream& stream, Buffer* buffer, const LibcxxLocale& locale) {
    std::memset(&stream.ios, 0, sizeof(stream.ios));
    stream.vtable[0] = offsetof(Stream, ios);
    stream.vptr = stream.vtable + 3;
    stream.ios.base.flags = Dec;
    stream.ios.base.precision = 6;
    stream.ios.base.buffer = static_cast<LibcxxStreambuf*>(buffer);
    stream.ios.base.locale = locale;
    stream.ios.fill = Eof;
}

struct StreamLocale {
    PunctuatedLocale punctuated;
    LibcxxLocale locale{};

    explicit StreamLocale(LibcxxFacet* numPut) {
        punctuated.numpunct.decimalPoint = '.';
        punctuated.numpunct.thousandsSep = ',';
        punctuated.numpunct.grouping.clear();
        punctuated.numpunct.truename = "true";
        punctuated.numpunct.falsename = "false";
        punctuated.ctype.from = ' ';
        punctuated.ctype.to = '_';
        locale = Install(punctuated.locale, numPut, _ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix);
    }

    ~StreamLocale() {
        _ZNSt3__16localeD1Ev_nid_postfix(&locale);
    }

    StreamLocale(const StreamLocale&) = delete;
    StreamLocale& operator=(const StreamLocale&) = delete;
};

using What = const char* (APS5_VABI*)(const LibcException::ExceptionObject*);

const std::type_info* TypeOf(const LibcException::TypeRecord& record) {
    return reinterpret_cast<const std::type_info*>(&record);
}

template <typename TAction>
void RequireFailure(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(__cxa_current_exception_type_nid_postfix() == TypeOf(_ZTINSt3__18ios_base7failureE_nid_postfix), location);
        const auto* object = reinterpret_cast<const LibcException::LibcxxSystemErrorObject*>(&error);
        const auto what = std::bit_cast<What>(static_cast<const void* const*>(object->base.vtable)[2]);
        Require(std::string(what(&object->base)) == "ios_base::clear: unspecified iostream_category error", location);
        thrown = true;
    }
    Require(thrown, location);
}

template <typename TAction>
void RequireGuestError(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        Require(__cxa_current_exception_type_nid_postfix() == TypeOf(_ZTINSt3__112system_errorE_nid_postfix), location);
        thrown = true;
    }
    Require(thrown, location);
}

template <typename TAction>
void RequireInvalid(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, location);
}

void* InsertBool(Stream& stream, bool value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEb_nid_postfix(&stream, value);
}

void* InsertShort(Stream& stream, short value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEs_nid_postfix(&stream, value);
}

void* InsertUnsignedShort(Stream& stream, unsigned short value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEt_nid_postfix(&stream, value);
}

void* InsertInt(Stream& stream, int value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEi_nid_postfix(&stream, value);
}

void* InsertUnsigned(Stream& stream, unsigned int value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEj_nid_postfix(&stream, value);
}

void* InsertLong(Stream& stream, std::int64_t value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEl_nid_postfix(&stream, value);
}

void* InsertUnsignedLong(Stream& stream, std::uint64_t value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEm_nid_postfix(&stream, value);
}

void* InsertLongLong(Stream& stream, std::int64_t value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEx_nid_postfix(&stream, value);
}

void* InsertUnsignedLongLong(Stream& stream, std::uint64_t value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEy_nid_postfix(&stream, value);
}

void* InsertFloat(Stream& stream, float value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEf_nid_postfix(&stream, value);
}

void* InsertDouble(Stream& stream, double value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEd_nid_postfix(&stream, value);
}

void* InsertPointer(Stream& stream, const void* value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEPKv_nid_postfix(&stream, value);
}

template <typename TInsert, typename TValue>
std::string Inserted(TInsert insert, TValue value, std::uint32_t flags, std::int64_t width = 0, int fill = Eof, std::int64_t precision = 6) {
    StreamLocale locale(LibcxxNumPutFacet_nid_no_patch());
    Buffer buffer;
    InitBuffer(buffer);
    Stream stream;
    InitStream(stream, &buffer, locale.locale);
    stream.ios.base.flags = flags;
    stream.ios.base.width = width;
    stream.ios.base.precision = precision;
    stream.ios.fill = fill;
    Require(insert(stream, value) == &stream);
    Require(stream.ios.base.state == 0 && stream.ios.base.width == 0);
    Require(fill != Eof || stream.ios.fill == '_');
    return buffer.sent;
}

void TestInserters() {
    RequireText(Inserted(InsertBool, true, Dec), "1");
    RequireText(Inserted(InsertBool, false, Dec | BoolAlpha), "false");
    RequireText(Inserted(InsertShort, short{-5}, Dec), "-5");
    RequireText(Inserted(InsertUnsignedShort, std::uint16_t{65535}, Dec), "65535");
    RequireText(Inserted(InsertInt, -7, Dec), "-7");
    RequireText(Inserted(InsertUnsigned, 4000000000u, Dec), "4000000000");
    RequireText(Inserted(InsertLong, std::numeric_limits<std::int64_t>::min(), Dec), "-9223372036854775808");
    RequireText(Inserted(InsertUnsignedLong, std::numeric_limits<std::uint64_t>::max(), Dec), "18446744073709551615");
    RequireText(Inserted(InsertLongLong, std::numeric_limits<std::int64_t>::min(), Dec), "-9223372036854775808");
    RequireText(Inserted(InsertUnsignedLongLong, std::numeric_limits<std::uint64_t>::max(), Dec), "18446744073709551615");
    RequireText(Inserted(InsertLongLong, std::int64_t{-1}, Hex), "ffffffffffffffff");
    RequireText(Inserted(InsertLongLong, std::int64_t{5}, Dec | ShowPos), "+5");
    RequireText(Inserted(InsertUnsignedLongLong, std::uint64_t{255}, Hex | ShowBase, 6), "__0xff");
    RequireText(Inserted(InsertFloat, 0.1f, Dec), "0.1");
    RequireText(Inserted(InsertFloat, 0.1f, Dec, 0, Eof, 9), "0.100000001");
    RequireText(Inserted(InsertDouble, 2.5, Dec), "2.5");

    RequireText(Inserted(InsertShort, short{-1}, Hex), "ffff");
    RequireText(Inserted(InsertShort, short{-1}, Oct), "177777");
    RequireText(Inserted(InsertShort, short{-1}, Hex | Dec), "-1");
    RequireText(Inserted(InsertShort, short{-1}, Hex | ShowBase | Uppercase), "0XFFFF");
    RequireText(Inserted(InsertInt, -1, Hex), "ffffffff");
    RequireText(Inserted(InsertInt, -1, Oct | ShowBase), "037777777777");
    RequireText(Inserted(InsertInt, -1, 0), "-1");
    RequireText(Inserted(InsertInt, 255, Hex | ShowBase | Uppercase), "0XFF");
    RequireText(Inserted(InsertInt, 5, Dec | ShowPos), "+5");
    RequireText(Inserted(InsertUnsigned, 5u, Dec | ShowPos), "5");
    RequireText(Inserted(InsertLong, std::int64_t{-1}, Hex), "ffffffffffffffff");
    RequireText(Inserted(InsertUnsignedShort, std::uint16_t{8}, Oct | ShowBase), "010");

    RequireText(Inserted(InsertInt, 42, Dec, 6), "____42");
    RequireText(Inserted(InsertInt, -42, Dec | Internal, 6, '*'), "-***42");
    RequireText(Inserted(InsertInt, 42, Dec | Left, 6, '*'), "42****");
    RequireText(Inserted(InsertInt, 42, Dec | Right, 2, '*'), "42");
    RequireText(Inserted(InsertDouble, 3.14159, Fixed, 0, Eof, 2), "3.14");
    RequireText(Inserted(InsertFloat, 1.5f, Scientific, 0, Eof, 2), "1.50e+00");
    RequireText(Inserted(InsertDouble, 1234.56, Scientific | Uppercase, 10, '0', 3), "01.235E+03");
    RequireText(Inserted(InsertDouble, 2.0, ShowPoint), "2.00000");
    RequireText(Inserted(InsertDouble, 1.0, Fixed | Scientific), "0x1p+0");
}

struct RecordingNumPut {
    LibcxxFacet base;
    int calls;
    int slot;
    std::uint64_t integer;
    double floating;
    char fill;
    LibcxxStreambuf* out;
    void* ios;
    bool fail;
    bool throwGuest;
    bool released{};
};

LibcxxStreambuf* Record(const LibcxxFacet* self, int slot, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, std::uint64_t integer, double floating) {
    auto* const recording = const_cast<RecordingNumPut*>(reinterpret_cast<const RecordingNumPut*>(self));
    Require(!recording->released);
    ++recording->calls;
    recording->slot = slot;
    recording->out = out;
    recording->ios = ios;
    recording->fill = fill;
    recording->integer = integer;
    recording->floating = floating;
    if (recording->throwGuest) _ZNSt3__120__throw_system_errorEiPKc_nid_postfix(5, "num_put");
    return recording->fail ? nullptr : out;
}

LibcxxStreambuf* APS5_VABI RecordBool(const LibcxxFacet* self, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, bool value) {
    return Record(self, 3, out, ios, fill, value, 0);
}

LibcxxStreambuf* APS5_VABI RecordLong(const LibcxxFacet* self, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, std::int64_t value) {
    return Record(self, 4, out, ios, fill, static_cast<std::uint64_t>(value), 0);
}

LibcxxStreambuf* APS5_VABI RecordLongLong(const LibcxxFacet* self, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, std::int64_t value) {
    return Record(self, 5, out, ios, fill, static_cast<std::uint64_t>(value), 0);
}

LibcxxStreambuf* APS5_VABI RecordUnsignedLongLong(const LibcxxFacet* self, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, std::uint64_t value) {
    return Record(self, 7, out, ios, fill, value, 0);
}

LibcxxStreambuf* APS5_VABI RecordUnsigned(const LibcxxFacet* self, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, std::uint64_t value) {
    return Record(self, 6, out, ios, fill, value, 0);
}

LibcxxStreambuf* APS5_VABI RecordDouble(const LibcxxFacet* self, LibcxxStreambuf* out, LibcxxIosBase* ios, char fill, double value) {
    return Record(self, 8, out, ios, fill, 0, value);
}

const LibcxxNumPutVtable recordingVtable{
    {FailFacetCall, FailFacetCall, KeepFacet},
    RecordBool, RecordLong, RecordLongLong, RecordUnsigned, RecordUnsignedLongLong, RecordDouble, nullptr, nullptr,
};

void APS5_VABI MarkNumPutReleased(LibcxxFacet* self) {
    reinterpret_cast<RecordingNumPut*>(self)->released = true;
}

struct ReplacingCtype {
    LibcxxFacet base;
    LibcxxIosBase* ios;
    LibcxxStreambuf* buffer;
};

char APS5_VABI ReplaceStreamContext(const LibcxxFacet* self, char value) {
    const auto& facet = *reinterpret_cast<const ReplacingCtype*>(self);
    LibcxxLocale previous{};
    _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&previous, facet.ios, &Classic());
    _ZNSt3__16localeD1Ev_nid_postfix(&previous);
    facet.ios->buffer = facet.buffer;
    return value;
}

void TestFillKeepsSelectedFacet() {
    auto methods = recordingVtable;
    methods.facet.onZeroShared = MarkNumPutReleased;
    RecordingNumPut recording{{&methods.facet, -1}};
    const struct {
        GuestLocale::LibcxxFacetVtable facet;
        std::uintptr_t beforeWiden[4];
        char (APS5_VABI* widen)(const LibcxxFacet*, char);
    } ctypeMethods{{FailFacetCall, FailFacetCall, KeepFacet}, {}, ReplaceStreamContext};

    Buffer original;
    Buffer replacement;
    InitBuffer(original);
    InitBuffer(replacement);
    Stream stream;
    ReplacingCtype ctype{{&ctypeMethods.facet, -1}, &stream.ios.base, &replacement};
    auto withCtype = Install(Classic(), &ctype.base, _ZNSt3__15ctypeIcE2idE_nid_postfix);
    const auto locale = Install(withCtype, &recording.base, _ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix);
    _ZNSt3__16localeD1Ev_nid_postfix(&withCtype);
    InitStream(stream, &original, locale);

    InsertInt(stream, 17);
    Require(recording.calls == 1 && recording.released && recording.integer == 17);
    Require(recording.out == &replacement && stream.ios.base.state == 0);
    _ZNSt3__16localeD1Ev_nid_postfix(&stream.ios.base.locale);
}

void TestGuestFacet() {
    RecordingNumPut recording{{&recordingVtable.facet, -1}, 0, 0, 0, 0, 0, nullptr, nullptr, false, false};
    StreamLocale locale(&recording.base);
    Buffer buffer;
    InitBuffer(buffer);
    Stream stream;
    InitStream(stream, &buffer, locale.locale);

    stream.ios.base.flags = Hex;
    InsertShort(stream, -1);
    Require(recording.calls == 1 && recording.slot == 4 && recording.integer == 0xffff && recording.fill == '_');
    Require(recording.out == &buffer && recording.ios == &stream.ios.base && stream.ios.fill == '_');
    stream.ios.fill = '#';
    InsertInt(stream, -2);
    Require(recording.calls == 2 && recording.slot == 4 && recording.integer == 0xfffffffe && recording.fill == '#');
    stream.ios.base.flags = Dec;
    InsertInt(stream, -2);
    Require(recording.slot == 4 && recording.integer == static_cast<std::uint64_t>(std::int64_t{-2}));
    InsertUnsignedShort(stream, 7);
    Require(recording.slot == 6 && recording.integer == 7);
    InsertUnsigned(stream, 4000000000u);
    Require(recording.slot == 6 && recording.integer == 4000000000u);
    InsertLong(stream, -3);
    Require(recording.slot == 4 && recording.integer == static_cast<std::uint64_t>(std::int64_t{-3}));
    InsertUnsignedLong(stream, 9);
    Require(recording.slot == 6 && recording.integer == 9);
    InsertBool(stream, true);
    Require(recording.slot == 3 && recording.integer == 1);
    InsertFloat(stream, 1.5f);
    Require(recording.slot == 8 && recording.floating == 1.5);
    InsertDouble(stream, 0.25);
    Require(recording.slot == 8 && recording.floating == 0.25 && recording.calls == 10);
    InsertLongLong(stream, -4);
    Require(recording.slot == 5 && recording.integer == static_cast<std::uint64_t>(std::int64_t{-4}));
    InsertUnsignedLongLong(stream, 11);
    Require(recording.slot == 7 && recording.integer == 11 && recording.calls == 12);
    Require(stream.ios.base.state == 0 && buffer.sent.empty());

    recording.fail = true;
    InsertInt(stream, 1);
    Require(stream.ios.base.state == (BadBit | FailBit));
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = FailBit;
    InsertInt(stream, 1);
    Require(stream.ios.base.state == (BadBit | FailBit));
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    RequireFailure([&] { InsertInt(stream, 1); });
    Require(stream.ios.base.state == (BadBit | FailBit));
    recording.fail = false;

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = 0;
    recording.throwGuest = true;
    InsertInt(stream, 1);
    Require(stream.ios.base.state == BadBit);
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    RequireGuestError([&] { InsertInt(stream, 1); });
    Require(stream.ios.base.state == BadBit);
    recording.throwGuest = false;

    const auto calls = recording.calls;
    stream.ios.base.exceptions = 0;
    stream.ios.base.state = FailBit;
    stream.ios.fill = Eof;
    InsertInt(stream, 1);
    InsertDouble(stream, 1);
    Require(recording.calls == calls && stream.ios.base.state == FailBit && stream.ios.fill == Eof);

    stream.ios.base.state = 0;
    stream.ios.base.flags = Dec | UnitBuffered;
    InsertInt(stream, 1);
    Require(recording.calls == calls + 1 && buffer.syncCalls == 1);
}

void TestStreamFailures() {
    StreamLocale locale(LibcxxNumPutFacet_nid_no_patch());
    Buffer buffer;
    InitBuffer(buffer);
    buffer.budget = 0;
    Stream stream;
    InitStream(stream, &buffer, locale.locale);
    stream.ios.base.width = 4;
    InsertInt(stream, 42);
    Require(stream.ios.base.state == (BadBit | FailBit) && stream.ios.base.width == 4);

    stream.ios.base.state = 0;
    stream.ios.base.flags = BoolAlpha;
    InsertBool(stream, true);
    Require(stream.ios.base.state == (BadBit | FailBit) && stream.ios.base.width == 4);
    Require(buffer.overflowCalls == 1);

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    RequireFailure([&] { InsertDouble(stream, 1.0); });
    Require(stream.ios.base.state == (BadBit | FailBit));

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = 0;
    stream.ios.base.locale = Classic();
    InsertInt(stream, 42);
    Require(stream.ios.base.state == (BadBit | FailBit));

    stream.ios.base.state = 0;
    stream.ios.base.locale.imp = nullptr;
    RequireInvalid([&] { InsertInt(stream, 42); });
    Require(stream.ios.base.state == 0);
    RequireInvalid([] { _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEi_nid_postfix(nullptr, 1); });
}

void TestInsertPointer() {
    const auto* const value = reinterpret_cast<const void*>(std::uintptr_t{0x12ab});
    RequireText(Inserted(InsertPointer, value, 0), "12ab");
    RequireText(Inserted(InsertPointer, value, 0, 9, '*'), "*****12ab");
}

void TestClassicLocale() {
    Require(_ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(&Classic(),
        &_ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix) == LibcxxNumPutFacet_nid_no_patch());
    Buffer buffer;
    InitBuffer(buffer);
    Stream stream;
    InitStream(stream, &buffer, Classic());
    _ZNSt3__18ios_base4initEPv_nid_postfix(&stream.ios, static_cast<LibcxxStreambuf*>(&buffer));
    stream.ios.fill = Eof;
    stream.ios.base.width = 5;
    InsertInt(stream, -42);
    Require(stream.ios.fill == ' ' && stream.ios.base.width == 0);
    stream.ios.base.flags |= BoolAlpha;
    InsertBool(stream, false);
    stream.ios.base.flags = Fixed;
    stream.ios.base.precision = 2;
    InsertDouble(stream, 1234.5);
    RequireText(buffer.sent, "  -42false1234.50");
    Require(stream.ios.base.state == 0);
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(&stream.ios);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestIntegers();
    TestPadding();
    TestBool();
    TestFloating();
    TestPunctuation();
    TestSingleFacetLocales();
    TestLocaleHeldWhileFormatting();
    TestFailures();
    TestFacetObject();
    TestInserters();
    TestGuestFacet();
    TestFillKeepsSelectedFacet();
    TestStreamFailures();
    TestInsertPointer();
    TestClassicLocale();
    std::puts("libc++ num_put tests passed");
    return 0;
}
