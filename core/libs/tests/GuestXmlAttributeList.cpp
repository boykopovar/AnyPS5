#include "prx/libSceXml/include/Api.hpp"
#include "prx/libSceXml/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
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
    bool failNext = false;
    std::size_t allocations = 0;
};

void* APS5_VABI TestAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "allocate receives the user data");
    Require(size != 0, "allocate receives a non-zero size");
    ++allocator->allocations;
    if (allocator->failNext) {
        allocator->failNext = false;
        return nullptr;
    }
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

    Fixture() {
        allocator.base.vtable = &g_testVtable;
        parameter = {&allocator.base, reinterpret_cast<void*>(0x1234), {0, 0}};
        Require(_ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(&initializer, &parameter) == 0, "the initializer starts");
    }

    ~Fixture() {
        _ZN3sce3Xml11Initializer9terminateEv(&initializer);
        for (void* block : allocator.blocks) {
            if (block != nullptr) std::free(block);
        }
    }

    std::size_t LiveBlocks() const {
        std::size_t live = 0;
        for (void* block : allocator.blocks) {
            if (block != nullptr) ++live;
        }
        return live;
    }
};

XmlString Text(const char* text) {
    return XmlString{text, text != nullptr ? std::strlen(text) : 0};
}

std::string Read(const XmlString& value) {
    return value.buffer != nullptr ? std::string(value.buffer, value.size) : std::string("<null>");
}

void TestAttributeListLifecycle() {
    Fixture f;
    XmlHandle list{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml13AttributeListC1Ev(&list);
    Require(list.impl == nullptr, "the constructor clears the object");
    Require(!_ZNK3sce3Xml13AttributeList11isAvailableEv(&list), "an uninitialized list is not available");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 0, "an uninitialized list has no attributes");
    Require(_ZN3sce3Xml13AttributeList9terminateEv(&list) == static_cast<int>(0x80850002), "terminate before initialize");

    XmlHandle never{nullptr};
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, nullptr) == static_cast<int>(0x80850002), "a null initializer is not initialized");
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &never) == static_cast<int>(0x80850002), "an empty initializer is not initialized");
    Require(list.impl == nullptr, "a refused initialize leaves the object empty");

    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "initialize");
    Require(list.impl != nullptr, "initialize sets the object");
    Require(_ZNK3sce3Xml13AttributeList11isAvailableEv(&list), "an initialized list is available");
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0x00850003, "a second initialize is refused");

    Require(_ZN3sce3Xml13AttributeList9terminateEv(&list) == 0, "terminate");
    Require(list.impl == nullptr, "terminate clears the object");
    Require(!_ZNK3sce3Xml13AttributeList11isAvailableEv(&list), "a terminated list is not available");
    Require(_ZN3sce3Xml13AttributeList9terminateEv(&list) == static_cast<int>(0x80850002), "terminate again");
}

void TestAddAndRead() {
    Fixture f;
    XmlHandle list{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&list);
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "initialize");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 0, "a new list is empty");

    const XmlString name = Text("alpha");
    const XmlString value = Text("one");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &name, &value) == 0, "addAttribute");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 1, "one attribute");

    const XmlString second = Text("beta");
    const XmlString secondValue = Text("two");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &second, &secondValue) == 0, "addAttribute");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 2, "two attributes");

    XmlString result{};
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &list, &name);
    Require(Read(result) == "one", "getAttribute by name returns the value");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &list, &second);
    Require(Read(result) == "two", "getAttribute by name returns the second value");

    const XmlString missing = Text("gamma");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &list, &missing);
    Require(result.buffer == nullptr && result.size == 0, "an unknown name finds nothing");

    _ZNK3sce3Xml13AttributeList12getAttributeEj(&result, &list, 0);
    Require(Read(result) == "one", "getAttribute by index 0");
    _ZNK3sce3Xml13AttributeList12getAttributeEj(&result, &list, 1);
    Require(Read(result) == "two", "getAttribute by index 1");
    _ZNK3sce3Xml13AttributeList12getAttributeEj(&result, &list, 2);
    Require(result.buffer == nullptr && result.size == 0, "an index past the end finds nothing");

    const XmlString emptyName = Text("");
    const XmlString emptyValue = Text("");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &emptyName, &emptyValue) == 0, "an empty name and value");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 3, "three attributes");

    Require(_ZN3sce3Xml13AttributeList5clearEv(&list) == 0, "clear");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 0, "clear empties the list");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &list, &name);
    Require(result.buffer == nullptr && result.size == 0, "a cleared list finds nothing");
}

