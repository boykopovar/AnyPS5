#pragma once

#include "prx/libSceNKWebKit/src/NodeAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <cstdint>
#include <limits>

namespace NKWebKit::WebCoreAbi {

enum class InputMode : std::uint8_t { Unspecified, None, Text, Telephone, Url, Email, Numeric, Decimal, Search };

enum class EnterKeyHint : std::uint8_t { Unspecified, Enter, Done, Go, Next, Previous, Search, Send };

struct Attr : Node {
    Element* element;
    WebCore::QualifiedNameImpl* name;
    WtfAbi::StringImpl* standaloneValue;
    void* style;
};

struct NamedNodeMap {
    void* wrapper{};
    Element* element{};
};

struct DOMTokenList {
    Element* element{};
    const WebCore::QualifiedName* attributeName{};
    std::uint8_t inUpdateAssociatedAttributeFromTokens{};
    std::uint8_t tokensNeedUpdating{1};
    WtfAbi::Vector<WtfAbi::AtomString> tokens{};
    void* isSupportedToken{};
};

struct IntPoint {
    std::int32_t x{};
    std::int32_t y{};
};

struct AutofillData {
    WtfAbi::AtomString fieldName;
    WtfAbi::String idlExposedValue;
};

constexpr std::int32_t LayoutUnitDenominator = 64;
constexpr std::int32_t LargestWholeLayoutUnit = std::numeric_limits<std::int32_t>::max() / LayoutUnitDenominator * LayoutUnitDenominator;

struct NodeRareData {
    std::int32_t unusualTabIndex{};
    std::uint16_t childIndex{};
    std::uint8_t isElementRareData{};
    void* nodeLists{};
    void* mutationObserverData{};
};

struct ElementRareData : NodeRareData {
    IntPoint minimumSizeForResizing{LargestWholeLayoutUnit, LargestWholeLayoutUnit};
    IntPoint savedLayerScrollPosition{};
    void* computedStyle{};
    void* dataset{};
    DOMTokenList* classList{};
    void* shadowRoot{};
    void* customElementReactionQueue{};
    NamedNodeMap* attributeMap{};
    void* intersectionObserverData{};
    void* resizeObserverData{};
    WtfAbi::Vector<void*> animationRareData{};
    Element* beforePseudoElement{};
    Element* afterPseudoElement{};
    DOMTokenList* partList{};
    void* partNames{};
    WtfAbi::AtomString nonce{};
};

}  // namespace NKWebKit::WebCoreAbi
