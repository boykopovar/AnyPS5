// Derived from icu4c/source/common/bytesinkutil.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/bytesinkutil.cpp
//
// The upstream file's notice, verbatim:
//   © 2017 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html

#include "prx/libSceIcu/ByteSinkUtil.hpp"
#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include "bytesinkutil.h"
#include "unicode/bytestream.h"
#include "unicode/stringoptions.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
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
std::vector<T> LoadArray(const T* address, std::size_t count, const char* caller) {
    std::vector<T> result(count + 1);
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

std::int8_t AppendChangeImpl(std::int32_t length, const char16_t* s16, std::int32_t s16Length,
                             Icu::LocaleByteSink* sink, void* edits, std::int32_t* error, const char* caller) {
    if (edits != nullptr) NotImplemented_nid_no_patch(caller);
    return Icu::Normalizer2Guest::WithStatus<std::int8_t>(error, caller, [&](UErrorCode& status) -> std::int8_t {
        if (U_FAILURE(status)) return 0;
        if (!sink) throw std::invalid_argument(std::string(caller) + ": null ByteSink");
        if (s16Length < 0) throw std::invalid_argument(std::string(caller) + ": negative UTF-16 length");
        if (s16Length == 0) return 1;
        const std::vector<char16_t> units = LoadArray(s16, static_cast<std::size_t>(s16Length), caller);
        std::string out;
        icu::StringByteSink<std::string> hostSink(&out);
        const UBool ok = icu::ByteSinkUtil::appendChange(length, units.data(), s16Length, hostSink, nullptr, status);
        if (!ok || U_FAILURE(status)) return 0;
        if (!out.empty()) Icu::AppendGuestSink(sink, std::string_view(out), caller);
        return 1;
    });
}

void AppendCodePointImpl(std::int32_t length, std::int32_t c, Icu::LocaleByteSink* sink, void* edits, const char* caller) {
    if (edits != nullptr) NotImplemented_nid_no_patch(caller);
    if (!sink) throw std::invalid_argument(std::string(caller) + ": null ByteSink");
    if (c < 0 || c > 0x10ffff) throw std::invalid_argument(std::string(caller) + ": invalid code point");
    std::string out;
    icu::StringByteSink<std::string> hostSink(&out);
    icu::ByteSinkUtil::appendCodePoint(length, c, hostSink, nullptr);
    Icu::AppendGuestSink(sink, std::string_view(out), caller);
}

void AppendTwoBytesImpl(std::int32_t c, Icu::LocaleByteSink* sink, const char* caller) {
    if (!sink) throw std::invalid_argument(std::string(caller) + ": null ByteSink");
    if (c < 0x80 || c > 0x7ff) throw std::invalid_argument(std::string(caller) + ": code point out of two-byte UTF-8 range");
    std::string out;
    icu::StringByteSink<std::string> hostSink(&out);
    icu::ByteSinkUtil::appendTwoBytes(c, hostSink);
    Icu::AppendGuestSink(sink, std::string_view(out), caller);
}

void AppendNonEmptyUnchangedImpl(const std::uint8_t* s, std::int32_t length, Icu::LocaleByteSink* sink,
                                 std::uint32_t options, void* edits, const char* caller) {
    if (edits != nullptr) NotImplemented_nid_no_patch(caller);
    if (length <= 0) throw std::invalid_argument(std::string(caller) + ": non-positive unchanged length");
    if ((options & U_OMIT_UNCHANGED_TEXT) != 0) return;
    if (!sink) throw std::invalid_argument(std::string(caller) + ": null ByteSink");
    const std::vector<std::uint8_t> bytes = LoadArray(s, static_cast<std::size_t>(length), caller);
    Icu::AppendGuestSink(
        sink, std::string_view(reinterpret_cast<const char*>(bytes.data()), static_cast<std::size_t>(length)), caller);
}

std::int8_t AppendUnchangedImpl(const std::uint8_t* s, const std::uint8_t* limit, Icu::LocaleByteSink* sink,
                                std::uint32_t options, void* edits, std::int32_t* error, const char* caller) {
    if (edits != nullptr) NotImplemented_nid_no_patch(caller);
    return Icu::Normalizer2Guest::WithStatus<std::int8_t>(error, caller, [&](UErrorCode& status) -> std::int8_t {
        if (U_FAILURE(status)) return 0;
        const auto start = reinterpret_cast<std::uintptr_t>(s);
        const auto end = reinterpret_cast<std::uintptr_t>(limit);
        if (end < start || end - start > static_cast<std::uintptr_t>(std::numeric_limits<std::int32_t>::max())) {
            if (end > start) {
                status = U_INDEX_OUTOFBOUNDS_ERROR;
                return 0;
            }
            return 1;
        }
        const auto length = static_cast<std::int32_t>(end - start);
        if (length > 0) AppendNonEmptyUnchangedImpl(s, length, sink, options, nullptr, caller);
        return 1;
    });
}

std::int8_t AppendChangeSpanImpl(const std::uint8_t* s, const std::uint8_t* limit, const char16_t* s16,
                                 std::int32_t s16Length, Icu::LocaleByteSink* sink, void* edits,
                                 std::int32_t* error, const char* caller) {
    if (edits != nullptr) NotImplemented_nid_no_patch(caller);
    std::int32_t length = 0;
    const bool overflow = [&] {
        const auto start = reinterpret_cast<std::uintptr_t>(s);
        const auto end = reinterpret_cast<std::uintptr_t>(limit);
        if (end >= start) {
            const std::uintptr_t diff = end - start;
            if (diff > static_cast<std::uintptr_t>(std::numeric_limits<std::int32_t>::max())) return true;
            length = static_cast<std::int32_t>(diff);
            return false;
        }
        const std::uintptr_t negDiff = start - end;
        if (negDiff > static_cast<std::uintptr_t>(std::numeric_limits<std::int32_t>::max()) + 1) return true;
        length = -static_cast<std::int32_t>(negDiff);
        return false;
    }();
    if (overflow) {
        return Icu::Normalizer2Guest::WithStatus<std::int8_t>(error, caller, [](UErrorCode& status) -> std::int8_t {
            if (U_FAILURE(status)) return 0;
            status = U_INDEX_OUTOFBOUNDS_ERROR;
            return 0;
        });
    }
    return AppendChangeImpl(length, s16, s16Length, sink, nullptr, error, caller);
}

}

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    std::int32_t length, const char16_t* s16, std::int32_t s16Length, Icu::LocaleByteSink* sink, void* edits,
    std::int32_t* error) {
    return AppendChangeImpl(length, s16, s16Length, sink, edits, error, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const std::uint8_t* s, const std::uint8_t* limit, const char16_t* s16, std::int32_t s16Length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t* error) {
    return AppendChangeSpanImpl(s, limit, s16, s16Length, sink, edits, error, __func__);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix(
    std::int32_t length, std::int32_t c, Icu::LocaleByteSink* sink, void* edits) {
    AppendCodePointImpl(length, c, sink, edits, __func__);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(
    std::int32_t c, Icu::LocaleByteSink* sink) {
    AppendTwoBytesImpl(c, sink, __func__);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(
    const std::uint8_t* s, std::int32_t length, Icu::LocaleByteSink* sink, std::uint32_t options, void* edits) {
    AppendNonEmptyUnchangedImpl(s, length, sink, options, edits, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(
    const std::uint8_t* s, const std::uint8_t* limit, Icu::LocaleByteSink* sink, std::uint32_t options, void* edits,
    std::int32_t* error) {
    return AppendUnchangedImpl(s, limit, sink, options, edits, error, __func__);
}

}
