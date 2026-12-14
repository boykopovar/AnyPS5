// Derived from icu4c/source/common/bytesinkutil.cpp, charstr.cpp and cmemory.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytesinkutil.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/charstr.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/cmemory.h
//
// The upstream files' notice, verbatim:
//   © 2017 and later: Unicode, Inc. and others.
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2015, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (C) 1997-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/CharStringByteSinkObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace {

using Slot = const void*;

constexpr std::int32_t StackCapacity = 40;
constexpr std::size_t CopyChunk = 4096;

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct CharString {
    char* data;
    std::int32_t capacity;
    std::int8_t needToRelease;
    char stackArray[StackCapacity];
    std::int32_t length;
};

static_assert(sizeof(CharString) == 64 && offsetof(CharString, capacity) == 8 && offsetof(CharString, needToRelease) == 12 &&
              offsetof(CharString, stackArray) == 13 && offsetof(CharString, length) == 56);

struct Sink {
    const Slot* vtable;
    CharString* destination;
};

static_assert(sizeof(Sink) == 16 && offsetof(Sink, destination) == 8);

void* At(void* base, std::size_t offset) {
    return static_cast<unsigned char*>(base) + offset;
}

template <typename TObject>
TObject Read(const void* address, const char* caller) {
    TObject object{};
    if (!address || !GuestCopyIn_nid_no_patch(&object, address, sizeof(object))) GuestFault_nid_no_patch(caller);
    return object;
}

template <typename TObject>
void Write(void* address, const TObject& object, const char* caller) {
    if (!address || !GuestCopyOut_nid_no_patch(address, &object, sizeof(object))) GuestFault_nid_no_patch(caller);
}

template <typename TFunction>
Slot Entry(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

const Vtable<5>& Table() {
    static const Vtable<5> table{0,
                                 nullptr,
                                 {Entry(&_ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix), Entry(&_ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix),
                                  Entry(&_ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix),
                                  Entry(&_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix),
                                  Entry(&_ZN6icu_688ByteSink5FlushEv_nid_postfix)}};
    return table;
}

std::int32_t Sum(std::int32_t left, std::int32_t right) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
}

std::int32_t Difference(std::int32_t left, std::int32_t right) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) - static_cast<std::uint32_t>(right));
}

std::uintptr_t Address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

void Copy(void* destination, const void* source, std::size_t bytes, const char* caller) {
    unsigned char chunk[CopyChunk];
    for (std::size_t done = 0; done < bytes;) {
        const auto count = std::min(CopyChunk, bytes - done);
        if (!GuestCopyIn_nid_no_patch(chunk, static_cast<const unsigned char*>(source) + done, count) ||
            !GuestCopyOut_nid_no_patch(static_cast<unsigned char*>(destination) + done, chunk, count)) {
            GuestFault_nid_no_patch(caller);
        }
        done += count;
    }
}

std::int32_t Length(const char* text, const char* caller) {
    std::size_t length = 0;
    while (Read<char>(text + length, caller)) ++length;
    return static_cast<std::int32_t>(length);
}

CharString* Destination(void* sink, const char* caller) {
    return Read<CharString*>(At(sink, offsetof(Sink, destination)), caller);
}

bool Resize(CharString& string, std::int32_t capacity, std::int32_t length, const char* caller) {
    if (capacity <= 0) return false;
    auto* data = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(capacity)));
    if (!data) return false;
    if (length > 0) Copy(data, string.data, static_cast<std::size_t>(std::min({length, string.capacity, capacity})), caller);
    if (string.needToRelease) uprv_free_nid_postfix(string.data);
    string.data = data;
    string.capacity = capacity;
    string.needToRelease = 1;
    return true;
}

bool EnsureCapacity(CharString* self, CharString& string, std::int32_t capacity, std::int32_t hint, const char* caller) {
    if (capacity <= string.capacity) return true;
    if (hint == 0) hint = Sum(capacity, string.capacity);
    const auto kept = Sum(string.length, 1);
    if ((hint <= capacity || !Resize(string, hint, kept, caller)) && !Resize(string, capacity, kept, caller)) return false;
    Write(At(self, offsetof(CharString, data)), string.data, caller);
    Write(At(self, offsetof(CharString, capacity)), string.capacity, caller);
    Write(At(self, offsetof(CharString, needToRelease)), string.needToRelease, caller);
    return true;
}

