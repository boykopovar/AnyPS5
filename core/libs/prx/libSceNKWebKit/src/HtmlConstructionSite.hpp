#pragma once

#include "prx/libSceNKWebKit/src/HtmlElementStack.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormattingElementList.hpp"
#include "prx/libSceNKWebKit/src/HtmlToken.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace NKWebKit::Html {

class ConstructionSite {
public:
    class FosterParentScope {
    public:
        explicit FosterParentScope(ConstructionSite& site) : site(site), previous(std::exchange(site.redirectsToFosterParent, true)) {}
        ~FosterParentScope() { site.redirectsToFosterParent = previous; }
        FosterParentScope(const FosterParentScope&) = delete;
        FosterParentScope& operator=(const FosterParentScope&) = delete;

    private:
        ConstructionSite& site;
        const bool previous;
    };

    explicit ConstructionSite(Dom::Document& document);

    ElementStack& OpenElements() { return openElements; }
    FormattingElementList& ActiveFormattingElements() { return activeFormattingElements; }
    StackItem& CurrentItem() { return openElements.Top(); }
    ElementName CurrentElementName() { return openElements.Top().GetElementName(); }
    StackItem& HeadItem() { return head; }
    Dom::Element* Form() const { return form.Get(); }
    Dom::Ref<Dom::Element> TakeForm() { return std::exchange(form, nullptr); }
    bool InQuirksMode() const { return Dom::InQuirksMode(document); }

    void ExecuteQueuedTasks();

    void SetDefaultCompatibilityMode();
    void InsertDoctype(const Token& token);
    void InsertComment(const Token& token);
    void InsertCommentOnDocument(const Token& token);
    void InsertCommentOnHtmlElement(const Token& token);
    void InsertHtmlElementBeforeHtml(Token token);
    void MergeHtmlAttributes(const Token& token);
    void MergeBodyAttributes(const Token& token);
    void InsertHead(Token token);
    void InsertBody(Token token);
    void InsertForm(Token token);
    void InsertElement(Token token);
    void InsertSelfClosingElement(const Token& token);
    void InsertFormattingElement(Token token);
    void InsertForeignElement(Token token, Namespace nodeNamespace);
    void InsertText(std::u16string_view characters);

    StackItem CreateElementFromSavedToken(const StackItem& item);
    void Reparent(const StackItem& newParent, const StackItem& child);
    void InsertAlreadyParsedChild(const StackItem& newParent, const StackItem& child);
    void TakeAllChildrenAndReparent(const StackItem& newParent, const StackItem& oldParent);

    void ReconstructActiveFormattingElements();
    void GenerateImpliedEndTags();
    void GenerateImpliedEndTagsExcept(ElementName elementName);

private:
    struct Task {
        enum class Operation : std::uint8_t { Insert, InsertAlreadyParsedChild, Reparent, TakeAllChildrenAndReparent };

        Operation operation;
        Dom::Ref<Dom::ContainerNode> parent;
        Dom::Ref<Dom::Node> nextChild;
        Dom::Ref<Dom::Node> child;
        bool isSelfClosing;
    };

    void attachLater(Dom::ContainerNode& parent, Dom::Ref<Dom::Node> child, bool isSelfClosing = false);
    void attachToCurrentNode(Dom::Ref<Dom::Node> child, bool isSelfClosing = false);
    void findFosterSite(Task& task);
    bool shouldFosterParent();
    Dom::Document& ownerDocumentForCurrentNode();
    Dom::Ref<Dom::Element> createElement(const Token& token, Namespace nodeNamespace);
    void setCompatibilityModeFromDoctype(const Token& token);
    std::optional<std::size_t> indexOfFirstUnopenFormattingElement();

    void executeTask(Task& task);
    void tellPlaced(Dom::Node& node);
    static void insert(Task& task);

    Dom::Document& document;
    StackItem head;
    Dom::Ref<Dom::Element> form;
    ElementStack openElements;
    FormattingElementList activeFormattingElements;
    std::vector<Task> taskQueue;
    bool redirectsToFosterParent{false};
};

}