void TestCopyAndAssign() {
    Fixture f;
    XmlHandle list{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&list);
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "initialize");
    const XmlString name = Text("alpha");
    const XmlString value = Text("one");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &name, &value) == 0, "addAttribute");

    XmlHandle copy{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml13AttributeListC1ERKS1_(&copy, &list);
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&copy) == 1, "a copy has the attributes");
    XmlString result{};
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &copy, &name);
    Require(Read(result) == "one", "a copy reads the same value");
    Require(copy.impl != list.impl, "a copy is a separate object");

    const XmlString second = Text("beta");
    const XmlString secondValue = Text("two");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&copy, &second, &secondValue) == 0, "addAttribute to the copy");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&copy) == 2, "the copy grew");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 1, "the original did not grow");

    XmlHandle empty{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml13AttributeListC1ERKS1_(&empty, &copy);
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&empty) == 2, "copying a copy");

    XmlHandle blank{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&blank);
    XmlHandle blankCopy{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml13AttributeListC1ERKS1_(&blankCopy, &blank);
    Require(blankCopy.impl == nullptr, "a copy of an empty list is empty");

    XmlHandle target{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&target);
    XmlHandle assigned{nullptr};
    _ZN3sce3Xml13AttributeListC1ERKS1_(&assigned, &list);
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&assigned) == 1, "a copy of a live list");
    XmlString result2{};
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result2, &assigned, &name);
    Require(Read(result2) == "one", "the copy of a live list reads the value");

    XmlHandle other{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&other);
    XmlHandle otherCopy{nullptr};
    _ZN3sce3Xml13AttributeListC1ERKS1_(&otherCopy, &copy);
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&otherCopy) == 2, "a copy of a copy");

    _ZN3sce3Xml13AttributeListD1Ev(&otherCopy);
    _ZN3sce3Xml13AttributeListD1Ev(&other);
    _ZN3sce3Xml13AttributeListD1Ev(&assigned);
    _ZN3sce3Xml13AttributeListD1Ev(&target);
    _ZN3sce3Xml13AttributeListD1Ev(&blankCopy);
    _ZN3sce3Xml13AttributeListD1Ev(&blank);
    _ZN3sce3Xml13AttributeListD1Ev(&empty);
    _ZN3sce3Xml13AttributeListD1Ev(&copy);
    _ZN3sce3Xml13AttributeListD1Ev(&list);
}

