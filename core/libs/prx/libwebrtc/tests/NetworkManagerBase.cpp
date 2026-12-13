#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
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

enum class EventKind {
    Allocate,
    Free,
    Connect,
    Disconnect,
    HostWrite,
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
    std::fprintf(stderr, "libwebrtc NetworkManagerBase check failed at line %u\n", location.line());
    std::abort();
}

const void* Exported(const char* name, const void* linked) {
#ifdef _WIN32
    (void)linked;
    const auto* resolved = reinterpret_cast<const void*>(GetProcAddress(GetModuleHandleA("libwebrtc.prx"), name));
    Require(resolved != nullptr);
    return resolved;
#else
    (void)name;
    return linked;
#endif
}

#define Linked(symbol) Exported(#symbol, reinterpret_cast<const void*>(&symbol))

template<typename TException, typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

void* APS5_VABI Allocate(std::size_t size) {
    void* pointer = std::malloc(size);
    events.push_back({EventKind::Allocate, pointer, reinterpret_cast<const void*>(size)});
    return pointer;
}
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

void RecordHostWrite(std::uintptr_t address, std::size_t bytes) {
    events.push_back({EventKind::HostWrite, reinterpret_cast<const void*>(address), reinterpret_cast<const void*>(bytes)});
}

Event HostWrite(const void* address, std::size_t bytes) {
    return {EventKind::HostWrite, address, reinterpret_cast<const void*>(bytes)};
}

std::size_t IndexOf(const Event& event, std::source_location location = std::source_location::current()) {
    const auto found = std::find(events.begin(), events.end(), event);
    Require(found != events.end(), location);
    return static_cast<std::size_t>(found - events.begin());
}

const int slotsVtable = 0;
constexpr std::size_t ConstructedBytes = 266;
constexpr unsigned char Fill = 0xa5;

using SlotDisconnect = void (APS5_VABI*)(WebRtcSigslotSignal*, void*);
using SlotDuplicate = void (APS5_VABI*)(WebRtcSigslotSignal*, const void*, void*);
using ManagerFunction = void (APS5_VABI*)(void*);
using EnumerationPermission = std::int32_t (APS5_VABI*)(const WebRtcNetworkManagerBase*);
using GetDefaultLocalAddress = bool (APS5_VABI*)(const WebRtcNetworkManagerBase*, std::int32_t, WebRtcIpAddress*);
using GetMdnsResponder = void* (APS5_VABI*)(const void*);
using SetVpnList = void (APS5_VABI*)(void*, const void*);
using GetNetworks = void (APS5_VABI*)(void*, const void*);
using GetAnyAddressNetworks = void (APS5_VABI*)(void*, void*);

WebRtcSigslotHasSlots Slots() {
    WebRtcSigslotHasSlots slots{};
    slots.vtable = &slotsVtable;
    slots.signalConnect = reinterpret_cast<void*>(&RecordConnect);
    slots.signalDisconnect = reinterpret_cast<void*>(&RecordDisconnect);
    slots.disconnectAll = reinterpret_cast<void*>(&UnexpectedDisconnectAll);
    return slots;
}

WebRtcSigslotConnectionNode* Connect(WebRtcSigslotSignal& signal, WebRtcSigslotHasSlots& slots, std::uintptr_t emit, unsigned char method) {
    auto* node = static_cast<WebRtcSigslotConnectionNode*>(_Znwm_nid_postfix(sizeof(WebRtcSigslotConnectionNode)));
    node->connection.emit = reinterpret_cast<void*>(emit);
    node->connection.destination = &slots;
    std::memset(node->connection.method, method, sizeof(node->connection.method));
    node->links.next = &signal.connectedSlots;
    node->links.previous = signal.connectedSlots.previous;
    node->links.previous->next = &node->links;
    signal.connectedSlots.previous = &node->links;
    ++signal.connectedSlotCount;
    reinterpret_cast<void (APS5_VABI*)(void*, WebRtcSigslotSignal*)>(slots.signalConnect)(&slots, &signal);
    return node;
}

std::vector<const WebRtcSigslotConnectionNode*> Nodes(const WebRtcSigslotSignal& signal) {
    std::vector<const WebRtcSigslotConnectionNode*> nodes;
    const WebRtcSigslotListLinks* previous = &signal.connectedSlots;
    for (const auto* links = signal.connectedSlots.next; links != &signal.connectedSlots; links = links->next) {
        Require(links->previous == previous);
        nodes.push_back(reinterpret_cast<const WebRtcSigslotConnectionNode*>(links));
        previous = links;
    }
    Require(signal.connectedSlots.previous == previous);
    Require(nodes.size() == signal.connectedSlotCount);
    return nodes;
}

