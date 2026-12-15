#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <vector>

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
    std::fprintf(stderr, "libwebrtc rtcp::CompoundPacket check failed at line %u\n", location.line());
    std::abort();
}

enum class Access { ReadWrite, ReadOnly, None };

struct GuardedPages {
    std::size_t pageSize = 0;
    std::size_t size = 0;
    unsigned char* base = nullptr;

    explicit GuardedPages(std::size_t bytes = 1) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        size = (bytes + pageSize - 1) / pageSize * pageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        size = (bytes + pageSize - 1) / pageSize * pageSize;
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        base = mapped == MAP_FAILED ? nullptr : static_cast<unsigned char*>(mapped);
#endif
        Require(base != nullptr);
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    template<typename T> T* As(std::size_t offset = 0) const { return reinterpret_cast<T*>(base + offset); }

    void Protect(Access access, std::size_t offset = 0) const {
#ifdef _WIN32
        DWORD previous = 0;
        const DWORD mode = access == Access::ReadWrite ? PAGE_READWRITE : access == Access::ReadOnly ? PAGE_READONLY : PAGE_NOACCESS;
        Require(VirtualProtect(base + offset, size - offset, mode, &previous) != 0);
#else
        const int mode = access == Access::ReadWrite ? PROT_READ | PROT_WRITE : access == Access::ReadOnly ? PROT_READ : PROT_NONE;
        Require(mprotect(base + offset, size - offset, mode) == 0);
#endif
    }
};

template<typename TAction> bool ThrowsInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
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
using BlockLengthFunction = std::size_t (APS5_VABI*)(const void* packet);
using CreateFunction = bool (APS5_VABI*)(const void* packet, std::uint8_t* buffer, std::size_t* index, std::size_t maxLength, void* function, PacketReady call);
using DeletingDestructor = void (APS5_VABI*)(void* packet);

struct FakePacket {
    const void* vtable;
    int id;
    std::size_t length;
    bool createSucceeds;
};

std::vector<int> deleted;
std::vector<int> created;

void APS5_VABI FakeDestroy(void*) {}
void APS5_VABI FakeDelete(void* packet) { deleted.push_back(static_cast<FakePacket*>(packet)->id); }
std::size_t APS5_VABI FakeBlockLength(const void* packet) { return static_cast<const FakePacket*>(packet)->length; }
bool APS5_VABI FakeCreate(const void* packet, std::uint8_t* buffer, std::size_t* index, std::size_t, void*, PacketReady) {
    const auto* fake = static_cast<const FakePacket*>(packet);
    created.push_back(fake->id);
    if (!fake->createSucceeds) return false;
    buffer[*index] = static_cast<std::uint8_t>(fake->id);
    *index += 1;
    return true;
}

void* const FakeVtable[] = {
    reinterpret_cast<void*>(&FakeDestroy), reinterpret_cast<void*>(&FakeDelete),
    reinterpret_cast<void*>(&FakeBlockLength), reinterpret_cast<void*>(&FakeCreate)};

FakePacket Fake(int id, std::size_t length = 4, bool createSucceeds = true) {
    return FakePacket {FakeVtable, id, length, createSucceeds};
}

void* ConsoleAllocate(std::size_t bytes) {
    if (bytes < 0x1000) return malloc_nid_postfix(bytes);
    auto* raw = static_cast<std::uint8_t*>(malloc_nid_postfix(bytes + 0x27));
    const auto aligned = (reinterpret_cast<std::uintptr_t>(raw) + 0x27) & ~std::uintptr_t {0x1f};
    reinterpret_cast<void**>(aligned)[-1] = raw;
    return reinterpret_cast<void*>(aligned);
}

void Append(WebRtcRtcpCompoundPacket& compound, std::vector<FakePacket>& packets, std::size_t capacity) {
    auto** storage = static_cast<void**>(ConsoleAllocate(capacity * sizeof(void*)));
    for (std::size_t index = 0; index < packets.size(); ++index) storage[index] = &packets[index];
    compound.appendedBegin = storage;
    compound.appendedEnd = storage + packets.size();
    compound.appendedCapacity = storage + capacity;
}

