// Derived from icu4c/source/common/caniter.cpp and unistr.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/caniter.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (caniter.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1996-2015, International Business Machines Corporation and
//   others. All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/UnicodeStringObject.hpp"
#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/HashTable.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "normalizer2impl.h"
#include "unicode/normalizer2.h"
#include "unicode/uchar.h"
#include "unicode/uniset.h"
#include "unicode/unistr.h"
#include "unicode/usetiter.h"
#include "unicode/utf16.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::int32_t PermuteDepthLimit = 8;
constexpr std::int32_t MaxEquivalentsDepth = 16;
constexpr std::int32_t MaxEquivalentsWork = 16384;
constexpr std::int32_t ResultLimit = 4096;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

class HostWriteScope {
public:
    HostWriteScope(void* pointer, std::size_t bytes, const char* caller) : saved_{errno}, guard_(pointer, bytes) {
        const bool ok = guard_.Open() && GuestWritable_nid_no_patch(pointer, bytes);
        errno = saved_.saved;
        if (!ok) throw std::invalid_argument(std::string(caller) + ": unwritable guest Hashtable");
    }
    ~HostWriteScope() = default;
    HostWriteScope(const HostWriteScope&) = delete;
    HostWriteScope& operator=(const HostWriteScope&) = delete;

private:
    ErrnoGuard saved_;
    GuestArena::HostWrite guard_;
};

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct GuestUnicodeString {
    alignas(8) unsigned char raw[64]{};
};

struct GuestCanonicalIterator {
    const Slot* vtable;
    GuestUnicodeString source;
    std::int8_t done;
    GuestUnicodeString** pieces;
    std::int32_t pieces_length;
    std::int32_t* pieces_lengths;
    std::int32_t* current;
    std::int32_t current_length;
    GuestUnicodeString buffer;
    const icu::Normalizer2* nfd;
    const icu::Normalizer2Impl* nfcImpl;
};

static_assert(sizeof(GuestUnicodeString) == 64);
static_assert(sizeof(GuestCanonicalIterator) == 200);
static_assert(offsetof(GuestCanonicalIterator, source) == 8);
static_assert(offsetof(GuestCanonicalIterator, done) == 72);
static_assert(offsetof(GuestCanonicalIterator, pieces) == 80);
static_assert(offsetof(GuestCanonicalIterator, pieces_length) == 88);
static_assert(offsetof(GuestCanonicalIterator, pieces_lengths) == 96);
static_assert(offsetof(GuestCanonicalIterator, current) == 104);
static_assert(offsetof(GuestCanonicalIterator, current_length) == 112);
static_assert(offsetof(GuestCanonicalIterator, buffer) == 120);
static_assert(offsetof(GuestCanonicalIterator, nfd) == 184);
static_assert(offsetof(GuestCanonicalIterator, nfcImpl) == 192);

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename T>
T Load(const void* address, const char* caller) {
    T value{};
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

template <typename T>
std::vector<T> LoadArray(const T* address, std::size_t count, const char* caller) {
    if (count == 0) return {};
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestReadable_nid_no_patch(address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest array");
    }
    std::vector<T> result(count);
    if (!GuestCopyIn_nid_no_patch(result.data(), address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest array");
    }
    return result;
}

void RequireWritable(void* address, std::size_t bytes, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestWritable_nid_no_patch(address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

void RequireWritableSpan(void* address, std::size_t count, std::size_t elementBytes, const char* caller) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / elementBytes) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    RequireWritable(address, count * elementBytes, caller);
}

template <typename T>
void StoreArray(T* address, const T* values, std::size_t count, const char* caller) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyOut_nid_no_patch(address, values, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest array");
    }
}

std::u16string ReadNullTerminatedGuestU16(const char16_t* source, const char* caller) {
    if (!source) throw std::invalid_argument(std::string(caller) + ": null UTF-16 string");
    std::u16string text;
    std::size_t offset = 0;
    while (true) {
        const char16_t ch = Load<char16_t>(source + offset, caller);
        if (ch == u'\0') break;
        text.push_back(ch);
        ++offset;
        if (offset > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
            throw std::invalid_argument(std::string(caller) + ": unterminated UTF-16 string");
        }
    }
    return text;
}

template <typename T>
T Field(const GuestUnicodeString& str, std::size_t offset) {
    T value{};
    std::memcpy(&value, str.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(GuestUnicodeString& str, std::size_t offset, T value) {
    std::memcpy(str.raw + offset, &value, sizeof(value));
}

void ValidateReleaseGuestUnicodeString(const GuestUnicodeString& str, const char* caller) {
    const auto flags = Field<std::int16_t>(str, FlagsOffset);
    if (!(flags & RefCounted)) return;
    auto* array = Field<char16_t*>(str, ArrayOffset);
    if (!array) return;
    auto* refCount = reinterpret_cast<std::int32_t*>(array) - 1;
    (void)Load<std::int32_t>(refCount, caller);
    RequireWritable(refCount, sizeof(std::int32_t), caller);
}

void ReleaseGuestUnicodeString(GuestUnicodeString& str, const char* caller) {
    const auto flags = Field<std::int16_t>(str, FlagsOffset);
    if (!(flags & RefCounted)) return;
    auto* array = Field<char16_t*>(str, ArrayOffset);
    if (!array) return;
    auto* refCount = reinterpret_cast<std::int32_t*>(array) - 1;
    const auto refs = Load<std::int32_t>(refCount, caller) - 1;
    Store(refCount, refs, caller);
    if (refs == 0) uprv_free_nid_postfix(refCount);
}

void DestroyGuestUnicodeString(void* self, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!self) return;
    RequireWritable(self, sizeof(GuestUnicodeString), caller);
    auto str = Load<GuestUnicodeString>(self, caller);
    ReleaseGuestUnicodeString(str, caller);
    SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
    SetField<char16_t*>(str, ArrayOffset, nullptr);
    SetField<std::int32_t>(str, CapacityOffset, 0);
    Store(self, str, caller);
}

const Vtable<11>& UnicodeStringTable() {
    static const Vtable<11> table{
        0, nullptr,
        {At(&_ZN6icu_6813UnicodeStringD1Ev_nid_postfix),
         At(&_ZN6icu_6813UnicodeStringD0Ev_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix),
         At(&_ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix),
         At(&_ZN6icu_6813UnicodeString4copyEiii_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString5cloneEv_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString9getLengthEv_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString9getCharAtEi_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString11getChar32AtEi_nid_postfix)}};
    return table;
}

void InitEmptyGuestUnicodeString(GuestUnicodeString& str) {
    std::memset(str.raw, 0, sizeof(str.raw));
    SetField<const Slot*>(str, 0, UnicodeStringTable().slots);
    SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
}

void SetGuestUnicodeStringBogus(GuestUnicodeString& str, const char* caller) {
    ReleaseGuestUnicodeString(str, caller);
    std::memset(str.raw, 0, sizeof(str.raw));
    SetField<const Slot*>(str, 0, UnicodeStringTable().slots);
    SetField<std::int16_t>(str, FlagsOffset, IsBogus);
}

bool AssignGuestUnicodeString(GuestUnicodeString& str, const icu::UnicodeString& source, const char* caller) {
    ReleaseGuestUnicodeString(str, caller);
    InitEmptyGuestUnicodeString(str);
    if (source.isBogus()) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        return true;
    }
    const std::int32_t length = source.length();
    if (length == 0) return true;
    const char16_t* units = source.getBuffer();
    if (length <= StackCapacity) {
        const auto flags = static_cast<std::int16_t>(UsingStackBuffer | (length << LengthShift));
        SetField<std::int16_t>(str, FlagsOffset, flags);
        std::memcpy(str.raw + StackOffset, units, static_cast<std::size_t>(length) * sizeof(char16_t));
        return true;
    }
    if (length > MaxCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        return false;
    }
    std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(length) + 1) * sizeof(char16_t);
    bytes = (bytes + 15) & ~std::size_t{15};
    auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
    if (!memory) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        return false;
    }
    Store(memory, std::int32_t{1}, caller);
    auto* array = reinterpret_cast<char16_t*>(memory + 1);
    StoreArray(array, units, static_cast<std::size_t>(length), caller);
    const char16_t nul = u'\0';
    Store(array + length, nul, caller);
    const auto capacity = static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t));
    if (length <= MaxShortLength) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | (length << LengthShift)));
    } else {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | LengthIsLarge));
        SetField<std::int32_t>(str, LongLengthOffset, length);
    }
    SetField<std::int32_t>(str, CapacityOffset, capacity);
    SetField<char16_t*>(str, ArrayOffset, array);
    return true;
}

