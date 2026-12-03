#include "prx/libSceXml/src/Node.hpp"

#include "prx/libSceXml/src/Document.hpp"
#include "prx/libSceXml/src/WritableTree.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace XmlDom {

namespace {

constexpr std::uint32_t InvalidNodeType = 0xffffffffu;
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

Generation* GenerationOf(const XmlNode& local, const char* function) {
    if (local.id.first == nullptr) return nullptr;
    auto* generation = static_cast<Generation*>(local.id.first);
    if (!generation->alive) throw std::logic_error(std::string(function) + ": reading a node after its builder parsed again or terminated reads freed memory in 13.42");
    return generation;
}

void WriteNodeId(XmlNodeId* result, XmlNodeId value, const char* function) {
    if (result == nullptr) throw std::invalid_argument(std::string(function) + ": null result");
    if (!CopyOutGuest(result, value, XmlNodeIdFieldsSize)) throw std::logic_error(std::string(function) + ": writing to an unwritable NodeId result");
}

void WriteInvalidNodeId(XmlNodeId* result, const char* function) {
    WriteNodeId(result, XmlNodeId{nullptr, nullptr, 0}, function);
}

void WriteString(XmlString* result, XmlString value, const char* function) {
    if (result == nullptr) throw std::invalid_argument(std::string(function) + ": null result");
    if (!CopyOutGuest(result, value)) throw std::logic_error(std::string(function) + ": writing to an unwritable String result");
}

}

void NodeCreate(XmlNode* self, const XmlNodeId& id) {
    if (self == nullptr) return;
    XmlNode local{};
    local.id.first = id.first;
    local.id.second = id.second;
    local.id.flag = id.flag;
    local.document = id.first;
    local.node = id.second;
    for (int i = 0; i < 3; ++i) local.state[i] = 0;
    if (!CopyOutGuest(self, local, XmlNodeIdFieldsSize)) {
        throw std::logic_error("sce::Xml::Dom::Node::Node: writing to an unwritable Node");
    }
    const auto* srcTail = reinterpret_cast<const std::uint8_t*>(&local) + offsetof(XmlNode, document);
    auto* dstTail = reinterpret_cast<std::uint8_t*>(self) + offsetof(XmlNode, document);
    if (!CopyOutGuest(dstTail, *srcTail, sizeof(XmlNode) - offsetof(XmlNode, document))) {
        throw std::logic_error("sce::Xml::Dom::Node::Node: writing to an unwritable Node");
    }
}

void NodeDestroy(XmlNode*) {
}

std::uint32_t NodeTypeOf(const XmlNode* self) {
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node::getNodeType");
    const Generation* generation = GenerationOf(local, "sce::Xml::Dom::Node::getNodeType");
    if (generation == nullptr) return InvalidNodeType;
    return GenerationNodeType(*generation, local.id);
}

bool NodeHasChildNodes(const XmlNode* self) {
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node::hasChildNodes");
    const Generation* generation = GenerationOf(local, "sce::Xml::Dom::Node::hasChildNodes");
    if (generation == nullptr) return false;
    return GenerationHasChildNodes(*generation, local.id);
}

bool NodeHasAttributes(const XmlNode* self) {
    const XmlNode local = ReadGuestNode(self, "sce::Xml::Dom::Node::hasAttributes");
    const Generation* generation = GenerationOf(local, "sce::Xml::Dom::Node::hasAttributes");
    if (generation == nullptr) return false;
    return GenerationHasAttributes(*generation, local.id);
}

XmlNodeId* NodeAppendChild(XmlNodeId* result, XmlNode* self, XmlNodeId child) {
    constexpr const char* fn = "sce::Xml::Dom::Node::appendChild";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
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
    Generation* generation = GenerationOf(local, fn);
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
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationInsertBefore(*generation, local.id, newChild, refChild), fn);
    return result;
}

XmlString* NodeGetNodeName(XmlString* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getNodeName";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteString(result, XmlString{nullptr, 0}, fn);
        return result;
    }
    const std::uint32_t type = GenerationNodeType(*generation, local.id);
    const StringQuery query = type == NodeTypeAttribute ? StringQuery::AttributeName : StringQuery::NodeName;
    WriteString(result, GenerationQueryString(*generation, query, local.id), fn);
    return result;
}

XmlString* NodeGetNodeValue(XmlString* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getNodeValue";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteString(result, XmlString{nullptr, 0}, fn);
        return result;
    }
    const std::uint32_t type = GenerationNodeType(*generation, local.id);
    if (type == NodeTypeAttribute) {
        WriteString(result, GenerationQueryString(*generation, StringQuery::AttributeValue, local.id), fn);
        return result;
    }
    if (type == NodeTypeText) {
        WriteString(result, GenerationQueryString(*generation, StringQuery::Text, local.id), fn);
        return result;
    }
    if ((~type & 7u) == 0 && type != InvalidNodeType) {
        WriteString(result, GenerationQueryString(*generation, StringQuery::SkippedText, local.id), fn);
        return result;
    }
    WriteString(result, XmlString{nullptr, 0}, fn);
    return result;
}

XmlNodeId* NodeGetFirstChild(XmlNodeId* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getFirstChild";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationQueryNode(*generation, NodeQuery::FirstChild, local.id), fn);
    return result;
}

XmlNodeId* NodeGetLastChild(XmlNodeId* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getLastChild";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationQueryNode(*generation, NodeQuery::LastChild, local.id), fn);
    return result;
}

XmlNodeId* NodeGetNextSibling(XmlNodeId* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getNextSibling";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationQueryNode(*generation, NodeQuery::Sibling, local.id), fn);
    return result;
}

XmlNodeId* NodeGetParentNode(XmlNodeId* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getParentNode";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        WriteInvalidNodeId(result, fn);
        return result;
    }
    WriteNodeId(result, GenerationQueryNode(*generation, NodeQuery::Parent, local.id), fn);
    return result;
}

int NodeGetChildNodes(const XmlNode* self, XmlHandle* list) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getChildNodes";
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) return static_cast<int>(0x80850002);
    return GenerationChildNodes(*generation, local.id, list);
}

int NodeGetAttributes(const XmlNode* self, XmlHandle* list) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getAttributes";
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) return static_cast<int>(0x80850002);
    return GenerationAttributes(*generation, local.id, list);
}

XmlHandle* NodeGetOwnerDocument(XmlHandle* result, const XmlNode* self) {
    constexpr const char* fn = "sce::Xml::Dom::Node::getOwnerDocument";
    if (result == nullptr) throw std::invalid_argument(std::string(fn) + ": null result");
    const XmlNode local = ReadGuestNode(self, fn);
    Generation* generation = GenerationOf(local, fn);
    if (generation == nullptr) {
        const XmlHandle empty{nullptr};
        if (!CopyOutGuest(result, empty)) throw std::logic_error(std::string(fn) + ": unwritable result");
        return result;
    }
    GenerationOwnerDocument(*generation, result);
    return result;
}

}
