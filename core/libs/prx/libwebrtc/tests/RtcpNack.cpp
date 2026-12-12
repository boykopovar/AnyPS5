#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace {

std::unordered_map<void*, std::size_t> allocations;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Nack check failed at line %u\n", location.line());
        std::abort();
    }
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    auto* pointer = std::malloc(size);
    allocations.emplace(pointer, size);
    return pointer;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    Require(allocations.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t size) { return Allocate_nid_no_patch(size); }
void* APS5_VABI Realign_nid_no_patch(void* pointer, std::size_t size, std::size_t) { return Reallocate_nid_no_patch(pointer, size); }
int APS5_VABI PosixAlign_nid_no_patch(void** pointer, std::size_t alignment, std::size_t size) {
    *pointer = Align_nid_no_patch(alignment, size);
    return *pointer ? 0 : 12;
}

bool Parse(WebRtcRtcpNack& nack, const std::vector<std::uint8_t>& payload) {
    WebRtcRtcpCommonHeader header {205, 1, 0, static_cast<std::uint32_t>(payload.size()), payload.data()};
    return _ZN6webrtc4rtcp4Nack5ParseERKNS0_12CommonHeaderE_nid_postfix(&nack, &header);
}

void CheckIds(const WebRtcRtcpNack& nack, const std::vector<std::uint16_t>& expected) {
    Require(static_cast<std::size_t>(nack.packetIds.end - nack.packetIds.begin) == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
        Require(nack.packetIds.begin[i] == expected[i]);
}

void Destroy(WebRtcRtcpNack& nack) {
    if (nack.packed.begin) _ZdlPv_nid_postfix(nack.packed.begin);
    if (nack.packetIds.begin) _ZdlPv_nid_postfix(nack.packetIds.begin);
}

void TestWraparound() {
    WebRtcRtcpNack nack {};
    Require(Parse(nack, {0,0,0,1,0,0,0,2,0xff,0xff,0x80,0x01}));
    CheckIds(nack, {65535, 0, 15});
    Destroy(nack);
}

void TestParsing() {
    WebRtcRtcpNack nack {};
    const int sentinel = 1;
    nack.vtable = &sentinel;
    for (std::size_t size = 0; size < 12; ++size) {
        const auto before = nack;
        Require(!Parse(nack, std::vector<std::uint8_t>(size)));
        Require(std::memcmp(&before, &nack, sizeof(nack)) == 0);
    }
    Require(Parse(nack, {0x12,0x34,0x56,0x78,0x9a,0xbc,0xde,0xf0,0x12,0x34,0x81,0x02}));
    Require(nack.vtable == &sentinel);
    Require(nack.senderSsrc == 0x12345678 && nack.mediaSsrc == 0x9abcdef0);
    Require(nack.packed.end - nack.packed.begin == 1);
    Require(nack.packed.begin[0].firstPid == 0x1234 && nack.packed.begin[0].bitmask == 0x8102);
    CheckIds(nack, {0x1234, 0x1236, 0x123d, 0x1244});
    Require(Parse(nack, {0,0,0,3,0,0,0,4,0,9,0,1,0,9,0,0,0,1,0,2}));
    Require(nack.senderSsrc == 3 && nack.mediaSsrc == 4);
    Require(nack.packed.end - nack.packed.begin == 3);
    Require(nack.packed.begin[1].firstPid == 9 && nack.packed.begin[1].bitmask == 0);
    Require(nack.packed.begin[2].firstPid == 1 && nack.packed.begin[2].bitmask == 2);
    CheckIds(nack, {9,10,9,1,3});
    for (std::uint16_t bit = 0; bit < 16; ++bit) {
        const std::uint16_t mask = 1u << bit;
        Require(Parse(nack, {0,0,0,1,0,0,0,2,0,100,static_cast<std::uint8_t>(mask >> 8),static_cast<std::uint8_t>(mask)}));
        CheckIds(nack, {100, static_cast<std::uint16_t>(101 + bit)});
    }
    auto* packed = nack.packed.begin;
    auto* ids = nack.packetIds.begin;
    for (std::size_t trailing = 0; trailing < 4; ++trailing) {
        std::vector<std::uint8_t> payload {0,0,0,1,0,0,0,2,0,7,0,0};
        payload.insert(payload.end(), trailing, 0xff);
        Require(Parse(nack, payload));
        CheckIds(nack, {7});
        Require(nack.packed.end == nack.packed.begin + 1);
        Require(nack.packed.begin == packed && nack.packetIds.begin == ids);
    }
    std::vector<std::uint8_t> payload {0,0,0,1,0,0,0,2,0,8,0,0};
    WebRtcRtcpCommonHeader header {0, 31, 0, 12, payload.data()};
    Require(_ZN6webrtc4rtcp4Nack5ParseERKNS0_12CommonHeaderE_nid_postfix(&nack, &header));
    CheckIds(nack, {8});
    const auto before = nack;
    Require(!Parse(nack, std::vector<std::uint8_t>(11)));
    Require(std::memcmp(&before, &nack, sizeof(nack)) == 0);
    CheckIds(nack, {8});
    Destroy(nack);
}

void TestNulls() {
    WebRtcRtcpNack nack {};
    WebRtcRtcpCommonHeader header {205,1,0,12,nullptr};
    for (int which = 0; which < 3; ++which) {
        bool threw = false;
        try {
            _ZN6webrtc4rtcp4Nack5ParseERKNS0_12CommonHeaderE_nid_postfix(which == 0 ? nullptr : &nack, which == 1 ? nullptr : &header);
        } catch (const std::invalid_argument&) { threw = true; }
        Require(threw);
    }
}


using PacketReady = void (APS5_VABI*)(void* function, const std::uint8_t* data, std::size_t size);
using BlockLength = std::size_t (APS5_VABI*)(const WebRtcRtcpNack*);
using Create = bool (APS5_VABI*)(const WebRtcRtcpNack*, std::uint8_t*, std::size_t*, std::size_t, void*, PacketReady);
using DeletingDestructor = void (APS5_VABI*)(WebRtcRtcpNack*);

template<typename TFunction> TFunction Slot(const WebRtcRtcpNack& nack, int slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(static_cast<const void* const*>(nack.vtable)[slot]));
}

