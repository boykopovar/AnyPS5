#include "prx/libSceXml/include/Api.hpp"
#include "prx/libSceXml/include/InventoryExports.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

struct TestAllocator {
    XmlMemAllocator base;
    std::vector<void*> blocks;
};

void* APS5_VABI TestAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "allocate receives the user data");
    void* block = std::malloc(size);
    allocator->blocks.push_back(block);
    return block;
}

void APS5_VABI TestDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "deallocate receives the user data");
    std::size_t index = 0;
    while (index < allocator->blocks.size() && allocator->blocks[index] != pointer) ++index;
    Require(index < allocator->blocks.size(), "deallocate receives a live block");
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

void APS5_VABI TestDestroy(XmlMemAllocator*) {}

const XmlMemAllocatorVtable g_testVtable{TestDestroy, TestDestroy, TestAllocate, TestDeallocate};

struct Fixture {
    TestAllocator allocator{};
    XmlInitParameter parameter{};
    XmlHandle initializer{nullptr};
    XmlHandle builder{nullptr};

    Fixture() {
        allocator.base.vtable = &g_testVtable;
        parameter = {&allocator.base, reinterpret_cast<void*>(0x1234), {0, 0}};
        Require(_ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(&initializer, &parameter) == 0, "the initializer starts");
        Require(_ZN3sce3Xml3Dom15DocumentBuilder10initializeEPKNS0_11InitializerE(&builder, &initializer) == 0, "the builder starts");
    }

    ~Fixture() {
        _ZN3sce3Xml3Dom15DocumentBuilder9terminateEv(&builder);
        _ZN3sce3Xml11Initializer9terminateEv(&initializer);
        for (void* block : allocator.blocks) {
            if (block != nullptr) std::free(block);
        }
    }

    int Parse(const char* text) {
        const XmlString string{text, std::strlen(text)};
        return _ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(&builder, &string, true);
    }
};

XmlNodeId Root(const XmlHandle* document) {
    XmlNodeId id{};
    _ZNK3sce3Xml3Dom8Document7getRootEv(&id, document);
    return id;
}

XmlNodeId FirstChild(const XmlHandle* document, XmlNodeId node) {
    XmlNodeId id{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&id, document, node);
    return id;
}

int DocumentType(const XmlHandle* document, XmlNodeId node) {
    return _ZNK3sce3Xml3Dom8Document11getNodeTypeENS1_6NodeIdE(document, node);
}

bool IdIsNull(XmlNodeId node) {
    return node.first == nullptr && node.second == nullptr && node.flag == 0;
}

class GuardedPage {
public:
    char* data = nullptr;
    std::size_t size = 0;
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "allocate two pages");
        DWORD previous = 0;
        Require(VirtualProtect(data + size, size, PAGE_NOACCESS, &previous) != 0, "make the second page inaccessible");
#else
        const auto pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "the page size");
        size = static_cast<std::size_t>(pageSize);
        auto* mapping = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "allocate two pages");
        data = static_cast<char*>(mapping);
        Require(mprotect(data + size, size, PROT_NONE) == 0, "make the second page inaccessible");
#endif
    }
    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size * 2);
#endif
    }
    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;
    char* End(const char* bytes, std::size_t count) {
        char* start = data + size - count;
        std::memcpy(start, bytes, count);
        return start;
    }
};

