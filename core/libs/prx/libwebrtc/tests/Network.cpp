#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

enum class EventKind {
    Free,
    Connect,
    Disconnect,
};

struct Event {
    EventKind kind;
    const void* first;
    const void* second;

    bool operator==(const Event&) const = default;
};

std::vector<Event> events;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc Network check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI Free(void* pointer) {
    events.push_back({EventKind::Free, pointer, nullptr});
    std::free(pointer);
}
void* APS5_VABI Calloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI Realign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI PosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void APS5_VABI RecordConnect(void* slots, WebRtcSigslotSignal* signal) {
    events.push_back({EventKind::Connect, slots, signal});
}

void APS5_VABI RecordDisconnect(void* slots, WebRtcSigslotSignal* signal) {
    events.push_back({EventKind::Disconnect, slots, signal});
}

void APS5_VABI UnexpectedDisconnectAll(void*) {
    Require(false);
}

void APS5_VABI UnexpectedSlotCall(void*, void*) {
    Require(false);
}

const int slotsVtable = 0;
const int ipVtable = 0;

WebRtcSigslotHasSlots Slots() {
    WebRtcSigslotHasSlots slots{};
    slots.vtable = &slotsVtable;
    slots.signalConnect = reinterpret_cast<void*>(&RecordConnect);
    slots.signalDisconnect = reinterpret_cast<void*>(&RecordDisconnect);
    slots.disconnectAll = reinterpret_cast<void*>(&UnexpectedDisconnectAll);
    return slots;
}

void InitSignal(WebRtcSigslotSignal& signal) {
    signal.slotDisconnect = reinterpret_cast<void*>(&UnexpectedSlotCall);
    signal.slotDuplicate = reinterpret_cast<void*>(&UnexpectedSlotCall);
    signal.connectedSlots = {&signal.connectedSlots, &signal.connectedSlots};
    signal.connectedSlotCount = 0;
    signal.currentIterator = &signal.connectedSlots;
    signal.eraseCurrentIterator = false;
}

WebRtcSigslotConnectionNode* Connect(WebRtcSigslotSignal& signal, WebRtcSigslotHasSlots& slots) {
    auto* node = static_cast<WebRtcSigslotConnectionNode*>(_Znwm_nid_postfix(sizeof(WebRtcSigslotConnectionNode)));
    node->connection = {nullptr, &slots, {}};
    node->links.next = &signal.connectedSlots;
    node->links.previous = signal.connectedSlots.previous;
    node->links.previous->next = &node->links;
    signal.connectedSlots.previous = &node->links;
    ++signal.connectedSlotCount;
    reinterpret_cast<void (APS5_VABI*)(void*, WebRtcSigslotSignal*)>(slots.signalConnect)(&slots, &signal);
    return node;
}

bool Empty(const WebRtcSigslotSignal& signal) {
    return signal.connectedSlotCount == 0 && signal.connectedSlots.next == &signal.connectedSlots &&
           signal.connectedSlots.previous == &signal.connectedSlots && signal.currentIterator == &signal.connectedSlots;
}

WebRtcGuestString InlineString(const char* text) {
    WebRtcGuestString string{};
    string.size = std::strlen(text);
    string.capacity = WebRtcGuestStringInlineCapacity;
    std::memcpy(string.buffer, text, string.size + 1);
    return string;
}

WebRtcGuestString HeapString(std::size_t capacity, char fill) {
    WebRtcGuestString string{};
    string.pointer = static_cast<char*>(GuestStringStorage::Allocate(capacity + 1));
    std::memset(string.pointer, fill, capacity);
    string.pointer[capacity] = 0;
    string.size = capacity;
    string.capacity = capacity;
    return string;
}

void* LargeStringAllocation(const WebRtcGuestString& string) {
    return reinterpret_cast<void* const*>(string.pointer)[-1];
}

WebRtcNetwork EmptyNetwork() {
    WebRtcNetwork network{};
    network.name = InlineString("");
    network.description = InlineString("");
    network.key = InlineString("");
    network.prefix = {&ipVtable, WebRtcAfUnspec, {.ip6 = {}}};
    return network;
}

