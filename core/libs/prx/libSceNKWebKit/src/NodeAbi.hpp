#pragma once

#include "prx/libSceNKWebKit/include/QualifiedNameExports.hpp"
#include "prx/libSceNKWebKit/src/WebKitLayouts.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WebCoreAbi {

struct ContainerNode;
struct Document;
struct TreeScope;
struct DefaultWeakPtrImpl;

using WeakNode = DefaultWeakPtrImpl*;

struct Node {
    void* vtable;
    void* wrapper;
    WeakNode weakPtrFactory;
    std::uint32_t refCountAndParentBit;
    std::uint32_t nodeFlags;
    ContainerNode* parentNode;
    TreeScope* treeScope;
    Node* previous;
    Node* next;
    std::uint64_t rendererWithStyleFlags;
    std::uint64_t rareDataWithBitfields;
};

struct ContainerNode : Node {
    Node* firstChild;
    Node* lastChild;
};

struct Attribute {
    WebCore::QualifiedNameImpl* name;
    WtfAbi::StringImpl* value;
};

struct ElementData {
    std::uint32_t refCount;
    std::uint32_t arraySizeAndFlags;
    void* inlineStyle;
    void* classNames;
    WtfAbi::StringImpl* idForStyleResolution;
};

struct AttributeVector {
    Attribute* buffer;
    std::uint32_t capacity;
    std::uint32_t size;
    Attribute inlineBuffer[4];
};

struct UniqueElementDataMembers {
    void* presentationalHintStyle;
    AttributeVector attributeVector;
};

struct UniqueElementData : ElementData, UniqueElementDataMembers {};

struct Element : ContainerNode {
    WebCore::QualifiedNameImpl* tagName;
    ElementData* elementData;
    bool hasDuplicateAttribute;
};

struct HTMLInputElementMembers {
    std::uint64_t beforeInputType[16];
    void* inputType;
    std::uint64_t afterInputType;
};

struct HTMLInputElement : Element, HTMLInputElementMembers {};

struct HTMLMediaElementMembers {
    std::uint32_t beforeNetworkState[155];
    std::uint32_t networkState;
    std::uint64_t beforeError[7];
    void* error;
    std::uint64_t afterError[67];
};

struct HTMLMediaElement : Element, HTMLMediaElementMembers {};

struct HTMLVideoElementMembers {
    std::uint64_t members[9];
};

struct HTMLVideoElement : HTMLMediaElement, HTMLVideoElementMembers {};

struct TemplateContentDocumentFragment;

struct HTMLTemplateElement : Element {
    TemplateContentDocumentFragment* content;
};

struct TemplateContentDocumentFragment : ContainerNode {
    const Element* host;
};

struct CharacterData : Node {
    WtfAbi::StringImpl* data;
};

struct DocumentType : Node {
    WtfAbi::StringImpl* name;
    WtfAbi::StringImpl* publicId;
    WtfAbi::StringImpl* systemId;
};

struct TreeScope {
    ContainerNode* rootNode;
    Document* documentScope;
    TreeScope* parentTreeScope;
    void* elementsById;
    void* elementsByName;
    void* imageMapsByName;
    void* imagesByUsemap;
    void* labelsByForAttribute;
    void* idTargetObserverRegistry;
    void* radioButtonGroups;
};

constexpr unsigned CompactPointerBits = 48;
constexpr std::uint64_t CompactPointerMask = (std::uint64_t{1} << CompactPointerBits) - 1;
constexpr std::uint64_t RareDataCustomElementUndefined = std::uint64_t{1} << (CompactPointerBits + 12);

constexpr std::uint32_t NodeFlagIsCharacterData = 1u << 0;
constexpr std::uint32_t NodeFlagIsText = 1u << 1;
constexpr std::uint32_t NodeFlagIsContainerNode = 1u << 2;
constexpr std::uint32_t NodeFlagIsElementNode = 1u << 3;
constexpr std::uint32_t NodeFlagIsHTMLElement = 1u << 4;
constexpr std::uint32_t NodeFlagIsSVGElement = 1u << 5;
constexpr std::uint32_t NodeFlagIsDocumentNode = 1u << 7;
constexpr std::uint32_t NodeFlagIsDocumentFragment = 1u << 8;
constexpr std::uint32_t NodeFlagIsShadowRoot = 1u << 9;
constexpr std::uint32_t NodeFlagIsConnected = 1u << 10;
constexpr std::uint32_t NodeFlagIsInShadowTree = 1u << 11;
constexpr std::uint32_t NodeFlagIsUnknownElement = 1u << 12;
constexpr std::uint32_t NodeFlagHasEventTargetData = 1u << 13;
constexpr std::uint32_t NodeFlagIsLink = 1u << 16;
constexpr std::uint32_t NodeFlagIsParsingChildrenFinished = 1u << 18;
constexpr std::uint32_t NodeFlagHasSyntheticAttrChildNodes = 1u << 19;
constexpr std::uint32_t NodeFlagHasCustomStyleResolveCallbacks = 1u << 21;

