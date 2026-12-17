#include "prx/libSceIcu/VectorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t MaxCapacity = INT32_MAX / 8;

using Icu::Element;
using Icu::VectorObject;
using Deleter = GuestUObjectDeleter;
using Comparer = UKeyComparator;

void Check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::fprintf(stderr, "vector object test failed at line %d: %s\n", line, expression);
    std::abort();
}

#define CHECK(expression) Check((expression), #expression, __LINE__)

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

int liveAllocations = 0;
std::size_t lastAllocation = 0;
bool failAllocations = false;
std::vector<void*> deleted;
int contextMarker = 0;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    lastAllocation = size;
    if (failAllocations) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) {
    lastAllocation = size;
    return failAllocations ? nullptr : std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

void APS5_VABI RecordDeleted(void* object) {
    deleted.push_back(object);
}

std::int8_t APS5_VABI SameModulo100(Element first, Element second) {
    return first.integer % 100 == second.integer % 100;
}

std::int8_t APS5_VABI KeyPointsToEqual(Element key, Element element) {
    return static_cast<const Element*>(key.pointer)->integer == element.integer;
}

std::int8_t APS5_VABI CompareDescending(Element first, Element second) {
    return first.integer > second.integer ? -1 : first.integer < second.integer;
}

std::int8_t APS5_VABI CompareTens(Element first, Element second) {
    const std::int32_t left = first.integer / 10;
    const std::int32_t right = second.integer / 10;
    return left < right ? -1 : left > right;
}

std::int32_t APS5_VABI CompareTensWithContext(const void* context, const void* left, const void* right) {
    CHECK(context == &contextMarker);
    return static_cast<const Element*>(left)->integer / 10 - static_cast<const Element*>(right)->integer / 10;
}

void APS5_VABI CopyNegated(Element* destination, Element* source) {
    destination->pointer = nullptr;
    destination->integer = -source->integer;
}

void* Pointer(std::uintptr_t value) {
    return reinterpret_cast<void*>(value);
}

struct Vector {
    VectorObject object;
    std::int32_t status = Success;

    explicit Vector(std::initializer_list<std::int32_t> values = {}, Deleter deleter = nullptr, Comparer comparer = nullptr) {
        std::memset(&object, 0xa5, sizeof(object));
        _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(&object, deleter, comparer, &status);
        CHECK(status == Success);
        for (const std::int32_t value : values) _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(&object, value, &status);
        CHECK(status == Success);
    }

    ~Vector() {
        object.deleter = nullptr;
        _ZN6icu_687UVectorD1Ev_nid_postfix(&object);
    }

    Vector(const Vector&) = delete;
    Vector& operator=(const Vector&) = delete;

    bool Holds(std::initializer_list<std::int32_t> values) const {
        if (object.count != static_cast<std::int32_t>(values.size())) return false;
        std::int32_t index = 0;
        for (const std::int32_t value : values)
            if (_ZNK6icu_687UVector10elementAtiEi_nid_postfix(&object, index++) != value) return false;
        return true;
    }
};

struct Class {
    void (APS5_VABI* defaults[2])(void*, std::int32_t*);
    void (APS5_VABI* sized[2])(void*, std::int32_t, std::int32_t*);
    void (APS5_VABI* functions[2])(void*, Deleter, Comparer, std::int32_t*);
    void (APS5_VABI* sizedFunctions[2])(void*, Deleter, Comparer, std::int32_t, std::int32_t*);
    void (APS5_VABI* destroy[2])(void*);
    void (APS5_VABI* destroyAndFree)(void*);
    void* (APS5_VABI* staticClassId)();
    void* (APS5_VABI* dynamicClassId)(const void*);
};

const Class VectorClass{{&_ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix, &_ZN6icu_687UVectorC2ER10UErrorCode_nid_postfix},
                        {&_ZN6icu_687UVectorC1EiR10UErrorCode_nid_postfix, &_ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix},
                        {&_ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix, &_ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix},
                        {&_ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix, &_ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix},
                        {&_ZN6icu_687UVectorD1Ev_nid_postfix, &_ZN6icu_687UVectorD2Ev_nid_postfix},
                        &_ZN6icu_687UVectorD0Ev_nid_postfix,
                        &_ZN6icu_687UVector16getStaticClassIDEv_nid_postfix,
                        &_ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix};

const Class StackClass{{&_ZN6icu_686UStackC1ER10UErrorCode_nid_postfix, &_ZN6icu_686UStackC2ER10UErrorCode_nid_postfix},
                       {&_ZN6icu_686UStackC1EiR10UErrorCode_nid_postfix, &_ZN6icu_686UStackC2EiR10UErrorCode_nid_postfix},
                       {&_ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix, &_ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix},
                       {&_ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix, &_ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix},
                       {&_ZN6icu_686UStackD1Ev_nid_postfix, &_ZN6icu_686UStackD2Ev_nid_postfix},
                       &_ZN6icu_686UStackD0Ev_nid_postfix,
                       &_ZN6icu_686UStack16getStaticClassIDEv_nid_postfix,
                       &_ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix};

template <typename TFunction>
TFunction Slot(const VectorObject& object, int index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(object.vtable[index]));
}

