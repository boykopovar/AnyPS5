#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "uresdata.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr char16_t Sentinel = 0x5a5a;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t FallbackWarning = -128;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t Cardinal = 0;
constexpr std::int32_t Ordinal = 1;
constexpr std::int32_t PatternDecimal = 0;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU plural rules check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const std::exception& error) {
        Require(std::string_view(error.what())
                    .starts_with("uplrules_selectWithFormat_nid_postfix called with an input the console module faults on"),
                location);
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

UPluralRules* OpenRules(const char* locale, std::int32_t type) {
    std::int32_t status = 0;
    auto* rules = uplrules_openForType_nid_postfix(locale, type, &status);
    Require(rules != nullptr && status == 0);
    return rules;
}

UNumberFormat* OpenPattern(const char16_t* pattern) {
    std::int32_t status = 0;
    auto* format = unum_open_nid_postfix(PatternDecimal, pattern, -1, "en", nullptr, &status);
    Require(format != nullptr && status <= 0);
    return format;
}

std::u16string Select(const UPluralRules* rules, const UNumberFormat* format, double number) {
    std::array<char16_t, 16> keyword{};
    keyword.fill(Sentinel);
    std::int32_t status = 0;
    errno = 23;
    const auto length = uplrules_selectWithFormat_nid_postfix(rules, number, format, keyword.data(), 15, &status);
    Require(errno == 23);
    Require(status == 0 && length > 0 && length < 15 && keyword[static_cast<std::size_t>(length)] == 0);
    Require(keyword[static_cast<std::size_t>(length) + 1] == Sentinel);
    return std::u16string(keyword.data(), static_cast<std::size_t>(length));
}

void CheckCapacities(const UPluralRules* rules, const UNumberFormat* format) {
    std::array<char16_t, 8> keyword{};
    const auto run = [&](char16_t* target, std::int32_t capacity, std::int32_t incoming, std::int32_t expectedStatus) {
        keyword.fill(Sentinel);
        std::int32_t status = incoming;
        Require(uplrules_selectWithFormat_nid_postfix(rules, 2.0, format, target, capacity, &status) == 5);
        Require(status == expectedStatus);
    };
    run(nullptr, 0, 0, BufferOverflow);
    run(keyword.data(), 4, 0, BufferOverflow);
    for (const auto unit : keyword) Require(unit == Sentinel);
    run(keyword.data(), 5, 0, NotTerminated);
    Require(std::u16string_view(keyword.data(), 5) == u"other" && keyword[5] == Sentinel);
    run(keyword.data(), 6, NotTerminated, 0);
    Require(std::u16string_view(keyword.data(), 5) == u"other" && keyword[5] == 0 && keyword[6] == Sentinel);
    run(keyword.data(), 6, FallbackWarning, FallbackWarning);
    Require(keyword[5] == 0);
    keyword.fill(Sentinel);
    std::int32_t status = 0;
    Require(uplrules_selectWithFormat_nid_postfix(rules, 2.0, format, keyword.data(), -1, &status) == 0);
    Require(status == IllegalArgument && keyword[0] == Sentinel);
}

void CheckHandles(const UPluralRules* rules, const UNumberFormat* format) {
    std::array<char16_t, 8> keyword{};
    std::array<std::uint32_t, 8> foreign{};
    foreign.fill(0xa5a5a5a5);
    std::int32_t status = 0;
    RequireFault([&] {
        uplrules_selectWithFormat_nid_postfix(rules, 1.0, reinterpret_cast<const UNumberFormat*>(foreign.data()),
                                              keyword.data(), 8, &status);
    });
    RequireFault([&] {
        uplrules_selectWithFormat_nid_postfix(reinterpret_cast<const UPluralRules*>(foreign.data()), 1.0, format,
                                              keyword.data(), 8, &status);
    });
    RequireFault([&] {
        uplrules_selectWithFormat_nid_postfix(rules, 1.0, format, reinterpret_cast<char16_t*>(std::uintptr_t{2}), 8,
                                              &status);
    });
    Require(status == 0);
    for (const auto word : foreign) Require(word == 0xa5a5a5a5);

    auto* closed = OpenPattern(u"0");
    unum_close_nid_postfix(closed);
    RequireFault([&] { uplrules_selectWithFormat_nid_postfix(rules, 1.0, closed, keyword.data(), 8, &status); });
    Require(status == 0);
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
        Item items[9];
    };
    static const auto currencyEnglish = LoadResource((currency + "/en.res").c_str());
    static const auto currencyPool = LoadResource((currency + "/pool.res").c_str());
    static const auto currencyRoot = LoadResource((currency + "/root.res").c_str());
    static const auto english = LoadResource((core + "/en.res").c_str());
    static const auto numberingSystems = LoadResource((core + "/numberingSystems.res").c_str());
    static const auto ranges = LoadResource((core + "/pluralRanges.res").c_str());
    static const auto plurals = LoadResource((core + "/plurals.res").c_str());
    static const auto pool = LoadResource((core + "/pool.res").c_str());
    static const auto root = LoadResource((core + "/root.res").c_str());
    alignas(16) static const Package package{
        {{sizeof(DataHeader), 0xda, 0x27},
         {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        9,
        0,
        {{U_ICUDATA_NAME "/curr/en.res", currencyEnglish.data()},
         {U_ICUDATA_NAME "/curr/pool.res", currencyPool.data()},
         {U_ICUDATA_NAME "/curr/root.res", currencyRoot.data()},
         {U_ICUDATA_NAME "/en.res", english.data()},
         {U_ICUDATA_NAME "/numberingSystems.res", numberingSystems.data()},
         {U_ICUDATA_NAME "/pluralRanges.res", ranges.data()},
         {U_ICUDATA_NAME "/plurals.res", plurals.data()},
         {U_ICUDATA_NAME "/pool.res", pool.data()},
         {U_ICUDATA_NAME "/root.res", root.data()}}};
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0);
}

void CheckSelect(const char* core, const char* currency) {
    RegisterData(core, currency);

    auto* english = OpenRules("en", Cardinal);
    auto* integer = OpenPattern(u"0");
    auto* fraction = OpenPattern(u"0.0");
    auto* grouping = OpenPattern(u"#,##0.###");
    Require(Select(english, integer, 1.0) == u"one");
    Require(Select(english, fraction, 1.0) == u"other");
    Require(Select(english, grouping, 1.0) == u"one");
    Require(Select(english, grouping, 1.5) == u"other");
    Require(Select(english, integer, 1.4) == u"one");
    Require(Select(english, integer, 2.0) == u"other");
    CheckCapacities(english, integer);
    CheckHandles(english, integer);

    auto* french = OpenRules("fr", Cardinal);
    Require(Select(french, integer, 0.0) == u"one");
    Require(Select(french, fraction, 1.0) == u"one");
    Require(Select(french, grouping, 1.5) == u"one");
    Require(Select(french, integer, 2.0) == u"other");

    auto* ordinal = OpenRules("en", Ordinal);
    Require(Select(ordinal, integer, 1.0) == u"one");
    Require(Select(ordinal, integer, 2.0) == u"two");
    Require(Select(ordinal, integer, 3.0) == u"few");
    Require(Select(ordinal, integer, 11.0) == u"other");
    Require(Select(ordinal, integer, 22.0) == u"two");

    for (auto* rules : {english, french, ordinal}) uplrules_close_nid_postfix(rules);
    for (auto* format : {integer, fraction, grouping}) unum_close_nid_postfix(format);
}

}

int main(int argc, char** argv) {
    Require(argc == 3);
    CheckSelect(argv[1], argv[2]);
    return 0;
}
