#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfObjectDumpExports.hpp"
#include "prx/libSceNKWebKit/include/WtfPrintStreamExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "tests/GuardedBuffer.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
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

    auto Faults = [](auto action, const char* name) {
        try {
            action();
        } catch (const GuestFaultError& error) {
            return std::string(error.what()).find(name) != std::string::npos;
        }
        return false;
    };
    auto* unmapped = reinterpret_cast<WTF::GregorianDateTime*>(std::uintptr_t{0x10});
    Require(Faults([&] { _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(unmapped, 0, {false, 0}); },
        "_ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE"), "unmapped C1 faults");
    Require(Faults([&] { _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(unmapped, 0, {false, 0}); },
        "_ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE"), "unmapped C2 faults");

    GuardedBuffer readOnly;
    auto* readOnlyDate = readOnly.Front<WTF::GregorianDateTime>();
    unsigned char before[sizeof(WTF::GregorianDateTime)];
    std::memcpy(before, readOnlyDate, sizeof(before));
    readOnly.ReadOnly();
    Require(Faults([&] { _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(readOnlyDate, 0, {false, 0}); },
        "_ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE"), "read-only C1 faults");
    Require(std::memcmp(before, readOnlyDate, sizeof(before)) == 0, "read-only bytes stay intact");

    GuardedBuffer straddling;
    auto* straddlingDate = reinterpret_cast<WTF::GregorianDateTime*>(straddling.Front<unsigned char>() + 4096 - 4);
    alignas(WTF::GregorianDateTime) unsigned char seed[sizeof(WTF::GregorianDateTime)];
    std::memset(seed, 0x5a, sizeof(seed));
    std::memcpy(straddlingDate, seed, 4);
    Require(Faults([&] { _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(straddlingDate, 0, {false, 0}); },
        "_ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE"), "straddling C2 faults");
    Require(std::memcmp(straddlingDate, seed, 4) == 0, "straddling bytes stay intact");

    GuardedBuffer valid;
    auto* validDate = valid.Front<WTF::GregorianDateTime>();
    _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(validDate, 0, {false, 0});
    Require(validDate->m_year == 1970 && validDate->m_monthDay == 1, "valid C1 writes the epoch");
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

void TestFixedWidth() {
    Require(Text(_ZN3WTF6String24numberToStringFixedWidthEdj(1.005, 2)) == "1.00", "rounds the exact value");
    Require(Text(_ZN3WTF6String24numberToStringFixedWidthEdj(-0.5, 0)) == "-1", "rounds halves away from zero");
    Require(Text(_ZN3WTF6String24numberToStringFixedWidthEdj(12, 3)) == "12.000", "pads with zeros");
    const String empty = _ZN3WTF6String24numberToStringFixedWidthEdj(1e60, 2);
    Require(empty.impl && !empty.impl->length, "numbers from 1e60 have no fixed form");
}

void TestNumberFormatting() {
    constexpr unsigned keepTrailingZeros = 0U;
    constexpr unsigned truncateTrailingZeros = 1U;
    const double dInf = std::numeric_limits<double>::infinity();
    const double dNan = std::numeric_limits<double>::quiet_NaN();
    const float fInf = std::numeric_limits<float>::infinity();
    const float fNan = std::numeric_limits<float>::quiet_NaN();

    Require(Text(_ZN3WTF6String6numberEd(0.0)) == "0", "double zero");
    Require(Text(_ZN3WTF6String6numberEd(-0.0)) == "0", "double negative zero");
    Require(Text(_ZN3WTF6String6numberEd(1.5)) == "1.5", "double fraction");
    Require(Text(_ZN3WTF6String6numberEd(-42.25)) == "-42.25", "double negative");
    Require(Text(_ZN3WTF6String6numberEd(1e-7)) == "1e-7", "double exponential low");
    Require(Text(_ZN3WTF6String6numberEd(1e21)) == "1e+21", "double exponential high");
    Require(Text(_ZN3WTF6String6numberEd(dInf)) == "Infinity", "double infinity");
    Require(Text(_ZN3WTF6String6numberEd(-dInf)) == "-Infinity", "double negative infinity");
    Require(Text(_ZN3WTF6String6numberEd(dNan)) == "NaN", "double nan");

    Require(Text(_ZN3WTF6String6numberEf(0.0f)) == "0", "float zero");
    Require(Text(_ZN3WTF6String6numberEf(-0.0f)) == "0", "float negative zero");
    Require(Text(_ZN3WTF6String6numberEf(0.1f)) == "0.1", "float shortest representation");
    Require(Text(_ZN3WTF6String6numberEf(-3.5f)) == "-3.5", "float negative");
    Require(Text(_ZN3WTF6String6numberEf(fInf)) == "Infinity", "float infinity");
    Require(Text(_ZN3WTF6String6numberEf(-fInf)) == "-Infinity", "float negative infinity");
    Require(Text(_ZN3WTF6String6numberEf(fNan)) == "NaN", "float nan");

    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(12.0, 4, keepTrailingZeros)) == "12.00", "double keep trailing zeros");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(12.0, 4, truncateTrailingZeros)) == "12", "double truncate trailing zeros");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(0.0, 3, keepTrailingZeros)) == "0.00", "double zero keep trailing zeros");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(-0.0, 3, truncateTrailingZeros)) == "0", "double negative zero truncate");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(1234.5, 2, truncateTrailingZeros)) == "1.2e+3", "double precision exponential");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(dInf, 4, keepTrailingZeros)) == "Infinity", "double precision infinity");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(dNan, 4, keepTrailingZeros)) == "NaN", "double precision nan");
    const String zeroPrec = _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(1.0, 0, keepTrailingZeros);
    Require(zeroPrec.impl && !zeroPrec.impl->length, "precision 0 returns empty");
    const String overPrec = _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(1.0, 121, keepTrailingZeros);
    Require(overPrec.impl && !overPrec.impl->length, "precision > 120 returns empty");

    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE(12.0f, 4, keepTrailingZeros)) == "12.00", "float keep trailing zeros");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE(12.0f, 4, truncateTrailingZeros)) == "12", "float truncate trailing zeros");
    Require(Text(_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE(fNan, 3, truncateTrailingZeros)) == "NaN", "float precision nan");

    bool rejectedDouble = false;
    try {
        static_cast<void>(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(1.0, 2, 2U));
    } catch (const std::runtime_error&) {
        rejectedDouble = true;
    }
    Require(rejectedDouble, "invalid double policy throws");

    bool rejectedFloat = false;
    try {
        static_cast<void>(_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE(1.0f, 2, 2U));
    } catch (const std::runtime_error&) {
        rejectedFloat = true;
    }
    Require(rejectedFloat, "invalid float policy throws");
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
        TestFixedWidth();
        TestNumberFormatting();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "WTF object dump tests passed\n";
    return 0;
}
