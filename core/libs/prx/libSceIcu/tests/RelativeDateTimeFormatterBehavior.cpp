#include "prx/libSceIcu/libSceIcu.hpp"
#include "ucmndata.h"
#include "unicode/udata.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::size_t HeaderWords = 7;
constexpr std::int32_t CapitalizationNone = 256;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t DayUnit = 4;
constexpr std::int32_t MissingResource = 2;
constexpr std::int32_t CapitalizationBeginningOfSentence = 258;
constexpr std::int32_t PatternDecimalStyle = 0;

struct TableNode;
struct ArrayNode;
struct IntVectorNode;
using ResValue = std::variant<std::u16string_view, TableNode, ArrayNode, IntVectorNode>;

struct TableNode {
    std::vector<std::pair<std::string_view, ResValue>> entries;
};

struct ArrayNode {
    std::vector<std::u16string_view> items;
};

struct IntVectorNode {
    std::vector<std::int32_t> values;
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU RelativeDateTimeFormatter behavior check failed: %s\n", message);
    std::abort();
}

void Append16(std::vector<std::uint8_t>& payload, std::uint16_t value) {
    const auto position = payload.size();
    payload.resize(position + sizeof(value));
    std::memcpy(payload.data() + position, &value, sizeof(value));
}

void Append32(std::vector<std::uint8_t>& payload, std::uint32_t value) {
    const auto position = payload.size();
    payload.resize(position + sizeof(value));
    std::memcpy(payload.data() + position, &value, sizeof(value));
}

void Align(std::vector<std::uint8_t>& payload) {
    while (payload.size() % 4 != 0) payload.push_back(0);
}

std::uint16_t InternKey(std::vector<std::uint8_t>& payload, std::string_view key,
                        std::vector<std::pair<std::string_view, std::uint16_t>>& keyPool) {
    for (const auto& existing : keyPool) {
        if (existing.first == key) return existing.second;
    }
    const auto offset = static_cast<std::uint16_t>(payload.size());
    payload.insert(payload.end(), key.begin(), key.end());
    payload.push_back(0);
    keyPool.emplace_back(key, offset);
    return offset;
}

void CollectKeys(const TableNode& table, std::vector<std::uint8_t>& payload,
                 std::vector<std::pair<std::string_view, std::uint16_t>>& keyPool) {
    for (const auto& entry : table.entries) {
        InternKey(payload, entry.first, keyPool);
        if (const auto* child = std::get_if<TableNode>(&entry.second)) {
            CollectKeys(*child, payload, keyPool);
        }
    }
}

std::uint32_t AppendString(std::vector<std::uint8_t>& payload, std::u16string_view text) {
    Align(payload);
    const auto offset = static_cast<std::uint32_t>(payload.size() / sizeof(std::uint32_t));
    Append32(payload, static_cast<std::uint32_t>(text.size()));
    for (const char16_t unit : text) Append16(payload, unit);
    Append16(payload, 0);
    Align(payload);
    return offset;
}

std::uint32_t AppendArray(std::vector<std::uint8_t>& payload, const ArrayNode& node) {
    std::vector<std::uint32_t> encoded;
    encoded.reserve(node.items.size());
    for (const auto item : node.items) encoded.push_back(AppendString(payload, item));
    Align(payload);
    const auto offset = static_cast<std::uint32_t>(payload.size() / sizeof(std::uint32_t));
    Append32(payload, static_cast<std::uint32_t>(encoded.size()));
    for (const auto item : encoded) Append32(payload, item);
    return (std::uint32_t{8} << 28) | offset;
}

std::uint32_t AppendIntVector(std::vector<std::uint8_t>& payload, const IntVectorNode& node) {
    Align(payload);
    const auto offset = static_cast<std::uint32_t>(payload.size() / sizeof(std::uint32_t));
    Append32(payload, static_cast<std::uint32_t>(node.values.size()));
    for (const auto value : node.values) Append32(payload, static_cast<std::uint32_t>(value));
    return (std::uint32_t{14} << 28) | offset;
}

