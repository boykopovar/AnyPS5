#include "prx/libSceXml/include/Api.hpp"
#include "prx/libSceXml/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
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
    std::size_t first = 0;
    std::string log;
    std::size_t calls = 0;
    std::size_t failAt = SIZE_MAX;
};

std::size_t CountLiveBlocks(const TestAllocator& allocator) {
    std::size_t live = 0;
    for (void* block : allocator.blocks) {
        if (block != nullptr) ++live;
    }
    return live;
}

void* APS5_VABI TestAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "allocate receives the user data");
    if (allocator->calls++ == allocator->failAt) return nullptr;
    allocator->log += "a" + std::to_string(size) + " ";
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
    allocator->log += "f" + std::to_string(static_cast<long long>(index) - static_cast<long long>(allocator->first)) + " ";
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

    void Mark() {
        allocator.log.clear();
        allocator.first = allocator.blocks.size();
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

std::string Name(const XmlHandle* document, XmlNodeId node) {
    XmlString name{};
    _ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE(&name, document, node);
    return name.buffer != nullptr ? std::string(name.buffer, name.size) : std::string("<null>");
}

std::string AttributeName(const XmlHandle* document, XmlNodeId node) {
    XmlString name{};
    _ZNK3sce3Xml3Dom8Document11getAttrNameENS1_6NodeIdE(&name, document, node);
    return name.buffer != nullptr ? std::string(name.buffer, name.size) : std::string("<null>");
}

std::string AttributeValue(const XmlHandle* document, XmlNodeId node) {
    XmlString value{};
    _ZNK3sce3Xml3Dom8Document12getAttrValueENS1_6NodeIdE(&value, document, node);
    return value.buffer != nullptr ? std::string(value.buffer, value.size) : std::string("<null>");
}

bool IsNull(XmlNodeId node) {
    return node.first == nullptr && node.second == nullptr && node.flag == 0;
}

int Start(XmlHandle* list, XmlHandle* initializer) {
    _ZN3sce3Xml3Dom8NodeListC1Ev(list);
    return _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(list, initializer);
}

void TestLifecycle() {
    Fixture f;
    XmlHandle list{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml3Dom8NodeListC1Ev(&list);
    Require(list.impl == nullptr && !_ZNK3sce3Xml3Dom8NodeList11isAvailableEv(&list), "a constructed list is not available");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0 && IsNull(_ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)), "a constructed list is empty");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, XmlNodeId{}) == static_cast<int>(0x80850002), "inserting into a list that was never initialized");
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&list, nullptr) == static_cast<int>(0x80850002), "a null initializer");
    f.Mark();
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "the list starts");
    Require(f.allocator.log == "a72 ", "the list allocates its block through the initializer's allocator");
    Require(list.impl != nullptr && _ZNK3sce3Xml3Dom8NodeList11isAvailableEv(&list), "an initialized list is available");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "a new list is empty");
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0x00850003, "initializing a running list");
    Require(_ZN3sce3Xml3Dom8NodeList5clearEv(&list) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "clearing an empty list");
    f.Mark();
    Require(_ZN3sce3Xml3Dom8NodeList9terminateEv(&list) == 0 && list.impl == nullptr && f.allocator.log == "f-1 ", "terminating the list frees its block");
    Require(_ZN3sce3Xml3Dom8NodeList9terminateEv(&list) == static_cast<int>(0x80850002), "terminating a stopped list");
    Require(!_ZNK3sce3Xml3Dom8NodeList11isAvailableEv(&list) && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "a stopped list is empty");
}

