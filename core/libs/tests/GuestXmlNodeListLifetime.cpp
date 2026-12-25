#include "prx/libSceXml/src/NodeList.hpp"
#include "prx/libc/include/General.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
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

std::atomic<void*> g_watchRead{nullptr};
std::atomic<int> g_watchSkip{0};
std::atomic<bool> g_readEntered{false};
std::atomic<bool> g_resumeRead{false};
std::atomic<void*> g_freedBlock{nullptr};
std::atomic<int> g_freedBlockReads{0};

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

constexpr std::size_t PoolSlots = 4;

struct PoolAllocator {
    XmlMemAllocator base;
    alignas(void*) std::uint8_t storage[PoolSlots][72]{};
    bool live[PoolSlots]{};
};

std::size_t CountLivePoolBlocks(const PoolAllocator& allocator) {
    std::size_t live = 0;
    for (bool slot : allocator.live) {
        if (slot) ++live;
    }
    return live;
}

void* APS5_VABI PoolAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<PoolAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "allocate receives the user data");
    Require(size == 72, "allocate receives the node list block size");
    for (std::size_t index = 0; index < PoolSlots; ++index) {
        if (allocator->live[index]) continue;
        allocator->live[index] = true;
        return allocator->storage[index];
    }
    Require(false, "the pool allocator has a free block");
    return nullptr;
}

void APS5_VABI PoolDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<PoolAllocator*>(self);
    Require(userData == reinterpret_cast<void*>(0x1234), "deallocate receives the user data");
    for (std::size_t index = 0; index < PoolSlots; ++index) {
        if (static_cast<void*>(allocator->storage[index]) != pointer) continue;
        Require(allocator->live[index], "deallocate frees a live block");
        allocator->live[index] = false;
        return;
    }
    Require(false, "deallocate receives the allocator block");
}

