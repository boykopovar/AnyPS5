#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

struct XmlHandle {
    void* impl;
};

struct XmlString {
    const char* buffer;
    std::size_t size;
};

struct XmlSimpleData {
    const char* data;
    std::size_t size;
};

struct XmlSerializeParameter {
    std::uint64_t first;
    std::uint64_t second;
    std::uint32_t third;
};

struct XmlNodeId {
    void* first;
    void* second;
    std::uint8_t flag;
};

struct XmlNode {
    XmlNodeId id;
    void* document;
    void* node;
    std::uint64_t state[3];
};

struct XmlMemAllocator;

struct XmlMemAllocatorVtable {
    void (APS5_VABI *destroy)(XmlMemAllocator* self);
    void (APS5_VABI *deleteObject)(XmlMemAllocator* self);
    void* (APS5_VABI *allocate)(XmlMemAllocator* self, std::size_t size, void* userData);
    void (APS5_VABI *deallocate)(XmlMemAllocator* self, void* pointer, void* userData);
};

struct XmlMemAllocator {
    const XmlMemAllocatorVtable* vtable;
};

struct XmlInitParameter {
    XmlMemAllocator* allocator;
    void* userData;
    std::uint64_t stored[2];
};

static_assert(sizeof(XmlNodeId) == 0x18);
static_assert(sizeof(XmlNode) == 0x40);
static_assert(offsetof(XmlMemAllocatorVtable, allocate) == 0x10);
static_assert(offsetof(XmlMemAllocatorVtable, deallocate) == 0x18);
static_assert(sizeof(XmlInitParameter) == 0x20);

