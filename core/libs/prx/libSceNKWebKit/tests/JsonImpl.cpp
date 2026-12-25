#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "../src/WtfTextAbi.hpp"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

static void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "Check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(cond) Check((cond), __LINE__)

using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::ArrayBase;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::WtfAbi::String;

static std::string Take(NKWebKit::JsonAbi::StringBuilder& output) {
    auto* text = output.buffer ? output.buffer : output.string.impl;
    std::string result;
    if (text && output.length) {
        if (text->hashAndFlags & 4) {
            result.assign(static_cast<const char*>(text->data), output.length);
        } else {
            auto* chars = static_cast<const char16_t*>(text->data);
            for (unsigned i = 0; i < output.length; ++i) {
                Require(chars[i] <= 0x7f);
                result.push_back(static_cast<char>(chars[i]));
            }
        }
    }
    NKWebKit::WtfAbi::Release(output.buffer);
    NKWebKit::WtfAbi::Release(output.string.impl);
    output.buffer = output.string.impl = nullptr;
    output.length = 0;
    return result;
}

static std::string Serialize(const Value* value) {
    NKWebKit::JsonAbi::StringBuilder output{String()};
    if (!value || !value->vptr || !value->vptr->writeJSON) throw std::invalid_argument("invalid JSON value");
    value->vptr->writeJSON(value, output);
    return Take(output);
}

static void TestValueNull() {
    auto v = _ZN3WTF8JSONImpl5Value4nullEv();
    Require(v.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(v.Get()) == ValueType::Null);
    Require(_ZNK3WTF8JSONImpl5Value6isNullEv(v.Get()));

    double outDouble = 0.0;
    Require(!_ZNK3WTF8JSONImpl5Value8asDoubleERd(v.Get(), outDouble));

    int outInt = 0;
    Require(!_ZNK3WTF8JSONImpl5Value9asIntegerERi(v.Get(), outInt));

    Require(_ZNK3WTF8JSONImpl5Value10memoryCostEv(v.Get()) == sizeof(Value*));
}

static void TestValueBoolean() {
    auto bTrue = _ZN3WTF8JSONImpl5Value6createEb(true);
    Require(bTrue.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(bTrue.Get()) == ValueType::Boolean);
    Require(!_ZNK3WTF8JSONImpl5Value6isNullEv(bTrue.Get()));

    double outDouble = 0.0;
    Require(!_ZNK3WTF8JSONImpl5Value8asDoubleERd(bTrue.Get(), outDouble));

    int outInt = 0;
    Require(!_ZNK3WTF8JSONImpl5Value9asIntegerERi(bTrue.Get(), outInt));

    auto bFalse = _ZN3WTF8JSONImpl5Value6createEb(false);
    Require(bFalse.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(bFalse.Get()) == ValueType::Boolean);
    Require(!_ZNK3WTF8JSONImpl5Value6isNullEv(bFalse.Get()));
}

static void TestValueInteger() {
    auto v = _ZN3WTF8JSONImpl5Value6createEi(42);
    Require(v.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(v.Get()) == ValueType::Integer);
    Require(!_ZNK3WTF8JSONImpl5Value6isNullEv(v.Get()));

    int outInt = 0;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(v.Get(), outInt));
    Require(outInt == 42);

    double outDouble = 0.0;
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(v.Get(), outDouble));
    Require(outDouble == 42.0);

    auto vNeg = _ZN3WTF8JSONImpl5Value6createEi(-100);
    outInt = 0;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(vNeg.Get(), outInt));
    Require(outInt == -100);

    auto vZero = _ZN3WTF8JSONImpl5Value6createEi(0);
    outInt = 1;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(vZero.Get(), outInt));
    Require(outInt == 0);
}

static void TestValueDouble() {
    auto v = _ZN3WTF8JSONImpl5Value6createEd(3.14);
    Require(v.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(v.Get()) == ValueType::Double);
    Require(!_ZNK3WTF8JSONImpl5Value6isNullEv(v.Get()));

    double outDouble = 0.0;
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(v.Get(), outDouble));
    Require(outDouble == 3.14);

    int outInt = 0;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(v.Get(), outInt));
    Require(outInt == 3);

    auto vNeg = _ZN3WTF8JSONImpl5Value6createEd(-2.718);
    outDouble = 0.0;
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(vNeg.Get(), outDouble));
    Require(outDouble == -2.718);
}

