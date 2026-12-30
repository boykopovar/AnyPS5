#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitConfigExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

std::uint32_t programVersion;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Page user agent check failed at line %u for version %08x\n", static_cast<unsigned>(location.line()), programVersion);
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

std::string StandardFor(const char* applicationName) {
    const Owned name(WKStringCreateWithUTF8CString(applicationName));
    return Take(WKPageCopyStandardUserAgentWithApplicationName(name.Get()));
}

void SetName(const void* page, const char* text) {
    const Owned name(WKStringCreateWithUTF8CString(text));
    WKPageSetApplicationNameForUserAgent(page, name.Get());
}

void SetCustom(const void* page, const char* text) {
    const Owned userAgent(WKStringCreateWithUTF8CString(text));
    WKPageSetCustomUserAgent(page, userAgent.Get());
}

template <typename TCall>
void RequireInvalidArgument(TCall call, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        call();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, location);
}

void TestStandardUserAgent(const std::string& standard) {
    Require(StandardFor("") == standard);
    Require(StandardFor("App") == standard + " App/605.1.15");
    Require(StandardFor("App/2") == standard + " App/2/605.1.15");
    Require(StandardFor("Ap p") == standard + " Ap p/605.1.15");
    Require(StandardFor("\xc3\xa9") == standard + " \xc3\xa9/605.1.15");
    Require(StandardFor("\xe3\x82\xa2") == standard + " \xe3\x82\xa2/605.1.15");
    RequireInvalidArgument([] { WKPageCopyStandardUserAgentWithApplicationName(nullptr); });
}

void TestPage(const void* page, const void* otherPage, const std::string& standard) {
    const auto userAgent = [page] { return Take(WKPageCopyUserAgent(page)); };
    Require(userAgent() == standard);
    const Owned first(WKPageCopyUserAgent(page));
    const Owned second(WKPageCopyUserAgent(page));
    Require(first.Get() != second.Get());
    SetName(page, "App");
    Require(userAgent() == standard + " App/605.1.15");
    SetCustom(page, "Custom/1");
    Require(userAgent() == "Custom/1");
    SetName(page, "Other");
    Require(userAgent() == "Custom/1");
    SetCustom(page, "");
    Require(userAgent() == standard + " Other/605.1.15");
    SetCustom(page, "Custom/2");
    WKPageSetCustomUserAgent(page, nullptr);
    Require(userAgent() == standard + " Other/605.1.15");
    SetName(page, "");
    Require(userAgent() == standard);
    SetName(page, "App");
    WKPageSetApplicationNameForUserAgent(page, nullptr);
    Require(userAgent() == standard);
    SetCustom(page, " ");
    Require(userAgent() == " ");
    Require(Take(WKPageCopyUserAgent(otherPage)) == standard);
}

}  // namespace

int main() {
    struct Program {
        std::uint32_t version;
        const char* safariVersion;
    };
    constexpr Program kPrograms[] = {{0, "15.4"}, {0x03000000, "14.0"}, {0x05ffffff, "14.0"}, {0x06000000, "15.4"}, {0x08600000, "15.4"}, {0x09000000, "17.0"}, {0x13400000, "17.0"}, {0, "15.4"}};
    for (const auto& [version, safariVersion] : kPrograms) {
        programVersion = version;
        ProgramSdkVersion::Set(version);
        const auto standard = std::string("Mozilla/5.0 (PlayStation; PlayStation/0.00) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/") + safariVersion + " Safari/605.1.15";
        TestStandardUserAgent(standard);
        const Owned configuration(WKPageConfigurationCreate());
        const Owned context(WKContextCreate());
        WKPageConfigurationSetContext(configuration.Get(), context.Get());
        const Owned view(WKViewCreate(configuration.Get()));
        const Owned otherView(WKViewCreate(configuration.Get()));
        TestPage(WKViewGetPage(view.Get()), WKViewGetPage(otherView.Get()), standard);
        RequireInvalidArgument([] { WKPageCopyUserAgent(nullptr); });
        RequireInvalidArgument([&context] { WKPageCopyUserAgent(context.Get()); });
    }
    return 0;
}
