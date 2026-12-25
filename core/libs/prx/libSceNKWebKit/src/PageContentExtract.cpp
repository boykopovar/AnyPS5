#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

void Ask(const NKWebKit::Page& page, NKWebKit::WebProcess::Answer answer) {
    if (page.loader) return page.loader->AskWebPage(std::move(answer));
    NKWebKit::DispatchOnMainRunLoop([answer = std::move(answer)] { answer(false); });
}

void AnswerEmptyString(void* context, WKResultErrorFunction callback) {
    callback(NKWebKit::Make<NKWebKit::String>(std::u16string()).Get(), nullptr, context);
}

void AskForProfile(const NKWebKit::Page& page, void* context, WKResultErrorFunction callback) {
    if (callback) Ask(page, [context, callback](bool) { AnswerEmptyString(context, callback); });
}

void AskForText(const NKWebKit::Page& page, void* context, WKResultErrorFunction callback, const char* function) {
    if (page.loader) page.loader->RequireNoReadableWebPage(function);
    if (!callback) return;
    Ask(page, [context, callback, function](bool isFromWebPage) {
        if (isFromWebPage) NotImplemented_nid_no_patch(function);
        AnswerEmptyString(context, callback);
    });
}

}  // namespace

extern "C" {

void APS5_VABI WKPageGetBytecodeProfile(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForProfile(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback);
}

void APS5_VABI WKPageGetContentsAsMHTMLData(const void* pageRef, void*, WKResultErrorFunction) {
    NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
}

void APS5_VABI WKPageGetContentsAsString(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForText(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, __func__);
}

void APS5_VABI WKPageGetSamplingProfilerOutput(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForProfile(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback);
}

void APS5_VABI WKPageGetSelectionAsWebArchiveData(const void* pageRef, void* context, WKResultErrorFunction callback) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (!callback) return;
    Ask(*page, [context, callback](bool isFromWebPage) {
        const auto data = isFromWebPage ? NKWebKit::Make<NKWebKit::Data>(std::vector<std::uint8_t>()) : nullptr;
        callback(data.Get(), nullptr, context);
    });
}

void APS5_VABI WKPageRenderTreeExternalRepresentation(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForText(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, __func__);
}

}
