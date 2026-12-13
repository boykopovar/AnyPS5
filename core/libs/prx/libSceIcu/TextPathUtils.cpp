// Derived from icu4c/source/common/ustrfmt.cpp, putil.cpp, and uinvchar.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustrfmt.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/putil.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/uinvchar.cpp
//
// The upstream files' notices, verbatim (ustrfmt.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   **********************************************************************
//   *   Copyright (C) 2001-2006, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   **********************************************************************
// putil.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   ******************************************************************************
//   *
//   *  Copyright (C) 1997-2016, International Business Machines
//   *  Corporation and others.  All Rights Reserved.
//   *
//   ******************************************************************************
// uinvchar.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   *******************************************************************************
//   *
//   *   Copyright (C) 1999-2015, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *
//   *******************************************************************************

#include "prx/libSceIcu/TextPathUtils.hpp"
#include "prx/libc/include/General.hpp"
#include "putilimp.h"
#include "udataswp.h"
#include "uinvchar.h"
#include "ustrfmt.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename T>
T Load(const void* address, const char* caller) {
    T value{};
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

template <typename T>
std::vector<T> LoadArray(const T* address, std::size_t count, const char* caller) {
    std::vector<T> result(count);
    if (count == 0) return result;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyIn_nid_no_patch(result.data(), address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest array");
    }
    return result;
}

template <typename T>
void StoreArray(T* address, const T* values, std::size_t count, const char* caller) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyOut_nid_no_patch(address, values, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest array");
    }
}

std::int32_t ItouImpl(char16_t* buffer, std::int32_t capacity, std::uint32_t value, std::uint32_t radix,
                      std::int32_t minwidth, const char* caller) {
    if (!buffer) throw std::invalid_argument(std::string(caller) + ": null buffer");
    if (capacity <= 0) throw std::invalid_argument(std::string(caller) + ": non-positive capacity");
    if (radix < 2 || radix > 36) throw std::invalid_argument(std::string(caller) + ": invalid radix");
    if (minwidth < 0 || minwidth > capacity) {
        throw std::invalid_argument(std::string(caller) + ": invalid minwidth");
    }
    std::vector<char16_t> local(static_cast<std::size_t>(capacity), u'\0');
    const std::int32_t written = uprv_itou(local.data(), capacity, value, radix, minwidth);
    const std::size_t toCopy = static_cast<std::size_t>(std::min<std::int32_t>(capacity, written < capacity ? written + 1 : capacity));
    StoreArray(buffer, local.data(), toCopy, caller);
    return written;
}

std::int8_t PathIsAbsoluteImpl(const char* path, const char* caller) {
    if (!path) return 0;
    const char first = Load<char>(path, caller);
    return static_cast<std::int8_t>(first == '/' ? 1 : 0);
}

std::int32_t EbcdicFromAsciiImpl(const Icu::DataSwapper* ds, const void* inData, std::int32_t length, void* outData,
                                 std::int32_t* pErrorCode, const char* caller) {
    if (!pErrorCode) return 0;
    std::int32_t incoming = Load<std::int32_t>(pErrorCode, caller);
    if (incoming > 0) return 0;
    if (!ds || !inData || length < 0 || (length > 0 && !outData)) {
        const std::int32_t err = U_ILLEGAL_ARGUMENT_ERROR;
        Store(pErrorCode, err, caller);
        return 0;
    }
    const auto guestDs = Load<Icu::DataSwapper>(ds, caller);
    (void)guestDs;
    const std::vector<std::uint8_t> inBytes =
        LoadArray(static_cast<const std::uint8_t*>(inData), static_cast<std::size_t>(length), caller);
    std::vector<std::uint8_t> outBytes(static_cast<std::size_t>(length));
    UDataSwapper hostSwapper{};
    UErrorCode status = static_cast<UErrorCode>(incoming);
    std::int32_t swapped = 0;
    {
        const ErrnoGuard savedErrno;
        swapped = uprv_ebcdicFromAscii(&hostSwapper, inBytes.data(), length, outBytes.data(), &status);
    }
    if (status == U_INVALID_CHAR_FOUND) {
        std::int32_t pos = 0;
        while (pos < length &&
               uprv_isInvariantString(reinterpret_cast<const char*>(&inBytes[static_cast<std::size_t>(pos)]), 1)) {
            ++pos;
        }
        udata_printError_nid_postfix(ds, "uprv_ebcdicFromAscii() string[%d] contains a variant character in position %d\n",
                                     length, pos);
    }
    if (status != incoming) {
        const auto outgoing = static_cast<std::int32_t>(status);
        Store(pErrorCode, outgoing, caller);
    }
    if (U_SUCCESS(status) && length > 0) {
        StoreArray(static_cast<std::uint8_t*>(outData), outBytes.data(), static_cast<std::size_t>(length), caller);
    }
    return swapped;
}

}

extern "C" {

std::int32_t APS5_VABI uprv_itou_nid_postfix(char16_t* buffer, std::int32_t capacity, std::uint32_t value,
                                            std::uint32_t radix, std::int32_t minwidth) {
    return ItouImpl(buffer, capacity, value, radix, minwidth, __func__);
}

std::int8_t APS5_VABI uprv_pathIsAbsolute_nid_postfix(const char* path) {
    return PathIsAbsoluteImpl(path, __func__);
}

std::int32_t APS5_VABI uprv_ebcdicFromAscii_nid_postfix(const Icu::DataSwapper* ds, const void* inData,
                                                          std::int32_t length, void* outData, std::int32_t* pErrorCode) {
    return EbcdicFromAsciiImpl(ds, inData, length, outData, pErrorCode, __func__);
}

}
