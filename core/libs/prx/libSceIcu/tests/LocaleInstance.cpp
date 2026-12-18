#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/LocaleInstance.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "unicode/locid.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>
#include <vector>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU Locale check failed at line %u\n", location.line());
    std::abort();
}

std::vector<void*> liveBlocks;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    void* block = std::malloc(size);
    liveBlocks.push_back(block);
    return block;
}

void* APS5_VABI Reallocate(const void*, void*, std::size_t) {
    std::abort();
}

void APS5_VABI Release(const void*, void* block) {
    if (!block) return;
    const auto found = std::find(liveBlocks.begin(), liveBlocks.end(), block);
    Require(found != liveBlocks.end());
    liveBlocks.erase(found);
    std::free(block);
}

using Append = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size);

constexpr std::array<Append, 3> SinkVtable = {nullptr, nullptr, AppendBytes};

struct Sink {
    const Append* vtable = SinkVtable.data();
    std::string bytes;

    Icu::LocaleByteSink* Guest() { return reinterpret_cast<Icu::LocaleByteSink*>(this); }
};

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size) {
    reinterpret_cast<Sink*>(sink)->bytes.append(data, static_cast<std::size_t>(size));
}

std::string Name(const Icu::Locale& locale) {
    return _ZNK6icu_686Locale7getNameEv(&locale);
}

void Construct(Icu::Locale& locale, const char* language, const char* country = nullptr, const char* variant = nullptr,
               const char* keywords = nullptr) {
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&locale, language, country, variant, keywords);
}

using Destructor = void (APS5_VABI*)(Icu::Locale*);
using ClassId = const void* (APS5_VABI*)();

template <typename TFunction>
TFunction Slot(const Icu::Locale& locale, std::size_t index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(static_cast<const void* const*>(locale.vtable)[index]));
}

void CheckConstruction() {
    Icu::Locale us;
    Construct(us, "en", "US");
    Require(Name(us) == "en_US" && us.isBogus == 0);
    Require(_ZNK6icu_686Locale7getNameEv(&us) == us.fullNameBuffer);
    Require(_ZNK6icu_686Locale11getBaseNameEv_nid_postfix(&us) == us.fullNameBuffer);
    Require(std::string(_ZNK6icu_686Locale11getLanguageEv(&us)) == "en");
    Require(std::string(_ZNK6icu_686Locale9getScriptEv(&us)).empty());
    Require(std::string(_ZNK6icu_686Locale10getCountryEv(&us)) == "US");
    Require(std::string(_ZNK6icu_686Locale10getVariantEv(&us)).empty());
    Require(Slot<ClassId>(us, 2)() == _ZN6icu_686Locale16getStaticClassIDEv_nid_postfix());
    Require(static_cast<const std::ptrdiff_t*>(us.vtable)[-2] == 0);
    Require(_ZNK6icu_686Locale8hashCodeEv_nid_postfix(&us) == icu::Locale("en_US").hashCode());
    Require(std::string(_ZNK6icu_686Locale15getISO3LanguageEv_nid_postfix(&us)) == "eng");
    Require(std::string(_ZNK6icu_686Locale14getISO3CountryEv_nid_postfix(&us)) == "USA");
    Require(_ZNK6icu_686Locale7getLCIDEv_nid_postfix(&us) == 0x409);

    Icu::Locale preeuro;
    Construct(preeuro, "de", "AT", "__PREEURO__", "collation=phonebook");
    Require(Name(preeuro) == "de_AT_PREEURO@collation=phonebook");
    Require(std::string(preeuro.baseName) == "de_AT_PREEURO" && preeuro.baseName != preeuro.fullName);
    Require(std::string(_ZNK6icu_686Locale10getVariantEv(&preeuro)) == "PREEURO");
    Require(liveBlocks.size() == 1 && liveBlocks[0] == preeuro.baseName);

    Icu::Locale script;
    Construct(script, "zh_Hant_TW");
    Require(std::string(script.language) == "zh" && std::string(script.script) == "Hant" &&
            std::string(script.country) == "TW");

    Icu::Locale posix;
    Construct(posix, "en", nullptr, nullptr, "POSIX");
    Require(Name(posix) == "en__POSIX" && std::string(posix.country).empty());
    Require(std::string(_ZNK6icu_686Locale10getVariantEv(&posix)) == "POSIX");

    const std::string longKeyword = "collation=" + std::string(200, 'x');
    Icu::Locale large;
    Construct(large, "en", "US", nullptr, longKeyword.c_str());
    Require(Name(large) == "en_US@" + longKeyword && large.fullName != large.fullNameBuffer);
    Require(std::string(large.baseName) == "en_US" && liveBlocks.size() == 3);

    Icu::Locale bogus;
    _ZN6icu_686LocaleC2ENS0_11ELocaleTypeE_nid_postfix(&bogus, 0);
    Require(bogus.isBogus == 1 && Name(bogus).empty() && bogus.baseName == nullptr);
    Require(_ZNK6icu_686LocaleeqERKS0__nid_postfix(&bogus, &us) == 0);
    _ZN6icu_686Locale10setToBogusEv_nid_postfix(&preeuro);
    Require(preeuro.isBogus == 1 && Name(preeuro).empty() && liveBlocks.size() == 2);

    Icu::Locale tooLong;
    Construct(tooLong, "abcdefghijklm");
    Require(tooLong.isBogus == 1);

    for (Icu::Locale* locale : {&us, &preeuro, &script, &posix, &large, &bogus, &tooLong}) {
        Slot<Destructor>(*locale, 0)(locale);
    }
    Require(liveBlocks.empty());
}

