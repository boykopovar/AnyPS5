#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/utypes.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("icu collator availability: " + message);
}

constexpr std::size_t HeaderSize = 32;
constexpr std::uint32_t TableType = 2;
constexpr std::uint32_t TypeShift = 28;

void Put16(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint16_t value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void Put32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void PutHeader(std::vector<std::uint8_t>& bytes, std::size_t offset, std::string_view format) {
    Put16(bytes, offset, HeaderSize);
    bytes[offset + 2] = 0xda;
    bytes[offset + 3] = 0x27;
    Put16(bytes, offset + 4, 20);
    bytes[offset + 8] = U_IS_BIG_ENDIAN;
    bytes[offset + 9] = U_CHARSET_FAMILY;
    bytes[offset + 10] = U_SIZEOF_UCHAR;
    std::memcpy(bytes.data() + offset + 12, format.data(), 4);
    bytes[offset + 16] = 1;
}

std::size_t PutKey(std::vector<std::uint8_t>& bytes, std::size_t root, std::size_t& cursor, std::string_view key) {
    const auto offset = cursor - root;
    std::memcpy(bytes.data() + cursor, key.data(), key.size());
    cursor += key.size() + 1;
    return offset;
}

constexpr std::uint32_t EmptyTable = TableType << TypeShift;

class Bundle {
public:
    std::uint16_t Key(std::string_view key) {
        const auto offset = bytes.size();
        bytes.insert(bytes.end(), key.begin(), key.end());
        bytes.push_back(0);
        return static_cast<std::uint16_t>(offset);
    }

    std::uint32_t String(std::u16string_view text) {
        const auto offset = Align();
        Append(static_cast<std::uint32_t>(text.size()));
        for (const auto unit : text) Append(static_cast<std::uint16_t>(unit));
        Append(std::uint16_t{0});
        return static_cast<std::uint32_t>(offset / 4);
    }

    std::uint32_t Table(const std::vector<std::pair<std::uint16_t, std::uint32_t>>& items) {
        const auto offset = Align();
        Append(static_cast<std::uint16_t>(items.size()));
        for (const auto& item : items) Append(item.first);
        Align();
        for (const auto& item : items) Append(item.second);
        return (TableType << TypeShift) | static_cast<std::uint32_t>(offset / 4);
    }

    std::vector<std::uint8_t> Finish(std::uint32_t root) {
        Align();
        std::memcpy(bytes.data(), &root, sizeof(root));
        return bytes;
    }

private:
    std::size_t Align() {
        bytes.resize((bytes.size() + 3) / 4 * 4);
        return bytes.size();
    }

    template<class T>
    void Append(T value) {
        const auto offset = bytes.size();
        bytes.resize(offset + sizeof(value));
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }

    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(4);
};

std::vector<std::uint8_t> CollationTree(const std::vector<std::pair<std::string_view, std::vector<std::uint8_t>>>& items) {
    std::vector<std::uint8_t> bytes(HeaderSize + 4 + 8 * items.size());
    PutHeader(bytes, 0, "CmnD");
    Put32(bytes, HeaderSize, static_cast<std::uint32_t>(items.size()));
    for (std::size_t index = 0; index != items.size(); ++index) {
        Put32(bytes, HeaderSize + 4 + 8 * index, static_cast<std::uint32_t>(bytes.size() - HeaderSize));
        const std::string name = U_ICUDATA_NAME "/coll/" + std::string(items[index].first);
        bytes.insert(bytes.end(), name.begin(), name.end());
        bytes.push_back(0);
    }
    for (std::size_t index = 0; index != items.size(); ++index) {
        const auto item = (bytes.size() + 15) / 16 * 16;
        Put32(bytes, HeaderSize + 8 + 8 * index, static_cast<std::uint32_t>(item - HeaderSize));
        bytes.resize(item + HeaderSize);
        PutHeader(bytes, item, "ResB");
        bytes.insert(bytes.end(), items[index].second.begin(), items[index].second.end());
    }
    return bytes;
}

std::string Values(UEnumeration* enumeration, const std::string& caller) {
    Require(enumeration != nullptr, caller + " returned no enumeration");
    std::int32_t status = U_ZERO_ERROR;
    const auto count = uenum_count_nid_postfix(enumeration, &status);
    std::string values;
    std::int32_t found = 0;
    for (std::int32_t length = -1; const char* value = uenum_next_nid_postfix(enumeration, &length, &status); ++found) {
        Require(length == static_cast<std::int32_t>(std::strlen(value)), caller + " reported a wrong length for " + value);
        values += (found ? "," : "") + std::string(value);
    }
    uenum_close_nid_postfix(enumeration);
    Require(status == U_ZERO_ERROR, caller + " enumerated with status " + std::to_string(status));
    Require(count == found, caller + " counted " + std::to_string(count) + " values and returned " + std::to_string(found));
    return values;
}

void RequireMissing(UEnumeration* enumeration, std::int32_t status, const std::string& caller) {
    Require(enumeration == nullptr, caller + " returned values without collation data");
    Require(status == U_MISSING_RESOURCE_ERROR, caller + " set status " + std::to_string(status) + " without collation data");
}

std::vector<std::uint8_t> CollationIndex(const std::vector<std::string_view>& locales) {
    const std::string name = U_ICUDATA_NAME "/coll/res_index.res";
    std::vector<std::uint8_t> bytes(1024);
    PutHeader(bytes, 0, "CmnD");
    const std::size_t toc = HeaderSize;
    const std::size_t item = (toc + 12 + name.size() + 1 + 15) / 16 * 16;
    Put32(bytes, toc, 1);
    Put32(bytes, toc + 4, 12);
    Put32(bytes, toc + 8, static_cast<std::uint32_t>(item - toc));
    std::memcpy(bytes.data() + toc + 12, name.data(), name.size());
    PutHeader(bytes, item, "ResB");
    const std::size_t root = item + HeaderSize;
    std::size_t cursor = root + 4;
    const auto installedKey = PutKey(bytes, root, cursor, "InstalledLocales");
    std::vector<std::size_t> keys;
    for (const auto locale : locales) keys.push_back(PutKey(bytes, root, cursor, locale));
    cursor = (cursor + 3) / 4 * 4;
    const auto installed = cursor;
    Put16(bytes, cursor, static_cast<std::uint16_t>(locales.size()));
    cursor += 2;
    for (const auto key : keys) {
        Put16(bytes, cursor, static_cast<std::uint16_t>(key));
        cursor += 2;
    }
    cursor = (cursor + 3) / 4 * 4 + 4 * locales.size();
    const auto top = cursor;
    Put16(bytes, cursor, 1);
    Put16(bytes, cursor + 2, static_cast<std::uint16_t>(installedKey));
    Put32(bytes, cursor + 4, (TableType << TypeShift) | static_cast<std::uint32_t>((installed - root) / 4));
    Put32(bytes, root, (TableType << TypeShift) | static_cast<std::uint32_t>((top - root) / 4));
    Require(cursor + 8 <= bytes.size(), "the test data does not fit its buffer");
    return bytes;
}

void CheckWithoutData() {
    Require(ucol_countAvailable_nid_postfix() == 0, "ucol_countAvailable counted locales without collation data");
    for (const auto index : {std::numeric_limits<std::int32_t>::min(), -1, 0, 1, std::numeric_limits<std::int32_t>::max()})
        Require(ucol_getAvailable_nid_postfix(index) == nullptr, "ucol_getAvailable returned a locale without collation data");
    Require(ucol_countAvailable_nid_postfix() == 0, "ucol_countAvailable changed between calls");
    std::int32_t status = U_ZERO_ERROR;
    UEnumeration* values = ucol_getKeywordValues_nid_postfix("collation", &status);
    RequireMissing(values, status, "ucol_getKeywordValues");
    for (const char* locale : {static_cast<const char*>(nullptr), "de"}) {
        status = U_ZERO_ERROR;
        values = ucol_getKeywordValuesForLocale_nid_postfix("collation", locale, 0, &status);
        RequireMissing(values, status, "ucol_getKeywordValuesForLocale");
    }
}

void CheckWithData() {
    alignas(16) static std::uint8_t storage[1024];
    const auto image = CollationIndex({"de", "en_US", "sr_Latn_RS"});
    std::memcpy(storage, image.data(), image.size());
    std::int32_t status = U_ZERO_ERROR;
    udata_setCommonData_nid_postfix(storage, &status);
    Require(status == U_ZERO_ERROR, "udata_setCommonData refused the test data with status " + std::to_string(status));
    Require(ucol_countAvailable_nid_postfix() == 3, "ucol_countAvailable returned " + std::to_string(ucol_countAvailable_nid_postfix()) + ", expected 3");
    const char* const expected[] = {"de", "en_US", "sr_Latn_RS"};
    for (std::int32_t index = 0; index != 3; ++index) {
        const char* locale = ucol_getAvailable_nid_postfix(index);
        Require(locale != nullptr, "ucol_getAvailable returned null for index " + std::to_string(index));
        Require(std::string_view(locale) == expected[index], "ucol_getAvailable returned " + std::string(locale) + " for index " + std::to_string(index));
        Require(ucol_getAvailable_nid_postfix(index) == locale, "ucol_getAvailable returned another pointer for the same index");
    }
    Require(ucol_getAvailable_nid_postfix(3) == nullptr, "ucol_getAvailable returned a locale at the count");
    Require(ucol_getAvailable_nid_postfix(std::numeric_limits<std::int32_t>::max()) == nullptr, "ucol_getAvailable returned a locale past the count");
    bool thrown = false;
    try {
        ucol_getAvailable_nid_postfix(-1);
    } catch (const std::exception&) {
        thrown = true;
    }
    Require(thrown, "ucol_getAvailable accepted a negative index");
    const auto values = Values(ucol_getKeywordValues_nid_postfix("collation", &status), "ucol_getKeywordValues");
    Require(status == U_ZERO_ERROR && values.empty(), "ucol_getKeywordValues returned " + values + " without locale bundles");
}

void CheckKeywordValues() {
    Bundle german;
    const auto collationsKey = german.Key("collations");
    const auto defaultKey = german.Key("default");
    const auto phonebookKey = german.Key("phonebook");
    const auto privateKey = german.Key("private-kana");
    const auto standardKey = german.Key("standard");
    const auto standardName = german.String(u"standard");
    const auto collations = german.Table({{defaultKey, standardName}, {phonebookKey, EmptyTable}, {privateKey, EmptyTable}, {standardKey, EmptyTable}});
    Bundle index;
    const auto installedKey = index.Key("InstalledLocales");
    const auto localeKey = index.Key("de");
    const auto installed = index.Table({{localeKey, 0}});
    const auto image = CollationTree({{"de.res", german.Finish(german.Table({{collationsKey, collations}}))},
                                      {"res_index.res", index.Finish(index.Table({{installedKey, installed}}))},
                                      {"root.res", Bundle().Finish(EmptyTable)}});
    alignas(16) static std::uint8_t storage[4096];
    Require(image.size() <= sizeof(storage), "the test data does not fit its buffer");
    std::memcpy(storage, image.data(), image.size());
    std::int32_t status = U_ZERO_ERROR;
    udata_setCommonData_nid_postfix(storage, &status);
    Require(status == U_ZERO_ERROR, "udata_setCommonData refused the test data with status " + std::to_string(status));
    const auto all = Values(ucol_getKeywordValues_nid_postfix("collation", &status), "ucol_getKeywordValues");
    Require(status == U_ZERO_ERROR && all == "phonebook,standard", "ucol_getKeywordValues returned " + all + " with status " + std::to_string(status));
    const auto local = Values(ucol_getKeywordValuesForLocale_nid_postfix("collation", "de", 0, &status), "ucol_getKeywordValuesForLocale");
    Require(status == U_ZERO_ERROR && local == "standard,phonebook", "ucol_getKeywordValuesForLocale returned " + local + " with status " + std::to_string(status));
}

}

int main(int argumentCount, char** arguments) {
    Require(argumentCount == 2, "expected one argument: empty, data or keywords");
    const std::string_view mode = arguments[1];
    const std::array<void*, 10> heap{};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    if (mode == "empty") CheckWithoutData();
    else if (mode == "data") CheckWithData();
    else if (mode == "keywords") CheckKeywordValues();
    else Require(false, "unknown mode " + std::string(mode));
    return 0;
}
