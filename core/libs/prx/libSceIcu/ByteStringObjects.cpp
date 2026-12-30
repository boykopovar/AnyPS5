// Derived from the following files of icu4c/source/common@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/appendable.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytesinkutil.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytesinkutil.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytestream.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/bytestream.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/charstr.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/charstr.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/cmemory.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp
//
// The notice of appendable.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *   Copyright (C) 2011-2012, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *******************************************************************************
//
// The notice of bytesinkutil.cpp, verbatim:
//   // © 2017 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//
// The notice of bytesinkutil.h, verbatim:
//   // © 2017 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//
// The notice of bytestream.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   // Copyright (C) 2009-2011, International Business Machines
//   // Corporation and others. All Rights Reserved.
//   //
//   // Copyright 2007 Google Inc. All Rights Reserved.
//   // Author: sanjay@google.com (Sanjay Ghemawat)
//
// The notice of bytestream.h, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   // Copyright (C) 2009-2012, International Business Machines
//   // Corporation and others. All Rights Reserved.
//   //
//   // Copyright 2007 Google Inc. All Rights Reserved.
//   // Author: sanjay@google.com (Sanjay Ghemawat)
//
// The notice of charstr.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *   Copyright (C) 2010-2015, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *******************************************************************************
//
// The notice of charstr.h, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   **********************************************************************
//   *   Copyright (c) 2001-2015, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   **********************************************************************
//
// The notice of cmemory.h, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   ******************************************************************************
//   *
//   *   Copyright (C) 1997-2016, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *
//   ******************************************************************************
//
// The notice of stringpiece.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   // Copyright (C) 2009-2013, International Business Machines
//   // Corporation and others. All Rights Reserved.
//   //
//   // Copyright 2004 and onwards Google Inc.
//   //
//   // Author: wilsonh@google.com (Wilson Hsieh)

#include "prx/libSceIcu/ByteStringObjects.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/EditsObject.hpp"
#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/include/InvariantChars.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/stringoptions.h"
#include "unicode/unistr.h"
#include "unicode/ustring.h"
#include "unicode/utf16.h"
#include "unicode/utf8.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>

namespace {

constexpr std::int32_t MaxLength = (std::numeric_limits<std::int32_t>::max)();
constexpr char FileSeparator = '/';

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

template<typename Unit>
std::basic_string<Unit> Read(const Unit* source, std::int32_t count, const char* function) {
    std::basic_string<Unit> units(static_cast<std::size_t>((std::max)(count, 0)), Unit{});
    if (!GuestCopyIn_nid_no_patch(units.data(), source, units.size() * sizeof(Unit))) GuestFault_nid_no_patch(function);
    return units;
}

void Write(char* destination, std::string_view bytes, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, bytes.data(), bytes.size())) GuestFault_nid_no_patch(function);
}

std::int32_t TextLength(const char* text, const char* function) {
    constexpr std::size_t Block = 64;
    std::size_t length = 0;
    for (;;) {
        const auto count = Block - reinterpret_cast<std::uintptr_t>(text + length) % Block;
        const auto bytes = Read(text + length, static_cast<std::int32_t>(count), function);
        const auto end = bytes.find('\0');
        if (end != bytes.npos) return static_cast<std::int32_t>(length + end);
        length += count;
    }
}

template<typename Method>
Method Required(Method method, const char* function) {
    if (method == nullptr) GuestFault_nid_no_patch(function);
    return method;
}

struct SinkMethods {
    const void* destructors[2];
    void (APS5_VABI* append)(Icu::ByteSink*, const char*, std::int32_t);
    char* (APS5_VABI* getAppendBuffer)(Icu::ByteSink*, std::int32_t, std::int32_t, char*, std::int32_t, std::int32_t*);
};

struct AppendableMethods {
    const void* destructors[2];
    const void* getDynamicClassId;
    std::int8_t (APS5_VABI* appendCodeUnit)(Icu::GuestAppendable*, char16_t);
};

SinkMethods MethodsOf(Icu::ByteSink* sink, const char* function) {
    return Get(Get(reinterpret_cast<const SinkMethods* const*>(sink), function), function);
}

void Append(Icu::ByteSink* sink, const char* bytes, std::int32_t length, const char* function) {
    Required(MethodsOf(sink, function).append, function)(sink, bytes, length);
}

bool AppendUnit(Icu::GuestAppendable* output, char16_t unit, const char* function) {
    return Required(Get(Get(reinterpret_cast<const AppendableMethods* const*>(output), function), function).appendCodeUnit, function)(output, unit) != 0;
}

bool Failed(const std::int32_t* status, const char* function) {
    return Get(status, function) > 0;
}

class Array {
public:
    Array(Icu::CharArray* self, const char* function) : self(self), function(function), object(Get(self, function)) {}

    static Array Construct(Icu::CharArray* self, const char* function) {
        Array array(self, function);
        array.Reset();
        return array;
    }

