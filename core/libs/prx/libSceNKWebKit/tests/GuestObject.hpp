#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace NKWebKit::Tests {

inline void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "%s check failed at line %u\n", location.file_name(), location.line());
        std::abort();
    }
}

template<class Function> void RequireInvalidArgument(Function function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, location);
}

constexpr unsigned char Untouched = 0xa5;

template<std::size_t Size> struct GuestObject {
    alignas(16) std::array<unsigned char, Size> bytes;

    GuestObject() { bytes.fill(Untouched); }
    void* Data() { return bytes.data(); }

    template<class T> void Put(std::size_t offset, const T& value) { std::memcpy(bytes.data() + offset, &value, sizeof(T)); }
    template<class T> T Get(std::size_t offset) const {
        T value;
        std::memcpy(&value, bytes.data() + offset, sizeof(T));
        return value;
    }
};

template<std::size_t Size>
bool OnlyChanged(const GuestObject<Size>& before, const GuestObject<Size>& after, std::size_t offset, std::size_t length) {
    for (std::size_t i = 0; i < Size; ++i)
        if ((i < offset || i >= offset + length) && before.bytes[i] != after.bytes[i]) return false;
    return true;
}

}