void TestElement() {
    Fixture f;
    Require(f.Parse("<r a=\"1\"><b/><c>t</c></r>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId root = Root(&document);

    XmlNode node{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&node, root);
    Require(_ZNK3sce3Xml3Dom4Node11isAvailableEv(&node), "a node built from the root is available");
    Require(node.document == root.first && node.node == root.second, "the node keeps the document and the position of the id");
    Require(static_cast<int>(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&node)) == DocumentType(&document, root), "the node type matches the document read");
    Require(_ZNK3sce3Xml3Dom4Node13hasChildNodesEv(&node), "the root has children");
    Require(_ZNK3sce3Xml3Dom4Node13hasAttributesEv(&node), "the root has attributes");

    const XmlNodeId child = FirstChild(&document, root);
    XmlNode childNode{};
    _ZN3sce3Xml3Dom4NodeC2ENS1_6NodeIdE(&childNode, child);
    Require(_ZNK3sce3Xml3Dom4Node11isAvailableEv(&childNode), "a node built from a child is available");
    Require(static_cast<int>(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&childNode)) == DocumentType(&document, child), "a child node type");
    Require(!_ZNK3sce3Xml3Dom4Node13hasChildNodesEv(&childNode) && !_ZNK3sce3Xml3Dom4Node13hasAttributesEv(&childNode), "an empty element");

    XmlNodeId text{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&text, &document, child);
    XmlNodeId next{};
    _ZNK3sce3Xml3Dom8Document10getSiblingENS1_6NodeIdE(&next, &document, child);
    Require(!IdIsNull(next), "the second child exists");
    XmlNode textNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&textNode, FirstChild(&document, next));
    Require(_ZNK3sce3Xml3Dom4Node11isAvailableEv(&textNode), "a text node is available");
    Require(static_cast<int>(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&textNode)) == DocumentType(&document, FirstChild(&document, next)), "a text node type");
    Require(!_ZNK3sce3Xml3Dom4Node13hasChildNodesEv(&textNode) && !_ZNK3sce3Xml3Dom4Node13hasAttributesEv(&textNode), "a text node has neither children nor attributes");

    XmlNodeId attribute{};
    _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(&attribute, &document, root);
    XmlNode attributeNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&attributeNode, attribute);
    Require(_ZNK3sce3Xml3Dom4Node11isAvailableEv(&attributeNode), "an attribute node is available");
    Require(static_cast<int>(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&attributeNode)) == DocumentType(&document, attribute), "an attribute node type");
    Require(!_ZNK3sce3Xml3Dom4Node13hasChildNodesEv(&attributeNode) && !_ZNK3sce3Xml3Dom4Node13hasAttributesEv(&attributeNode), "an attribute node has neither children nor attributes");

    XmlNode copy{};
    _ZN3sce3Xml3Dom4NodeC1ERKS2_(&copy, &node);
    Require(copy.id.first == node.id.first && copy.id.second == node.id.second && copy.id.flag == node.id.flag, "a copy keeps the id");
    Require(copy.document == node.document && copy.node == node.node, "a copy keeps the document and the position");
    Require(static_cast<int>(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&copy)) == DocumentType(&document, root), "a copy answers as the original");
    XmlNode assigned{};
    _ZN3sce3Xml3Dom4NodeaSERKS2_(&assigned, &attributeNode);
    Require(assigned.document == attributeNode.document && assigned.node == attributeNode.node, "assignment copies the handles");
    _ZN3sce3Xml3Dom4NodeD1Ev(&copy);
    _ZN3sce3Xml3Dom4NodeD2Ev(&assigned);
    _ZN3sce3Xml3Dom4NodeD1Ev(&textNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&attributeNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&childNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&node);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

void TestUnwritableStringResults() {
    Fixture f;
    Require(f.Parse("<root a=\"1\">text</root>") == 0, "parse for string result probes");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId rootId = Root(&document);
    XmlNode root{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&root, rootId);
    XmlNodeId textId{};
    _ZNK3sce3Xml3Dom4Node13getFirstChildEv(&textId, &root);
    XmlNode textNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&textNode, textId);
    XmlNodeId attributeId{};
    _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(&attributeId, &document, rootId);
    XmlNode attribute{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&attribute, attributeId);
    XmlNode unavailable{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&unavailable, XmlNodeId{nullptr, nullptr, 0});

    GuardedPage page;
    const XmlString blank{nullptr, 0};
    auto* const writable = reinterpret_cast<XmlString*>(page.End(reinterpret_cast<const char*>(&blank), sizeof(XmlString)));
    auto* const unwritable = reinterpret_cast<XmlString*>(page.data + page.size);
    const auto rejected = [&](auto&& call) {
        bool threw = false;
        try {
            call();
        } catch (const std::logic_error&) {
            threw = true;
        }
        Require(threw, "a string result that cannot be written throws instead of faulting");
    };

    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(writable, &root);
    Require(writable->size == 4 && std::strncmp(writable->buffer, "root", 4) == 0, "Node::getNodeName fills a writable result");
    rejected([&] { _ZNK3sce3Xml3Dom4Node11getNodeNameEv(unwritable, &root); });

    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(writable, &root);
    Require(writable->size == 0, "Node::getNodeValue fills a writable result for an element");
    rejected([&] { _ZNK3sce3Xml3Dom4Node12getNodeValueEv(unwritable, &root); });

    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(writable, &textNode);
    Require(writable->size == 4 && std::strncmp(writable->buffer, "text", 4) == 0, "Node::getNodeValue fills a writable result for a text node");
    rejected([&] { _ZNK3sce3Xml3Dom4Node12getNodeValueEv(unwritable, &textNode); });

    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(writable, &attribute);
    Require(writable->size == 1 && writable->buffer[0] == 'a', "Node::getNodeName fills a writable result for an attribute");
    rejected([&] { _ZNK3sce3Xml3Dom4Node11getNodeNameEv(unwritable, &attribute); });
    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(writable, &attribute);
    Require(writable->size == 1 && writable->buffer[0] == '1', "Node::getNodeValue fills a writable result for an attribute");

    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(writable, &unavailable);
    Require(writable->size == 0, "Node::getNodeName fills a writable result for an unavailable node");
    rejected([&] { _ZNK3sce3Xml3Dom4Node11getNodeNameEv(unwritable, &unavailable); });
    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(writable, &unavailable);
    Require(writable->size == 0, "Node::getNodeValue fills a writable result for an unavailable node");
    rejected([&] { _ZNK3sce3Xml3Dom4Node12getNodeValueEv(unwritable, &unavailable); });

    auto* const unwritableId = reinterpret_cast<XmlNodeId*>(page.data + page.size);
    const auto rejectedNode = [&](auto&& call) {
        bool threw = false;
        try {
            call();
        } catch (const std::logic_error&) {
            threw = true;
        }
        Require(threw, "a NodeId result that cannot be written throws instead of faulting");
    };
    rejectedNode([&] { _ZNK3sce3Xml3Dom4Node13getFirstChildEv(unwritableId, &unavailable); });
    rejectedNode([&] { _ZNK3sce3Xml3Dom4Node12getLastChildEv(unwritableId, &unavailable); });
    rejectedNode([&] { _ZNK3sce3Xml3Dom4Node13getParentNodeEv(unwritableId, &unavailable); });
    rejectedNode([&] { _ZNK3sce3Xml3Dom4Node14getNextSiblingEv(unwritableId, &unavailable); });
    rejectedNode([&] { _ZNK3sce3Xml3Dom4Node13getFirstChildEv(unwritableId, &root); });

    _ZN3sce3Xml3Dom4NodeD1Ev(&unavailable);
    _ZN3sce3Xml3Dom4NodeD1Ev(&attribute);
    _ZN3sce3Xml3Dom4NodeD1Ev(&textNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&root);
    _ZN3sce3Xml3Dom8DocumentD1Ev(&document);
}

