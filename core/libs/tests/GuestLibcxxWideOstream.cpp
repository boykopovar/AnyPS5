#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"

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
#include <string_view>

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxLocale;

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t BoolAlpha = 0x1;
constexpr std::uint32_t Dec = 0x2;
constexpr std::uint32_t Hex = 0x8;
constexpr std::uint32_t Internal = 0x10;
constexpr std::uint32_t Left = 0x20;
constexpr std::uint32_t Oct = 0x40;
constexpr std::uint32_t ShowBase = 0x200;
constexpr std::uint32_t ShowPos = 0x800;
constexpr std::uint32_t UnitBuffered = 0x2000;
constexpr std::uint32_t Uppercase = 0x4000;
constexpr int Eof = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

struct Buffer {
    LibcxxWideStreambuf base{};
    std::u16string sent;
    std::int64_t budget{std::numeric_limits<std::int64_t>::max()};
    int overflowCalls{};
    int syncCalls{};
    bool throws{};
};

Buffer* Self(void* base) {
    return reinterpret_cast<Buffer*>(base);
}

int APS5_VABI Sync(void* self) {
    ++Self(self)->syncCalls;
    return 0;
}

std::int64_t APS5_VABI Xsputn(LibcxxWideStreambuf* self, const char16_t* data, std::int64_t count) {
    auto* const buffer = Self(self);
    if (buffer->throws) throw std::runtime_error("sink");
    const auto accepted = std::min(count, buffer->budget);
    buffer->budget -= accepted;
    buffer->sent.append(data, static_cast<std::size_t>(accepted));
    return accepted;
}

int APS5_VABI Overflow(void* self, int value) {
    auto* const buffer = Self(self);
    ++buffer->overflowCalls;
    if (buffer->budget == 0) return Eof;
    --buffer->budget;
    buffer->sent += static_cast<char16_t>(value);
    return value;
}

const LibcxxWideStreambufVtable bufferVtable{.sync = Sync, .xsputn = Xsputn, .overflow = Overflow};

struct Stream {
    const std::intptr_t* vptr{};
    GuestLocale::LibcxxIosBase ios{};
    void* tie{};
    int fill{Eof};
    std::intptr_t vtable[3]{};
    Buffer buffer;

    explicit Stream(const LibcxxLocale* locale = nullptr) {
        vtable[0] = offsetof(Stream, ios);
        vptr = vtable + 3;
        buffer.base.vtable = &bufferVtable;
        ios.flags = Dec;
        ios.precision = 6;
        ios.buffer = &buffer.base;
        ios.locale = locale == nullptr ? *_ZNSt3__16locale7classicEv_nid_postfix() : *locale;
    }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
};

static_assert(offsetof(Stream, tie) - offsetof(Stream, ios) == 0x88 && offsetof(Stream, fill) - offsetof(Stream, ios) == 0x90);

template <typename TValue>
using Inserter = void* (APS5_VABI*)(void*, TValue);

template <typename TValue>
void Expect(Inserter<TValue> insert, TValue value, std::uint32_t flags, std::u16string_view expected, std::int64_t width = 0, int fill = Eof,
    const LibcxxLocale* locale = nullptr, std::source_location location = std::source_location::current()) {
    Stream stream(locale);
    stream.ios.flags = flags;
    stream.ios.width = width;
    stream.fill = fill;
    Require(insert(&stream, value) == &stream, location);
    Require(stream.buffer.sent == expected && stream.ios.state == 0, location);
    Require(stream.ios.width == 0 || (flags & BoolAlpha) != 0, location);
    Require(stream.fill == (fill == Eof ? u' ' : fill), location);
}

constexpr auto InsertBool = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEb_nid_postfix;
constexpr auto InsertPointer = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEPKv_nid_postfix;
constexpr auto InsertShort = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEs_nid_postfix;
constexpr auto InsertUnsignedShort = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEt_nid_postfix;
constexpr auto InsertInt = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEi_nid_postfix;
constexpr auto InsertUnsigned = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEj_nid_postfix;
constexpr auto InsertLong = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEl_nid_postfix;
constexpr auto InsertUnsignedLong = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEm_nid_postfix;
constexpr auto InsertLongLong = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEx_nid_postfix;
constexpr auto InsertUnsignedLongLong = _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEElsEy_nid_postfix;

