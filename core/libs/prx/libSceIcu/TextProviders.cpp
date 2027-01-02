// Derived from icu4c/source/common/utext.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2): the UnicodeString provider.
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utext.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//
//   Copyright (C) 2005-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/TextProviders.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libSceIcu/TerminateBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/utf16.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

UText* SetupUText(UText* text, std::int32_t extraSpace, std::int32_t* status, const char* caller);

namespace {

constexpr std::int32_t ProviderStableChunks = 1 << 2;
constexpr std::int32_t ProviderOwnsText = 1 << 5;
constexpr std::int32_t IndexOutOfBounds = 8;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackBufferOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t ArrayOffset = 24;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr int LengthShift = 5;

bool FailedStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    std::int32_t incoming = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&incoming, status, sizeof(incoming));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
    return incoming > 0;
}

void StoreStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
}

template <typename T>
T Field(const void* string, std::size_t offset, const char* caller) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, static_cast<const unsigned char*>(string) + offset, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

std::int16_t Flags(const void* string, const char* caller) {
    return Field<std::int16_t>(string, FlagsOffset, caller);
}

std::int32_t Length(const void* string, const char* caller) {
    const std::int16_t flags = Flags(string, caller);
    return flags >= 0 ? flags >> LengthShift : Field<std::int32_t>(string, LongLengthOffset, caller);
}

const char16_t* ArrayStart(const void* string, const char* caller) {
    if (Flags(string, caller) & UsingStackBuffer) {
        return reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(string) + StackBufferOffset);
    }
    return Field<const char16_t*>(string, ArrayOffset, caller);
}

const char16_t* Buffer(const void* string, const char* caller) {
    if (Flags(string, caller) & (IsBogus | OpenGetBuffer)) return nullptr;
    return ArrayStart(string, caller);
}

std::int32_t Char32Start(const void* string, std::int32_t offset, const char* caller) {
    if (static_cast<std::uint32_t>(offset) >= static_cast<std::uint32_t>(Length(string, caller))) return 0;
    const char16_t* array = ArrayStart(string, caller);
    U16_SET_CP_START(array, 0, offset);
    return offset;
}

std::int32_t PinIndex(std::int64_t& index, std::int64_t limit) {
    if (index < 0) {
        index = 0;
    } else if (index > limit) {
        index = limit;
    }
    return static_cast<std::int32_t>(index);
}

UText* APS5_VABI UnicodeStringClone_nid_no_patch(UText* destination, const UText* source, std::int8_t deep, std::int32_t* status) {
    destination = Icu::ShallowCloneText_nid_no_patch(destination, source, status);
    if (deep != 0 && !FailedStatus(status, "utext_clone_nid_postfix")) NotImplemented_nid_no_patch("utext_clone: deep clone of a UnicodeString text");
    return destination;
}

void APS5_VABI UnicodeStringClose_nid_no_patch(UText* text) {
    if (text->providerProperties & ProviderOwnsText) NotImplemented_nid_no_patch("utext_close: owned UnicodeString");
}

std::int64_t APS5_VABI UnicodeStringLength_nid_no_patch(UText* text) {
    return Length(text->context, "utext_nativeLength_nid_postfix");
}

std::int8_t APS5_VABI UnicodeStringAccess_nid_no_patch(UText* text, std::int64_t index, std::int8_t forward) {
    const std::int32_t length = text->chunkLength;
    text->chunkOffset = PinIndex(index, length);
    return static_cast<std::int8_t>((forward != 0 && index < length) || (forward == 0 && index > 0));
}

