#pragma once

#include "prx/libSceNKWebKit/src/ContentPolicyMatch.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstdint>

namespace NKWebKit::Dom {

enum class ScriptDecision : std::uint8_t { Runs, Blocked, FailsToLoad };
enum class StyleSource : std::uint8_t { Element, Attribute };

struct DocumentPolicy {
    ContentPolicy::PolicySet policies;
    bool isHeaderDelivered{};
    bool upgradesRequests{};
    const Element* upgradingMeta{};
};

DocumentPolicy& PolicyOf(Document& document);

void ApplyResponsePolicies(Document& document);
void ApplyMetaPolicy(const Element& meta, const StringImpl& content);

ContentPolicy::Answer IsAddressSecure(const Document& document, const WtfAbi::URL& url);
std::u16string NonceForLink(const Element& link);
ContentPolicy::Address RequestAddressOf(const DocumentPolicy& policy, WebCoreAbi::OwnedUrl url);
ContentPolicy::Answer AllowsBaseUrl(Document& document, const WtfAbi::URL& url);
ScriptDecision DecideScript(const Element& script, const StringImpl* address, bool isModule);

bool IsStyleAllowed(const Element& element, StyleSource source, const StringImpl* text);
bool IsStyleRefused(const Element& element, StyleSource source);

void DecideAttribute(Element& element, const Attribute& attribute);
void DecideStyleElement(Element& style);
void DecideLinkedSheet(Element& link);

}