void FreeNodes(const WebRtcSigslotSignal& signal) {
    for (const auto* node : Nodes(signal))
        _ZdlPv_nid_postfix(const_cast<WebRtcSigslotConnectionNode*>(node));
}

bool EmptySignal(const WebRtcSigslotSignal& signal) {
    return signal.slotDisconnect && signal.slotDuplicate && signal.slotDisconnect != signal.slotDuplicate &&
           signal.connectedSlots.next == &signal.connectedSlots && signal.connectedSlots.previous == &signal.connectedSlots &&
           signal.connectedSlotCount == 0 && signal.currentIterator == &signal.connectedSlots && !signal.eraseCurrentIterator;
}

bool UnspecifiedAddress(const WebRtcIpAddress& address) {
    const WebRtcIn6Addr zero{};
    return address.vtable == nullptr && address.family == WebRtcAfUnspec && std::memcmp(&address.address.ip6, &zero, sizeof(zero)) == 0;
}

struct alignas(16) ManagerStorage {
    unsigned char bytes[288];
};

WebRtcNetworkManagerBase* Construct(ManagerStorage& storage) {
    std::memset(storage.bytes, Fill, sizeof(storage.bytes));
    auto* manager = reinterpret_cast<WebRtcNetworkManagerBase*>(storage.bytes);
    _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(manager);
    return manager;
}

template<typename TFunction>
TFunction Slot(const void* vtable, std::size_t slot) {
    return reinterpret_cast<TFunction>(static_cast<void* const*>(vtable)[slot]);
}

void TestConstructsMembers() {
    static ManagerStorage storage;
    events.clear();
    auto* manager = Construct(storage);
    Require(events.empty());
    Require(EmptySignal(manager->signalNetworksChanged));
    Require(EmptySignal(manager->signalError));
    Require(manager->signalNetworksChanged.slotDisconnect == manager->signalError.slotDisconnect);
    Require(manager->enumerationPermission == 0);
    Require(!manager->networksBegin && !manager->networksEnd && !manager->networksCapacity);
    Require(manager->networksMap[0] == &manager->networksMap[1] && !manager->networksMap[1] && !manager->networksMap[2]);
    Require(!manager->ipv4AnyAddressNetwork && !manager->ipv6AnyAddressNetwork);
    Require(UnspecifiedAddress(manager->defaultLocalIpv4Address));
    Require(UnspecifiedAddress(manager->defaultLocalIpv6Address));
    Require(manager->nextAvailableNetworkId == 1);
    for (std::size_t index = ConstructedBytes; index < sizeof(storage.bytes); ++index)
        Require(storage.bytes[index] == Fill);

    Require(_ZNK3rtc18NetworkManagerBase22enumeration_permissionEv_nid_postfix(manager) == 0);
    WebRtcIpAddress address{};
    Require(!_ZNK3rtc18NetworkManagerBase22GetDefaultLocalAddressEiPNS_9IPAddressE_nid_postfix(manager, WebRtcAfInet, &address));
    Require(!_ZNK3rtc18NetworkManagerBase22GetDefaultLocalAddressEiPNS_9IPAddressE_nid_postfix(manager, WebRtcAfInet6, &address));
    Require(!_ZNK3rtc18NetworkManagerBase21GetNetworkFromAddressERKNS_9IPAddressE_nid_postfix(manager, &address));
}

void TestVtables() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    const auto* primary = static_cast<void* const*>(manager->defaultLocalAddressProviderVTable);
    const auto* secondary = static_cast<void* const*>(manager->mdnsResponderProviderVTable);
    Require(primary && secondary);
    Require(reinterpret_cast<std::intptr_t>(primary[-2]) == 0 && primary[-1] == nullptr);
    Require(reinterpret_cast<std::intptr_t>(secondary[-2]) == -8 && secondary[-1] == nullptr);
    Require(primary[2] == Linked(_ZNK3rtc18NetworkManagerBase22GetDefaultLocalAddressEiPNS_9IPAddressE_nid_postfix));
#ifdef _WIN32
    Require(primary[4] != nullptr && primary[4] == primary[5]);
#else
    Require(primary[4] == reinterpret_cast<void*>(&__cxa_pure_virtual_nid_postfix));
    Require(primary[5] == reinterpret_cast<void*>(&__cxa_pure_virtual_nid_postfix));
