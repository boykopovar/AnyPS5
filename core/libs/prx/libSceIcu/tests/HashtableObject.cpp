#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/HashtableObject.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static_assert(std::is_same_v<decltype(&_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix),
                             std::int32_t (APS5_VABI*)(const UHashtableObject*, const void*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix),
                             void (APS5_VABI*)(UHashtableObject*, std::int8_t, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<UHashTok, Icu::Element>);
static_assert(std::is_same_v<decltype(&uhash_hashUnicodeString_nid_postfix), UHashFunction>);
static_assert(std::is_same_v<decltype(&uhash_hashCaselessUnicodeString_nid_postfix), UHashFunction>);
static_assert(std::is_same_v<decltype(&uhash_compareUnicodeString_nid_postfix), UKeyComparator>);
static_assert(std::is_same_v<decltype(&uhash_compareCaselessUnicodeString_nid_postfix), UKeyComparator>);

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU Hashtable check failed at line %u\n", location.line());
    std::abort();
}

std::vector<void*> liveBlocks;
std::int32_t allowedAllocations = -1;
void (*onAllocate)() = nullptr;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (onAllocate) onAllocate();
    if (allowedAllocations == 0) return nullptr;
    if (allowedAllocations > 0) --allowedAllocations;
    void* block = std::malloc(size);
    liveBlocks.push_back(block);
    return block;
}

void* APS5_VABI Reallocate(const void*, void*, std::size_t) {
    std::abort();
}

void APS5_VABI Release(const void*, void* block) {
    const auto found = std::find(liveBlocks.begin(), liveBlocks.end(), block);
    if (found == liveBlocks.end()) std::abort();
    liveBlocks.erase(found);
    std::free(block);
}

std::vector<const void*> deletedKeys;
std::vector<void*> deletedValues;

void APS5_VABI CompleteDestructor(void*) {
    Require(false);
}

void APS5_VABI DeletingDestructor(void* object) {
    deletedKeys.push_back(object);
}

void APS5_VABI ValueDeleter(void* value) {
    deletedValues.push_back(value);
}

using Destructor = void (APS5_VABI*)(void*);
const Destructor GuestVtable[2] = {CompleteDestructor, DeletingDestructor};

struct alignas(8) GuestString {
    unsigned char raw[64]{};
};

std::deque<std::u16string> texts;
std::deque<GuestString> strings;

const GuestString* Stack(const std::u16string& text) {
    GuestString& object = strings.emplace_back();
    std::memset(object.raw, 0xa5, sizeof(object.raw));
    const void* vtable = GuestVtable;
    std::memcpy(object.raw, &vtable, sizeof(vtable));
    const auto flags = static_cast<std::int16_t>((text.size() << 5) | 2);
    std::memcpy(object.raw + 8, &flags, sizeof(flags));
    std::memcpy(object.raw + 10, text.data(), text.size() * sizeof(char16_t));
    return &object;
}

const GuestString* Heap(const std::u16string& value) {
    const std::u16string& text = texts.emplace_back(value);
    GuestString& object = strings.emplace_back();
    std::memset(object.raw, 0xa5, sizeof(object.raw));
    const void* vtable = GuestVtable;
    std::memcpy(object.raw, &vtable, sizeof(vtable));
    const auto length = static_cast<std::int32_t>(text.size());
    const std::int16_t flags = static_cast<std::int16_t>(0xffe0);
    std::memcpy(object.raw + 8, &flags, sizeof(flags));
    std::memcpy(object.raw + 12, &length, sizeof(length));
    const char16_t* array = text.data();
    std::memcpy(object.raw + 24, &array, sizeof(array));
    return &object;
}

void* Mutable(const GuestString* key) {
    return const_cast<GuestString*>(key);
}

std::int32_t PutI(UHashtableObject& table, const GuestString* key, std::int32_t value) {
    std::int32_t status = 0;
    const std::int32_t previous = uhash_puti_nid_postfix(table.hash, Mutable(key), value, &status);
    Require(status == 0);
    return previous;
}

