#pragma once

#include "prx/libSceNKWebKit/src/CssSelector.hpp"
#include "prx/libSceNKWebKit/src/CssToken.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <map>
#include <optional>
#include <string>
#include <utility>

namespace NKWebKit::Css {

struct Namespaces {
    WtfAbi::String defaultNamespace;
    std::map<std::u16string, WtfAbi::String> byPrefix;
};

struct SelectorContext {
    bool isQuirky{false};
    bool isUserAgentSheet{false};
    bool isHtmlDocument{false};
    bool isFocusVisibleEnabled{false};
    bool isHasEnabled{false};
    bool isHighlightEnabled{false};
    const Namespaces* namespaces{nullptr};
};

class SelectorParser {
public:
    explicit SelectorParser(const SelectorContext& settings) : context(settings) {}

    static SelectorList Parse(TokenRange range, const SelectorContext& context);

    SelectorList ConsumeComplexSelectorList(TokenRange& range);

private:
    using Consume = SelectorHistory (SelectorParser::*)(TokenRange& range);

    SelectorList consumeForgivingList(TokenRange& range, Consume consume);
    SelectorList consumeCompoundSelectorList(TokenRange& range);
    SelectorHistory consumeComplexSelector(TokenRange& range);
    SelectorHistory consumeRelativeSelector(TokenRange& range);
    SelectorHistory consumeCompoundSelector(TokenRange& range);
    std::optional<Selector> consumeSimpleSelector(TokenRange& range);
    std::optional<Selector> consumeId(TokenRange& range);
    std::optional<Selector> consumeClass(TokenRange& range);
    std::optional<Selector> consumeAttribute(TokenRange& range);
    std::optional<Selector> consumePseudo(TokenRange& range);
    bool consumePseudoClassArguments(Selector& selector, TokenRange& block);
    bool consumePseudoElementArguments(Selector& selector, TokenRange& block);
    bool consumeNthArguments(Selector& selector, TokenRange& block);
    bool consumeAttributeOperator(Selector& selector, TokenRange& range);
    bool consumeAttributeFlags(TokenRange& range);

    WtfAbi::String defaultNamespace() const;
    WtfAbi::String namespaceFor(const WtfAbi::String& prefix) const;
    void prependTagIfNeeded(const WtfAbi::String& prefix, const WtfAbi::String& name, SelectorHistory& compound);
    SelectorHistory splitAtShadowCrossing(SelectorHistory compound) const;

    const SelectorContext& context;
    const WtfAbi::String star{WtfAbi::AtomFrom("*")};
    unsigned nesting{0};
    bool hasFailed{false};
    bool disallowsPseudoElements{false};
    bool disallowsHas{false};
    bool resistsDefaultNamespace{false};
    bool ignoresDefaultNamespace{false};
    PseudoElementType precedingPseudoElement{PseudoElementType::Unknown};
};

}
