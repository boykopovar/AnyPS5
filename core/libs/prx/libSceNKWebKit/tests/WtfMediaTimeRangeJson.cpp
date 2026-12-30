#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using NKWebKit::JsonAbi::GetValue;
using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::MediaAbi::MediaTimeRange;
using NKWebKit::WtfAbi::String;
using WTF::MediaTime;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "MediaTimeRange JSON check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

constexpr std::uint8_t Valid = MediaTime::Valid;
constexpr std::uint8_t HasBeenRounded = MediaTime::HasBeenRounded;
constexpr std::uint8_t PositiveInfinite = MediaTime::PositiveInfinite;
constexpr std::uint8_t NegativeInfinite = MediaTime::NegativeInfinite;
constexpr std::uint8_t Indefinite = MediaTime::Indefinite;
constexpr std::uint8_t DoubleValue = MediaTime::DoubleValue;

MediaTime Rational(std::int64_t value, std::uint32_t scale, std::uint8_t flags) {
    return MediaTime(value, scale, flags);
}

MediaTime Double(double value, std::uint8_t flags) {
    MediaTime time(0, MediaTime::DefaultTimeScale, flags);
    time.m_timeValueAsDouble = value;
    return time;
}

bool Same(const MediaTime& a, const MediaTime& b) {
    return a.m_timeValue == b.m_timeValue && a.m_timeScale == b.m_timeScale && a.m_timeFlags == b.m_timeFlags;
}

std::string ToJSON(const MediaTime& start, const MediaTime& end) {
    const MediaTimeRange range{start, end};
    const String result = _ZNK3WTF14MediaTimeRange12toJSONStringEv(&range);
    Require(Same(range.start, start) && Same(range.end, end));
    Require(result.impl != nullptr);
    Require(result.impl->hashAndFlags & 4);
    Require(result.impl->refCount == 2);
    return std::string(static_cast<const char*>(result.impl->data), result.impl->length);
}

const std::string Half = "{\"value\":0.5,\"numerator\":1,\"denominator\":2,\"flags\":1}";

std::string Start(const MediaTime& time) {
    const std::string json = ToJSON(time, Rational(1, 2, Valid));
    const std::string prefix = "{\"start\":";
    const std::string suffix = ",\"end\":" + Half + "}";
    Require(json.size() > prefix.size() + suffix.size());
    Require(json.compare(0, prefix.size(), prefix) == 0);
    Require(json.compare(json.size() - suffix.size(), suffix.size(), suffix) == 0);
    const std::string object = json.substr(prefix.size(), json.size() - prefix.size() - suffix.size());
    Require(ToJSON(Rational(1, 2, Valid), time) == "{\"start\":" + Half + ",\"end\":" + object + "}");
    const auto before = time;
    const auto result = _ZNK3WTF9MediaTime12toJSONObjectEv(&time);
    Require(result.Get() && result->valueType == ValueType::Object && result->refCount == 1);
    Require(_ZN3WTF14fastMallocSizeEPKv(result.Get()) == sizeof(NKWebKit::JsonAbi::Object));
    const String serialized = _ZNK3WTF8JSONImpl5Value12toJSONStringEv(result.Get());
    Require(serialized.impl && (serialized.impl->hashAndFlags & 4));
    Require(std::string(static_cast<const char*>(serialized.impl->data), serialized.impl->length) == object);
    const String direct = _ZNK3WTF9MediaTime12toJSONStringEv(&time);
    Require(_ZN3WTF5equalEPKNS_10StringImplES2_(serialized.impl, direct.impl));
    Require(Same(time, before));
    return object;
}

void TestRationalTimes() {
    Require(Start(Rational(1, 2, Valid)) == Half);
    Require(Start(Rational(-7, 2, Valid | HasBeenRounded)) == "{\"value\":-3.5,\"numerator\":-7,\"denominator\":2,\"flags\":3}");
    Require(Start(Rational(1, 3, Valid)) == "{\"value\":0.3333333333333333,\"numerator\":1,\"denominator\":3,\"flags\":1}");
    Require(Start(Rational(1, 1000000000, Valid)) == "{\"value\":1e-9,\"numerator\":1,\"denominator\":1000000000,\"flags\":1}");
    Require(Start(Rational(1, 0, Valid)) == "{\"value\":null,\"numerator\":1,\"denominator\":0,\"flags\":1}");
    Require(Start(Rational(3000000000, 3000000000u, Valid)) == "{\"value\":1,\"numerator\":3000000000,\"denominator\":-1294967296,\"flags\":1}");
    Require(Start(Rational(std::numeric_limits<std::int64_t>::max(), 1, Valid)) == "{\"value\":9223372036854776000,\"numerator\":9223372036854776000,\"denominator\":1,\"flags\":1}");
    Require(Start(Rational(std::numeric_limits<std::int64_t>::min(), 4294967295u, Valid)) == "{\"value\":-2147483648.5,\"numerator\":-9223372036854776000,\"denominator\":-1,\"flags\":1}");
}

