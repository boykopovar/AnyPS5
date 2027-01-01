#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"

#include <string>
#include <utility>

namespace {

NKWebKit::UserContentController& UserContentOf(const void* pageRef, const char* function) {
    auto* page = NKWebKit::Cast<NKWebKit::BundlePage>(pageRef, function);
    if (!page->userContentController) page->userContentController = NKWebKit::Make<NKWebKit::UserContentController>();
    return *NKWebKit::Cast<NKWebKit::UserContentController>(page->userContentController.Get(), function);
}

std::u16string SourceText(const void* sourceRef, const char* function) {
    const auto* source = NKWebKit::CastOrNull<NKWebKit::String>(sourceRef, function);
    return source ? source->characters : std::u16string();
}

void AddScript(const void* pageRef, const void* sourceRef, NKWebKit::BundleScriptWorld* world, std::uint32_t injectionTime, std::uint32_t injectedFrames, const char* function) {
    auto& userContent = UserContentOf(pageRef, function);
    auto script = NKWebKit::Make<NKWebKit::UserScript>(SourceText(sourceRef, function), injectionTime == 1 ? 1u : 0u, injectedFrames == 1);
    script->scriptWorld = NKWebKit::Retained<NKWebKit::BundleScriptWorld>::Share(world);
    userContent.userScripts.push_back(std::move(script));
}

}  // namespace

extern "C" {

void APS5_VABI WKBundlePageAddUserScript(const void* pageRef, const void* sourceRef, std::uint32_t injectionTime, std::uint32_t injectedFrames) {
    AddScript(pageRef, sourceRef, NKWebKit::BundleScriptWorld::NormalWorld(), injectionTime, injectedFrames, __func__);
}

void APS5_VABI WKBundlePageAddUserScriptInWorld(const void* pageRef, const void* sourceRef, const void* scriptWorldRef, std::uint32_t injectionTime, std::uint32_t injectedFrames) {
    AddScript(pageRef, sourceRef, NKWebKit::Cast<NKWebKit::BundleScriptWorld>(scriptWorldRef, __func__), injectionTime, injectedFrames, __func__);
}

void APS5_VABI WKBundlePageAddUserStyleSheet(const void* pageRef, const void* sourceRef, std::uint32_t injectedFrames) {
    auto& userContent = UserContentOf(pageRef, __func__);
    auto sheet = NKWebKit::Make<NKWebKit::UserStyleSheet>(SourceText(sourceRef, __func__));
    sheet->forMainFrameOnly = injectedFrames == 1;
    sheet->scriptWorld = NKWebKit::Retained<NKWebKit::BundleScriptWorld>::Share(NKWebKit::BundleScriptWorld::NormalWorld());
    userContent.userStyleSheets.push_back(std::move(sheet));
}

}
