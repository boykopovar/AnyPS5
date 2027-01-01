#pragma once
#include "prx/libc/include/General.hpp"
#include <cstdint>

namespace Icu {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidCharacter = 10;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t UnsupportedError = 16;
constexpr std::int32_t NotTerminated = -124;

inline void RequireStatus(const std::int32_t* status) {
    if (!status) NotImplemented_nid_no_patch("libSceIcu: null UErrorCode");
}

inline bool Failure(const std::int32_t* status) {
    RequireStatus(status);
    std::int32_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, status, sizeof(value))) GuestFault_nid_no_patch("libSceIcu: unreadable UErrorCode");
    return value > 0;
}

template<class T>
void Terminate(T* destination, std::int32_t capacity, std::int32_t length, std::int32_t* status) {
    RequireStatus(status);
    std::int32_t current = 0;
    if (!GuestCopyIn_nid_no_patch(&current, status, sizeof(current))) GuestFault_nid_no_patch("libSceIcu: unreadable UErrorCode");
    if (current > 0 || length < 0) return;
    if (length < capacity) {
        const T terminator = 0;
        if (!GuestCopyOut_nid_no_patch(destination + length, &terminator, sizeof(terminator)))
            GuestFault_nid_no_patch("libSceIcu: unwritable output buffer");
        if (current == NotTerminated) {
            const std::int32_t ok = 0;
            if (!GuestCopyOut_nid_no_patch(status, &ok, sizeof(ok))) GuestFault_nid_no_patch("libSceIcu: unwritable UErrorCode");
        }
    } else {
        const std::int32_t next = length == capacity ? NotTerminated : BufferOverflow;
        if (!GuestCopyOut_nid_no_patch(status, &next, sizeof(next))) GuestFault_nid_no_patch("libSceIcu: unwritable UErrorCode");
    }
}

inline bool Surrogate(std::int32_t value) {
    return (static_cast<std::uint32_t>(value) & 0xfffff800u) == 0xd800u;
}

inline std::int32_t Checked(std::int64_t length) {
    if (length > INT32_MAX) NotImplemented_nid_no_patch("libSceIcu: length exceeds INT32_MAX");
    return static_cast<std::int32_t>(length);
}

}
