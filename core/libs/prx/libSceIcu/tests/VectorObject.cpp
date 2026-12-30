#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/VectorObject.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <random>
#include <source_location>
#include <string_view>
#include <vector>

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t BufferOverflow = 15;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU vector check failed at line %u\n", location.line());
    std::abort();
}

template <typename Function>
void RequireFault(Function function, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        function();
    } catch (const std::exception& error) {
        faulted = std::string_view(error.what()).find("called with an input the console module faults on") != std::string_view::npos;
    }
    Require(faulted, location);
}

std::vector<void*> liveBlocks;
std::vector<std::size_t> requestedBytes;
bool allocationFails = false;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    requestedBytes.push_back(size);
    if (allocationFails) return nullptr;
    void* block = std::malloc(size);
    std::memset(block, 0xa5, size);
    liveBlocks.push_back(block);
    return block;
}

void APS5_VABI Release(const void*, void* block) {
    if (!block) return;
    const auto found = std::find(liveBlocks.begin(), liveBlocks.end(), block);
    Require(found != liveBlocks.end());
    liveBlocks.erase(found);
    std::free(block);
}

void* APS5_VABI Reallocate(const void*, void* block, std::size_t size) {
    requestedBytes.push_back(size);
    if (allocationFails) return nullptr;
    if (block) {
        const auto found = std::find(liveBlocks.begin(), liveBlocks.end(), block);
        Require(found != liveBlocks.end());
        liveBlocks.erase(found);
    }
    void* moved = std::realloc(block, size);
    liveBlocks.push_back(moved);
    return moved;
}

std::vector<void*> deleted;
void* classDuringDelete = nullptr;
Icu::Vector* observed = nullptr;

using ClassId = void* (APS5_VABI*)(const Icu::Vector*);
using Destructor = void (APS5_VABI*)(Icu::Vector*);

void APS5_VABI Delete(void* object) {
    deleted.push_back(object);
    if (observed) classDuringDelete = reinterpret_cast<ClassId>(const_cast<void*>(observed->vtable[2]))(observed);
}

std::int8_t APS5_VABI SameParity(Icu::Element first, Icu::Element second) {
    return ((first.integer ^ second.integer) & 1) == 0;
}

std::vector<std::pair<void*, void*>> compared;

std::int8_t APS5_VABI RecordEqual(Icu::Element first, Icu::Element second) {
    compared.emplace_back(first.pointer, second.pointer);
    return 1;
}

std::int8_t APS5_VABI CompareTensDigit(Icu::Element first, Icu::Element second) {
    return static_cast<std::int8_t>(first.integer / 10 - second.integer / 10);
}

std::int8_t APS5_VABI Descending(Icu::Element first, Icu::Element second) {
    return first.integer > second.integer ? -1 : first.integer < second.integer ? 1 : 0;
}

std::int32_t APS5_VABI CompareTens(const void* context, const void* left, const void* right) {
    Require(*static_cast<const int*>(context) == 77);
    return static_cast<const Icu::Element*>(left)->integer / 10 - static_cast<const Icu::Element*>(right)->integer / 10;
}

std::int32_t APS5_VABI AlwaysLess(const void*, const void*, const void*) {
    return -1;
}

void APS5_VABI AssignIncremented(Icu::Element* destination, Icu::Element* source) {
    destination->pointer = static_cast<char*>(source->pointer) + 1;
}

const auto New = _ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix;
const auto NewSized = _ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix;
const auto NewOwning = _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix;
const auto Close = _ZN6icu_687UVectorD1Ev_nid_postfix;
const auto AddPointer = _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix;
const auto AddInteger = _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix;
const auto InsertPointer = _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix;
const auto InsertInteger = _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix;
const auto SetPointer = _ZN6icu_687UVector12setElementAtEPvi_nid_postfix;
const auto SetInteger = _ZN6icu_687UVector12setElementAtEii_nid_postfix;
const auto PointerAt = _ZNK6icu_687UVector9elementAtEi_nid_postfix;
const auto IntegerAt = _ZNK6icu_687UVector10elementAtiEi_nid_postfix;
const auto IndexOfPointer = _ZNK6icu_687UVector7indexOfEPvi_nid_postfix;
const auto IndexOfInteger = _ZNK6icu_687UVector7indexOfEii_nid_postfix;
const auto SetSize = _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix;
const auto EnsureCapacity = _ZN6icu_687UVector14ensureCapacityEiR10UErrorCode_nid_postfix;
const auto SetDeleter = _ZN6icu_687UVector10setDeleterEPFvPvE_nid_postfix;
const auto SetComparer = _ZN6icu_687UVector11setComparerEPFa8UElementS1_E_nid_postfix;

