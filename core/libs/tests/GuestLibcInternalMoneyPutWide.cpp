#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

using Wide = std::vector<std::uint16_t>;

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosRight = 0x4;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosShowBase = 0x80;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal money_put<wchar_t>: %s\n", message);
    std::abort();
}

template<typename Function>
bool ThrowsGuestFault(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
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

void APS5_VABI TestFacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI TestFacetRelease(GuestLocale::Facet*) { return nullptr; }
const GuestLocale::FacetVtable g_testFacet{TestFacetNop, TestFacetNop, TestFacetNop, TestFacetRelease};

Wide W(const char* text) {
    Wide out;
    for (const char* p = text; *p != '\0'; ++p) out.push_back(static_cast<std::uint16_t>(static_cast<unsigned char>(*p)));
    return out;
}

Wide Fullwidth(const Wide& ascii) {
    Wide out;
    for (const std::uint16_t unit : ascii) out.push_back(unit >= '0' && unit <= '9' ? static_cast<std::uint16_t>(0xff10 + (unit - '0')) : unit);
    return out;
}

Wide FormatUnits(long double value) {
    char buffer[40]{};
    Require(sprintf_s_nid_postfix(buffer, sizeof(buffer), "%.0Lf", value) > 0, "format the expected digits");
    return W(buffer);
}

Wide Concat(Wide first, const Wide& second) {
    first.insert(first.end(), second.begin(), second.end());
    return first;
}

struct WideOutputStreambuf {
    GuestLocale::Streambuf buffer;
    std::vector<std::uint16_t> storage;
    char* nextPtr;
    char* endPtr;
    Wide overflowed;
    std::size_t acceptLimit;
    int overflowCalls;
};

int APS5_VABI WideTestOverflow(GuestLocale::Streambuf* self, int character) {
    auto* sb = reinterpret_cast<WideOutputStreambuf*>(self);
    ++sb->overflowCalls;
    if (sb->overflowed.size() >= sb->acceptLimit) return -1;
    sb->overflowed.push_back(static_cast<std::uint16_t>(character));
    return character;
}

const GuestLocale::StreambufVtable g_wideOutputVtable{{}, WideTestOverflow};

struct Sink {
    WideOutputStreambuf sb{};

    explicit Sink(std::size_t bufferedSlots, std::size_t acceptLimit = SIZE_MAX) {
        sb.buffer.vtable = &g_wideOutputVtable;
        sb.acceptLimit = acceptLimit;
        if (bufferedSlots == 0) return;
        sb.storage.assign(bufferedSlots, 0);
        sb.nextPtr = reinterpret_cast<char*>(sb.storage.data());
        sb.endPtr = reinterpret_cast<char*>(sb.storage.data() + sb.storage.size());
        sb.buffer.putNext = &sb.nextPtr;
        sb.buffer.putEnd = &sb.endPtr;
    }

    Sink(const Sink&) = delete;
    Sink& operator=(const Sink&) = delete;

    GuestLocale::OutputIterator Iterator() { return {false, &sb.buffer}; }

    Wide Written() const {
        Wide out;
        if (sb.nextPtr != nullptr) out.assign(sb.storage.data(), reinterpret_cast<const std::uint16_t*>(sb.nextPtr));
        out.insert(out.end(), sb.overflowed.begin(), sb.overflowed.end());
        return out;
    }
};

struct WideGuestString {
    Wide heap;
    GuestLocale::String value{};

    explicit WideGuestString(const Wide& text) {
        constexpr std::size_t wideInline = 7;
        if (text.size() <= wideInline) {
            if (!text.empty()) std::memcpy(value.buffer, text.data(), text.size() * sizeof(std::uint16_t));
            value.capacity = wideInline;
        } else {
            heap = text;
            heap.push_back(0);
            value.pointer = reinterpret_cast<char*>(heap.data());
            value.capacity = text.size();
        }
        value.size = text.size();
    }

    WideGuestString(const WideGuestString&) = delete;
    WideGuestString& operator=(const WideGuestString&) = delete;
};

GuestLocale::Facet MakeWideMoneyPut() {
    GuestLocale::Facet facet{};
    GuestLocale::LocinfoStorage info{};
    _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(&facet, &info, 1);
    return facet;
}

Wide PutValue(const GuestLocale::Facet& facet, bool international, GuestLocale::IosBase& stream, std::uint16_t fill, long double value, std::size_t bufferedSlots = 4) {
    Sink sink(bufferedSlots);
    const GuestLocale::OutputIterator result = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), international, &stream, fill, value);
    Require(!result.failed && result.buffer == &sink.sb.buffer, "put(long double) returns the iterator it wrote through");
    return sink.Written();
}

