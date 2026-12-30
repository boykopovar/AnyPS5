// Derived from icu4c/source/common/brkiter.cpp, rbbi.cpp, rbbi_cache.cpp, rbbidata.cpp and locbased.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/brkiter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/rbbi.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/rbbi_cache.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/rbbidata.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locbased.cpp
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2015, International Business Machines Corporation and
//   others. All Rights Reserved.
//   Copyright (C) 1999-2016 International Business Machines Corporation
//   and others. All rights reserved.
//   Copyright (C) 1999-2014 International Business Machines Corporation
//   and others. All rights reserved.
//   Copyright (C) 2016 and later: Unicode, Inc. and others.
//   Copyright (c) 2004-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/BreakIteratorObject.hpp"
#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "rbbidata.h"
#include "unicode/parseerr.h"
#include "unicode/rbbi.h"
#include "unicode/uchar.h"
#include "unicode/ucptrie.h"
#include "unicode/unistr.h"
#include "unicode/utf16.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using Slot = const void*;
using Icu::Normalizer2Guest::Status;

constexpr std::size_t ActualLocaleOffset = 8;
constexpr std::size_t ValidLocaleOffset = 165;
constexpr std::size_t LocaleCapacity = 157;
constexpr std::size_t LocaleNameOffset = 40;
constexpr std::size_t LocaleNameLimit = 65536;
constexpr std::size_t StringSize = 64;
constexpr std::size_t StringFlagsOffset = 8;
constexpr std::size_t StringStackOffset = 10;
constexpr std::size_t StringLengthOffset = 12;
constexpr std::size_t StringArrayOffset = 24;
constexpr std::int32_t StringStackCapacity = 27;
constexpr std::int16_t StringBogus = 1;
constexpr std::int16_t StringStackBuffer = 2;
constexpr int StringLengthShift = 5;
constexpr std::int32_t ActualLocale = 0;
constexpr std::int32_t ValidLocale = 1;
constexpr std::size_t BaseSlots = 23;
constexpr std::size_t RuleBasedSlots = 26;
constexpr std::size_t RuleStatusSlot = 19;
constexpr std::size_t RuleStatusVecSlot = 20;
constexpr std::uint32_t RulesMagic = 0xb1a0;
constexpr std::size_t ProbeChunk = 4096;

static_assert(sizeof(UParseError) == 72);
static_assert(ValidLocaleOffset == ActualLocaleOffset + LocaleCapacity);

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

struct State {
    std::unique_ptr<icu::RuleBasedBreakIterator> native;
    std::shared_ptr<const icu::UnicodeString> text;
    const std::uint8_t* rejected = nullptr;
};

const Vtable<BaseSlots>& BaseTable();
const Vtable<RuleBasedSlots>& RuleBasedTable();

std::mutex registryMutex;
std::unordered_map<const void*, std::unique_ptr<State>> registry;
std::mutex textMutex;
std::map<const void*, std::weak_ptr<const icu::UnicodeString>> texts;

void Register(const void* self, std::unique_ptr<State> state) {
    std::lock_guard lock(registryMutex);
    registry[self] = std::move(state);
}

State& Find(const void* self, const char* caller) {
    std::lock_guard lock(registryMutex);
    const auto found = registry.find(self);
    if (found == registry.end()) GuestFault_nid_no_patch(caller);
    return *found->second;
}

std::unique_ptr<State> Unregister(const void* self, const char* caller) {
    std::lock_guard lock(registryMutex);
    const auto found = registry.find(self);
    if (found == registry.end()) GuestFault_nid_no_patch(caller);
    auto state = std::move(found->second);
    registry.erase(found);
    return state;
}

State& Live(const void* self, const char* caller) {
    State& state = Find(self, caller);
    if (!state.native) GuestFault_nid_no_patch(caller);
    return state;
}

bool HasRules(const State& state) {
    return state.native->fData != nullptr;
}

