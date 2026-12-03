#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void* lastFreed = nullptr;
int allocations = 0;
int frees = 0;

void* APS5_VABI TestAllocate(std::size_t size) { ++allocations; return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { lastFreed = pointer; ++frees; std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { ++allocations; return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { ++allocations; return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    ++allocations;
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc rtcp::ReceiverReport check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

using PacketReady = void (APS5_VABI*)(void* function, const std::uint8_t* data, std::size_t size);
using DestructorFunction = void (APS5_VABI*)(WebRtcRtcpReceiverReport* report);
using BlockLengthFunction = std::size_t (APS5_VABI*)(const WebRtcRtcpReceiverReport* report);
using CreateFunction = bool (APS5_VABI*)(const WebRtcRtcpReceiverReport* report, std::uint8_t* buffer, std::size_t* index, std::size_t maxLength, void* function, PacketReady call);

template<typename TFunction> TFunction Slot(const WebRtcRtcpReceiverReport& report, int slot) {
    return reinterpret_cast<TFunction>(static_cast<void* const*>(report.vtable)[slot]);
}

std::size_t BlockLength(const WebRtcRtcpReceiverReport& report) { return Slot<BlockLengthFunction>(report, 2)(&report); }

bool Create(const WebRtcRtcpReceiverReport& report, std::uint8_t* buffer, std::size_t* index, std::size_t maxLength, void* function, PacketReady call) {
    return Slot<CreateFunction>(report, 3)(&report, buffer, index, maxLength, function, call);
}

void* ConsoleAllocate(std::size_t bytes) {
    if (bytes < 0x1000) return malloc_nid_postfix(bytes);
    auto* raw = static_cast<std::uint8_t*>(malloc_nid_postfix(bytes + 0x27));
    const auto aligned = (reinterpret_cast<std::uintptr_t>(raw) + 0x27) & ~std::uintptr_t {0x1f};
    reinterpret_cast<void**>(aligned)[-1] = raw;
    return reinterpret_cast<void*>(aligned);
}

WebRtcRtcpReportBlock Block(std::uint32_t seed, std::int32_t cumulativeLost) {
    return WebRtcRtcpReportBlock {seed, static_cast<std::uint8_t>(seed + 1), cumulativeLost, seed + 2, seed + 3, seed + 4, seed + 5};
}

void SetBlocks(WebRtcRtcpReceiverReport& report, const std::vector<WebRtcRtcpReportBlock>& blocks, std::size_t capacity) {
    auto* storage = static_cast<WebRtcRtcpReportBlock*>(ConsoleAllocate(capacity * sizeof(WebRtcRtcpReportBlock)));
    for (std::size_t index = 0; index < blocks.size(); ++index) storage[index] = blocks[index];
    report.reportBlocksBegin = storage;
    report.reportBlocksEnd = storage + blocks.size();
    report.reportBlocksCapacity = storage + capacity;
}

void Destroy(WebRtcRtcpReceiverReport& report) { Slot<DestructorFunction>(report, 0)(&report); }

struct Sent {
    std::vector<std::vector<std::uint8_t>> packets;
};

void APS5_VABI Collect(void* function, const std::uint8_t* data, std::size_t size) {
    static_cast<Sent*>(function)->packets.emplace_back(data, data + size);
}

void TestConstructor() {
    WebRtcRtcpReceiverReport report;
    report.senderSsrc = 0xffffffffu;
    report.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(std::uintptr_t {8});
    report.reportBlocksEnd = report.reportBlocksBegin;
    report.reportBlocksCapacity = report.reportBlocksBegin;
    const int before = allocations;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&report);
    Require(allocations == before && report.vtable != nullptr && report.senderSsrc == 0);
    Require(report.reportBlocksBegin == nullptr && report.reportBlocksEnd == nullptr && report.reportBlocksCapacity == nullptr);
    Require(BlockLength(report) == 8);
    const int freesBefore = frees;
    Destroy(report);
    Require(frees == freesBefore);
}

void TestCreateWithoutBlocks() {
    WebRtcRtcpReceiverReport report;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&report);
    report.senderSsrc = 0x12345678u;
    std::array<std::uint8_t, 8> buffer {};
    std::size_t index = 0;
    Require(Create(report, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(index == 8 && buffer == std::array<std::uint8_t, 8> {0x80, 201, 0x00, 0x01, 0x12, 0x34, 0x56, 0x78});
    index = 0;
    RequireInvalidArgument([&] { Create(report, nullptr, &index, buffer.size(), nullptr, nullptr); });
    RequireInvalidArgument([&] { Create(report, buffer.data(), nullptr, buffer.size(), nullptr, nullptr); });
    Destroy(report);
}

void TestCreateWritesEveryReportBlock() {
    WebRtcRtcpReceiverReport report;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&report);
    report.senderSsrc = 0x01020304u;
    SetBlocks(report, {Block(0x11223344u, -2), Block(0xa0b0c0d0u, 0x7fffff)}, 3);
    Require(BlockLength(report) == 56);
    std::vector<std::uint8_t> buffer(60, 0xee);
    std::size_t index = 2;
    Require(Create(report, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    const std::vector<std::uint8_t> expected {
        0xee, 0xee,
        0x82, 201, 0x00, 0x0d, 0x01, 0x02, 0x03, 0x04,
        0x11, 0x22, 0x33, 0x44, 0x45, 0xff, 0xff, 0xfe, 0x11, 0x22, 0x33, 0x46,
        0x11, 0x22, 0x33, 0x47, 0x11, 0x22, 0x33, 0x48, 0x11, 0x22, 0x33, 0x49,
        0xa0, 0xb0, 0xc0, 0xd0, 0xd1, 0x7f, 0xff, 0xff, 0xa0, 0xb0, 0xc0, 0xd2,
        0xa0, 0xb0, 0xc0, 0xd3, 0xa0, 0xb0, 0xc0, 0xd4, 0xa0, 0xb0, 0xc0, 0xd5,
        0xee, 0xee};
    Require(index == 58 && buffer == expected);
    WebRtcRtcpReportBlock* storage = report.reportBlocksBegin;
    Destroy(report);
    Require(lastFreed == storage && report.reportBlocksBegin == nullptr && report.reportBlocksEnd == nullptr && report.reportBlocksCapacity == nullptr);
}

void TestFullBufferIsSentFirst() {
    WebRtcRtcpReceiverReport report;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&report);
    report.senderSsrc = 7;
    std::array<std::uint8_t, 12> buffer {1, 2, 3, 4, 5, 6};
    std::size_t index = 6;
    Sent sent;
    Require(Create(report, buffer.data(), &index, buffer.size(), &sent, &Collect));
    Require(sent.packets.size() == 1 && sent.packets[0] == std::vector<std::uint8_t> {1, 2, 3, 4, 5, 6});
    Require(index == 8 && buffer[0] == 0x80 && buffer[1] == 201 && buffer[7] == 7);
    index = 6;
    RequireInvalidArgument([&] { Create(report, buffer.data(), &index, buffer.size(), nullptr, nullptr); });
    index = 0;
    Require(!Create(report, buffer.data(), &index, 4, &sent, &Collect) && index == 0 && sent.packets.size() == 1);
    Destroy(report);
}

void TestMoreThan31BlocksThrow() {
    WebRtcRtcpReceiverReport report;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&report);
    SetBlocks(report, std::vector<WebRtcRtcpReportBlock>(31, Block(1, 0)), 32);
    std::vector<std::uint8_t> buffer(8 + 32 * 24);
    std::size_t index = 0;
    Require(Create(report, buffer.data(), &index, buffer.size(), nullptr, nullptr) && index == 8 + 31 * 24 && buffer[0] == 0x9f);
    report.reportBlocksEnd = report.reportBlocksCapacity;
    index = 0;
    RequireInvalidArgument([&] { Create(report, buffer.data(), &index, buffer.size(), nullptr, nullptr); });
    Destroy(report);
}

void TestStorageOf4096BytesKeepsTheRawPointer() {
    WebRtcRtcpReceiverReport report;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&report);
    SetBlocks(report, {Block(1, 0)}, 146);
    WebRtcRtcpReportBlock* small = report.reportBlocksBegin;
    Destroy(report);
    Require(lastFreed == small);
    SetBlocks(report, {Block(1, 0)}, 147);
    void* raw = reinterpret_cast<void**>(report.reportBlocksBegin)[-1];
    Destroy(report);
    Require(lastFreed == raw);
}

void TestDeletingDestructorFreesTheObject() {
    auto* report = static_cast<WebRtcRtcpReceiverReport*>(_Znwm_nid_postfix(sizeof(WebRtcRtcpReceiverReport)));
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(report);
    SetBlocks(*report, {Block(1, 0)}, 1);
    const int before = frees;
    Slot<DestructorFunction>(*report, 1)(report);
    Require(frees == before + 2 && lastFreed == report);
}

void TestNullArgumentsThrow() {
    RequireInvalidArgument([] { _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(nullptr); });
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 4, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 4);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize * 2; }
    unsigned char* AfterGuard() const { return base + pageSize * 3; }
};

