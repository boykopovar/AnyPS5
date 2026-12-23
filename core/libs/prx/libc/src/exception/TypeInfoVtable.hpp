#pragma once

#include "prx/libc/include/exceptions/Runtime.hpp"
#include <cstddef>

namespace LibcException {

struct TypeInfoVtable {
    std::ptrdiff_t offset;
    const void* type;
    void (APS5_VABI *destroy)(std::type_info*);
    void (APS5_VABI *deleteObject)(std::type_info*);
    bool (APS5_VABI *isPointer)(const std::type_info*);
    bool (APS5_VABI *isFunction)(const std::type_info*);
    bool (APS5_VABI *catchType)(const std::type_info*, const std::type_info*, void**, unsigned);
    decltype(&UpcastTypeInfo) upcast;
    decltype(&UpcastTypeInfoResult) upcastResult;
    decltype(&DynamicCastTypeInfo) dynamicCast;
    __cxxabiv1::__class_type_info::__sub_kind (APS5_VABI *findPublic)(
        const __cxxabiv1::__class_type_info*, std::ptrdiff_t, const void*,
        const __cxxabiv1::__class_type_info*, const void*);
};

}