const auto New32 = _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix;
const auto New32Sized = _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix;
const auto Close32 = _ZN6icu_689UVector32D1Ev_nid_postfix;
const auto Push32 = _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix;

void* Tagged(std::uintptr_t value) {
    return reinterpret_cast<void*>(value);
}

std::vector<std::int32_t> Integers(const Icu::Vector& vector) {
    std::vector<std::int32_t> result;
    for (std::int32_t index = 0; index < vector.count; ++index) result.push_back(vector.elements[index].integer);
    return result;
}

std::vector<std::int32_t> Integers(const Icu::Vector32& vector) {
    return {vector.elements, vector.elements + vector.count};
}

template <typename T>
T Fresh() {
    T vector;
    std::memset(static_cast<void*>(&vector), 0xcc, sizeof(vector));
    return vector;
}

void Fill(Icu::Vector& vector, std::initializer_list<std::int32_t> values) {
    std::int32_t status = 0;
    vector = Fresh<Icu::Vector>();
    New(&vector, &status);
    for (const std::int32_t value : values) AddInteger(&vector, value, &status);
    Require(status == 0);
}

void Fill(Icu::Vector32& vector, std::initializer_list<std::int32_t> values) {
    std::int32_t status = 0;
    vector = Fresh<Icu::Vector32>();
    New32(&vector, &status);
    for (const std::int32_t value : values) Push32(&vector, value, &status);
    Require(status == 0);
}

void TestConstruction() {
    std::int32_t status = 0;
    auto vector = Fresh<Icu::Vector>();
    New(&vector, &status);
    Require(status == 0 && vector.count == 0 && vector.capacity == 8 && vector.elements && !vector.deleter && !vector.comparer);
    Require(reinterpret_cast<ClassId>(const_cast<void*>(vector.vtable[2]))(&vector) == _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix());
    reinterpret_cast<Destructor>(const_cast<void*>(vector.vtable[0]))(&vector);
    Require(!vector.elements && liveBlocks.empty());

    for (const std::int32_t capacity : {0, -5, INT32_MAX / 8 + 1, INT32_MAX}) {
        NewSized(&vector, capacity, &status);
        Require(status == 0 && vector.capacity == 8);
        Close(&vector);
    }
    NewSized(&vector, 3, &status);
    Require(vector.capacity == 3 && requestedBytes.back() == 24);
    Close(&vector);

    status = 5;
    New(&vector, &status);
    Require(status == 5 && vector.capacity == 0 && !vector.elements);
    AddInteger(&vector, 9, &status);
    Require(status == 5 && vector.count == 1 && vector.capacity == 1 && vector.elements[0].pointer == Tagged(9));
    Close(&vector);

    status = 0;
    allocationFails = true;
    New(&vector, &status);
    Require(status == MemoryAllocation && vector.capacity == 0 && !vector.elements);
    allocationFails = false;
    Close(&vector);

    status = 0;
    auto* heap = static_cast<Icu::Vector*>(_ZN6icu_687UMemorynwEm_nid_postfix(sizeof(Icu::Vector)));
    _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(heap, Delete, SameParity, 2, &status);
    Require(status == 0 && heap->capacity == 2 && heap->deleter == Delete && heap->comparer == SameParity);
    void* const stackId = _ZN6icu_686UStack16getStaticClassIDEv_nid_postfix();
    void* const vectorId = _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix();
    void* const integerId = _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
    Require(stackId != vectorId && stackId != integerId && vectorId != integerId);
    Require(reinterpret_cast<ClassId>(const_cast<void*>(heap->vtable[2]))(heap) == stackId);
    AddPointer(heap, Tagged(16), &status);
    AddPointer(heap, nullptr, &status);
    observed = heap;
    reinterpret_cast<Destructor>(const_cast<void*>(heap->vtable[1]))(heap);
    observed = nullptr;
    Require(deleted == std::vector<void*>{Tagged(16)} && classDuringDelete == vectorId && liveBlocks.empty());
    deleted.clear();
}