void* DynamicClassId(const VectorObject& object) {
    return Slot<void* (APS5_VABI*)(const void*)>(object, 2)(&object);
}

void TestLifetime(const Class& type) {
    const auto verify = [&](const VectorObject& object, Deleter deleter, Comparer comparer, std::int32_t capacity) {
        CHECK(object.count == 0 && object.capacity == capacity && object.elements && object.deleter == deleter && object.comparer == comparer);
        CHECK(DynamicClassId(object) == type.staticClassId());
    };
    const int before = liveAllocations;
    for (int variant = 0; variant < 2; ++variant) {
        const auto destroy = type.destroy[variant];
        std::int32_t status = Success;
        VectorObject object;
        std::memset(&object, 0xa5, sizeof(object));
        type.defaults[variant](&object, &status);
        verify(object, nullptr, nullptr, 8);
        destroy(&object);
        CHECK(!object.elements && object.count == 0 && DynamicClassId(object) == VectorClass.staticClassId());
        type.functions[variant](&object, RecordDeleted, SameModulo100, &status);
        verify(object, RecordDeleted, SameModulo100, 8);
        Slot<void (APS5_VABI*)(void*)>(object, 0)(&object);
        CHECK(!object.elements);
        for (const auto& [requested, capacity] : {std::pair{3, 3}, {0, 8}, {-1, 8}, {MaxCapacity + 1, 8}}) {
            type.sized[variant](&object, requested, &status);
            verify(object, nullptr, nullptr, capacity);
            CHECK(lastAllocation == static_cast<std::size_t>(capacity) * sizeof(Element));
            destroy(&object);
            type.sizedFunctions[variant](&object, RecordDeleted, SameModulo100, requested, &status);
            verify(object, RecordDeleted, SameModulo100, capacity);
            destroy(&object);
        }
        CHECK(status == Success);

        failAllocations = true;
        type.sized[variant](&object, 4, &status);
        failAllocations = false;
        CHECK(status == MemoryAllocationError && !object.elements && object.capacity == 0);
        type.defaults[variant](&object, &status);
        CHECK(status == MemoryAllocationError && !object.elements && object.capacity == 0);
        destroy(&object);
        CHECK(Faults([&] { type.defaults[variant](&object, nullptr); }));
        CHECK(Faults([&] { type.defaults[variant](nullptr, &status); }));
    }

    std::int32_t status = Success;
    for (const bool throughVtable : {false, true}) {
        auto* object = static_cast<VectorObject*>(uprv_malloc_nid_postfix(sizeof(VectorObject)));
        type.functions[0](object, RecordDeleted, nullptr, &status);
        for (void* element : {Pointer(0x10), Pointer(0), Pointer(0x20)}) _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(object, element, &status);
        deleted.clear();
        (throughVtable ? Slot<void (APS5_VABI*)(void*)>(*object, 1) : type.destroyAndFree)(object);
        CHECK((deleted == std::vector<void*>{Pointer(0x10), Pointer(0x20)}));
    }
    CHECK(liveAllocations == before);
    CHECK(type.staticClassId() && type.staticClassId() == type.dynamicClassId(nullptr));
}

