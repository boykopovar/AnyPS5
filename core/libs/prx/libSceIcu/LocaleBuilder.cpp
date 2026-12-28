// Derived from icu4c/source/common/localebuilder.cpp and uloc_tag.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/localebuilder.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uloc_tag.cpp
//
// The upstream files' notice, verbatim:
//   © 2019 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2015, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/LocaleBuilder.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

using Icu::CharString;
using Icu::Locale;
using Icu::LocaleBuilder;

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::size_t StringLimit = 357913941;
constexpr int NameTooLong = 63;
constexpr char AttributeKey[] = "attribute";

struct BuilderVtable {
    std::ptrdiff_t offsetToTop;
    const void* type;
    void (APS5_VABI* complete)(LocaleBuilder*);
    void (APS5_VABI* deleting)(LocaleBuilder*);
    const void* (APS5_VABI* dynamicClassId)(const void*);
};

constinit const BuilderVtable Vtable{
    0, nullptr, _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix, _ZN6icu_6813LocaleBuilderD0Ev_nid_postfix,
    _ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix,
};

struct KeptErrno {
    int value = errno;
    ~KeptErrno() { errno = value; }
};

LocaleBuilder* Writable(LocaleBuilder* self, const char* caller) {
    const KeptErrno kept;
    if (!self || !GuestWritable_nid_no_patch(self, sizeof(LocaleBuilder))) GuestFault_nid_no_patch(caller);
    return self;
}

const LocaleBuilder* Readable(const LocaleBuilder* self, const char* caller) {
    const KeptErrno kept;
    LocaleBuilder copy;
    if (!self || !GuestCopyIn_nid_no_patch(&copy, self, sizeof(copy))) GuestFault_nid_no_patch(caller);
    return self;
}

const Locale* ReadableLocale(const Locale* locale, const char* caller) {
    const KeptErrno kept;
    Locale copy;
    if (!locale || !GuestCopyIn_nid_no_patch(&copy, locale, sizeof(copy))) GuestFault_nid_no_patch(caller);
    return locale;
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

bool Alpha(char character) {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z');
}

bool Digit(char character) {
    return character >= '0' && character <= '9';
}

bool AlphaNumeric(char character) {
    return Alpha(character) || Digit(character);
}

char Lower(char character) {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : character;
}

using Subtag = std::string_view;

bool AllOf(Subtag text, bool (*test)(char)) {
    return std::all_of(text.begin(), text.end(), test);
}

bool AlphaNumericOfLength(Subtag text, std::size_t minimum, std::size_t maximum) {
    return text.size() >= minimum && text.size() <= maximum && AllOf(text, AlphaNumeric);
}

bool LanguageSubtag(Subtag text) {
    return text.size() >= 2 && text.size() <= 8 && AllOf(text, Alpha);
}

bool ScriptSubtag(Subtag text) {
    return text.size() == 4 && AllOf(text, Alpha);
}

bool RegionSubtag(Subtag text) {
    return (text.size() == 2 && AllOf(text, Alpha)) || (text.size() == 3 && AllOf(text, Digit));
}

bool VariantSubtag(Subtag text) {
    return AlphaNumericOfLength(text, 5, 8) || (text.size() == 4 && Digit(text[0]) && AllOf(text.substr(1), AlphaNumeric));
}

bool ExtensionSubtag(Subtag text) {
    return AlphaNumericOfLength(text, 2, 8);
}

bool PrivateUseSubtag(Subtag text) {
    return AlphaNumericOfLength(text, 1, 8);
}

bool AttributeSubtag(Subtag text) {
    return AlphaNumericOfLength(text, 3, 8);
}

bool KeySubtag(Subtag text) {
    return text.size() == 2 && AlphaNumeric(text[0]) && Alpha(text[1]);
}

bool TypeSubtag(Subtag text) {
    return AlphaNumericOfLength(text, 3, 8);
}

bool TransformKey(Subtag text) {
    return text.size() == 2 && Alpha(text[0]) && Digit(text[1]);
}

bool SeparatedList(Subtag text, bool (*test)(Subtag)) {
    std::size_t start = 0;
    bool open = false;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] == '-') {
            if (!open || !test(text.substr(start, index - start))) return false;
            open = false;
        } else if (!open) {
            start = index;
            open = true;
        }
    }
    return open && test(text.substr(start));
}

