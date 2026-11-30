#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>

namespace {

constexpr std::int32_t UnsupportedError = 16;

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

}
