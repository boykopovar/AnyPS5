// Derived from icu4c/source/common/locid.cpp, locavailable.cpp and locbased.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locid.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locavailable.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locbased.cpp
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (C) 1997-2013, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (c) 2004-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/LocaleInstance.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libSceIcu/LocaleMap.hpp"
#include "prx/libSceIcu/LocaleSyntax.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace {

using Icu::Locale;

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t ActualLocale = 0;
constexpr std::int32_t ValidLocale = 1;
constexpr std::int32_t Capacity = static_cast<std::int32_t>(Icu::LocaleFullNameCapacity);
constexpr std::size_t StringLimit = 357913941;
constexpr int NameTooLong = 63;

struct LocaleVtable {
    std::ptrdiff_t offsetToTop;
    const void* type;
    void (APS5_VABI* complete)(Locale*);
    void (APS5_VABI* deleting)(Locale*);
    const void* (APS5_VABI* dynamicClassId)();
};

constinit const LocaleVtable Vtable{
    0, nullptr, _ZN6icu_686LocaleD1Ev_nid_postfix, _ZN6icu_686LocaleD0Ev_nid_postfix,
    _ZNK6icu_686Locale17getDynamicClassIDEv_nid_postfix,
};

struct KeptErrno {
    int value = errno;
    ~KeptErrno() { errno = value; }
};

Locale* Writable(Locale* self, const char* caller) {
    const KeptErrno kept;
    if (!self || !GuestWritable_nid_no_patch(self, sizeof(Locale))) GuestFault_nid_no_patch(caller);
    return self;
}

const Locale* Readable(const Locale* self, const char* caller) {
    const KeptErrno kept;
    Locale copy;
    if (!self || !GuestCopyIn_nid_no_patch(&copy, self, sizeof(copy))) GuestFault_nid_no_patch(caller);
    return self;
}

std::string Text(const char* text, const char* caller) {
    const KeptErrno kept;
    std::string copy;
    for (std::size_t size = 256;; size *= 2) {
        const int error = CopyGuestString_nid_no_patch(text, size, copy);
        if (error == 0) return copy;
        if (error != NameTooLong || size > StringLimit) GuestFault_nid_no_patch(caller);
    }
}

void Store(char* destination, const std::string& text, const char* caller) {
    const KeptErrno kept;
    if (!GuestCopyOut_nid_no_patch(destination, text.c_str(), text.size() + 1)) GuestFault_nid_no_patch(caller);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    const KeptErrno kept;
    std::int32_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, status, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    const KeptErrno kept;
    if (outgoing != incoming && !GuestCopyOut_nid_no_patch(status, &outgoing, sizeof(outgoing))) {
        GuestFault_nid_no_patch(caller);
    }
}

std::string Piece(const char* data, std::int32_t length, std::int32_t& status, const char* caller) {
    if (status > 0) return {};
    if (length < -1 || (!data && length != 0)) {
        status = IllegalArgument;
        return {};
    }
    if (length < 0) return Text(data, caller);
    std::string copy(static_cast<std::size_t>(length), '\0');
    const KeptErrno kept;
    if (length > 0 && !GuestCopyIn_nid_no_patch(copy.data(), data, copy.size())) GuestFault_nid_no_patch(caller);
    return copy;
}

template <typename TOperation>
std::string Buffered(TOperation operation, std::int32_t& status) {
    const std::int32_t incoming = status;
    const std::int32_t needed = (std::max)(operation(nullptr, 0, &status), 0);
    if (needed == (std::numeric_limits<std::int32_t>::max)()) {
        status = BufferOverflow;
        return {};
    }
    std::string text(static_cast<std::size_t>(needed) + 1, '\0');
    status = incoming;
    const std::int32_t length = operation(text.data(), needed + 1, &status);
    text.resize(static_cast<std::size_t>(std::clamp(length, 0, needed)));
    return text;
}

void Free(void* memory) {
    uprv_free_nid_postfix(memory);
}

char* Duplicate(const char* source, const char* caller) {
    const std::string text = Text(source, caller);
    auto* copy = static_cast<char*>(uprv_malloc_nid_postfix(text.size() + 1));
    if (!copy) return nullptr;
    try {
        Store(copy, text, caller);
    } catch (...) {
        Free(copy);
        throw;
    }
    return copy;
}

bool Letter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

void Begin(Locale* self, bool moved) {
    self->vtable = &Vtable.complete;
    self->fullName = self->fullNameBuffer;
    self->baseName = moved ? self->fullName : nullptr;
}

void SetToBogus(Locale* self) {
    if (self->baseName != self->fullName) Free(self->baseName);
    self->baseName = nullptr;
    if (self->fullName != self->fullNameBuffer) {
        Free(self->fullName);
        self->fullName = self->fullNameBuffer;
    }
    self->fullNameBuffer[0] = 0;
    self->language[0] = 0;
    self->script[0] = 0;
    self->country[0] = 0;
    self->isBogus = 1;
    self->variantBegin = 0;
}

