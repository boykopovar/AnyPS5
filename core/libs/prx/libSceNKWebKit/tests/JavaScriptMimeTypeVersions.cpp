#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::String;

std::array<std::byte, 0x60> processParameters{};

void Require(bool value, std::uint32_t sdkVersion, int line) {
    if (value) return;
    std::fprintf(stderr, "JavaScript MIME type check failed at line %d, SDK version %08x\n", line, sdkVersion);
    std::abort();
}

String StringOf(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

bool IsJavaScript(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(StringOf(type));
}

bool IsText(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(StringOf(type));
}

bool CanShow(std::string_view type) {
    return _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(StringOf(type));
}

void TestProgram(std::uint32_t sdkVersion, bool foldsOnlyLetters) {
    std::memcpy(processParameters.data() + 0x14, &sdkVersion, sizeof(sdkVersion));
    for (const std::string_view type : {"text/javascript", "Application/X-JavaScript", "TEXT/JAVASCRIPT1.5"}) Require(IsJavaScript(type), sdkVersion, __LINE__);
    for (const std::string_view type : {"text/javascript1.6", "text/javascript ", ""}) Require(!IsJavaScript(type), sdkVersion, __LINE__);
    for (const std::string_view type : {"text\x0fjavascript", "application/x\x0djavascript", "text/javascript1\x0e\x15"}) Require(IsJavaScript(type) != foldsOnlyLetters, sdkVersion, __LINE__);
    Require(IsText("application\x0fjavascript") != foldsOnlyLetters, sdkVersion, __LINE__);
    Require(CanShow("application\x0fjavascript") != foldsOnlyLetters, sdkVersion, __LINE__);
    Require(CanShow("text\x0fjavascript"), sdkVersion, __LINE__);
    Require(CanShow("application/javascript"), sdkVersion, __LINE__);
}

}  // namespace

int main() {
    if (!ProcessParametersFixture::Install(processParameters.data(), processParameters.size())) return 1;
    TestProgram(0, false);
    TestProgram(0x05ffffff, true);
    TestProgram(0x06000000, false);
    TestProgram(0x09000000, false);
    return 0;
}
