#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/DocumentStateExports.hpp"
#include "prx/libSceNKWebKit/include/QualifiedNameExports.hpp"
#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

extern "C" {

NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* qualifiedName, const NKWebKit::WtfAbi::AtomString* value);
void APS5_VABI _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name, const NKWebKit::WtfAbi::AtomString* value);
void APS5_VABI _ZN7WebCore7Element34setAttributeWithoutSynchronizationERKNS_13QualifiedNameERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name, const NKWebKit::WtfAbi::AtomString* value);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore7Element14setAttributeNSERKN3WTF10AtomStringES4_S4_(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* qualifiedName, const NKWebKit::WtfAbi::AtomString* value);
void APS5_VABI _ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb(NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name, bool value);
void APS5_VABI _ZN7WebCore7Element20setIntegralAttributeERKNS_13QualifiedNameEi(NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name, int value);
void APS5_VABI _ZN7WebCore7Element28setUnsignedIntegralAttributeERKNS_13QualifiedNameEj(NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name, unsigned value);
void APS5_VABI _ZN7WebCore7Element22setTabIndexForBindingsEi(NKWebKit::WebCoreAbi::Element* self, int value);
void APS5_VABI _ZN7WebCore7Element9setPseudoERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* value);
bool APS5_VABI _ZN7WebCore7Element15removeAttributeERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* qualifiedName);
bool APS5_VABI _ZN7WebCore7Element17removeAttributeNSERKN3WTF10AtomStringES4_(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* localName);
NKWebKit::WebCoreAbi::ExceptionOrNode APS5_VABI _ZN7WebCore7Element16setAttributeNodeERNS_4AttrE(NKWebKit::WebCoreAbi::Element* self, NKWebKit::WebCoreAbi::Attr* node);
NKWebKit::WebCoreAbi::ExceptionOrNode APS5_VABI _ZN7WebCore7Element18setAttributeNodeNSERNS_4AttrE(NKWebKit::WebCoreAbi::Element* self, NKWebKit::WebCoreAbi::Attr* node);
NKWebKit::WebCoreAbi::ExceptionOrNode APS5_VABI _ZN7WebCore7Element19removeAttributeNodeERNS_4AttrE(NKWebKit::WebCoreAbi::Element* self, NKWebKit::WebCoreAbi::Attr* node);
void APS5_VABI _ZN7WebCore4Attr8setValueERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::Attr* self, const NKWebKit::WtfAbi::AtomString* value);
NKWebKit::WebCoreAbi::ExceptionOrNode APS5_VABI _ZN7WebCore12NamedNodeMap12setNamedItemERNS_4AttrE(NKWebKit::WebCoreAbi::NamedNodeMap* self, NKWebKit::WebCoreAbi::Attr* node);
NKWebKit::WebCoreAbi::ExceptionOrNode APS5_VABI _ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE(NKWebKit::WebCoreAbi::NamedNodeMap* self, const NKWebKit::WtfAbi::AtomString* qualifiedName);
NKWebKit::WebCoreAbi::ExceptionOrNode APS5_VABI _ZN7WebCore12NamedNodeMap17removeNamedItemNSERKN3WTF10AtomStringES4_(NKWebKit::WebCoreAbi::NamedNodeMap* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* localName);
void APS5_VABI _ZN7WebCore12DOMTokenList8setValueERKN3WTF6StringE(NKWebKit::WebCoreAbi::DOMTokenList* self, const NKWebKit::WtfAbi::String* value);

}
