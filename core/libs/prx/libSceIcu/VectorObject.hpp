#pragma once
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

using ElementDeleter = void (APS5_VABI*)(void*);
using ElementsAreEqual = std::int8_t (APS5_VABI*)(Element, Element);
using ElementComparator = std::int8_t (APS5_VABI*)(Element, Element);
using ElementAssigner = void (APS5_VABI*)(Element*, Element*);
using ArrayComparator = std::int32_t (APS5_VABI*)(const void*, const void*, const void*);

struct Vector {
    const void* const* vtable;
    std::int32_t count;
    std::int32_t capacity;
    Element* elements;
    ElementDeleter deleter;
    ElementsAreEqual comparer;
};

struct Vector32 {
    const void* const* vtable;
    std::int32_t count;
    std::int32_t capacity;
    std::int32_t maxCapacity;
    std::int32_t* elements;
};

static_assert(sizeof(Element) == 8);
static_assert(sizeof(Vector) == 40);
static_assert(offsetof(Vector, count) == 8);
static_assert(offsetof(Vector, elements) == 16);
static_assert(offsetof(Vector, comparer) == 32);
static_assert(sizeof(Vector32) == 32);
static_assert(offsetof(Vector32, maxCapacity) == 16);
static_assert(offsetof(Vector32, elements) == 24);

} // namespace Icu

extern "C" {
void APS5_VABI _ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC2ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC1EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVectorD0Ev_nid_postfix(Icu::Vector* self);
void APS5_VABI _ZN6icu_687UVectorD1Ev_nid_postfix(Icu::Vector* self);
void APS5_VABI _ZN6icu_687UVectorD2Ev_nid_postfix(Icu::Vector* self);
void APS5_VABI _ZN6icu_687UVector5_initEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status);
void* APS5_VABI _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix();
void* APS5_VABI _ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix(const Icu::Vector* self);
void APS5_VABI _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, const Icu::Vector* other, Icu::ElementAssigner assigner, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_687UVectoreqERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other);
std::int8_t APS5_VABI _ZN6icu_687UVectorneERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other);
std::int8_t APS5_VABI _ZNK6icu_687UVector6equalsERKS0__nid_postfix(const Icu::Vector* self, const Icu::Vector* other);
void APS5_VABI _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(Icu::Vector* self, void* object, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector12setElementAtEPvi_nid_postfix(Icu::Vector* self, void* object, std::int32_t index);
void APS5_VABI _ZN6icu_687UVector12setElementAtEii_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t index);
void APS5_VABI _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix(Icu::Vector* self, void* object, std::int32_t index, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t index, std::int32_t* status);
void* APS5_VABI _ZNK6icu_687UVector9elementAtEi_nid_postfix(const Icu::Vector* self, std::int32_t index);
std::int32_t APS5_VABI _ZNK6icu_687UVector10elementAtiEi_nid_postfix(const Icu::Vector* self, std::int32_t index);
void* APS5_VABI _ZNK6icu_687UVectorixEi_nid_postfix(const Icu::Vector* self, std::int32_t index);
void* APS5_VABI _ZNK6icu_687UVector12firstElementEv_nid_postfix(const Icu::Vector* self);
void* APS5_VABI _ZNK6icu_687UVector11lastElementEv_nid_postfix(const Icu::Vector* self);
std::int32_t APS5_VABI _ZNK6icu_687UVector12lastElementiEv_nid_postfix(const Icu::Vector* self);
std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfEPvi_nid_postfix(const Icu::Vector* self, void* object, std::int32_t startIndex);
std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfEii_nid_postfix(const Icu::Vector* self, std::int32_t integer, std::int32_t startIndex);
std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(const Icu::Vector* self, Icu::Element key, std::int32_t startIndex, std::int8_t hint);
std::int8_t APS5_VABI _ZNK6icu_687UVector8containsEPv_nid_postfix(const Icu::Vector* self, void* object);
std::int8_t APS5_VABI _ZNK6icu_687UVector11containsAllERKS0__nid_postfix(const Icu::Vector* self, const Icu::Vector* other);
std::int8_t APS5_VABI _ZNK6icu_687UVector12containsNoneERKS0__nid_postfix(const Icu::Vector* self, const Icu::Vector* other);
std::int8_t APS5_VABI _ZN6icu_687UVector9removeAllERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other);
std::int8_t APS5_VABI _ZN6icu_687UVector9retainAllERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other);
void* APS5_VABI _ZN6icu_687UVector15orphanElementAtEi_nid_postfix(Icu::Vector* self, std::int32_t index);
void APS5_VABI _ZN6icu_687UVector15removeElementAtEi_nid_postfix(Icu::Vector* self, std::int32_t index);
std::int8_t APS5_VABI _ZN6icu_687UVector13removeElementEPv_nid_postfix(Icu::Vector* self, void* object);
void APS5_VABI _ZN6icu_687UVector17removeAllElementsEv_nid_postfix(Icu::Vector* self);
std::int8_t APS5_VABI _ZNK6icu_687UVector7isEmptyEv_nid_postfix(const Icu::Vector* self);
std::int8_t APS5_VABI _ZN6icu_687UVector14ensureCapacityEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t minimumCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t newSize, std::int32_t* status);
void** APS5_VABI _ZNK6icu_687UVector7toArrayEPPv_nid_postfix(const Icu::Vector* self, void** result);
Icu::ElementDeleter APS5_VABI _ZN6icu_687UVector10setDeleterEPFvPvE_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter);
Icu::ElementsAreEqual APS5_VABI _ZN6icu_687UVector11setComparerEPFa8UElementS1_E_nid_postfix(Icu::Vector* self, Icu::ElementsAreEqual comparer);
void APS5_VABI _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(Icu::Vector* self, void* object, Icu::ElementComparator compare, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, Icu::ElementComparator compare, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector12sortedInsertE8UElementPFaS1_S1_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::Element element, Icu::ElementComparator compare, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementComparator compare, std::int32_t* status);
void APS5_VABI _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ArrayComparator compare, const void* context, std::int32_t* status);