constexpr std::uint32_t NodeHasParentBit = 1;
constexpr std::uint32_t NodeRefCountIncrement = 2;

constexpr std::uint32_t ElementDataFlagIsUnique = 1u << 0;
constexpr std::uint32_t ElementDataFlagHasNameAttribute = 1u << 1;
constexpr std::uint32_t ElementDataFlagStyleAttributeIsDirty = 1u << 3;
constexpr std::uint32_t ElementDataFlagAnimatedSVGAttributesAreDirty = 1u << 4;
constexpr std::uint32_t ElementDataFlagCount = 5;

#define NKWEBKIT_CHECK_NODE(member, offset) static_assert(offsetof(Node, member) == offset);
#define NKWEBKIT_CHECK_ATTRIBUTE(member, offset) static_assert(offsetof(Attribute, member) == offset);
#define NKWEBKIT_CHECK_ELEMENT_DATA(member, offset) static_assert(offsetof(ElementData, member) == offset);
#define NKWEBKIT_CHECK_UNIQUE_ELEMENT_DATA(member, offset) static_assert(sizeof(ElementData) + offsetof(UniqueElementDataMembers, member) == offset);
#define NKWEBKIT_CHECK_INPUT_ELEMENT(member, offset) static_assert(sizeof(Element) + offsetof(HTMLInputElementMembers, member) == offset);
#define NKWEBKIT_CHECK_MEDIA_ELEMENT(member, offset) static_assert(sizeof(Element) + offsetof(HTMLMediaElementMembers, member) == offset);
#define NKWEBKIT_CHECK_TREE_SCOPE(member, offset) static_assert(offsetof(TreeScope, member) == offset);

NKWEBKIT_NODE_LAYOUT(NKWEBKIT_CHECK_NODE)
NKWEBKIT_ATTRIBUTE_LAYOUT(NKWEBKIT_CHECK_ATTRIBUTE)
NKWEBKIT_ELEMENT_DATA_LAYOUT(NKWEBKIT_CHECK_ELEMENT_DATA)
NKWEBKIT_UNIQUE_ELEMENT_DATA_LAYOUT(NKWEBKIT_CHECK_UNIQUE_ELEMENT_DATA)
NKWEBKIT_INPUT_ELEMENT_LAYOUT(NKWEBKIT_CHECK_INPUT_ELEMENT)
NKWEBKIT_MEDIA_ELEMENT_LAYOUT(NKWEBKIT_CHECK_MEDIA_ELEMENT)
NKWEBKIT_TREE_SCOPE_LAYOUT(NKWEBKIT_CHECK_TREE_SCOPE)

#undef NKWEBKIT_CHECK_NODE
#undef NKWEBKIT_CHECK_ATTRIBUTE
#undef NKWEBKIT_CHECK_ELEMENT_DATA
#undef NKWEBKIT_CHECK_UNIQUE_ELEMENT_DATA
#undef NKWEBKIT_CHECK_INPUT_ELEMENT
#undef NKWEBKIT_CHECK_MEDIA_ELEMENT
#undef NKWEBKIT_CHECK_TREE_SCOPE

static_assert(sizeof(Node) == WebKitLayouts::NodeSize);
static_assert(sizeof(ContainerNode) == WebKitLayouts::ContainerNodeSize);
static_assert(sizeof(Attribute) == WebKitLayouts::AttributeSize);
static_assert(sizeof(ElementData) == WebKitLayouts::ElementDataSize);
static_assert(sizeof(UniqueElementData) == WebKitLayouts::UniqueElementDataSize);
static_assert(sizeof(Element) == WebKitLayouts::ElementSize);
static_assert(sizeof(HTMLTemplateElement) == WebKitLayouts::TemplateElementSize);
static_assert(sizeof(HTMLInputElement) == WebKitLayouts::InputElementSize);
static_assert(sizeof(HTMLMediaElement) == WebKitLayouts::MediaElementSize);
static_assert(sizeof(HTMLVideoElement) == WebKitLayouts::VideoElementSize);
static_assert(sizeof(TemplateContentDocumentFragment) == WebKitLayouts::TemplateContentSize);
static_assert(sizeof(CharacterData) == WebKitLayouts::CharacterDataSize);
static_assert(sizeof(DocumentType) == WebKitLayouts::DocumentTypeSize);
static_assert(sizeof(TreeScope) == WebKitLayouts::TreeScopeSize);

inline Node* LastChild(const Node& node) {
    if (!(node.nodeFlags & NodeFlagIsContainerNode)) return nullptr;
    return static_cast<const ContainerNode&>(node).lastChild;
}

}
