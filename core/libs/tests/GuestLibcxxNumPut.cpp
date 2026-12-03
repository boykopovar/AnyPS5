#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxIosBase;
using GuestLocale::LibcxxLocale;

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

struct Buffer {
    const void* const* vtable{};
    void* locale{};
    char* getStart{};
    char* getCurrent{};
    char* getEnd{};
    char* putStart{};
    char* putCurrent{};
    char* putEnd{};
    std::int64_t budget{std::numeric_limits<std::int64_t>::max()};
    int xsputnCalls{};
    int overflowCalls{};
    int syncCalls{};
    std::string sent;
};

static_assert(offsetof(Buffer, putCurrent) == 0x30 && offsetof(Buffer, putEnd) == 0x38);

int APS5_VABI Sync(Buffer* buffer) {
    ++buffer->syncCalls;
    return 0;
}

std::int64_t APS5_VABI Xsputn(Buffer* buffer, const char* data, std::int64_t count) {
    ++buffer->xsputnCalls;
    const auto accepted = std::min(count, buffer->budget);
    buffer->budget -= accepted;
    buffer->sent.append(data, static_cast<std::size_t>(accepted));
    return accepted;
}

int APS5_VABI Overflow(Buffer* buffer, int value) {
    ++buffer->overflowCalls;
    if (buffer->budget == 0) return Eof;
    --buffer->budget;
    buffer->sent += static_cast<char>(value);
    return value;
}

const void* const bufferVtable[14]{
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Sync),
    nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Xsputn), reinterpret_cast<const void*>(&Overflow),
};

template <typename TValue>
using PutMethod = void* (APS5_VABI*)(const LibcxxFacet*, void*, LibcxxIosBase*, char, TValue);

struct NumPutVtable {
    GuestLocale::LibcxxFacetVtable facet;
    PutMethod<bool> putBool;
    PutMethod<std::int64_t> putLong;
    PutMethod<std::int64_t> putLongLong;
    PutMethod<std::uint64_t> putUnsignedLong;
    PutMethod<std::uint64_t> putUnsignedLongLong;
    PutMethod<double> putDouble;
    PutMethod<long double> putLongDouble;
    PutMethod<const void*> putPointer;
};

static_assert(offsetof(NumPutVtable, putBool) == 0x18 && sizeof(NumPutVtable) == 0x58);

const NumPutVtable& LibcVtable() {
    return *reinterpret_cast<const NumPutVtable*>(LibcxxNumPutFacet_nid_no_patch()->vtable);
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
    buffer.vtable = bufferVtable;
}

LibcxxIosBase MakeIos(Buffer* buffer, std::uint32_t flags, std::int64_t width, std::int64_t precision) {
    LibcxxIosBase ios{};
    ios.flags = flags;
    ios.width = width;
    ios.precision = precision;
    ios.buffer = buffer;
    ios.locale = currentLocale != nullptr ? *currentLocale : Classic();
    return ios;
}

template <typename TValue>
Output Put(PutMethod<TValue> NumPutVtable::*slot, TValue value, std::uint32_t flags, std::int64_t width = 0, char fill = '*', std::int64_t precision = 6) {
    Buffer buffer;
    InitBuffer(buffer);
    auto ios = MakeIos(&buffer, flags, width, precision);
    const LibcxxFacet* facet = LibcxxNumPutFacet_nid_no_patch();
    void* const out = (LibcVtable().*slot)(facet, &buffer, &ios, fill, value);
    Require(out == nullptr || out == &buffer);
    return {buffer.sent, ios.width, out == nullptr};
}

template <typename TValue>
void Expect(PutMethod<TValue> NumPutVtable::*slot, TValue value, std::uint32_t flags, const char* expected, std::int64_t width = 0, char fill = '*', std::int64_t precision = 6,
    std::source_location location = std::source_location::current()) {
    const auto output = Put(slot, value, flags, width, fill, precision);
    RequireText(output.text, expected, location);
    Require(output.width == 0 && !output.failed, location);
}