void TestAttr() {
    Fixture f;
    XmlHandle attr{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml4AttrC1Ev(&attr);
    Require(attr.impl == nullptr, "the constructor clears the object");
    Require(!_ZNK3sce3Xml4Attr11isAvailableEv(&attr), "an uninitialized attr is not available");
    Require(_ZN3sce3Xml4Attr9terminateEv(&attr) == static_cast<int>(0x80850002), "terminate before initialize");
    Require(_ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(&attr, nullptr) == static_cast<int>(0x80850002), "a null initializer is not initialized");

    Require(_ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(&attr, &f.initializer) == 0, "initialize");
    Require(_ZNK3sce3Xml4Attr11isAvailableEv(&attr), "an initialized attr is available");
    Require(_ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(&attr, &f.initializer) == 0x00850003, "a second initialize is refused");

    XmlString result{};
    _ZNK3sce3Xml4Attr7getNameEv(&result, &attr);
    Require(result.buffer == nullptr && result.size == 0, "a new attr has no name");
    _ZNK3sce3Xml4Attr8getValueEv(&result, &attr);
    Require(result.buffer == nullptr && result.size == 0, "a new attr has no value");

    const XmlString name = Text("colour");
    const XmlString value = Text("green");
    Require(_ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(&attr, &name) == 0, "setName");
    Require(_ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(&attr, &value) == 0, "setValue");
    _ZNK3sce3Xml4Attr7getNameEv(&result, &attr);
    Require(Read(result) == "colour", "getName returns the name");
    _ZNK3sce3Xml4Attr8getValueEv(&result, &attr);
    Require(Read(result) == "green", "getValue returns the value");

    const XmlString longer = Text("a longer value than before");
    Require(_ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(&attr, &longer) == 0, "setValue again");
    _ZNK3sce3Xml4Attr8getValueEv(&result, &attr);
    Require(Read(result) == "a longer value than before", "getValue returns the new value");

    XmlHandle copy{reinterpret_cast<void*>(0x5555)};
    _ZN3sce3Xml4AttrC1ERKS1_(&copy, &attr);
    _ZNK3sce3Xml4Attr7getNameEv(&result, &copy);
    Require(Read(result) == "colour", "a copy has the name");
    _ZNK3sce3Xml4Attr8getValueEv(&result, &copy);
    Require(Read(result) == "a longer value than before", "a copy has the value");

    const XmlString other = Text("size");
    Require(_ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(&copy, &other) == 0, "setName on the copy");
    _ZNK3sce3Xml4Attr7getNameEv(&result, &attr);
    Require(Read(result) == "colour", "the original name did not change");

    XmlHandle target{nullptr};
    _ZN3sce3Xml4AttrC1Ev(&target);
    Require(_ZN3sce3Xml4AttraSERKS1_(&target, &attr) == &target, "operator= returns the object");
    _ZNK3sce3Xml4Attr7getNameEv(&result, &target);
    Require(Read(result) == "colour", "operator= copies the name");
    _ZNK3sce3Xml4Attr8getValueEv(&result, &target);
    Require(Read(result) == "a longer value than before", "operator= copies the value");
    Require(_ZN3sce3Xml4AttraSERKS1_(&target, &target) == &target, "self assignment");

    Require(_ZN3sce3Xml4Attr9terminateEv(&target) == 0, "terminate");
    Require(target.impl == nullptr, "terminate clears the object");
    Require(!_ZNK3sce3Xml4Attr11isAvailableEv(&target), "a terminated attr is not available");
    Require(_ZN3sce3Xml4Attr9terminateEv(&target) == static_cast<int>(0x80850002), "terminate again");

    _ZN3sce3Xml4AttrD1Ev(&copy);
    _ZN3sce3Xml4AttrD1Ev(&attr);
}

void TestAllocationAccounting() {
    Fixture f;
    const std::size_t before = f.LiveBlocks();
    {
        XmlHandle list{nullptr};
        _ZN3sce3Xml13AttributeListC1Ev(&list);
        Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "initialize");
        Require(f.LiveBlocks() == before + 1, "initialize takes one block from the title's allocator");
        const XmlString name = Text("alpha");
        const XmlString value = Text("one");
        Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &name, &value) == 0, "addAttribute");
        Require(f.LiveBlocks() == before + 1, "adding an attribute takes no guest block");
        XmlHandle copy{nullptr};
        _ZN3sce3Xml13AttributeListC1ERKS1_(&copy, &list);
        Require(f.LiveBlocks() == before + 2, "a copy takes one block");
        _ZN3sce3Xml13AttributeListD1Ev(&copy);
        Require(f.LiveBlocks() == before + 1, "the copy's destructor frees it");
        _ZN3sce3Xml13AttributeListD2Ev(&list);
        Require(f.LiveBlocks() == before, "the destructor frees the block");
    }
    XmlHandle attr{nullptr};
    _ZN3sce3Xml4AttrC1Ev(&attr);
    Require(_ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(&attr, &f.initializer) == 0, "initialize an attr");
    Require(f.LiveBlocks() == before + 1, "an attr takes one block");
    Require(_ZN3sce3Xml4Attr9terminateEv(&attr) == 0, "terminate the attr");
    Require(f.LiveBlocks() == before, "terminate frees it");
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

