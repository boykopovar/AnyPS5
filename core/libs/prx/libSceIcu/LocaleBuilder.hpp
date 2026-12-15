#pragma once
#include "prx/libSceIcu/LocaleInstance.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Icu {

constexpr std::int32_t CharStringStackCapacity = 40;

struct CharString {
    char* data;
    std::int32_t capacity;
    std::int8_t needToRelease;
    char stackBuffer[CharStringStackCapacity];
    std::int32_t length;
};

static_assert(offsetof(CharString, capacity) == 8);
static_assert(offsetof(CharString, needToRelease) == 12);
static_assert(offsetof(CharString, stackBuffer) == 13);
static_assert(offsetof(CharString, length) == 56);
static_assert(sizeof(CharString) == 64);

struct LocaleBuilder {
    const void* vtable;
    std::int32_t status;
    char language[9];
    char script[5];
    char region[4];
    CharString* variant;
    Locale* extensions;
};

static_assert(offsetof(LocaleBuilder, status) == 8);
static_assert(offsetof(LocaleBuilder, language) == 12);
static_assert(offsetof(LocaleBuilder, script) == 21);
static_assert(offsetof(LocaleBuilder, region) == 26);
static_assert(offsetof(LocaleBuilder, variant) == 32);
static_assert(offsetof(LocaleBuilder, extensions) == 40);
static_assert(sizeof(LocaleBuilder) == 48);

bool LocaleKeywordNames(const char* name, std::vector<std::string>& keywords, std::int32_t& status);

}

extern "C" {

void APS5_VABI _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(Icu::LocaleBuilder* self);
void APS5_VABI _ZN6icu_6813LocaleBuilderC2Ev_nid_postfix(Icu::LocaleBuilder* self);
void APS5_VABI _ZN6icu_6813LocaleBuilderD0Ev_nid_postfix(Icu::LocaleBuilder* self);
void APS5_VABI _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix(Icu::LocaleBuilder* self);
void APS5_VABI _ZN6icu_6813LocaleBuilderD2Ev_nid_postfix(Icu::LocaleBuilder* self);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder9setLocaleERKNS_6LocaleE_nid_postfix(Icu::LocaleBuilder* self,
                                                                                        const Icu::Locale* locale);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder14setLanguageTagENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* tag, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* language, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder9setScriptENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* script, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder9setRegionENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* region, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* variant, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, char key, const char* value, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(
    Icu::LocaleBuilder* self, const char* key, std::int32_t keyLength, const char* type, std::int32_t typeLength);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder25addUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* attribute, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder28removeUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(
    Icu::LocaleBuilder* self, const char* attribute, std::int32_t length);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(Icu::LocaleBuilder* self);
Icu::LocaleBuilder* APS5_VABI _ZN6icu_6813LocaleBuilder15clearExtensionsEv_nid_postfix(Icu::LocaleBuilder* self);
void APS5_VABI _ZN6icu_6813LocaleBuilder18copyExtensionsFromERKNS_6LocaleER10UErrorCode_nid_postfix(
    Icu::LocaleBuilder* self, const Icu::Locale* source, std::int32_t* status);
Icu::Locale* APS5_VABI _ZN6icu_6813LocaleBuilder5buildER10UErrorCode_nid_postfix(Icu::Locale* result,
                                                                               Icu::LocaleBuilder* self,
                                                                               std::int32_t* status);
std::int8_t APS5_VABI _ZNK6icu_6813LocaleBuilder11copyErrorToER10UErrorCode_nid_postfix(const Icu::LocaleBuilder* self,
                                                                                       std::int32_t* status);

}
