#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"

namespace {

void LoadFileState(const void* pageRef, const void* fileURLRef, const void* allowedDirectoryURLRef, const void* userDataRef, const char* function) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, function);
    const auto* fileURL = NKWebKit::Cast<NKWebKit::URL>(fileURLRef, function);
    const auto* allowedDir = allowedDirectoryURLRef ? NKWebKit::Cast<NKWebKit::URL>(allowedDirectoryURLRef, function) : nullptr;
    if (page->isClosed) return;
    page->loadedFileURL = NKWebKit::Make<NKWebKit::URL>(fileURL->text);
    page->allowedDirectoryURL = allowedDir ? NKWebKit::Make<NKWebKit::URL>(allowedDir->text) : nullptr;
    page->provisionalURL = page->loadedFileURL;
    page->activeURL = page->provisionalURL;
    page->loadUserData = userDataRef;
}

}

extern "C" {

void APS5_VABI WKPageLoadFile(const void* pageRef, const void* fileURLRef, const void* allowedDirectoryURLRef) {
    LoadFileState(pageRef, fileURLRef, allowedDirectoryURLRef, nullptr, __func__);
}

void APS5_VABI WKPageLoadFileWithUserData(const void* pageRef, const void* fileURLRef, const void* allowedDirectoryURLRef, const void* userDataRef) {
    LoadFileState(pageRef, fileURLRef, allowedDirectoryURLRef, userDataRef, __func__);
}

}