void TestInit() {
    VectorObject object{};
    std::int32_t status = IllegalArgument;
    _ZN6icu_687UVector5_initEiR10UErrorCode_nid_postfix(&object, 5, &status);
    CHECK(!object.elements && object.capacity == 0 && status == IllegalArgument);
    status = -127;
    _ZN6icu_687UVector5_initEiR10UErrorCode_nid_postfix(&object, 5, &status);
    CHECK(object.elements && object.capacity == 5 && status == -127);
    uprv_free_nid_postfix(object.elements);
}

void TestElements() {
    Vector vector({1, 2}, RecordDeleted);
    void* self = &vector.object;
    std::int32_t& status = vector.status;
    deleted.clear();
    _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix(self, Pointer(0x1234567800000003), 0, &status);
    _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix(self, -4, 3, &status);
    _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix(self, 9, 5, &status);
    _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix(self, Pointer(9), -1, &status);
    CHECK(status == Success && vector.Holds({3, 1, 2, -4}));
    CHECK(_ZNK6icu_687UVector9elementAtEi_nid_postfix(self, 0) == Pointer(0x1234567800000003));
    CHECK(_ZNK6icu_687UVector9elementAtEi_nid_postfix(self, 3) == Pointer(0xfffffffc));
    for (const std::int32_t outside : {-1, 4}) {
        CHECK(!_ZNK6icu_687UVector9elementAtEi_nid_postfix(self, outside) && _ZNK6icu_687UVector10elementAtiEi_nid_postfix(self, outside) == 0);
        _ZN6icu_687UVector12setElementAtEPvi_nid_postfix(self, Pointer(9), outside);
        _ZN6icu_687UVector12setElementAtEii_nid_postfix(self, 9, outside);
        _ZN6icu_687UVector15removeElementAtEi_nid_postfix(self, outside);
        CHECK(!_ZN6icu_687UVector15orphanElementAtEi_nid_postfix(self, outside));
    }
    CHECK(deleted.empty() && vector.Holds({3, 1, 2, -4}));

    _ZN6icu_687UVector12setElementAtEii_nid_postfix(self, 0, 0);
    _ZN6icu_687UVector12setElementAtEPvi_nid_postfix(self, Pointer(7), 0);
    _ZN6icu_687UVector12setElementAtEii_nid_postfix(self, 8, 1);
    CHECK((deleted == std::vector<void*>{Pointer(0x1234567800000003), Pointer(1)}) && vector.Holds({7, 8, 2, -4}));
    deleted.clear();
    CHECK(_ZN6icu_687UVector15orphanElementAtEi_nid_postfix(self, 1) == Pointer(8) && deleted.empty() && vector.Holds({7, 2, -4}));
    _ZN6icu_687UVector15removeElementAtEi_nid_postfix(self, 2);
    CHECK(_ZN6icu_687UVector13removeElementEPv_nid_postfix(self, Pointer(7)) == 1);
    CHECK(_ZN6icu_687UVector13removeElementEPv_nid_postfix(self, Pointer(7)) == 0);
    CHECK((deleted == std::vector<void*>{Pointer(0xfffffffc), Pointer(7)}) && vector.Holds({2}));
    _ZN6icu_687UVector17removeAllElementsEv_nid_postfix(self);
    CHECK(deleted.back() == Pointer(2) && vector.Holds({}) && vector.object.capacity == 8);

    CHECK(_ZN6icu_687UVector10setDeleterEPFvPvE_nid_postfix(self, nullptr) == RecordDeleted && !vector.object.deleter);
    CHECK(!_ZN6icu_687UVector11setComparerEPFa8UElementS1_E_nid_postfix(self, SameModulo100) && vector.object.comparer == SameModulo100);

    Vector numbers({5, 6, 7});
    void* copy[4] = {nullptr, nullptr, nullptr, Pointer(99)};
    CHECK(_ZNK6icu_687UVector7toArrayEPPv_nid_postfix(&numbers.object, copy) == copy);
    CHECK(copy[0] == Pointer(5) && copy[1] == Pointer(6) && copy[2] == Pointer(7) && copy[3] == Pointer(99));
    CHECK(Faults([&] { _ZNK6icu_687UVector7toArrayEPPv_nid_postfix(&numbers.object, nullptr); }));
}