std::uint32_t AppendTable(std::vector<std::uint8_t>& payload,
                          const std::vector<std::pair<std::uint16_t, std::uint32_t>>& items) {
    Align(payload);
    const auto offset = static_cast<std::uint32_t>(payload.size() / sizeof(std::uint32_t));
    Append16(payload, static_cast<std::uint16_t>(items.size()));
    for (const auto& item : items) Append16(payload, item.first);
    if ((items.size() & 1u) == 0) Append16(payload, 0);
    for (const auto& item : items) Append32(payload, item.second);
    return (std::uint32_t{2} << 28) | offset;
}

std::uint32_t EmitNode(const TableNode& table, std::vector<std::uint8_t>& payload,
                       const std::vector<std::pair<std::string_view, std::uint16_t>>& keyPool) {
    auto sorted = table.entries;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::pair<std::uint16_t, std::uint32_t>> items;
    items.reserve(sorted.size());
    for (const auto& entry : sorted) {
        std::uint16_t keyOffset = 0;
        for (const auto& existing : keyPool) {
            if (existing.first == entry.first) {
                keyOffset = existing.second;
                break;
            }
        }
        std::uint32_t encoded = 0;
        if (const auto* str = std::get_if<std::u16string_view>(&entry.second)) {
            encoded = AppendString(payload, *str);
        } else if (const auto* arr = std::get_if<ArrayNode>(&entry.second)) {
            encoded = AppendArray(payload, *arr);
        } else if (const auto* vec = std::get_if<IntVectorNode>(&entry.second)) {
            encoded = AppendIntVector(payload, *vec);
        } else {
            encoded = EmitNode(std::get<TableNode>(entry.second), payload, keyPool);
        }
        items.emplace_back(keyOffset, encoded);
    }
    return AppendTable(payload, items);
}

std::vector<std::uint32_t> BuildBundleFromTable(const TableNode& rootTable) {
    std::vector<std::uint8_t> payload(HeaderWords * sizeof(std::uint32_t), 0);
    std::vector<std::pair<std::string_view, std::uint16_t>> keyPool;
    CollectKeys(rootTable, payload, keyPool);
    Align(payload);
    const auto keysTop = static_cast<std::uint32_t>(payload.size() / sizeof(std::uint32_t));
    const auto root = EmitNode(rootTable, payload, keyPool);
    Align(payload);
    const auto bundleTop = static_cast<std::uint32_t>(payload.size() / sizeof(std::uint32_t));

    const std::array<std::uint32_t, HeaderWords> header{root, 6, keysTop, bundleTop, bundleTop, 2, 0};
    std::memcpy(payload.data(), header.data(), sizeof(header));
    const DataHeader resourceHeader{
        sizeof(DataHeader), 0xda, 0x27,
        {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0,
         {'R', 'e', 's', 'B'}, {1, 2, 0, 0}, {}}};
    std::vector<std::uint32_t> bundle((sizeof(resourceHeader) + payload.size() + sizeof(std::uint32_t) - 1) /
                                          sizeof(std::uint32_t),
                                      0);
    std::memcpy(bundle.data(), &resourceHeader, sizeof(resourceHeader));
    std::memcpy(reinterpret_cast<std::uint8_t*>(bundle.data()) + sizeof(resourceHeader), payload.data(), payload.size());
    return bundle;
}

struct LocaleRelStrings {
    std::u16string_view decimalSep;
    std::u16string_view groupSep;
    std::u16string_view yesterday;
    std::u16string_view today;
    std::u16string_view tomorrow;
    std::u16string_view futureOne;
    std::u16string_view futureOther;
    std::u16string_view pastOne;
    std::u16string_view pastOther;
};

