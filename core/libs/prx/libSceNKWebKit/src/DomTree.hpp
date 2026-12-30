#pragma once

#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"
#include "prx/libSceNKWebKit/src/MarkupNames.hpp"
#include "prx/libSceNKWebKit/src/NodeAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace NKWebKit::Dom {

using Markup::ElementName;
using Markup::Name;
using Markup::Namespace;
using Markup::NodeName;
using WebCoreAbi::Attr;
using WebCoreAbi::Attribute;
using WebCoreAbi::CharacterData;
using WebCoreAbi::CompatibilityMode;
using WebCoreAbi::ContainerNode;
using WebCoreAbi::Document;
using WebCoreAbi::DocumentType;
using WebCoreAbi::Element;
using WebCoreAbi::ElementData;
using WebCoreAbi::HTMLTemplateElement;
using WebCoreAbi::Node;
using WebCoreAbi::TemplateContentDocumentFragment;
using WebCoreAbi::TreeScope;
using WebCoreAbi::WeakNode;
using WtfAbi::String;
using WtfAbi::StringImpl;

enum class NodeType : std::uint16_t {
    Unknown = 0,
    Element = 1,
    Attribute = 2,
    Text = 3,
    Comment = 8,
    Document = 9,
    DocumentType = 10,
    DocumentFragment = 11
};

void Retain(Node& node);
void Release(Node& node);
void RequireDestructible(const Node& node);
void RemovedLastRef(Node& node);

template <typename TNode>
class Ref {
public:
    Ref() = default;
    Ref(std::nullptr_t) {}
    explicit Ref(TNode* value) : node(value) { if (node) Retain(*node); }
    Ref(const Ref& other) : Ref(other.node) {}
    Ref(Ref&& other) noexcept : node(std::exchange(other.node, nullptr)) {}
    template <typename TOther>
    Ref(const Ref<TOther>& other) : Ref(static_cast<TNode*>(other.Get())) {}
    ~Ref() { if (node) Release(*node); }
    Ref& operator=(Ref other) noexcept { std::swap(node, other.node); return *this; }

    static Ref Adopt(TNode* value) {
        Ref result;
        result.node = value;
        return result;
    }

    TNode* Get() const { return node; }
    TNode* Leak() { return std::exchange(node, nullptr); }
    TNode& operator*() const { return *node; }
    TNode* operator->() const { return node; }
    explicit operator bool() const { return node != nullptr; }

private:
    TNode* node{nullptr};
};

struct OriginSettings {
    bool isWebSecurityEnabled{true};
    bool allowsUniversalAccessFromFiles{};
    bool allowsFileAccessFromFiles{};
    bool needsStorageAccessFromFilesQuirk{true};
    WebCoreAbi::StorageBlockingPolicy storageBlockingPolicy{};

    bool operator==(const OriginSettings&) const = default;
};

struct LoadedPage {
    String mimeType;
    String encoding;
    OriginSettings originSettings;
    bool isHttpEquivEnabled{true};
    std::vector<std::string> secureSchemes{};
    String contentLanguage{};
    bool hasContentSecurityPolicy{};
    std::string lastModified{};
};

struct ParserEnvironment {
    bool hasBrowsingContext{true};
    bool isScriptingEnabled{false};
    std::string caller;
    std::optional<LoadedPage> page{};
    WebCoreAbi::Settings* settings{};
    std::function<void(const Document& document)> willRemoveBody{};
};

enum class InsecureContent : std::uint8_t { None, ShownBeforeTitle, ShownAfterTitle };

struct UnsupportedState {
    bool hasContentSecurityPolicy{};
    bool isBaseUrlUnknown{};
    bool isOriginUnknown{};
    bool hasWheelEventHandler{};
    bool hasUncertainFormAction{};
    bool hasSanitizedInputValue{};
    InsecureContent insecureContent{};
};

NodeType TypeOf(const Node& node);
Document& RequireDocument(Document& document);
const Document& RequireDocument(const Document& document);
const ParserEnvironment& ParserEnvironmentOf(const Document& document);
const LoadedPage* LoadedPageOf(const Document& document);
void LeavePage(Document& document);
UnsupportedState& UnsupportedStateOf(Document& document);
const UnsupportedState& UnsupportedStateOf(const Document& document);
bool IsHtmlDocument(const Document& document);
Document& DocumentOf(const Node& node);

WeakNode CreateWeakPointer(Node& node);

inline bool HasFlag(const Node& node, std::uint32_t flag) { return (node.nodeFlags & flag) != 0; }
inline bool IsInTreeScope(const Node& node) { return HasFlag(node, WebCoreAbi::NodeFlagIsConnected | WebCoreAbi::NodeFlagIsInShadowTree); }