void TestCapacity() {
    std::int32_t status = 0;
    Icu::Vector vector;
    Fill(vector, {1, 2, 3, 4, 5, 6, 7, 8});
    AddInteger(&vector, 9, &status);
    Require(vector.capacity == 16 && vector.count == 9 && requestedBytes.back() == 128);
    Require(EnsureCapacity(&vector, 40, &status) == 1 && vector.capacity == 40);
    Require(EnsureCapacity(&vector, 40, nullptr) == 1);
    Require(EnsureCapacity(&vector, -1, &status) == 0 && status == IllegalArgument);
    status = 0;
    Require(EnsureCapacity(&vector, INT32_MAX / 8 + 1, &status) == 0 && status == IllegalArgument && vector.capacity == 40);
    status = 3;
    Require(EnsureCapacity(&vector, 41, &status) == 1 && status == 3 && vector.capacity == 80);
    allocationFails = true;
    Require(EnsureCapacity(&vector, 81, &status) == 0 && status == MemoryAllocation && vector.capacity == 80);
    allocationFails = false;
    Require(Integers(vector) == std::vector<std::int32_t>({1, 2, 3, 4, 5, 6, 7, 8, 9}));
    Close(&vector);
}

void TestElements() {
    std::int32_t status = 0;
    Icu::Vector vector;
    Fill(vector, {10, 20, 30});
    InsertInteger(&vector, 5, 0, &status);
    InsertPointer(&vector, Tagged(0x500000028), 4, &status);
    InsertInteger(&vector, 99, 6, &status);
    InsertInteger(&vector, 99, -1, &status);
    Require(status == 0 && Integers(vector) == std::vector<std::int32_t>({5, 10, 20, 30, 40}));
    Require(PointerAt(&vector, 4) == Tagged(0x500000028) && IntegerAt(&vector, 4) == 40);
    SetComparer(&vector, RecordEqual);
    Require(IndexOfInteger(&vector, 77, 2) == 2 && compared == std::vector<std::pair<void*, void*>>{{Tagged(77), Tagged(20)}});
    compared.clear();
    SetComparer(&vector, nullptr);
    Require(!PointerAt(&vector, 5) && !PointerAt(&vector, -1) && IntegerAt(&vector, 5) == 0);
    Require(_ZNK6icu_687UVectorixEi_nid_postfix(&vector, 1) == Tagged(10) && _ZNK6icu_687UVector12firstElementEv_nid_postfix(&vector) == Tagged(5));
    Require(_ZNK6icu_687UVector11lastElementEv_nid_postfix(&vector) == Tagged(0x500000028));
    Require(_ZNK6icu_687UVector12lastElementiEv_nid_postfix(&vector) == 40 && !_ZNK6icu_687UVector7isEmptyEv_nid_postfix(&vector));

    Require(IndexOfPointer(&vector, Tagged(40), 0) == -1 && IndexOfInteger(&vector, 40, 0) == 4 && IndexOfInteger(&vector, 40, 5) == -1);
    Icu::Element key{};
    key.pointer = Tagged(0x700000014);
    Require(_ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(&vector, key, 0, 0) == 2);
    Require(_ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(&vector, key, 0, 1) == -1);
    Require(_ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(&vector, key, 0, 2) == 2);
    Require(_ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(&vector, key, 0, 3) == -1);
    Require(SetComparer(&vector, SameParity) == nullptr && IndexOfInteger(&vector, 7, 0) == 0 && IndexOfInteger(&vector, 7, 1) == -1);
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, Tagged(2)) == 1 && SetComparer(&vector, nullptr) == SameParity);
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, Tagged(2)) == 0);

    void* array[6]{};
    array[5] = Tagged(1);
    Require(_ZNK6icu_687UVector7toArrayEPPv_nid_postfix(&vector, array) == array && array[0] == Tagged(5) && array[4] == Tagged(0x500000028));
    Require(array[5] == Tagged(1));

    Require(_ZN6icu_687UVector15orphanElementAtEi_nid_postfix(&vector, 1) == Tagged(10) && !_ZN6icu_687UVector15orphanElementAtEi_nid_postfix(&vector, 4));
    Require(Integers(vector) == std::vector<std::int32_t>({5, 20, 30, 40}));
    Close(&vector);
}

