#include "prx/libSceNKWebKit/include/CssKeywordExports.hpp"
#include "prx/libSceNKWebKit/src/CssKeywords.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace std::literals;
using namespace NKWebKit;
using Css::TextView;

struct UpstreamNames {
    WebKitVersion version;
    std::uint32_t firstSystemVersion;
    std::uint32_t lastSystemVersion;
    std::size_t count;
    std::uint64_t hash;
};

constexpr UpstreamNames upstreamNames[] = {
    {WebKitVersion::V610, 0x03000000, 0x05ffffff, 929, 0xe36a37ef6546eac8},
    {WebKitVersion::V613, 0x06000000, 0x08ffffff, 1028, 0xe1b9526c05b3c8e9},
    {WebKitVersion::V616, 0x09000000, 0x13400000, 1067, 0x2f298203dcf10166},
};

struct Lookup {
    std::u16string_view name;
    std::uint32_t numbers[3];
};

constexpr Lookup lookups[] = {
    {u"", {0, 0, 0}},
    {u"inherit", {1, 1, 1}},
    {u"revert-layer", {0, 5, 5}},
    {u"CoLoR", {661, 685, 681}},
    {u"x", {0, 872, 901}},
    {u"-webkit-link", {111, 112, 169}},
    {u"-apple-link", {111, 112, 169}},
    {u"-khtml-link", {111, 0, 0}},
    {u"-khtml-inline-flex", {291, 0, 0}},
    {u"-apple-flex", {289, 314, 331}},
    {u"-webkit-xxx-large", {70, 71, 86}},
    {u"xxx-large", {0, 0, 82}},
    {u"currentcolor", {150, 151, 105}},
    {u"accumulate", {909, 0, 576}},
    {u"snapshotted-plugin-overlay", {522, 0, 0}},
    {u"-internal-th-center", {0, 0, 208}},
    {u"-apple-system", {0, 0, 0}},
    {u"-apple-", {0, 0, 0}},
    {u"optimizespeed", {585, 607, 597}},
    {u"optimizeSpeed", {585, 607, 597}},
    {u"linearrgb", {911, 1010, 1049}},
    {u"preserve-3d", {558, 580, 564}},
    {u"button-bevel", {476, 495, 0}},
    {u"no-autospace", {0, 0, 917}},
    {u"non-scaling-stroke", {928, 1027, 1066}},
    {u"color\0"sv, {0, 0, 0}},
    {u"colo\x7f", {0, 0, 0}},
    {u"colo\x0172", {0, 0, 0}},
    {u"color ", {0, 0, 0}},
};

int failures = 0;

void Check(bool passes, std::string_view what) {
    if (passes) return;
    ++failures;
    std::fprintf(stderr, "libSceNKWebKit CSS keywords: %.*s\n", static_cast<int>(what.size()), what.data());
}

std::uint64_t HashOf(const std::vector<std::string>& names) {
    std::uint64_t hash = 0xcbf29ce484222325;
    for (std::size_t number = 0; number < names.size(); ++number) {
        for (const char unit : std::to_string(number) + " " + names[number] + "\n") hash = (hash ^ static_cast<unsigned char>(unit)) * 0x100000001b3;
    }
    return hash;
}

std::uint32_t NumberOf(const TextView& name) { return _ZN7WebCore17cssValueKeywordIDEN3WTF10StringViewE(name); }

void TestNames(const UpstreamNames& upstream) {
    const auto names = Css::KeywordNames(upstream.version);
    Check(names.size() == upstream.count && HashOf(names) == upstream.hash, "the names differ from upstream");
    for (std::size_t number = 0; number < names.size(); ++number) {
        if (NumberOf(TextView(std::string_view(names[number]))) != number) Check(false, "the number of \"" + names[number] + "\"");
    }
}

void TestLookups(std::size_t column) {
    for (const auto& [name, numbers] : lookups) {
        const std::string narrow(name.begin(), name.end());
        const std::string shown = "the lookup of \"" + narrow + "\" in column " + std::to_string(column);
        Check(NumberOf(TextView(name)) == numbers[column], shown);
        if (name.find(u'\x0172') == name.npos) Check(NumberOf(TextView(std::string_view(narrow))) == numbers[column], shown + " in 8 bits");
    }
    Check(NumberOf(TextView(std::string_view(std::string(1000, 'a')))) == 0, "a long name");
    Check(NumberOf(TextView()) == 0, "a null name");
}

bool StopsForAnOlderList() {
    try {
        NumberOf(TextView("block"sv));
        return false;
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()) == "_ZN7WebCore17cssValueKeywordIDEN3WTF10StringViewE not implemented";
    }
}

}

int main() {
    for (std::size_t column = 0; column < std::size(upstreamNames); ++column) {
        for (const auto systemVersion : {upstreamNames[column].firstSystemVersion, upstreamNames[column].lastSystemVersion}) {
            ProgramSdkVersion::Set(systemVersion);
            TestNames(upstreamNames[column]);
            TestLookups(column);
        }
    }
    ProgramSdkVersion::Set(0);
    TestNames(upstreamNames[1]);
    ProgramSdkVersion::Set(0x02ffffff);
    Check(StopsForAnOlderList(), "a keyword of a list before 610.2");
    return failures ? 1 : 0;
}
