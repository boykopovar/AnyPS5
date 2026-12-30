#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

std::uint32_t programVersion;
const char* currentText = "";

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Origin check failed at line %u for version %08x and \"%s\"\n", static_cast<unsigned>(location.line()), programVersion, currentText);
    std::abort();
}

class Owned {
public:
    explicit Owned(const void* object) : object(object) { Require(object); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
    ~Owned() { WKRelease(object); }
    const void* Get() const { return object; }

private:
    const void* object;
};

std::string Take(const void* string) {
    const Owned owned(string);
    std::string text(WKStringGetMaximumUTF8CStringSize(owned.Get()), '\0');
    text.resize(WKStringGetUTF8CString(owned.Get(), text.data(), text.size()) - 1);
    return text;
}

struct Expected {
    const char* protocol;
    const char* host;
    std::uint16_t port;
    const char* text;
    const char* identifier;
};

void RequireOrigin(const void* origin, const Expected& expected) {
    Require(WKGetTypeID(origin) == WKSecurityOriginGetTypeID());
    Require(Take(WKSecurityOriginCopyProtocol(origin)) == expected.protocol);
    Require(Take(WKSecurityOriginCopyHost(origin)) == expected.host);
    Require(WKSecurityOriginGetPort(origin) == expected.port);
    Require(Take(WKSecurityOriginCopyToString(origin)) == expected.text);
    Require(Take(WKSecurityOriginCopyDatabaseIdentifier(origin)) == expected.identifier);
}

void TestText(const char* text, const Expected& expected) {
    currentText = text;
    const Owned string(WKStringCreateWithUTF8CString(text));
    const Owned origin(WKSecurityOriginCreateFromString(string.Get()));
    RequireOrigin(origin.Get(), expected);
    const Owned other(WKSecurityOriginCreateFromString(string.Get()));
    Require(origin.Get() != other.Get());
}

struct Address {
    const char* text;
    Expected expected;
};

constexpr Address kAddresses[] = {
    {"https://example.com", {"https", "example.com", 0, "https://example.com", "https_example.com_0"}},
    {"HTTP://User:pw@Example.com:80/x?y#z", {"http", "example.com", 0, "http://example.com", "http_example.com_0"}},
    {"http://example.com:443/", {"http", "example.com", 443, "http://example.com:443", "http_example.com_443"}},
    {"https://example.com:443/", {"https", "example.com", 0, "https://example.com", "https_example.com_0"}},
    {"http://example.com:0/", {"http", "example.com", 0, "http://example.com:0", "http_example.com_0"}},
    {"http://example.com:65535/", {"http", "example.com", 65535, "http://example.com:65535", "http_example.com_65535"}},
    {"http://[::1]:81/", {"http", "[::1]", 81, "http://[::1]:81", "http_[%3A%3A1]_81"}},
    {"http://127.1/", {"http", "127.0.0.1", 0, "http://127.0.0.1", "http_127.0.0.1_0"}},
    {"http:example.com", {"http", "example.com", 0, "http://example.com", "http_example.com_0"}},
    {"ftp://ftp.example.com:21/", {"ftp", "ftp.example.com", 0, "ftp://ftp.example.com", "ftp_ftp.example.com_0"}},
    {"wss://e.com:80/", {"wss", "e.com", 80, "wss://e.com:80", "wss_e.com_80"}},
    {"file:///a/b", {"file", "", 0, "file://", "file__0"}},
    {"file://server/share", {"file", "server", 0, "file://", "file__0"}},
    {"https://b\xc3\xbc" "cher.example/", {"https", "xn--bcher-kva.example", 0, "https://xn--bcher-kva.example", "https_xn--bcher-kva.example_0"}},
    {"  https://trim.example\t ", {"https", "trim.example", 0, "https://trim.example", "https_trim.example_0"}},
};

constexpr const char* kAddressesWithoutOrigin[] = {
    "", " ", "null", "example.com", "//example.com/", "http", "://", "http://", "http://[invalid", "http://ex ample.com/", "http://example.com:65536/", "about:blank", "about:srcdoc", "data:text/html,hi", "javascript:alert(1)",
};

constexpr Address kUnknownSchemesBeforeSdk600[] = {
    {"custom://Host:99/path", {"custom", "host", 99, "custom://host:99", "custom_host_99"}},
    {"custom:opaque", {"custom", "", 0, "custom://", "custom__0"}},
    {"mailto:a@b", {"mailto", "", 0, "mailto://", "mailto__0"}},
    {"gopher://g:70/", {"gopher", "g", 70, "gopher://g:70", "gopher_g_70"}},
};

void RequireInvalid(const void* string, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        WKSecurityOriginCreateFromString(string);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, location);
}

void TestProgram(bool isBeforeSdk600) {
    const Expected noOrigin{"", "", 0, isBeforeSdk600 ? "null" : "", "__0"};
    for (const auto& [text, expected] : kAddresses) TestText(text, expected);
    for (const auto* text : kAddressesWithoutOrigin) TestText(text, noOrigin);
    for (const auto& [text, expected] : kUnknownSchemesBeforeSdk600) TestText(text, isBeforeSdk600 ? expected : noOrigin);
    currentText = "objects that are no text";
    RequireInvalid(nullptr);
    const Owned url(WKURLCreateWithUTF8CString("https://example.com"));
    RequireInvalid(url.Get());
    if (isBeforeSdk600) return;
    currentText = "an empty origin that was not parsed";
    const Owned empty(WKStringCreateWithUTF8CString(""));
    const Owned emptyOrigin(WKSecurityOriginCreate(empty.Get(), empty.Get(), 0));
    Require(Take(WKSecurityOriginCopyToString(emptyOrigin.Get())).empty());
}

}  // namespace

int main() {
    struct Program {
        std::uint32_t version;
        bool isBeforeSdk600;
    };
    constexpr Program kPrograms[] = {{0, false}, {0x01000000, true}, {0x03000000, true}, {0x04000000, true}, {0x05ffffff, true}, {0x06000000, false}, {0x08600000, false}, {0x09000000, false}, {0x13400000, false}, {0, false}};
    for (const auto& [version, isBeforeSdk600] : kPrograms) {
        programVersion = version;
        ProgramSdkVersion::Set(version);
        TestProgram(isBeforeSdk600);
    }
    return 0;
}