void* Put(UHashtableObject& table, const GuestString* key, void* value) {
    std::int32_t status = 0;
    void* previous = uhash_put_nid_postfix(table.hash, Mutable(key), value, &status);
    Require(status == 0);
    return previous;
}

template <typename Function>
Function Exported(const char* name, Function linked) {
#ifdef _WIN32
    (void)linked;
    const auto resolved = reinterpret_cast<Function>(GetProcAddress(GetModuleHandleA("libSceIcu.prx"), name));
    Require(resolved != nullptr);
    return resolved;
#else
    (void)name;
    return linked;
#endif
}

#define Linked(symbol) Exported(#symbol, &symbol)

UHashFunction CaseHasher() {
    return Linked(uhash_hashUnicodeString_nid_postfix);
}

UHashFunction CaselessHasher() {
    return Linked(uhash_hashCaselessUnicodeString_nid_postfix);
}

UKeyComparator CaseComparator() {
    return Linked(uhash_compareUnicodeString_nid_postfix);
}

UKeyComparator CaselessComparator() {
    return Linked(uhash_compareCaselessUnicodeString_nid_postfix);
}

void RequireTable(const UHashtableObject& table, UHashFunction hasher, UKeyComparator comparator, UValueComparator values, std::int32_t length) {
    Require(table.hash == &table.hashObj);
    Require(table.hashObj.keyHasher == hasher);
    Require(table.hashObj.keyComparator == comparator);
    Require(table.hashObj.valueComparator == values);
    Require(table.hashObj.keyDeleter == Linked(uprv_deleteUObject_nid_postfix));
    Require(table.hashObj.valueDeleter == nullptr);
    Require(table.hashObj.length == length);
    Require(table.hashObj.allocated == 0);
    Require(_ZNK6icu_689Hashtable5countEv_nid_postfix(&table) == 0);
}

UHashtableObject Garbage() {
    UHashtableObject table;
    std::memset(&table, 0x5a, sizeof(table));
    return table;
}

template <typename Action>
void RequireThrows(Action action) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false);
}

void Constructors() {
    UHashtableObject table = Garbage();
    _ZN6icu_689HashtableC1Ev_nid_postfix(&table);
    RequireTable(table, CaseHasher(), CaseComparator(), nullptr, 127);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(table.hashObj.elements == nullptr);

    table = Garbage();
    _ZN6icu_689HashtableC2Ev_nid_postfix(&table);
    RequireTable(table, CaseHasher(), CaseComparator(), nullptr, 127);
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);

    for (auto constructor : {&_ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix, &_ZN6icu_689HashtableC2ER10UErrorCode_nid_postfix}) {
        table = Garbage();
        std::int32_t status = -128;
        constructor(&table, &status);
        Require(status == -128);
        RequireTable(table, CaseHasher(), CaseComparator(), nullptr, 127);
        _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    }

    for (auto constructor : {&_ZN6icu_689HashtableC1EaR10UErrorCode_nid_postfix, &_ZN6icu_689HashtableC2EaR10UErrorCode_nid_postfix}) {
        for (std::int8_t ignoreKeyCase : {std::int8_t{0}, std::int8_t{1}, std::int8_t{-1}}) {
            table = Garbage();
            std::int32_t status = 0;
            constructor(&table, ignoreKeyCase, &status);
            Require(status == 0);
            RequireTable(table, ignoreKeyCase ? CaselessHasher() : CaseHasher(), ignoreKeyCase ? CaselessComparator() : CaseComparator(), nullptr, 127);
            _ZN6icu_689HashtableD2Ev_nid_postfix(&table);
        }
    }

    const std::int32_t sizes[][2] = {{-5, 7}, {0, 7}, {7, 7}, {8, 13}, {100, 127}, {1000, 1021}};
    for (auto constructor : {&_ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix, &_ZN6icu_689HashtableC2EaiR10UErrorCode_nid_postfix}) {
        for (std::int8_t ignoreKeyCase : {std::int8_t{0}, std::int8_t{1}}) {
            for (const auto& size : sizes) {
                table = Garbage();
                std::int32_t status = 0;
                constructor(&table, ignoreKeyCase, size[0], &status);
                Require(status == 0);
                RequireTable(table, ignoreKeyCase ? CaselessHasher() : CaseHasher(), ignoreKeyCase ? CaselessComparator() : CaseComparator(), nullptr, size[1]);
                _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
            }
        }
    }

    table = Garbage();
    std::int32_t status = 0;
    _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&table, uhash_compareLong_nid_postfix, uhash_compareChars_nid_postfix, &status);
    Require(status == 0);
    RequireTable(table, CaseHasher(), uhash_compareLong_nid_postfix, uhash_compareChars_nid_postfix, 127);
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);
    table = Garbage();
    status = 0;
    _ZN6icu_689HashtableC1EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&table, uhash_compareLong_nid_postfix, uhash_compareChars_nid_postfix, &status);
    Require(status == 0);
    RequireTable(table, CaseHasher(), uhash_compareLong_nid_postfix, uhash_compareChars_nid_postfix, 127);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
}