template <typename TBuild>
void BuildOrRelease(Locale* self, TBuild build) {
    try {
        build();
    } catch (...) {
        SetToBogus(self);
        throw;
    }
}

void InitBaseName(Locale* self, std::int32_t& status, const char* caller) {
    if (status > 0) return;
    const std::string name = Text(self->fullName, caller);
    const std::size_t at = name.find('@');
    const std::size_t equals = name.find('=');
    if (at != std::string::npos && equals != std::string::npos && at < equals) {
        auto* base = static_cast<char*>(uprv_malloc_nid_postfix(at + 1));
        if (!base) {
            status = MemoryAllocation;
            return;
        }
        self->baseName = base;
        Store(base, name.substr(0, at), caller);
        if (self->variantBegin > static_cast<std::int32_t>(at)) self->variantBegin = static_cast<std::int32_t>(at);
    } else {
        self->baseName = self->fullName;
    }
}

template <std::size_t N>
void CopyBounded(char (&dst)[N], const char (&src)[N]) {
    const void* end = std::memchr(src, '\0', N - 1);
    const std::size_t length = end ? static_cast<std::size_t>(static_cast<const char*>(end) - src) : N - 1;
    std::memcpy(dst, src, length);
    dst[length] = '\0';
}

Locale* Assign(Locale* self, const Locale* other, const char* caller) {
    if (self == other) return self;
    SetToBogus(self);
    if (other->fullName == other->fullNameBuffer) {
        CopyBounded(self->fullNameBuffer, other->fullNameBuffer);
    } else if (!other->fullName) {
        self->fullName = nullptr;
    } else {
        self->fullName = Duplicate(other->fullName, caller);
        if (!self->fullName) return self;
    }
    if (other->baseName == other->fullName) {
        self->baseName = self->fullName;
    } else if (other->baseName) {
        self->baseName = Duplicate(other->baseName, caller);
        if (!self->baseName) return self;
    }
    CopyBounded(self->language, other->language);
    CopyBounded(self->script, other->script);
    CopyBounded(self->country, other->country);
    self->variantBegin = other->variantBegin;
    self->isBogus = other->isBogus;
    return self;
}

Locale* MoveAssign(Locale* self, Locale* other) {
    if (self == other) return self;
    if (self->baseName != self->fullName) Free(self->baseName);
    if (self->fullName != self->fullNameBuffer) Free(self->fullName);
    if (other->fullName == other->fullNameBuffer) {
        CopyBounded(self->fullNameBuffer, other->fullNameBuffer);
        self->fullName = self->fullNameBuffer;
    } else {
        self->fullName = other->fullName;
    }
    self->baseName = other->baseName == other->fullName ? self->fullName : other->baseName;
    CopyBounded(self->language, other->language);
    CopyBounded(self->script, other->script);
    CopyBounded(self->country, other->country);
    self->variantBegin = other->variantBegin;
    self->isBogus = other->isBogus;
    other->baseName = other->fullNameBuffer;
    other->fullName = other->fullNameBuffer;
    return self;
}

std::int32_t Name(const char* localeId, char* name, std::int32_t capacity, std::int32_t* status, bool canonicalize) {
    return canonicalize ? uloc_canonicalize(localeId, name, capacity, status)
                        : uloc_getName_nid_postfix(localeId, name, capacity, status);
}

bool Parse(Locale* self, std::int32_t length, const char* caller) {
    const std::string name = Text(self->fullName, caller);
    std::array<std::size_t, 5> field{};
    std::array<std::int32_t, 5> fieldLength{};
    std::size_t fieldIndex = 1;
    const std::size_t at = name.find('@');
    std::size_t separator = 0;
    while ((separator = name.find('_', field[fieldIndex - 1])) != std::string::npos && fieldIndex < field.size() - 1 &&
           (at == std::string::npos || separator < at)) {
        field[fieldIndex] = separator + 1;
        fieldLength[fieldIndex - 1] = static_cast<std::int32_t>(separator - field[fieldIndex - 1]);
        ++fieldIndex;
    }
    const std::size_t last = field[fieldIndex - 1];
    std::size_t end = name.find('@', last);
    const std::size_t dot = name.find('.', last);
    if (end != std::string::npos || dot != std::string::npos) {
        if (end == std::string::npos || (dot != std::string::npos && end > dot)) end = dot;
        fieldLength[fieldIndex - 1] = static_cast<std::int32_t>(end - last);
    } else {
        fieldLength[fieldIndex - 1] = length - static_cast<std::int32_t>(last);
    }
    if (fieldLength[0] >= static_cast<std::int32_t>(Icu::LocaleLanguageCapacity)) return false;
    std::size_t variantField = 1;
    if (fieldLength[0] > 0) {
        std::memcpy(self->language, name.data(), static_cast<std::size_t>(fieldLength[0]));
        self->language[fieldLength[0]] = 0;
    }
    if (fieldLength[1] == 4 && Letter(name[field[1]]) && Letter(name[field[1] + 1]) && Letter(name[field[1] + 2]) &&
        Letter(name[field[1] + 3])) {
        std::memcpy(self->script, name.data() + field[1], 4);
        self->script[4] = 0;
        ++variantField;
    }
    if (fieldLength[variantField] == 2 || fieldLength[variantField] == 3) {
        std::memcpy(self->country, name.data() + field[variantField], static_cast<std::size_t>(fieldLength[variantField]));
        self->country[fieldLength[variantField]] = 0;
        ++variantField;
    } else if (fieldLength[variantField] == 0) {
        ++variantField;
    }
    if (fieldLength[variantField] > 0) self->variantBegin = static_cast<std::int32_t>(field[variantField]);
    return true;
}

