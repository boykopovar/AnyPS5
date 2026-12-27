#include "prx/libSceIcu/libSceIcu.hpp"
#include "ucmndata.h"
#include "unicode/udata.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <latch>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {

constexpr std::size_t HeaderWords = 7;

struct TableNode;
using ResValue = std::variant<std::u16string_view, TableNode>;

struct TableNode {
    std::vector<std::pair<std::string_view, ResValue>> entries;
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU NumberFormat behavior check failed: %s\n", message);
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

std::vector<std::uint32_t> BuildLocaleBundle(std::u16string_view decimalSep, std::u16string_view groupSep) {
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
                    {"decimal", decimalSep},
                    {"exponential", std::u16string_view{u"E"}},
                    {"group", groupSep},
                    {"infinity", std::u16string_view{u"∞"}},
                    {"minusSign", std::u16string_view{u"-"}},
                    {"nan", std::u16string_view{u"NaN"}},
                    {"perMille", std::u16string_view{u"‰"}},
                    {"percentSign", std::u16string_view{u"%"}},
                    {"plusSign", std::u16string_view{u"+"}},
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

struct BundleEntry {
    const char* name;
    const void* data;
};

struct alignas(16) DataPackage {
    DataHeader header;
    std::uint32_t count;
    std::uint32_t reserved;
    BundleEntry entries[8];
};

struct FieldPos {
    std::int32_t field;
    std::int32_t beginIndex;
    std::int32_t endIndex;
};

bool EqualsU16(const char16_t* actual, std::int32_t len, const char16_t* expected) {
    std::int32_t expectedLen = 0;
    while (expected[expectedLen] != 0) ++expectedLen;
    if (len != expectedLen) return false;
    for (std::int32_t i = 0; i < len; ++i) {
        if (actual[i] != expected[i]) return false;
    }
    return actual[len] == 0;
}

void InstallTestLocaleData() {
    static const auto enBundle = BuildLocaleBundle(u".", u",");
    static const auto deBundle = BuildLocaleBundle(u",", u".");
    static const auto currBundle = BuildCurrencyBundle();
    static const DataPackage package{
        {
            sizeof(DataHeader), 0xda, 0x27,
            {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0,
             {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}},
        },
        8,
        0,
        {
            {U_ICUDATA_NAME "/curr/de.res", currBundle.data()},
            {U_ICUDATA_NAME "/curr/en.res", currBundle.data()},
            {U_ICUDATA_NAME "/curr/en_US.res", currBundle.data()},
            {U_ICUDATA_NAME "/curr/root.res", currBundle.data()},
            {U_ICUDATA_NAME "/de.res", deBundle.data()},
            {U_ICUDATA_NAME "/en.res", enBundle.data()},
            {U_ICUDATA_NAME "/en_US.res", enBundle.data()},
            {U_ICUDATA_NAME "/root.res", enBundle.data()},
        },
    };
    std::int32_t status = 0;
    udata_setCommonData_nid_postfix(&package, &status);
    Require(status == 0, "udata_setCommonData_nid_postfix accepts synthetic NumberElements package");
}

void TestEnglishAndPatternBehavior() {
    std::int32_t status = 0;
    auto* dec = unum_open_nid_postfix(1, nullptr, -1, "en_US", nullptr, &status);
    Require(dec != nullptr && status <= 0, "unum_open succeeds for en_US");

    char16_t buf[64]{};
    FieldPos fp{0, -1, -1};
    status = 0;
    std::int32_t len = unum_formatDouble_nid_postfix(dec, 1234.56, buf, 64, reinterpret_cast<UFieldPosition*>(&fp), &status);
    Require(status <= 0 && EqualsU16(buf, len, u"1,234.56"), "en_US formats 1234.56");
    Require(fp.beginIndex == 0 && fp.endIndex == 5, "field position covers integer part");

    status = 0;
    len = unum_formatDouble_nid_postfix(dec, -42.0, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"-42"), "en_US formats -42");

    status = 0;
    len = unum_formatDouble_nid_postfix(dec, 1234.56, nullptr, 0, nullptr, &status);
    Require(len == 8 && status == 15, "preflight returns required length and overflow status");

    status = 0;
    len = unum_formatDecimal_nid_postfix(dec, "98765432109876543210.25", -1, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"98,765,432,109,876,543,210.25"), "unum_formatDecimal preserves precision");