void Failures() {
    UHashtableObject table = Garbage();
    const UHashtableObject untouched = table;
    std::int32_t status = 12;
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&table, &status);
    Require(status == 12 && table.hash == nullptr);
    Require(std::memcmp(&table.hashObj, &untouched.hashObj, sizeof(table.hashObj)) == 0);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);

    table = Garbage();
    _ZN6icu_689HashtableC2EaR10UErrorCode_nid_postfix(&table, 1, &status);
    Require(status == 12 && table.hash == nullptr);
    table = Garbage();
    _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(&table, 0, 50, &status);
    Require(status == 12 && table.hash == nullptr);
    table = Garbage();
    _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&table, nullptr, nullptr, &status);
    Require(status == 12 && table.hash == nullptr);
    Require(std::memcmp(&table.hashObj, &untouched.hashObj, sizeof(table.hashObj)) == 0);
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);

    table = Garbage();
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status);
    _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, 10, &status);
    Require(status == 12 && std::memcmp(&table, &untouched, sizeof(table)) == 0);
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(nullptr, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status);
    _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(reinterpret_cast<UHashtableObject*>(std::uintptr_t{0x10}), uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, 10, &status);
    Require(status == 12);

    for (auto constructor : {&_ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix, &_ZN6icu_689HashtableC2ER10UErrorCode_nid_postfix}) {
        table = Garbage();
        status = 0;
        allowedAllocations = 0;
        constructor(&table, &status);
        allowedAllocations = -1;
        Require(status == 7 && table.hash == nullptr);
        _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    }
    table = Garbage();
    status = 0;
    allowedAllocations = 0;
    _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(&table, 1, 1000, &status);
    allowedAllocations = -1;
    Require(status == 7 && table.hash == nullptr);
    table = Garbage();
    allowedAllocations = 0;
    _ZN6icu_689HashtableC1Ev_nid_postfix(&table);
    allowedAllocations = -1;
    Require(table.hash == nullptr);
    Require(liveBlocks.empty());

    RequireThrows([] { _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(nullptr, nullptr); });
    RequireThrows([] { _ZN6icu_689HashtableC1Ev_nid_postfix(nullptr); });
    RequireThrows([] {
        UHashtableObject object = Garbage();
        _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&object, nullptr);
    });
    RequireThrows([] { _ZNK6icu_689Hashtable5countEv_nid_postfix(nullptr); });
    RequireThrows([] { _ZNK6icu_689Hashtable5countEv_nid_postfix(reinterpret_cast<const UHashtableObject*>(std::uintptr_t{0x10})); });
    RequireThrows([] { _ZN6icu_689HashtableD1Ev_nid_postfix(reinterpret_cast<UHashtableObject*>(std::uintptr_t{0x10})); });
    RequireThrows([] {
        std::int32_t success = 0;
        _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(nullptr, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &success);
    });
    RequireThrows([] {
        std::int32_t success = 0;
        _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(reinterpret_cast<UHashtableObject*>(std::uintptr_t{0x10}), uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &success);
    });
    RequireThrows([] {
        std::int32_t success = 0;
        _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(reinterpret_cast<UHashtableObject*>(std::uintptr_t{0x10}), uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, 7, &success);
    });
    RequireThrows([] { _ZN6icu_689HashtableC1Ev_nid_postfix(reinterpret_cast<UHashtableObject*>(std::uintptr_t{0x10})); });
    RequireThrows([] {
        UHashtableObject object{};
        _ZNK6icu_689Hashtable5countEv_nid_postfix(&object);
    });
}