Wide PutDigits(const GuestLocale::Facet& facet, bool international, GuestLocale::IosBase& stream, std::uint16_t fill, const Wide& digits, std::size_t bufferedSlots = 4) {
    Sink sink(bufferedSlots);
    const WideGuestString text(digits);
    const GuestLocale::OutputIterator result = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, sink.Iterator(), international, &stream, fill, &text.value);
    Require(!result.failed && result.buffer == &sink.sb.buffer, "put(wstring) returns the iterator it wrote through");
    return sink.Written();
}

Wide PutField(const GuestLocale::Facet& facet, bool international, GuestLocale::IosBase& stream, std::uint16_t fill, bool negative, const Wide& digits, std::uint16_t zero) {
    Sink sink(4);
    const WideGuestString text(digits);
    const GuestLocale::OutputIterator result = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(&facet, sink.Iterator(), international, &stream, fill, negative, &text.value, zero);
    Require(!result.failed && result.buffer == &sink.sb.buffer, "_Putmfld returns the iterator it wrote through");
    return sink.Written();
}

struct WideInputStreambufVtable {
    const void* reserved[7];
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

int APS5_VABI EndOfInput(GuestLocale::Streambuf*) { return -1; }

const WideInputStreambufVtable g_wideInputVtable{{}, EndOfInput, EndOfInput};

struct WideInputStreambuf {
    GuestLocale::Streambuf buffer;
    Wide units;
    char* nextPtr;
    char* endPtr;
};

struct WideInputIterLayout {
    GuestLocale::Streambuf* buffer;
    bool got;
    std::uint16_t value;
};

GuestLocale::InputIterator MakeWideIter(GuestLocale::Streambuf* buffer) {
    WideInputIterLayout state{buffer, buffer == nullptr, 0};
    GuestLocale::InputIterator out{};
    std::memcpy(&out, &state, sizeof(out));
    return out;
}

void BindInput(WideInputStreambuf& sb, const Wide& text) {
    sb.units = text;
    sb.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_wideInputVtable);
    sb.nextPtr = sb.units.empty() ? nullptr : reinterpret_cast<char*>(sb.units.data());
    sb.endPtr = sb.units.empty() ? nullptr : reinterpret_cast<char*>(sb.units.data() + sb.units.size());
    sb.buffer.reserved[6] = &sb.nextPtr;
    sb.buffer.reservedCounts[2] = &sb.endPtr;
}

GuestLocale::Facet MakeWideMoneyGet() {
    GuestLocale::Facet facet{};
    _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(&facet, 1);
    return facet;
}

long double GetValue(const GuestLocale::Facet& facet, bool international, GuestLocale::IosBase& stream, const Wide& text, std::int32_t& state) {
    WideInputStreambuf sb{};
    BindInput(sb, text);
    long double value = -1.0L;
    state = 0;
    _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), international, &stream, &state, &value);
    return value;
}

Wide GetDigits(const GuestLocale::Facet& facet, bool international, GuestLocale::IosBase& stream, const Wide& text, std::int32_t& state) {
    WideInputStreambuf sb{};
    BindInput(sb, text);
    GuestLocale::String digits{};
    digits.capacity = 7;
    state = 0;
    _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&facet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), international, &stream, &state, &digits);
    const auto* data = digits.capacity > 7 ? reinterpret_cast<const std::uint16_t*>(digits.pointer) : reinterpret_cast<const std::uint16_t*>(digits.buffer);
    Wide out(data, data + digits.size);
    if (digits.capacity > 7 && digits.pointer != nullptr) GuestStringStorage::Deallocate(digits.pointer, (digits.capacity + 1) * sizeof(std::uint16_t));
    return out;
}

struct LconvGuard {
    SonyLconv* target;
    SonyLconv saved;
    ~LconvGuard() { *target = saved; }
};

struct WideCtypeScope {
    std::uint64_t savedId = _ZNSt5ctypeIwE2idE_nid_postfix;
    GuestLocale::WideCtypeVtable vtable{};
    GuestLocale::Facet ctype{};
    std::vector<GuestLocale::Facet*> facets;
    GuestLocale::Implementation impl{};
    GuestLocale::Implementation* implPtr = nullptr;

    WideCtypeScope(const void* widen, const void* widenRange) {
        if (_ZNSt5ctypeIwE2idE_nid_postfix == 0) _ZNSt5ctypeIwE2idE_nid_postfix = 1;
        const std::uint64_t id = _ZNSt5ctypeIwE2idE_nid_postfix;
        vtable.facet = g_testFacet;
        vtable.widenMethods[0] = widen;
        vtable.widenMethods[1] = widenRange;
        ctype = GuestLocale::Facet{&vtable.facet, 1, 0};
        facets.assign(id + 1, nullptr);
        facets[id] = &ctype;
        impl = GuestLocale::Implementation{{&g_testFacet, 1, 0}, facets.data(), facets.size(), 0x3f, false, "C"};
        implPtr = &impl;
    }