GuestUnicodeString* NewGuestUnicodeString(const icu::UnicodeString& source, const char* caller) {
    auto* memory = static_cast<GuestUnicodeString*>(uprv_malloc_nid_postfix(sizeof(GuestUnicodeString)));
    if (!memory) return nullptr;
    GuestUnicodeString str{};
    InitEmptyGuestUnicodeString(str);
    if (!AssignGuestUnicodeString(str, source, caller)) {
        uprv_free_nid_postfix(memory);
        return nullptr;
    }
    Store(memory, str, caller);
    return memory;
}

icu::UnicodeString ReadGuestStringRaw(const GuestUnicodeString& raw, const char* caller) {
    const auto flags = Field<std::int16_t>(raw, FlagsOffset);
    icu::UnicodeString result;
    if (flags & IsBogus) {
        result.setToBogus();
        return result;
    }
    if (flags & OpenGetBuffer) return result;
    const std::int32_t length = flags >= 0 ? (flags >> LengthShift) : Field<std::int32_t>(raw, LongLengthOffset);
    if (length < 0) throw std::invalid_argument(std::string(caller) + ": negative UnicodeString length");
    if (length == 0) return result;
    if (flags & UsingStackBuffer) {
        if (length > StackCapacity) throw std::invalid_argument(std::string(caller) + ": invalid stack UnicodeString length");
        char16_t chars[StackCapacity];
        std::memcpy(chars, raw.raw + StackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(chars, length);
        return result;
    }
    const auto* array = Field<const char16_t*>(raw, ArrayOffset);
    if (!array) throw std::invalid_argument(std::string(caller) + ": null UnicodeString buffer");
    const std::vector<char16_t> units = LoadArray(array, static_cast<std::size_t>(length), caller);
    result.setTo(units.data(), length);
    return result;
}

icu::UnicodeString ReadGuestString(const void* address, const char* caller) {
    return ReadGuestStringRaw(Load<GuestUnicodeString>(address, caller), caller);
}

const Vtable<3>& CanonicalIteratorTable() {
    static const Vtable<3> table{
        0, nullptr,
        {At(&_ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix), At(&_ZN6icu_6817CanonicalIteratorD0Ev_nid_postfix),
         At(&_ZNK6icu_6817CanonicalIterator17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

void AddUnique(std::vector<icu::UnicodeString>& list, std::unordered_set<std::u16string>& seen, const icu::UnicodeString& value) {
    const std::u16string key(value.getBuffer(), static_cast<std::size_t>(value.length()));
    if (seen.insert(key).second) list.push_back(value);
}

bool EnsureNormalizers(GuestCanonicalIterator& iter, std::int32_t& status) {
    UErrorCode uStatus = static_cast<UErrorCode>(status);
    if (!iter.nfd) iter.nfd = icu::Normalizer2::getNFDInstance(uStatus);
    if (!iter.nfcImpl) iter.nfcImpl = icu::Normalizer2Factory::getNFCImpl(uStatus);
    if (U_FAILURE(uStatus) || !iter.nfd || !iter.nfcImpl || !iter.nfcImpl->ensureCanonIterData(uStatus)) {
        status = static_cast<std::int32_t>(U_FAILURE(uStatus) ? uStatus : U_INTERNAL_PROGRAM_ERROR);
        return false;
    }
    status = static_cast<std::int32_t>(uStatus);
    return true;
}

struct ExpansionBudget {
    std::int32_t remaining = MaxEquivalentsWork;
};

struct GuestStringValueGuard {
    GuestUnicodeString& str;
    const char* caller;
    bool active = true;
    ~GuestStringValueGuard() {
        if (!active) return;
        try {
            ReleaseGuestUnicodeString(str, caller);
        } catch (...) {
        }
    }
};

struct ScopedGuestStringPtr {
    GuestUnicodeString* ptr = nullptr;
    ~ScopedGuestStringPtr() {
        if (!ptr) return;
        try {
            _ZN6icu_6813UnicodeStringD0Ev_nid_postfix(ptr);
        } catch (...) {
        }
    }
    GuestUnicodeString* Release() {
        auto* out = ptr;
        ptr = nullptr;
        return out;
    }
};

struct ScopedGuestStringArray {
    GuestUnicodeString* array = nullptr;
    std::size_t count = 0;
    ~ScopedGuestStringArray() {
        if (!array) return;
        try {
            for (std::size_t i = 0; i < count; ++i) {
                DestroyGuestUnicodeString(array + i, "CanonicalIterator");
            }
            uprv_free_nid_postfix(array);
        } catch (...) {
        }
    }
    GuestUnicodeString* Release() {
        auto* out = array;
        array = nullptr;
        count = 0;
        return out;
    }
};

bool GetEquivalents2Internal(const char16_t* segment, std::int32_t segLen, const icu::Normalizer2* nfd,
                             const icu::Normalizer2Impl* nfcImpl, std::vector<icu::UnicodeString>& out,
                             std::int32_t& status, std::int32_t depth, ExpansionBudget& budget);

bool ExtractInternal(UChar32 comp, const char16_t* segment, std::int32_t segLen, std::int32_t segmentPos,
                     const icu::Normalizer2* nfd, const icu::Normalizer2Impl* nfcImpl,
                     std::vector<icu::UnicodeString>& out, std::int32_t& status, std::int32_t depth,
                     ExpansionBudget& budget) {
    if (status > 0) return false;
    if (depth > MaxEquivalentsDepth || budget.remaining <= 0) {
        status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
        return false;
    }
    --budget.remaining;
    UErrorCode uStatus = static_cast<UErrorCode>(status);
    icu::UnicodeString temp(comp);
    const std::int32_t inputLen = temp.length();
    icu::UnicodeString decompString;
    nfd->normalize(temp, decompString, uStatus);
    if (U_FAILURE(uStatus)) {
        status = static_cast<std::int32_t>(uStatus);
        return false;
    }
    if (decompString.isBogus()) {
        status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
        return false;
    }
    const char16_t* decomp = decompString.getBuffer();
    const std::int32_t decompLen = decompString.length();
    bool ok = false;
    UChar32 cp = 0;
    std::int32_t decompPos = 0;
    UChar32 decompCp = 0;
    U16_NEXT(decomp, decompPos, decompLen, decompCp);
    std::int32_t i = segmentPos;
    while (i < segLen) {
        U16_NEXT(segment, i, segLen, cp);
        if (cp == decompCp) {
            if (decompPos == decompLen) {
                temp.append(segment + i, segLen - i);
                ok = true;
                break;
            }
            U16_NEXT(decomp, decompPos, decompLen, decompCp);
        } else {
            temp.append(cp);
        }
    }
    if (!ok) return false;
    if (inputLen == temp.length()) {
        out.emplace_back();
        return true;
    }
    icu::UnicodeString trial;
    nfd->normalize(temp, trial, uStatus);
    if (U_FAILURE(uStatus)) {
        status = static_cast<std::int32_t>(uStatus);
        return false;
    }
    if (trial.compare(segment + segmentPos, segLen - segmentPos) != 0) return false;
    return GetEquivalents2Internal(temp.getBuffer() + inputLen, temp.length() - inputLen, nfd, nfcImpl, out, status,
                                   depth + 1, budget);
}

bool GetEquivalents2Internal(const char16_t* segment, std::int32_t segLen, const icu::Normalizer2* nfd,
                             const icu::Normalizer2Impl* nfcImpl, std::vector<icu::UnicodeString>& out,
                             std::int32_t& status, std::int32_t depth, ExpansionBudget& budget) {
    if (status > 0) return false;
    if (depth > MaxEquivalentsDepth || budget.remaining <= 0) {
        status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
        return false;
    }
    --budget.remaining;
    UErrorCode uStatus = static_cast<UErrorCode>(status);
    if (!nfcImpl->ensureCanonIterData(uStatus)) {
        status = static_cast<std::int32_t>(U_FAILURE(uStatus) ? uStatus : U_INTERNAL_PROGRAM_ERROR);
        return false;
    }
    std::unordered_set<std::u16string> seen;
    for (const auto& existing : out) {
        seen.emplace(existing.getBuffer(), static_cast<std::size_t>(existing.length()));
    }
    AddUnique(out, seen, icu::UnicodeString(segment, segLen));
    icu::UnicodeSet starts;
    UChar32 cp = 0;
    for (std::int32_t i = 0; i < segLen; i += U16_LENGTH(cp)) {
        if (budget.remaining <= 0) {
            status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
            return false;
        }
        --budget.remaining;
        U16_GET(segment, 0, i, segLen, cp);
        if (!nfcImpl->getCanonStartSet(cp, starts)) continue;
        icu::UnicodeSetIterator iter(starts);
        while (iter.next()) {
            if (budget.remaining <= 0) {
                status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
                return false;
            }
            --budget.remaining;
            const UChar32 cp2 = iter.getCodepoint();
            std::vector<icu::UnicodeString> remainder;
            if (!ExtractInternal(cp2, segment, segLen, i, nfd, nfcImpl, remainder, status, depth + 1, budget)) {
                if (status > 0) return false;
                continue;
            }
            icu::UnicodeString prefix(segment, i);
            prefix += cp2;
            for (const auto& item : remainder) {
                icu::UnicodeString combined(prefix);
                combined += item;
                AddUnique(out, seen, combined);
            }
            if (static_cast<std::int32_t>(out.size()) > ResultLimit) {
                status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
                return false;
            }
        }
    }
    status = static_cast<std::int32_t>(uStatus);
    return status <= 0;
}

void PermuteInternal(const icu::UnicodeString& source, bool skipZeros, std::vector<icu::UnicodeString>& out,
                     std::unordered_set<std::u16string>& seen, std::int32_t& status, std::int32_t depth) {
    if (status > 0) return;
    if (depth > PermuteDepthLimit) {
        status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
        return;
    }
    if (source.length() <= 2 && source.countChar32() <= 1) {
        AddUnique(out, seen, source);
        return;
    }
    UChar32 cp = 0;
    for (std::int32_t i = 0; i < source.length(); i += U16_LENGTH(cp)) {
        cp = source.char32At(i);
        if (skipZeros && i != 0 && u_getCombiningClass(cp) == 0) continue;
        icu::UnicodeString subPermuteString(source);
        subPermuteString.remove(i, U16_LENGTH(cp));
        std::vector<icu::UnicodeString> subList;
        std::unordered_set<std::u16string> subSeen;
        PermuteInternal(subPermuteString, skipZeros, subList, subSeen, status, depth + 1);
        if (status > 0) return;
        for (const auto& permRes : subList) {
            icu::UnicodeString piece(cp);
            piece.append(permRes);
            AddUnique(out, seen, piece);
        }
    }
}

std::vector<icu::UnicodeString> GetEquivalentsList(const icu::UnicodeString& segment, const icu::Normalizer2* nfd,
                                                   const icu::Normalizer2Impl* nfcImpl, std::int32_t& status) {
    UErrorCode uStatus = static_cast<UErrorCode>(status);
    char16_t uSeg[256];
    const std::int32_t segLen = segment.extract(uSeg, 256, uStatus);
    status = static_cast<std::int32_t>(uStatus);
    if (status > 0) return {};
    std::vector<icu::UnicodeString> basic;
    ExpansionBudget budget;
    if (!GetEquivalents2Internal(uSeg, segLen, nfd, nfcImpl, basic, status, 0, budget)) return {};
    std::vector<icu::UnicodeString> finalList;
    std::unordered_set<std::u16string> finalSeen;
    for (const auto& item : basic) {
        std::vector<icu::UnicodeString> permutations;
        std::unordered_set<std::u16string> permSeen;
        PermuteInternal(item, true, permutations, permSeen, status, 0);
        if (status > 0) return {};
        for (const auto& possible : permutations) {
            icu::UnicodeString attempt;
            nfd->normalize(possible, attempt, uStatus);
            if (U_FAILURE(uStatus)) {
                status = static_cast<std::int32_t>(uStatus);
                return {};
            }
            if (attempt == segment) AddUnique(finalList, finalSeen, possible);
        }
    }
    if (finalList.empty()) {
        status = static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR);
        return {};
    }
    status = static_cast<std::int32_t>(uStatus);
    return finalList;
}

void CleanPiecesInternal(GuestCanonicalIterator& iter, const char* caller) {
    if (iter.pieces != nullptr) {
        const auto count = static_cast<std::size_t>(iter.pieces_length > 0 ? iter.pieces_length : 0);
        const std::vector<GuestUnicodeString*> arrays = LoadArray(iter.pieces, count, caller);
        std::vector<std::int32_t> lengths;
        if (iter.pieces_lengths != nullptr) {
            lengths = LoadArray(iter.pieces_lengths, count, caller);
        }
        std::vector<std::vector<GuestUnicodeString>> elementsPerPiece(arrays.size());
        for (std::size_t i = 0; i < arrays.size(); ++i) {
            if (!arrays[i]) continue;
            const std::int32_t elemCount = i < lengths.size() && lengths[i] > 0 ? lengths[i] : 0;
            if (elemCount > 0) {
                elementsPerPiece[i] = LoadArray(arrays[i], static_cast<std::size_t>(elemCount), caller);
                for (const auto& elem : elementsPerPiece[i]) ValidateReleaseGuestUnicodeString(elem, caller);
            }
        }
        for (std::size_t i = 0; i < arrays.size(); ++i) {
            if (!arrays[i]) continue;
            for (auto& elem : elementsPerPiece[i]) ReleaseGuestUnicodeString(elem, caller);
            uprv_free_nid_postfix(arrays[i]);
        }
        uprv_free_nid_postfix(iter.pieces);
        iter.pieces = nullptr;
        iter.pieces_length = 0;
    }
    if (iter.pieces_lengths != nullptr) {
        uprv_free_nid_postfix(iter.pieces_lengths);
        iter.pieces_lengths = nullptr;
    }
    if (iter.current != nullptr) {
        uprv_free_nid_postfix(iter.current);
        iter.current = nullptr;
        iter.current_length = 0;
    }
}

struct ScopedCanonicalIteratorState {
    GuestCanonicalIterator& iter;
    const char* caller;
    bool releaseBuffer = true;
    bool active = true;
    ~ScopedCanonicalIteratorState() {
        if (!active) return;
        try {
            CleanPiecesInternal(iter, caller);
            ReleaseGuestUnicodeString(iter.source, caller);
            if (releaseBuffer) ReleaseGuestUnicodeString(iter.buffer, caller);
        } catch (...) {
        }
    }
};

GuestUnicodeString* AllocateGuestStringArray(const std::vector<icu::UnicodeString>& items, const char* caller) {
    if (items.empty()) return nullptr;
    auto* array = static_cast<GuestUnicodeString*>(uprv_malloc_nid_postfix(items.size() * sizeof(GuestUnicodeString)));
    if (!array) return nullptr;
    std::vector<GuestUnicodeString> built(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        InitEmptyGuestUnicodeString(built[i]);
        if (!AssignGuestUnicodeString(built[i], items[i], caller)) {
            for (std::size_t j = 0; j < i; ++j) ReleaseGuestUnicodeString(built[j], caller);
            uprv_free_nid_postfix(array);
            return nullptr;
        }
    }
    StoreArray(array, built.data(), built.size(), caller);
    return array;
}

bool PopulateGuestHashtable(UHashtableObject* tableObj, const std::vector<icu::UnicodeString>& entries,
                            std::int32_t& status, const char* caller) {
    if (!tableObj) throw std::invalid_argument(std::string(caller) + ": null Hashtable");
    UHashtable* hash = Load<UHashtable*>(tableObj, caller);
    if (!hash) throw std::invalid_argument(std::string(caller) + ": null UHashtable");
    const HostWriteScope write(hash, sizeof(*hash), caller);
    const UHashtable header = Load<UHashtable>(hash, caller);
    if (header.count < 0) throw std::invalid_argument(std::string(caller) + ": negative Hashtable count");
    if (header.count > ResultLimit) {
        status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
        return false;
    }
    if (static_cast<std::int64_t>(header.count) + static_cast<std::int64_t>(entries.size()) > ResultLimit) {
        ScopedGuestStringPtr probe{NewGuestUnicodeString(icu::UnicodeString(), caller)};
        if (!probe.ptr) {
            status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
            return false;
        }
        std::int32_t projected = header.count;
        for (const auto& entry : entries) {
            GuestUnicodeString probeValue{};
            InitEmptyGuestUnicodeString(probeValue);
            GuestStringValueGuard probeGuard{probeValue, caller};
            if (!AssignGuestUnicodeString(probeValue, entry, caller)) {
                status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
                return false;
            }
            DestroyGuestUnicodeString(probe.ptr, caller);
            Store(probe.ptr, probeValue, caller);
            probeGuard.active = false;
            const UHashElement* found = uhash_find_nid_postfix(hash, probe.ptr);
            const bool isNew = !found || Load<UHashElement>(found, caller).hashcode < 0;
            if (isNew) {
                ++projected;
                if (projected > ResultLimit) {
                    status = static_cast<std::int32_t>(U_UNSUPPORTED_ERROR);
                    return false;
                }
            }
        }
    }
    const bool hasKeyDeleter = header.keyDeleter != nullptr;
    const bool hasValueDeleter = header.valueDeleter != nullptr;
    for (const auto& entry : entries) {
        ScopedGuestStringPtr key{NewGuestUnicodeString(entry, caller)};
        ScopedGuestStringPtr value{key.ptr ? NewGuestUnicodeString(entry, caller) : nullptr};
        if (!key.ptr || !value.ptr) {
            status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
            return false;
        }
        std::int32_t putStatus = status;
        uhash_put_nid_postfix(hash, key.ptr, value.ptr, &putStatus);
        if (putStatus > 0) {
            if (hasKeyDeleter) key.Release();
            if (hasValueDeleter) value.Release();
            status = putStatus;
            return false;
        }
        key.Release();
        value.Release();
        status = putStatus;
    }
    return true;
}

void SetSourceInternal(GuestCanonicalIterator& iter, const icu::UnicodeString& newSource, std::int32_t& status,
                       const char* caller) {
    if (!EnsureNormalizers(iter, status)) return;
    UErrorCode uStatus = static_cast<UErrorCode>(status);
    icu::UnicodeString nfdSource;
    iter.nfd->normalize(newSource, nfdSource, uStatus);
    if (U_FAILURE(uStatus)) {
        status = static_cast<std::int32_t>(uStatus);
        return;
    }
    status = static_cast<std::int32_t>(uStatus);
    if (!AssignGuestUnicodeString(iter.source, nfdSource, caller)) {
        status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
        return;
    }
    iter.done = 0;
    CleanPiecesInternal(iter, caller);
    if (newSource.length() == 0 || nfdSource.length() == 0) {
        auto* singlePiece = static_cast<GuestUnicodeString**>(uprv_malloc_nid_postfix(sizeof(GuestUnicodeString*)));
        auto* singleLen = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t)));
        auto* singleCur = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t)));
        auto* emptyStr = (singlePiece && singleLen && singleCur)
                             ? static_cast<GuestUnicodeString*>(uprv_malloc_nid_postfix(sizeof(GuestUnicodeString)))
                             : nullptr;
        if (!singlePiece || !singleLen || !singleCur || !emptyStr) {
            uprv_free_nid_postfix(emptyStr);
            uprv_free_nid_postfix(singleCur);
            uprv_free_nid_postfix(singleLen);
            uprv_free_nid_postfix(singlePiece);
            status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
            return;
        }
        GuestUnicodeString emptyObj{};
        InitEmptyGuestUnicodeString(emptyObj);
        Store(emptyStr, emptyObj, caller);
        Store(singlePiece, emptyStr, caller);
        Store(singleLen, std::int32_t{1}, caller);
        Store(singleCur, std::int32_t{0}, caller);
        iter.pieces = singlePiece;
        iter.pieces_length = 1;
        iter.pieces_lengths = singleLen;
        iter.current = singleCur;
        iter.current_length = 1;
        return;
    }
    std::vector<icu::UnicodeString> segments;
    std::int32_t start = 0;
    UChar32 cp = 0;
    std::int32_t i = U16_LENGTH(nfdSource.char32At(0));
    for (; i < nfdSource.length(); i += U16_LENGTH(cp)) {
        cp = nfdSource.char32At(i);
        if (iter.nfcImpl->isCanonSegmentStarter(cp)) {
            icu::UnicodeString segment;
            nfdSource.extract(start, i - start, segment);
            segments.push_back(segment);
            start = i;
        }
    }
    {
        icu::UnicodeString lastSegment;
        nfdSource.extract(start, i - start, lastSegment);
        segments.push_back(lastSegment);
    }
    const std::size_t count = segments.size();
    iter.pieces = static_cast<GuestUnicodeString**>(uprv_malloc_nid_postfix(count * sizeof(GuestUnicodeString*)));
    iter.pieces_lengths = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(count * sizeof(std::int32_t)));
    iter.current = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(count * sizeof(std::int32_t)));
    if (!iter.pieces || !iter.pieces_lengths || !iter.current) {
        if (iter.pieces) {
            std::vector<GuestUnicodeString*> nulls(count, nullptr);
            StoreArray(iter.pieces, nulls.data(), count, caller);
            iter.pieces_length = static_cast<std::int32_t>(count);
        }
        if (iter.pieces_lengths) {
            std::vector<std::int32_t> zeros(count, 0);
            StoreArray(iter.pieces_lengths, zeros.data(), count, caller);
        }
        if (iter.current) iter.current_length = static_cast<std::int32_t>(count);
        CleanPiecesInternal(iter, caller);
        status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
        return;
    }
    std::vector<GuestUnicodeString*> piecesArr(count, nullptr);
    std::vector<std::int32_t> lengthsArr(count, 0);
    std::vector<std::int32_t> currentArr(count, 0);
    StoreArray(iter.pieces, piecesArr.data(), count, caller);
    StoreArray(iter.pieces_lengths, lengthsArr.data(), count, caller);
    StoreArray(iter.current, currentArr.data(), count, caller);
    iter.pieces_length = static_cast<std::int32_t>(count);
    iter.current_length = static_cast<std::int32_t>(count);
    for (std::size_t segIdx = 0; segIdx < count; ++segIdx) {
        std::vector<icu::UnicodeString> eq = GetEquivalentsList(segments[segIdx], iter.nfd, iter.nfcImpl, status);
        if (status > 0) {
            CleanPiecesInternal(iter, caller);
            return;
        }
        GuestUnicodeString* built = AllocateGuestStringArray(eq, caller);
        if (!built) {
            CleanPiecesInternal(iter, caller);
            status = static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR);
            return;
        }
        piecesArr[segIdx] = built;
        lengthsArr[segIdx] = static_cast<std::int32_t>(eq.size());
        Store(iter.pieces + segIdx, built, caller);
        Store(iter.pieces_lengths + segIdx, lengthsArr[segIdx], caller);
    }
}

