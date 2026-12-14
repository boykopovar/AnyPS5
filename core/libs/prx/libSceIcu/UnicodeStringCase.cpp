// Derived from icu4c/source/common/unistr_case.cpp and unistr.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr_case.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/UnicodeStringCase.hpp"
#include "prx/libSceIcu/Api.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include "ucase.h"
#include "ucasemap_imp.h"
#include "unicode/edits.h"
#include "unicode/stringoptions.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

struct Unistr {
    alignas(8) unsigned char raw[64];
};

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t BufferIsReadonly = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t AllStorageFlags = 0x1f;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;
constexpr std::int32_t GrowSize = 128;
constexpr std::int32_t ReplacementCapacity = 200;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

template <typename TObject>
TObject Load(const void* self) {
    TObject object{};
    if (!self || !GuestCopyIn_nid_no_patch(&object, self, sizeof(object))) APS5_INVALID_ARG_EX;
    return object;
}

template <typename TObject>
void Store(void* self, const TObject& object) {
    if (!self || !GuestCopyOut_nid_no_patch(self, &object, sizeof(object))) APS5_INVALID_ARG_EX;
}

template <typename TValue>
TValue Get(const Unistr& string, std::size_t offset) {
    TValue value{};
    std::memcpy(&value, string.raw + offset, sizeof(value));
    return value;
}

template <typename TValue>
void Put(Unistr& string, std::size_t offset, TValue value) {
    std::memcpy(string.raw + offset, &value, sizeof(value));
}

std::int16_t Flags(const Unistr& string) {
    return Get<std::int16_t>(string, FlagsOffset);
}

void SetFlags(Unistr& string, std::int32_t flags) {
    Put(string, FlagsOffset, static_cast<std::int16_t>(flags));
}

std::int32_t Length(const Unistr& string) {
    const std::int16_t flags = Flags(string);
    return flags >= 0 ? flags >> LengthShift : Get<std::int32_t>(string, LongLengthOffset);
}

void SetLength(Unistr& string, std::int32_t length) {
    if (length <= MaxShortLength) {
        SetFlags(string, (Flags(string) & AllStorageFlags) | (length << LengthShift));
    } else {
        SetFlags(string, Flags(string) | LengthIsLarge);
        Put(string, LongLengthOffset, length);
    }
}

char16_t* Array(const Unistr& string) {
    return Get<char16_t*>(string, ArrayOffset);
}

std::int32_t Capacity(const Unistr& string) {
    return (Flags(string) & UsingStackBuffer) ? StackCapacity : Get<std::int32_t>(string, CapacityOffset);
}

std::uintptr_t ArrayStart(const void* self, const Unistr& string) {
    if (Flags(string) & UsingStackBuffer) return reinterpret_cast<std::uintptr_t>(self) + StackOffset;
    return reinterpret_cast<std::uintptr_t>(Array(string));
}

std::uintptr_t Advance(std::uintptr_t address, std::int32_t units) {
    return address + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(units) * static_cast<std::intptr_t>(sizeof(char16_t)));
}

std::vector<char16_t> Read(std::uintptr_t address, std::int32_t length) {
    if (length < 0) APS5_INVALID_ARG_EX;
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (!units.empty() && !GuestCopyIn_nid_no_patch(units.data(), reinterpret_cast<const void*>(address), units.size() * sizeof(char16_t))) {
        APS5_INVALID_ARG_EX;
    }
    return units;
}

std::vector<char16_t> Units(const Unistr& string, std::int32_t start, std::int32_t length) {
    if (!(Flags(string) & UsingStackBuffer)) return Read(Advance(reinterpret_cast<std::uintptr_t>(Array(string)), start), length);
    if (start < 0 || length < 0 || start + length > StackCapacity) APS5_INVALID_ARG_EX;
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (!units.empty()) std::memcpy(units.data(), string.raw + StackOffset + static_cast<std::size_t>(start) * sizeof(char16_t), units.size() * sizeof(char16_t));
    return units;
}

void WriteUnits(Unistr& string, std::size_t offset, const char16_t* units, std::size_t count) {
    if (count == 0) return;
    if (Flags(string) & UsingStackBuffer) {
        if (offset + count > static_cast<std::size_t>(StackCapacity)) APS5_INVALID_ARG_EX;
        std::memcpy(string.raw + StackOffset + offset * sizeof(char16_t), units, count * sizeof(char16_t));
    } else if (!GuestCopyOut_nid_no_patch(Array(string) + offset, units, count * sizeof(char16_t))) {
        APS5_INVALID_ARG_EX;
    }
}

std::int32_t* ReferenceCount(const Unistr& string) {
    return reinterpret_cast<std::int32_t*>(Array(string)) - 1;
}

