#pragma once

#include "prx/libc/include/General.hpp"

#include <type_traits>

namespace NKWebKit {

template<typename T>
T LoadGuest(const T* source, const char* function) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(T))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template<typename T>
void StoreGuest(T* destination, const T& value, const char* function) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(T))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

}  // namespace NKWebKit
