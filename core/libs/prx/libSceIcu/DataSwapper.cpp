// Derived from icu4c/source/common/udataswp.cpp and uinvchar.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2).
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/udataswp.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uinvchar.cpp
//
// The notice of udataswp.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.
//
// The notice of uinvchar.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2010, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstring>

static_assert(sizeof(Icu::DataSwapper) == sizeof(UDataSwapper));
static_assert(alignof(Icu::DataSwapper) == alignof(UDataSwapper));
static_assert(offsetof(Icu::DataSwapper, inIsBigEndian) == offsetof(UDataSwapper, inIsBigEndian));
static_assert(offsetof(Icu::DataSwapper, inCharset) == offsetof(UDataSwapper, inCharset));
static_assert(offsetof(Icu::DataSwapper, outIsBigEndian) == offsetof(UDataSwapper, outIsBigEndian));
static_assert(offsetof(Icu::DataSwapper, outCharset) == offsetof(UDataSwapper, outCharset));
static_assert(offsetof(Icu::DataSwapper, readUInt16) == offsetof(UDataSwapper, readUInt16));
static_assert(offsetof(Icu::DataSwapper, readUInt32) == offsetof(UDataSwapper, readUInt32));
static_assert(offsetof(Icu::DataSwapper, compareInvChars) == offsetof(UDataSwapper, compareInvChars));
static_assert(offsetof(Icu::DataSwapper, writeUInt16) == offsetof(UDataSwapper, writeUInt16));
static_assert(offsetof(Icu::DataSwapper, writeUInt32) == offsetof(UDataSwapper, writeUInt32));
static_assert(offsetof(Icu::DataSwapper, swapArray16) == offsetof(UDataSwapper, swapArray16));
static_assert(offsetof(Icu::DataSwapper, swapArray32) == offsetof(UDataSwapper, swapArray32));
static_assert(offsetof(Icu::DataSwapper, swapArray64) == offsetof(UDataSwapper, swapArray64));
static_assert(offsetof(Icu::DataSwapper, swapInvChars) == offsetof(UDataSwapper, swapInvChars));
static_assert(offsetof(Icu::DataSwapper, printError) == offsetof(UDataSwapper, printError));
static_assert(offsetof(Icu::DataSwapper, printErrorContext) == offsetof(UDataSwapper, printErrorContext));
static_assert(sizeof(DataHeader) == 24);
static_assert(sizeof(UDataInfo) == 20);

