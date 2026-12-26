#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"

namespace {

void CopyUnits(std::uint16_t* destination, const std::uint16_t* source, std::size_t count, const char* caller) {
    const int saved = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, count * sizeof(std::uint16_t));
    errno = saved;
    if (!copied) throw std::invalid_argument(std::string(caller) + ": unreadable text");
}

std::size_t ChunkUnits(const std::uint16_t* source, std::size_t offset, std::int32_t length, std::size_t maxUnits) {
    const auto address = reinterpret_cast<std::uintptr_t>(source + offset);
    const std::size_t pageUnits = (std::max)(std::size_t{1}, (0x1000 - address % 0x1000) / sizeof(std::uint16_t));
    if (length < 0) return (std::min)(pageUnits, maxUnits);
    const std::size_t remaining = static_cast<std::size_t>(length) - offset;
    return (std::min)(remaining, (std::min)(pageUnits, maxUnits));
}

bool IsLead_nid_no_patch(std::uint16_t value) {
    return (value & 0xfc00u) == 0xd800u;
}

bool IsTrail_nid_no_patch(std::uint16_t value) {
    return (value & 0xfc00u) == 0xdc00u;
}

std::uint16_t* FindBmp(const std::uint16_t* guestText, std::uint16_t target, std::int32_t length, bool last, const char* caller) {
    std::uint16_t chunk[0x800];
    std::uint16_t* result = nullptr;
    for (std::size_t offset = 0; length < 0 || offset < static_cast<std::size_t>(length);) {
        const std::size_t countChunk = ChunkUnits(guestText, offset, length, std::size(chunk));
        CopyUnits(chunk, guestText + offset, countChunk, caller);
        if (length < 0) {
            for (std::size_t i = 0; i < countChunk; ++i) {
                const auto unit = chunk[i];
                if (unit == target) {
                    result = const_cast<std::uint16_t*>(guestText + offset + i);
                    if (!last) return result;
                }
                if (unit == 0) return result;
            }
        } else {
            for (std::size_t i = 0; i < countChunk; ++i) {
                if (chunk[i] == target) {
                    result = const_cast<std::uint16_t*>(guestText + offset + i);
                    if (!last) return result;
                }
            }
        }
        offset += countChunk;
    }
    return result;
}

std::uint16_t* FindSupplementary(const std::uint16_t* guestText, std::uint32_t scalar, std::int32_t length, bool last, const char* caller) {
    const std::uint32_t encoded = scalar - 0x10000u;
    const std::uint16_t targetLead = static_cast<std::uint16_t>(0xd800u + (encoded >> 10));
    const std::uint16_t targetTrail = static_cast<std::uint16_t>(0xdc00u + (encoded & 0x3ffu));
    std::uint16_t chunk[0x800];
    std::uint16_t* result = nullptr;
    bool prevWasLead = false;
    for (std::size_t offset = 0; length < 0 || offset < static_cast<std::size_t>(length);) {
        const std::size_t countChunk = ChunkUnits(guestText, offset, length, std::size(chunk));
        CopyUnits(chunk, guestText + offset, countChunk, caller);
        if (length < 0) {
            for (std::size_t i = 0; i < countChunk; ++i) {
                const auto unit = chunk[i];
                if (unit == 0) return result;
                if (unit == targetTrail && prevWasLead) {
                    result = const_cast<std::uint16_t*>(guestText + offset + i - 1);
                    if (!last) return result;
                    prevWasLead = false;
                } else {
                    prevWasLead = unit == targetLead;
                }
            }
        } else {
            for (std::size_t i = 0; i < countChunk; ++i) {
                const auto unit = chunk[i];
                if (unit == targetTrail && prevWasLead) {
                    result = const_cast<std::uint16_t*>(guestText + offset + i - 1);
                    if (!last) return result;
                    prevWasLead = false;
                } else {
                    prevWasLead = unit == targetLead;
                }
            }
        }
        offset += countChunk;
    }
    return result;
}

std::uint16_t* FindLeadSurrogate(const std::uint16_t* guestText, std::uint16_t target, std::int32_t length, bool last, const char* caller) {
    std::uint16_t chunk[0x800];
    std::uint16_t* result = nullptr;
    std::uint16_t* pendingResult = nullptr;
    for (std::size_t offset = 0; length < 0 || offset < static_cast<std::size_t>(length);) {
        const std::size_t countChunk = ChunkUnits(guestText, offset, length, std::size(chunk));
        CopyUnits(chunk, guestText + offset, countChunk, caller);
        for (std::size_t i = 0; i < countChunk; ++i) {
            const auto unit = chunk[i];
            if (pendingResult) {
                if (!IsTrail_nid_no_patch(unit)) {
                    result = pendingResult;
                    if (!last) return result;
                }
                pendingResult = nullptr;
            }
            if (length < 0 && unit == 0) return result;
            if (unit == target) pendingResult = const_cast<std::uint16_t*>(guestText + offset + i);
        }
        offset += countChunk;
    }
    if (pendingResult) result = pendingResult;
    return result;
}

