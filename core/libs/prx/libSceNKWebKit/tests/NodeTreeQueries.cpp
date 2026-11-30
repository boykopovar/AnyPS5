#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <source_location>
#include <stdexcept>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using NKWebKit::WebCoreAbi::ContainerNode;
using NKWebKit::WebCoreAbi::Node;
using NKWebKit::WebCoreAbi::TreeScope;

constexpr std::uint32_t IsContainerNode = 1u << 2;
constexpr std::uint32_t IsElement = 1u << 3;
constexpr std::uint32_t IsDocumentNode = 1u << 7;
constexpr std::uint32_t IsShadowRoot = 1u << 9;
constexpr std::uint32_t IsConnected = 1u << 10;
constexpr std::uint32_t IsInShadowTree = 1u << 11;

constexpr std::size_t ShadowRootHostOffset = 184;
constexpr std::size_t WeakPtrImplPointerOffset = 8;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "node tree query check failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename Fn>
void ThrowsInvalidArgument(Fn&& fn, int testErrno = EAGAIN, std::source_location location = std::source_location::current()) {
    errno = testErrno;
    bool caught = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Require(caught, location);
    Require(errno == testErrno, location);
}

class GuardedMapping {
    unsigned char* base;
    std::size_t pageSize;

public:
    GuardedMapping() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedMapping() {
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(base, pageSize * 2) == 0);
#endif
    }

    GuardedMapping(const GuardedMapping&) = delete;
    GuardedMapping& operator=(const GuardedMapping&) = delete;

    unsigned char* GuardPage() const {
        return base + pageSize;
    }
};

struct Scope {
    ContainerNode* rootNode;
    void* documentScope;
    Scope* parentTreeScope;
};

struct WeakImpl {
    std::uint32_t refCount;
    std::uint32_t padding;
    Node* pointer;
};
static_assert(offsetof(WeakImpl, pointer) == WeakPtrImplPointerOffset);

struct alignas(8) ShadowRootObject {
    unsigned char bytes[ShadowRootHostOffset + 8];

    ContainerNode* AsNode() { return reinterpret_cast<ContainerNode*>(bytes); }
    void SetHost(WeakImpl* impl) { std::memcpy(bytes + ShadowRootHostOffset, &impl, sizeof(impl)); }
};

struct Tree {
    std::deque<ContainerNode> containers;
    std::deque<Node> leaves;
    std::deque<Scope> scopes;
    std::deque<ShadowRootObject> shadowRoots;
    std::deque<WeakImpl> weakImpls;

    ContainerNode* Container(ContainerNode* parent, Scope* scope, std::uint32_t flags = IsElement) {
        ContainerNode& node = containers.emplace_back();
        node = {};
        node.nodeFlags = IsContainerNode | flags;
        node.treeScope = scope;
        Attach(parent, &node);
        return &node;
    }

    Node* Leaf(ContainerNode* parent, Scope* scope, std::uint32_t flags = 0) {
        Node& node = leaves.emplace_back();
        node = {};
        node.nodeFlags = flags;
        node.treeScope = scope;
        Attach(parent, &node);
        return &node;
    }

    Scope* NewScope(ContainerNode* root) {
        Scope& scope = scopes.emplace_back();
        scope = {root, nullptr, nullptr};
        if (root) root->treeScope = &scope;
        return &scope;
    }

    ContainerNode* Document(Scope** scopeOut) {
        ContainerNode* document = Container(nullptr, nullptr, IsDocumentNode | IsConnected);
        *scopeOut = NewScope(document);
        return document;
    }

    ContainerNode* AttachShadow(Node* host, Scope** scopeOut, WeakImpl** implOut = nullptr) {
        ShadowRootObject& object = shadowRoots.emplace_back();
        std::memset(object.bytes, 0, sizeof(object.bytes));
        ContainerNode* root = object.AsNode();
        root->nodeFlags = IsContainerNode | IsShadowRoot | IsInShadowTree | (host->nodeFlags & IsConnected);
        WeakImpl& impl = weakImpls.emplace_back();
        impl = {1, 0, host};
        object.SetHost(&impl);
        *scopeOut = NewScope(root);
        if (implOut) *implOut = &impl;
        return root;
    }

    static void Attach(ContainerNode* parent, Node* child) {
        if (!parent) return;
        child->parentNode = parent;
        child->previous = parent->lastChild;
        if (parent->lastChild) parent->lastChild->next = child;
        else parent->firstChild = child;
        parent->lastChild = child;
    }
};

std::uint32_t Index(const Node* node) {
    return _ZNK7WebCore4Node16computeNodeIndexEv(node);
}