void ConstructCanonicalIterator(void* self, const void* source, std::int32_t* status, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(caller) + ": null CanonicalIterator");
    if (!status) throw std::invalid_argument(std::string(caller) + ": null UErrorCode");
    RequireWritable(self, sizeof(GuestCanonicalIterator), caller);
    RequireWritable(status, sizeof(std::int32_t), caller);
    std::int32_t err = Load<std::int32_t>(status, caller);
    GuestCanonicalIterator iter{};
    iter.vtable = CanonicalIteratorTable().slots;
    InitEmptyGuestUnicodeString(iter.source);
    InitEmptyGuestUnicodeString(iter.buffer);
    ScopedCanonicalIteratorState guard{iter, caller, true};
    if (err <= 0) {
        UErrorCode uStatus = static_cast<UErrorCode>(err);
        iter.nfd = icu::Normalizer2::getNFDInstance(uStatus);
        iter.nfcImpl = icu::Normalizer2Factory::getNFCImpl(uStatus);
        err = static_cast<std::int32_t>(uStatus);
        if (err <= 0 && iter.nfcImpl && iter.nfcImpl->ensureCanonIterData(uStatus)) {
            err = static_cast<std::int32_t>(uStatus);
            const icu::UnicodeString src = ReadGuestString(source, caller);
            SetSourceInternal(iter, src, err, caller);
        } else if (err <= 0) {
            err = static_cast<std::int32_t>(U_FAILURE(uStatus) ? uStatus : U_INTERNAL_PROGRAM_ERROR);
        }
        Store(status, err, caller);
    }
    Store(self, iter, caller);
    guard.active = false;
}