    ~WideCtypeScope() { _ZNSt5ctypeIwE2idE_nid_postfix = savedId; }

    WideCtypeScope(const WideCtypeScope&) = delete;
    WideCtypeScope& operator=(const WideCtypeScope&) = delete;

    void Attach(GuestLocale::IosBase& stream) { stream.locale = &implPtr; }
};

const char* APS5_VABI FullwidthWidenRange(const GuestLocale::Facet*, const char* first, const char* last, std::uint16_t* dst) {
    for (const char* p = first; p != last; ++p, ++dst) {
        if (*p >= '0' && *p <= '9') *dst = static_cast<std::uint16_t>(0xff10 + (*p - '0'));
        else if (*p == '-') *dst = 0x2212;
        else *dst = static_cast<std::uint16_t>(static_cast<unsigned char>(*p));
    }
    return last;
}

std::uint16_t APS5_VABI ArabicIndicWiden(const GuestLocale::Facet*, char ch) {
    if (ch >= '0' && ch <= '9') return static_cast<std::uint16_t>(0x0660 + (ch - '0'));
    if (ch == '-') return 0x2013;
    return static_cast<std::uint16_t>(static_cast<unsigned char>(ch));
}

void CheckClassicConventions() {
    const GuestLocale::Facet facet = MakeWideMoneyPut();
    GuestLocale::IosBase stream{};

    errno = 41;
    Require(PutValue(facet, false, stream, '*', 1234.0L) == W("1234"), "put(long double) writes the digits with the classic conventions");
    Require(errno == 41, "put(long double) preserves errno");
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("-1234"), "a negative value gets the classic minus sign");
    Require(PutValue(facet, false, stream, '*', 0.0L) == W("0"), "zero writes one digit");
    Require(PutValue(facet, false, stream, '*', -0.0L) == W("-0"), "negative zero is not below zero and keeps the minus %.0Lf writes as a digit");
    Require(PutValue(facet, false, stream, '*', 1234.25L) == W("1234") && PutValue(facet, false, stream, '*', -1234.75L) == W("-1235"), "fractional units are rounded by %.0Lf");
    Require(PutValue(facet, true, stream, '*', -987654321.0L) == W("-987654321"), "international put uses the classic international conventions");
    stream.flags = IosShowBase;
    Require(PutValue(facet, true, stream, '*', 42.0L) == W("42") && PutValue(facet, false, stream, '*', -42.0L) == W("-42"), "showbase adds the empty classic currency symbol");
    stream.flags = 0;
    Require(PutValue(facet, false, stream, '*', -1234.0L, 0) == W("-1234"), "an unbuffered streambuf receives every element through overflow");
    Require(PutValue(facet, false, stream, '*', -1234567.0L, 64) == W("-1234567"), "a large put area receives every element without overflow");

    {
        Sink sink(1);
        sink.sb.endPtr = sink.sb.nextPtr + 1;
        _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', 42.0L);
        Require(sink.Written() == W("42") && sink.sb.overflowCalls == 2, "a one-byte put area falls back to overflow");
    }

    stream.width = 8;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("***-1234") && stream.width == 0, "no adjustment pads in front and resets the width");
    stream.width = 8;
    stream.flags = IosRight;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("***-1234") && stream.width == 0, "right adjustment pads in front and resets the width");
    stream.width = 8;
    stream.flags = IosLeft;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("-1234***") && stream.width == 0, "left adjustment pads at the end and resets the width");
    stream.width = 8;
    stream.flags = IosInternal;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("-***1234") && stream.width == 0, "internal adjustment pads at the none field after the sign");
    stream.width = 8;
    Require(PutValue(facet, false, stream, '#', 1234.0L) == W("####1234") && stream.width == 0, "internal adjustment pads a positive value at the none field");
    stream.width = 5;
    stream.flags = 0;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("-1234") && stream.width == 0, "a width equal to the field adds no fill and resets the width");
    stream.width = -3;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("-1234") && stream.width == 0, "a negative width adds no fill and resets the width");

    const long double below = std::ldexp(1.0L, 116);
    Require(below < 1e35L && FormatUnits(below).size() == 35 && PutValue(facet, false, stream, '*', below) == FormatUnits(below), "a value below 1e35 is formatted without scaling");
    const long double once = std::ldexp(9765625.0L, 110);
    const Wide onceDigits = Concat(FormatUnits(once / 1e10L), Wide(10, '0'));
    Require(onceDigits.size() == 41 && PutValue(facet, false, stream, '*', once) == onceDigits, "a value from 1e35 on is divided by 1e10 and padded with ten zeros");
    const long double twice = std::ldexp(95367431640625.0L, 120);
    const Wide twiceDigits = Concat(Concat(W("-"), FormatUnits(twice / 1e10L / 1e10L)), Wide(20, '0'));
    Require(twiceDigits.size() == 52 && PutValue(facet, false, stream, '*', -twice) == twiceDigits, "a larger negative value is divided until below 1e35 and padded with twenty zeros");
    const Wide huge = PutValue(facet, false, stream, '*', std::ldexp(1.0L, 1000));
    Require(huge.size() == 302 && Wide(huge.begin(), huge.begin() + 17) == W("10715086071862673") && Wide(huge.end() - 270, huge.end()) == Wide(270, '0'), "a value near 1e301 keeps its leading digits and is padded with 270 zeros");
    stream.width = 50;
    stream.flags = IosInternal;
    Require(PutValue(facet, false, stream, '*', -once) == Concat(W("-********"), onceDigits) && stream.width == 0, "the padded zeros count toward the width");
    stream.flags = 0;
}

