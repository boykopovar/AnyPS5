#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/LocaleBuilder.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU LocaleBuilder check failed at line %u\n", location.line());
    std::abort();
}

std::vector<void*> liveBlocks;
std::vector<std::size_t> rejectedSizes;
std::size_t readOnlySize = 0;
std::vector<void*> readOnlyBlocks;

void* MapReadOnly() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return page;
}

void Unmap(void* page) {
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)));
#endif
}

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (std::find(rejectedSizes.begin(), rejectedSizes.end(), size) != rejectedSizes.end()) return nullptr;
    void* block = size == readOnlySize ? MapReadOnly() : std::malloc(size);
    if (size == readOnlySize) readOnlyBlocks.push_back(block);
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
    const auto readOnly = std::find(readOnlyBlocks.begin(), readOnlyBlocks.end(), block);
    if (readOnly == readOnlyBlocks.end()) {
        std::free(block);
        return;
    }
    readOnlyBlocks.erase(readOnly);
    Unmap(block);
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;

std::int32_t Length(const char* text) {
    return static_cast<std::int32_t>(std::strlen(text));
}

std::string Build(Icu::LocaleBuilder& builder, std::int32_t& status) {
    Icu::Locale locale;
    Require(_ZN6icu_6813LocaleBuilder5buildER10UErrorCode_nid_postfix(&locale, &builder, &status) == &locale);
    const std::string name = locale.isBogus ? "<bogus>" : _ZNK6icu_686Locale7getNameEv(&locale);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
    return name;
}

std::string Build(Icu::LocaleBuilder& builder) {
    std::int32_t status = 0;
    const std::string name = Build(builder, status);
    Require(status == 0);
    return name;
}

void SetLocale(Icu::LocaleBuilder& builder, const char* name) {
    Icu::Locale locale;
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&locale, name, nullptr, nullptr, nullptr);
    Require(_ZN6icu_6813LocaleBuilder9setLocaleERKNS_6LocaleE_nid_postfix(&builder, &locale) == &builder);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
}

void SetDefault(const char* name) {
    Icu::Locale locale;
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&locale, name, nullptr, nullptr, nullptr);
    std::int32_t status = 0;
    _ZN6icu_686Locale10setDefaultERKS0_R10UErrorCode_nid_postfix(&locale, &status);
    Require(status == 0);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
}

std::size_t UseDefault(const char* name) {
    SetDefault(name);
    Icu::Locale locale;
    _ZN6icu_686LocaleC1Ev_nid_postfix(&locale);
    _ZN6icu_686LocaleD1Ev_nid_postfix(&locale);
    return liveBlocks.size();
}

using Destructor = void (APS5_VABI*)(Icu::LocaleBuilder*);

Destructor Slot(const void* const* vtable, std::size_t index) {
    return reinterpret_cast<Destructor>(const_cast<void*>(vtable[index]));
}

void CheckDestructorSlots(const void* const* vtable) {
    Icu::LocaleBuilder complete;
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(&complete);
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&complete, "VALENCIA", 8);
    Require(complete.variant && liveBlocks.size() == 1);
    Slot(vtable, 0)(&complete);
    Require(liveBlocks.empty());

    auto* deleting = static_cast<Icu::LocaleBuilder*>(uprv_malloc_nid_postfix(sizeof(Icu::LocaleBuilder)));
    Require(deleting != nullptr);
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(deleting);
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(deleting, "VALENCIA", 8);
    Require(deleting->variant && liveBlocks.size() == 2);
    Slot(vtable, 1)(deleting);
    Require(liveBlocks.empty());
}

