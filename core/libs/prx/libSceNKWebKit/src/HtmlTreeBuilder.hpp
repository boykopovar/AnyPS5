#pragma once

#include "prx/libSceNKWebKit/src/HtmlConstructionSite.hpp"
#include "prx/libSceNKWebKit/src/HtmlTokenizer.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit::Html {

class TreeBuilder {
public:
    TreeBuilder(Dom::Document& document, Tokenizer& tokenizer);

    void ConstructTree(Token token);
    void KeepLeadingNewline() { shouldSkipLeadingNewline = false; }
    const Dom::Element* OpenTextElement() { return insertionMode == InsertionMode::Text ? &tree.OpenElements().Top().Element() : nullptr; }

private:
    enum class InsertionMode : std::uint8_t {
        Initial,
        BeforeHtml,
        BeforeHead,
        InHead,
        InHeadNoscript,
        AfterHead,
        TemplateContents,
        InBody,
        Text,
        InTable,
        InTableText,
        InCaption,
        InColumnGroup,
        InTableBody,
        InRow,
        InCell,
        InSelect,
        InSelectInTable,
        AfterBody,
        InFrameset,
        AfterFrameset,
        AfterAfterBody,
        AfterAfterFrameset
    };

    void processToken(Token& token);
    void processDoctype(Token& token);
    void processStartTag(Token& token);
    void processEndTag(Token& token);
    void processComment(Token& token);
    void processCharacters(std::u16string_view text);
    void processCharactersInBody(std::u16string_view text);
    void processEndOfFile();
    bool processEndOfFileInCurrentMode();

    bool processStartTagInHead(Token& token);
    void processStartTagInBody(Token& token);
    void processStartTagInTable(Token& token);
    void processStartTagInSelect(Token& token);
    void processStartTagInTemplateContents(Token& token);
    void processHtmlStartTagInBody(Token& token);
    void processEndTagInBody(Token& token);
    void processEndTagInTable(Token& token);
    void processEndTagInTableBody(Token& token);
    void processEndTagInRow(Token& token);
    void processEndTagInCell(Token& token);
    void processEndTagInSelect(Token& token);
    bool processBodyEndTagInBody();
    void processFormEndTagInBody(Token& token);
    bool processTableEndTagInTable();
    bool processCaptionEndTagInCaption();
    bool processColgroupEndTagInColumnGroup();
    bool processTrEndTagInRow();
    void processAnyOtherEndTagInBody(const Token& token);

    void processFakeStartTag(TagName tagName);
    void processFakeEndTag(TagName tagName);
    void closeParagraphInButtonScope();
    template <typename TShouldClose>
    void processCloseWhenNestedTag(Token& token, TShouldClose shouldClose);
    void popUntilNamedElementPopped(ElementName elementName);
    void closeCell();

    void startRawText(Token& token);
    void startRcdata(Token& token);
    void startScript(Token& token);
    void startTemplate(Token& token);
    bool endTemplate();
    void enterTextMode();

    void leaveInitial();
    void leaveBeforeHtml();
    void leaveBeforeHead() { processFakeStartTag(TagName::head); }
    void leaveInHead() { processFakeEndTag(TagName::head); }
    void leaveInHeadNoscript() { processFakeEndTag(TagName::noscript); }
    void leaveAfterHead();
    void leaveInTableText();

    bool shouldProcessInForeignContent(const Token& token);
    void processInForeignContent(Token& token);
    void processForeignEndTag(Token& token);

    void callTheAdoptionAgency(Token& token);
    void resetInsertionModeAppropriately();
    bool isInTableSectionScope();
    std::u16string_view insertLeadingWhitespace(std::u16string_view text);

    Tokenizer& tokenizer;
    const bool isScriptingEnabled;
    ConstructionSite tree;
    InsertionMode insertionMode{InsertionMode::Initial};
    InsertionMode originalInsertionMode{InsertionMode::Initial};
    std::vector<InsertionMode> templateInsertionModes;
    std::u16string pendingTableCharacters;
    bool shouldSkipLeadingNewline{false};
    bool isFramesetAllowed{true};
};

}
