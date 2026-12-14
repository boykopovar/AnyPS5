// Derived from icu4c/source/common/stringtriebuilder.cpp, ucharstriebuilder.cpp and unistr.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringtriebuilder.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ucharstriebuilder.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (stringtriebuilder.cpp and ucharstriebuilder.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/UCharsTrieBuilderObject.hpp"
#include "prx/libSceIcu/Api.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Copy.hpp"
#include "prx/libSceIcu/HashTable.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int32_t NoWritePermission = 30;
constexpr std::int32_t BuildFast = 0;

constexpr std::int32_t MaxBranchLinearSubNodeLength = 5;
constexpr std::int32_t MaxSplitBranchLevels = 14;
constexpr std::int32_t MinLinearMatch = 0x30;
constexpr std::int32_t MaxLinearMatchLength = 0x10;
constexpr std::int32_t MaxOneUnitValue = 0x3fff;
constexpr std::int32_t MinTwoUnitValueLead = 0x4000;
constexpr std::int32_t ThreeUnitValueLead = 0x7fff;
constexpr std::int32_t MaxTwoUnitValue = 0x3ffeffff;
constexpr std::int32_t MaxOneUnitNodeValue = 0xff;
constexpr std::int32_t MinTwoUnitNodeValueLead = 0x4040;
constexpr std::int32_t ThreeUnitNodeValueLead = 0x7fc0;
constexpr std::int32_t MaxTwoUnitNodeValue = 0xfdffff;
constexpr std::int32_t MaxOneUnitDelta = 0xfbff;
constexpr std::int32_t MinTwoUnitDeltaLead = 0xfc00;
constexpr std::int32_t ThreeUnitDeltaLead = 0xffff;
constexpr std::int32_t MaxTwoUnitDelta = 0x03feffff;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t BufferIsReadonly = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t AllStorageFlags = 0x1f;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;
constexpr std::int32_t GrowSize = 128;
constexpr char16_t InvalidUnit = 0xffff;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

constexpr std::size_t ElementStringLengthSlot = 3;
constexpr std::size_t ElementUnitSlot = 4;
constexpr std::size_t ElementValueSlot = 5;
constexpr std::size_t LimitOfLinearMatchSlot = 6;
constexpr std::size_t CountElementUnitsSlot = 7;
constexpr std::size_t SkipElementsSlot = 8;
constexpr std::size_t IndexOfNextUnitSlot = 9;
constexpr std::size_t MatchNodesCanHaveValuesSlot = 10;
constexpr std::size_t MaxBranchLinearSubNodeLengthSlot = 11;
constexpr std::size_t MinLinearMatchSlot = 12;
constexpr std::size_t MaxLinearMatchLengthSlot = 13;
constexpr std::size_t CreateLinearMatchNodeSlot = 14;
constexpr std::size_t WriteUnitSlot = 15;
constexpr std::size_t WriteElementUnitsSlot = 16;
constexpr std::size_t WriteValueAndFinalSlot = 17;
constexpr std::size_t WriteValueAndTypeSlot = 18;
constexpr std::size_t WriteDeltaToSlot = 19;
constexpr std::size_t BuilderSlots = 20;

constexpr std::size_t NodeEqualsSlot = 3;
constexpr std::size_t NodeMarkSlot = 4;
constexpr std::size_t NodeWriteSlot = 5;
constexpr std::size_t NodeSlots = 6;

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct StringsField {
    alignas(8) unsigned char raw[64];
};

struct Element {
    std::int32_t stringOffset;
    std::int32_t value;
};

struct Output {
    char16_t* uchars;
    std::int32_t capacity;
    std::int32_t length;
};

struct Base {
    const Slot* vtable;
    UHashtable* nodes;
};

struct Builder {
    const Slot* vtable;
    UHashtable* nodes;
    StringsField strings;
    Element* elements;
    std::int32_t elementsCapacity;
    std::int32_t elementsLength;
    Output output;
};

struct Trie {
    char16_t* ownedArray;
    const char16_t* uchars;
    const char16_t* pos;
    std::int32_t remainingMatchLength;
};

struct Node {
    const Slot* vtable;
    std::int32_t hash;
    std::int32_t offset;
};

struct FinalValueNode {
    Node node;
    std::int32_t value;
};

struct ValueNode {
    Node node;
    std::int8_t hasValue;
    std::int32_t value;
};

struct IntermediateValueNode {
    ValueNode base;
    void* next;
};

struct LinearMatchNode {
    ValueNode base;
    std::int32_t length;
    void* next;
    const char16_t* units;
};

struct ListBranchNode {
    Node node;
    std::int32_t firstEdgeNumber;
    void* equal[MaxBranchLinearSubNodeLength];
    std::int32_t length;
    std::int32_t values[MaxBranchLinearSubNodeLength];
    char16_t units[MaxBranchLinearSubNodeLength];
};

struct SplitBranchNode {
    Node node;
    std::int32_t firstEdgeNumber;
    char16_t unit;
    void* lessThan;
    void* greaterOrEqual;
};

struct BranchHeadNode {
    ValueNode base;
    std::int32_t length;
    void* next;
};

static_assert(sizeof(StringsField) == 64);
static_assert(sizeof(Base) == 16);
static_assert(sizeof(Builder) == 112 && offsetof(Builder, strings) == 16 && offsetof(Builder, elements) == 80 && offsetof(Builder, elementsLength) == 92 &&
              offsetof(Builder, output) == 96);
static_assert(sizeof(Trie) == 32 && offsetof(Trie, remainingMatchLength) == 24);
static_assert(sizeof(Node) == 16 && sizeof(FinalValueNode) == 24 && sizeof(ValueNode) == 24 && offsetof(ValueNode, value) == 20);
static_assert(sizeof(IntermediateValueNode) == 32 && sizeof(LinearMatchNode) == 48 && offsetof(LinearMatchNode, next) == 32);
static_assert(sizeof(ListBranchNode) == 104 && offsetof(ListBranchNode, equal) == 24 && offsetof(ListBranchNode, length) == 64 &&
              offsetof(ListBranchNode, units) == 88);
static_assert(sizeof(SplitBranchNode) == 40 && offsetof(SplitBranchNode, unit) == 20 && offsetof(SplitBranchNode, lessThan) == 24);
static_assert(sizeof(BranchHeadNode) == 40 && offsetof(BranchHeadNode, next) == 32);

template <typename TObject>
TObject Load(const void* address) {
    TObject object{};
    if (!address || !GuestCopyIn_nid_no_patch(&object, address, sizeof(object))) APS5_INVALID_ARG_EX;
    return object;
}

template <typename TObject>
void Store(void* address, const TObject& object) {
    if (!address || !GuestCopyOut_nid_no_patch(address, &object, sizeof(object))) APS5_INVALID_ARG_EX;
}

template <typename TObject>
TObject LoadAt(const void* object, std::size_t offset) {
    if (!object) APS5_INVALID_ARG_EX;
    return Load<TObject>(static_cast<const unsigned char*>(object) + offset);
}

template <typename TObject>
void StoreAt(void* object, std::size_t offset, const TObject& value) {
    if (!object) APS5_INVALID_ARG_EX;
    Store(static_cast<unsigned char*>(object) + offset, value);
}

void Require(bool condition) {
    if (!condition) APS5_INVALID_ARG_EX;
}

bool Failed(const std::int32_t* status) {
    Require(status != nullptr);
    return *status > 0;
}

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

Slot Pure() {
    return At(&__cxa_pure_virtual_nid_postfix);
}

template <typename TFunction>
TFunction Virtual(const void* object, std::size_t slot) {
    const auto* vtable = Load<const Slot*>(object);
    const auto function = Load<Slot>(vtable + slot);
    Require(function != nullptr);
    return reinterpret_cast<TFunction>(const_cast<void*>(function));
}

const void* TypeInfo(const Slot* vtable) {
    return Load<const void*>(vtable - 1);
}

bool SameType(const Slot* first, const Slot* second) {
    if (first == second) return true;
    const void* typeInfo = TypeInfo(first);
    return typeInfo && typeInfo == TypeInfo(second);
}

std::int32_t Mix(std::uint32_t hash, std::uint32_t value) {
    return static_cast<std::int32_t>(hash * 37u + value);
}