template<typename TFunction> TFunction Slot(const WebRtcRtcpCompoundPacket& compound, int slot) {
    return reinterpret_cast<TFunction>(static_cast<void* const*>(compound.vtable)[slot]);
}

void TestConstructor() {
    WebRtcRtcpCompoundPacket compound;
    compound.senderSsrc = 0xffffffffu;
    compound.appendedBegin = reinterpret_cast<void**>(std::uintptr_t {8});
    compound.appendedEnd = compound.appendedBegin;
    compound.appendedCapacity = compound.appendedBegin;
    const int before = allocations;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Require(allocations == before && compound.vtable != nullptr && compound.senderSsrc == 0);
    Require(compound.appendedBegin == nullptr && compound.appendedEnd == nullptr && compound.appendedCapacity == nullptr);
    Require(Slot<BlockLengthFunction>(compound, 2)(&compound) == 0);
    std::size_t index = 3;
    Require(Slot<CreateFunction>(compound, 3)(&compound, nullptr, &index, 0, nullptr, nullptr) && index == 3);
    const int freesBefore = frees;
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(frees == freesBefore);
}

void TestDestructorDeletesEveryAppendedPacket() {
    std::vector<FakePacket> packets {Fake(1), Fake(2), Fake(3)};
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Append(compound, packets, 4);
    void** storage = compound.appendedBegin;
    deleted.clear();
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(deleted == std::vector<int> {1, 2, 3});
    Require(lastFreed == storage);
    Require(compound.appendedBegin == nullptr && compound.appendedEnd == nullptr && compound.appendedCapacity == nullptr);
}

void TestStorageOf4096BytesKeepsTheRawPointer() {
    std::vector<FakePacket> small(511, Fake(7));
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Append(compound, small, 511);
    void** smallStorage = compound.appendedBegin;
    deleted.clear();
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(deleted.size() == 511 && lastFreed == smallStorage);

    std::vector<FakePacket> big(2, Fake(8));
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Append(compound, big, 512);
    void* raw = compound.appendedBegin[-1];
    deleted.clear();
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(deleted.size() == 2 && lastFreed == raw);
}

void TestVtableForwardsToAppendedPackets() {
    std::vector<FakePacket> packets {Fake(1, 12), Fake(2, 20, false), Fake(3, 8)};
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Append(compound, packets, 3);
    Require(Slot<BlockLengthFunction>(compound, 2)(&compound) == 40);
    std::array<std::uint8_t, 4> buffer {};
    std::size_t index = 0;
    created.clear();
    Require(!Slot<CreateFunction>(compound, 3)(&compound, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(created == std::vector<int> {1, 2} && index == 1 && buffer[0] == 1);
    packets[1].createSucceeds = true;
    index = 0;
    created.clear();
    Require(Slot<CreateFunction>(compound, 3)(&compound, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(created == std::vector<int> {1, 2, 3} && index == 3 && buffer[1] == 2 && buffer[2] == 3);
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
}

void TestDeletingDestructorFreesTheObject() {
    auto* compound = static_cast<WebRtcRtcpCompoundPacket*>(_Znwm_nid_postfix(sizeof(WebRtcRtcpCompoundPacket)));
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(compound);
    std::vector<FakePacket> packets {Fake(5)};
    Append(*compound, packets, 1);
    deleted.clear();
    Slot<DeletingDestructor>(*compound, 1)(compound);
    Require(deleted == std::vector<int> {5} && lastFreed == compound);
}

void TestNullArgumentsThrow() {
    RequireInvalidArgument([] { _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(nullptr); });
}

}

void TestInaccessibleGuestPointersThrow() {
    const int freesBefore = frees;
    GuardedPages hidden;
    hidden.Protect(Access::None);
    Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(hidden.As<WebRtcRtcpCompoundPacket>()); }));
    Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(hidden.As<WebRtcRtcpCompoundPacket>()); }));
    GuardedPages readOnly;
    auto* constant = readOnly.As<WebRtcRtcpCompoundPacket>();
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(constant);
    readOnly.Protect(Access::ReadOnly);
    Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(constant); }));
    Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(constant); }));

    std::vector<FakePacket> packets {Fake(1), FakePacket {hidden.As<void>(), 2, 4, true}, Fake(3)};
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Append(compound, packets, 3);
    deleted.clear();
    Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound); }));
    Require(ThrowsInvalidArgument([&] { Slot<BlockLengthFunction>(compound, 2)(&compound); }));
    Require(deleted.empty() && frees == freesBefore && compound.appendedBegin != nullptr);
    packets[1] = Fake(2);

    GuardedPages list(2 * hidden.pageSize);
    auto** tail = list.As<void*>(list.pageSize - 2 * sizeof(void*));
    tail[0] = &packets[0];
    tail[1] = &packets[2];
    list.Protect(Access::None, list.pageSize);
    WebRtcRtcpCompoundPacket huge;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&huge);
    huge.appendedBegin = tail;
    huge.appendedEnd = tail + (std::size_t {1} << 40);
    huge.appendedCapacity = huge.appendedEnd;
    Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&huge); }));
    Require(ThrowsInvalidArgument([&] { Slot<BlockLengthFunction>(huge, 2)(&huge); }));
    Require(deleted.empty() && frees == freesBefore);

    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(deleted == std::vector<int> {1, 2, 3} && frees == freesBefore + 1);
}

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("faults on") != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

