#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <cstring>

namespace {

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t UnsupportedError = 16;
constexpr std::int32_t BufferPad = 8;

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

void* Buffer(UEnumeration* enumeration, std::int32_t capacity) {
    std::int32_t length = 0;
    if (enumeration->baseContext) std::memcpy(&length, enumeration->baseContext, sizeof(length));
    if (!enumeration->baseContext || length < capacity) {
        capacity += BufferPad;
        enumeration->baseContext = realloc_nid_postfix(enumeration->baseContext, sizeof(std::int32_t) + capacity);
        if (!enumeration->baseContext) return nullptr;
        std::memcpy(enumeration->baseContext, &capacity, sizeof(capacity));
    }
    return static_cast<char*>(enumeration->baseContext) + sizeof(std::int32_t);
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
    if (Failed(enumeration, status)) return;
    if (enumeration->reset) enumeration->reset(enumeration, status);
    else *status = UnsupportedError;
}

const char16_t* APS5_VABI uenum_unextDefault_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (!enumeration || !status) APS5_INVALID_ARG_EX;
    char16_t* units = nullptr;
    std::int32_t length = 0;
    if (enumeration->next) {
        const char* chars = enumeration->next(enumeration, &length, status);
        if (chars) {
            units = static_cast<char16_t*>(Buffer(enumeration, (length + 1) * static_cast<std::int32_t>(sizeof(char16_t))));
            if (units) u_charsToUChars_nid_postfix(chars, units, length + 1);
            else *status = MemoryAllocationError;
        }
    } else {
        *status = UnsupportedError;
    }
    if (resultLength) *resultLength = length;
    return units;
}

const char* APS5_VABI uenum_nextDefault_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (!enumeration || !resultLength || !status) APS5_INVALID_ARG_EX;
    if (!enumeration->uNext) {
        *status = UnsupportedError;
        return nullptr;
    }
    const char16_t* units = enumeration->uNext(enumeration, resultLength, status);
    if (!units) return nullptr;
    auto* chars = static_cast<char*>(Buffer(enumeration, *resultLength + 1));
    if (!chars) {
        *status = MemoryAllocationError;
        return nullptr;
    }
    u_UCharsToChars_nid_postfix(units, chars, *resultLength + 1);
    return chars;
}

}