void TestItems() {
    Fixture f;
    Require(f.Parse("<r a=\"1\"><b/><c>t</c></r>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId root = Root(&document);
    XmlNodeId child{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&child, &document, root);

    XmlHandle list{nullptr};
    Require(Start(&list, &f.initializer) == 0, "the list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, root) == 0, "insertLast");
    Require(_ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(&list, child) == 0, "insertFirst");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 2, "two items");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "b", "insertFirst puts the item first");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeListixEj(&list, 1)) == "r", "insertLast appends and operator[] reads");
    Require(IsNull(_ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 2)) && IsNull(_ZNK3sce3Xml3Dom8NodeListixEj(&list, 2)), "an index past the end");
    Require(_ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(&list, child) == 0, "removing a stored item");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 1 && Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "r", "the remaining item");
    Require(_ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(&list, child) == static_cast<int>(0x80850201), "removing an item that is not stored");
    Require(_ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(&list, child) == 0 && _ZN3sce3Xml3Dom8NodeList5clearEv(&list) == 0, "clearing a list with items");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0 && IsNull(_ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)), "a cleared list is empty");

    _ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(&list, root);
    _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, child);
    f.Mark();
    XmlHandle copy{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&copy, &list);
    Require(f.allocator.log == "a72 ", "a copy allocates its own block");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&copy) == 2 && Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&copy, 0)) == "r", "a copy holds the same items");
    Require(_ZN3sce3Xml3Dom8NodeList5clearEv(&copy) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 2, "clearing a copy leaves the source alone");
    _ZN3sce3Xml3Dom8NodeListD1Ev(&copy);
    Require(copy.impl == nullptr, "the copy is destroyed");
    XmlHandle emptyCopy{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&emptyCopy, &copy);
    Require(emptyCopy.impl == nullptr, "a copy of a destroyed list is empty");
    _ZN3sce3Xml3Dom8NodeListD1Ev(&list);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

void TestDocumentLists() {
    Fixture f;
    Require(f.Parse("<r a=\"1\"><b/><c>t</c></r>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId root = Root(&document);

    XmlHandle list{nullptr};
    _ZN3sce3Xml3Dom8NodeListC1Ev(&list);
    Require(_ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(&document, root, &list) == static_cast<int>(0x80850002), "filling a list that was never initialized");
    Require(Start(&list, &f.initializer) == 0, "the list starts");

    Require(_ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(&document, root, &list) == 0, "the children");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 2, "two children");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "b" && Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 1)) == "c", "the children in document order");

    Require(_ZNK3sce3Xml3Dom8Document13getAttributesENS1_6NodeIdEPNS1_8NodeListE(&document, root, &list) == 0, "the attributes");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 1, "one attribute");
    Require(AttributeName(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "a" && AttributeValue(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "1", "the attribute item");

    XmlNodeId child{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&child, &document, root);
    Require(_ZNK3sce3Xml3Dom8Document13getAttributesENS1_6NodeIdEPNS1_8NodeListE(&document, child, &list) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "a node without attributes replaces the list with nothing");

    const XmlString c{"c", 1};
    Require(_ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, root, &c, &list) == 0, "elements by tag name");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 1 && Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "c", "the matching element");
    const XmlString r{"r", 1};
    Require(_ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, root, &r, &list) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "the starting node is not one of its own descendants");
    const XmlString missing{"z", 1};
    Require(_ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, root, &missing, &list) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "a name that matches nothing");
    Require(_ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, root, nullptr, &list) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 0, "a null name");
    const XmlString unreadableName{reinterpret_cast<const char*>(0x10), std::size_t{1} << 40};
    const auto missingCalls = NotImplementedCalls_nid_no_patch();
    bool refusedName = false;
    errno = 71;
    try {
        _ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, root, &unreadableName, &list);
    } catch (const GuestFaultError& error) {
        refusedName = std::string_view(error.what()).starts_with("_ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE ");
    }
    Require(refusedName && errno == 71 && NotImplementedCalls_nid_no_patch() == missingCalls, "a huge unreadable name faults at the export");

    const XmlString wholeDocument{"b", 1};
    XmlNodeId docRoot{};
    _ZNK3sce3Xml3Dom8Document10getDocRootEv(&docRoot, &document);
    Require(_ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, docRoot, &wholeDocument, &list) == 0 && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 1, "searching from the document node");
    bool refusedDescriptor = false;
    try {
        _ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(&document, docRoot, reinterpret_cast<const XmlString*>(0x10), &list);
    } catch (const std::logic_error&) {
        refusedDescriptor = true;
    }
    Require(refusedDescriptor && _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 1, "an unreadable descriptor leaves the list intact");

    XmlHandle emptyDocument{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml3Dom8DocumentC1Ev(&emptyDocument);
    Require(_ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(&emptyDocument, root, &list) == static_cast<int>(0x80850002), "filling from an empty document");
    bool threw = false;
    try {
        _ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(&document, root, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "filling a null list throws");
    _ZN3sce3Xml3Dom8NodeListD1Ev(&list);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

class GuardedPage {
    char* allocation;
    std::size_t size;
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        allocation = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "allocate pages");
        DWORD previous;
        Require(VirtualProtect(allocation + size, size, PAGE_NOACCESS, &previous) != 0, "protect page");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "page size");
        size = static_cast<std::size_t>(page);
        void* mapped = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "allocate pages");
        allocation = static_cast<char*>(mapped);
        Require(mprotect(allocation + size, size, PROT_NONE) == 0, "protect page");