void Release(Locale* self) {
    self->isBogus = 0;
    if (self->baseName != self->fullName) Free(self->baseName);
    self->baseName = nullptr;
    if (self->fullName != self->fullNameBuffer) {
        Free(self->fullName);
        self->fullName = self->fullNameBuffer;
    }
}

Locale* Init(Locale* self, const char* localeId, bool canonicalize, const char* caller) {
    Release(self);
    do {
        self->language[0] = 0;
        self->script[0] = 0;
        self->country[0] = 0;
        std::int32_t error = 0;
        std::int32_t length = Name(localeId, self->fullName, Capacity, &error, canonicalize);
        if (error == BufferOverflow || length >= Capacity) {
            self->fullName = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(length) + 1));
            if (!self->fullName) {
                self->fullName = self->fullNameBuffer;
                break;
            }
            error = 0;
            length = Name(localeId, self->fullName, length + 1, &error, canonicalize);
        }
        if (error > 0 || error == NotTerminated) break;
        self->variantBegin = length;
        if (!Parse(self, length, caller)) break;
        error = 0;
        InitBaseName(self, error, caller);
        if (error > 0) break;
        if (canonicalize) {
            std::string replaced;
            const std::string name = Text(self->fullName, caller);
            if (!Icu::ReplaceLocaleAliases(name.c_str(), replaced)) break;
            if (replaced != name) Init(self, replaced.c_str(), false, caller);
        }
        return self;
    } while (false);
    SetToBogus(self);
    return self;
}

void ConstructParts(Locale* self, const char* language, const char* country, const char* variant, const char* keywords,
                    const char* caller) {
    Begin(Writable(self, caller), false);
    std::string togo = language ? Text(language, caller) : std::string();
    const std::string countryText = country ? Text(country, caller) : std::string();
    std::string variantText = variant ? Text(variant, caller) : std::string();
    const std::string keywordText = keywords ? Text(keywords, caller) : std::string();
    const std::size_t variantStart = variantText.find_first_not_of('_');
    variantText.erase(0, variantStart == std::string::npos ? variantText.size() : variantStart);
    if (togo.size() > StringLimit || countryText.size() > StringLimit || variantText.size() > StringLimit ||
        keywordText.size() > StringLimit) {
        SetToBogus(self);
        return;
    }
    std::size_t variantSize = variantText.size();
    while (variantSize > 1 && variantText[variantSize - 1] == '_') --variantSize;
    if (variantSize != 0 || !countryText.empty()) togo += '_';
    togo += countryText;
    if (variantSize != 0) {
        togo += '_';
        togo.append(variantText, 0, variantSize);
    }
    if (!keywordText.empty()) {
        if (keywordText.find('=') != std::string::npos) {
            togo += '@';
        } else {
            togo += '_';
            if (variantSize == 0) togo += '_';
        }
        togo += keywordText;
    }
    BuildOrRelease(self, [&] { Init(self, togo.c_str(), false, caller); });
}

void ConstructBogus(Locale* self, const char* caller) {
    Begin(Writable(self, caller), false);
    SetToBogus(self);
}

void ConstructCopy(Locale* self, const Locale* other, const char* caller) {
    Begin(Writable(self, caller), false);
    Readable(other, caller);
    BuildOrRelease(self, [&] { Assign(self, other, caller); });
}

void ConstructMoved(Locale* self, Locale* other, const char* caller) {
    Begin(Writable(self, caller), true);
    MoveAssign(self, Writable(other, caller));
}

void Destroy(Locale* self, const char* caller) {
    Writable(self, caller);
    if (self->baseName != self->fullName) Free(self->baseName);
    self->baseName = nullptr;
    if (self->fullName != self->fullNameBuffer) {
        Free(self->fullName);
        self->fullName = nullptr;
    }
}

std::mutex defaultLock;

std::map<std::string, std::unique_ptr<Locale>>& Defaults() {
    static std::map<std::string, std::unique_ptr<Locale>> defaults;
    return defaults;
}

const Locale* Default(const char* caller) {
    const std::string name = uloc_getDefault();
    const std::lock_guard lock(defaultLock);
    std::unique_ptr<Locale>& entry = Defaults()[name];
    if (!entry) {
        auto locale = std::make_unique<Locale>();
        ConstructBogus(locale.get(), caller);
        BuildOrRelease(locale.get(), [&] { Init(locale.get(), name.c_str(), false, caller); });
        entry = std::move(locale);
    }
    return entry.get();
}