void DestroyCanonicalIterator(void* self, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!self) return;
    RequireWritable(self, sizeof(GuestCanonicalIterator), caller);
    auto iter = Load<GuestCanonicalIterator>(self, caller);
    ValidateReleaseGuestUnicodeString(iter.source, caller);
    ValidateReleaseGuestUnicodeString(iter.buffer, caller);
    CleanPiecesInternal(iter, caller);
    ReleaseGuestUnicodeString(iter.source, caller);
    ReleaseGuestUnicodeString(iter.buffer, caller);
    InitEmptyGuestUnicodeString(iter.source);
    InitEmptyGuestUnicodeString(iter.buffer);
    iter.nfd = nullptr;
    iter.nfcImpl = nullptr;
    Store(self, iter, caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813UnicodeStringD2Ev_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    DestroyGuestUnicodeString(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringD1Ev_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    DestroyGuestUnicodeString(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringD0Ev_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    if (!self) return;
    DestroyGuestUnicodeString(self, __func__);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(void* self, const void* source,
                                                                                           std::int32_t* status) {
    const ErrnoGuard savedErrno;
    ConstructCanonicalIterator(self, source, status, __func__);
}

void APS5_VABI _ZN6icu_6817CanonicalIteratorC2ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(void* self, const void* source,
                                                                                           std::int32_t* status) {
    const ErrnoGuard savedErrno;
    ConstructCanonicalIterator(self, source, status, __func__);
}

void APS5_VABI _ZN6icu_6817CanonicalIteratorD2Ev_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    DestroyCanonicalIterator(self, __func__);
}

void APS5_VABI _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    DestroyCanonicalIterator(self, __func__);
}

void APS5_VABI _ZN6icu_6817CanonicalIteratorD0Ev_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    if (!self) return;
    _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6817CanonicalIterator17getDynamicClassIDEv_nid_postfix(const void* self) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    (void)Load<const Slot*>(self, __func__);
    return _ZN6icu_6817CanonicalIterator16getStaticClassIDEv_nid_postfix();
}

