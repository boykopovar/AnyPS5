// Derived from icu4c/source/common/normalizer2.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/normalizer2.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Normalizer2Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/normalizer2.h"
#include "unicode/stringpiece.h"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using GuestAppend = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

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

const icu::Normalizer2& Native(const Icu::Normalizer2* normalizer, const char* caller) {
    if (!normalizer) throw std::invalid_argument(std::string(caller) + ": null Normalizer2");
    return *reinterpret_cast<const icu::Normalizer2*>(normalizer);
}

std::string CopyUtf8Input(const char* data, std::int32_t length, const char* caller) {
    if (length < 0) throw std::invalid_argument(std::string(caller) + ": negative StringPiece length");
    if (length == 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    const ErrnoGuard savedErrno;
    if (!ValidSpan(data, result.size()) || !GuestCopyIn_nid_no_patch(result.data(), data, result.size())) {
        throw std::invalid_argument(std::string(caller) + ": unreadable UTF-8 text");
    }
    return result;
}

void AppendSinkBytes(Icu::LocaleByteSink* sink, const std::string& bytes, const char* caller) {
    if (!sink) throw std::invalid_argument(std::string(caller) + ": null ByteSink");
    const std::uintptr_t vtable = Load<std::uintptr_t>(sink, caller);
    if (!vtable || vtable > std::numeric_limits<std::uintptr_t>::max() - 2 * sizeof(std::uintptr_t)) {
        throw std::invalid_argument(std::string(caller) + ": invalid ByteSink vtable");
    }
    const auto append = Load<GuestAppend>(reinterpret_cast<const void*>(vtable + 2 * sizeof(std::uintptr_t)), caller);
    if (!append) throw std::invalid_argument(std::string(caller) + ": null ByteSink::Append");
    if (!bytes.empty()) {
        append(sink, bytes.data(), static_cast<std::int32_t>(bytes.size()));
    }
}

}

extern "C" {

void APS5_VABI _ZN6icu_6811Normalizer2D2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6811Normalizer2D1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6811Normalizer2D0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6811Normalizer2D1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

std::int8_t APS5_VABI _ZNK6icu_6811Normalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(
    const Icu::Normalizer2* normalizer, std::int32_t, void* decomposition) {
    if (!normalizer) throw std::invalid_argument(std::string(__func__) + ": null Normalizer2");
    if (!decomposition) throw std::invalid_argument(std::string(__func__) + ": null UnicodeString");
    return 0;
}

void APS5_VABI _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, std::uint32_t, const char* data, std::int32_t length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t* error) {
    if (!normalizer) throw std::invalid_argument(std::string(__func__) + ": null Normalizer2");
    const char* caller = __func__;
    Icu::Normalizer2Guest::WithStatus<int>(error, caller, [&](UErrorCode& status) {
        if (U_FAILURE(status)) return 0;
        if (edits != nullptr) {
            status = U_UNSUPPORTED_ERROR;
            return 0;
        }
        const std::string utf8 = CopyUtf8Input(data, length, caller);
        const icu::UnicodeString src16 = icu::UnicodeString::fromUTF8(icu::StringPiece(utf8));
        const icu::UnicodeString normalized = Native(normalizer, caller).normalize(src16, status);
        if (U_FAILURE(status)) return 0;
        std::string outUtf8;
        normalized.toUTF8String(outUtf8);
        AppendSinkBytes(sink, outUtf8, caller);
        return 0;
    });
}

}
