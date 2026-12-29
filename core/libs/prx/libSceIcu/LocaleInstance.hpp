#pragma once
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cstddef>
#include <cstdint>
#include <string>

namespace Icu {

constexpr std::size_t LocaleLanguageCapacity = 12;
constexpr std::size_t LocaleScriptCapacity = 6;
constexpr std::size_t LocaleCountryCapacity = 4;
constexpr std::size_t LocaleFullNameCapacity = 157;

struct Locale {
    const void* vtable;
    char language[LocaleLanguageCapacity];
    char script[LocaleScriptCapacity];
    char country[LocaleCountryCapacity];
    std::int32_t variantBegin;
    char* fullName;
    char fullNameBuffer[LocaleFullNameCapacity];
    char* baseName;
    std::int8_t isBogus;
};

static_assert(offsetof(Locale, language) == 8);
static_assert(offsetof(Locale, script) == 20);
static_assert(offsetof(Locale, country) == 26);
static_assert(offsetof(Locale, variantBegin) == 32);
static_assert(offsetof(Locale, fullName) == 40);
static_assert(offsetof(Locale, fullNameBuffer) == 48);
static_assert(offsetof(Locale, baseName) == 208);
static_assert(offsetof(Locale, isBogus) == 216);
static_assert(sizeof(Locale) == 224);

struct LocaleBased {
    char* valid;
    char* actual;
};

static_assert(offsetof(LocaleBased, actual) == 8);
static_assert(sizeof(LocaleBased) == 16);

struct LocaleIterator {
    const void* vtable;
};

bool ReplaceLocaleAliases(const char* name, std::string& replaced);

}