static void TestValueString() {
    String str = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("test"), 4U);
    auto v = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(str);
    Require(v.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(v.Get()) == ValueType::String);
    Require(!_ZNK3WTF8JSONImpl5Value6isNullEv(v.Get()));

    double outDouble = 0.0;
    Require(!_ZNK3WTF8JSONImpl5Value8asDoubleERd(v.Get(), outDouble));

    int outInt = 0;
    Require(!_ZNK3WTF8JSONImpl5Value9asIntegerERi(v.Get(), outInt));

    Require(_ZNK3WTF8JSONImpl5Value10memoryCostEv(v.Get()) == sizeof(Value*) + sizeof(NKWebKit::WtfAbi::StringImpl) + 4U);

    String emptyStr = _ZN3WTF10StringImpl6createEPKhj(nullptr, 0U);
    auto vEmpty = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(emptyStr);
    Require(_ZNK3WTF8JSONImpl5Value10memoryCostEv(vEmpty.Get()) == sizeof(Value*) + sizeof(NKWebKit::WtfAbi::StringImpl));

    String nullStr;
    nullStr.impl = nullptr;
    auto vNullStr = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(nullStr);
    Require(_ZNK3WTF8JSONImpl5Value10memoryCostEv(vNullStr.Get()) == sizeof(Value*));
}

static void TestValueConstructorsAndDestructors() {
    alignas(alignof(Value)) unsigned char buf[sizeof(Value)];
    auto* p = reinterpret_cast<Value*>(buf);

    _ZN3WTF8JSONImpl5ValueC1Ev(p);
    Require(_ZNK3WTF8JSONImpl5Value6isNullEv(p));
    _ZN3WTF8JSONImpl5ValueD2Ev(p);

    _ZN3WTF8JSONImpl5ValueC2Ev(p);
    Require(_ZNK3WTF8JSONImpl5Value6isNullEv(p));
    _ZN3WTF8JSONImpl5ValueD1Ev(p);

    _ZN3WTF8JSONImpl5ValueC1ENS1_4TypeE(p, ValueType::Double);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Double);
    _ZN3WTF8JSONImpl5ValueD2Ev(p);

    _ZN3WTF8JSONImpl5ValueC2ENS1_4TypeE(p, ValueType::Integer);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Integer);
    _ZN3WTF8JSONImpl5ValueD1Ev(p);

    _ZN3WTF8JSONImpl5ValueC1Eb(p, true);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Boolean);
    _ZN3WTF8JSONImpl5ValueD2Ev(p);

    _ZN3WTF8JSONImpl5ValueC2Eb(p, false);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Boolean);
    _ZN3WTF8JSONImpl5ValueD1Ev(p);

    _ZN3WTF8JSONImpl5ValueC1Ei(p, 123);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Integer);
    int valI = 0;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(p, valI));
    Require(valI == 123);
    _ZN3WTF8JSONImpl5ValueD2Ev(p);

    _ZN3WTF8JSONImpl5ValueC2Ei(p, -456);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Integer);
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(p, valI));
    Require(valI == -456);
    _ZN3WTF8JSONImpl5ValueD1Ev(p);

    _ZN3WTF8JSONImpl5ValueC1Ed(p, 1.5);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Double);
    double valD = 0.0;
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(p, valD));
    Require(valD == 1.5);
    _ZN3WTF8JSONImpl5ValueD2Ev(p);

    _ZN3WTF8JSONImpl5ValueC2Ed(p, -2.5);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Double);
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(p, valD));
    Require(valD == -2.5);
    _ZN3WTF8JSONImpl5ValueD1Ev(p);

    String str = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("cstr"), 4U);
    _ZN3WTF8JSONImpl5ValueC1ERKNS_6StringE(p, str);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::String);
    _ZN3WTF8JSONImpl5ValueD2Ev(p);

    _ZN3WTF8JSONImpl5ValueC2ERKNS_6StringE(p, str);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::String);
    _ZN3WTF8JSONImpl5ValueD1Ev(p);

    auto* heapVal = static_cast<Value*>(_ZN3WTF10fastMallocEm(sizeof(Value)));
    _ZN3WTF8JSONImpl5ValueC1Ev(heapVal);
    _ZN3WTF8JSONImpl5ValueD0Ev(heapVal);
}