void CheckFields() {
    Icu::LocaleBuilder builder;
    std::memset(&builder, 0x5a, sizeof(builder));
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(&builder);
    Require(builder.status == 0 && builder.language[0] == 0 && builder.variant == nullptr && builder.extensions == nullptr);
    const auto* vtable = static_cast<const void* const*>(builder.vtable);
#ifndef _WIN32
    Require(vtable[0] == reinterpret_cast<const void*>(&_ZN6icu_6813LocaleBuilderD1Ev_nid_postfix));
    Require(vtable[1] == reinterpret_cast<const void*>(&_ZN6icu_6813LocaleBuilderD0Ev_nid_postfix));
#endif
    Require(reinterpret_cast<const std::ptrdiff_t*>(vtable)[-2] == 0);
    Require(Build(builder) == "");
    using ClassId = const void* (APS5_VABI*)(const void*);
    Require(reinterpret_cast<ClassId>(const_cast<void*>(vtable[2]))(&builder) == nullptr);
    CheckDestructorSlots(vtable);

    Require(_ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, "sr", 2) == &builder);
    _ZN6icu_6813LocaleBuilder9setScriptENS_11StringPieceE_nid_postfix(&builder, "Latnx", 4);
    _ZN6icu_6813LocaleBuilder9setRegionENS_11StringPieceE_nid_postfix(&builder, "RS", 2);
    Require(std::string(builder.language) == "sr" && std::string(builder.script) == "Latn" && std::string(builder.region) == "RS");
    Require(Build(builder) == "sr_Latn_RS");

    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "VALENCIA", 8);
    Require(builder.variant && std::string(builder.variant->data) == "valencia" && builder.variant->length == 8);
    Require(builder.variant->data == builder.variant->stackBuffer && liveBlocks.size() == 1);
    Require(Build(builder) == "sr_Latn_RS_VALENCIA");

    const char* longVariant = "abcde_fghij_klmno_pqrst_uvwxy_zabcd_efghi";
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, longVariant, Length(longVariant));
    Require(builder.variant->data != builder.variant->stackBuffer && builder.variant->needToRelease == 1);
    Require(builder.variant->capacity == 42 + Icu::CharStringStackCapacity && liveBlocks.size() == 2);
    Require(std::string(builder.variant->data) == "abcde-fghij-klmno-pqrst-uvwxy-zabcd-efghi");
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "", 0);
    Require(builder.variant == nullptr && liveBlocks.empty());

    _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, "", 0);
    _ZN6icu_6813LocaleBuilder9setRegionENS_11StringPieceE_nid_postfix(&builder, "419", 3);
    _ZN6icu_6813LocaleBuilder9setScriptENS_11StringPieceE_nid_postfix(&builder, "", 0);
    Require(Build(builder) == "_419");

    _ZN6icu_6813LocaleBuilder9setRegionENS_11StringPieceE_nid_postfix(&builder, "1234", 4);
    Require(builder.status == IllegalArgument);
    _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, "de", 2);
    Require(builder.language[0] == 0);
    std::int32_t status = 0;
    Require(_ZNK6icu_6813LocaleBuilder11copyErrorToER10UErrorCode_nid_postfix(&builder, &status) == 1);
    Require(status == IllegalArgument);
    status = 7;
    Require(_ZNK6icu_6813LocaleBuilder11copyErrorToER10UErrorCode_nid_postfix(&builder, &status) == 1 && status == 7);
    status = 0;
    Require(Build(builder, status) == "<bogus>" && status == IllegalArgument);

    Require(_ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder) == &builder);
    Require(builder.status == 0 && builder.region[0] == 0);
    for (const char* bad : {"a", "abcdefghi", "e1"}) {
        _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, bad, Length(bad));
        Require(builder.status == IllegalArgument);
        _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);
    }
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "abc", 3);
    Require(builder.status == IllegalArgument && builder.variant == nullptr && liveBlocks.empty());
    _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix(&builder);
}

