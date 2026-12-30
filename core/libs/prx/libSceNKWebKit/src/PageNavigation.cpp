#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"

namespace {

const NKWebKit::BackForwardList* ListOf(const NKWebKit::Page* page) {
    return static_cast<const NKWebKit::BackForwardList*>(page->backForwardList.Get());
}

bool CanGoBack(const NKWebKit::Page* page) {
    return ListOf(page) && ListOf(page)->BackCount() != 0;
}

bool CanGoForward(const NKWebKit::Page* page) {
    return ListOf(page) && ListOf(page)->ItemFromCurrent(1).Get() != nullptr;
}

void GoToItemFromCurrent(const void* pageRef, int offset, const char* function) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, function);
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    const auto item = ListOf(page)->ItemFromCurrent(offset);
    if (item) loader.GoToItem(item, function);
}

}  // namespace

extern "C" {

bool APS5_VABI WKPageCanGoBack(const void* page) {
    const auto* p = NKWebKit::Cast<NKWebKit::Page>(page, __func__);
    return CanGoBack(p);
}

bool APS5_VABI WKPageCanGoForward(const void* page) {
    const auto* p = NKWebKit::Cast<NKWebKit::Page>(page, __func__);
    return CanGoForward(p);
}

void APS5_VABI WKPageGoBack(const void* page) {
    GoToItemFromCurrent(page, -1, __func__);
}

void APS5_VABI WKPageGoForward(const void* page) {
    GoToItemFromCurrent(page, 1, __func__);
}

void APS5_VABI WKPageGoToBackForwardListItem(const void* page, const void* itemRef) {
    const auto* p = NKWebKit::Cast<NKWebKit::Page>(page, __func__);
    auto& loader = NKWebKit::PageLoader::OfMutable(page, __func__);
    if (p->isClosed) return;
    const auto* item = NKWebKit::Cast<NKWebKit::BackForwardListItem>(itemRef, __func__);
    loader.GoToItem(NKWebKit::Retained<NKWebKit::BackForwardListItem>::Share(const_cast<NKWebKit::BackForwardListItem*>(item)), __func__);
}

}
