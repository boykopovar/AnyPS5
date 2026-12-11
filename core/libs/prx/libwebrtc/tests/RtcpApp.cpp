#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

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

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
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
    std::fprintf(stderr, "libwebrtc rtcp::App check failed at line %u\n", location.line());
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

const void* const Vtable = reinterpret_cast<const void*>(std::uintptr_t {0x1234});

WebRtcRtcpApp Constructed() {
    WebRtcRtcpApp app;
    std::memset(&app, 0, sizeof(app));
    app.vtable = Vtable;
    return app;
}

std::vector<std::uint8_t> Packet(std::uint8_t subType, std::uint32_t name, std::size_t dataSize) {
    const std::size_t payload = 8 + dataSize;
    std::vector<std::uint8_t> packet {static_cast<std::uint8_t>(0x80 | subType), 204, 0, static_cast<std::uint8_t>(payload / 4),
                                      0x12, 0x34, 0x56, 0x78,
                                      static_cast<std::uint8_t>(name >> 24), static_cast<std::uint8_t>(name >> 16),
                                      static_cast<std::uint8_t>(name >> 8), static_cast<std::uint8_t>(name)};
    for (std::size_t index = 0; index < dataSize; ++index) packet.push_back(static_cast<std::uint8_t>(index + 1));
    return packet;
}

bool ParsePacket(WebRtcRtcpApp& app, const std::vector<std::uint8_t>& packet) {
    WebRtcRtcpCommonHeader header;
    Require(_ZN6webrtc4rtcp12CommonHeader5ParseEPKhm_nid_postfix(&header, packet.data(), packet.size()));
    return _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, &header);
}

bool HoldsData(const WebRtcRtcpApp& app, std::size_t size) {
    if (app.data.size != size) return false;
    for (std::size_t index = 0; index < size; ++index)
        if (app.data.data[index] != index + 1) return false;
    return true;
}

void TestParse() {
    WebRtcRtcpApp app = Constructed();
    Require(ParsePacket(app, Packet(30, 0x54455354u, 8)));
    Require(app.vtable == Vtable);
    Require(app.subType == 30 && app.senderSsrc == 0x12345678u && app.name == 0x54455354u);
    Require(app.data.capacity == 8 && HoldsData(app, 8));
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
}

void TestDataGrowsByHalfItsCapacity() {
    WebRtcRtcpApp app = Constructed();
    Require(ParsePacket(app, Packet(1, 1, 8)));
    std::uint8_t* first = app.data.data;
    Require(ParsePacket(app, Packet(1, 1, 12)));
    Require(lastFreed == first && app.data.capacity == 12 && HoldsData(app, 12));
    first = app.data.data;
    Require(ParsePacket(app, Packet(1, 1, 16)));
    Require(lastFreed == first && app.data.capacity == 18 && HoldsData(app, 16));
    first = app.data.data;
    const int before = allocations;
    Require(ParsePacket(app, Packet(2, 7, 4)));
    Require(allocations == before && app.data.data == first && app.data.capacity == 18 && HoldsData(app, 4));
    Require(app.subType == 2 && app.name == 7);
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
    Require(lastFreed == first);
}

void TestEmptyDataKeepsTheBuffer() {
    WebRtcRtcpApp app = Constructed();
    Require(ParsePacket(app, Packet(0, 0, 0)));
    Require(app.data.data == nullptr && app.data.size == 0 && app.data.capacity == 0);
    Require(ParsePacket(app, Packet(3, 9, 8)));
    std::uint8_t* data = app.data.data;
    const int before = allocations;
    Require(ParsePacket(app, Packet(4, 5, 0)));
    Require(allocations == before && app.data.data == data && app.data.size == 0 && app.data.capacity == 8);
    Require(app.subType == 4 && app.name == 5);
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
}

void TestInvalidPayloadLeavesThePacketUntouched() {
    std::vector<std::uint8_t> payload(16, 0x11);
    WebRtcRtcpApp app = Constructed();
    app.subType = 9;
    for (std::uint32_t size : {0u, 4u, 7u, 10u, 13u}) {
        WebRtcRtcpCommonHeader header {204, 5, 0, size, payload.data()};
        Require(!_ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, &header));
    }
    WebRtcRtcpCommonHeader header {204, 5, 0, 4, nullptr};
    Require(!_ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, &header));
    Require(app.subType == 9 && app.senderSsrc == 0 && app.name == 0 && app.data.data == nullptr && app.data.size == 0);
}

