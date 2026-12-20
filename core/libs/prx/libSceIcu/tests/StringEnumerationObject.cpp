#include "prx/libSceIcu/StringEnumerationObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Enumeration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::size_t EnumerationSize = 120;
constexpr std::size_t WrapperSize = 128;
constexpr std::size_t Unistr = 8;
constexpr std::size_t CharsBuffer = 72;
constexpr std::size_t Chars = 104;
constexpr std::size_t CharsCapacity = 112;
constexpr std::size_t Uenum = 120;
constexpr std::size_t Slots = 11;

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using CloneFunction = void* (APS5_VABI*)(const void*);
using ClassIdFunction = const void* (APS5_VABI*)(const void*);
using CountFunction = std::int32_t (APS5_VABI*)(const void*, std::int32_t*);
using NextFunction = const char* (APS5_VABI*)(void*, std::int32_t*, std::int32_t*);
using UnicodeNextFunction = const char16_t* (APS5_VABI*)(void*, std::int32_t*, std::int32_t*);
using StringNextFunction = const void* (APS5_VABI*)(void*, std::int32_t*);
using ResetFunction = void (APS5_VABI*)(void*, std::int32_t*);
using EqualsFunction = std::int8_t (APS5_VABI*)(const void*, const void*);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "string enumeration object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "string enumeration object test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    return false;
}

int liveAllocations = 0;
int allocationsBeforeFailure = -1;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (allocationsBeforeFailure == 0) return nullptr;
    if (allocationsBeforeFailure > 0) --allocationsBeforeFailure;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

template <typename T>
T Get(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename T>
void Put(void* object, std::size_t offset, T value) {
    std::memcpy(static_cast<unsigned char*>(object) + offset, &value, sizeof(value));
}

const Slot* VtableOf(const void* object) {
    return Get<const Slot*>(object, 0);
}

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(VtableOf(object)[slot]));
}

std::int16_t Flags(const void* string) {
    return Get<std::int16_t>(string, 8);
}

std::int32_t Length(const void* string) {
    const std::int16_t flags = Flags(string);
    return flags >= 0 ? flags >> 5 : Get<std::int32_t>(string, 12);
}

const char16_t* UnitsOf(const void* string) {
    if (Flags(string) & 2) return reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(string) + 10);
    return Get<const char16_t*>(string, 24);
}

std::u16string TextOf(const void* string) {
    return {UnitsOf(string), static_cast<std::size_t>(Length(string))};
}

std::int32_t RefCountOf(const void* string) {
    return reinterpret_cast<const std::int32_t*>(Get<const char16_t*>(string, 24))[-1];
}

class GuestString {
public:
    enum class Kind { Stack, Alias, Shared, Bogus };

    GuestString(std::u16string text, Kind kind) : units(std::move(text)) {
        const auto length = static_cast<std::int32_t>(units.size());
        if (kind == Kind::Bogus) {
            SetFlags(1);
            return;
        }
        if (kind == Kind::Stack) {
            SetFlags(static_cast<std::int16_t>(2 | (length << 5)));
            std::memcpy(raw + 10, units.data(), units.size() * sizeof(char16_t));
            return;
        }
        const std::int16_t storage = kind == Kind::Alias ? 8 : 4;
        if (length <= 0x3ff) {
            SetFlags(static_cast<std::int16_t>(storage | (length << 5)));
        } else {
            SetFlags(static_cast<std::int16_t>(0xffe0 | storage));
            Put(raw, 12, length);
        }
        Put(raw, 16, length + 1);
        const char16_t* array = units.data();
        if (kind == Kind::Shared) {
            shared.resize(1 + (units.size() + 2) / 2);
            shared[0] = 1;
            auto* sharedUnits = reinterpret_cast<char16_t*>(shared.data() + 1);
            std::memcpy(sharedUnits, units.data(), units.size() * sizeof(char16_t));
            sharedUnits[units.size()] = 0;
            array = sharedUnits;
        }
        Put(raw, 24, array);
    }

