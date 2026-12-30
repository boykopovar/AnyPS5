// Derived from the following files of icu4c/source/common@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/schriter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uchriter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The notice of schriter.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   ******************************************************************************
//   * Copyright (C) 1998-2012, International Business Machines Corporation and
//   * others. All Rights Reserved.
//   ******************************************************************************
//
// The notice of uchriter.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   ******************************************************************************
//   * Copyright (C) 1998-2012, International Business Machines Corporation and
//   * others. All Rights Reserved.
//   ******************************************************************************
//
// The notice of unistr.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   ******************************************************************************
//   * Copyright (C) 1999-2016, International Business Machines Corporation and
//   * others. All Rights Reserved.
//   ******************************************************************************

#include "prx/libSceIcu/StringIteratorObjects.hpp"
#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/utf16.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr std::int32_t MaxCapacity = 0x7ffffff5;

template<typename Value>
Value Get(const Value* source, const char* function) {
    Value value;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

template<typename Value>
void Put(Value* destination, const Value& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

template<typename Function>
const void* Address(Function function) {
    return reinterpret_cast<const void*>(function);
}

std::int32_t LengthOf(const Icu::UnicodeString& string) {
    return string.stack.flags >= 0 ? string.stack.flags >> 5 : string.heap.length;
}

const char16_t* BufferOf(const Icu::UnicodeString* string, const char* function) {
    const auto object = Get(string, function);
    if ((object.stack.flags & 17) != 0) return nullptr;
    return (object.stack.flags & 2) != 0 ? string->stack.buffer : object.heap.array;
}

std::int8_t APS5_VABI EqualIterators(const Icu::StringCharacterIterator* self, const Icu::StringCharacterIterator* other) {
    if (self == other) return 1;
    const auto left = Get(self, __func__), right = Get(other, __func__);
    if (left.methods != right.methods || left.position != right.position || left.begin != right.begin || left.end != right.end) return 0;
    return _ZNK6icu_6813UnicodeStringeqERKS0__nid_postfix(&self->string, &other->string);
}

using IteratorMethods = std::array<const void*, 27>;

const void* const* MethodsFrom(const void* const* base, const char* function) {
    static const IteratorMethods methods = [&] {
        auto table = Get(reinterpret_cast<const IteratorMethods*>(base), function);
        table[0] = Address(&_ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix);
        table[1] = Address(&_ZN6icu_6823StringCharacterIteratorD0Ev_nid_postfix);
        table[2] = Address(&_ZNK6icu_6823StringCharacterIterator17getDynamicClassIDEv_nid_postfix);
        table[3] = Address(&EqualIterators);
        table[8] = Address(&_ZNK6icu_6823StringCharacterIterator5cloneEv_nid_postfix);
        table[26] = Address(&_ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix);
        return table;
    }();
    return methods.data();
}

void Construct(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, const char* function) {
    Put(&self->methods, MethodsFrom(Get(&self->methods, function), function), function);
    _ZN6icu_6813UnicodeStringC1ERKS0__nid_postfix(&self->string, text);
    Put(&self->text, BufferOf(&self->string, function), function);
}

const void* const* AppendableMethods() {
    static const std::array<const void*, 8> methods{
        Address(&_ZN6icu_6823UnicodeStringAppendableD1Ev_nid_postfix),
        Address(&_ZN6icu_6823UnicodeStringAppendableD0Ev_nid_postfix),
        Address(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix),
        Address(&_ZN6icu_6823UnicodeStringAppendable14appendCodeUnitEDs_nid_postfix),
        Address(&_ZN6icu_6823UnicodeStringAppendable15appendCodePointEi_nid_postfix),
        Address(&_ZN6icu_6823UnicodeStringAppendable12appendStringEPKDsi_nid_postfix),
        Address(&_ZN6icu_6823UnicodeStringAppendable21reserveAppendCapacityEi_nid_postfix),
        Address(&_ZN6icu_6823UnicodeStringAppendable15getAppendBufferEiiPDsiPi_nid_postfix)};
    return methods.data();
}

std::int8_t Append(Icu::UnicodeStringAppendable* self, const char16_t* text, std::int32_t length, const char* function) {
    return _ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(_ZN6icu_6813UnicodeString8doAppendEPKDsii_nid_postfix(Get(&self->string, function), text, 0, length));
}

}

extern "C" {

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(Icu::StringCharacterIterator* self) {
    _ZN6icu_6822UCharCharacterIteratorC2Ev_nid_postfix(self);
    Put(&self->methods, MethodsFrom(Get(&self->methods, __func__), __func__), __func__);
    _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(&self->string);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text) {
    const Icu::ConstChar16Ptr buffer{BufferOf(text, __func__)};
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEi_nid_postfix(self, &buffer, LengthOf(Get(text, __func__)));
    Construct(self, text, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEi_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t position) {
    const Icu::ConstChar16Ptr buffer{BufferOf(text, __func__)};
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEii_nid_postfix(self, &buffer, LengthOf(Get(text, __func__)), position);
    Construct(self, text, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t begin, std::int32_t end, std::int32_t position) {
    const Icu::ConstChar16Ptr buffer{BufferOf(text, __func__)};
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEiiii_nid_postfix(self, &buffer, LengthOf(Get(text, __func__)), begin, end, position);
    Construct(self, text, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKS0__nid_postfix(Icu::StringCharacterIterator* self, const Icu::StringCharacterIterator* other) {
    _ZN6icu_6822UCharCharacterIteratorC2ERKS0__nid_postfix(self, other);
    Construct(self, &other->string, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(Icu::StringCharacterIterator* self) {
    _ZN6icu_6813UnicodeStringD1Ev_nid_postfix(&self->string);
}

void APS5_VABI _ZN6icu_6823UnicodeStringAppendableC1ERKS0__nid_postfix(Icu::UnicodeStringAppendable* self, const Icu::UnicodeStringAppendable* other) {
    Put(self, Icu::UnicodeStringAppendable{AppendableMethods(), Get(&other->string, __func__)}, __func__);
}

void APS5_VABI _ZN6icu_6823UnicodeStringAppendableD1Ev_nid_postfix(Icu::UnicodeStringAppendable*) {}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2Ev_nid_postfix(Icu::StringCharacterIterator* self) {
    _ZN6icu_6822UCharCharacterIteratorC2Ev_nid_postfix(self);
    Put(&self->methods, MethodsFrom(Get(&self->methods, __func__), __func__), __func__);
    _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(&self->string);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text) {
    const Icu::ConstChar16Ptr buffer{BufferOf(text, __func__)};
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEi_nid_postfix(self, &buffer, LengthOf(Get(text, __func__)));
    Construct(self, text, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEi_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t position) {
    const Icu::ConstChar16Ptr buffer{BufferOf(text, __func__)};
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEii_nid_postfix(self, &buffer, LengthOf(Get(text, __func__)), position);
    Construct(self, text, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEiii_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t begin, std::int32_t end, std::int32_t position) {
    const Icu::ConstChar16Ptr buffer{BufferOf(text, __func__)};
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEiiii_nid_postfix(self, &buffer, LengthOf(Get(text, __func__)), begin, end, position);
    Construct(self, text, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKS0__nid_postfix(Icu::StringCharacterIterator* self, const Icu::StringCharacterIterator* other) {
    _ZN6icu_6822UCharCharacterIteratorC2ERKS0__nid_postfix(self, other);
    Construct(self, &other->string, __func__);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorD2Ev_nid_postfix(Icu::StringCharacterIterator* self) {
    _ZN6icu_6813UnicodeStringD1Ev_nid_postfix(&self->string);
}

void APS5_VABI _ZN6icu_6823UnicodeStringAppendableC2ERKS0__nid_postfix(Icu::UnicodeStringAppendable* self, const Icu::UnicodeStringAppendable* other) {
    Put(self, Icu::UnicodeStringAppendable{AppendableMethods(), Get(&other->string, __func__)}, __func__);
}

void APS5_VABI _ZN6icu_6823UnicodeStringAppendableD2Ev_nid_postfix(Icu::UnicodeStringAppendable*) {}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorD0Ev_nid_postfix(Icu::StringCharacterIterator* self) {
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, Icu::UnicodeString* result) {
    static_cast<void>(_ZN6icu_6813UnicodeStringaSERKS0__nid_postfix(result, &self->string));
}

void APS5_VABI _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text) {
    static_cast<void>(_ZN6icu_6813UnicodeStringaSERKS0__nid_postfix(&self->string, text));
    const Icu::ConstChar16Ptr buffer{BufferOf(&self->string, __func__)};
    _ZN6icu_6822UCharCharacterIterator7setTextENS_14ConstChar16PtrEi_nid_postfix(self, &buffer, LengthOf(Get(&self->string, __func__)));
}

const void* APS5_VABI _ZNK6icu_6823StringCharacterIterator17getDynamicClassIDEv_nid_postfix(const Icu::StringCharacterIterator*) {
    return _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix();
}

Icu::StringCharacterIterator* APS5_VABI _ZNK6icu_6823StringCharacterIterator5cloneEv_nid_postfix(const Icu::StringCharacterIterator* self) {
    auto* const memory = static_cast<Icu::StringCharacterIterator*>(_ZN6icu_687UMemorynwEm_nid_postfix(sizeof(Icu::StringCharacterIterator)));
    if (memory != nullptr) _ZN6icu_6823StringCharacterIteratorC1ERKS0__nid_postfix(memory, self);
    return memory;
}

void APS5_VABI _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, Icu::UnicodeString* result) {
    Icu::UnicodeString content;
    _ZN6icu_6813UnicodeStringC1EPKDsi_nid_postfix(&content, Get(&self->text, __func__), Get(&self->textLength, __func__));
    static_cast<void>(_ZN6icu_6813UnicodeStringaSEOS0__nid_postfix(result, &content));
}

void APS5_VABI _ZN6icu_6823UnicodeStringAppendableC2ERNS_13UnicodeStringE_nid_postfix(Icu::UnicodeStringAppendable* self, Icu::UnicodeString* string) {
    Put(self, Icu::UnicodeStringAppendable{AppendableMethods(), string}, __func__);
}

void APS5_VABI _ZN6icu_6823UnicodeStringAppendableD0Ev_nid_postfix(Icu::UnicodeStringAppendable* self) {
    uprv_free_nid_postfix(self);
}

std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable14appendCodeUnitEDs_nid_postfix(Icu::UnicodeStringAppendable* self, char16_t unit) {
    return Append(self, &unit, 1, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable15appendCodePointEi_nid_postfix(Icu::UnicodeStringAppendable* self, std::int32_t codePoint) {
    const auto point = static_cast<std::uint32_t>(codePoint);
    if (point > 0x10ffff) return 0;
    const std::array<char16_t, 2> units{static_cast<char16_t>(point <= 0xffff ? point : U16_LEAD(point)), static_cast<char16_t>(U16_TRAIL(point))};
    return Append(self, units.data(), point <= 0xffff ? 1 : 2, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable12appendStringEPKDsi_nid_postfix(Icu::UnicodeStringAppendable* self, const char16_t* text, std::int32_t length) {
    return Append(self, text, length, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable21reserveAppendCapacityEi_nid_postfix(Icu::UnicodeStringAppendable* self, std::int32_t capacity) {
    auto* const string = Get(&self->string, __func__);
    const auto total = static_cast<std::int32_t>(static_cast<std::uint32_t>(LengthOf(Get(string, __func__))) + static_cast<std::uint32_t>(capacity));
    return _ZN6icu_6813UnicodeString18cloneArrayIfNeededEiiaPPia_nid_postfix(string, total, -1, 1, nullptr, 0);
}

char16_t* APS5_VABI _ZN6icu_6823UnicodeStringAppendable15getAppendBufferEiiPDsiPi_nid_postfix(Icu::UnicodeStringAppendable* self, std::int32_t minimum, std::int32_t hint, char16_t* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity) {
    if (minimum < 1 || scratchCapacity < minimum) {
        Put(resultCapacity, 0, __func__);
        return nullptr;
    }
    auto* const string = Get(&self->string, __func__);
    const auto length = LengthOf(Get(string, __func__));
    if (minimum <= MaxCapacity - length && hint <= MaxCapacity - length && _ZN6icu_6813UnicodeString18cloneArrayIfNeededEiiaPPia_nid_postfix(string, length + minimum, length + hint, 1, nullptr, 0) != 0) {
        const auto object = Get(string, __func__);
        Put(resultCapacity, ((object.stack.flags & 2) != 0 ? 27 : object.heap.capacity) - length, __func__);
        return _ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(string) + length;
    }
    Put(resultCapacity, scratchCapacity, __func__);
    return scratch;
}

}