static void TestArrayCreateAndPush() {
    auto arr = _ZN3WTF8JSONImpl5Array6createEv();
    Require(arr.Get() != nullptr);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(arr.Get()) == ValueType::Array);
    Require(!_ZNK3WTF8JSONImpl5Value6isNullEv(arr.Get()));
    Require(_ZN3WTF8JSONImpl9ArrayBase5beginEv(arr.Get()) == _ZN3WTF8JSONImpl9ArrayBase3endEv(arr.Get()));
    Require(_ZNK3WTF8JSONImpl9ArrayBase5beginEv(arr.Get()) == nullptr);
    Require(_ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv(arr.Get()) == sizeof(Value*));

    bool threw = false;
    try {
        _ZNK3WTF8JSONImpl9ArrayBase3getEm(arr.Get(), 0);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    Require(threw);

    String str = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("item"), 4U);

    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(arr.Get(), true);
    _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(arr.Get(), 99);
    _ZN3WTF8JSONImpl9ArrayBase10pushDoubleEd(arr.Get(), 4.5);
    _ZN3WTF8JSONImpl9ArrayBase10pushStringERKNS_6StringE(arr.Get(), str);

    Require(_ZN3WTF8JSONImpl9ArrayBase3endEv(arr.Get()) - _ZN3WTF8JSONImpl9ArrayBase5beginEv(arr.Get()) == 4);
    Require(_ZNK3WTF8JSONImpl9ArrayBase5beginEv(arr.Get()) == _ZN3WTF8JSONImpl9ArrayBase5beginEv(arr.Get()));

    auto e0 = _ZNK3WTF8JSONImpl9ArrayBase3getEm(arr.Get(), 0);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(e0.Get()) == ValueType::Boolean);

    auto e1 = _ZNK3WTF8JSONImpl9ArrayBase3getEm(arr.Get(), 1);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(e1.Get()) == ValueType::Integer);
    int intVal = 0;
    Require(_ZNK3WTF8JSONImpl5Value9asIntegerERi(e1.Get(), intVal));
    Require(intVal == 99);

    auto e2 = _ZNK3WTF8JSONImpl9ArrayBase3getEm(arr.Get(), 2);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(e2.Get()) == ValueType::Double);
    double dblVal = 0.0;
    Require(_ZNK3WTF8JSONImpl5Value8asDoubleERd(e2.Get(), dblVal));
    Require(dblVal == 4.5);

    auto e3 = _ZNK3WTF8JSONImpl9ArrayBase3getEm(arr.Get(), 3);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(e3.Get()) == ValueType::String);

    threw = false;
    try {
        _ZNK3WTF8JSONImpl9ArrayBase3getEm(arr.Get(), 4);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    Require(threw);

    std::size_t expectedCost = sizeof(Value*) + sizeof(Value*) + sizeof(Value*) + sizeof(Value*) + (sizeof(Value*) + sizeof(NKWebKit::WtfAbi::StringImpl) + 4U);
    Require(_ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv(arr.Get()) == expectedCost);
}