void TestUnavailable() {
    XmlNode empty{};
    empty.document = reinterpret_cast<void*>(0x6666);
    empty.node = reinterpret_cast<void*>(0x7777);
    empty.state[0] = 1;
    const XmlNodeId nullId{nullptr, nullptr, 0};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&empty, nullId);
    Require(!_ZNK3sce3Xml3Dom4Node11isAvailableEv(&empty), "a node built from a null id is not available");
    Require(empty.document == nullptr && empty.node == nullptr, "a null id clears both handles");
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&empty) == 0xffffffffu, "a node without a document has no node type");
    Require(!_ZNK3sce3Xml3Dom4Node13hasChildNodesEv(&empty) && !_ZNK3sce3Xml3Dom4Node13hasAttributesEv(&empty), "a node without a document has neither children nor attributes");
    _ZN3sce3Xml3Dom4NodeD1Ev(&empty);

    Fixture f;
    Require(f.Parse("<r/>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId root = Root(&document);

    XmlNode past{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&past, XmlNodeId{root.first, reinterpret_cast<void*>(0xffffffffu), 0});
    bool threw = false;
    try {
        _ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&past);
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw, "a node offset past the document stream throws");
    _ZN3sce3Xml3Dom4NodeD1Ev(&past);

    XmlNode first{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&first, root);
    Require(_ZNK3sce3Xml3Dom4Node13hasChildNodesEv(&first) == false, "an element with no children");
    Require(_ZNK3sce3Xml3Dom4Node13hasAttributesEv(&first) == false, "an element with no attributes");
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&first) != 0xffffffffu, "a live node has a type");

    Require(f.Parse("<s><b/></s>") == 0, "parse again");
    threw = false;
    try {
        _ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&first);
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw, "reading a node after the builder parsed again throws");
    _ZN3sce3Xml3Dom4NodeD1Ev(&first);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);

    XmlHandle orphanDocument{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&orphanDocument, &f.builder);
    XmlNode orphan{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&orphan, Root(&orphanDocument));
    _ZN3sce3Xml3Dom8Document9terminateEv(&orphanDocument);
    Require(f.Parse("<t/>") == 0, "parse after the only document was terminated");
    threw = false;
    try {
        _ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&orphan);
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw, "reading a node whose document and generation are both gone throws");
    _ZN3sce3Xml3Dom4NodeD1Ev(&orphan);
}

using NodeGetter = XmlNodeId* (APS5_VABI*)(XmlNodeId*, const XmlNode*);
using DocumentGetter = XmlNodeId* (APS5_VABI*)(XmlNodeId*, const XmlHandle*, XmlNodeId);

struct Navigation {
    NodeGetter node;
    DocumentGetter document;
    const char* name;
};

const Navigation Navigations[] = {
    {&_ZNK3sce3Xml3Dom4Node13getFirstChildEv, &_ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE, "getFirstChild"},
    {&_ZNK3sce3Xml3Dom4Node12getLastChildEv, &_ZNK3sce3Xml3Dom8Document12getLastChildENS1_6NodeIdE, "getLastChild"},
    {&_ZNK3sce3Xml3Dom4Node14getNextSiblingEv, &_ZNK3sce3Xml3Dom8Document10getSiblingENS1_6NodeIdE, "getNextSibling"},
    {&_ZNK3sce3Xml3Dom4Node13getParentNodeEv, &_ZNK3sce3Xml3Dom8Document9getParentENS1_6NodeIdE, "getParentNode"},
};

bool SameId(XmlNodeId left, XmlNodeId right) {
    return left.first == right.first && left.second == right.second && left.flag == right.flag;
}

std::string Text(XmlString string) {
    return string.buffer == nullptr ? std::string("<null>") : std::string(string.buffer, string.size);
}

