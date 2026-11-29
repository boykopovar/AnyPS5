#pragma once

#include "SceTypes.hpp"

struct UBreakIterator;
struct UText;

extern "C" {

void APS5_VABI ubrk_close(UBreakIterator* bi);
std::int32_t APS5_VABI ubrk_countAvailable();
std::int32_t APS5_VABI ubrk_current(const UBreakIterator* bi);
std::int32_t APS5_VABI ubrk_first(UBreakIterator* bi);
std::int32_t APS5_VABI ubrk_following(UBreakIterator* bi, std::int32_t offset);
const char* APS5_VABI ubrk_getAvailable(std::int32_t index);
std::int32_t APS5_VABI ubrk_getRuleStatus(UBreakIterator* bi);
std::int8_t APS5_VABI ubrk_isBoundary(UBreakIterator* bi, std::int32_t offset);
std::int32_t APS5_VABI ubrk_last(UBreakIterator* bi);
std::int32_t APS5_VABI ubrk_next(UBreakIterator* bi);
UBreakIterator* APS5_VABI ubrk_open(std::int32_t type, const char* locale, const char16_t* text,
                                  std::int32_t textLength, std::int32_t* status);
std::int32_t APS5_VABI ubrk_preceding(UBreakIterator* bi, std::int32_t offset);
std::int32_t APS5_VABI ubrk_previous(UBreakIterator* bi);
void APS5_VABI ubrk_setText(UBreakIterator* bi, const char16_t* text, std::int32_t textLength, std::int32_t* status);
void APS5_VABI ubrk_setUText(UBreakIterator* bi, UText* text, std::int32_t* status);
int APS5_VABI ucnv_cbFromUWriteBytes();
int APS5_VABI ucnv_close();
int APS5_VABI ucnv_convertEx();
int APS5_VABI ucnv_fromUnicode();
const char* APS5_VABI ucnv_getCanonicalName(const char* alias, const char* standard, std::int32_t* status);
int APS5_VABI ucnv_getName();
int APS5_VABI ucnv_open();
int APS5_VABI ucnv_reset();
int APS5_VABI ucnv_setFallback();
int APS5_VABI ucnv_setSubstChars();
int APS5_VABI ucnv_toUChars();
int APS5_VABI ucnv_toUnicode();
int APS5_VABI ucurr_getName();
int APS5_VABI ucurr_openISOCurrencies();
std::int32_t APS5_VABI uloc_canonicalize(const char* locale, char* result, std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI uloc_forLanguageTag(const char* langtag, char* localeID, std::int32_t capacity, std::int32_t* parsedLength, std::int32_t* status);
std::int32_t APS5_VABI uloc_getBaseName(const char* locale, char* result, std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI uloc_getCharacterOrientation(const char* localeId, std::int32_t* status);
std::int32_t APS5_VABI uloc_getCountry(const char* locale, char* result, std::int32_t capacity, std::int32_t* status);
const char* APS5_VABI uloc_getDefault();
const char* APS5_VABI uloc_getISO3Country(const char* locale);
const char* APS5_VABI uloc_getISO3Language(const char* locale);
const char* const* APS5_VABI uloc_getISOCountries();
const char* const* APS5_VABI uloc_getISOLanguages();
std::int32_t APS5_VABI uloc_getKeywordValue(const char* locale, const char* keyword, char* result,
                                          std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI uloc_getLanguage(const char* locale, char* result, std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI uloc_getParent(const char* locale, char* result, std::int32_t capacity,
                                                  std::int32_t* status);
std::int32_t APS5_VABI uloc_getScript(const char* locale, char* result, std::int32_t capacity, std::int32_t* status);
std::int8_t APS5_VABI uloc_isRightToLeft_nid_postfix(const char* locale);
void APS5_VABI uloc_setDefault_nid_postfix(const char* newDefaultLocale, std::int32_t* status);
const char* APS5_VABI uloc_toLegacyKey_nid_postfix(const char* keyword);
const char* APS5_VABI uloc_toUnicodeLocaleKey_nid_postfix(const char* keyword);
const char* APS5_VABI uloc_toLegacyType_nid_postfix(const char* keyword, const char* value);
const char* APS5_VABI uloc_toUnicodeLocaleType(const char* keyword, const char* value);
std::int32_t APS5_VABI uloc_toLanguageTag(const char* localeID, char* langtag, std::int32_t capacity, std::int8_t strict, std::int32_t* status);
const char* APS5_VABI uprv_getDefaultLocaleID_nid_postfix();
double APS5_VABI uprv_getRawUTCtime_nid_postfix();
double APS5_VABI uprv_getUTCtime_nid_postfix();
int APS5_VABI ures_getByKey();
int APS5_VABI ures_getStringByKey();
int APS5_VABI ures_open();
int APS5_VABI utext_openConstUnicodeString();
int APS5_VABI utext_openUChars();
int APS5_VABI utext_setup();

}
