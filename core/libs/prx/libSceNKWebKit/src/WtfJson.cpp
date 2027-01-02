/* Derived from Source/WTF/wtf/JSONValues.cpp@c55364d53f971f63a709976f168d932d558b8909 */
/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2014 University of Washington. All rights reserved.
 * Copyright (C) 2017-2019 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfStringBuilderScope.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::ArrayBase;
using NKWebKit::JsonAbi::Deref;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::StringBuilder;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::JsonAbi::ValueVtable;
using NKWebKit::JsonAbi::ValueVtable610;
using NKWebKit::JsonAbi::ValueVtablePointer;
using NKWebKit::JsonAbi::ValueVtables;
using NKWebKit::JsonAbi::Vector;
using NKWebKit::WtfAbi::LegacyStringBuilder;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilderScope;
using NKWebKit::WtfAbi::StringImpl;

template<typename T>
T& Checked(T* ptr) {
    if (!ptr) throw std::invalid_argument("null WTF JSON object");
    return *ptr;
}

bool IsWebKit610() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
}

char HexDigit(unsigned nibble) {
    return "0123456789ABCDEF"[nibble & 0xF];
}

void EscapeString(StringBuilder& builder, const StringImpl* string) {
    if (!string) return;
    const bool is8Bit = string->hashAndFlags & 4;
    for (unsigned i = 0; i < string->length; ++i) {
        const char16_t codeUnit = is8Bit ? static_cast<const unsigned char*>(string->data)[i] : static_cast<const char16_t*>(string->data)[i];
        switch (codeUnit) {
        case '\b':
            NKWebKit::WtfAbi::AppendCString(builder, "\\b");
            continue;
        case '\f':
            NKWebKit::WtfAbi::AppendCString(builder, "\\f");
            continue;
        case '\n':
            NKWebKit::WtfAbi::AppendCString(builder, "\\n");
            continue;
        case '\r':
            NKWebKit::WtfAbi::AppendCString(builder, "\\r");
            continue;
        case '\t':
            NKWebKit::WtfAbi::AppendCString(builder, "\\t");
            continue;
        case '\\':
            NKWebKit::WtfAbi::AppendCString(builder, "\\\\");
            continue;
        case '"':
            NKWebKit::WtfAbi::AppendCString(builder, "\\\"");
            continue;
        }
        if (codeUnit >= 32 && codeUnit < 127 && codeUnit != '<' && codeUnit != '>') {
            NKWebKit::WtfAbi::AppendCharacter(builder, static_cast<unsigned char>(codeUnit));
            continue;
        }
        const char escaped[] = {'\\', 'u', HexDigit(codeUnit >> 12), HexDigit(codeUnit >> 8), HexDigit(codeUnit >> 4), HexDigit(codeUnit), 0};
        NKWebKit::WtfAbi::AppendCString(builder, escaped);
    }
}

void APS5_VABI ValueWriteJSON(const Value* self, StringBuilder& guestOutput) {
    const auto& value = Checked(self);
    StringBuilderScope scope(guestOutput);
    auto& output = scope.builder;
    switch (value.valueType) {
    case ValueType::Null:
        NKWebKit::WtfAbi::AppendCString(output, "null");
        return;
    case ValueType::Boolean:
        NKWebKit::WtfAbi::AppendCString(output, value.data.boolean ? "true" : "false");
        return;
    case ValueType::Double:
    case ValueType::Integer:
        if (!std::isfinite(value.data.number)) {
            NKWebKit::WtfAbi::AppendCString(output, "null");
            return;
        }
        NKWebKit::WtfAbi::AppendCString(output, NKWebKit::WtfAbi::NumberToString(value.data.number).c_str());
        return;
    case ValueType::String:
        NKWebKit::JsonAbi::AppendDoubleQuotedString_nid_no_patch(output, value.data.string);
        return;
    case ValueType::Object:
    case ValueType::Array:
        throw std::invalid_argument("JSON composite value requires its derived writeJSON implementation");
    }
    throw std::invalid_argument("unknown WTF JSON value type");
}