#endif
        char value = 0;
        Require(!GuestCopyIn_nid_no_patch(&value, allocation + size, 1), "the guard page is unreadable");
    }
    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(allocation, 0, MEM_RELEASE);
#else
        munmap(allocation, size * 2);
#endif
    }
    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;
    char* Start() { return allocation; }
    char* End() { return allocation + size; }
    void ProtectReadOnly() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(allocation, size, PAGE_READONLY, &previous) != 0, "protect page read-only");
#else
        Require(mprotect(allocation, size, PROT_READ) == 0, "protect page read-only");
#endif
        char value = 0;
        Require(GuestCopyIn_nid_no_patch(&value, allocation, 1), "the read-only page is readable");
        Require(!GuestWritable_nid_no_patch(allocation, 1), "the read-only page is not writable");
    }
    void ProtectReadWrite() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(allocation, size, PAGE_READWRITE, &previous) != 0, "protect page read-write");
#else
        Require(mprotect(allocation, size, PROT_READ | PROT_WRITE) == 0, "protect page read-write");
#endif
        Require(GuestWritable_nid_no_patch(allocation, 1), "the read-write page is writable");
    }
};

template <typename Fn>
void ExpectLogicError(Fn&& fn, const char* what) {
    bool threw = false;
    errno = EINVAL;
    try {
        fn();
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(errno == EINVAL, what);
    Require(threw, what);
}

struct ReadOnlyBlockAllocator {
    XmlMemAllocator base;
    void* block = nullptr;
    bool deallocated = false;
};

void* APS5_VABI ReadOnlyBlockAllocate(XmlMemAllocator* self, std::size_t, void*) {
    return reinterpret_cast<ReadOnlyBlockAllocator*>(self)->block;
}

void APS5_VABI ReadOnlyBlockDeallocate(XmlMemAllocator* self, void* pointer, void*) {
    auto* allocator = reinterpret_cast<ReadOnlyBlockAllocator*>(self);
    Require(pointer == allocator->block, "rollback deallocates the allocated block");
    allocator->deallocated = true;
}

const XmlMemAllocatorVtable g_readOnlyBlockVtable{TestDestroy, TestDestroy, ReadOnlyBlockAllocate, ReadOnlyBlockDeallocate};

struct StaticBlockAllocator {
    XmlMemAllocator base;
    alignas(void*) std::uint8_t storage[72]{};
    bool deallocated = false;
};

void* APS5_VABI StaticBlockAllocate(XmlMemAllocator* self, std::size_t, void*) {
    return reinterpret_cast<StaticBlockAllocator*>(self)->storage;
}

void APS5_VABI StaticBlockDeallocate(XmlMemAllocator* self, void* pointer, void*) {
    auto* allocator = reinterpret_cast<StaticBlockAllocator*>(self);
    Require(pointer == allocator->storage, "static allocator deallocates its storage");
    allocator->deallocated = true;
}

const XmlMemAllocatorVtable g_staticBlockVtable{TestDestroy, TestDestroy, StaticBlockAllocate, StaticBlockDeallocate};

struct ProtectOnAllocateAllocator {
    XmlMemAllocator base;
    GuardedPage* page = nullptr;
    alignas(void*) std::uint8_t storage[72]{};
    bool deallocated = false;
};

void* APS5_VABI ProtectOnAllocate(XmlMemAllocator* self, std::size_t, void*) {
    auto* allocator = reinterpret_cast<ProtectOnAllocateAllocator*>(self);
    allocator->page->ProtectReadOnly();
    return allocator->storage;
}

void APS5_VABI ProtectOnDeallocate(XmlMemAllocator* self, void* pointer, void*) {
    auto* allocator = reinterpret_cast<ProtectOnAllocateAllocator*>(self);
    Require(pointer == allocator->storage, "post-allocate rollback deallocates the allocated block");
    allocator->deallocated = true;
}

const XmlMemAllocatorVtable g_protectOnAllocateVtable{TestDestroy, TestDestroy, ProtectOnAllocate, ProtectOnDeallocate};

bool Same(XmlNodeId left, XmlNodeId right) {
    return left.first == right.first && left.second == right.second && left.flag == right.flag;
}

XmlNodeId Find(const XmlHandle* list, const char* name) {
    const XmlString string{name, std::strlen(name)};
    return _ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(list, &string);
}

void TestFindByName() {
    Fixture f;
    Require(f.Parse("<r k=\"v\"><b/><c>t</c><b x=\"1\"/>tail</r>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId root = Root(&document);

    XmlHandle list{nullptr};
    _ZN3sce3Xml3Dom8NodeListC1Ev(&list);
    Require(Find(&list, "b").first == nullptr && Find(&list, "b").second == nullptr, "an uninitialized list finds nothing");
    Require(Start(&list, &f.initializer) == 0, "the list starts");
    Require(Find(&list, "b").first == nullptr, "an empty list finds nothing");
    Require(_ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(&document, root, &list) == 0, "the children");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 4, "four children");

    Require(Same(Find(&list, "b"), _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)), "the first of two matching elements");
    Require(Same(Find(&list, "c"), _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 1)), "a later element");
    const XmlNodeId missing = Find(&list, "z");
    Require(missing.first == nullptr && missing.second == nullptr && missing.flag == 0, "no match gives the null node id");
    Require(Find(&list, "").first == nullptr && Find(&list, "bb").first == nullptr, "only an exact name matches");
    const XmlString longer{"c-and-more", 1};
    Require(Same(_ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(&list, &longer), XmlNodeId{nullptr, nullptr, 0}), "the name is compared up to its terminator, not its size");
    const XmlString cWithSize{"c", 0};
    Require(Same(_ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(&list, &cWithSize), _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 1)), "a zero size does not matter either");

    _ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(&list, XmlNodeId{nullptr, nullptr, 0});
    Require(Same(Find(&list, "b"), _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 1)), "a null item is skipped");

    bool threw = false;
    try {
        _ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(&list, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "a null name throws");
    threw = false;
    const XmlString nullBuffer{nullptr, 0};
    try {
        _ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(&list, &nullBuffer);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "a null name buffer throws");
    GuardedPage guarded;
    std::memcpy(guarded.End() - 2, "bb", 2);
    const XmlString runsIntoGuard{guarded.End() - 2, 2};
    threw = false;
    try {
        _ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(&list, &runsIntoGuard);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "a name that runs into unreadable memory throws instead of matching as empty");

    Require(_ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(&document, root, &list) == 0, "the children again");
    Require(f.Parse("<s/>") == 0, "parse again");
    threw = false;
    try {
        Find(&list, "b");
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw, "searching nodes of a stale document throws");
    _ZN3sce3Xml3Dom8NodeListD1Ev(&list);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

void TestRemoveFirstDuplicate() {
    Fixture f;
    Require(f.Parse("<r a=\"1\"><b/><c>t</c></r>") == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, &f.builder);
    const XmlNodeId root = Root(&document);
    XmlNodeId first{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&first, &document, root);
    XmlNodeId last{};
    _ZNK3sce3Xml3Dom8Document12getLastChildENS1_6NodeIdE(&last, &document, root);

    XmlHandle list{nullptr};
    Require(Start(&list, &f.initializer) == 0, "the list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, root) == 0, "insert A");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, first) == 0, "insert B");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, root) == 0, "insert A again");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&list, last) == 0, "insert C");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 4, "four items");

    Require(_ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(&list, root) == 0, "remove first A");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 3, "three items remain");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "b", "first item is B");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 1)) == "r", "second item is A");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 2)) == "c", "third item is C");

    Require(_ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(&list, root) == 0, "remove second A");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 2, "two items remain");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 0)) == "b", "first item is B");
    Require(Name(&document, _ZNK3sce3Xml3Dom8NodeList4itemEj(&list, 1)) == "c", "second item is C");

    Require(_ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(&list, root) == static_cast<int>(0x80850201), "third removal reports not found");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&list) == 2, "list unchanged after not found");

    _ZN3sce3Xml3Dom8NodeListD1Ev(&list);
    _ZN3sce3Xml3Dom8Document9terminateEv(&document);
}