void AppendPacket(WebRtcRtcpCompoundPacket* compound, void** holder) {
    _ZN6webrtc4rtcp14CompoundPacket6AppendENSt8__sce_v210unique_ptrINS0_10RtcpPacketENS2_14default_deleteIS4_EEEE_nid_postfix(compound, holder);
}

void TestAppendGrowsLikeTheConsoleVector() {
    std::vector<FakePacket> packets;
    for (int id = 0; id < 600; ++id)
        packets.push_back(Fake(id, static_cast<std::size_t>(id % 5)));
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    std::size_t capacity = 0;
    std::size_t length = 0;
    int reallocations = 0;
    const int freesBefore = frees;
    for (std::size_t index = 0; index < packets.size(); ++index) {
        void** previous = compound.appendedBegin;
        void* holder = &packets[index];
        AppendPacket(&compound, &holder);
        Require(holder == nullptr);
        if (index == capacity) {
            capacity = std::max(index + 1, capacity + capacity / 2);
            ++reallocations;
            Require(compound.appendedBegin != previous);
        } else {
            Require(compound.appendedBegin == previous);
        }
        length += packets[index].length;
        Require(static_cast<std::size_t>(compound.appendedEnd - compound.appendedBegin) == index + 1);
        Require(static_cast<std::size_t>(compound.appendedCapacity - compound.appendedBegin) == capacity);
    }
    Require(frees == freesBefore + reallocations - 1);
    for (std::size_t index = 0; index < packets.size(); ++index)
        Require(compound.appendedBegin[index] == &packets[index]);
    Require(capacity * sizeof(void*) >= 0x1000);
    Require(Slot<BlockLengthFunction>(compound, 2)(&compound) == length);
    void* raw = compound.appendedBegin[-1];
    deleted.clear();
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(deleted.size() == packets.size() && deleted.front() == 0 && deleted.back() == 599 && lastFreed == raw);
}