enum TransformState : std::int32_t { Start = 0, GotLanguage = 1, GotScript = 2, GotRegion = 3, GotVariant = 4, GotTKey = -1, GotTValue = 6 };

bool TransformedSubtag(std::int32_t& state, Subtag text) {
    switch (state) {
    case Start:
        if (LanguageSubtag(text)) {
            state = GotLanguage;
            return true;
        }
        if (TransformKey(text)) {
            state = GotTKey;
            return true;
        }
        return false;
    case GotLanguage:
        if (ScriptSubtag(text)) {
            state = GotScript;
            return true;
        }
        [[fallthrough]];
    case GotScript:
        if (RegionSubtag(text)) {
            state = GotRegion;
            return true;
        }
        [[fallthrough]];
    case GotRegion:
    case GotVariant:
        if (VariantSubtag(text)) {
            state = GotVariant;
            return true;
        }
        if (TransformKey(text)) {
            state = GotTKey;
            return true;
        }
        return false;
    case GotTKey:
        if (TypeSubtag(text)) {
            state = GotTValue;
            return true;
        }
        return false;
    case GotTValue:
        if (TransformKey(text)) {
            state = GotTKey;
            return true;
        }
        return TypeSubtag(text);
    }
    return false;
}

enum UnicodeState : std::int32_t { UnicodeStart = 0, GotKey = 1, GotType = 2 };

bool UnicodeSubtag(std::int32_t& state, Subtag text) {
    switch (state) {
    case UnicodeStart:
        if (KeySubtag(text)) {
            state = GotKey;
            return true;
        }
        return AttributeSubtag(text);
    case GotKey:
        if (KeySubtag(text)) return true;
        if (TypeSubtag(text)) {
            state = GotType;
            return true;
        }
        return false;
    case GotType:
        if (KeySubtag(text)) {
            state = GotKey;
            return true;
        }
        return TypeSubtag(text);
    }
    return false;
}

bool StatefulList(Subtag text, bool (*test)(std::int32_t&, Subtag)) {
    std::int32_t state = 0;
    std::size_t start = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] != '-') continue;
        if (!test(state, text.substr(start, index - start))) return false;
        start = index + 1;
    }
    return test(state, text.substr(start)) && state >= 0;
}

bool ExtensionValue(char key, Subtag text) {
    switch (Lower(key)) {
    case 'u':
        return StatefulList(text, UnicodeSubtag);
    case 't':
        return StatefulList(text, TransformedSubtag);
    case 'x':
        return SeparatedList(text, PrivateUseSubtag);
    default:
        return SeparatedList(text, ExtensionSubtag);
    }
}

void Transform(std::string& text) {
    for (char& character : text) character = character == '_' ? '-' : Lower(character);
}

bool KeywordValueValid(const std::string& key, const std::string& value) {
    if (key.size() == 1) return AlphaNumeric(Lower(key[0])) && ExtensionValue(key[0], value);
    if (key == AttributeKey) return SeparatedList(value, AttributeSubtag);
    const char* unicodeKey = uloc_toUnicodeLocaleKey_nid_postfix(key.c_str());
    const char* unicodeType = uloc_toUnicodeLocaleType(key.c_str(), value.c_str());
    return unicodeKey && unicodeType && KeySubtag(unicodeKey) && SeparatedList(unicodeType, TypeSubtag);
}

bool GuestWritable(void* memory, std::size_t size) {
    const KeptErrno kept;
    return GuestWritable_nid_no_patch(memory, size);
}

CharString* NewCharString(const std::string& text, const char* caller) {
    constexpr std::int64_t Largest = (std::numeric_limits<std::int32_t>::max)();
    const std::int64_t needed = static_cast<std::int64_t>(text.size()) + 1;
    if (needed > Largest) return nullptr;
    auto* string = static_cast<CharString*>(uprv_malloc_nid_postfix(sizeof(CharString)));
    if (!string) return nullptr;
    if (!GuestWritable(string, sizeof(CharString))) {
        uprv_free_nid_postfix(string);
        GuestFault_nid_no_patch(caller);
    }
    string->data = string->stackBuffer;
    string->capacity = Icu::CharStringStackCapacity;
    string->needToRelease = 0;
    string->stackBuffer[0] = 0;
    string->length = 0;
    if (needed > string->capacity) {
        const std::int64_t preferred = needed + string->capacity;
        char* buffer = nullptr;
        std::int64_t capacity = preferred;
        if (preferred <= Largest) buffer = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(preferred)));
        if (!buffer) {
            buffer = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(needed)));
            capacity = needed;
        }
        if (!buffer) {
            uprv_free_nid_postfix(string);
            return nullptr;
        }
        if (!GuestWritable(buffer, static_cast<std::size_t>(capacity))) {
            uprv_free_nid_postfix(buffer);
            uprv_free_nid_postfix(string);
            GuestFault_nid_no_patch(caller);
        }
        buffer[0] = 0;
        string->data = buffer;
        string->capacity = static_cast<std::int32_t>(capacity);
        string->needToRelease = 1;
    }
    std::memcpy(string->data, text.data(), text.size());
    string->data[text.size()] = 0;
    string->length = static_cast<std::int32_t>(text.size());
    return string;
}

