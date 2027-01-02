#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <memory>
#include <optional>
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

void AnswerString(void* context, WKResultErrorFunction callback, std::u16string text, bool isAnswer) {
    const auto error = isAnswer ? nullptr : ErrorWithoutAnswer();
    callback(NKWebKit::Make<NKWebKit::String>(std::move(text)).Get(), error.Get(), context);
}

void AnswerEmptyString(void* context, WKResultErrorFunction callback, bool isAnswer) {
    AnswerString(context, callback, {}, isAnswer);
}

void AskForProfile(const NKWebKit::Page& page, void* context, WKResultErrorFunction callback, bool webPageAnswers) {
    if (!callback) return;
    Ask(page, [context, callback, webPageAnswers](bool isFromWebPage) { AnswerEmptyString(context, callback, isFromWebPage && webPageAnswers); }, true);
}

NKWebKit::PageLoader* LoaderOf(const NKWebKit::Frame& frame) {
    const auto* page = static_cast<const NKWebKit::Page*>(frame.page);
    return page && page->loader ? page->loader.get() : nullptr;
}

template <typename Choose>
void AskForData(const void* frameRef, void* context, WKResultErrorFunction callback, const char* function, Choose choose) {
    auto* loader = LoaderOf(*NKWebKit::Cast<NKWebKit::Frame>(frameRef, function));
    if (!callback) return;
    if (!loader) return callback(nullptr, ErrorWithoutAnswer().Get(), context);
    loader->AskForDocument(loader, [context, callback, choose](bool isFromWebPage, const NKWebKit::PageLoader::AskedDocument& document) {
        const auto data = isFromWebPage ? NKWebKit::Make<NKWebKit::Data>(document.load && !document.hasLostData ? choose(*document.load) : std::vector<std::uint8_t>()) : nullptr;
        const auto error = isFromWebPage ? nullptr : ErrorWithoutAnswer();
        callback(data.Get(), error.Get(), context);
    }, false);
}

void AskForText(const NKWebKit::Page& page, void* context, WKResultErrorFunction callback, const char* function) {
    if (!callback) return;
    if (!page.loader) return AskForProfile(page, context, callback, false);
    page.loader->AskWebPageForText([context, callback] { AnswerEmptyString(context, callback, false); }, function);
}

std::optional<std::u16string> PlainAsciiOf(const NKWebKit::DocumentLoad& document) {
    const auto& encoding = document.content->KnownEncoding();
    if (!encoding.isDefault || document.source.isMarkup) return std::nullopt;
    return NKWebKit::DecodePlainAscii(document.source.bytes, encoding.name);
}

std::u16string WithLineFeeds(const std::u16string& text) {
    std::u16string result;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] == u'\n' && index && text[index - 1] == u'\r') continue;
        result.push_back(text[index] == u'\r' ? u'\n' : text[index]);
    }
    return result;
}

std::u16string SourceOf(const NKWebKit::PageLoader::AskedDocument& document, const char* function) {
    const auto& [load, provisionalLoad, emptyEncoding, hasUserStyle, hasLostData] = document;
    if (!load && !provisionalLoad) return {};
    if (provisionalLoad ? provisionalLoad->readsAddress : hasLostData) return {};
    const auto& bytes = (provisionalLoad ? provisionalLoad : load)->source.bytes;
    if (bytes.empty()) return {};
    if (!provisionalLoad) {
        if (auto text = PlainAsciiOf(*load)) return std::move(*text);
    }
    const auto& encoding = load ? load->content->KnownEncoding() : emptyEncoding;
    NKWebKit::RequireEncoding(encoding, load ? load->settings : NKWebKit::DocumentSettings(), function);
    return *NKWebKit::Decode(bytes, encoding.decodedAs);
}

std::u16string ContentsOf(const NKWebKit::DocumentLoad* document, bool hasUserStyle, const char* function) {
    if (!document) return {};
    NKWebKit::PageLoader::RequireTextDocument(*document, hasUserStyle, function);
    if (document->source.bytes.empty()) return {};
    if (const auto text = PlainAsciiOf(*document)) return WithLineFeeds(*text);
    NKWebKit::RequireEncoding(document->content->KnownEncoding(), document->settings, function);
    const auto* root = NKWebKit::Dom::DocumentElementOf(document->content->Document());
    return root ? NKWebKit::Dom::UnitsOf(NKWebKit::Dom::TextContent(*root, false).impl) : std::u16string();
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
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (!callback) return;
    auto* loader = page->loader.get();
    if (loader && _ZN3WTF13isMainRunLoopEv() && loader->HasReadableWebPage()) ContentsOf(loader->ShownDocument(), loader->HasUserStyle(), __func__);
    if (!loader) return AskForProfile(*page, context, callback, false);
    loader->AskForDocument(loader, [context, callback](bool isFromWebPage, const NKWebKit::PageLoader::AskedDocument& document) {
        AnswerString(context, callback, ContentsOf(document.load.get(), document.hasUserStyle, "WKPageGetContentsAsString"), isFromWebPage);
    }, true);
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

void APS5_VABI WKPageGetSourceForFrame(const void* pageRef, const void* frameRef, void* context, WKResultErrorFunction callback) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const auto* shown = LoaderOf(*NKWebKit::Cast<NKWebKit::Frame>(frameRef, __func__));
    if (!callback) return;
    if (!page->loader) return AskForProfile(*page, context, callback, false);
    page->loader->AskForDocument(shown, [context, callback](bool isFromWebPage, const NKWebKit::PageLoader::AskedDocument& document) {
        AnswerString(context, callback, SourceOf(document, "WKPageGetSourceForFrame"), isFromWebPage);
    }, true);
}

void APS5_VABI WKPageRenderTreeExternalRepresentation(const void* pageRef, void* context, WKResultErrorFunction callback) {
    AskForText(*NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__), context, callback, __func__);
}

void APS5_VABI WKFrameGetMainResourceData(const void* frameRef, WKResultErrorFunction callback, void* context) {
    AskForData(frameRef, context, callback, __func__, [](const NKWebKit::DocumentLoad& document) { return document.source.bytes; });
}

void APS5_VABI WKFrameGetResourceData(const void* frameRef, const void* urlRef, WKResultErrorFunction callback, void* context) {
    const auto address = NKWebKit::ParseURL(NKWebKit::Cast<NKWebKit::URL>(urlRef, __func__)->text).text;
    AskForData(frameRef, context, callback, __func__, [address](const NKWebKit::DocumentLoad& document) {
        if (document.files && document.files->HasLoaded(address)) NotImplemented_nid_no_patch("WKFrameGetResourceData: the content of a style sheet or an image");
        return std::vector<std::uint8_t>();
    });
}

void APS5_VABI WKFrameGetWebArchive(const void* frameRef, WKResultErrorFunction callback, void* context) {
    AskForData(frameRef, context, callback, __func__, [](const NKWebKit::DocumentLoad&) { return std::vector<std::uint8_t>(); });
}

}