void TestCapacity() {
    Vector vector({1, 2, 3, 4, 5, 6, 7, 8});
    void* self = &vector.object;
    std::int32_t& status = vector.status;
    const auto ensure = [&](std::int32_t minimum) {
        status = Success;
        return _ZN6icu_687UVector14ensureCapacityEiR10UErrorCode_nid_postfix(self, minimum, &status);
    };
    CHECK(vector.object.capacity == 8 && ensure(0) == 1 && ensure(8) == 1 && vector.object.capacity == 8);
    _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(self, 9, &status);
    CHECK(vector.object.capacity == 16 && lastAllocation == 16 * sizeof(Element) && vector.Holds({1, 2, 3, 4, 5, 6, 7, 8, 9}));
    CHECK(ensure(40) == 1 && vector.object.capacity == 40);
    CHECK(ensure(-1) == 0 && status == IllegalArgument);
    CHECK(ensure(MaxCapacity + 1) == 0 && status == IllegalArgument);
    vector.object.capacity = (INT32_MAX - 1) / 2 + 1;
    CHECK(ensure(INT32_MAX) == 0 && status == IllegalArgument);
    vector.object.capacity = 40;

    failAllocations = true;
    CHECK(ensure(41) == 0 && status == MemoryAllocationError);
    const auto failsAllocating = [&](auto call) {
        status = Success;
        call();
        return status == MemoryAllocationError;
    };
    CHECK(failsAllocating([&] { _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(self, 41, &status); }));
    vector.object.capacity = 9;
    CHECK(failsAllocating([&] { _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(self, Pointer(10), &status); }));
    CHECK(failsAllocating([&] { _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(self, 10, &status); }));
    CHECK(failsAllocating([&] { _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix(self, Pointer(10), 0, &status); }));
    CHECK(failsAllocating([&] { _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix(self, 10, 0, &status); }));
    CHECK(failsAllocating([&] { _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(self, Pointer(10), CompareTens, &status); }));
    CHECK(failsAllocating([&] { _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(self, 10, CompareTens, &status); }));
    CHECK(failsAllocating([&] { _ZN6icu_687UVector12sortedInsertE8UElementPFaS1_S1_ER10UErrorCode_nid_postfix(self, Element{.pointer = Pointer(10)}, CompareTens, &status); }));
    failAllocations = false;
    CHECK(vector.object.capacity == 9 && vector.Holds({1, 2, 3, 4, 5, 6, 7, 8, 9}));
    vector.object.capacity = 40;

    status = Success;
    vector.object.deleter = RecordDeleted;
    deleted.clear();
    _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(self, -1, &status);
    _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(self, 7, &status);
    CHECK((deleted == std::vector<void*>{Pointer(9), Pointer(8)}) && vector.Holds({1, 2, 3, 4, 5, 6, 7}));
    _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(self, 9, &status);
    CHECK(status == Success && vector.Holds({1, 2, 3, 4, 5, 6, 7, 0, 0}) && !_ZNK6icu_687UVector9elementAtEi_nid_postfix(self, 8));
}

