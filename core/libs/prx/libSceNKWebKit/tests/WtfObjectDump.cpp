#include "prx/libc/include/Api.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfObjectDumpExports.hpp"
#include "prx/libSceNKWebKit/include/WtfPrintStreamExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfDumpAbi::StringPrintStream;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::string Text(const String& string) {
    std::string text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned index = 0; index < view.length; ++index) text += static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    return text;
}

std::string TakeText(StringPrintStream& out) {
    const std::string text = Text(_ZN3WTF17StringPrintStream8toStringEv(&out));
    _ZN3WTF17StringPrintStream5resetEv(&out);
    return text;
}

struct Stream {
    alignas(StringPrintStream) unsigned char storage[sizeof(StringPrintStream)];
    StringPrintStream& out = *reinterpret_cast<StringPrintStream*>(storage);

    Stream() { _ZN3WTF17StringPrintStreamC1Ev(&out); }
    ~Stream() { _ZN3WTF17StringPrintStreamD1Ev(&out); }
};

std::array<int, 10> Fields(double ms, WTF::LocalTimeOffset offset) {
    WTF::GregorianDateTime date{9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(&date, ms, offset);
    WTF::GregorianDateTime base{8, 8, 8, 8, 8, 8, 8, 8, 8, 8};
    _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(&base, ms, offset);
    const std::array<int, 10> fields{date.m_year, date.m_month, date.m_monthDay, date.m_yearDay, date.m_weekDay, date.m_hour, date.m_minute, date.m_second, date.m_utcOffsetInMinute, date.m_isDST};
    const std::array<int, 10> again{base.m_year, base.m_month, base.m_monthDay, base.m_yearDay, base.m_weekDay, base.m_hour, base.m_minute, base.m_second, base.m_utcOffsetInMinute, base.m_isDST};
    Require(fields == again, "both constructors build the same date");
    return fields;
}

void RequireDate(double ms, WTF::LocalTimeOffset offset, const std::array<int, 10>& expected) {
    Require(Fields(ms, offset) == expected, "date " + std::to_string(ms));
}

void TestGregorianDateTime() {
    RequireDate(0, {false, 0}, {1970, 0, 1, 0, 4, 0, 0, 0, 0, 0});
    RequireDate(951782400000.0, {true, 3600000}, {2000, 1, 29, 59, 2, 0, 0, 0, 60, 1});
    RequireDate(951868799999.0, {false, -12600000}, {2000, 1, 29, 59, 2, 23, 59, 59, -210, 0});
    RequireDate(951868800000.0, {false, -59999}, {2000, 2, 1, 60, 3, 0, 0, 0, 0, 0});
    RequireDate(-1, {false, 0}, {1969, 11, 31, 364, 3, 23, 59, 59, 0, 0});
    RequireDate(-0.75, {false, 0}, {1969, 11, 31, 364, 3, 23, 59, 59, 0, 0});
    RequireDate(0.75, {false, 0}, {1970, 0, 1, 0, 4, 0, 0, 0, 0, 0});
    RequireDate(1735689599999.5, {false, 0}, {2024, 11, 31, 365, 2, 23, 59, 59, 0, 0});
    RequireDate(-2208988800000.0, {false, 0}, {1900, 0, 1, 0, 1, 0, 0, 0, 0, 0});
    RequireDate(-2203891200000.0, {false, 0}, {1900, 2, 1, 59, 4, 0, 0, 0, 0, 0});
    RequireDate(8.64e15, {false, 0}, {275760, 8, 13, 256, 6, 0, 0, 0, 0, 0});
    RequireDate(-8.64e15, {false, 0}, {-271821, 3, 20, 109, 2, 0, 0, 0, 0, 0});
    RequireDate(1e17, {false, 0}, {3170843, 10, 7, 310, 6, 9, 46, 40, 0, 0});
    RequireDate(-1e17, {false, 0}, {-3166904, 1, 24, 54, 1, 14, 13, 20, 0, 0});
    constexpr int lowest = std::numeric_limits<int>::min();
    constexpr int highest = std::numeric_limits<int>::max();
    RequireDate(std::numeric_limits<double>::quiet_NaN(), {true, -3600000}, {1970, 0, 1, 0, 4, 0, 0, 0, -60, 1});
    RequireDate(std::numeric_limits<double>::infinity(), {true, -3600000}, {lowest, 11, highest - 334, highest, 1, 0, 0, 0, -60, 1});
    RequireDate(-std::numeric_limits<double>::infinity(), {true, -3600000}, {highest, 0, lowest + 1, lowest, 2, 0, 0, 0, -60, 1});
}

void TestWholeMilliseconds() {
    ProgramSdk::Use(ProgramSdk::Sdk900);
    RequireDate(951868799999.0, {false, -12600000}, {2000, 1, 29, 59, 2, 23, 59, 59, -210, 0});
    RequireDate(-1, {false, 0}, {1969, 11, 31, 364, 3, 23, 59, 59, 0, 0});
    RequireDate(-0.75, {false, 0}, {1970, 0, 1, 0, 4, 0, 0, 0, 0, 0});
    RequireDate(-86400000.5, {false, 0}, {1969, 11, 31, 364, 3, 0, 0, 0, 0, 0});
    RequireDate(1735689599999.5, {false, 0}, {2024, 11, 31, 365, 2, 23, 59, 59, 0, 0});
    RequireDate(8.64e15, {false, 0}, {275760, 8, 13, 256, 6, 0, 0, 0, 0, 0});
    RequireDate(-8.64e15, {false, 0}, {-271821, 3, 20, 109, 2, 0, 0, 0, 0, 0});
    for (const double ms : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()})
        RequireDate(ms, {true, -3600000}, {0, 0, 0, 0, 0, 0, 0, 0, -60, 1});
    ProgramSdk::Use(ProgramSdk::Sdk300);
    RequireDate(-0.75, {false, 0}, {1969, 11, 31, 364, 3, 23, 59, 59, 0, 0});
    ProgramSdk::Use(ProgramSdk::Sdk800);
    RequireDate(-0.75, {false, 0}, {1969, 11, 31, 364, 3, 23, 59, 59, 0, 0});
}