    GuestString(const GuestString&) = delete;
    GuestString& operator=(const GuestString&) = delete;

    const void* get() const {
        return raw;
    }

    std::int32_t references() const {
        return shared.empty() ? 0 : shared[0];
    }

private:
    void SetFlags(std::int16_t flags) {
        Put(raw, 8, flags);
    }

    alignas(8) unsigned char raw[64]{};
    std::u16string units;
    std::vector<std::int32_t> shared;
};

struct alignas(8) Object {
    unsigned char bytes[160]{};

    void* get() {
        return bytes;
    }
};

struct TestTable {
    std::ptrdiff_t offsetToTop = 0;
    const void* typeInfo = nullptr;
    Slot slots[Slots]{};
};

void* UnistrOf(void* self) {
    return static_cast<unsigned char*>(self) + Unistr;
}

std::int32_t& IndexOf(void* self) {
    return *reinterpret_cast<std::int32_t*>(static_cast<unsigned char*>(self) + EnumerationSize);
}

std::string LongWord(char letter, std::size_t length) {
    return std::string(length, letter);
}

const std::vector<std::pair<std::string, bool>> charWords = {{"alpha", true}, {"", false}, {LongWord('x', 40), false}, {"\xff", false}};
int destroyed = 0;

std::int32_t APS5_VABI CharWordsCount(const void*, std::int32_t*) {
    return static_cast<std::int32_t>(charWords.size());
}

const char* APS5_VABI CharWordsNext(void* self, std::int32_t* resultLength, std::int32_t* status) {
    if (*status > 0) return nullptr;
    std::int32_t& index = IndexOf(self);
    if (index >= static_cast<std::int32_t>(charWords.size())) return nullptr;
    const auto& word = charWords[static_cast<std::size_t>(index++)];
    if (resultLength) *resultLength = word.second ? -1 : static_cast<std::int32_t>(word.first.size());
    return word.first.c_str();
}

void APS5_VABI WordsReset(void* self, std::int32_t*) {
    IndexOf(self) = 0;
}

void APS5_VABI TestDestroy(void* self) {
    ++destroyed;
    _ZN6icu_6817StringEnumerationD2Ev_nid_postfix(self);
}

std::vector<const GuestString*> guestStrings;
int stringNextCalls = 0;

std::int32_t APS5_VABI GuestStringsCount(const void*, std::int32_t*) {
    return static_cast<std::int32_t>(guestStrings.size());
}

const void* APS5_VABI GuestStringsNext(void* self, std::int32_t*) {
    ++stringNextCalls;
    std::int32_t& index = IndexOf(self);
    if (index >= static_cast<std::int32_t>(guestStrings.size())) return nullptr;
    return guestStrings[static_cast<std::size_t>(index++)]->get();
}

std::int8_t APS5_VABI AlwaysEqual(const void*, const void*) {
    return 1;
}

TestTable MakeTable(void* object) {
    TestTable table;
    std::memcpy(table.slots, VtableOf(object), sizeof(table.slots));
    table.slots[0] = reinterpret_cast<Slot>(&TestDestroy);
    table.slots[1] = nullptr;
    return table;
}

