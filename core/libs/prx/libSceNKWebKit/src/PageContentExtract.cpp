#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

void Ask(const NKWebKit::Page& page, NKWebKit::WebProcess::Answer answer, bool endsWithCommit) {
    if (page.loader) return page.loader->AskWebPage(std::move(answer), endsWithCommit);
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610) return answer(false);
    NKWebKit::DispatchOnMainRunLoop([answer = std::move(answer)] { answer(false); });
}

NKWebKit::Retained<NKWebKit::Error> ErrorWithoutAnswer() {
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610) return nullptr;
    return NKWebKit::Make<NKWebKit::Error>(u"", 0, u"", "");
}

void AnswerEmptyString(void* context, WKResultErrorFunction callback, bool isAnswer) {
    const auto error = isAnswer ? nullptr : ErrorWithoutAnswer();
    callback(NKWebKit::Make<NKWebKit::String>(std::u16string()).Get(), error.Get(), context);
}

void AskForProfile(const NKWebKit::Page& page, void* context, WKResultErrorFunction callback, bool webPageAnswers) {
    if (!callback) return;
    Ask(page, [context, callback, webPageAnswers](bool isFromWebPage) { AnswerEmptyString(context, callback, isFromWebPage && webPageAnswers); }, true);
}

void AskForText(const NKWebKit::Page& page, void* context, WKResultErrorFunction callback, const char* function) {
    if (!callback) return;
    if (!page.loader) return AskForProfile(page, context, callback, false);
    page.loader->AskWebPageForText([context, callback] { AnswerEmptyString(context, callback, false); }, function);
}

}  // namespace

extern "C" {

void APS5_VABI WKPageGetBytecodeProfile(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForProfile(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, true);
}

void APS5_VABI WKPageGetContentsAsMHTMLData(const void* pageRef, void*, WKResultErrorFunction) {
    NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
}

void APS5_VABI WKPageGetContentsAsString(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForText(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, __func__);
}

void APS5_VABI WKPageGetSamplingProfilerOutput(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForProfile(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, false);
}

void APS5_VABI WKPageGetSelectionAsWebArchiveData(const void* pageRef, void* context, WKResultErrorFunction callback) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (!callback) return;
    Ask(*page, [context, callback](bool isFromWebPage) {
        const auto data = isFromWebPage ? NKWebKit::Make<NKWebKit::Data>(std::vector<std::uint8_t>()) : nullptr;
        const auto error = isFromWebPage ? nullptr : ErrorWithoutAnswer();
        callback(data.Get(), error.Get(), context);
    }, false);
}

void APS5_VABI WKPageRenderTreeExternalRepresentation(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForText(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, __func__);
}

}