void TestGuestHandleSafety() {
    Fixture f;
    GuardedPage guarded;
    auto* unreadableHandle = reinterpret_cast<XmlHandle*>(guarded.End());
    auto* straddlingHandle = reinterpret_cast<XmlHandle*>(guarded.End() - sizeof(XmlHandle) / 2);
    XmlHandle writableList{nullptr};
    const XmlHandle badParamInit{guarded.End()};
    const XmlNodeId sampleNode{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};

    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(unreadableHandle, &f.initializer); }, "initialize rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(straddlingHandle, &f.initializer); }, "initialize rejects straddling self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&writableList, unreadableHandle); }, "initialize rejects unreadable initializer");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&writableList, &badParamInit); }, "initialize rejects unreadable XmlInitParameter");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(unreadableHandle, &writableList); }, "copy rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&writableList, unreadableHandle); }, "copy rejects unreadable other");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList9terminateEv(unreadableHandle); }, "terminate rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListD1Ev(unreadableHandle); }, "destroy rejects unreadable self");
    ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList11isAvailableEv(unreadableHandle); }, "isAvailable rejects unreadable self");
    ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList9getLengthEv(unreadableHandle); }, "getLength rejects unreadable self");
    ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList4itemEj(unreadableHandle, 0); }, "item rejects unreadable self");
    ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeListixEj(unreadableHandle, 0); }, "operator[] rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList5clearEv(unreadableHandle); }, "clear rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(unreadableHandle, sampleNode); }, "insertFirst rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(unreadableHandle, sampleNode); }, "insertLast rejects unreadable self");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(unreadableHandle, sampleNode); }, "removeItem rejects unreadable self");

    Require(Start(&writableList, &f.initializer) == 0, "writable list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&writableList, sampleNode) == 0, "insert item before self-copy");
    void* const selfCopyImpl = writableList.impl;
    const std::size_t liveBeforeSelfCopy = CountLiveBlocks(f.allocator);
    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&writableList, &writableList);
    Require(writableList.impl == selfCopyImpl, "self-copy preserves impl");
    Require(CountLiveBlocks(f.allocator) == liveBeforeSelfCopy, "self-copy allocates no extra block");
    Require(_ZNK3sce3Xml3Dom8NodeList11isAvailableEv(&writableList), "self-copy keeps list available");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&writableList) == 1, "self-copy preserves item count");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&writableList, 0), sampleNode), "self-copy preserves stored item");

    const XmlHandle unreadableBlockHandle{guarded.End()};
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList5clearEv(const_cast<XmlHandle*>(&unreadableBlockHandle)); }, "clear rejects unreadable block pointer");

    GuardedPage readOnlyPage;
    auto* guestList = reinterpret_cast<XmlHandle*>(readOnlyPage.Start());
    *guestList = XmlHandle{nullptr};
    readOnlyPage.ProtectReadOnly();

    const std::size_t baselineLive = CountLiveBlocks(f.allocator);
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(guestList, &f.initializer); }, "initialize on read-only self throws");
    Require(CountLiveBlocks(f.allocator) == baselineLive, "initialize on read-only self leaks zero blocks");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(guestList, &writableList); }, "copy to read-only self throws");
    Require(CountLiveBlocks(f.allocator) == baselineLive, "copy to read-only self leaks zero blocks");

    GuardedPage blockPage;
    blockPage.ProtectReadOnly();
    ReadOnlyBlockAllocator roBlockAlloc{};
    roBlockAlloc.base.vtable = &g_readOnlyBlockVtable;
    roBlockAlloc.block = blockPage.Start();
    XmlInitParameter roBlockParam{&roBlockAlloc.base, nullptr, {0, 0}};
    XmlHandle roBlockInit{&roBlockParam};
    XmlHandle targetList{nullptr};
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(&targetList, &roBlockInit); }, "initialize rolls back unwritable 72-byte block");
    Require(roBlockAlloc.deallocated, "unwritable 72-byte block is deallocated on rollback");
    Require(targetList.impl == nullptr, "target handle remains null after block rollback");

    readOnlyPage.ProtectReadWrite();
    Require(_ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(guestList, &f.initializer) == 0, "initialize succeeds once writable");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(guestList, sampleNode) == 0, "insert item into guest handle");
    void* const liveImpl = guestList->impl;
    const std::size_t liveWithGuestList = CountLiveBlocks(f.allocator);
    Require(liveWithGuestList == baselineLive + 1, "one new live block allocated");
    readOnlyPage.ProtectReadOnly();

    const XmlHandle emptyHandle{nullptr};
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(guestList, guestList); }, "self-copy on read-only live self throws");
    Require(CountLiveBlocks(f.allocator) == liveWithGuestList, "self-copy on read-only live self leaks zero blocks");
    Require(guestList->impl == liveImpl, "self-copy on read-only live self leaves impl intact");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(guestList, &writableList); }, "copy live source to read-only live self throws");
    Require(CountLiveBlocks(f.allocator) == liveWithGuestList, "copy live source to read-only live self leaks zero blocks");
    Require(guestList->impl == liveImpl, "copy live source to read-only live self leaves impl intact");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(guestList, &emptyHandle); }, "copy empty source to read-only live self throws");
    Require(CountLiveBlocks(f.allocator) == liveWithGuestList, "copy empty source to read-only live self leaks zero blocks");
    Require(guestList->impl == liveImpl, "copy empty source to read-only live self leaves impl intact");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList9terminateEv(guestList); }, "terminate on read-only self throws");
    Require(CountLiveBlocks(f.allocator) == liveWithGuestList, "terminate on read-only self does not free live state");
    Require(guestList->impl == liveImpl, "terminate on read-only self leaves impl intact");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListD1Ev(guestList); }, "destroy on read-only self throws");
    Require(CountLiveBlocks(f.allocator) == liveWithGuestList, "destroy on read-only self does not free live state");
    Require(guestList->impl == liveImpl, "destroy on read-only self leaves impl intact");

    readOnlyPage.ProtectReadWrite();
    errno = EINVAL;
    Require(_ZNK3sce3Xml3Dom8NodeList11isAvailableEv(guestList), "live handle remains valid after failed read-only terminate/destroy");
    Require(errno == EINVAL, "errno preserved on isAvailable");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(guestList) == 1, "live items remain intact");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(guestList, 0), sampleNode), "stored item remains readable");
    Require(errno == EINVAL, "errno preserved on getLength and item");
    Require(_ZN3sce3Xml3Dom8NodeList9terminateEv(guestList) == 0, "terminate succeeds once writable again");
    Require(errno == EINVAL, "errno preserved on terminate");
    Require(guestList->impl == nullptr, "terminate clears impl");
    Require(CountLiveBlocks(f.allocator) == baselineLive, "block is freed cleanly once writable");

    _ZN3sce3Xml3Dom8NodeListD1Ev(&writableList);
}