void TestBitVectorDump() {
    Stream stream;
    WTF::BitVector vector{std::uintptr_t{1} << 63 | 0b1011};
    _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&vector, &stream.out);
    Require(TakeText(stream.out) == "11-1" + std::string(59, '-'), "inline bits");
    _ZN3WTF9BitVector6resizeEm(&vector, 130);
    _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&vector, &stream.out);
    Require(TakeText(stream.out) == "11-1" + std::string(188, '-'), "out-of-line bits");
    _ZN3WTF9BitVector6resizeEm(&vector, 0);
    const WTF::BitVector empty{0};
    bool faulted = false;
    try {
        _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&empty, &stream.out);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted, "an empty hash table value has no bits");
}

void TestMetaAllocatorHandleDump() {
    Stream stream;
    NKWebKit::WtfAbi::MetaAllocatorHandle handle{};
    handle.start = 0x1000;
    handle.end = 0x2abc0;
    _ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE(&handle, &stream.out);
    Require(TakeText(stream.out) == "1000...2abc0", "allocation range");
}

void TestMediaTime() {
    const WTF::MediaTime valid(3, 2, WTF::MediaTime::Valid);
    Require(Text(_ZNK3WTF9MediaTime12toJSONStringEv(&valid)) == "{\"value\":1.5,\"numerator\":3,\"denominator\":2,\"flags\":1}", "valid time");
    const WTF::MediaTime invalid(0, 1, 0);
    Require(Text(_ZNK3WTF9MediaTime12toJSONStringEv(&invalid)) == "{\"invalid\":true,\"numerator\":0,\"denominator\":1,\"flags\":0}", "invalid time");
    const WTF::MediaTime infinite(-1, 4000000000u, WTF::MediaTime::Valid | WTF::MediaTime::NegativeInfinite);
    Require(Text(_ZNK3WTF9MediaTime12toJSONStringEv(&infinite)).starts_with("{\"value\":\"NEGATIVE_INFINITY\",\"numerator\":-1,\"denominator\":-294967296,"), "infinite time");
}

