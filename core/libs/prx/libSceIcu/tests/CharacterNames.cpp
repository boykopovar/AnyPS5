#include "prx/libSceIcu/libSceIcu.hpp"
#include "unicode/udata.h"
#include "unicode/utypes.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace {

#include "UnamesCommonData.inc"

struct CommonDataHeader {
    std::uint16_t headerSize;
    std::uint8_t magic1;
    std::uint8_t magic2;
    UDataInfo info;
};

struct CommonDataPackage {
    CommonDataHeader header;
    std::uint32_t count;
    std::uint32_t reserved;
    const char* entryName;
    const void* entryData;
};

constexpr std::int32_t kUnicodeCharName = 0;
constexpr std::int32_t kExtendedCharName = 2;
constexpr std::int32_t kCharNameAlias = 3;
constexpr std::int32_t kIllegalArgument = 1;
constexpr std::int32_t kIllegalCharFound = 12;
constexpr std::int32_t kBufferOverflow = 15;
constexpr std::int32_t kNotTerminated = -124;
constexpr std::int32_t kSentinelCodePoint = 0xFFFF;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "Check failed: %s\n", what);
    std::abort();
}

void TestCharName() {
    std::array<char, 64> buffer{};
    std::int32_t status = 0;

    const auto len = u_charName_nid_postfix(u'A', kUnicodeCharName, buffer.data(), static_cast<std::int32_t>(buffer.size()), &status);
    Check(status == 0 && len == 22 && std::strcmp(buffer.data(), "LATIN CAPITAL LETTER A") == 0,
          "u_charName('A')");

    std::array<char, 22> exact{};
    status = 0;
    const auto exactLen = u_charName_nid_postfix(u'A', kUnicodeCharName, exact.data(), static_cast<std::int32_t>(exact.size()), &status);
    Check(status == kNotTerminated && exactLen == 22 && std::memcmp(exact.data(), "LATIN CAPITAL LETTER A", 22) == 0,
          "u_charName('A') exact buffer");

    std::array<char, 5> small{};
    status = 0;
    const auto overflowLen = u_charName_nid_postfix(u'A', kUnicodeCharName, small.data(), static_cast<std::int32_t>(small.size()), &status);
    Check(status == kBufferOverflow && overflowLen == 22, "u_charName('A') buffer overflow");

    status = 0;
    const auto ctrlLen = u_charName_nid_postfix(0x0000, kUnicodeCharName, buffer.data(), static_cast<std::int32_t>(buffer.size()), &status);
    Check(status == 0 && ctrlLen == 0 && buffer[0] == '\0', "u_charName(U+0000) modern");

    status = 0;
    const auto extLen = u_charName_nid_postfix(0x0000, kExtendedCharName, buffer.data(), static_cast<std::int32_t>(buffer.size()), &status);
    Check(status == 0 && extLen == 14 && std::strcmp(buffer.data(), "<control-0000>") == 0,
          "u_charName(U+0000) extended");

    status = 0;
    const auto noAliasLen = u_charName_nid_postfix(0x000A, kCharNameAlias, buffer.data(), static_cast<std::int32_t>(buffer.size()), &status);
    Check(status == 0 && noAliasLen == 0 && buffer[0] == '\0', "u_charName(U+000A) has no correction alias");

    status = 0;
    const auto aliasLen = u_charName_nid_postfix(0x01A2, kCharNameAlias, buffer.data(), static_cast<std::int32_t>(buffer.size()), &status);
    Check(status == 0 && aliasLen == 24 && std::strcmp(buffer.data(), "LATIN CAPITAL LETTER GHA") == 0,
          "u_charName(U+01A2) correction alias");

    std::int32_t failing = 1;
    Check(u_charName_nid_postfix(u'A', kUnicodeCharName, buffer.data(), 64, &failing) == 0 && failing == 1,
          "u_charName failing status");

    status = 0;
    Check(u_charName_nid_postfix(u'A', kUnicodeCharName, nullptr, 10, &status) == 0 && status == kIllegalArgument,
          "u_charName null buffer");

    status = 0;
    Check(u_charName_nid_postfix(u'A', 99, buffer.data(), 64, &status) == 0 && status == kIllegalArgument,
          "u_charName invalid choice");

    bool threw = false;
    try {
        u_charName_nid_postfix(u'A', kUnicodeCharName, buffer.data(), 64, nullptr);
    } catch (const std::exception&) {
        threw = true;
    }
    Check(threw, "u_charName null status throws");
}