void TestSpecialTimes() {
    Require(Start(Rational(0, 0, 0)) == "{\"invalid\":true,\"numerator\":0,\"denominator\":0,\"flags\":0}");
    Require(Start(Rational(0, 1, Indefinite)) == "{\"invalid\":true,\"numerator\":0,\"denominator\":1,\"flags\":16}");
    Require(Start(Rational(5, 10, PositiveInfinite | HasBeenRounded)) == "{\"invalid\":true,\"numerator\":5,\"denominator\":10,\"flags\":6}");
    Require(Start(Rational(0, 1, Valid | Indefinite)) == "{\"value\":\"NaN\",\"numerator\":0,\"denominator\":1,\"flags\":17}");
    Require(Start(Rational(0, 1, Valid | Indefinite | PositiveInfinite)) == "{\"value\":\"NaN\",\"numerator\":0,\"denominator\":1,\"flags\":21}");
    Require(Start(Rational(0, 1, Valid | PositiveInfinite)) == "{\"value\":\"POSITIVE_INFINITY\",\"numerator\":0,\"denominator\":1,\"flags\":5}");
    Require(Start(Rational(0, 1, Valid | PositiveInfinite | NegativeInfinite)) == "{\"value\":\"POSITIVE_INFINITY\",\"numerator\":0,\"denominator\":1,\"flags\":13}");
    Require(Start(Rational(-1, 1, Valid | NegativeInfinite)) == "{\"value\":\"NEGATIVE_INFINITY\",\"numerator\":-1,\"denominator\":1,\"flags\":9}");
}

void TestDoubleTimes() {
    Require(Start(Double(2.5, Valid | DoubleValue)) == "{\"value\":2.5}");
    Require(Start(Double(-0.125, Valid | DoubleValue | HasBeenRounded)) == "{\"value\":-0.125}");
    Require(Start(Double(1e21, Valid | DoubleValue)) == "{\"value\":1e+21}");
    Require(Start(Double(1e-7, Valid | DoubleValue)) == "{\"value\":1e-7}");
    Require(Start(Double(0.0, Valid | DoubleValue)) == "{\"value\":0}");
    Require(Start(Double(1.5, DoubleValue)) == "{\"value\":null}");
    Require(Start(Double(1.5, Valid | DoubleValue | Indefinite)) == "{\"value\":null}");
    Require(Start(Double(1.5, Valid | DoubleValue | PositiveInfinite)) == "{\"value\":null}");
    Require(Start(Double(std::numeric_limits<double>::infinity(), Valid | DoubleValue)) == "{\"value\":null}");
}

void TestObjectValues() {
    const auto half = Rational(1, 2, Valid);
    const auto key = MakeString({"value"});
    const auto first = _ZNK3WTF9MediaTime12toJSONObjectEv(&half);
    NKWebKit::JsonAbi::RefPtr<NKWebKit::JsonAbi::Value> held;
    {
        const auto second = _ZNK3WTF9MediaTime12toJSONObjectEv(&half);
        Require(first.Get() != second.Get());
        held = GetValue(*second, key);
        Require(held && held->refCount == 2 && held->valueType == ValueType::Double);
        const auto numerator = GetValue(*second, MakeString({"numerator"}));
        const auto denominator = GetValue(*second, MakeString({"denominator"}));
        const auto flags = GetValue(*second, MakeString({"flags"}));
        Require(numerator && numerator->valueType == ValueType::Double);
        Require(denominator && denominator->valueType == ValueType::Integer);
        Require(flags && flags->valueType == ValueType::Integer);
        _ZN3WTF8JSONImpl10ObjectBase6removeERKNS_6StringE(first.Get(), key);
        Require(first->order.size == 3 && second->order.size == 4);
    }
    Require(held->refCount == 1 && held->data.number == 0.5);
    const auto invalid = Rational(0, 0, 0);
    const auto invalidObject = _ZNK3WTF9MediaTime12toJSONObjectEv(&invalid);
    const auto marker = GetValue(*invalidObject, MakeString({"invalid"}));
    Require(marker && marker->valueType == ValueType::Boolean && marker->data.boolean);
    const auto infinity = Double(std::numeric_limits<double>::infinity(), Valid | DoubleValue);
    const auto doubleObject = _ZNK3WTF9MediaTime12toJSONObjectEv(&infinity);
    const auto value = GetValue(*doubleObject, key);
    Require(value && value->valueType == ValueType::Double && std::isinf(value->data.number));
}

