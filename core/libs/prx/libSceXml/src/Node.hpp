#pragma once

#include "prx/libSceXml/include/Api.hpp"
#include "prx/libSceXml/src/Document.hpp"

#include <cstdint>

namespace XmlDom {

void NodeCreate(XmlNode* self, const XmlNodeId& id);
void NodeDestroy(XmlNode* self);
std::uint32_t NodeTypeOf(const XmlNode* self);
bool NodeHasChildNodes(const XmlNode* self);
bool NodeHasAttributes(const XmlNode* self);
XmlNodeId* NodeRelative(XmlNodeId* result, const XmlNode* self, NodeQuery query, const char* function);
XmlString* NodeName(XmlString* result, const XmlNode* self, const char* function);
XmlString* NodeValue(XmlString* result, const XmlNode* self, const char* function);
int NodeChildNodes(const XmlNode* self, XmlHandle* list);
int NodeAttributes(const XmlNode* self, XmlHandle* list);

XmlNodeId* NodeAppendChild(XmlNodeId* result, XmlNode* self, XmlNodeId child);
XmlNodeId* NodeRemoveChild(XmlNodeId* result, XmlNode* self, XmlNodeId child);
XmlNodeId* NodeInsertBefore(XmlNodeId* result, XmlNode* self, XmlNodeId newChild, XmlNodeId refChild);
XmlHandle* NodeGetOwnerDocument(XmlHandle* result, const XmlNode* self);

}