void TestCopyIntoLiveDestination() {
    Fixture f;
    const XmlNodeId destNodeA{reinterpret_cast<void*>(0x1010), reinterpret_cast<void*>(0x2020), 1};
    const XmlNodeId destNodeB{reinterpret_cast<void*>(0x3030), reinterpret_cast<void*>(0x4040), 2};
    const XmlNodeId srcNode{reinterpret_cast<void*>(0x5050), reinterpret_cast<void*>(0x6060), 3};

    XmlHandle dest{nullptr};
    XmlHandle src{nullptr};
    Require(Start(&dest, &f.initializer) == 0, "dest list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&dest, destNodeA) == 0, "insert first item into dest");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&dest, destNodeB) == 0, "insert second item into dest");
    Require(Start(&src, &f.initializer) == 0, "src list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&src, srcNode) == 0, "insert item into src");

    void* const originalDestImpl = dest.impl;
    const std::size_t liveWithBoth = CountLiveBlocks(f.allocator);

    f.allocator.failAt = f.allocator.calls;
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&dest, &src); }, "copy into live destination fails transactionally on allocation failure");
    f.allocator.failAt = SIZE_MAX;
    Require(dest.impl == originalDestImpl, "failed copy preserves original destination impl");
    Require(CountLiveBlocks(f.allocator) == liveWithBoth, "failed copy preserves live block count");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&dest) == 2, "failed copy preserves original destination length");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&dest, 0), destNodeA), "failed copy preserves first destination item");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&dest, 1), destNodeB), "failed copy preserves second destination item");

    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&dest, &src);
    Require(dest.impl != nullptr && dest.impl != originalDestImpl, "copy into live destination installs a new block");
    Require(dest.impl != src.impl, "copy into live destination does not alias source block");
    Require(CountLiveBlocks(f.allocator) == liveWithBoth, "copy into live destination frees the previous block");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&dest) == 1, "copy into live destination replaces length");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&dest, 0), srcNode), "copy into live destination copies source item");
    Require(_ZN3sce3Xml3Dom8NodeList5clearEv(&dest) == 0, "clearing replaced destination succeeds");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&src) == 1, "clearing replaced destination leaves source intact");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&src, 0), srcNode), "source item remains intact");

    const XmlHandle empty{nullptr};
    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&dest, &empty);
    Require(dest.impl == nullptr, "copying empty list into live destination clears impl");
    Require(!_ZNK3sce3Xml3Dom8NodeList11isAvailableEv(&dest), "copied-empty destination is no longer available");
    Require(CountLiveBlocks(f.allocator) == liveWithBoth - 1, "copying empty list into live destination frees its previous block");

    _ZN3sce3Xml3Dom8NodeListD1Ev(&src);
    Require(CountLiveBlocks(f.allocator) == liveWithBoth - 2, "destroying source frees remaining block");
}

