#pragma once

#include "prx/libSceXml/include/Api.hpp"

#include <cstdint>

namespace XmlDom {

void NodeCreate(XmlNode* self, const XmlNodeId& id);
void NodeDestroy(XmlNode* self);
std::uint32_t NodeTypeOf(const XmlNode* self);
bool NodeHasChildNodes(const XmlNode* self);
bool NodeHasAttributes(const XmlNode* self);

XmlNodeId* NodeAppendChild(XmlNodeId* result, XmlNode* self, XmlNodeId child);
XmlNodeId* NodeRemoveChild(XmlNodeId* result, XmlNode* self, XmlNodeId child);
XmlNodeId* NodeInsertBefore(XmlNodeId* result, XmlNode* self, XmlNodeId newChild, XmlNodeId refChild);

XmlString* NodeGetNodeName(XmlString* result, const XmlNode* self);
XmlString* NodeGetNodeValue(XmlString* result, const XmlNode* self);
XmlNodeId* NodeGetFirstChild(XmlNodeId* result, const XmlNode* self);
XmlNodeId* NodeGetLastChild(XmlNodeId* result, const XmlNode* self);
XmlNodeId* NodeGetNextSibling(XmlNodeId* result, const XmlNode* self);
XmlNodeId* NodeGetParentNode(XmlNodeId* result, const XmlNode* self);
int NodeGetChildNodes(const XmlNode* self, XmlHandle* list);
int NodeGetAttributes(const XmlNode* self, XmlHandle* list);
XmlHandle* NodeGetOwnerDocument(XmlHandle* result, const XmlNode* self);

}
