#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::ObjectBase;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::StringValuePair;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::WtfAbi::String;
using WTF::MediaTime;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "MediaTime JSON check failed at line %d\n", line);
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

std::string ToStdString(const String& str) {
    Require(str.impl != nullptr);
    Require((str.impl->hashAndFlags & 4) != 0);
    return std::string(static_cast<const char*>(str.impl->data), str.impl->length);
}

std::string ToJSONString(const MediaTime& time) {
    const MediaTime copy = time;
    const String result = _ZNK3WTF9MediaTime12toJSONStringEv(&copy);
    Require(Same(copy, time));
    Require(result.impl != nullptr);
    Require(result.impl->refCount == 2);
    return ToStdString(result);
}

Ref<Object> ToJSONObject(const MediaTime& time) {
    const MediaTime copy = time;
    Ref<Object> result = _ZNK3WTF9MediaTime12toJSONObjectEv(&copy);
    Require(Same(copy, time));
    Require(result.Get() != nullptr);
    Require(result->refCount == 1);
    Require(result->valueType == ValueType::Object);
    return result;
}

std::vector<std::string> KeysInOrder(const ObjectBase& object) {
    std::vector<std::string> keys;
    keys.reserve(object.order.size);
    for (unsigned i = 0; i < object.order.size; ++i) {
        keys.push_back(ToStdString(object.order.buffer[i]));
    }
    return keys;
}

const Value* FindField(const ObjectBase& object, const char* name) {
    String key(_ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(name), static_cast<unsigned>(std::char_traits<char>::length(name))));
    StringValuePair* table = object.map.table;
    if (!table) return nullptr;
    unsigned tableSize = reinterpret_cast<unsigned*>(table)[-1];
    for (unsigned i = 0; i < tableSize; ++i) {
        if (!table[i].key.impl) continue;
        if (_ZN3WTF5equalEPKNS_10StringImplES2_(table[i].key.impl, key.impl)) {
            return table[i].value.Get();
        }
    }
    return nullptr;
}

void RequireDoubleField(const ObjectBase& object, const char* name, double expected) {
    const Value* value = FindField(object, name);
    Require(value != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(value) == ValueType::Double);
    double actual = 0.0;
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(value, actual));
    if (std::isnan(expected)) {
        Require(std::isnan(actual));
    } else {
        Require(actual == expected);
    }
}

void RequireIntegerField(const ObjectBase& object, const char* name, int expected) {
    const Value* value = FindField(object, name);
    Require(value != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(value) == ValueType::Integer);
    int actual = 0;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(value, actual));
    Require(actual == expected);
}

void RequireBooleanField(const ObjectBase& object, const char* name, bool expected) {
    const Value* value = FindField(object, name);
    Require(value != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(value) == ValueType::Boolean);
    Require(value->data.boolean == expected);
}

void RequireStringField(const ObjectBase& object, const char* name, const std::string& expected) {
    String key(_ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(name), static_cast<unsigned>(std::char_traits<char>::length(name))));
    String out;
    Require(_ZNK3WTF8JSONImpl10ObjectBase9getStringERKNS_6StringERS2_(&object, key, out));
    Require(ToStdString(out) == expected);
}

void TestRationalTimes() {
    Require(ToJSONString(Rational(1, 2, Valid)) == "{\"value\":0.5,\"numerator\":1,\"denominator\":2,\"flags\":1}");
    Require(ToJSONString(Rational(-7, 2, Valid | HasBeenRounded)) == "{\"value\":-3.5,\"numerator\":-7,\"denominator\":2,\"flags\":3}");
    Require(ToJSONString(Rational(1, 3, Valid)) == "{\"value\":0.3333333333333333,\"numerator\":1,\"denominator\":3,\"flags\":1}");
    Require(ToJSONString(Rational(1, 1000000000, Valid)) == "{\"value\":1e-9,\"numerator\":1,\"denominator\":1000000000,\"flags\":1}");
    Require(ToJSONString(Rational(1, 0, Valid)) == "{\"value\":null,\"numerator\":1,\"denominator\":0,\"flags\":1}");
    Require(ToJSONString(Rational(3000000000, 3000000000u, Valid)) == "{\"value\":1,\"numerator\":3000000000,\"denominator\":-1294967296,\"flags\":1}");
    Require(ToJSONString(Rational(std::numeric_limits<std::int64_t>::max(), 1, Valid)) == "{\"value\":9223372036854776000,\"numerator\":9223372036854776000,\"denominator\":1,\"flags\":1}");
    Require(ToJSONString(Rational(std::numeric_limits<std::int64_t>::min(), 4294967295u, Valid)) == "{\"value\":-2147483648.5,\"numerator\":-9223372036854776000,\"denominator\":-1,\"flags\":1}");

    {
        auto obj = ToJSONObject(Rational(-7, 2, Valid | HasBeenRounded));
        Require(KeysInOrder(*obj) == (std::vector<std::string>{"value", "numerator", "denominator", "flags"}));
        RequireDoubleField(*obj, "value", -3.5);
        RequireDoubleField(*obj, "numerator", -7.0);
        RequireIntegerField(*obj, "denominator", 2);
        RequireIntegerField(*obj, "flags", Valid | HasBeenRounded);
        Require(_ZNK3WTF8JSONImpl10ObjectBase10memoryCostEv(obj.Get()) > 0);
    }

    {
        auto obj = ToJSONObject(Rational(3000000000, 3000000000u, Valid));
        RequireDoubleField(*obj, "value", 1.0);
        RequireDoubleField(*obj, "numerator", 3000000000.0);
        RequireIntegerField(*obj, "denominator", -1294967296);
        RequireIntegerField(*obj, "flags", Valid);
    }
}