template <typename T>
T Field(const StringsField& strings, std::size_t offset) {
    T value{};
    std::memcpy(&value, strings.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(StringsField& strings, std::size_t offset, T value) {
    std::memcpy(strings.raw + offset, &value, sizeof(value));
}

std::int16_t Flags(const StringsField& strings) {
    return Field<std::int16_t>(strings, FlagsOffset);
}

void SetFlags(StringsField& strings, std::int16_t flags) {
    SetField(strings, FlagsOffset, flags);
}

char16_t* Array(const StringsField& strings) {
    return Field<char16_t*>(strings, ArrayOffset);
}

std::int32_t Length(const StringsField& strings) {
    const std::int16_t flags = Flags(strings);
    return flags >= 0 ? flags >> LengthShift : Field<std::int32_t>(strings, LongLengthOffset);
}

std::int32_t Capacity(const StringsField& strings) {
    return (Flags(strings) & UsingStackBuffer) ? StackCapacity : Field<std::int32_t>(strings, CapacityOffset);
}

void SetLength(StringsField& strings, std::int32_t length) {
    if (length <= MaxShortLength) {
        SetFlags(strings, static_cast<std::int16_t>((Flags(strings) & AllStorageFlags) | (length << LengthShift)));
    } else {
        SetFlags(strings, static_cast<std::int16_t>(Flags(strings) | LengthIsLarge));
        SetField(strings, LongLengthOffset, length);
    }
}

const char16_t* GuestUnits(const void* self, const StringsField& strings) {
    if (Flags(strings) & UsingStackBuffer) {
        return reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(self) + offsetof(Builder, strings) + StackOffset);
    }
    return Array(strings);
}

std::vector<char16_t> ReadUnits(const StringsField& strings, std::int32_t length) {
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (length == 0) return units;
    if (Flags(strings) & UsingStackBuffer) {
        Require(length <= StackCapacity);
        std::memcpy(units.data(), strings.raw + StackOffset, units.size() * sizeof(char16_t));
    } else {
        Require(GuestCopyIn_nid_no_patch(units.data(), Array(strings), units.size() * sizeof(char16_t)));
    }
    return units;
}

void WriteUnits(StringsField& strings, std::int32_t start, const char16_t* units, std::int32_t count) {
    if (count == 0) return;
    if (Flags(strings) & UsingStackBuffer) {
        Require(start >= 0 && count <= StackCapacity - start);
        std::memcpy(strings.raw + StackOffset + static_cast<std::size_t>(start) * sizeof(char16_t), units, static_cast<std::size_t>(count) * sizeof(char16_t));
    } else {
        Require(GuestCopyOut_nid_no_patch(Array(strings) + start, units, static_cast<std::size_t>(count) * sizeof(char16_t)));
    }
}

std::int32_t* ReferenceCount(const StringsField& strings) {
    return reinterpret_cast<std::int32_t*>(Array(strings)) - 1;
}

void Release(const StringsField& strings) {
    if (!(Flags(strings) & RefCounted)) return;
    std::int32_t* count = ReferenceCount(strings);
    const std::int32_t references = Load<std::int32_t>(count) - 1;
    Store(count, references);
    if (references == 0) uprv_free_nid_postfix(count);
}

void SetToBogus(StringsField& strings) {
    Release(strings);
    SetFlags(strings, IsBogus);
    SetField<char16_t*>(strings, ArrayOffset, nullptr);
    SetField<std::int32_t>(strings, CapacityOffset, 0);
}

bool Allocate(StringsField& strings, std::int32_t capacity) {
    if (capacity <= StackCapacity) {
        SetFlags(strings, UsingStackBuffer);
        return true;
    }
    if (capacity <= MaxCapacity) {
        std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t);
        bytes = (bytes + 15) & ~std::size_t{15};
        auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
        if (memory) {
            Store(memory, std::int32_t{1});
            SetField(strings, ArrayOffset, reinterpret_cast<char16_t*>(memory + 1));
            SetField(strings, CapacityOffset, static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
            SetFlags(strings, RefCounted);
            return true;
        }
    }
    SetFlags(strings, IsBogus);
    SetField<char16_t*>(strings, ArrayOffset, nullptr);
    SetField<std::int32_t>(strings, CapacityOffset, 0);
    return false;
}

bool BufferWritable(const StringsField& strings) {
    const std::int16_t flags = Flags(strings);
    return !(flags & (OpenGetBuffer | IsBogus | BufferIsReadonly)) && (!(flags & RefCounted) || Load<std::int32_t>(ReferenceCount(strings)) == 1);
}

std::int32_t GrowCapacity(std::int32_t newLength) {
    const std::int32_t growSize = (newLength >> 2) + GrowSize;
    return growSize <= MaxCapacity - newLength ? newLength + growSize : MaxCapacity;
}

bool CloneArrayIfNeeded(StringsField& strings, std::int32_t newCapacity, std::int32_t growCapacity) {
    const std::int16_t flags = Flags(strings);
    if (flags & (OpenGetBuffer | IsBogus)) return false;
    if (!(flags & BufferIsReadonly) && !((flags & RefCounted) && Load<std::int32_t>(ReferenceCount(strings)) > 1) && newCapacity <= Capacity(strings)) {
        return true;
    }
    if (newCapacity <= StackCapacity && growCapacity > StackCapacity) growCapacity = StackCapacity;
    const std::vector<char16_t> old = ReadUnits(strings, Length(strings));
    const StringsField saved = strings;
    if (Allocate(strings, growCapacity) || (newCapacity < growCapacity && Allocate(strings, newCapacity))) {
        const std::int32_t length = std::min(static_cast<std::int32_t>(old.size()), Capacity(strings));
        WriteUnits(strings, 0, old.data(), length);
        SetLength(strings, length);
        Release(saved);
        return true;
    }
    strings = saved;
    SetToBogus(strings);
    return false;
}

void Append(StringsField& strings, const char16_t* units, std::int32_t count) {
    if ((Flags(strings) & (OpenGetBuffer | IsBogus)) || count == 0) return;
    const std::int32_t oldLength = Length(strings);
    std::int32_t newLength = 0;
    if (__builtin_add_overflow(oldLength, count, &newLength)) {
        SetToBogus(strings);
        return;
    }
    if ((newLength <= Capacity(strings) && BufferWritable(strings)) || CloneArrayIfNeeded(strings, newLength, GrowCapacity(newLength))) {
        WriteUnits(strings, oldLength, units, count);
        SetLength(strings, newLength);
    }
}

std::vector<char16_t> ReadText(const void* string) {
    const auto raw = Load<StringsField>(string);
    const std::int32_t length = Length(raw);
    Require(length >= 0);
    if (length == 0) return {};
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (Flags(raw) & UsingStackBuffer) {
        Require(length <= StackCapacity);
        std::memcpy(units.data(), raw.raw + StackOffset, units.size() * sizeof(char16_t));
    } else {
        Require(GuestCopyIn_nid_no_patch(units.data(), Array(raw), units.size() * sizeof(char16_t)));
    }
    return units;
}

char16_t UnitAt(const void* self, const Builder& builder, std::int64_t index) {
    if (index < 0 || index >= Length(builder.strings)) return InvalidUnit;
    return Load<char16_t>(GuestUnits(self, builder.strings) + index);
}

Element ElementAt(const Builder& builder, std::int32_t i) {
    return Load<Element>(builder.elements + i);
}

std::int32_t StringLength(const void* self, const Builder& builder, const Element& element) {
    return UnitAt(self, builder, element.stringOffset);
}

char16_t CharAt(const void* self, const Builder& builder, const Element& element, std::int32_t index) {
    return UnitAt(self, builder, std::int64_t{element.stringOffset} + 1 + index);
}

const char16_t* ElementUnits(const void* self, const Builder& builder, const Element& element) {
    Require(!(Flags(builder.strings) & (IsBogus | OpenGetBuffer)));
    const std::int32_t length = Length(builder.strings);
    const std::int64_t start = std::clamp<std::int64_t>(std::int64_t{element.stringOffset} + 1, 0, length);
    return GuestUnits(self, builder.strings) + start;
}

std::u16string_view View(const std::vector<char16_t>& text, std::int32_t stringOffset) {
    const auto total = static_cast<std::int64_t>(text.size());
    std::int64_t length = stringOffset >= 0 && stringOffset < total ? text[static_cast<std::size_t>(stringOffset)] : InvalidUnit;
    const std::int64_t start = std::clamp<std::int64_t>(std::int64_t{stringOffset} + 1, 0, total);
    length = std::min(length, total - start);
    return {text.data() + start, static_cast<std::size_t>(length)};
}

template <typename TObject>
void* New(const TObject& object) {
    void* memory = uprv_malloc_nid_postfix(sizeof(TObject));
    if (memory) Store(memory, object);
    return memory;
}

std::int32_t HashOf(const void* node) {
    return node ? Load<Node>(node).hash : 0;
}

std::int32_t OffsetOf(const void* node) {
    return Load<Node>(node).offset;
}

void SetOffset(void* node, std::int32_t offset) {
    StoreAt(node, offsetof(Node, offset), offset);
}

std::int8_t NodeEquals(const void* node, const void* other) {
    return Virtual<std::int8_t (APS5_VABI*)(const void*, const void*)>(node, NodeEqualsSlot)(node, other);
}

std::int32_t MarkRightEdgesFirst(void* node, std::int32_t edgeNumber) {
    return Virtual<std::int32_t (APS5_VABI*)(void*, std::int32_t)>(node, NodeMarkSlot)(node, edgeNumber);
}

void WriteNodeTo(void* node, void* builder) {
    Virtual<void (APS5_VABI*)(void*, void*)>(node, NodeWriteSlot)(node, builder);
}

void DeleteNode(void* node) {
    uprv_deleteUObject_nid_postfix(node);
}

void WriteUnlessInsideRightEdge(void* node, std::int32_t firstRight, std::int32_t lastRight, void* builder) {
    const std::int32_t offset = OffsetOf(node);
    if (offset < 0 && (offset < lastRight || firstRight < offset)) WriteNodeTo(node, builder);
}

std::int32_t ElementStringLength(const void* builder, std::int32_t i) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*, std::int32_t)>(builder, ElementStringLengthSlot)(builder, i);
}