void CheckExtensions() {
    std::size_t baseline = UseDefault("fr_CA");
    Icu::LocaleBuilder builder;
    _ZN6icu_6813LocaleBuilderC2Ev_nid_postfix(&builder);
    _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, "en", 2);
    Require(_ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 'u', "CA-buddhist", 11) ==
            &builder);
    Require(builder.status == 0 && builder.extensions && liveBlocks.size() == baseline + 2);
    Require(std::string(builder.extensions->fullName) == "fr_CA@calendar=buddhist");
    Require(Build(builder) == "en@calendar=buddhist");

    _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(&builder, "co", 2, "phonebk", 7);
    Require(Build(builder) == "en@calendar=buddhist;collation=phonebook");
    _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(&builder, "co", 2, nullptr, 0);
    Require(Build(builder) == "en@calendar=buddhist");

    _ZN6icu_6813LocaleBuilder25addUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(&builder, "XYZ", 3);
    _ZN6icu_6813LocaleBuilder25addUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(&builder, "abc", 3);
    Require(builder.status == 0);
    std::int32_t status = 0;
    std::array<char, 32> value{};
    _ZNK6icu_686Locale15getKeywordValueEPKcPciR10UErrorCode_nid_postfix(builder.extensions, "attribute", value.data(),
                                                                       value.size(), &status);
    Require(status == 0 && std::string(value.data()) == "abc_xyz");
    _ZN6icu_6813LocaleBuilder25addUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(&builder, "def", 3);
    value.fill(0);
    _ZNK6icu_686Locale15getKeywordValueEPKcPciR10UErrorCode_nid_postfix(builder.extensions, "attribute", value.data(),
                                                                       value.size(), &status);
    Require(status == 0 && std::string(value.data()) == "abc-xyz_def");
    _ZN6icu_6813LocaleBuilder28removeUnicodeLocaleAttributeENS_11StringPieceE_nid_postfix(&builder, "ABC", 3);
    Require(Build(builder) == "en@attribute=xyz-def;calendar=buddhist");

    _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 'u', "", 0);
    Require(Build(builder) == "en");
    _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 'x', "Foo_bar", 7);
    Require(Build(builder) == "en@x=foo-bar");
    _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 'u', "nu-thai", 7);
    Require(builder.status == IllegalArgument && std::string(builder.extensions->fullName) == "fr_CA@x=foo-bar");
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);
    _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, "en", 2);

    _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 't', "a", 1);
    Require(builder.status == IllegalArgument);
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);
    Require(builder.extensions == nullptr && liveBlocks.size() == baseline);
    _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, '-', "abc", 3);
    Require(builder.status == IllegalArgument);
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);
    _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(&builder, "c", 1, "x", 1);
    Require(builder.status == IllegalArgument && builder.extensions == nullptr);
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);

    baseline = UseDefault("de_DE@collation=phonebook");
    _ZN6icu_6813LocaleBuilder11setLanguageENS_11StringPieceE_nid_postfix(&builder, "en", 2);
    _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(&builder, "ca", 2, "japanese", 8);
    Require(Build(builder) == "en@calendar=japanese;collation=phonebook");
    Require(_ZN6icu_6813LocaleBuilder15clearExtensionsEv_nid_postfix(&builder) == &builder);
    Require(builder.extensions == nullptr && liveBlocks.size() == baseline && Build(builder) == "en");

    Icu::Locale source;
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&source, "th_TH@numbers=thai", nullptr, nullptr, nullptr);
    status = 0;
    _ZN6icu_6813LocaleBuilder18copyExtensionsFromERKNS_6LocaleER10UErrorCode_nid_postfix(&builder, &source, &status);
    Require(status == 0 && Build(builder) == "en@collation=phonebook;numbers=thai");
    _ZN6icu_686LocaleD1Ev_nid_postfix(&source);
    _ZN6icu_6813LocaleBuilderD2Ev_nid_postfix(&builder);
    Require(liveBlocks.size() == baseline);
}

