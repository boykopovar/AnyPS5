// Derived from icu4c/source/common/loclikely.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2): ulocimp_getRegionForSupplementalData.
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/loclikely.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/SupplementalRegion.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t kRegionBufferLength = 8;
constexpr std::int32_t kFullNameCapacity = 157;
constexpr std::int32_t kIllegalArgument = 1;
constexpr std::int32_t kMissingResource = 2;
constexpr std::int32_t kBufferOverflow = 15;
constexpr std::int32_t kStringNotTerminated = -124;

bool Failure(std::int32_t status) {
    return status > 0;
}

char AsciiUpper(char character) {
    return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
}

bool Canonicalize(const char* localeID, char* buffer, std::int32_t* status) {
    uloc_canonicalize(localeID, buffer, kFullNameCapacity, status);
    if (*status == kStringNotTerminated || *status == kBufferOverflow) {
        *status = kIllegalArgument;
        return false;
    }
    return !Failure(*status);
}

std::string LikelySubtags(const char* localeID, std::int32_t* status) {
    std::int32_t preflight = 0;
    const std::int32_t length = uloc_addLikelySubtags_nid_postfix(localeID, nullptr, 0, &preflight);
    if (Failure(preflight) && preflight != kBufferOverflow) {
        *status = preflight;
        return {};
    }
    if (length < 0) NotImplemented_nid_no_patch(__func__);
    std::string result(static_cast<std::size_t>(length) + 1, '\0');
    uloc_addLikelySubtags_nid_postfix(localeID, result.data(), length + 1, status);
    result.resize(static_cast<std::size_t>(length));
    return result;
}

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

std::size_t HostPageSize() {
    static const std::size_t pageSize = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#elif !defined(__EMSCRIPTEN__)
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<std::size_t>(size) : std::size_t{4096};
#else
        return std::size_t{4096};
#endif
    }();
    return pageSize;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool CopyOutBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) &&
        GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyOut(void* destination, const T& value) {
    return CopyOutBytes(destination, &value, sizeof(T));
}

bool CopyInCString(const char* source, std::string& out) {
    out.clear();
    if (!source) return true;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 4096> chunk{};
    std::size_t offset = 0;
    while (true) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const auto current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t toRead = std::min(pageRemaining, chunk.size());
        if (!CopyInBytes(chunk.data(), reinterpret_cast<const void*>(current), toRead)) return false;
        if (const void* terminator = std::memchr(chunk.data(), '\0', toRead)) {
            out.append(chunk.data(), static_cast<const char*>(terminator) - chunk.data());
            return true;
        }
        out.append(chunk.data(), toRead);
        if (offset > std::numeric_limits<std::size_t>::max() - toRead) return false;
        offset += toRead;
    }
}

bool WriteZeroPaddedRegion(char* destination, std::size_t capacity, const char* source, std::size_t length) {
    if (capacity == 0) return true;
    const std::size_t prefix = std::min(length, capacity);
    if (prefix > 0 && !CopyOutBytes(destination, source, prefix)) return false;
    if (prefix == capacity) return true;
    static constexpr std::array<char, 4096> zeros{};
    std::size_t offset = prefix;
    while (offset < capacity) {
        const std::size_t chunk = std::min(zeros.size(), capacity - offset);
        if (!CopyOutBytes(destination + offset, zeros.data(), chunk)) return false;
        offset += chunk;
    }
    return true;
}

}

extern "C" {

std::int32_t APS5_VABI ulocimp_getRegionForSupplementalData_nid_postfix(const char* localeID, std::int8_t inferRegion,
                                                                        char* region, std::int32_t regionCapacity,
                                                                        std::int32_t* status) {
    std::int32_t incoming = 0;
    if (!status || !CopyIn(status, incoming))
        throw std::invalid_argument("ulocimp_getRegionForSupplementalData: unreadable status");
    if (Failure(incoming)) return 0;
    if (regionCapacity < 0 || (regionCapacity > 0 && !Writable(region, static_cast<std::size_t>(regionCapacity))))
        throw std::invalid_argument("ulocimp_getRegionForSupplementalData: unwritable region buffer");

    std::string copiedLocale;
    if (localeID && !CopyInCString(localeID, copiedLocale))
        throw std::invalid_argument("ulocimp_getRegionForSupplementalData: unreadable locale");
    const char* safeLocale = localeID ? copiedLocale.c_str() : nullptr;

    std::int32_t local = incoming;
    char buffer[kRegionBufferLength] = {};
    std::int32_t keywordStatus = 0;
    std::int32_t length = uloc_getKeywordValue(safeLocale, "rg", buffer, kRegionBufferLength, &keywordStatus);
    if (Failure(keywordStatus) || length != 6) {
        length = 0;
    } else {
        for (char* character = buffer; *character != 0; ++character) *character = AsciiUpper(*character);
        length = std::strcmp(buffer + 2, "ZZZZ") == 0 ? 2 : 0;
    }

    if (length == 0) {
        length = uloc_getCountry(safeLocale, buffer, kRegionBufferLength, &local);
        if (Failure(local)) {
            length = 0;
        } else if (length == 0 && inferRegion != 0) {
            std::int32_t likelyStatus = 0;
            char canonical[kFullNameCapacity];
            if (Canonicalize(safeLocale, canonical, &likelyStatus)) {
                const std::string likely = LikelySubtags(canonical, &likelyStatus);
                if (likelyStatus == kMissingResource)
                    NotImplemented_nid_no_patch("ulocimp_getRegionForSupplementalData needs the ICU likely subtags data");
                if (!Failure(likelyStatus)) {
                    length = uloc_getCountry(likely.c_str(), buffer, kRegionBufferLength, &local);
                    if (Failure(local)) length = 0;
                }
            }
        }
    }
    if (length < 0 || length >= kRegionBufferLength) NotImplemented_nid_no_patch(__func__);

    buffer[length] = 0;
    if (!Failure(local)) {
        if (length < regionCapacity) {
            if (local == kStringNotTerminated) local = 0;
        } else if (length == regionCapacity) {
            local = kStringNotTerminated;
        } else {
            local = kBufferOverflow;
        }
    }
    if (local != incoming && !Writable(status, sizeof(*status)))
        throw std::invalid_argument("ulocimp_getRegionForSupplementalData: unwritable status");
    if (regionCapacity > 0 && !WriteZeroPaddedRegion(region, static_cast<std::size_t>(regionCapacity), buffer, static_cast<std::size_t>(length)))
        throw std::invalid_argument("ulocimp_getRegionForSupplementalData: unwritable region buffer");
    if (local != incoming && !CopyOut(status, local))
        throw std::invalid_argument("ulocimp_getRegionForSupplementalData: unwritable status");
    return length;
}

}
