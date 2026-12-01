#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/udateintervalformat.h"
#include "unicode/udatpg.h"
#include "unicode/uformattedvalue.h"
#include "unicode/uldnames.h"
#include "unicode/ulistformatter.h"
#include "unicode/unumsys.h"
#include "unicode/upluralrules.h"
#include "unicode/ureldatefmt.h"
#include "unicode/ures.h"
#include "uresdata.h"
#include "uresimp.h"
#include <cerrno>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace {

struct GuestPosition {
    std::int32_t magic;
    std::int32_t field;
    std::int32_t start;
    std::int32_t limit;
    std::int32_t category;
    std::int8_t constraint;
};

struct HostPosState {
    UConstrainedFieldPosition* handle = nullptr;
    const void* lastValue = nullptr;
};

std::mutex& RegistryMutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<const void*, UResourceBundle*>& BundleMap() {
    static std::unordered_map<const void*, UResourceBundle*> map;
    return map;
}

std::unordered_map<void*, HostPosState>& PosMap() {
    static std::unordered_map<void*, HostPosState> map;
    return map;
}

UResourceBundle* RegisterBundle(UResourceBundle* host) {
    if (!host) return nullptr;
    std::lock_guard<std::mutex> lock(RegistryMutex());
    BundleMap()[host] = host;
    return host;
}

void RegisterFillIn(void* fillIn, UResourceBundle* host) {
    if (!fillIn || !host) return;
    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto& map = BundleMap();
    auto it = map.find(fillIn);
    if (it != map.end() && it->second != host) {
        ures_close(it->second);
    }
    map[fillIn] = host;
}

UResourceBundle* ResolveBundle(const void* resB) {
    if (!resB) return nullptr;
    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto& map = BundleMap();
    auto it = map.find(resB);
    if (it != map.end()) return it->second;
    return nullptr;
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    if (!status) throw std::invalid_argument(std::string(caller) + ": null status");
    std::int32_t value = 0;
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(caller) + ": unreadable status");
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (incoming == outgoing) return;
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(status, &outgoing, sizeof(outgoing));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(caller) + ": unwritable status");
}

const char* NormalizeLocale(const char* locale) {
    return locale ? locale : Icu::DefaultLocaleName();
}

}

