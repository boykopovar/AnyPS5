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

XmlHandle StartList(TestAllocator& allocator) {
    allocator.base.vtable = &g_testVtable;
    XmlInitParameter parameter{&allocator.base, reinterpret_cast<void*>(0x1234), {0, 0}};
    XmlHandle initializer{&parameter};
    XmlHandle list{nullptr};
    Require(XmlDom::NodeListInitialize(&list, &initializer) == 0, "the list starts");
    return list;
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

}

int main() {
    TestCopyWhileSourceTerminates();
    return 0;
}