void* APS5_VABI _ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(void* output, void* self) {
    const ErrnoGuard savedErrno;
    if (!output) throw std::invalid_argument(std::string(__func__) + ": null output UnicodeString");
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    RequireWritable(output, sizeof(GuestUnicodeString), __func__);
    const auto iter = Load<GuestCanonicalIterator>(self, __func__);
    const icu::UnicodeString src = ReadGuestStringRaw(iter.source, __func__);
    GuestUnicodeString result{};
    InitEmptyGuestUnicodeString(result);
    GuestStringValueGuard resultGuard{result, __func__};
    if (!AssignGuestUnicodeString(result, src, __func__)) {
        throw std::runtime_error(std::string(__func__) + ": memory allocation failed");
    }
    Store(output, result, __func__);
    resultGuard.active = false;
    return output;
}

void APS5_VABI _ZN6icu_6817CanonicalIterator5resetEv_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    auto iter = Load<GuestCanonicalIterator>(self, __func__);
    iter.done = 0;
    if (iter.current_length > 0 && iter.current != nullptr) {
        const std::vector<std::int32_t> zeros(static_cast<std::size_t>(iter.current_length), 0);
        StoreArray(iter.current, zeros.data(), zeros.size(), __func__);
    }
    Store(self, iter, __func__);
}