void TestInserters() {
    Expect(InsertBool, true, Dec, u"1");
    Expect(InsertBool, true, BoolAlpha, u"true", 0, u'#');
    Expect(InsertBool, false, BoolAlpha, u"false", 0, u'#');
    Expect<const void*>(InsertPointer, reinterpret_cast<const void*>(std::uintptr_t{0x1234}), Dec, u"1234");
    Expect<const void*>(InsertPointer, reinterpret_cast<const void*>(std::uintptr_t{0x1234}), Internal, u"****1234", 8, u'*');
    Expect(InsertShort, short{-2}, Dec, u"-2");
    Expect(InsertShort, short{-2}, Hex, u"fffe");
    Expect(InsertUnsignedShort, static_cast<unsigned short>(65535), Dec, u"65535");
    Expect(InsertInt, -7, Dec | Internal, u"-__7", 4, u'_');
    Expect(InsertInt, -7, Dec | Left, u"-7\u2026\u2026", 4, 0x2026);
    Expect(InsertInt, -1, Oct | ShowBase, u"037777777777");
    Expect(InsertInt, 42, Dec | ShowPos, u"   +42", 6);
    Expect(InsertUnsigned, 0xbeefu, Hex | ShowBase | Uppercase, u"0XBEEF");
    Expect(InsertLong, std::numeric_limits<std::int64_t>::min(), Dec, u"-9223372036854775808");
    Expect(InsertUnsignedLong, std::numeric_limits<std::uint64_t>::max(), Dec, u"18446744073709551615");
    Expect(InsertLongLong, std::int64_t{-1}, Hex, u"ffffffffffffffff");
    Expect(InsertUnsignedLongLong, std::uint64_t{0}, Dec, u"0");
}

void APS5_VABI KeepFacet(LibcxxFacet*) {}
char16_t APS5_VABI CommaPoint(const LibcxxFacet*) { return u','; }
char16_t APS5_VABI SpaceSeparator(const LibcxxFacet*) { return u'\u2009'; }

void* APS5_VABI ThreeDigits(void* result, const LibcxxFacet*) {
    std::memset(result, 0, 24);
    std::memcpy(result, "\2\3", 2);
    return result;
}

void* APS5_VABI ShortName(void* result, const LibcxxFacet*) {
    const char16_t text[] = {2, u'\u00f6', 0};
    std::memset(result, 0, 24);
    std::memcpy(result, text, sizeof(text));
    return result;
}

void* APS5_VABI LongName(void* result, const LibcxxFacet*) {
    constexpr std::u16string_view name = u"keineswegs, nein";
    auto* const data = static_cast<char16_t*>(_Znwm_nid_postfix(48));
    std::copy(name.begin(), name.end(), data);
    data[name.size()] = 0;
    const std::uint64_t words[] = {24 | 1, name.size(), reinterpret_cast<std::uintptr_t>(data)};
    std::memcpy(result, words, sizeof(words));
    return result;
}

struct PunctVtable {
    GuestLocale::LibcxxFacetVtable facet;
    char16_t (APS5_VABI* decimalPoint)(const LibcxxFacet*);
    char16_t (APS5_VABI* thousandsSep)(const LibcxxFacet*);
    void* (APS5_VABI* grouping)(void*, const LibcxxFacet*);
    void* (APS5_VABI* truename)(void*, const LibcxxFacet*);
    void* (APS5_VABI* falsename)(void*, const LibcxxFacet*);
};

