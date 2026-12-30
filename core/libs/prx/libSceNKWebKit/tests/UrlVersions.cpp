#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;

enum class WebKit { V610, V613, V616 };

struct Program {
    std::uint32_t sdkVersion;
    WebKit webKit;
    bool blocksSipPorts;
    bool encodesFragmentDelimiters;
};

constexpr Program programs[] = {
    {0x03000000, WebKit::V610, false, false},
    {0x03ffffff, WebKit::V610, false, false},
    {0x04000000, WebKit::V610, true, false},
    {0x04ffffff, WebKit::V610, true, false},
    {0x05000000, WebKit::V610, true, true},
    {0x05500000, WebKit::V610, true, true},
    {0x06000000, WebKit::V613, true, true},
    {0x08600000, WebKit::V613, true, true},
    {0, WebKit::V613, true, true},
    {0x09000000, WebKit::V616, true, true},
    {0x12000000, WebKit::V616, true, true},
};

constexpr int blockedPorts[] = {
    1, 7, 9, 11, 13, 15, 17, 19, 20, 21, 22, 23, 25, 37, 42, 43, 53, 69, 77, 79, 87, 95, 101, 102, 103, 104, 109, 110, 111, 113, 115, 117, 119, 123, 135, 137, 139, 143, 161, 179,
    389, 427, 465, 512, 513, 514, 515, 526, 530, 531, 532, 540, 548, 554, 556, 563, 587, 601, 636, 989, 990, 993, 995, 1719, 1720, 1723, 2049, 3659, 4045, 4190, 5060, 5061, 6000,
    6566, 6665, 6666, 6667, 6668, 6669, 6679, 6697, 10080,
};
constexpr int sipPorts[] = {5060, 5061};
constexpr int portsAllowedBy610[] = {69, 137, 161, 554, 989, 990, 1719, 1720, 1723, 6566, 10080};

int failures = 0;

bool Contains(auto& values, int value) {
    return std::ranges::find(values, value) != std::end(values);
}

void Expect(const Program& program, const std::string& input, std::string_view actual, std::string_view expected) {
    if (actual == expected) return;
    std::fprintf(stderr, "SDK version %08x: %s gives <%.*s>, expected <%.*s>\n", program.sdkVersion, input.c_str(), static_cast<int>(actual.size()), actual.data(), static_cast<int>(expected.size()), expected.data());
    ++failures;
}

struct ParsedURL {
    explicit ParsedURL(const std::string& input) {
        const URL base{};
        const String text = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(input.data()), static_cast<unsigned>(input.size()));
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &text, nullptr);
        owner = String(url.impl);
    }

    std::string Text() const {
        return url.bits & 1 ? std::string(static_cast<const char*>(url.impl->data), url.impl->length) : "invalid";
    }

    URL url{};
    String owner;
};

void ExpectURL(const Program& program, const std::string& input, const std::optional<std::string>& expected) {
    Expect(program, input, ParsedURL(input).Text(), expected.value_or("invalid"));
}

std::string PercentEncoded(int character) {
    char text[4];
    std::snprintf(text, sizeof(text), "%%%02X", character);
    return text;
}

bool IsSkippedByParser(int character) {
    return character == '\t' || character == '\n' || character == '\r';
}

void TestPorts(const Program& program) {
    for (int port = 1; port <= 65535; ++port) {
        bool allowed = !Contains(blockedPorts, port);
        if (program.webKit == WebKit::V610 && Contains(portsAllowedBy610, port)) allowed = true;
        if (!program.blocksSipPorts && Contains(sipPorts, port)) allowed = true;
        const std::string input = "abc://host:" + std::to_string(port) + "/";
        const ParsedURL parsed(input);
        Expect(program, input, _ZN3WTF11portAllowedERKNS_3URLE(&parsed.url) ? "allowed" : "blocked", allowed ? "allowed" : "blocked");
    }
}

