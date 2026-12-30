#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

namespace NKWebKit::Dom {

WebCoreAbi::NamedNodeMap& EnsureAttributeMap(Element& element);
WebCoreAbi::DOMTokenList& EnsureClassList(Element& element);
void ClassAttributeChanged(Element& element);
Ref<Attr> EnsureAttributeNode(Element& element, const Attribute& attribute);
Attr* FindAttributeNode(const Element& element, const WebCore::QualifiedNameImpl& name);
Attr* FindAttributeNode(const Element& element, const String& localName);
void AttachAttributeNode(Element& element, Attr& node);
void DetachAttributeNode(Element& element, Attr& node, const String& value);

void RequireDestructibleRareData(const Element& element);
void DestroyRareData(Element& element);

}