const XmlMemAllocatorVtable g_poolVtable{TestDestroy, TestDestroy, PoolAllocate, PoolDeallocate};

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
    void* freed = g_freedBlock.load();
    if (freed != nullptr && source == freed) g_freedBlockReads.fetch_add(1);
    void* watched = g_watchRead.load();
    if (watched != nullptr && source == watched && bytes == sizeof(void*)) {
        if (g_watchSkip.load() > 0) {
            g_watchSkip.fetch_sub(1);
        } else if (g_watchRead.compare_exchange_strong(watched, nullptr)) {
            g_readEntered.store(true);
            while (!g_resumeRead.load()) std::this_thread::yield();
        }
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

void StartPoolListInto(PoolAllocator& allocator, XmlHandle* list) {
    allocator.base.vtable = &g_poolVtable;
    XmlInitParameter parameter{&allocator.base, reinterpret_cast<void*>(0x1234), {0, 0}};
    XmlHandle initializer{&parameter};
    Require(XmlDom::NodeListInitialize(list, &initializer) == 0, "the list starts");
}

void ResetReadHook() {
    g_watchRead.store(nullptr);
    g_watchSkip.store(0);
    g_readEntered.store(false);
    g_resumeRead.store(false);
}

void ResetFreedMonitor() {
    g_freedBlock.store(nullptr);
    g_freedBlockReads.store(0);
}

std::thread ArmTerminator(XmlHandle* handle, void* watchedRead) {
    ResetReadHook();
    g_watchRead.store(watchedRead);
    return std::thread([handle] {
        while (!g_readEntered.load()) std::this_thread::yield();
        const int result = XmlDom::NodeListTerminate(handle);
        Require(result == 0, "terminate releases the block");
        Require(handle->impl == nullptr, "terminate clears the handle");
        g_resumeRead.store(true);
    });
}

std::thread ArmReplacementTerminator(XmlHandle* handle, void* watchedRead, PoolAllocator& allocator, XmlHandle* replacement, XmlNodeId item, int skip = 0) {
    ResetReadHook();
    g_watchSkip.store(skip);
    g_watchRead.store(watchedRead);
    void* const block = handle->impl;
    return std::thread([handle, block, &allocator, replacement, item] {
        while (!g_readEntered.load()) std::this_thread::yield();
        const int result = XmlDom::NodeListTerminate(handle);
        Require(result == 0, "terminate releases the block");
        Require(handle->impl == nullptr, "terminate clears the handle");
        StartPoolListInto(allocator, replacement);
        Require(replacement->impl == block, "the replacement list reuses the terminated block");
        Require(XmlDom::NodeListInsertLast(replacement, item) == 0, "insertLast on the replacement list");
        g_resumeRead.store(true);
    });
}

bool SameItem(const XmlNodeId& left, const XmlNodeId& right) {
    return left.first == right.first && left.second == right.second && left.flag == right.flag;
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

    std::thread terminator = ArmTerminator(&other, &other);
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

    std::thread terminator = ArmTerminator(&list, &list);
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

    std::thread terminator = ArmTerminator(&list, &list);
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

    std::thread terminator = ArmTerminator(&list, &list);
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

    std::thread terminator = ArmTerminator(&dest, &dest);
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

void TestClearStaleHandleReplacedBeforeBlockRead() {
    PoolAllocator allocator{};
    XmlHandle list{nullptr};
    StartPoolListInto(allocator, &list);
    const XmlNodeId staleItem{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    Require(XmlDom::NodeListInsertLast(&list, staleItem) == 0, "insertLast on the list");
    void* const staleBlock = list.impl;

    XmlHandle replacement{nullptr};
    const XmlNodeId replacementItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 2};
    std::thread terminator = ArmReplacementTerminator(&list, &list, allocator, &replacement, replacementItem);

    bool threw = false;
    int result = 0;
    try {
        result = XmlDom::NodeListClear(&list);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a stale handle replaced before the block read clears without throwing");
    Require(result == XmlDom::ListNotInitialized, "the stale handle reports not initialized");
    Require(list.impl == nullptr, "the terminated handle stays cleared");
    Require(replacement.impl == staleBlock, "the replacement list owns the reused block");
    Require(XmlDom::NodeListLength(&replacement) == 1, "the replacement list keeps its items");
    const XmlNodeId kept = XmlDom::NodeListItem(&replacement, 0);
    Require(SameItem(kept, replacementItem), "the replacement item is intact");
    Require(CountLivePoolBlocks(allocator) == 1, "only the replacement block is live");

    Require(XmlDom::NodeListTerminate(&replacement) == 0, "the replacement terminates");
    Require(CountLivePoolBlocks(allocator) == 0, "the replacement block is freed");
}

void TestClearStaleHandleReplacedAfterBlockRead() {
    PoolAllocator allocator{};
    XmlHandle list{nullptr};
    StartPoolListInto(allocator, &list);
    const XmlNodeId staleItem{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    Require(XmlDom::NodeListInsertLast(&list, staleItem) == 0, "insertLast on the list");
    void* const staleBlock = list.impl;

    XmlHandle replacement{nullptr};
    const XmlNodeId replacementItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 2};
    std::thread terminator = ArmReplacementTerminator(&list, &list, allocator, &replacement, replacementItem, 1);

    bool threw = false;
    int result = 0;
    try {
        result = XmlDom::NodeListClear(&list);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a stale handle replaced after the block read clears without throwing");
    Require(result == 0, "the clear that read the handle before the replacement clears its captured state");
    Require(list.impl == nullptr, "the terminated handle stays cleared");
    Require(replacement.impl == staleBlock, "the replacement list owns the reused block");
    Require(XmlDom::NodeListLength(&replacement) == 1, "the replacement list keeps its items");
    const XmlNodeId kept = XmlDom::NodeListItem(&replacement, 0);
    Require(SameItem(kept, replacementItem), "the replacement item is intact");
    Require(CountLivePoolBlocks(allocator) == 1, "only the replacement block is live");

    Require(XmlDom::NodeListTerminate(&replacement) == 0, "the replacement terminates");
    Require(CountLivePoolBlocks(allocator) == 0, "the replacement block is freed");
}

void TestCopyLostSourcePreservesDestination() {
    PoolAllocator allocator{};
    XmlHandle dest{nullptr};
    StartPoolListInto(allocator, &dest);
    const XmlNodeId destItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 3};
    Require(XmlDom::NodeListInsertLast(&dest, destItem) == 0, "insertLast on the destination");
    void* const destBlock = dest.impl;

    XmlHandle source{nullptr};
    StartPoolListInto(allocator, &source);
    const XmlNodeId sourceItem{reinterpret_cast<void*>(0x5555), reinterpret_cast<void*>(0x6666), 4};
    Require(XmlDom::NodeListInsertLast(&source, sourceItem) == 0, "insertLast on the source");

    XmlHandle other = source;
    std::thread terminator = ArmTerminator(&other, &other);
    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &other);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a copy whose source terminates during validation does not throw");
    Require(dest.impl == destBlock, "the copy keeps the destination block");
    Require(XmlDom::NodeListLength(&dest) == 1, "the copy keeps the destination items");
    const XmlNodeId kept = XmlDom::NodeListItem(&dest, 0);
    Require(SameItem(kept, destItem), "the destination item is intact");
    Require(!XmlDom::NodeListIsAvailable(&other), "the terminated source is no longer available");
    Require(CountLivePoolBlocks(allocator) == 1, "only the destination block remains live");

    Require(XmlDom::NodeListTerminate(&dest) == 0, "the destination terminates");
    Require(CountLivePoolBlocks(allocator) == 0, "the destination block is freed");
}

void TestCopyLostSourcePreservesDestinationBeforeBlockRead() {
    PoolAllocator allocator{};
    XmlHandle dest{nullptr};
    StartPoolListInto(allocator, &dest);
    const XmlNodeId destItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 3};
    Require(XmlDom::NodeListInsertLast(&dest, destItem) == 0, "insertLast on the destination");
    void* const destBlock = dest.impl;

    XmlHandle source{nullptr};
    StartPoolListInto(allocator, &source);
    const XmlNodeId sourceItem{reinterpret_cast<void*>(0x5555), reinterpret_cast<void*>(0x6666), 4};
    Require(XmlDom::NodeListInsertLast(&source, sourceItem) == 0, "insertLast on the source");

    XmlHandle other = source;
    std::thread terminator = ArmTerminator(&other, &dest);
    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &other);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a copy whose source terminates before the block read does not throw");
    Require(dest.impl == destBlock, "the copy keeps the destination block");
    Require(XmlDom::NodeListLength(&dest) == 1, "the copy keeps the destination items");
    const XmlNodeId kept = XmlDom::NodeListItem(&dest, 0);
    Require(SameItem(kept, destItem), "the destination item is intact");
    Require(!XmlDom::NodeListIsAvailable(&other), "the terminated source is no longer available");
    Require(CountLivePoolBlocks(allocator) == 1, "only the destination block remains live");

    Require(XmlDom::NodeListTerminate(&dest) == 0, "the destination terminates");
    Require(CountLivePoolBlocks(allocator) == 0, "the destination block is freed");
}