void ExpectLong(std::int64_t value, std::uint32_t flags, const char* expected, std::int64_t width = 0, std::source_location location = std::source_location::current()) {
    Expect(&NumPutVtable::putLong, value, flags, expected, width, '*', 6, location);
}

void ExpectDouble(double value, std::uint32_t flags, const char* expected, std::int64_t precision = 6, std::int64_t width = 0,
    std::source_location location = std::source_location::current()) {
    Expect(&NumPutVtable::putDouble, value, flags, expected, width, '*', precision, location);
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
    Expect(&NumPutVtable::putLongLong, std::int64_t{-5}, Dec | ShowPos, "-5");
    Expect(&NumPutVtable::putLongLong, std::int64_t{5}, Dec | ShowPos, "+5");
    Expect(&NumPutVtable::putUnsignedLong, std::numeric_limits<std::uint64_t>::max(), Dec, "18446744073709551615");
    Expect(&NumPutVtable::putUnsignedLong, std::uint64_t{5}, Dec | ShowPos, "5");
    Expect(&NumPutVtable::putUnsignedLong, std::numeric_limits<std::uint64_t>::max(), Oct | ShowBase, "01777777777777777777777");
    Expect(&NumPutVtable::putUnsignedLongLong, std::uint64_t{0xbeef}, Hex | Uppercase, "BEEF");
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
    Expect(&NumPutVtable::putLong, std::int64_t{7}, Dec, "  7", 3, ' ');
    ExpectDouble(-1.5, Internal, "-****1.5", 6, 8);
    ExpectDouble(1.5, Left, "1.5***", 6, 6);
    ExpectDouble(1.0, Fixed | Scientific | Internal, "0x****1p+0", 6, 10);
    Expect(&NumPutVtable::putPointer, reinterpret_cast<const void*>(std::uintptr_t{0x1234}), 0, "******1234", 10);
    Expect(&NumPutVtable::putPointer, reinterpret_cast<const void*>(std::uintptr_t{0x1234}), Left, "1234******", 10);
}

std::uint64_t recordedValue = 0;
int recordedCalls = 0;

void* APS5_VABI RecordUnsignedLong(const LibcxxFacet*, void* out, LibcxxIosBase*, char fill, std::uint64_t value) {
    ++recordedCalls;
    recordedValue = value * 100 + static_cast<unsigned char>(fill);
    return out;
}

void TestBool() {
    Expect(&NumPutVtable::putBool, true, Dec, "1");
    Expect(&NumPutVtable::putBool, false, Dec, "0");
    Expect(&NumPutVtable::putBool, true, Dec, "**1", 3);
    Expect(&NumPutVtable::putBool, true, Dec | ShowPos, "1");

    auto output = Put(&NumPutVtable::putBool, true, BoolAlpha);
    RequireText(output.text, "true");
    output = Put(&NumPutVtable::putBool, false, BoolAlpha | Uppercase);
    RequireText(output.text, "false");
    output = Put(&NumPutVtable::putBool, true, BoolAlpha | Right, 8);
    RequireText(output.text, "true");
    Require(output.width == 8 && !output.failed);

    NumPutVtable vtable = LibcVtable();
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
    Expect(&NumPutVtable::putLongDouble, 1.5L, 0, "1.5");
    Expect(&NumPutVtable::putLongDouble, 2.25L, Fixed, "2.250", 0, '*', 3);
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

    auto output = Put(&NumPutVtable::putBool, true, BoolAlpha);
    RequireText(output.text, "oui");
    output = Put(&NumPutVtable::putBool, false, BoolAlpha);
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
    Expect(&NumPutVtable::putPointer, reinterpret_cast<const void*>(std::uintptr_t{0xab}), 0, "Ab");
    currentLocale = nullptr;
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

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestIntegers();
    TestPadding();
    TestBool();
    TestFloating();
    TestPunctuation();
    TestFailures();
    TestFacetObject();
    std::puts("libc++ num_put tests passed");
    return 0;
}
