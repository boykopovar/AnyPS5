#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/StringEnumerationObject.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::size_t ForwardSize = 8;
constexpr std::size_t BaseSize = 24;
constexpr std::size_t UCharsSize = 32;
constexpr std::size_t StringsSize = 96;
constexpr std::size_t TextOffset = 32;
constexpr std::size_t ForwardSlots = 8;
constexpr std::size_t IteratorSlots = 27;
constexpr std::size_t EqualsSlot = 3;
constexpr std::size_t CloneSlot = 8;
constexpr std::size_t FirstPostIncSlot = 10;
constexpr std::size_t First32PostIncSlot = 12;
constexpr std::size_t DynamicClassIdSlot = 2;
constexpr std::size_t GetTextSlot = 26;

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using Clone = void* (APS5_VABI*)(const void*);
using Equals = std::int8_t (APS5_VABI*)(const void*, const void*);
using ClassId = const void* (APS5_VABI*)(const void*);
using GetText = void (APS5_VABI*)(void*, void*);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "character iterator object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "character iterator object test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Rejects(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

int liveAllocations = 0;
bool failAllocations = false;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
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

struct alignas(8) Memory {
    unsigned char bytes[112];
    std::size_t size;

    explicit Memory(std::size_t objectSize) : size(objectSize) {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    const void* get() const {
        return bytes;
    }

    bool CanaryIntact() const {
        for (std::size_t i = size; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }

    std::int32_t Int(std::size_t offset) const {
        std::int32_t value = 0;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    void SetInt(std::size_t offset, std::int32_t value) {
        std::memcpy(bytes + offset, &value, sizeof(value));
    }

    const void* Pointer(std::size_t offset) const {
        const void* value = nullptr;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    void SetPointer(std::size_t offset, const void* value) {
        std::memcpy(bytes + offset, &value, sizeof(value));
    }
};

const Slot* Vtable(const void* object) {
    const Slot* table = nullptr;
    std::memcpy(&table, object, sizeof(table));
    return table;
}

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(Vtable(object)[index]));
}

void ExpectFields(const void* object, std::int32_t textLength, std::int32_t pos, std::int32_t begin, std::int32_t end, const char* what) {
    std::int32_t fields[4]{};
    std::memcpy(fields, static_cast<const unsigned char*>(object) + 8, sizeof(fields));
    if (fields[0] == textLength && fields[1] == pos && fields[2] == begin && fields[3] == end) return;
    std::fprintf(stderr, "character iterator object test failed: %s has textLength %d, pos %d, begin %d, end %d; expected %d, %d, %d, %d\n", what,
                 fields[0], fields[1], fields[2], fields[3], textLength, pos, begin, end);
    std::abort();
}

void ForwardBase() {
    Memory forward(ForwardSize);
    _ZN6icu_6824ForwardCharacterIteratorC2Ev_nid_postfix(forward.get());
    const Slot* table = Vtable(forward.get());
    Expect(table != nullptr && forward.CanaryIntact(), "ForwardCharacterIterator writes only its vtable pointer");
    for (std::size_t i = 3; i < ForwardSlots; ++i) Expect(table[i] == table[2], "the abstract ForwardCharacterIterator members share the pure virtual slot");
    Expect(table[0] != table[2] && table[1] != table[2] && table[0] != table[1], "ForwardCharacterIterator has its own destructors");

    Memory copy(ForwardSize);
    _ZN6icu_6824ForwardCharacterIteratorC2ERKS0__nid_postfix(copy.get(), forward.get());
    Expect(Vtable(copy.get()) == table && copy.CanaryIntact(), "the ForwardCharacterIterator copy constructor installs the same vtable");

    SlotAt<Destructor>(forward.get(), 0)(forward.get());
    _ZN6icu_6824ForwardCharacterIteratorD1Ev_nid_postfix(forward.get());
    _ZN6icu_6824ForwardCharacterIteratorD2Ev_nid_postfix(forward.get());
    Expect(Vtable(forward.get()) == table, "the ForwardCharacterIterator destructors leave the object alone");

    void* heap = uprv_malloc_nid_postfix(ForwardSize);
    Expect(heap != nullptr, "uprv_malloc");
    _ZN6icu_6824ForwardCharacterIteratorC2Ev_nid_postfix(heap);
    SlotAt<Destructor>(heap, 1)(heap);
    ExpectInt(liveAllocations, 0, "the ForwardCharacterIterator deleting destructor frees through uprv_free");

    Expect(Rejects([] { _ZN6icu_6824ForwardCharacterIteratorC2Ev_nid_postfix(nullptr); }), "a null ForwardCharacterIterator is rejected");
}

void CharacterIteratorBase() {
    Memory forward(ForwardSize);
    _ZN6icu_6824ForwardCharacterIteratorC2Ev_nid_postfix(forward.get());
    const Slot pure = Vtable(forward.get())[2];

    Memory base(BaseSize);
    _ZN6icu_6817CharacterIteratorC2Ev_nid_postfix(base.get());
    ExpectFields(base.get(), 0, 0, 0, 0, "CharacterIterator()");
    Expect(base.CanaryIntact(), "CharacterIterator writes 24 bytes");
    const Slot* table = Vtable(base.get());
    Expect(table != Vtable(forward.get()), "CharacterIterator has its own vtable");
    Expect(table[0] != pure && table[1] != pure && table[0] != table[1], "CharacterIterator has its own destructors");
    for (std::size_t i = 2; i < IteratorSlots; ++i) {
        if (i == FirstPostIncSlot || i == First32PostIncSlot)
            Expect(table[i] != pure, "firstPostInc and first32PostInc have CharacterIterator bodies");
        else
            Expect(table[i] == pure, "the other CharacterIterator members are pure virtual");
    }
    Expect(table[FirstPostIncSlot] != table[First32PostIncSlot], "firstPostInc and first32PostInc are different members");

    _ZN6icu_6817CharacterIteratorC2Ei_nid_postfix(base.get(), 7);
    ExpectFields(base.get(), 7, 0, 0, 7, "CharacterIterator(7)");
    _ZN6icu_6817CharacterIteratorC2Ei_nid_postfix(base.get(), -3);
    ExpectFields(base.get(), 0, 0, 0, 0, "CharacterIterator(-3)");

    _ZN6icu_6817CharacterIteratorC2Eii_nid_postfix(base.get(), 10, 4);
    ExpectFields(base.get(), 10, 4, 0, 10, "CharacterIterator(10, 4)");
    _ZN6icu_6817CharacterIteratorC2Eii_nid_postfix(base.get(), 10, -2);
    ExpectFields(base.get(), 10, 0, 0, 10, "CharacterIterator(10, -2)");
    _ZN6icu_6817CharacterIteratorC2Eii_nid_postfix(base.get(), 10, 12);
    ExpectFields(base.get(), 10, 10, 0, 10, "CharacterIterator(10, 12)");
    _ZN6icu_6817CharacterIteratorC2Eii_nid_postfix(base.get(), -1, 5);
    ExpectFields(base.get(), 0, 0, 0, 0, "CharacterIterator(-1, 5)");

    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(base.get(), 10, 2, 8, 5);
    ExpectFields(base.get(), 10, 5, 2, 8, "CharacterIterator(10, 2, 8, 5)");
    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(base.get(), 10, -1, 20, 30);
    ExpectFields(base.get(), 10, 10, 0, 10, "CharacterIterator(10, -1, 20, 30)");
    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(base.get(), 10, 6, 3, 1);
    ExpectFields(base.get(), 10, 6, 6, 6, "CharacterIterator(10, 6, 3, 1)");
    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(base.get(), 10, 12, 15, 0);
    ExpectFields(base.get(), 10, 10, 10, 10, "CharacterIterator(10, 12, 15, 0)");
    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(base.get(), -4, 1, 2, 3);
    ExpectFields(base.get(), 0, 0, 0, 0, "CharacterIterator(-4, 1, 2, 3)");
    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(base.get(), 9, 3, 7, -5);
    ExpectFields(base.get(), 9, 3, 3, 7, "CharacterIterator(9, 3, 7, -5)");
    Expect(Vtable(base.get()) == table && base.CanaryIntact(), "every CharacterIterator constructor installs the same vtable");

    Memory copy(BaseSize);
    _ZN6icu_6817CharacterIteratorC2ERKS0__nid_postfix(copy.get(), base.get());
    ExpectFields(copy.get(), 9, 3, 3, 7, "CharacterIterator(const CharacterIterator&)");
    Expect(Vtable(copy.get()) == table && copy.CanaryIntact(), "the CharacterIterator copy constructor installs its vtable");

    _ZN6icu_6817CharacterIteratorD1Ev_nid_postfix(copy.get());
    _ZN6icu_6817CharacterIteratorD2Ev_nid_postfix(copy.get());
    SlotAt<Destructor>(copy.get(), 0)(copy.get());
    ExpectFields(copy.get(), 9, 3, 3, 7, "a destroyed CharacterIterator");

    void* heap = uprv_malloc_nid_postfix(BaseSize);
    Expect(heap != nullptr, "uprv_malloc");
    _ZN6icu_6817CharacterIteratorC2Ei_nid_postfix(heap, 3);
    SlotAt<Destructor>(heap, 1)(heap);
    ExpectInt(liveAllocations, 0, "the CharacterIterator deleting destructor frees through uprv_free");

    Expect(Rejects([] { _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(nullptr, 1, 0, 1, 0); }), "a null CharacterIterator is rejected");
    Expect(Rejects([&] { _ZN6icu_6817CharacterIteratorC2ERKS0__nid_postfix(copy.get(), nullptr); }), "a null CharacterIterator source is rejected");
}

const char16_t* TextOf(const void* object) {
    const char16_t* text = nullptr;
    std::memcpy(&text, static_cast<const unsigned char*>(object) + 24, sizeof(text));
    return text;
}

void UCharIterators() {
    static const char16_t text[] = u"ab\U0001F600cd";
    const Icu::ConstChar16Ptr pointer{text};
    const Icu::ConstChar16Ptr null{nullptr};

    Memory base(BaseSize);
    _ZN6icu_6817CharacterIteratorC2Ev_nid_postfix(base.get());
    Memory forward(ForwardSize);
    _ZN6icu_6824ForwardCharacterIteratorC2Ev_nid_postfix(forward.get());
    const Slot pure = Vtable(forward.get())[2];

    Memory iterator(UCharsSize);
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(iterator.get(), &pointer, 6);
    ExpectFields(iterator.get(), 6, 0, 0, 6, "UCharCharacterIterator(text, 6)");
    Expect(TextOf(iterator.get()) == text && iterator.CanaryIntact(), "UCharCharacterIterator keeps the text pointer and writes 32 bytes");
    const Slot* table = Vtable(iterator.get());
    Expect(table != Vtable(base.get()) && table != Vtable(forward.get()), "UCharCharacterIterator has its own vtable");
    for (std::size_t i = 0; i < IteratorSlots; ++i) Expect(table[i] != pure && table[i] != nullptr, "UCharCharacterIterator overrides every member");
    for (std::size_t i = 0; i < IteratorSlots; ++i)
        for (std::size_t j = i + 1; j < IteratorSlots; ++j) Expect(table[i] != table[j], "every UCharCharacterIterator slot is a different member");

    Memory other(UCharsSize);
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEi_nid_postfix(other.get(), &pointer, -1);
    ExpectFields(other.get(), 6, 0, 0, 6, "UCharCharacterIterator(text, -1) measures the text");
    Expect(Vtable(other.get()) == table, "the base constructor installs the same vtable");
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(other.get(), &null, 5);
    ExpectFields(other.get(), 0, 0, 0, 0, "UCharCharacterIterator(nullptr, 5)");
    Expect(TextOf(other.get()) == nullptr, "a null text stays null");

    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEii_nid_postfix(other.get(), &pointer, 6, 4);
    ExpectFields(other.get(), 6, 4, 0, 6, "UCharCharacterIterator(text, 6, 4)");
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEii_nid_postfix(other.get(), &pointer, 6, 9);
    ExpectFields(other.get(), 6, 6, 0, 6, "UCharCharacterIterator(text, 6, 9)");
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEii_nid_postfix(other.get(), &pointer, -1, -2);
    ExpectFields(other.get(), 6, 0, 0, 6, "UCharCharacterIterator(text, -1, -2)");
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEii_nid_postfix(other.get(), &null, -1, 3);
    ExpectFields(other.get(), 0, 0, 0, 0, "UCharCharacterIterator(nullptr, -1, 3)");

    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(other.get(), &pointer, 6, 1, 5, 3);
    ExpectFields(other.get(), 6, 3, 1, 5, "UCharCharacterIterator(text, 6, 1, 5, 3)");
    _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEiiii_nid_postfix(other.get(), &pointer, -1, 4, 2, 0);
    ExpectFields(other.get(), 6, 4, 4, 4, "UCharCharacterIterator(text, -1, 4, 2, 0)");
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(other.get(), &null, 9, 1, 2, 1);
    ExpectFields(other.get(), 0, 0, 0, 0, "UCharCharacterIterator(nullptr, 9, 1, 2, 1)");
    Expect(Vtable(other.get()) == table && other.CanaryIntact(), "every text constructor installs the same vtable");

    _ZN6icu_6822UCharCharacterIteratorC1Ev_nid_postfix(other.get());
    ExpectFields(other.get(), 0, 0, 0, 0, "UCharCharacterIterator()");
    _ZN6icu_6822UCharCharacterIteratorC2Ev_nid_postfix(other.get());
    ExpectFields(other.get(), 0, 0, 0, 0, "UCharCharacterIterator() base constructor");
    Expect(TextOf(other.get()) == nullptr && Vtable(other.get()) == table, "the default constructor leaves no text");

    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(iterator.get(), &pointer, 6, 1, 5, 2);
    Memory copy(UCharsSize);
    _ZN6icu_6822UCharCharacterIteratorC1ERKS0__nid_postfix(copy.get(), iterator.get());
    ExpectFields(copy.get(), 6, 2, 1, 5, "UCharCharacterIterator(const UCharCharacterIterator&)");
    Expect(TextOf(copy.get()) == text && Vtable(copy.get()) == table && copy.CanaryIntact(), "the copy shares the text");
    Memory baseCopy(UCharsSize);
    _ZN6icu_6822UCharCharacterIteratorC2ERKS0__nid_postfix(baseCopy.get(), iterator.get());
    ExpectFields(baseCopy.get(), 6, 2, 1, 5, "the copy base constructor");

    const auto equals = SlotAt<Equals>(iterator.get(), EqualsSlot);
    Expect(equals(iterator.get(), iterator.get()) == 1, "an iterator equals itself");
    Expect(equals(iterator.get(), copy.get()) == 1 && equals(copy.get(), iterator.get()) == 1, "an iterator equals its copy");
    copy.SetInt(12, 3);
    Expect(equals(iterator.get(), copy.get()) == 0, "a different position is unequal");
    copy.SetInt(12, 2);
    copy.SetInt(20, 6);
    Expect(equals(iterator.get(), copy.get()) == 0, "a different end is unequal");
    copy.SetInt(20, 5);
    copy.SetInt(8, 7);
    Expect(equals(iterator.get(), copy.get()) == 0, "a different length is unequal");
    copy.SetInt(8, 6);
    copy.SetInt(16, 0);
    Expect(equals(iterator.get(), copy.get()) == 0, "a different begin is unequal");
    copy.SetInt(16, 1);
    static const char16_t sameText[] = u"ab\U0001F600cd";
    copy.SetPointer(24, sameText);
    Expect(equals(iterator.get(), copy.get()) == 0, "equal text at another address is unequal");
    copy.SetPointer(24, text);
    Expect(equals(iterator.get(), copy.get()) == 1, "restored fields are equal again");

    Memory baseObject(UCharsSize);
    _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(baseObject.get(), 6, 1, 5, 2);
    baseObject.SetPointer(24, text);
    Expect(equals(iterator.get(), baseObject.get()) == 0, "an object of another class is unequal");
    Expect(equals(iterator.get(), forward.get()) == 0, "a ForwardCharacterIterator is unequal");

    std::array<Slot, IteratorSlots + 2> copiedTable{};
    std::memcpy(copiedTable.data(), table - 2, sizeof(copiedTable));
    copy.SetPointer(0, copiedTable.data() + 2);
    Expect(equals(iterator.get(), copy.get()) == 0, "a vtable without RTTI at another address is another class");

    static const char typeA = 0;
    static const char typeB = 0;
    std::array<Slot, IteratorSlots + 2> first = copiedTable;
    std::array<Slot, IteratorSlots + 2> second = copiedTable;
    std::array<Slot, IteratorSlots + 2> third = copiedTable;
    first[1] = &typeA;
    second[1] = &typeA;
    third[1] = &typeB;
    Memory left(UCharsSize);
    Memory right(UCharsSize);
    std::memcpy(left.get(), iterator.get(), UCharsSize);
    std::memcpy(right.get(), iterator.get(), UCharsSize);
    left.SetPointer(0, first.data() + 2);
    right.SetPointer(0, second.data() + 2);
    Expect(_ZNK6icu_6822UCharCharacterIteratoreqERKNS_24ForwardCharacterIteratorE_nid_postfix(left.get(), right.get()) == 1,
           "vtables with the same type_info are the same class");
    right.SetPointer(0, third.data() + 2);
    Expect(_ZNK6icu_6822UCharCharacterIteratoreqERKNS_24ForwardCharacterIteratorE_nid_postfix(left.get(), right.get()) == 0,
           "vtables with different type_info are different classes");
    Expect(Rejects([&] { equals(iterator.get(), nullptr); }), "a null comparand is rejected");

    void* clone = SlotAt<Clone>(iterator.get(), CloneSlot)(iterator.get());
    Expect(clone != nullptr && clone != iterator.get(), "clone returns a new object");
    ExpectInt(liveAllocations, 1, "clone allocates through uprv_malloc");
    ExpectFields(clone, 6, 2, 1, 5, "the clone");
    Expect(TextOf(clone) == text && Vtable(clone) == table, "the clone is a UCharCharacterIterator over the same text");
    Expect(equals(iterator.get(), clone) == 1 && SlotAt<Equals>(clone, EqualsSlot)(clone, iterator.get()) == 1, "the clone equals its source");
    SlotAt<Destructor>(clone, 1)(clone);
    ExpectInt(liveAllocations, 0, "the deleting destructor frees the clone");

    void* baseClone = _ZNK6icu_6822UCharCharacterIterator5cloneEv_nid_postfix(baseObject.get());
    Expect(baseClone != nullptr && Vtable(baseClone) == table, "clone on another class builds a UCharCharacterIterator");
    ExpectFields(baseClone, 6, 2, 1, 5, "the clone of another class");
    _ZN6icu_6822UCharCharacterIteratorD0Ev_nid_postfix(baseClone);
    ExpectInt(liveAllocations, 0, "the deleting destructor frees it");

    failAllocations = true;
    Expect(_ZNK6icu_6822UCharCharacterIterator5cloneEv_nid_postfix(iterator.get()) == nullptr, "clone returns null when uprv_malloc fails");
    failAllocations = false;

    SlotAt<Destructor>(iterator.get(), 0)(iterator.get());
    _ZN6icu_6822UCharCharacterIteratorD1Ev_nid_postfix(iterator.get());
    _ZN6icu_6822UCharCharacterIteratorD2Ev_nid_postfix(iterator.get());
    ExpectFields(iterator.get(), 6, 2, 1, 5, "a destroyed UCharCharacterIterator");
    Expect(TextOf(iterator.get()) == text && Vtable(iterator.get()) == table, "the destructors leave the object alone");

    Expect(Rejects([&] { _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(nullptr, &pointer, 6); }),
           "a null UCharCharacterIterator is rejected");
    Expect(Rejects([&] { _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(other.get(), nullptr, 6); }),
           "a null ConstChar16Ptr argument is rejected");
    Expect(Rejects([&] { _ZNK6icu_6822UCharCharacterIterator5cloneEv_nid_postfix(nullptr); }), "clone of a null iterator is rejected");
}

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t ShortString = 2;
constexpr std::int16_t LongString = 4;
constexpr std::int16_t ReadonlyAlias = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);

const char guestVtable[16] = {};

struct alignas(8) Text {
    unsigned char bytes[64];

    Text() {
        std::memset(bytes, 0x5a, sizeof(bytes));
        SetPointer(0, guestVtable);
    }

    template <typename TValue>
    TValue Get(std::size_t offset) const {
        TValue value{};
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    template <typename TValue>
    void Set(std::size_t offset, TValue value) {
        std::memcpy(bytes + offset, &value, sizeof(value));
    }

    void SetPointer(std::size_t offset, const void* value) {
        Set(offset, value);
    }

    std::int16_t Flags() const {
        return Get<std::int16_t>(8);
    }

    std::int32_t Length() const {
        return Flags() >= 0 ? Flags() >> 5 : Get<std::int32_t>(12);
    }

    const char16_t* Array() const {
        return Get<const char16_t*>(24);
    }

    std::int32_t Capacity() const {
        return Get<std::int32_t>(16);
    }
};

void Short(Text& text, const char16_t* units, std::int32_t length) {
    text.Set<std::int16_t>(8, static_cast<std::int16_t>((length << 5) | ShortString));
    std::memcpy(text.bytes + 10, units, static_cast<std::size_t>(length) * sizeof(char16_t));
}

void Aliased(Text& text, std::int16_t storage, const char16_t* units, std::int32_t length, std::int32_t capacity) {
    if (length <= 0x3ff) {
        text.Set<std::int16_t>(8, static_cast<std::int16_t>((length << 5) | storage));
    } else {
        text.Set<std::int16_t>(8, static_cast<std::int16_t>(LengthIsLarge | storage));
        text.Set<std::int32_t>(12, length);
    }
    text.SetPointer(24, units);
    text.Set<std::int32_t>(16, capacity);
}

char16_t* SharedArray(const char16_t* units, std::int32_t length) {
    auto* block = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t) + (static_cast<std::size_t>(length) + 1) * sizeof(char16_t)));
    Expect(block != nullptr, "uprv_malloc for a shared array");
    *block = 1;
    std::memcpy(block + 1, units, static_cast<std::size_t>(length) * sizeof(char16_t));
    return reinterpret_cast<char16_t*>(block + 1);
}