void CheckAllocationFailures() {
    const std::size_t baseline = UseDefault("en_US");
    Icu::LocaleBuilder builder;
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(&builder);
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "VALENCIA", 8);
    Require(builder.variant && liveBlocks.size() == baseline + 1);
    const char* longVariant = "abcde_fghij_klmno_pqrst_uvwxy_zabcd_efghi";
    rejectedSizes = {42 + Icu::CharStringStackCapacity};
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, longVariant, Length(longVariant));
    rejectedSizes.clear();
    Require(builder.status == 0 && builder.variant->capacity == 42 && builder.variant->needToRelease == 1);
    Require(liveBlocks.size() == baseline + 2);
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "VALENCIA", 8);
    const auto* kept = builder.variant;
    rejectedSizes = {42 + Icu::CharStringStackCapacity, 42};
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, longVariant, Length(longVariant));
    rejectedSizes.clear();
    Require(builder.status == MemoryAllocation && builder.variant == kept && std::string(kept->data) == "valencia");
    Require(liveBlocks.size() == baseline + 1);
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);
    Require(liveBlocks.size() == baseline);

    readOnlySize = sizeof(Icu::Locale);
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder23setUnicodeLocaleKeywordENS_11StringPieceES1__nid_postfix(&builder, "ca", 2, "japanese", 8); }));
    readOnlySize = 0;
    Require(builder.status == 0 && builder.extensions == nullptr && liveBlocks.size() == baseline && readOnlyBlocks.empty());

    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "VALENCIA", 8);
    const auto* held = builder.variant;
    readOnlySize = sizeof(Icu::CharString);
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, "ROZAJ", 5); }));
    readOnlySize = 42 + Icu::CharStringStackCapacity;
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, longVariant, Length(longVariant)); }));
    readOnlySize = 0;
    Require(builder.status == 0 && builder.variant == held && std::string(held->data) == "valencia");
    Require(liveBlocks.size() == baseline + 1 && readOnlyBlocks.empty());
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);

    readOnlySize = 6;
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 'u', "ca-buddhist", 11); }));
    readOnlySize = 0;
    Require(builder.extensions != nullptr && readOnlyBlocks.size() == 1);
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);
    Require(liveBlocks.size() == baseline && readOnlyBlocks.empty());

    Icu::Locale source;
    _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&source, "en_US", nullptr, nullptr, nullptr);
    readOnlySize = sizeof(Icu::Locale);
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder9setLocaleERKNS_6LocaleE_nid_postfix(&builder, &source); }));
    readOnlySize = 0;
    Require(builder.extensions == nullptr && liveBlocks.size() == baseline && readOnlyBlocks.empty());
    _ZN6icu_686LocaleD1Ev_nid_postfix(&source);

    readOnlySize = sizeof(Icu::Locale);
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder14setLanguageTagENS_11StringPieceE_nid_postfix(&builder, "en-u-ca-japanese", 16); }));
    readOnlySize = 0;
    Require(builder.extensions == nullptr && liveBlocks.size() == baseline && readOnlyBlocks.empty());
    _ZN6icu_6813LocaleBuilder5clearEv_nid_postfix(&builder);

    SetLocale(builder, "en_US@calendar=a");
    std::string variant;
    for (int index = 1; index <= 20; ++index) {
        char subtag[16];
        std::snprintf(subtag, sizeof(subtag), "%svar%05d", variant.empty() ? "" : "_", index);
        variant += subtag;
    }
    _ZN6icu_6813LocaleBuilder10setVariantENS_11StringPieceE_nid_postfix(&builder, variant.c_str(), Length(variant.c_str()));
    Require(builder.status == 0 && builder.extensions && builder.variant);
    const std::size_t built = liveBlocks.size();
    auto* status = static_cast<std::int32_t*>(MapReadOnly());
    Icu::Locale locale;
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder5buildER10UErrorCode_nid_postfix(&locale, &builder, status); }));
    Unmap(status);
    Require(liveBlocks.size() == built);
    std::int32_t writable = 0;
    Require(Build(builder, writable) == "<bogus>" && writable == IllegalArgument && liveBlocks.size() == built);
    _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix(&builder);
    Require(liveBlocks.size() == baseline);
}

void CheckLocales() {
    const std::size_t baseline = UseDefault("en_US");
    Icu::LocaleBuilder builder;
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(&builder);
    SetLocale(builder, "de_DE_1901@collation=phonebook");
    Require(std::string(builder.language) == "de" && std::string(builder.region) == "DE");
    Require(builder.variant && std::string(builder.variant->data) == "1901" && builder.extensions);
    Require(Build(builder) == "de_DE_1901@collation=phonebook");

    Require(_ZN6icu_6813LocaleBuilder14setLanguageTagENS_11StringPieceE_nid_postfix(&builder, "ja-JP-u-ca-japanese", 19) ==
            &builder);
    Require(builder.variant == nullptr && Build(builder) == "ja_JP@calendar=japanese");
    _ZN6icu_6813LocaleBuilder14setLanguageTagENS_11StringPieceE_nid_postfix(&builder, "en_US", 5);
    std::int32_t status = 0;
    Require(builder.status == IllegalArgument && Build(builder, status) == "<bogus>" && status == IllegalArgument);
    _ZN6icu_6813LocaleBuilder14setLanguageTagENS_11StringPieceE_nid_postfix(&builder, "fr", 2);
    Require(builder.status == IllegalArgument);

    auto* allocated = static_cast<Icu::LocaleBuilder*>(Allocate(nullptr, sizeof(Icu::LocaleBuilder)));
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(allocated);
    SetLocale(*allocated, "zh_Hant_TW");
    Require(std::string(allocated->script) == "Hant" && Build(*allocated) == "zh_Hant_TW");
    _ZN6icu_6813LocaleBuilderD0Ev_nid_postfix(allocated);
    _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix(&builder);
    Require(liveBlocks.size() == baseline);
}

}