void TestLocale() {
    static const PunctVtable vtable{{KeepFacet, KeepFacet, KeepFacet}, CommaPoint, SpaceSeparator, ThreeDigits, ShortName, LongName};
    LibcxxFacet facet{&vtable.facet, -1};
    const auto* const classic = _ZNSt3__16locale7classicEv_nid_postfix();
    LibcxxLocale locale{};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&locale, classic, &facet,
        _ZNSt3__16locale2id5__getEv_nid_postfix(&_ZNSt3__18numpunctIwE2idE_nid_postfix));
    Expect(InsertInt, -1234567, Dec, u"-1\u2009234\u2009567", 0, u' ', &locale);
    Expect(InsertInt, 0x1234, Hex | ShowBase, u"0x1\u2009234", 0, u' ', &locale);
    Expect(InsertBool, true, BoolAlpha, u"\u00f6", 0, u' ', &locale);
    Expect(InsertBool, false, BoolAlpha, u"keineswegs, nein", 0, u' ', &locale);
    _ZNSt3__16localeD1Ev_nid_postfix(&locale);

    auto& id = _ZNSt3__17num_putIwNS_19ostreambuf_iteratorIwNS_11char_traitsIwEEEEE2idE_nid_postfix;
    Require(_ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(classic, &id));
    Require(_ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(classic, &id) == LibcxxWideNumPutFacet_nid_no_patch());
    Require(LibcxxWideNumPutFacet_nid_no_patch() != LibcxxNumPutFacet_nid_no_patch());
}

void* Put(Stream& stream, char16_t value) {
    return _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE3putEw_nid_postfix(&stream, value);
}

void TestPut() {
    Stream stream;
    char16_t area[2] = {u'#', u'#'};
    stream.buffer.base.putStart = stream.buffer.base.putCurrent = area;
    stream.buffer.base.putEnd = area + 1;
    Require(Put(stream, u'\u20ac') == &stream && area[0] == u'\u20ac' && area[1] == u'#');
    Require(stream.buffer.base.putCurrent == area + 1 && stream.buffer.overflowCalls == 0);
    Put(stream, u'\uffff');
    Require(stream.buffer.overflowCalls == 1 && stream.buffer.sent == u"\uffff" && stream.ios.state == 0);
    stream.buffer.budget = 0;
    Put(stream, u'x');
    Require(stream.ios.state == BadBit);
    Put(stream, u'y');
    Require(stream.buffer.overflowCalls == 2 && stream.buffer.sent == u"\uffff");
}

void TestSentry() {
    struct Sentry {
        bool ok;
        void* stream;
    };
    Stream stream;
    Stream tie;
    stream.tie = &tie;
    stream.ios.flags |= UnitBuffered;
    Sentry sentry{};
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE6sentryC1ERS3__nid_postfix(&sentry, &stream);
    Require(sentry.ok && sentry.stream == &stream && tie.buffer.syncCalls == 1 && stream.buffer.syncCalls == 0);
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE6sentryD1Ev_nid_postfix(&sentry);
    Require(stream.buffer.syncCalls == 1 && tie.buffer.syncCalls == 1);
    stream.ios.state = FailBit;
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE6sentryC1ERS3__nid_postfix(&sentry, &stream);
    Require(!sentry.ok && tie.buffer.syncCalls == 1);
    _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE6sentryD1Ev_nid_postfix(&sentry);
    Require(stream.buffer.syncCalls == 1);
}

void TestFailures() {
    Stream full;
    full.buffer.budget = 2;
    InsertInt(&full, 12345);
    Require(full.buffer.sent == u"12" && full.ios.state == (BadBit | FailBit));
    InsertInt(&full, 1);
    Require(full.buffer.sent == u"12");

    Stream throwing;
    throwing.buffer.throws = true;
    InsertInt(&throwing, 1);
    Require(throwing.ios.state == BadBit);
    throwing.ios.state = 0;
    throwing.ios.exceptions = BadBit;
    bool thrown = false;
    try {
        InsertInt(&throwing, 1);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown && throwing.ios.state == BadBit);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestInserters();
    TestLocale();
    TestPut();
    TestSentry();
    TestFailures();
    std::puts("libc++ wide ostream tests passed");
    return 0;
}