void* APS5_VABI _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(void* output, void* self) {
    const ErrnoGuard savedErrno;
    if (!output) throw std::invalid_argument(std::string(__func__) + ": null output UnicodeString");
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    RequireWritable(output, sizeof(GuestUnicodeString), __func__);
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    auto iter = Load<GuestCanonicalIterator>(self, __func__);
    ValidateReleaseGuestUnicodeString(iter.buffer, __func__);
    GuestUnicodeString ret{};
    InitEmptyGuestUnicodeString(ret);
    if (iter.done) {
        SetGuestUnicodeStringBogus(iter.buffer, __func__);
        SetField<std::int16_t>(ret, FlagsOffset, IsBogus);
        Store(self, iter, __func__);
        Store(output, ret, __func__);
        return output;
    }
    const bool hasAnyPieceState = iter.pieces != nullptr || iter.pieces_lengths != nullptr ||
                                  iter.current != nullptr || iter.pieces_length != 0 || iter.current_length != 0;
    std::vector<std::int32_t> currentArr;
    icu::UnicodeString combined;
    if (hasAnyPieceState) {
        if (!iter.pieces || !iter.pieces_lengths || !iter.current || iter.pieces_length <= 0 ||
            iter.pieces_length != iter.current_length) {
            throw std::invalid_argument(std::string(__func__) + ": invalid CanonicalIterator piece state");
        }
        const auto pieceCount = static_cast<std::size_t>(iter.pieces_length);
        RequireWritableSpan(iter.current, pieceCount, sizeof(std::int32_t), __func__);
        const std::vector<GuestUnicodeString*> piecesArr = LoadArray(iter.pieces, pieceCount, __func__);
        const std::vector<std::int32_t> lengthsArr = LoadArray(iter.pieces_lengths, pieceCount, __func__);
        currentArr = LoadArray(iter.current, pieceCount, __func__);
        for (std::size_t i = 0; i < pieceCount; ++i) {
            if (!piecesArr[i] || currentArr[i] < 0 || currentArr[i] >= lengthsArr[i]) {
                throw std::invalid_argument(std::string(__func__) + ": invalid CanonicalIterator piece state");
            }
            combined.append(ReadGuestString(piecesArr[i] + currentArr[i], __func__));
            if (combined.isBogus()) throw std::runtime_error(std::string(__func__) + ": memory allocation failed");
        }
        for (std::size_t i = pieceCount; i > 0;) {
            --i;
            ++currentArr[i];
            if (currentArr[i] < lengthsArr[i]) goto doneAdvance;
            currentArr[i] = 0;
        }
        iter.done = 1;
    doneAdvance:;
    } else {
        iter.done = 1;
    }
    GuestUnicodeString nextBuffer{};
    InitEmptyGuestUnicodeString(nextBuffer);
    GuestStringValueGuard retGuard{ret, __func__};
    GuestStringValueGuard bufferGuard{nextBuffer, __func__};
    if (!AssignGuestUnicodeString(ret, combined, __func__) ||
        !AssignGuestUnicodeString(nextBuffer, combined, __func__)) {
        throw std::runtime_error(std::string(__func__) + ": memory allocation failed");
    }
    if (hasAnyPieceState) StoreArray(iter.current, currentArr.data(), currentArr.size(), __func__);
    ReleaseGuestUnicodeString(iter.buffer, __func__);
    iter.buffer = nextBuffer;
    bufferGuard.active = false;
    Store(self, iter, __func__);
    Store(output, ret, __func__);
    retGuard.active = false;
    return output;
}

