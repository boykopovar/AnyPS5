#pragma once

#include <cstdint>

struct UEnumeration;

namespace Icu {

void* DateIntervalOpen(const char* locale, const char16_t* skeleton, std::int32_t skeletonLength, const char16_t* tzID, std::int32_t tzIDLength, std::int32_t* status);
void DateIntervalClose(void* formatter);
void* DateIntervalOpenResult(std::int32_t* status);
void DateIntervalCloseResult(void* result);
void DateIntervalFormatToResult(const void* formatter, double fromDate, double toDate, void* result, std::int32_t* status);
void DateIntervalFormatCalendarToResult(const void* formatter, void* fromCalendar, void* toCalendar, void* result, std::int32_t* status);
const void* DateIntervalResultAsValue(const void* result, std::int32_t* status);

void* ListFormatterOpenForType(const char* locale, std::int32_t type, std::int32_t width, std::int32_t* status);
void ListFormatterClose(void* listfmt);
void* ListFormatterOpenResult(std::int32_t* status);
void ListFormatterCloseResult(void* result);
std::int32_t ListFormatterFormat(const void* listfmt, const char16_t* const strings[], const std::int32_t* stringLengths, std::int32_t stringCount, char16_t* result, std::int32_t resultCapacity, std::int32_t* status);
void ListFormatterFormatStringsToResult(const void* listfmt, const char16_t* const strings[], const std::int32_t* stringLengths, std::int32_t stringCount, void* uresult, std::int32_t* status);
const void* ListFormatterResultAsValue(const void* result, std::int32_t* status);

void* DateTimePatternGeneratorOpen(const char* locale, std::int32_t* status);
void DateTimePatternGeneratorClose(void* dtpg);
std::int32_t DateTimePatternGeneratorGetBestPattern(void* dtpg, const char16_t* skeleton, std::int32_t length, char16_t* bestPattern, std::int32_t capacity, std::int32_t* status);
std::int32_t DateTimePatternGeneratorGetBestPatternWithOptions(void* dtpg, const char16_t* skeleton, std::int32_t length, std::int32_t options, char16_t* bestPattern, std::int32_t capacity, std::int32_t* status);
std::int32_t DateTimePatternGeneratorGetFieldDisplayName(const void* dtpg, std::int32_t field, std::int32_t width, char16_t* fieldName, std::int32_t capacity, std::int32_t* status);
std::int32_t DateTimePatternGeneratorGetSkeleton(void* dtpg, const char16_t* pattern, std::int32_t length, char16_t* skeleton, std::int32_t capacity, std::int32_t* status);

void* NumberingSystemOpen(const char* locale, std::int32_t* status);
void* NumberingSystemOpenByName(const char* name, std::int32_t* status);
UEnumeration* NumberingSystemOpenAvailableNames(std::int32_t* status);
void NumberingSystemClose(void* unumsys);
const char* NumberingSystemGetName(const void* unumsys);
std::int8_t NumberingSystemIsAlgorithmic(const void* unumsys);

void* PluralRulesOpenForType(const char* locale, std::int32_t type, std::int32_t* status);
void PluralRulesClose(void* uplrules);
UEnumeration* PluralRulesGetKeywords(const void* uplrules, std::int32_t* status);
std::int32_t PluralRulesSelectWithFormat(const void* uplrules, double number, const void* fmt, char16_t* keyword, std::int32_t capacity, std::int32_t* status);

void* RelativeDateTimeFormatterOpen(const char* locale, void* nfToAdopt, std::int32_t width, std::int32_t capitalizationContext, std::int32_t* status);
void RelativeDateTimeFormatterClose(void* reldatefmt);
std::int32_t RelativeDateTimeFormatterFormat(const void* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status);
std::int32_t RelativeDateTimeFormatterFormatNumeric(const void* reldatefmt, double offset, std::int32_t unit, char16_t* result, std::int32_t resultCapacity, std::int32_t* status);

const char16_t* FormattedValueGetString(const void* ufmtval, std::int32_t* pLength, std::int32_t* ec);
std::int8_t FormattedValueNextPosition(const void* ufmtval, void* ucfpos, std::int32_t* ec);

void* LocaleDisplayNamesOpenForContext(const char* locale, std::int32_t* contexts, std::int32_t length, std::int32_t* status);
void LocaleDisplayNamesClose(void* names);
std::int32_t LocaleDisplayNamesLocaleDisplayName(const void* names, const char* locale, char16_t* result, std::int32_t maxResultSize, std::int32_t* status);
std::int32_t LocaleDisplayNamesKeyValueDisplayName(const void* names, const char* key, const char* value, char16_t* result, std::int32_t maxResultSize, std::int32_t* status);
std::int32_t LocaleDisplayNamesRegionDisplayName(const void* names, const char* region, char16_t* result, std::int32_t maxResultSize, std::int32_t* status);
std::int32_t LocaleDisplayNamesScriptDisplayName(const void* names, const char* script, char16_t* result, std::int32_t maxResultSize, std::int32_t* status);

void* ResourceOpen(const char* packageName, const char* locale, std::int32_t* status);
void* ResourceOpenDirect(const char* packageName, const char* locale, std::int32_t* status);
void* ResourceOpenNoDefault(const char* packageName, const char* locale, std::int32_t* status);
void ResourceOpenFillIn(void* r, const char* packageName, const char* localeID, std::int32_t* status);
void ResourceOpenDirectFillIn(void* r, const char* packageName, const char* localeID, std::int32_t* status);
void ResourceClose(void* resB);
void* ResourceGetByKey(const void* resB, const char* key, void* fillIn, std::int32_t* status);
void* ResourceGetByKeyWithFallback(const void* resB, const char* inKey, void* fillIn, std::int32_t* status);
void* ResourceGetByIndex(const void* resB, std::int32_t indexR, void* fillIn, std::int32_t* status);
void* ResourceGetNextResource(void* resB, void* fillIn, std::int32_t* status);
const char16_t* ResourceGetString(const void* resB, std::int32_t* len, std::int32_t* status);
const char16_t* ResourceGetStringByKey(const void* resB, const char* key, std::int32_t* len, std::int32_t* status);
const char16_t* ResourceGetStringByKeyWithFallback(const void* resB, const char* inKey, std::int32_t* len, std::int32_t* status);
const char16_t* ResourceGetStringByIndex(const void* resB, std::int32_t indexS, std::int32_t* len, std::int32_t* status);
const char16_t* ResourceGetNextString(void* resB, std::int32_t* len, const char** key, std::int32_t* status);
const std::uint8_t* ResourceGetBinary(const void* resB, std::int32_t* len, std::int32_t* status);
std::int32_t ResourceGetInt(const void* resB, std::int32_t* status);
const std::int32_t* ResourceGetIntVector(const void* resB, std::int32_t* len, std::int32_t* status);
std::int32_t ResourceGetSize(const void* resB);
std::int32_t ResourceGetType(const void* resB);
const char* ResourceGetKey(const void* resB);
void ResourceGetVersion(const void* resB, std::uint8_t* versionInfo);
const char* ResourceGetVersionNumber(const void* resB);
const char* ResourceGetVersionNumberInternal(const void* resB);
void ResourceGetVersionByKey(const void* resB, const char* key, std::uint8_t* versionInfo, std::int32_t* status);
const char* ResourceGetLocaleByType(const void* resB, std::int32_t type, std::int32_t* status);
UEnumeration* ResourceGetKeywordValues(const char* path, const char* keyword, std::int32_t* status);
void ResourceResetIterator(void* resB);
void* ResourceFindResource(const char* pathToResource, void* fillIn, std::int32_t* status);
void* ResourceFindSubResource(const void* resB, const char* pathToSubResource, void* fillIn, std::int32_t* status);
void ResourceGetValueWithFallback(const void* bundle, const char* path, void* tempFillIn, void* value, std::int32_t* status);
void ResourceGetAllItemsWithFallback(const void* bundle, const char* path, void* sink, std::int32_t* status);
std::int32_t ResourceSwap(const void* ds, const void* inData, std::int32_t length, void* outData, std::int32_t* status);

}