std::int32_t TextLength(const State& state) {
    return state.text ? state.text->length() : 0;
}

std::int32_t CodePointStart(const State& state, std::int32_t offset) {
    const std::int32_t length = TextLength(state);
    offset = std::clamp(offset, 0, length);
    if (offset > 0 && offset < length && U16_IS_TRAIL(state.text->charAt(offset)) && U16_IS_LEAD(state.text->charAt(offset - 1)))
        --offset;
    return offset;
}

const Slot* ReadVtable(const void* object, const char* caller) {
    const Slot* table = nullptr;
    if (!object || !GuestCopyIn_nid_no_patch(&table, object, sizeof(table))) GuestFault_nid_no_patch(caller);
    return table;
}

void Write(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!destination || !GuestCopyOut_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

void Read(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!source || !GuestCopyIn_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

void CopyLocales(void* self, const void* other, const char* caller) {
    unsigned char locales[2 * LocaleCapacity];
    Read(locales, static_cast<const unsigned char*>(other) + ActualLocaleOffset, sizeof(locales), caller);
    for (std::size_t field = 0; field < sizeof(locales); field += LocaleCapacity) {
        const auto* end = static_cast<const unsigned char*>(std::memchr(locales + field, 0, LocaleCapacity));
        if (end) std::fill(locales + (end - locales), locales + field + LocaleCapacity, 0);
    }
    Write(static_cast<unsigned char*>(self) + ActualLocaleOffset, locales, sizeof(locales), caller);
}

std::string LocaleName(const void* locale, const char* caller) {
    const char* name = nullptr;
    Read(&name, static_cast<const unsigned char*>(locale) + LocaleNameOffset, sizeof(name), caller);
    std::string copy;
    if (CopyGuestString_nid_no_patch(name, LocaleNameLimit, copy) != 0) GuestFault_nid_no_patch(caller);
    return copy;
}

void WriteObject(void* self, const void* localeSource, const char* caller) {
    unsigned char object[Icu::RuleBasedBreakIteratorSize]{};
    const Slot* table = RuleBasedTable().slots;
    std::memcpy(object, &table, sizeof(table));
    Write(self, object, sizeof(object), caller);
    if (localeSource) CopyLocales(self, localeSource, caller);
}

icu::UnicodeString ReadString(const void* object, const char* caller) {
    unsigned char raw[StringSize];
    Read(raw, object, sizeof(raw), caller);
    std::int16_t flags = 0;
    std::memcpy(&flags, raw + StringFlagsOffset, sizeof(flags));
    icu::UnicodeString result;
    if (flags & StringBogus) {
        result.setToBogus();
        return result;
    }
    std::int32_t length = flags >> StringLengthShift;
    if (flags < 0) std::memcpy(&length, raw + StringLengthOffset, sizeof(length));
    if (length < 0) GuestFault_nid_no_patch(caller);
    if (length == 0) return result;
    if (flags & StringStackBuffer) {
        if (length > StringStackCapacity) GuestFault_nid_no_patch(caller);
        char16_t units[StringStackCapacity];
        std::memcpy(units, raw + StringStackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(units, length);
        return result;
    }
    const char16_t* array = nullptr;
    std::memcpy(&array, raw + StringArrayOffset, sizeof(array));
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    Read(units.data(), array, units.size() * sizeof(char16_t), caller);
    result.setTo(units.data(), length);
    return result;
}

std::shared_ptr<const icu::UnicodeString> Intern(const void* guest, icu::UnicodeString&& content) {
    std::lock_guard lock(textMutex);
    for (auto entry = texts.begin(); entry != texts.end();) entry = entry->second.expired() ? texts.erase(entry) : std::next(entry);
    auto& slot = texts[guest];
    if (auto shared = slot.lock(); shared && *shared == content) return shared;
    auto created = std::make_shared<const icu::UnicodeString>(std::move(content));
    slot = created;
    return created;
}

bool ReachesDictionary(const icu::RuleBasedBreakIterator& native, const icu::UnicodeString& text) {
    const icu::RBBIDataWrapper* data = native.fData;
    if (!data || !data->fForwardTable || !data->fTrie) return false;
    const std::uint32_t start = data->fForwardTable->fDictCategoriesStart;
    if (start >= data->fHeader->fCatCount) return false;
    for (std::int32_t index = 0; index < text.length();) {
        const UChar32 codePoint = text.char32At(index);
        if (static_cast<std::uint32_t>(ucptrie_get(data->fTrie, codePoint)) >= start) return true;
        index += U16_LENGTH(codePoint);
    }
    return false;
}

bool NamesAvailable() {
    UErrorCode status = U_ZERO_ERROR;
    u_charFromName(U_EXTENDED_CHAR_NAME, "LATIN SMALL LETTER A", &status);
    return U_SUCCESS(status);
}

std::unique_ptr<icu::RuleBasedBreakIterator> Native(icu::RuleBasedBreakIterator* created) {
    if (!created) throw std::bad_alloc();
    return std::unique_ptr<icu::RuleBasedBreakIterator>(created);
}

void ConstructEmpty(void* self, const char* caller) {
    auto state = std::make_unique<State>();
    state->native = Native(new icu::RuleBasedBreakIterator());
    WriteObject(self, nullptr, caller);
    Register(self, std::move(state));
}

icu::RBBIDataHeader ReadHeader(const std::uint8_t* rules, const char* caller) {
    icu::RBBIDataHeader header{};
    Read(&header, rules, sizeof(header), caller);
    return header;
}

bool Accepted(const icu::RBBIDataHeader& header) {
    return header.fMagic == RulesMagic && icu::RBBIDataWrapper::isDataVersionAcceptable(header.fFormatVersion);
}

void RequireForwardTable(const State& state, const char* caller) {
    if (!state.rejected) return;
    const icu::RBBIDataHeader header = ReadHeader(state.rejected, caller);
    if (!Accepted(header) || header.fFTableLen == 0) GuestFault_nid_no_patch(caller);
}

void ConstructCopy(void* self, const void* other, const char* caller) {
    const State& source = Live(other, caller);
    RequireForwardTable(source, caller);
    auto state = std::make_unique<State>();
    state->native = Native(new icu::RuleBasedBreakIterator(*source.native));
    state->text = source.text;
    state->rejected = source.rejected;
    WriteObject(self, other, caller);
    Register(self, std::move(state));
}

void ConstructFromRules(void* self, const void* rules, void* parseError, std::int32_t* error, const char* caller) {
    Status status(error, caller);
    auto state = std::make_unique<State>();
    if (U_SUCCESS(status.Native())) {
        const icu::UnicodeString source = ReadString(rules, caller);
        UParseError hostError{};
        state->native = Native(new icu::RuleBasedBreakIterator(source, hostError, status.Native()));
        if (status.Native() == U_ILLEGAL_ARGUMENT_ERROR && !NamesAvailable()) NotImplemented_nid_no_patch(caller);
        Write(parseError, &hostError, sizeof(hostError), caller);
    }
    WriteObject(self, nullptr, caller);
    Register(self, std::move(state));
    status.Store();
}

std::uint64_t Extent(const icu::RBBIDataHeader& header) {
    const std::uint64_t sections[] = {header.fLength,
                                      std::uint64_t{header.fFTable} + header.fFTableLen,
                                      std::uint64_t{header.fRTable} + header.fRTableLen,
                                      std::uint64_t{header.fTrie} + header.fTrieLen,
                                      std::uint64_t{header.fRuleSource} + header.fRuleSourceLen,
                                      std::uint64_t{header.fStatusTable} + header.fStatusTableLen};
    return *std::max_element(std::begin(sections), std::end(sections));
}

void Probe(const std::uint8_t* start, std::uint64_t bytes, const char* caller) {
    unsigned char chunk[ProbeChunk];
    for (std::uint64_t done = 0; done < bytes; done += ProbeChunk)
        Read(chunk, start + done, static_cast<std::size_t>(std::min<std::uint64_t>(ProbeChunk, bytes - done)), caller);
}

bool Loads(const std::uint8_t* rules) {
    UErrorCode status = U_ZERO_ERROR;
    icu::RBBIDataWrapper data(reinterpret_cast<const icu::RBBIDataHeader*>(rules), icu::RBBIDataWrapper::kDontAdopt, status);
    return U_SUCCESS(status);
}

bool SameRules(const std::uint8_t* left, const std::uint8_t* right, const char* caller) {
    if (left == right) return true;
    const std::uint32_t length = ReadHeader(left, caller).fLength;
    if (length != ReadHeader(right, caller).fLength) return false;
    std::vector<unsigned char> leftBytes(length);
    std::vector<unsigned char> rightBytes(length);
    Read(leftBytes.data(), left, length, caller);
    Read(rightBytes.data(), right, length, caller);
    return leftBytes == rightBytes;
}

void ConstructFromBinary(void* self, const std::uint8_t* rules, std::uint32_t length, std::int32_t* error, const char* caller) {
    Status status(error, caller);
    auto state = std::make_unique<State>();
    if (U_SUCCESS(status.Native())) {
        if (rules && length >= sizeof(icu::RBBIDataHeader)) {
            const icu::RBBIDataHeader header = ReadHeader(rules, caller);
            if (header.fLength <= length && Accepted(header)) {
                Probe(rules, Extent(header), caller);
                if ((header.fFTableLen == 0 || header.fRTableLen == 0) && Loads(rules)) GuestFault_nid_no_patch(caller);
            }
        }
        state->native = Native(new icu::RuleBasedBreakIterator(rules, length, status.Native()));
        if (U_FAILURE(status.Native()) && state->native->fData) {
            if (state->native->fData->fRuleStatusTable) throw std::bad_alloc();
            std::unique_ptr<icu::RBBIDataWrapper> invalid(std::exchange(state->native->fData, nullptr));
            state->rejected = rules;
        }
    }
    WriteObject(self, nullptr, caller);
    Register(self, std::move(state));
    status.Store();
}

void Destroy(void* self, const char* caller) {
    Unregister(self, caller);
}

void* Clone(const void* self, const char* caller) {
    RequireForwardTable(Live(self, caller), caller);
    void* memory = uprv_malloc_nid_postfix(Icu::RuleBasedBreakIteratorSize);
    if (!memory) return nullptr;
    try {
        ConstructCopy(memory, self, caller);
    } catch (...) {
        uprv_free_nid_postfix(memory);
        throw;
    }
    return memory;
}

void WriteBase(void* self, const char* caller) {
    const Slot* table = BaseTable().slots;
    Write(self, &table, sizeof(table), caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813BreakIteratorC2Ev_nid_postfix(void* self) {
    WriteBase(self, __func__);
    const char empty = 0;
    Write(static_cast<char*>(self) + ValidLocaleOffset, &empty, sizeof(empty), __func__);
    Write(static_cast<char*>(self) + ActualLocaleOffset, &empty, sizeof(empty), __func__);
}

void APS5_VABI _ZN6icu_6813BreakIteratorC2ERKS0__nid_postfix(void* self, const void* other) {
    WriteBase(self, __func__);
    CopyLocales(self, other, __func__);
}

void APS5_VABI _ZN6icu_6813BreakIteratorC2ERKNS_6LocaleES3__nid_postfix(void* self, const void* valid, const void* actual) {
    WriteBase(self, __func__);
    const std::string validName = LocaleName(valid, __func__);
    Write(static_cast<char*>(self) + ValidLocaleOffset, validName.c_str(), validName.size() + 1, __func__);
    const std::string actualName = LocaleName(actual, __func__);
    Write(static_cast<char*>(self) + ActualLocaleOffset, actualName.c_str(), actualName.size() + 1, __func__);
}

void APS5_VABI _ZN6icu_6813BreakIteratorD0Ev_nid_postfix(void* self) {
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6813BreakIteratorD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813BreakIteratorD2Ev_nid_postfix(void*) {}

void* APS5_VABI _ZN6icu_6813BreakIteratoraSERKS0__nid_postfix(void* self, const void* other) {
    if (self != other) CopyLocales(self, other, __func__);
    return self;
}

std::int32_t APS5_VABI _ZNK6icu_6813BreakIterator13getRuleStatusEv_nid_postfix(const void*) {
    return 0;
}

std::int32_t APS5_VABI _ZN6icu_6813BreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(void*, std::int32_t* fillIn,
                                                                                               std::int32_t capacity,
                                                                                               std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return 0;
    if (capacity < 1) {
        status.Native() = U_BUFFER_OVERFLOW_ERROR;
    } else {
        const std::int32_t zero = 0;
        Write(fillIn, &zero, sizeof(zero), __func__);
    }
    status.Store();
    return 1;
}

const char* APS5_VABI _ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(const void* self,
                                                                                                          std::int32_t type,
                                                                                                          std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return nullptr;
    if (type == ActualLocale) return static_cast<const char*>(self) + ActualLocaleOffset;
    if (type == ValidLocale) return static_cast<const char*>(self) + ValidLocaleOffset;
    status.Native() = U_ILLEGAL_ARGUMENT_ERROR;
    status.Store();
    return nullptr;
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1Ev_nid_postfix(void* self) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2Ev_nid_postfix(void* self) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1ERKS0__nid_postfix(void* self, const void* other) {
    ConstructCopy(self, other, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2ERKS0__nid_postfix(void* self, const void* other) {
    ConstructCopy(self, other, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1ERKNS_13UnicodeStringER11UParseErrorR10UErrorCode_nid_postfix(
    void* self, const void* rules, void* parseError, std::int32_t* status) {
    ConstructFromRules(self, rules, parseError, status, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2ERKNS_13UnicodeStringER11UParseErrorR10UErrorCode_nid_postfix(
    void* self, const void* rules, void* parseError, std::int32_t* status) {
    ConstructFromRules(self, rules, parseError, status, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1EPKhjR10UErrorCode_nid_postfix(void* self, const std::uint8_t* compiledRules,
                                                                                 std::uint32_t ruleLength, std::int32_t* status) {
    ConstructFromBinary(self, compiledRules, ruleLength, status, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2EPKhjR10UErrorCode_nid_postfix(void* self, const std::uint8_t* compiledRules,
                                                                                 std::uint32_t ruleLength, std::int32_t* status) {
    ConstructFromBinary(self, compiledRules, ruleLength, status, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorD0Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorD2Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void* APS5_VABI _ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(void* self, const void* other) {
    if (self == other) return self;
    State& target = Live(self, __func__);
    const State& source = Live(other, __func__);
    RequireForwardTable(source, __func__);
    CopyLocales(self, other, __func__);
    *target.native = *source.native;
    target.text = source.text;
    target.rejected = source.rejected;
    return self;
}

std::int8_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIteratoreqERKNS_13BreakIteratorE_nid_postfix(const void* self, const void* other) {
    if (ReadVtable(self, __func__) != ReadVtable(other, __func__)) return 0;
    if (self == other) return 1;
    const State& left = Find(self, __func__);
    const State& right = Find(other, __func__);
    if (!left.native || !right.native) return !left.native && !right.native;
    const bool equal = *left.native == *right.native;
    if (!left.rejected && !right.rejected) return equal;
    return equal && left.rejected && right.rejected && SameRules(left.rejected, right.rejected, __func__);
}

void* APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator5cloneEv_nid_postfix(const void* self) {
    return Clone(self, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator8hashCodeEv_nid_postfix(const void* self) {
    const State& state = Find(self, __func__);
    if (state.rejected) return static_cast<std::int32_t>(ReadHeader(state.rejected, __func__).fFTableLen);
    return state.native ? state.native->hashCode() : 0;
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIterator7setTextERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    State& state = Live(self, __func__);
    icu::UnicodeString content = ReadString(text, __func__);
    if (ReachesDictionary(*state.native, content)) NotImplemented_nid_no_patch(__func__);
    auto shared = Intern(text, std::move(content));
    state.native->setText(*shared);
    state.text = std::move(shared);
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator5firstEv_nid_postfix(void* self) {
    return Live(self, __func__).native->first();
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator4lastEv_nid_postfix(void* self) {
    State& state = Live(self, __func__);
    if (!HasRules(state) && TextLength(state) > 0) GuestFault_nid_no_patch(__func__);
    return state.native->last();
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator8previousEv_nid_postfix(void* self) {
    return Live(self, __func__).native->previous();
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator4nextEv_nid_postfix(void* self) {
    State& state = Live(self, __func__);
    if (!HasRules(state)) GuestFault_nid_no_patch(__func__);
    return state.native->next();
}

std::int32_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator7currentEv_nid_postfix(const void* self) {
    const State& state = Find(self, __func__);
    return state.native ? state.native->current() : 0;
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator9followingEi_nid_postfix(void* self, std::int32_t offset) {
    State& state = Live(self, __func__);
    if (!HasRules(state) && offset >= 0) GuestFault_nid_no_patch(__func__);
    return state.native->following(offset);
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator9precedingEi_nid_postfix(void* self, std::int32_t offset) {
    State& state = Live(self, __func__);
    if (!HasRules(state)) {
        const std::int32_t length = TextLength(state);
        if (offset > length ? length > 0 : CodePointStart(state, offset) > 0) GuestFault_nid_no_patch(__func__);
    }
    return state.native->preceding(offset);
}

std::int8_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator10isBoundaryEi_nid_postfix(void* self, std::int32_t offset) {
    State& state = Live(self, __func__);
    if (!HasRules(state) && offset > 0) GuestFault_nid_no_patch(__func__);
    return state.native->isBoundary(offset);
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator4nextEi_nid_postfix(void* self, std::int32_t count) {
    if (count == 0) return _ZNK6icu_6822RuleBasedBreakIterator7currentEv_nid_postfix(self);
    State& state = Live(self, __func__);
    if (!HasRules(state) && count > 0) GuestFault_nid_no_patch(__func__);
    return state.native->next(count);
}

std::int32_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator13getRuleStatusEv_nid_postfix(const void* self) {
    const State& state = Live(self, __func__);
    if (!HasRules(state)) GuestFault_nid_no_patch(__func__);
    return state.native->getRuleStatus();
}

std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(void* self, std::int32_t* fillIn,
                                                                                                        std::int32_t capacity,
                                                                                                        std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return 0;
    State& state = Live(self, __func__);
    if (!HasRules(state)) GuestFault_nid_no_patch(__func__);
    UErrorCode counted = U_ZERO_ERROR;
    const std::int32_t values = state.native->getRuleStatusVec(nullptr, 0, counted);
    const std::int32_t copied = std::max(0, std::min(values, capacity));
    std::vector<std::int32_t> buffer(static_cast<std::size_t>(copied));
    UErrorCode filled = U_ZERO_ERROR;
    state.native->getRuleStatusVec(buffer.data(), copied, filled);
    if (copied > 0) Write(fillIn, buffer.data(), buffer.size() * sizeof(std::int32_t), __func__);
    if (values > capacity) status.Native() = U_BUFFER_OVERFLOW_ERROR;
    status.Store();
    return values;
}

const void* APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator17getDynamicClassIDEv_nid_postfix(const void*) {
    return _ZN6icu_6822RuleBasedBreakIterator16getStaticClassIDEv_nid_postfix();
}

void* APS5_VABI _ZN6icu_6822RuleBasedBreakIterator17createBufferCloneEPvRiR10UErrorCode_nid_postfix(void* self, void*,
                                                                                                    std::int32_t* bufferSize,
                                                                                                    std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return nullptr;
    std::int32_t size = 0;
    Read(&size, bufferSize, sizeof(size), __func__);
    if (size == 0) {
        const std::int32_t preflight = 1;
        Write(bufferSize, &preflight, sizeof(preflight), __func__);
        return nullptr;
    }
    void* clone = Clone(self, __func__);
    status.Native() = clone ? U_SAFECLONE_ALLOCATED_WARNING : U_MEMORY_ALLOCATION_ERROR;
    status.Store();
    return clone;
}

const std::uint8_t* APS5_VABI _ZN6icu_6822RuleBasedBreakIterator14getBinaryRulesERj_nid_postfix(void* self, std::uint32_t* length) {
    const State& state = Find(self, __func__);
    std::uint32_t size = 0;
    const std::uint8_t* binary = nullptr;
    if (state.rejected) {
        binary = state.rejected;
        size = ReadHeader(binary, __func__).fLength;
    } else if (state.native) {
        binary = state.native->getBinaryRules(size);
    }
    Write(length, &size, sizeof(size), __func__);
    return binary;
}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIterator9dumpCacheEv_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6822RuleBasedBreakIterator10dumpTablesEv_nid_postfix(void*) {}

}

namespace {

const Vtable<BaseSlots>& BaseTable() {
    static const Vtable<BaseSlots> table = [] {
        Vtable<BaseSlots> built{0, nullptr, {}};
        std::fill(std::begin(built.slots), std::end(built.slots), At(&__cxa_pure_virtual_nid_postfix));
        built.slots[0] = At(&_ZN6icu_6813BreakIteratorD1Ev_nid_postfix);
        built.slots[1] = At(&_ZN6icu_6813BreakIteratorD0Ev_nid_postfix);
        built.slots[RuleStatusSlot] = At(&_ZNK6icu_6813BreakIterator13getRuleStatusEv_nid_postfix);
        built.slots[RuleStatusVecSlot] = At(&_ZN6icu_6813BreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix);
        return built;
    }();
    return table;
}

const Vtable<RuleBasedSlots>& RuleBasedTable() {
    static const Vtable<RuleBasedSlots> table{
        0, nullptr,
        {At(&_ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix), At(&_ZN6icu_6822RuleBasedBreakIteratorD0Ev_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator17getDynamicClassIDEv_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIteratoreqERKNS_13BreakIteratorE_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator5cloneEv_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator7getTextEv_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator8getUTextEP5UTextR10UErrorCode_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator7setTextERKNS_13UnicodeStringE_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator7setTextEP5UTextR10UErrorCode_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator9adoptTextEPNS_17CharacterIteratorE_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator5firstEv_nid_postfix), At(&_ZN6icu_6822RuleBasedBreakIterator4lastEv_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator8previousEv_nid_postfix), At(&_ZN6icu_6822RuleBasedBreakIterator4nextEv_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator7currentEv_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator9followingEi_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator9precedingEi_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator10isBoundaryEi_nid_postfix), At(&_ZN6icu_6822RuleBasedBreakIterator4nextEi_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator13getRuleStatusEv_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator17createBufferCloneEPvRiR10UErrorCode_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator16refreshInputTextEP5UTextR10UErrorCode_nid_postfix),
         At(&_ZNK6icu_6822RuleBasedBreakIterator8hashCodeEv_nid_postfix), At(&_ZNK6icu_6822RuleBasedBreakIterator8getRulesEv_nid_postfix),
         At(&_ZN6icu_6822RuleBasedBreakIterator14getBinaryRulesERj_nid_postfix)}};
    return table;
}

}