    status = 0;
    len = unum_formatDecimal_nid_postfix(dec, "123", -2, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"123"), "unum_formatDecimal reads up to the terminator for any negative length");

    status = 0;
    len = unum_getSymbol_nid_postfix(dec, 0, buf, 64, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"."), "unum_getSymbol returns decimal separator");

    char16_t smallNanBuf[2]{0x5a5a, 0x5a5a};
    status = 0;
    len = unum_getSymbol_nid_postfix(dec, 15, smallNanBuf, 2, &status);
    Require(len == 3 && status == 15 && smallNanBuf[0] == 0x5a5a && smallNanBuf[1] == 0x5a5a,
            "unum_getSymbol small-buffer overflow leaves guest buffer unchanged");

    status = 0;
    len = unum_getSymbol_nid_postfix(dec, 28, buf, 64, &status);
    Require(len == 0 && status == 1, "unum_getSymbol rejects symbol IDs above ICU 68.2 range");

    status = 0;
    auto* refIter = ufieldpositer_open_nid_postfix(&status);
    Require(refIter != nullptr && status <= 0, "reference ufieldpositer_open succeeds");
    len = unum_formatDoubleForFields_nid_postfix(dec, 1234.56, buf, 64, refIter, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"1,234.56"), "reference unum_formatDoubleForFields formats 1234.56");
    struct FieldSpan {
        std::int32_t id;
        std::int32_t begin;
        std::int32_t end;
    };
    std::vector<FieldSpan> expectedFields;
    std::int32_t rb = 0, re = 0;
    for (;;) {
        const std::int32_t fid = ufieldpositer_next_nid_postfix(refIter, &rb, &re);
        if (fid < 0) break;
        expectedFields.push_back({fid, rb, re});
    }
    ufieldpositer_close_nid_postfix(refIter);
    Require(expectedFields.size() >= 3, "reference field iterator emits expected fields");

    status = 0;
    auto* iter = ufieldpositer_open_nid_postfix(&status);
    Require(iter != nullptr && status <= 0, "ufieldpositer_open succeeds");
    len = unum_formatDoubleForFields_nid_postfix(dec, 1234.56, buf, 64, iter, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"1,234.56"), "unum_formatDoubleForFields formats 1234.56");
    std::int32_t b = 0, e = 0;
    const std::int32_t firstField = ufieldpositer_next_nid_postfix(iter, &b, &e);
    Require(firstField == expectedFields[0].id && b == expectedFields[0].begin && e == expectedFields[0].end,
            "first field matches expected span");

    bool threwBadOut = false;
    status = 0;
    try {
        unum_formatDoubleForFields_nid_postfix(dec, 99.9, reinterpret_cast<char16_t*>(std::uintptr_t{0x10}), 16,
                                               iter, &status);
    } catch (const std::invalid_argument&) {
        threwBadOut = true;
    }
    Require(threwBadOut, "unwritable output buffer throws invalid_argument");

    status = 0;
    Require(unum_formatDoubleForFields_nid_postfix(dec, 99.9, nullptr, 4, iter, &status) == -1 && status == 1,
            "IllegalArgument does not modify iterator");
    status = 1;
    Require(unum_formatDoubleForFields_nid_postfix(dec, 99.9, buf, 64, iter, &status) == -1 && status == 1,
            "failing incoming status does not modify iterator");

    for (std::size_t i = 1; i < expectedFields.size(); ++i) {
        const std::int32_t fid = ufieldpositer_next_nid_postfix(iter, &b, &e);
        Require(fid == expectedFields[i].id && b == expectedFields[i].begin && e == expectedFields[i].end,
                "iterator preserves remaining fields from exact cursor after failed format");
    }
    Require(ufieldpositer_next_nid_postfix(iter, &b, &e) == -1, "iterator reaches end after remaining fields");

    ufieldpositer_close_nid_postfix(iter);
    bool threwClosed = false;
    status = 0;
    try {
        unum_formatDoubleForFields_nid_postfix(dec, 1.0, buf, 64, iter, &status);
    } catch (const std::runtime_error&) {
        threwClosed = true;
    }
    Require(threwClosed, "closed iterator handle throws runtime_error");

    for (int round = 0; round < 20; ++round) {
        std::int32_t raceStatus = 0;
        auto* raceIter = ufieldpositer_open_nid_postfix(&raceStatus);
        Require(raceIter != nullptr && raceStatus <= 0, "concurrent test iterator opens");
        std::thread formatThread([&] {
            char16_t localBuf[64]{};
            std::int32_t localStatus = 0;
            try {
                unum_formatDoubleForFields_nid_postfix(dec, 1234.56, localBuf, 64, raceIter, &localStatus);
            } catch (const std::runtime_error&) {
            }
        });
        std::thread closeThread([&] { ufieldpositer_close_nid_postfix(raceIter); });
        formatThread.join();
        closeThread.join();
    }

    unum_setAttribute_nid_postfix(dec, 6, 2);
    unum_setAttribute_nid_postfix(dec, 7, 2);
    unum_setAttribute_nid_postfix(dec, 11, 4);
    status = 0;
    len = unum_formatDouble_nid_postfix(dec, 2.675, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"2.68"), "half-even rounding produces 2.68");

    unum_setAttribute_nid_postfix(dec, 11, 1);
    status = 0;
    len = unum_formatDouble_nid_postfix(dec, 2.675, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"2.67"), "floor rounding produces 2.67");

    status = 0;
    auto* cloned = unum_clone_nid_postfix(dec, &status);
    Require(cloned != nullptr && status <= 0, "unum_clone succeeds");
    status = 0;
    len = unum_formatDouble_nid_postfix(cloned, 2.675, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"2.67"), "cloned formatter preserves attributes");
    unum_close_nid_postfix(cloned);

    const char16_t prefix[] = u"USD ";
    status = 0;
    unum_setTextAttribute_nid_postfix(dec, 0, prefix, -1, &status);
    Require(status <= 0, "unum_setTextAttribute updates positive prefix");
    status = 0;
    len = unum_getTextAttribute_nid_postfix(dec, 0, buf, 64, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"USD "), "unum_getTextAttribute returns updated prefix");
    status = 0;
    len = unum_formatDouble_nid_postfix(dec, 12.34, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"USD 12.34"), "formatted value includes updated positive prefix");
    status = 0;
    unum_setTextAttribute_nid_postfix(dec, 0, u"EUR ", -2, &status);
    Require(status <= 0, "unum_setTextAttribute accepts any negative length");
    status = 0;
    len = unum_getTextAttribute_nid_postfix(dec, 0, buf, 64, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"EUR "), "unum_setTextAttribute reads up to the terminator for any negative length");
    status = 0;
    unum_setTextAttribute_nid_postfix(dec, 0, nullptr, 3, &status);
    Require(status <= 0, "unum_setTextAttribute accepts a null value with a length");
    status = 0;
    len = unum_getTextAttribute_nid_postfix(dec, 0, buf, 64, &status);
    Require(status <= 0 && len == 0, "a null value clears the text attribute");
    status = 15;
    Require(unum_getTextAttribute_nid_postfix(dec, 0, buf, 64, &status) == -1 && status == 15,
            "unum_getTextAttribute returns -1 for a failing status");
    unum_close_nid_postfix(dec);

    std::vector<char16_t> largePrefix(300, u'P');
    status = 0;
    auto* largeFmt = unum_open_nid_postfix(1, nullptr, 5, "en", nullptr, &status);
    Require(largeFmt != nullptr && status <= 0, "unum_open ignores pattern arguments for UNUM_DECIMAL");
    status = 0;
    unum_setTextAttribute_nid_postfix(largeFmt, 0, largePrefix.data(), static_cast<std::int32_t>(largePrefix.size()), &status);
    Require(status <= 0, "unum_setTextAttribute accepts long prefix");
    std::vector<char16_t> largeOut(512, 0x5a5a);
    status = 0;
    len = unum_formatDouble_nid_postfix(largeFmt, 5.0, largeOut.data(), static_cast<std::int32_t>(largeOut.size()), nullptr, &status);
    Require(status <= 0 && len == 301 && largeOut[300] == u'5' && largeOut[301] == 0,
            "large output retry path copies complete formatted text and terminator");
    for (std::size_t i = 0; i < 300; ++i) {
        Require(largeOut[i] == u'P', "large output retry path copies all prefix units");
    }
    unum_close_nid_postfix(largeFmt);

    status = 0;
    const char16_t pat[] = u"00.00";
    auto* patFmt = unum_open_nid_postfix(0, pat, -1, "en_US", nullptr, &status);
    Require(patFmt != nullptr && status <= 0, "unum_open succeeds for pattern decimal");
    status = 0;
    len = unum_formatDouble_nid_postfix(patFmt, 3.5, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"03.50"), "pattern formatter emits 03.50");
    unum_setAttribute_nid_postfix(patFmt, 11, 4);
    status = 0;
    len = unum_formatDouble_nid_postfix(patFmt, 2.675, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"02.68"), "pattern half-even emits 02.68");
    unum_setAttribute_nid_postfix(patFmt, 11, 1);
    status = 0;
    len = unum_formatDouble_nid_postfix(patFmt, 2.675, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"02.67"), "pattern floor emits 02.67");
    unum_close_nid_postfix(patFmt);

    status = 0;
    patFmt = unum_open_nid_postfix(0, pat, -2, "en_US", nullptr, &status);
    Require(patFmt != nullptr && status <= 0, "unum_open accepts any negative pattern length");
    status = 0;
    len = unum_formatDouble_nid_postfix(patFmt, 3.5, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"03.50"), "unum_open reads the pattern up to the terminator for any negative length");
    unum_close_nid_postfix(patFmt);
    status = 0;
    patFmt = unum_open_nid_postfix(0, nullptr, 4, "en_US", nullptr, &status);
    Require(patFmt != nullptr && status <= 0, "unum_open takes a null pattern with a length as an empty one");
    unum_close_nid_postfix(patFmt);
}

