#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>
#include <cstdint>

namespace Jsc::WtfAbi {

struct UText;

using UTextClone = UText* (APS5_VABI*)(UText* destination, const UText* source, std::int8_t deep, std::int32_t* status);
using UTextNativeLength = std::int64_t (APS5_VABI*)(UText* text);
using UTextAccess = std::int8_t (APS5_VABI*)(UText* text, std::int64_t nativeIndex, std::int8_t forward);
using UTextExtract = std::int32_t (APS5_VABI*)(UText* text, std::int64_t nativeStart, std::int64_t nativeLimit, char16_t* destination,
                                                std::int32_t destinationCapacity, std::int32_t* status);
using UTextMapOffsetToNative = std::int64_t (APS5_VABI*)(const UText* text);
using UTextMapNativeIndexToUTF16 = std::int32_t (APS5_VABI*)(const UText* text, std::int64_t nativeIndex);
using UTextClose = void (APS5_VABI*)(UText* text);

struct UTextFuncs {
    std::int32_t tableSize;
    std::int32_t reserved1;
    std::int32_t reserved2;
    std::int32_t reserved3;
    UTextClone clone;
    UTextNativeLength nativeLength;
    UTextAccess access;
    UTextExtract extract;
    const void* replace;
    const void* copy;
    UTextMapOffsetToNative mapOffsetToNative;
    UTextMapNativeIndexToUTF16 mapNativeIndexToUTF16;
    UTextClose close;
    const void* spare1;
    const void* spare2;
    const void* spare3;
};

struct UText {
    std::uint32_t magic;
    std::int32_t flags;
    std::int32_t providerProperties;
    std::int32_t sizeOfStruct;
    std::int64_t chunkNativeLimit;
    std::int32_t extraSize;
    std::int32_t nativeIndexingLimit;
    std::int64_t chunkNativeStart;
    std::int32_t chunkOffset;
    std::int32_t chunkLength;
    const char16_t* chunkContents;
    const UTextFuncs* pFuncs;
    void* pExtra;
    const void* context;
    const void* p;
    const void* q;
    const void* r;
    void* privP;
    std::int64_t a;
    std::int32_t b;
    std::int32_t c;
    std::int64_t privA;
    std::int32_t privB;
    std::int32_t privC;
};

constexpr int UTextWithBufferInlineCapacity = 16;

struct UTextWithBuffer {
    UText text;
    char16_t buffer[UTextWithBufferInlineCapacity];
};

constexpr std::uint32_t UTextMagic = 0x345ad82c;
constexpr std::int32_t UTextHeapAllocated = 1;
constexpr std::int32_t UTextExtraHeapAllocated = 2;
constexpr std::int32_t UTextOpen = 4;

static_assert(sizeof(UTextFuncs) == 112);
static_assert(alignof(UTextFuncs) == 8);
static_assert(offsetof(UTextFuncs, tableSize) == 0);
static_assert(offsetof(UTextFuncs, reserved3) == 12);
static_assert(offsetof(UTextFuncs, clone) == 16);
static_assert(offsetof(UTextFuncs, nativeLength) == 24);
static_assert(offsetof(UTextFuncs, access) == 32);
static_assert(offsetof(UTextFuncs, extract) == 40);
static_assert(offsetof(UTextFuncs, replace) == 48);
static_assert(offsetof(UTextFuncs, copy) == 56);
static_assert(offsetof(UTextFuncs, mapOffsetToNative) == 64);
static_assert(offsetof(UTextFuncs, mapNativeIndexToUTF16) == 72);
static_assert(offsetof(UTextFuncs, close) == 80);
static_assert(offsetof(UTextFuncs, spare3) == 104);
static_assert(sizeof(UText) == 144);
static_assert(alignof(UText) == 8);
static_assert(offsetof(UText, magic) == 0);
static_assert(offsetof(UText, flags) == 4);
static_assert(offsetof(UText, providerProperties) == 8);
static_assert(offsetof(UText, sizeOfStruct) == 12);
static_assert(offsetof(UText, chunkNativeLimit) == 16);
static_assert(offsetof(UText, extraSize) == 24);
static_assert(offsetof(UText, nativeIndexingLimit) == 28);
static_assert(offsetof(UText, chunkNativeStart) == 32);
static_assert(offsetof(UText, chunkOffset) == 40);
static_assert(offsetof(UText, chunkLength) == 44);
static_assert(offsetof(UText, chunkContents) == 48);
static_assert(offsetof(UText, pFuncs) == 56);
static_assert(offsetof(UText, pExtra) == 64);
static_assert(offsetof(UText, context) == 72);
static_assert(offsetof(UText, p) == 80);
static_assert(offsetof(UText, q) == 88);
static_assert(offsetof(UText, r) == 96);
static_assert(offsetof(UText, privP) == 104);
static_assert(offsetof(UText, a) == 112);
static_assert(offsetof(UText, b) == 120);
static_assert(offsetof(UText, c) == 124);
static_assert(offsetof(UText, privA) == 128);
static_assert(offsetof(UText, privB) == 136);
static_assert(offsetof(UText, privC) == 140);
static_assert(sizeof(UTextWithBuffer) == 176);
static_assert(alignof(UTextWithBuffer) == 8);
static_assert(offsetof(UTextWithBuffer, text) == 0);
static_assert(offsetof(UTextWithBuffer, buffer) == 144);

}  // namespace Jsc::WtfAbi

extern "C" {

Jsc::WtfAbi::UText* APS5_VABI _ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
    Jsc::WtfAbi::UTextWithBuffer* textWithBuffer, const std::uint8_t* string, unsigned length, std::int32_t* status);

}
