// Derived from icu4c/source/common/locid.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locid.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/LocaleKeywords.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/StringEnumerationObject.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "charstr.h"
#include "ulocimp.h"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t InvalidFormatError = 3;
constexpr std::int32_t MemoryAllocationError = 7;

constexpr std::size_t StringEnumerationSize = 120;
constexpr std::size_t UnistrOffset = 8;
constexpr std::size_t StringFlagsOffset = 8;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::size_t NextSlot = 5;
constexpr std::size_t Slots = 11;

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct KeywordEnumeration {
    alignas(8) unsigned char base[StringEnumerationSize];
    char* keywords;
    char* current;
    std::int32_t length;
    alignas(8) unsigned char currUSKey[64];
};

static_assert(offsetof(KeywordEnumeration, keywords) == 120 && offsetof(KeywordEnumeration, current) == 128 &&
              offsetof(KeywordEnumeration, length) == 136 && offsetof(KeywordEnumeration, currUSKey) == 144 &&
              sizeof(KeywordEnumeration) == 208);

const char keywordEnumerationClassId = '\0';

char* NoKeywords() {
    return const_cast<char*>(&keywordEnumerationClassId);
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

template <typename TObject>
TObject ReadAt(const void* object, std::size_t offset, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    return Read<TObject>(static_cast<const unsigned char*>(object) + offset, caller);
}

template <typename TObject>
void WriteAt(void* object, std::size_t offset, const TObject& value, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    Write(static_cast<unsigned char*>(object) + offset, value, caller);
}

bool Failed(const std::int32_t* status, const char* caller) {
    return Read<std::int32_t>(status, caller) > 0;
}

std::int32_t Length(const char* text, const char* caller) {
    std::int32_t length = 0;
    while (Read<char>(text + length, caller) != 0) {
        if (length == std::numeric_limits<std::int32_t>::max()) GuestFault_nid_no_patch(caller);
        ++length;
    }
    return length;
}

std::vector<char> ReadBytes(const char* source, std::int32_t count, const char* caller) {
    std::vector<char> bytes(static_cast<std::size_t>(count));
    if (!bytes.empty() && !GuestCopyIn_nid_no_patch(bytes.data(), source, bytes.size())) GuestFault_nid_no_patch(caller);
    return bytes;
}

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

const Vtable<Slots>& KeywordTable();

void Construct(void* self, const Slot* vtable, const char* keys, std::int32_t keywordLength, std::int32_t currentIndex, std::int32_t* status,
               const char* caller) {
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    WriteAt(self, 0, vtable, caller);
    WriteAt(self, offsetof(KeywordEnumeration, keywords), NoKeywords(), caller);
    WriteAt(self, offsetof(KeywordEnumeration, current), NoKeywords(), caller);
    WriteAt(self, offsetof(KeywordEnumeration, length), std::int32_t{0}, caller);
    WriteAt(self, offsetof(KeywordEnumeration, currUSKey), ReadAt<Slot>(self, UnistrOffset, caller), caller);
    WriteAt(self, offsetof(KeywordEnumeration, currUSKey) + StringFlagsOffset, UsingStackBuffer, caller);
    if (Failed(status, caller) || keywordLength == 0) return;
    if (!keys || keywordLength < 0) {
        Write(status, IllegalArgumentError, caller);
        return;
    }
    auto* keywords = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(keywordLength) + 1));
    if (!keywords) {
        Write(status, MemoryAllocationError, caller);
        return;
    }
    if (!GuestCopyOut_nid_no_patch(keywords, keys, static_cast<std::size_t>(keywordLength))) GuestFault_nid_no_patch(caller);
    Write(keywords + keywordLength, '\0', caller);
    WriteAt(self, offsetof(KeywordEnumeration, keywords), keywords, caller);
    WriteAt(self, offsetof(KeywordEnumeration, current), keywords + currentIndex, caller);
    WriteAt(self, offsetof(KeywordEnumeration, length), keywordLength, caller);
}