void TestSearch() {
    Vector vector({10, 20, 10});
    void* self = &vector.object;
    _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(self, Pointer(0x10000000a), &vector.status);
    CHECK(_ZNK6icu_687UVector7indexOfEii_nid_postfix(self, 10, 0) == 0 && _ZNK6icu_687UVector7indexOfEii_nid_postfix(self, 10, 1) == 2);
    CHECK(_ZNK6icu_687UVector7indexOfEii_nid_postfix(self, 10, 3) == 3 && _ZNK6icu_687UVector7indexOfEii_nid_postfix(self, 10, 4) == -1);
    CHECK(_ZNK6icu_687UVector7indexOfEPvi_nid_postfix(self, Pointer(0x10000000a), 0) == 3);
    CHECK(_ZNK6icu_687UVector7indexOfEPvi_nid_postfix(self, Pointer(0x20000000a), 0) == -1);
    const Element key{.pointer = Pointer(0x20000000a)};
    CHECK(_ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(self, key, 1, 0) == 2);
    CHECK(_ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(self, key, 1, 1) == -1 && _ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(self, key, 1, 2) == 2);
    vector.object.comparer = SameModulo100;
    CHECK(_ZNK6icu_687UVector7indexOfEii_nid_postfix(self, 120, 0) == 1 && _ZNK6icu_687UVector7indexOfEPvi_nid_postfix(self, Pointer(310), 1) == 2);
    CHECK(_ZNK6icu_687UVector7indexOfEii_nid_postfix(self, 130, 0) == -1);

    const Vector all({1, 2, 3});
    const Vector some({3, 1, 3});
    const Vector none({4, 5});
    const Vector empty;
    CHECK(_ZNK6icu_687UVector11containsAllERKS0__nid_postfix(&all.object, &some.object) == 1 && _ZNK6icu_687UVector11containsAllERKS0__nid_postfix(&some.object, &all.object) == 0);
    CHECK(_ZNK6icu_687UVector11containsAllERKS0__nid_postfix(&all.object, &empty.object) == 1);
    CHECK(_ZNK6icu_687UVector12containsNoneERKS0__nid_postfix(&all.object, &none.object) == 1 && _ZNK6icu_687UVector12containsNoneERKS0__nid_postfix(&all.object, &some.object) == 0);
    Vector wide;
    _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(&wide.object, Pointer(0x100000002), &wide.status);
    CHECK(_ZNK6icu_687UVector11containsAllERKS0__nid_postfix(&all.object, &wide.object) == 1);

    Vector target({1, 3, 2, 3, 1}, RecordDeleted);
    deleted.clear();
    CHECK(_ZN6icu_687UVector9removeAllERKS0__nid_postfix(&target.object, &none.object) == 0);
    CHECK(_ZN6icu_687UVector9removeAllERKS0__nid_postfix(&target.object, &some.object) == 1 && target.Holds({2, 1}));
    CHECK((deleted == std::vector<void*>{Pointer(3), Pointer(1), Pointer(3)}));
    CHECK(_ZN6icu_687UVector9retainAllERKS0__nid_postfix(&target.object, &all.object) == 0);
    CHECK(_ZN6icu_687UVector9retainAllERKS0__nid_postfix(&target.object, &some.object) == 1 && target.Holds({1}));
}

void TestEquality() {
    Vector first({1, 2});
    Vector same({1, 2});
    Vector different({101, 102});
    const Vector longer({1, 2, 3});
    const auto equals = [](const Vector& left, const Vector& right) { return _ZNK6icu_687UVector6equalsERKS0__nid_postfix(&left.object, &right.object); };
    const auto byComparer = [](Vector& left, const Vector& right) { return _ZN6icu_687UVectoreqERKS0__nid_postfix(&left.object, &right.object); };
    CHECK(equals(first, same) == 1 && equals(first, different) == 0 && equals(first, longer) == 0);
    CHECK(byComparer(first, different) == 1 && byComparer(first, longer) == 0);
    first.object.comparer = SameModulo100;
    CHECK(byComparer(first, different) == 1);
    different.object.elements[1].integer = 103;
    CHECK(byComparer(first, different) == 0);
    first.object.comparer = KeyPointsToEqual;
    CHECK(equals(first, same) == 1 && equals(first, different) == 0);
}

void TestAssign() {
    const Vector source({1, 2, 3});
    Vector target({7, 8, 9, 10}, RecordDeleted);
    deleted.clear();
    _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(&target.object, &source.object, CopyNegated, &target.status);
    CHECK(target.status == Success && target.Holds({-1, -2, -3}));
    CHECK((deleted == std::vector<void*>{Pointer(10), Pointer(7), Pointer(8), Pointer(9)}));
    target.status = IllegalArgument;
    const Vector shorter({5});
    _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(&target.object, &shorter.object, CopyNegated, &target.status);
    CHECK(target.Holds({-1}));
    target.status = Success;
    CHECK(Faults([&] { _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(&target.object, &source.object, nullptr, &target.status); }));
}