void Layout() {
    Object object;
    void* self = object.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    const Slot* vtable = VtableOf(self);
    Expect(vtable != nullptr, "StringEnumeration constructor stores a vtable");
    ExpectInt(reinterpret_cast<const std::ptrdiff_t*>(vtable)[-2], 0, "offset to top");
    Expect(vtable[-1] == nullptr, "the vtable has no RTTI record");
    for (std::size_t slot = 0; slot < Slots; ++slot) Expect(vtable[slot] != nullptr, "every StringEnumeration slot is filled");
    Expect(vtable[4] == vtable[8], "count and reset are both pure");
    Expect(vtable[4] != vtable[5] && vtable[4] != vtable[7], "next and snext are not pure");
    Expect(SlotAt<CloneFunction>(self, 3)(self) == nullptr, "StringEnumeration::clone returns null");
    void* unistr = UnistrOf(self);
    ExpectInt(Flags(unistr), 2, "unistr starts as an empty short string");
    const Slot* stringTable = VtableOf(unistr);
    Expect(stringTable != nullptr && stringTable[-1] == nullptr, "unistr has a UnicodeString vtable");
    Expect(SlotAt<ClassIdFunction>(unistr, 2)(unistr) == _ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix(),
           "unistr slot 2 is UnicodeString::getDynamicClassID");
    Expect(Get<char*>(self, Chars) == static_cast<char*>(self) + CharsBuffer, "chars points at charsBuffer");
    ExpectInt(Get<std::int32_t>(self, CharsCapacity), 32, "charsCapacity");
    _ZN6icu_6817StringEnumerationD2Ev_nid_postfix(self);
    Expect(VtableOf(self) == vtable, "the destructor leaves the StringEnumeration vtable");
}

void CharsCapacityGrowth() {
    Object object;
    void* self = object.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    std::int32_t status = Success;
    _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 32, &status);
    Expect(Get<char*>(self, Chars) == static_cast<char*>(self) + CharsBuffer && liveAllocations == 0, "capacity 32 fits charsBuffer");
    _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 33, &status);
    ExpectInt(Get<std::int32_t>(self, CharsCapacity), 48, "growth by half avoids thrashing");
    ExpectInt(liveAllocations, 1, "grown chars come from uprv_malloc");
    _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 100, &status);
    ExpectInt(Get<std::int32_t>(self, CharsCapacity), 100, "a large request is taken as is");
    ExpectInt(liveAllocations, 1, "the old chars are freed");
    status = IllegalArgument;
    _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 500, &status);
    ExpectInt(Get<std::int32_t>(self, CharsCapacity), 100, "a failed status leaves the capacity");
    status = Success;
    allocationsBeforeFailure = 0;
    _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 500, &status);
    allocationsBeforeFailure = -1;
    ExpectInt(status, MemoryAllocationError, "allocation failure status");
    Expect(Get<char*>(self, Chars) == static_cast<char*>(self) + CharsBuffer, "allocation failure falls back to charsBuffer");
    ExpectInt(Get<std::int32_t>(self, CharsCapacity), 32, "allocation failure resets the capacity");
    ExpectInt(liveAllocations, 0, "allocation failure frees the old chars");
    status = Success;
    _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 40, &status);
    _ZN6icu_6817StringEnumerationD1Ev_nid_postfix(self);
    ExpectInt(liveAllocations, 0, "the destructor frees grown chars");
}

void SetChars() {
    Object object;
    void* self = object.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    void* unistr = UnistrOf(self);
    std::int32_t status = Success;
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, "abc", -1, &status) == unistr, "setChars returns unistr");
    Expect(TextOf(unistr) == u"abc" && (Flags(unistr) & 2) && UnitsOf(unistr)[3] == 0, "setChars widens and terminates a short string");
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, "a\xe9z", 2, &status) == unistr, "setChars with a length");
    Expect(TextOf(unistr) == u"aé", "setChars maps bytes to code units");
    const std::string word = LongWord('w', 30);
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, word.c_str(), 30, &status) == unistr, "setChars long");
    ExpectInt(Flags(unistr) & 0x1f, 4, "a long string moves to a reference-counted buffer");
    ExpectInt(Get<std::int32_t>(unistr, 16), 38, "the buffer capacity is rounded like ICU");
    ExpectInt(RefCountOf(unistr), 1, "the new buffer has one reference");
    Expect(TextOf(unistr) == std::u16string(30, u'w') && UnitsOf(unistr)[30] == 0, "long setChars contents");
    ExpectInt(liveAllocations, 1, "the long buffer comes from uprv_malloc");
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, "hi", 2, &status) == unistr, "setChars short again");
    Expect(TextOf(unistr) == u"hi" && (Flags(unistr) & 0x1f) == 4, "a short string keeps the owned buffer");
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, nullptr, 3, &status) == nullptr, "null chars");
    ExpectInt(status, Success, "null chars keep the status");
    status = IllegalArgument;
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, "x", 1, &status) == nullptr, "failed status");
    Expect(TextOf(unistr) == u"hi", "a failed status leaves unistr");
    _ZN6icu_6817StringEnumerationD1Ev_nid_postfix(self);
    ExpectInt(liveAllocations, 0, "the destructor releases the unistr buffer");

    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    status = Success;
    allocationsBeforeFailure = 0;
    Expect(_ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, word.c_str(), 30, &status) == nullptr, "setChars allocation failure");
    allocationsBeforeFailure = -1;
    ExpectInt(status, MemoryAllocationError, "setChars allocation failure status");
    ExpectInt(Flags(unistr), 1, "setChars allocation failure leaves unistr bogus");
    _ZN6icu_6817StringEnumerationD1Ev_nid_postfix(self);

    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    auto* unreadable = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    Expect(Faults([&] { _ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(self, "a", 1, unreadable); }), "setChars reads the status");
    Expect(Faults([&] { _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(self, 64, unreadable); }),
           "ensureCharsCapacity reads the status");
    _ZN6icu_6817StringEnumerationD1Ev_nid_postfix(self);
}

