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

Dom::Ref<Dom::Document> Read(const DocumentSource& source, WebCoreAbi::Settings* pageSettings) {
    DocumentReader reader(source, {}, pageSettings, "Document default charset test");
    reader.Read(source.bytes, true);
    return Dom::Ref<Dom::Document>(&reader.Document());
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
        const auto result = Read(source, pageSettings.get());
        Require(static_cast<bool>(result));
        const auto* document = result.Get();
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
    const auto withoutSettings = Read(source, nullptr);
    RequireUnavailable(withoutSettings.Get());
    return 0;
}
