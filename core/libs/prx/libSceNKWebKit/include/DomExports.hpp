#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/DocumentStateExports.hpp"
#include "prx/libSceNKWebKit/include/QualifiedNameExports.hpp"
#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/NodeAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>

namespace NKWebKit::WebCoreAbi {

struct ExceptionOrString {
    union {
        WtfAbi::String value;
        DomException exception;
    };
    bool hasValue;

    explicit ExceptionOrString(WtfAbi::String string) : value(std::move(string)), hasValue(true) {}
    explicit ExceptionOrString(DomException error) : exception(error), hasValue(false) {}
    ExceptionOrString(const ExceptionOrString&) = delete;
    ExceptionOrString& operator=(const ExceptionOrString&) = delete;
    ~ExceptionOrString() {
        if (hasValue) value.~String();
        else WtfAbi::Release(exception.message);
    }
};

static_assert(sizeof(ExceptionOrString) == 24);
static_assert(offsetof(ExceptionOrString, value) == 0);
static_assert(offsetof(ExceptionOrString, exception) == 0);
static_assert(offsetof(ExceptionOrString, hasValue) == 16);

}

extern "C" {

unsigned APS5_VABI _ZNK7WebCore4Node16computeNodeIndexEv(const NKWebKit::WebCoreAbi::Node* self);
bool APS5_VABI _ZNK7WebCore4Node14isDescendantOfERKS0_(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WebCoreAbi::Node* other);
bool APS5_VABI _ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::Document* APS5_VABI _ZNK7WebCore4Node13ownerDocumentEv(const NKWebKit::WebCoreAbi::Node* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore4Node10shadowHostEv(const NKWebKit::WebCoreAbi::Node* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore4Node11textContentEb(const NKWebKit::WebCoreAbi::Node* self, bool convertBreaksToNewlines);
bool APS5_VABI _ZNK7WebCore4Node11isEqualNodeEPS0_(const NKWebKit::WebCoreAbi::Node* self, NKWebKit::WebCoreAbi::Node* other);
bool APS5_VABI _ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WtfAbi::AtomString* potentiallyEmptyNamespace);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WtfAbi::AtomString* potentiallyEmptyPrefix);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WtfAbi::AtomString* namespaceURI);
std::uint16_t APS5_VABI _ZN7WebCore4Node23compareDocumentPositionERS0_(NKWebKit::WebCoreAbi::Node* self, NKWebKit::WebCoreAbi::Node* otherNode);
void APS5_VABI _ZN7WebCore4Node14removedLastRefEv(NKWebKit::WebCoreAbi::Node* self);

unsigned APS5_VABI _ZNK7WebCore13ContainerNode15countChildNodesEv(const NKWebKit::WebCoreAbi::ContainerNode* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore4Text9wholeTextEv(const NKWebKit::WebCoreAbi::CharacterData* self);
NKWebKit::WebCoreAbi::ExceptionOrString APS5_VABI _ZN7WebCore13CharacterData13substringDataEjj(NKWebKit::WebCoreAbi::CharacterData* self, unsigned offset, unsigned count);
void APS5_VABI _ZN7WebCore13CharacterData7setDataERKN3WTF6StringE(NKWebKit::WebCoreAbi::CharacterData* self, const NKWebKit::WtfAbi::String* data);
void APS5_VABI _ZN7WebCore13CharacterData10appendDataERKN3WTF6StringE(NKWebKit::WebCoreAbi::CharacterData* self, const NKWebKit::WtfAbi::String* data);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore13CharacterData10insertDataEjRKN3WTF6StringE(NKWebKit::WebCoreAbi::CharacterData* self, unsigned offset, const NKWebKit::WtfAbi::String* data);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore13CharacterData10deleteDataEjj(NKWebKit::WebCoreAbi::CharacterData* self, unsigned offset, unsigned count);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore13CharacterData11replaceDataEjjRKN3WTF6StringE(NKWebKit::WebCoreAbi::CharacterData* self, unsigned offset, unsigned count, const NKWebKit::WtfAbi::String* data);

const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE(const NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* qualifiedName);
const NKWebKit::WtfAbi::AtomString* APS5_VABI _ZNK7WebCore7Element14getAttributeNSERKN3WTF10AtomStringES4_(const NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* localName);
bool APS5_VABI _ZNK7WebCore7Element12hasAttributeERKNS_13QualifiedNameE(const NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* name);
bool APS5_VABI _ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* qualifiedName);
bool APS5_VABI _ZNK7WebCore7Element14hasAttributeNSERKN3WTF10AtomStringES4_(const NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::AtomString* namespaceURI, const NKWebKit::WtfAbi::AtomString* localName);
bool APS5_VABI _ZNK7WebCore7Element13hasAttributesEv(const NKWebKit::WebCoreAbi::Element* self);
int APS5_VABI _ZNK7WebCore7Element20getIntegralAttributeERKNS_13QualifiedNameE(const NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* attributeName);
unsigned APS5_VABI _ZNK7WebCore7Element28getUnsignedIntegralAttributeERKNS_13QualifiedNameE(const NKWebKit::WebCoreAbi::Element* self, const WebCore::QualifiedName* attributeName);

NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::TreeScope* self, const NKWebKit::WtfAbi::AtomString* elementId);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE(const NKWebKit::WebCoreAbi::TreeScope* self, const NKWebKit::WtfAbi::String* elementId);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::TreeScope* self, const NKWebKit::WtfAbi::AtomString* name);
NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(const NKWebKit::WebCoreAbi::TreeScope* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE(const NKWebKit::WebCoreAbi::TreeScope* self, NKWebKit::WebCoreAbi::Element* element);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore16DocumentFragment14getElementByIdERKN3WTF10AtomStringE(const NKWebKit::WebCoreAbi::ContainerNode* self, const NKWebKit::WtfAbi::AtomString* id);

NKWebKit::WebCoreAbi::DocumentType* APS5_VABI _ZNK7WebCore8Document7doctypeEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore8Document4bodyEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZN7WebCore8Document4headEv(NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WebCoreAbi::Element* APS5_VABI _ZNK7WebCore8Document14bodyOrFramesetEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document10compatModeEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::ContainerNode> APS5_VABI _ZN7WebCore8Document22createDocumentFragmentEv(NKWebKit::WebCoreAbi::Document* self);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::CharacterData> APS5_VABI _ZN7WebCore8Document14createTextNodeERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* data);
NKWebKit::Dom::Ref<NKWebKit::WebCoreAbi::CharacterData> APS5_VABI _ZN7WebCore8Document13createCommentERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* data);

}