void BaseStringNext() {
    Object object;
    void* self = object.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    TestTable table = MakeTable(self);
    table.slots[4] = reinterpret_cast<Slot>(&CharWordsCount);
    table.slots[5] = reinterpret_cast<Slot>(&CharWordsNext);
    table.slots[8] = reinterpret_cast<Slot>(&WordsReset);
    Put(self, 0, &table.slots[0]);
    IndexOf(self) = 0;
    void* unistr = UnistrOf(self);
    std::int32_t status = Success;
    auto snext = SlotAt<StringNextFunction>(self, 7);
    Expect(snext(self, &status) == unistr && TextOf(unistr) == u"alpha", "base snext runs setChars on next");
    Expect(snext(self, &status) == unistr && TextOf(unistr).empty(), "base snext keeps an empty string");
    Expect(snext(self, &status) == unistr && TextOf(unistr) == std::u16string(40, u'x'), "base snext with a long string");
    std::int32_t length = -1;
    const char16_t* units = SlotAt<UnicodeNextFunction>(self, 6)(self, &length, &status);
    ExpectInt(length, 1, "base unext length");
    Expect(units == UnitsOf(unistr) && units[0] == u'ÿ' && units[1] == 0, "base unext returns the terminated unistr buffer");
    Expect(SlotAt<UnicodeNextFunction>(self, 6)(self, &length, &status) == nullptr, "base unext at the end");
    ExpectInt(status, Success, "the end keeps the status");
    SlotAt<ResetFunction>(self, 8)(self, &status);
    status = IllegalArgument;
    Expect(snext(self, &status) == nullptr, "a failed status stops base snext");
    Expect(SlotAt<UnicodeNextFunction>(self, 6)(self, &length, &status) == nullptr, "a failed status stops base unext");
    SlotAt<Destructor>(self, 0)(self);
    ExpectInt(destroyed, 1, "the subclass destructor ran");
    ExpectInt(liveAllocations, 0, "the base destructor releases unistr");
}

