#pragma once

#include "prx/libSceNKWebKit/src/HtmlInputStream.hpp"
#include "prx/libSceNKWebKit/src/HtmlTokenizer.hpp"
#include "prx/libSceNKWebKit/src/HtmlTreeBuilder.hpp"

#include <string_view>

namespace NKWebKit::Html {

class DocumentParser {
public:
    explicit DocumentParser(Dom::Document& document);

    void Append(std::u16string_view text);
    void Finish();

private:
    void pumpTokenizer();

    Dom::Ref<Dom::Document> document;
    InputStream input;
    Tokenizer tokenizer;
    TreeBuilder treeBuilder;
};

Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, bool isScriptingEnabled);

}