void TestGermanLocaleAndHostCompat() {
    std::int32_t status = 0;
    auto* deFmt = unum_open_nid_postfix(1, nullptr, -1, "de", nullptr, &status);
    Require(deFmt != nullptr && status <= 0, "unum_open succeeds for de");
    char16_t buf[64]{};
    status = 0;
    const std::int32_t len = unum_formatDouble_nid_postfix(deFmt, 1234.56, buf, 64, nullptr, &status);
    Require(status <= 0 && EqualsU16(buf, len, u"1.234,56"), "de locale uses dot grouping and comma decimal");
    unum_close_nid_postfix(deFmt);

#ifdef _WIN32
    status = 0;
    auto* compatFmt = unum_open_nid_postfix(1, nullptr, -1, "en_US@compat=host", nullptr, &status);
    Require(compatFmt == nullptr && status == 16, "Windows rejects Win32NumberFormat @compat=host");
#endif
}

bool FormatWithDefaultCurrency() {
    constexpr std::int32_t PatternDate = -2;
    constexpr std::int32_t PatternDecimal = 0;
    constexpr std::int32_t MaximumFractionDigits = 6;
    constexpr std::int32_t InternationalCurrencySymbol = 9;
    const auto expected = [](const std::array<char16_t, 4>& code) {
        const std::u16string_view text(code.data(), 3);
        return code[3] == 0 && (text == u"NZD" || text == u"XTA" || text == u"XTB");
    };
    std::int32_t status = 0;
    std::array<char16_t, 4> code{};
    std::array<char16_t, 32> text{};
    auto* const format = unum_open_nid_postfix(PatternDecimal, u"\u00a4\u00a40.00", -1, "en_NZ", nullptr, &status);
    if (!format || status > 0) return false;
    bool valid = unum_getSymbol_nid_postfix(format, InternationalCurrencySymbol, code.data(), 4, &status) == 3 && expected(code);
    unum_setAttribute_nid_postfix(format, MaximumFractionDigits, 1);
    auto* const clone = unum_clone_nid_postfix(format, &status);
    valid = valid && clone && unum_formatDouble_nid_postfix(clone, 1.5, text.data(), 32, nullptr, &status) > 0;
    unum_close_nid_postfix(clone);
    unum_close_nid_postfix(format);

    auto* const formatter = unumf_openForSkeletonAndLocale_nid_postfix(u"", 0, "en_NZ", &status);
    auto* const result = unumf_openResult_nid_postfix(&status);
    unumf_formatDouble_nid_postfix(formatter, 1.5, result, &status);
    valid = valid && unumf_resultToString_nid_postfix(result, text.data(), 32, &status) > 0;
    unumf_closeResult_nid_postfix(result);
    unumf_close_nid_postfix(formatter);

    static std::atomic<std::uint32_t> uncached = 0;
    const std::string dateLocale = "en_NZ@x=" + std::to_string(uncached++);
    auto* const date = udat_open_nid_postfix(PatternDate, PatternDate, dateLocale.c_str(), u"GMT", -1, u"y", -1, &status);
    valid = valid && date && udat_format_nid_postfix(date, 0.0, text.data(), 32, nullptr, &status) == 4;
    udat_close_nid_postfix(date);
    return valid && status <= 0;
}

