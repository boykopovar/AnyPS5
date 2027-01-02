#include "prx/libSceXml/src/Node.hpp"

#include "prx/libSceXml/src/Document.hpp"
#include "prx/libSceXml/src/NodeList.hpp"

#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace XmlDom {

namespace {

constexpr std::uint32_t InvalidNodeType = 0xffffffff;

Generation* GenerationOf(const XmlNode* self) {
    if (self->id.first == nullptr) return nullptr;
    Generation* generation = static_cast<Generation*>(self->id.first);
    if (!generation->alive) throw std::logic_error("sce::Xml::Dom::Node: reading a node after its builder parsed again or terminated reads freed memory in 13.42");
    return generation;
}

constexpr std::size_t XmlNodeIdFieldsSize = offsetof(XmlNodeId, flag) + sizeof(std::uint8_t);

template <typename T>
bool CopyInGuest(T& destination, const T* source, std::size_t bytes = sizeof(T)) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&destination, source, bytes);
    errno = savedErrno;
    return copied;
}

template <typename T>
bool CopyOutGuest(T* destination, const T& source, std::size_t bytes = sizeof(T)) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &source, bytes);
    errno = savedErrno;
    return copied;
}

XmlNode ReadGuestNode(const XmlNode* self, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
    XmlNode local{};
    if (!CopyInGuest(local, self)) throw std::logic_error(std::string(function) + ": reading an unreadable Node");
    return local;
}

void WriteNodeId(XmlNodeId* result, XmlNodeId value, const char* function) {
    if (result == nullptr) throw std::invalid_argument(std::string(function) + ": null result");
    if (!CopyOutGuest(result, value, XmlNodeIdFieldsSize)) throw std::logic_error(std::string(function) + ": writing to an unwritable NodeId result");
}

void WriteInvalidNodeId(XmlNodeId* result, const char* function) {
    WriteNodeId(result, XmlNodeId{nullptr, nullptr, 0}, function);
}

}

void NodeCreate(XmlNode* self, const XmlNodeId& id) {
    XmlNode local{};
    local.id.first = id.first;
    local.id.second = id.second;
    local.id.flag = id.flag;
    local.document = id.first;
    local.node = id.second;
    const int savedErrno = errno;
    const bool wroteHead = GuestCopyOut_nid_no_patch(self, &local, XmlNodeIdFieldsSize);
    const auto* srcTail = reinterpret_cast<const std::uint8_t*>(&local) + offsetof(XmlNode, document);
    auto* dstTail = reinterpret_cast<std::uint8_t*>(self) + offsetof(XmlNode, document);
    const bool wroteTail = wroteHead && GuestCopyOut_nid_no_patch(dstTail, srcTail, sizeof(XmlNode) - offsetof(XmlNode, document));
    errno = savedErrno;
    if (!wroteTail) throw std::logic_error("sce::Xml::Dom::Node: writing to an unwritable Node");
}

void NodeDestroy(XmlNode*) {
}

std::uint32_t NodeTypeOf(const XmlNode* self) {
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node::getNodeType");
    const Generation* generation = GenerationOf(&local);
    if (generation == nullptr) return InvalidNodeType;
    return GenerationNodeType(*generation, local.id);
}

bool NodeHasChildNodes(const XmlNode* self) {
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node::hasChildNodes");
    const Generation* generation = GenerationOf(&local);
    if (generation == nullptr) return false;
    return GenerationHasChildNodes(*generation, local.id);
}

bool NodeHasAttributes(const XmlNode* self) {
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node::hasAttributes");
    const Generation* generation = GenerationOf(&local);
    if (generation == nullptr) return false;
    return GenerationHasAttributes(*generation, local.id);
}

XmlNodeId* NodeRelative(XmlNodeId* result, const XmlNode* self, NodeQuery query, const char* function) {
    if (self == nullptr || result == nullptr) throw std::invalid_argument("sce::Xml::Dom::Node: null object");
    const XmlNode local = ReadGuestNode(self, function);
    if (local.document == nullptr) {
        WriteInvalidNodeId(result, function);
        return result;
    }
    Generation* generation = static_cast<Generation*>(local.document);
    if (!generation->alive) throw std::logic_error("sce::Xml::Dom::Node: reading a node after its builder parsed again or terminated reads freed memory in 13.42");
    return GenerationNode(result, *generation, query, local.id, function);
}

