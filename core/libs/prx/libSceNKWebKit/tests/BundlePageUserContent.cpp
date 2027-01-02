#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "BundlePageUserContent test failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireInvalidArgument(Function function, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, location);
}

const NKWebKit::UserContentController& ContentOf(const NKWebKit::BundlePage& page) {
    return *NKWebKit::Cast<NKWebKit::UserContentController>(page.userContentController.Get(), __func__);
}

}

int main() {
    auto page = NKWebKit::Make<NKWebKit::BundlePage>();
    auto other = NKWebKit::Make<NKWebKit::BundlePage>();
    const void* source = WKStringCreateWithUTF8CString("var a = 1;");
    const void* empty = WKStringCreateWithUTF8CString("");
    const void* world = WKBundleScriptWorldCreateWorld();
    const void* normal = WKBundleScriptWorldNormalWorld();

    WKBundlePageAddUserScript(page.Get(), source, 0, 0);
    WKBundlePageAddUserScript(page.Get(), source, 1, 1);
    WKBundlePageAddUserScriptInWorld(page.Get(), source, world, 1, 0);
    WKBundlePageAddUserScript(page.Get(), source, 2, 2);
    WKBundlePageAddUserScript(page.Get(), empty, 0, 1);
    WKBundlePageAddUserScript(page.Get(), nullptr, 0, 0);
    const auto& scripts = ContentOf(*page).userScripts;
    Require(scripts.size() == 6);
    struct Expected {
        const char16_t* text;
        std::uint32_t injectionTime;
        bool forMainFrameOnly;
        const void* world;
    };
    const Expected expected[] = {{u"var a = 1;", 0, false, normal}, {u"var a = 1;", 1, true, normal}, {u"var a = 1;", 1, false, world}, {u"var a = 1;", 0, false, normal}, {u"", 0, true, normal}, {u"", 0, false, normal}};
    for (std::size_t index = 0; index < scripts.size(); ++index) {
        const auto& script = *scripts[index];
        Require(script.source == expected[index].text);
        Require(script.injectionTime == expected[index].injectionTime);
        Require(script.forMainFrameOnly == expected[index].forMainFrameOnly);
        Require(script.scriptWorld.Get() == expected[index].world);
        Require(script.baseURL == "about:blank");
        Require(script.allowedURLPatterns.empty() && script.blockedURLPatterns.empty());
    }
    Require(ContentOf(*page).userStyleSheets.empty());
    Require(!other->userContentController);

    WKBundlePageAddUserStyleSheet(other.Get(), source, 0);
    WKBundlePageAddUserStyleSheet(other.Get(), nullptr, 1);
    const auto& sheets = ContentOf(*other).userStyleSheets;
    Require(sheets.size() == 2);
    Require(sheets[0]->source == u"var a = 1;" && !sheets[0]->forMainFrameOnly);
    Require(sheets[1]->source.empty() && sheets[1]->forMainFrameOnly);
    for (const auto& sheet : sheets) {
        Require(sheet->scriptWorld.Get() == normal);
        Require(sheet->baseURL == "about:blank");
        Require(sheet->allowedURLPatterns.empty() && sheet->blockedURLPatterns.empty());
    }
    Require(ContentOf(*other).userScripts.empty());

    for (const void* value : {static_cast<const void*>(nullptr), source}) {
        RequireInvalidArgument([&] { WKBundlePageAddUserScript(value, source, 0, 0); });
        RequireInvalidArgument([&] { WKBundlePageAddUserScriptInWorld(value, source, world, 0, 0); });
        RequireInvalidArgument([&] { WKBundlePageAddUserScriptInWorld(page.Get(), source, value, 0, 0); });
        RequireInvalidArgument([&] { WKBundlePageAddUserStyleSheet(value, source, 0); });
    }
    RequireInvalidArgument([&] { WKBundlePageAddUserScript(page.Get(), world, 0, 0); });
    RequireInvalidArgument([&] { WKBundlePageAddUserStyleSheet(other.Get(), world, 0); });
    Require(scripts.size() == 6 && sheets.size() == 2);

    WKRelease(world);
    Require(scripts[2]->scriptWorld->allShadowRootsOpen == false);
    for (const void* value : {source, empty}) WKRelease(value);
    return 0;
}