void TestAppendUsesSpareCapacity() {
    std::vector<FakePacket> packets {Fake(1, 12), Fake(2, 20)};
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    Append(compound, packets, 3);
    void** storage = compound.appendedBegin;
    FakePacket third = Fake(3, 8);
    void* holder = &third;
    const int allocationsBefore = allocations;
    const int freesBefore = frees;
    AppendPacket(&compound, &holder);
    Require(holder == nullptr && allocations == allocationsBefore && frees == freesBefore);
    Require(compound.appendedBegin == storage && compound.appendedEnd == storage + 3 && compound.appendedCapacity == storage + 3 && storage[2] == &third);
    std::array<std::uint8_t, 4> buffer {};
    std::size_t index = 0;
    created.clear();
    Require(Slot<CreateFunction>(compound, 3)(&compound, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(created == std::vector<int> {1, 2, 3} && index == 3 && buffer[2] == 3);
    FakePacket fourth = Fake(4);
    holder = &fourth;
    AppendPacket(&compound, &holder);
    Require(compound.appendedCapacity - compound.appendedBegin == 4 && compound.appendedBegin[3] == &fourth && lastFreed == storage);
    deleted.clear();
    _ZN6webrtc4rtcp14CompoundPacketD1Ev_nid_postfix(&compound);
    Require(deleted == std::vector<int> {1, 2, 3, 4});
}

void TestAppendChecksAndFaults() {
    WebRtcRtcpCompoundPacket compound;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&compound);
    void* empty = nullptr;
    try {
        AppendPacket(&compound, &empty);
        Require(false);
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("Check failed: packet") != std::string_view::npos);
    }
    Require(compound.appendedBegin == nullptr);

    FakePacket packet = Fake(9);
    void* holder = &packet;
    GuardedPages hidden;
    hidden.Protect(Access::None);
    GuardedPages readOnly;
    *readOnly.As<void*>() = &packet;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(readOnly.As<WebRtcRtcpCompoundPacket>(64));
    readOnly.Protect(Access::ReadOnly);
    RequireFault([&] { AppendPacket(&compound, nullptr); });
    RequireFault([&] { AppendPacket(&compound, hidden.As<void*>()); });
    RequireFault([&] { AppendPacket(&compound, readOnly.As<void*>()); });
    RequireFault([&] { AppendPacket(nullptr, &holder); });
    RequireFault([&] { AppendPacket(hidden.As<WebRtcRtcpCompoundPacket>(), &holder); });
    RequireFault([&] { AppendPacket(readOnly.As<WebRtcRtcpCompoundPacket>(64), &holder); });
    Require(holder == &packet && compound.appendedBegin == nullptr);

    GuardedPages list;
    WebRtcRtcpCompoundPacket unreadable;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&unreadable);
    unreadable.appendedBegin = list.As<void*>();
    unreadable.appendedEnd = unreadable.appendedBegin + 2;
    unreadable.appendedCapacity = unreadable.appendedEnd;
    list.Protect(Access::None);
    const int allocationsBefore = allocations;
    const int freesBefore = frees;
    RequireFault([&] { AppendPacket(&unreadable, &holder); });
    Require(holder == &packet && allocations == allocationsBefore + 1 && frees == freesBefore + 1 && unreadable.appendedBegin == list.As<void*>());

    WebRtcRtcpCompoundPacket full;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&full);
    full.appendedBegin = list.As<void*>();
    full.appendedEnd = full.appendedBegin;
    full.appendedCapacity = full.appendedBegin + 2;
    RequireFault([&] { AppendPacket(&full, &holder); });
    list.Protect(Access::ReadOnly);
    RequireFault([&] { AppendPacket(&full, &holder); });
    Require(holder == &packet && full.appendedEnd == full.appendedBegin);

    WebRtcRtcpCompoundPacket broken;
    _ZN6webrtc4rtcp14CompoundPacketC1Ev_nid_postfix(&broken);
    broken.appendedBegin = reinterpret_cast<void**>(std::uintptr_t {64});
    broken.appendedEnd = reinterpret_cast<void**>(std::uintptr_t {32});
    broken.appendedCapacity = broken.appendedBegin;
    RequireInvalidArgument([&] { AppendPacket(&broken, &holder); });
    Require(holder == &packet);
}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestConstructor();
    TestDestructorDeletesEveryAppendedPacket();
    TestStorageOf4096BytesKeepsTheRawPointer();
    TestVtableForwardsToAppendedPackets();
    TestDeletingDestructorFreesTheObject();
    TestNullArgumentsThrow();
    TestInaccessibleGuestPointersThrow();
    TestAppendGrowsLikeTheConsoleVector();
    TestAppendUsesSpareCapacity();
    TestAppendChecksAndFaults();
    return 0;
}