Locale* InitDefault(Locale* self, const char* caller) {
    Release(self);
    return Assign(self, Default(caller), caller);
}

Locale* InitOrDefault(Locale* self, const char* localeId, bool canonicalize, const char* caller) {
    return localeId ? Init(self, localeId, canonicalize, caller) : InitDefault(self, caller);
}

void ConstructDefault(Locale* self, const char* caller) {
    Begin(Writable(self, caller), false);
    BuildOrRelease(self, [&] { InitDefault(self, caller); });
}

void ConstructNamed(Locale* self, const char* language, const char* country, const char* variant, const char* keywords,
                    const char* caller) {
    if (language || country || variant) {
        ConstructParts(self, language, country, variant, keywords, caller);
        return;
    }
    ConstructDefault(self, caller);
}

constexpr std::array<std::pair<const char*, const char*>, 19> CacheIds{{
    {"en", nullptr}, {"fr", nullptr}, {"de", nullptr}, {"it", nullptr}, {"ja", nullptr}, {"ko", nullptr}, {"zh", nullptr},
    {"fr", "FR"}, {"de", "DE"}, {"it", "IT"}, {"ja", "JP"}, {"ko", "KR"}, {"zh", "CN"}, {"zh", "TW"}, {"en", "GB"},
    {"en", "US"}, {"en", "CA"}, {"fr", "CA"}, {"", nullptr},
}};

enum CachePosition : std::int32_t {
    English, French, German, Italian, Japanese, Korean, Chinese, France, Germany, Italy, Japan, Korea, China, Taiwan, UnitedKingdom,
    UnitedStates, Canada, CanadaFrench, Root,
};

Locale* Cache() {
    static std::array<Locale, CacheIds.size()> cache{};
    static std::once_flag once;
    std::call_once(once, [] {
        for (std::size_t index = 0; index < CacheIds.size(); ++index) {
            ConstructParts(&cache[index], CacheIds[index].first, CacheIds[index].second, nullptr, nullptr, "Locale::getLocaleCache");
        }
    });
    return cache.data();
}

const Locale* Cached(std::int32_t position) {
    return reinterpret_cast<const Locale*>(reinterpret_cast<std::uintptr_t>(Cache()) +
                                           static_cast<std::uintptr_t>(static_cast<std::intptr_t>(position)) * sizeof(Locale));
}

struct AvailableLocales {
    std::unique_ptr<Locale[]> list;
    std::int32_t count = 0;
};

const AvailableLocales& Available() {
    static AvailableLocales available;
    static std::once_flag once;
    std::call_once(once, [] {
        const std::int32_t count = uloc_countAvailable_nid_postfix();
        if (count > 0) available.list = std::make_unique<Locale[]>(static_cast<std::size_t>(count));
        for (std::int32_t index = count - 1; index >= 0; --index) {
            Locale* locale = &available.list[static_cast<std::size_t>(index)];
            ConstructBogus(locale, "Locale::getAvailableLocales");
            Init(locale, uloc_getAvailable_nid_postfix(index), true, "Locale::getAvailableLocales");
        }
        available.count = available.list ? count : 0;
    });
    return available;
}

std::string KeywordValue(const char* name, const char* keyword, std::int32_t& status) {
    return Buffered([name, keyword](char* output, std::int32_t capacity, std::int32_t* error) {
        return uloc_getKeywordValue(name, keyword, output, capacity, error);
    }, status);
}

void SetKeyword(Locale* self, const char* keyword, const char* value, std::int32_t& status, const char* caller) {
    if (status > 0) return;
    if (status == NotTerminated) status = 0;
    const std::string name = Text(self->fullName, caller);
    const std::int32_t bufferLength = (std::max)(static_cast<std::int32_t>(name.size() + 1), Capacity);
    const std::int32_t newLength = uloc_setKeywordValue_nid_postfix(keyword, value, self->fullName, bufferLength, &status) + 1;
    if (status == BufferOverflow) {
        auto* newFullName = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(newLength)));
        if (!newFullName) {
            status = MemoryAllocation;
            return;
        }
        Store(newFullName, Text(self->fullName, caller), caller);
        if (self->fullName != self->fullNameBuffer) {
            if (self->baseName == self->fullName) self->baseName = newFullName;
            Free(self->fullName);
        }
        self->fullName = newFullName;
        status = 0;
        uloc_setKeywordValue_nid_postfix(keyword, value, self->fullName, newLength, &status);
    }
    if (status <= 0 && self->baseName == self->fullName) InitBaseName(self, status, caller);
}