void APS5_VABI _ZN6icu_6817CanonicalIterator9setSourceERKNS_13UnicodeStringER10UErrorCode_nid_postfix(void* self, const void* newSource,
                                                                                                 std::int32_t* status) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    if (!status) throw std::invalid_argument(std::string(__func__) + ": null UErrorCode");
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    RequireWritable(status, sizeof(std::int32_t), __func__);
    std::int32_t err = Load<std::int32_t>(status, __func__);
    if (err > 0) return;
    auto oldIter = Load<GuestCanonicalIterator>(self, __func__);
    const icu::UnicodeString src = ReadGuestString(newSource, __func__);
    GuestCanonicalIterator nextIter{};
    nextIter.vtable = oldIter.vtable;
    InitEmptyGuestUnicodeString(nextIter.source);
    nextIter.buffer = oldIter.buffer;
    nextIter.nfd = oldIter.nfd;
    nextIter.nfcImpl = oldIter.nfcImpl;
    ScopedCanonicalIteratorState nextGuard{nextIter, __func__, false};
    SetSourceInternal(nextIter, src, err, __func__);
    Store(status, err, __func__);
    Store(self, nextIter, __func__);
    nextGuard.active = false;
    CleanPiecesInternal(oldIter, __func__);
    ReleaseGuestUnicodeString(oldIter.source, __func__);
}

void APS5_VABI _ZN6icu_6817CanonicalIterator11cleanPiecesEv_nid_postfix(void* self) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    auto iter = Load<GuestCanonicalIterator>(self, __func__);
    CleanPiecesInternal(iter, __func__);
    Store(self, iter, __func__);
}

