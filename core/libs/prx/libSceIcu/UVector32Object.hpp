#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {

struct UVector32Object {
    const void* vtable;
    std::int32_t count;
    std::int32_t capacity;
    std::int32_t maxCapacity;
    std::int32_t* elements;
};

}

extern "C" {
std::int32_t APS5_VABI _ZNK6icu_689UVector324sizeEv_nid_postfix(const Icu::UVector32Object* self);
std::int32_t APS5_VABI _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(const Icu::UVector32Object* self);
std::int8_t APS5_VABI _ZN6icu_689UVector32neERKS0__nid_postfix(Icu::UVector32Object* self, const Icu::UVector32Object* other);
std::int8_t APS5_VABI _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(Icu::UVector32Object* self, std::int32_t minimumCapacity, std::int32_t* status);
std::int32_t APS5_VABI _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Icu::UVector32Object* self, std::int32_t value, std::int32_t* status);
}