template <typename TOperation>
void Resolve(Locale* self, std::int32_t* status, TOperation operation, const char* caller) {
    const std::int32_t incoming = ReadStatus(status, caller);
    if (incoming > 0) return;
    Writable(self, caller);
    std::int32_t local = incoming;
    const std::string name = Text(self->fullName, caller);
    const std::string resolved = Buffered([&](char* output, std::int32_t capacity, std::int32_t* error) {
        return operation(name.c_str(), output, capacity, error);
    }, local);
    if (local <= 0) {
        Init(self, resolved.c_str(), false, caller);
        if (self->isBogus) local = IllegalArgument;
    }
    WriteStatus(status, incoming, local, caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_686LocaleC2Ev_nid_postfix(Locale* self) {
    ConstructDefault(self, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC1Ev_nid_postfix(Locale* self) {
    ConstructDefault(self, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC2ENS0_11ELocaleTypeE_nid_postfix(Locale* self, std::int32_t) {
    ConstructBogus(self, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC1ENS0_11ELocaleTypeE_nid_postfix(Locale* self, std::int32_t) {
    ConstructBogus(self, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC2EPKcS2_S2_S2__nid_postfix(Locale* self, const char* language, const char* country,
                                                           const char* variant, const char* keywords) {
    ConstructNamed(self, language, country, variant, keywords, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(Locale* self, const char* language, const char* country,
                                                           const char* variant, const char* keywords) {
    ConstructNamed(self, language, country, variant, keywords, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC2ERKS0__nid_postfix(Locale* self, const Locale* other) {
    ConstructCopy(self, other, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC1ERKS0__nid_postfix(Locale* self, const Locale* other) {
    ConstructCopy(self, other, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC2EOS0__nid_postfix(Locale* self, Locale* other) {
    ConstructMoved(self, other, __func__);
}

void APS5_VABI _ZN6icu_686LocaleC1EOS0__nid_postfix(Locale* self, Locale* other) {
    ConstructMoved(self, other, __func__);
}

void APS5_VABI _ZN6icu_686LocaleD2Ev_nid_postfix(Locale* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_686LocaleD1Ev_nid_postfix(Locale* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_686LocaleD0Ev_nid_postfix(Locale* self) {
    Destroy(self, __func__);
    Free(self);
}

Locale* APS5_VABI _ZN6icu_686LocaleaSERKS0__nid_postfix(Locale* self, const Locale* other) {
    return Assign(Writable(self, __func__), Readable(other, __func__), __func__);
}

Locale* APS5_VABI _ZN6icu_686LocaleaSEOS0__nid_postfix(Locale* self, Locale* other) {
    return MoveAssign(Writable(self, __func__), Writable(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_686LocaleeqERKS0__nid_postfix(const Locale* self, const Locale* other) {
    const std::string otherName = Text(Readable(other, __func__)->fullName, __func__);
    return otherName == Text(Readable(self, __func__)->fullName, __func__);
}

Locale* APS5_VABI _ZNK6icu_686Locale5cloneEv_nid_postfix(const Locale* self) {
    Readable(self, __func__);
    auto* copy = static_cast<Locale*>(uprv_malloc_nid_postfix(sizeof(Locale)));
    if (!copy) return nullptr;
    try {
        ConstructCopy(copy, self, __func__);
    } catch (...) {
        if (GuestWritable_nid_no_patch(copy, sizeof(Locale))) Destroy(copy, __func__);
        uprv_free_nid_postfix(copy);
        throw;
    }
    return copy;
}

Locale* APS5_VABI _ZN6icu_686Locale4initEPKca_nid_postfix(Locale* self, const char* localeId, std::int8_t canonicalize) {
    return InitOrDefault(Writable(self, __func__), localeId, canonicalize != 0, __func__);
}

void APS5_VABI _ZN6icu_686Locale12initBaseNameER10UErrorCode_nid_postfix(Locale* self, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    std::int32_t local = incoming;
    InitBaseName(Writable(self, __func__), local, __func__);
    WriteStatus(status, incoming, local, __func__);
}

void APS5_VABI _ZN6icu_686Locale10setToBogusEv_nid_postfix(Locale* self) {
    SetToBogus(Writable(self, __func__));
}

std::int32_t APS5_VABI _ZNK6icu_686Locale8hashCodeEv_nid_postfix(const Locale* self) {
    const char* name = Readable(self, __func__)->fullName;
    return ustr_hashCharsN_nid_postfix(name, static_cast<std::int32_t>(Text(name, __func__).size()));
}

const char* APS5_VABI _ZNK6icu_686Locale11getLanguageEv(const Locale* self) {
    return reinterpret_cast<const char*>(self) + offsetof(Locale, language);
}

const char* APS5_VABI _ZNK6icu_686Locale9getScriptEv(const Locale* self) {
    return reinterpret_cast<const char*>(self) + offsetof(Locale, script);
}

const char* APS5_VABI _ZNK6icu_686Locale10getCountryEv(const Locale* self) {
    return reinterpret_cast<const char*>(self) + offsetof(Locale, country);
}

const char* APS5_VABI _ZNK6icu_686Locale10getVariantEv(const Locale* self) {
    Readable(self, __func__);
    return reinterpret_cast<const char*>(reinterpret_cast<std::uintptr_t>(self->baseName) +
                                         static_cast<std::uintptr_t>(static_cast<std::intptr_t>(self->variantBegin)));
}

const char* APS5_VABI _ZNK6icu_686Locale7getNameEv(const Locale* self) {
    return Readable(self, __func__)->fullName;
}

const char* APS5_VABI _ZNK6icu_686Locale11getBaseNameEv_nid_postfix(const Locale* self) {
    return Readable(self, __func__)->baseName;
}

const Locale* APS5_VABI _ZN6icu_686Locale10getDefaultEv_nid_postfix() {
    return Default(__func__);
}

void APS5_VABI _ZN6icu_686Locale10setDefaultERKS0_R10UErrorCode_nid_postfix(const Locale* locale, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0) return;
    uloc_setDefault_nid_postfix(Readable(locale, __func__)->fullName, status);
}

Locale* APS5_VABI _ZN6icu_686Locale14forLanguageTagENS_11StringPieceER10UErrorCode_nid_postfix(
    Locale* result, const char* tag, std::int32_t length, std::int32_t* status) {
    ConstructBogus(result, __func__);
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return result;
    std::int32_t local = incoming;
    const std::string input = Piece(tag, length, local, __func__);
    std::int32_t parsed = 0;
    std::string id;
    if (local <= 0) {
        id = Buffered([&input, &parsed](char* output, std::int32_t capacity, std::int32_t* error) {
            return uloc_forLanguageTag(input.c_str(), output, capacity, &parsed, error);
        }, local);
    }
    if (local <= 0 && parsed != length) local = IllegalArgument;
    if (local <= 0) {
        Init(result, id.c_str(), false, __func__);
        if (result->isBogus) local = IllegalArgument;
    }
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void APS5_VABI _ZNK6icu_686Locale13toLanguageTagERNS_8ByteSinkER10UErrorCode_nid_postfix(
    const Locale* self, Icu::LocaleByteSink* sink, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (Readable(self, __func__)->isBogus) {
        WriteStatus(status, incoming, IllegalArgument, __func__);
        return;
    }
    ulocimp_toLanguageTag_nid_postfix(self->fullName, sink, 0, status);
}

Locale* APS5_VABI _ZN6icu_686Locale14createFromNameEPKc_nid_postfix(Locale* result, const char* name) {
    if (!name) {
        ConstructCopy(result, Default(__func__), __func__);
        return result;
    }
    ConstructParts(result, "", nullptr, nullptr, nullptr, __func__);
    return Init(result, name, false, __func__);
}

Locale* APS5_VABI _ZN6icu_686Locale15createCanonicalEPKc_nid_postfix(Locale* result, const char* name) {
    ConstructParts(result, "", nullptr, nullptr, nullptr, __func__);
    return InitOrDefault(result, name, true, __func__);
}

void APS5_VABI _ZN6icu_686Locale16addLikelySubtagsER10UErrorCode_nid_postfix(Locale* self, std::int32_t* status) {
    Resolve(self, status, uloc_addLikelySubtags_nid_postfix, __func__);
}

void APS5_VABI _ZN6icu_686Locale15minimizeSubtagsER10UErrorCode_nid_postfix(Locale* self, std::int32_t* status) {
    Resolve(self, status, uloc_minimizeSubtags_nid_postfix, __func__);
}

void APS5_VABI _ZN6icu_686Locale12canonicalizeER10UErrorCode_nid_postfix(Locale* self, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (Writable(self, __func__)->isBogus) {
        WriteStatus(status, incoming, IllegalArgument, __func__);
        return;
    }
    const std::string uncanonicalized = Text(self->fullName, __func__);
    Init(self, uncanonicalized.c_str(), true, __func__);
    if (self->isBogus) WriteStatus(status, incoming, IllegalArgument, __func__);
}

void APS5_VABI _ZN6icu_686Locale14setFromPOSIXIDEPKc_nid_postfix(Locale* self, const char* posixId) {
    InitOrDefault(Writable(self, __func__), posixId, true, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_686Locale15getKeywordValueEPKcPciR10UErrorCode_nid_postfix(
    const Locale* self, const char* keyword, char* buffer, std::int32_t capacity, std::int32_t* status) {
    return uloc_getKeywordValue(Readable(self, __func__)->fullName, keyword, buffer, capacity, status);
}

void APS5_VABI _ZNK6icu_686Locale15getKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
    const Locale* self, const char* keyword, std::int32_t length, Icu::LocaleByteSink* sink, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (Readable(self, __func__)->isBogus) {
        WriteStatus(status, incoming, IllegalArgument, __func__);
        return;
    }
    std::int32_t local = incoming;
    const std::string name = Piece(keyword, length, local, __func__);
    if (local > 0) {
        WriteStatus(status, incoming, local, __func__);
        return;
    }
    ulocimp_getKeywordValue_nid_postfix(self->fullName, name.c_str(), sink, status);
}

void APS5_VABI _ZNK6icu_686Locale22getUnicodeKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
    const Locale* self, const char* keyword, std::int32_t length, Icu::LocaleByteSink* sink, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    std::int32_t local = incoming;
    const std::string name = Piece(keyword, length, local, __func__);
    if (local <= 0) {
        const char* legacyKey = uloc_toLegacyKey_nid_postfix(name.c_str());
        if (!legacyKey) {
            local = IllegalArgument;
        } else if (Readable(self, __func__)->isBogus) {
            local = IllegalArgument;
        } else {
            const std::string legacyValue = KeywordValue(self->fullName, legacyKey, local);
            if (local <= 0) {
                const char* unicodeValue = uloc_toUnicodeLocaleType(name.c_str(), legacyValue.c_str());
                if (!unicodeValue) {
                    local = IllegalArgument;
                } else {
                    Icu::AppendGuestSink(sink, unicodeValue, __func__);
                }
            }
        }
    }
    WriteStatus(status, incoming, local, __func__);
}

void APS5_VABI _ZN6icu_686Locale15setKeywordValueEPKcS2_R10UErrorCode_nid_postfix(Locale* self, const char* keyword,
                                                                                 const char* value, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    std::int32_t local = incoming;
    SetKeyword(Writable(self, __func__), keyword, value, local, __func__);
    WriteStatus(status, incoming, local, __func__);
}

void APS5_VABI _ZN6icu_686Locale15setKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
    Locale* self, const char* keyword, std::int32_t keywordLength, const char* value, std::int32_t valueLength,
    std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    std::int32_t local = incoming;
    const std::string name = Piece(keyword, keywordLength, local, __func__);
    const std::string text = Piece(value, valueLength, local, __func__);
    if (local <= 0) SetKeyword(Writable(self, __func__), name.c_str(), text.c_str(), local, __func__);
    WriteStatus(status, incoming, local, __func__);
}

void APS5_VABI _ZN6icu_686Locale22setUnicodeKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
    Locale* self, const char* keyword, std::int32_t keywordLength, const char* value, std::int32_t valueLength,
    std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    std::int32_t local = incoming;
    const std::string name = Piece(keyword, keywordLength, local, __func__);
    const std::string text = Piece(value, valueLength, local, __func__);
    if (local <= 0) {
        const char* legacyKey = uloc_toLegacyKey_nid_postfix(name.c_str());
        const char* legacyValue = nullptr;
        if (!legacyKey) {
            local = IllegalArgument;
        } else if (text.empty() || (legacyValue = uloc_toLegacyType_nid_postfix(name.c_str(), text.c_str()))) {
            SetKeyword(Writable(self, __func__), legacyKey, legacyValue, local, __func__);
        } else {
            local = IllegalArgument;
        }
    }
    WriteStatus(status, incoming, local, __func__);
}

const char* APS5_VABI _ZNK6icu_686Locale15getISO3LanguageEv_nid_postfix(const Locale* self) {
    return uloc_getISO3Language(Readable(self, __func__)->fullName);
}

const char* APS5_VABI _ZNK6icu_686Locale14getISO3CountryEv_nid_postfix(const Locale* self) {
    return uloc_getISO3Country(Readable(self, __func__)->fullName);
}

std::uint32_t APS5_VABI _ZNK6icu_686Locale7getLCIDEv_nid_postfix(const Locale* self) {
    return uloc_getLCID_nid_postfix(Readable(self, __func__)->fullName);
}

const char* const* APS5_VABI _ZN6icu_686Locale15getISOCountriesEv_nid_postfix() {
    return uloc_getISOCountries();
}

const char* const* APS5_VABI _ZN6icu_686Locale15getISOLanguagesEv_nid_postfix() {
    return uloc_getISOLanguages();
}

const Locale* APS5_VABI _ZN6icu_686Locale19getAvailableLocalesERi_nid_postfix(std::int32_t* count) {
    const AvailableLocales& available = Available();
    const KeptErrno kept;
    if (!GuestCopyOut_nid_no_patch(count, &available.count, sizeof(available.count))) GuestFault_nid_no_patch(__func__);
    return available.list.get();
}

Locale* APS5_VABI _ZN6icu_686Locale14getLocaleCacheEv_nid_postfix() {
    return Cache();
}

const Locale* APS5_VABI _ZN6icu_686Locale9getLocaleEi_nid_postfix(std::int32_t id) {
    return Cached(id);
}

const Locale* APS5_VABI _ZN6icu_686Locale7getRootEv_nid_postfix() {
    return Cached(Root);
}

const Locale* APS5_VABI _ZN6icu_686Locale10getEnglishEv_nid_postfix() {
    return Cached(English);
}

const Locale* APS5_VABI _ZN6icu_686Locale9getFrenchEv_nid_postfix() {
    return Cached(French);
}

const Locale* APS5_VABI _ZN6icu_686Locale9getGermanEv_nid_postfix() {
    return Cached(German);
}

const Locale* APS5_VABI _ZN6icu_686Locale10getItalianEv_nid_postfix() {
    return Cached(Italian);
}

const Locale* APS5_VABI _ZN6icu_686Locale11getJapaneseEv_nid_postfix() {
    return Cached(Japanese);
}

const Locale* APS5_VABI _ZN6icu_686Locale9getKoreanEv_nid_postfix() {
    return Cached(Korean);
}

const Locale* APS5_VABI _ZN6icu_686Locale10getChineseEv_nid_postfix() {
    return Cached(Chinese);
}

const Locale* APS5_VABI _ZN6icu_686Locale20getSimplifiedChineseEv_nid_postfix() {
    return Cached(China);
}

const Locale* APS5_VABI _ZN6icu_686Locale21getTraditionalChineseEv_nid_postfix() {
    return Cached(Taiwan);
}

const Locale* APS5_VABI _ZN6icu_686Locale9getFranceEv_nid_postfix() {
    return Cached(France);
}

const Locale* APS5_VABI _ZN6icu_686Locale10getGermanyEv_nid_postfix() {
    return Cached(Germany);
}

const Locale* APS5_VABI _ZN6icu_686Locale8getItalyEv_nid_postfix() {
    return Cached(Italy);
}

const Locale* APS5_VABI _ZN6icu_686Locale8getJapanEv_nid_postfix() {
    return Cached(Japan);
}

const Locale* APS5_VABI _ZN6icu_686Locale8getKoreaEv_nid_postfix() {
    return Cached(Korea);
}

const Locale* APS5_VABI _ZN6icu_686Locale8getChinaEv_nid_postfix() {
    return Cached(China);
}

const Locale* APS5_VABI _ZN6icu_686Locale6getPRCEv_nid_postfix() {
    return Cached(China);
}

const Locale* APS5_VABI _ZN6icu_686Locale9getTaiwanEv_nid_postfix() {
    return Cached(Taiwan);
}

const Locale* APS5_VABI _ZN6icu_686Locale5getUKEv_nid_postfix() {
    return Cached(UnitedKingdom);
}

const Locale* APS5_VABI _ZN6icu_686Locale5getUSEv_nid_postfix() {
    return Cached(UnitedStates);
}

const Locale* APS5_VABI _ZN6icu_686Locale9getCanadaEv_nid_postfix() {
    return Cached(Canada);
}

const Locale* APS5_VABI _ZN6icu_686Locale15getCanadaFrenchEv_nid_postfix() {
    return Cached(CanadaFrench);
}

void APS5_VABI _ZN6icu_686Locale8IteratorD2Ev_nid_postfix(Icu::LocaleIterator*) {}

void APS5_VABI _ZN6icu_686Locale8IteratorD1Ev_nid_postfix(Icu::LocaleIterator*) {}

void APS5_VABI _ZN6icu_686Locale8IteratorD0Ev_nid_postfix(Icu::LocaleIterator* self) {
    _ZdlPv_nid_postfix(self);
}

const char* APS5_VABI _ZNK6icu_6811LocaleBased11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(
    const Icu::LocaleBased* self, std::int32_t type, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    if (type != ValidLocale && type != ActualLocale) {
        WriteStatus(status, incoming, IllegalArgument, __func__);
        return nullptr;
    }
    Icu::LocaleBased based{};
    const KeptErrno kept;
    if (!GuestCopyIn_nid_no_patch(&based, self, sizeof(based))) GuestFault_nid_no_patch(__func__);
    return type == ValidLocale ? based.valid : based.actual;
}

Locale* APS5_VABI _ZNK6icu_6811LocaleBased9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(
    Locale* result, const Icu::LocaleBased* self, std::int32_t type, std::int32_t* status) {
    const char* id = _ZNK6icu_6811LocaleBased11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(self, type, status);
    ConstructParts(result, id ? id : "", nullptr, nullptr, nullptr, __func__);
    return result;
}

void APS5_VABI _ZN6icu_6811LocaleBased12setLocaleIDsEPKcS2__nid_postfix(Icu::LocaleBased* self, const char* valid,
                                                                       const char* actual) {
    Icu::LocaleBased based{};
    const KeptErrno kept;
    if (!GuestCopyIn_nid_no_patch(&based, self, sizeof(based))) GuestFault_nid_no_patch(__func__);
    for (const auto& [source, destination] : {std::pair{valid, based.valid}, std::pair{actual, based.actual}}) {
        if (!source) continue;
        std::array<char, Icu::LocaleFullNameCapacity> copy{};
        for (std::size_t index = 0; index < copy.size(); ++index) {
            if (!GuestCopyIn_nid_no_patch(&copy[index], source + index, 1)) GuestFault_nid_no_patch(__func__);
            if (!copy[index]) break;
        }
        copy.back() = 0;
        if (!GuestCopyOut_nid_no_patch(destination, copy.data(), copy.size())) GuestFault_nid_no_patch(__func__);
    }
}

void APS5_VABI _ZN6icu_6811LocaleBased12setLocaleIDsERKNS_6LocaleES3__nid_postfix(Icu::LocaleBased* self,
                                                                                 const Locale* valid,
                                                                                 const Locale* actual) {
    Icu::LocaleBased based{};
    {
        const KeptErrno kept;
        if (!GuestCopyIn_nid_no_patch(&based, self, sizeof(based))) GuestFault_nid_no_patch(__func__);
    }
    Store(based.valid, Text(Readable(valid, __func__)->fullName, __func__), __func__);
    Store(based.actual, Text(Readable(actual, __func__)->fullName, __func__), __func__);
}

}