namespace {

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int8_t GuestIsBigEndian = 0;
constexpr std::uint8_t AsciiFamily = 0;
constexpr std::uint8_t EbcdicFamily = 1;
constexpr std::uint8_t MagicFirst = 0xda;
constexpr std::uint8_t MagicSecond = 0x27;

constexpr std::uint8_t AsciiFromEbcdicTable[256] = {
    0x00, 0x01, 0x02, 0x03, 0x00, 0x09, 0x00, 0x7f, 0x00, 0x00, 0x00, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x00, 0x0a, 0x08, 0x00, 0x18, 0x19, 0x00, 0x00, 0x1c, 0x1d, 0x1e, 0x1f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x17, 0x1b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x06, 0x07,
    0x00, 0x00, 0x16, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x14, 0x15, 0x00, 0x1a,
    0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2e, 0x3c, 0x28, 0x2b, 0x7c,
    0x26, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x24, 0x2a, 0x29, 0x3b, 0x5e,
    0x2d, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2c, 0x25, 0x5f, 0x3e, 0x3f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60, 0x3a, 0x23, 0x40, 0x27, 0x3d, 0x22,
    0x00, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f, 0x70, 0x71, 0x72, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x7e, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x00, 0x00, 0x00, 0x5b, 0x00, 0x00,
    0x5e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5b, 0x5d, 0x00, 0x5d, 0x00, 0x00,
    0x7b, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x7d, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x50, 0x51, 0x52, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x5c, 0x00, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

constexpr std::uint8_t EbcdicFromAsciiTable[256] = {
    0x00, 0x01, 0x02, 0x03, 0x37, 0x2d, 0x2e, 0x2f, 0x16, 0x05, 0x00, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x3c, 0x3d, 0x32, 0x26, 0x18, 0x19, 0x3f, 0x27, 0x1c, 0x1d, 0x1e, 0x1f,
    0x40, 0x00, 0x7f, 0x00, 0x00, 0x6c, 0x50, 0x7d, 0x4d, 0x5d, 0x5c, 0x4e, 0x6b, 0x60, 0x4b, 0x61,
    0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0x7a, 0x5e, 0x4c, 0x7e, 0x6e, 0x6f,
    0x00, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6,
    0xd7, 0xd8, 0xd9, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0x00, 0x00, 0x00, 0x00, 0x6d,
    0x00, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96,
    0x97, 0x98, 0x99, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0x00, 0x00, 0x00, 0x00, 0x07,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

constexpr std::uint32_t InvariantChars[4] = {0xfffffbff, 0xffffffe5, 0x87fffffe, 0x87fffffe};

constexpr std::size_t PageSize = 0x1000;

void Read(void* destination, const void* source, std::size_t bytes) {
    if (bytes != 0 && !GuestCopyIn_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch("UDataSwapper");
}

void Write(void* destination, const void* source, std::size_t bytes) {
    if (bytes != 0 && !GuestCopyOut_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch("UDataSwapper");
}

template<class T>
T Load(const T* source) {
    T value;
    Read(&value, source, sizeof(T));
    return value;
}

template<class T>
void Store(void* destination, T value) {
    Write(destination, &value, sizeof(T));
}

template<class T>
std::size_t UnitsInPage(const T* source) {
    const auto room = (PageSize - reinterpret_cast<std::uintptr_t>(source) % PageSize) / sizeof(T);
    return std::max<std::size_t>(room, 1);
}

template<class T>
std::int32_t TextLength(const T* text, std::int32_t limit) {
    std::array<T, PageSize / sizeof(T)> block;
    std::int32_t length = 0;
    while (length < limit) {
        const auto count = std::min(UnitsInPage(text + length), static_cast<std::size_t>(limit - length));
        Read(block.data(), text + length, count * sizeof(T));
        auto* const end = block.data() + count;
        const auto* const found = std::find(block.data(), end, T{});
        length += static_cast<std::int32_t>(found - block.data());
        if (found != end) break;
    }
    return length;
}

bool IsInvariant(std::uint32_t character) {
    return character <= 0x7f && (InvariantChars[character >> 5] & (std::uint32_t{1} << (character & 0x1f))) != 0;
}

bool Failed(const std::int32_t* status) {
    return !status || Load(status) > 0;
}

std::uint16_t SwapUInt16(std::uint16_t value) {
    return static_cast<std::uint16_t>((value << 8) | (value >> 8));
}

std::uint32_t SwapUInt32(std::uint32_t value) {
    return (value << 24) | ((value << 8) & 0xff0000) | ((value >> 8) & 0xff00) | (value >> 24);
}

std::uint64_t SwapUInt64(std::uint64_t value) {
    return (value << 56) | ((value & 0xff00) << 40) | ((value & 0xff0000) << 24) | ((value & 0xff000000) << 8) |
           ((value >> 8) & 0xff000000) | ((value >> 24) & 0xff0000) | ((value >> 40) & 0xff00) | (value >> 56);
}

bool ArrayArguments(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length, const void* outData,
                    std::int32_t unitMask, std::int32_t* status) {
    if (Failed(status)) return false;
    if (!swapper || !inData || length < 0 || (length & unitMask) != 0 || !outData) {
        Store(status, Icu::IllegalArgument);
        return false;
    }
    return true;
}

bool CharArguments(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length, const void* outData,
                   std::int32_t* status) {
    if (Failed(status)) return false;
    if (!swapper || !inData || length < 0 || (length > 0 && !outData)) {
        Store(status, Icu::IllegalArgument);
        return false;
    }
    return true;
}

template<class T, class TSwap>
std::int32_t SwapArray(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length, void* outData,
                       std::int32_t* status, TSwap swap) {
    if (!ArrayArguments(swapper, inData, length, outData, sizeof(T) - 1, status)) return 0;
    const auto* const source = static_cast<const char*>(inData);
    auto* const destination = static_cast<char*>(outData);
    std::array<T, PageSize / sizeof(T)> block;
    const auto total = static_cast<std::size_t>(length);
    for (std::size_t offset = 0; offset < total;) {
        const auto bytes = std::min(total - offset, sizeof(block));
        Read(block.data(), source + offset, bytes);
        std::transform(block.begin(), block.begin() + static_cast<std::ptrdiff_t>(bytes / sizeof(T)), block.begin(), swap);
        Write(destination + offset, block.data(), bytes);
        offset += bytes;
    }
    return length;
}

std::int32_t APS5_VABI SwapArray16(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                   void* outData, std::int32_t* status) {
    return SwapArray<std::uint16_t>(swapper, inData, length, outData, status, SwapUInt16);
}

std::int32_t APS5_VABI SwapArray32(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                   void* outData, std::int32_t* status) {
    return SwapArray<std::uint32_t>(swapper, inData, length, outData, status, SwapUInt32);
}

std::int32_t APS5_VABI SwapArray64(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                   void* outData, std::int32_t* status) {
    return SwapArray<std::uint64_t>(swapper, inData, length, outData, status, SwapUInt64);
}

void CopyBytes(const void* inData, void* outData, std::size_t bytes) {
    if (inData == outData) return;
    std::array<char, PageSize> block;
    for (std::size_t offset = 0; offset < bytes;) {
        const auto count = std::min(bytes - offset, block.size());
        Read(block.data(), static_cast<const char*>(inData) + offset, count);
        Write(static_cast<char*>(outData) + offset, block.data(), count);
        offset += count;
    }
}

std::int32_t CopyArray(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length, void* outData,
                       std::int32_t unitMask, std::int32_t* status) {
    if (!ArrayArguments(swapper, inData, length, outData, unitMask, status)) return 0;
    CopyBytes(inData, outData, static_cast<std::size_t>(length));
    return length;
}

std::int32_t APS5_VABI CopyArray16(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                   void* outData, std::int32_t* status) {
    return CopyArray(swapper, inData, length, outData, 1, status);
}

std::int32_t APS5_VABI CopyArray32(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                   void* outData, std::int32_t* status) {
    return CopyArray(swapper, inData, length, outData, 3, status);
}

std::int32_t APS5_VABI CopyArray64(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                   void* outData, std::int32_t* status) {
    return CopyArray(swapper, inData, length, outData, 7, status);
}

std::uint16_t APS5_VABI ReadSwapUInt16(std::uint16_t value) {
    return SwapUInt16(value);
}

std::uint16_t APS5_VABI ReadDirectUInt16(std::uint16_t value) {
    return value;
}

std::uint32_t APS5_VABI ReadSwapUInt32(std::uint32_t value) {
    return SwapUInt32(value);
}

std::uint32_t APS5_VABI ReadDirectUInt32(std::uint32_t value) {
    return value;
}

void APS5_VABI WriteSwapUInt16(std::uint16_t* destination, std::uint16_t value) {
    Store(destination, SwapUInt16(value));
}

void APS5_VABI WriteDirectUInt16(std::uint16_t* destination, std::uint16_t value) {
    Store(destination, value);
}

void APS5_VABI WriteSwapUInt32(std::uint32_t* destination, std::uint32_t value) {
    Store(destination, SwapUInt32(value));
}

void APS5_VABI WriteDirectUInt32(std::uint32_t* destination, std::uint32_t value) {
    Store(destination, value);
}

template<class TConvert>
std::int32_t ConvertChars(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length, void* outData,
                          std::int32_t* status, const char* message, TConvert convert) {
    const auto* const source = static_cast<const std::uint8_t*>(inData);
    std::array<std::uint8_t, PageSize> block;
    for (std::int32_t offset = 0; offset < length;) {
        const auto count = std::min(UnitsInPage(source + offset), static_cast<std::size_t>(length - offset));
        Read(block.data(), source + offset, count);
        std::size_t converted = 0;
        while (converted < count && convert(block[converted])) ++converted;
        if (outData) Write(static_cast<std::uint8_t*>(outData) + offset, block.data(), converted);
        offset += static_cast<std::int32_t>(converted);
        if (converted < count) {
            udata_printError_nid_postfix(swapper, message, length, offset);
            Store(status, Icu::InvalidCharacter);
            return 0;
        }
    }
    return length;
}

template<class TConvert>
std::int32_t CopyChars(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length, void* outData,
                       std::int32_t* status, const char* message, TConvert convert) {
    if (ConvertChars(swapper, inData, length, nullptr, status, message, convert) != length) return 0;
    CopyBytes(inData, outData, static_cast<std::size_t>(length));
    return length;
}

bool EbcdicCharacter(std::uint8_t& character) {
    if (!IsInvariant(character)) return false;
    character = EbcdicFromAsciiTable[character];
    return true;
}

std::int32_t APS5_VABI EbcdicFromAscii(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                       void* outData, std::int32_t* status) {
    if (!CharArguments(swapper, inData, length, outData, status)) return 0;
    return ConvertChars(swapper, inData, length, outData, status,
        "uprv_ebcdicFromAscii() string[%d] contains a variant character in position %d\n", EbcdicCharacter);
}

std::int32_t APS5_VABI CopyAscii(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                 void* outData, std::int32_t* status) {
    if (!CharArguments(swapper, inData, length, outData, status)) return 0;
    return CopyChars(swapper, inData, length, outData, status,
        "uprv_copyFromAscii() string[%d] contains a variant character in position %d\n", IsInvariant);
}

bool EbcdicInvariant(std::uint8_t& character) {
    if (character == 0) return true;
    character = AsciiFromEbcdicTable[character];
    return character != 0 && IsInvariant(character);
}

std::int32_t APS5_VABI AsciiFromEbcdic(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                       void* outData, std::int32_t* status) {
    if (!CharArguments(swapper, inData, length, outData, status)) return 0;
    return ConvertChars(swapper, inData, length, outData, status,
        "uprv_asciiFromEbcdic() string[%d] contains a variant character in position %d\n", EbcdicInvariant);
}

std::int32_t APS5_VABI CopyEbcdic(const Icu::DataSwapper* swapper, const void* inData, std::int32_t length,
                                  void* outData, std::int32_t* status) {
    if (!CharArguments(swapper, inData, length, outData, status)) return 0;
    return CopyChars(swapper, inData, length, outData, status,
        "uprv_copyEbcdic() string[%d] contains a variant character in position %d\n", EbcdicInvariant);
}

std::int32_t FirstCharacter(std::uint8_t character, bool ebcdic) {
    if (!ebcdic) return IsInvariant(character) ? character : -1;
    if (character == 0) return 0;
    const std::int32_t mapped = AsciiFromEbcdicTable[character];
    return mapped != 0 && IsInvariant(static_cast<std::uint32_t>(mapped)) ? mapped : -1;
}

std::int32_t CompareInvariant(const char* outString, std::int32_t outLength, const char16_t* localString,
                              std::int32_t localLength, bool ebcdic) {
    if (!outString || outLength < -1 || !localString || localLength < -1) return 0;
    if (outLength < 0) outLength = TextLength(outString, INT32_MAX);
    if (localLength < 0) localLength = TextLength(localString, INT32_MAX);
    const std::int32_t common = std::min(outLength, localLength);
    std::array<char, PageSize / sizeof(char16_t)> outBlock;
    std::array<char16_t, PageSize / sizeof(char16_t)> localBlock;
    for (std::int32_t offset = 0; offset < common;) {
        const auto count = std::min({UnitsInPage(outString + offset), UnitsInPage(localString + offset), outBlock.size(),
                                     static_cast<std::size_t>(common - offset)});
        Read(outBlock.data(), outString + offset, count);
        Read(localBlock.data(), localString + offset, count * sizeof(char16_t));
        for (std::size_t index = 0; index < count; ++index) {
            const std::int32_t first = FirstCharacter(static_cast<std::uint8_t>(outBlock[index]), ebcdic);
            const std::int32_t second = IsInvariant(localBlock[index]) ? localBlock[index] : -2;
            if (first != second) return first - second;
        }
        offset += static_cast<std::int32_t>(count);
    }
    return outLength - localLength;
}

std::int32_t APS5_VABI CompareInvAscii(const Icu::DataSwapper*, const char* outString, std::int32_t outLength,
                                       const char16_t* localString, std::int32_t localLength) {
    return CompareInvariant(outString, outLength, localString, localLength, false);
}

std::int32_t APS5_VABI CompareInvEbcdic(const Icu::DataSwapper*, const char* outString, std::int32_t outLength,
                                        const char16_t* localString, std::int32_t localLength) {
    return CompareInvariant(outString, outLength, localString, localLength, true);
}

bool LooksLikeData(const DataHeader& header) {
    return header.dataHeader.magic1 == MagicFirst && header.dataHeader.magic2 == MagicSecond &&
           header.info.sizeofUChar == 2;
}

}

extern "C" {

std::int16_t APS5_VABI udata_readInt16_nid_postfix(const Icu::DataSwapper* swapper, std::int16_t value) {
    if (!swapper) APS5_INVALID_ARG_EX;
    return static_cast<std::int16_t>(Load(&swapper->readUInt16)(static_cast<std::uint16_t>(value)));
}

std::int32_t APS5_VABI udata_readInt32_nid_postfix(const Icu::DataSwapper* swapper, std::int32_t value) {
    if (!swapper) APS5_INVALID_ARG_EX;
    return static_cast<std::int32_t>(Load(&swapper->readUInt32)(static_cast<std::uint32_t>(value)));
}

std::int32_t APS5_VABI udata_swapInvStringBlock_nid_postfix(const Icu::DataSwapper* swapper, const void* inData,
                                                           std::int32_t length, void* outData, std::int32_t* status) {
    if (Failed(status)) return 0;
    if (!swapper || !inData || length < 0 || (length > 0 && !outData)) {
        Store(status, Icu::IllegalArgument);
        return 0;
    }
    const char* inChars = static_cast<const char*>(inData);
    std::array<char, PageSize> block;
    std::int32_t stringsLength = length;
    while (stringsLength > 0) {
        const auto ending = reinterpret_cast<std::uintptr_t>(inChars + stringsLength - 1) % PageSize + 1;
        const auto count = std::min(ending, static_cast<std::size_t>(stringsLength));
        const std::int32_t first = stringsLength - static_cast<std::int32_t>(count);
        Read(block.data(), inChars + first, count);
        while (stringsLength > first && block[static_cast<std::size_t>(stringsLength - first - 1)] != 0) --stringsLength;
        if (stringsLength > first) break;
    }
    Load(&swapper->swapInvChars)(swapper, inData, stringsLength, outData, status);
    CopyBytes(inChars + stringsLength, static_cast<char*>(outData) + stringsLength,
              static_cast<std::size_t>(length - stringsLength));
    return Load(status) <= 0 ? length : 0;
}

void APS5_VABI udata_printError_nid_postfix(const Icu::DataSwapper* swapper, const char* format, ...) {
    if (!swapper) APS5_INVALID_ARG_EX;
    const auto print = Load(&swapper->printError);
    if (!print) return;
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    print(Load(&swapper->printErrorContext), format, args);
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
}

std::int32_t APS5_VABI udata_swapDataHeader_nid_postfix(const Icu::DataSwapper* swapper, const void* inData,
                                                       std::int32_t length, void* outData, std::int32_t* status) {
    if (Failed(status)) return 0;
    if (!swapper || !inData || length < -1 || (length > 0 && !outData)) {
        Store(status, Icu::IllegalArgument);
        return 0;
    }
    const auto* header = static_cast<const DataHeader*>(inData);
    const bool complete = length < 0 || length >= static_cast<std::int32_t>(sizeof(DataHeader));
    const DataHeader local = complete ? Load(header) : DataHeader{};
    if (!LooksLikeData(local)) {
        udata_printError_nid_postfix(swapper, "udata_swapDataHeader(): initial bytes do not look like ICU data\n");
        Store(status, Icu::UnsupportedError);
        return 0;
    }
    const auto readUInt16 = Load(&swapper->readUInt16);
    const std::uint16_t headerSize = readUInt16(local.dataHeader.headerSize);
    std::uint16_t infoSize = readUInt16(local.info.size);
    if (headerSize < sizeof(DataHeader) || infoSize < sizeof(UDataInfo) ||
        headerSize < (sizeof(local.dataHeader) + infoSize) || (length >= 0 && length < headerSize)) {
        udata_printError_nid_postfix(swapper,
            "udata_swapDataHeader(): header size mismatch - headerSize %d infoSize %d length %d\n", headerSize,
            infoSize, length);
        Store(status, IndexOutOfBounds);
        return 0;
    }
    if (length > 0) {
        CopyBytes(inData, outData, headerSize);
        auto* outHeader = static_cast<DataHeader*>(outData);
        Store(&outHeader->info.isBigEndian, Load(&swapper->outIsBigEndian));
        Store(&outHeader->info.charsetFamily, Load(&swapper->outCharset));
        const auto swapArray16 = Load(&swapper->swapArray16);
        swapArray16(swapper, &header->dataHeader.headerSize, 2, &outHeader->dataHeader.headerSize, status);
        swapArray16(swapper, &header->info.size, 4, &outHeader->info.size, status);
        infoSize = static_cast<std::uint16_t>(infoSize + sizeof(local.dataHeader));
        const char* text = static_cast<const char*>(inData) + infoSize;
        length = TextLength(text, headerSize - infoSize);
        Load(&swapper->swapInvChars)(swapper, text, length, static_cast<char*>(outData) + infoSize, status);
    }
    return headerSize;
}

Icu::DataSwapper* APS5_VABI udata_openSwapper_nid_postfix(std::int8_t inIsBigEndian, std::uint8_t inCharset,
                                                         std::int8_t outIsBigEndian, std::uint8_t outCharset,
                                                         std::int32_t* status) {
    if (Failed(status)) return nullptr;
    if (inCharset > EbcdicFamily || outCharset > EbcdicFamily) {
        Store(status, Icu::IllegalArgument);
        return nullptr;
    }
    auto* swapper = static_cast<Icu::DataSwapper*>(uprv_malloc_nid_postfix(sizeof(Icu::DataSwapper)));
    if (!swapper) {
        Store(status, MemoryAllocationError);
        return nullptr;
    }
    Icu::DataSwapper value{};
    value.inIsBigEndian = inIsBigEndian;
    value.inCharset = inCharset;
    value.outIsBigEndian = outIsBigEndian;
    value.outCharset = outCharset;
    value.readUInt16 = inIsBigEndian == GuestIsBigEndian ? ReadDirectUInt16 : ReadSwapUInt16;
    value.readUInt32 = inIsBigEndian == GuestIsBigEndian ? ReadDirectUInt32 : ReadSwapUInt32;
    value.writeUInt16 = outIsBigEndian == GuestIsBigEndian ? WriteDirectUInt16 : WriteSwapUInt16;
    value.writeUInt32 = outIsBigEndian == GuestIsBigEndian ? WriteDirectUInt32 : WriteSwapUInt32;
    value.compareInvChars = outCharset == AsciiFamily ? CompareInvAscii : CompareInvEbcdic;
    if (inIsBigEndian == outIsBigEndian) {
        value.swapArray16 = CopyArray16;
        value.swapArray32 = CopyArray32;
        value.swapArray64 = CopyArray64;
    } else {
        value.swapArray16 = SwapArray16;
        value.swapArray32 = SwapArray32;
        value.swapArray64 = SwapArray64;
    }
    if (inCharset == AsciiFamily) {
        value.swapInvChars = outCharset == AsciiFamily ? CopyAscii : EbcdicFromAscii;
    } else {
        value.swapInvChars = outCharset == EbcdicFamily ? CopyEbcdic : AsciiFromEbcdic;
    }
    Store(swapper, value);
    return swapper;
}

Icu::DataSwapper* APS5_VABI udata_openSwapperForInputData_nid_postfix(const void* data, std::int32_t length,
                                                                     std::int8_t outIsBigEndian,
                                                                     std::uint8_t outCharset, std::int32_t* status) {
    if (Failed(status)) return nullptr;
    if (!data || (length >= 0 && length < static_cast<std::int32_t>(sizeof(DataHeader))) ||
        outCharset > EbcdicFamily) {
        Store(status, Icu::IllegalArgument);
        return nullptr;
    }
    const DataHeader header = Load(static_cast<const DataHeader*>(data));
    if (!LooksLikeData(header)) {
        Store(status, Icu::UnsupportedError);
        return nullptr;
    }
    const auto inIsBigEndian = static_cast<std::int8_t>(header.info.isBigEndian);
    const auto inCharset = static_cast<std::uint8_t>(header.info.charsetFamily);
    std::uint16_t headerSize = header.dataHeader.headerSize;
    std::uint16_t infoSize = header.info.size;
    if (inIsBigEndian != GuestIsBigEndian) {
        headerSize = SwapUInt16(headerSize);
        infoSize = SwapUInt16(infoSize);
    }
    if (headerSize < sizeof(DataHeader) || infoSize < sizeof(UDataInfo) ||
        headerSize < (sizeof(header.dataHeader) + infoSize) || (length >= 0 && length < headerSize)) {
        Store(status, Icu::UnsupportedError);
        return nullptr;
    }
    return udata_openSwapper_nid_postfix(inIsBigEndian, inCharset, outIsBigEndian, outCharset, status);
}

void APS5_VABI udata_closeSwapper_nid_postfix(Icu::DataSwapper* swapper) {
    IcuReleaseMemory_nid_no_patch(swapper);
}

}