std::uint16_t* FindTrailSurrogate(const std::uint16_t* guestText, std::uint16_t target, std::int32_t length, bool last, const char* caller) {
    std::uint16_t chunk[0x800];
    std::uint16_t* result = nullptr;
    bool prevLead = false;
    for (std::size_t offset = 0; length < 0 || offset < static_cast<std::size_t>(length);) {
        const std::size_t countChunk = ChunkUnits(guestText, offset, length, std::size(chunk));
        CopyUnits(chunk, guestText + offset, countChunk, caller);
        for (std::size_t i = 0; i < countChunk; ++i) {
            const auto unit = chunk[i];
            if (length < 0 && unit == 0) return result;
            if (unit == target && !prevLead) {
                result = const_cast<std::uint16_t*>(guestText + offset + i);
                if (!last) return result;
            }
            prevLead = IsLead_nid_no_patch(unit);
        }
        offset += countChunk;
    }
    return result;
}

std::uint16_t* FindScalar_nid_no_patch(const std::uint16_t* guestText, std::int32_t scalar, std::int32_t length, bool last, const char* caller) {
    if (scalar >= 0x10000) return FindSupplementary(guestText, static_cast<std::uint32_t>(scalar), length, last, caller);
    const auto unit = static_cast<std::uint16_t>(scalar);
    if (IsLead_nid_no_patch(unit)) return FindLeadSurrogate(guestText, unit, length, last, caller);
    if (IsTrail_nid_no_patch(unit)) return FindTrailSurrogate(guestText, unit, length, last, caller);
    return FindBmp(guestText, unit, length, last, caller);
}

} // namespace

extern "C" {

std::int32_t APS5_VABI u_countChar32_nid_postfix(const std::uint16_t* guestText, std::int32_t length) {
    if (!guestText || length < -1) return 0;
    std::uint16_t chunk[0x800];
    std::int32_t count = 0;
    bool prevLead = false;
    for (std::size_t offset = 0; length < 0 || offset < static_cast<std::size_t>(length);) {
        const std::size_t countChunk = ChunkUnits(guestText, offset, length, std::size(chunk));
        CopyUnits(chunk, guestText + offset, countChunk, __func__);
        if (length < 0) {
            for (std::size_t i = 0; i < countChunk; ++i) {
                const auto unit = chunk[i];
                if (unit == 0) return count;
                if (IsTrail_nid_no_patch(unit) && prevLead) {
                    prevLead = false;
                    continue;
                }
                if (count == std::numeric_limits<std::int32_t>::max()) NotImplemented_nid_no_patch(__func__);
                ++count;
                prevLead = IsLead_nid_no_patch(unit);
            }
        } else {
            for (std::size_t i = 0; i < countChunk; ++i) {
                const auto unit = chunk[i];
                if (IsTrail_nid_no_patch(unit) && prevLead) {
                    prevLead = false;
                    continue;
                }
                if (count == std::numeric_limits<std::int32_t>::max()) NotImplemented_nid_no_patch(__func__);
                ++count;
                prevLead = IsLead_nid_no_patch(unit);
            }
        }
        offset += countChunk;
    }
    return count;
}

std::int8_t APS5_VABI u_strHasMoreChar32Than_nid_postfix(const std::uint16_t* guestText, std::int32_t length, std::int32_t number) {
    if (number < 0) return 1;
    if (!guestText || length < -1) return 0;
    if (length >= 0) {
        if (length / 2 + length % 2 > number) return 1;
        if (length <= number) return 0;
    }
    std::uint16_t chunk[0x800];
    bool prevLead = false;
    for (std::size_t offset = 0; length < 0 || offset < static_cast<std::size_t>(length);) {
        const std::size_t countChunk = ChunkUnits(guestText, offset, length, std::size(chunk));
        CopyUnits(chunk, guestText + offset, countChunk, __func__);
        for (std::size_t i = 0; i < countChunk; ++i) {
            const auto unit = chunk[i];
            if (length < 0 && unit == 0) return 0;
            if (IsTrail_nid_no_patch(unit) && prevLead) {
                prevLead = false;
                continue;
            }
            if (number == 0) return 1;
            --number;
            prevLead = IsLead_nid_no_patch(unit);
        }
        offset += countChunk;
    }
    return 0;
}

std::uint16_t* APS5_VABI u_strchr32_nid_postfix(const std::uint16_t* text, std::int32_t scalar) {
    if (static_cast<std::uint32_t>(scalar) > 0x10ffff) return nullptr;
    if (!text && scalar >= 0xd800 && scalar <= 0xdfff) return nullptr;
    return FindScalar_nid_no_patch(text, scalar, -1, false, __func__);
}

std::uint16_t* APS5_VABI u_strrchr32_nid_postfix(const std::uint16_t* text, std::int32_t scalar) {
    if (static_cast<std::uint32_t>(scalar) > 0x10ffff) return nullptr;
    if (!text && scalar >= 0xd800 && scalar <= 0xdfff) return nullptr;
    return FindScalar_nid_no_patch(text, scalar, -1, true, __func__);
}

std::uint16_t* APS5_VABI u_memchr32_nid_postfix(const std::uint16_t* text, std::int32_t scalar, std::int32_t count) {
    if (count <= 0 || static_cast<std::uint32_t>(scalar) > 0x10ffff) return nullptr;
    if (scalar >= 0x10000 && count < 2) return nullptr;
    if (!text && scalar >= 0xd800 && scalar <= 0xdfff) return nullptr;
    return FindScalar_nid_no_patch(text, scalar, count, false, __func__);
}

}