void TestInvalidStoredStatePointer() {
    Fixture f;
    const XmlNodeId sampleNode{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};

    alignas(void*) std::uint8_t fakeBlock[72]{};
    void* bogusPtr = reinterpret_cast<void*>(0xdeadbeefULL);
    std::memcpy(fakeBlock, &bogusPtr, sizeof(bogusPtr));
    XmlHandle fakeHandle{fakeBlock};
    XmlHandle copyDst{nullptr};

    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            void* nullPtr = nullptr;
            std::memcpy(fakeBlock, &nullPtr, sizeof(nullPtr));
        }
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList5clearEv(&fakeHandle); }, "clear rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList9terminateEv(&fakeHandle); }, "terminate rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListD1Ev(&fakeHandle); }, "destroy rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&fakeHandle); }, "getLength rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList4itemEj(&fakeHandle, 0); }, "item rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeListixEj(&fakeHandle, 0); }, "operator[] rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(&fakeHandle, sampleNode); }, "insertFirst rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&fakeHandle, sampleNode); }, "insertLast rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(&fakeHandle, sampleNode); }, "removeItem rejects fake block with untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&copyDst, &fakeHandle); }, "copy from fake block rejects untrusted state pointer");
        ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&fakeHandle, &fakeHandle); }, "self-copy on fake block rejects untrusted state pointer");
        Require(fakeHandle.impl == fakeBlock, "fake handle impl remains untouched");
        Require(copyDst.impl == nullptr, "copy destination remains null after rejected fake block");
    }

    XmlHandle live{nullptr};
    Require(Start(&live, &f.initializer) == 0, "live list starts for corruption test");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&live, sampleNode) == 0, "insert item into live list");
    void* const liveImpl = live.impl;
    const std::size_t liveBlocksBeforeCorrupt = CountLiveBlocks(f.allocator);

    std::uint8_t savedStateBytes[sizeof(void*)]{};
    std::memcpy(savedStateBytes, live.impl, sizeof(savedStateBytes));
    void* corruptedPtr = reinterpret_cast<void*>(0x12345678ULL);
    std::memcpy(live.impl, &corruptedPtr, sizeof(corruptedPtr));

    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList5clearEv(&live); }, "clear rejects corrupted state pointer in live block");
    ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList9getLengthEv(&live); }, "getLength rejects corrupted state pointer in live block");
    ExpectLogicError([&] { _ZNK3sce3Xml3Dom8NodeList4itemEj(&live, 0); }, "item rejects corrupted state pointer in live block");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&live, sampleNode); }, "insertLast rejects corrupted state pointer in live block");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList9terminateEv(&live); }, "terminate rejects corrupted state pointer in live block");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListD1Ev(&live); }, "destroy rejects corrupted state pointer in live block");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&copyDst, &live); }, "copy rejects corrupted state pointer in live block");
    Require(live.impl == liveImpl, "corrupted live block impl remains untouched");
    Require(CountLiveBlocks(f.allocator) == liveBlocksBeforeCorrupt, "rejected corrupted operations do not free live block");
    Require(copyDst.impl == nullptr, "copy destination remains null after rejected corrupted block");

    std::memcpy(live.impl, savedStateBytes, sizeof(savedStateBytes));
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&live) == 1, "restored live block keeps length");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&live, 0), sampleNode), "restored live block keeps item");
    Require(_ZN3sce3Xml3Dom8NodeList9terminateEv(&live) == 0, "restored live block terminates cleanly");
    Require(live.impl == nullptr, "terminated live block clears impl");
    Require(CountLiveBlocks(f.allocator) == liveBlocksBeforeCorrupt - 1, "terminated live block frees allocation");

    StaticBlockAllocator staticAlloc{};
    staticAlloc.base.vtable = &g_staticBlockVtable;
    XmlInitParameter staticParam{&staticAlloc.base, nullptr, {0, 0}};
    XmlHandle staticInit{&staticParam};
    XmlHandle staticLive{nullptr};
    Require(Start(&staticLive, &staticInit) == 0, "static allocator list starts");
    XmlHandle staleHandle{staticLive.impl};
    Require(_ZN3sce3Xml3Dom8NodeList9terminateEv(&staticLive) == 0, "static list terminates");
    Require(staticAlloc.deallocated, "static list deallocates block");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList5clearEv(&staleHandle); }, "clear rejects stale terminated block");
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList9terminateEv(&staleHandle); }, "terminate rejects stale terminated block");
}