extern "C" {

void APS5_VABI _ZN3sce3Xml10SimpleDataC1EPKcm(XmlSimpleData* self, const char* data, std::size_t size);
void APS5_VABI _ZN3sce3Xml10SimpleDataC1Ev(XmlSimpleData* self);
void APS5_VABI _ZN3sce3Xml10SimpleDataC2EPKcm(XmlSimpleData* self, const char* data, std::size_t size);
void APS5_VABI _ZN3sce3Xml10SimpleDataC2Ev(XmlSimpleData* self);
int APS5_VABI _ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(XmlHandle* self, const XmlInitParameter* parameter);
int APS5_VABI _ZN3sce3Xml11Initializer9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml11InitializerC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml11InitializerC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml11InitializerD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml11InitializerD2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml12MemAllocatorC2Ev(XmlMemAllocator* self);
[[noreturn]] void APS5_VABI _ZN3sce3Xml12MemAllocatorD0Ev(XmlMemAllocator* self);
void APS5_VABI _ZN3sce3Xml12MemAllocatorD1Ev(void*);
void APS5_VABI _ZN3sce3Xml12MemAllocatorD2Ev(void*);
int APS5_VABI _ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer);
int APS5_VABI _ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(XmlHandle* self, const XmlString* name, const XmlString* value);
int APS5_VABI _ZN3sce3Xml13AttributeList5clearEv(XmlHandle* self);
int APS5_VABI _ZN3sce3Xml13AttributeList9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml13AttributeListC1ERKS1_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml13AttributeListC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml13AttributeListC2ERKS1_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml13AttributeListC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml13AttributeListD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml13AttributeListD2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml18SerializeParameterC1Ev(XmlSerializeParameter* self);
void APS5_VABI _ZN3sce3Xml18SerializeParameterC2Ev(XmlSerializeParameter* self);
int APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer);
XmlHandle* APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(XmlHandle* result, XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder16setResolveEntityEb(XmlHandle* self, bool value);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder20setSkipIgnorableTextEb(XmlHandle* self, bool value);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder26setSkipIgnorableWhiteSpaceEb(XmlHandle* self, bool value);
int APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(XmlHandle* self, const XmlString* text, bool last);
int APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderD2Ev(XmlHandle* self);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(XmlNodeId* result, XmlNode* self, XmlNodeId child);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(XmlNodeId* result, XmlNode* self, XmlNodeId child);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom4Node12insertBeforeENS1_6NodeIdES3_(XmlNodeId* result, XmlNode* self, XmlNodeId newChild, XmlNodeId refChild);
void APS5_VABI _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(XmlNode* self, XmlNodeId id);
void APS5_VABI _ZN3sce3Xml3Dom4NodeC1ERKS2_(XmlNode* self, const XmlNode* other);
void APS5_VABI _ZN3sce3Xml3Dom4NodeC2ENS1_6NodeIdE(XmlNode* self, XmlNodeId id);
void APS5_VABI _ZN3sce3Xml3Dom4NodeC2ERKS2_(XmlNode* self, const XmlNode* other);
void APS5_VABI _ZN3sce3Xml3Dom4NodeD1Ev(XmlNode* self);
void APS5_VABI _ZN3sce3Xml3Dom4NodeD2Ev(XmlNode* self);
XmlNode* APS5_VABI _ZN3sce3Xml3Dom4NodeaSERKS2_(XmlNode* self, const XmlNode* other);
void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC1EPvS3_b(XmlNodeId* self, void* first, void* second, std::uint8_t flag);
void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC1Ev(XmlNodeId* self);
void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC2EPvS3_b(XmlNodeId* self, void* first, void* second, std::uint8_t flag);
void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC2Ev(XmlNodeId* self);
XmlNodeId APS5_VABI _ZN3sce3Xml3Dom6NodeIdaSES2_(XmlNodeId* self, XmlNodeId value);
void* APS5_VABI _ZN3sce3Xml3Dom6NodeIdcvPvEv(XmlNodeId*);
bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdeqES2_(const XmlNodeId* self, XmlNodeId other);
bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdeqEi(const XmlNodeId* self, int value);
bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdneES2_(const XmlNodeId* self, XmlNodeId other);
bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdneEi(const XmlNodeId* self, int value);
bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdntEv(const XmlNodeId* self);
int APS5_VABI _ZN3sce3Xml3Dom8Document10importNodeENS1_6NodeIdES3_PKS2_S3_();
int APS5_VABI _ZN3sce3Xml3Dom8Document10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document10insertNodeENS1_6NodeIdES3_S3_(XmlNodeId* result, XmlHandle* self, XmlNodeId parent, XmlNodeId refChild, XmlNodeId child);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document11removeChildENS1_6NodeIdES3_(XmlNodeId* result, XmlHandle* self, XmlNodeId child, XmlNodeId parent);
void APS5_VABI _ZN3sce3Xml3Dom8Document11resetStatusEv(XmlHandle* self);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document11setWritableEv(XmlNodeId* result, XmlHandle* self);
int APS5_VABI _ZN3sce3Xml3Dom8Document12importParentEPKS2_NS1_6NodeIdE();
int APS5_VABI _ZN3sce3Xml3Dom8Document12setAttrValueENS1_6NodeIdEPKNS0_6StringES6_(XmlHandle* self, XmlNodeId node, const XmlString* name, const XmlString* value);
int APS5_VABI _ZN3sce3Xml3Dom8Document12setAttributeENS1_6NodeIdEPKNS0_6StringES6_(XmlHandle* self, XmlNodeId node, const XmlString* name, const XmlString* value);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(XmlNodeId* result, XmlHandle* self, const XmlString* name, const XmlHandle* attrs, const XmlString* text);
int APS5_VABI _ZN3sce3Xml3Dom8Document13recurseDeleteENS1_6NodeIdE(XmlHandle* self, XmlNodeId node);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document14createTextNodeEPKNS0_6StringE(XmlNodeId* result, XmlHandle* self, const XmlString* text);
XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document15addElementChildENS1_6NodeIdEPKNS0_6StringEPKNS0_13AttributeListES6_(XmlNodeId* result, XmlHandle* self, XmlNodeId parent, const XmlString* name, const XmlHandle* attrs, const XmlString* text);
int APS5_VABI _ZN3sce3Xml3Dom8Document15removeAttributeENS1_6NodeIdEPKNS0_6StringE(XmlHandle* self, XmlNodeId node, const XmlString* name);
int APS5_VABI _ZN3sce3Xml3Dom8Document16removeAttributesENS1_6NodeIdE(XmlHandle* self, XmlNodeId node);
int APS5_VABI _ZN3sce3Xml3Dom8Document16setAttributeListENS1_6NodeIdEPKNS0_13AttributeListE(XmlHandle* self, XmlNodeId node, const XmlHandle* attrs);
int APS5_VABI _ZN3sce3Xml3Dom8Document7setTextENS1_6NodeIdEPKNS0_6StringE(XmlHandle* self, XmlNodeId node, const XmlString* text);
int APS5_VABI _ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(XmlHandle* self, const XmlSerializeParameter* parameter, XmlString* result);
int APS5_VABI _ZN3sce3Xml3Dom8Document9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8DocumentC1ERKS2_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml3Dom8DocumentC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8DocumentC2ERKS2_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml3Dom8DocumentC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8DocumentD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8DocumentD2Ev(XmlHandle* self);
XmlHandle* APS5_VABI _ZN3sce3Xml3Dom8DocumentaSERKS2_(XmlHandle* self, const XmlHandle* other);
int APS5_VABI _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer);
int APS5_VABI _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(XmlHandle* self, XmlNodeId item);
int APS5_VABI _ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(XmlHandle* self, XmlNodeId item);
int APS5_VABI _ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(XmlHandle* self, XmlNodeId item);
int APS5_VABI _ZN3sce3Xml3Dom8NodeList5clearEv(XmlHandle* self);
int APS5_VABI _ZN3sce3Xml3Dom8NodeList9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8NodeListC1ERKS2_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml3Dom8NodeListC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8NodeListC2ERKS2_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml3Dom8NodeListC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8NodeListD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Dom8NodeListD2Ev(XmlHandle* self);
int APS5_VABI _ZN3sce3Xml3Sax6Parser10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer);
void APS5_VABI _ZN3sce3Xml3Sax6Parser11setUserDataEPv(XmlHandle* self, void* userData);
void APS5_VABI _ZN3sce3Xml3Sax6Parser16setResolveEntityEb(XmlHandle* self, bool value);
int APS5_VABI _ZN3sce3Xml3Sax6Parser18setDocumentHandlerEPNS1_15DocumentHandlerE(XmlHandle* self, void* handler);
void APS5_VABI _ZN3sce3Xml3Sax6Parser26setSkipIgnorableWhiteSpaceEb(XmlHandle* self, bool value);
int APS5_VABI _ZN3sce3Xml3Sax6Parser5parseEPKNS0_6StringEb(XmlHandle* self, const XmlString* text, bool last);
int APS5_VABI _ZN3sce3Xml3Sax6Parser5resetEv(XmlHandle* self);
int APS5_VABI _ZN3sce3Xml3Sax6Parser9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Sax6ParserC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Sax6ParserC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Sax6ParserD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml3Sax6ParserD2Ev(XmlHandle* self);
int APS5_VABI _ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer);
int APS5_VABI _ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(XmlHandle* self, const XmlString* name);
int APS5_VABI _ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(XmlHandle* self, const XmlString* value);
int APS5_VABI _ZN3sce3Xml4Attr9terminateEv(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml4AttrC1ERKS1_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml4AttrC1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml4AttrC2ERKS1_(XmlHandle* self, const XmlHandle* other);
void APS5_VABI _ZN3sce3Xml4AttrC2Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml4AttrD1Ev(XmlHandle* self);
void APS5_VABI _ZN3sce3Xml4AttrD2Ev(XmlHandle* self);
XmlHandle* APS5_VABI _ZN3sce3Xml4AttraSERKS1_(XmlHandle* self, const XmlHandle* other);
const char* APS5_VABI _ZN3sce3Xml4Util9strResultEi(int result);
void APS5_VABI _ZN3sce3Xml6StringC1EPKc(XmlString* self, const char* buffer);
void APS5_VABI _ZN3sce3Xml6StringC1EPKcm(XmlString* self, const char* buffer, std::size_t size);
void APS5_VABI _ZN3sce3Xml6StringC1ERKS1_(XmlString* self, const XmlString* other);
void APS5_VABI _ZN3sce3Xml6StringC1Ev(XmlString* self);
void APS5_VABI _ZN3sce3Xml6StringC2EPKc(XmlString* self, const char* buffer);
void APS5_VABI _ZN3sce3Xml6StringC2EPKcm(XmlString* self, const char* buffer, std::size_t size);
void APS5_VABI _ZN3sce3Xml6StringC2ERKS1_(XmlString* self, const XmlString* other);
void APS5_VABI _ZN3sce3Xml6StringC2Ev(XmlString* self);
XmlString* APS5_VABI _ZN3sce3Xml6StringaSERKS1_(XmlString* self, const XmlString* other);
bool APS5_VABI _ZNK3sce3Xml13AttributeList11isAvailableEv(const XmlHandle* self);
XmlString* APS5_VABI _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(XmlString* result, const XmlHandle* self, const XmlString* name);
XmlString* APS5_VABI _ZNK3sce3Xml13AttributeList12getAttributeEj(XmlString* result, const XmlHandle* self, std::uint32_t index);
int APS5_VABI _ZNK3sce3Xml13AttributeList9getLengthEv(const XmlHandle* self);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom4Node11getNodeNameEv(XmlString* result, const XmlNode* self);
std::uint32_t APS5_VABI _ZNK3sce3Xml3Dom4Node11getNodeTypeEv(const XmlNode* self);
bool APS5_VABI _ZNK3sce3Xml3Dom4Node11isAvailableEv(const XmlNode* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node12getLastChildEv(XmlNodeId* result, const XmlNode* self);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom4Node12getNodeValueEv(XmlString* result, const XmlNode* self);
int APS5_VABI _ZNK3sce3Xml3Dom4Node13getAttributesEPNS1_8NodeListE(const XmlNode* self, XmlHandle* list);
int APS5_VABI _ZNK3sce3Xml3Dom4Node13getAttributesEv();
int APS5_VABI _ZNK3sce3Xml3Dom4Node13getChildNodesEPNS1_8NodeListE(const XmlNode* self, XmlHandle* list);
int APS5_VABI _ZNK3sce3Xml3Dom4Node13getChildNodesEv();
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node13getFirstChildEv(XmlNodeId* result, const XmlNode* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node13getParentNodeEv(XmlNodeId* result, const XmlNode* self);
bool APS5_VABI _ZNK3sce3Xml3Dom4Node13hasAttributesEv(const XmlNode* self);
bool APS5_VABI _ZNK3sce3Xml3Dom4Node13hasChildNodesEv(const XmlNode* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node14getNextSiblingEv(XmlNodeId* result, const XmlNode* self);
XmlHandle* APS5_VABI _ZNK3sce3Xml3Dom4Node16getOwnerDocumentEv(XmlHandle* result, const XmlNode* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document10getDocRootEv(XmlNodeId* result, const XmlHandle* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document10getSiblingENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node);

bool APS5_VABI _ZNK3sce3Xml3Dom8Document11isAvailableEv(const XmlHandle* self);
int APS5_VABI _ZNK3sce3Xml3Dom8Document9getStatusEv(const XmlHandle* self);
bool APS5_VABI _ZNK3sce3Xml3Dom8Document10isReadOnlyEv(const XmlHandle* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document7getRootEv(XmlNodeId* result, const XmlHandle* self);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document9getParentENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document12getLastChildENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node);
XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document11getNextAttrENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document7getTextENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document14getSkippedTextENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document11getAttrNameENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document12getAttrValueENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document9getEntityENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node);
XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document12getAttributeENS1_6NodeIdEPKNS0_6StringE(XmlString* result, const XmlHandle* self, XmlNodeId node, const XmlString* name);
int APS5_VABI _ZNK3sce3Xml3Dom8Document11getNodeTypeENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node);
int APS5_VABI _ZNK3sce3Xml3Dom8Document13getEntityTypeENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node);
bool APS5_VABI _ZNK3sce3Xml3Dom8Document13hasChildNodesENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node);
bool APS5_VABI _ZNK3sce3Xml3Dom8Document13hasAttributesENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node);

extern XmlNodeId _ZN3sce3Xml3Dom13invalidNodeIdE;

}
