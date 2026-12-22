#pragma once
#include "prx/libSceIcu/HashTable.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {

struct UVectorObject {
    const void* vtable;
    std::int32_t count;
    std::int32_t capacity;
    Element* elements;
    GuestUObjectDeleter deleter;
    UValueComparator comparer;
};

}

extern "C" {
std::int8_t APS5_VABI _ZNK6icu_687UVector7isEmptyEv_nid_postfix(const Icu::UVectorObject* self);
void* APS5_VABI _ZNK6icu_687UVectorixEi_nid_postfix(const Icu::UVectorObject* self, std::int32_t index);
void* APS5_VABI _ZNK6icu_687UVector11lastElementEv_nid_postfix(const Icu::UVectorObject* self);
std::int32_t APS5_VABI _ZNK6icu_687UVector12lastElementiEv_nid_postfix(const Icu::UVectorObject* self);
std::int8_t APS5_VABI _ZNK6icu_687UVector8containsEPv_nid_postfix(const Icu::UVectorObject* self, void* object);
std::int8_t APS5_VABI _ZN6icu_687UVectorneERKS0__nid_postfix(Icu::UVectorObject* self, const Icu::UVectorObject* other);
}