void BaseNext() {
    GuestString shortString(u"hi", GuestString::Kind::Stack);
    GuestString alias(u"alias", GuestString::Kind::Alias);
    GuestString shared(std::u16string(100, u's'), GuestString::Kind::Shared);
    GuestString variant(u"a@b", GuestString::Kind::Alias);
    GuestString bogus(u"", GuestString::Kind::Bogus);
    GuestString empty(u"", GuestString::Kind::Stack);
    guestStrings = {&shortString, &alias, &shared, &variant, &bogus, &empty};

    Object object;
    void* self = object.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(self);
    TestTable table = MakeTable(self);
    table.slots[4] = reinterpret_cast<Slot>(&GuestStringsCount);
    table.slots[7] = reinterpret_cast<Slot>(&GuestStringsNext);
    table.slots[8] = reinterpret_cast<Slot>(&WordsReset);
    Put(self, 0, &table.slots[0]);
    IndexOf(self) = 0;
    void* unistr = UnistrOf(self);
    auto next = SlotAt<NextFunction>(self, 5);
    auto unext = SlotAt<UnicodeNextFunction>(self, 6);
    std::int32_t status = Success;
    std::int32_t length = -1;

    const char* chars = next(self, &length, &status);
    Expect(chars == static_cast<char*>(self) + CharsBuffer && std::strcmp(chars, "hi") == 0, "base next copies a short string");
    ExpectInt(length, 2, "base next length");
    Expect(TextOf(unistr) == u"hi" && (Flags(unistr) & 2), "unistr holds a copy of the short string");

    chars = next(self, nullptr, &status);
    Expect(std::strcmp(chars, "alias") == 0, "base next without a length");
    Expect((Flags(unistr) & 0x1f) == 2 && TextOf(unistr) == u"alias", "a read-only alias is copied into unistr");

    chars = next(self, &length, &status);
    ExpectInt(length, 100, "a shared string length");
    Expect(std::string(chars) == std::string(100, 's'), "a shared string is extracted");
    ExpectInt(shared.references(), 2, "copying a shared string adds a reference");
    Expect(UnitsOf(unistr) == UnitsOf(shared.get()), "unistr shares the buffer");
    ExpectInt(Get<std::int32_t>(self, CharsCapacity), 101, "chars grow to the string");

    chars = next(self, &length, &status);
    ExpectInt(shared.references(), 1, "the next copy releases the shared buffer");
    ExpectInt(length, 3, "a variant string length");
    Expect(chars[0] == 'a' && chars[1] == 0 && chars[2] == 'b' && chars[3] == 0, "variant characters become zero bytes");

    chars = next(self, &length, &status);
    Expect(chars != nullptr && chars[0] == 0, "a bogus string gives an empty result");
    ExpectInt(length, 0, "a bogus string length");
    ExpectInt(Flags(unistr), 1, "copying a bogus string makes unistr bogus");

    chars = next(self, &length, &status);
    Expect(chars != nullptr && chars[0] == 0 && length == 0, "an empty string");
    ExpectInt(Flags(unistr), 2, "copying an empty string uses the stack buffer");

    Expect(next(self, &length, &status) == nullptr, "base next at the end");
    ExpectInt(status, Success, "the end keeps the status");

    WordsReset(self, &status);
    length = -1;
    const char16_t* units = unext(self, &length, &status);
    Expect(units == UnitsOf(unistr) && units[0] == u'h' && units[2] == 0 && length == 2, "base unext copies and terminates");
    units = unext(self, &length, &status);
    Expect(units == UnitsOf(unistr) && std::u16string(units) == u"alias", "base unext with a copied alias");
    units = unext(self, &length, &status);
    Expect(units == UnitsOf(unistr) && units != UnitsOf(shared.get()) && units[100] == 0 && length == 100,
           "base unext copies a shared buffer before terminating it");
    ExpectInt(shared.references(), 1, "the terminated copy releases the shared buffer");
    units = unext(self, &length, &status);
    units = unext(self, &length, &status);
    Expect(units == nullptr && length == 0, "base unext of a bogus string");

    const int calls = stringNextCalls;
    status = IllegalArgument;
    Expect(next(self, &length, &status) == nullptr, "a failed status makes base next return null");
    ExpectInt(stringNextCalls, calls + 1, "base next still asks snext");

    status = Success;
    WordsReset(self, &status);
    GuestString big(std::u16string(200, u'b'), GuestString::Kind::Shared);
    GuestString longAlias(std::u16string(60, u'l'), GuestString::Kind::Alias);
    guestStrings = {&big, &longAlias};
    allocationsBeforeFailure = 0;
    Expect(next(self, &length, &status) == nullptr, "allocation failure in base next");
    ExpectInt(status, MemoryAllocationError, "base next allocation failure status");
    Expect(Get<char*>(self, Chars) == static_cast<char*>(self) + CharsBuffer, "base next falls back to charsBuffer");
    status = Success;
    chars = next(self, &length, &status);
    Expect(chars != nullptr && chars[0] == 0 && length == 0 && Flags(unistr) == 1, "a failed copy leaves unistr bogus and empty");
    allocationsBeforeFailure = -1;

    SlotAt<Destructor>(self, 0)(self);
    ExpectInt(big.references(), 1, "the destructor releases a shared buffer");
    ExpectInt(liveAllocations, 0, "base next objects release their memory");
}