char16_t ElementUnit(const void* builder, std::int32_t i, std::int32_t unitIndex) {
    return Virtual<char16_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t)>(builder, ElementUnitSlot)(builder, i, unitIndex);
}

std::int32_t ElementValue(const void* builder, std::int32_t i) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*, std::int32_t)>(builder, ElementValueSlot)(builder, i);
}

std::int32_t LimitOfLinearMatch(const void* builder, std::int32_t first, std::int32_t last, std::int32_t unitIndex) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t, std::int32_t)>(builder, LimitOfLinearMatchSlot)(builder, first, last,
                                                                                                                                       unitIndex);
}

std::int32_t CountElementUnits(const void* builder, std::int32_t start, std::int32_t limit, std::int32_t unitIndex) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t, std::int32_t)>(builder, CountElementUnitsSlot)(builder, start, limit,
                                                                                                                                      unitIndex);
}

std::int32_t SkipElementsBySomeUnits(const void* builder, std::int32_t i, std::int32_t unitIndex, std::int32_t count) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t, std::int32_t)>(builder, SkipElementsSlot)(builder, i, unitIndex, count);
}

std::int32_t IndexOfElementWithNextUnit(const void* builder, std::int32_t i, std::int32_t unitIndex, char16_t unit) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t, char16_t)>(builder, IndexOfNextUnitSlot)(builder, i, unitIndex, unit);
}

bool MatchNodesCanHaveValues(const void* builder) {
    return Virtual<std::int8_t (APS5_VABI*)(const void*)>(builder, MatchNodesCanHaveValuesSlot)(builder) != 0;
}

std::int32_t MaxBranchLinearSubNodeLengthOf(const void* builder) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*)>(builder, MaxBranchLinearSubNodeLengthSlot)(builder);
}

std::int32_t MinLinearMatchOf(const void* builder) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*)>(builder, MinLinearMatchSlot)(builder);
}

std::int32_t MaxLinearMatchLengthOf(const void* builder) {
    return Virtual<std::int32_t (APS5_VABI*)(const void*)>(builder, MaxLinearMatchLengthSlot)(builder);
}

void* CreateLinearMatchNode(const void* builder, std::int32_t i, std::int32_t unitIndex, std::int32_t length, void* next) {
    return Virtual<void* (APS5_VABI*)(const void*, std::int32_t, std::int32_t, std::int32_t, void*)>(builder, CreateLinearMatchNodeSlot)(builder, i, unitIndex,
                                                                                                                                          length, next);
}

std::int32_t WriteUnit(void* builder, std::int32_t unit) {
    return Virtual<std::int32_t (APS5_VABI*)(void*, std::int32_t)>(builder, WriteUnitSlot)(builder, unit);
}

std::int32_t WriteElementUnits(void* builder, std::int32_t i, std::int32_t unitIndex, std::int32_t length) {
    return Virtual<std::int32_t (APS5_VABI*)(void*, std::int32_t, std::int32_t, std::int32_t)>(builder, WriteElementUnitsSlot)(builder, i, unitIndex, length);
}

std::int32_t WriteValueAndFinal(void* builder, std::int32_t value, std::int8_t isFinal) {
    return Virtual<std::int32_t (APS5_VABI*)(void*, std::int32_t, std::int8_t)>(builder, WriteValueAndFinalSlot)(builder, value, isFinal);
}

std::int32_t WriteValueAndType(void* builder, std::int8_t hasValue, std::int32_t value, std::int32_t node) {
    return Virtual<std::int32_t (APS5_VABI*)(void*, std::int8_t, std::int32_t, std::int32_t)>(builder, WriteValueAndTypeSlot)(builder, hasValue, value, node);
}

std::int32_t WriteDeltaTo(void* builder, std::int32_t jumpTarget) {
    return Virtual<std::int32_t (APS5_VABI*)(void*, std::int32_t)>(builder, WriteDeltaToSlot)(builder, jumpTarget);
}

void APS5_VABI DestroyNode(void*) {}

void APS5_VABI DeleteNodeObject(void* self) {
    uprv_free_nid_postfix(self);
}

std::int8_t BaseNodeEquals(const void* self, const void* other) {
    if (self == other) return 1;
    const auto first = Load<Node>(self);
    const auto second = Load<Node>(other);
    return SameType(first.vtable, second.vtable) && first.hash == second.hash;
}

std::int8_t BaseValueNodeEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseNodeEquals(self, other)) return 0;
    const auto first = Load<ValueNode>(self);
    const auto second = Load<ValueNode>(other);
    return first.hasValue == second.hasValue && (!first.hasValue || first.value == second.value);
}

std::int8_t BaseLinearMatchEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseValueNodeEquals(self, other)) return 0;
    const auto first = Load<LinearMatchNode>(self);
    const auto second = Load<LinearMatchNode>(other);
    return first.length == second.length && first.next == second.next;
}

std::int32_t BaseMark(void* self, std::int32_t edgeNumber) {
    if (OffsetOf(self) == 0) SetOffset(self, edgeNumber);
    return edgeNumber;
}

std::int32_t MarkThroughNext(void* self, std::int32_t edgeNumber, std::size_t nextOffset) {
    if (OffsetOf(self) == 0) {
        edgeNumber = MarkRightEdgesFirst(LoadAt<void*>(self, nextOffset), edgeNumber);
        SetOffset(self, edgeNumber);
    }
    return edgeNumber;
}

std::int8_t APS5_VABI FinalValueEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseNodeEquals(self, other)) return 0;
    return Load<FinalValueNode>(self).value == Load<FinalValueNode>(other).value;
}

std::int32_t APS5_VABI FinalValueMark(void* self, std::int32_t edgeNumber) {
    return BaseMark(self, edgeNumber);
}

void APS5_VABI FinalValueWrite(void* self, void* builder) {
    SetOffset(self, WriteValueAndFinal(builder, Load<FinalValueNode>(self).value, 1));
}

std::int8_t APS5_VABI IntermediateValueEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseValueNodeEquals(self, other)) return 0;
    return Load<IntermediateValueNode>(self).next == Load<IntermediateValueNode>(other).next;
}

std::int32_t APS5_VABI IntermediateValueMark(void* self, std::int32_t edgeNumber) {
    return MarkThroughNext(self, edgeNumber, offsetof(IntermediateValueNode, next));
}

void APS5_VABI IntermediateValueWrite(void* self, void* builder) {
    const auto node = Load<IntermediateValueNode>(self);
    WriteNodeTo(node.next, builder);
    SetOffset(self, WriteValueAndFinal(builder, node.base.value, 0));
}

std::int8_t APS5_VABI LinearMatchEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseLinearMatchEquals(self, other)) return 0;
    const auto first = Load<LinearMatchNode>(self);
    return u_memcmp_nid_postfix(first.units, Load<LinearMatchNode>(other).units, first.length) == 0;
}

std::int32_t APS5_VABI LinearMatchMark(void* self, std::int32_t edgeNumber) {
    return MarkThroughNext(self, edgeNumber, offsetof(LinearMatchNode, next));
}