void TestCopyOwnershipPreservesAliasedBlock() {
    Fixture f;
    const XmlNodeId ownerNode{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    const XmlNodeId srcNode{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 2};

    XmlHandle ownerList{nullptr};
    XmlHandle srcList{nullptr};
    Require(Start(&ownerList, &f.initializer) == 0, "owner list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&ownerList, ownerNode) == 0, "insert item into owner list");
    Require(Start(&srcList, &f.initializer) == 0, "src list starts");
    Require(_ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(&srcList, srcNode) == 0, "insert item into src list");

    const std::size_t liveBeforeAlias = CountLiveBlocks(f.allocator);
    XmlHandle aliasedDest{ownerList.impl};
    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&aliasedDest, &srcList);
    Require(aliasedDest.impl != nullptr && aliasedDest.impl != ownerList.impl, "copy into unowned aliased handle installs new block");
    Require(CountLiveBlocks(f.allocator) == liveBeforeAlias + 1, "copy into unowned aliased handle preserves owner block");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&aliasedDest) == 1, "aliased copy has source length");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&aliasedDest, 0), srcNode), "aliased copy has source item");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&ownerList) == 1, "owner list length remains intact");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&ownerList, 0), ownerNode), "owner list item remains intact");

    XmlHandle aliasedEmptyDest{ownerList.impl};
    const XmlHandle empty{nullptr};
    _ZN3sce3Xml3Dom8NodeListC1ERKS2_(&aliasedEmptyDest, &empty);
    Require(aliasedEmptyDest.impl == nullptr, "copying empty into unowned aliased handle clears impl");
    Require(CountLiveBlocks(f.allocator) == liveBeforeAlias + 1, "copying empty into unowned aliased handle does not free owner block");
    Require(_ZNK3sce3Xml3Dom8NodeList9getLengthEv(&ownerList) == 1, "owner list remains intact after empty copy to alias");
    Require(Same(_ZNK3sce3Xml3Dom8NodeList4itemEj(&ownerList, 0), ownerNode), "owner list item remains readable after empty copy to alias");

    _ZN3sce3Xml3Dom8NodeListD1Ev(&aliasedDest);
    _ZN3sce3Xml3Dom8NodeListD1Ev(&srcList);
    _ZN3sce3Xml3Dom8NodeListD1Ev(&ownerList);
    Require(CountLiveBlocks(f.allocator) == liveBeforeAlias - 2, "all blocks freed cleanly on destroy");
}

