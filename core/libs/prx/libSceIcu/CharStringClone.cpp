// Derived from icu4c/source/common/charstr.cpp and cmemory.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/charstr.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/cmemory.h
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2015, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (C) 1997-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/CharStringClone.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace {

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t StackCapacity = 40;
constexpr std::size_t CopyChunk = 4096;

struct StackArray {
    char* data;
    std::int32_t capacity;
    std::int8_t needToRelease;
    char stackArray[StackCapacity];
};

struct CharString {
    StackArray buffer;
    std::int32_t length;
};

static_assert(sizeof(StackArray) == 56 && offsetof(StackArray, capacity) == 8 && offsetof(StackArray, needToRelease) == 12 &&
              offsetof(StackArray, stackArray) == 13);
static_assert(sizeof(CharString) == 64 && offsetof(CharString, length) == 56);

struct UprvFree {
    void operator()(char* memory) const {
        uprv_free_nid_postfix(memory);
    }
};

using Block = std::unique_ptr<char, UprvFree>;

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

}

extern "C" {

char* APS5_VABI _ZNK6icu_6810CharString9cloneDataER10UErrorCode_nid_postfix(const void* self, std::int32_t* status) {
    if (Read<std::int32_t>(status, __func__) > 0) return nullptr;
    const auto string = Read<CharString>(self, __func__);
    const auto size = static_cast<std::size_t>(static_cast<std::int32_t>(static_cast<std::uint32_t>(string.length) + 1));
    Block copy(static_cast<char*>(uprv_malloc_nid_postfix(size)));
    if (!copy) {
        Write(status, MemoryAllocationError, __func__);
        return nullptr;
    }
    Copy(copy.get(), string.buffer.data, size, __func__);
    return copy.release();
}

char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE13orphanOrCloneEiRi_nid_postfix(void* self, std::int32_t length,
                                                                                    std::int32_t* resultCapacity) {
    const auto array = Read<StackArray>(self, __func__);
    Block clone;
    if (!array.needToRelease) {
        if (length <= 0) return nullptr;
        length = std::min(length, array.capacity);
        clone.reset(static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(length))));
        if (!clone) return nullptr;
        Copy(clone.get(), array.data, static_cast<std::size_t>(length), __func__);
    }
    Write(resultCapacity, length, __func__);
    Write(At(self, offsetof(StackArray, data)), static_cast<char*>(At(self, offsetof(StackArray, stackArray))), __func__);
    Write(At(self, offsetof(StackArray, capacity)), StackCapacity, __func__);
    Write(At(self, offsetof(StackArray, needToRelease)), std::int8_t{0}, __func__);
    return array.needToRelease ? array.data : clone.release();
}

}