const char16_t* const unicodeWords[] = {u"short", u"a much longer string that will need a heap buffer", u"tiny"};
const char* const charStrings[] = {"one", "two", "three"};

void Wrapper() {
    std::int32_t status = Success;
    UEnumeration* source = uenum_openCharStringsEnumeration_nid_postfix(charStrings, 3, &status);
    Expect(source != nullptr && status == Success, "uenum_openCharStringsEnumeration");
    void* self = _ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(source, &status);
    Expect(self != nullptr && status == Success, "fromUEnumeration");
    ExpectInt(liveAllocations, 1, "fromUEnumeration allocates the object with uprv_malloc");
    Expect(Get<UEnumeration*>(self, Uenum) == source, "the object keeps the adopted UEnumeration");
    const Slot* vtable = VtableOf(self);
    Expect(vtable[-1] == nullptr, "the UStringEnumeration vtable has no RTTI record");
    const void* classId = _ZN6icu_6818UStringEnumeration16getStaticClassIDEv_nid_postfix();
    Expect(classId != nullptr && SlotAt<ClassIdFunction>(self, 2)(self) == classId, "slot 2 returns the static class ID");
    Expect(_ZNK6icu_6818UStringEnumeration17getDynamicClassIDEv_nid_postfix(self) == classId, "getDynamicClassID");
    Expect(classId != _ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix(), "the class ID is its own");
    Expect(SlotAt<CloneFunction>(self, 3)(self) == nullptr, "UStringEnumeration does not clone");
    ExpectInt(SlotAt<CountFunction>(self, 4)(self, &status), 3, "count through the vtable");
    std::int32_t length = -1;
    const char* chars = SlotAt<NextFunction>(self, 5)(self, &length, &status);
    Expect(chars != nullptr && std::strcmp(chars, "one") == 0 && length == 3, "next forwards to uenum_next");
    void* unistr = UnistrOf(self);
    Expect(SlotAt<StringNextFunction>(self, 7)(self, &status) == unistr && TextOf(unistr) == u"two", "snext sets unistr from uenum_unext");
    const char16_t* units = SlotAt<UnicodeNextFunction>(self, 6)(self, &length, &status);
    Expect(units == UnitsOf(unistr) && std::u16string(units) == u"three" && length == 5, "base unext over the wrapper");
    Expect(SlotAt<StringNextFunction>(self, 7)(self, &status) == nullptr, "snext at the end");
    SlotAt<ResetFunction>(self, 8)(self, &status);
    chars = SlotAt<NextFunction>(self, 5)(self, nullptr, &status);
    Expect(chars != nullptr && std::strcmp(chars, "one") == 0, "reset forwards to uenum_reset");
    ExpectInt(status, Success, "the wrapper keeps the status");

    void* other = _ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(
        uenum_openUCharStringsEnumeration_nid_postfix(unicodeWords, 3, &status), &status);
    Expect(other != nullptr, "a second wrapper");
    auto equals = SlotAt<EqualsFunction>(self, 9);
    auto differs = SlotAt<EqualsFunction>(self, 10);
    Expect(equals(self, other) == 1 && differs(self, other) == 0, "two UStringEnumerations are equal");
    void* otherUnistr = UnistrOf(other);
    Expect(SlotAt<StringNextFunction>(other, 7)(other, &status) == otherUnistr && TextOf(otherUnistr) == u"short", "UChar snext");
    Expect(SlotAt<StringNextFunction>(other, 7)(other, &status) == otherUnistr && TextOf(otherUnistr) == std::u16string(unicodeWords[1]),
           "UChar snext with a heap string");
    ExpectInt(Flags(otherUnistr) & 0x1f, 4, "a long snext string owns a buffer");
    const char16_t* buffer = UnitsOf(otherUnistr);
    Expect(SlotAt<StringNextFunction>(other, 7)(other, &status) == otherUnistr && TextOf(otherUnistr) == u"tiny", "UChar snext shrinks");
    Expect(UnitsOf(otherUnistr) == buffer, "a shorter string reuses the owned buffer");

    Object object;
    void* base = object.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(base);
    TestTable table = MakeTable(base);
    Put(base, 0, &table.slots[0]);
    Expect(equals(self, base) == 0 && differs(self, base) == 1, "different classes without RTTI differ");
    TestTable twin = MakeTable(base);
    static const int typeInfo = 0;
    table.typeInfo = &typeInfo;
    twin.typeInfo = &typeInfo;
    Object twinObject;
    void* twinBase = twinObject.get();
    _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(twinBase);
    Put(twinBase, 0, &twin.slots[0]);
    Expect(_ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix(base, twinBase) == 1, "a shared type_info pointer makes two vtables equal");
    table.slots[9] = reinterpret_cast<Slot>(&AlwaysEqual);
    Expect(_ZNK6icu_6817StringEnumerationneERKS0__nid_postfix(base, self) == 0, "operator!= calls the virtual operator==");
    SlotAt<Destructor>(base, 0)(base);
    SlotAt<Destructor>(twinBase, 0)(twinBase);

    SlotAt<Destructor>(other, 1)(other);
    SlotAt<Destructor>(self, 1)(self);
    ExpectInt(liveAllocations, 0, "the deleting destructors free the objects and unistr buffers");
}