    void Commit() const { Put(self, object, function); }
    bool OnStack() const { return object.data == self->stackBuffer; }
    char* Data() const { return object.data; }
    std::int32_t Capacity() const { return object.capacity; }

    std::string Content(std::int32_t start, std::int32_t count) const {
        if (!OnStack()) return Read(object.data + start, count, function);
        Check(start, count);
        return std::string(object.stackBuffer + start, static_cast<std::size_t>((std::max)(count, 0)));
    }
    void Store(std::int32_t start, std::string_view bytes) {
        if (!OnStack()) return Write(object.data + start, bytes, function);
        Check(start, static_cast<std::int32_t>(bytes.size()));
        std::copy(bytes.begin(), bytes.end(), object.stackBuffer + start);
    }

    void Reset() { Set(self->stackBuffer, Icu::CharStringStackCapacity, false); }
    void Release() const {
        if (object.needToRelease != 0) uprv_free_nid_postfix(object.data);
    }

    char* Resize(std::int32_t capacity, std::int32_t length) {
        if (capacity <= 0) return nullptr;
        auto* const data = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(capacity)));
        if (data == nullptr) return nullptr;
        if (length > 0) Write(data, Content(0, (std::min)({length, object.capacity, capacity})), function);
        Release();
        Set(data, capacity, true);
        return data;
    }

    char* OrphanOrClone(std::int32_t length, std::int32_t* resultCapacity) {
        char* data = object.data;
        if (object.needToRelease == 0) {
            if (length <= 0) return nullptr;
            length = (std::min)(length, object.capacity);
            data = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(length)));
            if (data == nullptr) return nullptr;
            Write(data, Content(0, length), function);
        }
        Put(resultCapacity, length, function);
        Reset();
        return data;
    }

    void Alias(char* data, std::int32_t capacity) {
        if (data == nullptr || capacity <= 0) return;
        Release();
        Set(data, capacity, false);
    }

    void Move(Array& source) {
        const bool stack = source.OnStack();
        object = source.object;
        if (stack) object.data = self->stackBuffer;
        else source.Reset();
    }

    Icu::CharArray* const self;
    const char* const function;

private:
    void Check(std::int32_t start, std::int32_t count) const {
        if (start < 0 || count > Icu::CharStringStackCapacity - start) GuestFault_nid_no_patch(function);
    }
    void Set(char* data, std::int32_t capacity, bool release) {
        object.data = data;
        object.capacity = capacity;
        object.needToRelease = release ? 1 : 0;
    }

    Icu::CharArray object;
};

Icu::CharArray* ArrayOf(const Icu::CharString* string) {
    return reinterpret_cast<Icu::CharArray*>(const_cast<Icu::CharString*>(string));
}

class String {
public:
    String(const Icu::CharString* self, const char* function) : self(const_cast<Icu::CharString*>(self)), function(function), buffer(ArrayOf(self), function), length(Get(&self->length, function)) {}

    static String Construct(Icu::CharString* self, const char* function) {
        String string(self, function);
        string.buffer.Reset();
        string.SetLength(0);
        return string;
    }

    Icu::CharString* Commit() const {
        buffer.Commit();
        Put(&self->length, length, function);
        return self;
    }

    std::string Content() const { return buffer.Content(0, length); }

    void SetLength(std::int32_t newLength) {
        length = newLength;
        buffer.Store(length, std::string_view("", 1));
    }

    bool Ensure(std::int32_t capacity, std::int32_t hint, std::int32_t* status) {
        if (Failed(status, function)) return false;
        if (capacity <= buffer.Capacity()) return true;
        if (hint == 0) hint = Sum(capacity, buffer.Capacity());
        if ((hint > capacity && buffer.Resize(hint, length + 1) != nullptr) || buffer.Resize(capacity, length + 1) != nullptr) return true;
        Put(status, static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR), function);
        return false;
    }

    void Append(std::string_view bytes, std::int32_t* status) {
        const auto count = static_cast<std::int32_t>(bytes.size());
        if (count == 0 || !Ensure(Sum(Sum(length, count), 1), 0, status)) return;
        buffer.Store(length, bytes);
        SetLength(length + count);
    }

    void Append(const char* text, std::int32_t count, std::int32_t* status) {
        if (Failed(status, function)) return;
        if (count < -1 || (text == nullptr && count != 0)) return Put(status, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), function);
        if (count < 0) count = TextLength(text, function);
        if (count > 0 && text == buffer.Data() + length) {
            if (count >= buffer.Capacity() - length) Put(status, static_cast<std::int32_t>(U_INTERNAL_PROGRAM_ERROR), function);
            else SetLength(length + count);
            return;
        }
        Append(Read(text, count, function), status);
    }

    void AppendInvariant(const char16_t* units, std::int32_t count, std::int32_t* status) {
        if (Failed(status, function)) return;
        if (uprv_isInvariantUString_nid_postfix(units, count) == 0) return Put(status, static_cast<std::int32_t>(U_INVARIANT_CONVERSION_ERROR), function);
        if (!Ensure(Sum(Sum(length, count), 1), 0, status)) return;
        const auto text = Read(units, count, function);
        std::string bytes(text.size(), '\0');
        u_UCharsToChars(text.data(), bytes.data(), static_cast<std::int32_t>(text.size()));
        buffer.Store(length, bytes);
        SetLength(length + count);
    }

    char* AppendBuffer(std::int32_t minimum, std::int32_t hint, std::int32_t* resultCapacity, std::int32_t* status) {
        if (Failed(status, function) || (buffer.Capacity() - length - 1 < minimum && !Ensure(Sum(Sum(length, minimum), 1), Sum(Sum(length, hint), 1), status))) {
            Put(resultCapacity, 0, function);
            return nullptr;
        }
        Put(resultCapacity, buffer.Capacity() - length - 1, function);
        return buffer.Data() + length;
    }

    void EndWithSeparator(std::int32_t* status) {
        if (!Failed(status, function) && length > 0 && buffer.Content(length - 1, 1)[0] != FileSeparator) Append(std::string_view(&FileSeparator, 1), status);
    }

    void Move(String& source) {
        buffer.Move(source.buffer);
        length = source.length;
        source.length = 0;
    }

    Icu::CharString* const self;
    const char* const function;
    Array buffer;
    std::int32_t length;

