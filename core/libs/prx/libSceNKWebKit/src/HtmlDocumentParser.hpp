#pragma once

#include "prx/libSceNKWebKit/src/HtmlInputStream.hpp"
#include "prx/libSceNKWebKit/src/HtmlTokenizer.hpp"
#include "prx/libSceNKWebKit/src/HtmlTreeBuilder.hpp"

#include <functional>
#include <string_view>
#include <utility>

namespace NKWebKit::Html {

class DocumentParser {
public:
    explicit DocumentParser(Dom::Document& document);

    void BeginPlainText();
    void Append(std::u16string_view text);
    void Finish();
    void SetTitleObserver(std::function<void()> observer) { titleMayHaveChanged = std::move(observer); }

private:
    void pumpTokenizer();
    bool isInTitle();

    Dom::Ref<Dom::Document> document;
    InputStream input;
    Tokenizer tokenizer;
    TreeBuilder treeBuilder;
    std::function<void()> titleMayHaveChanged;
    bool hasBegunPlainText{false};
};

Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, bool isScriptingEnabled);
Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, const Dom::ParserEnvironment& environment, const WtfAbi::URL& url);
Dom::Ref<Dom::Document> CreateTextDocument(const Dom::ParserEnvironment& environment, const WtfAbi::URL& url);

}
