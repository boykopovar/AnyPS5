#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {

constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t UnsupportedError = 16;
constexpr std::int32_t BufferPad = 8;

struct EnumBuffer {
    std::int32_t len;
    char data[1];
};

struct CharStringsEnumeration {
    UEnumeration base;
    std::int32_t index;
    std::int32_t count;
};

struct RestoreErrno {
    int saved = errno;
    ~RestoreErrno() { errno = saved; }
};

bool CopyStatusIn(std::int32_t* status, std::int32_t& local) {
    if (!status) APS5_INVALID_ARG_EX;
    const RestoreErrno restore;
    if (!GuestCopyIn_nid_no_patch(&local, status, sizeof(local))) APS5_INVALID_ARG_EX;
    if (local > 0) return true;
    if (!GuestCopyOut_nid_no_patch(status, &local, sizeof(local))) APS5_INVALID_ARG_EX;
    return false;
}

void WriteStatusOut(std::int32_t* status, std::int32_t local) {
    const RestoreErrno restore;
    if (!GuestCopyOut_nid_no_patch(status, &local, sizeof(local))) APS5_INVALID_ARG_EX;
}

bool CopyEnumIn(const UEnumeration* enumeration, UEnumeration& local) {
    const RestoreErrno restore;
    return GuestCopyIn_nid_no_patch(&local, enumeration, sizeof(local));
}

void* GetEnumBuffer(UEnumeration* enumeration, std::int32_t capacity) {
    if (capacity < 0 || capacity > std::numeric_limits<std::int32_t>::max() - BufferPad) return nullptr;
    if (enumeration->baseContext != nullptr) {
        auto* existing = static_cast<EnumBuffer*>(enumeration->baseContext);
        if (existing->len >= capacity) {
            return existing->data;
        }
        const std::int32_t allocCap = capacity + BufferPad;
        auto* replacement = static_cast<EnumBuffer*>(malloc_nid_postfix(offsetof(EnumBuffer, data) + static_cast<std::size_t>(allocCap)));
        if (!replacement) return nullptr;
        replacement->len = allocCap;
        free_nid_postfix(enumeration->baseContext);
        enumeration->baseContext = replacement;
        return replacement->data;
    }
    const std::int32_t allocCap = capacity + BufferPad;
    auto* created = static_cast<EnumBuffer*>(malloc_nid_postfix(offsetof(EnumBuffer, data) + static_cast<std::size_t>(allocCap)));
    if (!created) return nullptr;
    created->len = allocCap;
    enumeration->baseContext = created;
    return created->data;
}

std::int32_t CheckedStrLen(const char* value) {
    if (!value) return 0;
    const RestoreErrno restore;
    std::int32_t len = 0;
    while (len < std::numeric_limits<std::int32_t>::max()) {
        char ch = 0;
        if (!GuestCopyIn_nid_no_patch(&ch, value + len, sizeof(ch))) APS5_INVALID_ARG_EX;
        if (ch == '\0') return len;
        ++len;
    }
    APS5_INVALID_ARG_EX;
}

std::int32_t CheckedU16StrLen(const char16_t* value) {
    if (!value) return 0;
    const RestoreErrno restore;
    std::int32_t len = 0;
    while (len < std::numeric_limits<std::int32_t>::max()) {
        char16_t ch = 0;
        if (!GuestCopyIn_nid_no_patch(&ch, value + len, sizeof(ch))) APS5_INVALID_ARG_EX;
        if (ch == 0) return len;
        ++len;
    }
    APS5_INVALID_ARG_EX;
}

void APS5_VABI CharStringsClose(UEnumeration* enumeration) {
    free_nid_postfix(enumeration);
}

std::int32_t APS5_VABI CharStringsCount(UEnumeration* enumeration, std::int32_t* status) {
    if (*status > 0) return 0;
    return reinterpret_cast<CharStringsEnumeration*>(enumeration)->count;
}