void Init() {
    UHashtableObject table = Garbage();
    std::int32_t status = 0;
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(&table, uhash_hashChars_nid_postfix, uhash_compareChars_nid_postfix, uhash_compareLong_nid_postfix, &status);
    Require(status == 0);
    RequireTable(table, uhash_hashChars_nid_postfix, uhash_compareChars_nid_postfix, uhash_compareLong_nid_postfix, 127);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);

    table = Garbage();
    _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(&table, uhash_hashIChars_nid_postfix, uhash_compareIChars_nid_postfix, nullptr, 30, &status);
    Require(status == 0);
    RequireTable(table, uhash_hashIChars_nid_postfix, uhash_compareIChars_nid_postfix, nullptr, 31);
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);
}

std::vector<std::pair<std::uintptr_t, std::size_t>> hostWrites;

void RecordHostWrite(std::uintptr_t address, std::size_t bytes) {
    hostWrites.emplace_back(address, bytes);
}

bool OpenedWhole(const UHashtableObject& table) {
    const auto whole = std::make_pair(reinterpret_cast<std::uintptr_t>(&table), sizeof(table));
    return std::find(hostWrites.begin(), hostWrites.end(), whole) != hostWrites.end();
}

void HostWrites() {
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordHostWrite);
    UHashtableObject table = Garbage();
    std::int32_t status = 0;
    hostWrites.clear();
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status);
    Require(status == 0 && OpenedWhole(table));
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);

    table = Garbage();
    hostWrites.clear();
    _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, 10, &status);
    Require(status == 0 && OpenedWhole(table));
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);

    table = Garbage();
    hostWrites.clear();
    _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(&table, 1, 10, &status);
    Require(status == 0 && OpenedWhole(table));
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);

    table = Garbage();
    hostWrites.clear();
    _ZN6icu_689HashtableC2Ev_nid_postfix(&table);
    Require(OpenedWhole(table));
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);

    table = Garbage();
    status = 12;
    hostWrites.clear();
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status);
    Require(status == 12 && hostWrites.empty());

    table = Garbage();
    status = 0;
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status);
    Require(status == 0);
    const auto header = std::make_pair(reinterpret_cast<std::uintptr_t>(&table.hashObj), sizeof(table.hashObj));
    const auto openedHeader = [&header] {
        const bool opened = std::find(hostWrites.begin(), hostWrites.end(), header) != hostWrites.end();
        hostWrites.clear();
        return opened;
    };
    const void* missing = reinterpret_cast<const void*>(std::uintptr_t{5});
    hostWrites.clear();
    _ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(&table, nullptr);
    Require(openedHeader());
    _ZN6icu_689Hashtable16setKeyComparatorEPFa8UElementS1_E_nid_postfix(&table, uhash_compareLong_nid_postfix);
    Require(openedHeader());
    _ZN6icu_689Hashtable18setValueComparatorEPFa8UElementS1_E_nid_postfix(&table, nullptr);
    Require(openedHeader());
    Require(_ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(&table, missing) == nullptr && openedHeader());
    Require(_ZN6icu_689Hashtable7removeiERKNS_13UnicodeStringE_nid_postfix(&table, missing) == 0 && openedHeader());
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&table);
    Require(openedHeader());
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(openedHeader());
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}

