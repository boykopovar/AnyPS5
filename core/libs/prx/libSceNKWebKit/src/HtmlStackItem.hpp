#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <vector>

namespace NKWebKit::Html {

using Markup::ElementName;
using Markup::Namespace;

class StackItem {
public:
    StackItem() = default;
    StackItem(Dom::Ref<Dom::Element> element, std::vector<Dom::NewAttribute> attributes);

    bool IsNull() const { return !element; }
    Dom::Element& Element() const { return *element; }
    ElementName GetElementName() const { return elementName; }
    Namespace NodeNamespace() const { return nodeNamespace; }
    const std::vector<Dom::NewAttribute>& Attributes() const { return attributes; }
    const Dom::NewAttribute* FindAttribute(const Markup::Name& name) const;

    bool IsInHtmlNamespace() const { return nodeNamespace == Namespace::HTML; }
    bool HasLocalName(const WtfAbi::String& name) const;
    bool MatchesHtmlTag(const WtfAbi::String& name) const { return IsInHtmlNamespace() && HasLocalName(name); }
    bool IsNumberedHeader() const;
    bool IsSpecial() const;
    bool IsMathMlTextIntegrationPoint() const;
    bool IsHtmlIntegrationPoint() const;

private:
    Dom::Ref<Dom::Element> element;
    ElementName elementName{ElementName::Unknown};
    Namespace nodeNamespace{Namespace::Unknown};
    std::vector<Dom::NewAttribute> attributes;
};

}