void TestDeleter() {
    std::int32_t status = 0;
    auto vector = Fresh<Icu::Vector>();
    NewOwning(&vector, Delete, nullptr, &status);
    for (std::uintptr_t value = 1; value <= 6; ++value) AddPointer(&vector, Tagged(value * 16), &status);
    SetPointer(&vector, Tagged(0x100), 0);
    SetInteger(&vector, -1, 1);
    SetPointer(&vector, nullptr, 2);
    SetPointer(&vector, Tagged(0x300), 2);
    SetPointer(&vector, Tagged(0x999), 6);
    Require(deleted == std::vector<void*>({Tagged(16), Tagged(32), Tagged(48)}) && vector.elements[1].pointer == Tagged(0xffffffff));
    deleted.clear();
    Require(!_ZN6icu_687UVector13removeElementEPv_nid_postfix(&vector, Tagged(7)) && _ZN6icu_687UVector13removeElementEPv_nid_postfix(&vector, Tagged(64)) == 1);
    _ZN6icu_687UVector15removeElementAtEi_nid_postfix(&vector, 9);
    _ZN6icu_687UVector15orphanElementAtEi_nid_postfix(&vector, 1);
    Require(deleted == std::vector<void*>{Tagged(64)} && vector.count == 4);
    deleted.clear();
    SetSize(&vector, 2, &status);
    Require(deleted == std::vector<void*>({Tagged(96), Tagged(80)}) && vector.count == 2);
    SetSize(&vector, -1, &status);
    SetSize(&vector, 700, &status);
    Require(status == 0 && vector.count == 700 && vector.capacity == 700);
    Require(std::all_of(vector.elements + 2, vector.elements + 700, [](const Icu::Element& element) { return !element.pointer; }));
    SetSize(&vector, INT32_MAX, &status);
    Require(status == IllegalArgument && vector.count == 700);
    deleted.clear();
    _ZN6icu_687UVector17removeAllElementsEv_nid_postfix(&vector);
    Require(deleted == std::vector<void*>({Tagged(0x100), Tagged(0x300)}) && vector.count == 0 && vector.capacity == 700);

    status = 0;
    AddPointer(&vector, Tagged(0x40), &status);
    AddInteger(&vector, 3, &status);
    Require(_ZN6icu_686UStack4pushEiR10UErrorCode_nid_postfix(&vector, 4, &status) == 4 && _ZNK6icu_686UStack6searchEPv_nid_postfix(&vector, Tagged(0x40)) == 3);
    Require(_ZNK6icu_686UStack6searchEPv_nid_postfix(&vector, Tagged(0x41)) == -1);
    deleted.clear();
    Require(_ZN6icu_686UStack4popiEv_nid_postfix(&vector) == 4 && _ZN6icu_686UStack3popEv_nid_postfix(&vector) == Tagged(3));
    Require(SetDeleter(&vector, nullptr) == Delete && _ZN6icu_686UStack3popEv_nid_postfix(&vector) == Tagged(0x40));
    Require(!_ZN6icu_686UStack3popEv_nid_postfix(&vector) && _ZN6icu_686UStack4popiEv_nid_postfix(&vector) == 0 && vector.count == 0);
    Require(deleted == std::vector<void*>({Tagged(4), Tagged(3)}));
    deleted.clear();
    Close(&vector);
}

void TestSets() {
    Icu::Vector first;
    Icu::Vector second;
    Fill(first, {1, 2, 3, 2, 5});
    Fill(second, {2, 3});
    const auto equal = _ZN6icu_687UVectoreqERKS0__nid_postfix;
    const auto equals = _ZNK6icu_687UVector6equalsERKS0__nid_postfix;
    const auto containsAll = _ZNK6icu_687UVector11containsAllERKS0__nid_postfix;
    const auto containsNone = _ZNK6icu_687UVector12containsNoneERKS0__nid_postfix;
    Require(containsAll(&first, &second) == 1 && containsAll(&second, &first) == 0 && containsNone(&first, &second) == 0);
    Require(_ZN6icu_687UVector9retainAllERKS0__nid_postfix(&first, &second) == 1 && Integers(first) == std::vector<std::int32_t>({2, 3, 2}));
    Require(_ZN6icu_687UVector9retainAllERKS0__nid_postfix(&first, &second) == 0);
    Require(_ZN6icu_687UVector9removeAllERKS0__nid_postfix(&first, &second) == 1 && Integers(first) == std::vector<std::int32_t>{2});
    Require(equal(&first, &second) == 0 && _ZN6icu_687UVectorneERKS0__nid_postfix(&first, &second) == 1 && equals(&first, &second) == 0);
    std::int32_t status = 0;
    AddInteger(&first, 4, &status);
    Require(equal(&first, &second) == 1 && equals(&first, &second) == 0);
    SetComparer(&first, SameParity);
    Require(equal(&first, &second) == 0 && _ZN6icu_687UVectorneERKS0__nid_postfix(&first, &second) == 1);
    SetComparer(&first, RecordEqual);
    Require(equals(&first, &second) == 1 && compared.size() == 2 && compared[1].first == second.elements + 1 && compared[1].second == Tagged(4));

    SetDeleter(&first, Delete);
    _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(&first, &second, AssignIncremented, &status);
    Require(status == 0 && Integers(first) == std::vector<std::int32_t>({3, 4}) && deleted == std::vector<void*>({Tagged(2), Tagged(4)}));
    deleted.clear();
    SetDeleter(&first, nullptr);
    Close(&first);
    Close(&second);

    Fill(first, {1, 2, 3});
    Fill(second, {});
    AddPointer(&second, Tagged(0x900000003), &status);
    Require(containsAll(&first, &second) == 1 && containsNone(&first, &second) == 0);
    Close(&second);
    Require(_ZN6icu_687UVector9removeAllERKS0__nid_postfix(&first, &first) == 1 && Integers(first) == std::vector<std::int32_t>{2});
    Close(&first);
}