void APS5_VABI ArrayWriteJSON(const Value* self, StringBuilder& output) {
    const auto& array = static_cast<const ArrayBase&>(Checked(self));
    if (array.elements.size > array.elements.capacity || (array.elements.size && !array.elements.buffer))
        throw std::invalid_argument("invalid WTF JSON array storage");

    NKWebKit::WtfAbi::AppendCharacter(StringBuilderScope(output).builder, '[');
    for (unsigned i = 0; i < array.elements.size; ++i) {
        if (i) NKWebKit::WtfAbi::AppendCharacter(StringBuilderScope(output).builder, ',');
        const auto* value = array.elements.buffer[i].ptr;
        if (!value || !value->vptr.HasWriteJSON())
            throw std::invalid_argument("invalid WTF JSON array value");
        value->vptr->writeJSON(value, output);
    }
    NKWebKit::WtfAbi::AppendCharacter(StringBuilderScope(output).builder, ']');
}

struct OwnedStringBuilder {
    OwnedStringBuilder() = default;
    OwnedStringBuilder(const OwnedStringBuilder&) = delete;
    OwnedStringBuilder& operator=(const OwnedStringBuilder&) = delete;
    ~OwnedStringBuilder() { NKWebKit::WtfAbi::Clear(builder); }

    StringBuilder builder{};
};

struct OwnedLegacyStringBuilder : LegacyStringBuilder {
    OwnedLegacyStringBuilder() : LegacyStringBuilder{} { shouldCrashOnOverflow = true; }
    OwnedLegacyStringBuilder(const OwnedLegacyStringBuilder&) = delete;
    OwnedLegacyStringBuilder& operator=(const OwnedLegacyStringBuilder&) = delete;
    ~OwnedLegacyStringBuilder() { NKWebKit::WtfAbi::Release(buffer); }

    StringBuilder& Guest() { return reinterpret_cast<StringBuilder&>(*this); }
};

String ToJSONString610(const Value& value) {
    OwnedLegacyStringBuilder result;
    NKWebKit::WtfAbi::ReserveCapacity(StringBuilderScope(result.Guest()).builder, 512);
    value.vptr->writeJSON(&value, result.Guest());
    return NKWebKit::WtfAbi::ToString(StringBuilderScope(result.Guest()).builder);
}

RefPtr<Object> APS5_VABI ValueAsObject(Value* self) {
    Checked(self);
    return RefPtr<Object>(nullptr);
}

RefPtr<const Object> APS5_VABI ValueAsObjectConst(const Value* self) {
    Checked(self);
    return RefPtr<const Object>(nullptr);
}

RefPtr<Array> APS5_VABI ValueAsArray(Value* self) {
    Checked(self);
    return RefPtr<Array>(nullptr);
}

RefPtr<Array> APS5_VABI ArrayBaseAsArray(Value* self) {
    return RefPtr<Array>::Share(static_cast<Array*>(static_cast<ArrayBase*>(&Checked(self))));
}

bool APS5_VABI ValueAsObject610(Value* self, RefPtr<Object>&) {
    Checked(self);
    return false;
}

bool APS5_VABI ValueAsArray610(Value* self, RefPtr<Array>&) {
    Checked(self);
    return false;
}

bool APS5_VABI ArrayBaseAsArray610(Value* self, RefPtr<Array>& output) {
    output = ArrayBaseAsArray(self);
    return true;
}

extern const ValueVtables ValueVtableInstance;
extern const ValueVtables ArrayVtableInstance;

void APS5_VABI ArrayVtableD1(Value* self) {
    _ZN3WTF8JSONImpl9ArrayBaseD1Ev(static_cast<ArrayBase*>(self));
}

void APS5_VABI ArrayVtableD0(Value* self) {
    _ZN3WTF8JSONImpl9ArrayBaseD0Ev(static_cast<ArrayBase*>(self));
}

std::size_t APS5_VABI ArrayVtableMemoryCost(const Value* self) {
    return _ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv(static_cast<const ArrayBase*>(self));
}

const ValueVtables ValueVtableInstance = {
    {0, nullptr, {&_ZN3WTF8JSONImpl5ValueD1Ev, &_ZN3WTF8JSONImpl5ValueD0Ev, &ValueAsObject610, &ValueAsArray610, &ValueWriteJSON, &_ZNK3WTF8JSONImpl5Value10memoryCostEv}},
    {0, nullptr, {&_ZN3WTF8JSONImpl5ValueD1Ev, &_ZN3WTF8JSONImpl5ValueD0Ev, &ValueAsObject, &ValueAsObjectConst, &ValueAsArray, &ValueWriteJSON, &_ZNK3WTF8JSONImpl5Value10memoryCostEv}},
};