void APS5_VABI LinearMatchWrite(void* self, void* builder) {
    const auto node = Load<LinearMatchNode>(self);
    WriteNodeTo(node.next, builder);
    _ZN6icu_6817UCharsTrieBuilder5writeEPKDsi_nid_postfix(builder, node.units, node.length);
    SetOffset(self, WriteValueAndType(builder, node.base.hasValue, node.base.value, MinLinearMatchOf(builder) + node.length - 1));
}

std::int8_t APS5_VABI ListBranchEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseNodeEquals(self, other)) return 0;
    const auto first = Load<ListBranchNode>(self);
    const auto second = Load<ListBranchNode>(other);
    Require(first.length >= 0 && first.length <= MaxBranchLinearSubNodeLength);
    for (std::int32_t i = 0; i < first.length; ++i) {
        if (first.units[i] != second.units[i] || first.values[i] != second.values[i] || first.equal[i] != second.equal[i]) return 0;
    }
    return 1;
}

std::int32_t APS5_VABI ListBranchMark(void* self, std::int32_t edgeNumber) {
    const auto node = Load<ListBranchNode>(self);
    if (node.node.offset == 0) {
        Require(node.length >= 1 && node.length <= MaxBranchLinearSubNodeLength);
        StoreAt(self, offsetof(ListBranchNode, firstEdgeNumber), edgeNumber);
        std::int32_t step = 0;
        std::int32_t i = node.length;
        do {
            void* edge = node.equal[--i];
            if (edge) edgeNumber = MarkRightEdgesFirst(edge, edgeNumber - step);
            step = 1;
        } while (i > 0);
        SetOffset(self, edgeNumber);
    }
    return edgeNumber;
}

void APS5_VABI ListBranchWrite(void* self, void* builder) {
    const auto node = Load<ListBranchNode>(self);
    Require(node.length >= 2 && node.length <= MaxBranchLinearSubNodeLength);
    std::int32_t unitNumber = node.length - 1;
    void* rightEdge = node.equal[unitNumber];
    const std::int32_t rightEdgeNumber = rightEdge ? OffsetOf(rightEdge) : node.firstEdgeNumber;
    do {
        --unitNumber;
        if (node.equal[unitNumber]) WriteUnlessInsideRightEdge(node.equal[unitNumber], node.firstEdgeNumber, rightEdgeNumber, builder);
    } while (unitNumber > 0);
    unitNumber = node.length - 1;
    if (rightEdge) {
        WriteNodeTo(rightEdge, builder);
    } else {
        WriteValueAndFinal(builder, node.values[unitNumber], 1);
    }
    std::int32_t offset = WriteUnit(builder, node.units[unitNumber]);
    SetOffset(self, offset);
    while (--unitNumber >= 0) {
        std::int32_t value = 0;
        std::int8_t isFinal = 0;
        if (node.equal[unitNumber]) {
            value = offset - OffsetOf(node.equal[unitNumber]);
        } else {
            value = node.values[unitNumber];
            isFinal = 1;
        }
        WriteValueAndFinal(builder, value, isFinal);
        offset = WriteUnit(builder, node.units[unitNumber]);
        SetOffset(self, offset);
    }
}

std::int8_t APS5_VABI SplitBranchEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseNodeEquals(self, other)) return 0;
    const auto first = Load<SplitBranchNode>(self);
    const auto second = Load<SplitBranchNode>(other);
    return first.unit == second.unit && first.lessThan == second.lessThan && first.greaterOrEqual == second.greaterOrEqual;
}

std::int32_t APS5_VABI SplitBranchMark(void* self, std::int32_t edgeNumber) {
    const auto node = Load<SplitBranchNode>(self);
    if (node.node.offset == 0) {
        StoreAt(self, offsetof(SplitBranchNode, firstEdgeNumber), edgeNumber);
        edgeNumber = MarkRightEdgesFirst(node.greaterOrEqual, edgeNumber);
        edgeNumber = MarkRightEdgesFirst(node.lessThan, edgeNumber - 1);
        SetOffset(self, edgeNumber);
    }
    return edgeNumber;
}

void APS5_VABI SplitBranchWrite(void* self, void* builder) {
    const auto node = Load<SplitBranchNode>(self);
    WriteUnlessInsideRightEdge(node.lessThan, node.firstEdgeNumber, OffsetOf(node.greaterOrEqual), builder);
    WriteNodeTo(node.greaterOrEqual, builder);
    WriteDeltaTo(builder, OffsetOf(node.lessThan));
    SetOffset(self, WriteUnit(builder, node.unit));
}

std::int8_t APS5_VABI BranchHeadEquals(const void* self, const void* other) {
    if (self == other) return 1;
    if (!BaseValueNodeEquals(self, other)) return 0;
    const auto first = Load<BranchHeadNode>(self);
    const auto second = Load<BranchHeadNode>(other);
    return first.length == second.length && first.next == second.next;
}

std::int32_t APS5_VABI BranchHeadMark(void* self, std::int32_t edgeNumber) {
    return MarkThroughNext(self, edgeNumber, offsetof(BranchHeadNode, next));
}

void APS5_VABI BranchHeadWrite(void* self, void* builder) {
    const auto node = Load<BranchHeadNode>(self);
    WriteNodeTo(node.next, builder);
    if (node.length <= MinLinearMatchOf(builder)) {
        SetOffset(self, WriteValueAndType(builder, node.base.hasValue, node.base.value, node.length - 1));
    } else {
        WriteUnit(builder, node.length - 1);
        SetOffset(self, WriteValueAndType(builder, node.base.hasValue, node.base.value, 0));
    }
}

using NodeTable = Vtable<NodeSlots>;

NodeTable MakeNodeTable(Slot equals, Slot mark, Slot write) {
    return {0, nullptr, {At(&DestroyNode), At(&DeleteNodeObject), At(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix), equals, mark, write}};
}

const NodeTable& FinalValueTable() {
    static const NodeTable table = MakeNodeTable(At(&FinalValueEquals), At(&FinalValueMark), At(&FinalValueWrite));
    return table;
}

const NodeTable& IntermediateValueTable() {
    static const NodeTable table = MakeNodeTable(At(&IntermediateValueEquals), At(&IntermediateValueMark), At(&IntermediateValueWrite));
    return table;
}

const NodeTable& LinearMatchTable() {
    static const NodeTable table = MakeNodeTable(At(&LinearMatchEquals), At(&LinearMatchMark), At(&LinearMatchWrite));
    return table;
}

const NodeTable& ListBranchTable() {
    static const NodeTable table = MakeNodeTable(At(&ListBranchEquals), At(&ListBranchMark), At(&ListBranchWrite));
    return table;
}

const NodeTable& SplitBranchTable() {
    static const NodeTable table = MakeNodeTable(At(&SplitBranchEquals), At(&SplitBranchMark), At(&SplitBranchWrite));
    return table;
}

const NodeTable& BranchHeadTable() {
    static const NodeTable table = MakeNodeTable(At(&BranchHeadEquals), At(&BranchHeadMark), At(&BranchHeadWrite));
    return table;
}

FinalValueNode MakeFinalValue(std::int32_t value) {
    return {{FinalValueTable().slots, Mix(0x111111u, static_cast<std::uint32_t>(value)), 0}, value};
}

ValueNode MakeValueNode(const Slot* vtable, std::int32_t hash) {
    return {{vtable, hash, 0}, 0, 0};
}

void SetValue(ValueNode& node, std::int32_t value) {
    node.hasValue = 1;
    node.value = value;
    node.node.hash = Mix(static_cast<std::uint32_t>(node.node.hash), static_cast<std::uint32_t>(value));
}

const Vtable<BuilderSlots>& BaseTable();
const Vtable<BuilderSlots>& BuilderTable();

std::int32_t APS5_VABI HashCallback(UHashTok key) {
    return _ZN6icu_6817StringTrieBuilder8hashNodeEPKv_nid_postfix(key.pointer);
}

std::int8_t APS5_VABI EqualCallback(UHashTok left, UHashTok right) {
    return _ZN6icu_6817StringTrieBuilder10equalNodesEPKvS2__nid_postfix(left.pointer, right.pointer);
}

UHashtable* Nodes(const void* self) {
    return LoadAt<UHashtable*>(self, offsetof(Base, nodes));
}

void* AddFailed(UHashtable* nodes, void* node) {
    if (!nodes->keyDeleter) DeleteNode(node);
    return nullptr;
}

Output LoadOutput(const void* self) {
    return LoadAt<Output>(self, offsetof(Builder, output));
}

void StoreOutput(void* self, const Output& output) {
    StoreAt(self, offsetof(Builder, output), output);
}