std::int32_t References(const char16_t* array) {
    std::int32_t count = 0;
    std::memcpy(&count, reinterpret_cast<const unsigned char*>(array) - sizeof(count), sizeof(count));
    return count;
}

void Unshare(char16_t* array) {
    std::int32_t* count = reinterpret_cast<std::int32_t*>(array) - 1;
    Expect(*count == 1, "the test's shared array holds one reference");
    uprv_free_nid_postfix(count);
}

Text Member(const Memory& object) {
    Text text;
    std::memcpy(text.bytes, object.bytes + TextOffset, sizeof(text.bytes));
    return text;
}

const char16_t* StackOf(const void* object) {
    return reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(object) + 10);
}

bool SameUnits(const char16_t* first, const char16_t* second, std::int32_t length) {
    return length == 0 || std::memcmp(first, second, static_cast<std::size_t>(length) * sizeof(char16_t)) == 0;
}

void StringIterators() {
    static const char16_t units[] = u"ab😀cd";
    static const char16_t longUnits[] = u"0123456789abcdefghijklmnopqrstuvwxyz";
    constexpr std::int32_t longLength = 36;
    const void* stringTable = Icu::UnicodeStringVtable_nid_no_patch();

    Memory uchars(UCharsSize);
    const Icu::ConstChar16Ptr pointer{units};
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(uchars.get(), &pointer, 6);
    const Slot* ucharsTable = Vtable(uchars.get());

    Text shortText;
    Short(shortText, units, 6);
    Memory iterator(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(iterator.get(), shortText.bytes);
    ExpectFields(iterator.get(), 6, 0, 0, 6, "StringCharacterIterator(short text)");
    Expect(iterator.CanaryIntact(), "StringCharacterIterator writes 96 bytes");
    const Slot* table = Vtable(iterator.get());
    Expect(table != ucharsTable, "StringCharacterIterator has its own vtable");
    for (std::size_t i = 0; i < IteratorSlots; ++i) {
        const bool own = i == 0 || i == 1 || i == DynamicClassIdSlot || i == EqualsSlot || i == CloneSlot || i == GetTextSlot;
        if (own)
            Expect(table[i] != ucharsTable[i] && table[i] != nullptr, "StringCharacterIterator overrides its six members");
        else
            Expect(table[i] == ucharsTable[i], "the other StringCharacterIterator members are UCharCharacterIterator's");
    }
    Text member = Member(iterator);
    Expect(member.Get<const void*>(0) == stringTable, "the text member has the UnicodeString vtable");
    ExpectInt(member.Flags(), (6 << 5) | ShortString, "a short text is copied into the member's stack buffer");
    Expect(SameUnits(StackOf(iterator.bytes + TextOffset), units, 6), "the member holds the units");
    Expect(TextOf(iterator.get()) == StackOf(iterator.bytes + TextOffset), "the iterator reads the member's own stack buffer");
    Expect(SlotAt<ClassId>(iterator.get(), DynamicClassIdSlot)(iterator.get()) == _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix(),
           "getDynamicClassID returns the class ID");

    char16_t* shared = SharedArray(longUnits, longLength);
    Text sharedText;
    Aliased(sharedText, LongString, shared, longLength, longLength + 1);
    Memory sharing(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEi_nid_postfix(sharing.get(), sharedText.bytes, 40);
    ExpectFields(sharing.get(), longLength, longLength, 0, longLength, "StringCharacterIterator(shared text, 40)");
    member = Member(sharing);
    ExpectInt(References(shared), 2, "a reference-counted text is shared");
    Expect(member.Array() == shared && TextOf(sharing.get()) == shared && member.Capacity() == longLength + 1, "the member shares the array");
    ExpectInt(member.Flags(), (longLength << 5) | LongString, "the member keeps the source's flags");
    ExpectInt(liveAllocations, 1, "sharing allocates nothing");

    static char16_t big[1100];
    for (std::size_t i = 0; i < 1100; ++i) big[i] = static_cast<char16_t>(u'A' + i % 26);
    char16_t* bigShared = SharedArray(big, 1100);
    Text bigText;
    Aliased(bigText, LongString, bigShared, 1100, 1101);
    Memory bigIterator(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(bigIterator.get(), bigText.bytes, 10, 2000, 5);
    ExpectFields(bigIterator.get(), 1100, 10, 10, 1100, "StringCharacterIterator(long text, 10, 2000, 5)");
    member = Member(bigIterator);
    Expect(member.Flags() == (LengthIsLarge | LongString) && member.Get<std::int32_t>(12) == 1100 && member.Array() == bigShared, "a long length is copied");
    ExpectInt(References(bigShared), 2, "the long text is shared");

    Text readonly;
    Aliased(readonly, ReadonlyAlias, longUnits, longLength, longLength);
    Memory copied(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(copied.get(), readonly.bytes, 3, 9, 4);
    ExpectFields(copied.get(), longLength, 4, 3, 9, "StringCharacterIterator(read-only alias, 3, 9, 4)");
    member = Member(copied);
    ExpectInt(liveAllocations, 3, "a read-only alias is copied into a new buffer");
    Expect(member.Array() != longUnits && TextOf(copied.get()) == member.Array() && SameUnits(member.Array(), longUnits, longLength),
           "the copy holds the units in its own buffer");
    ExpectInt(member.Flags(), (longLength << 5) | LongString, "the copy is reference counted");
    ExpectInt(member.Capacity(), 38, "the copy has allocate's capacity");
    ExpectInt(References(member.Array()), 1, "the copy has one reference");

    Text writable;
    static char16_t writableUnits[] = u"xyz";
    Aliased(writable, 0, writableUnits, 3, 3);
    Memory small(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringE_nid_postfix(small.get(), writable.bytes);
    member = Member(small);
    ExpectInt(member.Flags(), (3 << 5) | ShortString, "a short writable alias is copied into the stack buffer");
    Expect(SameUnits(StackOf(small.bytes + TextOffset), writableUnits, 3) && TextOf(small.get()) == StackOf(small.bytes + TextOffset),
           "the stack copy holds the units");
    ExpectInt(liveAllocations, 3, "a short copy allocates nothing");

    Text bogus;
    bogus.Set<std::int16_t>(8, IsBogus);
    Memory broken(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEi_nid_postfix(broken.get(), bogus.bytes, 2);
    ExpectFields(broken.get(), 0, 0, 0, 0, "StringCharacterIterator(bogus text, 2)");
    member = Member(broken);
    Expect(member.Flags() == IsBogus && member.Array() == nullptr && member.Capacity() == 0 && TextOf(broken.get()) == nullptr,
           "a bogus text gives a bogus member and no buffer");

    Text open;
    Aliased(open, static_cast<std::int16_t>(OpenGetBuffer | LongString), shared, 0, longLength + 1);
    Memory empty(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(empty.get(), open.bytes);
    ExpectFields(empty.get(), 0, 0, 0, 0, "StringCharacterIterator(text with an open buffer)");
    ExpectInt(Member(empty).Flags(), ShortString, "an open buffer copies as an empty string");
    Expect(TextOf(empty.get()) == StackOf(empty.bytes + TextOffset), "an empty member still has its stack buffer");
    ExpectInt(References(shared), 2, "an open buffer is not shared");

    failAllocations = true;
    Memory failed(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(failed.get(), readonly.bytes);
    failAllocations = false;
    ExpectFields(failed.get(), longLength, 0, 0, longLength, "a copy that cannot allocate keeps the source length");
    Expect(Member(failed).Flags() == IsBogus && TextOf(failed.get()) == nullptr, "a copy that cannot allocate is bogus");

    Memory defaulted(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(defaulted.get());
    ExpectFields(defaulted.get(), 0, 0, 0, 0, "StringCharacterIterator()");
    Expect(Vtable(defaulted.get()) == table && TextOf(defaulted.get()) == nullptr && Member(defaulted).Flags() == ShortString &&
               Member(defaulted).Get<const void*>(0) == stringTable && defaulted.CanaryIntact(),
           "the default constructor leaves an empty member and no text pointer");
    _ZN6icu_6823StringCharacterIteratorC2Ev_nid_postfix(defaulted.get());
    Expect(Vtable(defaulted.get()) == table, "the default base constructor installs the same vtable");

    Memory copy(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKS0__nid_postfix(copy.get(), sharing.get());
    ExpectFields(copy.get(), longLength, longLength, 0, longLength, "StringCharacterIterator(const StringCharacterIterator&)");
    Expect(Member(copy).Array() == shared && TextOf(copy.get()) == shared && Vtable(copy.get()) == table, "the copy shares the member's array");
    ExpectInt(References(shared), 3, "the copy takes a reference");
    Memory stackCopy(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC2ERKS0__nid_postfix(stackCopy.get(), iterator.get());
    Expect(TextOf(stackCopy.get()) == StackOf(stackCopy.bytes + TextOffset) && SameUnits(TextOf(stackCopy.get()), units, 6),
           "a copied stack text points at the copy's own buffer");

    const auto equals = SlotAt<Equals>(iterator.get(), EqualsSlot);
    Expect(equals(iterator.get(), iterator.get()) == 1, "an iterator equals itself");
    Expect(equals(iterator.get(), stackCopy.get()) == 1, "an iterator equals its copy");
    Text sameUnits;
    Aliased(sameUnits, ReadonlyAlias, units, 6, 6);
    Memory aliasIterator(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(aliasIterator.get(), sameUnits.bytes);
    Expect(equals(iterator.get(), aliasIterator.get()) == 1, "equal text in another buffer is equal");
    stackCopy.SetInt(8, 99);
    Expect(equals(iterator.get(), stackCopy.get()) == 1, "textLength is not compared");
    stackCopy.SetInt(8, 6);
    stackCopy.SetInt(12, 1);
    Expect(equals(iterator.get(), stackCopy.get()) == 0, "a different position is unequal");
    stackCopy.SetInt(12, 0);
    stackCopy.SetInt(16, 1);
    Expect(equals(iterator.get(), stackCopy.get()) == 0, "a different begin is unequal");
    stackCopy.SetInt(16, 0);
    stackCopy.SetInt(20, 5);
    Expect(equals(iterator.get(), stackCopy.get()) == 0, "a different end is unequal");
    stackCopy.SetInt(20, 6);
    stackCopy.bytes[TextOffset + 12] = 'z';
    Expect(equals(iterator.get(), stackCopy.get()) == 0, "different units are unequal");
    stackCopy.bytes[TextOffset + 12] = 'b';
    Expect(equals(iterator.get(), stackCopy.get()) == 1, "restored units are equal again");
    Memory brokenToo(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEi_nid_postfix(brokenToo.get(), bogus.bytes, 0);
    Expect(equals(broken.get(), brokenToo.get()) == 1 && equals(broken.get(), empty.get()) == 0 && equals(empty.get(), broken.get()) == 0,
           "bogus texts equal only bogus texts");
    Memory ucharsCopy(StringsSize);
    std::memcpy(ucharsCopy.get(), iterator.get(), StringsSize);
    ucharsCopy.SetPointer(0, ucharsTable);
    Expect(equals(iterator.get(), ucharsCopy.get()) == 0 && equals(iterator.get(), uchars.get()) == 0, "a UCharCharacterIterator is another class");
    Expect(Rejects([&] { equals(iterator.get(), nullptr); }), "a null comparand is rejected");

    const auto liveBeforeClone = liveAllocations;
    void* clone = SlotAt<Clone>(copied.get(), CloneSlot)(copied.get());
    Expect(clone != nullptr && Vtable(clone) == table, "clone returns a StringCharacterIterator");
    ExpectFields(clone, longLength, 4, 3, 9, "the clone");
    Expect(TextOf(clone) == Member(copied).Array() && References(TextOf(clone)) == 2, "the clone shares the reference-counted member");
    ExpectInt(liveAllocations, liveBeforeClone + 1, "clone allocates the object through uprv_malloc");
    Expect(equals(copied.get(), clone) == 1, "the clone equals its source");
    SlotAt<Destructor>(clone, 1)(clone);
    ExpectInt(liveAllocations, liveBeforeClone, "the deleting destructor frees the clone");
    ExpectInt(References(Member(copied).Array()), 1, "the deleting destructor releases the member");
    failAllocations = true;
    Expect(_ZNK6icu_6823StringCharacterIterator5cloneEv_nid_postfix(copied.get()) == nullptr, "clone returns null when uprv_malloc fails");
    failAllocations = false;

    Memory assigned(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(assigned.get(), readonly.bytes, 1, 2, 2);
    const char16_t* ownArray = Member(assigned).Array();
    const auto liveBeforeAssign = liveAllocations;
    Expect(_ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(assigned.get(), sharing.get()) == assigned.get(), "operator= returns the object");
    ExpectInt(liveAllocations, liveBeforeAssign - 1, "operator= releases the old buffer");
    ExpectFields(assigned.get(), longLength, longLength, 0, longLength, "the assigned iterator");
    Expect(Member(assigned).Array() == shared && TextOf(assigned.get()) == shared && References(shared) == 4 && Member(assigned).Array() != ownArray,
           "operator= shares the source's text");
    Expect(_ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(assigned.get(), assigned.get()) == assigned.get(), "self-assignment");
    ExpectInt(References(shared), 4, "self-assignment takes no reference");
    _ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(assigned.get(), iterator.get());
    Expect(TextOf(assigned.get()) == StackOf(assigned.bytes + TextOffset) && References(shared) == 3, "assigning a stack text drops the shared one");
    ExpectFields(assigned.get(), 6, 0, 0, 6, "the reassigned iterator");

    _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(iterator.get(), bigText.bytes);
    ExpectFields(iterator.get(), 1100, 0, 0, 1100, "setText");
    Expect(TextOf(iterator.get()) == bigShared && References(bigShared) == 3, "setText shares the new text");
    iterator.SetInt(12, 7);
    _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(iterator.get(), iterator.bytes + TextOffset);
    ExpectFields(iterator.get(), 1100, 0, 0, 1100, "setText with the iterator's own text");
    ExpectInt(References(bigShared), 3, "setText with its own text takes no reference");
    _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(iterator.get(), bogus.bytes);
    ExpectFields(iterator.get(), 0, 0, 0, 0, "setText with a bogus text");
    Expect(TextOf(iterator.get()) == nullptr && References(bigShared) == 2, "setText releases the old text");
    _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(iterator.get(), shortText.bytes);
    ExpectFields(iterator.get(), 6, 0, 0, 6, "setText with a short text");

    Text result;
    char16_t* resultArray = SharedArray(units, 6);
    Aliased(result, LongString, resultArray, 6, 7);
    const auto liveBeforeGetText = liveAllocations;
    SlotAt<GetText>(sharing.get(), GetTextSlot)(sharing.get(), result.bytes);
    ExpectInt(liveAllocations, liveBeforeGetText - 1, "getText releases the result's old buffer");
    Expect(result.Array() == shared && References(shared) == 4 && result.Length() == longLength && result.Get<const void*>(0) == guestVtable,
           "getText shares the text and keeps the result's vtable");
    _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(sharing.get(), sharing.bytes + TextOffset);
    ExpectInt(References(shared), 4, "getText into the iterator's own text does nothing");
    _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(broken.get(), result.bytes);
    Expect(result.Flags() == IsBogus && result.Array() == nullptr && References(shared) == 3, "getText of a bogus text makes the result bogus");

    Text fromUChars;
    _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), fromUChars.bytes);
    Expect(fromUChars.Flags() == ((6 << 5) | ShortString) && SameUnits(StackOf(fromUChars.bytes), units, 6) && fromUChars.Get<const void*>(0) == guestVtable,
           "UCharCharacterIterator::getText copies a short text into the stack buffer");
    const Icu::ConstChar16Ptr longPointer{longUnits};
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(uchars.get(), &longPointer, longLength, 2, 5, 3);
    const auto liveBeforeLong = liveAllocations;
    SlotAt<GetText>(uchars.get(), GetTextSlot)(uchars.get(), fromUChars.bytes);
    ExpectInt(liveAllocations, liveBeforeLong + 1, "a long text is copied into a new buffer");
    Expect(fromUChars.Flags() == ((longLength << 5) | LongString) && fromUChars.Array() != longUnits && SameUnits(fromUChars.Array(), longUnits, longLength),
           "the whole text is copied, not only the range");
    ExpectInt(fromUChars.Capacity(), 174, "the buffer has the grown capacity of doAppend");
    ExpectInt(References(fromUChars.Array()), 1, "the new buffer has one reference");
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(uchars.get(), &pointer, 6);
    _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), fromUChars.bytes);
    ExpectInt(liveAllocations, liveBeforeLong, "getText releases the old buffer");
    Expect(fromUChars.Flags() == ((6 << 5) | ShortString) && SameUnits(StackOf(fromUChars.bytes), units, 6), "the short text replaces it");
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(uchars.get(), &longPointer, longLength);
    failAllocations = true;
    _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), fromUChars.bytes);
    failAllocations = false;
    Expect(fromUChars.Flags() == IsBogus && fromUChars.Array() == nullptr && fromUChars.Capacity() == 0, "a text that cannot be allocated is bogus");
    _ZN6icu_6822UCharCharacterIteratorC1Ev_nid_postfix(uchars.get());
    _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), fromUChars.bytes);
    ExpectInt(fromUChars.Flags(), ShortString, "getText without a text gives an empty string");

    const auto liveBeforeDestroy = liveAllocations;
    SlotAt<Destructor>(sharing.get(), 0)(sharing.get());
    _ZN6icu_6823StringCharacterIteratorD2Ev_nid_postfix(copy.get());
    ExpectInt(References(shared), 1, "the destructors release their references");
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(copied.get());
    ExpectInt(liveAllocations, liveBeforeDestroy - 1, "the last reference frees the copied buffer");
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(bigIterator.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(iterator.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(small.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(broken.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(empty.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(defaulted.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(stackCopy.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(aliasIterator.get());
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(assigned.get());
    ExpectInt(References(bigShared), 1, "every reference to the long text is released");
    Unshare(shared);
    Unshare(bigShared);

    void* heap = uprv_malloc_nid_postfix(StringsSize);
    Expect(heap != nullptr, "uprv_malloc");
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(heap, readonly.bytes);
    _ZN6icu_6823StringCharacterIteratorD0Ev_nid_postfix(heap);

    Expect(Rejects([&] { _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(nullptr, shortText.bytes); }),
           "a null StringCharacterIterator is rejected");
    Expect(Rejects([&] { _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(copy.get(), nullptr); }), "a null text is rejected");
    Expect(Rejects([&] { _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(copy.get(), nullptr); }), "a null result is rejected");
    Expect(Rejects([&] { _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), nullptr); }),
           "a null UCharCharacterIterator result is rejected");
}

class ReadOnlyCopy {
public:
    static constexpr std::size_t Size = 65536;

    ReadOnlyCopy(const void* contents, std::size_t bytes) {
#ifdef _WIN32
        page = VirtualAlloc(nullptr, Size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Expect(page != nullptr, "VirtualAlloc");
        std::memcpy(page, contents, bytes);
        DWORD previous = 0;
        Expect(VirtualProtect(page, Size, PAGE_READONLY, &previous) != 0, "VirtualProtect");
#else
        page = mmap(nullptr, Size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(page != MAP_FAILED, "mmap");
        std::memcpy(page, contents, bytes);
        Expect(mprotect(page, Size, PROT_READ) == 0, "mprotect");
#endif
    }

    ~ReadOnlyCopy() {
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, Size);
#endif
    }

    ReadOnlyCopy(const ReadOnlyCopy&) = delete;
    ReadOnlyCopy& operator=(const ReadOnlyCopy&) = delete;

    void* get() const {
        return page;
    }

private:
    void* page = nullptr;
};

void SetReferences(char16_t* array, std::int32_t count) {
    std::memcpy(reinterpret_cast<unsigned char*>(array) - sizeof(count), &count, sizeof(count));
}

void Ownership() {
    static const char16_t longUnits[] = u"0123456789abcdefghijklmnopqrstuvwxyz";
    constexpr std::int32_t longLength = 36;
    constexpr std::int32_t overCapacity = 0x7ffffff6;
    const Icu::ConstChar16Ptr pointer{longUnits};

    char16_t* owned = SharedArray(longUnits, longLength);
    Text ownedText;
    Aliased(ownedText, LongString, owned, longLength, longLength);
    Memory owner(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(owner.get(), ownedText.bytes);
    SetReferences(owned, 1);
    const auto live = liveAllocations;

    Text oversized;
    oversized.Set<std::int16_t>(8, static_cast<std::int16_t>((28 << 5) | ShortString));
    Expect(Rejects([&] { _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(owner.get(), oversized.bytes); }),
           "setText rejects a short text of 28 units");
    ExpectInt(References(owned), 1, "the rejected setText keeps the iterator's reference");
    ExpectInt(liveAllocations, live, "the rejected setText frees nothing");
    Expect(Member(owner).Array() == owned && Member(owner).Flags() == ((longLength << 5) | LongString), "the rejected setText keeps the text");

    Memory broken(StringsSize);
    _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(broken.get());
    std::memcpy(broken.bytes + TextOffset + 8, oversized.bytes + 8, sizeof(std::int16_t));
    Expect(Rejects([&] { _ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(owner.get(), broken.get()); }),
           "operator= rejects an iterator with a short text of 28 units");
    ExpectInt(References(owned), 1, "the rejected operator= keeps the iterator's reference");
    _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(broken.get());

    Text alias;
    Aliased(alias, ReadonlyAlias, longUnits, longLength, longLength);
    {
        SetReferences(owned, 2);
        ReadOnlyCopy readOnly(owner.get(), StringsSize);
        Expect(Rejects([&] { _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(readOnly.get(), alias.bytes); }),
               "setText on a read-only iterator is rejected");
        ExpectInt(References(owned), 2, "the read-only iterator keeps its reference");
        ExpectInt(liveAllocations, live, "the read-only iterator allocates and frees nothing");
        Expect(Rejects([&] { _ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(readOnly.get(), owner.get()); }),
               "operator= on a read-only iterator is rejected");
        ExpectInt(References(owned), 2, "the rejected operator= adds no reference");
        Expect(Rejects([&] { _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(readOnly.get(), ownedText.bytes); }),
               "a constructor on read-only memory is rejected");
        ExpectInt(References(owned), 2, "the rejected constructor drops the reference it took");
        SetReferences(owned, 1);
    }

    char16_t* resultArray = SharedArray(longUnits, longLength);
    Text resultText;
    Aliased(resultText, LongString, resultArray, longLength, longLength);
    {
        ReadOnlyCopy readOnly(resultText.bytes, sizeof(resultText.bytes));
        Memory uchars(UCharsSize);
        _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(uchars.get(), &pointer, longLength);
        Expect(Rejects([&] { _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), readOnly.get()); }),
               "UCharCharacterIterator::getText into a read-only result is rejected");
        ExpectInt(References(resultArray), 1, "the read-only result keeps its reference");
        ExpectInt(liveAllocations, live + 1, "the copy for the read-only result is freed");
        Expect(Rejects([&] { _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(owner.get(), readOnly.get()); }),
               "StringCharacterIterator::getText into a read-only result is rejected");
        ExpectInt(References(resultArray), 1, "the read-only result still keeps its reference");
        ExpectInt(References(owned), 1, "the rejected getText adds no reference");

        _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(uchars.get(), &pointer, overCapacity);
        _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(uchars.get(), resultText.bytes);
        Expect(resultText.Flags() == IsBogus && resultText.Array() == nullptr && resultText.Capacity() == 0,
               "a length above the maximum capacity gives a bogus string");
        ExpectInt(liveAllocations, live, "the bogus result releases the old buffer");
    }

    char16_t* sharedArray = SharedArray(longUnits, longLength);
    Text sharedText;
    Aliased(sharedText, LongString, sharedArray, longLength, longLength);
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 4; ++thread) {
        threads.emplace_back([&sharedText, &owner] {
            Memory copy(StringsSize);
            Memory assigned(StringsSize);
            _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(assigned.get());
            for (int round = 0; round < 500; ++round) {
                _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(copy.get(), sharedText.bytes);
                _ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(assigned.get(), owner.get());
                _ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(assigned.get(), copy.get());
                _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(copy.get());
            }
            _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(assigned.get());
        });
    }
    for (auto& thread : threads) thread.join();
    ExpectInt(References(sharedArray), 1, "concurrent copies keep the reference count of the shared text");
    ExpectInt(References(owned), 1, "concurrent assignments keep the reference count of the iterator's text");
    Unshare(sharedArray);

    Text huge;
    Aliased(huge, ReadonlyAlias, longUnits, overCapacity, overCapacity);
    _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(owner.get(), huge.bytes);
    Expect(Member(owner).Flags() == IsBogus && Member(owner).Array() == nullptr, "an alias above the maximum capacity makes the text bogus");
    ExpectInt(liveAllocations, live - 1, "the bogus text releases the iterator's buffer");
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(owner.get());
}

void ClassIds() {
    const void* id = _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix();
    Expect(id != nullptr && id == _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix(), "StringCharacterIterator has a fixed class ID");
    Expect(id != _ZN6icu_6813UnicodeString16getStaticClassIDEv_nid_postfix(), "StringCharacterIterator's class ID is its own");
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    ForwardBase();
    CharacterIteratorBase();
    UCharIterators();
    StringIterators();
    Ownership();
    ClassIds();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU character iterator object tests passed");
}