int closes = 0;
bool failUnicodeNext = false;

void APS5_VABI RecordingClose(UEnumeration*) {
    ++closes;
}

std::int32_t APS5_VABI RecordingCount(UEnumeration*, std::int32_t*) {
    return 1;
}

const char16_t* APS5_VABI RecordingUnicodeNext(UEnumeration*, std::int32_t* resultLength, std::int32_t* status) {
    if (failUnicodeNext) *status = IllegalArgument;
    *resultLength = -1;
    return u"abcdef";
}

UEnumeration Recording() {
    return {nullptr, nullptr, &RecordingClose, &RecordingCount, &RecordingUnicodeNext, nullptr, nullptr};
}

void WrapperLifecycle() {
    UEnumeration recording = Recording();
    std::int32_t status = IllegalArgument;
    Expect(_ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(&recording, &status) == nullptr,
           "fromUEnumeration with a failed status");
    ExpectInt(closes, 1, "a failed status closes the adopted UEnumeration");
    status = Success;
    allocationsBeforeFailure = 0;
    Expect(_ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(&recording, &status) == nullptr,
           "fromUEnumeration allocation failure");
    allocationsBeforeFailure = -1;
    ExpectInt(status, MemoryAllocationError, "fromUEnumeration allocation failure status");
    ExpectInt(closes, 2, "allocation failure closes the adopted UEnumeration");

    Object object;
    void* self = object.get();
    _ZN6icu_6818UStringEnumerationC1EP12UEnumeration_nid_postfix(self, &recording);
    status = Success;
    void* unistr = UnistrOf(self);
    Expect(_ZN6icu_6818UStringEnumeration5snextER10UErrorCode_nid_postfix(self, &status) == unistr && TextOf(unistr) == u"abcdef",
           "snext measures a terminated string");
    failUnicodeNext = true;
    Expect(_ZN6icu_6818UStringEnumeration5snextER10UErrorCode_nid_postfix(self, &status) == nullptr, "snext with a failing uenum");
    ExpectInt(status, IllegalArgument, "the uenum status reaches the caller");
    failUnicodeNext = false;
    status = Success;
    ExpectInt(_ZNK6icu_6818UStringEnumeration5countER10UErrorCode_nid_postfix(self, &status), 1, "count forwards to uenum_count");
    _ZN6icu_6818UStringEnumerationD2Ev_nid_postfix(self);
    ExpectInt(closes, 3, "the destructor closes the UEnumeration");
    closes = 0;
}