void TestFormattingWhileUnregisteringCurrencies() {
    Require(FormatWithDefaultCurrency(), "formatters use the default currency of the locale");
    std::atomic<bool> failed = false;
    constexpr std::int32_t MinimumUnregistered = 10;
    std::atomic<std::int32_t> formatting = 3;
    std::atomic<std::int32_t> unregistered = 0;
    std::latch ready(5);
    std::vector<std::thread> threads;
    for (std::int32_t worker = 0; worker < 3; ++worker) {
        threads.emplace_back([&] {
            ready.arrive_and_wait();
            for (std::int32_t round = 0; (round < 1000 || unregistered < MinimumUnregistered) && !failed; ++round) {
                if (!FormatWithDefaultCurrency()) failed = true;
            }
            --formatting;
        });
    }
    for (const char16_t* code : {u"XTA", u"XTB"}) {
        threads.emplace_back([&, code] {
            ready.arrive_and_wait();
            while (formatting > 0) {
                std::int32_t status = 0;
                const auto key = ucurr_register_nid_postfix(code, "en_NZ", &status);
                if (key && ucurr_unregister_nid_postfix(key, &status) == 1 && status == 0) ++unregistered;
                else failed = true;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(!failed, "formatters survive a concurrent ucurr_unregister");
    Require(unregistered >= MinimumUnregistered, "currencies were unregistered while formatting");
}

}

int main() {
    InstallTestLocaleData();
    TestEnglishAndPatternBehavior();
    TestGermanLocaleAndHostCompat();
    TestFormattingWhileUnregisteringCurrencies();
    std::printf("ICU NumberFormat behavior tests passed\n");
    return 0;
}