std::vector<std::uint32_t> BuildLocaleBundle(const LocaleRelStrings& strings) {
    const ArrayNode months{{u"M1", u"M2", u"M3", u"M4", u"M5", u"M6", u"M7", u"M8", u"M9", u"M10", u"M11", u"M12"}};
    const ArrayNode quarters{{u"Q1", u"Q2", u"Q3", u"Q4"}};
    const ArrayNode days{{u"Sun", u"Mon", u"Tue", u"Wed", u"Thu", u"Fri", u"Sat"}};
    const ArrayNode daysNarrow{{u"S", u"M", u"T", u"W", u"T", u"F", u"S"}};
    const ArrayNode dateTimePatterns{{u"{1} {0}"}};

    const TableNode rootTable{{
        {"NumberElements", TableNode{{
            {"latn", TableNode{{
                {"patterns", TableNode{{
                    {"accountingFormat", std::u16string_view{u"¤#,##0.00;(¤#,##0.00)"}},
                    {"currencyFormat", std::u16string_view{u"¤#,##0.00"}},
                    {"decimalFormat", std::u16string_view{u"#,##0.###"}},
                    {"percentFormat", std::u16string_view{u"#,##0%"}},
                    {"scientificFormat", std::u16string_view{u"#E0"}},
                }}},
                {"symbols", TableNode{{
                    {"decimal", strings.decimalSep},
                    {"exponential", std::u16string_view{u"E"}},
                    {"group", strings.groupSep},
                    {"infinity", std::u16string_view{u"∞"}},
                    {"minusSign", std::u16string_view{u"-"}},
                    {"nan", std::u16string_view{u"NaN"}},
                    {"perMille", std::u16string_view{u"‰"}},
                    {"percentSign", std::u16string_view{u"%"}},
                    {"plusSign", std::u16string_view{u"+"}},
                    {"timeSeparator", std::u16string_view{u":"}},
                }}},
            }}},
        }}},
        {"calendar", TableNode{{
            {"gregorian", TableNode{{
                {"DateTimePatterns", dateTimePatterns},
                {"dayNames", TableNode{{
                    {"format", TableNode{{
                        {"abbreviated", days},
                        {"narrow", daysNarrow},
                        {"wide", days},
                    }}},
                    {"stand-alone", TableNode{{
                        {"narrow", daysNarrow},
                    }}},
                }}},
                {"eras", TableNode{{
                    {"abbreviated", TableNode{{
                        {"0", std::u16string_view{u"BC"}},
                        {"1", std::u16string_view{u"AD"}},
                    }}},
                }}},
                {"monthNames", TableNode{{
                    {"format", TableNode{{
                        {"abbreviated", months},
                        {"wide", months},
                    }}},
                }}},
                {"quarters", TableNode{{
                    {"format", TableNode{{
                        {"wide", quarters},
                    }}},
                    {"stand-alone", TableNode{{
                        {"narrow", quarters},
                    }}},
                }}},
            }}},
        }}},
        {"fields", TableNode{{
            {"day", TableNode{{
                {"dn", std::u16string_view{u"day"}},
                {"relative", TableNode{{
                    {"-1", strings.yesterday},
                    {"0", strings.today},
                    {"1", strings.tomorrow},
                }}},
                {"relativeTime", TableNode{{
                    {"future", TableNode{{
                        {"one", strings.futureOne},
                        {"other", strings.futureOther},
                    }}},
                    {"past", TableNode{{
                        {"one", strings.pastOne},
                        {"other", strings.pastOther},
                    }}},
                }}},
            }}},
        }}},
    }};
    return BuildBundleFromTable(rootTable);
}

std::vector<std::uint32_t> BuildCurrencyBundle() {
    const TableNode rootTable{{
        {"currencySpacing", TableNode{{
            {"beforeCurrency", TableNode{{
                {"currencyMatch", std::u16string_view{u"[:letter:]"}},
            }}},
        }}},
    }};
    return BuildBundleFromTable(rootTable);
}

std::vector<std::uint32_t> BuildPluralRangesBundle() {
    const TableNode rootTable{{
        {"locales", TableNode{}},
    }};
    return BuildBundleFromTable(rootTable);
}

std::vector<std::uint32_t> BuildPluralsBundle() {
    const TableNode rootTable{{
        {"locales", TableNode{{
            {"en", std::u16string_view{u"set1"}},
            {"fr", std::u16string_view{u"set2"}},
            {"root", std::u16string_view{u"set1"}},
        }}},
        {"rules", TableNode{{
            {"set1", TableNode{{
                {"one", std::u16string_view{u"i = 1 and v = 0 @integer 1"}},
            }}},
            {"set2", TableNode{{
                {"one", std::u16string_view{u"i = 0,1 @integer 0, 1"}},
            }}},
        }}},
    }};
    return BuildBundleFromTable(rootTable);
}

