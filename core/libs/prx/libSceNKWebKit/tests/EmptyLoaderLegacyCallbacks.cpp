#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::OptionalIdentifier;
using NKWebKit::WebCoreAbi::WidgetRefPtr;
using NKWebKit::WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "empty loader legacy callback check failed at line %u\n", location.line());
        std::abort();
    }
}

void TestMimeType() {
    int client = 0;
    String scheme(NKWebKit::WtfAbi::EmptyStringImpl());
    for (int i = 0; i < 3; ++i) {
        String result = _ZNK7WebCore22EmptyFrameLoaderClient29generatedMIMETypeForURLSchemeERKN3WTF6StringE(&client, &scheme);
        Require(result.impl != nullptr);
        Require(result.impl->length == 0);
        Require((result.impl->hashAndFlags & 4) != 0);
        String empty(NKWebKit::WtfAbi::EmptyStringImpl());
        Require(result.impl == empty.impl);
    }
    String withNull = _ZNK7WebCore22EmptyFrameLoaderClient29generatedMIMETypeForURLSchemeERKN3WTF6StringE(nullptr, nullptr);
    Require(withNull.impl && withNull.impl->length == 0);
}

void TestNoOps() {
    int client = 0;
    const char data[] = "abc";
    _ZN7WebCore22EmptyFrameLoaderClient13committedLoadEPNS_14DocumentLoaderEPKci(&client, &client, data, 3);
    _ZN7WebCore22EmptyFrameLoaderClient13committedLoadEPNS_14DocumentLoaderEPKci(nullptr, nullptr, nullptr, 0);
    _ZN7WebCore22EmptyFrameLoaderClient21dispatchDidCommitLoadEN3WTF8OptionalINS_18HasInsecureContentEEENS2_INS_13UsedLegacyTLSEEE(&client);
    Require(client == 0);
    Require(std::strcmp(data, "abc") == 0);
}

void TestNullResults() {
    int client = 0;
    int action = 0;
    Require(_ZN7WebCore22EmptyFrameLoaderClient18dispatchCreatePageERKNS_16NavigationActionE(&client, &action) == nullptr);
    Require(_ZN7WebCore22EmptyFrameLoaderClient18dispatchCreatePageERKNS_16NavigationActionE(nullptr, nullptr) == nullptr);
    WidgetRefPtr widget = _ZN7WebCore22EmptyFrameLoaderClient22createJavaAppletWidgetERKNS_7IntSizeERNS_17HTMLAppletElementERKN3WTF3URLERKNS6_6VectorINS6_6StringELm0ENS6_15CrashOnOverflowELm16ENS6_10FastMallocEEESG_(&client, &action, &action, &action, &action, &action);
    Require(widget.ptr == nullptr);
}

void TestIdentifiers() {
    for (const auto function : {_ZNK7WebCore22EmptyFrameLoaderClient6pageIDEv, _ZNK7WebCore22EmptyFrameLoaderClient7frameIDEv}) {
        for (const std::uint32_t sdkVersion : {0x06000000u, 0x08600000u, 0x09000000u, 0x13400000u, 0u}) {
            ProgramSdkVersion::Set(sdkVersion);
            std::uint64_t object[2]{0x1122334455667788, 0x99aabbccddeeff00};
            Require(!static_cast<unsigned char>(function(object).second));
            Require(object[0] == 0x1122334455667788 && object[1] == 0x99aabbccddeeff00);
            Require(!static_cast<unsigned char>(function(nullptr).second));
        }
        for (const std::uint32_t sdkVersion : {0x03200000u, 0x05000000u, 0x05ffffffu}) {
            ProgramSdkVersion::Set(sdkVersion);
            OptionalIdentifier results[2]{{true, 77}, {true, 77}};
            Require(function(results).first == reinterpret_cast<std::uintptr_t>(results));
            Require(!results[0].engaged && !results[0].value);
            Require(results[1].engaged && results[1].value == 77);
            bool rejected = false;
            try {
                function(nullptr);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            Require(rejected);
        }
    }
    ProgramSdkVersion::Set(0);
}

}

int main() {
    ProgramSdkVersion::Set(0);
    TestMimeType();
    TestNoOps();
    TestNullResults();
    TestIdentifiers();
    return 0;
}
