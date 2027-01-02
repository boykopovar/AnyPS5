#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include <cmath>

extern "C" {

double APS5_VABI WKPageGetBackingScaleFactor(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return page->customDeviceScaleFactor.value_or(1.0f);
}

double APS5_VABI WKPageGetPageZoomFactor(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return page->pageZoomFactor;
}

double APS5_VABI WKPageGetScaleFactor(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return page->pageScaleFactor;
}

double APS5_VABI WKPageGetTextZoomFactor(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return page->textZoomFactor;
}

void APS5_VABI WKPageSetCustomBackingScaleFactor(const void* pageRef, double customScaleFactor) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const auto scaleFactor = static_cast<float>(customScaleFactor);
    page->customDeviceScaleFactor = scaleFactor != 0.0f ? std::optional(scaleFactor) : std::nullopt;
    if (page->loader) page->loader->DeviceScaleFactorDidChange();
}

void APS5_VABI WKPageSetPageAndTextZoomFactors(const void* pageRef, double pageZoomFactor, double textZoomFactor) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    page->pageZoomFactor = pageZoomFactor;
    page->textZoomFactor = textZoomFactor;
    if (page->loader) page->loader->DrawingSettingsDidChange();
}

void APS5_VABI WKPageSetPageZoomFactor(const void* pageRef, double zoomFactor) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (zoomFactor <= 0) return;
    page->pageZoomFactor = zoomFactor;
    if (page->loader) page->loader->DrawingSettingsDidChange();
}

void APS5_VABI WKPageSetTextZoomFactor(const void* pageRef, double zoomFactor) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    page->textZoomFactor = zoomFactor;
    if (page->loader) page->loader->DrawingSettingsDidChange();
}

bool APS5_VABI WKPageSupportsTextZoom(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return page->mainFrame && !page->mainFrame->isDisplayingStandaloneImageDocument;
}

double APS5_VABI WKBundlePageGetPageZoomFactor(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::BundlePage>(pageRef, __func__);
    return page->pageZoomFactor;
}

double APS5_VABI WKBundlePageGetTextZoomFactor(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::BundlePage>(pageRef, __func__);
    return page->textZoomFactor;
}

void APS5_VABI WKBundlePageSetPageZoomFactor(const void* pageRef, double zoomFactor) {
    auto* page = NKWebKit::Cast<NKWebKit::BundlePage>(pageRef, __func__);
    if (!std::isfinite(zoomFactor) || zoomFactor <= 0.0) return;
    page->pageZoomFactor = zoomFactor;
}

void APS5_VABI WKBundlePageSetTextZoomFactor(const void* pageRef, double zoomFactor) {
    auto* page = NKWebKit::Cast<NKWebKit::BundlePage>(pageRef, __func__);
    if (!std::isfinite(zoomFactor) || zoomFactor <= 0.0) return;
    page->textZoomFactor = zoomFactor;
}

}