void CheckConstructorFaults() {
    const char* longName = "de_DE@calendar=gregorian;collation=phonebook;currency=eur;em=emoji;fw=mon;hours=h23;lb=strict;lw=normal;"
                           "measure=metric;ms=metric;numbers=latn;rg=dezzzz;sd=debe;ss=standard;timezone=deber;va=posix";
    const std::size_t baseline = UseDefault(longName);
    Icu::Locale source;
    _ZN6icu_686LocaleC1Ev_nid_postfix(&source);
    Require(source.fullName != source.fullNameBuffer && std::strlen(source.fullName) >= Icu::LocaleFullNameCapacity);
    Require(source.baseName != source.fullName && std::string(source.baseName) == "de_DE" && liveBlocks.size() == baseline + 2);

    Icu::LocaleBuilder builder;
    _ZN6icu_6813LocaleBuilderC1Ev_nid_postfix(&builder);
    readOnlySize = 6;
    Require(Faults([&] { _ZN6icu_6813LocaleBuilder12setExtensionEcNS_11StringPieceE_nid_postfix(&builder, 'u', "ca-buddhist", 11); }));
    readOnlySize = 0;
    Require(builder.extensions == nullptr && liveBlocks.size() == baseline + 2 && readOnlyBlocks.empty());

    for (const auto construct : {_ZN6icu_686LocaleC1Ev_nid_postfix, _ZN6icu_686LocaleC2Ev_nid_postfix}) {
        Icu::Locale locale;
        readOnlySize = 6;
        Require(Faults([&] { construct(&locale); }));
        readOnlySize = 0;
        Require(liveBlocks.size() == baseline + 2 && readOnlyBlocks.empty());
    }

    Icu::Locale copy;
    readOnlySize = 6;
    Require(Faults([&] { _ZN6icu_686LocaleC1ERKS0__nid_postfix(&copy, &source); }));
    readOnlySize = 0;
    Require(liveBlocks.size() == baseline + 2 && readOnlyBlocks.empty());
    _ZN6icu_686LocaleD1Ev_nid_postfix(&source);

    Icu::Locale named;
    readOnlySize = 6;
    Require(Faults([&] { _ZN6icu_686LocaleC1EPKcS2_S2_S2__nid_postfix(&named, "fr_FR@calendar=buddhist", nullptr, nullptr, nullptr); }));
    readOnlySize = 0;
    Require(liveBlocks.size() == baseline && readOnlyBlocks.empty());

    SetDefault("it_IT@calendar=buddhist");
    const std::size_t before = liveBlocks.size();
    Icu::Locale cached;
    readOnlySize = 6;
    Require(Faults([&] { _ZN6icu_686LocaleC1Ev_nid_postfix(&cached); }));
    readOnlySize = 0;
    Require(liveBlocks.size() == before && readOnlyBlocks.empty());
    _ZN6icu_686LocaleC1Ev_nid_postfix(&cached);
    Require(std::string(cached.baseName) == "it_IT");
    _ZN6icu_686LocaleD1Ev_nid_postfix(&cached);
    _ZN6icu_6813LocaleBuilderD1Ev_nid_postfix(&builder);
}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    CheckFields();
    CheckExtensions();
    CheckAllocationFailures();
    CheckLocales();
    CheckConstructorFaults();
    return 0;
}