#ifdef _WIN32
constexpr std::size_t OwnedBlockBytes = 0x10000;
unsigned char* ownedBlock = nullptr;
std::int32_t armProbes = 0;
std::int32_t armedProbes = 0;

bool ArmOwnedBlock() {
    std::uint64_t word = 0;
    return GuestArena::GuestArenaArmOwned_nid_no_patch(reinterpret_cast<std::uintptr_t>(ownedBlock), OwnedBlockBytes, &word, 1, 1);
}

void ProbeArm() {
    ++armProbes;
    if (ArmOwnedBlock()) ++armedProbes;
}

UHashtableObject* ArmedTable() {
    auto* table = reinterpret_cast<UHashtableObject*>(ownedBlock + 64);
    std::memset(table, 0x5a, sizeof(*table));
    Require(ArmOwnedBlock());
    armProbes = 0;
    armedProbes = 0;
    return table;
}

void HeldWrites() {
    if (!GuestArena::GuestArenaWriteWatched_nid_postfix()) return;
    ownedBlock = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(OwnedBlockBytes, OwnedBlockBytes));
    Require(ownedBlock != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(ownedBlock, OwnedBlockBytes, PAGE_READWRITE, OwnedBlockBytes);
    onAllocate = ProbeArm;
    std::int32_t status = 0;
    UHashtableObject* table = ArmedTable();
    _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status);
    Require(status == 0 && armProbes > 0 && armedProbes == 0);
    _ZN6icu_689HashtableD1Ev_nid_postfix(table);
    table = ArmedTable();
    _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, 10, &status);
    Require(status == 0 && armProbes > 0 && armedProbes == 0);
    _ZN6icu_689HashtableD2Ev_nid_postfix(table);
    table = ArmedTable();
    _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(table, 1, 10, &status);
    Require(status == 0 && armProbes > 0 && armedProbes == 0);
    RequireTable(*table, CaselessHasher(), CaselessComparator(), nullptr, 13);
    onAllocate = nullptr;
    _ZN6icu_689HashtableD1Ev_nid_postfix(table);
    GuestArena::GuestArenaReset_nid_postfix(ownedBlock, OwnedBlockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(ownedBlock, OwnedBlockBytes);
    ownedBlock = nullptr;
}

unsigned char* readOnlyPage = nullptr;
std::size_t readOnlyBytes = 0;

void ProtectHashPointer() {
    DWORD old = 0;
    Require(VirtualProtect(readOnlyPage, readOnlyBytes, PAGE_READONLY, &old));
}

void UnpublishedTable() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    readOnlyBytes = info.dwPageSize;
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, readOnlyBytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    readOnlyPage = pages;
    auto* table = reinterpret_cast<UHashtableObject*>(pages + readOnlyBytes - sizeof(UHashtable*));
    std::memset(table, 0x5a, sizeof(*table));
    std::int32_t status = 0;
    onAllocate = ProtectHashPointer;
    RequireThrows([&] { _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, &status); });
    onAllocate = nullptr;
    Require(status == 0 && liveBlocks.empty());
    DWORD old = 0;
    Require(VirtualProtect(pages, readOnlyBytes, PAGE_READWRITE, &old));
    Require(VirtualFree(pages, 0, MEM_RELEASE));
    readOnlyPage = nullptr;
}

void HideStatusPage() {
    DWORD old = 0;
    Require(VirtualProtect(readOnlyPage, readOnlyBytes, PAGE_NOACCESS, &old));
}

void HiddenStatus() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    readOnlyBytes = info.dwPageSize;
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, readOnlyBytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    readOnlyPage = pages;
    auto* status = reinterpret_cast<std::int32_t*>(pages + readOnlyBytes - sizeof(std::int32_t));
    *status = 0;
    UHashtableObject table = Garbage();
    onAllocate = HideStatusPage;
    RequireThrows([&] { _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&table, status); });
    onAllocate = nullptr;
    Require(table.hash == nullptr);
    Require(!liveBlocks.empty());
    table.hash = &table.hashObj;
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(liveBlocks.empty());
    DWORD old = 0;
    Require(VirtualProtect(pages, readOnlyBytes, PAGE_READWRITE, &old));
    Require(VirtualFree(pages, 0, MEM_RELEASE));
    readOnlyPage = nullptr;
}