void CheckCopies() {
    Icu::Locale original;
    Construct(original, "de", "AT", nullptr, "collation=phonebook");
    Icu::Locale copy;
    _ZN6icu_686LocaleC1ERKS0__nid_postfix(&copy, &original);
    Require(Name(copy) == Name(original) && copy.fullName == copy.fullNameBuffer);
    Require(copy.baseName != original.baseName && std::string(copy.baseName) == "de_AT");
    Require(_ZNK6icu_686LocaleeqERKS0__nid_postfix(&copy, &original) == 1 && liveBlocks.size() == 2);

    const char* movedBase = copy.baseName;
    Icu::Locale moved;
    _ZN6icu_686LocaleC2EOS0__nid_postfix(&moved, &copy);
    Require(moved.baseName == movedBase && moved.fullName == moved.fullNameBuffer);
    Require(copy.fullName == copy.fullNameBuffer && copy.baseName == copy.fullNameBuffer);

    Icu::Locale assigned;
    Construct(assigned, "ja", "JP");
    Require(_ZN6icu_686LocaleaSERKS0__nid_postfix(&assigned, &moved) == &assigned);
    Require(Name(assigned) == "de_AT@collation=phonebook" && liveBlocks.size() == 3);
    Require(_ZN6icu_686LocaleaSEOS0__nid_postfix(&assigned, &moved) == &assigned);
    Require(std::string(assigned.baseName) == "de_AT" && liveBlocks.size() == 2);

    Icu::Locale* cloned = _ZNK6icu_686Locale5cloneEv_nid_postfix(&original);
    Require(cloned && Name(*cloned) == Name(original) && cloned->fullName == cloned->fullNameBuffer);
    Require(liveBlocks.size() == 4);
    Slot<Destructor>(*cloned, 1)(cloned);
    Require(liveBlocks.size() == 2);

    for (Icu::Locale* locale : {&original, &copy, &moved, &assigned}) {
        _ZN6icu_686LocaleD2Ev_nid_postfix(locale);
    }
    Require(liveBlocks.empty());
}

void CheckKeywords() {
    Icu::Locale locale;
    Construct(locale, "en_US");
    std::int32_t status = 0;
    _ZN6icu_686Locale15setKeywordValueEPKcS2_R10UErrorCode_nid_postfix(&locale, "calendar", "japanese", &status);
    Require(status == 0 && Name(locale) == "en_US@calendar=japanese");
    Require(std::string(locale.baseName) == "en_US" && liveBlocks.size() == 1);

    std::array<char, 32> buffer{};
    Require(_ZNK6icu_686Locale15getKeywordValueEPKcPciR10UErrorCode_nid_postfix(
                &locale, "calendar", buffer.data(), buffer.size(), &status) == 8);
    Require(status == 0 && std::string(buffer.data()) == "japanese");

    Sink legacy;
    _ZNK6icu_686Locale15getKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
        &locale, "calendarX", 8, legacy.Guest(), &status);
    Require(status == 0 && legacy.bytes == "japanese");

    Sink unicode;
    _ZNK6icu_686Locale22getUnicodeKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
        &locale, "ca", 2, unicode.Guest(), &status);
    Require(status == 0 && unicode.bytes == "japanese");

    _ZN6icu_686Locale22setUnicodeKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(&locale, "co", 2, "phonebk", 7,
                                                                                          &status);
    Require(status == 0 && Name(locale) == "en_US@calendar=japanese;collation=phonebook");

    _ZN6icu_686Locale15setKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(&locale, "calendar", 8, "", 0,
                                                                                   &status);
    Require(status == 0 && Name(locale) == "en_US@collation=phonebook" && liveBlocks.size() == 1);

    _ZN6icu_686Locale22setUnicodeKeywordValueENS_11StringPieceES1_R10UErrorCode_nid_postfix(&locale, "zz", 2, "a=b", 3,
                                                                                          &status);
    Require(status == 1 && Name(locale) == "en_US@collation=phonebook");
    _ZN6icu_686Locale15setKeywordValueEPKcS2_R10UErrorCode_nid_postfix(&locale, "calendar", "buddhist", &status);
    Require(status == 1 && Name(locale) == "en_US@collation=phonebook");

    status = 0;
    _ZN6icu_686Locale10setToBogusEv_nid_postfix(&locale);
    Sink empty;
    _ZNK6icu_686Locale15getKeywordValueENS_11StringPieceERNS_8ByteSinkER10UErrorCode_nid_postfix(
        &locale, "collation", 9, empty.Guest(), &status);
    Require(status == 1 && empty.bytes.empty());
    _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
    Require(liveBlocks.empty());
}

