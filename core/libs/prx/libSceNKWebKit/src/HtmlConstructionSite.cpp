/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2011-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLConstructionSite.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlConstructionSite.hpp"

#include "prx/libSceNKWebKit/include/GraphemeClusterExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>

namespace NKWebKit::Html {

namespace {

constexpr std::size_t MaximumTreeDepth = 512;
constexpr std::size_t TextLengthLimit = 1 << 16;

constexpr std::string_view QuirksPublicIdPrefixes[] = {
    "+//silmaril//dtd html pro v0r11 19970101//",
    "-//advasoft ltd//dtd html 3.0 aswedit + extensions//",
    "-//as//dtd html 3.0 aswedit + extensions//",
    "-//ietf//dtd html 2.0 level 1//",
    "-//ietf//dtd html 2.0 level 2//",
    "-//ietf//dtd html 2.0 strict level 1//",
    "-//ietf//dtd html 2.0 strict level 2//",
    "-//ietf//dtd html 2.0 strict//",
    "-//ietf//dtd html 2.0//",
    "-//ietf//dtd html 2.1e//",
    "-//ietf//dtd html 3.0//",
    "-//ietf//dtd html 3.2 final//",
    "-//ietf//dtd html 3.2//",
    "-//ietf//dtd html 3//",
    "-//ietf//dtd html level 0//",
    "-//ietf//dtd html level 1//",
    "-//ietf//dtd html level 2//",
    "-//ietf//dtd html level 3//",
    "-//ietf//dtd html strict level 0//",
    "-//ietf//dtd html strict level 1//",
    "-//ietf//dtd html strict level 2//",
    "-//ietf//dtd html strict level 3//",
    "-//ietf//dtd html strict//",
    "-//ietf//dtd html//",
    "-//metrius//dtd metrius presentational//",
    "-//microsoft//dtd internet explorer 2.0 html strict//",
    "-//microsoft//dtd internet explorer 2.0 html//",
    "-//microsoft//dtd internet explorer 2.0 tables//",
    "-//microsoft//dtd internet explorer 3.0 html strict//",
    "-//microsoft//dtd internet explorer 3.0 html//",
    "-//microsoft//dtd internet explorer 3.0 tables//",
    "-//netscape comm. corp.//dtd html//",
    "-//netscape comm. corp.//dtd strict html//",
    "-//o'reilly and associates//dtd html 2.0//",
    "-//o'reilly and associates//dtd html extended 1.0//",
    "-//o'reilly and associates//dtd html extended relaxed 1.0//",
    "-//softquad software//dtd hotmetal pro 6.0::19990601::extensions to html 4.0//",
    "-//softquad//dtd hotmetal pro 4.0::19971010::extensions to html 4.0//",
    "-//spyglass//dtd html 2.0 extended//",
    "-//sq//dtd html 2.0 hotmetal + extensions//",
    "-//sun microsystems corp.//dtd hotjava html//",
    "-//sun microsystems corp.//dtd hotjava strict html//",
    "-//w3c//dtd html 3 1995-03-24//",
    "-//w3c//dtd html 3.2 draft//",
    "-//w3c//dtd html 3.2 final//",
    "-//w3c//dtd html 3.2//",
    "-//w3c//dtd html 3.2s draft//",
    "-//w3c//dtd html 4.0 frameset//",
    "-//w3c//dtd html 4.0 transitional//",
    "-//w3c//dtd html experimental 19960712//",
    "-//w3c//dtd html experimental 970421//",
    "-//w3c//dtd w3 html//",
    "-//w3o//dtd w3 html 3.0//",
    "-//webtechs//dtd mozilla html 2.0//",
    "-//webtechs//dtd mozilla html//",
};

bool HasImpliedEndTag(const StackItem& item) {
    switch (item.GetElementName()) {
    case ElementName::HTML_dd:
    case ElementName::HTML_dt:
    case ElementName::HTML_li:
    case ElementName::HTML_option:
    case ElementName::HTML_optgroup:
    case ElementName::HTML_p:
    case ElementName::HTML_rb:
    case ElementName::HTML_rp:
    case ElementName::HTML_rt:
    case ElementName::HTML_rtc:
        return true;
    default:
        return false;
    }
}

bool UsesTextLengthLimit(const Dom::ContainerNode& node) {
    return !Dom::HasElementName(node, ElementName::HTML_script)
        && !Dom::HasElementName(node, ElementName::HTML_style)
        && !Dom::HasElementName(node, ElementName::SVG_script);
}

bool CausesFosterParenting(const StackItem& item) {
    switch (item.GetElementName()) {
    case ElementName::HTML_table:
    case ElementName::HTML_tbody:
    case ElementName::HTML_tfoot:
    case ElementName::HTML_thead:
    case ElementName::HTML_tr:
        return true;
    default:
        return false;
    }
}

bool IsInclusiveAncestor(const Dom::Node& ancestor, const Dom::Node* node) {
    while (node && node != &ancestor) node = node->parentNode;
    return node != nullptr;
}

WtfAbi::StringView ViewOf(const std::u16string& text) {
    return {text.data(), static_cast<unsigned>(text.size()), false};
}

void SetAttributes(Dom::Element& element, const Token& token) {
    Dom::ParserSetAttributes(element, token.Attributes());
    element.hasDuplicateAttribute = token.HasDuplicateAttribute();
}

unsigned FirstGraphemeClusterLength(std::u16string_view characters) {
    return _ZN3WTF30numCodeUnitsInGraphemeClustersENS_10StringViewEj({characters.data(), static_cast<unsigned>(characters.size()), false}, 1);
}

bool IsLeadSurrogate(char16_t unit) {
    return (unit & 0xfc00) == 0xd800;
}

bool IsTrailSurrogate(char16_t unit) {
    return (unit & 0xfc00) == 0xdc00;
}

bool IsBreakInAnyContext(std::u16string_view characters, std::size_t index) {
    const std::u16string_view neighbors = characters.substr(index - 2, 3);
    if (std::any_of(neighbors.begin(), neighbors.end(), [](char16_t unit) { return IsLeadSurrogate(unit) || IsTrailSurrogate(unit); })) return false;
    return FirstGraphemeClusterLength(neighbors.substr(0, 2)) == 1 && FirstGraphemeClusterLength(neighbors.substr(1)) == 1;
}

std::size_t FindBreakIndex(std::u16string_view characters, bool isLatin1, std::size_t position, std::size_t proposedIndex) {
    if (proposedIndex == characters.size() || proposedIndex == position) return proposedIndex;
    if (isLatin1) return characters[proposedIndex - 1] == u'\r' && characters[proposedIndex] == u'\n' ? proposedIndex - 1 : proposedIndex;
    std::size_t lastIndex = proposedIndex;
    if (IsLeadSurrogate(characters[proposedIndex - 1]) && IsTrailSurrogate(characters[proposedIndex])) {
        if (proposedIndex - 1 == position) return characters.size();
        lastIndex = proposedIndex - 2;
    }
    std::size_t breakIndex = lastIndex;
    while (breakIndex >= position + 2 && !IsBreakInAnyContext(characters, breakIndex)) --breakIndex;
    if (breakIndex < position + 2) breakIndex = position;
    while (breakIndex < lastIndex) {
        const unsigned length = FirstGraphemeClusterLength(characters.substr(breakIndex, proposedIndex - breakIndex + 2));
        if (breakIndex + length > lastIndex) break;
        breakIndex += length;
    }
    return breakIndex;
}

}

ConstructionSite::ConstructionSite(Dom::Document& document) : document(document) {}

void ConstructionSite::insert(Task& task) {
    if (Dom::HasElementName(*task.parent, ElementName::HTML_template_)) {
        task.parent = Dom::Ref<Dom::ContainerNode>(&Dom::TemplateContent(static_cast<Dom::HTMLTemplateElement&>(*task.parent)));
        task.nextChild = nullptr;
    }
    if (task.nextChild) Dom::ParserInsertBefore(*task.parent, *task.child, *task.nextChild);
    else Dom::ParserAppendChild(*task.parent, *task.child);
}

void ConstructionSite::tellPlaced(Dom::Node& node) {
    Dom::Element* element = Dom::As<Dom::Element>(&node);
    if (!element) return;
    if (const auto& didPlaceElement = Dom::ParserEnvironmentOf(document).didPlaceElement) didPlaceElement(*element);
}

void ConstructionSite::executeTask(Task& task) {
    const auto detachChild = [&] {
        if (Dom::ContainerNode* parent = task.child->parentNode) Dom::ParserRemoveChild(*parent, *task.child);
        return !IsInclusiveAncestor(*task.child, task.parent.Get());
    };
    switch (task.operation) {
    case Task::Operation::Insert:
        insert(task);
        if (Dom::Element* element = Dom::As<Dom::Element>(task.child.Get())) {
            Dom::BeginParsingChildren(*element);
            if (task.isSelfClosing) Dom::FinishParsingChildren(*element);
            tellPlaced(*element);
        }
        return;
    case Task::Operation::InsertAlreadyParsedChild:
        if (detachChild() && (!task.nextChild || task.nextChild->parentNode == task.parent.Get())) insert(task);
        tellPlaced(*task.child);
        return;
    case Task::Operation::Reparent:
        if (detachChild()) Dom::ParserAppendChild(*task.parent, *task.child);
        tellPlaced(*task.child);
        return;
    case Task::Operation::TakeAllChildrenAndReparent: {
        auto& furthestBlock = static_cast<Dom::ContainerNode&>(*task.child);
        Dom::TakeAllChildrenFrom(*task.parent, furthestBlock);
        if (task.parent->parentNode) throw std::logic_error("new formatting element already has a parent");
        Dom::ParserAppendChild(furthestBlock, *task.parent);
        tellPlaced(*task.parent);
        return;
    }
    }
}

void ConstructionSite::ExecuteQueuedTasks() {
    std::vector<Task> queue = std::exchange(taskQueue, {});
    for (Task& task : queue) executeTask(task);
}

void ConstructionSite::attachLater(Dom::ContainerNode& parent, Dom::Ref<Dom::Node> child, bool isSelfClosing) {
    Task task{Task::Operation::Insert, Dom::Ref<Dom::ContainerNode>(&parent), nullptr, std::move(child), isSelfClosing};
    if (shouldFosterParent()) {
        task.isSelfClosing = false;
        findFosterSite(task);
    } else if (openElements.Depth() > MaximumTreeDepth && parent.parentNode) {
        task.parent = Dom::Ref<Dom::ContainerNode>(parent.parentNode);
    }
    taskQueue.push_back(std::move(task));
}

void ConstructionSite::attachToCurrentNode(Dom::Ref<Dom::Node> child, bool isSelfClosing) {
    attachLater(CurrentItem().Element(), std::move(child), isSelfClosing);
}

void ConstructionSite::SetDefaultCompatibilityMode() {
    Dom::SetCompatibilityMode(document, Dom::CompatibilityMode::Quirks);
}

void ConstructionSite::setCompatibilityModeFromDoctype(const Token& token) {
    const WtfAbi::StringView publicId = ViewOf(token.Doctype().publicIdentifier);
    const WtfAbi::StringView systemId = ViewOf(token.Doctype().systemIdentifier);
    const bool isNamedHtml = WtfAbi::EqualsLiteral(token.Name().impl, "html");
    if (isNamedHtml && !publicId.length && !systemId.length) {
        Dom::SetCompatibilityMode(document, Dom::CompatibilityMode::NoQuirks);
        return;
    }
    const auto hasPrefix = [&](std::string_view prefix) { return WtfAbi::StartsWithLettersIgnoringASCIICase(publicId, prefix); };
    const bool isHtml401 = hasPrefix("-//w3c//dtd html 4.01 frameset//") || hasPrefix("-//w3c//dtd html 4.01 transitional//");
    const bool isXhtml1 = hasPrefix("-//w3c//dtd xhtml 1.0 frameset//") || hasPrefix("-//w3c//dtd xhtml 1.0 transitional//");
    const bool isQuirky = !isNamedHtml
        || std::any_of(std::begin(QuirksPublicIdPrefixes), std::end(QuirksPublicIdPrefixes), hasPrefix)
        || WtfAbi::EqualLettersIgnoringASCIICase(publicId, "-//w3o//dtd w3 html strict 3.0//en//")
        || WtfAbi::EqualLettersIgnoringASCIICase(publicId, "-/w3c/dtd html 4.0 transitional/en")
        || WtfAbi::EqualLettersIgnoringASCIICase(publicId, "html")
        || WtfAbi::EqualLettersIgnoringASCIICase(systemId, "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd")
        || (!systemId.length && isHtml401);
    if (isQuirky) Dom::SetCompatibilityMode(document, Dom::CompatibilityMode::Quirks);
    else if (isXhtml1 || isHtml401) Dom::SetCompatibilityMode(document, Dom::CompatibilityMode::LimitedQuirks);
    else Dom::SetCompatibilityMode(document, Dom::CompatibilityMode::NoQuirks);
}

void ConstructionSite::InsertDoctype(const Token& token) {
    const DoctypeData& doctype = token.Doctype();
    attachLater(document, Dom::CreateDocumentType(document, token.Name(), WtfAbi::MakeString(doctype.publicIdentifier), WtfAbi::MakeString(doctype.systemIdentifier)));
    if (doctype.forceQuirks) SetDefaultCompatibilityMode();
    else setCompatibilityModeFromDoctype(token);
}

void ConstructionSite::InsertComment(const Token& token) {
    attachToCurrentNode(Dom::CreateComment(ownerDocumentForCurrentNode(), WtfAbi::MakeString(token.Characters())));
}

void ConstructionSite::InsertCommentOnDocument(const Token& token) {
    attachLater(document, Dom::CreateComment(document, WtfAbi::MakeString(token.Characters())));
}

void ConstructionSite::InsertCommentOnHtmlElement(const Token& token) {
    Dom::Element& parent = openElements.HtmlElement();
    attachLater(parent, Dom::CreateComment(Dom::DocumentOf(parent), WtfAbi::MakeString(token.Characters())));
}

void ConstructionSite::InsertHtmlElementBeforeHtml(Token token) {
    Dom::Ref<Dom::Element> element = Dom::CreateElement(document, Markup::NameForNode(ElementName::HTML_html));
    SetAttributes(*element, token);
    attachLater(document, element);
    openElements.Push(StackItem(element, std::move(token.Attributes())));
    ExecuteQueuedTasks();
}

void ConstructionSite::MergeHtmlAttributes(const Token& token) {
    if (Dom::MergeAttributes(openElements.HtmlElement(), token.Attributes())) tellPlaced(openElements.HtmlElement());
}

void ConstructionSite::MergeBodyAttributes(const Token& token) {
    if (Dom::MergeAttributes(openElements.BodyElement(), token.Attributes())) tellPlaced(openElements.BodyElement());
}

void ConstructionSite::InsertHead(Token token) {
    InsertElement(std::move(token));
    head = CurrentItem();
}

void ConstructionSite::InsertBody(Token token) {
    Dom::Ref<Dom::Element> element = createElement(token, Namespace::HTML);
    attachToCurrentNode(element);
    openElements.PushBody(StackItem(std::move(element), std::move(token.Attributes())));
}

void ConstructionSite::InsertForm(Token token) {
    const bool isInTemplate = openElements.HasTemplate();
    InsertElement(std::move(token));
    if (!isInTemplate) form = Dom::Ref<Dom::Element>(&CurrentItem().Element());
}

void ConstructionSite::InsertElement(Token token) {
    Dom::Ref<Dom::Element> element = createElement(token, Namespace::HTML);
    attachToCurrentNode(element);
    openElements.Push(StackItem(std::move(element), std::move(token.Attributes())));
}

void ConstructionSite::InsertSelfClosingElement(const Token& token) {
    attachToCurrentNode(createElement(token, Namespace::HTML), true);
}

void ConstructionSite::InsertFormattingElement(Token token) {
    InsertElement(std::move(token));
    activeFormattingElements.Append(CurrentItem());
}

void ConstructionSite::InsertForeignElement(Token token, Namespace nodeNamespace) {
    Dom::Ref<Dom::Element> element = createElement(token, nodeNamespace);
    attachToCurrentNode(element, token.IsSelfClosing());
    if (!token.IsSelfClosing()) openElements.Push(StackItem(std::move(element), std::move(token.Attributes())));
}

void ConstructionSite::InsertText(std::u16string_view characters) {
    Task task{Task::Operation::Insert, Dom::Ref<Dom::ContainerNode>(&CurrentItem().Element()), nullptr, nullptr, false};
    if (shouldFosterParent()) findFosterSite(task);

    const std::size_t lengthLimit = UsesTextLengthLimit(*task.parent) ? TextLengthLimit : std::numeric_limits<unsigned>::max();
    Dom::Node* previousChild = task.nextChild ? task.nextChild->previous : task.parent->lastChild;

    const bool isLatin1 = std::all_of(characters.begin(), characters.end(), [](char16_t unit) { return unit <= 0xff; });
    std::size_t position = 0;
    if (previousChild && Dom::IsText(*previousChild)) {
        auto& previousText = static_cast<Dom::CharacterData&>(*previousChild);
        const std::size_t previousLength = previousText.data->length;
        const std::size_t room = previousLength > lengthLimit ? characters.size() : lengthLimit - previousLength;
        position = FindBreakIndex(characters, isLatin1, 0, std::min(characters.size(), room));
        if (position) Dom::ParserAppendData(previousText, WtfAbi::MakeString(characters.substr(0, position)));
    }
    while (position < characters.size()) {
        std::size_t breakIndex = FindBreakIndex(characters, isLatin1, position, std::min(position + lengthLimit, characters.size()));
        if (breakIndex == position) breakIndex = characters.size();
        task.child = Dom::CreateTextNode(Dom::DocumentOf(*task.parent), WtfAbi::MakeString(characters.substr(position, breakIndex - position)));
        position = breakIndex;
        executeTask(task);
    }
}

void ConstructionSite::Reparent(const StackItem& newParent, const StackItem& child) {
    taskQueue.push_back({Task::Operation::Reparent, Dom::Ref<Dom::ContainerNode>(&newParent.Element()), nullptr, Dom::Ref<Dom::Node>(&child.Element()), false});
}

void ConstructionSite::InsertAlreadyParsedChild(const StackItem& newParent, const StackItem& child) {
    Task task{Task::Operation::InsertAlreadyParsedChild, Dom::Ref<Dom::ContainerNode>(&newParent.Element()), nullptr, Dom::Ref<Dom::Node>(&child.Element()), false};
    if (CausesFosterParenting(newParent)) findFosterSite(task);
    taskQueue.push_back(std::move(task));
}

void ConstructionSite::TakeAllChildrenAndReparent(const StackItem& newParent, const StackItem& oldParent) {
    taskQueue.push_back({Task::Operation::TakeAllChildrenAndReparent, Dom::Ref<Dom::ContainerNode>(&newParent.Element()), nullptr, Dom::Ref<Dom::Node>(&oldParent.Element()), false});
}

Dom::Document& ConstructionSite::ownerDocumentForCurrentNode() {
    Dom::Element& current = CurrentItem().Element();
    if (!Dom::HasElementName(current, ElementName::HTML_template_)) return Dom::DocumentOf(current);
    return Dom::DocumentOf(Dom::TemplateContent(static_cast<Dom::HTMLTemplateElement&>(current)));
}

Dom::Ref<Dom::Element> ConstructionSite::createElement(const Token& token, Namespace nodeNamespace) {
    const ElementName elementName = Markup::ElementNameForTag(nodeNamespace, token.Tag());
    const Markup::Name name = elementName != ElementName::Unknown
        ? Markup::NameForNode(elementName)
        : Markup::Name(WtfAbi::String(), token.Name(), Markup::NamespaceURI(nodeNamespace));
    Dom::Ref<Dom::Element> element = Dom::CreateElement(ownerDocumentForCurrentNode(), name);
    Dom::SetParserForm(*element, form.Get());
    SetAttributes(*element, token);
    return element;
}

StackItem ConstructionSite::CreateElementFromSavedToken(const StackItem& item) {
    const Token token(TokenType::StartTag, Markup::TagNameForElement(item.GetElementName()), item.Attributes());
    return StackItem(createElement(token, Namespace::HTML), item.Attributes());
}

std::optional<std::size_t> ConstructionSite::indexOfFirstUnopenFormattingElement() {
    std::size_t index = activeFormattingElements.Size();
    while (index) {
        const StackItem& entry = activeFormattingElements.At(index - 1);
        if (entry.IsNull() || openElements.Contains(entry.Element())) break;
        --index;
    }
    return index < activeFormattingElements.Size() ? std::optional(index) : std::nullopt;
}

void ConstructionSite::ReconstructActiveFormattingElements() {
    const std::optional<std::size_t> firstUnopenIndex = indexOfFirstUnopenFormattingElement();
    if (!firstUnopenIndex) return;
    for (std::size_t index = *firstUnopenIndex; index < activeFormattingElements.Size(); ++index) {
        StackItem& entry = activeFormattingElements.At(index);
        StackItem reconstructed = CreateElementFromSavedToken(entry);
        attachToCurrentNode(Dom::Ref<Dom::Node>(&reconstructed.Element()));
        openElements.Push(reconstructed);
        entry = std::move(reconstructed);
    }
}

void ConstructionSite::GenerateImpliedEndTags() {
    while (HasImpliedEndTag(CurrentItem())) openElements.Pop();
}

void ConstructionSite::GenerateImpliedEndTagsExcept(ElementName elementName) {
    while (HasImpliedEndTag(CurrentItem()) && CurrentElementName() != elementName) openElements.Pop();
}

bool ConstructionSite::shouldFosterParent() {
    return redirectsToFosterParent && !openElements.IsEmpty() && CausesFosterParenting(CurrentItem());
}

void ConstructionSite::findFosterSite(Task& task) {
    const ElementStack::Record lastTemplate = openElements.Topmost(ElementName::HTML_template_);
    const ElementStack::Record lastTable = openElements.Topmost(ElementName::HTML_table);
    const bool hasTable = lastTable != openElements.end();
    task.nextChild = nullptr;
    if (lastTemplate != openElements.end() && (!hasTable || openElements.IsAbove(lastTemplate, lastTable))) {
        task.parent = Dom::Ref<Dom::ContainerNode>(&lastTemplate->Element());
    } else if (!hasTable) {
        task.parent = Dom::Ref<Dom::ContainerNode>(&openElements.HtmlElement());
    } else if (Dom::ContainerNode* parent = lastTable->Element().parentNode) {
        task.parent = Dom::Ref<Dom::ContainerNode>(parent);
        task.nextChild = Dom::Ref<Dom::Node>(&lastTable->Element());
    } else {
        task.parent = Dom::Ref<Dom::ContainerNode>(&std::next(lastTable)->Element());
    }
}

}
