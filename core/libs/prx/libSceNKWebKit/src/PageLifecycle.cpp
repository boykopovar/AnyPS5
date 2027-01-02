#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"

extern "C" {

void APS5_VABI WKPageClose(const void* pageRef) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (!page->loader) {
        page->isClosed = true;
        return;
    }
    const auto protectedPage = NKWebKit::Retained<NKWebKit::Page>::Share(page);
    page->loader->Close();
}

void APS5_VABI WKPageSuspendActiveDOMObjectsAndAnimations(const void* pageRef) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    page->activeDOMObjectsAndAnimationsSuspended = true;
}

void APS5_VABI WKPageResumeActiveDOMObjectsAndAnimations(const void* pageRef) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    page->activeDOMObjectsAndAnimationsSuspended = false;
}

}