template <typename TNode>
struct NodeFlagOf;
template <> struct NodeFlagOf<Element> { static constexpr std::uint32_t value = WebCoreAbi::NodeFlagIsElementNode; };
template <> struct NodeFlagOf<ContainerNode> { static constexpr std::uint32_t value = WebCoreAbi::NodeFlagIsContainerNode; };
template <> struct NodeFlagOf<Document> { static constexpr std::uint32_t value = WebCoreAbi::NodeFlagIsDocumentNode; };
template <> struct NodeFlagOf<CharacterData> { static constexpr std::uint32_t value = WebCoreAbi::NodeFlagIsCharacterData; };

template <typename TNode>
TNode* As(Node* node) {
    return node && HasFlag(*node, NodeFlagOf<TNode>::value) ? static_cast<TNode*>(node) : nullptr;
}

template <typename TNode>
const TNode* As(const Node* node) {
    return node && HasFlag(*node, NodeFlagOf<TNode>::value) ? static_cast<const TNode*>(node) : nullptr;
}

inline bool IsText(const Node& node) { return HasFlag(node, WebCoreAbi::NodeFlagIsText); }
inline Node* FirstChild(const Node& node) {
    return HasFlag(node, WebCoreAbi::NodeFlagIsContainerNode) ? static_cast<const ContainerNode&>(node).firstChild : nullptr;
}

const Node* NextInTree(const Node& node, const Node* stayWithin);
const Node* NextSkippingChildren(const Node& node, const Node* stayWithin);
Element* ParentElement(const Node& node);
Element* FirstElementChild(const ContainerNode& node);
Element* NextElementSibling(const Node& node);

ElementName ElementNameOf(const Element& element);
Namespace NamespaceOf(const Element& element);
bool HasElementName(const Node& node, ElementName elementName);

std::span<const Attribute> AttributesOf(const Element& element);
bool IgnoresAttributeCase(const Element& element);
const Attribute* FindAttribute(const Element& element, const WebCore::QualifiedNameImpl& name);
const Attribute* FindAttribute(const Element& element, const String& qualifiedName);
bool IsAttributeNamed(const Attribute& attribute, NodeName attributeName);
bool HasExactName(const Attribute& attribute, NodeName attributeName);
StringImpl* AttributeValue(const Element& element, NodeName attributeName);
StringImpl* IdAttributeOf(const Element& element);
StringImpl* NameAttributeOf(const Element& element);
bool HaveEquivalentAttributes(const Element& left, const Element& right);

struct NewAttribute {
    Name name;
    String value;
};

Ref<Document> CreateDocument(bool isHtmlDocument, const ParserEnvironment& environment, const WtfAbi::URL& url);
Ref<Element> CreateElement(Document& document, const Name& name);
Ref<Attr> CreateAttributeNode(Element& element, const Name& name);
Ref<Attr> CreateAttributeNode(Document& document, const Name& name, const String& value);
Ref<CharacterData> CreateTextNode(Document& document, const String& data);
Ref<CharacterData> CreateComment(Document& document, const String& data);
Ref<DocumentType> CreateDocumentType(Document& document, const String& name, const String& publicId, const String& systemId);
Ref<ContainerNode> CreateDocumentFragment(Document& document);

ContainerNode& TemplateContent(HTMLTemplateElement& element);
const ContainerNode* TemplateContentIfExists(const Node& node);

void SetCompatibilityMode(Document& document, CompatibilityMode mode);
bool InQuirksMode(const Document& document);

void ParserSetAttributes(Element& element, std::span<const NewAttribute> attributes);
void MergeAttributes(Element& element, std::span<const NewAttribute> attributes);
void ChangeAttribute(Element& element, Name name, String value);
void WithAttributes(Element& element, std::span<const NewAttribute> changes, const std::function<void()>& check);
void AttachToElement(Attr& node, Element& element);
void DetachFromElement(Attr& node, const String& value);
void ParserAppendChild(ContainerNode& parent, Node& child);
void ParserInsertBefore(ContainerNode& parent, Node& child, Node& nextChild);
void ParserRemoveChild(ContainerNode& parent, Node& child);
void ParserAppendData(CharacterData& node, const String& data);
void TakeAllChildrenFrom(ContainerNode& newParent, ContainerNode& oldParent);
void BeginParsingChildren(Element& element);
void FinishParsingChildren(Element& element);

DocumentType* DoctypeOf(const Document& document);
Element* DocumentElementOf(const Document& document);
Element* HeadOf(const Document& document);
Element* BodyOf(const Document& document);
Element* BodyOrFramesetOf(const Document& document);

Element* ElementById(const TreeScope& scope, const StringImpl& id);
Element* ElementByName(const TreeScope& scope, const StringImpl& name);

String TextContent(const Node& node, bool convertBreaksToNewlines);
String ChildTextContent(const ContainerNode& parent);
std::u16string UnitsOf(const StringImpl* string);

}
