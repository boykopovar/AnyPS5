#include "prx/libSceXml/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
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
    std::size_t first = 0;
    std::string log;
    std::size_t failAt = 0;
    std::size_t throwAt = 0;
    std::size_t allocations = 0;
};

void* APS5_VABI TestAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "allocate receives the user data");
    ++allocator->allocations;
    allocator->log += "a" + std::to_string(size) + " ";
    if (allocator->allocations == allocator->throwAt) throw std::runtime_error("allocator stopped");
    if (allocator->allocations == allocator->failAt) return nullptr;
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
    allocator->log += "f" + std::to_string(index - allocator->first) + " ";
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

void APS5_VABI TestDestroy(XmlMemAllocator*) {}

const XmlMemAllocatorVtable g_testVtable{TestDestroy, TestDestroy, TestAllocate, TestDeallocate};

constexpr const char* InitializeLog = "a80 a440 a84 a84 a84 a104 a200 a72 a1240 a96 a2088 a5304 a2088 a1752 a1752 ";
constexpr const char* TerminateLog = "f6 f5 f7 f3 f4 f2 f1 f14 f13 f12 f11 f10 f9 f8 f0 ";

struct Fixture {
    TestAllocator allocator{};
    XmlInitParameter parameter{};
    XmlHandle initializer{nullptr};

    Fixture() {
        allocator.base.vtable = &g_testVtable;
        parameter = {&allocator.base, reinterpret_cast<void*>(0x1234), {0, 0}};
        Require(_ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(&initializer, &parameter) == 0, "the initializer starts");
    }

    ~Fixture() {
        _ZN3sce3Xml11Initializer9terminateEv(&initializer);
        for (void* block : allocator.blocks) Require(block == nullptr, "all builder allocations were released");
    }

    void Mark(std::size_t failAt = 0) {
        allocator.log.clear();
        allocator.first = allocator.blocks.size();
        allocator.failAt = failAt == 0 ? 0 : allocator.allocations + failAt;
    }
};

int Parse(XmlHandle* builder, const char* text, bool last) {
    const XmlString string{text, std::strlen(text)};
    return _ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(builder, &string, last);
}

int Initialize(XmlHandle* builder, const XmlHandle* initializer) {
    return _ZN3sce3Xml3Dom15DocumentBuilder10initializeEPKNS0_11InitializerE(builder, initializer);
}

class ReadOnlyHandlePage {
public:
    ReadOnlyHandlePage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = static_cast<XmlHandle*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "read-only handle page allocation");
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0, "read-only handle page protection");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "read-only handle page size");
        size = static_cast<std::size_t>(page);
        void* mapping = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "read-only handle page mapping");
        base = static_cast<XmlHandle*>(mapping);
        Require(mprotect(base, size, PROT_READ) == 0, "read-only handle page protection");
#endif
    }

    ~ReadOnlyHandlePage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    XmlHandle* handle() const { return base; }

private:
    XmlHandle* base = nullptr;
    std::size_t size = 0;
};

int Terminate(XmlHandle* builder) {
    return _ZN3sce3Xml3Dom15DocumentBuilder9terminateEv(builder);
}