static void TestWriteJSON() {
    auto nullValue = _ZN3WTF8JSONImpl5Value4nullEv();
    Require(Serialize(nullValue.Get()) == "null");

    auto truth = _ZN3WTF8JSONImpl5Value6createEb(true);
    auto falsity = _ZN3WTF8JSONImpl5Value6createEb(false);
    Require(Serialize(truth.Get()) == "true");
    Require(Serialize(falsity.Get()) == "false");

    auto integer = _ZN3WTF8JSONImpl5Value6createEi(-42);
    auto number = _ZN3WTF8JSONImpl5Value6createEd(1.25);
    auto infinity = _ZN3WTF8JSONImpl5Value6createEd(std::numeric_limits<double>::infinity());
    Require(Serialize(integer.Get()) == "-42");
    Require(Serialize(number.Get()) == "1.25");
    Require(Serialize(infinity.Get()) == "null");

    String string = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("a\"b\n"), 4U);
    auto stringValue = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(string);
    Require(Serialize(stringValue.Get()) == "\"a\\\"b\\n\"");

    auto array = _ZN3WTF8JSONImpl5Array6createEv();
    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(array.Get(), true);
    _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(array.Get(), 7);
    _ZN3WTF8JSONImpl9ArrayBase10pushStringERKNS_6StringE(array.Get(), string);
    Require(Serialize(array.Get()) == "[true,7,\"a\\\"b\\n\"]");
    auto emptyArray = _ZN3WTF8JSONImpl5Array6createEv();
    Require(Serialize(emptyArray.Get()) == "[]");
}

static void TestWriteJSONEscapesLikeUpstream() {
    String markup = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("<a>\x01\t\x7f\xe9"), 7U);
    auto markupValue = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(markup);
    Require(Serialize(markupValue.Get()) == "\"\\u003Ca\\u003E\\u0001\\t\\u007F\\u00E9\"");

    const char16_t wide[] = {u'x', 0x20AC, 0xD83D, 0xDE00};
    String wideString = _ZN3WTF10StringImpl6createEPKDsj(wide, 4U);
    auto wideValue = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(wideString);
    Require(Serialize(wideValue.Get()) == "\"x\\u20AC\\uD83D\\uDE00\"");

    String nullString;
    auto nullStringValue = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(nullString);
    Require(Serialize(nullStringValue.Get()) == "\"\"");
}

static void TestWriteJSONNumbersAndNesting() {
    auto negativeZero = _ZN3WTF8JSONImpl5Value6createEd(-0.0);
    auto large = _ZN3WTF8JSONImpl5Value6createEd(1e21);
    auto belowLarge = _ZN3WTF8JSONImpl5Value6createEd(123456789012345680000.0);
    auto small = _ZN3WTF8JSONImpl5Value6createEd(1.5e-7);
    auto aboveSmall = _ZN3WTF8JSONImpl5Value6createEd(0.000001);
    auto huge = _ZN3WTF8JSONImpl5Value6createEd(-2.5e300);
    Require(Serialize(negativeZero.Get()) == "0");
    Require(Serialize(large.Get()) == "1e+21");
    Require(Serialize(belowLarge.Get()) == "123456789012345680000");
    Require(Serialize(small.Get()) == "1.5e-7");
    Require(Serialize(aboveSmall.Get()) == "0.000001");
    Require(Serialize(huge.Get()) == "-2.5e+300");

    auto inner = _ZN3WTF8JSONImpl5Array6createEv();
    _ZN3WTF8JSONImpl9ArrayBase10pushDoubleEd(inner.Get(), -0.0);
    _ZN3WTF8JSONImpl9ArrayBase10pushDoubleEd(inner.Get(), 1e21);
    auto empty = _ZN3WTF8JSONImpl5Array6createEv();
    auto outer = _ZN3WTF8JSONImpl5Array6createEv();
    _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(outer.Get(), 1);
    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(outer.Get(), false);
    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(outer.Get(), false);
    Require(outer->elements.size == 3U);
    outer->elements.buffer[1] = NKWebKit::JsonAbi::Ref<Value>(inner);
    outer->elements.buffer[2] = NKWebKit::JsonAbi::Ref<Value>(empty);
    Require(Serialize(outer.Get()) == "[1,[0,1e+21],[]]");
}

static std::string Text(String text) {
    std::string result;
    if (!text.impl) return "(null)";
    for (unsigned i = 0; i < text.impl->length; ++i) {
        const unsigned character = text.impl->hashAndFlags & 4 ? static_cast<const unsigned char*>(text.impl->data)[i] : static_cast<const char16_t*>(text.impl->data)[i];
        Require(character <= 0x7f);
        result.push_back(static_cast<char>(character));
    }
    return result;
}