const char* APS5_VABI CharStringsNext(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (*status > 0) return nullptr;
    auto* state = reinterpret_cast<CharStringsEnumeration*>(enumeration);
    if (state->index >= state->count) return nullptr;
    const auto* const* strings = static_cast<const char* const*>(enumeration->context);
    const char* value = nullptr;
    {
        const RestoreErrno restore;
        if (!GuestCopyIn_nid_no_patch(&value, strings + state->index, sizeof(value))) APS5_INVALID_ARG_EX;
    }
    if (resultLength) {
        const std::int32_t len = CheckedStrLen(value);
        const RestoreErrno restore;
        if (!GuestCopyOut_nid_no_patch(resultLength, &len, sizeof(len))) APS5_INVALID_ARG_EX;
    }
    ++state->index;
    return value;
}

const char16_t* APS5_VABI UCharStringsUNext(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (*status > 0) return nullptr;
    auto* state = reinterpret_cast<CharStringsEnumeration*>(enumeration);
    if (state->index >= state->count) return nullptr;
    const auto* const* strings = static_cast<const char16_t* const*>(enumeration->context);
    const char16_t* value = nullptr;
    {
        const RestoreErrno restore;
        if (!GuestCopyIn_nid_no_patch(&value, strings + state->index, sizeof(value))) APS5_INVALID_ARG_EX;
    }
    if (resultLength) {
        const std::int32_t len = CheckedU16StrLen(value);
        const RestoreErrno restore;
        if (!GuestCopyOut_nid_no_patch(resultLength, &len, sizeof(len))) APS5_INVALID_ARG_EX;
    }
    ++state->index;
    return value;
}

void APS5_VABI CharStringsReset(UEnumeration* enumeration, std::int32_t* status) {
    if (*status > 0) return;
    reinterpret_cast<CharStringsEnumeration*>(enumeration)->index = 0;
}

}

extern "C" {

void APS5_VABI uenum_close_nid_postfix(UEnumeration* enumeration) {
    if (!enumeration) return;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) return;
    if (!local.close) {
        free_nid_postfix(enumeration);
        return;
    }
    if (local.baseContext) free_nid_postfix(local.baseContext);
    local.close(enumeration);
}

std::int32_t APS5_VABI uenum_count_nid_postfix(UEnumeration* enumeration, std::int32_t* status) {
    if (!enumeration) return -1;
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return -1;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) APS5_INVALID_ARG_EX;
    if (local.count) {
        const std::int32_t result = local.count(enumeration, &localStatus);
        WriteStatusOut(status, localStatus);
        return result;
    }
    WriteStatusOut(status, UnsupportedError);
    return -1;
}

const char16_t* APS5_VABI uenum_unext_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (!enumeration) return nullptr;
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return nullptr;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) APS5_INVALID_ARG_EX;
    if (local.uNext) {
        const char16_t* result = local.uNext(enumeration, resultLength, &localStatus);
        WriteStatusOut(status, localStatus);
        return result;
    }
    WriteStatusOut(status, UnsupportedError);
    return nullptr;
}

const char* APS5_VABI uenum_next_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (!enumeration) return nullptr;
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return nullptr;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) APS5_INVALID_ARG_EX;
    if (!local.next) {
        WriteStatusOut(status, UnsupportedError);
        return nullptr;
    }
    std::int32_t ignoredLength = 0;
    const char* result = local.next(enumeration, resultLength ? resultLength : &ignoredLength, &localStatus);
    WriteStatusOut(status, localStatus);
    return result;
}

void APS5_VABI uenum_reset_nid_postfix(UEnumeration* enumeration, std::int32_t* status) {
    if (!enumeration) return;
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) APS5_INVALID_ARG_EX;
    if (local.reset) {
        local.reset(enumeration, &localStatus);
        WriteStatusOut(status, localStatus);
        return;
    }
    WriteStatusOut(status, UnsupportedError);
}