void Destroy(void* self, const char* caller) {
    WriteAt(self, 0, KeywordTable().slots, caller);
    char* keywords = ReadAt<char*>(self, offsetof(KeywordEnumeration, keywords), caller);
    if (keywords != NoKeywords()) uprv_free_nid_postfix(keywords);
    _ZN6icu_6817StringEnumerationD2Ev_nid_postfix(self);
}

void APS5_VABI KeywordsDestructor(void* self) {
    Destroy(self, "KeywordEnumeration::~KeywordEnumeration");
}

void APS5_VABI KeywordsDeletingDestructor(void* self) {
    Destroy(self, "KeywordEnumeration::~KeywordEnumeration");
    uprv_free_nid_postfix(self);
}

const void* APS5_VABI KeywordsClassId(const void*) {
    return &keywordEnumerationClassId;
}

void* APS5_VABI KeywordsClone(const void* self) {
    constexpr const char* caller = "KeywordEnumeration::clone";
    std::int32_t status = 0;
    const char* keywords = ReadAt<char*>(self, offsetof(KeywordEnumeration, keywords), caller);
    const char* current = ReadAt<char*>(self, offsetof(KeywordEnumeration, current), caller);
    const auto length = ReadAt<std::int32_t>(self, offsetof(KeywordEnumeration, length), caller);
    void* copy = uprv_malloc_nid_postfix(sizeof(KeywordEnumeration));
    if (!copy) return nullptr;
    const std::vector<char> keys = ReadBytes(keywords, length > 0 ? length : 0, caller);
    Construct(copy, KeywordTable().slots, keys.data(), length, static_cast<std::int32_t>(current - keywords), &status, caller);
    return copy;
}

std::int32_t APS5_VABI KeywordsCount(const void* self, std::int32_t*) {
    constexpr const char* caller = "KeywordEnumeration::count";
    const char* keyword = ReadAt<char*>(self, offsetof(KeywordEnumeration, keywords), caller);
    std::int32_t result = 0;
    while (Read<char>(keyword, caller) != 0) {
        ++result;
        keyword += Length(keyword, caller) + 1;
    }
    return result;
}

const char* KeywordsNext(void* self, std::int32_t* resultLength, std::int32_t* status, const char* caller) {
    const char* current = ReadAt<char*>(self, offsetof(KeywordEnumeration, current), caller);
    if (!Failed(status, caller) && Read<char>(current, caller) != 0) {
        const std::int32_t length = Length(current, caller);
        WriteAt(self, offsetof(KeywordEnumeration, current), current + length + 1, caller);
        if (resultLength) Write(resultLength, length, caller);
        return current;
    }
    if (resultLength) Write(resultLength, std::int32_t{0}, caller);
    return nullptr;
}

const char* APS5_VABI KeywordsNextSlot(void* self, std::int32_t* resultLength, std::int32_t* status) {
    return KeywordsNext(self, resultLength, status, "KeywordEnumeration::next");
}

const void* APS5_VABI KeywordsStringNext(void* self, std::int32_t* status) {
    constexpr const char* caller = "KeywordEnumeration::snext";
    std::int32_t resultLength = 0;
    const auto* vtable = ReadAt<const Slot*>(self, 0, caller);
    const auto next = reinterpret_cast<const char*(APS5_VABI*)(void*, std::int32_t*, std::int32_t*)>(
        const_cast<void*>(Read<Slot>(vtable + NextSlot, caller)));
    if (!next) GuestFault_nid_no_patch(caller);
    const char* keyword = next(self, &resultLength, status);
    return _ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, keyword, resultLength, status);
}

void APS5_VABI KeywordsReset(void* self, std::int32_t*) {
    constexpr const char* caller = "KeywordEnumeration::reset";
    WriteAt(self, offsetof(KeywordEnumeration, current), ReadAt<char*>(self, offsetof(KeywordEnumeration, keywords), caller), caller);
}

void APS5_VABI UnicodeKeywordsDestructor(void* self) {
    Destroy(self, "UnicodeKeywordEnumeration::~UnicodeKeywordEnumeration");
}

void APS5_VABI UnicodeKeywordsDeletingDestructor(void* self) {
    Destroy(self, "UnicodeKeywordEnumeration::~UnicodeKeywordEnumeration");
    uprv_free_nid_postfix(self);
}