#endif
    Require(primary[7] == Linked(_ZNK3rtc18NetworkManagerBase22enumeration_permissionEv_nid_postfix));
    Require(primary[10] == Linked(_ZNK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix));
    Require(secondary[2] == Linked(_ZThn8_NK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix));

    Require(Slot<EnumerationPermission>(primary, 7)(manager) == 0);
    WebRtcIpAddress address{};
    Require(!Slot<GetDefaultLocalAddress>(primary, 2)(manager, WebRtcAfInet, &address));
    Require(Slot<GetMdnsResponder>(primary, 10)(manager) == nullptr);
    Require(Slot<GetMdnsResponder>(secondary, 2)(&manager->mdnsResponderProviderVTable) == nullptr);
    std::array<unsigned char, sizeof(storage.bytes)> before{};
    std::memcpy(before.data(), storage.bytes, before.size());
    Slot<ManagerFunction>(primary, 3)(manager);
    Slot<ManagerFunction>(primary, 9)(manager);
    Slot<SetVpnList>(primary, 11)(manager, &before);
    Require(std::memcmp(before.data(), storage.bytes, before.size()) == 0);

    std::array<unsigned char, 24> result{};
    RequireThrows<std::runtime_error>([&] { Slot<ManagerFunction>(primary, 0)(manager); });
    RequireThrows<std::runtime_error>([&] { Slot<ManagerFunction>(primary, 1)(manager); });
    RequireThrows<std::runtime_error>([&] { Slot<GetNetworks>(primary, 6)(result.data(), manager); });
    RequireThrows<std::runtime_error>([&] { Slot<GetAnyAddressNetworks>(primary, 8)(result.data(), manager); });
    RequireThrows<std::runtime_error>([&] { Slot<ManagerFunction>(secondary, 0)(&manager->mdnsResponderProviderVTable); });
    RequireThrows<std::runtime_error>([&] { Slot<ManagerFunction>(secondary, 1)(&manager->mdnsResponderProviderVTable); });
}

void TestSignalSlotDisconnect() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    auto& signal = manager->signalNetworksChanged;
    auto first = Slots();
    auto second = Slots();
    events.clear();
    auto* firstA = Connect(signal, first, 1, 0x11);
    auto* secondB = Connect(signal, second, 2, 0x22);
    auto* thirdA = Connect(signal, first, 3, 0x33);
    Require((Nodes(signal) == std::vector<const WebRtcSigslotConnectionNode*>{firstA, secondB, thirdA}));
    Require(events[1] == Event{EventKind::Connect, &first, &signal});
    Require(events[3] == Event{EventKind::Connect, &second, &signal});
    Require(events[5] == Event{EventKind::Connect, &first, &signal});
    signal.currentIterator = &firstA->links;

    events.clear();
    reinterpret_cast<SlotDisconnect>(signal.slotDisconnect)(&signal, &first);
    Require(events == std::vector<Event>{{EventKind::Free, firstA, nullptr}, {EventKind::Free, thirdA, nullptr}});
    Require((Nodes(signal) == std::vector<const WebRtcSigslotConnectionNode*>{secondB}));
    Require(signal.currentIterator == &secondB->links);

    events.clear();
    reinterpret_cast<SlotDisconnect>(signal.slotDisconnect)(&signal, &first);
    Require(events.empty() && signal.connectedSlotCount == 1);

    signal.currentIterator = &secondB->links;
    reinterpret_cast<SlotDisconnect>(signal.slotDisconnect)(&signal, &second);
    Require(events == std::vector<Event>{{EventKind::Free, secondB, nullptr}});
    Require(Nodes(signal).empty() && signal.currentIterator == &signal.connectedSlots);

    RequireThrows<std::invalid_argument>([&] { reinterpret_cast<SlotDisconnect>(signal.slotDisconnect)(nullptr, &first); });
}

void TestSignalSlotDuplicate() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    auto& signal = manager->signalError;
    auto original = Slots();
    auto other = Slots();
    auto copy = Slots();
    auto* first = Connect(signal, original, 4, 0x44);
    auto* middle = Connect(signal, other, 5, 0x55);
    auto* last = Connect(signal, original, 6, 0x66);
    signal.currentIterator = &middle->links;

    events.clear();
    reinterpret_cast<SlotDuplicate>(signal.slotDuplicate)(&signal, &original, &copy);
    Require(events.size() == 2 && events[0].kind == EventKind::Allocate && events[1].kind == EventKind::Allocate);
    Require(events[0].second == reinterpret_cast<const void*>(sizeof(WebRtcSigslotConnectionNode)));
    const auto nodes = Nodes(signal);
    Require(nodes.size() == 5 && nodes[0] == first && nodes[1] == middle && nodes[2] == last);
    Require(nodes[3] == events[0].first && nodes[4] == events[1].first);
    Require(nodes[3]->connection.destination == &copy && nodes[3]->connection.emit == reinterpret_cast<void*>(4));
    Require(nodes[3]->connection.method[0] == 0x44 && nodes[3]->connection.method[15] == 0x44);
    Require(nodes[4]->connection.destination == &copy && nodes[4]->connection.emit == reinterpret_cast<void*>(6));
    Require(nodes[4]->connection.method[0] == 0x66 && nodes[4]->connection.method[15] == 0x66);
    Require(first->connection.destination == &original && last->connection.destination == &original);
    Require(signal.currentIterator == &middle->links);

    events.clear();
    reinterpret_cast<SlotDuplicate>(signal.slotDuplicate)(&signal, &manager, &copy);
    Require(events.empty() && signal.connectedSlotCount == 5);
    RequireThrows<std::invalid_argument>([&] { reinterpret_cast<SlotDuplicate>(signal.slotDuplicate)(&signal, &other, &other); });
    Require(events.empty() && signal.connectedSlotCount == 5);
    FreeNodes(signal);
}