bool EnsureCapacity(Output& output, std::int32_t length) {
    if (!output.uchars) return false;
    if (length > output.capacity) {
        std::int64_t newCapacity = output.capacity;
        Require(newCapacity > 0);
        do {
            newCapacity *= 2;
        } while (newCapacity <= length);
        auto* newUChars = newCapacity <= std::numeric_limits<std::int32_t>::max()
                              ? static_cast<char16_t*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(newCapacity) * sizeof(char16_t)))
                              : nullptr;
        if (!newUChars) {
            uprv_free_nid_postfix(output.uchars);
            output.uchars = nullptr;
            output.capacity = 0;
            return false;
        }
        u_memcpy_nid_postfix(newUChars + (newCapacity - output.length), output.uchars + (output.capacity - output.length), output.length);
        uprv_free_nid_postfix(output.uchars);
        output.uchars = newUChars;
        output.capacity = static_cast<std::int32_t>(newCapacity);
    }
    return true;
}

std::int32_t WriteUnitsTo(void* self, const char16_t* units, std::int32_t length) {
    return _ZN6icu_6817UCharsTrieBuilder5writeEPKDsi_nid_postfix(self, units, length);
}

void SortElements(const Builder& builder, std::int32_t* status) {
    const std::vector<char16_t> text = ReadUnits(builder.strings, Length(builder.strings));
    std::vector<Element> elements(static_cast<std::size_t>(builder.elementsLength));
    Require(GuestCopyIn_nid_no_patch(elements.data(), builder.elements, elements.size() * sizeof(Element)));
    std::sort(elements.begin(), elements.end(),
              [&text](const Element& left, const Element& right) { return View(text, left.stringOffset) < View(text, right.stringOffset); });
    Require(GuestCopyOut_nid_no_patch(builder.elements, elements.data(), elements.size() * sizeof(Element)));
    for (std::size_t i = 1; i < elements.size(); ++i) {
        if (View(text, elements[i - 1].stringOffset) == View(text, elements[i].stringOffset)) {
            *status = IllegalArgument;
            return;
        }
    }
}

void ConstructBuilder(void* self) {
    Builder builder{};
    builder.vtable = BuilderTable().slots;
    SetFlags(builder.strings, UsingStackBuffer);
    Store(self, builder);
}

