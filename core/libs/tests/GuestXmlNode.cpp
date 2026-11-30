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

    const XmlString rootName = MakeStr("items");
    const XmlString aName = MakeStr("a");
    const XmlString bName = MakeStr("b");
    const XmlString cName = MakeStr("c");
    const XmlString txtStr = MakeStr("42");

    XmlNodeId rootId{};
    _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(&rootId, &doc, &rootName, nullptr, nullptr);
    XmlNodeId appendedRoot{};
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&appendedRoot, &docRoot, rootId);
    Require(appendedRoot.second == rootId.second, "appendChild root onto docRoot");

    XmlNode root{};
    _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(&root, rootId);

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
    Require(_ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(&doc, &param, &xml) == 0, "serialize after failed attribute refChild");
    Require(AsString(xml) == "<items k=\"v\"><a/><b>42</b><c/></items>", "failed attribute refChild leaves child attached");

    XmlNodeId cycleRes{};
    _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(&cycleRes, &bNode, rootId);
    Require(IdIsNull(cycleRes), "cannot append ancestor as child");
    Require(_ZNK3sce3Xml3Dom8Document9getStatusEv(&doc) == static_cast<int>(0x80850003), "cycle sets invalid parameter status");

    XmlNodeId removed{};
    _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(&removed, &root, bId);
    Require(removed.second == bId.second, "removeChild returns removed node");
    Require(_ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(&doc, &param, &xml) == 0, "serialize after removeChild");
    Require(AsString(xml) == "<items k=\"v\"><a/><c/></items>", "serialized order after removing b");

    XmlNodeId missingRemove{};
    _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(&missingRemove, &root, bId);
    Require(IdIsNull(missingRemove), "removing already detached child returns null");
    Require(_ZNK3sce3Xml3Dom8Document9getStatusEv(&doc) == static_cast<int>(0x80850201), "missing child sets DomNodeNotFound");

    _ZN3sce3Xml3Dom8Document13recurseDeleteENS1_6NodeIdE(&doc, bId);
    _ZN3sce3Xml3Dom4NodeD1Ev(&bNode);
    _ZN3sce3Xml3Dom4NodeD1Ev(&root);
    _ZN3sce3Xml3Dom4NodeD1Ev(&docRoot);
    _ZN3sce3Xml3Dom8DocumentD1Ev(&doc);
}

int main() {
    TestElement();
    TestUnavailable();
    TestTraversalAndOwnerDocument();
    TestWritableNodeMutations();
    std::puts("guest_xml_node: all checks passed");
    return 0;
}