void TestEarlyInvalidTimes() {
    const auto invalid = Rational(0, 0, 0);
    Require(Start(invalid) == R"({"value":"NaN","numerator":0,"denominator":0,"flags":0})");
    Require(Start(Rational(0, 1, Indefinite)) == R"({"value":"NaN","numerator":0,"denominator":1,"flags":16})");
    Require(Start(Rational(5, 10, PositiveInfinite | HasBeenRounded)) == R"({"value":"NaN","numerator":5,"denominator":10,"flags":6})");
    Require(Start(Rational(0, 1, Valid | Indefinite)) == R"({"value":"NaN","numerator":0,"denominator":1,"flags":17})");
    Require(Start(Rational(0, 1, Valid | PositiveInfinite)) == R"({"value":"POSITIVE_INFINITY","numerator":0,"denominator":1,"flags":5})");

    const auto key = MakeString({"value"});
    NKWebKit::JsonAbi::RefPtr<NKWebKit::JsonAbi::Value> held;
    {
        const auto object = _ZNK3WTF9MediaTime12toJSONObjectEv(&invalid);
        Require(object->order.size == 4 && !GetValue(*object, MakeString({"invalid"})));
        held = GetValue(*object, key);
        Require(held && held->valueType == ValueType::String && held->refCount == 2);
    }
    Require(held->refCount == 1 && _ZN3WTF5equalEPKNS_10StringImplES2_(held->data.string, MakeString({"NaN"}).impl));

    const auto time = Double(1.5, DoubleValue);
    const auto object = _ZNK3WTF9MediaTime12toJSONObjectEv(&time);
    const auto number = GetValue(*object, key);
    Require(object->order.size == 1 && number && number->valueType == ValueType::Double && std::isnan(number->data.number));
}

void TestWholeRange() {
    Require(ToJSON(Rational(0, 0, 0), Rational(0, 1, Valid | PositiveInfinite)) == "{\"start\":{\"invalid\":true,\"numerator\":0,\"denominator\":0,\"flags\":0},\"end\":{\"value\":\"POSITIVE_INFINITY\",\"numerator\":0,\"denominator\":1,\"flags\":5}}");
    Require(ToJSON(Double(2.5, Valid | DoubleValue), Double(-1, Valid | DoubleValue)) == "{\"start\":{\"value\":2.5},\"end\":{\"value\":-1}}");
}

void TestNullRange() {
    bool threw = false;
    try {
        _ZNK3WTF14MediaTimeRange12toJSONStringEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

void TestGuestPointers() {
    const MediaTime* const missing[] = {nullptr, reinterpret_cast<const MediaTime*>(std::uintptr_t{0x10})};
    for (const auto* time : missing) {
        bool rejected = false;
        try {
            _ZNK3WTF9MediaTime12toJSONObjectEv(time);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        Require(rejected);
    }
    bool threw = false;
    try {
        _ZNK3WTF14MediaTimeRange12toJSONStringEv(reinterpret_cast<const MediaTimeRange*>(std::uintptr_t{0x10}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
#endif
    const MediaTimeRange range{Rational(1, 2, Valid), Rational(-7, 2, Valid | HasBeenRounded)};
    std::memcpy(page, &range, sizeof(range));
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    const auto object = _ZNK3WTF9MediaTime12toJSONObjectEv(reinterpret_cast<const MediaTime*>(page));
    const String result = _ZNK3WTF14MediaTimeRange12toJSONStringEv(reinterpret_cast<const MediaTimeRange*>(page));
    Require(result.impl != nullptr);
    Require(std::string(static_cast<const char*>(result.impl->data), result.impl->length) ==
            "{\"start\":" + Half + ",\"end\":{\"value\":-3.5,\"numerator\":-7,\"denominator\":2,\"flags\":3}}");
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
    const String snapshot = _ZNK3WTF8JSONImpl5Value12toJSONStringEv(object.Get());
    Require(snapshot.impl && std::string(static_cast<const char*>(snapshot.impl->data), snapshot.impl->length) == Half);
}

}

int main() {
    ProgramSdk::Install();
    for (const auto version : {0x01000000u, 0x02ffffffu}) {
        ProgramSdk::Use(version);
        TestEarlyInvalidTimes();
        TestDoubleTimes();
    }
    for (const auto version : {0u, ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(version);
        TestRationalTimes();
        TestSpecialTimes();
        TestDoubleTimes();
        TestObjectValues();
    }
    ProgramSdk::Use(0);
    TestWholeRange();
    TestNullRange();
    TestGuestPointers();
    return 0;
}