void DestroyBuilder(void* self) {
    StoreAt<const Slot*>(self, offsetof(Builder, vtable), BuilderTable().slots);
    const auto builder = Load<Builder>(self);
    uprv_free_nid_postfix(builder.elements);
    uprv_free_nid_postfix(builder.output.uchars);
    Release(builder.strings);
    _ZN6icu_6817StringTrieBuilderD2Ev_nid_postfix(self);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6817StringTrieBuilderC2Ev_nid_postfix(void* self) {
    Store(self, Base{BaseTable().slots, nullptr});
}

void APS5_VABI _ZN6icu_6817StringTrieBuilderD2Ev_nid_postfix(void* self) {
    StoreAt<const Slot*>(self, offsetof(Base, vtable), BaseTable().slots);
    _ZN6icu_6817StringTrieBuilder20deleteCompactBuilderEv_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6817StringTrieBuilderD1Ev_nid_postfix(void* self) {
    _ZN6icu_6817StringTrieBuilderD2Ev_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6817StringTrieBuilderD0Ev_nid_postfix(void* self) {
    _ZN6icu_6817StringTrieBuilderD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6817StringTrieBuilder20createCompactBuilderEiR10UErrorCode_nid_postfix(void* self, std::int32_t sizeGuess, std::int32_t* status) {
    if (Failed(status)) return;
    UHashtable* nodes = uhash_openSize_nid_postfix(&HashCallback, &EqualCallback, nullptr, sizeGuess, status);
    StoreAt(self, offsetof(Base, nodes), nodes);
    if (*status > 0) return;
    if (!nodes) {
        *status = MemoryAllocationError;
    } else {
        uhash_setKeyDeleter_nid_postfix(nodes, &uprv_deleteUObject_nid_postfix);
    }
}

void APS5_VABI _ZN6icu_6817StringTrieBuilder20deleteCompactBuilderEv_nid_postfix(void* self) {
    uhash_close_nid_postfix(Nodes(self));
    StoreAt(self, offsetof(Base, nodes), static_cast<UHashtable*>(nullptr));
}

void APS5_VABI _ZN6icu_6817StringTrieBuilder5buildE22UStringTrieBuildOptioniR10UErrorCode_nid_postfix(void* self, std::int32_t buildOption,
                                                                                                    std::int32_t elementsLength, std::int32_t* status) {
    if (buildOption == BuildFast) {
        _ZN6icu_6817StringTrieBuilder9writeNodeEiii_nid_postfix(self, 0, elementsLength, 0);
        return;
    }
    _ZN6icu_6817StringTrieBuilder20createCompactBuilderEiR10UErrorCode_nid_postfix(self, 2 * elementsLength, status);
    void* root = _ZN6icu_6817StringTrieBuilder8makeNodeEiiiR10UErrorCode_nid_postfix(self, 0, elementsLength, 0, status);
    if (!Failed(status)) {
        MarkRightEdgesFirst(root, -1);
        WriteNodeTo(root, self);
    }
    _ZN6icu_6817StringTrieBuilder20deleteCompactBuilderEv_nid_postfix(self);
}

std::int32_t APS5_VABI _ZN6icu_6817StringTrieBuilder9writeNodeEiii_nid_postfix(void* self, std::int32_t start, std::int32_t limit, std::int32_t unitIndex) {
    std::int8_t hasValue = 0;
    std::int32_t value = 0;
    std::int32_t type = 0;
    if (unitIndex == ElementStringLength(self, start)) {
        value = ElementValue(self, start++);
        if (start == limit) return WriteValueAndFinal(self, value, 1);
        hasValue = 1;
    }
    const std::int32_t minUnit = ElementUnit(self, start, unitIndex);
    const std::int32_t maxUnit = ElementUnit(self, limit - 1, unitIndex);
    if (minUnit == maxUnit) {
        std::int32_t lastUnitIndex = LimitOfLinearMatch(self, start, limit - 1, unitIndex);
        _ZN6icu_6817StringTrieBuilder9writeNodeEiii_nid_postfix(self, start, limit, lastUnitIndex);
        std::int32_t length = lastUnitIndex - unitIndex;
        const std::int32_t maxLinearMatchLength = MaxLinearMatchLengthOf(self);
        while (length > maxLinearMatchLength) {
            lastUnitIndex -= maxLinearMatchLength;
            length -= maxLinearMatchLength;
            WriteElementUnits(self, start, lastUnitIndex, maxLinearMatchLength);
            WriteUnit(self, MinLinearMatchOf(self) + maxLinearMatchLength - 1);
        }
        WriteElementUnits(self, start, unitIndex, length);
        type = MinLinearMatchOf(self) + length - 1;
    } else {
        std::int32_t length = CountElementUnits(self, start, limit, unitIndex);
        _ZN6icu_6817StringTrieBuilder18writeBranchSubNodeEiiii_nid_postfix(self, start, limit, unitIndex, length);
        if (--length < MinLinearMatchOf(self)) {
            type = length;
        } else {
            WriteUnit(self, length);
            type = 0;
        }
    }
    return WriteValueAndType(self, hasValue, value, type);
}

std::int32_t APS5_VABI _ZN6icu_6817StringTrieBuilder18writeBranchSubNodeEiiii_nid_postfix(void* self, std::int32_t start, std::int32_t limit,
                                                                                         std::int32_t unitIndex, std::int32_t length) {
    char16_t middleUnits[MaxSplitBranchLevels];
    std::int32_t lessThan[MaxSplitBranchLevels];
    std::int32_t ltLength = 0;
    while (length > MaxBranchLinearSubNodeLengthOf(self)) {
        Require(ltLength < MaxSplitBranchLevels);
        const std::int32_t i = SkipElementsBySomeUnits(self, start, unitIndex, length / 2);
        middleUnits[ltLength] = ElementUnit(self, i, unitIndex);
        lessThan[ltLength] = _ZN6icu_6817StringTrieBuilder18writeBranchSubNodeEiiii_nid_postfix(self, start, i, unitIndex, length / 2);
        ++ltLength;
        start = i;
        length = length - length / 2;
    }
    Require(length <= MaxBranchLinearSubNodeLength);
    std::int32_t starts[MaxBranchLinearSubNodeLength];
    std::int8_t isFinal[MaxBranchLinearSubNodeLength - 1];
    std::int32_t unitNumber = 0;
    do {
        std::int32_t i = starts[unitNumber] = start;
        const char16_t unit = ElementUnit(self, i++, unitIndex);
        i = IndexOfElementWithNextUnit(self, i, unitIndex, unit);
        isFinal[unitNumber] = start == i - 1 && unitIndex + 1 == ElementStringLength(self, start);
        start = i;
    } while (++unitNumber < length - 1);
    starts[unitNumber] = start;
    std::int32_t jumpTargets[MaxBranchLinearSubNodeLength - 1];
    do {
        --unitNumber;
        if (!isFinal[unitNumber]) {
            jumpTargets[unitNumber] = _ZN6icu_6817StringTrieBuilder9writeNodeEiii_nid_postfix(self, starts[unitNumber], starts[unitNumber + 1], unitIndex + 1);
        }
    } while (unitNumber > 0);
    unitNumber = length - 1;
    _ZN6icu_6817StringTrieBuilder9writeNodeEiii_nid_postfix(self, start, limit, unitIndex + 1);
    std::int32_t offset = WriteUnit(self, ElementUnit(self, start, unitIndex));
    while (--unitNumber >= 0) {
        start = starts[unitNumber];
        const std::int32_t value = isFinal[unitNumber] ? ElementValue(self, start) : offset - jumpTargets[unitNumber];
        WriteValueAndFinal(self, value, isFinal[unitNumber]);
        offset = WriteUnit(self, ElementUnit(self, start, unitIndex));
    }
    while (ltLength > 0) {
        --ltLength;
        WriteDeltaTo(self, lessThan[ltLength]);
        offset = WriteUnit(self, middleUnits[ltLength]);
    }
    return offset;
}

void* APS5_VABI _ZN6icu_6817StringTrieBuilder8makeNodeEiiiR10UErrorCode_nid_postfix(void* self, std::int32_t start, std::int32_t limit, std::int32_t unitIndex,
                                                                                  std::int32_t* status) {
    if (Failed(status)) return nullptr;
    bool hasValue = false;
    std::int32_t value = 0;
    if (unitIndex == ElementStringLength(self, start)) {
        value = ElementValue(self, start++);
        if (start == limit) return _ZN6icu_6817StringTrieBuilder18registerFinalValueEiR10UErrorCode_nid_postfix(self, value, status);
        hasValue = true;
    }
    void* node = nullptr;
    const std::int32_t minUnit = ElementUnit(self, start, unitIndex);
    const std::int32_t maxUnit = ElementUnit(self, limit - 1, unitIndex);
    if (minUnit == maxUnit) {
        std::int32_t lastUnitIndex = LimitOfLinearMatch(self, start, limit - 1, unitIndex);
        void* nextNode = _ZN6icu_6817StringTrieBuilder8makeNodeEiiiR10UErrorCode_nid_postfix(self, start, limit, lastUnitIndex, status);
        std::int32_t length = lastUnitIndex - unitIndex;
        const std::int32_t maxLinearMatchLength = MaxLinearMatchLengthOf(self);
        while (length > maxLinearMatchLength) {
            lastUnitIndex -= maxLinearMatchLength;
            length -= maxLinearMatchLength;
            node = CreateLinearMatchNode(self, start, lastUnitIndex, maxLinearMatchLength, nextNode);
            nextNode = _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(self, node, status);
        }
        node = CreateLinearMatchNode(self, start, unitIndex, length, nextNode);
    } else {
        const std::int32_t length = CountElementUnits(self, start, limit, unitIndex);
        void* subNode = _ZN6icu_6817StringTrieBuilder17makeBranchSubNodeEiiiiR10UErrorCode_nid_postfix(self, start, limit, unitIndex, length, status);
        auto head = MakeValueNode(BranchHeadTable().slots, Mix(Mix(0x666666u, static_cast<std::uint32_t>(length)), static_cast<std::uint32_t>(HashOf(subNode))));
        node = New(BranchHeadNode{head, length, subNode});
    }
    if (hasValue && node) {
        if (MatchNodesCanHaveValues(self)) {
            auto valueNode = Load<ValueNode>(node);
            SetValue(valueNode, value);
            Store(node, valueNode);
        } else {
            void* next = _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(self, node, status);
            auto intermediate = MakeValueNode(IntermediateValueTable().slots, Mix(0x222222u, static_cast<std::uint32_t>(HashOf(next))));
            SetValue(intermediate, value);
            node = New(IntermediateValueNode{intermediate, next});
        }
    }
    return _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(self, node, status);
}

void* APS5_VABI _ZN6icu_6817StringTrieBuilder17makeBranchSubNodeEiiiiR10UErrorCode_nid_postfix(void* self, std::int32_t start, std::int32_t limit,
                                                                                               std::int32_t unitIndex, std::int32_t length,
                                                                                               std::int32_t* status) {
    if (Failed(status)) return nullptr;
    char16_t middleUnits[MaxSplitBranchLevels];
    void* lessThan[MaxSplitBranchLevels];
    std::int32_t ltLength = 0;
    while (length > MaxBranchLinearSubNodeLengthOf(self)) {
        Require(ltLength < MaxSplitBranchLevels);
        const std::int32_t i = SkipElementsBySomeUnits(self, start, unitIndex, length / 2);
        middleUnits[ltLength] = ElementUnit(self, i, unitIndex);
        lessThan[ltLength] = _ZN6icu_6817StringTrieBuilder17makeBranchSubNodeEiiiiR10UErrorCode_nid_postfix(self, start, i, unitIndex, length / 2, status);
        ++ltLength;
        start = i;
        length = length - length / 2;
    }
    if (*status > 0) return nullptr;
    ListBranchNode list{{ListBranchTable().slots, 0x444444, 0}, 0, {}, 0, {}, {}};
    void* listNode = New(list);
    if (!listNode) {
        *status = MemoryAllocationError;
        return nullptr;
    }
    const auto add = [&list, listNode](std::int32_t unit, void* node, std::int32_t value) {
        Require(list.length < MaxBranchLinearSubNodeLength);
        list.units[list.length] = static_cast<char16_t>(unit);
        list.equal[list.length] = node;
        list.values[list.length] = value;
        ++list.length;
        list.node.hash = Mix(Mix(static_cast<std::uint32_t>(list.node.hash), static_cast<std::uint32_t>(unit)),
                             static_cast<std::uint32_t>(node ? HashOf(node) : value));
        Store(listNode, list);
    };
    std::int32_t unitNumber = 0;
    do {
        std::int32_t i = start;
        const char16_t unit = ElementUnit(self, i++, unitIndex);
        i = IndexOfElementWithNextUnit(self, i, unitIndex, unit);
        if (start == i - 1 && unitIndex + 1 == ElementStringLength(self, start)) {
            add(unit, nullptr, ElementValue(self, start));
        } else {
            add(unit, _ZN6icu_6817StringTrieBuilder8makeNodeEiiiR10UErrorCode_nid_postfix(self, start, i, unitIndex + 1, status), 0);
        }
        start = i;
    } while (++unitNumber < length - 1);
    const char16_t unit = ElementUnit(self, start, unitIndex);
    if (start == limit - 1 && unitIndex + 1 == ElementStringLength(self, start)) {
        add(unit, nullptr, ElementValue(self, start));
    } else {
        add(unit, _ZN6icu_6817StringTrieBuilder8makeNodeEiiiR10UErrorCode_nid_postfix(self, start, limit, unitIndex + 1, status), 0);
    }
    void* node = _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(self, listNode, status);
    while (ltLength > 0) {
        --ltLength;
        const std::int32_t hash = Mix(Mix(Mix(0x555555u, middleUnits[ltLength]), static_cast<std::uint32_t>(HashOf(lessThan[ltLength]))),
                                      static_cast<std::uint32_t>(HashOf(node)));
        void* split = New(SplitBranchNode{{SplitBranchTable().slots, hash, 0}, 0, middleUnits[ltLength], lessThan[ltLength], node});
        node = _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(self, split, status);
    }
    return node;
}

void* APS5_VABI _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(void* self, void* newNode, std::int32_t* status) {
    if (Failed(status)) {
        DeleteNode(newNode);
        return nullptr;
    }
    if (!newNode) {
        *status = MemoryAllocationError;
        return nullptr;
    }
    UHashtable* nodes = Nodes(self);
    if (const UHashElement* old = uhash_find_nid_postfix(nodes, newNode)) {
        DeleteNode(newNode);
        return old->key.pointer;
    }
    uhash_puti_nid_postfix(nodes, newNode, 1, status);
    if (*status > 0) return AddFailed(nodes, newNode);
    return newNode;
}

void* APS5_VABI _ZN6icu_6817StringTrieBuilder18registerFinalValueEiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t* status) {
    if (Failed(status)) return nullptr;
    UHashtable* nodes = Nodes(self);
    FinalValueNode key = MakeFinalValue(value);
    if (const UHashElement* old = uhash_find_nid_postfix(nodes, &key)) return old->key.pointer;
    void* newNode = New(key);
    if (!newNode) {
        *status = MemoryAllocationError;
        return nullptr;
    }
    uhash_puti_nid_postfix(nodes, newNode, 1, status);
    if (*status > 0) return AddFailed(nodes, newNode);
    return newNode;
}

std::int32_t APS5_VABI _ZN6icu_6817StringTrieBuilder8hashNodeEPKv_nid_postfix(const void* node) {
    return Load<Node>(node).hash;
}

std::int8_t APS5_VABI _ZN6icu_6817StringTrieBuilder10equalNodesEPKvS2__nid_postfix(const void* left, const void* right) {
    return NodeEquals(left, right);
}

void APS5_VABI _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(void* self, std::int32_t*) {
    ConstructBuilder(self);
}

void APS5_VABI _ZN6icu_6817UCharsTrieBuilderC2ER10UErrorCode_nid_postfix(void* self, std::int32_t*) {
    ConstructBuilder(self);
}

void APS5_VABI _ZN6icu_6817UCharsTrieBuilderD2Ev_nid_postfix(void* self) {
    DestroyBuilder(self);
}

void APS5_VABI _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(void* self) {
    DestroyBuilder(self);
}

void APS5_VABI _ZN6icu_6817UCharsTrieBuilderD0Ev_nid_postfix(void* self) {
    DestroyBuilder(self);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZN6icu_6817UCharsTrieBuilder3addERKNS_13UnicodeStringEiR10UErrorCode_nid_postfix(void* self, const void* string, std::int32_t value,
                                                                                                  std::int32_t* status) {
    if (Failed(status)) return self;
    auto builder = Load<Builder>(self);
    if (builder.output.length > 0) {
        *status = NoWritePermission;
        return self;
    }
    const std::vector<char16_t> text = ReadText(string);
    if (builder.elementsLength == builder.elementsCapacity) {
        const std::int64_t newCapacity = builder.elementsCapacity == 0 ? 1024 : std::int64_t{4} * builder.elementsCapacity;
        auto* newElements = newCapacity <= std::numeric_limits<std::int32_t>::max()
                                ? static_cast<Element*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(newCapacity) * sizeof(Element)))
                                : nullptr;
        if (!newElements) {
            *status = MemoryAllocationError;
            return self;
        }
        if (builder.elementsLength > 0) {
            std::vector<Element> elements(static_cast<std::size_t>(builder.elementsLength));
            Require(GuestCopyIn_nid_no_patch(elements.data(), builder.elements, elements.size() * sizeof(Element)));
            Require(GuestCopyOut_nid_no_patch(newElements, elements.data(), elements.size() * sizeof(Element)));
        }
        uprv_free_nid_postfix(builder.elements);
        builder.elements = newElements;
        builder.elementsCapacity = static_cast<std::int32_t>(newCapacity);
    }
    Element* element = builder.elements + builder.elementsLength++;
    if (text.size() > 0xffff) {
        *status = IndexOutOfBounds;
    } else {
        Store(element, Element{Length(builder.strings), value});
        const auto length = static_cast<char16_t>(text.size());
        Append(builder.strings, &length, 1);
        Append(builder.strings, text.data(), static_cast<std::int32_t>(text.size()));
        if (Flags(builder.strings) & IsBogus) *status = MemoryAllocationError;
    }
    Store(self, builder);
    return self;
}

void APS5_VABI _ZN6icu_6817UCharsTrieBuilder11buildUCharsE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(void* self, std::int32_t buildOption,
                                                                                                         std::int32_t* status) {
    if (Failed(status)) return;
    const auto builder = Load<Builder>(self);
    Output output = builder.output;
    if (output.uchars && output.length > 0) return;
    if (output.length == 0) {
        if (builder.elementsLength == 0) {
            *status = IndexOutOfBounds;
            return;
        }
        if (Flags(builder.strings) & IsBogus) {
            *status = MemoryAllocationError;
            return;
        }
        SortElements(builder, status);
        if (*status > 0) return;
    }
    output.length = 0;
    const std::int32_t capacity = std::max(Length(builder.strings), 1024);
    if (output.capacity < capacity) {
        uprv_free_nid_postfix(output.uchars);
        output.uchars = static_cast<char16_t*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(capacity) * sizeof(char16_t)));
        if (!output.uchars) {
            *status = MemoryAllocationError;
            output.capacity = 0;
            StoreOutput(self, output);
            return;
        }
        output.capacity = capacity;
    }
    StoreOutput(self, output);
    _ZN6icu_6817StringTrieBuilder5buildE22UStringTrieBuildOptioniR10UErrorCode_nid_postfix(self, buildOption, builder.elementsLength, status);
    if (!LoadOutput(self).uchars) *status = MemoryAllocationError;
}

