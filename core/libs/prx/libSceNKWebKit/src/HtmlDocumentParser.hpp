#pragma once

#include "prx/libSceNKWebKit/src/HtmlInputStream.hpp"
#include "prx/libSceNKWebKit/src/HtmlTokenizer.hpp"
#include "prx/libSceNKWebKit/src/HtmlTreeBuilder.hpp"

#include <string_view>

namespace NKWebKit::Html {

class DocumentParser {
public:
    explicit DocumentParser(Dom::Document& document);

    void BeginPlainText();
    void Append(std::u16string_view text);
    void Finish();
    const Dom::Element* OpenTextElement() { return treeBuilder.OpenTextElement(); }

private:
    void pumpTokenizer();

    Dom::Ref<Dom::Document> document;
    InputStream input;
    Tokenizer tokenizer;
    TreeBuilder treeBuilder;
};

Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, bool isScriptingEnabled);
Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, const Dom::ParserEnvironment& environment, const WtfAbi::URL& url);
Dom::Ref<Dom::Document> ParseTextDocument(std::u16string_view text, const Dom::ParserEnvironment& environment, const WtfAbi::URL& url);

}