std::int32_t APS5_VABI UnicodeStringExtract_nid_no_patch(UText* text, std::int64_t start, std::int64_t limit, char16_t* destination,
    std::int32_t destinationCapacity, std::int32_t* status) {
    constexpr const char* caller = "utext_extract_nid_postfix";
    const void* string = text->context;
    std::int32_t length = Length(string, caller);
    if (FailedStatus(status, caller)) return 0;
    if (destinationCapacity < 0 || (destination == nullptr && destinationCapacity > 0)) StoreStatus(status, Icu::IllegalArgument, caller);
    if (start < 0 || start > limit) {
        StoreStatus(status, IndexOutOfBounds, caller);
        return 0;
    }
    const std::int32_t start32 = start < length ? Char32Start(string, static_cast<std::int32_t>(start), caller) : length;
    const std::int32_t limit32 = limit < length ? Char32Start(string, static_cast<std::int32_t>(limit), caller) : length;
    length = limit32 - start32;
    if (destinationCapacity > 0 && destination != nullptr) {
        std::int32_t trimmedLength = length;
        if (trimmedLength > destinationCapacity) trimmedLength = destinationCapacity;
        const char16_t* array = ArrayStart(string, caller);
        if (trimmedLength > 0 && array + start32 != destination) {
            const auto count = static_cast<std::size_t>(trimmedLength);
            std::vector<char16_t> units(count);
            const int savedErrno = errno;
            const bool copied = GuestCopyIn_nid_no_patch(units.data(), array + start32, count * sizeof(char16_t)) &&
                GuestCopyOut_nid_no_patch(destination, units.data(), count * sizeof(char16_t));
            errno = savedErrno;
            if (!copied) GuestFault_nid_no_patch(caller);
        }
        text->chunkOffset = start32 + trimmedLength;
    } else {
        text->chunkOffset = start32;
    }
    if (status == nullptr) {
        u_terminateUChars_nid_postfix(destination, destinationCapacity, length, nullptr);
    } else {
        std::int32_t incoming = 0;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&incoming, status, sizeof(incoming));
        errno = savedErrno;
        if (!copied) GuestFault_nid_no_patch(caller);
        std::int32_t local = incoming;
        u_terminateUChars_nid_postfix(destination, destinationCapacity, length, &local);
        if (local != incoming) StoreStatus(status, local, caller);
    }
    return length;
}

std::int32_t APS5_VABI UnicodeStringReplace_nid_no_patch(UText*, std::int64_t, std::int64_t, const char16_t*, std::int32_t, std::int32_t*) {
    NotImplemented_nid_no_patch("utext_replace: UnicodeString text");
}

void APS5_VABI UnicodeStringCopy_nid_no_patch(UText*, std::int64_t, std::int64_t, std::int64_t, std::int8_t, std::int32_t*) {
    NotImplemented_nid_no_patch("utext_copy: UnicodeString text");
}

const UTextFuncs StringFunctions = {
    sizeof(UTextFuncs),
    0,
    0,
    0,
    UnicodeStringClone_nid_no_patch,
    UnicodeStringLength_nid_no_patch,
    UnicodeStringAccess_nid_no_patch,
    UnicodeStringExtract_nid_no_patch,
    UnicodeStringReplace_nid_no_patch,
    UnicodeStringCopy_nid_no_patch,
    nullptr,
    nullptr,
    UnicodeStringClose_nid_no_patch,
    nullptr,
    nullptr,
    nullptr,
};

}

extern "C" {

UText* APS5_VABI utext_openConstUnicodeString_nid_postfix(UText* text, const void* string, std::int32_t* status) {
    if (!FailedStatus(status, __func__)) {
        if (string == nullptr) GuestFault_nid_no_patch(__func__);
        if (Flags(string, __func__) & IsBogus) {
            utext_openUChars_nid_postfix(text, nullptr, 0, status);
            StoreStatus(status, Icu::IllegalArgument, __func__);
            return text;
        }
    }
    text = SetupUText(text, 0, status, __func__);
    if (!FailedStatus(status, __func__)) {
        const auto store = [caller = __func__]<typename T>(T* destination, const T& value) {
            if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(caller);
        };
        const auto length = Length(string, __func__);
        const auto* funcs = &StringFunctions;
        const std::int32_t props = ProviderStableChunks;
        const auto* contents = Buffer(string, __func__);
        const std::int64_t zero = 0;
        const std::int64_t limit = length;
        store(&text->pFuncs, funcs);
        store(&text->context, string);
        store(&text->providerProperties, props);
        store(&text->chunkContents, contents);
        store(&text->chunkLength, length);
        store(&text->chunkNativeStart, zero);
        store(&text->chunkNativeLimit, limit);
        store(&text->nativeIndexingLimit, length);
    }
    return text;
}

}
