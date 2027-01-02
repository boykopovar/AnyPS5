// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1998-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.
// Copyright (C) 1999-2016, International Business Machines Corporation and
// others. All Rights Reserved.
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/unistr.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp

#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceIcu/Utf16Search.hpp"
#include "unicode/uchar.h"
#include "unicode/utf16.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr std::size_t GuestObjectSize = 64;
constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t StackBufferOffset = 10;
constexpr std::size_t ArrayOffset = 24;
constexpr std::int32_t StackBufferCapacity = 27;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr int LengthShift = 5;
constexpr std::int32_t ChunkSize = 256;

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

class GuestText {
public:
    explicit GuestText(const void* self) {
        if (!CopyIn(raw, self, sizeof(raw))) APS5_INVALID_ARG_EX;
        std::memcpy(&flags, raw + FlagsOffset, sizeof(flags));
        if (flags & (IsBogus | OpenGetBuffer)) return;
        if (flags >= 0) length = flags >> LengthShift;
        else std::memcpy(&length, raw + LongLengthOffset, sizeof(length));
        if (length < 0 || ((flags & UsingStackBuffer) && length > StackBufferCapacity)) APS5_INVALID_ARG_EX;
        if (!(flags & UsingStackBuffer)) std::memcpy(&array, raw + ArrayOffset, sizeof(array));
    }

    bool Short() const { return flags >= 0; }
    std::int32_t Length() const { return length; }

    char16_t Unit(std::int32_t offset) {
        if (offset < 0 || offset >= length) return 0xffff;
        if (flags & UsingStackBuffer) {
            char16_t value;
            std::memcpy(&value, raw + StackBufferOffset + offset * sizeof(value), sizeof(value));
            return value;
        }
        if (first < 0 || offset < first || offset - first >= ChunkSize) {
            const auto begin = offset - offset % ChunkSize;
            const auto count = std::min(length - begin, ChunkSize);
            const auto available = (UINTPTR_MAX - array) / sizeof(char16_t);
            if (!array || static_cast<std::size_t>(offset) >= available) APS5_INVALID_ARG_EX;
            first = -1;
            const auto* source = reinterpret_cast<const void*>(array + begin * sizeof(char16_t));
            if (static_cast<std::size_t>(begin + count) > available || !CopyIn(chunk, source, count * sizeof(char16_t))) {
                char16_t value;
                if (!CopyIn(&value, reinterpret_cast<const void*>(array + offset * sizeof(value)), sizeof(value))) APS5_INVALID_ARG_EX;
                return value;
            }
            first = begin;
        }
        return chunk[offset - first];
    }

    std::int32_t Point(std::int32_t offset) {
        const auto c = Unit(offset);
        if (U16_IS_LEAD(c)) {
            const auto trail = Unit(offset + 1);
            if (U16_IS_TRAIL(trail)) return U16_GET_SUPPLEMENTARY(c, trail);
        } else if (U16_IS_TRAIL(c)) {
            const auto lead = Unit(offset - 1);
            if (U16_IS_LEAD(lead)) return U16_GET_SUPPLEMENTARY(lead, c);
        }
        return c;
    }

    bool Interior(std::int32_t index) {
        return index > 0 && index < length && U16_IS_LEAD(Unit(index - 1)) && U16_IS_TRAIL(Unit(index));
    }

    std::int32_t Move(std::int32_t index, std::int32_t delta) {
        index = std::clamp(index, 0, length);
        while (delta > 0 && index < length) {
            ++index;
            if (Interior(index)) ++index;
            --delta;
        }
        while (delta < 0 && index > 0) {
            --index;
            if (Interior(index)) --index;
            ++delta;
        }
        return index;
    }

    void Pin(std::int32_t& start, std::int32_t& size) const {
        start = std::clamp(start, 0, length);
        size = std::clamp(size, 0, length - start);
    }