std::string NodeName(const XmlNode* node) {
    XmlString result{reinterpret_cast<const char*>(1), 7};
    Require(_ZNK3sce3Xml3Dom4Node11getNodeNameEv(&result, node) == &result, "getNodeName returns its result pointer");
    if (result.buffer == nullptr) Require(result.size == 0, "null getNodeName clears size");
    return Text(result);
}

std::string NodeValue(const XmlNode* node) {
    XmlString result{reinterpret_cast<const char*>(1), 7};
    Require(_ZNK3sce3Xml3Dom4Node12getNodeValueEv(&result, node) == &result, "getNodeValue returns its result pointer");
    if (result.buffer == nullptr) Require(result.size == 0, "null getNodeValue clears size");
    return Text(result);
}

std::string DocumentRead(XmlString* (APS5_VABI* read)(XmlString*, const XmlHandle*, XmlNodeId), const XmlHandle* document, XmlNodeId id) {
    XmlString result{};
    read(&result, document, id);
    return Text(result);
}

using NodeListRead = int (APS5_VABI*)(const XmlNode*, XmlHandle*);
using DocumentListRead = int (APS5_VABI*)(const XmlHandle*, XmlNodeId, XmlHandle*);

const XmlHandle* g_initializer = nullptr;

std::vector<XmlNodeId> Items(const XmlHandle* list) {
    std::vector<XmlNodeId> items;
    const std::uint32_t length = _ZNK3sce3Xml3Dom8NodeList9getLengthEv(list);
    for (std::uint32_t i = 0; i < length; ++i) items.push_back(_ZNK3sce3Xml3Dom8NodeList4itemEj(list, i));
    return items;
}

void CompareLists(const XmlHandle* document, XmlNodeId id, const XmlNode* node, NodeListRead fromNode, DocumentListRead fromDocument, const char* what) {
    XmlHandle nodeList{nullptr};
    XmlHandle documentList{nullptr};
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&nodeList, g_initializer) == 0, "a node list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&documentList, g_initializer) == 0, "a document list starts");
    _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&nodeList, XmlNodeId{reinterpret_cast<void*>(9), reinterpret_cast<void*>(9), 0});
    const int nodeResult = fromNode(node, &nodeList);
    const int documentResult = fromDocument(document, id, &documentList);
    Require(nodeResult == documentResult, what);
    const std::vector<XmlNodeId> left = Items(&nodeList);
    const std::vector<XmlNodeId> right = Items(&documentList);
    Require(left.size() == right.size(), what);
    for (std::size_t i = 0; i < left.size(); ++i) Require(SameId(left[i], right[i]), what);
    _ZN3sce3Xml3Dom8NodeList9terminateEv(&nodeList);
    _ZN3sce3Xml3Dom8NodeList9terminateEv(&documentList);
}

void Visit(const XmlHandle* document, XmlNodeId id, int& visited) {
    if (IdIsNull(id)) return;
    ++visited;
    XmlNode node{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&node, id);
    for (const Navigation& navigation : Navigations) {
        XmlNodeId fromNode{reinterpret_cast<void*>(1), reinterpret_cast<void*>(2), 3};
        XmlNodeId fromDocument{};
        Require(navigation.node(&fromNode, &node) == &fromNode, "a node getter returns its result pointer");
        navigation.document(&fromDocument, document, id);
        Require(SameId(fromNode, fromDocument), navigation.name);
    }
    const int type = DocumentType(document, id);
    std::string name = "<null>";
    std::string value = DocumentRead(&_ZNK3sce3Xml3Dom8Document7getTextENS1_6NodeIdE, document, id);
    if (type == 0) {
        name = "xml";
        value = "version=\"1.0\"";
    } else if (type == 1) {
        name = DocumentRead(&_ZNK3sce3Xml3Dom8Document11getAttrNameENS1_6NodeIdE, document, id);
        value = DocumentRead(&_ZNK3sce3Xml3Dom8Document12getAttrValueENS1_6NodeIdE, document, id);
    } else if (type == 4) {
        name = DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, document, id);
    }
    CompareLists(document, id, &node, &_ZNK3sce3Xml3Dom4Node13getChildNodesEPNS1_8NodeListE, &_ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE, "getChildNodes matches the document read");
    CompareLists(document, id, &node, &_ZNK3sce3Xml3Dom4Node13getAttributesEPNS1_8NodeListE, &_ZNK3sce3Xml3Dom8Document13getAttributesENS1_6NodeIdEPNS1_8NodeListE, "getAttributes matches the document read");
    Require(NodeName(&node) == name, "getNodeName follows the node type");
    Require(NodeValue(&node) == value, "getNodeValue follows the node type");
    XmlNodeId attribute{};
    _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(&attribute, document, id);
    Visit(document, attribute, visited);
    XmlNodeId child{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&child, document, id);
    while (!IdIsNull(child)) {
        Visit(document, child, visited);
        XmlNodeId next{};
        _ZNK3sce3Xml3Dom8Document10getSiblingENS1_6NodeIdE(&next, document, child);
        child = next;
    }
    _ZN3sce3Xml3Dom4NodeD1Ev(&node);
}