namespace {

constexpr std::uint32_t DeclarationNode = 0;
constexpr std::uint32_t AttributeNode = 1;
constexpr std::uint32_t ElementNode = 4;
constexpr char DeclarationName[] = "xml";
constexpr char DeclarationValue[] = "version=\"1.0\"";

Generation* LiveGeneration(XmlString* result, const XmlNode& local) {
    if (result == nullptr) throw std::invalid_argument("sce::Xml::Dom::Node: null object");
    if (local.document == nullptr) return nullptr;
    Generation* generation = static_cast<Generation*>(local.document);
    if (!generation->alive) throw std::logic_error("sce::Xml::Dom::Node: reading a node after its builder parsed again or terminated reads freed memory in 13.42");
    return generation;
}

XmlString* SetConstant(XmlString* result, const char* text, std::size_t size, const char* function) {
    return WriteResultString(result, text, size, function);
}

}

XmlString* NodeName(XmlString* result, const XmlNode* self, const char* function) {
    if (self == nullptr || result == nullptr) throw std::invalid_argument("sce::Xml::Dom::Node: null object");
    const XmlNode local = ReadGuestNode(self, function);
    Generation* generation = LiveGeneration(result, local);
    if (generation == nullptr) return SetConstant(result, nullptr, 0, function);
    switch (GenerationNodeType(*generation, local.id)) {
    case DeclarationNode: return SetConstant(result, DeclarationName, sizeof(DeclarationName) - 1, function);
    case ElementNode: return GenerationString(result, *generation, StringQuery::NodeName, local.id, function);
    case AttributeNode: return GenerationString(result, *generation, StringQuery::AttributeName, local.id, function);
    default: return SetConstant(result, nullptr, 0, function);
    }
}

XmlString* NodeValue(XmlString* result, const XmlNode* self, const char* function) {
    if (self == nullptr || result == nullptr) throw std::invalid_argument("sce::Xml::Dom::Node: null object");
    const XmlNode local = ReadGuestNode(self, function);
    Generation* generation = LiveGeneration(result, local);
    if (generation == nullptr) return SetConstant(result, nullptr, 0, function);
    switch (GenerationNodeType(*generation, local.id)) {
    case DeclarationNode: return SetConstant(result, DeclarationValue, sizeof(DeclarationValue) - 1, function);
    case AttributeNode: return GenerationString(result, *generation, StringQuery::AttributeValue, local.id, function);
    default: return GenerationString(result, *generation, StringQuery::Text, local.id, function);
    }
}

namespace {

constexpr int NodeListMissing = static_cast<int>(0x80850003);
constexpr int NodeWithoutDocument = static_cast<int>(0x80850002);

int FillNodeList(const XmlNode* self, XmlHandle* list, int (*fill)(Generation&, XmlNodeId, XmlHandle*)) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Dom::Node: null object");
    if (list == nullptr) return NodeListMissing;
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node");
    if (local.document == nullptr) return NodeWithoutDocument;
    XmlHandle localList{};
    if (!CopyInGuest(localList, list)) throw std::logic_error("sce::Xml::Dom::Node: reading an unreadable NodeList");
    if (localList.impl == nullptr) return ListNotInitialized;
    Generation* generation = static_cast<Generation*>(local.document);
    if (!generation->alive) throw std::logic_error("sce::Xml::Dom::Node: reading a node after its builder parsed again or terminated reads freed memory in 13.42");
    return fill(*generation, local.id, list);
}

}

int NodeChildNodes(const XmlNode* self, XmlHandle* list) {
    return FillNodeList(self, list, &GenerationChildren);
}

int NodeAttributes(const XmlNode* self, XmlHandle* list) {
    return FillNodeList(self, list, &GenerationAttributes);
}

XmlNodeId* NodeAppendChild(XmlNodeId* result, XmlNode* self, XmlNodeId child) {
    constexpr const char* fn = "sce::Xml::Dom::Node::appendChild";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(&local);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationAppendChild(*generation, local.id, child), fn);
    return result;
}

XmlNodeId* NodeRemoveChild(XmlNodeId* result, XmlNode* self, XmlNodeId child) {
    constexpr const char* fn = "sce::Xml::Dom::Node::removeChild";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(&local);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationRemoveChild(*generation, local.id, child), fn);
    return result;
}

XmlNodeId* NodeInsertBefore(XmlNodeId* result, XmlNode* self, XmlNodeId newChild, XmlNodeId refChild) {
    constexpr const char* fn = "sce::Xml::Dom::Node::insertBefore";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(&local);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationInsertBefore(*generation, local.id, newChild, refChild), fn);
    return result;
}

XmlHandle* NodeGetOwnerDocument(XmlHandle* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getOwnerDocument";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(&local);
    if (generation == nullptr) {
        const XmlHandle empty{nullptr};
        if (!CopyOutGuest(result, empty)) throw std::logic_error(std::string(fn) + ": unwritable result");
        return result;
    }
    GenerationOwnerDocument(*generation, result);
    return result;
}

}