struct Sent {
    std::vector<std::vector<std::uint8_t>> packets;
};

void APS5_VABI Send(void* function, const std::uint8_t* data, std::size_t size) {
    static_cast<Sent*>(function)->packets.emplace_back(data, data + size);
}

template<typename TAction> bool ThrowsInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

WebRtcRtcpNack Constructed() {
    WebRtcRtcpNack nack;
    std::memset(&nack, 0xA5, sizeof(nack));
    _ZN6webrtc4rtcp4NackC1Ev_nid_postfix(&nack);
    return nack;
}

const std::vector<std::uint8_t> ThreeItems {0x12,0x34,0x56,0x78,0x9a,0xbc,0xde,0xf0,0,10,0x80,0x01,0,40,0,0,0xff,0xff,0,2};

std::vector<std::uint8_t> Expected(std::size_t first, std::size_t count) {
    std::vector<std::uint8_t> packet {0x81, 205, 0, static_cast<std::uint8_t>(2 + count)};
    packet.insert(packet.end(), ThreeItems.begin(), ThreeItems.begin() + 8);
    packet.insert(packet.end(), ThreeItems.begin() + 8 + 4 * first, ThreeItems.begin() + 8 + 4 * (first + count));
    return packet;
}

void TestConstructor() {
    WebRtcRtcpNack nack = Constructed();
    Require(nack.vtable != nullptr && nack.senderSsrc == 0 && nack.mediaSsrc == 0);
    Require(nack.packed.begin == nullptr && nack.packed.end == nullptr && nack.packed.capacityEnd == nullptr);
    Require(nack.packetIds.begin == nullptr && nack.packetIds.end == nullptr && nack.packetIds.capacityEnd == nullptr);
    Require(Slot<BlockLength>(nack, 2)(&nack) == 12);
    std::uint8_t buffer[4] {0xee, 0xee, 0xee, 0xee};
    std::size_t index = 0;
    Require(Slot<Create>(nack, 3)(&nack, buffer, &index, 0, nullptr, nullptr));
    Require(index == 0 && buffer[0] == 0xee);
    _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    Require(allocations.empty());
}

