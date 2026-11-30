#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace NKWebKit::FieldAccess {

struct IntPoint {
    int x;
    int y;
};

struct IntSize {
    int width;
    int height;
};

struct IntRect {
    IntPoint location;
    IntSize size;
};

static_assert(sizeof(IntRect) == 16);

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

inline void* LoadPointer(const void* object, std::size_t offset) {
    return Load<void*>(object, offset);
}

inline bool LoadBool(const void* object, std::size_t offset) {
    return Load<std::uint8_t>(object, offset) != 0;
}

inline bool Bit(const void* object, std::size_t offset, std::uint8_t mask) {
    return (Load<std::uint8_t>(object, offset) & mask) != 0;
}

inline void Ref(void* object) {
    if (object) Store(object, 0, Load<std::uint32_t>(object, 0) + 1);
}

constexpr std::size_t VectorBuffer = 0;
constexpr std::size_t VectorCapacity = 8;
constexpr std::size_t VectorSize = 12;

inline unsigned HashTableKeyCount(const void* table) {
    if (!table) return 0;
    return Load<std::uint32_t>(static_cast<const unsigned char*>(table) - 3 * sizeof(unsigned), 0);
}

inline std::uint64_t StrongValue(const void* object, std::size_t offset) {
    const void* slot = LoadPointer(object, offset);
    return slot ? Load<std::uint64_t>(slot, 0) : 0;
}

inline void* WeakPointer(const void* object, std::size_t offset) {
    const void* impl = LoadPointer(object, offset);
    return impl ? LoadPointer(impl, 8) : nullptr;
}

}