void TestDestructorWithoutDataFreesNothing() {
    WebRtcRtcpApp app = Constructed();
    const int before = frees;
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
    Require(frees == before);
}

void TestNullArgumentsThrow() {
    std::vector<std::uint8_t> payload(8, 0x11);
    WebRtcRtcpCommonHeader header {204, 1, 0, 8, payload.data()};
    WebRtcRtcpApp app = Constructed();
    RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(nullptr, &header); });
    RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, nullptr); });
    header.payload = nullptr;
    RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, &header); });
    Require(app.subType == 0 && app.senderSsrc == 0 && app.data.data == nullptr);
    RequireInvalidArgument([] { _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(nullptr); });
}


using PacketReady = void (APS5_VABI*)(void* function, const std::uint8_t* data, std::size_t size);
using BlockLength = std::size_t (APS5_VABI*)(const WebRtcRtcpApp*);
using Create = bool (APS5_VABI*)(const WebRtcRtcpApp*, std::uint8_t*, std::size_t*, std::size_t, void*, PacketReady);
using Destroy = void (APS5_VABI*)(WebRtcRtcpApp*);

template<typename TFunction> TFunction Slot(const WebRtcRtcpApp& app, int slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(static_cast<const void* const*>(app.vtable)[slot]));
}

struct Sent {
    std::vector<std::uint8_t> bytes;
    int calls = 0;
};

void APS5_VABI Send(void* function, const std::uint8_t* data, std::size_t size) {
    auto* sent = static_cast<Sent*>(function);
    sent->bytes.assign(data, data + size);
    ++sent->calls;
}

WebRtcRtcpApp Default() {
    WebRtcRtcpApp app;
    std::memset(&app, 0xA5, sizeof(app));
    _ZN6webrtc4rtcp3AppC1Ev_nid_postfix(&app);
    return app;
}

void TestConstructor() {
    WebRtcRtcpApp app = Default();
    Require(app.vtable != nullptr && app.senderSsrc == 0 && app.subType == 0 && app.name == 0);
    Require(app.data.data == nullptr && app.data.size == 0 && app.data.capacity == 0);
    Require(Slot<BlockLength>(app, 2)(&app) == 12);
    const int before = frees;
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
    Require(frees == before);
}

