#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

namespace NKWebKit::Dom {

WebCoreAbi::NamedNodeMap& EnsureAttributeMap(Element& element);
WebCoreAbi::DOMTokenList& EnsureClassList(Element& element);
void ClassAttributeChanged(Element& element);
Ref<Attr> EnsureAttributeNode(Element& element, const Attribute& attribute);

const StringImpl* NonceOf(const Element& element);
void SetNonce(Element& element, StringImpl& nonce);

void RefuseAttribute(Element& element, const Attribute& attribute);
bool IsAttributeRefused(const Element& element, const Attribute& attribute);
void RefuseSheet(Element& element);
void AcceptSheet(Element& element);
bool IsSheetRefused(const Element& element);

void RequireDestructibleRareData(const Element& element);
void DestroyRareData(Element& element);

}