std::vector<std::uint32_t> BuildSupplementalDataBundle() {
    const TableNode rootTable{{
        {"calendarData", TableNode{{
            {"gregorian", TableNode{{
                {"eras", TableNode{{
                    {"0", TableNode{{
                        {"end", IntVectorNode{{0, 12, 31}}},
                    }}},
                    {"1", TableNode{{
                        {"start", IntVectorNode{{1, 1, 1}}},
                    }}},
                }}},
            }}},
        }}},
        {"calendarPreferenceData", TableNode{{
            {"001", ArrayNode{{u"gregorian"}}},
        }}},
        {"weekData", TableNode{{
            {"001", IntVectorNode{{2, 1, 7, 0, 1, 86400000}}},
        }}},
    }};
    return BuildBundleFromTable(rootTable);
}

struct BundleEntry {
    const char* name;
    const void* data;
};

struct alignas(16) DataPackage {
    DataHeader header;
    std::uint32_t count;
    std::uint32_t reserved;
    BundleEntry entries[9];
};

bool TextEquals(const char16_t* actual, std::int32_t len, const char16_t* expected) {
    std::int32_t expectedLen = 0;
    while (expected[expectedLen] != 0) ++expectedLen;
    if (len != expectedLen) return false;
    for (std::int32_t i = 0; i < len; ++i) {
        if (actual[i] != expected[i]) return false;
    }
    return actual[len] == 0;
}

void InstallTestLocaleData() {
    static const auto enBundle = BuildLocaleBundle({
        u".", u",",
        u"yesterday", u"today", u"tomorrow",
        u"in {0} day", u"in {0} days",
        u"{0} day ago", u"{0} days ago",
    });
    static const auto frBundle = BuildLocaleBundle({
        u",", u" ",
        u"hier", u"aujourd'hui", u"demain",
        u"dans {0} jour", u"dans {0} jours",
        u"il y a {0} jour", u"il y a {0} jours",
    });
    static const auto currBundle = BuildCurrencyBundle();
    static const auto pluralRangesBundle = BuildPluralRangesBundle();
    static const auto pluralsBundle = BuildPluralsBundle();
    static const auto supplementalBundle = BuildSupplementalDataBundle();

    static const DataPackage package{
        {
            sizeof(DataHeader), 0xda, 0x27,
            {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0,
             {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}},
        },
        9,
        0,
        {
            {U_ICUDATA_NAME "/curr/en.res", currBundle.data()},
            {U_ICUDATA_NAME "/curr/fr.res", currBundle.data()},
            {U_ICUDATA_NAME "/curr/root.res", currBundle.data()},
            {U_ICUDATA_NAME "/en.res", enBundle.data()},
            {U_ICUDATA_NAME "/fr.res", frBundle.data()},
            {U_ICUDATA_NAME "/pluralRanges.res", pluralRangesBundle.data()},
            {U_ICUDATA_NAME "/plurals.res", pluralsBundle.data()},
            {U_ICUDATA_NAME "/root.res", enBundle.data()},
            {U_ICUDATA_NAME "/supplementalData.res", supplementalBundle.data()},
        },
    };
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0, "udata_setCommonData_nid_postfix accepts synthetic RelativeDateTimeFormatter package");
}