const ValueVtables ArrayVtableInstance = {
    {0, nullptr, {&ArrayVtableD1, &ArrayVtableD0, &ValueAsObject610, &ArrayBaseAsArray610, &ArrayWriteJSON, &ArrayVtableMemoryCost}},
    {0, nullptr, {&ArrayVtableD1, &ArrayVtableD0, &ValueAsObject, &ValueAsObjectConst, &ArrayBaseAsArray, &ArrayWriteJSON, &ArrayVtableMemoryCost}},
};

void InitValue(Value* self, ValueType type) {
    auto& v = Checked(self);
    v.vptr = ValueVtableInstance.ForProgram();
    v.refCount = 1U;
    v.valueType = type;
    v.data.bits = 0ULL;
}

template<typename T>
void GrowVectorCapacity(Vector<T>& vec, unsigned minCapacity) {
    unsigned newCapacity = std::max(minCapacity, std::max(vec.capacity ? vec.capacity * 2U : 4U, 4U));
    auto* newBuffer = static_cast<T*>(_ZN3WTF10fastMallocEm(std::size_t(newCapacity) * sizeof(T)));
    if (vec.buffer) {
        std::memcpy(static_cast<void*>(newBuffer), static_cast<const void*>(vec.buffer), std::size_t(vec.size) * sizeof(T));
        _ZN3WTF8fastFreeEPv(vec.buffer);
    }
    vec.buffer = newBuffer;
    vec.capacity = newCapacity;
}

void AppendValueVector(Vector<Ref<Value>>& vec, Ref<Value>&& item) {
    if (vec.size == vec.capacity) {
        GrowVectorCapacity(vec, vec.size + 1U);
    }
    vec.buffer[vec.size].ptr = item.Leak();
    ++vec.size;
}

void DestroyValueVector(Vector<Ref<Value>>& vec) {
    for (unsigned i = 0U; i < vec.size; ++i) {
        Deref(vec.buffer[i].ptr);
    }
    if (vec.buffer) {
        _ZN3WTF8fastFreeEPv(vec.buffer);
        vec.buffer = nullptr;
    }
    vec.capacity = 0U;
    vec.size = 0U;
}

}  // namespace

ValueVtablePointer ValueVtables::ForProgram() const {
    if (IsWebKit610()) return ValueVtablePointer(&v610.dispatch);
    return ValueVtablePointer(&v613.dispatch);
}

RefPtr<Object> ValueVtablePointer::asObject(Value* self) const {
    if (!IsWebKit610()) return static_cast<const ValueVtable*>(table)->asObject(self);
    RefPtr<Object> object;
    if (!static_cast<const ValueVtable610*>(table)->asObject(self, object)) return RefPtr<Object>();
    return object;
}

RefPtr<Array> ValueVtablePointer::asArray(Value* self) const {
    if (!IsWebKit610()) return static_cast<const ValueVtable*>(table)->asArray(self);
    RefPtr<Array> array;
    if (!static_cast<const ValueVtable610*>(table)->asArray(self, array)) return RefPtr<Array>();
    return array;
}

bool ValueVtablePointer::HasWriteJSON() const {
    if (!table) return false;
    return IsWebKit610() ? static_cast<const ValueVtable610*>(table)->writeJSON : static_cast<const ValueVtable*>(table)->writeJSON;
}

void ValueVtablePointer::writeJSON(const Value* self, StringBuilder& output) const {
    if (IsWebKit610()) static_cast<const ValueVtable610*>(table)->writeJSON(self, output);
    else static_cast<const ValueVtable*>(table)->writeJSON(self, output);
}

std::size_t ValueVtablePointer::memoryCost(const Value* self) const {
    if (IsWebKit610()) return static_cast<const ValueVtable610*>(table)->memoryCost(self);
    return static_cast<const ValueVtable*>(table)->memoryCost(self);
}