void TestLifecycle() {
    Fixture f;
    XmlHandle builder{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml3Dom15DocumentBuilderC1Ev(&builder);
    Require(builder.impl == nullptr, "the constructor clears the object");
    XmlHandle never{nullptr};
    f.Mark();
    Require(Initialize(&builder, nullptr) == static_cast<int>(0x80850002), "a null initializer is not initialized");
    Require(Initialize(&builder, &never) == static_cast<int>(0x80850002), "an initializer without an implementation is not initialized");
    Require(Parse(&builder, "<a/>", true) == static_cast<int>(0x80850002), "parse before initialize");
    Require(Terminate(&builder) == static_cast<int>(0x80850002), "terminate before initialize");
    _ZN3sce3Xml3Dom15DocumentBuilderD1Ev(&builder);
    _ZN3sce3Xml3Dom15DocumentBuilder16setResolveEntityEb(&builder, true);
    Require(f.allocator.log.empty(), "nothing is allocated before initialize");
    f.Mark();
    Require(Initialize(&builder, &f.initializer) == 0 && builder.impl != nullptr, "initialize");
    Require(f.allocator.log == InitializeLog, "initialize allocates the 13.42 engine blocks in order");
    f.Mark();
    Require(Initialize(&builder, &f.initializer) == 0x00850003 && f.allocator.log.empty(), "a second initialize is refused");
    const XmlString nullBuffer{nullptr, 4};
    const XmlString empty{"", 0};
    Require(_ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(&builder, nullptr, true) == static_cast<int>(0x80850003), "a null string");
    Require(_ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(&builder, &nullBuffer, true) == static_cast<int>(0x80850003), "a null buffer");
    Require(_ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(&builder, &empty, true) == static_cast<int>(0x80850003), "an empty string");
    f.allocator.first = f.allocator.blocks.size() - 15;
    f.allocator.log.clear();
    Require(Terminate(&builder) == 0 && builder.impl == nullptr, "terminate");
    Require(f.allocator.log == TerminateLog, "terminate frees the engine blocks in the 13.42 order");
    Require(Terminate(&builder) == static_cast<int>(0x80850002), "terminate again");
    f.Mark();
    Require(Initialize(&builder, &f.initializer) == 0, "initialize again");
    f.allocator.log.clear();
    _ZN3sce3Xml3Dom15DocumentBuilderD2Ev(&builder);
    Require(builder.impl == nullptr && f.allocator.log == TerminateLog, "the destructor frees like terminate");
}

void TestStreaming() {
    Fixture f;
    XmlHandle builder{nullptr};
    Require(Initialize(&builder, &f.initializer) == 0, "initialize");
    Require(Parse(&builder, "<a>", false) == 0x00850001, "a chunk that is not the last is in progress");
    Require(Parse(&builder, "</a>", true) == 0, "the last chunk completes the document");
    Require(Parse(&builder, "<a/>", true) == 0, "a parse after the last chunk starts a new document");
    Require(Parse(&builder, "<a/>", false) == 0x00850001, "a complete root in a chunk that is not the last");
    Require(Parse(&builder, "<b/>", true) == static_cast<int>(0x8085000b), "the next chunk continues the same document");
    Require(Parse(&builder, "<a></b>", false) == static_cast<int>(0x8085000a), "an error in a chunk that is not the last");
    Require(Parse(&builder, "<c/>", true) == 0, "a parse after an error starts a new document");
    Require(Parse(&builder, "<a>", false) == 0x00850001, "a document in progress");
    const XmlString empty{"", 0};
    Require(_ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(&builder, &empty, false) == static_cast<int>(0x80850003), "an empty chunk is refused");
    Require(Parse(&builder, "</a>", true) == 0, "an empty chunk keeps the document in progress");
    _ZN3sce3Xml3Dom15DocumentBuilder16setResolveEntityEb(&builder, true);
    Require(Parse(&builder, "<a>&am", false) == 0x00850001, "a reference split across chunks");
    Require(Parse(&builder, "p;</a>", true) == 0, "the split reference resolves");
    Require(Parse(&builder, "<a>&amp", true) == static_cast<int>(0x80850010), "a reference without a semicolon in the last chunk");
    Require(Parse(&builder, "<a x=\"1\" x=\"2\"/>", false) == 0x00850001, "a duplicate attribute stalls inside the tag");
    Require(Terminate(&builder) == 0, "terminate");
}

std::vector<std::string> ChildNames(XmlHandle* builder, const char* text) {
    Require(Parse(builder, text, true) == 0, "parse");
    XmlHandle document{nullptr};
    _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(&document, builder);
    XmlNodeId root{};
    _ZNK3sce3Xml3Dom8Document7getRootEv(&root, &document);
    std::vector<std::string> names;
    XmlNodeId child{};
    _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(&child, &document, root);
    while (child.first != nullptr) {
        XmlString name{};
        _ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE(&name, &document, child);
        const bool hasChildren = _ZNK3sce3Xml3Dom8Document13hasChildNodesENS1_6NodeIdE(&document, child);
        names.push_back(std::string(name.buffer, name.size) + (hasChildren ? "+" : ""));
        XmlNodeId next{};
        _ZNK3sce3Xml3Dom8Document10getSiblingENS1_6NodeIdE(&next, &document, child);
        child = next;
    }
    _ZN3sce3Xml3Dom8DocumentD1Ev(&document);
    return names;
}

void TestSkipIgnorableWhiteSpaceDefault() {
    Fixture f;
    XmlHandle builder{nullptr};
    const char* text = "<r>\n <a> </a>\n <b>x </b>\n</r>";
    const std::vector<std::string> skipped{"a", "b+"};
    const std::vector<std::string> kept{"\n ", "a+", "\n ", "b+", "\n"};
    Require(Initialize(&builder, &f.initializer) == 0, "initialize");
    Require(ChildNames(&builder, text) == skipped, "a new builder skips white space that is a node's only text, as 13.40 does");
    _ZN3sce3Xml3Dom15DocumentBuilder26setSkipIgnorableWhiteSpaceEb(&builder, false);
    Require(ChildNames(&builder, text) == kept, "without skipping, the white space is text");
    Require(ChildNames(&builder, text) == kept, "the setting holds for the next document");
    Require(Terminate(&builder) == 0 && Initialize(&builder, &f.initializer) == 0, "initialize again");
    Require(ChildNames(&builder, text) == skipped, "initialize restores the default");
    Require(Terminate(&builder) == 0, "terminate");
}

void TestAllocationFailures() {
    Fixture f;
    XmlHandle builder{nullptr};
    f.Mark(1);
    Require(Initialize(&builder, &f.initializer) == static_cast<int>(0x80850001) && builder.impl == nullptr, "the first allocation fails");
    Require(f.allocator.log == "a80 ", "nothing else is allocated");
    const auto missing = NotImplementedCalls_nid_no_patch();
    for (std::size_t failure = 2; failure <= 9; ++failure) {
        f.Mark(failure);
        bool faulted = false;
        bool unsupported = false;
        try {
            Initialize(&builder, &f.initializer);
        } catch (const GuestFaultError& error) {
            faulted = std::string_view(error.what()).starts_with("_ZN3sce3Xml3Dom15DocumentBuilder10initializeEPKNS0_11InitializerE ");
        } catch (const std::logic_error&) {
            unsupported = true;
        }
        Require((failure == 2 || failure == 9) ? faulted : unsupported, "only the second and ninth failures fault in 13.42");
        Require(builder.impl == nullptr, "a partial engine is never published");
        for (std::size_t i = f.allocator.first; i < f.allocator.blocks.size(); ++i) {
            Require(f.allocator.blocks[i] == nullptr, "a failed initialize frees every acquired block");
        }
    }
    Require(NotImplementedCalls_nid_no_patch() == missing, "builder allocation faults are not missing exports");
    for (std::size_t failure : {10, 11, 13, 14}) {
        f.Mark(failure);
        Require(Initialize(&builder, &f.initializer) == static_cast<int>(0x80850001) && builder.impl != nullptr, "a late failure leaves a terminable builder");
        Require(Terminate(&builder) == 0 && builder.impl == nullptr, "terminate after a late failure");
    }
    f.Mark(12);
    Require(Initialize(&builder, &f.initializer) == static_cast<int>(0x80850001) && builder.impl != nullptr, "allocation 12 fails");
    Require(f.allocator.log == "a80 a440 a84 a84 a84 a104 a200 a72 a1240 a96 a2088 a5304 f10 ", "13.42 frees the 2088-byte block after allocation 12 fails");
    f.allocator.log.clear();
    Require(Terminate(&builder) == 0, "terminate after the failure");
    Require(f.allocator.log == "f6 f5 f7 f3 f4 f2 f1 f9 f8 f0 ", "terminate frees the remaining blocks in the 13.42 order");
    f.Mark(15);
    Require(Initialize(&builder, &f.initializer) == static_cast<int>(0x80850001), "allocation 15 fails");
    Require(f.allocator.log == std::string(InitializeLog) + "f13 f11 f10 f12 ", "13.42 frees four blocks after allocation 15 fails");
    Require(Terminate(&builder) == 0, "terminate after the failure");
}

void TestThrowingAllocator() {
    Fixture f;
    XmlHandle builder{};
    for (std::size_t failure = 1; failure <= 15; ++failure) {
        f.Mark();
        f.allocator.throwAt = f.allocator.allocations + failure;
        bool threw = false;
        try {
            Initialize(&builder, &f.initializer);
        } catch (const std::runtime_error& error) {
            threw = std::string_view(error.what()) == "allocator stopped";
        }
        Require(threw && builder.impl == nullptr, "a throwing allocator leaves the builder empty");
        for (std::size_t i = f.allocator.first; i < f.allocator.blocks.size(); ++i) {
            Require(f.allocator.blocks[i] == nullptr, "rollback after an allocator exception");
        }
    }
    Require(Initialize(&builder, &f.initializer) == 0, "initialize after allocator exceptions");
    Require(Parse(&builder, "<r/>", true) == 0, "parse after retry");
    Require(Terminate(&builder) == 0, "terminate after retry");
}

void TestUnwritableHandle() {
    Fixture f;
    ReadOnlyHandlePage page;
    f.Mark();
    bool threw = false;
    try {
        Initialize(page.handle(), &f.initializer);
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw && page.handle()->impl == nullptr, "an unwritable builder handle is refused");
    Require(f.allocator.log == std::string(InitializeLog) + TerminateLog, "the refused handle write releases every block");
}

}

int main() {
    TestLifecycle();
    TestStreaming();
    TestSkipIgnorableWhiteSpaceDefault();
    TestAllocationFailures();
    TestThrowingAllocator();
    TestUnwritableHandle();
    std::puts("guest_xml_document_builder: all checks passed");
    return 0;
}
