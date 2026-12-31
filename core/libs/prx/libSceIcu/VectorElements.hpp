#pragma once
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Icu::Elements {

constexpr std::size_t PageBytes = 4096;

template <typename T>
T* At(T* elements, std::int64_t index) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(elements) + static_cast<std::uintptr_t>(index) * sizeof(T));
}

template <typename T>
void Load(T* values, const T* source, std::size_t count, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(values, source, count * sizeof(T));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
}

template <typename T>
void Store(T* destination, const T* values, std::size_t count, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, values, count * sizeof(T));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
}

template <typename T>
T Get(const T* source, const char* caller) {
    T value{};
    Load(&value, source, 1, caller);
    return value;
}

template <typename T>
void Set(T* destination, const T& value, const char* caller) {
    Store(destination, &value, 1, caller);
}

template <typename TObject, typename TField>
auto* Field(TObject* object, TField std::remove_const_t<TObject>::*field, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    return &(object->*field);
}

template <typename TObject, typename TField>
TField Get(const TObject* object, TField TObject::*field, const char* caller) {
    return Get(Field(object, field, caller), caller);
}

template <typename TObject, typename TField>
void Set(TObject* object, TField TObject::*field, const std::type_identity_t<TField>& value, const char* caller) {
    Set(Field(object, field, caller), value, caller);
}

template <typename TFunction>
TFunction Callable(TFunction function, const char* caller) {
    if (!function) GuestFault_nid_no_patch(caller);
    return function;
}

template <typename T>
class Window {
public:
    Window(const T* elements, const char* caller) : elements(elements), caller(caller) {}

    const T& operator[](std::int64_t index) {
        if (index < first || index >= last) Fill(index);
        return values[static_cast<std::size_t>(index - first)];
    }

private:
    void Fill(std::int64_t index) {
        const T* source = At(elements, index);
        const std::size_t toPageEnd = (PageBytes - reinterpret_cast<std::uintptr_t>(source) % PageBytes) / sizeof(T);
        const std::size_t count = std::max<std::size_t>(toPageEnd, 1);
        Load(values.data(), source, count, caller);
        first = index;
        last = index + static_cast<std::int64_t>(count);
    }

    const T* elements;
    const char* caller;
    std::array<T, PageBytes / sizeof(T)> values;
    std::int64_t first = 0;
    std::int64_t last = 0;
};

template <typename T>
void Move(T* destination, const T* source, std::int64_t count, const char* caller) {
    std::array<T, PageBytes / sizeof(T)> chunk;
    const auto limit = static_cast<std::int64_t>(chunk.size());
    const bool backwards = reinterpret_cast<std::uintptr_t>(destination) > reinterpret_cast<std::uintptr_t>(source);
    for (std::int64_t done = 0; done < count;) {
        const std::int64_t take = std::min(count - done, limit);
        const std::int64_t position = backwards ? count - done - take : done;
        Load(chunk.data(), At(source, position), static_cast<std::size_t>(take), caller);
        Store(At(destination, position), chunk.data(), static_cast<std::size_t>(take), caller);
        done += take;
    }
}

template <typename T>
void Clear(T* destination, std::int64_t count, const char* caller) {
    const std::array<T, PageBytes / sizeof(T)> zeros{};
    for (std::int64_t done = 0; done < count;) {
        const std::int64_t take = std::min(count - done, static_cast<std::int64_t>(zeros.size()));
        Store(At(destination, done), zeros.data(), static_cast<std::size_t>(take), caller);
        done += take;
    }
}

} // namespace Icu::Elements