void TestSpecialTimes() {
    Require(ToJSONString(Rational(0, 0, 0)) == "{\"invalid\":true,\"numerator\":0,\"denominator\":0,\"flags\":0}");
    Require(ToJSONString(Rational(0, 1, Indefinite)) == "{\"invalid\":true,\"numerator\":0,\"denominator\":1,\"flags\":16}");
    Require(ToJSONString(Rational(5, 10, PositiveInfinite | HasBeenRounded)) == "{\"invalid\":true,\"numerator\":5,\"denominator\":10,\"flags\":6}");
    Require(ToJSONString(Rational(0, 1, Valid | Indefinite)) == "{\"value\":\"NaN\",\"numerator\":0,\"denominator\":1,\"flags\":17}");
    Require(ToJSONString(Rational(0, 1, Valid | Indefinite | PositiveInfinite)) == "{\"value\":\"NaN\",\"numerator\":0,\"denominator\":1,\"flags\":21}");
    Require(ToJSONString(Rational(0, 1, Valid | PositiveInfinite)) == "{\"value\":\"POSITIVE_INFINITY\",\"numerator\":0,\"denominator\":1,\"flags\":5}");
    Require(ToJSONString(Rational(0, 1, Valid | PositiveInfinite | NegativeInfinite)) == "{\"value\":\"POSITIVE_INFINITY\",\"numerator\":0,\"denominator\":1,\"flags\":13}");
    Require(ToJSONString(Rational(-1, 1, Valid | NegativeInfinite)) == "{\"value\":\"NEGATIVE_INFINITY\",\"numerator\":-1,\"denominator\":1,\"flags\":9}");

    {
        auto obj = ToJSONObject(Rational(0, 0, 0));
        Require(KeysInOrder(*obj) == (std::vector<std::string>{"invalid", "numerator", "denominator", "flags"}));
        RequireBooleanField(*obj, "invalid", true);
        Require(FindField(*obj, "value") == nullptr);
        RequireDoubleField(*obj, "numerator", 0.0);
        RequireIntegerField(*obj, "denominator", 0);
        RequireIntegerField(*obj, "flags", 0);
    }

    {
        auto obj = ToJSONObject(Rational(0, 1, Valid | Indefinite));
        Require(KeysInOrder(*obj) == (std::vector<std::string>{"value", "numerator", "denominator", "flags"}));
        RequireStringField(*obj, "value", "NaN");
        RequireDoubleField(*obj, "numerator", 0.0);
        RequireIntegerField(*obj, "denominator", 1);
        RequireIntegerField(*obj, "flags", Valid | Indefinite);
    }

    {
        auto obj = ToJSONObject(Rational(0, 1, Valid | PositiveInfinite));
        RequireStringField(*obj, "value", "POSITIVE_INFINITY");
    }

    {
        auto obj = ToJSONObject(Rational(-1, 1, Valid | NegativeInfinite));
        RequireStringField(*obj, "value", "NEGATIVE_INFINITY");
        RequireDoubleField(*obj, "numerator", -1.0);
    }
}

void TestDoubleTimes() {
    Require(ToJSONString(Double(2.5, Valid | DoubleValue)) == "{\"value\":2.5}");
    Require(ToJSONString(Double(-0.125, Valid | DoubleValue | HasBeenRounded)) == "{\"value\":-0.125}");
    Require(ToJSONString(Double(1e21, Valid | DoubleValue)) == "{\"value\":1e+21}");
    Require(ToJSONString(Double(1e-7, Valid | DoubleValue)) == "{\"value\":1e-7}");
    Require(ToJSONString(Double(0.0, Valid | DoubleValue)) == "{\"value\":0}");
    Require(ToJSONString(Double(1.5, DoubleValue)) == "{\"value\":null}");
    Require(ToJSONString(Double(1.5, Valid | DoubleValue | Indefinite)) == "{\"value\":null}");
    Require(ToJSONString(Double(1.5, Valid | DoubleValue | PositiveInfinite)) == "{\"value\":null}");
    Require(ToJSONString(Double(std::numeric_limits<double>::infinity(), Valid | DoubleValue)) == "{\"value\":null}");

    {
        auto obj = ToJSONObject(Double(2.5, Valid | DoubleValue));
        Require(KeysInOrder(*obj) == (std::vector<std::string>{"value"}));
        RequireDoubleField(*obj, "value", 2.5);
        Require(FindField(*obj, "numerator") == nullptr);
        Require(FindField(*obj, "denominator") == nullptr);
        Require(FindField(*obj, "flags") == nullptr);
        Require(FindField(*obj, "invalid") == nullptr);
    }

    {
        auto obj = ToJSONObject(Double(1.5, DoubleValue));
        Require(KeysInOrder(*obj) == (std::vector<std::string>{"value"}));
        RequireDoubleField(*obj, "value", std::numeric_limits<double>::quiet_NaN());
    }
}

void TestNullReceiver() {
    bool threwString = false;
    try {
        _ZNK3WTF9MediaTime12toJSONStringEv(nullptr);
    } catch (const std::invalid_argument&) {
        threwString = true;
    }
    Require(threwString);

    bool threwObject = false;
    try {
        _ZNK3WTF9MediaTime12toJSONObjectEv(nullptr);
    } catch (const std::invalid_argument&) {
        threwObject = true;
    }
    Require(threwObject);
}

} // namespace

int main() {
    TestRationalTimes();
    TestSpecialTimes();
    TestDoubleTimes();
    TestNullReceiver();
    return 0;
}