void TestFragments(const Program& program) {
    constexpr std::string_view delimiters = " \"<>`";
    for (int character = 1; character < 0x7f; ++character) {
        if (IsSkippedByParser(character)) continue;
        const std::string text(1, static_cast<char>(character));
        const bool encoded = character < 0x20 || (program.encodesFragmentDelimiters && delimiters.find(static_cast<char>(character)) != delimiters.npos);
        ExpectURL(program, "http://h/#a" + text + "b", "http://h/#a" + (encoded ? PercentEncoded(character) : text) + "b");
    }
    ExpectURL(program, "http://h/#a\x7f" "b", "http://h/#a%7Fb");
}

void TestHostCharacters(const Program& program) {
    for (int character = 1; character < 0x80; ++character) {
        const bool isControl = character < 0x20 || character == 0x7f;
        if (!isControl && character != '|') continue;
        const std::string text(1, static_cast<char>(character));
        const bool accepted = program.webKit == WebKit::V610 && !IsSkippedByParser(character);
        const std::string valid = "http://a" + text + "b/";
        ExpectURL(program, "http://a" + PercentEncoded(character) + "b/", accepted ? std::optional(valid) : std::nullopt);
        if (IsSkippedByParser(character)) continue;
        ExpectURL(program, valid, accepted ? std::optional(valid) : std::nullopt);
        const bool acceptedByOtherScheme = program.webKit == WebKit::V610 || (program.webKit == WebKit::V616 && isControl);
        ExpectURL(program, "abc://a" + text + "b/", acceptedByOtherScheme ? std::optional("abc://a" + (isControl ? PercentEncoded(character) : text) + "b/") : std::nullopt);
    }
    for (const char* host : {"a b", "a<b", "a>b", "a^b", "a%b"}) ExpectURL(program, std::string("http://") + host + "/", std::nullopt);
    const std::string null(1, '\0');
    ExpectURL(program, "http://a%00b/", std::nullopt);
    ExpectURL(program, "http://a" + null + "b/", std::nullopt);
    ExpectURL(program, "abc://a" + null + "b/", std::nullopt);
}

void TestNumericHosts(const Program& program) {
    for (const std::string host : {"1.2.3.4.5", "a.1", "a.0x1", "a.0X1f", "a.0x", "a.1.", "a.0x1.", "0..0x300", "0177.0.0.0189", "a.09", "a.%31", "256.256.256.256.256"}) {
        const std::string decoded = host == "a.%31" ? "a.1" : host == "a.0X1f" ? "a.0x1f" : host;
        const bool accepted = program.webKit == WebKit::V610;
        ExpectURL(program, "http://" + host + "/", accepted ? std::optional("http://" + decoded + "/") : std::nullopt);
        ExpectURL(program, "http://" + host + ":81/", accepted ? std::optional("http://" + decoded + ":81/") : std::nullopt);
        ExpectURL(program, "abc://" + host + "/", "abc://" + host + "/");
    }
    for (const std::string host : {"a.1x", "a.0xg", "a.x1", "1.a", "a", "a.", "a..", "1.2.3.4a", "a.1.b", "a.1.."}) {
        ExpectURL(program, "http://" + host + "/", "http://" + host + "/");
        ExpectURL(program, "http://" + host + ":81/", "http://" + host + ":81/");
    }
    ExpectURL(program, "http://user@09/", program.webKit == WebKit::V610 ? std::optional("http://user@09/") : std::nullopt);
    ExpectURL(program, "http://1.2.3.4/", "http://1.2.3.4/");
    ExpectURL(program, "http://1/", "http://0.0.0.1/");
    ExpectURL(program, "http://1.2.3.256/", std::nullopt);
}

}  // namespace

int main() {
    for (const Program& program : programs) {
        ProgramSdkVersion::Set(program.sdkVersion);
        TestPorts(program);
        TestFragments(program);
        TestHostCharacters(program);
        TestNumericHosts(program);
    }
    return failures != 0;
}