void TestNavigation() {
    Fixture f;
    g_initializer = &f.initializer;
    Require(f.Parse("<r a=\"1\" b=\"2\"><x>one<y z=\"3\"/>two</x><!-- c --><w/>tail</r>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    int visited = 0;
    XmlNodeId docRoot{};
    _ZNK3sce3Xml3Dom8Document10getDocRootEv(&docRoot, &document);
    Visit(&document, docRoot, visited);
    Visit(&document, Root(&document), visited);
    Require(visited >= 10, "the walk reaches every node");

    XmlNode declaration{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&declaration, docRoot);
    Require(NodeName(&declaration) == "xml" && NodeValue(&declaration) == "version=\"1.0\"", "the document node reads as the XML declaration");
    const XmlNodeId root = Root(&document);
    XmlNode element{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&element, root);
    Require(NodeName(&element) == "r", "an element node name");
    XmlNodeId attributeId{};
    _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(&attributeId, &document, root);
    XmlNode attribute{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&attribute, attributeId);
    Require(NodeName(&attribute) == "a" && NodeValue(&attribute) == "1", "an attribute node name and value");
    XmlNode text{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&text, FirstChild(&document, FirstChild(&document, root)));
    Require(NodeValue(&text) == "one", "a text node value");

    XmlNode empty{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&empty, XmlNodeId{nullptr, nullptr, 0});
    for (const Navigation& navigation : Navigations) {
        XmlNodeId result{reinterpret_cast<void*>(1), reinterpret_cast<void*>(2), 3};
        navigation.node(&result, &empty);
        Require(IdIsNull(result), "a node without a document has no relatives");
        Require(NodeName(&empty) == "<null>" && NodeValue(&empty) == "<null>", "a node without a document has no name or value");
        XmlHandle list{nullptr};
        Require(_ZNK3sce3Xml3Dom4Node13getChildNodesEPNS1_8NodeListE(&empty, nullptr) == static_cast<int>(0x80850003), "a null list is refused first");
        Require(_ZNK3sce3Xml3Dom4Node13getChildNodesEPNS1_8NodeListE(&empty, &list) == static_cast<int>(0x80850002), "a node without a document has no child list");
        Require(_ZNK3sce3Xml3Dom4Node13getAttributesEPNS1_8NodeListE(&empty, nullptr) == static_cast<int>(0x80850003), "a null attribute list is refused first");
        Require(_ZNK3sce3Xml3Dom4Node13getAttributesEPNS1_8NodeListE(&empty, &list) == static_cast<int>(0x80850002), "a node without a document has no attribute list");
        bool threw = false;
        try {
            navigation.node(nullptr, &empty);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw, "a null result throws");
        threw = false;
        try {
            navigation.node(&result, nullptr);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw, "a null node throws");
    }

    XmlNode stale{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&stale, Root(&document));
    Require(f.Parse("<s/>") == 0, "parse again");
    for (const Navigation& navigation : Navigations) {
        XmlNodeId result{};
        bool threw = false;
        try {
            navigation.node(&result, &stale);
        } catch (const std::logic_error&) {
            threw = true;
        }
        Require(threw, "reading a relative after the builder parsed again throws");
        XmlString string{};
        threw = false;
        try {
            _ZNK3sce3Xml3Dom4Node11getNodeNameEv(&string, &stale);
        } catch (const std::logic_error&) {
            threw = true;
        }
        Require(threw, "reading a name after the builder parsed again throws");
    }
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

}


std::string AsString(XmlString value) {
    if (value.buffer == nullptr || value.size == 0) return {};
    return std::string(value.buffer, value.size);
}

XmlString MakeStr(const char* text) {
    return XmlString{text, std::strlen(text)};
}

void TestTraversalAndOwnerDocument() {
    Fixture f;
    Require(f.Parse("<root a=\"1\" b=\"two\"><first/><mid>hello</mid><last/></root>") == 0, "parse traversal");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId rootId = Root(&document);

    XmlNode root{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&root, rootId);

    XmlString name{};
    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(&name, &root);
    Require(AsString(name) == "root", "root getNodeName");
    XmlString val{};
    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(&val, &root);
    Require(val.buffer == nullptr && val.size == 0, "element getNodeValue is empty");

    XmlNodeId firstId{};
    _ZNK3sce3Xml3Dom4Node13getFirstChildEv(&firstId, &root);
    XmlNodeId lastId{};
    _ZNK3sce3Xml3Dom4Node12getLastChildEv(&lastId, &root);
    XmlNode first{};
    XmlNode last{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&first, firstId);
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&last, lastId);
    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(&name, &first);
    Require(AsString(name) == "first", "first child name");
    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(&name, &last);
    Require(AsString(name) == "last", "last child name");

    XmlNodeId midId{};
    _ZNK3sce3Xml3Dom4Node14getNextSiblingEv(&midId, &first);
    XmlNode mid{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&mid, midId);
    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(&name, &mid);
    Require(AsString(name) == "mid", "next sibling name");

    XmlNodeId afterLast{};
    _ZNK3sce3Xml3Dom4Node14getNextSiblingEv(&afterLast, &last);
    Require(IdIsNull(afterLast), "last sibling has no next sibling");

    XmlNodeId parentOfMid{};
    _ZNK3sce3Xml3Dom4Node13getParentNodeEv(&parentOfMid, &mid);
    Require(parentOfMid.first == rootId.first && parentOfMid.second == rootId.second, "getParentNode returns root");

    XmlNodeId textId{};
    _ZNK3sce3Xml3Dom4Node13getFirstChildEv(&textId, &mid);
    XmlNode textNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&textNode, textId);
    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(&val, &textNode);
    Require(AsString(val) == "hello", "text node getNodeValue");

    XmlHandle children{nullptr};
    _ZN3sce3Xml3Dom8NodeListC1Ev(&children);
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&children, &f.initializer) == 0, "init children list");
    Require(_ZNK3sce3Xml3Dom4Node13getChildNodesEPNS1_8NodeListE(&root, &children) == 0, "Node::getChildNodes");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&children) == 3, "Node::getChildNodes length");

    XmlHandle attrs{nullptr};
    _ZN3sce3Xml3Dom8NodeListC1Ev(&attrs);
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&attrs, &f.initializer) == 0, "init attrs list");
    Require(_ZNK3sce3Xml3Dom4Node13getAttributesEPNS1_8NodeListE(&root, &attrs) == 0, "Node::getAttributes");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&attrs) == 2, "Node::getAttributes length");

    const XmlNodeId secondAttrId = _ZNK3sce3Xml3Dom8NodeList4itemEj(&attrs, 1);
    XmlNode secondAttr{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&secondAttr, secondAttrId);
    _ZNK3sce3Xml3Dom4Node11getNodeNameEv(&name, &secondAttr);
    _ZNK3sce3Xml3Dom4Node12getNodeValueEv(&val, &secondAttr);
    Require(AsString(name) == "b" && AsString(val) == "two", "attribute node name and value");

    XmlHandle owner{nullptr};
    _ZNK3sce3Xml3Dom4Node16getOwnerDocumentEv(&owner, &mid);
    Require(_ZNK3sce3Xml3Dom8Document11isAvailableEv(&owner), "getOwnerDocument returns available document");
    XmlNodeId ownerRoot{};
    _ZNK3sce3Xml3Dom8Document7getRootEv(&ownerRoot, &owner);
    Require(ownerRoot.first == rootId.first && ownerRoot.second == rootId.second, "owner document points to same tree");

    XmlNodeId readOnlyAppend{};
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&readOnlyAppend, &root, firstId);
    Require(IdIsNull(readOnlyAppend), "appendChild on read-only node fails");
    Require(_ZNK3sce3Xml3Dom8Document9getStatusEv(&document) == static_cast<int>(0x80850202), "read-only error recorded on document");

    _ZN3sce3Xml3Dom8DocumentD1Ev(&owner);
    _ZN3sce3Xml3Dom8NodeListD1Ev(&attrs);
    _ZN3sce3Xml3Dom8NodeListD1Ev(&children);
    _ZN3sce3Xml3Dom4NodeD1Ev(&secondAttr);
    _ZN3sce3Xml3Dom4NodeD1Ev(&textNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&mid);
    _ZN3sce3Xml3Dom4NodeD1Ev(&last);
    _ZN3sce3Xml3Dom4NodeD1Ev(&first);
    _ZN3sce3Xml3Dom4NodeD1Ev(&root);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