const char* APS5_VABI UnicodeKeywordsNext(void* self, std::int32_t* resultLength, std::int32_t* status) {
    constexpr const char* caller = "UnicodeKeywordEnumeration::next";
    const char* legacyKey = KeywordsNext(self, nullptr, status, caller);
    if (!Failed(status, caller) && legacyKey) {
        const char* key = uloc_toUnicodeLocaleKey_nid_postfix(legacyKey);
        if (!key) {
            Write(status, IllegalArgumentError, caller);
        } else {
            if (resultLength) Write(resultLength, Length(key, caller), caller);
            return key;
        }
    }
    if (resultLength) Write(resultLength, std::int32_t{0}, caller);
    return nullptr;
}

const Vtable<Slots>& KeywordTable() {
    static const Vtable<Slots> table{
        0,
        nullptr,
        {At(&KeywordsDestructor), At(&KeywordsDeletingDestructor), At(&KeywordsClassId), At(&KeywordsClone), At(&KeywordsCount),
         At(&KeywordsNextSlot), At(&_ZN6icu_6817StringEnumeration5unextEPiR10UErrorCode_nid_postfix), At(&KeywordsStringNext),
         At(&KeywordsReset), At(&_ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix),
         At(&_ZNK6icu_6817StringEnumerationneERKS0__nid_postfix)}};
    return table;
}

const Vtable<Slots>& UnicodeKeywordTable() {
    static const Vtable<Slots> table{
        0,
        nullptr,
        {At(&UnicodeKeywordsDestructor), At(&UnicodeKeywordsDeletingDestructor), At(&KeywordsClassId), At(&KeywordsClone),
         At(&KeywordsCount), At(&UnicodeKeywordsNext), At(&_ZN6icu_6817StringEnumeration5unextEPiR10UErrorCode_nid_postfix),
         At(&KeywordsStringNext), At(&KeywordsReset), At(&_ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix),
         At(&_ZNK6icu_6817StringEnumerationneERKS0__nid_postfix)}};
    return table;
}

std::string FullName(const Icu::Locale* self, const char* caller) {
    const char* name = ReadAt<char*>(self, offsetof(Icu::Locale, fullName), caller);
    const std::int32_t length = Length(name, caller);
    const std::vector<char> bytes = ReadBytes(name, length, caller);
    return {bytes.begin(), bytes.end()};
}

void* Create(const Icu::Locale* self, std::int32_t* status, const Slot* vtable, const char* caller) {
    if (Failed(status, caller)) return nullptr;
    std::string name;
    try {
        name = FullName(self, caller);
    } catch (const std::bad_alloc&) {
        Write(status, MemoryAllocationError, caller);
        return nullptr;
    }
    const std::size_t variantStart = name.find('@');
    const std::size_t assignment = name.find('=');
    if (variantStart == std::string::npos) return nullptr;
    if (assignment == std::string::npos || assignment < variantStart) {
        Write(status, InvalidFormatError, caller);
        return nullptr;
    }
    const auto before = Read<std::int32_t>(status, caller);
    auto error = static_cast<UErrorCode>(before);
    const icu::CharString keywords = ulocimp_getKeywords(std::string_view(name).substr(variantStart + 1), '@', false, error);
    if (error != before) Write(status, static_cast<std::int32_t>(error), caller);
    if (U_FAILURE(error) || keywords.isEmpty()) return nullptr;
    void* result = uprv_malloc_nid_postfix(sizeof(KeywordEnumeration));
    if (!result) {
        Write(status, MemoryAllocationError, caller);
        return nullptr;
    }
    Construct(result, vtable, keywords.data(), keywords.length(), 0, status, caller);
    return result;
}

}

extern "C" {

void* APS5_VABI _ZNK6icu_686Locale14createKeywordsER10UErrorCode_nid_postfix(const Icu::Locale* self, std::int32_t* status) {
    return Create(self, status, KeywordTable().slots, __func__);
}

void* APS5_VABI _ZNK6icu_686Locale21createUnicodeKeywordsER10UErrorCode_nid_postfix(const Icu::Locale* self, std::int32_t* status) {
    return Create(self, status, UnicodeKeywordTable().slots, __func__);
}

}