void* APS5_VABI _ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(
    void* self, std::int32_t buildOption, void* result, std::int32_t* status) {
    _ZN6icu_6817UCharsTrieBuilder11buildUCharsE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(self, buildOption, status);
    if (*status > 0) return result;
    const Output output = LoadOutput(self);
    auto string = Load<StringsField>(result);
    if (Flags(string) & OpenGetBuffer) return result;
    Release(string);
    SetFlags(string, BufferIsReadonly);
    SetLength(string, output.length);
    SetField(string, ArrayOffset, output.uchars + (output.capacity - output.length));
    SetField(string, CapacityOffset, output.length);
    Store(result, string);
    return result;
}

void* APS5_VABI _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(void* self, std::int32_t buildOption,
                                                                                                     std::int32_t* status) {
    _ZN6icu_6817UCharsTrieBuilder11buildUCharsE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(self, buildOption, status);
    if (*status > 0) return nullptr;
    Output output = LoadOutput(self);
    void* trie = uprv_malloc_nid_postfix(sizeof(Trie));
    if (!trie) {
        *status = MemoryAllocationError;
        return nullptr;
    }
    const char16_t* start = output.uchars + (output.capacity - output.length);
    Store(trie, Trie{output.uchars, start, start, -1});
    output.uchars = nullptr;
    output.capacity = 0;
    StoreOutput(self, output);
    return trie;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder22getElementStringLengthEi_nid_postfix(const void* self, std::int32_t i) {
    const auto builder = Load<Builder>(self);
    return StringLength(self, builder, ElementAt(builder, i));
}

char16_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder14getElementUnitEii_nid_postfix(const void* self, std::int32_t i, std::int32_t unitIndex) {
    const auto builder = Load<Builder>(self);
    return CharAt(self, builder, ElementAt(builder, i), unitIndex);
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder15getElementValueEi_nid_postfix(const void* self, std::int32_t i) {
    return ElementAt(Load<Builder>(self), i).value;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder21getLimitOfLinearMatchEiii_nid_postfix(const void* self, std::int32_t first, std::int32_t last,
                                                                                            std::int32_t unitIndex) {
    const auto builder = Load<Builder>(self);
    const Element firstElement = ElementAt(builder, first);
    const Element lastElement = ElementAt(builder, last);
    const std::int32_t minStringLength = StringLength(self, builder, firstElement);
    while (++unitIndex < minStringLength && CharAt(self, builder, firstElement, unitIndex) == CharAt(self, builder, lastElement, unitIndex)) {
    }
    return unitIndex;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder17countElementUnitsEiii_nid_postfix(const void* self, std::int32_t start, std::int32_t limit,
                                                                                        std::int32_t unitIndex) {
    const auto builder = Load<Builder>(self);
    std::int32_t length = 0;
    std::int32_t i = start;
    do {
        const char16_t unit = CharAt(self, builder, ElementAt(builder, i++), unitIndex);
        while (i < limit && unit == CharAt(self, builder, ElementAt(builder, i), unitIndex)) ++i;
        ++length;
    } while (i < limit);
    return length;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder23skipElementsBySomeUnitsEiii_nid_postfix(const void* self, std::int32_t i, std::int32_t unitIndex,
                                                                                              std::int32_t count) {
    const auto builder = Load<Builder>(self);
    do {
        const char16_t unit = CharAt(self, builder, ElementAt(builder, i++), unitIndex);
        while (unit == CharAt(self, builder, ElementAt(builder, i), unitIndex)) ++i;
    } while (--count > 0);
    return i;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder26indexOfElementWithNextUnitEiiDs_nid_postfix(const void* self, std::int32_t i, std::int32_t unitIndex,
                                                                                                  char16_t unit) {
    const auto builder = Load<Builder>(self);
    while (unit == CharAt(self, builder, ElementAt(builder, i), unitIndex)) ++i;
    return i;
}

std::int8_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder23matchNodesCanHaveValuesEv_nid_postfix(const void*) {
    return 1;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder31getMaxBranchLinearSubNodeLengthEv_nid_postfix(const void*) {
    return MaxBranchLinearSubNodeLength;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder17getMinLinearMatchEv_nid_postfix(const void*) {
    return MinLinearMatch;
}

std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder23getMaxLinearMatchLengthEv_nid_postfix(const void*) {
    return MaxLinearMatchLength;
}

void* APS5_VABI _ZNK6icu_6817UCharsTrieBuilder21createLinearMatchNodeEiiiPNS_17StringTrieBuilder4NodeE_nid_postfix(const void* self, std::int32_t i,
                                                                                                                  std::int32_t unitIndex, std::int32_t length,
                                                                                                                  void* nextNode) {
    const auto builder = Load<Builder>(self);
    void* memory = uprv_malloc_nid_postfix(sizeof(LinearMatchNode));
    if (!memory) return nullptr;
    const char16_t* units = ElementUnits(self, builder, ElementAt(builder, i)) + unitIndex;
    auto base = MakeValueNode(LinearMatchTable().slots,
                              Mix(Mix(0x333333u, static_cast<std::uint32_t>(length)), static_cast<std::uint32_t>(HashOf(nextNode))));
    base.node.hash = Mix(static_cast<std::uint32_t>(base.node.hash),
                         static_cast<std::uint32_t>(ustr_hashUCharsN_nid_postfix(reinterpret_cast<const std::uint16_t*>(units), length)));
    Store(memory, LinearMatchNode{base, length, nextNode, units});
    return memory;
}

std::int8_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder14ensureCapacityEi_nid_postfix(void* self, std::int32_t length) {
    Output output = LoadOutput(self);
    const bool ensured = EnsureCapacity(output, length);
    StoreOutput(self, output);
    return ensured;
}

std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder5writeEi_nid_postfix(void* self, std::int32_t unit) {
    Output output = LoadOutput(self);
    const std::int32_t newLength = output.length + 1;
    if (EnsureCapacity(output, newLength)) {
        output.length = newLength;
        Store(output.uchars + (output.capacity - output.length), static_cast<char16_t>(unit));
    }
    StoreOutput(self, output);
    return output.length;
}

std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder5writeEPKDsi_nid_postfix(void* self, const char16_t* units, std::int32_t length) {
    Output output = LoadOutput(self);
    const std::int32_t newLength = output.length + length;
    if (EnsureCapacity(output, newLength)) {
        output.length = newLength;
        u_memcpy_nid_postfix(output.uchars + (output.capacity - output.length), units, length);
    }
    StoreOutput(self, output);
    return output.length;
}

std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder17writeElementUnitsEiii_nid_postfix(void* self, std::int32_t i, std::int32_t unitIndex,
                                                                                       std::int32_t length) {
    const auto builder = Load<Builder>(self);
    return WriteUnitsTo(self, ElementUnits(self, builder, ElementAt(builder, i)) + unitIndex, length);
}

std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder18writeValueAndFinalEia_nid_postfix(void* self, std::int32_t i, std::int8_t isFinal) {
    if (0 <= i && i <= MaxOneUnitValue) return WriteUnit(self, i | (isFinal << 15));
    char16_t intUnits[3];
    std::int32_t length = 0;
    if (i < 0 || i > MaxTwoUnitValue) {
        intUnits[0] = static_cast<char16_t>(ThreeUnitValueLead);
        intUnits[1] = static_cast<char16_t>(static_cast<std::uint32_t>(i) >> 16);
        intUnits[2] = static_cast<char16_t>(i);
        length = 3;
    } else {
        intUnits[0] = static_cast<char16_t>(MinTwoUnitValueLead + (i >> 16));
        intUnits[1] = static_cast<char16_t>(i);
        length = 2;
    }
    intUnits[0] = static_cast<char16_t>(intUnits[0] | (isFinal << 15));
    return WriteUnitsTo(self, intUnits, length);
}

std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder17writeValueAndTypeEaii_nid_postfix(void* self, std::int8_t hasValue, std::int32_t value,
                                                                                       std::int32_t node) {
    if (!hasValue) return WriteUnit(self, node);
    char16_t intUnits[3];
    std::int32_t length = 0;
    if (value < 0 || value > MaxTwoUnitNodeValue) {
        intUnits[0] = static_cast<char16_t>(ThreeUnitNodeValueLead);
        intUnits[1] = static_cast<char16_t>(static_cast<std::uint32_t>(value) >> 16);
        intUnits[2] = static_cast<char16_t>(value);
        length = 3;
    } else if (value <= MaxOneUnitNodeValue) {
        intUnits[0] = static_cast<char16_t>((value + 1) << 6);
        length = 1;
    } else {
        intUnits[0] = static_cast<char16_t>(MinTwoUnitNodeValueLead + ((value >> 10) & 0x7fc0));
        intUnits[1] = static_cast<char16_t>(value);
        length = 2;
    }
    intUnits[0] = static_cast<char16_t>(intUnits[0] | static_cast<char16_t>(node));
    return WriteUnitsTo(self, intUnits, length);
}

std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder12writeDeltaToEi_nid_postfix(void* self, std::int32_t jumpTarget) {
    const std::int32_t i = LoadOutput(self).length - jumpTarget;
    if (i <= MaxOneUnitDelta) return WriteUnit(self, i);
    char16_t intUnits[3];
    std::int32_t length = 0;
    if (i <= MaxTwoUnitDelta) {
        intUnits[0] = static_cast<char16_t>(MinTwoUnitDeltaLead + (i >> 16));
        length = 1;
    } else {
        intUnits[0] = static_cast<char16_t>(ThreeUnitDeltaLead);
        intUnits[1] = static_cast<char16_t>(i >> 16);
        length = 2;
    }
    intUnits[length++] = static_cast<char16_t>(i);
    return WriteUnitsTo(self, intUnits, length);
}

}

namespace {

const Vtable<BuilderSlots>& BaseTable() {
    static const Vtable<BuilderSlots> table{0,
                                            nullptr,
                                            {At(&_ZN6icu_6817StringTrieBuilderD1Ev_nid_postfix), At(&_ZN6icu_6817StringTrieBuilderD0Ev_nid_postfix),
                                             At(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(),
                                             Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure()}};
    return table;
}

const Vtable<BuilderSlots>& BuilderTable() {
    static const Vtable<BuilderSlots> table{
        0,
        nullptr,
        {At(&_ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix), At(&_ZN6icu_6817UCharsTrieBuilderD0Ev_nid_postfix),
         At(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix), At(&_ZNK6icu_6817UCharsTrieBuilder22getElementStringLengthEi_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder14getElementUnitEii_nid_postfix), At(&_ZNK6icu_6817UCharsTrieBuilder15getElementValueEi_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder21getLimitOfLinearMatchEiii_nid_postfix), At(&_ZNK6icu_6817UCharsTrieBuilder17countElementUnitsEiii_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder23skipElementsBySomeUnitsEiii_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder26indexOfElementWithNextUnitEiiDs_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder23matchNodesCanHaveValuesEv_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder31getMaxBranchLinearSubNodeLengthEv_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder17getMinLinearMatchEv_nid_postfix), At(&_ZNK6icu_6817UCharsTrieBuilder23getMaxLinearMatchLengthEv_nid_postfix),
         At(&_ZNK6icu_6817UCharsTrieBuilder21createLinearMatchNodeEiiiPNS_17StringTrieBuilder4NodeE_nid_postfix),
         At(&_ZN6icu_6817UCharsTrieBuilder5writeEi_nid_postfix), At(&_ZN6icu_6817UCharsTrieBuilder17writeElementUnitsEiii_nid_postfix),
         At(&_ZN6icu_6817UCharsTrieBuilder18writeValueAndFinalEia_nid_postfix), At(&_ZN6icu_6817UCharsTrieBuilder17writeValueAndTypeEaii_nid_postfix),
         At(&_ZN6icu_6817UCharsTrieBuilder12writeDeltaToEi_nid_postfix)}};
    return table;
}

}