std::int32_t* RemoveReference(const Unistr& string) {
    std::int32_t* count = ReferenceCount(string);
    const std::int32_t references = Load<std::int32_t>(count) - 1;
    Store(count, references);
    return references == 0 ? count : nullptr;
}

bool BufferWritable(const Unistr& string) {
    const std::int16_t flags = Flags(string);
    return !(flags & (OpenGetBuffer | IsBogus | BufferIsReadonly)) && (!(flags & RefCounted) || Load<std::int32_t>(ReferenceCount(string)) == 1);
}

void SetToBogus(Unistr& string) {
    if (Flags(string) & RefCounted) {
        if (std::int32_t* block = RemoveReference(string)) uprv_free_nid_postfix(block);
    }
    SetFlags(string, IsBogus);
    Put<char16_t*>(string, ArrayOffset, nullptr);
    Put<std::int32_t>(string, CapacityOffset, 0);
}

bool Allocate(Unistr& string, std::int32_t capacity) {
    if (capacity <= StackCapacity) {
        SetFlags(string, UsingStackBuffer);
        return true;
    }
    if (capacity <= MaxCapacity) {
        std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t);
        bytes = (bytes + 15) & ~std::size_t{15};
        if (auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes))) {
            Store(memory, std::int32_t{1});
            Put(string, ArrayOffset, reinterpret_cast<char16_t*>(memory + 1));
            Put(string, CapacityOffset, static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
            SetFlags(string, RefCounted);
            return true;
        }
    }
    SetFlags(string, IsBogus);
    Put<char16_t*>(string, ArrayOffset, nullptr);
    Put<std::int32_t>(string, CapacityOffset, 0);
    return false;
}

std::int32_t GrowCapacity(std::int32_t length) {
    const std::int32_t growSize = (length >> 2) + GrowSize;
    return growSize <= MaxCapacity - length ? length + growSize : MaxCapacity;
}

bool CloneArrayIfNeeded(Unistr& string, std::int32_t newCapacity, std::int32_t growCapacity, const std::vector<char16_t>* copy,
                        std::int32_t** bufferToDelete, bool forceClone) {
    const std::int16_t flags = Flags(string);
    if (flags & (OpenGetBuffer | IsBogus)) return false;
    if (!forceClone && !(flags & BufferIsReadonly) && !((flags & RefCounted) && Load<std::int32_t>(ReferenceCount(string)) > 1) &&
        newCapacity <= Capacity(string)) {
        return true;
    }
    if (growCapacity < 0) {
        growCapacity = newCapacity;
    } else if (newCapacity <= StackCapacity && growCapacity > StackCapacity) {
        growCapacity = StackCapacity;
    }
    const Unistr old = string;
    if (Allocate(string, growCapacity) || (newCapacity < growCapacity && Allocate(string, newCapacity))) {
        if (copy) {
            const std::size_t count = std::min(copy->size(), static_cast<std::size_t>(Capacity(string)));
            WriteUnits(string, 0, copy->data(), count);
            SetLength(string, static_cast<std::int32_t>(count));
        }
        if (flags & RefCounted) {
            if (std::int32_t* block = RemoveReference(old)) {
                if (bufferToDelete) *bufferToDelete = block;
                else uprv_free_nid_postfix(block);
            }
        }
        return true;
    }
    string = old;
    SetToBogus(string);
    return false;
}

std::int32_t Fold(std::vector<char16_t>& buffer, const std::vector<char16_t>& source, std::uint32_t options, UErrorCode& error) {
    return ustrcase_internalFold(UCASE_LOC_ROOT, options, UCASEMAP_BREAK_ITERATOR_NULL buffer.data(), static_cast<std::int32_t>(buffer.size()),
                                 source.data(), static_cast<std::int32_t>(source.size()), nullptr, error);
}

bool SameArray(const Unistr& first, const Unistr& second) {
    const bool stack = Flags(first) & UsingStackBuffer;
    return stack == static_cast<bool>(Flags(second) & UsingStackBuffer) && (stack || Array(first) == Array(second));
}

bool Replace(Unistr& string, std::vector<char16_t>& text, std::int32_t start, std::int32_t length, const char16_t* units,
             std::int32_t count) {
    const auto newLength = static_cast<std::int32_t>(text.size()) - length + count;
    const Unistr before = string;
    std::int32_t* bufferToDelete = nullptr;
    if (!CloneArrayIfNeeded(string, newLength, GrowCapacity(newLength), nullptr, &bufferToDelete, false)) return false;
    text.erase(text.begin() + start, text.begin() + start + length);
    text.insert(text.begin() + start, units, units + count);
    const std::size_t from = SameArray(before, string) ? static_cast<std::size_t>(start) : 0;
    const std::size_t to = SameArray(before, string) && length == count ? static_cast<std::size_t>(start + count) : text.size();
    WriteUnits(string, from, text.data() + from, to - from);
    SetLength(string, newLength);
    if (bufferToDelete) uprv_free_nid_postfix(bufferToDelete);
    return true;
}

