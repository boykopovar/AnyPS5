#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <stdexcept>

namespace {

bool Failure(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    const int savedErrno = errno;
    std::int32_t value = 0;
    const bool ok = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(caller) + ": unreadable status");
    return value > 0;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(caller) + ": unwritable status");
}

}

extern "C" {

void APS5_VABI uldn_close_nid_postfix(ULocaleDisplayNames* names) {
    if (!names) return;
    Icu::LocaleDisplayNamesClose(names);
}

std::int32_t APS5_VABI uldn_keyValueDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* key, const char* value, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if (!names || !key || !value || (!result && maxResultSize > 0) || maxResultSize < 0) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    return Icu::LocaleDisplayNamesKeyValueDisplayName(names, key, value, result, maxResultSize, status);
}

std::int32_t APS5_VABI uldn_localeDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* locale, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if (!names || !locale || (!result && maxResultSize > 0) || maxResultSize < 0) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    return Icu::LocaleDisplayNamesLocaleDisplayName(names, locale, result, maxResultSize, status);
}

ULocaleDisplayNames* APS5_VABI uldn_openForContext_nid_postfix(const char* locale, std::int32_t* contexts, std::int32_t length, std::int32_t* status) {
    if (Failure(status, __func__)) return nullptr;
    if ((contexts == nullptr && length != 0) || length < 0) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return nullptr;
    }
    return static_cast<ULocaleDisplayNames*>(Icu::LocaleDisplayNamesOpenForContext(locale, contexts, length, status));
}

std::int32_t APS5_VABI uldn_regionDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* region, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if (!names || !region || (!result && maxResultSize > 0) || maxResultSize < 0) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    return Icu::LocaleDisplayNamesRegionDisplayName(names, region, result, maxResultSize, status);
}

std::int32_t APS5_VABI uldn_scriptDisplayName_nid_postfix(const ULocaleDisplayNames* names, const char* script, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    if (Failure(status, __func__)) return 0;
    if (!names || !script || (!result && maxResultSize > 0) || maxResultSize < 0) {
        WriteStatus(status, Icu::IllegalArgument, __func__);
        return 0;
    }
    return Icu::LocaleDisplayNamesScriptDisplayName(names, script, result, maxResultSize, status);
}

}