void TestSorting() {
    std::int32_t status = 0;
    std::mt19937 random(68);
    for (const int size : {0, 1, 2, 7, 9, 40, 600}) {
        Icu::Vector vector;
        Icu::Vector32 vector32;
        Fill(vector, {});
        Fill(vector32, {});
        std::vector<std::int32_t> model;
        for (int index = 0; index < size; ++index) {
            const auto value = static_cast<std::int32_t>(random() % 50) - 25;
            model.push_back(value);
            _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(&vector, value, Descending, &status);
            _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&vector32, value, &status);
        }
        std::sort(model.begin(), model.end());
        Require(status == 0 && Integers(vector32) == model);
        std::reverse(model.begin(), model.end());
        Require(Integers(vector) == model);
        _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&vector, &status);
        std::reverse(model.begin(), model.end());
        Require(Integers(vector) == model);
        _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(&vector, Descending, &status);
        std::reverse(model.begin(), model.end());
        Require(status == 0 && Integers(vector) == model);
        Close(&vector);
        Close32(&vector32);
    }
    Icu::Vector vector;
    Fill(vector, {35, 12, 31, 18, 39, 4, 11, 7, 30, 1, 19});
    const int context = 77;
    const auto stable = _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix;
    stable(&vector, CompareTens, &context, &status);
    const std::vector<std::int32_t> sorted{4, 7, 1, 12, 18, 11, 19, 35, 31, 39, 30};
    Require(status == 0 && Integers(vector) == sorted);
    stable(&vector, nullptr, &context, &status);
    Require(status == IllegalArgument);
    _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&vector, &status);
    Require(Integers(vector) == sorted);
    status = 0;
    _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(&vector, 15, CompareTensDigit, &status);
    _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(&vector, Tagged(2), CompareTensDigit, &status);
    Require(status == 0 && Integers(vector) == std::vector<std::int32_t>({4, 7, 1, 2, 12, 18, 11, 19, 15, 35, 31, 39, 30}));
    Close(&vector);
}