void TestWritableNodeMutations() {
    Fixture f;
    XmlHandle doc{nullptr};
    _ZN3sce3Xml3Dom8DocumentC1Ev(&doc);
    Require(_ZN3sce3Xml3Dom8Document10initializeEPKNS0_11InitializerE(&doc, &f.initializer) == 0, "init writable doc");

    XmlNodeId docRootId{};
    _ZNK3sce3Xml3Dom8Document10getDocRootEv(&docRootId, &doc);
    XmlNode docRoot{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&docRoot, docRootId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&docRoot) == 0u && NodeName(&docRoot) == "xml", "writable docRoot type 0 and xml name");

    const XmlString rootName = MakeStr("items");
    const XmlString aName = MakeStr("a");
    const XmlString bName = MakeStr("b");
    const XmlString cName = MakeStr("c");
    const XmlString txtStr = MakeStr("42");

    XmlNodeId rootId{};
    _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(&rootId, &doc, &rootName, nullptr, nullptr);
    XmlNode root{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&root, rootId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&root) == 5u && DocumentType(&doc, rootId) == 5, "unattached created root has type 5");
    Require(NodeName(&root) == "<null>", "unattached created root element getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, rootId) == "items", "unattached created root element document getNodeName");
    Require(NodeValue(&root) == "<null>", "unattached created root element getNodeValue is null");

    XmlNodeId appendedRoot{};
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&appendedRoot, &docRoot, rootId);
    Require(appendedRoot.second == rootId.second, "appendChild root onto docRoot");

    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&root) == 5u && DocumentType(&doc, rootId) == 5, "created root has type 5");
    Require(NodeName(&root) == "<null>", "created root element getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, rootId) == "items", "created root element document getNodeName");
    Require(NodeValue(&root) == "<null>", "created root element getNodeValue is null");

    XmlNodeId aId{};
    XmlNodeId bId{};
    XmlNodeId cId{};
    XmlNodeId textId{};
    _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(&aId, &doc, &aName, nullptr, nullptr);
    _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(&bId, &doc, &bName, nullptr, nullptr);
    _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(&cId, &doc, &cName, nullptr, nullptr);
    _ZN3sce3Xml3Dom8Document14createTextNodeEPKNS0_6StringE(&textId, &doc, &txtStr);

    XmlNodeId res{};
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&res, &root, aId);
    Require(res.second == aId.second, "append a");
    _ZN3sce3Xml3Dom4Node12insertBeforeENS1_6NodeIdES3_(&res, &root, cId, XmlNodeId{nullptr, nullptr, 0});
    Require(res.second == cId.second, "insertBefore with null refChild appends c");
    _ZN3sce3Xml3Dom4Node12insertBeforeENS1_6NodeIdES3_(&res, &root, bId, cId);
    Require(res.second == bId.second, "insertBefore b before c");

    XmlNode bNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&bNode, bId);
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&res, &bNode, textId);
    Require(res.second == textId.second, "append text to b");
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&bNode) == 5u, "created child element has type 5");
    Require(NodeName(&bNode) == "<null>", "created child element getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, bId) == "b", "created child element document getNodeName");
    Require(NodeValue(&bNode) == "<null>", "created child element getNodeValue is null");

    const XmlString dName = MakeStr("d");
    XmlNodeId dId{};
    _ZN3sce3Xml3Dom8Document15addElementChildENS1_6NodeIdEPKNS0_6StringEPKNS0_13AttributeListES6_(&dId, &doc, rootId, &dName, nullptr, nullptr);
    XmlNode dNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&dNode, dId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&dNode) == 5u && DocumentType(&doc, dId) == 5, "addElementChild has type 5");
    Require(NodeName(&dNode) == "<null>", "addElementChild getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, dId) == "d", "addElementChild document getNodeName");
    Require(NodeValue(&dNode) == "<null>", "addElementChild getNodeValue is null");
    _ZN3sce3Xml3Dom4NodeD1Ev(&dNode);
    _ZN3sce3Xml3Dom8Document11removeChildENS1_6NodeIdES3_(&res, &doc, dId, rootId);
    Require(res.second == dId.second, "removeChild returns d");
    Require(_ZN3sce3Xml3Dom8Document13recurseDeleteENS1_6NodeIdE(&doc, dId) == 0, "recurseDelete d");

    XmlSerializeParameter param{0, 0, 0};
    XmlString xml{};
    Require(_ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(&doc, &param, &xml) == 0, "serialize after insertBefore");
    Require(AsString(xml) == "<items><a/><b>42</b><c/></items>", "serialized order matches a, b, c");

    _ZN3sce3Xml3Dom4Node12insertBeforeENS1_6NodeIdES3_(&res, &root, bId, bId);
    Require(res.second == bId.second, "insertBefore self preserves node and succeeds");
    Require(_ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(&doc, &param, &xml) == 0, "serialize after self insertBefore");
    Require(AsString(xml) == "<items><a/><b>42</b><c/></items>", "serialized order unchanged after self insertBefore");

    const XmlString attrName = MakeStr("k");
    const XmlString attrVal = MakeStr("v");
    Require(_ZN3sce3Xml3Dom8Document12setAttributeENS1_6NodeIdEPKNS0_6StringES6_(&doc, rootId, &attrName, &attrVal) == 0, "set attribute on root");
    XmlNodeId attrId{};
    _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(&attrId, &doc, rootId);
    XmlNodeId attrRefRes{};
    _ZN3sce3Xml3Dom4Node12insertBeforeENS1_6NodeIdES3_(&attrRefRes, &root, bId, attrId);
    Require(IdIsNull(attrRefRes), "insertBefore attribute refChild fails");
    Require(_ZNK3sce3Xml3Dom8Document9getStatusEv(&doc) == static_cast<int>(0x80850201), "attribute refChild sets DomNodeNotFound");
    _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(&attrRefRes, &root, attrId);
    Require(IdIsNull(attrRefRes) && _ZNK3sce3Xml3Dom8Document9getStatusEv(&doc) == static_cast<int>(0x80850201), "removeChild rejects an attribute without detaching it");
    Require(_ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(&doc, &param, &xml) == 0, "serialize after failed attribute refChild");
    Require(AsString(xml) == "<items k=\"v\"><a/><b>42</b><c/></items>", "failed attribute refChild leaves child attached");

    XmlNodeId cycleRes{};
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&cycleRes, &bNode, rootId);
    Require(IdIsNull(cycleRes), "cannot append ancestor as child");
    Require(_ZNK3sce3Xml3Dom8Document9getStatusEv(&doc) == static_cast<int>(0x80850003), "cycle sets invalid parameter status");

    XmlNodeId removed{};
    _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(&removed, &root, bId);
    Require(removed.second == bId.second, "removeChild returns removed node");
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&bNode) == 5u, "detached element keeps type 5");
    Require(NodeName(&bNode) == "<null>", "detached element getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, bId) == "b", "detached element document getNodeName");
    Require(NodeValue(&bNode) == "<null>", "detached element getNodeValue is null");
    Require(_ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(&doc, &param, &xml) == 0, "serialize after removeChild");
    Require(AsString(xml) == "<items k=\"v\"><a/><c/></items>", "serialized order after removing b");

    XmlNodeId missingRemove{};
    _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(&missingRemove, &root, bId);
    Require(IdIsNull(missingRemove), "removing already detached child returns null");
    Require(_ZNK3sce3Xml3Dom8Document9getStatusEv(&doc) == static_cast<int>(0x80850201), "missing child sets DomNodeNotFound");

    Require(_ZN3sce3Xml3Dom8Document13recurseDeleteENS1_6NodeIdE(&doc, bId) == 0, "recurseDelete b");
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&bNode) == 0xffffffffu, "deleted element has invalid node type");
    Require(NodeName(&bNode) == "<null>", "deleted element getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, bId) == "<null>", "deleted element document getNodeName is null");
    _ZN3sce3Xml3Dom4NodeD1Ev(&bNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&root);
    _ZN3sce3Xml3Dom4NodeD1Ev(&docRoot);
    _ZN3sce3Xml3Dom8DocumentD1Ev(&doc);
}