namespace Icu {

void* DateIntervalOpen(const char* locale, const char16_t* skeleton, std::int32_t skeletonLength, const char16_t* tzID, std::int32_t tzIDLength, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = udtitvfmt_open(NormalizeLocale(locale), skeleton, skeletonLength, tzID, tzIDLength, &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void DateIntervalClose(void* formatter) {
    udtitvfmt_close(static_cast<UDateIntervalFormat*>(formatter));
}

void* DateIntervalOpenResult(std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = udtitvfmt_openResult(&local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void DateIntervalCloseResult(void* result) {
    udtitvfmt_closeResult(static_cast<UFormattedDateInterval*>(result));
}

void DateIntervalFormatToResult(const void* formatter, double fromDate, double toDate, void* result, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    auto local = static_cast<UErrorCode>(incoming);
    udtitvfmt_formatToResult(static_cast<const UDateIntervalFormat*>(formatter), fromDate, toDate, static_cast<UFormattedDateInterval*>(result), &local);
    WriteStatus(status, incoming, local, __func__);
}

void DateIntervalFormatCalendarToResult(const void* formatter, void* fromCalendar, void* toCalendar, void* result, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    auto local = static_cast<UErrorCode>(incoming);
    udtitvfmt_formatCalendarToResult(static_cast<const UDateIntervalFormat*>(formatter), static_cast<UCalendar*>(fromCalendar), static_cast<UCalendar*>(toCalendar), static_cast<UFormattedDateInterval*>(result), &local);
    WriteStatus(status, incoming, local, __func__);
}

const void* DateIntervalResultAsValue(const void* result, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    const auto* value = udtitvfmt_resultAsValue(static_cast<const UFormattedDateInterval*>(result), &local);
    WriteStatus(status, incoming, local, __func__);
    return value;
}

void* ListFormatterOpenForType(const char* locale, std::int32_t type, std::int32_t width, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ulistfmt_openForType(NormalizeLocale(locale), static_cast<UListFormatterType>(type), static_cast<UListFormatterWidth>(width), &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void ListFormatterClose(void* listfmt) {
    ulistfmt_close(static_cast<UListFormatter*>(listfmt));
}

void* ListFormatterOpenResult(std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ulistfmt_openResult(&local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void ListFormatterCloseResult(void* result) {
    ulistfmt_closeResult(static_cast<UFormattedList*>(result));
}

std::int32_t ListFormatterFormat(const void* listfmt, const char16_t* const strings[], const std::int32_t* stringLengths, std::int32_t stringCount, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = ulistfmt_format(static_cast<const UListFormatter*>(listfmt), strings, stringLengths, stringCount, result, resultCapacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

void ListFormatterFormatStringsToResult(const void* listfmt, const char16_t* const strings[], const std::int32_t* stringLengths, std::int32_t stringCount, void* uresult, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    auto local = static_cast<UErrorCode>(incoming);
    ulistfmt_formatStringsToResult(static_cast<const UListFormatter*>(listfmt), strings, stringLengths, stringCount, static_cast<UFormattedList*>(uresult), &local);
    WriteStatus(status, incoming, local, __func__);
}

const void* ListFormatterResultAsValue(const void* result, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    const auto* value = ulistfmt_resultAsValue(static_cast<const UFormattedList*>(result), &local);
    WriteStatus(status, incoming, local, __func__);
    return value;
}

void* DateTimePatternGeneratorOpen(const char* locale, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = udatpg_open(NormalizeLocale(locale), &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void DateTimePatternGeneratorClose(void* dtpg) {
    udatpg_close(static_cast<UDateTimePatternGenerator*>(dtpg));
}

std::int32_t DateTimePatternGeneratorGetBestPattern(void* dtpg, const char16_t* skeleton, std::int32_t length, char16_t* bestPattern, std::int32_t capacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = udatpg_getBestPattern(static_cast<UDateTimePatternGenerator*>(dtpg), skeleton, length, bestPattern, capacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t DateTimePatternGeneratorGetBestPatternWithOptions(void* dtpg, const char16_t* skeleton, std::int32_t length, std::int32_t options, char16_t* bestPattern, std::int32_t capacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = udatpg_getBestPatternWithOptions(static_cast<UDateTimePatternGenerator*>(dtpg), skeleton, length, static_cast<UDateTimePatternMatchOptions>(options), bestPattern, capacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t DateTimePatternGeneratorGetFieldDisplayName(const void* dtpg, std::int32_t field, std::int32_t width, char16_t* fieldName, std::int32_t capacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = udatpg_getFieldDisplayName(static_cast<const UDateTimePatternGenerator*>(dtpg), static_cast<UDateTimePatternField>(field), static_cast<UDateTimePGDisplayWidth>(width), fieldName, capacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t DateTimePatternGeneratorGetSkeleton(void* dtpg, const char16_t* pattern, std::int32_t length, char16_t* skeleton, std::int32_t capacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = udatpg_getSkeleton(static_cast<UDateTimePatternGenerator*>(dtpg), pattern, length, skeleton, capacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

void* NumberingSystemOpen(const char* locale, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = unumsys_open(NormalizeLocale(locale), &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void* NumberingSystemOpenByName(const char* name, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = unumsys_openByName(name, &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

UEnumeration* NumberingSystemOpenAvailableNames(std::int32_t* status) {
    return OpenHostEnumeration(status, [](UErrorCode* local) {
        return unumsys_openAvailableNames(local);
    }, __func__);
}

void NumberingSystemClose(void* unumsys) {
    unumsys_close(static_cast<UNumberingSystem*>(unumsys));
}

const char* NumberingSystemGetName(const void* unumsys) {
    if (!unumsys) return nullptr;
    return unumsys_getName(static_cast<const UNumberingSystem*>(unumsys));
}

std::int8_t NumberingSystemIsAlgorithmic(const void* unumsys) {
    if (!unumsys) return 0;
    return unumsys_isAlgorithmic(static_cast<const UNumberingSystem*>(unumsys));
}

void* PluralRulesOpenForType(const char* locale, std::int32_t type, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = uplrules_openForType(NormalizeLocale(locale), static_cast<UPluralType>(type), &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void PluralRulesClose(void* uplrules) {
    uplrules_close(static_cast<UPluralRules*>(uplrules));
}

UEnumeration* PluralRulesGetKeywords(const void* uplrules, std::int32_t* status) {
    return OpenHostEnumeration(status, [uplrules](UErrorCode* local) {
        return uplrules_getKeywords(static_cast<const UPluralRules*>(uplrules), local);
    }, __func__);
}

std::int32_t PluralRulesSelectWithFormat(const void* uplrules, double number, const void* fmt, char16_t* keyword, std::int32_t capacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = uplrules_selectWithFormat(static_cast<const UPluralRules*>(uplrules), number, static_cast<const UNumberFormat*>(fmt), keyword, capacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

void* RelativeDateTimeFormatterOpen(const char* locale, void* nfToAdopt, std::int32_t width, std::int32_t capitalizationContext, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ureldatefmt_open(NormalizeLocale(locale), static_cast<UNumberFormat*>(nfToAdopt), static_cast<UDateRelativeDateTimeFormatterStyle>(width), static_cast<UDisplayContext>(capitalizationContext), &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void RelativeDateTimeFormatterClose(void* reldatefmt) {
    ureldatefmt_close(static_cast<URelativeDateTimeFormatter*>(reldatefmt));
}

std::int32_t RelativeDateTimeFormatterFormat(const void* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = ureldatefmt_format(static_cast<const URelativeDateTimeFormatter*>(reldatefmt), offset, static_cast<URelativeDateTimeUnit>(unit), result, resultCapacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t RelativeDateTimeFormatterFormatNumeric(const void* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = ureldatefmt_formatNumeric(static_cast<const URelativeDateTimeFormatter*>(reldatefmt), offset, static_cast<URelativeDateTimeUnit>(unit), result, resultCapacity, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

const char16_t* FormattedValueGetString(const void* ufmtval, std::int32_t* pLength, std::int32_t* ec) {
    const auto incoming = ReadStatus(ec, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    std::int32_t len = 0;
    const auto* str = ufmtval_getString(static_cast<const UFormattedValue*>(ufmtval), pLength ? &len : nullptr, &local);
    WriteStatus(ec, incoming, local, __func__);
    if (pLength && local <= 0) {
        const int savedErrno = errno;
        const bool ok = GuestCopyOut_nid_no_patch(pLength, &len, sizeof(len));
        errno = savedErrno;
        if (!ok) throw std::invalid_argument("ufmtval_getString: unwritable pLength");
    }
    return str;
}

void FormattedValueReleasePosition(void* ucfpos) {
    if (!ucfpos) return;
    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto it = PosMap().find(ucfpos);
    if (it != PosMap().end()) {
        if (it->second.handle) ucfpos_close(it->second.handle);
        PosMap().erase(it);
    }
}

std::int8_t FormattedValueNextPosition(const void* ufmtval, void* ucfpos, std::int32_t* ec) {
    const auto incoming = ReadStatus(ec, __func__);
    if (incoming > 0) return 0;
    GuestPosition gp{};
    const int savedErrno = errno;
    const bool readOk = GuestCopyIn_nid_no_patch(&gp, ucfpos, sizeof(gp));
    errno = savedErrno;
    if (!readOk) {
        throw std::invalid_argument("ufmtval_nextPosition: unreadable UConstrainedFieldPosition");
    }
    if (gp.magic != 0x55434600) {
        WriteStatus(ec, incoming, static_cast<std::int32_t>(U_INVALID_FORMAT_ERROR), __func__);
        return 0;
    }

    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto& map = PosMap();
    auto& entry = map[ucfpos];
    if (!entry.handle || entry.lastValue != ufmtval) {
        if (entry.handle) {
            ucfpos_close(entry.handle);
            entry.handle = nullptr;
        }
        UErrorCode openErr = U_ZERO_ERROR;
        entry.handle = ucfpos_open(&openErr);
        if (!entry.handle || U_FAILURE(openErr)) {
            map.erase(ucfpos);
            WriteStatus(ec, incoming, static_cast<std::int32_t>(openErr), __func__);
            return 0;
        }
        if (gp.constraint == 1) {
            ucfpos_constrainCategory(entry.handle, gp.category, &openErr);
        } else if (gp.constraint == 2) {
            ucfpos_constrainField(entry.handle, gp.category, gp.field, &openErr);
        }
        if (U_FAILURE(openErr)) {
            ucfpos_close(entry.handle);
            map.erase(ucfpos);
            WriteStatus(ec, incoming, static_cast<std::int32_t>(openErr), __func__);
            return 0;
        }
        entry.lastValue = ufmtval;
    }

    auto local = static_cast<UErrorCode>(incoming);
    const std::int8_t hasNext = ufmtval_nextPosition(static_cast<const UFormattedValue*>(ufmtval), entry.handle, &local);
    if (hasNext && U_SUCCESS(local)) {
        UErrorCode readErr = U_ZERO_ERROR;
        gp.category = ucfpos_getCategory(entry.handle, &readErr);
        gp.field = ucfpos_getField(entry.handle, &readErr);
        ucfpos_getIndexes(entry.handle, &gp.start, &gp.limit, &readErr);
        const int writeErrno = errno;
        const bool writeOk = GuestCopyOut_nid_no_patch(ucfpos, &gp, sizeof(gp));
        errno = writeErrno;
        if (!writeOk) {
            throw std::invalid_argument("ufmtval_nextPosition: unwritable UConstrainedFieldPosition");
        }
    } else if (!hasNext) {
        ucfpos_close(entry.handle);
        map.erase(ucfpos);
    }
    WriteStatus(ec, incoming, local, __func__);
    return hasNext;
}

void* LocaleDisplayNamesOpenForContext(const char* locale, std::int32_t* contexts, std::int32_t length, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = uldn_openForContext(NormalizeLocale(locale), reinterpret_cast<UDisplayContext*>(contexts), length, &local);
    WriteStatus(status, incoming, local, __func__);
    return result;
}

void LocaleDisplayNamesClose(void* names) {
    uldn_close(static_cast<ULocaleDisplayNames*>(names));
}

std::int32_t LocaleDisplayNamesLocaleDisplayName(const void* names, const char* locale, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = uldn_localeDisplayName(static_cast<const ULocaleDisplayNames*>(names), locale, result, maxResultSize, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t LocaleDisplayNamesKeyValueDisplayName(const void* names, const char* key, const char* value, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = uldn_keyValueDisplayName(static_cast<const ULocaleDisplayNames*>(names), key, value, result, maxResultSize, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t LocaleDisplayNamesRegionDisplayName(const void* names, const char* region, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = uldn_regionDisplayName(static_cast<const ULocaleDisplayNames*>(names), region, result, maxResultSize, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

std::int32_t LocaleDisplayNamesScriptDisplayName(const void* names, const char* script, char16_t* result, std::int32_t maxResultSize, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return 0;
    auto local = static_cast<UErrorCode>(incoming);
    const auto len = uldn_scriptDisplayName(static_cast<const ULocaleDisplayNames*>(names), script, result, maxResultSize, &local);
    WriteStatus(status, incoming, local, __func__);
    return len;
}

void* ResourceOpen(const char* packageName, const char* locale, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* bundle = RegisterBundle(ures_open(packageName, NormalizeLocale(locale), &local));
    WriteStatus(status, incoming, local, __func__);
    return bundle;
}

void* ResourceOpenDirect(const char* packageName, const char* locale, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* bundle = RegisterBundle(ures_openDirect(packageName, NormalizeLocale(locale), &local));
    WriteStatus(status, incoming, local, __func__);
    return bundle;
}

void* ResourceOpenNoDefault(const char* packageName, const char* locale, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* bundle = RegisterBundle(ures_openNoDefault(packageName, NormalizeLocale(locale), &local));
    WriteStatus(status, incoming, local, __func__);
    return bundle;
}

void ResourceOpenFillIn(void* r, const char* packageName, const char* localeID, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!r) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return;
    }
    auto local = static_cast<UErrorCode>(incoming);
    auto* bundle = ures_open(packageName, NormalizeLocale(localeID), &local);
    if (bundle) {
        RegisterFillIn(r, bundle);
    }
    WriteStatus(status, incoming, local, __func__);
}

void ResourceOpenDirectFillIn(void* r, const char* packageName, const char* localeID, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    if (!r) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return;
    }
    auto local = static_cast<UErrorCode>(incoming);
    auto* bundle = ures_openDirect(packageName, NormalizeLocale(localeID), &local);
    if (bundle) {
        RegisterFillIn(r, bundle);
    }
    WriteStatus(status, incoming, local, __func__);
}

void ResourceClose(void* resB) {
    if (!resB) return;
    UResourceBundle* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(RegistryMutex());
        auto& map = BundleMap();
        auto it = map.find(resB);
        if (it == map.end()) {
            throw std::runtime_error("ures_close: untracked UResourceBundle");
        }
        host = it->second;
        map.erase(it);
    }
    ures_close(host);
}

void* ResourceGetByKey(const void* resB, const char* key, void* fillIn, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ures_getByKey(host, key, nullptr, &local);
    WriteStatus(status, incoming, local, __func__);
    if (result && fillIn) {
        RegisterFillIn(fillIn, result);
        return fillIn;
    }
    return RegisterBundle(result);
}

void* ResourceGetByKeyWithFallback(const void* resB, const char* inKey, void* fillIn, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ures_getByKeyWithFallback(host, inKey, nullptr, &local);
    WriteStatus(status, incoming, local, __func__);
    if (result && fillIn) {
        RegisterFillIn(fillIn, result);
        return fillIn;
    }
    return RegisterBundle(result);
}

void* ResourceGetByIndex(const void* resB, std::int32_t indexR, void* fillIn, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ures_getByIndex(host, indexR, nullptr, &local);
    WriteStatus(status, incoming, local, __func__);
    if (result && fillIn) {
        RegisterFillIn(fillIn, result);
        return fillIn;
    }
    return RegisterBundle(result);
}

void* ResourceGetNextResource(void* resB, void* fillIn, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ures_getNextResource(host, nullptr, &local);
    WriteStatus(status, incoming, local, __func__);
    if (result && fillIn) {
        RegisterFillIn(fillIn, result);
        return fillIn;
    }
    return RegisterBundle(result);
}

const char16_t* ResourceGetString(const void* resB, std::int32_t* len, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* str = ures_getString(host, len, &local);
    WriteStatus(status, incoming, local, __func__);
    return str;
}

const char16_t* ResourceGetStringByKey(const void* resB, const char* key, std::int32_t* len, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* str = ures_getStringByKey(host, key, len, &local);
    WriteStatus(status, incoming, local, __func__);
    return str;
}

const char16_t* ResourceGetStringByKeyWithFallback(const void* resB, const char* inKey, std::int32_t* len, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* str = ures_getStringByKeyWithFallback(host, inKey, len, &local);
    WriteStatus(status, incoming, local, __func__);
    return str;
}

const char16_t* ResourceGetStringByIndex(const void* resB, std::int32_t indexS, std::int32_t* len, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* str = ures_getStringByIndex(host, indexS, len, &local);
    WriteStatus(status, incoming, local, __func__);
    return str;
}

const char16_t* ResourceGetNextString(void* resB, std::int32_t* len, const char** key, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* str = ures_getNextString(host, len, key, &local);
    WriteStatus(status, incoming, local, __func__);
    return str;
}

const std::uint8_t* ResourceGetBinary(const void* resB, std::int32_t* len, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* bin = ures_getBinary(host, len, &local);
    WriteStatus(status, incoming, local, __func__);
    return bin;
}

std::int32_t ResourceGetInt(const void* resB, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return -1;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return -1;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto val = ures_getInt(host, &local);
    WriteStatus(status, incoming, local, __func__);
    return val;
}

const std::int32_t* ResourceGetIntVector(const void* resB, std::int32_t* len, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* vec = ures_getIntVector(host, len, &local);
    WriteStatus(status, incoming, local, __func__);
    return vec;
}

std::int32_t ResourceGetSize(const void* resB) {
    auto* host = ResolveBundle(resB);
    if (!host) return 0;
    return ures_getSize(host);
}

std::int32_t ResourceGetType(const void* resB) {
    auto* host = ResolveBundle(resB);
    if (!host) return URES_NONE;
    return static_cast<std::int32_t>(ures_getType(host));
}

const char* ResourceGetKey(const void* resB) {
    auto* host = ResolveBundle(resB);
    if (!host) return nullptr;
    return ures_getKey(host);
}

void ResourceGetVersion(const void* resB, std::uint8_t* versionInfo) {
    auto* host = ResolveBundle(resB);
    if (!host || !versionInfo) return;
    ures_getVersion(host, versionInfo);
}

const char* ResourceGetVersionNumber(const void* resB) {
    auto* host = ResolveBundle(resB);
    if (!host) return nullptr;
    return ures_getVersionNumber(host);
}

const char* ResourceGetVersionNumberInternal(const void* resB) {
    auto* host = ResolveBundle(resB);
    if (!host) return nullptr;
    return ures_getVersionNumberInternal(host);
}

void ResourceGetVersionByKey(const void* resB, const char* key, std::uint8_t* versionInfo, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    auto* host = ResolveBundle(resB);
    if (!host || !versionInfo) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return;
    }
    auto local = static_cast<UErrorCode>(incoming);
    ures_getVersionByKey(host, key, versionInfo, &local);
    WriteStatus(status, incoming, local, __func__);
}

const char* ResourceGetLocaleByType(const void* resB, std::int32_t type, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    const auto* loc = ures_getLocaleByType(host, static_cast<ULocDataLocaleType>(type), &local);
    WriteStatus(status, incoming, local, __func__);
    return loc;
}

UEnumeration* ResourceGetKeywordValues(const char* path, const char* keyword, std::int32_t* status) {
    return OpenHostEnumeration(status, [path, keyword](UErrorCode* local) {
        return ures_getKeywordValues(path, keyword, local);
    }, __func__);
}

void ResourceResetIterator(void* resB) {
    auto* host = ResolveBundle(resB);
    if (!host) return;
    ures_resetIterator(host);
}

void* ResourceFindResource(const char* pathToResource, void* fillIn, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto local = static_cast<UErrorCode>(incoming);
    auto* result = ures_findResource(pathToResource, nullptr, &local);
    WriteStatus(status, incoming, local, __func__);
    if (result && fillIn) {
        RegisterFillIn(fillIn, result);
        return fillIn;
    }
    return RegisterBundle(result);
}

void* ResourceFindSubResource(const void* resB, const char* pathToSubResource, void* fillIn, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return nullptr;
    auto* host = ResolveBundle(resB);
    if (!host) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return nullptr;
    }
    auto local = static_cast<UErrorCode>(incoming);
    std::string pathBuf(pathToSubResource ? pathToSubResource : "");
    auto* result = ures_findSubResource(host, pathToSubResource ? pathBuf.data() : nullptr, nullptr, &local);
    WriteStatus(status, incoming, local, __func__);
    if (result && fillIn) {
        RegisterFillIn(fillIn, result);
        return fillIn;
    }
    return RegisterBundle(result);
}

void ResourceGetValueWithFallback(const void* bundle, const char* path, void*, void* value, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    auto* host = ResolveBundle(bundle);
    if (!host || !path || !value) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return;
    }
    WriteStatus(status, incoming, static_cast<std::int32_t>(U_UNSUPPORTED_ERROR), __func__);
}

void ResourceGetAllItemsWithFallback(const void* bundle, const char* path, void* sink, std::int32_t* status) {
    const auto incoming = ReadStatus(status, __func__);
    if (incoming > 0) return;
    auto* host = ResolveBundle(bundle);
    if (!host || !path || !sink) {
        WriteStatus(status, incoming, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return;
    }
    WriteStatus(status, incoming, static_cast<std::int32_t>(U_UNSUPPORTED_ERROR), __func__);
}

}