void TestGuardedPointers() {
    GuardedPages pages;
    WebRtcRtcpReceiverReport validReport;
    _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(&validReport);
    const auto destroyFn = Slot<DestructorFunction>(validReport, 0);
    const auto deleteFn = Slot<DestructorFunction>(validReport, 1);
    const auto blockLengthFn = Slot<BlockLengthFunction>(validReport, 2);
    const auto createFn = Slot<CreateFunction>(validReport, 3);

    errno = EAGAIN;
    const int freesBefore = frees;
    auto* guardReport = reinterpret_cast<WebRtcRtcpReceiverReport*>(pages.Guard());
    auto* roReport = reinterpret_cast<WebRtcRtcpReceiverReport*>(pages.ReadOnly());
    auto* straddlingReport = reinterpret_cast<WebRtcRtcpReceiverReport*>(pages.Guard() - sizeof(void*));
    for (WebRtcRtcpReceiverReport* invalid : {guardReport, roReport, straddlingReport}) {
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp14ReceiverReportC1Ev_nid_postfix(invalid); });
        RequireInvalidArgument([&] { destroyFn(invalid); });
        RequireInvalidArgument([&] { deleteFn(invalid); });
    }
    RequireInvalidArgument([&] { blockLengthFn(nullptr); });
    RequireInvalidArgument([&] { blockLengthFn(guardReport); });
    RequireInvalidArgument([&] { blockLengthFn(straddlingReport); });

    std::array<std::uint8_t, 64> packet{};
    std::size_t index = 0;
    RequireInvalidArgument([&] { createFn(nullptr, packet.data(), &index, packet.size(), nullptr, nullptr); });
    RequireInvalidArgument([&] { createFn(guardReport, packet.data(), &index, packet.size(), nullptr, nullptr); });
    RequireInvalidArgument([&] { createFn(&validReport, pages.Guard(), &index, 64, nullptr, nullptr); });
    RequireInvalidArgument([&] { createFn(&validReport, pages.ReadOnly(), &index, 64, nullptr, nullptr); });
    RequireInvalidArgument([&] { createFn(&validReport, packet.data(), reinterpret_cast<std::size_t*>(pages.Guard()), packet.size(), nullptr, nullptr); });
    RequireInvalidArgument([&] { createFn(&validReport, packet.data(), reinterpret_cast<std::size_t*>(pages.ReadOnly()), packet.size(), nullptr, nullptr); });

    index = 6;
    RequireInvalidArgument([&] {
        createFn(&validReport, packet.data(), &index, 12, nullptr, reinterpret_cast<PacketReady>(pages.ReadOnly()));
    });
    Require(index == 6);

    WebRtcRtcpReceiverReport badVtable = validReport;
    badVtable.vtable = pages.Guard();
    index = 0;
    RequireInvalidArgument([&] { createFn(&badVtable, packet.data(), &index, packet.size(), nullptr, nullptr); });

    void* const nonExecVtable[] = {nullptr, nullptr, pages.ReadOnly(), nullptr};
    WebRtcRtcpReceiverReport nonExecReport = validReport;
    nonExecReport.vtable = nonExecVtable;
    RequireInvalidArgument([&] { createFn(&nonExecReport, packet.data(), &index, packet.size(), nullptr, nullptr); });

    WebRtcRtcpReceiverReport badBlocks = validReport;
    badBlocks.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(pages.Guard());
    badBlocks.reportBlocksEnd = badBlocks.reportBlocksBegin + 1;
    badBlocks.reportBlocksCapacity = badBlocks.reportBlocksEnd;
    RequireInvalidArgument([&] { createFn(&badBlocks, packet.data(), &index, packet.size(), nullptr, nullptr); });

    WebRtcRtcpReceiverReport badBigStorage = validReport;
    badBigStorage.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(pages.AfterGuard());
    badBigStorage.reportBlocksEnd = badBigStorage.reportBlocksBegin;
    badBigStorage.reportBlocksCapacity = badBigStorage.reportBlocksBegin + 147;
    RequireInvalidArgument([&] { destroyFn(&badBigStorage); });

    std::vector<unsigned char> forgedBig(147 * sizeof(WebRtcRtcpReportBlock) + 0x80, 0);
    const auto alignedForged = (reinterpret_cast<std::uintptr_t>(forgedBig.data()) + 0x3f) & ~std::uintptr_t{0x1f};
    reinterpret_cast<void**>(alignedForged)[-1] = reinterpret_cast<void*>(std::uintptr_t{0x10});
    WebRtcRtcpReceiverReport badBackPointer = validReport;
    badBackPointer.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(alignedForged);
    badBackPointer.reportBlocksEnd = badBackPointer.reportBlocksBegin;
    badBackPointer.reportBlocksCapacity = badBackPointer.reportBlocksBegin + 147;
    RequireInvalidArgument([&] { destroyFn(&badBackPointer); });
    Require(badBackPointer.reportBlocksBegin == reinterpret_cast<WebRtcRtcpReportBlock*>(alignedForged));

    reinterpret_cast<void**>(alignedForged)[-1] = forgedBig.data();
    if (((reinterpret_cast<std::uintptr_t>(forgedBig.data()) + 0x27) & ~std::uintptr_t{0x1f}) == alignedForged) {
        reinterpret_cast<void**>(alignedForged)[-1] = reinterpret_cast<void*>(alignedForged - 0x28);
    }
    RequireInvalidArgument([&] { destroyFn(&badBackPointer); });

    WebRtcRtcpReceiverReport unalignedBig = validReport;
    unalignedBig.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(alignedForged + 8);
    unalignedBig.reportBlocksEnd = unalignedBig.reportBlocksBegin;
    unalignedBig.reportBlocksCapacity = unalignedBig.reportBlocksBegin + 147;
    RequireInvalidArgument([&] { destroyFn(&unalignedBig); });

    WebRtcRtcpReceiverReport roSmallStorage = validReport;
    roSmallStorage.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(pages.ReadOnly());
    roSmallStorage.reportBlocksEnd = roSmallStorage.reportBlocksBegin + 1;
    roSmallStorage.reportBlocksCapacity = roSmallStorage.reportBlocksBegin + 1;
    RequireInvalidArgument([&] { destroyFn(&roSmallStorage); });

    WebRtcRtcpReceiverReport guardSmallStorage = validReport;
    guardSmallStorage.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(pages.Guard());
    guardSmallStorage.reportBlocksEnd = guardSmallStorage.reportBlocksBegin + 1;
    guardSmallStorage.reportBlocksCapacity = guardSmallStorage.reportBlocksBegin + 1;
    RequireInvalidArgument([&] { destroyFn(&guardSmallStorage); });

    std::array<WebRtcRtcpReportBlock, 2> stackBlocks{};
    WebRtcRtcpReceiverReport stackSmallStorage = validReport;
    stackSmallStorage.reportBlocksBegin = stackBlocks.data();
    stackSmallStorage.reportBlocksEnd = stackBlocks.data() + 1;
    stackSmallStorage.reportBlocksCapacity = stackBlocks.data() + stackBlocks.size();
    RequireInvalidArgument([&] { destroyFn(&stackSmallStorage); });
    Require(stackSmallStorage.reportBlocksBegin == stackBlocks.data());

    std::vector<unsigned char> unownedBig(147 * sizeof(WebRtcRtcpReportBlock) + 0x27, 0);
    const auto alignedUnowned = (reinterpret_cast<std::uintptr_t>(unownedBig.data()) + 0x27) & ~std::uintptr_t{0x1f};
    reinterpret_cast<void**>(alignedUnowned)[-1] = unownedBig.data();
    WebRtcRtcpReceiverReport unownedBigReport = validReport;
    unownedBigReport.reportBlocksBegin = reinterpret_cast<WebRtcRtcpReportBlock*>(alignedUnowned);
    unownedBigReport.reportBlocksEnd = unownedBigReport.reportBlocksBegin;
    unownedBigReport.reportBlocksCapacity = unownedBigReport.reportBlocksBegin + 147;
    RequireInvalidArgument([&] { destroyFn(&unownedBigReport); });
    Require(unownedBigReport.reportBlocksBegin == reinterpret_cast<WebRtcRtcpReportBlock*>(alignedUnowned));

    auto* undersizedSmall = static_cast<WebRtcRtcpReportBlock*>(malloc_nid_postfix(sizeof(WebRtcRtcpReportBlock)));
    Require(undersizedSmall != nullptr);
    WebRtcRtcpReceiverReport undersizedSmallReport = validReport;
    undersizedSmallReport.reportBlocksBegin = undersizedSmall;
    undersizedSmallReport.reportBlocksEnd = undersizedSmall;
    undersizedSmallReport.reportBlocksCapacity = undersizedSmall + 4;
    RequireInvalidArgument([&] { destroyFn(&undersizedSmallReport); });
    Require(undersizedSmallReport.reportBlocksBegin == undersizedSmall);

    WebRtcRtcpReceiverReport stackDeleteReport = validReport;
    SetBlocks(stackDeleteReport, {Block(1, 0)}, 1);
    WebRtcRtcpReportBlock* ownedBlocks = stackDeleteReport.reportBlocksBegin;
    RequireInvalidArgument([&] { deleteFn(&stackDeleteReport); });
    Require(stackDeleteReport.reportBlocksBegin == ownedBlocks);

    Require(frees == freesBefore && errno == EAGAIN);
    free_nid_postfix(undersizedSmall);
    Destroy(stackDeleteReport);
    Destroy(validReport);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestConstructor();
    TestCreateWithoutBlocks();
    TestCreateWritesEveryReportBlock();
    TestFullBufferIsSentFirst();
    TestMoreThan31BlocksThrow();
    TestStorageOf4096BytesKeepsTheRawPointer();
    TestDeletingDestructorFreesTheObject();
    TestNullArgumentsThrow();
    TestGuardedPointers();
    return 0;
}
