#include "prx/libSceXml/src/NodeList.hpp"
#include "prx/libc/include/General.hpp"

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_waitForListState{false};
std::atomic<bool> g_listStateWaitEntered{false};
std::atomic<bool> g_resumeListState{false};
thread_local bool t_waitAtListState = false;

std::atomic<void*> g_watchBlockRead{nullptr};
std::atomic<bool> g_blockReadEntered{false};
std::atomic<bool> g_resumeBlockRead{false};

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

struct TestAllocator {
    XmlMemAllocator base;
    std::vector<void*> blocks;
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
    void* block = std::malloc(size);
    Require(block != nullptr, "allocate returns a block");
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

}

void* operator new(std::size_t bytes) {
    if (t_waitAtListState) {
        t_waitAtListState = false;
        g_listStateWaitEntered.store(true);
        while (!g_resumeListState.load()) std::this_thread::yield();
    }
    if (void* pointer = std::malloc(bytes ? bytes : 1)) return pointer;
    throw std::bad_alloc();
}

void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { ::operator delete(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { ::operator delete(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { ::operator delete(pointer); }

extern "C" bool GuestCopyIn_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    std::memcpy(destination, source, bytes);
    void* watched = g_watchBlockRead.load();
    if (watched != nullptr && source == watched && bytes == sizeof(void*) && g_watchBlockRead.compare_exchange_strong(watched, nullptr)) {
        g_blockReadEntered.store(true);
        while (!g_resumeBlockRead.load()) std::this_thread::yield();
    }
    return true;
}

extern "C" bool GuestCopyOut_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    std::memcpy(destination, source, bytes);
    return true;
}

extern "C" bool GuestWritable_nid_no_patch(void*, std::size_t) {
    if (g_waitForListState.exchange(false)) t_waitAtListState = true;
    return true;
}

namespace {

void StartListInto(TestAllocator& allocator, XmlHandle* list) {
    allocator.base.vtable = &g_testVtable;
    XmlInitParameter parameter{&allocator.base, reinterpret_cast<void*>(0x1234), {0, 0}};
    XmlHandle initializer{&parameter};
    Require(XmlDom::NodeListInitialize(list, &initializer) == 0, "the list starts");
}

XmlHandle StartList(TestAllocator& allocator) {
    XmlHandle list{nullptr};
    StartListInto(allocator, &list);
    return list;
}

void ResetBlockReadHook() {
    g_watchBlockRead.store(nullptr);
    g_blockReadEntered.store(false);
    g_resumeBlockRead.store(false);
}

std::thread ArmTerminator(XmlHandle* handle, void* block) {
    ResetBlockReadHook();
    g_watchBlockRead.store(block);
    return std::thread([handle] {
        while (!g_blockReadEntered.load()) std::this_thread::yield();
        const int result = XmlDom::NodeListTerminate(handle);
        Require(result == 0, "terminate releases the block");
        Require(handle->impl == nullptr, "terminate clears the handle");
        g_resumeBlockRead.store(true);
    });
}

void TestCopyWhileSourceTerminates() {
    TestAllocator allocator{};
    XmlHandle source = StartList(allocator);
    const XmlNodeId item{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    Require(XmlDom::NodeListInsertLast(&source, item) == 0, "insertLast");

    XmlHandle other = source;
    XmlHandle dest{nullptr};

    g_waitForListState.store(true);
    std::thread terminator([&] {
        while (!g_listStateWaitEntered.load()) std::this_thread::yield();
        const int result = XmlDom::NodeListTerminate(&other);
        Require(result == 0, "terminate releases the source list");
        Require(other.impl == nullptr, "terminate clears the source handle");
        g_resumeListState.store(true);
    });

    XmlDom::NodeListCopy(&dest, &other);
    terminator.join();

    Require(dest.impl != nullptr, "the copy installs its own live block");
    Require(allocator.blocks.size() == 2 && allocator.blocks[1] == dest.impl, "the copy allocates its own block");
    Require(XmlDom::NodeListLength(&dest) == 1, "the copy holds the source items");
    const XmlNodeId copied = XmlDom::NodeListItem(&dest, 0);
    Require(copied.first == item.first && copied.second == item.second && copied.flag == item.flag, "the copied item matches the source item");
    Require(!XmlDom::NodeListIsAvailable(&other), "the terminated source is no longer available");
    Require(CountLiveBlocks(allocator) == 1, "only the copy block remains live");

    Require(XmlDom::NodeListTerminate(&dest) == 0, "the copy terminates");
    Require(CountLiveBlocks(allocator) == 0, "the copy block is freed");
}

void TestCopySourceTerminatedBeforeLookup() {
    TestAllocator allocator{};
    XmlHandle source = StartList(allocator);
    const XmlNodeId item{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    Require(XmlDom::NodeListInsertLast(&source, item) == 0, "insertLast");

    XmlHandle other = source;
    XmlHandle dest{nullptr};

    std::thread terminator = ArmTerminator(&other, source.impl);
    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &other);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a source terminated before the registry lookup copies as not initialized");
    Require(dest.impl == nullptr, "the copy of a terminated source installs no block");
    Require(allocator.blocks.size() == 1, "the copy of a terminated source allocates no block");
    Require(!XmlDom::NodeListIsAvailable(&other), "the terminated source is no longer available");
    Require(CountLiveBlocks(allocator) == 0, "no block remains live");
}

void TestClearTerminatedBeforeLookup() {
    TestAllocator allocator{};
    XmlHandle list = StartList(allocator);
    const XmlNodeId item{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    Require(XmlDom::NodeListInsertLast(&list, item) == 0, "insertLast");

    std::thread terminator = ArmTerminator(&list, list.impl);
    bool threw = false;
    int result = 0;
    try {
        result = XmlDom::NodeListClear(&list);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a list terminated before the registry lookup clears without throwing");
    Require(result == XmlDom::ListNotInitialized, "the clear of a terminated list reports not initialized");
    Require(list.impl == nullptr, "the terminated handle stays cleared");
    Require(CountLiveBlocks(allocator) == 0, "no block remains live");
}

void TestTerminateRacesWithTerminate() {
    TestAllocator allocator{};
    XmlHandle list = StartList(allocator);

    std::thread terminator = ArmTerminator(&list, list.impl);
    bool threw = false;
    int result = 0;
    try {
        result = XmlDom::NodeListTerminate(&list);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a terminate racing a terminate reports not initialized without throwing");
    Require(result == XmlDom::ListNotInitialized, "the losing terminate reports not initialized");
    Require(list.impl == nullptr, "the terminated handle stays cleared");
    Require(CountLiveBlocks(allocator) == 0, "the block is freed once");
}

void TestSelfCopyTerminatedBeforeLookup() {
    TestAllocator allocator{};
    XmlHandle list = StartList(allocator);

    std::thread terminator = ArmTerminator(&list, list.impl);
    bool threw = false;
    try {
        XmlDom::NodeListCopy(&list, &list);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a self copy of a list terminated before the registry lookup does not throw");
    Require(list.impl == nullptr, "the self copy leaves the terminated handle cleared");
    Require(allocator.blocks.size() == 1, "the self copy allocates no block");
    Require(CountLiveBlocks(allocator) == 0, "no block remains live");
}

void TestCopyDestinationTerminatedBeforeLookup() {
    TestAllocator allocator{};
    XmlHandle dest{nullptr};
    StartListInto(allocator, &dest);
    const XmlNodeId destItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 1};
    Require(XmlDom::NodeListInsertLast(&dest, destItem) == 0, "insertLast on the destination");
    XmlHandle source = StartList(allocator);
    const XmlNodeId sourceItem{reinterpret_cast<void*>(0x5555), reinterpret_cast<void*>(0x6666), 1};
    Require(XmlDom::NodeListInsertLast(&source, sourceItem) == 0, "insertLast on the source");

    std::thread terminator = ArmTerminator(&dest, dest.impl);
    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &source);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a destination terminated before its registry lookup copies the source");
    Require(dest.impl != nullptr, "the copy installs its own live block");
    Require(XmlDom::NodeListLength(&dest) == 1, "the copy holds the source items");
    const XmlNodeId copied = XmlDom::NodeListItem(&dest, 0);
    Require(copied.first == sourceItem.first && copied.second == sourceItem.second && copied.flag == sourceItem.flag, "the copied item matches the source item");
    Require(XmlDom::NodeListLength(&source) == 1, "the source remains intact");
    Require(CountLiveBlocks(allocator) == 2, "only the source and the copy remain live");

    Require(XmlDom::NodeListTerminate(&dest) == 0, "the copy terminates");
    Require(XmlDom::NodeListTerminate(&source) == 0, "the source terminates");
    Require(CountLiveBlocks(allocator) == 0, "both blocks are freed");
}

}

int main() {
    TestCopyWhileSourceTerminates();
    TestCopySourceTerminatedBeforeLookup();
    TestClearTerminatedBeforeLookup();
    TestTerminateRacesWithTerminate();
    TestSelfCopyTerminatedBeforeLookup();
    TestCopyDestinationTerminatedBeforeLookup();
    return 0;
}
