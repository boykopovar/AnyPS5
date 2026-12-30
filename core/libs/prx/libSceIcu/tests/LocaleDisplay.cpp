#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "uresdata.h"
#include "unicode/udata.h"
#include "unicode/uloc.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

static_assert(std::is_same_v<decltype(&uloc_getDisplayScript_nid_postfix),
    std::int32_t (APS5_VABI*)(const char*, const char*, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uloc_getDisplayCountry_nid_postfix),
    std::int32_t (APS5_VABI*)(const char*, const char*, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uloc_getDisplayVariant_nid_postfix),
    std::int32_t (APS5_VABI*)(const char*, const char*, char16_t*, std::int32_t, std::int32_t*)>);

namespace {

constexpr char16_t Sentinel = 0x5a5a;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU locale display check failed at line %u\n", location.line());
    std::abort();
}

struct Outcome {
    std::int32_t length;
    std::int32_t status;
    std::array<char16_t, 64> output;
};

using NativeDisplay = std::int32_t (*)(const char*, const char*, char16_t*, std::int32_t, UErrorCode*);
using WrappedDisplay = std::int32_t (APS5_VABI*)(const char*, const char*, char16_t*, std::int32_t, std::int32_t*);

static_assert(std::is_same_v<decltype(&uloc_getDisplayName_nid_postfix), WrappedDisplay>);
static_assert(std::is_same_v<decltype(&uloc_getDisplayLanguage_nid_postfix), WrappedDisplay>);
static_assert(std::is_same_v<decltype(&uloc_getDisplayKeyword_nid_postfix), WrappedDisplay>);

Outcome CallNative(NativeDisplay display, const char* locale, const char* displayLocale, std::int32_t capacity, std::int32_t incoming) {
    Outcome result{};
    result.status = incoming;
    result.output.fill(Sentinel);
    const auto* resolvedLocale = locale ? locale : Icu::DefaultLocaleName();
    const auto* resolvedDisplay = displayLocale ? displayLocale : Icu::DefaultLocaleName();
    auto status = static_cast<UErrorCode>(incoming);
    result.length = display(
        resolvedLocale,
        resolvedDisplay,
        capacity > 0 ? result.output.data() : nullptr,
        capacity,
        &status);
    result.status = status;
    return result;
}

Outcome CallWrapper(WrappedDisplay display, const char* locale, const char* displayLocale, std::int32_t capacity, std::int32_t incoming) {
    Outcome result{};
    result.status = incoming;
    result.output.fill(Sentinel);
    result.length = display(
        locale,
        displayLocale,
        capacity > 0 ? result.output.data() : nullptr,
        capacity,
        &result.status);
    return result;
}

void CheckCase(NativeDisplay native, WrappedDisplay wrapped, const char* locale, const char* displayLocale,
               std::int32_t capacity, std::int32_t incoming = 0) {
    const auto expected = CallNative(native, locale, displayLocale, capacity, incoming);
    const auto actual = CallWrapper(wrapped, locale, displayLocale, capacity, incoming);
    Require(actual.length == expected.length);
    Require(actual.status == expected.status);
    if (native == uloc_getDisplayName && capacity > 0 &&
        (actual.status <= U_ZERO_ERROR || actual.status == U_BUFFER_OVERFLOW_ERROR)) {
        const auto written = actual.length < capacity ? actual.length + 1 : capacity;
        Require(std::equal(actual.output.begin(), actual.output.begin() + written, expected.output.begin()));
        Require(std::all_of(actual.output.begin() + written, actual.output.end(),
                            [](char16_t value) { return value == Sentinel; }));
    } else {
        Require(actual.output == expected.output);
    }
}

void CheckBehavior() {
    constexpr const char* locales[] = {"sr_Latn", "zh_Hant_TW", "az_Cyrl", "en_US", "x-klingon"};
    constexpr const char* displays[] = {"en", "fr", "de"};
    constexpr std::int32_t capacities[] = {0, 1, 2, 4, 8, 16, 63};
    for (const auto* locale : locales)
        for (const auto* display : displays)
            for (const auto capacity : capacities)
                CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, locale, display, capacity);
    for (const auto capacity : capacities) {
        CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, nullptr, "en", capacity);
        CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, "sr_Latn", nullptr, capacity);
        CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, nullptr, nullptr, capacity);
    }
    CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, "sr_Latn", "en", -1);
    CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, "sr_Latn", "en", 8, -127);
    CheckCase(uloc_getDisplayScript, uloc_getDisplayScript_nid_postfix, "sr_Latn", "en", 8, 1);

    constexpr const char* countryLocales[] = {"en_US", "fr_CA", "zh_Hant_TW", "sr_Latn_RS", "de"};
    for (const auto* locale : countryLocales)
        for (const auto* display : displays)
            for (const auto capacity : capacities)
                CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, locale, display, capacity);
    for (const auto capacity : capacities) {
        CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, nullptr, "en", capacity);
        CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, "en_US", nullptr, capacity);
        CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, nullptr, nullptr, capacity);
    }
    CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, "en_US", "en", -1);
    CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, "en_US", "en", 8, -127);
    CheckCase(uloc_getDisplayCountry, uloc_getDisplayCountry_nid_postfix, "en_US", "en", 8, 1);

    constexpr const char* variantLocales[] = {"en_US_POSIX", "ca_ES_VALENCIA", "sl_ROZAJ", "de__PHONEBOOK", "en_US"};
    for (const auto* locale : variantLocales)
        for (const auto* display : displays)
            for (const auto capacity : capacities)
                CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, locale, display, capacity);
    for (const auto capacity : capacities) {
        CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, nullptr, "en", capacity);
        CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, "en_US_POSIX", nullptr, capacity);
        CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, nullptr, nullptr, capacity);
    }
    CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, "en_US_POSIX", "en", -1);
    CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, "en_US_POSIX", "en", 8, -127);
    CheckCase(uloc_getDisplayVariant, uloc_getDisplayVariant_nid_postfix, "en_US_POSIX", "en", 8, 1);
}