void TestEnglishAndFrenchFormatting() {
    std::int32_t status = 0;
    auto* en = ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, &status);
    Require(en != nullptr && status <= 0, "ureldatefmt_open succeeds for en");

    char16_t buf[64]{};
    status = 0;
    std::int32_t len = ureldatefmt_format_nid_postfix(en, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"yesterday"), "en format(-1, DAY) returns yesterday");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(en, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"1 day ago"), "en formatNumeric(-1, DAY) returns 1 day ago");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(en, 2.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"in 2 days"), "en formatNumeric(2, DAY) returns in 2 days");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(en, 1.0001, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"in 1 day"), "en formatNumeric(1.0001, DAY) selects singular after rounding");

    status = 0;
    len = ureldatefmt_format_nid_postfix(en, -1.0, DayUnit, nullptr, 0, &status);
    Require(len == 9 && status == BufferOverflow, "preflight returns length 9 with buffer overflow status");

    char16_t smallBuf[2]{0x5a5a, 0x5a5a};
    status = 0;
    len = ureldatefmt_format_nid_postfix(en, -1.0, DayUnit, smallBuf, 2, &status);
    Require(len == 9 && status == BufferOverflow && smallBuf[0] == 0x5a5a && smallBuf[1] == 0x5a5a,
            "small-buffer overflow leaves the buffer untouched");

    status = 0;
    Require(ureldatefmt_format_nid_postfix(en, 2.0, 99, buf, 64, &status) == 0 && status == IllegalArgument,
            "invalid unit returns IllegalArgument");

    status = 0;
    auto* fr = ureldatefmt_open_nid_postfix("fr", nullptr, 0, CapitalizationNone, &status);
    Require(fr != nullptr && status <= 0, "ureldatefmt_open succeeds for fr");

    status = 0;
    len = ureldatefmt_format_nid_postfix(fr, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"hier"), "fr format(-1, DAY) returns hier");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(fr, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"il y a 1 jour"), "fr formatNumeric(-1, DAY) returns il y a 1 jour");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(fr, -2.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"il y a 2 jours"), "fr formatNumeric(-2, DAY) returns il y a 2 jours");

    ureldatefmt_close_nid_postfix(fr);
    ureldatefmt_close_nid_postfix(en);

    status = 0;
    auto* replacement = ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, &status);
    Require(replacement != nullptr && status <= 0 && replacement != en, "new formatter receives distinct handle token");

    bool staleCloseThrew = false;
    try {
        ureldatefmt_close_nid_postfix(en);
    } catch (const std::invalid_argument&) {
        staleCloseThrew = true;
    }
    Require(staleCloseThrew, "stale handle cannot close replacement formatter");

    bool staleFormatThrew = false;
    status = 0;
    try {
        ureldatefmt_format_nid_postfix(en, -1.0, DayUnit, buf, 64, &status);
    } catch (const std::invalid_argument&) {
        staleFormatThrew = true;
    }
    Require(staleFormatThrew && status == 0, "stale handle cannot format");

    status = 0;
    len = ureldatefmt_format_nid_postfix(replacement, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"yesterday"), "replacement formatter remains valid after stale close");
    ureldatefmt_close_nid_postfix(replacement);
}

template<typename TAction>
void RequireFault(TAction action, const char* message) {
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    Require(faulted, message);
}