void ReadOnlyStatusPage() {
    DWORD old = 0;
    Require(VirtualProtect(readOnlyPage, readOnlyBytes, PAGE_READONLY, &old));
}

void ReadOnlyStatus() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    readOnlyBytes = info.dwPageSize;
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, readOnlyBytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    readOnlyPage = pages;
    auto* status = reinterpret_cast<std::int32_t*>(pages + readOnlyBytes - sizeof(std::int32_t));
    *status = 0;
    UHashtableObject table = Garbage();
    onAllocate = ReadOnlyStatusPage;
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&table, status);
    onAllocate = nullptr;
    Require(table.hash == &table.hashObj);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(liveBlocks.empty());
    DWORD old = 0;
    Require(VirtualProtect(pages, readOnlyBytes, PAGE_READWRITE, &old));
    *status = 0;
    table = Garbage();
    allowedAllocations = 0;
    onAllocate = ReadOnlyStatusPage;
    RequireThrows([&] { _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&table, status); });
    onAllocate = nullptr;
    allowedAllocations = -1;
    Require(table.hash == nullptr);
    Require(liveBlocks.empty());
    Require(VirtualProtect(pages, readOnlyBytes, PAGE_READWRITE, &old));
    Require(VirtualFree(pages, 0, MEM_RELEASE));
    readOnlyPage = nullptr;
}
#endif

void CaseSensitive() {
    UHashtableObject table = Garbage();
    std::int32_t status = 0;
    _ZN6icu_689HashtableC1EaR10UErrorCode_nid_postfix(&table, 0, &status);
    const GuestString* hello = Heap(u"Hello");
    const GuestString* world = Stack(u"world");
    const GuestString* longKey = Heap(u"a heap string longer than the stack buffer");
    Require(PutI(table, hello, 1) == 0);
    Require(PutI(table, world, 2) == 0);
    Require(PutI(table, longKey, 3) == 0);
    Require(_ZNK6icu_689Hashtable5countEv_nid_postfix(&table) == 3);

    Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Stack(u"Hello")) == 1);
    Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"world")) == 2);
    Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"a heap string longer than the stack buffer")) == 3);
    Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Stack(u"HELLO")) == 0);
    Require(_ZNK6icu_689Hashtable3getERKNS_13UnicodeStringE_nid_postfix(&table, Stack(u"missing")) == nullptr);

    const UHashElement* element = _ZNK6icu_689Hashtable4findERKNS_13UnicodeStringE_nid_postfix(&table, Stack(u"world"));
    Require(element && element->key.pointer == world && element->value.integer == 2);
    Require(_ZNK6icu_689Hashtable4findERKNS_13UnicodeStringE_nid_postfix(&table, Stack(u"WORLD")) == nullptr);

    std::vector<const void*> seen;
    std::int32_t position = -1;
    while (const UHashElement* next = _ZNK6icu_689Hashtable11nextElementERi_nid_postfix(&table, &position)) {
        Require(next == &table.hashObj.elements[position]);
        seen.push_back(next->key.pointer);
    }
    Require(seen.size() == 3);
    for (const GuestString* key : {hello, world, longKey}) {
        std::size_t matches = 0;
        for (const void* pointer : seen) matches += pointer == key;
        Require(matches == 1);
    }
    Require(_ZNK6icu_689Hashtable11nextElementERi_nid_postfix(&table, &position) == nullptr);

    deletedKeys.clear();
    Require(PutI(table, Stack(u"Hello"), 9) == 1);
    Require(deletedKeys.size() == 1 && deletedKeys[0] == hello);
    Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"Hello")) == 9);

    deletedKeys.clear();
    Require(_ZN6icu_689Hashtable7removeiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"Hello")) == 9);
    Require(deletedKeys.size() == 1);
    Require(_ZN6icu_689Hashtable7removeiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"Hello")) == 0);
    Require(deletedKeys.size() == 1);
    Require(_ZNK6icu_689Hashtable5countEv_nid_postfix(&table) == 2);

    deletedKeys.clear();
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&table);
    Require(_ZNK6icu_689Hashtable5countEv_nid_postfix(&table) == 0);
    Require(deletedKeys.size() == 2);
    position = -1;
    Require(_ZNK6icu_689Hashtable11nextElementERi_nid_postfix(&table, &position) == nullptr);
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&table);

    deletedKeys.clear();
    const GuestString* last = Stack(u"last");
    PutI(table, last, 4);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(deletedKeys.size() == 1 && deletedKeys[0] == last);
}