void CheckStringVariant() {
    const GuestLocale::Facet facet = MakeWideMoneyPut();
    GuestLocale::IosBase stream{};

    errno = 42;
    Require(PutDigits(facet, false, stream, '*', W("-123456")) == W("-123456"), "put(wstring) strips the leading minus and writes the value as negative");
    Require(errno == 42, "put(wstring) preserves errno");
    Require(PutDigits(facet, false, stream, '*', W("123456789012345678901234567890")) == W("123456789012345678901234567890"), "a heap string keeps all of its digits");
    Require(PutDigits(facet, false, stream, '*', W("12x34")) == W("12"), "only the leading digits are written");
    Require(PutDigits(facet, false, stream, '*', W("007")) == W("007"), "leading zeros are kept");
    Require(PutDigits(facet, false, stream, '*', W("abc")) == W("0"), "a string without digits writes zero");
    Require(PutDigits(facet, false, stream, '*', W("")) == W("0"), "an empty string writes zero");
    Require(PutDigits(facet, false, stream, '*', W("-")) == W("-0"), "a lone minus writes a negative zero field");
    Require(PutDigits(facet, false, stream, '*', W("--5")) == W("-0"), "only the first minus is a sign");
    Require(PutDigits(facet, false, stream, '*', W("+5")) == W("0"), "a plus sign is not a digit");
    Require(PutDigits(facet, false, stream, '*', W("-9876"), 0) == W("-9876"), "put(wstring) writes through overflow");
    stream.width = 7;
    stream.flags = IosLeft;
    Require(PutDigits(facet, false, stream, '.', W("-42")) == W("-42....") && stream.width == 0, "put(wstring) pads and resets the width");
    stream.flags = 0;

    Require(PutField(facet, false, stream, '*', true, W("42"), '0') == W("-42"), "_Putmfld writes a negative field");
    Require(PutField(facet, false, stream, '*', false, W(""), 'Z') == W("Z"), "_Putmfld pads an empty value with the given zero");
    Require(PutField(facet, false, stream, '*', true, W(""), '0') == W("-0"), "_Putmfld writes a negative empty value as a signed zero");
    stream.width = 6;
    Require(PutField(facet, false, stream, '*', false, W("12"), '0') == W("****12") && stream.width == 0, "_Putmfld pads and resets the width");
}

