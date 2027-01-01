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
 *
 * Derived from Source/WTF/wtf/JSONValues.cpp and JSONValues.h@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/include/WtfJsonExports.hpp"

#include <cerrno>
#include <stdexcept>
#include <string>

namespace {

using Jsc::WtfAbi::JsonArrayBase;
using Jsc::WtfAbi::JsonType;
using Jsc::WtfAbi::JsonValue;
using Jsc::WtfAbi::String;
using Jsc::WtfAbi::StringImpl;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T> T ReadGuest(const T* source, const char* function) {
    if (!source) throw std::invalid_argument(std::string(function) + ": null WTF JSON argument");
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(function);
    return value;
}

template<typename T> void WriteGuest(T* destination, const T& value, const char* function) {
    if (!destination) throw std::invalid_argument(std::string(function) + ": null WTF JSON argument");
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(function);
}

void DerefValue(JsonValue* value, const char* function) {
    if (!value) return;
    JsonValue local = ReadGuest(value, function);
    if (local.refCount != 1) {
        --local.refCount;
        WriteGuest(&value->refCount, local.refCount, function);
        return;
    }
    if (!local.vtable)
        throw std::invalid_argument("WTF::JSONImpl::Value::deref: value without a deleting destructor");
    void* destructor = ReadGuest(local.vtable + Jsc::WtfAbi::JsonDeletingDestructorSlot, function);
    if (!destructor)
        throw std::invalid_argument("WTF::JSONImpl::Value::deref: value without a deleting destructor");
    reinterpret_cast<Jsc::WtfAbi::JsonDeletingDestructor>(destructor)(value);
}

void DestroyValueMembers(const JsonValue& value) {
    if (value.type == JsonType::String) Jsc::WtfAbi::DerefString(value.value.string);
}

}  // namespace

extern "C" {

bool APS5_VABI _ZN3WTF8JSONImpl5Value7asValueERNS_6RefPtrIS1_NS_13DumbPtrTraitsIS1_EEEE(JsonValue* self, JsonValue** output) {
    JsonValue value = ReadGuest(self, __func__);
    JsonValue* previous = ReadGuest(output, __func__);
    ++value.refCount;
    WriteGuest(&self->refCount, value.refCount, __func__);
    WriteGuest(output, self, __func__);
    DerefValue(previous, __func__);
    return true;
}

bool APS5_VABI _ZNK3WTF8JSONImpl5Value9asBooleanERb(const JsonValue* self, bool* output) {
    const JsonValue value = ReadGuest(self, __func__);
    if (!output) throw std::invalid_argument(std::string(__func__) + ": null WTF JSON argument");
    if (value.type != JsonType::Boolean) return false;
    WriteGuest(output, value.value.boolean, __func__);
    return true;
}

bool APS5_VABI _ZNK3WTF8JSONImpl5Value8asStringERNS_6StringE(const JsonValue* self, String* output) {
    const JsonValue value = ReadGuest(self, __func__);
    StringImpl* previous = ReadGuest(&output->impl, __func__);
    if (value.type != JsonType::String) return false;
    StringImpl* string = value.value.string ? Jsc::WtfAbi::RefString(*value.value.string) : nullptr;
    WriteGuest(&output->impl, string, __func__);
    Jsc::WtfAbi::DerefString(previous);
    return true;
}

unsigned APS5_VABI _ZNK3WTF8JSONImpl9ArrayBase6lengthEv(const JsonArrayBase* self) {
    return ReadGuest(self, __func__).size;
}

JsonValue* const* APS5_VABI _ZNK3WTF8JSONImpl9ArrayBase3endEv(const JsonArrayBase* self) {
    const JsonArrayBase array = ReadGuest(self, __func__);
    return array.buffer + array.size;
}

void APS5_VABI _ZN3WTF8JSONImpl9ArrayBaseD2Ev(JsonArrayBase* self) {
    const JsonArrayBase array = ReadGuest(self, __func__);
    for (unsigned i = 0; i < array.size; ++i) {
        JsonValue* element = ReadGuest(array.buffer + i, __func__);
        DerefValue(element, __func__);
    }
    Jsc::WtfAbi::FreeBlock(array.buffer);
    JsonValue** const nullBuffer = nullptr;
    const unsigned zero = 0;
    WriteGuest(&self->buffer, nullBuffer, __func__);
    WriteGuest(&self->capacity, zero, __func__);
    DestroyValueMembers(array.base);
}
}
