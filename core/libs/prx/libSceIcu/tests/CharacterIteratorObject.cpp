#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::size_t ForwardSize = 8;
constexpr std::size_t BaseSize = 24;
constexpr std::size_t UCharsSize = 32;
constexpr std::size_t ForwardSlots = 8;
constexpr std::size_t IteratorSlots = 27;
constexpr std::size_t EqualsSlot = 3;
constexpr std::size_t CloneSlot = 8;
constexpr std::size_t FirstPostIncSlot = 10;
constexpr std::size_t First32PostIncSlot = 12;

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using Clone = void* (APS5_VABI*)(const void*);
using Equals = std::int8_t (APS5_VABI*)(const void*, const void*);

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
    unsigned char bytes[48];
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

void Navigation() {
    using ReadUnit = char16_t (APS5_VABI*)(void*);
    using ReadPoint = std::int32_t (APS5_VABI*)(void*);
    using Seek = std::int32_t (APS5_VABI*)(void*, std::int32_t, std::int32_t);
    static const char16_t data[]{u'x', 0xd83d, 0xde00, u'c', 0xd830, u'z', 0xd812, 0xdc18};
    const Icu::ConstChar16Ptr text{data};
    Memory iterator(UCharsSize);
    auto* p = iterator.get();
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(p, &text, 8, 1, 7, 2);
    ExpectInt(_ZNK6icu_6817CharacterIterator10startIndexEv_nid_postfix(p), 1, "bounded start");
    ExpectInt(_ZNK6icu_6817CharacterIterator8endIndexEv_nid_postfix(p), 7, "bounded end");
    ExpectInt(_ZNK6icu_6822UCharCharacterIterator9current32Ev_nid_postfix(p), 0x1f600, "trail sees the pair");
    ExpectInt(_ZNK6icu_6822UCharCharacterIterator7currentEv_nid_postfix(p), 0xde00, "unit sees the trail");
    ExpectInt(_ZN6icu_6822UCharCharacterIterator10setIndex32Ei_nid_postfix(p, 2), 0x1f600, "seek to trail");
    ExpectFields(p, 8, 1, 1, 7, "seek realigns to lead");
    ExpectInt(SlotAt<ReadPoint>(p, 6)(p), 0x1f600, "next32PostInc");
    ExpectInt(SlotAt<ReadUnit>(p, 5)(p), u'c', "nextPostInc");
    ExpectInt(SlotAt<ReadPoint>(p, 6)(p), 0xd830, "isolated lead");
    ExpectInt(SlotAt<ReadPoint>(p, 14)(p), 0xd812, "pair split by end");
    ExpectInt(SlotAt<ReadPoint>(p, 20)(p), 0xffff, "next32 at last");
    ExpectInt(_ZN6icu_6822UCharCharacterIterator7hasNextEv_nid_postfix(p), 0, "past end");
    ExpectInt(SlotAt<ReadPoint>(p, 22)(p), 0xd812, "previous32 at end");
    ExpectInt(SlotAt<Seek>(p, 25)(p, -5, 2), 1, "move32 from end");
    ExpectInt(_ZN6icu_6822UCharCharacterIterator11hasPreviousEv_nid_postfix(p), 0, "at start");
    ExpectInt(SlotAt<Seek>(p, 24)(p, INT32_MAX, 1), 7, "move clamps without wrapping");
    ExpectInt(SlotAt<Seek>(p, 25)(p, INT32_MIN, 1), 1, "move32 handles the minimum delta");
    ExpectInt(_ZN6icu_6817CharacterIterator12firstPostIncEv_nid_postfix(p), 0xd83d, "base dispatch for units");
    ExpectInt(_ZN6icu_6817CharacterIterator14first32PostIncEv_nid_postfix(p), 0x1f600, "base dispatch for points");
    ExpectFields(p, 8, 3, 1, 7, "dispatch advanced");
    Memory base(BaseSize);
    _ZN6icu_6817CharacterIteratorC2Ev_nid_postfix(base.get());
    const auto* original = Vtable(base.get());
    Expect(_ZN6icu_6817CharacterIteratoraSERKS0__nid_postfix(base.get(), p) == base.get(), "base assignment result");
    ExpectFields(base.get(), 8, 3, 1, 7, "base assignment");
    Expect(original == Vtable(base.get()) && base.CanaryIntact(), "base assignment keeps the receiving vtable");
    _ZN6icu_6817CharacterIteratorD1Ev_nid_postfix(base.get());
    Memory copy(UCharsSize);
    _ZN6icu_6822UCharCharacterIteratorC1Ev_nid_postfix(copy.get());
    Expect(_ZN6icu_6822UCharCharacterIteratoraSERKS0__nid_postfix(copy.get(), p) == copy.get(), "assignment result");
    Expect(SlotAt<Equals>(p, EqualsSlot)(p, copy.get()), "assignment copied the text and bounds");
    ExpectInt(_ZNK6icu_6822UCharCharacterIterator8hashCodeEv_nid_postfix(p),
              _ZNK6icu_6822UCharCharacterIterator8hashCodeEv_nid_postfix(copy.get()), "equal iterators hash equally");
    _ZN6icu_6822UCharCharacterIterator7setTextENS_14ConstChar16PtrEi_nid_postfix(copy.get(), &text, -1);
    ExpectFields(copy.get(), 0, 0, 0, 0, "setText with negative length empties the range");
    ExpectInt(SlotAt<ReadPoint>(copy.get(), 11)(copy.get()), 0xffff, "empty first32");
    const auto* id = _ZN6icu_6822UCharCharacterIterator16getStaticClassIDEv_nid_postfix();
    Expect(id && id == _ZNK6icu_6822UCharCharacterIterator17getDynamicClassIDEv_nid_postfix(p), "dynamic class ID");
    Expect(id != _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix(), "different iterator class IDs");
    const Icu::ConstChar16Ptr missing{reinterpret_cast<const char16_t*>(1)};
    _ZN6icu_6822UCharCharacterIterator7setTextENS_14ConstChar16PtrEi_nid_postfix(p, &missing, 3);
    Expect(Rejects([&] { SlotAt<ReadPoint>(p, 6)(p); }), "reject unreadable text");
    ExpectFields(p, 3, 0, 0, 3, "failed read keeps position");
    Expect(iterator.CanaryIntact() && copy.CanaryIntact(), "navigation respects both object bounds");
    _ZN6icu_6822UCharCharacterIteratorD1Ev_nid_postfix(p);
    _ZN6icu_6822UCharCharacterIteratorD1Ev_nid_postfix(copy.get());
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
    Navigation();
    ClassIds();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU character iterator object tests passed");
}