void TestDestroysMembersInReverseOrder() {
    auto* network = new WebRtcNetwork(EmptyNetwork());
    InitSignal(network->signalTypeChanged);
    InitSignal(network->signalNetworkPreferenceChanged);
    auto first = Slots();
    auto second = Slots();
    auto third = Slots();
    auto* typeFirst = Connect(network->signalTypeChanged, first);
    auto* typeSecond = Connect(network->signalTypeChanged, second);
    auto* preference = Connect(network->signalNetworkPreferenceChanged, third);
    Require(events == std::vector<Event>{{EventKind::Connect, &first, &network->signalTypeChanged},
                                         {EventKind::Connect, &second, &network->signalTypeChanged},
                                         {EventKind::Connect, &third, &network->signalNetworkPreferenceChanged}});
    network->signalTypeChanged.currentIterator = &typeSecond->links;

    network->name = HeapString(31, 'n');
    network->description = InlineString("eth0");
    network->key = HeapString(GuestStringStorage::LargeAllocation, 'k');
    void* name = network->name.pointer;
    void* key = LargeStringAllocation(network->key);
    auto* ips = static_cast<WebRtcInterfaceAddress*>(_Znwm_nid_postfix(3 * sizeof(WebRtcInterfaceAddress)));
    ips[0] = {&ipVtable, WebRtcAfInet, {.ip6 = {}}, 0};
    ips[1] = {&ipVtable, WebRtcAfInet6, {.ip6 = {}}, 1};
    network->ipsBegin = ips;
    network->ipsEnd = ips + 2;
    network->ipsCapacity = ips + 3;

    events.clear();
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    Require(events == std::vector<Event>{
        {EventKind::Free, ips, nullptr},
        {EventKind::Free, key, nullptr},
        {EventKind::Free, name, nullptr},
        {EventKind::Free, preference, nullptr},
        {EventKind::Disconnect, &third, &network->signalNetworkPreferenceChanged},
        {EventKind::Free, typeFirst, nullptr},
        {EventKind::Disconnect, &first, &network->signalTypeChanged},
        {EventKind::Free, typeSecond, nullptr},
        {EventKind::Disconnect, &second, &network->signalTypeChanged},
    });
    Require(Empty(network->signalTypeChanged));
    Require(Empty(network->signalNetworkPreferenceChanged));
    delete network;
}

void TestFreesLargeAddressStorage() {
    auto* network = new WebRtcNetwork(EmptyNetwork());
    InitSignal(network->signalTypeChanged);
    InitSignal(network->signalNetworkPreferenceChanged);
    constexpr std::size_t count = GuestStringStorage::LargeAllocation / sizeof(WebRtcInterfaceAddress);
    auto* ips = static_cast<WebRtcInterfaceAddress*>(GuestStringStorage::Allocate(count * sizeof(WebRtcInterfaceAddress)));
    void* allocation = reinterpret_cast<void* const*>(ips)[-1];
    network->ipsBegin = ips;
    network->ipsEnd = ips;
    network->ipsCapacity = ips + count;
    reinterpret_cast<void**>(ips)[-1] = nullptr;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    Require(events.empty());
    reinterpret_cast<void**>(ips)[-1] = allocation;
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    Require(events == std::vector<Event>{{EventKind::Free, allocation, nullptr}});
    delete network;
}

void TestEmptyNetwork() {
    auto* network = new WebRtcNetwork(EmptyNetwork());
    InitSignal(network->signalTypeChanged);
    InitSignal(network->signalNetworkPreferenceChanged);
    network->signalTypeChanged.currentIterator = nullptr;
    events.clear();
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    Require(events.empty());
    Require(Empty(network->signalTypeChanged));
    Require(Empty(network->signalNetworkPreferenceChanged));
    delete network;
}