void CheckKeywordOnLongName() {
    const std::string variant(160, 'X');
    Icu::Locale locale;
    Construct(locale, "en", "US", variant.c_str());
    Require(Name(locale) == "en_US_" + variant && locale.fullName != locale.fullNameBuffer);
    Require(locale.baseName == locale.fullName && liveBlocks.size() == 1);

    std::int32_t status = 0;
    _ZN6icu_686Locale15setKeywordValueEPKcS2_R10UErrorCode_nid_postfix(&locale, "calendar", "japanese", &status);
    Require(status == 0 && Name(locale) == "en_US_" + variant + "@calendar=japanese");
    Require(std::string(_ZNK6icu_686Locale11getBaseNameEv_nid_postfix(&locale)) == "en_US_" + variant);
    Require(locale.baseName != locale.fullName && liveBlocks.size() == 2);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
    Require(liveBlocks.empty());
}

void CheckLanguageTags() {
    Icu::Locale tagged;
    std::int32_t status = 0;
    Require(_ZN6icu_686Locale14forLanguageTagENS_11StringPieceER10UErrorCode_nid_postfix(&tagged, "sr-Latn-RS-x", 10,
                                                                                         &status) == &tagged);
    Require(status == 0 && Name(tagged) == "sr_Latn_RS" && std::string(tagged.script) == "Latn");
    Sink sink;
    _ZNK6icu_686Locale13toLanguageTagERNS_8ByteSinkER10UErrorCode_nid_postfix(&tagged, sink.Guest(), &status);
    Require(status == 0 && sink.bytes == "sr-Latn-RS");

    Icu::Locale rejected;
    _ZN6icu_686Locale14forLanguageTagENS_11StringPieceER10UErrorCode_nid_postfix(&rejected, "en_US", 5, &status);
    Require(status == 1 && rejected.isBogus == 1);
    Sink none;
    _ZNK6icu_686Locale13toLanguageTagERNS_8ByteSinkER10UErrorCode_nid_postfix(&rejected, none.Guest(), &status);
    Require(status == 1 && none.bytes.empty());
    status = 0;
    _ZNK6icu_686Locale13toLanguageTagERNS_8ByteSinkER10UErrorCode_nid_postfix(&rejected, none.Guest(), &status);
    Require(status == 1 && none.bytes.empty());

    for (Icu::Locale* locale : {&tagged, &rejected}) _ZN6icu_686LocaleD1Ev_nid_postfix(locale);
    Require(liveBlocks.empty());
}

void CheckStatics() {
    Require(Name(*_ZN6icu_686Locale5getUSEv_nid_postfix()) == "en_US");
    Require(Name(*_ZN6icu_686Locale7getRootEv_nid_postfix()).empty());
    Require(Name(*_ZN6icu_686Locale15getCanadaFrenchEv_nid_postfix()) == "fr_CA");
    Require(Name(*_ZN6icu_686Locale9getGermanEv_nid_postfix()) == "de");
    Require(_ZN6icu_686Locale6getPRCEv_nid_postfix() == _ZN6icu_686Locale8getChinaEv_nid_postfix());
    Require(_ZN6icu_686Locale20getSimplifiedChineseEv_nid_postfix() == _ZN6icu_686Locale8getChinaEv_nid_postfix());
    Require(_ZN6icu_686Locale21getTraditionalChineseEv_nid_postfix() == _ZN6icu_686Locale9getTaiwanEv_nid_postfix());
    Require(_ZN6icu_686Locale9getLocaleEi_nid_postfix(15) == _ZN6icu_686Locale5getUSEv_nid_postfix());
    Require(_ZN6icu_686Locale14getLocaleCacheEv_nid_postfix() + 18 == _ZN6icu_686Locale7getRootEv_nid_postfix());
    Require(_ZN6icu_686Locale15getISOCountriesEv_nid_postfix()[0] != nullptr);
    Require(_ZN6icu_686Locale15getISOLanguagesEv_nid_postfix()[0] != nullptr);
    std::int32_t count = -1;
    _ZN6icu_686Locale19getAvailableLocalesERi_nid_postfix(&count);
    Require(count == uloc_countAvailable_nid_postfix());
    Require(liveBlocks.empty());
}