void DeleteCharString(CharString* string) {
    if (!string) return;
    if (string->needToRelease) uprv_free_nid_postfix(string->data);
    uprv_free_nid_postfix(string);
}

Locale* NewDefaultLocale() {
    auto* locale = static_cast<Locale*>(uprv_malloc_nid_postfix(sizeof(Locale)));
    if (!locale) return nullptr;
    try {
        _ZN6icu_686LocaleC1Ev_nid_postfix(locale);
    } catch (...) {
        uprv_free_nid_postfix(locale);
        throw;
    }
    return locale;
}

void DeleteLocale(Locale* locale) {
    if (locale) _ZN6icu_686LocaleD0Ev_nid_postfix(locale);
}

std::string KeywordValue(const Locale* locale, const std::string& key, std::int32_t& status) {
    if (status > 0) return {};
    if (locale->isBogus) {
        status = IllegalArgument;
        return {};
    }
    const std::int32_t incoming = status;
    const std::int32_t needed = (std::max)(uloc_getKeywordValue(locale->fullName, key.c_str(), nullptr, 0, &status), 0);
    if (status > 0 && status != BufferOverflow) return {};
    std::string value(static_cast<std::size_t>(needed) + 1, '\0');
    status = incoming;
    const std::int32_t length = uloc_getKeywordValue(locale->fullName, key.c_str(), value.data(), needed + 1, &status);
    value.resize(static_cast<std::size_t>(std::clamp(length, 0, needed)));
    return value;
}

void SetKeyword(Locale* locale, const char* key, const char* value, std::int32_t& status) {
    _ZN6icu_686Locale15setKeywordValueEPKcS2_R10UErrorCode_nid_postfix(locale, key, value, &status);
}

void CopyExtensions(const Locale* from, const std::vector<std::string>* keywords, Locale* to, bool validate,
                    std::int32_t& status, const char* caller) {
    if (status > 0) return;
    std::vector<std::string> owned;
    if (!keywords) {
        if (!Icu::LocaleKeywordNames(Text(from->fullName, caller).c_str(), owned, status) || owned.empty()) return;
        keywords = &owned;
    }
    for (const std::string& key : *keywords) {
        std::string value = KeywordValue(from, key, status);
        if (status > 0) return;
        if (key == AttributeKey) Transform(value);
        if (validate && !KeywordValueValid(key, value)) {
            status = IllegalArgument;
            return;
        }
        SetKeyword(to, key.c_str(), value.c_str(), status);
        if (status > 0) return;
    }
}

void ClearUnicodeKeywords(Locale* locale, std::int32_t& status, const char* caller) {
    SetKeyword(locale, AttributeKey, "", status);
    if (status > 0) return;
    std::vector<std::string> keywords;
    if (!Icu::LocaleKeywordNames(Text(locale->fullName, caller).c_str(), keywords, status) || keywords.empty()) return;
    for (const std::string& legacyKey : keywords) {
        if (status > 0) return;
        const char* key = uloc_toUnicodeLocaleKey_nid_postfix(legacyKey.c_str());
        if (!key) {
            status = IllegalArgument;
            return;
        }
        _ZN6icu_686Locale22setUnicodeKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
            locale, key, static_cast<std::int32_t>(std::strlen(key)), nullptr, 0, &status);
    }
}

struct ParsedLocale {
    Locale value{};

    ParsedLocale() = default;
    ParsedLocale(const ParsedLocale&) = delete;
    ParsedLocale& operator=(const ParsedLocale&) = delete;
    ~ParsedLocale() { _ZN6icu_686LocaleD1Ev_nid_postfix(&value); }
};