std::uint32_t Count(const ContainerNode* node) {
    return _ZNK7WebCore13ContainerNode15countChildNodesEv(node);
}

bool IsDescendantOf(const Node* node, const Node* other) {
    return _ZNK7WebCore4Node14isDescendantOfERKS0_(node, other);
}

bool Contains(const Node* node, const Node* other) {
    return _ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(node, other);
}

Node* ShadowHost(const Node* node) {
    return _ZNK7WebCore4Node10shadowHostEv(node);
}

Node* AncestorNode(const Scope* scope, Node* node) {
    return _ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(reinterpret_cast<const TreeScope*>(scope), node);
}

Node* AncestorElement(const Scope* scope, Node* element) {
    return _ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE(reinterpret_cast<const TreeScope*>(scope), element);
}

void TestIndexAndCount() {
    Tree tree;
    ContainerNode* parent = tree.Container(nullptr, nullptr);
    Require(Count(parent) == 0);

    Node* first = tree.Leaf(parent, nullptr);
    ContainerNode* second = tree.Container(parent, nullptr);
    Node* third = tree.Leaf(parent, nullptr);
    tree.Leaf(second, nullptr);

    Require(Index(parent) == 0);
    Require(Index(first) == 0);
    Require(Index(second) == 1);
    Require(Index(third) == 2);
    Require(Count(parent) == 3);
    Require(Count(second) == 1);

    ContainerNode unflagged{};
    unflagged.firstChild = first;
    Require(Count(&unflagged) == 3);
}

void TestIsDescendantOf() {
    Tree tree;
    Scope* documentScope = nullptr;
    ContainerNode* document = tree.Document(&documentScope);
    ContainerNode* body = tree.Container(document, documentScope, IsElement | IsConnected);
    ContainerNode* section = tree.Container(body, documentScope, IsElement | IsConnected);
    Node* text = tree.Leaf(section, documentScope, IsConnected);

    Require(IsDescendantOf(text, section));
    Require(IsDescendantOf(text, body));
    Require(IsDescendantOf(section, body));
    Require(!IsDescendantOf(body, section));
    Require(!IsDescendantOf(section, section));
    Require(!IsDescendantOf(text, text));

    Require(IsDescendantOf(text, document));
    Require(IsDescendantOf(body, document));
    Require(!IsDescendantOf(document, document));
    text->nodeFlags &= ~IsConnected;
    Require(!IsDescendantOf(text, document));
    text->nodeFlags |= IsConnected;

    Scope* otherScope = nullptr;
    ContainerNode* otherDocument = tree.Document(&otherScope);
    Require(!IsDescendantOf(text, otherDocument));

    ContainerNode* empty = tree.Container(body, documentScope, IsElement | IsConnected);
    Require(!IsDescendantOf(text, empty));
    Node leafWithLink{};
    leafWithLink.nodeFlags = IsConnected;
    Node child{};
    child.nodeFlags = IsConnected;
    child.parentNode = reinterpret_cast<ContainerNode*>(&leafWithLink);
    Require(!IsDescendantOf(&child, &leafWithLink));

    ContainerNode* detached = tree.Container(nullptr, documentScope);
    Node* detachedChild = tree.Leaf(detached, documentScope);
    Require(IsDescendantOf(detachedChild, detached));
    detachedChild->nodeFlags |= IsConnected;
    Require(!IsDescendantOf(detachedChild, detached));
}

