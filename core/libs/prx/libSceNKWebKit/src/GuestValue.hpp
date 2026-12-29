#pragma once

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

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

inline bool IsWritableGuest(void* pointer, std::size_t size) {
    const GuestArena::HostWrite guard(pointer, size);
    return guard.Open() && GuestWritable_nid_no_patch(pointer, size);
}

inline void RequireWritableGuest(void* pointer, std::size_t size, const char* function) {
    if (!IsWritableGuest(pointer, size)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

inline void RequireReadableGuest(const void* pointer, std::size_t size, const char* function) {
    if (!GuestReadable_nid_no_patch(pointer, size)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template<typename T>
T& CheckedGuest(T* object, const char* function) {
    if constexpr (std::is_const_v<T>) RequireReadableGuest(object, sizeof(T), function);
    else RequireWritableGuest(object, sizeof(T), function);
    return *object;
}

template<typename T>
class LoadedGuest {
public:
    LoadedGuest(const void* object, const char* function, std::size_t size = sizeof(T)) {
        if (!GuestCopyIn_nid_no_patch(m_bytes, object, size)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        if constexpr (requires(const T& value) { value.RequireStorage(function); }) (**this).RequireStorage(function);
    }
    LoadedGuest(const LoadedGuest&) = delete;
    LoadedGuest& operator=(const LoadedGuest&) = delete;

    T& operator*() { return *std::launder(reinterpret_cast<T*>(m_bytes)); }
    T* operator->() { return &**this; }

private:
    alignas(T) std::byte m_bytes[sizeof(T)]{};
};

template<typename T, typename... TArguments>
void ConstructGuest(void* destination, const char* function, TArguments&&... arguments) {
    struct Storage {
        alignas(T) std::byte bytes[sizeof(T)];
    };
    struct Destroy {
        void operator()(T* object) const { object->~T(); }
    };
    Storage storage{};
    std::unique_ptr<T, Destroy> object(::new (storage.bytes) T(std::forward<TArguments>(arguments)...));
    StoreGuest(static_cast<Storage*>(destination), storage, function);
    static_cast<void>(object.release());
}

}  // namespace NKWebKit