void CheckConventions() {
    const GuestLocale::Facet facet = MakeWideMoneyPut();
    SonyLconv* conventions = localeconv_nid_postfix();
    const LconvGuard guard{conventions, *conventions};

    static char currency[] = "$";
    static char intlCurrency[] = "USD ";
    static char point[] = ".";
    static char groupThree[] = "\3";
    static char comma[] = ",";
    static char parens[] = "()";
    static char empty[] = "";
    conventions->monetary[0] = currency;
    conventions->monetary[1] = intlCurrency;
    conventions->monetary[2] = point;
    conventions->monetary[3] = groupThree;
    conventions->monetary[4] = comma;
    conventions->monetary[5] = parens;
    conventions->monetary[6] = empty;
    conventions->chars[0] = 2;
    conventions->chars[1] = 1;
    conventions->chars[2] = 0;
    conventions->chars[3] = 0;
    conventions->chars[4] = 1;
    conventions->chars[5] = 1;
    conventions->chars[6] = 1;
    conventions->chars[7] = 3;

    GuestLocale::IosBase stream{};
    stream.flags = IosShowBase;
    Require(PutValue(facet, false, stream, '*', -123456789.0L) == W("($1,234,567.89)"), "negative format, multi-character sign, grouping and fraction digits");
    Require(PutValue(facet, false, stream, ' ', 123456789.0L) == W("$ 1,234,567.89"), "positive format writes the fill for its space field");
    Require(PutValue(facet, false, stream, '*', 123456789.0L) == W("$*1,234,567.89"), "the space field is written with the fill character");
    Require(PutValue(facet, false, stream, '*', -7.0L) == W("($0.07)"), "a value shorter than the fraction gets leading zeros");
    Require(PutValue(facet, false, stream, '*', 0.0L) == W("$*0.00"), "zero writes all fraction digits");
    Require(PutValue(facet, false, stream, '*', 123.0L) == W("$*1.23"), "a value one digit longer than the fraction is not grouped");
    Require(PutDigits(facet, false, stream, '*', W("-5")) == W("($0.05)"), "put(wstring) uses the same conventions");
    Require(PutValue(facet, true, stream, '*', -1234567.0L) == W("USD (1,234.567)"), "international format uses the international symbol and fraction digits");
    Require(PutValue(facet, true, stream, '*', 1234567.0L) == W("USD 1,234.567"), "international positive format");
    stream.flags = 0;
    Require(PutValue(facet, false, stream, '*', -123456789.0L) == W("(1,234,567.89)"), "without showbase the currency symbol is left out");
    Require(PutValue(facet, true, stream, '*', -1234567.0L) == W("(1,234.567)"), "without showbase the international symbol is left out");

    stream.flags = IosShowBase | IosInternal;
    stream.width = 17;
    Require(PutValue(facet, false, stream, '*', 123456789.0L) == W("$****1,234,567.89") && stream.width == 0, "internal fill goes after the space field");
    stream.flags = IosShowBase | IosLeft;
    stream.width = 17;
    Require(PutValue(facet, false, stream, '*', 123456789.0L) == W("$*1,234,567.89***") && stream.width == 0, "left fill goes after the field");
    stream.flags = IosShowBase;
    stream.width = 17;
    Require(PutValue(facet, false, stream, '*', 123456789.0L) == W("***$*1,234,567.89") && stream.width == 0, "right fill goes before the field");
    stream.flags = IosShowBase | IosInternal;
    stream.width = 17;
    Require(PutValue(facet, false, stream, '*', -123456789.0L) == W("**($1,234,567.89)") && stream.width == 0, "internal fill with a none field at the end pads in front");

    stream.flags = 0;
    conventions->chars[0] = 0;
    static char indian[] = "\3\2";
    conventions->monetary[3] = indian;
    Require(PutValue(facet, false, stream, '*', -1234567890.0L) == W("(1,23,45,67,890)"), "the last group size repeats");
    static char stop[] = "\2\x7f";
    conventions->monetary[3] = stop;
    Require(PutValue(facet, false, stream, '*', -1234567.0L) == W("(12345,67)"), "CHAR_MAX ends the grouping");
    static char none[] = "\x7f";
    conventions->monetary[3] = none;
    Require(PutValue(facet, false, stream, '*', -1234567.0L) == W("(1234567)"), "a leading CHAR_MAX disables grouping");
    conventions->monetary[3] = groupThree;
    Require(PutValue(facet, false, stream, '*', -123.0L) == W("(123)") && PutValue(facet, false, stream, '*', -1234.0L) == W("(1,234)"), "a separator goes only before a complete group");

    static char minus[] = "-";
    conventions->monetary[5] = minus;
    conventions->chars[1] = 0;
    conventions->chars[2] = 0;
    conventions->chars[3] = 2;
    stream.flags = IosShowBase;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("1,234$-"), "a sign after the symbol is written at its field");
    conventions->chars[1] = 1;
    conventions->chars[2] = 2;
    conventions->chars[3] = 1;
    Require(PutValue(facet, false, stream, '_', -1234.0L) == W("-_$1,234"), "a separated sign is followed by the fill");
    conventions->chars[3] = 7;
    Require(PutValue(facet, false, stream, '*', -1234.0L) == W("$-1,234"), "an invalid sign position selects the default format and minus sign");

    conventions->chars[0] = 2;
    Require(PutField(facet, false, stream, '*', false, W("5"), 'Z') == W("$*Z.Z5"), "_Putmfld pads the fraction with the given zero");

    static char plus[] = "+";
    conventions->monetary[6] = plus;
    Require(PutValue(facet, false, stream, '*', 123.0L) == W("+$*1.23"), "a positive sign is written at its sign field");
    Require(PutValue(facet, true, stream, '*', 1234567.0L) == W("USD +1,234.567"), "international format writes the positive sign");
    stream.flags = IosShowBase | IosInternal;
    stream.width = 9;
    Require(PutValue(facet, false, stream, '*', 123.0L) == W("+$***1.23") && stream.width == 0, "the positive sign counts toward the width");
    stream.flags = IosShowBase;
    static char angles[] = "<>";
    conventions->monetary[6] = angles;
    Require(PutValue(facet, false, stream, '*', 123456789.0L) == W("<$*1,234,567.89>"), "the rest of a multi-character positive sign follows the last field");
    Require(PutDigits(facet, false, stream, '*', W("5")) == W("<$*0.05>"), "put(wstring) writes the positive sign");
    conventions->chars[6] = 2;
    Require(PutValue(facet, false, stream, '*', 123.0L) == W("$*1.23<>"), "a positive sign after the value is written whole at its field");
    conventions->chars[6] = 7;
    Require(PutValue(facet, false, stream, '*', 123.0L) == W("$1.23"), "an invalid positive sign position selects the default format and no positive sign");
}