void NKWebKit::JsonAbi::AppendDoubleQuotedString_nid_no_patch(StringBuilder& builder, const StringImpl* string) {
    if (string && string->length && !string->data) throw std::invalid_argument("invalid WTF string storage");
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) {
        auto* shared = const_cast<StringImpl*>(string);
        if (shared) shared->refCount += 2U;
        NKWebKit::WtfAbi::AppendQuotedJSONString(builder, String(shared));
        return;
    }
    NKWebKit::WtfAbi::AppendCharacter(builder, '"');
    EscapeString(builder, string);
    NKWebKit::WtfAbi::AppendCharacter(builder, '"');
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC1Ev(Value* self) {
    InitValue(self, ValueType::Null);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC2Ev(Value* self) {
    _ZN3WTF8JSONImpl5ValueC1Ev(self);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC1ENS1_4TypeE(Value* self, ValueType type) {
    InitValue(self, type);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC2ENS1_4TypeE(Value* self, ValueType type) {
    _ZN3WTF8JSONImpl5ValueC1ENS1_4TypeE(self, type);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC1Eb(Value* self, bool value) {
    InitValue(self, ValueType::Boolean);
    Checked(self).data.boolean = value;
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC2Eb(Value* self, bool value) {
    _ZN3WTF8JSONImpl5ValueC1Eb(self, value);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC1Ei(Value* self, int value) {
    InitValue(self, ValueType::Integer);
    Checked(self).data.number = static_cast<double>(value);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC2Ei(Value* self, int value) {
    _ZN3WTF8JSONImpl5ValueC1Ei(self, value);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC1Ed(Value* self, double value) {
    InitValue(self, ValueType::Double);
    Checked(self).data.number = value;
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC2Ed(Value* self, double value) {
    _ZN3WTF8JSONImpl5ValueC1Ed(self, value);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC1ERKNS_6StringE(Value* self, const String& value) {
    InitValue(self, ValueType::String);
    Checked(self).data.string = value.impl;
    if (value.impl) value.impl->refCount += 2U;
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueC2ERKNS_6StringE(Value* self, const String& value) {
    _ZN3WTF8JSONImpl5ValueC1ERKNS_6StringE(self, value);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueD2Ev(Value* self) {
    auto& v = Checked(self);
    v.vptr = ValueVtableInstance.ForProgram();
    if (v.valueType == ValueType::String && v.data.string) {
        NKWebKit::WtfAbi::Release(v.data.string);
        v.data.string = nullptr;
    }
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueD1Ev(Value* self) {
    _ZN3WTF8JSONImpl5ValueD2Ev(self);
}

void APS5_VABI _ZN3WTF8JSONImpl5ValueD0Ev(Value* self) {
    _ZN3WTF8JSONImpl5ValueD1Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

Ref<Value> APS5_VABI _ZN3WTF8JSONImpl5Value4nullEv() {
    auto* self = static_cast<Value*>(_ZN3WTF10fastMallocEm(sizeof(Value)));
    _ZN3WTF8JSONImpl5ValueC1Ev(self);
    return Ref<Value>::Adopt(self);
}

Ref<Value> APS5_VABI _ZN3WTF8JSONImpl5Value6createEb(bool value) {
    auto* self = static_cast<Value*>(_ZN3WTF10fastMallocEm(sizeof(Value)));
    _ZN3WTF8JSONImpl5ValueC1Eb(self, value);
    return Ref<Value>::Adopt(self);
}

Ref<Value> APS5_VABI _ZN3WTF8JSONImpl5Value6createEi(int value) {
    auto* self = static_cast<Value*>(_ZN3WTF10fastMallocEm(sizeof(Value)));
    _ZN3WTF8JSONImpl5ValueC1Ei(self, value);
    return Ref<Value>::Adopt(self);
}

Ref<Value> APS5_VABI _ZN3WTF8JSONImpl5Value6createEd(double value) {
    auto* self = static_cast<Value*>(_ZN3WTF10fastMallocEm(sizeof(Value)));
    _ZN3WTF8JSONImpl5ValueC1Ed(self, value);
    return Ref<Value>::Adopt(self);
}

Ref<Value> APS5_VABI _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(const String& value) {
    auto* self = static_cast<Value*>(_ZN3WTF10fastMallocEm(sizeof(Value)));
    _ZN3WTF8JSONImpl5ValueC1ERKNS_6StringE(self, value);
    return Ref<Value>::Adopt(self);
}

ValueType APS5_VABI _ZNK3WTF8JSONImpl5Value4typeEv(const Value* self) {
    return Checked(self).valueType;
}

bool APS5_VABI _ZNK3WTF8JSONImpl5Value6isNullEv(const Value* self) {
    return Checked(self).valueType == ValueType::Null;
}

bool APS5_VABI _ZNK3WTF8JSONImpl5Value8asDoubleERd(const Value* self, double& output) {
    const auto& v = Checked(self);
    if (v.valueType != ValueType::Double && v.valueType != ValueType::Integer) return false;
    output = v.data.number;
    return true;
}

bool APS5_VABI _ZNK3WTF8JSONImpl5Value9asIntegerERi(const Value* self, int& output) {
    const auto& v = Checked(self);
    if (v.valueType != ValueType::Double && v.valueType != ValueType::Integer) return false;
    output = static_cast<int>(v.data.number);
    return true;
}

std::size_t APS5_VABI _ZNK3WTF8JSONImpl5Value10memoryCostEv(const Value* self) {
    const auto& v = Checked(self);
    std::size_t cost = sizeof(self);
    if (v.valueType == ValueType::String && v.data.string) {
        cost += _ZNK3WTF10StringImpl11sizeInBytesEv(v.data.string);
    }
    return cost;
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBaseC1Ev(ArrayBase* self) {
    auto& arr = Checked(self);
    _ZN3WTF8JSONImpl5ValueC2ENS1_4TypeE(&arr, ValueType::Array);
    arr.vptr = ArrayVtableInstance.ForProgram();
    arr.elements.buffer = nullptr;
    arr.elements.capacity = 0U;
    arr.elements.size = 0U;
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBaseC2Ev(ArrayBase* self) {
    _ZN3WTF8JSONImpl9ArrayBaseC1Ev(self);
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBaseD1Ev(ArrayBase* self) {
    auto& arr = Checked(self);
    arr.vptr = ArrayVtableInstance.ForProgram();
    DestroyValueVector(arr.elements);
    _ZN3WTF8JSONImpl5ValueD2Ev(&arr);
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBaseD0Ev(ArrayBase* self) {
    _ZN3WTF8JSONImpl9ArrayBaseD1Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

Ref<Array> APS5_VABI _ZN3WTF8JSONImpl5Array6createEv() {
    auto* self = static_cast<Array*>(_ZN3WTF10fastMallocEm(sizeof(Array)));
    _ZN3WTF8JSONImpl9ArrayBaseC1Ev(self);
    return Ref<Array>::Adopt(self);
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(ArrayBase* self, bool value) {
    AppendValueVector(Checked(self).elements, _ZN3WTF8JSONImpl5Value6createEb(value));
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(ArrayBase* self, int value) {
    AppendValueVector(Checked(self).elements, _ZN3WTF8JSONImpl5Value6createEi(value));
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBase10pushDoubleEd(ArrayBase* self, double value) {
    AppendValueVector(Checked(self).elements, _ZN3WTF8JSONImpl5Value6createEd(value));
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBase10pushStringERKNS_6StringE(ArrayBase* self, const String& value) {
    AppendValueVector(Checked(self).elements, _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(value));
}

Ref<Value>* APS5_VABI _ZN3WTF8JSONImpl9ArrayBase5beginEv(ArrayBase* self) {
    return Checked(self).elements.buffer;
}

const Ref<Value>* APS5_VABI _ZNK3WTF8JSONImpl9ArrayBase5beginEv(const ArrayBase* self) {
    return Checked(self).elements.buffer;
}

Ref<Value>* APS5_VABI _ZN3WTF8JSONImpl9ArrayBase3endEv(ArrayBase* self) {
    auto& arr = Checked(self);
    return arr.elements.buffer ? arr.elements.buffer + arr.elements.size : nullptr;
}

Ref<Value> APS5_VABI _ZNK3WTF8JSONImpl9ArrayBase3getEm(const ArrayBase* self, std::size_t index) {
    const auto& arr = Checked(self);
    if (index >= arr.elements.size) throw std::out_of_range("WTF JSON Array index");
    return Ref<Value>::Share(arr.elements.buffer[index].Get());
}

std::size_t APS5_VABI _ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv(const ArrayBase* self) {
    const auto& arr = Checked(self);
    std::size_t cost = _ZNK3WTF8JSONImpl5Value10memoryCostEv(&arr);
    for (unsigned i = 0U; i < arr.elements.size; ++i) {
        const Value* elem = arr.elements.buffer[i].Get();
        if (elem) cost += elem->vptr->memoryCost(elem);
    }
    return cost;
}

String APS5_VABI _ZNK3WTF8JSONImpl5Value12toJSONStringEv(const Value* self) {
    const auto& value = Checked(self);
    if (!value.vptr.HasWriteJSON()) throw std::invalid_argument("invalid WTF JSON value");
    if (IsWebKit610()) return ToJSONString610(value);
    OwnedStringBuilder result;
    NKWebKit::WtfAbi::ReserveCapacity(result.builder, 512);
    value.vptr->writeJSON(&value, result.builder);
    return NKWebKit::WtfAbi::ToString(result.builder);
}

void APS5_VABI _ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE(const Value* self, StringBuilder* output) {
    ValueWriteJSON(self, Checked(output));
}

void APS5_VABI _ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE(const ArrayBase* self, StringBuilder* output) {
    ArrayWriteJSON(self, Checked(output));
}