static std::string ToJSONString(const Value* value) {
    const unsigned references = value->refCount;
    std::string result = Text(_ZNK3WTF8JSONImpl5Value12toJSONStringEv(value));
    Require(value->refCount == references);
    return result;
}

static void Push(Array& array, Value* value) {
    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(&array, false);
    array.elements.buffer[array.elements.size - 1] = NKWebKit::JsonAbi::Ref<Value>::Share(value);
}

static int fixedWrites = 0;

static void APS5_VABI IgnoreValue(Value*) {}

static void APS5_VABI WriteFixed(const Value* self, NKWebKit::JsonAbi::StringBuilder& output) {
    ++fixedWrites;
    auto nested = _ZN3WTF8JSONImpl5Value6createEi(self->valueType == ValueType::Array ? -1 : 77);
    nested->vptr->writeJSON(nested.Get(), output);
}

static void APS5_VABI WriteNothing(const Value*, NKWebKit::JsonAbi::StringBuilder&) {}

static void APS5_VABI WriteAndThrow(const Value*, NKWebKit::JsonAbi::StringBuilder& output) {
    auto text = _ZN3WTF8JSONImpl5Value4nullEv();
    text->vptr->writeJSON(text.Get(), output);
    throw std::runtime_error("write");
}

static NKWebKit::JsonAbi::ValueVtable VtableWriting(void (APS5_VABI *write)(const Value*, NKWebKit::JsonAbi::StringBuilder&)) {
    return {IgnoreValue, IgnoreValue, nullptr, nullptr, nullptr, write, nullptr};
}

static void TestToJSONString() {
    auto array = _ZN3WTF8JSONImpl5Array6createEv();
    Require(ToJSONString(array.Get()) == "[]");
    Push(*array, _ZN3WTF8JSONImpl5Value4nullEv().Get());
    Push(*array, _ZN3WTF8JSONImpl5Value6createEb(true).Get());
    Push(*array, _ZN3WTF8JSONImpl5Value6createEi(-7).Get());
    Push(*array, _ZN3WTF8JSONImpl5Value6createEd(0.5).Get());
    Push(*array, _ZN3WTF8JSONImpl5Array6createEv().Get());
    Push(*array, _ZN3WTF8JSONImpl6Object6createEv().Get());
    Require(ToJSONString(array.Get()) == "[null,true,-7,0.5,[],{}]");
    for (unsigned i = 0; i < 6; ++i) Require(ToJSONString(array->elements.buffer[i].Get()) == Serialize(array->elements.buffer[i].Get()));

    auto wide = _ZN3WTF8JSONImpl5Array6createEv();
    std::string expected = "[";
    for (int i = 0; i < 400; ++i) {
        _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(wide.Get(), i);
        expected += std::to_string(i) + (i == 399 ? "]" : ",");
    }
    Require(expected.size() > 512 && ToJSONString(wide.Get()) == expected);

    const auto fixed = VtableWriting(WriteFixed);
    const auto silent = VtableWriting(WriteNothing);
    Value own{&fixed, 5, ValueType::Null, {}};
    Require(ToJSONString(&own) == "77" && fixedWrites == 1);
    own.vptr = &silent;
    Require(ToJSONString(&own).empty());
}

static void TestArrayWriteJSON() {
    const auto fixed = VtableWriting(WriteFixed);
    Value own{&fixed, 5, ValueType::Null, {}};
    auto array = _ZN3WTF8JSONImpl5Array6createEv();
    Push(*array, &own);
    Push(*array, &own);
    Require(own.refCount == 7);
    fixedWrites = 0;
    NKWebKit::JsonAbi::StringBuilder output{String()};
    array->vptr->writeJSON(array.Get(), output);
    array->vptr->writeJSON(array.Get(), output);
    Require(fixedWrites == 4);
    Require(Take(output) == "[77,77][77,77]");
    Value typedArray{&fixed, 5, ValueType::Array, {}};
    Require(ToJSONString(&typedArray) == "-1");
}