void Terminate(CharString* self, CharString& string, std::int32_t added, const char* caller) {
    string.length = Sum(string.length, added);
    Write(string.data + string.length, '\0', caller);
    Write(At(self, offsetof(CharString, length)), string.length, caller);
}

void Store(CharString* self, const char* source, std::int32_t length, const char* caller) {
    auto string = Read<CharString>(self, caller);
    if (!EnsureCapacity(self, string, Sum(Sum(string.length, length), 1), 0, caller)) return;
    Copy(string.data + string.length, source, static_cast<std::size_t>(length), caller);
    Terminate(self, string, length, caller);
}

void AppendCopy(CharString* self, const char* source, std::int32_t length, const char* caller) {
    const auto needed = Sum(length, 1);
    if (needed <= StackCapacity) {
        if (length >= StackCapacity) GuestFault_nid_no_patch(caller);
        char copy[StackCapacity];
        Copy(copy, source, static_cast<std::size_t>(length), caller);
        Store(self, copy, length, caller);
        return;
    }
    const auto preferred = Sum(needed, StackCapacity);
    char* copy = preferred > needed ? static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(preferred))) : nullptr;
    if (!copy) copy = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(needed)));
    if (!copy) return;
    Copy(copy, source, static_cast<std::size_t>(length), caller);
    Store(self, copy, length, caller);
    uprv_free_nid_postfix(copy);
}

void Append(CharString* self, const char* source, std::int32_t length, const char* caller) {
    if (length < -1 || (!source && length != 0)) return;
    if (length < 0) length = Length(source, caller);
    if (length <= 0) return;
    auto string = Read<CharString>(self, caller);
    const auto start = Address(string.data);
    const auto end = Address(string.data + string.length);
    const auto room = Difference(string.capacity, string.length);
    if (Address(source) == end) {
        if (length < room) Terminate(self, string, length, caller);
        return;
    }
    if (start <= Address(source) && Address(source) < end && length >= room) {
        AppendCopy(self, source, length, caller);
        return;
    }
    Store(self, source, length, caller);
}

char* AppendBuffer(CharString* self, std::int32_t minimum, std::int32_t hint, std::int32_t& available, const char* caller) {
    auto string = Read<CharString>(self, caller);
    available = Difference(Difference(string.capacity, string.length), 1);
    if (available >= minimum) return string.data + string.length;
    if (EnsureCapacity(self, string, Sum(Sum(string.length, minimum), 1), Sum(Sum(string.length, hint), 1), caller)) {
        available = Difference(Difference(string.capacity, string.length), 1);
        return string.data + string.length;
    }
    available = 0;
    return nullptr;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(void* self, void* destination) {
    Write(self, Sink{Table().slots, static_cast<CharString*>(destination)}, __func__);
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkC2EPNS_10CharStringE_nid_postfix(void* self, void* destination) {
    Write(self, Sink{Table().slots, static_cast<CharString*>(destination)}, __func__);
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix(void* self) {
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6818CharStringByteSinkD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix(void* self, const char* bytes, std::int32_t length) {
    Append(Destination(self, __func__), bytes, length, __func__);
}

char* APS5_VABI _ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix(void* self, std::int32_t minimum, std::int32_t hint,
                                                                                  char* scratch, std::int32_t scratchCapacity,
                                                                                  std::int32_t* resultCapacity) {
    if (minimum < 1 || scratchCapacity < minimum) {
        Write(resultCapacity, std::int32_t{0}, __func__);
        return nullptr;
    }
    std::int32_t available = 0;
    char* buffer = AppendBuffer(Destination(self, __func__), minimum, hint, available, __func__);
    if (!buffer) {
        buffer = scratch;
        available = scratchCapacity;
    }
    Write(resultCapacity, available, __func__);
    return buffer;
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(std::int32_t c, void* sink) {
    const char bytes[2] = {static_cast<char>((c >> 6) | 0xc0), static_cast<char>((c & 0x3f) | 0x80)};
    Icu::AppendGuestSink(static_cast<Icu::LocaleByteSink*>(sink), std::string_view(bytes, sizeof(bytes)), __func__);
}

}