void TestFloatingPointNumbers() {
    Require(Text(_ZN3WTF6String6numberEf(0.1f)) == "0.1", "shortest single");
    Require(Text(_ZN3WTF6String6numberEd(static_cast<double>(0.1f))) == "0.10000000149011612", "shortest widened single");
    Require(Text(_ZN3WTF6String6numberEd(-0.0)) == "0", "unsigned zero");
    Require(Text(_ZN3WTF6String6numberEd(1e-6)) == "0.000001", "smallest decimal exponent");
    Require(Text(_ZN3WTF6String6numberEf(1e-7f)) == "1e-7", "negative exponent");
    Require(Text(_ZN3WTF6String6numberEd(1e21)) == "1e+21", "positive exponent");
    Require(Text(_ZN3WTF6String6numberEf(std::numeric_limits<float>::quiet_NaN())) == "NaN", "single NaN");
}

void TestFixedPrecision() {
    constexpr std::uint32_t keep = 0;
    constexpr std::uint32_t truncate = 1;
    const auto single = _ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE;
    const auto real = _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE;
    Require(Text(single(0.1f, 9, keep)) == "0.100000001", "precision uses the widened single");
    Require(Text(single(-0.0f, 3, keep)) == "0.00", "zero padding");
    Require(Text(single(1.25f, 2, truncate)) == "1.3", "round a halfway value up");
    Require(Text(real(-1.25, 2, keep)) == "-1.3", "round a negative halfway value away from zero");
    Require(Text(real(12.5, 5, keep)) == "12.500", "keep fractional zeros");
    Require(Text(real(12.5, 5, truncate)) == "12.5", "truncate fractional zeros");
    Require(Text(single(10000.0f, 3, keep)) == "1.00e+4", "pad the mantissa");
    Require(Text(single(10000.0f, 3, truncate)) == "1e+4", "preserve the exponent");
    Require(Text(real(999.5, 3, keep)) == "1.00e+3", "carry into exponential notation");
    Require(Text(real(1.0, 100, keep)) == "1." + std::string(99, '0'), "maximum precision");
    const String zero = single(1.0f, 0, keep);
    const String excessive = real(1.0, 101, truncate);
    Require(zero.impl && !zero.impl->length && excessive.impl && !excessive.impl->length, "invalid precision returns an empty string");
    Require(Text(real(-std::numeric_limits<double>::infinity(), 0, keep)) == "-Infinity", "infinity precedes precision validation");
}

void TestFixedWidth() {
    Require(Text(_ZN3WTF6String24numberToStringFixedWidthEdj(1.005, 2)) == "1.00", "rounds the exact value");
    Require(Text(_ZN3WTF6String24numberToStringFixedWidthEdj(-0.5, 0)) == "-1", "rounds halves away from zero");
    Require(Text(_ZN3WTF6String24numberToStringFixedWidthEdj(12, 3)) == "12.000", "pads with zeros");
    const String empty = _ZN3WTF6String24numberToStringFixedWidthEdj(1e60, 2);
    Require(empty.impl && !empty.impl->length, "numbers from 1e60 have no fixed form");
}

}

int main() {
    try {
        ProgramSdk::Install();
        TestGregorianDateTime();
        TestWholeMilliseconds();
        TestBitVectorDump();
        TestMetaAllocatorHandleDump();
        TestMediaTime();
        TestFloatingPointNumbers();
        TestFixedPrecision();
        TestFixedWidth();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "WTF object dump tests passed\n";
    return 0;
}
