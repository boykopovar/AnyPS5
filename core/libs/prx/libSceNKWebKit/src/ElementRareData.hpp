#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

namespace NKWebKit::Dom {

WebCoreAbi::NamedNodeMap& EnsureAttributeMap(Element& element);
WebCoreAbi::DOMTokenList& EnsureClassList(Element& element);
void ClassAttributeChanged(Element& element);
Ref<Attr> EnsureAttributeNode(Element& element, const Attribute& attribute);

void RequireDestructibleRareData(const Element& element);
void DestroyRareData(Element& element);

}