void TestShadowTrees() {
    Tree tree;
    Scope* documentScope = nullptr;
    ContainerNode* document = tree.Document(&documentScope);
    ContainerNode* host = tree.Container(document, documentScope, IsElement | IsConnected);
    Node* lightChild = tree.Leaf(host, documentScope, IsConnected);

    Scope* shadowScope = nullptr;
    WeakImpl* hostImpl = nullptr;
    ContainerNode* shadowRoot = tree.AttachShadow(host, &shadowScope, &hostImpl);
    ContainerNode* inner = tree.Container(shadowRoot, shadowScope, IsElement | IsConnected | IsInShadowTree);
    Node* innerText = tree.Leaf(inner, shadowScope, IsConnected | IsInShadowTree);

    Scope* nestedScope = nullptr;
    ContainerNode* nestedRoot = tree.AttachShadow(inner, &nestedScope);
    Node* nestedText = tree.Leaf(nestedRoot, nestedScope, IsConnected | IsInShadowTree);

    Require(ShadowHost(innerText) == host);
    Require(ShadowHost(inner) == host);
    Require(ShadowHost(shadowRoot) == host);
    Require(ShadowHost(nestedText) == inner);
    Require(ShadowHost(host) == nullptr);
    Require(ShadowHost(lightChild) == nullptr);
    Require(ShadowHost(document) == nullptr);

    Require(Contains(host, innerText));
    Require(Contains(document, nestedText));
    Require(Contains(inner, nestedText));
    Require(Contains(shadowRoot, innerText));
    Require(Contains(innerText, innerText));
    Require(!Contains(innerText, host));
    Require(!Contains(lightChild, innerText));
    Require(!Contains(host, nullptr));
    Require(Contains(nullptr, nullptr) == false);

    Require(AncestorNode(documentScope, nestedText) == host);
    Require(AncestorNode(shadowScope, nestedText) == inner);
    Require(AncestorNode(nestedScope, nestedText) == nestedText);
    Require(AncestorNode(documentScope, lightChild) == lightChild);
    Require(AncestorNode(shadowScope, lightChild) == nullptr);
    Require(AncestorNode(documentScope, nullptr) == nullptr);
    Require(AncestorElement(documentScope, inner) == host);
    Require(AncestorElement(shadowScope, inner) == inner);
    Require(AncestorElement(nestedScope, host) == nullptr);

    Scope* otherScope = nullptr;
    ContainerNode* otherDocument = tree.Document(&otherScope);
    ContainerNode* stranger = tree.Container(otherDocument, otherScope, IsElement | IsConnected);
    Require(AncestorNode(documentScope, stranger) == nullptr);
    Require(AncestorElement(documentScope, stranger) == nullptr);

    hostImpl->pointer = nullptr;
    Require(ShadowHost(innerText) == nullptr);
    Require(!Contains(host, innerText));
    Require(Contains(shadowRoot, innerText));
    Require(AncestorNode(documentScope, innerText) == nullptr);
    hostImpl->pointer = host;

    ShadowRootObject& object = *reinterpret_cast<ShadowRootObject*>(shadowRoot);
    object.SetHost(nullptr);
    Require(ShadowHost(innerText) == nullptr);
    Require(!Contains(document, innerText));
    object.SetHost(hostImpl);
    Require(ShadowHost(innerText) == host);
}

void TestGuestPointerValidation() {
    auto* unmapped = reinterpret_cast<Node*>(std::uintptr_t{0x1});
    Scope scope{};

    ThrowsInvalidArgument([] { Index(nullptr); }, EAGAIN);
    ThrowsInvalidArgument([&] { Index(unmapped); }, EINVAL);
    ThrowsInvalidArgument([] { Count(nullptr); }, ENOMEM);
    ThrowsInvalidArgument([&] { Count(reinterpret_cast<ContainerNode*>(unmapped)); }, EFAULT);
    ThrowsInvalidArgument([] { ShadowHost(nullptr); }, EAGAIN);
    ThrowsInvalidArgument([&] { ShadowHost(unmapped); }, EINVAL);
    ThrowsInvalidArgument([&] { IsDescendantOf(nullptr, unmapped); }, ENOMEM);
    ThrowsInvalidArgument([&] { Contains(nullptr, unmapped); }, EFAULT);
    ThrowsInvalidArgument([&] { AncestorNode(&scope, unmapped); }, EAGAIN);
    ThrowsInvalidArgument([&] { AncestorElement(&scope, unmapped); }, EINVAL);

    Node node{};
    node.treeScope = reinterpret_cast<TreeScope*>(unmapped);
    errno = EBUSY;
    Require(AncestorNode(reinterpret_cast<const Scope*>(unmapped), &node) == &node);
    Require(errno == EBUSY);
    Require(Contains(&node, &node));

    Node sibling{};
    sibling.previous = unmapped;
    Node last{};
    last.previous = &sibling;
    ThrowsInvalidArgument([&] { Index(&last); }, ENOMEM);

    GuardedMapping mapping;
    auto* noAccess = reinterpret_cast<Node*>(mapping.GuardPage());
    ThrowsInvalidArgument([&] { Index(noAccess); }, EFAULT);
    ThrowsInvalidArgument([&] { ShadowHost(noAccess); }, EAGAIN);

    auto* boundary = reinterpret_cast<Node*>(mapping.GuardPage() - offsetof(Node, previous) - sizeof(Node*));
    std::memset(boundary, 0, offsetof(Node, previous) + sizeof(Node*));
    errno = EBUSY;
    Require(Index(boundary) == 0);
    Require(errno == EBUSY);
}

}

int main() {
    TestIndexAndCount();
    TestIsDescendantOf();
    TestShadowTrees();
    TestGuestPointerValidation();
    std::puts("node tree queries tests passed");
    return 0;
}