void Caseless() {
    UHashtableObject table = Garbage();
    std::int32_t status = 0;
    _ZN6icu_689HashtableC2EaiR10UErrorCode_nid_postfix(&table, 1, 3, &status);
    Require(table.hashObj.length == 7);
    for (std::int32_t index = 0; index < 20; ++index) {
        std::u16string text = u"Key";
        text += static_cast<char16_t>(u'a' + index);
        PutI(table, Heap(text), index + 1);
    }
    Require(_ZNK6icu_689Hashtable5countEv_nid_postfix(&table) == 20);
    Require(table.hashObj.length > 20);
    for (std::int32_t index = 0; index < 20; ++index) {
        std::u16string text = u"kEY";
        text += static_cast<char16_t>(u'A' + index);
        Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Stack(text)) == index + 1);
    }
    Require(PutI(table, Stack(u"Straße"), 30) == 0);
    Require(_ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"STRASSE")) == 30);
    Require(_ZNK6icu_689Hashtable4findERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"strasse")) != nullptr);
    deletedKeys.clear();
    Require(_ZN6icu_689Hashtable7removeiERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"STRASSE")) == 30);
    Require(deletedKeys.size() == 1);
    deletedKeys.clear();
    _ZN6icu_689HashtableD2Ev_nid_postfix(&table);
    Require(deletedKeys.size() == 20);
}

void Values() {
    UHashtableObject table = Garbage();
    _ZN6icu_689HashtableC2Ev_nid_postfix(&table);
    int first = 1;
    int second = 2;
    const GuestString* key = Stack(u"value");
    Require(Put(table, key, &first) == nullptr);
    Require(_ZNK6icu_689Hashtable3getERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"value")) == &first);
    deletedKeys.clear();
    Require(_ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"value")) == &first);
    Require(deletedKeys.size() == 1 && deletedKeys[0] == key);
    Require(_ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"value")) == nullptr);

    Require(_ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(&table, ValueDeleter) == nullptr);
    Require(table.hashObj.valueDeleter == &ValueDeleter);
    deletedValues.clear();
    Put(table, Stack(u"a"), &first);
    Require(Put(table, Stack(u"a"), &second) == nullptr);
    Require(deletedValues.size() == 1 && deletedValues[0] == &first);
    Require(_ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(&table, Heap(u"a")) == nullptr);
    Require(deletedValues.size() == 2 && deletedValues[1] == &second);
    Put(table, Stack(u"b"), &first);
    Put(table, Stack(u"c"), &second);
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&table);
    Require(deletedValues.size() == 4);
    Put(table, Stack(u"d"), &first);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(deletedValues.size() == 5 && deletedValues[4] == &first);
    Require(_ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(&table, nullptr) == &ValueDeleter);
}