template <typename Action>
void RequireInvalidArgument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

void CheckGuestPointers() {
    std::array<char16_t, 16> output{};
    std::int32_t status = 0;
    Require(uloc_getDisplayScript_nid_postfix("sr_Latn", "en", nullptr, 16, &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = 0;
    Require(uloc_getDisplayScript_nid_postfix(
        reinterpret_cast<const char*>(0x10),
        reinterpret_cast<const char*>(0x10),
        nullptr,
        16,
        &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = 0;
    Require(uloc_getDisplayScript_nid_postfix(
        reinterpret_cast<const char*>(0x10),
        reinterpret_cast<const char*>(0x10),
        output.data(),
        -1,
        &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = 0;
    RequireInvalidArgument([&] { uloc_getDisplayScript_nid_postfix("sr_Latn", "en", output.data(), 16, nullptr); });
    errno = 73;
    RequireInvalidArgument([&] {
        uloc_getDisplayScript_nid_postfix("sr_Latn", "en", output.data(), 16, reinterpret_cast<std::int32_t*>(0x10));
    });
    Require(errno == 73);
    errno = 74;
    RequireInvalidArgument([&] {
        uloc_getDisplayScript_nid_postfix(reinterpret_cast<const char*>(0x10), "en", output.data(), 16, &status);
    });
    Require(errno == 74 && status == 0);
    errno = 75;
    RequireInvalidArgument([&] {
        uloc_getDisplayScript_nid_postfix("sr_Latn", reinterpret_cast<const char*>(0x10), output.data(), 16, &status);
    });
    Require(errno == 75 && status == 0);
    errno = 76;
    RequireInvalidArgument([&] {
        uloc_getDisplayScript_nid_postfix("sr_Latn", "en", reinterpret_cast<char16_t*>(0x10), 16, &status);
    });
    Require(errno == 76 && status == 0);
    status = 0;
    errno = 77;
    RequireInvalidArgument([&] {
        uloc_getDisplayCountry_nid_postfix("en_US", "en", reinterpret_cast<char16_t*>(0x10), 16, &status);
    });
    Require(errno == 77 && status == 0);
    status = 0;
    errno = 78;
    RequireInvalidArgument([&] {
        uloc_getDisplayVariant_nid_postfix("en_US_POSIX", "en", reinterpret_cast<char16_t*>(0x10), 16, &status);
    });
    Require(errno == 78 && status == 0);
    status = 1;
    Require(uloc_getDisplayScript_nid_postfix(
        reinterpret_cast<const char*>(0x10),
        reinterpret_cast<const char*>(0x10),
        reinterpret_cast<char16_t*>(0x10),
        16,
        &status) == 0);
    Require(status == 1);
}

void CheckLocaleBounds() {
    std::array<char, ULOC_FULLNAME_CAPACITY> maximum{};
    maximum.fill('a');
    maximum.back() = 0;
    std::array<char16_t, 16> output{};
    std::int32_t status = 0;
    uloc_getDisplayScript_nid_postfix(maximum.data(), "en", output.data(), 16, &status);

    std::array<char, ULOC_FULLNAME_CAPACITY + 1> oversized{};
    oversized.fill('a');
    oversized.back() = 0;
    status = 0;
    RequireInvalidArgument([&] {
        uloc_getDisplayScript_nid_postfix(oversized.data(), "en", output.data(), 16, &status);
    });
    status = 0;
    RequireInvalidArgument([&] {
        uloc_getDisplayScript_nid_postfix("sr_Latn", oversized.data(), output.data(), 16, &status);
    });
}

void CheckNewDisplayFunctions() {
    const std::string longKeyword(180, 'a');
    const std::string longLocale = "en_US@calendar=" + longKeyword;
    constexpr const char* contexts[] = {"en", "fr", nullptr};
    for (const char* context : contexts) {
        for (const std::int32_t capacity : {-1, 0, 1, 2, 3, 4, 5, 6, 8, 9, 16, 63}) {
            for (const char* locale : {"ja", "fr_CA@currency=EUR", "zh_Hant_TW", "", longLocale.c_str()}) {
                CheckCase(uloc_getDisplayName, uloc_getDisplayName_nid_postfix, locale, context, capacity);
                CheckCase(uloc_getDisplayLanguage, uloc_getDisplayLanguage_nid_postfix, locale, context, capacity);
            }
            for (const char* keyword : {"calendar", "currency", "", longKeyword.c_str()}) {
                CheckCase(uloc_getDisplayKeyword, uloc_getDisplayKeyword_nid_postfix, keyword, context, capacity);
            }
        }
    }
    std::int32_t status = U_ZERO_ERROR;
    uloc_setDefault_nid_postfix("fr_CA@collation=phonebook", &status);
    Require(status == U_ZERO_ERROR);
    CheckCase(uloc_getDisplayName, uloc_getDisplayName_nid_postfix, nullptr, "en", 63);
    CheckCase(uloc_getDisplayLanguage, uloc_getDisplayLanguage_nid_postfix, nullptr, "en", 63);
    uloc_setDefault_nid_postfix(nullptr, &status);
    Require(status == U_ZERO_ERROR);
    CheckCase(uloc_getDisplayName, uloc_getDisplayName_nid_postfix, "fr_CA", "en", 2, U_USING_FALLBACK_WARNING);
    CheckCase(uloc_getDisplayLanguage, uloc_getDisplayLanguage_nid_postfix, "fr_CA", "en", 63, U_ILLEGAL_ARGUMENT_ERROR);
    CheckCase(uloc_getDisplayKeyword, uloc_getDisplayKeyword_nid_postfix, "calendar", "en", 63, U_ILLEGAL_ARGUMENT_ERROR);

    const auto* unreadable = reinterpret_cast<const char*>(std::uintptr_t{1});
    Require(uloc_getDisplayName_nid_postfix(unreadable, unreadable, nullptr, 0, nullptr) == 0);
    Require(uloc_getDisplayKeyword_nid_postfix(unreadable, unreadable, nullptr, 0, nullptr) == 0);
    status = U_ILLEGAL_ARGUMENT_ERROR;
    Require(uloc_getDisplayKeyword_nid_postfix(nullptr, unreadable, nullptr, 0, &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
}

std::vector<char> LoadLanguageData(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open());
    const std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Require(!raw.empty() && raw.size() <= INT32_MAX);
    auto status = U_ZERO_ERROR;
    const auto length = static_cast<std::int32_t>(raw.size());
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status));
    std::vector<char> data(raw.size());
    const auto written = ures_swap(swapper, raw.data(), length, data.data(), &status);
    udata_closeSwapper(swapper);
    Require(written > 0 && written <= length && U_SUCCESS(status));
    return data;
}

void CheckWithLanguageData(const std::string& directory) {
    static const auto french = LoadLanguageData(directory + "/fr.res");
    static const auto pool = LoadLanguageData(directory + "/pool.res");
    struct Entry { const char* name; const void* data; };
    struct Package { DataHeader header; std::uint32_t count; std::uint32_t reserved; Entry entries[2]; };
    static const Package data{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0,
          {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        2, 0, {{U_ICUDATA_NAME "/lang/fr.res", french.data()}, {U_ICUDATA_NAME "/lang/pool.res", pool.data()}}};
    auto native = U_ZERO_ERROR;
    udata_setCommonData(&data, &native);
    std::int32_t guest = U_ZERO_ERROR;
    udata_setCommonData_nid_postfix(&data, &guest);
    Require(native == U_ZERO_ERROR && guest == U_ZERO_ERROR);
    const auto language = CallWrapper(uloc_getDisplayLanguage_nid_postfix, "ja", "fr", 63, U_ZERO_ERROR);
    const auto name = CallWrapper(uloc_getDisplayName_nid_postfix, "ja", "fr", 63, U_ZERO_ERROR);
    const auto keyword = CallWrapper(uloc_getDisplayKeyword_nid_postfix, "currency", "fr", 63, U_ZERO_ERROR);
    for (const auto* result : {&language, &name}) {
        Require(result->status == U_ZERO_ERROR && result->length == 8);
        Require(std::u16string_view(result->output.data()) == u"japonais");
    }
    Require(keyword.status == U_ZERO_ERROR && keyword.length == 6);
    Require(std::u16string_view(keyword.output.data()) == u"devise");
    for (const auto capacity : {0, 2, 6, 8, 9, 63}) {
        CheckCase(uloc_getDisplayLanguage, uloc_getDisplayLanguage_nid_postfix, "ja", "fr", capacity);
        CheckCase(uloc_getDisplayName, uloc_getDisplayName_nid_postfix, "ja", "fr", capacity);
        CheckCase(uloc_getDisplayKeyword, uloc_getDisplayKeyword_nid_postfix, "currency", "fr", capacity);
    }
}

}

int main(int argc, char** argv) {
    if (argc > 1) {
        CheckWithLanguageData(argv[1]);
        return 0;
    }
    CheckBehavior();
    CheckGuestPointers();
    CheckLocaleBounds();
    CheckNewDisplayFunctions();
}
