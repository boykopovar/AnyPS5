#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {

struct Vector32Object {
    const void* const* vtable;
    std::int32_t count;
    std::int32_t capacity;
    std::int32_t maxCapacity;
    std::int32_t* elements;
};

} // namespace Icu

extern "C" {
void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(void* self);
void* APS5_VABI _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
void* APS5_VABI _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(const void*);
void APS5_VABI _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(void* self, const void* other, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_689UVector32eqERKS0__nid_postfix(void* self, const void* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector326equalsERKS0__nid_postfix(const void* self, const void* other);
void APS5_VABI _ZN6icu_689UVector3212setElementAtEii_nid_postfix(void* self, std::int32_t value, std::int32_t index);
void APS5_VABI _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t index, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_689UVector327indexOfEii_nid_postfix(const void* self, std::int32_t value, std::int32_t startIndex);
std::int8_t APS5_VABI _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(const void* self, const void* other);
std::int8_t APS5_VABI _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(const void* self, const void* other);
std::int8_t APS5_VABI _ZN6icu_689UVector329removeAllERKS0__nid_postfix(void* self, const void* other);
std::int8_t APS5_VABI _ZN6icu_689UVector329retainAllERKS0__nid_postfix(void* self, const void* other);
void APS5_VABI _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(void* self, std::int32_t index);
void APS5_VABI _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(void* self);
std::int8_t APS5_VABI _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(void* self, std::int32_t minimumCapacity, std::int32_t* status);
void APS5_VABI _ZN6icu_689UVector327setSizeEi_nid_postfix(void* self, std::int32_t size);
void APS5_VABI _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(void* self, std::int32_t limit);
void APS5_VABI _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t* status);
}