void TestCharFromName() {
    std::int32_t status = 0;
    const auto codeA = u_charFromName_nid_postfix(kUnicodeCharName, "LATIN CAPITAL LETTER A", &status);
    Check(status == 0 && codeA == u'A', "u_charFromName('LATIN CAPITAL LETTER A')");

    status = 0;
    const auto codeCtrl = u_charFromName_nid_postfix(kExtendedCharName, "<control-0000>", &status);
    Check(status == 0 && codeCtrl == 0x0000, "u_charFromName('<control-0000>')");

    status = 0;
    const auto codeGha = u_charFromName_nid_postfix(kCharNameAlias, "LATIN CAPITAL LETTER GHA", &status);
    Check(status == 0 && codeGha == 0x01A2, "u_charFromName('LATIN CAPITAL LETTER GHA') alias");

    status = 0;
    const auto missing = u_charFromName_nid_postfix(kUnicodeCharName, "NOT A REAL UNICODE NAME", &status);
    Check(status == kIllegalCharFound && missing == kSentinelCodePoint, "u_charFromName unknown name");

    status = 0;
    const auto nullName = u_charFromName_nid_postfix(kUnicodeCharName, nullptr, &status);
    Check(status == kIllegalArgument && nullName == kSentinelCodePoint, "u_charFromName null name");
}

struct EnumState {
    std::vector<std::pair<std::int32_t, std::string>> items;
    std::size_t stopAfter = 0;
};

std::int8_t APS5_VABI CollectCallback(void* rawContext, std::int32_t code, std::int32_t nameChoice,
                                      const char* name, std::int32_t length) {
    auto* state = static_cast<EnumState*>(rawContext);
    Check(nameChoice == kUnicodeCharName, "enum callback nameChoice");
    Check(name != nullptr && static_cast<std::int32_t>(std::strlen(name)) == length, "enum callback name length");
    state->items.emplace_back(code, std::string(name, static_cast<std::size_t>(length)));
    if (state->stopAfter != 0 && state->items.size() >= state->stopAfter) return 0;
    return 1;
}

void TestEnumCharNames() {
    EnumState state;
    std::int32_t status = 0;
    u_enumCharNames_nid_postfix(u'A', u'D', &CollectCallback, &state, kUnicodeCharName, &status);
    Check(status == 0 && state.items.size() == 3, "u_enumCharNames('A'..'D') count");
    Check(state.items[0].first == u'A' && state.items[0].second == "LATIN CAPITAL LETTER A", "enum item 0");
    Check(state.items[1].first == u'B' && state.items[1].second == "LATIN CAPITAL LETTER B", "enum item 1");
    Check(state.items[2].first == u'C' && state.items[2].second == "LATIN CAPITAL LETTER C", "enum item 2");

    EnumState stoppedState;
    stoppedState.stopAfter = 2;
    status = 0;
    u_enumCharNames_nid_postfix(u'A', u'Z', &CollectCallback, &stoppedState, kUnicodeCharName, &status);
    Check(status == 0 && stoppedState.items.size() == 2, "u_enumCharNames early stop");

    status = 0;
    u_enumCharNames_nid_postfix(u'A', u'D', nullptr, nullptr, kUnicodeCharName, &status);
    Check(status == kIllegalArgument, "u_enumCharNames null callback");
}

}

int main() {
    static const CommonDataPackage package{
        {
            sizeof(CommonDataHeader),
            0xda,
            0x27,
            {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {0, 0, 0, 0}},
        },
        1,
        0,
        U_ICUDATA_NAME "/unames.icu",
        RawUnamesData,
    };

    std::int32_t dataStatus = 0;
    udata_setCommonData_nid_postfix(&package, &dataStatus);
    Check(dataStatus == 0, "udata_setCommonData(unames.icu)");

    TestCharName();
    TestCharFromName();
    TestEnumCharNames();
    return 0;
}