private:
    static std::int32_t Sum(std::int32_t left, std::int32_t right) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right)); }
};

template<typename Operation>
Icu::CharString* Modify(Icu::CharString* self, const char* function, Operation operation) {
    String string(self, function);
    operation(string);
    return string.Commit();
}

template<typename Operation>
void ModifyArray(Icu::CharArray* self, const char* function, Operation operation) {
    Array array(self, function);
    operation(array);
    array.Commit();
}

void MoveArray(Icu::CharArray* self, Icu::CharArray* other, bool release, const char* function) {
    Array array(self, function), source(other, function);
    if (release) array.Release();
    array.Move(source);
    array.Commit();
    source.Commit();
}

void MoveString(Icu::CharString* self, Icu::CharString* other, const char* function) {
    String string(self, function), source(other, function);
    string.Move(source);
    static_cast<void>(string.Commit());
    static_cast<void>(source.Commit());
}

void CopyString(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status, const char* function) {
    const String source(other, function);
    auto string = String::Construct(self, function);
    string.Append(source.buffer.Data(), source.length, status);
    static_cast<void>(string.Commit());
}

char* ScratchBuffer(std::int32_t minimum, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity, const char* function) {
    const bool usable = minimum >= 1 && scratchCapacity >= minimum;
    Put(resultCapacity, usable ? scratchCapacity : 0, function);
    return usable ? scratch : nullptr;
}

void SetPiece(Icu::StringPiece* self, const char* text, const char* function) {
    Put(self, Icu::StringPiece{text, text == nullptr ? 0 : TextLength(text, function)}, function);
}

void SetPiece(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start, std::int32_t length, const char* function) {
    const auto source = Get(other, function);
    start = start < 0 ? 0 : (std::min)(start, source.length);
    length = length < 0 ? 0 : (std::min)(length, source.length - start);
    Put(self, Icu::StringPiece{source.data + start, length}, function);
}

bool RangeFits(const std::uint8_t* start, const std::uint8_t* limit, std::int32_t* status, const char* function) {
    if (Failed(status, function)) return false;
    if (reinterpret_cast<std::intptr_t>(limit) - reinterpret_cast<std::intptr_t>(start) <= MaxLength) return true;
    Put(status, static_cast<std::int32_t>(U_INDEX_OUTOFBOUNDS_ERROR), function);
    return false;
}

std::int32_t RangeLength(const std::uint8_t* start, const std::uint8_t* limit) {
    return static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(limit) - reinterpret_cast<std::uintptr_t>(start));
}

void AddReplace(UEditsObject* edits, std::int32_t oldLength, std::int32_t newLength) {
    if (edits != nullptr) _ZN6icu_685Edits10addReplaceEii_nid_postfix(edits, oldLength, newLength);
}

bool AppendChange(std::int32_t length, const char16_t* text, std::int32_t textLength, Icu::ByteSink* sink, UEditsObject* edits, std::int32_t* status, const char* function) {
    if (Failed(status, function)) return false;
    std::array<char, 200> scratch;
    std::int32_t written = 0;
    for (std::int32_t offset = 0; offset < textLength;) {
        const auto rest = textLength - offset;
        const auto desired = rest < MaxLength / 3 ? rest * 3 : rest < MaxLength / 2 ? rest * 2 : MaxLength;
        std::int32_t capacity = 0;
        auto* const buffer = Required(MethodsOf(sink, function).getAppendBuffer, function)(sink, U8_MAX_LENGTH, desired, scratch.data(), static_cast<std::int32_t>(scratch.size()), &capacity);
        capacity -= U8_MAX_LENGTH - 1;
        std::string bytes;
        while (offset < textLength && static_cast<std::int32_t>(bytes.size()) < capacity) {
            std::int32_t point = Get(text + offset++, function);
            if (U16_IS_LEAD(point)) point = U16_GET_SUPPLEMENTARY(point, Get(text + offset++, function));
            std::array<char, U8_MAX_LENGTH> encoded;
            std::int32_t count = 0;
            U8_APPEND_UNSAFE(encoded.data(), count, point);
            bytes.append(encoded.data(), static_cast<std::size_t>(count));
        }
        const auto count = static_cast<std::int32_t>(bytes.size());
        if (count > MaxLength - written) {
            Put(status, static_cast<std::int32_t>(U_INDEX_OUTOFBOUNDS_ERROR), function);
            return false;
        }
        Write(buffer, bytes, function);
        Append(sink, buffer, count, function);
        written += count;
    }
    AddReplace(edits, length, written);
    return true;
}