void TestSetWritableNodeNames() {
    Fixture f;
    Require(f.Parse("<root a=\"1\"><x>old</x></root>") == 0, "parse before setWritable");
    XmlHandle doc{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&doc, &f.builder);
    XmlNodeId docRootId{};
    _ZN3sce3Xml3Dom8Document11setWritableEv(&docRootId, &doc);
    Require(!IdIsNull(docRootId), "setWritable returns docRoot");

    XmlNode docRoot{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&docRoot, docRootId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&docRoot) == 0u, "converted docRoot has type 0");
    Require(NodeName(&docRoot) == "xml" && NodeValue(&docRoot) == "version=\"1.0\"", "converted docRoot name and value");

    const XmlNodeId rootId = Root(&doc);
    XmlNode root{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&root, rootId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&root) == 4u, "parsed root keeps type 4");
    Require(NodeName(&root) == "root" && DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, rootId) == "root", "converted type 4 element name");
    Require(NodeValue(&root) == "<null>", "converted type 4 element value");

    XmlNodeId attrId{};
    _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(&attrId, &doc, rootId);
    XmlNode attr{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&attr, attrId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&attr) == 1u, "converted attribute keeps type 1");
    Require(NodeName(&attr) == "a" && NodeValue(&attr) == "1", "converted attribute name and value");

    XmlNode textNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&textNode, FirstChild(&doc, FirstChild(&doc, rootId)));
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&textNode) == 8u, "converted text node keeps type 8");
    Require(NodeName(&textNode) == "<null>" && NodeValue(&textNode) == "old", "converted text node name and value");

    const XmlString addedName = MakeStr("added");
    XmlNodeId addedId{};
    _ZN3sce3Xml3Dom8Document15addElementChildENS1_6NodeIdEPKNS0_6StringEPKNS0_13AttributeListES6_(&addedId, &doc, rootId, &addedName, nullptr, nullptr);
    XmlNode addedNode{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&addedNode, addedId);
    Require(_ZNK3sce3Xml3Dom4Node11getNodeTypeEv(&addedNode) == 5u && DocumentType(&doc, addedId) == 5, "added element after setWritable has type 5");
    Require(NodeName(&addedNode) == "<null>", "added type 5 element getNodeName is null");
    Require(DocumentRead(&_ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE, &doc, addedId) == "added", "added type 5 element document getNodeName");
    Require(NodeValue(&addedNode) == "<null>", "added type 5 element value is null");

    _ZN3sce3Xml3Dom4NodeD1Ev(&addedNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&textNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&attr);
    _ZN3sce3Xml3Dom4NodeD1Ev(&root);
    _ZN3sce3Xml3Dom4NodeD1Ev(&docRoot);
    _ZN3sce3Xml3Dom8DocumentD1Ev(&doc);
}

int main() {
    TestElement();
    TestUnwritableStringResults();
    TestUnavailable();
    TestNavigation();
    TestTraversalAndOwnerDocument();
    TestWritableNodeMutations();
    TestSetWritableNodeNames();
    std::puts("guest_xml_node: all checks passed");
    return 0;
}