template<typename TAction>
static bool ThrowsInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void TestInvalidJSONWriters() {
    NKWebKit::JsonAbi::StringBuilder output{String()};
    auto array = _ZN3WTF8JSONImpl5Array6createEv();
    const auto write = [&] { array->vptr->writeJSON(array.Get(), output); };
    Require(ThrowsInvalidArgument([] { _ZNK3WTF8JSONImpl5Value12toJSONStringEv(nullptr); }));
    Require(ThrowsInvalidArgument([&] { array->vptr->writeJSON(nullptr, output); }));
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE(nullptr, &output); }));
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE(array.Get(), nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE(nullptr, &output); }));
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE(array.Get(), nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE(array.Get(), &output); }));

    Value own{nullptr, 5, ValueType::Null, {}};
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl5Value12toJSONStringEv(&own); }));
    const auto empty = VtableWriting(nullptr);
    own.vptr = &empty;
    Require(ThrowsInvalidArgument([&] { _ZNK3WTF8JSONImpl5Value12toJSONStringEv(&own); }));

    Push(*array, &own);
    Require(ThrowsInvalidArgument(write));
    const auto silent = VtableWriting(WriteNothing);
    own.vptr = &silent;
    const auto elements = array->elements;
    array->elements = {elements.buffer, 0, 1};
    Require(ThrowsInvalidArgument(write));
    array->elements = {nullptr, 4, 1};
    Require(ThrowsInvalidArgument(write));
    array->elements = {nullptr, 4, 0};
    Take(output);
    write();
    Require(Take(output) == "[]");
    array->elements = elements;

    const auto throwing = VtableWriting(WriteAndThrow);
    own.vptr = &throwing;
    bool threw = false;
    try {
        _ZNK3WTF8JSONImpl5Value12toJSONStringEv(&own);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && own.refCount == 6);
}

static void TestArrayConstructorsAndDestructors() {
    alignas(alignof(ArrayBase)) unsigned char buf[sizeof(ArrayBase)];
    auto* p = reinterpret_cast<ArrayBase*>(buf);

    _ZN3WTF8JSONImpl9ArrayBaseC1Ev(p);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Array);
    Require(_ZN3WTF8JSONImpl9ArrayBase5beginEv(p) == _ZN3WTF8JSONImpl9ArrayBase3endEv(p));
    _ZN3WTF8JSONImpl9ArrayBaseD1Ev(p);

    _ZN3WTF8JSONImpl9ArrayBaseC2Ev(p);
    Require(_ZNK3WTF8JSONImpl5Value4typeEv(p) == ValueType::Array);
    _ZN3WTF8JSONImpl9ArrayBaseD1Ev(p);

    auto* heapArr = static_cast<ArrayBase*>(_ZN3WTF10fastMallocEm(sizeof(ArrayBase)));
    _ZN3WTF8JSONImpl9ArrayBaseC1Ev(heapArr);
    _ZN3WTF8JSONImpl9ArrayBaseD0Ev(heapArr);
}

static void TestNullPointerExceptions() {
    bool threw = false;
    try {
        _ZNK3WTF8JSONImpl5Value4typeEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        _ZNK3WTF8JSONImpl5Value6isNullEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        double d = 0;
        _ZNK3WTF8JSONImpl5Value8asDoubleERd(nullptr, d);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        int i = 0;
        _ZNK3WTF8JSONImpl5Value9asIntegerERi(nullptr, i);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        _ZNK3WTF8JSONImpl5Value10memoryCostEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(nullptr, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        _ZNK3WTF8JSONImpl9ArrayBase3getEm(nullptr, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

int main() {
    TestValueNull();
    TestValueBoolean();
    TestValueInteger();
    TestValueDouble();
    TestValueString();
    TestValueConstructorsAndDestructors();
    TestArrayCreateAndPush();
    TestWriteJSON();
    TestWriteJSONEscapesLikeUpstream();
    TestWriteJSONNumbersAndNesting();
    TestToJSONString();
    TestArrayWriteJSON();
    TestInvalidJSONWriters();
    TestArrayConstructorsAndDestructors();
    TestNullPointerExceptions();
    return 0;
}
