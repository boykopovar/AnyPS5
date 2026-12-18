/*
 * Copyright (C) 2012-2019 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/WTF/wtf/MediaTime.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::ObjectBase;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::StringValuePair;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::Vector;
using NKWebKit::WtfAbi::String;
using WTF::MediaTime;

static_assert(sizeof(MediaTime) == 16);
static_assert(alignof(MediaTime) == 8);
static_assert(offsetof(MediaTime, m_timeValue) == 0);
static_assert(offsetof(MediaTime, m_timeScale) == 8);
static_assert(offsetof(MediaTime, m_timeFlags) == 12);
static_assert(sizeof(ObjectBase) == 48);
static_assert(sizeof(Vector<String>) == 16);
static_assert(sizeof(StringValuePair) == 16);

constexpr unsigned MinimumTableSize = 8;
constexpr std::size_t MetadataSize = 4 * sizeof(unsigned);
constexpr int TableSizeOffset = -1;
constexpr int TableSizeMaskOffset = -2;
constexpr int KeyCountOffset = -3;
constexpr int DeletedCountOffset = -4;
constexpr unsigned HashFlagCount = 8;

MediaTime LoadMediaTime(const MediaTime* self, const char* func) {
    if (!self) throw std::invalid_argument("null WTF::MediaTime");
    MediaTime time;
    if (!GuestCopyIn_nid_no_patch(&time, self, offsetof(MediaTime, m_timeFlags) + sizeof(std::uint8_t)))
        NotImplementedAt_nid_no_patch(func, __FILE__, __LINE__);
    return time;
}

bool HasFlag(const MediaTime& time, unsigned flag) {
    return (time.m_timeFlags & flag) != 0;
}

String MakeString(std::string_view text) {
    void* characters = nullptr;
    String result(NKWebKit::WtfAbi::CreateUninitialized(static_cast<unsigned>(text.size()), true, characters));
    if (!text.empty()) std::memcpy(characters, text.data(), text.size());
    return result;
}

unsigned* Metadata(StringValuePair* table) {
    return reinterpret_cast<unsigned*>(table);
}

unsigned KeyHash(const NKWebKit::WtfAbi::StringImpl* key) {
    unsigned hash = key->hashAndFlags >> HashFlagCount;
    return hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(key);
}

void EnsureTable(ObjectBase& object) {
    if (object.map.table) return;
    auto* storage = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(MetadataSize + std::size_t(MinimumTableSize) * sizeof(StringValuePair)));
    auto* table = reinterpret_cast<StringValuePair*>(storage + MetadataSize);
    Metadata(table)[TableSizeOffset] = MinimumTableSize;
    Metadata(table)[TableSizeMaskOffset] = MinimumTableSize - 1U;
    Metadata(table)[KeyCountOffset] = 0U;
    Metadata(table)[DeletedCountOffset] = 0U;
    object.map.table = table;
}

void SetValue(ObjectBase& object, std::string_view name, Ref<Value> value) {
    EnsureTable(object);
    String key = MakeString(name);
    StringValuePair* table = object.map.table;
    unsigned mask = Metadata(table)[TableSizeMaskOffset];
    unsigned i = KeyHash(key.impl) & mask;
    unsigned probe = 0;
    while (table[i].key.impl) {
        ++probe;
        i = (i + probe) & mask;
    }
    key.impl->refCount += 2U;
    table[i].key.impl = key.impl;
    table[i].value.ptr = value.Leak();
    Metadata(table)[KeyCountOffset] += 1U;

    if (!object.order.buffer) {
        object.order.buffer = static_cast<String*>(_ZN3WTF10fastMallocEm(std::size_t(MinimumTableSize) * sizeof(String)));
        object.order.capacity = MinimumTableSize;
    }
    key.impl->refCount += 2U;
    object.order.buffer[object.order.size++].impl = key.impl;
}

void SetBoolean(ObjectBase& object, std::string_view name, bool value) {
    SetValue(object, name, _ZN3WTF8JSONImpl5Value6createEb(value));
}

void SetDouble(ObjectBase& object, std::string_view name, double value) {
    SetValue(object, name, _ZN3WTF8JSONImpl5Value6createEd(value));
}

void SetInteger(ObjectBase& object, std::string_view name, int value) {
    SetValue(object, name, _ZN3WTF8JSONImpl5Value6createEi(value));
}

void SetString(ObjectBase& object, std::string_view name, std::string_view value) {
    SetValue(object, name, _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(MakeString(value)));
}

std::string JSONNumber(double value) {
    return std::isfinite(value) ? NKWebKit::WtfAbi::NumberToString(value) : "null";
}

std::string SerializeMediaTime(const MediaTime& time) {
    if (HasFlag(time, MediaTime::DoubleValue)) {
        return "{\"value\":" + JSONNumber(_ZNK3WTF9MediaTime8toDoubleEv(&time)) + "}";
    }
    std::string object = "{";
    if (!HasFlag(time, MediaTime::Valid))
        object += "\"invalid\":true,";
    else if (HasFlag(time, MediaTime::Indefinite))
        object += "\"value\":\"NaN\",";
    else if (HasFlag(time, MediaTime::PositiveInfinite))
        object += "\"value\":\"POSITIVE_INFINITY\",";
    else if (HasFlag(time, MediaTime::NegativeInfinite))
        object += "\"value\":\"NEGATIVE_INFINITY\",";
    else
        object += "\"value\":" + JSONNumber(_ZNK3WTF9MediaTime8toDoubleEv(&time)) + ",";
    object += "\"numerator\":" + JSONNumber(static_cast<double>(time.m_timeValue));
    object += ",\"denominator\":" + JSONNumber(static_cast<int>(time.m_timeScale));
    object += ",\"flags\":" + JSONNumber(time.m_timeFlags);
    return object + "}";
}

} // namespace

extern "C" {

Ref<Object> APS5_VABI _ZNK3WTF9MediaTime12toJSONObjectEv(const MediaTime* self) {
    const MediaTime time = LoadMediaTime(self, __func__);
    Ref<Object> object = _ZN3WTF8JSONImpl6Object6createEv();

    if (HasFlag(time, MediaTime::DoubleValue)) {
        SetDouble(*object, "value", _ZNK3WTF9MediaTime8toDoubleEv(&time));
        return object;
    }

    if (!HasFlag(time, MediaTime::Valid))
        SetBoolean(*object, "invalid", true);
    else if (HasFlag(time, MediaTime::Indefinite))
        SetString(*object, "value", "NaN");
    else if (HasFlag(time, MediaTime::PositiveInfinite))
        SetString(*object, "value", "POSITIVE_INFINITY");
    else if (HasFlag(time, MediaTime::NegativeInfinite))
        SetString(*object, "value", "NEGATIVE_INFINITY");
    else
        SetDouble(*object, "value", _ZNK3WTF9MediaTime8toDoubleEv(&time));

    SetDouble(*object, "numerator", static_cast<double>(time.m_timeValue));
    SetInteger(*object, "denominator", static_cast<int>(time.m_timeScale));
    SetInteger(*object, "flags", static_cast<int>(time.m_timeFlags));

    return object;
}

String APS5_VABI _ZNK3WTF9MediaTime12toJSONStringEv(const MediaTime* self) {
    return MakeString(SerializeMediaTime(LoadMediaTime(self, __func__)));
}

}