void TestAttachPostAllocateReadOnlyRollback() {
    GuardedPage handlePage;
    auto* guestList = reinterpret_cast<XmlHandle*>(handlePage.Start());
    *guestList = XmlHandle{nullptr};

    ProtectOnAllocateAllocator alloc{};
    alloc.base.vtable = &g_protectOnAllocateVtable;
    alloc.page = &handlePage;
    XmlInitParameter param{&alloc.base, nullptr, {0, 0}};
    XmlHandle init{&param};

    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(guestList, &init); }, "initialize rolls back when self becomes read-only during allocate");
    Require(alloc.deallocated, "post-allocate rollback deallocates block");

    handlePage.ProtectReadWrite();
    Require(guestList->impl == nullptr, "guest handle remains null after post-allocate rollback");

    XmlHandle rolledBack{alloc.storage};
    ExpectLogicError([&] { _ZN3sce3Xml3Dom8NodeList5clearEv(&rolledBack); }, "rolled-back block is unregistered from live blocks");
}

}

int main() {
    TestLifecycle();
    TestItems();
    TestDocumentLists();
    TestFindByName();
    TestRemoveFirstDuplicate();
    TestGuestHandleSafety();
    TestCopyIntoLiveDestination();
    TestInvalidStoredStatePointer();
    TestCopyOwnershipPreservesAliasedBlock();
    TestAttachPostAllocateReadOnlyRollback();
    return 0;
}