void AppendCodePoint(std::int32_t length, std::int32_t point, Icu::ByteSink* sink, UEditsObject* edits, const char* function) {
    std::array<char, U8_MAX_LENGTH> encoded;
    std::int32_t count = 0;
    U8_APPEND_UNSAFE(encoded.data(), count, point);
    AddReplace(edits, length, count);
    Append(sink, encoded.data(), count, function);
}

void AppendUnchanged(const std::uint8_t* text, std::int32_t length, Icu::ByteSink* sink, std::uint32_t options, UEditsObject* edits, const char* function) {
    if (edits != nullptr) _ZN6icu_685Edits12addUnchangedEi_nid_postfix(edits, length);
    if ((options & U_OMIT_UNCHANGED_TEXT) == 0) Append(sink, reinterpret_cast<const char*>(text), length, function);
}

void APS5_VABI AppendToAbstractSink(Icu::ByteSink*, const char*, std::int32_t) {
    GuestFault_nid_no_patch(__func__);
}

template<typename Function>
const void* Address(Function function) {
    return reinterpret_cast<const void*>(function);
}

}

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6810Appendable12appendStringEPKDsi_nid_postfix(Icu::GuestAppendable* self, const char16_t* text, std::int32_t length) {
    if (length < 0) {
        while (const auto unit = Get(text++, __func__)) {
            if (!AppendUnit(self, unit, __func__)) return 0;
        }
        return 1;
    }
    for (; length > 0; --length) {
        if (!AppendUnit(self, Get(text++, __func__), __func__)) return 0;
    }
    return 1;
}

std::int8_t APS5_VABI _ZN6icu_6810Appendable15appendCodePointEi_nid_postfix(Icu::GuestAppendable* self, std::int32_t codePoint) {
    if (codePoint <= 0xffff) return AppendUnit(self, static_cast<char16_t>(codePoint), __func__) ? 1 : 0;
    return AppendUnit(self, static_cast<char16_t>(U16_LEAD(codePoint)), __func__) && AppendUnit(self, static_cast<char16_t>(U16_TRAIL(codePoint)), __func__) ? 1 : 0;
}

char16_t* APS5_VABI _ZN6icu_6810Appendable15getAppendBufferEiiPDsiPi_nid_postfix(Icu::GuestAppendable*, std::int32_t minimum, std::int32_t, char16_t* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity) {
    const bool usable = minimum >= 1 && scratchCapacity >= minimum;
    Put(resultCapacity, usable ? scratchCapacity : 0, __func__);
    return usable ? scratch : nullptr;
}

std::int8_t APS5_VABI _ZN6icu_6810Appendable21reserveAppendCapacityEi_nid_postfix(Icu::GuestAppendable*, std::int32_t) {
    return 1;
}