void Adapter() {
    std::int32_t status = Success;
    void* object = _ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(
        uenum_openCharStringsEnumeration_nid_postfix(charStrings, 3, &status), &status);
    UEnumeration* wrapped = uenum_openFromStringEnumeration_nid_postfix(object, &status);
    Expect(wrapped != nullptr && status == Success, "uenum_openFromStringEnumeration");
    ExpectInt(liveAllocations, 2, "the UEnumeration comes from uprv_malloc");
    Expect(wrapped->baseContext == nullptr && wrapped->context == object, "the UEnumeration keeps the adopted object");
    ExpectInt(uenum_count_nid_postfix(wrapped, &status), 3, "uenum_count calls count");
    std::int32_t length = -1;
    const char* chars = uenum_next_nid_postfix(wrapped, &length, &status);
    Expect(chars != nullptr && std::strcmp(chars, "one") == 0 && length == 3, "uenum_next calls next");
    const char16_t* units = uenum_unext_nid_postfix(wrapped, &length, &status);
    Expect(units != nullptr && std::u16string(units) == u"two" && length == 3, "uenum_unext calls unext");
    uenum_reset_nid_postfix(wrapped, &status);
    chars = uenum_next_nid_postfix(wrapped, nullptr, &status);
    Expect(chars != nullptr && std::strcmp(chars, "one") == 0, "uenum_reset calls reset");
    ExpectInt(status, Success, "the adapter keeps the status");
    uenum_close_nid_postfix(wrapped);
    ExpectInt(liveAllocations, 0, "uenum_close deletes the object and frees the UEnumeration");

    UEnumeration recording = Recording();
    void* adopted = uprv_malloc_nid_postfix(WrapperSize);
    _ZN6icu_6818UStringEnumerationC1EP12UEnumeration_nid_postfix(adopted, &recording);
    status = IllegalArgument;
    Expect(uenum_openFromStringEnumeration_nid_postfix(adopted, &status) == nullptr, "a failed status opens nothing");
    ExpectInt(closes, 1, "a failed status deletes the adopted object");
    ExpectInt(liveAllocations, 0, "the adopted object is freed");
    status = Success;
    adopted = uprv_malloc_nid_postfix(WrapperSize);
    _ZN6icu_6818UStringEnumerationC1EP12UEnumeration_nid_postfix(adopted, &recording);
    allocationsBeforeFailure = 0;
    Expect(uenum_openFromStringEnumeration_nid_postfix(adopted, &status) == nullptr, "allocation failure opens nothing");
    allocationsBeforeFailure = -1;
    ExpectInt(status, MemoryAllocationError, "uenum_openFromStringEnumeration allocation failure status");
    ExpectInt(closes, 2, "allocation failure deletes the adopted object");
    ExpectInt(liveAllocations, 0, "allocation failure frees the adopted object");
    status = Success;
    Expect(uenum_openFromStringEnumeration_nid_postfix(nullptr, &status) == nullptr && status == Success, "a null object opens nothing");
    auto* unreadable = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    Expect(Faults([&] { uenum_openFromStringEnumeration_nid_postfix(nullptr, unreadable); }), "uenum_openFromStringEnumeration reads the status");
}

}

int main() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Layout();
    CharsCapacityGrowth();
    SetChars();
    BaseStringNext();
    BaseNext();
    Wrapper();
    WrapperLifecycle();
    Adapter();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU StringEnumeration object tests passed");
}