void TestVector32() {
    std::int32_t status = 0;
    auto vector = Fresh<Icu::Vector32>();
    New32Sized(&vector, INT32_MAX, &status);
    Require(status == 0 && vector.capacity == 0 && vector.elements && vector.maxCapacity == 0);
    Require(Push32(&vector, 6, &status) == 6 && vector.capacity == 1 && vector.count == 1);
    Close32(&vector);
    Require(!vector.elements && liveBlocks.empty());

    status = 5;
    New32Sized(&vector, -1, &status);
    Require(status == 5 && vector.capacity == 8);
    const auto ensure = _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix;
    const auto expand = _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix;
    Require(ensure(&vector, 8, &status) == 1 && expand(&vector, 8, &status) == 0 && ensure(&vector, 9, &status) == 0 && status == 5);
    status = 0;
    Require(ensure(&vector, -1, &status) == 0 && status == IllegalArgument);
    status = 0;
    Require(expand(&vector, 9, &status) == 1 && vector.capacity == 16 && requestedBytes.back() == 64);
    Require(expand(&vector, INT32_MAX / 4 + 1, &status) == 0 && status == IllegalArgument && vector.capacity == 16);

    status = 0;
    const auto limit = _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix;
    for (std::int32_t value = 0; value < 12; ++value) Push32(&vector, value * 3, &status);
    limit(&vector, INT32_MAX);
    Require(vector.maxCapacity == 0);
    limit(&vector, 20);
    Require(vector.maxCapacity == 20 && vector.capacity == 16);
    Require(ensure(&vector, 17, &status) == 1 && vector.capacity == 20 && ensure(&vector, 21, &status) == 0 && status == BufferOverflow);
    limit(&vector, 5);
    Require(vector.capacity == 5 && vector.count == 5 && Integers(vector) == std::vector<std::int32_t>({0, 3, 6, 9, 12}));
    status = 0;
    Require(Push32(&vector, 15, &status) == 15 && status == BufferOverflow && vector.count == 5);
    const auto resize = _ZN6icu_689UVector327setSizeEi_nid_postfix;
    resize(&vector, 6);
    Require(vector.count == 5);
    limit(&vector, -3);
    Require(vector.maxCapacity == 0);
    resize(&vector, 2000);
    Require(vector.count == 2000 && std::all_of(vector.elements + 5, vector.elements + 2000, [](std::int32_t value) { return value == 0; }));
    resize(&vector, 4);
    resize(&vector, -4);
    status = 0;
    const auto insert = _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix;
    insert(&vector, 1, 1, &status);
    insert(&vector, 2, 5, &status);
    insert(&vector, 7, 7, &status);
    insert(&vector, 7, -1, &status);
    _ZN6icu_689UVector3212setElementAtEii_nid_postfix(&vector, 8, 0);
    _ZN6icu_689UVector3212setElementAtEii_nid_postfix(&vector, 8, 6);
    Require(status == 0 && Integers(vector) == std::vector<std::int32_t>({8, 1, 3, 6, 9, 2}) && _ZNK6icu_689UVector324sizeEv_nid_postfix(&vector) == 6);
    Require(_ZNK6icu_689UVector3212lastElementiEv_nid_postfix(&vector) == 2 && !_ZNK6icu_689UVector325emptyEv_nid_postfix(&vector));
    const auto indexOf = _ZNK6icu_689UVector327indexOfEii_nid_postfix;
    Require(indexOf(&vector, 6, 0) == 3 && indexOf(&vector, 6, 4) == -1 && indexOf(&vector, 5, 0) == -1);

    Icu::Vector32 other;
    Fill(other, {3, 9});
    Require(_ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(&vector, &other) == 1 && _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(&other, &vector) == 0);
    Require(_ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(&vector, &other) == 0);
    Require(_ZN6icu_689UVector329removeAllERKS0__nid_postfix(&vector, &other) == 1 && Integers(vector) == std::vector<std::int32_t>({8, 1, 6, 2}));
    Require(_ZN6icu_689UVector329removeAllERKS0__nid_postfix(&vector, &other) == 0 && _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(&vector, &other) == 1);
    _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(&vector, &other, &status);
    Require(_ZN6icu_689UVector32eqERKS0__nid_postfix(&vector, &other) == 1 && _ZN6icu_689UVector32neERKS0__nid_postfix(&vector, &other) == 0);
    _ZN6icu_689UVector3212setElementAtEii_nid_postfix(&vector, 4, 0);
    Require(_ZNK6icu_689UVector326equalsERKS0__nid_postfix(&vector, &other) == 0);
    Require(_ZN6icu_689UVector329retainAllERKS0__nid_postfix(&vector, &other) == 1 && Integers(vector) == std::vector<std::int32_t>{9});

    Icu::Vector32 unsorted;
    Fill(unsorted, {5, 5, 1});
    _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(&unsorted, 5, &status);
    Require(Integers(unsorted) == std::vector<std::int32_t>({5, 5, 1, 5}));
    Close32(&unsorted);

    const auto remove = _ZN6icu_689UVector3215removeElementAtEi_nid_postfix;
    remove(&vector, -1);
    Require(vector.count == 1);
    remove(&vector, 30);
    Require(vector.count == 0 && _ZNK6icu_689UVector325emptyEv_nid_postfix(&vector) == 1 && _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(&vector) == 0);
    remove(&vector, 0);
    Require(vector.count == -1);
    _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(&vector);
    Require(vector.count == 0);

    allocationFails = true;
    auto failed = Fresh<Icu::Vector32>();
    New32(&failed, &status);
    Require(status == MemoryAllocation && failed.capacity == 0 && !failed.elements);
    status = 0;
    const std::int32_t capacity = vector.capacity;
    Require(expand(&vector, capacity + 1, &status) == 0 && status == MemoryAllocation && vector.capacity == capacity);
    limit(&vector, 1);
    Require(vector.maxCapacity == 1 && vector.capacity == capacity);
    allocationFails = false;
    Close32(&vector);
    status = 0;
    vector.maxCapacity = 5;
    _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(&vector, 6, &status);
    Require(status == 0 && vector.capacity == 5 && requestedBytes.back() == 20);
    Close32(&failed);
    Close32(&other);
    Close32(&vector);
}

