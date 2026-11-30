#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace NKWebKit::WebKitMember {

inline unsigned char* Address(const void* object, std::size_t offset) {
    if (!object) throw std::invalid_argument("libSceNKWebKit: null WebKit object");
    return static_cast<unsigned char*>(const_cast<void*>(object)) + offset;
}

template<typename T> T Load(const void* object, std::size_t offset) {
    T value;
    std::memcpy(&value, Address(object, offset), sizeof(T));
    return value;
}

template<typename T> void Store(void* object, std::size_t offset, const T& value) {
    std::memcpy(Address(object, offset), &value, sizeof(T));
}

inline bool Bit(const void* object, std::size_t offset, std::uint8_t mask) {
    return (Load<std::uint8_t>(object, offset) & mask) != 0;
}

inline void SetBit(void* object, std::size_t offset, std::uint8_t mask, bool value) {
    const auto byte = Load<std::uint8_t>(object, offset);
    Store(object, offset, static_cast<std::uint8_t>(value ? byte | mask : byte & ~mask));
}

struct Vector {
    void* buffer;
    std::uint32_t capacity;
    std::uint32_t size;
};

inline void SwapVectors(void* first, std::size_t firstOffset, void* second, std::size_t secondOffset) {
    const auto a = Load<Vector>(first, firstOffset);
    const auto b = Load<Vector>(second, secondOffset);
    Store(first, firstOffset, b);
    Store(second, secondOffset, a);
}

inline void* TakePointer(void* source, std::size_t offset) {
    void* const pointer = Load<void*>(source, offset);
    Store<void*>(source, offset, nullptr);
    return pointer;
}

}