void TestSorting() {
    Vector vector({30, 20, 10});
    void* self = &vector.object;
    std::int32_t& status = vector.status;
    _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(self, 25, CompareDescending, &status);
    _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(self, Pointer(5), CompareDescending, &status);
    _ZN6icu_687UVector12sortedInsertE8UElementPFaS1_S1_ER10UErrorCode_nid_postfix(self, Element{.pointer = Pointer(35)}, CompareDescending, &status);
    CHECK(status == Success && vector.Holds({35, 30, 25, 20, 10, 5}));

    Vector tens({11, 21});
    _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(&tens.object, 12, CompareTens, &tens.status);
    CHECK(tens.Holds({11, 12, 21}));

    _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(self, &status);
    CHECK(status == Success && vector.Holds({5, 10, 20, 25, 30, 35}));
    _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(self, CompareDescending, &status);
    CHECK(status == Success && vector.Holds({35, 30, 25, 20, 10, 5}));
    status = IllegalArgument;
    _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(self, &status);
    CHECK(vector.Holds({35, 30, 25, 20, 10, 5}));

    Vector large;
    for (std::int32_t i = 0; i < 200; ++i) _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(&large.object, (i * 73 + 50) % 200 - 100, &large.status);
    Vector stable;
    for (std::int32_t i = 0; i < 40; ++i) _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(&stable.object, (3 - i % 4) * 10 + i / 4, &stable.status);
    _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&large.object, &large.status);
    _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(&stable.object, CompareTensWithContext, &contextMarker, &stable.status);
    for (std::int32_t i = 0; i < 200; ++i) CHECK(large.object.elements[i].integer == i - 100);
    for (std::int32_t i = 0; i < 40; ++i) CHECK(stable.object.elements[i].integer == i);
    _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(&stable.object, nullptr, nullptr, &stable.status);
    CHECK(stable.status == IllegalArgument);

    Vector empty;
    _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(&empty.object, CompareDescending, &empty.status);
    CHECK(empty.status == Success);
    CHECK(Faults([&] { _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&empty.object, nullptr); }));
    CHECK(Faults([&] { _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(&tens.object, 1, nullptr, &tens.status); }));
}

struct SharedPages {
    static constexpr std::size_t Bytes = 0x4000;
    std::int64_t physical = 0;
    std::array<Element*, 2> views{};

    SharedPages() {
        CHECK(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Bytes, 0, 0, &physical) == 0);
        for (Element*& view : views) {
            void* address = nullptr;
            CHECK(sceKernelMapDirectMemory(&address, Bytes, 3, 0, physical, 0) == 0);
            view = static_cast<Element*>(address);
        }
    }

    ~SharedPages() {
        for (Element* view : views) CHECK(sceKernelMunmap(reinterpret_cast<std::uint64_t>(view), Bytes) == 0);
        CHECK(sceKernelReleaseDirectMemory(physical, Bytes) == 0);
    }

    SharedPages(const SharedPages&) = delete;
    SharedPages& operator=(const SharedPages&) = delete;

    void Protect(int protection) const {
        CHECK(sceKernelMprotect(views[0], Bytes, protection) == 0);
    }

    static bool Watched() {
#ifdef _WIN32
        return GuestArena::GuestArenaWriteWatched_nid_postfix();
#elif defined(__APPLE__)
        return GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
#else
        return false;
#endif
    }

    bool TakeWrites() const {
        const auto address = reinterpret_cast<std::uintptr_t>(views[0]);
#ifdef _WIN32
        std::array<void*, Bytes / 4096 + 1> pages{};
        std::size_t count = pages.size();
        CHECK(GuestArena::GuestArenaCollectWrites_nid_postfix(address, Bytes, pages.data(), &count, true));
        return count != 0;
#else
        bool written = false;
        GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(address, Bytes, [](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &written);
        return written;
#endif
    }
};

struct Borrowed {
    Vector vector;
    Element* own = vector.object.elements;

    Borrowed(Element* elements, std::int32_t count) {
        vector.object.elements = elements;
        vector.object.count = count;
    }

    ~Borrowed() {
        vector.object.elements = own;
        vector.object.count = 0;
    }
};

const SharedPages* sortedPages = nullptr;
int comparisons = 0;
int writesDuringSort = 0;

void TakeWritesDuringSort() {
    ++comparisons;
    if (sortedPages && SharedPages::Watched() && sortedPages->TakeWrites()) ++writesDuringSort;
}

std::int8_t APS5_VABI CompareWatched(Element first, Element second) {
    TakeWritesDuringSort();
    return first.integer < second.integer ? -1 : first.integer > second.integer;
}