void TestLongShifts() {
    std::int32_t status = 0;
    std::mt19937 random(682);
    Icu::Vector vector;
    Icu::Vector32 vector32;
    Fill(vector, {});
    Fill(vector32, {});
    std::vector<std::int32_t> model;
    for (int step = 0; step < 6000; ++step) {
        const auto position = static_cast<std::int32_t>(random() % (model.size() + 1));
        if (random() % 4 != 0) {
            const auto value = static_cast<std::int32_t>(random());
            InsertInteger(&vector, value, position, &status);
            _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(&vector32, value, position, &status);
            model.insert(model.begin() + position, value);
        } else if (position < static_cast<std::int32_t>(model.size())) {
            _ZN6icu_687UVector15removeElementAtEi_nid_postfix(&vector, position);
            _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(&vector32, position);
            model.erase(model.begin() + position);
        }
    }
    Require(status == 0 && model.size() > 2500 && Integers(vector) == model && Integers(vector32) == model);
    Require(IndexOfInteger(&vector, model.back(), 5) == static_cast<std::int32_t>(std::find(model.begin() + 5, model.end(), model.back()) - model.begin()));
    Close(&vector);
    Close32(&vector32);
}

void TestFaults() {
    std::int32_t status = 0;
    RequireFault([&] { New(nullptr, &status); });
    auto vector = Fresh<Icu::Vector>();
    RequireFault([&] { New(&vector, nullptr); });
    RequireFault([&] { PointerAt(nullptr, 0); });
    RequireFault([&] { Close(nullptr); });
    RequireFault([&] { _ZNK6icu_689UVector324sizeEv_nid_postfix(nullptr); });

    Fill(vector, {1, 2});
    RequireFault([&] { EnsureCapacity(&vector, -1, nullptr); });
    RequireFault([&] { _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&vector, nullptr); });
    RequireFault([&] { _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(&vector, nullptr, &status); });
    RequireFault([&] { _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(&vector, nullptr, nullptr, &status); });
    RequireFault([&] { _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(&vector, &vector, nullptr, &status); });
    RequireFault([&] { _ZNK6icu_687UVector7toArrayEPPv_nid_postfix(&vector, nullptr); });
    RequireFault([&] { _ZN6icu_687UVectoreqERKS0__nid_postfix(&vector, nullptr); });
    Icu::Element* const elements = vector.elements;
    vector.elements = reinterpret_cast<Icu::Element*>(std::uintptr_t{0x10});
    for (const std::int32_t count : {2, 8, 9, 40}) {
        vector.count = count;
        for (const bool stable : {false, true}) {
            RequireFault([&] {
                if (stable) _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(&vector, AlwaysLess, nullptr, &status);
                else _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(&vector, &status);
            });
        }
    }
    vector.count = 2;
    vector.elements = nullptr;
    RequireFault([&] { PointerAt(&vector, 0); });
    RequireFault([&] { IndexOfInteger(&vector, 1, 0); });
    Require(!PointerAt(&vector, 2) && IndexOfInteger(&vector, 1, 2) == -1);
    vector.elements = elements;
    Close(&vector);

    Icu::Vector32 vector32;
    Fill(vector32, {});
    Require(Push32(&vector32, 1, nullptr) == 1);
    RequireFault([&] { _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(&vector32, 1, nullptr); });
    Close32(&vector32);
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    TestConstruction();
    TestCapacity();
    TestElements();
    TestDeleter();
    TestSets();
    TestSorting();
    TestVector32();
    TestLongShifts();
    TestFaults();
    Require(liveBlocks.empty() && deleted.empty());
}