void FoldCase(Unistr& string, std::uint32_t options) {
    const std::int16_t flags = Flags(string);
    if ((flags >> LengthShift) == 0 || (flags & (OpenGetBuffer | IsBogus))) return;
    const std::int32_t oldLength = Length(string);
    const bool writable = BufferWritable(string);
    const auto old = Units(string, 0, oldLength);
    UErrorCode error = U_ZERO_ERROR;
    std::int32_t newLength = 0;
    if (writable ? oldLength <= 2 * StackCapacity : oldLength < StackCapacity) {
        if (!writable && !CloneArrayIfNeeded(string, StackCapacity, StackCapacity, nullptr, nullptr, false)) return;
        auto buffer = Units(string, 0, Capacity(string));
        newLength = Fold(buffer, old, options, error);
        WriteUnits(string, 0, buffer.data(), std::min(buffer.size(), static_cast<std::size_t>(newLength)));
        if (U_SUCCESS(error)) {
            SetLength(string, newLength);
            return;
        }
        if (error != U_BUFFER_OVERFLOW_ERROR) {
            SetToBogus(string);
            return;
        }
    } else {
        icu::Edits edits;
        char16_t replacement[ReplacementCapacity];
        ustrcase_internalFold(UCASE_LOC_ROOT, options | U_OMIT_UNCHANGED_TEXT, UCASEMAP_BREAK_ITERATOR_NULL replacement,
                              ReplacementCapacity, old.data(), oldLength, &edits, error);
        newLength = oldLength + edits.lengthDelta();
        if (U_SUCCESS(error)) {
            if (newLength > oldLength && !CloneArrayIfNeeded(string, newLength, newLength, &old, nullptr, false)) return;
            std::vector<char16_t> text = old;
            for (auto change = edits.getCoarseChangesIterator(); change.next(error);) {
                if (!Replace(string, text, change.destinationIndex(), change.oldLength(), replacement + change.replacementIndex(),
                             change.newLength())) {
                    return;
                }
            }
            if (U_FAILURE(error)) SetToBogus(string);
            return;
        }
        if (error != U_BUFFER_OVERFLOW_ERROR) {
            SetToBogus(string);
            return;
        }
    }
    std::int32_t* bufferToDelete = nullptr;
    if (!CloneArrayIfNeeded(string, newLength, newLength, nullptr, &bufferToDelete, true)) return;
    error = U_ZERO_ERROR;
    std::vector<char16_t> buffer(static_cast<std::size_t>(Capacity(string)));
    newLength = Fold(buffer, old, options, error);
    if (bufferToDelete) uprv_free_nid_postfix(bufferToDelete);
    if (U_SUCCESS(error)) {
        WriteUnits(string, 0, buffer.data(), static_cast<std::size_t>(newLength));
        SetLength(string, newLength);
    } else {
        SetToBogus(string);
    }
}

}

extern "C" {

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(const void* self, std::int32_t start,
                                                                                      std::int32_t length, const char16_t* srcChars,
                                                                                      std::int32_t srcStart, std::int32_t srcLength,
                                                                                      std::uint32_t options) {
    const auto string = Load<Unistr>(self);
    if (Flags(string) & IsBogus) return -1;
    const std::int32_t stringLength = Length(string);
    if (start < 0) start = 0;
    else if (start > stringLength) start = stringLength;
    if (length < 0) length = 0;
    else if (length > stringLength - start) length = stringLength - start;
    if (!srcChars) srcStart = srcLength = 0;
    const std::uintptr_t chars = Advance(ArrayStart(self, string), start);
    const std::uintptr_t source = Advance(reinterpret_cast<std::uintptr_t>(srcChars), srcStart);
    if (chars != source) {
        if (srcLength < -1) APS5_INVALID_ARG_EX;
        if (srcLength == -1) srcLength = u_strlen_nid_postfix(reinterpret_cast<const char16_t*>(source));
        const auto first = Units(string, start, length);
        const auto second = Read(source, srcLength);
        UErrorCode error = U_ZERO_ERROR;
        const std::int32_t result = u_strcmpFold(first.data(), length, second.data(), srcLength, options | U_COMPARE_IGNORE_CASE, &error);
        if (result != 0) return static_cast<std::int8_t>(result >> 24 | 1);
    } else {
        if (srcLength < 0) srcLength = u_strlen_nid_postfix(reinterpret_cast<const char16_t*>(Advance(source, srcStart)));
        if (length != srcLength) return static_cast<std::int8_t>((length - srcLength) >> 24 | 1);
    }
    return 0;
}

void* APS5_VABI _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(void* self, std::uint32_t options) {
    auto string = Load<Unistr>(self);
    FoldCase(string, options);
    Store(self, string);
    return self;
}

}