void TestCopyLostSourceLeavesUnownedDestinationNull() {
    TestAllocator allocator{};
    XmlHandle donor{nullptr};
    StartListInto(allocator, &donor);
    const XmlNodeId donorItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 3};
    Require(XmlDom::NodeListInsertLast(&donor, donorItem) == 0, "insertLast on the other list");
    void* const donorBlock = donor.impl;

    XmlHandle dest = donor;

    XmlHandle source{nullptr};
    StartListInto(allocator, &source);
    const XmlNodeId sourceItem{reinterpret_cast<void*>(0x5555), reinterpret_cast<void*>(0x6666), 4};
    Require(XmlDom::NodeListInsertLast(&source, sourceItem) == 0, "insertLast on the source");

    XmlHandle other = source;
    std::thread terminator = ArmTerminator(&other, &other);
    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &other);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a copy whose source terminates during validation does not throw");
    Require(dest.impl == nullptr, "the copy clears an unowned destination handle");
    Require(!XmlDom::NodeListIsAvailable(&dest), "the cleared destination is not available");
    Require(XmlDom::NodeListLength(&donor) == 1, "the other list keeps its item count");
    const XmlNodeId kept = XmlDom::NodeListItem(&donor, 0);
    Require(SameItem(kept, donorItem), "the other list keeps its item");
    Require(CountLiveBlocks(allocator) == 1, "only the other list block remains live");
    Require(donor.impl == donorBlock, "the other list keeps its block");

    XmlDom::NodeListDestroy(&dest);
    Require(CountLiveBlocks(allocator) == 1, "destroying the cleared destination frees no block");
    Require(XmlDom::NodeListLength(&donor) == 1, "the other list still reports its item after the destination destructor");
    const XmlNodeId survived = XmlDom::NodeListItem(&donor, 0);
    Require(SameItem(survived, donorItem), "the other list item survives the destination destructor");

    Require(XmlDom::NodeListTerminate(&donor) == 0, "the other list terminates");
    Require(CountLiveBlocks(allocator) == 0, "the other list block is freed");
}