void TestUnreadableString() {
    Fixture f;
    XmlHandle list{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&list);
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "initialize");
    GuardedPage page;
    const XmlString readable = XmlString{page.End("alpha", 5), 5};
    const XmlString value = Text("one");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &readable, &value) == 0, "addAttribute from the last readable bytes");
    XmlString result{};
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &list, &readable);
    Require(Read(result) == "one", "getAttribute from the last readable bytes");

    const XmlString past = XmlString{page.data + page.size - 2, 8};
    const XmlString huge{page.data + page.size, std::size_t{1} << 40};
    const auto missing = NotImplementedCalls_nid_no_patch();
    const auto checkFault = [](auto call, const char* function) {
        bool faulted = false;
        errno = 71;
        try {
            call();
        } catch (const GuestFaultError& error) {
            faulted = std::string_view(error.what()).starts_with(function);
        }
        Require(faulted && errno == 71, "an unreadable attribute buffer faults at the export and preserves errno");
    };
    checkFault([&] { _ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &past, &value); },
            "_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_ ");
    checkFault([&] { _ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &readable, &huge); },
            "_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_ ");
    checkFault([&] { _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &list, &past); },
            "_ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE ");
    Require(Read(result) == "one" && _ZNK3sce3Xml13AttributeList9getLengthEv(&list) == 1, "failed reads leave the list and result unchanged");
    XmlHandle attr{};
    Require(_ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(&attr, &f.initializer) == 0, "initialize attr");
    Require(_ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(&attr, &readable) == 0, "store a name");
    Require(_ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(&attr, &value) == 0, "store a value");
    checkFault([&] { _ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(&attr, &past); }, "_ZN3sce3Xml4Attr7setNameEPKNS0_6StringE ");
    checkFault([&] { _ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(&attr, &huge); }, "_ZN3sce3Xml4Attr8setValueEPKNS0_6StringE ");
    Require(NotImplementedCalls_nid_no_patch() == missing, "attribute faults are not missing exports");
    bool threw = false;
    try {
        _ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(&attr, reinterpret_cast<const XmlString*>(page.data + page.size));
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw, "a descriptor in the guard page is rejected");
    _ZNK3sce3Xml4Attr7getNameEv(&result, &attr);
    Require(Read(result) == "alpha", "failed assignment preserves the name");
    _ZNK3sce3Xml4Attr8getValueEv(&result, &attr);
    Require(Read(result) == "one", "failed assignment preserves the value");
    _ZN3sce3Xml4AttrD1Ev(&attr);

    const XmlString nullBuffer = XmlString{nullptr, 4};
    threw = false;
    try {
        _ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &nullBuffer, &value);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "a null buffer with a non-zero size throws");
    _ZN3sce3Xml13AttributeListD1Ev(&list);
}

template <typename Call>
bool ThrowsUnwritable(Call&& call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::logic_error&) {
        return true;
    }
    return false;
}

void TestUnwritableResult() {
    Fixture f;
    XmlHandle list{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&list);
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&list, &f.initializer) == 0, "initialize");
    const XmlString name = Text("alpha");
    const XmlString value = Text("one");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&list, &name, &value) == 0, "addAttribute");
    const XmlString missing = Text("gamma");

    GuardedPage page;
    const XmlString blank{nullptr, 0};
    auto* const writable = reinterpret_cast<XmlString*>(page.End(reinterpret_cast<const char*>(&blank), sizeof(XmlString)));
    auto* const unwritable = reinterpret_cast<XmlString*>(page.data + page.size);

    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(writable, &list, &name);
    Require(Read(*writable) == "one", "getAttribute by name fills a writable result");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(unwritable, &list, &name); }),
            "getAttribute by name throws on an unwritable result");

    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(writable, &list, &missing);
    Require(writable->buffer == nullptr && writable->size == 0, "getAttribute by name finds nothing in a writable result");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(unwritable, &list, &missing); }),
            "getAttribute by name throws on an unwritable result for a missing name");

    _ZNK3sce3Xml13AttributeList12getAttributeEj(writable, &list, 0);
    Require(Read(*writable) == "one", "getAttribute by index fills a writable result");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml13AttributeList12getAttributeEj(unwritable, &list, 0); }),
            "getAttribute by index throws on an unwritable result");

    _ZNK3sce3Xml13AttributeList12getAttributeEj(writable, &list, 7);
    Require(writable->buffer == nullptr && writable->size == 0, "getAttribute by index finds nothing in a writable result");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml13AttributeList12getAttributeEj(unwritable, &list, 7); }),
            "getAttribute by index throws on an unwritable result past the end");

    XmlHandle attr{nullptr};
    _ZN3sce3Xml4AttrC1Ev(&attr);
    Require(_ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(&attr, &f.initializer) == 0, "initialize an attr");
    const XmlString attrName = Text("colour");
    const XmlString attrValue = Text("green");
    Require(_ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(&attr, &attrName) == 0, "setName");
    Require(_ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(&attr, &attrValue) == 0, "setValue");
    _ZNK3sce3Xml4Attr7getNameEv(writable, &attr);
    Require(Read(*writable) == "colour", "getName fills a writable result");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml4Attr7getNameEv(unwritable, &attr); }), "getName throws on an unwritable result");
    _ZNK3sce3Xml4Attr8getValueEv(writable, &attr);
    Require(Read(*writable) == "green", "getValue fills a writable result");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml4Attr8getValueEv(unwritable, &attr); }), "getValue throws on an unwritable result");

    XmlHandle uninitializedAttr{nullptr};
    _ZN3sce3Xml4AttrC1Ev(&uninitializedAttr);
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml4Attr7getNameEv(unwritable, &uninitializedAttr); }),
            "getName throws on an unwritable result for an uninitialized attr");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml4Attr8getValueEv(unwritable, &uninitializedAttr); }),
            "getValue throws on an unwritable result for an uninitialized attr");

    XmlHandle uninitializedList{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&uninitializedList);
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(unwritable, &uninitializedList, &name); }),
            "getAttribute by name throws on an unwritable result for an uninitialized list");
    Require(ThrowsUnwritable([&] { _ZNK3sce3Xml13AttributeList12getAttributeEj(unwritable, &uninitializedList, 0); }),
            "getAttribute by index throws on an unwritable result for an uninitialized list");

    _ZN3sce3Xml4AttrD1Ev(&attr);
    _ZN3sce3Xml13AttributeListD1Ev(&list);
}

