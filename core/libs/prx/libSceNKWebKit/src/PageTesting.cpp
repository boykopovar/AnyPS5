#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <string>
#include <utility>
#include <vector>

extern "C" {

void APS5_VABI WKPageClearLoadedSubresourceDomains(const void* pageRef) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (page->loader) page->loader->ClearLoadedDomains();
    else page->loadedSubresourceDomains.clear();
}

void APS5_VABI WKPageLoadedSubresourceDomains(const void* pageRef, WKPageLoadedSubresourceDomainsFunction callback, void* context) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).AskForLoadedDomains([callback, context](const std::vector<std::string>& domains) {
        std::vector<NKWebKit::Retained<NKWebKit::Object>> items;
        for (const auto& domain : domains) items.push_back(NKWebKit::Make<NKWebKit::String>(NKWebKit::Latin1Text(domain)));
        const auto array = NKWebKit::Make<NKWebKit::Array>(std::move(items));
        callback(array.Get(), context);
    }, __func__);
}

void APS5_VABI WKPageClearUserMediaState(const void* pageRef) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    page->userMediaStateCleared = true;
}

void APS5_VABI WKPageClearWheelEventTestMonitor(const void* pageRef) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    page->wheelEventTestMonitorCleared = true;
}

}