void CheckDefault() {
    Icu::Locale french;
    Construct(french, "fr", "CA");
    std::int32_t status = 0;
    _ZN6icu_686Locale10setDefaultERKS0_R10UErrorCode_nid_postfix(&french, &status);
    Require(status == 0 && Name(*_ZN6icu_686Locale10getDefaultEv_nid_postfix()) == "fr_CA");
    Icu::Locale implicit;
    _ZN6icu_686LocaleC2Ev_nid_postfix(&implicit);
    Require(Name(implicit) == "fr_CA" && implicit.fullName == implicit.fullNameBuffer);
    Icu::Locale named;
    _ZN6icu_686Locale14createFromNameEPKc_nid_postfix(&named, nullptr);
    Require(Name(named) == "fr_CA");
    _ZN6icu_686LocaleD1Ev_nid_postfix(&named);
    _ZN6icu_686Locale14createFromNameEPKc_nid_postfix(&named, "ja_JP");
    Require(Name(named) == "ja_JP");
    Icu::Locale canonical;
    _ZN6icu_686Locale15createCanonicalEPKc_nid_postfix(&canonical, "ja_JP.UTF-8");
    Require(Name(canonical) == "ja_JP" && canonical.isBogus == 0);
    _ZN6icu_686Locale12canonicalizeER10UErrorCode_nid_postfix(&canonical, &status);
    Require(status == 0 && Name(canonical) == "ja_JP");
    for (Icu::Locale* locale : {&french, &implicit, &named, &canonical}) _ZN6icu_686LocaleD1Ev_nid_postfix(locale);
    Require(liveBlocks.empty());
}

void CheckLocaleBased() {
    std::array<char, Icu::LocaleFullNameCapacity> valid{};
    std::array<char, Icu::LocaleFullNameCapacity> actual{};
    valid.fill('?');
    Icu::LocaleBased based{valid.data(), actual.data()};
    _ZN6icu_6811LocaleBased12setLocaleIDsEPKcS2__nid_postfix(&based, "de_DE", "de");
    Require(std::string(valid.data()) == "de_DE" && valid.back() == 0 && std::string(actual.data()) == "de");
    std::int32_t status = 0;
    Require(_ZNK6icu_6811LocaleBased11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&based, 1, &status) ==
            valid.data());
    Require(_ZNK6icu_6811LocaleBased11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&based, 0, &status) ==
            actual.data());
    Require(status == 0);
    Icu::Locale result;
    _ZNK6icu_6811LocaleBased9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&result, &based, 1, &status);
    Require(status == 0 && Name(result) == "de_DE");
    _ZN6icu_686LocaleD1Ev_nid_postfix(&result);
    _ZNK6icu_6811LocaleBased9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(&result, &based, 2, &status);
    Require(status == 1 && Name(result).empty() && result.isBogus == 0);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&result);

    const std::string longId(200, 'a');
    _ZN6icu_6811LocaleBased12setLocaleIDsEPKcS2__nid_postfix(&based, longId.c_str(), nullptr);
    Require(std::string(valid.data()) == longId.substr(0, valid.size() - 1) && std::string(actual.data()) == "de");

    Icu::Locale us;
    Construct(us, "en", "US");
    Icu::Locale tw;
    Construct(tw, "zh_Hant_TW");
    _ZN6icu_6811LocaleBased12setLocaleIDsERKNS_6LocaleES3__nid_postfix(&based, &us, &tw);
    Require(std::string(valid.data()) == "en_US" && std::string(actual.data()) == "zh_Hant_TW");
    for (Icu::Locale* locale : {&us, &tw}) _ZN6icu_686LocaleD1Ev_nid_postfix(locale);
    Require(liveBlocks.empty());
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    CheckConstruction();
    CheckCopies();
    CheckKeywords();
    CheckKeywordOnLongName();
    CheckLanguageTags();
    CheckStatics();
    CheckDefault();
    CheckLocaleBased();
    return 0;
}