void TestCreateWritesTheParsedPacket() {
    const std::vector<std::uint8_t> packet = Packet(30, 0x54455354u, 8);
    WebRtcRtcpApp app = Default();
    Require(ParsePacket(app, packet));
    Require(Slot<BlockLength>(app, 2)(&app) == packet.size());
    std::vector<std::uint8_t> buffer(64, 0xee);
    std::size_t index = 0;
    Require(Slot<Create>(app, 3)(&app, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(index == packet.size() && std::equal(packet.begin(), packet.end(), buffer.begin()) && buffer[packet.size()] == 0xee);
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
}

void TestCreateWithoutData() {
    const std::vector<std::uint8_t> packet = Packet(0, 0x41424344u, 0);
    WebRtcRtcpApp app = Default();
    Require(ParsePacket(app, packet));
    std::vector<std::uint8_t> buffer(12, 0xee);
    std::size_t index = 0;
    Require(Slot<Create>(app, 3)(&app, buffer.data(), &index, buffer.size(), nullptr, nullptr));
    Require(index == 12 && std::equal(packet.begin(), packet.end(), buffer.begin()));
}

void TestCreateSendsAFullBuffer() {
    WebRtcRtcpApp app = Default();
    std::vector<std::uint8_t> buffer(16, 0);
    std::size_t index = 5;
    Sent sent;
    Require(Slot<Create>(app, 3)(&app, buffer.data(), &index, buffer.size(), &sent, &Send));
    Require(sent.calls == 1 && sent.bytes.size() == 5 && index == 12);
    Require(buffer[0] == 0x80 && buffer[1] == 204 && buffer[2] == 0 && buffer[3] == 2);
    index = 0;
    Require(!Slot<Create>(app, 3)(&app, buffer.data(), &index, 11, &sent, &Send));
    Require(index == 0 && sent.calls == 1);
    index = 4;
    RequireInvalidArgument([&] { Slot<Create>(app, 3)(&app, buffer.data(), &index, 12, nullptr, nullptr); });
}

void TestDeletingDestructor() {
    auto* app = static_cast<WebRtcRtcpApp*>(_Znwm_nid_postfix(sizeof(WebRtcRtcpApp)));
    _ZN6webrtc4rtcp3AppC1Ev_nid_postfix(app);
    Require(ParsePacket(*app, Packet(1, 2, 4)));
    const int before = frees;
    Slot<Destroy>(*app, 1)(app);
    Require(frees == before + 2 && lastFreed == app);
}

void TestBuild() {
    const std::vector<std::uint8_t> packet = Packet(30, 0x54455354u, 8);
    WebRtcRtcpApp app = Default();
    Require(ParsePacket(app, packet));
    WebRtcBuffer built;
    std::memset(&built, 0xA5, sizeof(built));
    Require(_ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, &app) == &built);
    Require(built.size == packet.size() && built.capacity == packet.size() && built.data != nullptr);
    Require(std::equal(packet.begin(), packet.end(), built.data));
    _ZdaPv_nid_postfix(built.data);
    _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
    RequireInvalidArgument([&] { _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(nullptr, &app); });
    RequireInvalidArgument([&] { _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, nullptr); });
    const void* const* empty = nullptr;
    RequireInvalidArgument([&] { _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, &empty); });
}

