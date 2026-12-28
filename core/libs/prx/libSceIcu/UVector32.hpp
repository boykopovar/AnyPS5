#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct UVector32 {
    const void* const* vtable;
    std::int32_t count;
    std::int32_t capacity;
    std::int32_t maxCapacity;
    std::int32_t* elements;
};

static_assert(sizeof(UVector32) == 32 && offsetof(UVector32, count) == 8 && offsetof(UVector32, maxCapacity) == 16 && offsetof(UVector32, elements) == 24);

}

extern "C" {

void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(Icu::UVector32* self);
void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(Icu::UVector32* self);
void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(Icu::UVector32* self);
const void* APS5_VABI _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
const void* APS5_VABI _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(const Icu::UVector32* self);
void APS5_VABI _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(Icu::UVector32* self, const Icu::UVector32* other, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_689UVector32eqERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other);
std::int8_t APS5_VABI _ZN6icu_689UVector32neERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector326equalsERKS0__nid_postfix(const Icu::UVector32* self, const Icu::UVector32* other);
void APS5_VABI _ZN6icu_689UVector3212setElementAtEii_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t index);
void APS5_VABI _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t index, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t* status);
std::int32_t APS5_VABI _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(Icu::UVector32* self, std::int32_t index);
void APS5_VABI _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(Icu::UVector32* self);
std::int8_t APS5_VABI _ZN6icu_689UVector329removeAllERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other);
std::int8_t APS5_VABI _ZN6icu_689UVector329retainAllERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(const Icu::UVector32* self, const Icu::UVector32* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(const Icu::UVector32* self, const Icu::UVector32* other);
std::int32_t APS5_VABI _ZNK6icu_689UVector327indexOfEii_nid_postfix(const Icu::UVector32* self, std::int32_t element, std::int32_t start);
std::int32_t APS5_VABI _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(const Icu::UVector32* self);
std::int32_t APS5_VABI _ZNK6icu_689UVector324sizeEv_nid_postfix(const Icu::UVector32* self);
std::int8_t APS5_VABI _ZNK6icu_689UVector325emptyEv_nid_postfix(const Icu::UVector32* self);
std::int8_t APS5_VABI _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t minimum, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t minimum, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(Icu::UVector32* self, std::int32_t limit);
void APS5_VABI _ZN6icu_689UVector327setSizeEi_nid_postfix(Icu::UVector32* self, std::int32_t size);

}
