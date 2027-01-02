// Derived from Source/WTF/wtf/JSONValues.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

// Derived from Source/WTF/wtf/HashTable.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/HashTable.h
/*
 * Copyright (C) 2005-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2008 David Levin <levin@chromium.org>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfStringBuilderScope.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::Deref;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::ObjectBase;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::StringBuilder;
using NKWebKit::JsonAbi::StringValueMap;
using NKWebKit::JsonAbi::StringValuePair;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::JsonAbi::ValueVtables;
using NKWebKit::JsonAbi::Vector;
using NKWebKit::WtfAbi::ProgramProbe;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilderScope;
using NKWebKit::WtfAbi::StringImpl;

static_assert(sizeof(Vector<String>) == 16);
static_assert(offsetof(Vector<String>, buffer) == 0);
static_assert(offsetof(Vector<String>, capacity) == 8);
static_assert(offsetof(Vector<String>, size) == 12);

constexpr std::size_t MetadataSize = 4 * sizeof(unsigned);
constexpr unsigned MinimumTableSize = 8;
constexpr unsigned MinLoad = 6;
constexpr int TableSizeOffset = -1;
constexpr int TableSizeMaskOffset = -2;
constexpr int KeyCountOffset = -3;
constexpr int DeletedCountOffset = -4;
constexpr unsigned HashFlagCount = 8;
constexpr unsigned Is8BitFlag = 1U << 2;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    if (!source) throw std::invalid_argument("null WTF JSON object");
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    if (!destination) throw std::invalid_argument("null WTF JSON object");
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

template<typename T>
T& Checked(T* ptr) {
    if (!ptr) throw std::invalid_argument("null WTF JSON object");
    return *ptr;
}

StringImpl* DeletedKey() {
    return reinterpret_cast<StringImpl*>(~std::uintptr_t(0));
}

unsigned* Metadata(StringValuePair* table) {
    return reinterpret_cast<unsigned*>(table);
}

bool IsEmptyKey(const StringImpl* key) {
    return !key;
}

bool IsDeletedKey(const StringImpl* key) {
    return key == DeletedKey();
}

unsigned KeyHash(const StringImpl* key, const char* caller) {
    const unsigned hash = ReadGuest(&key->hashAndFlags, caller) >> HashFlagCount;
    return hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(key);
}

std::size_t KeySizeInBytes(const StringImpl* key, const char* caller) {
    const StringImpl local = ReadGuest(key, caller);
    return std::size_t(local.length) * (local.hashAndFlags & Is8BitFlag ? 1U : 2U);
}

StringValuePair* Find(const StringValueMap& map, StringImpl* keyImpl, const char* caller) {
    StringValuePair* table = map.table;
    if (!table) return nullptr;
    if (!keyImpl) throw std::invalid_argument("null WTF JSON object key");
    unsigned sizeMask = ReadGuest(Metadata(table) + TableSizeMaskOffset, caller);
    unsigned hash = KeyHash(keyImpl, caller);
    unsigned i = hash & sizeMask;
    ProgramProbe probe(hash);
    while (true) {
        StringValuePair* entry = table + i;
        StringImpl* entryKey = ReadGuest(&entry->key.impl, caller);
        if (IsEmptyKey(entryKey)) return nullptr;
        if (!IsDeletedKey(entryKey) && _ZN3WTF5equalEPKNS_10StringImplES2_(entryKey, keyImpl)) return entry;
        i = (i + probe.Next()) & sizeMask;
    }
}

void Rehash(StringValueMap& map, unsigned newTableSize, const char* caller) {
    StringValuePair* oldTable = map.table;
    unsigned oldTableSize = ReadGuest(Metadata(oldTable) + TableSizeOffset, caller);
    unsigned keyCount = ReadGuest(Metadata(oldTable) + KeyCountOffset, caller);
    auto* storage = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(MetadataSize + std::size_t(newTableSize) * sizeof(StringValuePair)));
    auto* table = reinterpret_cast<StringValuePair*>(storage + MetadataSize);
    Metadata(table)[TableSizeOffset] = newTableSize;
    Metadata(table)[TableSizeMaskOffset] = newTableSize - 1U;
    Metadata(table)[DeletedCountOffset] = 0U;
    Metadata(table)[KeyCountOffset] = keyCount;
    unsigned sizeMask = newTableSize - 1U;
    for (unsigned j = 0U; j < oldTableSize; ++j) {
        StringValuePair* oldEntry = oldTable + j;
        StringImpl* oldKey = ReadGuest(&oldEntry->key.impl, caller);
        if (IsEmptyKey(oldKey) || IsDeletedKey(oldKey)) continue;
        Value* oldValue = ReadGuest(&oldEntry->value.ptr, caller);
        unsigned hash = KeyHash(oldKey, caller);
        unsigned i = hash & sizeMask;
        ProgramProbe probe(hash);
        while (!IsEmptyKey(table[i].key.impl)) i = (i + probe.Next()) & sizeMask;
        table[i].key.impl = oldKey;
        table[i].value.ptr = oldValue;
        StringImpl* const nullKey = nullptr;
        Value* const nullValue = nullptr;
        WriteGuest(&oldEntry->key.impl, nullKey, caller);
        WriteGuest(&oldEntry->value.ptr, nullValue, caller);
    }
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(oldTable) - MetadataSize);
    map.table = table;
}

void RemoveFromMap(StringValueMap& map, StringImpl* nameImpl, const char* caller) {
    StringValuePair* entry = Find(map, nameImpl, caller);
    if (!entry) return;
    StringImpl* key = ReadGuest(&entry->key.impl, caller);
    Value* value = ReadGuest(&entry->value.ptr, caller);
    StringImpl* const deleted = DeletedKey();
    Value* const nullValue = nullptr;
    WriteGuest(&entry->key.impl, deleted, caller);
    WriteGuest(&entry->value.ptr, nullValue, caller);
    NKWebKit::WtfAbi::Release(key);
    Deref(value);
    unsigned* metadata = Metadata(map.table);
    const unsigned deletedCount = ReadGuest(metadata + DeletedCountOffset, caller) + 1U;
    const unsigned keyCount = ReadGuest(metadata + KeyCountOffset, caller) - 1U;
    WriteGuest(metadata + DeletedCountOffset, deletedCount, caller);
    WriteGuest(metadata + KeyCountOffset, keyCount, caller);
    unsigned tableSize = ReadGuest(metadata + TableSizeOffset, caller);
    if (keyCount * MinLoad < tableSize && tableSize > MinimumTableSize) Rehash(map, tableSize / 2U, caller);
}

void RemoveFirstFromOrder(Vector<String>& order, StringImpl* nameImpl, const char* caller) {
    for (unsigned i = 0U; i < order.size; ++i) {
        StringImpl* current = ReadGuest(&order.buffer[i].impl, caller);
        if (!_ZN3WTF5equalEPKNS_10StringImplES2_(current, nameImpl)) continue;
        for (unsigned j = i; j + 1U < order.size; ++j) {
            StringImpl* next = ReadGuest(&order.buffer[j + 1U].impl, caller);
            WriteGuest(&order.buffer[j].impl, next, caller);
        }
        --order.size;
        StringImpl* const nullKey = nullptr;
        WriteGuest(&order.buffer[order.size].impl, nullKey, caller);
        NKWebKit::WtfAbi::Release(current);
        return;
    }
}

void DestroyOrder(Vector<String>& order, const char* caller) {
    for (unsigned i = 0U; i < order.size; ++i) {
        StringImpl* key = ReadGuest(&order.buffer[i].impl, caller);
        StringImpl* const nullKey = nullptr;
        WriteGuest(&order.buffer[i].impl, nullKey, caller);
        NKWebKit::WtfAbi::Release(key);
    }
    if (order.buffer) _ZN3WTF8fastFreeEPv(order.buffer);
    order.buffer = nullptr;
    order.capacity = 0U;
    order.size = 0U;
}

void DestroyMap(StringValueMap& map, const char* caller) {
    StringValuePair* table = map.table;
    if (!table) return;
    unsigned tableSize = ReadGuest(Metadata(table) + TableSizeOffset, caller);
    for (unsigned i = 0U; i < tableSize; ++i) {
        StringValuePair* bucket = table + i;
        StringImpl* key = ReadGuest(&bucket->key.impl, caller);
        if (IsDeletedKey(key)) continue;
        Value* value = ReadGuest(&bucket->value.ptr, caller);
        StringImpl* const nullKey = nullptr;
        Value* const nullValue = nullptr;
        WriteGuest(&bucket->value.ptr, nullValue, caller);
        WriteGuest(&bucket->key.impl, nullKey, caller);
        Deref(value);
        NKWebKit::WtfAbi::Release(key);
    }
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(table) - MetadataSize);
    map.table = nullptr;
}

extern const ValueVtables ObjectVtableInstance;

void APS5_VABI ObjectVtableD1(Value* self) {
    auto& object = static_cast<ObjectBase&>(Checked(self));
    const auto vptr = ObjectVtableInstance.ForProgram();
    WriteGuest(&object.vptr, vptr, __func__);
    Vector<String> order = ReadGuest(&object.order, __func__);
    DestroyOrder(order, __func__);
    WriteGuest(&object.order, order, __func__);
    StringValueMap map = ReadGuest(&object.map, __func__);
    DestroyMap(map, __func__);
    WriteGuest(&object.map, map, __func__);
    _ZN3WTF8JSONImpl5ValueD2Ev(&object);
}

void APS5_VABI ObjectVtableD0(Value* self) {
    ObjectVtableD1(self);
    _ZN3WTF8fastFreeEPv(self);
}

RefPtr<Object> APS5_VABI ObjectAsObject(Value* self) {
    return RefPtr<Object>::Share(static_cast<Object*>(static_cast<ObjectBase*>(&Checked(self))));
}

RefPtr<const Object> APS5_VABI ObjectAsObjectConst(const Value* self) {
    return RefPtr<const Object>::Share(static_cast<const Object*>(static_cast<const ObjectBase*>(&Checked(self))));
}

RefPtr<Array> APS5_VABI ObjectAsArray(Value* self) {
    Checked(self);
    return RefPtr<Array>(nullptr);
}

bool APS5_VABI ObjectAsObject610(Value* self, RefPtr<Object>& output) {
    output = ObjectAsObject(self);
    return true;
}

bool APS5_VABI ObjectAsArray610(Value* self, RefPtr<Array>&) {
    Checked(self);
    return false;
}

void APS5_VABI ObjectWriteJSON(const Value* self, StringBuilder& output) {
    const auto& object = static_cast<const ObjectBase&>(Checked(self));
    const Vector<String> order = ReadGuest(&object.order, __func__);
    const StringValueMap map = ReadGuest(&object.map, __func__);
    if (order.size > order.capacity || (order.size && !order.buffer))
        throw std::invalid_argument("invalid WTF JSON object storage");

    NKWebKit::WtfAbi::AppendCharacter(StringBuilderScope(output).builder, '{');
    for (unsigned i = 0U; i < order.size; ++i) {
        StringImpl* keyImpl = ReadGuest(&order.buffer[i].impl, __func__);
        const StringValuePair* entry = Find(map, keyImpl, __func__);
        if (!entry) throw std::invalid_argument("WTF JSON object key order names a missing key");
        StringImpl* entryKey = ReadGuest(&entry->key.impl, __func__);
        const Value* value = ReadGuest(&entry->value.ptr, __func__);
        if (!value)
            throw std::invalid_argument("invalid WTF JSON object value");
        const auto vptr = ReadGuest(&value->vptr, __func__);
        if (!vptr.HasWriteJSON())
            throw std::invalid_argument("invalid WTF JSON object value");
        {
            StringBuilderScope scope(output);
            if (i) NKWebKit::WtfAbi::AppendCharacter(scope.builder, ',');
            NKWebKit::JsonAbi::AppendDoubleQuotedString_nid_no_patch(scope.builder, entryKey);
            NKWebKit::WtfAbi::AppendCharacter(scope.builder, ':');
        }
        vptr->writeJSON(value, output);
    }
    NKWebKit::WtfAbi::AppendCharacter(StringBuilderScope(output).builder, '}');
}

std::size_t APS5_VABI ObjectVtableMemoryCost(const Value* self) {
    return _ZNK3WTF8JSONImpl10ObjectBase10memoryCostEv(static_cast<const ObjectBase*>(self));
}

const ValueVtables ObjectVtableInstance = {
    {0, nullptr, {&ObjectVtableD1, &ObjectVtableD0, &ObjectAsObject610, &ObjectAsArray610, &ObjectWriteJSON, &ObjectVtableMemoryCost}},
    {0, nullptr, {&ObjectVtableD1, &ObjectVtableD0, &ObjectAsObject, &ObjectAsObjectConst, &ObjectAsArray, &ObjectWriteJSON, &ObjectVtableMemoryCost}},
};

}  // namespace

Ref<Object> APS5_VABI _ZN3WTF8JSONImpl6Object6createEv() {
    auto* self = static_cast<Object*>(_ZN3WTF10fastMallocEm(sizeof(Object)));
    _ZN3WTF8JSONImpl5ValueC2ENS1_4TypeE(self, ValueType::Object);
    self->vptr = ObjectVtableInstance.ForProgram();
    self->map.table = nullptr;
    self->order.buffer = nullptr;
    self->order.capacity = 0U;
    self->order.size = 0U;
    return Ref<Object>::Adopt(self);
}

void APS5_VABI _ZN3WTF8JSONImpl10ObjectBase6removeERKNS_6StringE(ObjectBase* self, const String& name) {
    auto& object = Checked(self);
    StringImpl* nameImpl = ReadGuest(&name.impl, __func__);
    StringValueMap map = ReadGuest(&object.map, __func__);
    RemoveFromMap(map, nameImpl, __func__);
    WriteGuest(&object.map, map, __func__);
    Vector<String> order = ReadGuest(&object.order, __func__);
    RemoveFirstFromOrder(order, nameImpl, __func__);
    WriteGuest(&object.order, order, __func__);
}

bool APS5_VABI _ZNK3WTF8JSONImpl10ObjectBase9getStringERKNS_6StringERS2_(const ObjectBase* self, const String& name, String& output) {
    const auto& object = Checked(self);
    StringImpl* nameImpl = ReadGuest(&name.impl, __func__);
    const StringValueMap map = ReadGuest(&object.map, __func__);
    const StringValuePair* entry = Find(map, nameImpl, __func__);
    if (!entry) return false;
    const Value* valuePtr = ReadGuest(&entry->value.ptr, __func__);
    const Value value = ReadGuest(&Checked(valuePtr), __func__);
    if (value.valueType != ValueType::String || !value.data.string) return false;
    const unsigned refCount = ReadGuest(&value.data.string->refCount, __func__) + 2U;
    WriteGuest(&value.data.string->refCount, refCount, __func__);
    StringImpl* previous = ReadGuest(&output.impl, __func__);
    WriteGuest(&output.impl, value.data.string, __func__);
    NKWebKit::WtfAbi::Release(previous);
    return true;
}

std::size_t APS5_VABI _ZNK3WTF8JSONImpl10ObjectBase10memoryCostEv(const ObjectBase* self) {
    const auto& object = Checked(self);
    std::size_t cost = _ZNK3WTF8JSONImpl5Value10memoryCostEv(&object);
    StringValuePair* table = ReadGuest(&object.map.table, __func__);
    if (!table) return cost;
    unsigned tableSize = ReadGuest(Metadata(table) + TableSizeOffset, __func__);
    for (unsigned i = 0U; i < tableSize; ++i) {
        const StringValuePair* bucket = table + i;
        StringImpl* key = ReadGuest(&bucket->key.impl, __func__);
        if (IsEmptyKey(key) || IsDeletedKey(key)) continue;
        const Value* valuePtr = ReadGuest(&bucket->value.ptr, __func__);
        const Value value = ReadGuest(&Checked(valuePtr), __func__);
        cost += KeySizeInBytes(key, __func__) + value.vptr->memoryCost(valuePtr);
    }
    return cost;
}