void TestSignalChecksOpenHostWrites() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    auto& signal = manager->signalNetworksChanged;
    auto original = Slots();
    auto other = Slots();
    auto copy = Slots();
    auto* first = Connect(signal, original, 8, 0x88);
    auto* second = Connect(signal, other, 9, 0x99);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordHostWrite);

    events.clear();
    reinterpret_cast<SlotDuplicate>(signal.slotDuplicate)(&signal, &original, &copy);
    const auto allocated = static_cast<std::size_t>(
        std::find_if(events.begin(), events.end(), [](const Event& event) { return event.kind == EventKind::Allocate; }) - events.begin());
    Require(allocated < events.size());
    const void* added = events[allocated].first;
    Require(IndexOf(HostWrite(&signal, sizeof(WebRtcSigslotSignal))) < allocated);
    Require(IndexOf(HostWrite(&second->links, sizeof(WebRtcSigslotListLinks))) < allocated);
    Require(IndexOf(HostWrite(added, sizeof(WebRtcSigslotConnectionNode))) > allocated);
    Require(signal.connectedSlotCount == 3 && signal.connectedSlots.previous == added);

    signal.currentIterator = &first->links;
    events.clear();
    reinterpret_cast<SlotDisconnect>(signal.slotDisconnect)(&signal, &original);
    const auto freed = IndexOf({EventKind::Free, first, nullptr});
    Require(IndexOf(HostWrite(&signal.connectedSlots.next, sizeof(void*))) < freed);
    Require(IndexOf(HostWrite(&second->links.previous, sizeof(void*))) < freed);
    Require(IndexOf(HostWrite(&signal.connectedSlotCount, sizeof(std::uint64_t))) < freed);
    Require(IndexOf(HostWrite(&signal.currentIterator, sizeof(void*))) < freed);
    Require(signal.currentIterator == &second->links && signal.connectedSlotCount == 2);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    FreeNodes(signal);
}

class ProtectedPage {
public:
    ProtectedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        address = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address != nullptr);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        address = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(address != MAP_FAILED);
#endif
    }
    ProtectedPage(const ProtectedPage&) = delete;
    ProtectedPage& operator=(const ProtectedPage&) = delete;
    ~ProtectedPage() {
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, pageSize);
#endif
    }
    void* Address() const { return address; }
    void ReadOnly(bool readOnly) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(address, pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(address, pageSize, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

private:
    void* address = nullptr;
    std::size_t pageSize = 0;
};

void TestSignalSlotDuplicateOnReadOnlySignal() {
    ProtectedPage page;
    auto* manager = static_cast<WebRtcNetworkManagerBase*>(page.Address());
    _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(manager);
    auto& signal = manager->signalError;
    auto original = Slots();
    auto copy = Slots();
    auto* node = Connect(signal, original, 7, 0x77);
    page.ReadOnly(true);
    events.clear();
    RequireThrows<std::invalid_argument>([&] { reinterpret_cast<SlotDuplicate>(signal.slotDuplicate)(&signal, &original, &copy); });
    Require(events.empty() && node->links.next == &signal.connectedSlots && signal.connectedSlotCount == 1);
    page.ReadOnly(false);
    FreeNodes(signal);
}

void TestInvalidObjects() {
    RequireThrows<std::invalid_argument>([] { _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(nullptr); });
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
        TestConstructsMembers();
        TestVtables();
        TestSignalSlotDisconnect();
        TestSignalSlotDuplicate();
        TestSignalChecksOpenHostWrites();
        TestSignalSlotDuplicateOnReadOnlySignal();
        TestInvalidObjects();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "libwebrtc NetworkManagerBase exception: %s\n", error.what());
        return 1;
    }
    std::puts("libwebrtc NetworkManagerBase tests passed");
}