void TestNullConstructorThrows() {
    RequireInvalidArgument([] { _ZN6webrtc4rtcp3AppC1Ev_nid_postfix(nullptr); });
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
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3AppC1Ev_nid_postfix(page.As<WebRtcRtcpApp>()); });
    }
    {
        GuardedPage page;
        *page.As<WebRtcRtcpApp>() = Constructed();
        page.SetReadOnly();
        const auto packet = Packet(1, 0x54455354u, 4);
        RequireInvalidArgument([&] { ParsePacket(*page.As<WebRtcRtcpApp>(), packet); });
    }
    {
        GuardedPage payloadPage;
        payloadPage.SetInaccessible();
        WebRtcRtcpApp app = Constructed();
        WebRtcRtcpCommonHeader header {204, 1, 0, 12, payloadPage.As<const std::uint8_t>()};
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, &header); });
    }
    {
        GuardedPage headerPage;
        headerPage.SetInaccessible();
        WebRtcRtcpApp app = Constructed();
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, headerPage.As<const WebRtcRtcpCommonHeader>()); });
    }
    {
        GuardedPage indexPage;
        *indexPage.As<std::size_t>() = 0;
        indexPage.SetReadOnly();
        WebRtcRtcpApp app = Default();
        std::vector<std::uint8_t> buffer(32, 0);
        RequireInvalidArgument([&] { Slot<Create>(app, 3)(&app, buffer.data(), indexPage.As<std::size_t>(), buffer.size(), nullptr, nullptr); });
        _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
    }
    {
        GuardedPage bufferPage;
        bufferPage.SetReadOnly();
        WebRtcRtcpApp app = Default();
        std::size_t index = 0;
        RequireInvalidArgument([&] { Slot<Create>(app, 3)(&app, bufferPage.As<std::uint8_t>(), &index, 32, nullptr, nullptr); });
        Require(index == 0);
        _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&app);
    }
    {
        WebRtcRtcpApp app = Default();
        std::uint8_t byte = 0;
        WebRtcRtcpCommonHeader oversized {204, 1, 0, 262144, &byte};
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&app, &oversized); });
        app.data.size = std::size_t{1} << 40;
        app.data.data = &byte;
        app.data.capacity = 1;
        std::size_t index = 0;
        std::uint8_t out[64]{};
        RequireInvalidArgument([&] { Slot<Create>(app, 3)(&app, out, &index, sizeof(out), nullptr, nullptr); });
    }
    {
        GuardedPage guardPage;
        guardPage.SetInaccessible();
        GuardedPage roPage;
        roPage.SetReadOnly();

        const std::vector<std::uint8_t> packet = Packet(30, 0x54455354u, 8);
        WebRtcRtcpApp validApp = Default();
        Require(ParsePacket(validApp, packet));
        WebRtcBuffer built{};
        const int allocsBefore = allocations;
        const int freesBefore = frees;
        errno = 57;

        RequireInvalidArgument([&] {
            _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(guardPage.As<WebRtcBuffer>(), &validApp);
        });
        RequireInvalidArgument([&] {
            _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(roPage.As<WebRtcBuffer>(), &validApp);
        });
        RequireInvalidArgument([&] {
            _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, guardPage.As<void>());
        });

        const void* badVtablePtr = guardPage.As<void>();
        RequireInvalidArgument([&] {
            _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, &badVtablePtr);
        });

        const void* nonExecVtable[4] = {nullptr, nullptr, roPage.As<void>(), roPage.As<void>()};
        const void* nonExecObj = nonExecVtable;
        RequireInvalidArgument([&] {
            _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, &nonExecObj);
        });

        const void* halfNonExecVtable[4] = {
            nullptr, nullptr,
            const_cast<void*>(static_cast<const void* const*>(validApp.vtable)[2]),
            roPage.As<void>()
        };
        const void* halfNonExecObj = halfNonExecVtable;
        RequireInvalidArgument([&] {
            _ZNK6webrtc4rtcp10RtcpPacket5BuildEv_nid_postfix(&built, &halfNonExecObj);
        });

        Require(errno == 57);
        Require(allocations - frees == allocsBefore - freesBefore);
        _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&validApp);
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
    const std::vector<std::uint8_t> packet = Packet(30, 0x54455354u, 8);
    WebRtcRtcpCommonHeader header{};
    Require(_ZN6webrtc4rtcp12CommonHeader5ParseEPKhm_nid_postfix(&header, packet.data(), packet.size()));

    {
        const ScopedHostWriteHook hook;

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<WebRtcRtcpApp>());
        g_expectedHostWriteSize = sizeof(WebRtcRtcpApp);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3AppC1Ev_nid_postfix(roPage.As<WebRtcRtcpApp>()); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(roPage.As<WebRtcRtcpApp>(), &header); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        WebRtcRtcpApp appWithRoData = Default();
        appWithRoData.data.data = roPage.As<std::uint8_t>();
        appWithRoData.data.capacity = 8;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<std::uint8_t>());
        g_expectedHostWriteSize = 8;
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { _ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&appWithRoData, &header); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        WebRtcRtcpApp validApp = Default();
        Require(_ZN6webrtc4rtcp3App5ParseERKNS0_12CommonHeaderE_nid_postfix(&validApp, &header));
        std::vector<std::uint8_t> outBuf(64, 0);
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<std::size_t>());
        g_expectedHostWriteSize = sizeof(std::size_t);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { Slot<Create>(validApp, 3)(&validApp, outBuf.data(), roPage.As<std::size_t>(), outBuf.size(), nullptr, nullptr); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        std::size_t index = 0;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roPage.As<std::uint8_t>());
        g_expectedHostWriteSize = packet.size();
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { Slot<Create>(validApp, 3)(&validApp, roPage.As<std::uint8_t>(), &index, packet.size(), nullptr, nullptr); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        _ZN6webrtc4rtcp3AppD1Ev_nid_postfix(&validApp);
    }
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestParse();
    TestDataGrowsByHalfItsCapacity();
    TestEmptyDataKeepsTheBuffer();
    TestInvalidPayloadLeavesThePacketUntouched();
    TestDestructorWithoutDataFreesNothing();
    TestNullArgumentsThrow();
    TestConstructor();
    TestCreateWritesTheParsedPacket();
    TestCreateWithoutData();
    TestCreateSendsAFullBuffer();
    TestDeletingDestructor();
    TestNullConstructorThrows();
    TestGuardedPointers();
    TestBuild();
    TestHostWriteGuards();
    return 0;
}
