#pragma once

#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>

template<typename T>
class CutGuest {
public:
    CutGuest() = default;
    explicit CutGuest(const T& value) { std::memcpy(Bytes(), static_cast<const void*>(&value), Size); }

    T* Get() { return reinterpret_cast<T*>(Bytes()); }
    T& operator*() { return *Get(); }
    bool IsUntouched() {
        return std::all_of(Bytes(), Bytes() + Size, [](unsigned char byte) { return byte == 0xAA; });
    }

private:
    static constexpr std::size_t Size = sizeof(T) - alignof(T);

    unsigned char* Bytes() { return m_pages.LastBytes(Size); }

    GuestPages m_pages;
};

template<typename TFunction>
bool RefusesGuest(TFunction&& function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}
