#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "bytesinkutil.h"
#include "unicode/utf16.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace {

using GuestAppend = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);
using GuestBuffer = char* (APS5_VABI*)(Icu::LocaleByteSink*, std::int32_t, std::int32_t, char*, std::int32_t, std::int32_t*);

class GuestSink final : public icu::ByteSink {
public:
    GuestSink(Icu::LocaleByteSink* sink, const char* caller, std::size_t maxBytes = 0)
        : sink(sink), caller(caller), maxBytes(maxBytes) {}

    void Append(const char* bytes, std::int32_t length) override {
        if (destination) {
            if (!GuestCopyOut_nid_no_patch(destination, bytes, length)) GuestFault_nid_no_patch(caller);
            bytes = destination;
            destination = nullptr;
        }
        callback<GuestAppend>(2)(sink, bytes, length);
    }

    char* GetAppendBuffer(std::int32_t minimum, std::int32_t desired, char* scratch, std::int32_t scratchCapacity,
                          std::int32_t* resultCapacity) override {
        std::int32_t capacity = 0;
        auto* buffer = callback<GuestBuffer>(3)(sink, minimum, desired, scratch, scratchCapacity, &capacity);
        if (capacity < minimum) NotImplemented_nid_no_patch(caller);
        if (!buffer) GuestFault_nid_no_patch(caller);
        *resultCapacity = capacity;
        const auto offset = reinterpret_cast<std::uintptr_t>(buffer) - reinterpret_cast<std::uintptr_t>(scratch);
        if (offset < static_cast<std::size_t>(scratchCapacity)) {
            if (offset + capacity > static_cast<std::size_t>(scratchCapacity)) NotImplemented_nid_no_patch(caller);
            return buffer;
        }
        destination = buffer;
        *resultCapacity = static_cast<std::int32_t>(std::min<std::size_t>(capacity, maxBytes + 3));
        if (*resultCapacity <= scratchCapacity) return scratch;
        staging.resize(*resultCapacity);
        return staging.data();
    }

private:
    template<class TCallback>
    TCallback callback(std::size_t slot) const {
        std::uintptr_t table = 0;
        const auto offset = slot * sizeof(std::uintptr_t);
        if (!GuestCopyIn_nid_no_patch(&table, sink, sizeof(table)) || !table || table > UINTPTR_MAX - offset) {
            GuestFault_nid_no_patch(caller);
        }
        TCallback method = nullptr;
        if (!GuestCopyIn_nid_no_patch(&method, reinterpret_cast<const void*>(table + offset), sizeof(method)) ||
            !GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(method))) {
            GuestFault_nid_no_patch(caller);
        }
        return method;
    }

    Icu::LocaleByteSink* sink;
    const char* caller;
    std::size_t maxBytes;
    char* destination = nullptr;
    std::vector<char> staging;
};

std::size_t Span(const std::uint8_t* start, const std::uint8_t* limit) {
    const auto first = reinterpret_cast<std::uintptr_t>(start);
    const auto last = reinterpret_cast<std::uintptr_t>(limit);
    return last > first ? last - first : 0;
}

void WriteError(std::int32_t* error, std::int32_t value, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(error, &value, sizeof(value))) GuestFault_nid_no_patch(caller);
}

bool Ready(std::int32_t* error, std::size_t span, const char* caller) {
    std::int32_t incoming = 0;
    if (!GuestCopyIn_nid_no_patch(&incoming, error, sizeof(incoming))) GuestFault_nid_no_patch(caller);
    if (incoming > 0) return false;
    if (span <= INT32_MAX) return true;
    WriteError(error, U_INDEX_OUTOFBOUNDS_ERROR, caller);
    return false;
}

std::int8_t AppendChange(std::int32_t length, const char16_t* text, std::int32_t count, Icu::LocaleByteSink* sink,
                         void* edits, std::int32_t* error, const char* caller) {
    if (edits) NotImplemented_nid_no_patch(caller);
    if (count <= 0) return true;
    const auto bytes = static_cast<std::size_t>(count) * sizeof(char16_t);
    if (!GuestReadable_nid_no_patch(text, bytes)) GuestFault_nid_no_patch(caller);
    std::vector<char16_t> input(count);
    if (!GuestCopyIn_nid_no_patch(input.data(), text, bytes)) GuestFault_nid_no_patch(caller);
    for (std::int32_t i = 0; i < count;) {
        UChar32 c;
        U16_NEXT(input.data(), i, count, c);
        if (U_IS_SURROGATE(c)) NotImplemented_nid_no_patch(caller);
    }
    GuestSink output(sink, caller, 3 * input.size());
    UErrorCode status = U_ZERO_ERROR;
    const auto result = icu::ByteSinkUtil::appendChange(length, input.data(), count, output, nullptr, status);
    if (U_FAILURE(status)) WriteError(error, status, caller);
    return result;
}

void AppendUnchanged(const std::uint8_t* text, std::int32_t length, Icu::LocaleByteSink* sink,
                     std::uint32_t options, void* edits, const char* caller) {
    if (edits || length <= 0) NotImplemented_nid_no_patch(caller);
    GuestSink output(sink, caller);
    UErrorCode status = U_ZERO_ERROR;
    icu::ByteSinkUtil::appendUnchanged(text, length, output, options, nullptr, status);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(
    std::int32_t c, Icu::LocaleByteSink* sink) {
    if (c < 0x80 || c > 0x7ff) NotImplemented_nid_no_patch(__func__);
    GuestSink output(sink, __func__);
    icu::ByteSinkUtil::appendTwoBytes(c, output);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix(
    std::int32_t length, std::int32_t c, Icu::LocaleByteSink* sink, void* edits) {
    if (edits || c < 0 || c > 0x10ffff || U_IS_SURROGATE(c)) NotImplemented_nid_no_patch(__func__);
    GuestSink output(sink, __func__);
    icu::ByteSinkUtil::appendCodePoint(length, c, output);
}

void APS5_VABI _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(
    const std::uint8_t* text, std::int32_t length, Icu::LocaleByteSink* sink, std::uint32_t options, void* edits) {
    AppendUnchanged(text, length, sink, options, edits, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(
    const std::uint8_t* start, const std::uint8_t* limit, Icu::LocaleByteSink* sink, std::uint32_t options,
    void* edits, std::int32_t* error) {
    const auto length = Span(start, limit);
    if (!Ready(error, length, __func__)) return false;
    if (length) AppendUnchanged(start, static_cast<std::int32_t>(length), sink, options, edits, __func__);
    return true;
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const std::uint8_t* start, const std::uint8_t* limit, const char16_t* text, std::int32_t count,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t* error) {
    const auto length = Span(start, limit);
    if (!Ready(error, length, __func__)) return false;
    return AppendChange(static_cast<std::int32_t>(length), text, count, sink, edits, error, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    std::int32_t length, const char16_t* text, std::int32_t count, Icu::LocaleByteSink* sink, void* edits,
    std::int32_t* error) {
    if (!Ready(error, 0, __func__)) return false;
    return AppendChange(length, text, count, sink, edits, error, __func__);
}

}
