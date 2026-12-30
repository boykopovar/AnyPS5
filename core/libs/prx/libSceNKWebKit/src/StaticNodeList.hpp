#pragma once

#include "prx/libSceNKWebKit/src/NodeAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace NKWebKit::WebCoreAbi {

struct StaticNodeList;

struct NodeListVtable {
    void (APS5_VABI* destroy)(StaticNodeList*);
    void (APS5_VABI* destroyAndFree)(StaticNodeList*);
    std::uint32_t (APS5_VABI* length)(const void*);
    Node* (APS5_VABI* item)(const StaticNodeList*, std::uint32_t);
    bool (APS5_VABI* isLiveNodeList)(const StaticNodeList*);
    bool (APS5_VABI* isChildNodeList)(const StaticNodeList*);
    bool (APS5_VABI* isEmptyNodeList)(const StaticNodeList*);
    std::size_t (APS5_VABI* memoryCost)(const StaticNodeList*);
};

struct StaticNodeList {
    const NodeListVtable* vtable;
    void* wrapper;
    std::uint32_t refCount;
    WtfAbi::Vector<Node*> nodes;
};

static_assert(sizeof(NodeListVtable) == 0x40);
static_assert(offsetof(StaticNodeList, wrapper) == 0x8);
static_assert(offsetof(StaticNodeList, refCount) == 0x10);
static_assert(offsetof(StaticNodeList, nodes) == 0x18);
static_assert(sizeof(StaticNodeList) == 0x28);

}

namespace NKWebKit::Dom {

WebCoreAbi::StaticNodeList* CreateStaticNodeList(const std::vector<WebCoreAbi::Element*>& elements);
void ReleaseNodes(WebCoreAbi::StaticNodeList& list);

}