void CheckCustomWideCtype() {
    const GuestLocale::Facet facet = MakeWideMoneyPut();

    {
        WideCtypeScope scope(nullptr, reinterpret_cast<const void*>(&FullwidthWidenRange));
        GuestLocale::IosBase stream{};
        scope.Attach(stream);
        Require(PutValue(facet, false, stream, '*', -1234.0L) == Wide{'-', 0xff11, 0xff12, 0xff13, 0xff14}, "put(long double) widens the digits with the stream's ctype<wchar_t>");
        const long double once = std::ldexp(9765625.0L, 110);
        Require(PutValue(facet, false, stream, '*', once) == Fullwidth(Concat(FormatUnits(once / 1e10L), Wide(10, '0'))), "the scaling zeros are the widened zero");
        Require(PutDigits(facet, false, stream, '*', Wide{0x2212, 0xff15, 0xff16}) == Wide{'-', 0xff15, 0xff16}, "put(wstring) recognizes the widened minus and digits");
        Require(PutDigits(facet, false, stream, '*', W("-5")) == Wide{0xff10}, "put(wstring) treats an unwidened minus and digit as no digits");

        SonyLconv* conventions = localeconv_nid_postfix();
        const LconvGuard guard{conventions, *conventions};
        static char point[] = ".";
        conventions->monetary[2] = point;
        conventions->chars[0] = 2;
        Require(PutValue(facet, false, stream, '*', 5.0L) == Wide{0xff10, '.', 0xff10, 0xff15}, "fraction padding uses the widened zero");
    }

    {
        WideCtypeScope scope(reinterpret_cast<const void*>(&ArabicIndicWiden), nullptr);
        GuestLocale::IosBase stream{};
        scope.Attach(stream);
        Require(PutValue(facet, false, stream, '*', -12.0L) == Wide{'-', 0x0661, 0x0662}, "put(long double) falls back to the single-character widen");
        Require(PutDigits(facet, false, stream, '*', Wide{0x2013, 0x0663}) == Wide{'-', 0x0663}, "put(wstring) uses the single-character widen for its atoms");
    }

    {
        WideCtypeScope scope(reinterpret_cast<const void*>(&ArabicIndicWiden), reinterpret_cast<const void*>(&FullwidthWidenRange));
        GuestLocale::IosBase stream{};
        scope.Attach(stream);
        const long double once = std::ldexp(9765625.0L, 110);
        Require(PutValue(facet, false, stream, '*', once) == Concat(Fullwidth(FormatUnits(once / 1e10L)), Wide(10, 0x0660)), "put(long double) widens the digits as a range and the scaling zero alone");
        Require(PutDigits(facet, false, stream, '*', W("")) == Wide{0xff10}, "put(wstring) takes its zero from the range widen");

        SonyLconv* conventions = localeconv_nid_postfix();
        const LconvGuard guard{conventions, *conventions};
        static char point[] = ".";
        conventions->monetary[2] = point;
        conventions->chars[0] = 2;
        Require(PutValue(facet, false, stream, '*', 5.0L) == Wide{0x0660, '.', 0x0660, 0xff15}, "put(long double) pads the fraction with the zero from the single widen");
    }
}