std::int32_t APS5_VABI CompareWatchedWithContext(const void*, const void* left, const void* right) {
    TakeWritesDuringSort();
    return static_cast<const Element*>(left)->integer - static_cast<const Element*>(right)->integer;
}

using Sorter = void (*)(Vector&);

constexpr std::array<Sorter, 3> Sorters{
    [](Vector& vector) { _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&vector.object, &vector.status); },
    [](Vector& vector) { _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(&vector.object, CompareWatched, &vector.status); },
    [](Vector& vector) { _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(&vector.object, CompareWatchedWithContext, nullptr, &vector.status); }};

void TestSortingReadOnlyElements() {
    const SharedPages pages;
    pages.views[0][0].pointer = Pointer(2);
    pages.views[0][1].pointer = Pointer(1);
    pages.Protect(1);
    for (const Sorter sort : Sorters) {
        for (const std::int32_t count : {0, 1}) {
            Borrowed borrowed(pages.views[0], count);
            comparisons = 0;
            sort(borrowed.vector);
            CHECK(borrowed.vector.status == Success && comparisons == 0);
        }
        Borrowed borrowed(pages.views[0], 2);
        CHECK(Faults([&] { sort(borrowed.vector); }));
    }
    Borrowed missing(nullptr, 1);
    _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&missing.vector.object, &missing.vector.status);
    CHECK(missing.vector.status == IllegalArgument);
    Borrowed single(pages.views[0], 1);
    _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(&single.vector.object, nullptr, nullptr, &single.vector.status);
    CHECK(single.vector.status == IllegalArgument);
    pages.Protect(3);
    CHECK(pages.views[1][0].pointer == Pointer(2) && pages.views[1][1].pointer == Pointer(1));
}

void TestSortingWatchedElements() {
    constexpr std::int32_t Count = 64;
    const SharedPages pages;
    for (const Sorter sort : Sorters) {
        for (std::int32_t i = 0; i < Count; ++i) pages.views[0][i].pointer = Pointer(static_cast<std::uintptr_t>(Count - i));
        const bool watched = SharedPages::Watched();
        if (watched) {
            CHECK(pages.TakeWrites());
            CHECK(!pages.TakeWrites());
        }
        sortedPages = &pages;
        comparisons = 0;
        writesDuringSort = 0;
        Borrowed borrowed(pages.views[0], Count);
        sort(borrowed.vector);
        sortedPages = nullptr;
        CHECK(borrowed.vector.status == Success);
        for (std::int32_t i = 0; i < Count; ++i) CHECK(pages.views[1][i].pointer == Pointer(static_cast<std::uintptr_t>(i + 1)));
        if (watched) {
            CHECK(pages.TakeWrites() || writesDuringSort > 0);
            CHECK(comparisons == 0 || writesDuringSort > 1);
            CHECK(!pages.TakeWrites());
        }
    }
}

void TestStack() {
    Vector stack({1, 2, 3, 2}, RecordDeleted);
    void* self = &stack.object;
    CHECK(_ZNK6icu_686UStack6searchEPv_nid_postfix(self, Pointer(2)) == 3 && _ZNK6icu_686UStack6searchEPv_nid_postfix(self, Pointer(1)) == 4);
    CHECK(_ZNK6icu_686UStack6searchEPv_nid_postfix(self, Pointer(5)) == -1);
    deleted.clear();
    CHECK(_ZN6icu_686UStack3popEv_nid_postfix(self) == Pointer(2) && _ZN6icu_686UStack4popiEv_nid_postfix(self) == 3 && stack.Holds({1, 2}));
    CHECK((deleted == std::vector<void*>{Pointer(2), Pointer(3)}));
    stack.object.count = 0;
    CHECK(!_ZN6icu_686UStack3popEv_nid_postfix(self) && _ZN6icu_686UStack4popiEv_nid_postfix(self) == 0 && stack.object.count == 0);
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    CHECK(status == Success);
    TestLifetime(VectorClass);
    TestLifetime(StackClass);
    CHECK(VectorClass.staticClassId() != StackClass.staticClassId());
    TestInit();
    TestElements();
    TestCapacity();
    TestSearch();
    TestEquality();
    TestAssign();
    TestSorting();
    TestSortingReadOnlyElements();
    TestSortingWatchedElements();
    TestStack();
    CHECK(liveAllocations == 0);
}
