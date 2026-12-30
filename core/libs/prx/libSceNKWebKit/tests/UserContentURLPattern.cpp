#include "prx/libSceNKWebKit/include/UserContentURLPatternExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;
using NKWebKit::WtfAbi::UserContentURLPattern;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "User content URL pattern check failed at line %u\n", location.line());
    std::abort();
}

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

bool Equals(const String& string, const char* expected) {
    return string.impl && _ZN3WTF5equalEPKNS_10StringImplEPKh(string.impl, reinterpret_cast<const unsigned char*>(expected));
}

bool Parse(UserContentURLPattern& pattern, const String& input) {
    return _ZN7WebCore21UserContentURLPattern5parseERKN3WTF6StringE(&pattern, &input);
}

bool Matches(const UserContentURLPattern& pattern, const char* address) {
    const URL base{};
    URL url{};
    const auto input = Text(address);
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &input, nullptr);
    String owner(url.impl);
    Require(owner.impl != nullptr);
    const unsigned references = owner.impl->refCount;
    const bool result = _ZNK7WebCore21UserContentURLPattern7matchesERKN3WTF3URLE(&pattern, &url);
    Require(owner.impl->refCount == references);
    return result;
}

void CheckNullArguments() {
    UserContentURLPattern pattern{};
    const String input = Text("https://example.org/");
    const URL url{};
    const auto rejects = [](auto action) {
        try {
            action();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    Require(rejects([&] { _ZN7WebCore21UserContentURLPattern5parseERKN3WTF6StringE(nullptr, &input); }));
    Require(rejects([&] { _ZN7WebCore21UserContentURLPattern5parseERKN3WTF6StringE(&pattern, nullptr); }));
    Require(rejects([&] { _ZNK7WebCore21UserContentURLPattern7matchesERKN3WTF3URLE(nullptr, &url); }));
    pattern.invalid = false;
    Require(rejects([&] { _ZNK7WebCore21UserContentURLPattern7matchesERKN3WTF3URLE(&pattern, nullptr); }));
}

void CheckReuse() {
    UserContentURLPattern pattern{};
    Require(!Parse(pattern, String{}));
    Require(!Parse(pattern, Text("")));
    Require(!Parse(pattern, Text("<all_urls>")));
    Require(!pattern.scheme.impl && !pattern.host.impl && !pattern.path.impl);

    Require(Parse(pattern, Text("https://*.Example.org/Items/**a*b*")));
    Require(pattern.invalid && !Matches(pattern, "https://example.org/Items/ab"));
    pattern.invalid = false;
    Require(Equals(pattern.scheme, "https") && Equals(pattern.host, "Example.org") && pattern.matchSubdomains);
    Require(Equals(pattern.path, "/Items/**a*b*"));
    Require(Matches(pattern, "https://example.org/Items/ab"));
    Require(Matches(pattern, "https://user:pass@one.two.example.org:8443/Items/aa/x/b?q#f"));
    Require(!Matches(pattern, "https://badexample.org/Items/ab"));
    Require(!Matches(pattern, "https://example.org/items/ab"));
    Require(!Matches(pattern, "https://example.org/Items/ba"));
    Require(!Matches(pattern, "http://example.org/Items/ab"));

    const String oldPath = pattern.path;
    const String oldHost = pattern.host;
    Require(!Parse(pattern, Text("missing separator")));
    Require(Equals(pattern.scheme, "https"));
    Require(!Parse(pattern, Text("ftp://")));
    Require(Equals(pattern.scheme, "ftp"));
    Require(!Parse(pattern, Text("http://no-path")));
    Require(Equals(pattern.scheme, "http") && pattern.host.impl == oldHost.impl && pattern.matchSubdomains);
    Require(!Parse(pattern, Text("http://*.bad*host/new")));
    Require(Equals(pattern.host, "bad*host") && pattern.matchSubdomains && pattern.path.impl == oldPath.impl);
    Require(!Parse(pattern, Text("http://a*b/new")));
    Require(Equals(pattern.host, "a*b") && !pattern.matchSubdomains && !pattern.invalid);
    Require(Parse(pattern, Text("*://*/fixed")));
    Require(Equals(pattern.host, "") && pattern.matchSubdomains);
    Require(Matches(pattern, "ftp://other.test/fixed?query#fragment"));
    Require(!Matches(pattern, "https://other.test/fixed/"));
    Require(oldPath.impl->refCount == 2 && oldHost.impl->refCount == 2);

    Require(Parse(pattern, Text("https://*.site.test/*")));
    Require(Parse(pattern, Text("FiLe:///tmp/*")));
    Require(Equals(pattern.host, "site.test") && pattern.matchSubdomains && Equals(pattern.path, "/tmp/*"));
    Require(Matches(pattern, "file://another.test/tmp/name"));
    Require(!Matches(pattern, "file:///other/name"));
    Require(Parse(pattern, Text("file://server/tmp/*")));
    Require(Equals(pattern.path, "server/tmp/*"));
    Require(!Matches(pattern, "file://server/tmp/name"));
    Require(Parse(pattern, Text("https://site.test/")));
    Require(!pattern.matchSubdomains && !Matches(pattern, "https://sub.site.test/"));
}

void CheckEdges() {
    UserContentURLPattern pattern{};
    pattern.invalid = false;
    Require(Parse(pattern, Text(":///")));
    Require(Equals(pattern.scheme, "") && Equals(pattern.host, "") && !pattern.matchSubdomains);
    Require(Parse(pattern, Text("https:///")));
    Require(!Matches(pattern, "https://example.org/"));
    Require(Parse(pattern, Text("https://*./")));
    Require(pattern.matchSubdomains && Equals(pattern.host, "") && Matches(pattern, "https://example.org/"));
    Require(Parse(pattern, Text("https://example.org:8443/")));
    Require(!Matches(pattern, "https://example.org:8443/"));

    constexpr std::u16string_view wide = u"HTTPS://Example.Org/Path**";
    const String input = _ZN3WTF10StringImpl6createEPKDsj(wide.data(), static_cast<unsigned>(wide.size()));
    const unsigned references = input.impl->refCount;
    Require(Parse(pattern, input));
    Require(input.impl->refCount == references);
    Require(!(pattern.path.impl->hashAndFlags & 4));
    Require(Matches(pattern, "https://example.org/Path"));
    Require(!Matches(pattern, "https://example.org/path"));
}

}  // namespace

int main() {
    for (auto version : {0x02000000u, 0x03000000u, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        CheckNullArguments();
        CheckReuse();
        CheckEdges();
    }
    return 0;
}