class GuardedPages {
public:
    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        address = VirtualAlloc(nullptr, 2 * pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(address, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        address = mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(address != MAP_FAILED);
        Require(mprotect(address, pageSize, PROT_NONE) == 0);
#endif
    }
    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;
    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, 2 * pageSize);
#endif
    }
    char* Readable() const { return static_cast<char*>(address) + pageSize; }
    void ReadOnly(bool readOnly) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(Readable(), pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(Readable(), pageSize, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

private:
    void* address = nullptr;
    std::size_t pageSize = 0;
};

void TestMalformedHeapStringsThrowFirst() {
    GuardedPages pages;
    std::memset(pages.Readable(), 0, 128);
    auto* network = new WebRtcNetwork(EmptyNetwork());
    InitSignal(network->signalTypeChanged);
    InitSignal(network->signalNetworkPreferenceChanged);
    auto slots = Slots();
    Connect(network->signalTypeChanged, slots);
    network->name = HeapString(31, 'n');
    auto* ips = static_cast<WebRtcInterfaceAddress*>(_Znwm_nid_postfix(sizeof(WebRtcInterfaceAddress)));
    network->ipsBegin = ips;
    network->ipsEnd = ips;
    network->ipsCapacity = ips + 1;
    struct Malformed {
        char* pointer;
        std::size_t capacity;
    };
    const std::array<Malformed, 5> malformed{{
        {nullptr, WebRtcGuestStringInlineCapacity + 1},
        {nullptr, GuestStringStorage::LargeAllocation},
        {pages.Readable(), GuestStringStorage::LargeAllocation - 1},
        {pages.Readable() + 64, GuestStringStorage::LargeAllocation},
        {pages.Readable() + 64, SIZE_MAX},
    }};
    for (const auto& string : malformed) {
        network->key = {};
        network->key.pointer = string.pointer;
        network->key.size = 1;
        network->key.capacity = string.capacity;
        events.clear();
        RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
        Require(events.empty() && network->signalTypeChanged.connectedSlotCount == 1);
    }
    network->key = InlineString("");
    void* name = network->name.pointer;
    auto* node = network->signalTypeChanged.connectedSlots.next;
    events.clear();
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    Require(events == std::vector<Event>{{EventKind::Free, ips, nullptr},
                                         {EventKind::Free, name, nullptr},
                                         {EventKind::Free, node, nullptr},
                                         {EventKind::Disconnect, &slots, &network->signalTypeChanged}});
    delete network;
}

void TestReadOnlyNetworkThrowsFirst() {
    GuardedPages pages;
    auto* network = new (pages.Readable()) WebRtcNetwork(EmptyNetwork());
    InitSignal(network->signalTypeChanged);
    InitSignal(network->signalNetworkPreferenceChanged);
    network->name = HeapString(31, 'n');
    void* name = network->name.pointer;
    pages.ReadOnly(true);
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    Require(events.empty());
    pages.ReadOnly(false);
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    Require(events == std::vector<Event>{{EventKind::Free, name, nullptr}});
}

void TestInvalidNetworks() {
    RequireThrows<std::invalid_argument>([] { _ZN3rtc7NetworkD1Ev_nid_postfix(nullptr); });

    auto* network = new WebRtcNetwork(EmptyNetwork());
    InitSignal(network->signalTypeChanged);
    InitSignal(network->signalNetworkPreferenceChanged);
    std::array<WebRtcInterfaceAddress, 2> ips{};
    network->ipsBegin = ips.data() + 1;
    network->ipsEnd = ips.data();
    network->ipsCapacity = ips.data() + 1;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    network->ipsBegin = nullptr;
    network->ipsEnd = nullptr;
    network->ipsCapacity = ips.data();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    network->ipsCapacity = nullptr;
    network->name.capacity = 3;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    network->name = InlineString("");
    network->key.size = 16;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    Require(events.empty());

    network->key = InlineString("");
    auto slots = Slots();
    auto* node = Connect(network->signalTypeChanged, slots);
    node->connection.destination = nullptr;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    Require(events.empty() && network->signalTypeChanged.connectedSlotCount == 1);
    node->connection.destination = &slots;
    network->signalTypeChanged.connectedSlotCount = 2;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    network->signalTypeChanged.connectedSlotCount = 1;
    node->links.previous = &node->links;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    node->links.previous = &network->signalTypeChanged.connectedSlots;
    slots.signalDisconnect = nullptr;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc7NetworkD1Ev_nid_postfix(network); });
    Require(events.empty() && network->signalTypeChanged.connectedSlotCount == 1);
    slots.signalDisconnect = reinterpret_cast<void*>(&RecordDisconnect);
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    Require(events == std::vector<Event>{{EventKind::Free, node, nullptr}, {EventKind::Disconnect, &slots, &network->signalTypeChanged}});
    Require(Empty(network->signalTypeChanged));
    delete network;
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Free),
        reinterpret_cast<void*>(&Calloc), reinterpret_cast<void*>(&Reallocate),
        reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    try {
        TestDestroysMembersInReverseOrder();
        TestEmptyNetwork();
        TestFreesLargeAddressStorage();
        TestInvalidNetworks();
        TestMalformedHeapStringsThrowFirst();
        TestReadOnlyNetworkThrowsFirst();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "libwebrtc Network exception: %s\n", error.what());
        return 1;
    }
    std::puts("libwebrtc Network tests passed");
}