void CheckRoundTrip() {
    const GuestLocale::Facet put = MakeWideMoneyPut();
    const GuestLocale::Facet get = MakeWideMoneyGet();
    GuestLocale::IosBase stream{};
    std::int32_t state = 0;

    for (const long double value : {-1234.0L, 0.0L, 987654321.0L}) {
        const Wide text = PutValue(put, false, stream, '*', value);
        Require(GetValue(get, false, stream, text, state) == value && state == 1, "money_get<wchar_t> reads back the classic field");
    }

    SonyLconv* conventions = localeconv_nid_postfix();
    const LconvGuard guard{conventions, *conventions};
    static char currency[] = "$";
    static char point[] = ".";
    static char groupThree[] = "\3";
    static char comma[] = ",";
    static char parens[] = "()";
    static char empty[] = "";
    conventions->monetary[0] = currency;
    conventions->monetary[2] = point;
    conventions->monetary[3] = groupThree;
    conventions->monetary[4] = comma;
    conventions->monetary[5] = parens;
    conventions->monetary[6] = empty;
    conventions->chars[0] = 2;
    conventions->chars[1] = 1;
    conventions->chars[2] = 0;
    conventions->chars[3] = 0;
    conventions->chars[4] = 1;
    conventions->chars[5] = 0;
    conventions->chars[6] = 0;
    stream.flags = IosShowBase;
    for (const long double value : {-123456789.0L, 123456789.0L, 5.0L}) {
        const Wide text = PutValue(put, false, stream, '*', value);
        Require(GetValue(get, false, stream, text, state) == value && state == 1, "money_get<wchar_t> reads back the grouped field with symbol and sign");
    }

    WideCtypeScope scope(nullptr, reinterpret_cast<const void*>(&FullwidthWidenRange));
    scope.Attach(stream);
    const Wide digits{0x2212, 0xff11, 0xff12, 0xff13, 0xff14};
    const Wide text = PutDigits(put, false, stream, '*', digits);
    Require(GetDigits(get, false, stream, text, state) == digits && state == 1, "money_get<wchar_t> reads back widened digits");
}

void CheckOutputFailures() {
    const GuestLocale::Facet facet = MakeWideMoneyPut();
    GuestLocale::IosBase stream{};

    {
        stream.width = 9;
        const GuestLocale::OutputIterator result = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(&facet, GuestLocale::OutputIterator{false, nullptr}, false, &stream, '*', -1234.0L);
        Require(result.failed && result.buffer == nullptr && stream.width == 0, "a null streambuf fails the iterator and still resets the width");
    }

    {
        Sink sink(0, 2);
        const GuestLocale::OutputIterator result = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', -1234.0L);
        Require(result.failed && sink.Written() == W("-1") && sink.sb.overflowCalls == 5, "a failed overflow fails the iterator and every element is still offered");
    }
}

void CheckGuardedGuestPointers() {
    struct GuardedPages {
        unsigned char* base = nullptr;
        std::size_t pageSize = 4096;

        GuardedPages() {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
            base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(base != nullptr, "allocate guarded pages");
#else
            const long size = sysconf(_SC_PAGESIZE);
            pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
            void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapped != MAP_FAILED, "allocate guarded pages");
            base = static_cast<unsigned char*>(mapped);
#endif
        }

        void Protect() {
#ifdef _WIN32
            DWORD oldProtect = 0;
            Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect read-only page");
            Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect guard page");
#else
            Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0, "protect read-only page");
            Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0, "protect guard page");
