#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

using namespace NKWebKit;
using WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Document default charset check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

void RequireUnavailable(const WebCoreAbi::Document* document) {
    try {
        _ZNK7WebCore8Document31defaultCharsetForLegacyBindingsEv(document);
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false);
}

}

int main() {
    const DocumentSource source{{'x'}, u"UTF-8", {}, true, u"text/html"};
    ProgramSdkVersion::Set(0x06000000u);
    String first;
    {
        const auto pageSettings = WebCoreAbi::CreateSettings();
        auto& defaultEncoding = pageSettings->values.defaultTextEncodingName;
        defaultEncoding = WtfAbi::MakeString(u"Shift_JIS");
        const auto result = ReadDocument(source, {}, pageSettings.get(), "Document default charset test");
        Require(static_cast<bool>(result.document));
        const auto* document = result.document.Get();
        first = _ZNK7WebCore8Document31defaultCharsetForLegacyBindingsEv(document);
        Require(first.impl == defaultEncoding.impl);
        Require(WtfAbi::EqualsLiteral(_ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(document).impl, "UTF-8"));
        defaultEncoding = WtfAbi::MakeString(u"windows-1252");
        Require(_ZNK7WebCore8Document31defaultCharsetForLegacyBindingsEv(document).impl == defaultEncoding.impl);
        defaultEncoding = {};
        Require(!_ZNK7WebCore8Document31defaultCharsetForLegacyBindingsEv(document).impl);
        ProgramSdkVersion::Set(0x09000000u);
        RequireUnavailable(document);
        ProgramSdkVersion::Set(0x06000000u);
    }
    Require(WtfAbi::EqualsLiteral(first.impl, "Shift_JIS"));
    const auto withoutSettings = ReadDocument(source, {}, nullptr, "Document default charset test");
    RequireUnavailable(withoutSettings.document.Get());
    return 0;
}