void SetUnicodeExtensions(Locale* locale, const std::string& value, std::int32_t& status, const char* caller) {
    const std::string tag = "und-u-" + value;
    ParsedLocale parsed;
    _ZN6icu_686Locale14forLanguageTagENS_11StringPieceER10UErrorCode_nid_postfix(
        &parsed.value, tag.c_str(), static_cast<std::int32_t>(std::strlen(tag.c_str())), &status);
    CopyExtensions(&parsed.value, nullptr, locale, false, status, caller);
}

void SetField(LocaleBuilder* self, const char* data, std::int32_t length, char* destination, bool (*test)(Subtag),
              const char* caller) {
    if (self->status > 0) return;
    if (length == 0) {
        destination[0] = 0;
        return;
    }
    std::int32_t local = 0;
    const std::string input = Piece(data, length, local, caller);
    if (local > 0 || !test(input)) {
        self->status = IllegalArgument;
        return;
    }
    std::memcpy(destination, input.data(), input.size());
    destination[input.size()] = 0;
}

std::string StatusPiece(LocaleBuilder* self, const char* data, std::int32_t length, const char* caller) {
    std::int32_t local = self->status;
    std::string text = Piece(data, length, local, caller);
    self->status = local;
    return text;
}

LocaleBuilder* SetVariant(LocaleBuilder* self, const char* data, std::int32_t length, const char* caller) {
    if (self->status > 0) return self;
    if (length == 0) {
        DeleteCharString(self->variant);
        self->variant = nullptr;
        return self;
    }
    std::string variant = StatusPiece(self, data, length, caller);
    if (self->status > 0) return self;
    Transform(variant);
    CharString* newVariant = NewCharString(variant, caller);
    if (!newVariant) {
        self->status = MemoryAllocation;
        return self;
    }
    if (!SeparatedList(variant, VariantSubtag)) {
        DeleteCharString(newVariant);
        self->status = IllegalArgument;
        return self;
    }
    DeleteCharString(self->variant);
    self->variant = newVariant;
    return self;
}

LocaleBuilder* Clear(LocaleBuilder* self) {
    self->status = 0;
    self->language[0] = 0;
    self->script[0] = 0;
    self->region[0] = 0;
    DeleteCharString(self->variant);
    self->variant = nullptr;
    DeleteLocale(self->extensions);
    self->extensions = nullptr;
    return self;
}

void Construct(LocaleBuilder* self) {
    std::memset(self, 0, sizeof(*self));
    self->vtable = &Vtable.complete;
}

void Destroy(LocaleBuilder* self) {
    DeleteCharString(self->variant);
    DeleteLocale(self->extensions);
}