#endif
        }

        ~GuardedPages() {
            if (!base) return;
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize * 3);
#endif
        }

        unsigned char* ReadOnly() const { return base + pageSize; }
        unsigned char* Guard() const { return base + pageSize * 2; }
    };

    const GuestLocale::Facet facet = MakeWideMoneyPut();
    GuestLocale::IosBase stream{};
    const WideGuestString digits(W("42"));
    std::uint16_t slotStorage[8]{};

    GuardedPages pages;
    std::memcpy(pages.ReadOnly(), &stream, sizeof(stream));
    auto* readOnlySlot = reinterpret_cast<char**>(pages.ReadOnly() + 256);
    *readOnlySlot = reinterpret_cast<char*>(slotStorage);
    pages.Protect();
    auto* readOnlyStream = reinterpret_cast<GuestLocale::IosBase*>(pages.ReadOnly());
    auto* guardStream = reinterpret_cast<GuestLocale::IosBase*>(pages.Guard());

    errno = 71;
    Sink sink(4);

    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), false, nullptr, '*', 1.0L); }), "do_put(long double) faults on a null stream");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), false, guardStream, '*', 1.0L); }), "do_put(long double) faults on an unreadable stream");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), false, readOnlyStream, '*', 1.0L); }), "do_put(long double) faults on a stream whose width it cannot reset");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, sink.Iterator(), false, readOnlyStream, '*', &digits.value); }), "do_put(wstring) faults on a stream whose width it cannot reset");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(&facet, sink.Iterator(), false, nullptr, '*', false, &digits.value, '0'); }), "_Putmfld faults on a null stream");
    Require(sink.Written().empty(), "faulting calls write nothing");

    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', nullptr); }), "do_put(wstring) faults on a null string");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', reinterpret_cast<const GuestLocale::String*>(pages.Guard())); }), "do_put(wstring) faults on an unreadable string");
    GuestLocale::String badHeap{};
    badHeap.pointer = reinterpret_cast<char*>(pages.Guard());
    badHeap.size = 10;
    badHeap.capacity = 16;
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', &badHeap); }), "do_put(wstring) faults on unreadable string storage");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', false, nullptr, '0'); }), "_Putmfld faults on a null value");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(&facet, sink.Iterator(), false, &stream, '*', false, &badHeap, '0'); }), "_Putmfld faults on unreadable value storage");
    Require(sink.Written().empty(), "faulting string calls write nothing");
    {
        GuestLocale::String emptyHeap{};
        emptyHeap.capacity = 16;
        Sink emptySink(4);
        const GuestLocale::OutputIterator result = _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, emptySink.Iterator(), false, &stream, '*', &emptyHeap);
        Require(!result.failed && emptySink.Written() == W("0"), "an empty heap string with a null pointer reads no storage");
    }

    auto putTo = [&](GuestLocale::Streambuf* buffer) {
        _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(&facet, GuestLocale::OutputIterator{false, buffer}, false, &stream, '*', 7.0L);
    };
    Require(ThrowsGuestFault([&] { putTo(reinterpret_cast<GuestLocale::Streambuf*>(pages.Guard())); }), "do_put faults on an unreadable streambuf");

    {
        Sink readOnlyNext(4);
        readOnlyNext.sb.nextPtr = reinterpret_cast<char*>(pages.ReadOnly() + 512);
        readOnlyNext.sb.endPtr = readOnlyNext.sb.nextPtr + 16;
        Require(ThrowsGuestFault([&] { putTo(&readOnlyNext.sb.buffer); }), "do_put faults on a read-only put area");
    }
    {
        Sink readOnlyAdvance(4);
        readOnlyAdvance.sb.buffer.putNext = readOnlySlot;
        readOnlyAdvance.sb.endPtr = reinterpret_cast<char*>(slotStorage + 8);
        Require(ThrowsGuestFault([&] { putTo(&readOnlyAdvance.sb.buffer); }), "do_put faults on a put pointer it cannot advance");
    }
    {
        Sink unreadableSlot(4);
        unreadableSlot.sb.buffer.putEnd = reinterpret_cast<char**>(pages.Guard());
        Require(ThrowsGuestFault([&] { putTo(&unreadableSlot.sb.buffer); }), "do_put faults on an unreadable put end slot");
    }
    {
        GuestLocale::StreambufVtable nonExecutable{};
        nonExecutable.overflow = reinterpret_cast<int (APS5_VABI*)(GuestLocale::Streambuf*, int)>(pages.ReadOnly());
        Sink overflowSink(0);
        overflowSink.sb.buffer.vtable = &nonExecutable;
        Require(ThrowsGuestFault([&] { putTo(&overflowSink.sb.buffer); }), "do_put faults on a non-executable overflow");
        GuestLocale::StreambufVtable nullOverflow{};
        overflowSink.sb.buffer.vtable = &nullOverflow;
        Require(ThrowsGuestFault([&] { putTo(&overflowSink.sb.buffer); }), "do_put faults on a null overflow");
        overflowSink.sb.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(pages.Guard());
        Require(ThrowsGuestFault([&] { putTo(&overflowSink.sb.buffer); }), "do_put faults on an unreadable streambuf vtable");
    }
    {
        WideCtypeScope scope(nullptr, pages.ReadOnly());
        GuestLocale::IosBase badStream{};
        scope.Attach(badStream);
        Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(&facet, sink.Iterator(), false, &badStream, '*', 1.0L); }), "do_put(long double) faults on a non-executable ctype widen");
        Require(ThrowsGuestFault([&] { _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(&facet, sink.Iterator(), false, &badStream, '*', &digits.value); }), "do_put(wstring) faults on a non-executable ctype widen");
    }

    Require(errno == 71, "guarded pointer checks preserve errno");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckClassicConventions();
    CheckStringVariant();
    CheckConventions();
    CheckCustomWideCtype();
    CheckRoundTrip();
    CheckOutputFailures();
    CheckGuardedGuestPointers();

    std::puts("libc internal money_put<wchar_t> checks passed");
    return 0;
}