void TestCopyAllocationFailureRetry() {
    Fixture f;
    const std::size_t before = f.LiveBlocks();
    XmlHandle source{nullptr};
    _ZN3sce3Xml13AttributeListC1Ev(&source);
    Require(_ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(&source, &f.initializer) == 0, "initialize the source");
    Require(f.LiveBlocks() == before + 1, "the source takes one block");
    const XmlString name = Text("alpha");
    const XmlString value = Text("one");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&source, &name, &value) == 0, "add the first attribute");
    const XmlString second = Text("beta");
    const XmlString secondValue = Text("two");
    Require(_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(&source, &second, &secondValue) == 0, "add the second attribute");
    XmlString result{};
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &source, &name);
    Require(Read(result) == "one", "the source has the first value");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &source, &second);
    Require(Read(result) == "two", "the source has the second value");
    const void* const sourceImpl = source.impl;
    const std::size_t callsBefore = f.allocator.allocations;

    f.allocator.failNext = true;
    XmlHandle destination{reinterpret_cast<void*>(0x5555)};
    bool threw = false;
    try {
        _ZN3sce3Xml13AttributeListC1ERKS1_(&destination, &source);
    } catch (const std::logic_error&) {
        threw = true;
    }
    Require(threw, "a failed copy allocation throws a logic_error in the current adapter");
    Require(f.allocator.allocations == callsBefore + 1, "the failed copy makes one allocation request");
    Require(!f.allocator.failNext, "the failed copy consumes the single failure");
    Require(destination.impl == nullptr, "a failed copy leaves the destination null");
    Require(source.impl == sourceImpl, "a failed copy leaves the source handle unchanged");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&source) == 2, "a failed copy leaves the source length unchanged");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &source, &name);
    Require(Read(result) == "one", "a failed copy leaves the first source value unchanged");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &source, &second);
    Require(Read(result) == "two", "a failed copy leaves the second source value unchanged");
    Require(f.LiveBlocks() == before + 1, "a failed copy leaves the live block count unchanged");

    _ZN3sce3Xml13AttributeListC1ERKS1_(&destination, &source);
    Require(destination.impl != nullptr, "a retry on the same destination succeeds");
    Require(destination.impl != source.impl, "the retry has a separate handle");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&destination) == 2, "the retry copies both attributes");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &destination, &name);
    Require(Read(result) == "one", "the retry copies the first value");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &destination, &second);
    Require(Read(result) == "two", "the retry copies the second value");
    Require(f.LiveBlocks() == before + 2, "the retry takes one block");

    Require(_ZN3sce3Xml13AttributeList5clearEv(&destination) == 0, "clear the destination");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&destination) == 0, "the destination clears independently");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&source) == 2, "clearing the destination leaves the source unchanged");
    _ZN3sce3Xml13AttributeListD1Ev(&destination);
    Require(f.LiveBlocks() == before + 1, "the destination teardown frees its block");
    Require(_ZNK3sce3Xml13AttributeList9getLengthEv(&source) == 2, "the source survives destination teardown");
    _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(&result, &source, &name);
    Require(Read(result) == "one", "the source value survives destination teardown");
    _ZN3sce3Xml13AttributeListD1Ev(&source);
    Require(f.LiveBlocks() == before, "the source teardown frees its block");
}

}

int main() {
    TestAttributeListLifecycle();
    TestAddAndRead();
    TestCopyAndAssign();
    TestAttr();
    TestAllocationAccounting();
    TestUnreadableString();
    TestCopyAllocationFailureRetry();
    TestUnwritableResult();
    std::puts("guest_xml_attribute_list: all checks passed");
    return 0;
}