    std::int32_t Count(std::int32_t start, std::int32_t size, std::int32_t limit) {
        Pin(start, size);
        const auto end = start + size;
        std::int32_t count = 0;
        while (start < end && count <= limit) {
            ++start;
            if (start < end && Interior(start)) ++start;
            ++count;
        }
        return count;
    }

private:
    unsigned char raw[GuestObjectSize];
    std::int16_t flags;
    std::int32_t length = 0;
    std::uintptr_t array = 0;
    std::int32_t first = -1;
    char16_t chunk[ChunkSize];
};

icu::UnicodeString ReadGuest(const void* object, const char* caller) {
    icu::UnicodeString result;
    Icu::ReadGuestUnicodeString_nid_no_patch(result, object, caller);
    return result;
}

}

void Icu::ReadGuestUnicodeString_nid_no_patch(icu::UnicodeString& result, const void* object, const char* caller) {
    unsigned char raw[GuestObjectSize];
    if (!CopyIn(raw, object, sizeof(raw))) NotImplemented_nid_no_patch(caller);
    std::int16_t flags = 0;
    std::memcpy(&flags, raw + FlagsOffset, sizeof(flags));
    if (flags & IsBogus) {
        result.setToBogus();
        return;
    }
    if (flags & OpenGetBuffer) {
        result.getBuffer(0);
        return;
    }
    std::int32_t length = flags >> LengthShift;
    if (flags < 0) std::memcpy(&length, raw + LongLengthOffset, sizeof(length));
    if (length < 0) NotImplemented_nid_no_patch(caller);
    if (length == 0) return;
    if (flags & UsingStackBuffer) {
        if (length > StackBufferCapacity) NotImplemented_nid_no_patch(caller);
        char16_t chars[StackBufferCapacity];
        std::memcpy(chars, raw + StackBufferOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(chars, length);
        return;
    }
    const char16_t* array = nullptr;
    std::memcpy(&array, raw + ArrayOffset, sizeof(array));
    if (!array || static_cast<std::size_t>(length) > (UINTPTR_MAX - reinterpret_cast<std::uintptr_t>(array)) / sizeof(char16_t)) {
        NotImplemented_nid_no_patch(caller);
    }
    char16_t chunk[ChunkSize];
    for (std::int32_t offset = 0; offset < length;) {
        const std::int32_t count = length - offset < ChunkSize ? length - offset : ChunkSize;
        if (!CopyIn(chunk, array + offset, static_cast<std::size_t>(count) * sizeof(char16_t))) NotImplemented_nid_no_patch(caller);
        result.append(chunk, count);
        if (result.isBogus()) NotImplemented_nid_no_patch(caller);
        offset += count;
    }
}

extern "C" {

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString6lengthEv_nid_postfix(const void* self) {
    return GuestText(self).Length();
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString9getLengthEv_nid_postfix(const void* self) {
    return GuestText(self).Length();
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString14hasShortLengthEv_nid_postfix(const void* self) {
    return GuestText(self).Short();
}

char16_t APS5_VABI _ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(const void* self, std::int32_t offset) {
    return GuestText(self).Unit(offset);
}

char16_t APS5_VABI _ZNK6icu_6813UnicodeString9getCharAtEi_nid_postfix(const void* self, std::int32_t offset) {
    return GuestText(self).Unit(offset);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString8char32AtEi_nid_postfix(const void* self, std::int32_t offset) {
    return GuestText(self).Point(offset);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11getChar32AtEi_nid_postfix(const void* self, std::int32_t offset) {
    return GuestText(self).Point(offset);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(const void* self, std::int32_t offset) {
    GuestText text(self);
    if (offset < 0 || offset >= text.Length()) return 0;
    return offset - text.Interior(offset);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString14getChar32LimitEi_nid_postfix(const void* self, std::int32_t offset) {
    GuestText text(self);
    if (offset < 0 || offset >= text.Length()) return text.Length();
    return offset + text.Interior(offset);
}

void APS5_VABI _ZNK6icu_6813UnicodeString9doExtractEiiPDsi_nid_postfix(const void* self, std::int32_t start, std::int32_t length,
    char16_t* destination, std::int32_t offset) {
    const auto text = ReadGuest(self, __func__);
    start = std::clamp(start, 0, text.length());
    length = std::clamp(length, 0, text.length() - start);
    if (length == 0) return;
    const auto address = reinterpret_cast<std::uintptr_t>(destination);
    const auto delta = static_cast<std::int64_t>(offset) * 2;
    if (!destination || (delta < 0 ? address < static_cast<std::uintptr_t>(-delta) : address > UINTPTR_MAX - delta)) APS5_INVALID_ARG_EX;
    Icu::StoreGuestUnits(reinterpret_cast<char16_t*>(address + delta), text.getBuffer() + start, length, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11moveIndex32Eii_nid_postfix(const void* self, std::int32_t offset, std::int32_t delta) {
    return GuestText(self).Move(offset, delta);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11countChar32Eii_nid_postfix(const void* self, std::int32_t start, std::int32_t size) {
    return GuestText(self).Count(start, size, INT32_MAX);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString17hasMoreChar32ThanEiii_nid_postfix(const void* self, std::int32_t start, std::int32_t size, std::int32_t number) {
    return GuestText(self).Count(start, size, number) > number;
}

void APS5_VABI _ZNK6icu_6813UnicodeString8pinIndexERi_nid_postfix(const void* self, std::int32_t* index) {
    std::int32_t original = 0;
    if (!CopyIn(&original, index, sizeof(original))) APS5_INVALID_ARG_EX;
    const auto pinned = std::clamp(original, 0, GuestText(self).Length());
    if (original != pinned && !GuestCopyOut_nid_no_patch(index, &pinned, sizeof(pinned))) APS5_INVALID_ARG_EX;
}

void APS5_VABI _ZNK6icu_6813UnicodeString10pinIndicesERiS1__nid_postfix(const void* self, std::int32_t* start, std::int32_t* size) {
    GuestText text(self);
    std::int32_t first = 0;
    std::int32_t count = 0;
    if (!CopyIn(&first, start, sizeof(first)) || !CopyIn(&count, size, sizeof(count))) APS5_INVALID_ARG_EX;
    const auto initialFirst = first;
    const auto initialCount = count;
    text.Pin(first, count);
    if (start != size && first != initialFirst && !GuestCopyOut_nid_no_patch(start, &first, sizeof(first))) APS5_INVALID_ARG_EX;
    if (count != initialCount && !GuestCopyOut_nid_no_patch(size, &count, sizeof(count))) APS5_INVALID_ARG_EX;
}

std::int32_t APS5_VABI uhash_hashUnicodeString_nid_postfix(Icu::Element key) {
    if (!key.pointer) return 0;
    return ReadGuest(key.pointer, __func__).hashCode();
}

std::int32_t APS5_VABI uhash_hashCaselessUnicodeString_nid_postfix(Icu::Element key) {
    if (!key.pointer) return 0;
    return ReadGuest(key.pointer, __func__).foldCase().hashCode();
}

std::int8_t APS5_VABI uhash_compareUnicodeString_nid_postfix(Icu::Element left, Icu::Element right) {
    if (left.pointer == right.pointer) return 1;
    if (!left.pointer || !right.pointer) return 0;
    return ReadGuest(left.pointer, __func__) == ReadGuest(right.pointer, __func__);
}

std::int8_t APS5_VABI uhash_compareCaselessUnicodeString_nid_postfix(Icu::Element left, Icu::Element right) {
    if (left.pointer == right.pointer) return 1;
    if (!left.pointer || !right.pointer) return 0;
    return ReadGuest(left.pointer, __func__).caseCompare(ReadGuest(right.pointer, __func__), U_FOLD_CASE_DEFAULT) == 0;
}

}