void TestAdoptedNumberFormat() {
    std::int32_t status = 0;
    auto* number = unum_open_nid_postfix(PatternDecimalStyle, u"0.00", -1, "en", nullptr, &status);
    Require(number != nullptr && status <= 0, "unum_open builds a format with two fraction digits");

    status = 0;
    Require(ureldatefmt_open_nid_postfix("en", number, 0, 0, &status) == nullptr && status == IllegalArgument,
            "a context that is not a capitalization fails before ICU adopts the format");
    status = 0;
    Require(ureldatefmt_open_nid_postfix("en", number, 3, CapitalizationNone, &status) == nullptr &&
                status == IllegalArgument,
            "a width out of range fails before ICU adopts the format");
    status = 0;
    auto* sentenceNumber = unum_open_nid_postfix(PatternDecimalStyle, u"0.00", -1, "en", nullptr, &status);
    Require(sentenceNumber != nullptr && status <= 0, "unum_open builds a format for sentence capitalization");
    auto* sentence = ureldatefmt_open_nid_postfix("en", sentenceNumber, 0, CapitalizationBeginningOfSentence, &status);
    Require(sentence != nullptr && status <= 0,
            "the bundled sentence break data lets a sentence-capitalizing formatter adopt its format");
    status = 0;
    Require(unum_clone_nid_postfix(sentenceNumber, &status) == nullptr && status == IllegalArgument,
            "the sentence-capitalizing formatter adopted its format");
    ureldatefmt_close_nid_postfix(sentence);

    char16_t buf[64]{};
    status = 0;
    std::int32_t len = unum_formatDouble_nid_postfix(number, 2.5, buf, 64, nullptr, &status);
    Require(status <= 0 && TextEquals(buf, len, u"2.50"), "the format ICU did not adopt still belongs to the guest");

    status = -128;
    auto* relative = ureldatefmt_open_nid_postfix("en", number, 0, CapitalizationNone, &status);
    Require(relative != nullptr && status == -128, "ureldatefmt_open adopts the format and keeps the warning");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(relative, 2.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"in 2.00 days"), "formatNumeric uses the adopted format");

    status = 0;
    len = ureldatefmt_formatNumeric_nid_postfix(relative, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"1.00 days ago"), "the adopted format's fraction digits choose the plural");

    status = 0;
    len = ureldatefmt_format_nid_postfix(relative, -1.0, DayUnit, buf, 64, &status);
    Require(status <= 0 && TextEquals(buf, len, u"yesterday"), "format still uses the relative day names");

    status = 0;
    Require(unum_clone_nid_postfix(number, &status) == nullptr && status == IllegalArgument,
            "an adopted format is no longer a guest number format");
    status = 0;
    RequireFault([&] { ureldatefmt_open_nid_postfix("en", number, 0, CapitalizationNone, &status); },
                 "adopting the same format twice faults");
    Require(status == 0, "the second adoption leaves the status untouched");

    status = 0;
    auto* closed = unum_open_nid_postfix(PatternDecimalStyle, u"0", -1, "en", nullptr, &status);
    Require(closed != nullptr && status <= 0, "unum_open builds a second format");
    unum_close_nid_postfix(closed);
    status = 0;
    RequireFault([&] { ureldatefmt_open_nid_postfix("en", closed, 0, CapitalizationNone, &status); },
                 "a closed format faults");
    alignas(8) std::array<std::uint8_t, 64> foreign{};
    RequireFault([&] {
        ureldatefmt_open_nid_postfix("en", reinterpret_cast<UNumberFormat*>(foreign.data()), 0, CapitalizationNone,
                                     &status);
    }, "memory that unum_open did not return faults");
    Require(status == 0, "the faulting opens leave the status untouched");

    ureldatefmt_close_nid_postfix(relative);
}

void TestReadOnlyResult() {
    constexpr std::size_t PageBytes = 0x10000;
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
    void* page = mmap(nullptr, PageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) page = nullptr;
#endif
    Require(page != nullptr, "allocates a result page");
    auto* result = static_cast<char16_t*>(page);
    std::fill_n(result, 64, char16_t{0x5a5a});
    auto* notTerminated = reinterpret_cast<std::int32_t*>(static_cast<char*>(page) + 512);
    *notTerminated = -124;
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, PageBytes, PAGE_READONLY, &previous) != 0, "protects the result page");
#else
    Require(mprotect(page, PageBytes, PROT_READ) == 0, "protects the result page");
#endif

    std::int32_t status = 0;
    auto* en = ureldatefmt_open_nid_postfix("en", nullptr, 0, CapitalizationNone, &status);
    Require(en != nullptr && status <= 0, "ureldatefmt_open succeeds for en");

    status = 0;
    Require(ureldatefmt_format_nid_postfix(en, -1.0, DayUnit, result, 2, &status) == 9 && status == BufferOverflow,
            "overflow into a read-only result writes nothing");

    bool faulted = false;
    status = 0;
    try {
        ureldatefmt_formatNumeric_nid_postfix(en, -1.0, DayUnit, result, 64, &status);
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    Require(faulted && status == 0 && result[0] == 0x5a5a, "a read-only result that receives text faults");

    std::array<char16_t, 9> exact{};
    faulted = false;
    try {
        ureldatefmt_format_nid_postfix(en, -1.0, DayUnit, exact.data(), 9, notTerminated);
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    Require(faulted && exact[0] == u'y' && exact[8] == u'y', "a read-only status that ICU rewrites to not terminated faults");
    ureldatefmt_close_nid_postfix(en);

#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, PageBytes);
#endif
}

}

int main() {
    InstallTestLocaleData();
    TestEnglishAndFrenchFormatting();
    TestAdoptedNumberFormat();
    TestReadOnlyResult();
    std::printf("ICU RelativeDateTimeFormatter behavior tests passed\n");
    return 0;
}