void TestCopyTerminatedSourceBlockNotRead() {
    TestAllocator allocator{};
    XmlHandle source{nullptr};
    StartListInto(allocator, &source);
    const XmlNodeId item{reinterpret_cast<void*>(0x1111), reinterpret_cast<void*>(0x2222), 1};
    Require(XmlDom::NodeListInsertLast(&source, item) == 0, "insertLast on the source");
    void* const sourceBlock = source.impl;

    XmlHandle other = source;
    XmlHandle dest{nullptr};

    ResetReadHook();
    ResetFreedMonitor();
    g_watchRead.store(&other);
    std::thread terminator([&] {
        while (!g_readEntered.load()) std::this_thread::yield();
        const int result = XmlDom::NodeListTerminate(&other);
        Require(result == 0, "terminate releases the source list");
        Require(other.impl == nullptr, "terminate clears the source handle");
        g_freedBlock.store(sourceBlock);
        g_resumeRead.store(true);
    });

    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &other);
    } catch (const std::logic_error&) {
        threw = true;
    }
    terminator.join();

    Require(!threw, "a copy whose source is freed before the registry lookup does not throw");
    Require(dest.impl == nullptr, "the copy of a freed source installs no block");
    Require(g_freedBlockReads.load() == 0, "the copy never reads the freed source block");
    Require(allocator.blocks.size() == 1, "the copy of a freed source allocates no block");
    Require(CountLiveBlocks(allocator) == 0, "no block remains live");
    Require(!XmlDom::NodeListIsAvailable(&other), "the terminated source is no longer available");
    ResetFreedMonitor();
}

void TestCopyDestinationInitializedDuringValidation() {
    TestAllocator allocator{};
    XmlHandle dest{nullptr};

    XmlHandle source{nullptr};
    StartListInto(allocator, &source);
    const XmlNodeId sourceItem{reinterpret_cast<void*>(0x5555), reinterpret_cast<void*>(0x6666), 4};
    Require(XmlDom::NodeListInsertLast(&source, sourceItem) == 0, "insertLast on the source");
    XmlHandle other = source;

    const XmlNodeId destItem{reinterpret_cast<void*>(0x3333), reinterpret_cast<void*>(0x4444), 3};

    ResetReadHook();
    g_watchRead.store(&dest);
    std::thread initializer([&] {
        while (!g_readEntered.load()) std::this_thread::yield();
        Require(XmlDom::NodeListTerminate(&other) == 0, "terminate releases the source list");
        Require(other.impl == nullptr, "terminate clears the source handle");
        StartListInto(allocator, &dest);
        Require(dest.impl != nullptr, "the second caller initializes the destination");
        Require(XmlDom::NodeListInsertLast(&dest, destItem) == 0, "insertLast on the initialized destination");
        g_resumeRead.store(true);
    });

    bool threw = false;
    try {
        XmlDom::NodeListCopy(&dest, &other);
    } catch (const std::logic_error&) {
        threw = true;
    }
    initializer.join();

    Require(!threw, "a copy whose destination is initialized during validation does not throw");
    Require(dest.impl != nullptr, "the initialized destination keeps its handle");
    Require(XmlDom::NodeListIsAvailable(&dest), "the initialized destination is available");
    Require(XmlDom::NodeListLength(&dest) == 1, "the initialized destination keeps its items");
    const XmlNodeId kept = XmlDom::NodeListItem(&dest, 0);
    Require(SameItem(kept, destItem), "the initialized destination item is intact");
    Require(!XmlDom::NodeListIsAvailable(&other), "the terminated source is no longer available");
    Require(CountLiveBlocks(allocator) == 1, "only the initialized destination block remains live");

    Require(XmlDom::NodeListTerminate(&dest) == 0, "the initialized destination terminates");
    Require(CountLiveBlocks(allocator) == 0, "the initialized destination block is freed");
}

}

int main() {
    TestCopyWhileSourceTerminates();
    TestCopySourceTerminatedBeforeLookup();
    TestClearTerminatedBeforeLookup();
    TestTerminateRacesWithTerminate();
    TestSelfCopyTerminatedBeforeLookup();
    TestCopyDestinationTerminatedBeforeLookup();
    TestClearStaleHandleReplacedBeforeBlockRead();
    TestClearStaleHandleReplacedAfterBlockRead();
    TestCopyLostSourcePreservesDestination();
    TestCopyLostSourcePreservesDestinationBeforeBlockRead();
    TestCopyLostSourceLeavesUnownedDestinationNull();
    TestCopyTerminatedSourceBlockNotRead();
    TestCopyDestinationInitializedDuringValidation();
    return 0;
}