void* APS5_VABI _ZN6icu_6817CanonicalIterator14getEquivalentsERKNS_13UnicodeStringERiR10UErrorCode_nid_postfix(
    void* self, const void* segment, std::int32_t* resultLength, std::int32_t* status) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    if (!status) throw std::invalid_argument(std::string(__func__) + ": null UErrorCode");
    RequireWritable(status, sizeof(std::int32_t), __func__);
    std::int32_t err = Load<std::int32_t>(status, __func__);
    if (err > 0) return nullptr;
    if (!resultLength) throw std::invalid_argument(std::string(__func__) + ": null resultLength");
    RequireWritable(resultLength, sizeof(std::int32_t), __func__);
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    auto iter = Load<GuestCanonicalIterator>(self, __func__);
    if (!EnsureNormalizers(iter, err)) {
        Store(status, err, __func__);
        return nullptr;
    }
    Store(self, iter, __func__);
    const icu::UnicodeString segStr = ReadGuestString(segment, __func__);
    const std::vector<icu::UnicodeString> eq = GetEquivalentsList(segStr, iter.nfd, iter.nfcImpl, err);
    if (err > 0) {
        Store(status, err, __func__);
        return nullptr;
    }
    ScopedGuestStringArray resultGuard{AllocateGuestStringArray(eq, __func__), eq.size()};
    if (!resultGuard.array) {
        Store(status, static_cast<std::int32_t>(U_MEMORY_ALLOCATION_ERROR), __func__);
        return nullptr;
    }
    Store(resultLength, static_cast<std::int32_t>(eq.size()), __func__);
    Store(status, err, __func__);
    return resultGuard.Release();
}

UHashtableObject* APS5_VABI _ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
    void* self, UHashtableObject* fillinResult, const char16_t* segment, std::int32_t segLen, std::int32_t* status) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    if (!status) throw std::invalid_argument(std::string(__func__) + ": null UErrorCode");
    RequireWritable(status, sizeof(std::int32_t), __func__);
    std::int32_t err = Load<std::int32_t>(status, __func__);
    if (err > 0) return nullptr;
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    auto iter = Load<GuestCanonicalIterator>(self, __func__);
    if (!EnsureNormalizers(iter, err)) {
        Store(status, err, __func__);
        return nullptr;
    }
    Store(self, iter, __func__);
    std::u16string segCopy;
    if (segLen < 0) {
        segCopy = ReadNullTerminatedGuestU16(segment, __func__);
        segLen = static_cast<std::int32_t>(segCopy.size());
    } else if (segLen > 0) {
        const std::vector<char16_t> units = LoadArray(segment, static_cast<std::size_t>(segLen), __func__);
        segCopy.assign(units.data(), units.size());
    }
    std::vector<icu::UnicodeString> out;
    ExpansionBudget budget;
    if (!GetEquivalents2Internal(segCopy.data(), segLen, iter.nfd, iter.nfcImpl, out, err, 0, budget)) {
        Store(status, err, __func__);
        return nullptr;
    }
    if (!PopulateGuestHashtable(fillinResult, out, err, __func__)) {
        Store(status, err, __func__);
        return nullptr;
    }
    Store(status, err, __func__);
    return fillinResult;
}

UHashtableObject* APS5_VABI _ZN6icu_6817CanonicalIterator7extractEPNS_9HashtableEiPKDsiiR10UErrorCode_nid_postfix(
    void* self, UHashtableObject* fillinResult, std::int32_t comp, const char16_t* segment, std::int32_t segLen,
    std::int32_t segmentPos, std::int32_t* status) {
    const ErrnoGuard savedErrno;
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null CanonicalIterator");
    if (!status) throw std::invalid_argument(std::string(__func__) + ": null UErrorCode");
    RequireWritable(status, sizeof(std::int32_t), __func__);
    std::int32_t err = Load<std::int32_t>(status, __func__);
    if (err > 0) return nullptr;
    RequireWritable(self, sizeof(GuestCanonicalIterator), __func__);
    auto iter = Load<GuestCanonicalIterator>(self, __func__);
    if (!EnsureNormalizers(iter, err)) {
        Store(status, err, __func__);
        return nullptr;
    }
    Store(self, iter, __func__);
    std::u16string segCopy;
    if (segLen < 0) {
        segCopy = ReadNullTerminatedGuestU16(segment, __func__);
        segLen = static_cast<std::int32_t>(segCopy.size());
    } else if (segLen > 0) {
        const std::vector<char16_t> units = LoadArray(segment, static_cast<std::size_t>(segLen), __func__);
        segCopy.assign(units.data(), units.size());
    }
    if (segmentPos < 0 || segmentPos > segLen) throw std::invalid_argument(std::string(__func__) + ": invalid segmentPos");
    std::vector<icu::UnicodeString> out;
    ExpansionBudget budget;
    if (!ExtractInternal(comp, segCopy.data(), segLen, segmentPos, iter.nfd, iter.nfcImpl, out, err, 0, budget)) {
        Store(status, err, __func__);
        return nullptr;
    }
    if (!PopulateGuestHashtable(fillinResult, out, err, __func__)) {
        Store(status, err, __func__);
        return nullptr;
    }
    Store(status, err, __func__);
    return fillinResult;
}

void APS5_VABI _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(
    void* source, std::int8_t skipZeros, UHashtableObject* result, std::int32_t* status) {
    const ErrnoGuard savedErrno;
    if (!status) throw std::invalid_argument(std::string(__func__) + ": null UErrorCode");
    RequireWritable(status, sizeof(std::int32_t), __func__);
    std::int32_t err = Load<std::int32_t>(status, __func__);
    if (err > 0) return;
    const icu::UnicodeString src = ReadGuestString(source, __func__);
    std::vector<icu::UnicodeString> out;
    std::unordered_set<std::u16string> seen;
    PermuteInternal(src, skipZeros != 0, out, seen, err, 0);
    if (err > 0) {
        Store(status, err, __func__);
        return;
    }
    PopulateGuestHashtable(result, out, err, __func__);
    Store(status, err, __func__);
}

}