void APS5_VABI _ZN6icu_6810AppendableD0Ev_nid_postfix(Icu::GuestAppendable* self) {
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6810AppendableD1Ev_nid_postfix(Icu::GuestAppendable*) {}

void APS5_VABI _ZN6icu_6810AppendableD2Ev_nid_postfix(Icu::GuestAppendable*) {}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString14appendPathPartENS_11StringPieceER10UErrorCode_nid_postfix(Icu::CharString* self, Icu::StringPiece text, std::int32_t* status) {
    return Modify(self, __func__, [&](String& string) {
        if (Failed(status, string.function) || text.length == 0) return;
        const auto bytes = text.length > 0 && text.data != nullptr ? Read(text.data, text.length, string.function) : std::string();
        string.EndWithSeparator(status);
        if (bytes.empty()) string.Append(text.data, text.length, status);
        else if (!Failed(status, string.function)) string.Append(bytes, status);
    });
}

std::int8_t APS5_VABI _ZN6icu_6810CharString14ensureCapacityEiiR10UErrorCode_nid_postfix(Icu::CharString* self, std::int32_t capacity, std::int32_t hint, std::int32_t* status) {
    String string(self, __func__);
    const bool ensured = string.Ensure(capacity, hint, status);
    static_cast<void>(string.Commit());
    return ensured ? 1 : 0;
}

char* APS5_VABI _ZN6icu_6810CharString15getAppendBufferEiiRiR10UErrorCode_nid_postfix(Icu::CharString* self, std::int32_t minimum, std::int32_t hint, std::int32_t* resultCapacity, std::int32_t* status) {
    String string(self, __func__);
    auto* const buffer = string.AppendBuffer(minimum, hint, resultCapacity, status);
    static_cast<void>(string.Commit());
    return buffer;
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString20appendInvariantCharsEPKDsiR10UErrorCode_nid_postfix(Icu::CharString* self, const char16_t* text, std::int32_t length, std::int32_t* status) {
    return Modify(self, __func__, [&](String& string) { string.AppendInvariant(text, length, status); });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString20appendInvariantCharsERKNS_13UnicodeStringER10UErrorCode_nid_postfix(Icu::CharString* self, const void* text, std::int32_t* status) {
    icu::UnicodeString units;
    Icu::ReadGuestUnicodeString_nid_no_patch(units, text, __func__);
    return Modify(self, __func__, [&](String& string) { string.AppendInvariant(units.isBogus() ? u"" : units.getBuffer(), units.length(), status); });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString27ensureEndsWithFileSeparatorER10UErrorCode_nid_postfix(Icu::CharString* self, std::int32_t* status) {
    return Modify(self, __func__, [&](String& string) { string.EndWithSeparator(status); });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString6appendEPKciR10UErrorCode_nid_postfix(Icu::CharString* self, const char* text, std::int32_t length, std::int32_t* status) {
    return Modify(self, __func__, [&](String& string) { string.Append(text, length, status); });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString6appendERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status) {
    const String source(other, __func__);
    return Modify(self, __func__, [&](String& string) { string.Append(source.buffer.Data(), source.length, status); });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString6appendEcR10UErrorCode_nid_postfix(Icu::CharString* self, char byte, std::int32_t* status) {
    return Modify(self, __func__, [&](String& string) { string.Append(std::string_view(&byte, 1), status); });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString8copyFromERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status) {
    if (Failed(status, __func__) || self == other) return self;
    const String source(other, __func__);
    return Modify(self, __func__, [&](String& string) {
        if (!string.Ensure(source.length + 1, 0, status)) return;
        string.buffer.Store(0, source.Content());
        string.SetLength(source.length);
    });
}

Icu::CharString* APS5_VABI _ZN6icu_6810CharString8truncateEi_nid_postfix(Icu::CharString* self, std::int32_t length) {
    return Modify(self, __func__, [&](String& string) { if ((std::max)(length, 0) < string.length) string.SetLength((std::max)(length, 0)); });
}

void APS5_VABI _ZN6icu_6810CharStringC1EOS0__nid_postfix(Icu::CharString* self, Icu::CharString* source) {
    MoveString(self, source, __func__);
}

void APS5_VABI _ZN6icu_6810CharStringC1ERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status) {
    CopyString(self, other, status, __func__);
}

void APS5_VABI _ZN6icu_6810CharStringC1Ev_nid_postfix(Icu::CharString* self) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    SetPiece(self, text, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start) {
    SetPiece(self, other, start, MaxLength, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start, std::int32_t length) {
    SetPiece(self, other, start, length, __func__);
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC1EOS1__nid_postfix(Icu::CharArray* self, Icu::CharArray* source) {
    MoveArray(self, source, false, __func__);
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC1Ei10UErrorCode_nid_postfix(Icu::CharArray* self, std::int32_t capacity, std::int32_t status) {
    auto array = Array::Construct(self, __func__);
    if (status <= 0 && capacity > array.Capacity()) static_cast<void>(array.Resize(capacity, 0));
    array.Commit();
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC1Ev_nid_postfix(Icu::CharArray* self) {
    Array::Construct(self, __func__).Commit();
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EED1Ev_nid_postfix(Icu::CharArray* self) {
    Array(self, __func__).Release();
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(Icu::CharStringByteSink* self, Icu::CharString* destination) {
    static const std::array<const void*, 5> methods{Address(&_ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix), Address(&_ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix), Address(&_ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix), Address(&_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix), Address(&_ZN6icu_688ByteSink5FlushEv_nid_postfix)};
    Put(self, Icu::CharStringByteSink{methods.data(), destination}, __func__);
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix(Icu::CharStringByteSink*) {}

void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkC1EPci_nid_postfix(Icu::CheckedArrayByteSink* self, char* buffer, std::int32_t capacity) {
    static const std::array<const void*, 6> methods{Address(&_ZN6icu_6820CheckedArrayByteSinkD1Ev_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSinkD0Ev_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSink6AppendEPKci_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSink15GetAppendBufferEiiPciPi_nid_postfix), Address(&_ZN6icu_688ByteSink5FlushEv_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSink5ResetEv_nid_postfix)};
    Put(self, Icu::CheckedArrayByteSink{methods.data(), buffer, (std::max)(capacity, 0), 0, 0, 0}, __func__);
}

void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkD1Ev_nid_postfix(Icu::CheckedArrayByteSink*) {}

void APS5_VABI _ZN6icu_688ByteSinkD1Ev_nid_postfix(Icu::ByteSink*) {}

void APS5_VABI _ZN6icu_6810CharStringC2EOS0__nid_postfix(Icu::CharString* self, Icu::CharString* source) {
    MoveString(self, source, __func__);
}

void APS5_VABI _ZN6icu_6810CharStringC2ERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status) {
    CopyString(self, other, status, __func__);
}

void APS5_VABI _ZN6icu_6810CharStringC2Ev_nid_postfix(Icu::CharString* self) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    SetPiece(self, text, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start) {
    SetPiece(self, other, start, MaxLength, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start, std::int32_t length) {
    SetPiece(self, other, start, length, __func__);
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC2EOS1__nid_postfix(Icu::CharArray* self, Icu::CharArray* source) {
    MoveArray(self, source, false, __func__);
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC2Ei10UErrorCode_nid_postfix(Icu::CharArray* self, std::int32_t capacity, std::int32_t status) {
    auto array = Array::Construct(self, __func__);
    if (status <= 0 && capacity > array.Capacity()) static_cast<void>(array.Resize(capacity, 0));
    array.Commit();
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC2Ev_nid_postfix(Icu::CharArray* self) {
    Array::Construct(self, __func__).Commit();
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EED2Ev_nid_postfix(Icu::CharArray* self) {
    Array(self, __func__).Release();
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkC2EPNS_10CharStringE_nid_postfix(Icu::CharStringByteSink* self, Icu::CharString* destination) {
    static const std::array<const void*, 5> methods{Address(&_ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix), Address(&_ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix), Address(&_ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix), Address(&_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix), Address(&_ZN6icu_688ByteSink5FlushEv_nid_postfix)};
    Put(self, Icu::CharStringByteSink{methods.data(), destination}, __func__);
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkD2Ev_nid_postfix(Icu::CharStringByteSink*) {}

void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkC2EPci_nid_postfix(Icu::CheckedArrayByteSink* self, char* buffer, std::int32_t capacity) {
    static const std::array<const void*, 6> methods{Address(&_ZN6icu_6820CheckedArrayByteSinkD1Ev_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSinkD0Ev_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSink6AppendEPKci_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSink15GetAppendBufferEiiPciPi_nid_postfix), Address(&_ZN6icu_688ByteSink5FlushEv_nid_postfix), Address(&_ZN6icu_6820CheckedArrayByteSink5ResetEv_nid_postfix)};
    Put(self, Icu::CheckedArrayByteSink{methods.data(), buffer, (std::max)(capacity, 0), 0, 0, 0}, __func__);
}

void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkD2Ev_nid_postfix(Icu::CheckedArrayByteSink*) {}

void APS5_VABI _ZN6icu_688ByteSinkD2Ev_nid_postfix(Icu::ByteSink*) {}

void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    SetPiece(self, text, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(Icu::StringPiece* self, Icu::StringPiece other) {
    const auto piece = Get(self, __func__);
    const auto common = (std::max)((std::min)(piece.length, other.length), 0);
    const auto left = Read(piece.data, common, __func__), right = Read(other.data, common, __func__);
    for (std::size_t index = 0; index < left.size(); ++index) {
        const auto difference = static_cast<signed char>(left[index]) - static_cast<signed char>(right[index]);
        if (difference != 0) return difference < 0 ? -1 : 1;
    }
    return common < piece.length ? 1 : common < other.length ? -1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(const std::uint8_t* text, const std::uint8_t* limit, const char16_t* change, std::int32_t changeLength, Icu::ByteSink* sink, UEditsObject* edits, std::int32_t* status) {
    return RangeFits(text, limit, status, __func__) && AppendChange(RangeLength(text, limit), change, changeLength, sink, edits, status, __func__) ? 1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(std::int32_t length, const char16_t* change, std::int32_t changeLength, Icu::ByteSink* sink, UEditsObject* edits, std::int32_t* status) {
    return AppendChange(length, change, changeLength, sink, edits, status, __func__) ? 1 : 0;
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(std::int32_t codePoint, Icu::ByteSink* sink) {
    const std::array<char, 2> bytes{static_cast<char>((codePoint >> 6) | 0xc0), static_cast<char>((codePoint & 0x3f) | 0x80)};
    Append(sink, bytes.data(), 2, __func__);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEPKhS2_iRNS_8ByteSinkEPNS_5EditsE_nid_postfix(const std::uint8_t* text, const std::uint8_t* limit, std::int32_t codePoint, Icu::ByteSink* sink, UEditsObject* edits) {
    AppendCodePoint(RangeLength(text, limit), codePoint, sink, edits, __func__);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix(std::int32_t length, std::int32_t codePoint, Icu::ByteSink* sink, UEditsObject* edits) {
    AppendCodePoint(length, codePoint, sink, edits, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(const std::uint8_t* text, const std::uint8_t* limit, Icu::ByteSink* sink, std::uint32_t options, UEditsObject* edits, std::int32_t* status) {
    if (!RangeFits(text, limit, status, __func__)) return 0;
    const auto length = RangeLength(text, limit);
    if (length > 0) AppendUnchanged(text, length, sink, options, edits, __func__);
    return 1;
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(const std::uint8_t* text, std::int32_t length, Icu::ByteSink* sink, std::uint32_t options, UEditsObject* edits) {
    AppendUnchanged(text, length, sink, options, edits, __func__);
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE12aliasInsteadEPci_nid_postfix(Icu::CharArray* self, char* data, std::int32_t capacity) {
    ModifyArray(self, __func__, [&](Array& array) { array.Alias(data, capacity); });
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE12releaseArrayEv_nid_postfix(Icu::CharArray* self) {
    Array(self, __func__).Release();
}

char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE13orphanOrCloneEiRi_nid_postfix(Icu::CharArray* self, std::int32_t length, std::int32_t* resultCapacity) {
    Array array(self, __func__);
    auto* const data = array.OrphanOrClone(length, resultCapacity);
    array.Commit();
    return data;
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE17resetToStackArrayEv_nid_postfix(Icu::CharArray* self) {
    ModifyArray(self, __func__, [&](Array& array) { array.Reset(); });
}

char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE6resizeEii_nid_postfix(Icu::CharArray* self, std::int32_t capacity, std::int32_t length) {
    Array array(self, __func__);
    auto* const data = array.Resize(capacity, length);
    array.Commit();
    return data;
}

void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE8copyFromERKS1_R10UErrorCode_nid_postfix(Icu::CharArray* self, const Icu::CharArray* other, std::int32_t* status) {
    if (Failed(status, __func__)) return;
    const Array source(const_cast<Icu::CharArray*>(other), __func__);
    ModifyArray(self, __func__, [&](Array& array) {
        const auto content = source.Content(0, source.Capacity());
        if (array.Resize(source.Capacity(), 0) == nullptr) return Put(status, static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR), array.function);
        array.Store(0, content);
    });
}

Icu::CharArray* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEaSEOS1__nid_postfix(Icu::CharArray* self, Icu::CharArray* source) {
    MoveArray(self, source, true, __func__);
    return self;
}

char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEixEl_nid_postfix(Icu::CharArray* self, std::int64_t index) {
    return Get(&self->data, __func__) + index;
}

const char* APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EEixEl_nid_postfix(const Icu::CharArray* self, std::int64_t index) {
    return Get(&self->data, __func__) + index;
}

std::int32_t APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EE11getCapacityEv_nid_postfix(const Icu::CharArray* self) {
    return Get(&self->capacity, __func__);
}

char* APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EE13getArrayLimitEv_nid_postfix(const Icu::CharArray* self) {
    return Get(&self->data, __func__) + Get(&self->capacity, __func__);
}

char* APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EE8getAliasEv_nid_postfix(const Icu::CharArray* self) {
    return Get(&self->data, __func__);
}

char* APS5_VABI _ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix(Icu::CharStringByteSink* self, std::int32_t minimum, std::int32_t hint, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity) {
    if (minimum < 1 || scratchCapacity < minimum) return ScratchBuffer(minimum, scratch, scratchCapacity, resultCapacity, __func__);
    std::int32_t status = 0;
    auto* const buffer = _ZN6icu_6810CharString15getAppendBufferEiiRiR10UErrorCode_nid_postfix(Get(&self->destination, __func__), minimum, hint, resultCapacity, &status);
    return status <= 0 ? buffer : ScratchBuffer(minimum, scratch, scratchCapacity, resultCapacity, __func__);
}

void APS5_VABI _ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix(Icu::CharStringByteSink* self, const char* bytes, std::int32_t length) {
    std::int32_t status = 0;
    static_cast<void>(_ZN6icu_6810CharString6appendEPKciR10UErrorCode_nid_postfix(Get(&self->destination, __func__), bytes, length, &status));
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix(Icu::CharStringByteSink* self) {
    uprv_free_nid_postfix(self);
}

char* APS5_VABI _ZN6icu_6820CheckedArrayByteSink15GetAppendBufferEiiPciPi_nid_postfix(Icu::CheckedArrayByteSink* self, std::int32_t minimum, std::int32_t, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity) {
    const auto sink = Get(self, __func__);
    const auto available = sink.capacity - sink.size;
    if (minimum < 1 || scratchCapacity < minimum || available < minimum) return ScratchBuffer(minimum, scratch, scratchCapacity, resultCapacity, __func__);
    Put(resultCapacity, available, __func__);
    return sink.buffer + sink.size;
}

Icu::CheckedArrayByteSink* APS5_VABI _ZN6icu_6820CheckedArrayByteSink5ResetEv_nid_postfix(Icu::CheckedArrayByteSink* self) {
    auto sink = Get(self, __func__);
    sink.size = sink.appended = 0;
    sink.overflowed = 0;
    Put(self, sink, __func__);
    return self;
}

void APS5_VABI _ZN6icu_6820CheckedArrayByteSink6AppendEPKci_nid_postfix(Icu::CheckedArrayByteSink* self, const char* bytes, std::int32_t length) {
    if (length <= 0) return;
    auto sink = Get(self, __func__);
    if (length > MaxLength - sink.appended) {
        sink.appended = MaxLength;
        sink.overflowed = 1;
        return Put(self, sink, __func__);
    }
    sink.appended += length;
    const auto available = sink.capacity - sink.size;
    if (length > available) {
        length = available;
        sink.overflowed = 1;
    }
    if (length > 0 && bytes != sink.buffer + sink.size) Write(sink.buffer + sink.size, Read(bytes, length, __func__), __func__);
    sink.size += length;
    Put(self, sink, __func__);
}

void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkD0Ev_nid_postfix(Icu::CheckedArrayByteSink* self) {
    uprv_free_nid_postfix(self);
}

char* APS5_VABI _ZN6icu_688ByteSink15GetAppendBufferEiiPciPi_nid_postfix(Icu::ByteSink*, std::int32_t minimum, std::int32_t, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity) {
    return ScratchBuffer(minimum, scratch, scratchCapacity, resultCapacity, __func__);
}

void APS5_VABI _ZN6icu_688ByteSink5FlushEv_nid_postfix(Icu::ByteSink*) {}

void APS5_VABI _ZN6icu_688ByteSinkC2Ev_nid_postfix(Icu::ByteSink* self) {
    static const std::array<const void*, 5> methods{Address(&_ZN6icu_688ByteSinkD1Ev_nid_postfix), Address(&_ZN6icu_688ByteSinkD0Ev_nid_postfix), Address(&AppendToAbstractSink), Address(&_ZN6icu_688ByteSink15GetAppendBufferEiiPciPi_nid_postfix), Address(&_ZN6icu_688ByteSink5FlushEv_nid_postfix)};
    Put(&self->methods, methods.data(), __func__);
}

void APS5_VABI _ZN6icu_688ByteSinkD0Ev_nid_postfix(Icu::ByteSink* self) {
    uprv_free_nid_postfix(self);
}

std::int32_t APS5_VABI _ZNK6icu_6810CharString11lastIndexOfEc_nid_postfix(const Icu::CharString* self, char byte) {
    return static_cast<std::int32_t>(static_cast<std::int64_t>(String(self, __func__).Content().rfind(byte)));
}

char APS5_VABI _ZNK6icu_6810CharString13getDirSepCharEv_nid_postfix(const Icu::CharString*) {
    return FileSeparator;
}

const char* APS5_VABI _ZNK6icu_6810CharString4dataEv_nid_postfix(const Icu::CharString* self) {
    return Get(&self->data, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6810CharString6lengthEv_nid_postfix(const Icu::CharString* self) {
    return Get(&self->length, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6810CharString7extractEPciR10UErrorCode_nid_postfix(const Icu::CharString* self, char* target, std::int32_t capacity, std::int32_t* status) {
    const String string(self, __func__);
    const auto length = string.length;
    if (Failed(status, __func__)) return length;
    if (capacity < 0 || (capacity > 0 && target == nullptr)) {
        Put(status, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return length;
    }
    if (length > 0 && length <= capacity && string.buffer.Data() != target) Write(target, string.Content(), __func__);
    if (length < capacity) {
        Put(target + length, '\0', __func__);
        if (Get(status, __func__) == U_STRING_NOT_TERMINATED_WARNING) Put(status, static_cast<std::int32_t>(U_ZERO_ERROR), __func__);
    } else {
        Put(status, static_cast<std::int32_t>(length == capacity ? U_STRING_NOT_TERMINATED_WARNING : U_BUFFER_OVERFLOW_ERROR), __func__);
    }
    return length;
}

bool APS5_VABI _ZNK6icu_6810CharString8containsENS_11StringPieceE_nid_postfix(const Icu::CharString* self, Icu::StringPiece text) {
    return text.length != 0 && String(self, __func__).Content().find(Read(text.data, text.length, __func__)) != std::string::npos;
}

char* APS5_VABI _ZNK6icu_6810CharString9cloneDataER10UErrorCode_nid_postfix(const Icu::CharString* self, std::int32_t* status) {
    if (Failed(status, __func__)) return nullptr;
    const String string(self, __func__);
    auto* const data = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(string.length) + 1u));
    if (data == nullptr) Put(status, static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR), __func__);
    else Write(data, string.buffer.Content(0, string.length + 1), __func__);
    return data;
}

std::int32_t APS5_VABI _ZNK6icu_6820CheckedArrayByteSink21NumberOfBytesAppendedEv_nid_postfix(const Icu::CheckedArrayByteSink* self) {
    return Get(&self->appended, __func__);
}

}