void TestCreateWritesTheParsedItems() {
    WebRtcRtcpNack nack = Constructed();
    Require(Parse(nack, ThreeItems));
    Require(Slot<BlockLength>(nack, 2)(&nack) == 24);
    std::vector<std::uint8_t> buffer(40, 0xee);
    std::size_t index = 4;
    Require(Slot<Create>(nack, 3)(&nack, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    const auto expected = Expected(0, 3);
    Require(index == 4 + expected.size());
    Require(std::equal(expected.begin(), expected.end(), buffer.begin() + 4));
    Require(buffer[0] == 0xee && buffer[4 + expected.size()] == 0xee);
    _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    Require(allocations.empty());
}

void TestCreateFragments() {
    WebRtcRtcpNack nack = Constructed();
    Require(Parse(nack, ThreeItems));
    std::vector<std::uint8_t> buffer(20);
    std::size_t index = 0;
    Sent sent;
    Require(Slot<Create>(nack, 3)(&nack, buffer.data(), &index, buffer.size(), &sent, &Send));
    Require(sent.packets.size() == 1 && sent.packets[0] == Expected(0, 2));
    const auto last = Expected(2, 1);
    Require(index == last.size() && std::equal(last.begin(), last.end(), buffer.begin()));
    index = 6;
    sent.packets.clear();
    Require(Slot<Create>(nack, 3)(&nack, buffer.data(), &index, buffer.size(), &sent, &Send));
    Require(sent.packets.size() == 2 && sent.packets[0].size() == 6 && sent.packets[1] == Expected(0, 2));
    Require(index == last.size() && std::equal(last.begin(), last.end(), buffer.begin()));
    _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    Require(allocations.empty());
}

void TestCreateWithoutRoom() {
    WebRtcRtcpNack nack = Constructed();
    Require(Parse(nack, ThreeItems));
    std::vector<std::uint8_t> buffer(15, 0xee);
    std::size_t index = 0;
    Require(!Slot<Create>(nack, 3)(&nack, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(index == 0 && buffer[0] == 0xee);
    buffer.resize(20);
    index = 8;
    Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, buffer.data(), &index, buffer.size(), nullptr, nullptr); }));
    index = 21;
    Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, buffer.data(), &index, buffer.size(), nullptr, nullptr); }));
    _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    Require(allocations.empty());
}

void TestDeletingDestructor() {
    auto* nack = static_cast<WebRtcRtcpNack*>(_Znwm_nid_postfix(sizeof(WebRtcRtcpNack)));
    _ZN6webrtc4rtcp4NackC1Ev_nid_postfix(nack);
    Require(Parse(*nack, ThreeItems));
    Slot<DeletingDestructor>(*nack, 1)(nack);
    Require(allocations.empty());
}

void TestLifecycleNulls() {
    WebRtcRtcpNack nack = Constructed();
    std::uint8_t buffer[16];
    std::size_t index = 0;
    Require(ThrowsInvalidArgument([] { _ZN6webrtc4rtcp4NackC1Ev_nid_postfix(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(nullptr); }));
    Require(ThrowsInvalidArgument([&] { Slot<BlockLength>(nack, 2)(nullptr); }));
    Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(nullptr, buffer, &index, 16, nullptr, nullptr); }));
    Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, nullptr, &index, 16, nullptr, nullptr); }));
    Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, buffer, nullptr, 16, nullptr, nullptr); }));
    _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
}

