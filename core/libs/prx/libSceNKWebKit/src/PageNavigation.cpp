#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libc/include/General.hpp"

namespace {

const NKWebKit::BackForwardList* ListOf(const NKWebKit::Page* page) {
    return static_cast<const NKWebKit::BackForwardList*>(page->backForwardList.Get());
}

bool CanGoBack(const NKWebKit::Page* page) {
    return ListOf(page) && ListOf(page)->BackCount() != 0;
}

bool CanGoForward(const NKWebKit::Page* page) {
    return ListOf(page) && ListOf(page)->ForwardCount() != 0;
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
    auto* p = NKWebKit::Cast<NKWebKit::Page>(page, __func__);
    if (p->isClosed) {
        return;
    }
    if (CanGoBack(p)) NotImplemented_nid_no_patch(__func__);
    p->navigatedBack = true;
}

void APS5_VABI WKPageGoForward(const void* page) {
    auto* p = NKWebKit::Cast<NKWebKit::Page>(page, __func__);
    if (p->isClosed) {
        return;
    }
    if (CanGoForward(p)) NotImplemented_nid_no_patch(__func__);
    p->navigatedForward = true;
}

void APS5_VABI WKPageGoToBackForwardListItem(const void* page, const void* itemRef) {
    auto* p = NKWebKit::Cast<NKWebKit::Page>(page, __func__);
    const auto* item = NKWebKit::Cast<NKWebKit::BackForwardListItem>(itemRef, __func__);
    if (p->isClosed) {
        return;
    }
    if (p->loader) NotImplemented_nid_no_patch(__func__);
    p->currentBackForwardListItem = NKWebKit::Retained<NKWebKit::Object>::Share(const_cast<NKWebKit::BackForwardListItem*>(item));
}

}