void Equality() {
    UHashtableObject left = Garbage();
    UHashtableObject right = Garbage();
    std::int32_t status = 0;
    _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&left, CaseComparator(), uhash_compareLong_nid_postfix, &status);
    _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&right, CaseComparator(), uhash_compareLong_nid_postfix, &status);
    Require(status == 0);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 1);
    PutI(left, Stack(u"one"), 1);
    PutI(left, Heap(u"two"), 2);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 0);
    PutI(right, Heap(u"two"), 2);
    PutI(right, Stack(u"one"), 1);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 1);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&right, &left) == 1);
    PutI(right, Stack(u"two"), 3);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 0);
    PutI(right, Stack(u"two"), 2);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 1);

    Require(_ZN6icu_689Hashtable18setValueComparatorEPFa8UElementS1_E_nid_postfix(&right, nullptr) == uhash_compareLong_nid_postfix);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 0);
    Require(_ZN6icu_689Hashtable18setValueComparatorEPFa8UElementS1_E_nid_postfix(&right, uhash_compareLong_nid_postfix) == nullptr);
    Require(_ZN6icu_689Hashtable16setKeyComparatorEPFa8UElementS1_E_nid_postfix(&right, CaselessComparator()) == CaseComparator());
    Require(right.hashObj.keyComparator == CaselessComparator());
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 0);
    Require(_ZN6icu_689Hashtable16setKeyComparatorEPFa8UElementS1_E_nid_postfix(&right, CaseComparator()) == CaselessComparator());
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&left, &right) == 1);

    UHashtableObject plain = Garbage();
    _ZN6icu_689HashtableC1Ev_nid_postfix(&plain);
    UHashtableObject other = Garbage();
    _ZN6icu_689HashtableC2Ev_nid_postfix(&other);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&plain, &other) == 0);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&plain, &plain) == 1);

    UHashtableObject failed = Garbage();
    status = 1;
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&failed, &status);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&failed, &plain) == 0);
    Require(_ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(&failed, &failed) == 1);

    deletedKeys.clear();
    for (UHashtableObject* table : {&left, &right, &plain, &other, &failed}) _ZN6icu_689HashtableD2Ev_nid_postfix(table);
    Require(deletedKeys.size() == 4);
}

}

void GuestPointers() {
    auto rejectsKeepingErrno = [](auto&& call) {
        errno = 71;
        bool threw = false;
        try {
            call();
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw && errno == 71);
    };

    auto* const badStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    UHashtableObject table = Garbage();
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&table, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC2ER10UErrorCode_nid_postfix(&table, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC1EaR10UErrorCode_nid_postfix(&table, 0, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC2EaR10UErrorCode_nid_postfix(&table, 0, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(&table, 0, 10, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC2EaiR10UErrorCode_nid_postfix(&table, 0, 10, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC1EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&table, uhash_compareLong_nid_postfix, uhash_compareChars_nid_postfix, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(&table, uhash_compareLong_nid_postfix, uhash_compareChars_nid_postfix, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, badStatus); });
    rejectsKeepingErrno([&] { _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(&table, uhash_hashLong_nid_postfix, uhash_compareLong_nid_postfix, nullptr, 10, badStatus); });
}

std::int32_t* allocatorStatus = nullptr;

void FailAllocatorStatus() {
    if (allocatorStatus) *allocatorStatus = 7;
}

void AllocatorStatus() {
    UHashtableObject table = Garbage();
    std::int32_t status = 0;
    allocatorStatus = &status;
    onAllocate = FailAllocatorStatus;
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&table, &status);
    onAllocate = nullptr;
    allocatorStatus = nullptr;
    Require(status == 7);
    Require(table.hash == nullptr);
    table.hash = &table.hashObj;
    _ZN6icu_689HashtableD1Ev_nid_postfix(&table);
    Require(liveBlocks.empty());
}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    Constructors();
    Failures();
    Init();
    GuestPointers();
    AllocatorStatus();
    HostWrites();
#ifdef _WIN32
    HeldWrites();
    UnpublishedTable();
    HiddenStatus();
    ReadOnlyStatus();
#endif
    CaseSensitive();
    Caseless();
    Values();
    Equality();
    Require(liveBlocks.empty());
    u_cleanup_nid_postfix();
    return 0;
}
