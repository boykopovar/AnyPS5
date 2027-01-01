#include "prx/libSceIcu/Converter.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "ucnv_imp.h"
#include "unicode/ucnv.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <type_traits>

static_assert(sizeof(UConverter) == 288 && alignof(UConverter) == 8);

namespace {

constexpr std::int32_t MissingResource = 2;
constexpr std::int32_t FileAccess = 4;
constexpr std::size_t MaxNameLength = 60;
constexpr std::size_t StarterCount = 256;
constexpr std::size_t MaxSmallLength = std::numeric_limits<std::int8_t>::max();

UConverter* Native(Icu::Converter* converter) {
    return reinterpret_cast<UConverter*>(converter);
}

const UConverter* Native(const Icu::Converter* converter) {
    return reinterpret_cast<const UConverter*>(converter);
}

Icu::Converter* Guest(UConverter* converter) {
    return reinterpret_cast<Icu::Converter*>(converter);
}

void Read(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

void Write(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

template <typename T>
T* Required(T* pointer) {
    if (!pointer) APS5_INVALID_ARG_EX;
    return pointer;
}

void RequireData(std::int32_t error) {
    if (error == MissingResource || error == FileAccess) NotImplemented_nid_no_patch("libSceIcu: converter data");
}

class GuestStatus {
public:
    GuestStatus(std::int32_t* address, const char* caller) : address(address), caller(caller) {
        if (address) Read(&incoming, address, sizeof(incoming), caller);
        value = static_cast<UErrorCode>(incoming);
    }

    bool Ready() const { return address && value <= U_ZERO_ERROR; }

    UErrorCode* Native() { return address ? &value : nullptr; }

    void Publish() {
        const auto outgoing = static_cast<std::int32_t>(value);
        if (outgoing != incoming) Write(address, &outgoing, sizeof(outgoing), caller);
        incoming = outgoing;
    }

private:
    std::int32_t* address;
    const char* caller;
    std::int32_t incoming = U_ZERO_ERROR;
    UErrorCode value;
};

template <typename TOperation>
auto WithStatus(std::int32_t* error, const char* caller, TOperation operation) {
    GuestStatus status(error, caller);
    if constexpr (std::is_void_v<decltype(operation(status.Native()))>) {
        operation(status.Native());
        status.Publish();
    } else {
        const auto result = operation(status.Native());
        status.Publish();
        return result;
    }
}

template <typename TOperation>
auto WithData(std::int32_t* error, const char* caller, TOperation operation) {
    GuestStatus status(error, caller);
    const bool ready = status.Ready();
    const auto result = operation(status.Native());
    status.Publish();
    if (ready) RequireData(*status.Native());
    return result;
}

void RequireName(const char* name) {
    if (!name) NotImplemented_nid_no_patch("libSceIcu: default converter");
}

int CopyNameTo(const char* name, std::string& copied, const char* caller) {
    char leading[MaxNameLength];
    for (std::size_t length = 0; length < MaxNameLength; ++length) {
        Read(&leading[length], name + length, sizeof(char), caller);
        if (leading[length] == 0 || leading[length] == UCNV_OPTION_SEP_CHAR)
            return CopyGuestString_nid_no_patch(name, std::numeric_limits<std::size_t>::max(), copied);
    }
    try {
        copied.assign(leading, MaxNameLength);
    } catch (const std::bad_alloc&) {
        return 12;
    }
    return 0;
}

std::string CopyName(const char* name, const char* caller) {
    std::string copied;
    if (CopyNameTo(name, copied, caller) != 0) GuestFault_nid_no_patch(caller);
    return copied;
}

UConverter* Open(const char* name, std::int32_t* error, const char* caller) {
    return WithData(error, caller, [&](UErrorCode* status) -> UConverter* {
        if (!status || U_FAILURE(*status)) return nullptr;
        RequireName(name);
        return ucnv_open(CopyName(name, caller).c_str(), status);
    });
}

bool Empty(const char* source, std::int32_t length, const char* caller) {
    if (length >= 0) return length == 0;
    char first = 0;
    Read(&first, source, sizeof(first), caller);
    return first == 0;
}

template <typename T, typename TGet>
void GetInvalid(const Icu::Converter* converter, T* units, std::int8_t* length, std::int32_t* error, const char* caller, TGet get) {
    WithStatus(error, caller, [&](UErrorCode* status) {
        std::array<T, MaxSmallLength> local{};
        std::int8_t size = 0;
        if (status && U_SUCCESS(*status) && converter && units && length) Read(&size, length, sizeof(size), caller);
        get(units ? local.data() : nullptr, length ? &size : nullptr, status);
        if (!status || U_FAILURE(*status)) return;
        Write(length, &size, sizeof(size), caller);
        if (size > 0) Write(units, local.data(), static_cast<std::size_t>(size) * sizeof(T), caller);
    });
}

bool Converts(const char* target, std::int32_t capacity, const char* source, std::int32_t length, const char* caller) {
    return source && length >= -1 && capacity >= 0 && (capacity == 0 || target) && !Empty(source, length, caller);
}

}

extern "C" {

Icu::Converter* APS5_VABI ucnv_createConverter_nid_postfix(Icu::Converter* storage, const char* name,
                                                           std::int32_t* error) {
    if (!error) APS5_INVALID_ARG_EX;
    struct RestoreErrno {
        int value = errno;
        ~RestoreErrno() { errno = value; }
    } restore;
    std::int32_t initial;
    if (!GuestCopyIn_nid_no_patch(&initial, error, sizeof(initial))) GuestFault_nid_no_patch(__func__);
    if (initial > 0) return nullptr;
    RequireName(name);
    std::string copied;
    const auto rc = CopyNameTo(name, copied, __func__);
    if (rc == 12) {
        const std::int32_t failed = U_MEMORY_ALLOCATION_ERROR;
        if (!GuestCopyOut_nid_no_patch(error, &failed, sizeof(failed))) GuestFault_nid_no_patch(__func__);
        return nullptr;
    }
    if (rc != 0) GuestFault_nid_no_patch(__func__);
    std::optional<GuestArena::HostWrite> guard;
    if (storage) {
        if (reinterpret_cast<std::uintptr_t>(storage) % alignof(UConverter)) APS5_INVALID_ARG_EX;
        guard.emplace(storage, sizeof(UConverter));
        if (!guard->Open() || !GuestWritable_nid_no_patch(storage, sizeof(UConverter)))
            GuestFault_nid_no_patch(__func__);
    }
    auto status = static_cast<UErrorCode>(initial);
    std::unique_ptr<UConverter, decltype(&ucnv_close)> result(
        ucnv_createConverter(Native(storage), copied.c_str(), &status), ucnv_close);
    const auto finalStatus = static_cast<std::int32_t>(status);
    if (finalStatus != initial && !GuestCopyOut_nid_no_patch(error, &finalStatus, sizeof(finalStatus)))
        GuestFault_nid_no_patch(__func__);
    RequireData(finalStatus);
    return Guest(result.release());
}

Icu::Converter* APS5_VABI ucnv_open_nid_postfix(const char* name, std::int32_t* error) {
    return Guest(Open(name, error, __func__));
}

Icu::Converter* APS5_VABI ucnv_openU_nid_postfix(const char16_t* name, std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (!status.Ready()) return nullptr;
    if (!name) NotImplemented_nid_no_patch("libSceIcu: default converter");
    char ascii[MaxNameLength];
    bool plain = true;
    for (std::size_t length = 0;; ++length) {
        if (length == MaxNameLength) {
            *status.Native() = U_ILLEGAL_ARGUMENT_ERROR;
            status.Publish();
            return nullptr;
        }
        char16_t unit = 0;
        Read(&unit, name + length, sizeof(unit), __func__);
        plain = plain && unit <= 0x7f;
        ascii[length] = static_cast<char>(unit);
        if (unit == 0) break;
    }
    if (!plain) NotImplemented_nid_no_patch("libSceIcu: default converter");
    auto* converter = ucnv_open(ascii, status.Native());
    status.Publish();
    RequireData(*status.Native());
    return Guest(converter);
}

void APS5_VABI ucnv_close_nid_postfix(Icu::Converter* converter) {
    ucnv_close(Native(converter));
}

const char* APS5_VABI ucnv_getName_nid_postfix(const Icu::Converter* converter, std::int32_t* error) {
    return WithStatus(Required(error), __func__, [&](UErrorCode* status) {
        if (U_SUCCESS(*status)) Required(converter);
        return ucnv_getName(Native(converter), status);
    });
}

void APS5_VABI ucnv_reset_nid_postfix(Icu::Converter* converter) {
    ucnv_reset(Native(converter));
}

void APS5_VABI ucnv_resetToUnicode_nid_postfix(Icu::Converter* converter) {
    ucnv_resetToUnicode(Native(converter));
}

void APS5_VABI ucnv_resetFromUnicode_nid_postfix(Icu::Converter* converter) {
    ucnv_resetFromUnicode(Native(converter));
}

std::int8_t APS5_VABI ucnv_getMaxCharSize_nid_postfix(const Icu::Converter* converter) {
    return ucnv_getMaxCharSize(Native(Required(converter)));
}

std::int8_t APS5_VABI ucnv_getMinCharSize_nid_postfix(const Icu::Converter* converter) {
    return ucnv_getMinCharSize(Native(Required(converter)));
}

std::int32_t APS5_VABI ucnv_getType_nid_postfix(const Icu::Converter* converter) {
    return ucnv_getType(Native(Required(converter)));
}

std::int8_t APS5_VABI ucnv_isFixedWidth_nid_postfix(Icu::Converter* converter, std::int32_t* error) {
    return WithStatus(Required(error), __func__, [&](UErrorCode* status) -> std::int8_t {
        return ucnv_isFixedWidth(Native(converter), status) ? 1 : 0;
    });
}

std::int8_t APS5_VABI ucnv_isAmbiguous_nid_postfix(const Icu::Converter* converter) {
    return ucnv_isAmbiguous(Native(converter)) ? 1 : 0;
}

std::int32_t APS5_VABI ucnv_getCCSID_nid_postfix(const Icu::Converter* converter, std::int32_t* error) {
    return WithData(Required(error), __func__, [&](UErrorCode* status) {
        if (U_SUCCESS(*status)) Required(converter);
        return ucnv_getCCSID(Native(converter), status);
    });
}

std::int32_t APS5_VABI ucnv_getPlatform_nid_postfix(const Icu::Converter* converter, std::int32_t* error) {
    return WithStatus(Required(error), __func__, [&](UErrorCode* status) -> std::int32_t {
        if (U_SUCCESS(*status)) Required(converter);
        return ucnv_getPlatform(Native(converter), status);
    });
}

void APS5_VABI ucnv_getStarters_nid_postfix(const Icu::Converter* converter, std::int8_t* starters, std::int32_t* error) {
    WithStatus(error, __func__, [&](UErrorCode* status) {
        if (!status || U_FAILURE(*status)) return;
        std::array<UBool, StarterCount> local{};
        ucnv_getStarters(Native(Required(converter)), local.data(), status);
        if (U_SUCCESS(*status)) Write(starters, local.data(), sizeof(local), "ucnv_getStarters_nid_postfix");
    });
}

void APS5_VABI ucnv_getSubstChars_nid_postfix(const Icu::Converter* converter, char* bytes, std::int8_t* length, std::int32_t* error) {
    WithStatus(Required(error), __func__, [&](UErrorCode* status) {
        if (U_FAILURE(*status)) return;
        const auto* native = Native(Required(converter));
        std::int8_t size = 0;
        Read(&size, Required(length), sizeof(size), "ucnv_getSubstChars_nid_postfix");
        if (native->subCharLen > 0 && size >= native->subCharLen) Required(bytes);
        std::array<char, MaxSmallLength> local{};
        ucnv_getSubstChars(native, local.data(), &size, status);
        if (U_FAILURE(*status)) return;
        if (size > 0) Write(bytes, local.data(), static_cast<std::size_t>(size), "ucnv_getSubstChars_nid_postfix");
        Write(length, &size, sizeof(size), "ucnv_getSubstChars_nid_postfix");
    });
}

void APS5_VABI ucnv_setSubstChars_nid_postfix(Icu::Converter* converter, const char* bytes, std::int8_t length, std::int32_t* error) {
    WithStatus(Required(error), __func__, [&](UErrorCode* status) {
        if (U_FAILURE(*status)) return;
        auto* native = Native(Required(converter));
        const auto* data = native->sharedData->staticData;
        std::array<char, MaxSmallLength> local{};
        if (length > 0 && length >= data->minBytesPerChar && length <= data->maxBytesPerChar)
            Read(local.data(), Required(bytes), static_cast<std::size_t>(length), "ucnv_setSubstChars_nid_postfix");
        ucnv_setSubstChars(native, local.data(), length, status);
    });
}

void APS5_VABI ucnv_setSubstString_nid_postfix(Icu::Converter* converter, const char16_t* text, std::int32_t length, std::int32_t* error) {
    WithStatus(Required(error), __func__, [&](UErrorCode* status) { ucnv_setSubstString(Native(converter), text, length, status); });
}

void APS5_VABI ucnv_getInvalidChars_nid_postfix(const Icu::Converter* converter, char* bytes, std::int8_t* length, std::int32_t* error) {
    GetInvalid(converter, bytes, length, error, __func__, [&](char* local, std::int8_t* size, UErrorCode* status) {
        ucnv_getInvalidChars(Native(converter), local, size, status);
    });
}

void APS5_VABI ucnv_getInvalidUChars_nid_postfix(const Icu::Converter* converter, char16_t* units, std::int8_t* length,
                                                 std::int32_t* error) {
    GetInvalid(converter, units, length, error, __func__, [&](char16_t* local, std::int8_t* size, UErrorCode* status) {
        ucnv_getInvalidUChars(Native(converter), local, size, status);
    });
}

void APS5_VABI ucnv_setFallback_nid_postfix(Icu::Converter* converter, std::int8_t usesFallback) {
    ucnv_setFallback(Native(Required(converter)), usesFallback != 0);
}

std::int8_t APS5_VABI ucnv_usesFallback_nid_postfix(const Icu::Converter* converter) {
    return ucnv_usesFallback(Native(Required(converter))) ? 1 : 0;
}

std::int32_t APS5_VABI ucnv_fromUCountPending_nid_postfix(const Icu::Converter* converter, std::int32_t* error) {
    return WithStatus(error, __func__, [&](UErrorCode* status) {
        return ucnv_fromUCountPending(Native(converter), status);
    });
}

std::int32_t APS5_VABI ucnv_toUCountPending_nid_postfix(const Icu::Converter* converter, std::int32_t* error) {
    return WithStatus(error, __func__, [&](UErrorCode* status) {
        return ucnv_toUCountPending(Native(converter), status);
    });
}

void APS5_VABI ucnv_fromUnicode_nid_postfix(Icu::Converter* converter, char** target, const char* targetLimit, const char16_t** source,
                                            const char16_t* sourceLimit, std::int32_t* offsets, std::int8_t flush, std::int32_t* error) {
    WithStatus(error, __func__, [&](UErrorCode* status) {
        ucnv_fromUnicode(Native(converter), target, targetLimit, source, sourceLimit, offsets, flush != 0, status);
    });
}

void APS5_VABI ucnv_toUnicode_nid_postfix(Icu::Converter* converter, char16_t** target, const char16_t* targetLimit, const char** source,
                                          const char* sourceLimit, std::int32_t* offsets, std::int8_t flush, std::int32_t* error) {
    WithStatus(error, __func__, [&](UErrorCode* status) {
        ucnv_toUnicode(Native(converter), target, targetLimit, source, sourceLimit, offsets, flush != 0, status);
    });
}

std::int32_t APS5_VABI ucnv_fromUChars_nid_postfix(Icu::Converter* converter, char* destination, std::int32_t capacity, const char16_t* source,
                                                   std::int32_t length, std::int32_t* error) {
    return WithStatus(error, __func__, [&](UErrorCode* status) {
        return ucnv_fromUChars(Native(converter), destination, capacity, source, length, status);
    });
}

std::int32_t APS5_VABI ucnv_toUChars_nid_postfix(Icu::Converter* converter, char16_t* destination, std::int32_t capacity, const char* source,
                                                 std::int32_t length, std::int32_t* error) {
    return WithStatus(error, __func__, [&](UErrorCode* status) {
        return ucnv_toUChars(Native(converter), destination, capacity, source, length, status);
    });
}

std::int32_t APS5_VABI ucnv_getNextUChar_nid_postfix(Icu::Converter* converter, const char** source, const char* sourceLimit, std::int32_t* error) {
    return WithStatus(error, __func__, [&](UErrorCode* status) {
        return ucnv_getNextUChar(Native(converter), source, sourceLimit, status);
    });
}

void APS5_VABI ucnv_convertEx_nid_postfix(Icu::Converter* targetConverter, Icu::Converter* sourceConverter, char** target,
                                          const char* targetLimit, const char** source, const char* sourceLimit, char16_t* pivotStart,
                                          char16_t** pivotSource, char16_t** pivotTarget, const char16_t* pivotLimit, std::int8_t reset,
                                          std::int8_t flush, std::int32_t* error) {
    WithStatus(error, __func__, [&](UErrorCode* status) {
        ucnv_convertEx(Native(targetConverter), Native(sourceConverter), target, targetLimit, source, sourceLimit, pivotStart, pivotSource,
        pivotTarget, pivotLimit, reset != 0, flush != 0, status);
    });
}

std::int32_t APS5_VABI ucnv_convert_nid_postfix(const char* targetName, const char* sourceName, char* target, std::int32_t capacity,
                                                const char* source, std::int32_t length, std::int32_t* error) {
    return WithData(error, __func__, [&](UErrorCode* status) {
        std::string targetCopy;
        std::string sourceCopy;
        if (status && U_SUCCESS(*status) && Converts(target, capacity, source, length, "ucnv_convert_nid_postfix")) {
            std::int32_t probe = U_ZERO_ERROR;
            ucnv_close(Open(sourceName, &probe, "ucnv_convert_nid_postfix"));
            sourceCopy = CopyName(sourceName, "ucnv_convert_nid_postfix");
            sourceName = sourceCopy.c_str();
            if (probe <= U_ZERO_ERROR) {
                RequireName(targetName);
                targetCopy = CopyName(targetName, "ucnv_convert_nid_postfix");
                targetName = targetCopy.c_str();
            }
        }
        return ucnv_convert(targetName, sourceName, target, capacity, source, length, status);
    });
}

std::int32_t APS5_VABI ucnv_toAlgorithmic_nid_postfix(std::int32_t type, Icu::Converter* converter, char* target, std::int32_t capacity,
                                                      const char* source, std::int32_t length, std::int32_t* error) {
    return WithData(error, __func__, [&](UErrorCode* status) {
        return ucnv_toAlgorithmic(static_cast<UConverterType>(type), Native(converter), target, capacity, source, length, status);
    });
}

std::int32_t APS5_VABI ucnv_fromAlgorithmic_nid_postfix(Icu::Converter* converter, std::int32_t type, char* target, std::int32_t capacity,
                                                        const char* source, std::int32_t length, std::int32_t* error) {
    if (type < 0 || type >= UCNV_NUMBER_OF_SUPPORTED_CONVERTER_TYPES) Required(error);
    return WithData(error, __func__, [&](UErrorCode* status) {
        return ucnv_fromAlgorithmic(Native(converter), static_cast<UConverterType>(type), target, capacity, source, length, status);
    });
}

}