void APS5_VABI _ZN6icu_686UStackC1ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC2ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC1EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC2EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_686UStackD0Ev_nid_postfix(Icu::Vector* self);
void APS5_VABI _ZN6icu_686UStackD1Ev_nid_postfix(Icu::Vector* self);
void APS5_VABI _ZN6icu_686UStackD2Ev_nid_postfix(Icu::Vector* self);
void* APS5_VABI _ZN6icu_686UStack16getStaticClassIDEv_nid_postfix();
void* APS5_VABI _ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix(const Icu::Vector* self);
void* APS5_VABI _ZN6icu_686UStack3popEv_nid_postfix(Icu::Vector* self);
std::int32_t APS5_VABI _ZN6icu_686UStack4popiEv_nid_postfix(Icu::Vector* self);
std::int32_t APS5_VABI _ZN6icu_686UStack4pushEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_686UStack6searchEPv_nid_postfix(const Icu::Vector* self, void* object);

void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(Icu::Vector32* self);
void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(Icu::Vector32* self);
void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(Icu::Vector32* self);
void APS5_VABI _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status);
void* APS5_VABI _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
void* APS5_VABI _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(const Icu::Vector32* self);
void APS5_VABI _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(Icu::Vector32* self, const Icu::Vector32* other, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_689UVector32eqERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other);
std::int8_t APS5_VABI _ZN6icu_689UVector32neERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector326equalsERKS0__nid_postfix(const Icu::Vector32* self, const Icu::Vector32* other);
void APS5_VABI _ZN6icu_689UVector3212setElementAtEii_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t index);
void APS5_VABI _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t index, std::int32_t* status);
std::int32_t APS5_VABI _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(const Icu::Vector32* self);
std::int32_t APS5_VABI _ZNK6icu_689UVector327indexOfEii_nid_postfix(const Icu::Vector32* self, std::int32_t element, std::int32_t startIndex);
std::int8_t APS5_VABI _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(const Icu::Vector32* self, const Icu::Vector32* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(const Icu::Vector32* self, const Icu::Vector32* other);
std::int8_t APS5_VABI _ZN6icu_689UVector329removeAllERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other);
std::int8_t APS5_VABI _ZN6icu_689UVector329retainAllERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other);
void APS5_VABI _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(Icu::Vector32* self, std::int32_t index);
void APS5_VABI _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(Icu::Vector32* self);
std::int32_t APS5_VABI _ZNK6icu_689UVector324sizeEv_nid_postfix(const Icu::Vector32* self);
std::int8_t APS5_VABI _ZNK6icu_689UVector325emptyEv_nid_postfix(const Icu::Vector32* self);
std::int8_t APS5_VABI _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t minimumCapacity, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t minimumCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(Icu::Vector32* self, std::int32_t limit);
void APS5_VABI _ZN6icu_689UVector327setSizeEi_nid_postfix(Icu::Vector32* self, std::int32_t newSize);
void APS5_VABI _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t* status);
}
