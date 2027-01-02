#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/QualifiedNameExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

extern "C" {

NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Attr> APS5_VABI _ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* qualifiedName);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Attr> APS5_VABI _ZN7WebCore7Element18getAttributeNodeNSERKN3WTF10AtomStringES4_(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* localName);
NKWebKit::WebCoreAbi::NamedNodeMap* APS5_VABI _ZNK7WebCore7Element10attributesEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::DOMTokenList* APS5_VABI _ZN7WebCore7Element9classListEv(NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WebCoreAbi::OwnedUrl APS5_VABI _ZNK7WebCore7Element15getURLAttributeERKNS_13QualifiedNameE(const NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name);
NKWebKit::WebCoreAbi::OwnedUrl APS5_VABI _ZNK7WebCore7Element15absoluteLinkURLEv(const NKWebKit::WebCoreAbi::Element* self);
NKWebKit::WtfAbi::AtomString APS5_VABI _ZNK7WebCore7Element24computeInheritedLanguageEv(const NKWebKit::WebCoreAbi::Element* self);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore4Attr5valueEv(const NKWebKit::WebCoreAbi::Attr* self);
void APS5_VABI _ZN7WebCore12NamedNodeMap3refEv(NKWebKit::WebCoreAbi::NamedNodeMap* self);
void APS5_VABI _ZN7WebCore12NamedNodeMap5derefEv(NKWebKit::WebCoreAbi::NamedNodeMap* self);
unsigned APS5_VABI _ZNK7WebCore12NamedNodeMap6lengthEv(const NKWebKit::WebCoreAbi::NamedNodeMap* self);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Attr> APS5_VABI _ZNK7WebCore12NamedNodeMap4itemEj(const NKWebKit::WebCoreAbi::NamedNodeMap* self, unsigned index);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Attr> APS5_VABI _ZNK7WebCore12NamedNodeMap12getNamedItemERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::NamedNodeMap* self, const NKWebKit::WtfAbi::AtomString* qualifiedName);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::Attr> APS5_VABI _ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_(const NKWebKit::WebCoreAbi::NamedNodeMap* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* localName);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore12DOMTokenList5valueEv(const NKWebKit::WebCoreAbi::DOMTokenList* self);
bool APS5_VABI _ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::DOMTokenList* self, const NKWebKit::WtfAbi::AtomString* token);
NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::AtomString>* APS5_VABI _ZN7WebCore12DOMTokenList6tokensEv(NKWebKit::WebCoreAbi::DOMTokenList* self);

}