extern "C" {

void APS5_VABI _ZN6icu_686LocaleC1Ev_nid_postfix(Icu::Locale* self);
void APS5_VABI _ZN6icu_686LocaleC2Ev_nid_postfix(Icu::Locale* self);
void APS5_VABI _ZN6icu_686LocaleC1ENS0_11ELocaleTypeE_nid_postfix(Icu::Locale* self, std::int32_t type);
void APS5_VABI _ZN6icu_686LocaleC2ENS0_11ELocaleTypeE_nid_postfix(Icu::Locale* self, std::int32_t type);
void APS5_VABI _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(Icu::Locale* self, const char* language, const char* country,
                                                           const char* variant, const char* keywords);
void APS5_VABI _ZN6icu_686LocaleC2EPKcS2_S2_S2__nid_postfix(Icu::Locale* self, const char* language, const char* country,
                                                           const char* variant, const char* keywords);
void APS5_VABI _ZN6icu_686LocaleC1ERKS0__nid_postfix(Icu::Locale* self, const Icu::Locale* other);
void APS5_VABI _ZN6icu_686LocaleC2ERKS0__nid_postfix(Icu::Locale* self, const Icu::Locale* other);
void APS5_VABI _ZN6icu_686LocaleC1EOS0__nid_postfix(Icu::Locale* self, Icu::Locale* other);
void APS5_VABI _ZN6icu_686LocaleC2EOS0__nid_postfix(Icu::Locale* self, Icu::Locale* other);
void APS5_VABI _ZN6icu_686LocaleD0Ev_nid_postfix(Icu::Locale* self);
void APS5_VABI _ZN6icu_686LocaleD1Ev_nid_postfix(Icu::Locale* self);
void APS5_VABI _ZN6icu_686LocaleD2Ev_nid_postfix(Icu::Locale* self);
Icu::Locale* APS5_VABI _ZN6icu_686LocaleaSERKS0__nid_postfix(Icu::Locale* self, const Icu::Locale* other);
Icu::Locale* APS5_VABI _ZN6icu_686LocaleaSEOS0__nid_postfix(Icu::Locale* self, Icu::Locale* other);
std::int8_t APS5_VABI _ZNK6icu_686LocaleeqERKS0__nid_postfix(const Icu::Locale* self, const Icu::Locale* other);
Icu::Locale* APS5_VABI _ZNK6icu_686Locale5cloneEv_nid_postfix(const Icu::Locale* self);
Icu::Locale* APS5_VABI _ZN6icu_686Locale4initEPKca_nid_postfix(Icu::Locale* self, const char* localeId,
                                                              std::int8_t canonicalize);
void APS5_VABI _ZN6icu_686Locale12initBaseNameER10UErrorCode_nid_postfix(Icu::Locale* self, std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale10setToBogusEv_nid_postfix(Icu::Locale* self);
std::int32_t APS5_VABI _ZNK6icu_686Locale8hashCodeEv_nid_postfix(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale11getLanguageEv(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale9getScriptEv(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale10getCountryEv(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale10getVariantEv(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale7getNameEv(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale11getBaseNameEv_nid_postfix(const Icu::Locale* self);
const Icu::Locale* APS5_VABI _ZN6icu_686Locale10getDefaultEv_nid_postfix();
void APS5_VABI _ZN6icu_686Locale10setDefaultERKS0_R10UErrorCode_nid_postfix(const Icu::Locale* locale, std::int32_t* status);
Icu::Locale* APS5_VABI _ZN6icu_686Locale14forLanguageTagENS_11StringPieceER10UErrorCode_nid_postfix(
    Icu::Locale* result, const char* tag, std::int32_t length, std::int32_t* status);
void APS5_VABI _ZNK6icu_686Locale13toLanguageTagERNS_8ByteSinkER10UErrorCode_nid_postfix(
    const Icu::Locale* self, Icu::LocaleByteSink* sink, std::int32_t* status);
Icu::Locale* APS5_VABI _ZN6icu_686Locale14createFromNameEPKc_nid_postfix(Icu::Locale* result, const char* name);
Icu::Locale* APS5_VABI _ZN6icu_686Locale15createCanonicalEPKc_nid_postfix(Icu::Locale* result, const char* name);
void APS5_VABI _ZN6icu_686Locale16addLikelySubtagsER10UErrorCode_nid_postfix(Icu::Locale* self, std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale15minimizeSubtagsER10UErrorCode_nid_postfix(Icu::Locale* self, std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale12canonicalizeER10UErrorCode_nid_postfix(Icu::Locale* self, std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale14setFromPOSIXIDEPKc_nid_postfix(Icu::Locale* self, const char* posixId);
std::int32_t APS5_VABI _ZNK6icu_686Locale15getKeywordValueEPKcPciR10UErrorCode_nid_postfix(
    const Icu::Locale* self, const char* keyword, char* buffer, std::int32_t capacity, std::int32_t* status);
void APS5_VABI _ZNK6icu_686Locale15getKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
    const Icu::Locale* self, const char* keyword, std::int32_t length, Icu::LocaleByteSink* sink, std::int32_t* status);
void APS5_VABI _ZNK6icu_686Locale22getUnicodeKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
    const Icu::Locale* self, const char* keyword, std::int32_t length, Icu::LocaleByteSink* sink, std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale15setKeywordValueEPKcS2_R10UErrorCode_nid_postfix(Icu::Locale* self, const char* keyword,
                                                                                 const char* value, std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale15setKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
    Icu::Locale* self, const char* keyword, std::int32_t keywordLength, const char* value, std::int32_t valueLength,
    std::int32_t* status);
void APS5_VABI _ZN6icu_686Locale22setUnicodeKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(
    Icu::Locale* self, const char* keyword, std::int32_t keywordLength, const char* value, std::int32_t valueLength,
    std::int32_t* status);
const char* APS5_VABI _ZNK6icu_686Locale15getISO3LanguageEv_nid_postfix(const Icu::Locale* self);
const char* APS5_VABI _ZNK6icu_686Locale14getISO3CountryEv_nid_postfix(const Icu::Locale* self);
std::uint32_t APS5_VABI _ZNK6icu_686Locale7getLCIDEv_nid_postfix(const Icu::Locale* self);
const char* const* APS5_VABI _ZN6icu_686Locale15getISOCountriesEv_nid_postfix();
const char* const* APS5_VABI _ZN6icu_686Locale15getISOLanguagesEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale19getAvailableLocalesERi_nid_postfix(std::int32_t* count);
Icu::Locale* APS5_VABI _ZN6icu_686Locale14getLocaleCacheEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getLocaleEi_nid_postfix(std::int32_t id);
const Icu::Locale* APS5_VABI _ZN6icu_686Locale7getRootEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale10getEnglishEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getFrenchEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getGermanEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale10getItalianEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale11getJapaneseEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getKoreanEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale10getChineseEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale20getSimplifiedChineseEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale21getTraditionalChineseEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getFranceEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale10getGermanyEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale8getItalyEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale8getJapanEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale8getKoreaEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale8getChinaEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale6getPRCEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getTaiwanEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale5getUKEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale5getUSEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale9getCanadaEv_nid_postfix();
const Icu::Locale* APS5_VABI _ZN6icu_686Locale15getCanadaFrenchEv_nid_postfix();
void APS5_VABI _ZN6icu_686Locale8IteratorD0Ev_nid_postfix(Icu::LocaleIterator* self);
void APS5_VABI _ZN6icu_686Locale8IteratorD1Ev_nid_postfix(Icu::LocaleIterator* self);
void APS5_VABI _ZN6icu_686Locale8IteratorD2Ev_nid_postfix(Icu::LocaleIterator* self);
Icu::Locale* APS5_VABI _ZNK6icu_6811LocaleBased9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(
    Icu::Locale* result, const Icu::LocaleBased* self, std::int32_t type, std::int32_t* status);
const char* APS5_VABI _ZNK6icu_6811LocaleBased11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(
    const Icu::LocaleBased* self, std::int32_t type, std::int32_t* status);
void APS5_VABI _ZN6icu_6811LocaleBased12setLocaleIDsEPKcS2__nid_postfix(Icu::LocaleBased* self, const char* valid,
                                                                       const char* actual);
void APS5_VABI _ZN6icu_6811LocaleBased12setLocaleIDsERKNS_6LocaleES3__nid_postfix(Icu::LocaleBased* self,
                                                                                 const Icu::Locale* valid,
                                                                                 const Icu::Locale* actual);

}
