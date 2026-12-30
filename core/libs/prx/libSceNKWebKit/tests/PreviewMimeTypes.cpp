#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::CaseInsensitiveStringSet;
using NKWebKit::WtfAbi::CaseInsensitiveStringSet608;
using NKWebKit::WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Preview MIME test failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

String MakeString(const char* text) {
    return _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text));
}

const CaseInsensitiveStringSet* CheckSet(std::uint32_t sdk, bool early) {
    ProgramSdkVersion::Set(sdk);
    const auto* set = _ZN7WebCore16MIMETypeRegistry22systemPreviewMIMETypesEv();
    Require(set && set->table);
    Require(_ZN7WebCore16MIMETypeRegistry22systemPreviewMIMETypesEv() == set);
    if (early) {
        const auto* layout = reinterpret_cast<const CaseInsensitiveStringSet608*>(set);
        Require(layout->size == 8 && layout->mask == 7 && layout->count == 3 && layout->deleted == 0);
    } else {
        const auto* metadata = reinterpret_cast<const unsigned*>(set->table);
        Require(metadata[-1] == 8 && metadata[-2] == 7 && metadata[-3] == 4 && metadata[-4] == 0);
    }

    const std::array<const char*, 8> expected{nullptr, nullptr, "model/vnd.pixar.usd", "model/usd",
        early ? nullptr : "model/vnd.reality", nullptr, nullptr, "model/vnd.usdz+zip"};
    for (unsigned i = 0; i < expected.size(); ++i) {
        const auto* key = set->table[i];
        if (expected[i]) {
            Require(key && (key->hashAndFlags & 4));
            Require(std::string_view(static_cast<const char*>(key->data), key->length) == expected[i]);
        } else {
            Require(!key);
        }
    }

    auto& supports = _ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE;
    Require(supports(MakeString("MODEL/USD")));
    Require(supports(MakeString("MODEL/VND.PIXAR.USD")));
    const auto mixed = _ZN3WTF10StringImpl6createEPKDsj(u"MoDeL/VnD.UsDz+ZiP", 18);
    Require(supports(mixed));
    Require(supports(MakeString("model/vnd.reality")) == !early);
    Require(!supports(MakeString("model/vnd.usdz+zip;")));
    Require(!supports(String{}));
    return set;
}

void CheckUnsupported(std::uint32_t sdk) {
    ProgramSdkVersion::Set(sdk);
    try {
        _ZN7WebCore16MIMETypeRegistry22systemPreviewMIMETypesEv();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("systemPreviewMIMETypes") != std::string_view::npos);
        return;
    }
    Require(false);
}

}

int main() {
    CheckUnsupported(0);
    const auto* early = CheckSet(0x01000000, true);
    Require(CheckSet(0x02ffffff, true) == early);
    const auto* later = CheckSet(0x03000000, false);
    Require(later != early);
    Require(CheckSet(0x03200001, false) == later);
    Require(CheckSet(0x05ffffff, false) == later);
    CheckUnsupported(0x06000000);
    CheckUnsupported(0x09000000);
    CheckUnsupported(0);
    Require(CheckSet(0x02300000, true) == early);
    return 0;
}