struct GuardedPage {
    void* base = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED)
            base = nullptr;
#endif
        Require(base != nullptr);
    }

    ~GuardedPage() {
        if (!base)
            return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    template<typename T>
    T* As() const {
        return static_cast<T*>(base);
    }

    void SetReadOnly() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_READ) == 0);
#endif
    }

    void SetInaccessible() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_NONE) == 0);
#endif
    }
};

void TestGuardedPointers() {
    {
        GuardedPage page;
        page.SetReadOnly();
        Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp4NackC1Ev_nid_postfix(page.As<WebRtcRtcpNack>()); }));
    }
    {
        GuardedPage page;
        *page.As<WebRtcRtcpNack>() = Constructed();
        page.SetReadOnly();
        Require(ThrowsInvalidArgument([&] { Parse(*page.As<WebRtcRtcpNack>(), ThreeItems); }));
    }
    {
        GuardedPage payloadPage;
        payloadPage.SetInaccessible();
        WebRtcRtcpNack nack = Constructed();
        WebRtcRtcpCommonHeader header {205, 1, 0, 12, payloadPage.As<const std::uint8_t>()};
        Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp4Nack5ParseERKNS0_12CommonHeaderE_nid_postfix(&nack, &header); }));
    }
    {
        GuardedPage indexPage;
        *indexPage.As<std::size_t>() = 0;
        indexPage.SetReadOnly();
        WebRtcRtcpNack nack = Constructed();
        Require(Parse(nack, ThreeItems));
        std::uint8_t buffer[32];
        Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, buffer, indexPage.As<std::size_t>(), sizeof(buffer), nullptr, nullptr); }));
        _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    }
    {
        GuardedPage bufferPage;
        bufferPage.SetReadOnly();
        WebRtcRtcpNack nack = Constructed();
        Require(Parse(nack, ThreeItems));
        std::size_t index = 0;
        Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, bufferPage.As<std::uint8_t>(), &index, 32, nullptr, nullptr); }));
        Require(index == 0);
        _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    }
    {
        WebRtcRtcpNack nack = Constructed();
        std::uint8_t byte = 0;
        WebRtcRtcpCommonHeader oversized {205, 1, 0, 262144, &byte};
        Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp4Nack5ParseERKNS0_12CommonHeaderE_nid_postfix(&nack, &oversized); }));
        WebRtcPackedNack item {1, 0};
        nack.packed.begin = &item;
        nack.packed.end = nullptr;
        nack.packed.capacityEnd = &item + 1;
        Require(ThrowsInvalidArgument([&] { Parse(nack, ThreeItems); }));
        nack.packed = {nullptr, &item, nullptr};
        Require(ThrowsInvalidArgument([&] { Parse(nack, ThreeItems); }));
        nack.packed = {};

        Require(Parse(nack, {0x12,0x34,0x56,0x78,0x9a,0xbc,0xde,0xf0,0,10,0,0}));
        auto* originalPacked = nack.packed.begin;
        Require(originalPacked[0].firstPid == 10 && originalPacked[0].bitmask == 0);
        GuardedPage roIdsPage;
        roIdsPage.SetReadOnly();
        auto* realIdsBegin = nack.packetIds.begin;
        auto* realIdsEnd = nack.packetIds.end;
        auto* realIdsCap = nack.packetIds.capacityEnd;
        nack.packetIds.begin = roIdsPage.As<std::uint16_t>();
        nack.packetIds.end = nack.packetIds.begin + 1;
        nack.packetIds.capacityEnd = nack.packetIds.begin + 16;
        Require(ThrowsInvalidArgument([&] { Parse(nack, ThreeItems); }));
        Require(nack.packed.begin == originalPacked);
        Require(nack.packed.begin[0].firstPid == 10 && nack.packed.begin[0].bitmask == 0);
        Require(ThrowsInvalidArgument([&] { Parse(nack, {0x12,0x34,0x56,0x78,0x9a,0xbc,0xde,0xf0,0,99,0,1}); }));
        Require(nack.packed.begin == originalPacked);
        Require(nack.packed.begin[0].firstPid == 10 && nack.packed.begin[0].bitmask == 0);
        nack.packetIds.begin = realIdsBegin;
        nack.packetIds.end = realIdsEnd;
        nack.packetIds.capacityEnd = realIdsCap;
        _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    }
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestHostWriteGuards() {
    GuardedPage roPage;
    roPage.SetReadOnly();
    WebRtcRtcpCommonHeader header {205, 1, 0, static_cast<std::uint32_t>(ThreeItems.size()), ThreeItems.data()};

    {
        const ScopedHostWriteHook hook;

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<WebRtcRtcpNack>());
        g_expectedHostWriteSize = sizeof(WebRtcRtcpNack);
        g_expectedHostWriteHits = 0;
        errno = 71;
        Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp4NackC1Ev_nid_postfix(roPage.As<WebRtcRtcpNack>()); }));
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteHits = 0;
        errno = 71;
        Require(ThrowsInvalidArgument([&] { _ZN6webrtc4rtcp4Nack5ParseERKNS0_12CommonHeaderE_nid_postfix(roPage.As<WebRtcRtcpNack>(), &header); }));
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        WebRtcRtcpNack nack = Constructed();
        nack.packed.begin = roPage.As<WebRtcPackedNack>();
        nack.packed.end = nack.packed.begin + 1;
        nack.packed.capacityEnd = nack.packed.begin + 8;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<WebRtcPackedNack>());
        g_expectedHostWriteSize = 3 * sizeof(WebRtcPackedNack);
        g_expectedHostWriteHits = 0;
        errno = 71;
        Require(ThrowsInvalidArgument([&] { Parse(nack, ThreeItems); }));
        Require(g_expectedHostWriteHits == 1 && errno == 71);
        nack.packed = {};

        Require(Parse(nack, ThreeItems));
        std::vector<std::uint8_t> outBuf(40, 0);
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<std::size_t>());
        g_expectedHostWriteSize = sizeof(std::size_t);
        g_expectedHostWriteHits = 0;
        errno = 71;
        Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, outBuf.data(), roPage.As<std::size_t>(), outBuf.size(), nullptr, nullptr); }));
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        std::size_t index = 0;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<std::uint8_t>());
        g_expectedHostWriteSize = 24;
        g_expectedHostWriteHits = 0;
        errno = 71;
        Require(ThrowsInvalidArgument([&] { Slot<Create>(nack, 3)(&nack, roPage.As<std::uint8_t>(), &index, 40, nullptr, nullptr); }));
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        _ZN6webrtc4rtcp4NackD1Ev_nid_postfix(&nack);
    }
    Require(allocations.empty());
}

}

int main(int argc, char**) {
    void* api[10] = {reinterpret_cast<void*>(&Allocate_nid_no_patch), reinterpret_cast<void*>(&Free_nid_no_patch),
        reinterpret_cast<void*>(&Calloc_nid_no_patch), reinterpret_cast<void*>(&Reallocate_nid_no_patch),
        reinterpret_cast<void*>(&Align_nid_no_patch), reinterpret_cast<void*>(&Realign_nid_no_patch), reinterpret_cast<void*>(&PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api);
    try {
        TestWraparound();
        if (argc == 1) {
            TestParsing();
            TestNulls();
            TestConstructor();
            TestCreateWritesTheParsedItems();
            TestCreateFragments();
            TestCreateWithoutRoom();
            TestDeletingDestructor();
            TestLifecycleNulls();
            TestGuardedPointers();
            TestHostWriteGuards();
        }
        Require(allocations.empty());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Nack exception: %s\n", error.what());
        return 1;
    }
}