Locale* MakeBogus(Locale* result) {
    _ZN6icu_686LocaleC1Ev_nid_postfix(result);
    _ZN6icu_686Locale10setToBogusEv_nid_postfix(result);
    return result;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(LocaleBuilder* self) {
    Construct(Writable(self, __func__));
}

void APS5_VABI _ZN6icu_6813LocaleBuilderC2Ev_nid_postfix(LocaleBuilder* self) {
    Construct(Writable(self, __func__));
}

void APS5_VABI _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix(LocaleBuilder* self) {
    Destroy(Writable(self, __func__));
}

void APS5_VABI _ZN6icu_6813LocaleBuilderD2Ev_nid_postfix(LocaleBuilder* self) {
    Destroy(Writable(self, __func__));
}

void APS5_VABI _ZN6icu_6813LocaleBuilderD0Ev_nid_postfix(LocaleBuilder* self) {
    Destroy(Writable(self, __func__));
    uprv_free_nid_postfix(self);
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder9setLocaleERKNS_6LocaleE_nid_postfix(LocaleBuilder* self,
                                                                                    const Locale* locale) {
    Clear(Writable(self, __func__));
    ReadableLocale(locale, __func__);
    using Field = std::tuple<const char*, char*, bool (*)(Subtag)>;
    for (const auto& [text, destination, test] : {
             Field{_ZNK6icu_686Locale11getLanguageEv(locale), self->language, LanguageSubtag},
             Field{_ZNK6icu_686Locale9getScriptEv(locale), self->script, ScriptSubtag},
             Field{_ZNK6icu_686Locale10getCountryEv(locale), self->region, RegionSubtag}}) {
        const std::string field = Text(text, __func__);
        SetField(self, field.c_str(), static_cast<std::int32_t>(field.size()), destination, test, __func__);
    }
    const char* variant = _ZNK6icu_686Locale10getVariantEv(locale);
    const std::string variantText = variant ? Text(variant, __func__) : std::string();
    SetVariant(self, variantText.c_str(), static_cast<std::int32_t>(variantText.size()), __func__);
    self->extensions = _ZNK6icu_686Locale5cloneEv_nid_postfix(locale);
    if (!self->extensions) self->status = MemoryAllocation;
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder14setLanguageTagENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* tag, std::int32_t length) {
    Writable(self, __func__);
    ParsedLocale parsed;
    _ZN6icu_686Locale14forLanguageTagENS_11StringPieceER10UErrorCode_nid_postfix(&parsed.value, tag, length, &self->status);
    if (self->status <= 0) _ZN6icu_6813LocaleBuilder9setLocaleERKNS_6LocaleE_nid_postfix(self, &parsed.value);
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* language, std::int32_t length) {
    SetField(Writable(self, __func__), language, length, self->language, LanguageSubtag, __func__);
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder9setScriptENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* script, std::int32_t length) {
    SetField(Writable(self, __func__), script, length, self->script, ScriptSubtag, __func__);
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder9setRegionENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* region, std::int32_t length) {
    SetField(Writable(self, __func__), region, length, self->region, RegionSubtag, __func__);
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* variant, std::int32_t length) {
    return SetVariant(Writable(self, __func__), variant, length, __func__);
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, char key, const char* value, std::int32_t length) {
    if (Writable(self, __func__)->status > 0) return self;
    if (!AlphaNumeric(key)) {
        self->status = IllegalArgument;
        return self;
    }
    std::string text = StatusPiece(self, value, length, __func__);
    if (self->status > 0) return self;
    Transform(text);
    if (!text.empty() && !ExtensionValue(key, text)) {
        self->status = IllegalArgument;
        return self;
    }
    if (!self->extensions) {
        self->extensions = NewDefaultLocale();
        if (!self->extensions) {
            self->status = MemoryAllocation;
            return self;
        }
    }
    if (Lower(key) != 'u') {
        _ZN6icu_686Locale15setKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
            self->extensions, &key, 1, text.c_str(), static_cast<std::int32_t>(std::strlen(text.c_str())), &self->status);
        return self;
    }
    std::int32_t status = self->status;
    ClearUnicodeKeywords(self->extensions, status, __func__);
    if (status <= 0 && length != 0) SetUnicodeExtensions(self->extensions, text, status, __func__);
    self->status = status;
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(
    LocaleBuilder* self, const char* key, std::int32_t keyLength, const char* type, std::int32_t typeLength) {
    if (Writable(self, __func__)->status > 0) return self;
    std::int32_t local = 0;
    const std::string keyText = Piece(key, keyLength, local, __func__);
    const std::string typeText = Piece(type, typeLength, local, __func__);
    if (local > 0 || !KeySubtag(keyText) || (typeLength != 0 && !SeparatedList(typeText, TypeSubtag))) {
        self->status = IllegalArgument;
        return self;
    }
    if (!self->extensions) self->extensions = NewDefaultLocale();
    if (!self->extensions) {
        self->status = MemoryAllocation;
        return self;
    }
    _ZN6icu_686Locale22setUnicodeKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
        self->extensions, key, keyLength, type, typeLength, &self->status);
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder25addUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* attribute, std::int32_t length) {
    std::string value = StatusPiece(Writable(self, __func__), attribute, length, __func__);
    if (self->status > 0) return self;
    Transform(value);
    if (!AttributeSubtag(value)) {
        self->status = IllegalArgument;
        return self;
    }
    std::int32_t status = self->status;
    if (!self->extensions) {
        self->extensions = NewDefaultLocale();
        if (!self->extensions) {
            self->status = MemoryAllocation;
            return self;
        }
        SetKeyword(self->extensions, AttributeKey, value.c_str(), status);
        self->status = status;
        return self;
    }
    std::int32_t local = 0;
    std::string attributes = KeywordValue(self->extensions, AttributeKey, local);
    if (local > 0) {
        SetKeyword(self->extensions, AttributeKey, value.c_str(), status);
        self->status = status;
        return self;
    }
    Transform(attributes);
    std::string updated;
    bool inserted = false;
    for (std::size_t start = 0; start < attributes.size(); start += std::strlen(attributes.c_str() + start) + 1) {
        const char* current = attributes.c_str() + start;
        if (!inserted) {
            const int order = std::strcmp(current, value.c_str());
            if (order == 0) return self;
            if (order > 0) {
                if (!updated.empty()) updated += '_';
                updated += value;
                inserted = true;
            }
        }
        if (!updated.empty()) updated += '_';
        updated += current;
    }
    if (!inserted) {
        if (!updated.empty()) updated += '_';
        updated += value;
    }
    SetKeyword(self->extensions, AttributeKey, updated.c_str(), status);
    self->status = status;
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder28removeUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(
    LocaleBuilder* self, const char* attribute, std::int32_t length) {
    std::string value = StatusPiece(Writable(self, __func__), attribute, length, __func__);
    if (self->status > 0) return self;
    Transform(value);
    if (!AttributeSubtag(value)) {
        self->status = IllegalArgument;
        return self;
    }
    if (!self->extensions) return self;
    std::int32_t local = 0;
    std::string attributes = KeywordValue(self->extensions, AttributeKey, local);
    if (local > 0 || attributes.empty()) return self;
    for (char& character : attributes) character = character == '_' || character == '-' ? '\0' : Lower(character);
    std::string updated;
    bool found = false;
    for (std::size_t start = 0; start < attributes.size(); start += std::strlen(attributes.c_str() + start) + 1) {
        const char* current = attributes.c_str() + start;
        if (std::strcmp(current, value.c_str()) == 0) {
            found = true;
        } else {
            if (!updated.empty()) updated += '_';
            updated += current;
        }
    }
    if (found) {
        std::int32_t status = self->status;
        SetKeyword(self->extensions, AttributeKey, updated.c_str(), status);
        self->status = status;
    }
    return self;
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(LocaleBuilder* self) {
    return Clear(Writable(self, __func__));
}

LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder15clearExtensionsEv_nid_postfix(LocaleBuilder* self) {
    DeleteLocale(Writable(self, __func__)->extensions);
    self->extensions = nullptr;
    return self;
}

void APS5_VABI _ZN6icu_6813LocaleBuilder18copyExtensionsFromERKNS_6LocaleER10UErrorCode_nid_postfix(
    LocaleBuilder* self, const Locale* source, std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    Writable(self, __func__);
    std::int32_t local = incoming;
    std::vector<std::string> keywords;
    if (!Icu::LocaleKeywordNames(Text(ReadableLocale(source, __func__)->fullName, __func__).c_str(), keywords, local) ||
        keywords.empty()) {
        WriteStatus(status, incoming, local, __func__);
        return;
    }
    if (!self->extensions) {
        self->extensions = NewDefaultLocale();
        if (!self->extensions) {
            self->status = MemoryAllocation;
            WriteStatus(status, incoming, local, __func__);
            return;
        }
    }
    CopyExtensions(source, &keywords, self->extensions, false, local, __func__);
    WriteStatus(status, incoming, local, __func__);
}

Locale* APS5_VABI _ZN6icu_6813LocaleBuilder5buildER10UErrorCode_nid_postfix(Locale* result, LocaleBuilder* self,
                                                                          std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return MakeBogus(result);
    if (Readable(self, __func__)->status > 0) {
        WriteStatus(status, incoming, self->status, __func__);
        return MakeBogus(result);
    }
    std::string name = self->language;
    if (self->script[0]) name.append("-").append(self->script);
    if (self->region[0]) name.append("-").append(self->region);
    if (self->variant) name.append("-").append(Text(self->variant->data, __func__));
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(result, name.c_str(), nullptr, nullptr, nullptr);
    std::int32_t local = incoming;
    try {
        if (self->extensions) CopyExtensions(self->extensions, nullptr, result, true, local, __func__);
        WriteStatus(status, incoming, local, __func__);
    } catch (...) {
        _ZN6icu_686LocaleD1Ev_nid_postfix(result);
        throw;
    }
    if (local > 0) {
        _ZN6icu_686LocaleD1Ev_nid_postfix(result);
        MakeBogus(result);
    }
    return result;
}

std::int8_t APS5_VABI _ZNK6icu_6813LocaleBuilder11copyErrorToER10UErrorCode_nid_postfix(const LocaleBuilder* self,
                                                                                       std::int32_t* status) {
    const std::int32_t incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 1;
    WriteStatus(status, incoming, Readable(self, __func__)->status, __func__);
    return self->status > 0;
}

}
