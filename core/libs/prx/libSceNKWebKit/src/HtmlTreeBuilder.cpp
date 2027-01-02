/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2011-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLTreeBuilder.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL GOOGLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/HtmlTreeBuilder.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceNKWebKit/src/HtmlScript.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace NKWebKit::Html {

namespace {

using Markup::NodeName;

bool IsWhitespace(char16_t unit) {
    return unit == u' ' || (unit >= u'\t' && unit <= u'\r' && unit != u'\v');
}

bool IsWhitespaceOrReplacement(char16_t unit) {
    return IsWhitespace(unit) || unit == u'\ufffd';
}

std::u16string_view WithoutLeadingWhitespace(std::u16string_view text) {
    text.remove_prefix(std::find_if_not(text.begin(), text.end(), IsWhitespace) - text.begin());
    return text;
}

std::u16string WhitespaceOf(std::u16string_view text) {
    std::u16string result;
    std::copy_if(text.begin(), text.end(), std::back_inserter(result), IsWhitespace);
    return result;
}

ElementName HtmlElementFor(const Token& token) {
    return Markup::ElementNameForTag(Namespace::HTML, token.Tag());
}

bool IsHiddenInput(const Token& token) {
    const Dom::NewAttribute* type = token.FindAttribute(NodeName::typeAttr);
    return type && WtfAbi::EqualsLettersIgnoringAsciiCase(type->value.impl, "hidden");
}

using AttributeNames = std::unordered_map<const WtfAbi::StringImpl*, Markup::Name>;

void AdjustAttributes(Token& token, const AttributeNames& names) {
    for (Dom::NewAttribute& attribute : token.Attributes()) {
        if (const auto found = names.find(attribute.name.LocalName()); found != names.end()) attribute.name = found->second;
    }
}

constexpr std::string_view MixedCaseSvgAttributes[] = {
    "attributeName", "attributeType", "baseFrequency", "baseProfile", "calcMode", "clipPathUnits",
    "contentScriptType", "contentStyleType", "diffuseConstant", "edgeMode", "externalResourcesRequired",
    "filterUnits", "glyphRef", "gradientTransform", "gradientUnits", "kernelMatrix", "kernelUnitLength", "keyPoints",
    "keySplines", "keyTimes", "lengthAdjust", "limitingConeAngle", "markerHeight", "markerUnits", "markerWidth",
    "maskContentUnits", "maskUnits", "numOctaves", "pathLength", "patternContentUnits", "patternTransform",
    "patternUnits", "pointsAtX", "pointsAtY", "pointsAtZ", "preserveAlpha", "preserveAspectRatio", "primitiveUnits",
    "refX", "refY", "repeatCount", "repeatDur", "requiredExtensions", "requiredFeatures", "specularConstant",
    "specularExponent", "spreadMethod", "startOffset", "stdDeviation", "stitchTiles", "surfaceScale",
    "systemLanguage", "tableValues", "targetX", "targetY", "textLength", "viewBox", "viewTarget", "xChannelSelector",
    "yChannelSelector", "zoomAndPan"
};

struct ForeignNameTables {
    AttributeNames svg;
    AttributeNames mathMl;
    AttributeNames qualified;

    ForeignNameTables() {
        for (const std::string_view localName : MixedCaseSvgAttributes) addMixedCase(svg, localName);
        addMixedCase(mathMl, "definitionURL");
        for (const char* localName : {"actuate", "arcrole", "href", "role", "show", "title", "type"}) addPrefixed("xlink", localName, Namespace::XLink);
        for (const char* localName : {"base", "lang", "space"}) addPrefixed("xml", localName, Namespace::XML);
        addPrefixed("xmlns", "xlink", Namespace::XMLNS);
        addQualified("xmlns", Markup::NameForNode(NodeName::XMLNS_xmlnsAttr));
    }

private:
    void add(AttributeNames& names, WtfAbi::String key, const Markup::Name& name) {
        names.emplace(key.impl, name);
        keys.push_back(std::move(key));
    }

    void addMixedCase(AttributeNames& names, std::string_view localName) {
        const Markup::Name name(WtfAbi::String(), WtfAbi::AtomFrom(localName), WtfAbi::String());
        add(names, WtfAbi::AtomLowercase(WtfAbi::AtomFrom(localName)), name);
    }

    void addPrefixed(const std::string& prefix, const std::string& localName, Namespace nodeNamespace) {
        addQualified(prefix + ":" + localName, Markup::Name(WtfAbi::AtomFrom(prefix), WtfAbi::AtomFrom(localName), Markup::NamespaceURI(nodeNamespace)));
    }

    void addQualified(const std::string& qualifiedName, const Markup::Name& name) {
        add(qualified, WtfAbi::AtomFrom(qualifiedName), name);
    }

    std::vector<WtfAbi::String> keys;
};

const ForeignNameTables& ForeignNames() {
    return HostThreadLocal<ForeignNameTables, ForeignNameTables>();
}

}

TreeBuilder::TreeBuilder(Dom::Document& document, Tokenizer& tokenizer)
    : tokenizer(tokenizer), isScriptingEnabled(Dom::ParserEnvironmentOf(document).isScriptingEnabled), tree(document) {}

void TreeBuilder::ConstructTree(Token token) {
    if (shouldProcessInForeignContent(token)) processInForeignContent(token);
    else processToken(token);

    bool isInForeignContent = false;
    if (!tree.OpenElements().IsEmpty()) {
        const StackItem& current = tree.CurrentItem();
        isInForeignContent = !current.IsInHtmlNamespace() && !current.IsHtmlIntegrationPoint() && !current.IsMathMlTextIntegrationPoint();
    }
    tokenizer.SetForceNullCharacterReplacement(insertionMode == InsertionMode::Text || isInForeignContent);
    tokenizer.SetShouldAllowCdata(isInForeignContent);
    tree.ExecuteQueuedTasks();
}

void TreeBuilder::processToken(Token& token) {
    if (token.Type() != TokenType::Character) shouldSkipLeadingNewline = false;
    switch (token.Type()) {
    case TokenType::Doctype:
        processDoctype(token);
        return;
    case TokenType::StartTag:
        processStartTag(token);
        return;
    case TokenType::EndTag:
        processEndTag(token);
        return;
    case TokenType::Comment:
        processComment(token);
        return;
    case TokenType::Character:
        processCharacters(token.Characters());
        return;
    case TokenType::EndOfFile:
        processEndOfFile();
        return;
    case TokenType::Uninitialized:
        return;
    }
}

void TreeBuilder::processDoctype(Token& token) {
    if (insertionMode == InsertionMode::Initial) {
        tree.InsertDoctype(token);
        insertionMode = InsertionMode::BeforeHtml;
        return;
    }
    if (insertionMode == InsertionMode::InTableText) {
        leaveInTableText();
        processDoctype(token);
    }
}

void TreeBuilder::processFakeStartTag(TagName tagName) {
    Token token(TokenType::StartTag, tagName);
    processStartTag(token);
}

void TreeBuilder::processFakeEndTag(TagName tagName) {
    Token token(TokenType::EndTag, tagName);
    processEndTag(token);
}

void TreeBuilder::closeParagraphInButtonScope() {
    if (tree.OpenElements().IsInButtonScope(ElementName::HTML_p)) processFakeEndTag(TagName::p);
}

template <typename TShouldClose>
void TreeBuilder::processCloseWhenNestedTag(Token& token, TShouldClose shouldClose) {
    isFramesetAllowed = false;
    for (const StackItem& item : tree.OpenElements()) {
        const ElementName elementName = item.GetElementName();
        if (shouldClose(elementName)) {
            processFakeEndTag(Markup::TagNameForElement(elementName));
            break;
        }
        if (item.IsSpecial() && elementName != ElementName::HTML_address && elementName != ElementName::HTML_div && elementName != ElementName::HTML_p) break;
    }
    closeParagraphInButtonScope();
    tree.InsertElement(std::move(token));
}

void TreeBuilder::processStartTagInBody(Token& token) {
    switch (token.Tag()) {
    case TagName::html:
        processHtmlStartTagInBody(token);
        return;
    case TagName::base:
    case TagName::basefont:
    case TagName::bgsound:
    case TagName::command:
    case TagName::link:
    case TagName::meta:
    case TagName::noframes:
    case TagName::script:
    case TagName::style:
    case TagName::title:
        processStartTagInHead(token);
        return;
    case TagName::body:
        if (!tree.OpenElements().HasBodyElement() || tree.OpenElements().HasOnlyOneElement() || tree.OpenElements().HasTemplate()) return;
        isFramesetAllowed = false;
        tree.MergeBodyAttributes(token);
        return;
    case TagName::frameset: {
        if (!tree.OpenElements().HasBodyElement() || tree.OpenElements().HasOnlyOneElement() || !isFramesetAllowed) return;
        Dom::Element& body = tree.OpenElements().BodyElement();
        const Dom::Document& document = Dom::DocumentOf(body);
        if (const auto& willRemoveBody = Dom::ParserEnvironmentOf(document).willRemoveBody) willRemoveBody(document);
        if (body.parentNode) Dom::ParserRemoveChild(*body.parentNode, body);
        tree.OpenElements().PopUntil(body);
        tree.OpenElements().PopBody();
        tree.InsertElement(std::move(token));
        insertionMode = InsertionMode::InFrameset;
        return;
    }
    case TagName::address:
    case TagName::article:
    case TagName::aside:
    case TagName::blockquote:
    case TagName::center:
    case TagName::details:
    case TagName::dialog:
    case TagName::dir:
    case TagName::div:
    case TagName::dl:
    case TagName::fieldset:
    case TagName::figcaption:
    case TagName::figure:
    case TagName::footer:
    case TagName::header:
    case TagName::hgroup:
    case TagName::main:
    case TagName::menu:
    case TagName::nav:
    case TagName::ol:
    case TagName::p:
    case TagName::section:
    case TagName::summary:
    case TagName::ul:
        closeParagraphInButtonScope();
        tree.InsertElement(std::move(token));
        return;
    case TagName::h1:
    case TagName::h2:
    case TagName::h3:
    case TagName::h4:
    case TagName::h5:
    case TagName::h6:
        closeParagraphInButtonScope();
        if (tree.CurrentItem().IsNumberedHeader()) tree.OpenElements().Pop();
        tree.InsertElement(std::move(token));
        return;
    case TagName::pre:
    case TagName::listing:
        closeParagraphInButtonScope();
        tree.InsertElement(std::move(token));
        shouldSkipLeadingNewline = true;
        isFramesetAllowed = false;
        return;
    case TagName::form:
        if (tree.Form() && !tree.OpenElements().HasTemplate()) return;
        closeParagraphInButtonScope();
        tree.InsertForm(std::move(token));
        return;
    case TagName::li:
        processCloseWhenNestedTag(token, [](ElementName elementName) { return elementName == ElementName::HTML_li; });
        return;
    case TagName::dd:
    case TagName::dt:
        processCloseWhenNestedTag(token, [](ElementName elementName) { return elementName == ElementName::HTML_dd || elementName == ElementName::HTML_dt; });
        return;
    case TagName::plaintext:
        closeParagraphInButtonScope();
        tree.InsertElement(std::move(token));
        tokenizer.SetPlaintextState();
        return;
    case TagName::button:
        if (tree.OpenElements().IsInScope(ElementName::HTML_button)) {
            processFakeEndTag(TagName::button);
            processStartTag(token);
            return;
        }
        tree.ReconstructActiveFormattingElements();
        tree.InsertElement(std::move(token));
        isFramesetAllowed = false;
        return;
    case TagName::a:
        if (const Dom::Ref<Dom::Element> activeLink(tree.ActiveFormattingElements().ClosestInScope(ElementName::HTML_a)); activeLink) {
            processFakeEndTag(TagName::a);
            tree.ActiveFormattingElements().Remove(*activeLink);
            if (tree.OpenElements().Contains(*activeLink)) tree.OpenElements().Remove(*activeLink);
        }
        tree.ReconstructActiveFormattingElements();
        tree.InsertFormattingElement(std::move(token));
        return;
    case TagName::b:
    case TagName::big:
    case TagName::code:
    case TagName::em:
    case TagName::font:
    case TagName::i:
    case TagName::s:
    case TagName::small_:
    case TagName::strike:
    case TagName::strong:
    case TagName::tt:
    case TagName::u:
        tree.ReconstructActiveFormattingElements();
        tree.InsertFormattingElement(std::move(token));
        return;
    case TagName::nobr:
        tree.ReconstructActiveFormattingElements();
        if (tree.OpenElements().IsInScope(ElementName::HTML_nobr)) {
            processFakeEndTag(TagName::nobr);
            tree.ReconstructActiveFormattingElements();
        }
        tree.InsertFormattingElement(std::move(token));
        return;
    case TagName::applet:
    case TagName::object:
    case TagName::marquee:
        tree.ReconstructActiveFormattingElements();
        tree.InsertElement(std::move(token));
        tree.ActiveFormattingElements().AppendMarker();
        isFramesetAllowed = false;
        return;
    case TagName::table:
        if (!tree.InQuirksMode()) closeParagraphInButtonScope();
        tree.InsertElement(std::move(token));
        isFramesetAllowed = false;
        insertionMode = InsertionMode::InTable;
        return;
    case TagName::image:
        token.SetTag(TagName::img);
        [[fallthrough]];
    case TagName::area:
    case TagName::br:
    case TagName::embed:
    case TagName::img:
    case TagName::keygen:
    case TagName::wbr:
        tree.ReconstructActiveFormattingElements();
        tree.InsertSelfClosingElement(token);
        isFramesetAllowed = false;
        return;
    case TagName::input:
        tree.ReconstructActiveFormattingElements();
        if (!IsHiddenInput(token)) isFramesetAllowed = false;
        tree.InsertSelfClosingElement(token);
        return;
    case TagName::param:
    case TagName::source:
    case TagName::track:
        tree.InsertSelfClosingElement(token);
        return;
    case TagName::hr:
        closeParagraphInButtonScope();
        tree.InsertSelfClosingElement(token);
        isFramesetAllowed = false;
        return;
    case TagName::textarea:
        startRcdata(token);
        shouldSkipLeadingNewline = true;
        isFramesetAllowed = false;
        return;
    case TagName::xmp:
        closeParagraphInButtonScope();
        tree.ReconstructActiveFormattingElements();
        isFramesetAllowed = false;
        startRawText(token);
        return;
    case TagName::iframe:
        isFramesetAllowed = false;
        startRawText(token);
        return;
    case TagName::noembed:
        startRawText(token);
        return;
    case TagName::noscript:
        if (isScriptingEnabled) {
            startRawText(token);
            return;
        }
        break;
    case TagName::select:
        tree.ReconstructActiveFormattingElements();
        tree.InsertElement(std::move(token));
        isFramesetAllowed = false;
        switch (insertionMode) {
        case InsertionMode::InTable:
        case InsertionMode::InCaption:
        case InsertionMode::InColumnGroup:
        case InsertionMode::InTableBody:
        case InsertionMode::InRow:
        case InsertionMode::InCell:
            insertionMode = InsertionMode::InSelectInTable;
            return;
        default:
            insertionMode = InsertionMode::InSelect;
            return;
        }
    case TagName::optgroup:
    case TagName::option:
        if (tree.CurrentElementName() == ElementName::HTML_option) processFakeEndTag(TagName::option);
        tree.ReconstructActiveFormattingElements();
        tree.InsertElement(std::move(token));
        return;
    case TagName::rb:
    case TagName::rtc:
        if (tree.OpenElements().IsInScope(ElementName::HTML_ruby)) tree.GenerateImpliedEndTags();
        tree.InsertElement(std::move(token));
        return;
    case TagName::rt:
    case TagName::rp:
        if (tree.OpenElements().IsInScope(ElementName::HTML_ruby)) tree.GenerateImpliedEndTagsExcept(ElementName::HTML_rtc);
        tree.InsertElement(std::move(token));
        return;
    case TagName::math:
        tree.ReconstructActiveFormattingElements();
        AdjustAttributes(token, ForeignNames().mathMl);
        AdjustAttributes(token, ForeignNames().qualified);
        tree.InsertForeignElement(std::move(token), Namespace::MathML);
        return;
    case TagName::svg:
        tree.ReconstructActiveFormattingElements();
        AdjustAttributes(token, ForeignNames().svg);
        AdjustAttributes(token, ForeignNames().qualified);
        tree.InsertForeignElement(std::move(token), Namespace::SVG);
        return;
    case TagName::caption:
    case TagName::col:
    case TagName::colgroup:
    case TagName::frame:
    case TagName::head:
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
    case TagName::th:
    case TagName::td:
    case TagName::tr:
        return;
    case TagName::template_:
        startTemplate(token);
        return;
    default:
        break;
    }
    tree.ReconstructActiveFormattingElements();
    tree.InsertElement(std::move(token));
}

void TreeBuilder::startTemplate(Token& token) {
    tree.ActiveFormattingElements().AppendMarker();
    tree.InsertElement(std::move(token));
    isFramesetAllowed = false;
    templateInsertionModes.push_back(InsertionMode::TemplateContents);
    insertionMode = InsertionMode::TemplateContents;
}

bool TreeBuilder::endTemplate() {
    if (!tree.OpenElements().HasTemplate()) return false;
    tree.GenerateImpliedEndTags();
    tree.OpenElements().PopUntilPopped(ElementName::HTML_template_);
    tree.ActiveFormattingElements().ClearToLastMarker();
    templateInsertionModes.pop_back();
    resetInsertionModeAppropriately();
    return true;
}

bool TreeBuilder::processColgroupEndTagInColumnGroup() {
    if (tree.OpenElements().HasOnlyOneElement() || tree.CurrentElementName() == ElementName::HTML_template_) return false;
    tree.OpenElements().Pop();
    insertionMode = InsertionMode::InTable;
    return true;
}

void TreeBuilder::closeCell() {
    processFakeEndTag(tree.OpenElements().IsInTableScope(ElementName::HTML_td) ? TagName::td : TagName::th);
}

void TreeBuilder::processStartTagInTable(Token& token) {
    switch (token.Tag()) {
    case TagName::caption:
        tree.OpenElements().PopUntilTableScopeMarker();
        tree.ActiveFormattingElements().AppendMarker();
        tree.InsertElement(std::move(token));
        insertionMode = InsertionMode::InCaption;
        return;
    case TagName::colgroup:
        tree.OpenElements().PopUntilTableScopeMarker();
        tree.InsertElement(std::move(token));
        insertionMode = InsertionMode::InColumnGroup;
        return;
    case TagName::col:
        processFakeStartTag(TagName::colgroup);
        processStartTag(token);
        return;
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
        tree.OpenElements().PopUntilTableScopeMarker();
        tree.InsertElement(std::move(token));
        insertionMode = InsertionMode::InTableBody;
        return;
    case TagName::th:
    case TagName::td:
    case TagName::tr:
        processFakeStartTag(TagName::tbody);
        processStartTag(token);
        return;
    case TagName::table:
        if (processTableEndTagInTable()) processStartTag(token);
        return;
    case TagName::style:
    case TagName::script:
        processStartTagInHead(token);
        return;
    case TagName::input:
        if (!IsHiddenInput(token)) break;
        tree.InsertSelfClosingElement(token);
        return;
    case TagName::form:
        if (tree.Form() && !tree.OpenElements().HasTemplate()) return;
        tree.InsertForm(std::move(token));
        tree.OpenElements().Pop();
        return;
    case TagName::template_:
        startTemplate(token);
        return;
    default:
        break;
    }
    const ConstructionSite::FosterParentScope fosterParentScope(tree);
    processStartTagInBody(token);
}

void TreeBuilder::processStartTagInSelect(Token& token) {
    switch (token.Tag()) {
    case TagName::html:
        processHtmlStartTagInBody(token);
        return;
    case TagName::option:
    case TagName::optgroup:
        if (tree.CurrentElementName() == ElementName::HTML_option) processFakeEndTag(TagName::option);
        if (token.Tag() == TagName::optgroup && tree.CurrentElementName() == ElementName::HTML_optgroup) processFakeEndTag(TagName::optgroup);
        tree.InsertElement(std::move(token));
        return;
    case TagName::select:
        processFakeEndTag(TagName::select);
        return;
    case TagName::input:
    case TagName::keygen:
    case TagName::textarea:
        if (!tree.OpenElements().IsInSelectScope(ElementName::HTML_select)) return;
        processFakeEndTag(TagName::select);
        processStartTag(token);
        return;
    case TagName::script:
        processStartTagInHead(token);
        return;
    case TagName::template_:
        startTemplate(token);
        return;
    default:
        return;
    }
}

void TreeBuilder::processStartTagInTemplateContents(Token& token) {
    switch (token.Tag()) {
    case TagName::template_:
        startTemplate(token);
        return;
    case TagName::link:
    case TagName::meta:
    case TagName::script:
    case TagName::style:
        processStartTagInHead(token);
        return;
    case TagName::caption:
    case TagName::colgroup:
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
        insertionMode = InsertionMode::InTable;
        break;
    case TagName::col:
        insertionMode = InsertionMode::InColumnGroup;
        break;
    case TagName::tr:
        insertionMode = InsertionMode::InTableBody;
        break;
    case TagName::td:
    case TagName::th:
        insertionMode = InsertionMode::InRow;
        break;
    default:
        insertionMode = InsertionMode::InBody;
        break;
    }
    templateInsertionModes.back() = insertionMode;
    processStartTag(token);
}

bool TreeBuilder::isInTableSectionScope() {
    return tree.OpenElements().IsInTableScope(ElementName::HTML_tbody)
        || tree.OpenElements().IsInTableScope(ElementName::HTML_thead)
        || tree.OpenElements().IsInTableScope(ElementName::HTML_tfoot);
}

void TreeBuilder::processStartTag(Token& token) {
    switch (insertionMode) {
    case InsertionMode::Initial:
        leaveInitial();
        [[fallthrough]];
    case InsertionMode::BeforeHtml:
        if (token.Tag() == TagName::html) {
            tree.InsertHtmlElementBeforeHtml(std::move(token));
            insertionMode = InsertionMode::BeforeHead;
            return;
        }
        leaveBeforeHtml();
        [[fallthrough]];
    case InsertionMode::BeforeHead:
        if (token.Tag() == TagName::html) {
            processHtmlStartTagInBody(token);
            return;
        }
        if (token.Tag() == TagName::head) {
            tree.InsertHead(std::move(token));
            insertionMode = InsertionMode::InHead;
            return;
        }
        leaveBeforeHead();
        [[fallthrough]];
    case InsertionMode::InHead:
        if (processStartTagInHead(token)) return;
        leaveInHead();
        [[fallthrough]];
    case InsertionMode::AfterHead:
        switch (token.Tag()) {
        case TagName::html:
            processHtmlStartTagInBody(token);
            return;
        case TagName::body:
            isFramesetAllowed = false;
            tree.InsertBody(std::move(token));
            insertionMode = InsertionMode::InBody;
            return;
        case TagName::frameset:
            tree.InsertElement(std::move(token));
            insertionMode = InsertionMode::InFrameset;
            return;
        case TagName::base:
        case TagName::basefont:
        case TagName::bgsound:
        case TagName::link:
        case TagName::meta:
        case TagName::noframes:
        case TagName::script:
        case TagName::style:
        case TagName::template_:
        case TagName::title:
            tree.OpenElements().Push(tree.HeadItem());
            processStartTagInHead(token);
            tree.OpenElements().Remove(tree.HeadItem().Element());
            return;
        case TagName::head:
            return;
        default:
            break;
        }
        leaveAfterHead();
        [[fallthrough]];
    case InsertionMode::InBody:
        processStartTagInBody(token);
        return;
    case InsertionMode::InTable:
        processStartTagInTable(token);
        return;
    case InsertionMode::InCaption:
        switch (token.Tag()) {
        case TagName::caption:
        case TagName::col:
        case TagName::colgroup:
        case TagName::tbody:
        case TagName::tfoot:
        case TagName::thead:
        case TagName::th:
        case TagName::td:
        case TagName::tr:
            if (processCaptionEndTagInCaption()) processStartTag(token);
            return;
        default:
            processStartTagInBody(token);
            return;
        }
    case InsertionMode::InColumnGroup:
        switch (token.Tag()) {
        case TagName::html:
            processHtmlStartTagInBody(token);
            return;
        case TagName::col:
            tree.InsertSelfClosingElement(token);
            return;
        case TagName::template_:
            startTemplate(token);
            return;
        default:
            if (processColgroupEndTagInColumnGroup()) processStartTag(token);
            return;
        }
    case InsertionMode::InTableBody:
        switch (token.Tag()) {
        case TagName::tr:
            tree.OpenElements().PopUntilTableBodyScopeMarker();
            tree.InsertElement(std::move(token));
            insertionMode = InsertionMode::InRow;
            return;
        case TagName::th:
        case TagName::td:
            processFakeStartTag(TagName::tr);
            processStartTag(token);
            return;
        case TagName::caption:
        case TagName::col:
        case TagName::colgroup:
        case TagName::tbody:
        case TagName::tfoot:
        case TagName::thead:
            if (!isInTableSectionScope()) return;
            tree.OpenElements().PopUntilTableBodyScopeMarker();
            processFakeEndTag(Markup::TagNameForElement(tree.CurrentElementName()));
            processStartTag(token);
            return;
        default:
            processStartTagInTable(token);
            return;
        }
    case InsertionMode::InRow:
        switch (token.Tag()) {
        case TagName::th:
        case TagName::td:
            tree.OpenElements().PopUntilTableRowScopeMarker();
            tree.InsertElement(std::move(token));
            insertionMode = InsertionMode::InCell;
            tree.ActiveFormattingElements().AppendMarker();
            return;
        case TagName::tr:
        case TagName::caption:
        case TagName::col:
        case TagName::colgroup:
        case TagName::tbody:
        case TagName::tfoot:
        case TagName::thead:
            if (processTrEndTagInRow()) processStartTag(token);
            return;
        default:
            processStartTagInTable(token);
            return;
        }
    case InsertionMode::InCell:
        switch (token.Tag()) {
        case TagName::caption:
        case TagName::col:
        case TagName::colgroup:
        case TagName::th:
        case TagName::td:
        case TagName::tr:
        case TagName::tbody:
        case TagName::tfoot:
        case TagName::thead:
            if (!tree.OpenElements().IsInTableScope(ElementName::HTML_td) && !tree.OpenElements().IsInTableScope(ElementName::HTML_th)) return;
            closeCell();
            processStartTag(token);
            return;
        default:
            processStartTagInBody(token);
            return;
        }
    case InsertionMode::AfterBody:
    case InsertionMode::AfterAfterBody:
        if (token.Tag() == TagName::html) {
            processHtmlStartTagInBody(token);
            return;
        }
        insertionMode = InsertionMode::InBody;
        processStartTag(token);
        return;
    case InsertionMode::InHeadNoscript:
        switch (token.Tag()) {
        case TagName::html:
            processHtmlStartTagInBody(token);
            return;
        case TagName::basefont:
        case TagName::bgsound:
        case TagName::link:
        case TagName::meta:
        case TagName::noframes:
        case TagName::style:
            processStartTagInHead(token);
            return;
        case TagName::noscript:
            return;
        default:
            leaveInHeadNoscript();
            processToken(token);
            return;
        }
    case InsertionMode::InFrameset:
        switch (token.Tag()) {
        case TagName::html:
            processHtmlStartTagInBody(token);
            return;
        case TagName::frameset:
            tree.InsertElement(std::move(token));
            return;
        case TagName::frame:
            tree.InsertSelfClosingElement(token);
            return;
        case TagName::noframes:
            processStartTagInHead(token);
            return;
        default:
            return;
        }
    case InsertionMode::AfterFrameset:
    case InsertionMode::AfterAfterFrameset:
        if (token.Tag() == TagName::html) processHtmlStartTagInBody(token);
        else if (token.Tag() == TagName::noframes) processStartTagInHead(token);
        return;
    case InsertionMode::InSelectInTable:
        switch (token.Tag()) {
        case TagName::caption:
        case TagName::table:
        case TagName::tbody:
        case TagName::tfoot:
        case TagName::thead:
        case TagName::tr:
        case TagName::th:
        case TagName::td:
            processFakeEndTag(TagName::select);
            processStartTag(token);
            return;
        default:
            processStartTagInSelect(token);
            return;
        }
    case InsertionMode::InSelect:
        processStartTagInSelect(token);
        return;
    case InsertionMode::InTableText:
        leaveInTableText();
        processStartTag(token);
        return;
    case InsertionMode::TemplateContents:
        processStartTagInTemplateContents(token);
        return;
    case InsertionMode::Text:
        return;
    }
}

void TreeBuilder::processHtmlStartTagInBody(Token& token) {
    if (!tree.OpenElements().HasTemplate()) tree.MergeHtmlAttributes(token);
}

bool TreeBuilder::processBodyEndTagInBody() {
    if (!tree.OpenElements().IsInScope(ElementName::HTML_body)) return false;
    insertionMode = InsertionMode::AfterBody;
    return true;
}

void TreeBuilder::processAnyOtherEndTagInBody(const Token& token) {
    const ElementName elementName = HtmlElementFor(token);
    const auto matches = [&](const StackItem& item) {
        return elementName != ElementName::Unknown ? item.GetElementName() == elementName : item.MatchesHtmlTag(token.Name());
    };
    for (const StackItem& item : tree.OpenElements()) {
        if (matches(item)) {
            const Dom::Ref<Dom::Element> element(&item.Element());
            tree.GenerateImpliedEndTagsExcept(elementName);
            tree.OpenElements().PopUntilPopped(*element);
            return;
        }
        if (item.IsSpecial()) return;
    }
}

void TreeBuilder::callTheAdoptionAgency(Token& token) {
    constexpr int OuterIterationLimit = 8;
    constexpr int InnerIterationLimit = 3;
    ElementStack& openElements = tree.OpenElements();
    FormattingElementList& activeElements = tree.ActiveFormattingElements();
    const ElementName elementName = HtmlElementFor(token);

    for (int outerIteration = 0; outerIteration < OuterIterationLimit; ++outerIteration) {
        const Dom::Ref<Dom::Element> formattingElement(activeElements.ClosestInScope(elementName));
        if (!formattingElement) {
            processAnyOtherEndTagInBody(token);
            return;
        }
        const ElementStack::Record formattingRecord = openElements.Find(*formattingElement);
        if (formattingRecord == openElements.end()) {
            activeElements.Remove(*formattingElement);
            return;
        }
        if (!openElements.IsInScope(*formattingElement)) return;

        const ElementStack::Record furthestBlock = openElements.FurthestBlockFor(*formattingElement);
        if (furthestBlock == openElements.end()) {
            openElements.PopUntilPopped(*formattingElement);
            activeElements.Remove(*formattingElement);
            return;
        }
        const StackItem& commonAncestor = *std::next(formattingRecord);
        FormattingElementList::Bookmark bookmark = activeElements.BookmarkFor(*formattingElement);

        ElementStack::Record lastNode = furthestBlock;
        ElementStack::Record nextNode = std::next(furthestBlock);
        for (int innerIteration = 0; innerIteration < InnerIterationLimit && nextNode != formattingRecord; ++innerIteration) {
            const ElementStack::Record node = nextNode++;
            StackItem* nodeEntry = activeElements.Find(node->Element());
            if (!nodeEntry) {
                openElements.Remove(node->Element());
                continue;
            }
            StackItem newItem = tree.CreateElementFromSavedToken(*node);
            *nodeEntry = newItem;
            *node = std::move(newItem);
            if (lastNode == furthestBlock) activeElements.MoveBookmarkAfter(bookmark, *nodeEntry);
            tree.Reparent(*node, *lastNode);
            lastNode = node;
        }
        tree.InsertAlreadyParsedChild(commonAncestor, *lastNode);

        const StackItem newItem = tree.CreateElementFromSavedToken(*formattingRecord);
        tree.TakeAllChildrenAndReparent(newItem, *furthestBlock);
        openElements.InsertAbove(newItem, furthestBlock);
        activeElements.SwapTo(*formattingElement, newItem, bookmark);
        openElements.Remove(*formattingElement);
    }
}

void TreeBuilder::resetInsertionModeAppropriately() {
    for (auto record = tree.OpenElements().begin(); record != tree.OpenElements().end(); ++record) {
        switch (record->GetElementName()) {
        case ElementName::HTML_template_:
            insertionMode = templateInsertionModes.back();
            return;
        case ElementName::HTML_select:
            insertionMode = InsertionMode::InSelect;
            for (++record; record != tree.OpenElements().end() && record->GetElementName() != ElementName::HTML_template_; ++record) {
                if (record->GetElementName() == ElementName::HTML_table) insertionMode = InsertionMode::InSelectInTable;
            }
            return;
        case ElementName::HTML_td:
        case ElementName::HTML_th:
            insertionMode = InsertionMode::InCell;
            return;
        case ElementName::HTML_tr:
            insertionMode = InsertionMode::InRow;
            return;
        case ElementName::HTML_tbody:
        case ElementName::HTML_thead:
        case ElementName::HTML_tfoot:
            insertionMode = InsertionMode::InTableBody;
            return;
        case ElementName::HTML_caption:
            insertionMode = InsertionMode::InCaption;
            return;
        case ElementName::HTML_colgroup:
            insertionMode = InsertionMode::InColumnGroup;
            return;
        case ElementName::HTML_table:
            insertionMode = InsertionMode::InTable;
            return;
        case ElementName::HTML_head:
            insertionMode = InsertionMode::InHead;
            return;
        case ElementName::HTML_body:
            insertionMode = InsertionMode::InBody;
            return;
        case ElementName::HTML_frameset:
            insertionMode = InsertionMode::InFrameset;
            return;
        case ElementName::HTML_html:
            insertionMode = tree.HeadItem().IsNull() ? InsertionMode::BeforeHead : InsertionMode::AfterHead;
            return;
        default:
            break;
        }
    }
}

void TreeBuilder::processEndTagInTableBody(Token& token) {
    switch (token.Tag()) {
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
        if (!tree.OpenElements().IsInTableScope(HtmlElementFor(token))) return;
        tree.OpenElements().PopUntilTableBodyScopeMarker();
        tree.OpenElements().Pop();
        insertionMode = InsertionMode::InTable;
        return;
    case TagName::table:
        if (!isInTableSectionScope()) return;
        tree.OpenElements().PopUntilTableBodyScopeMarker();
        processFakeEndTag(Markup::TagNameForElement(tree.CurrentElementName()));
        processEndTag(token);
        return;
    case TagName::body:
    case TagName::caption:
    case TagName::col:
    case TagName::colgroup:
    case TagName::html:
    case TagName::th:
    case TagName::td:
    case TagName::tr:
        return;
    default:
        processEndTagInTable(token);
        return;
    }
}

void TreeBuilder::processEndTagInRow(Token& token) {
    switch (token.Tag()) {
    case TagName::tr:
        processTrEndTagInRow();
        return;
    case TagName::table:
        if (processTrEndTagInRow()) processEndTag(token);
        return;
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
        if (!tree.OpenElements().IsInTableScope(HtmlElementFor(token))) return;
        processFakeEndTag(TagName::tr);
        processEndTag(token);
        return;
    case TagName::body:
    case TagName::caption:
    case TagName::col:
    case TagName::colgroup:
    case TagName::html:
    case TagName::th:
    case TagName::td:
        return;
    default:
        processEndTagInTable(token);
        return;
    }
}

void TreeBuilder::processEndTagInCell(Token& token) {
    switch (token.Tag()) {
    case TagName::th:
    case TagName::td:
        if (!tree.OpenElements().IsInTableScope(HtmlElementFor(token))) return;
        popUntilNamedElementPopped(HtmlElementFor(token));
        tree.ActiveFormattingElements().ClearToLastMarker();
        insertionMode = InsertionMode::InRow;
        return;
    case TagName::body:
    case TagName::caption:
    case TagName::col:
    case TagName::colgroup:
    case TagName::html:
        return;
    case TagName::table:
    case TagName::tr:
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
        if (!tree.OpenElements().IsInTableScope(HtmlElementFor(token))) return;
        closeCell();
        processEndTag(token);
        return;
    default:
        processEndTagInBody(token);
        return;
    }
}

void TreeBuilder::popUntilNamedElementPopped(ElementName elementName) {
    tree.GenerateImpliedEndTags();
    tree.OpenElements().PopUntilPopped(elementName);
}

void TreeBuilder::processFormEndTagInBody(Token& token) {
    if (tree.OpenElements().HasTemplate()) {
        if (!tree.OpenElements().IsInScope(ElementName::HTML_form)) return;
        popUntilNamedElementPopped(ElementName::HTML_form);
    } else {
        const Dom::Ref<Dom::Element> form = tree.TakeForm();
        if (!form || !tree.OpenElements().IsInScope(*form)) return;
        tree.GenerateImpliedEndTags();
        tree.OpenElements().Remove(*form);
    }
    if (ProgramWebKitVersion() != WebKitVersion::V616) processAnyOtherEndTagInBody(token);
}

void TreeBuilder::processEndTagInBody(Token& token) {
    switch (token.Tag()) {
    case TagName::body:
        processBodyEndTagInBody();
        return;
    case TagName::html:
        if (processBodyEndTagInBody()) processEndTag(token);
        return;
    case TagName::address:
    case TagName::article:
    case TagName::aside:
    case TagName::blockquote:
    case TagName::button:
    case TagName::center:
    case TagName::details:
    case TagName::dialog:
    case TagName::dir:
    case TagName::div:
    case TagName::dl:
    case TagName::fieldset:
    case TagName::figcaption:
    case TagName::figure:
    case TagName::footer:
    case TagName::header:
    case TagName::hgroup:
    case TagName::listing:
    case TagName::main:
    case TagName::menu:
    case TagName::nav:
    case TagName::ol:
    case TagName::pre:
    case TagName::section:
    case TagName::summary:
    case TagName::ul:
        if (tree.OpenElements().IsInScope(HtmlElementFor(token))) popUntilNamedElementPopped(HtmlElementFor(token));
        return;
    case TagName::form:
        processFormEndTagInBody(token);
        return;
    case TagName::p:
        if (!tree.OpenElements().IsInButtonScope(ElementName::HTML_p)) {
            processFakeStartTag(TagName::p);
            processEndTag(token);
            return;
        }
        tree.GenerateImpliedEndTagsExcept(ElementName::HTML_p);
        tree.OpenElements().PopUntilPopped(ElementName::HTML_p);
        return;
    case TagName::li:
        if (!tree.OpenElements().IsInListItemScope(ElementName::HTML_li)) return;
        tree.GenerateImpliedEndTagsExcept(ElementName::HTML_li);
        tree.OpenElements().PopUntilPopped(ElementName::HTML_li);
        return;
    case TagName::dd:
    case TagName::dt:
        if (!tree.OpenElements().IsInScope(HtmlElementFor(token))) return;
        tree.GenerateImpliedEndTagsExcept(HtmlElementFor(token));
        tree.OpenElements().PopUntilPopped(HtmlElementFor(token));
        return;
    case TagName::h1:
    case TagName::h2:
    case TagName::h3:
    case TagName::h4:
    case TagName::h5:
    case TagName::h6:
        if (!tree.OpenElements().HasNumberedHeaderInScope()) return;
        tree.GenerateImpliedEndTags();
        tree.OpenElements().PopUntilNumberedHeaderPopped();
        return;
    case TagName::a:
    case TagName::b:
    case TagName::big:
    case TagName::code:
    case TagName::em:
    case TagName::font:
    case TagName::i:
    case TagName::nobr:
    case TagName::s:
    case TagName::small_:
    case TagName::strike:
    case TagName::strong:
    case TagName::tt:
    case TagName::u:
        callTheAdoptionAgency(token);
        return;
    case TagName::applet:
    case TagName::marquee:
    case TagName::object:
        if (!tree.OpenElements().IsInScope(HtmlElementFor(token))) return;
        popUntilNamedElementPopped(HtmlElementFor(token));
        tree.ActiveFormattingElements().ClearToLastMarker();
        return;
    case TagName::br:
        processFakeStartTag(TagName::br);
        return;
    case TagName::template_:
        endTemplate();
        return;
    default:
        processAnyOtherEndTagInBody(token);
        return;
    }
}

bool TreeBuilder::processCaptionEndTagInCaption() {
    if (!tree.OpenElements().IsInTableScope(ElementName::HTML_caption)) return false;
    popUntilNamedElementPopped(ElementName::HTML_caption);
    tree.ActiveFormattingElements().ClearToLastMarker();
    insertionMode = InsertionMode::InTable;
    return true;
}

bool TreeBuilder::processTrEndTagInRow() {
    if (!tree.OpenElements().IsInTableScope(ElementName::HTML_tr)) return false;
    tree.OpenElements().PopUntilTableRowScopeMarker();
    tree.OpenElements().Pop();
    insertionMode = InsertionMode::InTableBody;
    return true;
}

bool TreeBuilder::processTableEndTagInTable() {
    if (!tree.OpenElements().IsInTableScope(ElementName::HTML_table)) return false;
    tree.OpenElements().PopUntilPopped(ElementName::HTML_table);
    resetInsertionModeAppropriately();
    return true;
}

void TreeBuilder::processEndTagInTable(Token& token) {
    switch (token.Tag()) {
    case TagName::table:
        processTableEndTagInTable();
        return;
    case TagName::body:
    case TagName::caption:
    case TagName::col:
    case TagName::colgroup:
    case TagName::html:
    case TagName::tbody:
    case TagName::tfoot:
    case TagName::thead:
    case TagName::th:
    case TagName::td:
    case TagName::tr:
        return;
    default: {
        const ConstructionSite::FosterParentScope fosterParentScope(tree);
        processEndTagInBody(token);
        return;
    }
    }
}

void TreeBuilder::processEndTagInSelect(Token& token) {
    switch (token.Tag()) {
    case TagName::optgroup: {
        const StackItem* parent = tree.OpenElements().OneBelowTop();
        if (tree.CurrentElementName() == ElementName::HTML_option && parent && parent->GetElementName() == ElementName::HTML_optgroup)
            processFakeEndTag(TagName::option);
        if (tree.CurrentElementName() == ElementName::HTML_optgroup) tree.OpenElements().Pop();
        return;
    }
    case TagName::option:
        if (tree.CurrentElementName() == ElementName::HTML_option) tree.OpenElements().Pop();
        return;
    case TagName::select:
        if (!tree.OpenElements().IsInSelectScope(ElementName::HTML_select)) return;
        tree.OpenElements().PopUntilPopped(ElementName::HTML_select);
        resetInsertionModeAppropriately();
        return;
    case TagName::template_:
        endTemplate();
        return;
    default:
        return;
    }
}

void TreeBuilder::processEndTag(Token& token) {
    const auto closesHead = [&] {
        return token.Tag() == TagName::body || token.Tag() == TagName::html || token.Tag() == TagName::br;
    };
    switch (insertionMode) {
    case InsertionMode::Initial:
        leaveInitial();
        [[fallthrough]];
    case InsertionMode::BeforeHtml:
        if (token.Tag() != TagName::head && !closesHead()) return;
        leaveBeforeHtml();
        [[fallthrough]];
    case InsertionMode::BeforeHead:
        if (token.Tag() != TagName::head && !closesHead()) return;
        leaveBeforeHead();
        [[fallthrough]];
    case InsertionMode::InHead:
        if (token.Tag() == TagName::template_) {
            endTemplate();
            return;
        }
        if (token.Tag() == TagName::head) {
            tree.OpenElements().Pop();
            insertionMode = InsertionMode::AfterHead;
            return;
        }
        if (!closesHead()) return;
        leaveInHead();
        [[fallthrough]];
    case InsertionMode::AfterHead:
        if (!closesHead()) return;
        leaveAfterHead();
        [[fallthrough]];
    case InsertionMode::InBody:
        processEndTagInBody(token);
        return;
    case InsertionMode::InTable:
        processEndTagInTable(token);
        return;
    case InsertionMode::InCaption:
        switch (token.Tag()) {
        case TagName::caption:
            processCaptionEndTagInCaption();
            return;
        case TagName::table:
            if (processCaptionEndTagInCaption()) processEndTag(token);
            return;
        case TagName::body:
        case TagName::col:
        case TagName::colgroup:
        case TagName::html:
        case TagName::tbody:
        case TagName::thead:
        case TagName::tfoot:
        case TagName::th:
        case TagName::td:
        case TagName::tr:
            return;
        default:
            processEndTagInBody(token);
            return;
        }
    case InsertionMode::InColumnGroup:
        switch (token.Tag()) {
        case TagName::colgroup:
            processColgroupEndTagInColumnGroup();
            return;
        case TagName::col:
            return;
        case TagName::template_:
            endTemplate();
            return;
        default:
            if (processColgroupEndTagInColumnGroup()) processEndTag(token);
            return;
        }
    case InsertionMode::InRow:
        processEndTagInRow(token);
        return;
    case InsertionMode::InCell:
        processEndTagInCell(token);
        return;
    case InsertionMode::InTableBody:
        processEndTagInTableBody(token);
        return;
    case InsertionMode::AfterBody:
        if (token.Tag() == TagName::html) {
            insertionMode = InsertionMode::AfterAfterBody;
            return;
        }
        [[fallthrough]];
    case InsertionMode::AfterAfterBody:
        insertionMode = InsertionMode::InBody;
        processEndTag(token);
        return;
    case InsertionMode::InHeadNoscript:
        if (token.Tag() == TagName::noscript) {
            tree.OpenElements().Pop();
            insertionMode = InsertionMode::InHead;
            return;
        }
        if (token.Tag() != TagName::br) return;
        leaveInHeadNoscript();
        processToken(token);
        return;
    case InsertionMode::Text:
        if (token.Tag() == TagName::script) PrepareScript(tree.CurrentItem().Element());
        tree.OpenElements().Pop();
        insertionMode = originalInsertionMode;
        return;
    case InsertionMode::InFrameset:
        if (token.Tag() != TagName::frameset || tree.OpenElements().HasOnlyOneElement() || tree.OpenElements().HasTemplate()) return;
        tree.OpenElements().Pop();
        if (tree.CurrentElementName() != ElementName::HTML_frameset) insertionMode = InsertionMode::AfterFrameset;
        return;
    case InsertionMode::AfterFrameset:
        if (token.Tag() == TagName::html) insertionMode = InsertionMode::AfterAfterFrameset;
        return;
    case InsertionMode::AfterAfterFrameset:
        return;
    case InsertionMode::InSelectInTable:
        switch (token.Tag()) {
        case TagName::caption:
        case TagName::table:
        case TagName::tbody:
        case TagName::thead:
        case TagName::tfoot:
        case TagName::tr:
        case TagName::th:
        case TagName::td:
            if (!tree.OpenElements().IsInTableScope(HtmlElementFor(token))) return;
            processFakeEndTag(TagName::select);
            processEndTag(token);
            return;
        default:
            processEndTagInSelect(token);
            return;
        }
    case InsertionMode::InSelect:
        processEndTagInSelect(token);
        return;
    case InsertionMode::InTableText:
        leaveInTableText();
        processEndTag(token);
        return;
    case InsertionMode::TemplateContents:
        if (token.Tag() == TagName::template_) endTemplate();
        return;
    }
}

void TreeBuilder::processComment(Token& token) {
    switch (insertionMode) {
    case InsertionMode::Initial:
    case InsertionMode::BeforeHtml:
    case InsertionMode::AfterAfterBody:
    case InsertionMode::AfterAfterFrameset:
        tree.InsertCommentOnDocument(token);
        return;
    case InsertionMode::AfterBody:
        tree.InsertCommentOnHtmlElement(token);
        return;
    case InsertionMode::InTableText:
        leaveInTableText();
        processComment(token);
        return;
    default:
        tree.InsertComment(token);
        return;
    }
}

std::u16string_view TreeBuilder::insertLeadingWhitespace(std::u16string_view text) {
    const std::u16string_view rest = WithoutLeadingWhitespace(text);
    if (rest.size() != text.size()) tree.InsertText(text.substr(0, text.size() - rest.size()));
    return rest;
}

void TreeBuilder::processCharacters(std::u16string_view text) {
    if (std::exchange(shouldSkipLeadingNewline, false) && text.starts_with(u'\n')) text.remove_prefix(1);
    if (text.empty()) return;
    switch (insertionMode) {
    case InsertionMode::Initial:
        text = WithoutLeadingWhitespace(text);
        if (text.empty()) return;
        leaveInitial();
        [[fallthrough]];
    case InsertionMode::BeforeHtml:
        text = WithoutLeadingWhitespace(text);
        if (text.empty()) return;
        leaveBeforeHtml();
        [[fallthrough]];
    case InsertionMode::BeforeHead:
        text = WithoutLeadingWhitespace(text);
        if (text.empty()) return;
        leaveBeforeHead();
        [[fallthrough]];
    case InsertionMode::InHead:
        text = insertLeadingWhitespace(text);
        if (text.empty()) return;
        leaveInHead();
        [[fallthrough]];
    case InsertionMode::AfterHead:
        text = insertLeadingWhitespace(text);
        if (text.empty()) return;
        leaveAfterHead();
        [[fallthrough]];
    case InsertionMode::InBody:
    case InsertionMode::InCaption:
    case InsertionMode::InCell:
    case InsertionMode::TemplateContents:
        processCharactersInBody(text);
        return;
    case InsertionMode::InTable:
    case InsertionMode::InTableBody:
    case InsertionMode::InRow:
        switch (tree.CurrentElementName()) {
        case ElementName::HTML_table:
        case ElementName::HTML_tbody:
        case ElementName::HTML_tfoot:
        case ElementName::HTML_thead:
        case ElementName::HTML_tr:
            originalInsertionMode = insertionMode;
            insertionMode = InsertionMode::InTableText;
            pendingTableCharacters += text;
            return;
        default: {
            const ConstructionSite::FosterParentScope fosterParentScope(tree);
            processCharactersInBody(text);
            return;
        }
        }
    case InsertionMode::InTableText:
        pendingTableCharacters += text;
        return;
    case InsertionMode::InColumnGroup:
        while (!text.empty()) {
            text = insertLeadingWhitespace(text);
            if (text.empty()) return;
            if (processColgroupEndTagInColumnGroup()) {
                processCharacters(text);
                return;
            }
            text.remove_prefix(std::find_if(text.begin(), text.end(), IsWhitespace) - text.begin());
        }
        return;
    case InsertionMode::AfterBody:
    case InsertionMode::AfterAfterBody:
        insertionMode = InsertionMode::InBody;
        processCharactersInBody(text);
        return;
    case InsertionMode::InHeadNoscript:
        text = insertLeadingWhitespace(text);
        if (text.empty()) return;
        leaveInHeadNoscript();
        processCharacters(text);
        return;
    case InsertionMode::InFrameset:
    case InsertionMode::AfterFrameset:
        if (const std::u16string whitespace = WhitespaceOf(text); !whitespace.empty()) tree.InsertText(whitespace);
        return;
    case InsertionMode::AfterAfterFrameset:
        if (const std::u16string whitespace = WhitespaceOf(text); !whitespace.empty()) {
            tree.ReconstructActiveFormattingElements();
            tree.InsertText(whitespace);
        }
        return;
    case InsertionMode::Text:
    case InsertionMode::InSelect:
    case InsertionMode::InSelectInTable:
        tree.InsertText(text);
        return;
    }
}

void TreeBuilder::processCharactersInBody(std::u16string_view text) {
    tree.ReconstructActiveFormattingElements();
    tree.InsertText(text);
    if (!std::all_of(text.begin(), text.end(), IsWhitespaceOrReplacement)) isFramesetAllowed = false;
}

void TreeBuilder::processEndOfFile() {
    while (processEndOfFileInCurrentMode()) {}
}

bool TreeBuilder::processEndOfFileInCurrentMode() {
    switch (insertionMode) {
    case InsertionMode::Initial:
        leaveInitial();
        [[fallthrough]];
    case InsertionMode::BeforeHtml:
        leaveBeforeHtml();
        [[fallthrough]];
    case InsertionMode::BeforeHead:
        leaveBeforeHead();
        [[fallthrough]];
    case InsertionMode::InHead:
        leaveInHead();
        [[fallthrough]];
    case InsertionMode::AfterHead:
        leaveAfterHead();
        [[fallthrough]];
    case InsertionMode::InBody:
    case InsertionMode::InCell:
    case InsertionMode::InCaption:
    case InsertionMode::InRow:
    case InsertionMode::InFrameset:
    case InsertionMode::InTable:
    case InsertionMode::InTableBody:
    case InsertionMode::InSelectInTable:
    case InsertionMode::InSelect:
    case InsertionMode::TemplateContents:
        if (!templateInsertionModes.empty() && endTemplate()) return true;
        break;
    case InsertionMode::InColumnGroup:
        if (tree.OpenElements().HasOnlyOneElement()) return false;
        processColgroupEndTagInColumnGroup();
        if (!templateInsertionModes.empty() && endTemplate()) return true;
        break;
    case InsertionMode::InHeadNoscript:
        leaveInHeadNoscript();
        return true;
    case InsertionMode::InTableText:
        leaveInTableText();
        return true;
    case InsertionMode::Text:
        tree.OpenElements().Pop();
        insertionMode = originalInsertionMode;
        return true;
    case InsertionMode::AfterBody:
    case InsertionMode::AfterAfterBody:
    case InsertionMode::AfterFrameset:
    case InsertionMode::AfterAfterFrameset:
        break;
    }
    tree.OpenElements().PopAll();
    return false;
}

void TreeBuilder::leaveInitial() {
    tree.SetDefaultCompatibilityMode();
    insertionMode = InsertionMode::BeforeHtml;
}

void TreeBuilder::leaveBeforeHtml() {
    tree.InsertHtmlElementBeforeHtml(Token(TokenType::StartTag, TagName::html));
    insertionMode = InsertionMode::BeforeHead;
}

void TreeBuilder::leaveAfterHead() {
    processFakeStartTag(TagName::body);
    isFramesetAllowed = true;
}

void TreeBuilder::leaveInTableText() {
    const std::u16string characters = std::exchange(pendingTableCharacters, {});
    if (std::all_of(characters.begin(), characters.end(), IsWhitespace)) {
        tree.InsertText(characters);
    } else {
        const ConstructionSite::FosterParentScope fosterParentScope(tree);
        tree.ReconstructActiveFormattingElements();
        tree.InsertText(characters);
        isFramesetAllowed = false;
    }
    insertionMode = originalInsertionMode;
}

bool TreeBuilder::processStartTagInHead(Token& token) {
    switch (token.Tag()) {
    case TagName::html:
        processHtmlStartTagInBody(token);
        return true;
    case TagName::base:
    case TagName::basefont:
    case TagName::bgsound:
    case TagName::command:
    case TagName::link:
    case TagName::meta:
        tree.InsertSelfClosingElement(token);
        return true;
    case TagName::title:
        startRcdata(token);
        return true;
    case TagName::noscript:
        if (isScriptingEnabled) {
            startRawText(token);
            return true;
        }
        tree.InsertElement(std::move(token));
        insertionMode = InsertionMode::InHeadNoscript;
        return true;
    case TagName::noframes:
    case TagName::style:
        startRawText(token);
        return true;
    case TagName::script:
        startScript(token);
        return true;
    case TagName::template_:
        startTemplate(token);
        return true;
    case TagName::head:
        return true;
    default:
        return false;
    }
}

void TreeBuilder::enterTextMode() {
    originalInsertionMode = insertionMode;
    insertionMode = InsertionMode::Text;
}

void TreeBuilder::startRcdata(Token& token) {
    tree.InsertElement(std::move(token));
    tokenizer.SetRcdataState();
    enterTextMode();
}

void TreeBuilder::startRawText(Token& token) {
    tree.InsertElement(std::move(token));
    tokenizer.SetRawtextState();
    enterTextMode();
}

void TreeBuilder::startScript(Token& token) {
    tree.InsertElement(std::move(token));
    tokenizer.SetScriptDataState();
    enterTextMode();
}

bool TreeBuilder::shouldProcessInForeignContent(const Token& token) {
    if (tree.OpenElements().IsEmpty()) return false;
    const StackItem& current = tree.CurrentItem();
    if (current.IsInHtmlNamespace() || token.Type() == TokenType::EndOfFile) return false;
    const bool isStartTag = token.Type() == TokenType::StartTag;
    const bool isCharacter = token.Type() == TokenType::Character;
    if (current.IsMathMlTextIntegrationPoint()) {
        if (isCharacter || (isStartTag && token.Tag() != TagName::mglyph && token.Tag() != TagName::malignmark)) return false;
    }
    if (current.GetElementName() == ElementName::MathML_annotation_xml && isStartTag && token.Tag() == TagName::svg) return false;
    return !current.IsHtmlIntegrationPoint() || (!isStartTag && !isCharacter);
}

void TreeBuilder::processInForeignContent(Token& token) {
    switch (token.Type()) {
    case TokenType::StartTag: {
        switch (token.Tag()) {
        case TagName::font:
            if (!token.FindAttribute(NodeName::colorAttr) && !token.FindAttribute(NodeName::faceAttr) && !token.FindAttribute(NodeName::sizeAttr)) break;
            [[fallthrough]];
        case TagName::b:
        case TagName::big:
        case TagName::blockquote:
        case TagName::body:
        case TagName::br:
        case TagName::center:
        case TagName::code:
        case TagName::dd:
        case TagName::div:
        case TagName::dl:
        case TagName::dt:
        case TagName::em:
        case TagName::embed:
        case TagName::h1:
        case TagName::h2:
        case TagName::h3:
        case TagName::h4:
        case TagName::h5:
        case TagName::h6:
        case TagName::head:
        case TagName::hr:
        case TagName::i:
        case TagName::img:
        case TagName::li:
        case TagName::listing:
        case TagName::menu:
        case TagName::meta:
        case TagName::nobr:
        case TagName::ol:
        case TagName::p:
        case TagName::pre:
        case TagName::ruby:
        case TagName::s:
        case TagName::small_:
        case TagName::span:
        case TagName::strong:
        case TagName::strike:
        case TagName::sub:
        case TagName::sup:
        case TagName::table:
        case TagName::tt:
        case TagName::u:
        case TagName::ul:
        case TagName::var:
            tree.OpenElements().PopUntilForeignContentScopeMarker();
            processStartTag(token);
            return;
        default:
            break;
        }
        const Namespace currentNamespace = tree.CurrentItem().NodeNamespace();
        if (currentNamespace == Namespace::MathML) AdjustAttributes(token, ForeignNames().mathMl);
        if (currentNamespace == Namespace::SVG) {
            token.SetTag(Markup::AdjustSvgTagName(token.Tag()));
            AdjustAttributes(token, ForeignNames().svg);
        }
        AdjustAttributes(token, ForeignNames().qualified);
        tree.InsertForeignElement(std::move(token), currentNamespace);
        return;
    }
    case TokenType::EndTag:
        processForeignEndTag(token);
        return;
    case TokenType::Comment:
        tree.InsertComment(token);
        return;
    case TokenType::Character: {
        const std::u16string& characters = token.Characters();
        tree.InsertText(characters);
        if (!std::all_of(characters.begin(), characters.end(), IsWhitespaceOrReplacement)) isFramesetAllowed = false;
        return;
    }
    case TokenType::Doctype:
        return;
    case TokenType::Uninitialized:
    case TokenType::EndOfFile:
        return;
    }
}

void TreeBuilder::processForeignEndTag(Token& token) {
    if (tree.CurrentItem().NodeNamespace() == Namespace::SVG) token.SetTag(Markup::AdjustSvgTagName(token.Tag()));
    if (token.Tag() == TagName::script && tree.CurrentElementName() == ElementName::SVG_script) {
        PrepareScript(tree.CurrentItem().Element());
        tree.OpenElements().Pop();
        return;
    }
    for (const StackItem& item : tree.OpenElements()) {
        if (item.IsInHtmlNamespace()) break;
        if (item.HasLocalName(token.Name())) {
            const Dom::Ref<Dom::Element> element(&item.Element());
            tree.OpenElements().PopUntilPopped(*element);
            return;
        }
    }
    processEndTag(token);
}

}