const char16_t* APS5_VABI uenum_unextDefault_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (!enumeration) return nullptr;
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return nullptr;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) APS5_INVALID_ARG_EX;
    char16_t* ustr = nullptr;
    std::int32_t len = 0;
    if (local.next) {
        const char* cstr = local.next(enumeration, &len, &localStatus);
        if (cstr != nullptr) {
            constexpr std::int32_t maxUCharLen =
                (std::numeric_limits<std::int32_t>::max() - BufferPad) / static_cast<std::int32_t>(sizeof(char16_t)) - 1;
            if (len < 0 || len > maxUCharLen) {
                localStatus = MemoryAllocationError;
            } else {
                ustr = static_cast<char16_t*>(GetEnumBuffer(enumeration, (len + 1) * static_cast<std::int32_t>(sizeof(char16_t))));
                if (!ustr) {
                    localStatus = MemoryAllocationError;
                } else {
                    u_charsToUChars_nid_postfix(cstr, ustr, len);
                    ustr[len] = 0;
                }
            }
        }
    } else {
        localStatus = UnsupportedError;
    }
    if (resultLength) {
        const RestoreErrno restore;
        if (!GuestCopyOut_nid_no_patch(resultLength, &len, sizeof(len))) APS5_INVALID_ARG_EX;
    }
    WriteStatusOut(status, localStatus);
    return ustr;
}

const char* APS5_VABI uenum_nextDefault_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (!enumeration) return nullptr;
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return nullptr;
    UEnumeration local{};
    if (!CopyEnumIn(enumeration, local)) APS5_INVALID_ARG_EX;
    if (!local.uNext) {
        WriteStatusOut(status, UnsupportedError);
        return nullptr;
    }
    std::int32_t len = 0;
    const char16_t* ustr = local.uNext(enumeration, &len, &localStatus);
    if (resultLength) {
        const RestoreErrno restore;
        if (!GuestCopyOut_nid_no_patch(resultLength, &len, sizeof(len))) APS5_INVALID_ARG_EX;
    }
    if (!ustr) {
        WriteStatusOut(status, localStatus);
        return nullptr;
    }
    constexpr std::int32_t maxCharLen = std::numeric_limits<std::int32_t>::max() - BufferPad - 1;
    if (len < 0 || len > maxCharLen) {
        WriteStatusOut(status, MemoryAllocationError);
        return nullptr;
    }
    char* cstr = static_cast<char*>(GetEnumBuffer(enumeration, len + 1));
    if (!cstr) {
        WriteStatusOut(status, MemoryAllocationError);
        return nullptr;
    }
    u_UCharsToChars_nid_postfix(ustr, cstr, len);
    cstr[len] = '\0';
    WriteStatusOut(status, localStatus);
    return cstr;
}

UEnumeration* APS5_VABI uenum_openCharStringsEnumeration_nid_postfix(const char* const strings[], std::int32_t count, std::int32_t* status) {
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return nullptr;
    if (count < 0 || (count > 0 && strings == nullptr)) {
        WriteStatusOut(status, IllegalArgumentError);
        return nullptr;
    }
    auto* result = static_cast<CharStringsEnumeration*>(malloc_nid_postfix(sizeof(CharStringsEnumeration)));
    if (!result) {
        WriteStatusOut(status, MemoryAllocationError);
        return nullptr;
    }
    result->base.baseContext = nullptr;
    result->base.context = const_cast<char**>(strings);
    result->base.close = CharStringsClose;
    result->base.count = CharStringsCount;
    result->base.uNext = uenum_unextDefault_nid_postfix;
    result->base.next = CharStringsNext;
    result->base.reset = CharStringsReset;
    result->index = 0;
    result->count = count;
    WriteStatusOut(status, localStatus);
    return &result->base;
}

UEnumeration* APS5_VABI uenum_openUCharStringsEnumeration_nid_postfix(const char16_t* const strings[], std::int32_t count, std::int32_t* status) {
    std::int32_t localStatus = 0;
    if (CopyStatusIn(status, localStatus)) return nullptr;
    if (count < 0 || (count > 0 && strings == nullptr)) {
        WriteStatusOut(status, IllegalArgumentError);
        return nullptr;
    }
    auto* result = static_cast<CharStringsEnumeration*>(malloc_nid_postfix(sizeof(CharStringsEnumeration)));
    if (!result) {
        WriteStatusOut(status, MemoryAllocationError);
        return nullptr;
    }
    result->base.baseContext = nullptr;
    result->base.context = const_cast<char16_t**>(strings);
    result->base.close = CharStringsClose;
    result->base.count = CharStringsCount;
    result->base.uNext = UCharStringsUNext;
    result->base.next = uenum_nextDefault_nid_postfix;
    result->base.reset = CharStringsReset;
    result->index = 0;
    result->count = count;
    WriteStatusOut(status, localStatus);
    return &result->base;
}

}
