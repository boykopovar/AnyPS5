#include "prx/libSceIcu/CurrencyMeta.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <source_location>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t UnsupportedError = 16;
constexpr std::int32_t Standard = 0;
constexpr std::int32_t Cash = 1;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU currency meta check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, location);
}

std::vector<char> LoadResource(const char* path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.is_open());
    std::vector<char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Require(!raw.empty());
    const auto length = static_cast<std::int32_t>(raw.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(raw.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    Require(swapper && U_SUCCESS(status));
    ures_swap(swapper, raw.data(), length, raw.data(), &status);
    udata_closeSwapper(swapper);
    Require(U_SUCCESS(status));
    return raw;
}

void RegisterData(const std::string& core, const std::string& currency) {
    struct Item {
        const char* name;
        const void* data;
    };
    struct Package {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        Item items[3];
    };
    static const auto pool = LoadResource((currency + "/pool.res").c_str());
    static const auto supplemental = LoadResource((currency + "/supplementalData.res").c_str());
    static const auto numeric = LoadResource((core + "/currencyNumericCodes.res").c_str());
    alignas(16) static const Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        3,
        0,
        {{U_ICUDATA_NAME "/curr/pool.res", pool.data()},
         {U_ICUDATA_NAME "/curr/supplementalData.res", supplemental.data()},
         {U_ICUDATA_NAME "/currencyNumericCodes.res", numeric.data()}}};
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

void CheckDigits(const char16_t* currency, std::int32_t usage, std::int32_t digits) {
    std::int32_t status = 0;
    errno = 23;
    Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(currency, usage, &status) == digits);
    Require(status == 0 && errno == 23);
}

void CheckIncrement(const char16_t* currency, std::int32_t usage, double increment) {
    std::int32_t status = 0;
    errno = 23;
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(currency, usage, &status) == increment);
    Require(status == 0 && errno == 23);
}

void CheckData() {
    CheckDigits(u"USD", Standard, 2);
    CheckDigits(u"JPY", Standard, 0);
    CheckDigits(u"KWD", Standard, 3);
    CheckDigits(u"CZK", Standard, 2);
    CheckDigits(u"CZK", Cash, 0);
    CheckDigits(u"ZZZ", Standard, 2);
    CheckIncrement(u"USD", Standard, 0.0);
    CheckIncrement(u"CHF", Standard, 0.0);
    CheckIncrement(u"CHF", Cash, 0.05);
    CheckIncrement(u"HUF", Cash, 5.0);

    std::int32_t status = 0;
    Require(ucurr_getDefaultFractionDigits_nid_postfix(u"JPY", &status) == 0 && status == 0);
    Require(ucurr_getRoundingIncrement_nid_postfix(u"CHF", &status) == 0.0 && status == 0);

    Require(ucurr_getNumericCode_nid_postfix(u"USD") == 840);
    Require(ucurr_getNumericCode_nid_postfix(u"usd") == 840);
    Require(ucurr_getNumericCode_nid_postfix(u"JPY") == 392);
    Require(ucurr_getNumericCode_nid_postfix(u"US") == 0);
    Require(ucurr_getNumericCode_nid_postfix(u"USDX") == 0);
    Require(ucurr_getNumericCode_nid_postfix(u"ZZZ") == 0);
    Require(ucurr_getNumericCode_nid_postfix(u"") == 0);
    Require(ucurr_getNumericCode_nid_postfix(nullptr) == 0);
}

void CheckStatus() {
    for (const char16_t* currency : {static_cast<const char16_t*>(nullptr), static_cast<const char16_t*>(u"")}) {
        std::int32_t status = 0;
        ucurr_getDefaultFractionDigits_nid_postfix(currency, &status);
        Require(status == IllegalArgument);
        status = 0;
        Require(ucurr_getRoundingIncrement_nid_postfix(currency, &status) == 0.0 && status == IllegalArgument);
    }
    std::int32_t status = 0;
    Require(ucurr_getDefaultFractionDigitsForUsage_nid_postfix(u"USD", 2, &status) == 0 && status == UnsupportedError);
    status = 0;
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(u"CHF", 2, &status) == 0.0 && status == UnsupportedError);
    status = 7;
    Require(ucurr_getDefaultFractionDigits_nid_postfix(u"USD", &status) == 0 && status == 7);
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(u"CHF", Cash, &status) == 0.0 && status == 7);

    const auto* invalid = reinterpret_cast<const char16_t*>(std::uintptr_t{2});
    status = 0;
    RequireFault([&] { ucurr_getDefaultFractionDigits_nid_postfix(invalid, &status); });
    RequireFault([&] { ucurr_getRoundingIncrement_nid_postfix(invalid, &status); });
    RequireFault([&] { ucurr_getNumericCode_nid_postfix(invalid); });
    RequireFault([&] { ucurr_getDefaultFractionDigits_nid_postfix(u"USD", nullptr); });
}

void CheckWithoutData() {
    std::int32_t status = 0;
    Require(ucurr_getDefaultFractionDigits_nid_postfix(u"JPY", &status) == 2 && status > 0);
    status = 0;
    Require(ucurr_getRoundingIncrementForUsage_nid_postfix(u"CHF", Cash, &status) == 0.0 && status > 0);
    Require(ucurr_getNumericCode_nid_postfix(u"USD") == 0);
}

}

int main(int argc, char** argv) {
    if (argc == 1) {
        CheckWithoutData();
        return 0;
    }
    Require(argc == 3);
    RegisterData(argv[1], argv[2]);
    CheckData();
    CheckStatus();
    return 0;
}
