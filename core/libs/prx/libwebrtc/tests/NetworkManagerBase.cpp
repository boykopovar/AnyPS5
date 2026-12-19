#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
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
std::size_t allocationCount = 0;
std::size_t failFrom = 0;
std::function<void(std::size_t)> afterAllocation;
std::uintptr_t throwingHostWrite = 0;
void* redirectNext = nullptr;
void* redirected = nullptr;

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
    if (failFrom != 0 && ++allocationCount >= failFrom) return nullptr;
    void* pointer = redirectNext ? redirectNext : std::malloc(size);
    if (redirectNext) redirected = std::exchange(redirectNext, nullptr);
    events.push_back({EventKind::Allocate, pointer, reinterpret_cast<const void*>(size)});
    if (afterAllocation) afterAllocation(size);
    return pointer;
}
void APS5_VABI Free(void* pointer) {
    events.push_back({EventKind::Free, pointer, nullptr});
    if (pointer && pointer == redirected) {
        redirected = nullptr;
        return;
    }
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

struct HostWriteFailure {};

void ThrowingHostWrite(std::uintptr_t address, std::size_t bytes) {
    RecordHostWrite(address, bytes);
    if (address == throwingHostWrite) throw HostWriteFailure{};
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
using GetNetworks = WebRtcNetworkPointerVector* (APS5_VABI*)(WebRtcNetworkPointerVector*, const WebRtcNetworkManagerBase*);
using GetAnyAddressNetworks = WebRtcNetworkPointerVector* (APS5_VABI*)(WebRtcNetworkPointerVector*, WebRtcNetworkManagerBase*);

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
    Require(primary[6] == Linked(_ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix));
    Require(primary[8] == Linked(_ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix));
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

    Slot<ManagerFunction>(primary, 0)(manager);
    for (std::size_t index = ConstructedBytes; index < sizeof(storage.bytes); ++index)
        Require(storage.bytes[index] == Fill);
    RequireThrows<std::runtime_error>([&] { Slot<ManagerFunction>(primary, 1)(manager); });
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
    void Inaccessible() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(address, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(address, pageSize, PROT_NONE) == 0);
#endif
    }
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

bool EmptyVector(const WebRtcNetworkPointerVector& vector) {
    return !vector.begin && !vector.end && !vector.capacity;
}

void TestGetNetworks() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    const auto getNetworks = Slot<GetNetworks>(manager->defaultLocalAddressProviderVTable, 6);
    std::array<unsigned char, sizeof(storage.bytes)> before{};
    std::memcpy(before.data(), storage.bytes, before.size());
    WebRtcNetworkPointerVector result{};
    std::memset(&result, Fill, sizeof(result));
    events.clear();
    Require(_ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&result, manager) == &result);
    Require(events.empty() && EmptyVector(result));
    std::memset(&result, Fill, sizeof(result));
    Require(getNetworks(&result, manager) == &result);
    Require(events.empty() && EmptyVector(result));
    Require(std::memcmp(before.data(), storage.bytes, before.size()) == 0);

    static WebRtcNetwork networks[3];
    std::array<WebRtcNetwork*, 4> listed{&networks[2], &networks[0], &networks[1], nullptr};
    manager->networksBegin = listed.data();
    manager->networksEnd = listed.data() + 3;
    manager->networksCapacity = listed.data() + 4;
    std::memcpy(before.data(), storage.bytes, before.size());
    events.clear();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordHostWrite);
    _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&result, manager);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(events.size() == 3 && events[0].kind == EventKind::Allocate && events[0].second == reinterpret_cast<const void*>(3 * sizeof(void*)));
    Require(events[1] == HostWrite(events[0].first, 3 * sizeof(void*)) && events[2] == HostWrite(&result, sizeof(result)));
    events.resize(1);
    Require(result.begin == events[0].first && result.end == result.begin + 3 && result.capacity == result.end);
    Require(result.begin[0] == &networks[2] && result.begin[1] == &networks[0] && result.begin[2] == &networks[1]);
    WebRtcNetworkPointerVector second{};
    getNetworks(&second, manager);
    Require(events.size() == 2 && events[1].kind == EventKind::Allocate && second.begin == events[1].first && second.begin != result.begin);
    Require(second.end == second.begin + 3 && second.capacity == second.end);
    Require(std::memcmp(second.begin, listed.data(), 3 * sizeof(void*)) == 0);
    Require(std::memcmp(before.data(), storage.bytes, before.size()) == 0);
    _ZdlPv_nid_postfix(const_cast<WebRtcNetwork**>(result.begin));
    _ZdlPv_nid_postfix(const_cast<WebRtcNetwork**>(second.begin));

    manager->networksEnd = listed.data();
    events.clear();
    std::memset(&result, Fill, sizeof(result));
    _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&result, manager);
    Require(events.empty() && EmptyVector(result));

    std::vector<WebRtcNetwork*> many(512, &networks[1]);
    many.back() = &networks[2];
    manager->networksBegin = many.data();
    manager->networksEnd = many.data() + many.size();
    manager->networksCapacity = manager->networksEnd;
    events.clear();
    _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&result, manager);
    Require(events.size() == 1 && events[0].kind == EventKind::Allocate && events[0].second == reinterpret_cast<const void*>(4096 + 0x27));
    const void* raw = events[0].first;
    Require(reinterpret_cast<std::uintptr_t>(result.begin) % 32 == 0 && reinterpret_cast<const void* const*>(result.begin)[-1] == raw);
    Require(result.end == result.begin + 512 && result.capacity == result.end);
    Require(result.begin[0] == &networks[1] && result.begin[510] == &networks[1] && result.begin[511] == &networks[2]);
    GuestStringStorage::Deallocate(const_cast<WebRtcNetwork**>(result.begin), 4096);
    Require(events.size() == 2 && events[1] == Event{EventKind::Free, raw, nullptr});
}

void TestGetNetworksInvalid() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    std::array<WebRtcNetwork*, 2> listed{};
    WebRtcNetworkPointerVector result{};
    const auto getNetworks = &_ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix;
    const auto unchanged = [&] {
        WebRtcNetworkPointerVector filled{};
        std::memset(&filled, Fill, sizeof(filled));
        return std::memcmp(&result, &filled, sizeof(result)) == 0;
    };
    events.clear();
    RequireThrows<std::invalid_argument>([&] { getNetworks(nullptr, manager); });
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, nullptr); });

    std::memset(&result, Fill, sizeof(result));
    manager->networksBegin = listed.data() + 1;
    manager->networksEnd = listed.data();
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, manager); });
    manager->networksBegin = listed.data();
    manager->networksEnd = reinterpret_cast<WebRtcNetwork**>(reinterpret_cast<std::uintptr_t>(listed.data()) + 4);
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, manager); });
    manager->networksBegin = nullptr;
    manager->networksEnd = listed.data() + 2;
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, manager); });
    manager->networksBegin = reinterpret_cast<WebRtcNetwork**>(reinterpret_cast<std::uintptr_t>(listed.data()) + 1);
    manager->networksEnd = reinterpret_cast<WebRtcNetwork**>(reinterpret_cast<std::uintptr_t>(listed.data()) + 1 + sizeof(void*));
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, manager); });
    Require(events.empty() && unchanged());

    ProtectedPage resultPage;
    resultPage.ReadOnly(true);
    manager->networksBegin = listed.data();
    manager->networksEnd = listed.data() + listed.size();
    RequireThrows<std::invalid_argument>([&] { getNetworks(static_cast<WebRtcNetworkPointerVector*>(resultPage.Address()), manager); });
    Require(events.empty());

    ProtectedPage networksPage;
    networksPage.Inaccessible();
    manager->networksBegin = static_cast<WebRtcNetwork**>(networksPage.Address());
    manager->networksEnd = manager->networksBegin + 2;
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, manager); });
    Require(events.size() == 2 && events[0].kind == EventKind::Allocate && events[0].second == reinterpret_cast<const void*>(2 * sizeof(void*)));
    Require(events[1] == Event{EventKind::Free, events[0].first, nullptr} && unchanged());

    ProtectedPage managerPage;
    auto* unreadable = static_cast<WebRtcNetworkManagerBase*>(managerPage.Address());
    _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(unreadable);
    managerPage.Inaccessible();
    events.clear();
    RequireThrows<std::invalid_argument>([&] { getNetworks(&result, unreadable); });
    Require(events.empty() && unchanged());
}

void TestGetNetworksFailedWrites() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    static WebRtcNetwork networks[2];
    std::array<WebRtcNetwork*, 2> listed{&networks[1], &networks[0]};
    manager->networksBegin = listed.data();
    manager->networksEnd = listed.data() + listed.size();
    WebRtcNetworkPointerVector result{};
    const auto unchanged = [&] {
        WebRtcNetworkPointerVector filled{};
        std::memset(&filled, Fill, sizeof(filled));
        return std::memcmp(&result, &filled, sizeof(result)) == 0;
    };
    const auto freedOnce = [] {
        return events.size() >= 2 && events.front().kind == EventKind::Allocate &&
               std::count(events.begin(), events.end(), Event{EventKind::Free, events.front().first, nullptr}) == 1;
    };
    for (const bool atResult : {false, true}) {
        std::memset(&result, Fill, sizeof(result));
        events.clear();
        throwingHostWrite = reinterpret_cast<std::uintptr_t>(&result);
        if (!atResult) afterAllocation = [](std::size_t) { throwingHostWrite = reinterpret_cast<std::uintptr_t>(events.back().first); };
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ThrowingHostWrite);
        RequireThrows<HostWriteFailure>([&] { _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&result, manager); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        afterAllocation = nullptr;
        throwingHostWrite = 0;
        Require(freedOnce() && unchanged());
    }

#ifdef __APPLE__
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return;
    ProtectedPage destination;
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    std::memset(destination.Address(), Fill, page);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(destination.Address(), page);
    GuestWriteWatch::GuestWriteWatchProtectionChanged_nid_postfix(destination.Address(), page, PROT_READ);
    std::memset(&result, Fill, sizeof(result));
    events.clear();
    redirectNext = destination.Address();
    RequireThrows<std::invalid_argument>([&] { _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&result, manager); });
    Require(!redirectNext && !redirected && events.size() == 2 && events[0].first == destination.Address());
    Require(events[1] == Event{EventKind::Free, destination.Address(), nullptr} && unchanged());
    const auto* bytes = static_cast<const unsigned char*>(destination.Address());
    Require(std::all_of(bytes, bytes + page, [](unsigned char byte) { return byte == Fill; }));
    GuestWriteWatch::GuestWriteWatchProtectionChanged_nid_postfix(destination.Address(), page, PROT_READ | PROT_WRITE);
    Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(destination.Address(), page));
#endif
}

void TestGetAnyAddressNetworksThrowingCache() {
    for (const bool ipv6 : {false, true}) {
        static ManagerStorage storage;
        auto* manager = Construct(storage);
        WebRtcNetworkPointerVector result{};
        std::memset(&result, Fill, sizeof(result));
        events.clear();
        throwingHostWrite = reinterpret_cast<std::uintptr_t>(ipv6 ? &manager->ipv6AnyAddressNetwork : &manager->ipv4AnyAddressNetwork);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ThrowingHostWrite);
        RequireThrows<HostWriteFailure>([&] { _ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(&result, manager); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        throwingHostWrite = 0;
        std::vector<const void*> live;
        for (const auto& event : events) {
            if (event.kind == EventKind::Allocate) live.push_back(event.first);
            if (event.kind != EventKind::Free) continue;
            const auto found = std::find(live.begin(), live.end(), event.first);
            Require(found != live.end());
            live.erase(found);
        }
        WebRtcNetworkPointerVector filled{};
        std::memset(&filled, Fill, sizeof(filled));
        Require(std::memcmp(&result, &filled, sizeof(result)) == 0 && !manager->ipv6AnyAddressNetwork);
        if (!ipv6) {
            Require(live.empty() && !manager->ipv4AnyAddressNetwork);
            continue;
        }
        auto* ipv4 = manager->ipv4AnyAddressNetwork;
        Require(ipv4 && live.size() == 2 && std::count(live.begin(), live.end(), ipv4) == 1 && std::count(live.begin(), live.end(), ipv4->ipsBegin) == 1);
        _ZN3rtc7NetworkD1Ev_nid_postfix(ipv4);
        _ZdlPv_nid_postfix(ipv4);
    }
}

bool InlineText(const WebRtcGuestString& string, const char* text) {
    const std::size_t size = std::strlen(text);
    return string.reserved == 0 && string.capacity == 15 && string.size == size && std::memcmp(string.buffer, text, size) == 0 && string.buffer[size] == '\0';
}

bool AnyAddress(const void* vtable, std::int32_t family, std::int32_t actual, const WebRtcIn6Addr& bytes) {
    const WebRtcIn6Addr zero{};
    return vtable == nullptr && actual == family && std::memcmp(&bytes, &zero, sizeof(zero)) == 0;
}

void RequireAnyAddressNetwork(const WebRtcNetwork* network, const WebRtcNetworkManagerBase* manager, std::int32_t family, const char* key) {
    Require(EmptySignal(network->signalTypeChanged) && EmptySignal(network->signalNetworkPreferenceChanged));
    Require(network->defaultLocalAddressProvider == manager && network->mdnsResponderProvider == &manager->mdnsResponderProviderVTable);
    Require(InlineText(network->name, "any") && InlineText(network->description, "any") && InlineText(network->key, key));
    Require(AnyAddress(network->prefix.vtable, family, network->prefix.family, network->prefix.address.ip6) && network->prefixLength == 0);
    Require(network->ipsEnd == network->ipsBegin + 1 && network->ipsCapacity == network->ipsEnd);
    const WebRtcInterfaceAddress& address = network->ipsBegin[0];
    Require(AnyAddress(address.vtable, family, address.family, address.address.ip6) && address.ipv6Flags == 0);
    Require(network->scopeId == 0 && !network->ignored && network->type == 32 && network->underlyingTypeForVpn == 0);
    Require(network->preference == 0 && network->active && network->id == 0 && network->networkPreference == 0);
}

Event Allocation(std::size_t bytes) {
    return {EventKind::Allocate, nullptr, reinterpret_cast<const void*>(bytes)};
}

void TestGetAnyAddressNetworks() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    WebRtcNetworkPointerVector result{};
    std::memset(&result, Fill, sizeof(result));
    events.clear();
    Require(_ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(&result, manager) == &result);
    std::vector<Event> sizes = events;
    for (auto& event : sizes)
        if (event.kind == EventKind::Allocate) event.first = nullptr;
    Require(sizes.size() == 7);
    Require(sizes[0] == Allocation(sizeof(WebRtcNetwork)) && sizes[1] == Allocation(32) && sizes[2] == Allocation(8));
    Require(sizes[3] == Allocation(sizeof(WebRtcNetwork)) && sizes[4] == Allocation(32) && sizes[5] == Allocation(16));
    Require(events[6] == Event{EventKind::Free, events[2].first, nullptr});
    auto* ipv4 = manager->ipv4AnyAddressNetwork;
    auto* ipv6 = manager->ipv6AnyAddressNetwork;
    Require(ipv4 == events[0].first && ipv6 == events[3].first);
    Require(ipv4->ipsBegin == events[1].first && ipv6->ipsBegin == events[4].first);
    Require(result.begin == events[5].first && result.end == result.begin + 2 && result.capacity == result.end);
    Require(result.begin[0] == ipv4 && result.begin[1] == ipv6);
    RequireAnyAddressNetwork(ipv4, manager, WebRtcAfInet, "any%0.0.0.0/0");
    RequireAnyAddressNetwork(ipv6, manager, WebRtcAfInet6, "any%::/0");
    WebRtcNetworkPointerVector listed{};
    events.clear();
    _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(&listed, manager);
    Require(events.empty() && EmptyVector(listed));

    WebRtcNetworkPointerVector again{};
    events.clear();
    Require(Slot<GetAnyAddressNetworks>(manager->defaultLocalAddressProviderVTable, 8)(&again, manager) == &again);
    Require(events.size() == 3 && events[0].second == reinterpret_cast<const void*>(8) && events[1].second == reinterpret_cast<const void*>(16));
    Require(events[2] == Event{EventKind::Free, events[0].first, nullptr});
    Require(again.begin == events[1].first && again.begin[0] == ipv4 && again.begin[1] == ipv6 && again.capacity == again.begin + 2);
    Require(manager->ipv4AnyAddressNetwork == ipv4 && manager->ipv6AnyAddressNetwork == ipv6);

    events.clear();
    for (auto* network : {ipv4, ipv6}) {
        auto* ips = network->ipsBegin;
        _ZN3rtc7NetworkD1Ev_nid_postfix(network);
        Require(events.back() == Event{EventKind::Free, ips, nullptr});
        _ZdlPv_nid_postfix(network);
    }
    _ZdlPv_nid_postfix(const_cast<WebRtcNetwork**>(result.begin));
    _ZdlPv_nid_postfix(const_cast<WebRtcNetwork**>(again.begin));
}

void TestGetAnyAddressNetworksInvalid() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    WebRtcNetworkPointerVector result{};
    const auto getAnyAddressNetworks = &_ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { getAnyAddressNetworks(nullptr, manager); });
    RequireThrows<std::invalid_argument>([&] { getAnyAddressNetworks(&result, nullptr); });
    ProtectedPage resultPage;
    resultPage.ReadOnly(true);
    RequireThrows<std::invalid_argument>([&] { getAnyAddressNetworks(static_cast<WebRtcNetworkPointerVector*>(resultPage.Address()), manager); });
    ProtectedPage managerPage;
    auto* readOnly = static_cast<WebRtcNetworkManagerBase*>(managerPage.Address());
    _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(readOnly);
    managerPage.ReadOnly(true);
    RequireThrows<std::invalid_argument>([&] { getAnyAddressNetworks(&result, readOnly); });
    managerPage.Inaccessible();
    RequireThrows<std::invalid_argument>([&] { getAnyAddressNetworks(&result, readOnly); });
    Require(events.empty() && !manager->ipv4AnyAddressNetwork && !manager->ipv6AnyAddressNetwork);
}

void TestGetAnyAddressNetworksAllocationFailure() {
    for (std::size_t fail = 1; fail <= 6; ++fail) {
        static ManagerStorage storage;
        auto* manager = Construct(storage);
        WebRtcNetworkPointerVector result{};
        std::memset(&result, Fill, sizeof(result));
        events.clear();
        allocationCount = 0;
        failFrom = fail;
        RequireThrows<std::bad_alloc>([&] { _ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(&result, manager); });
        failFrom = 0;
        std::vector<const void*> live;
        for (const auto& event : events) {
            if (event.kind == EventKind::Allocate) live.push_back(event.first);
            if (event.kind != EventKind::Free) continue;
            const auto found = std::find(live.begin(), live.end(), event.first);
            Require(found != live.end());
            live.erase(found);
        }
        auto* ipv4 = manager->ipv4AnyAddressNetwork;
        auto* ipv6 = manager->ipv6AnyAddressNetwork;
        Require((ipv4 != nullptr) == (fail >= 2) && (ipv6 != nullptr) == (fail >= 5));
        std::vector<const void*> kept;
        for (auto* network : {ipv4, ipv6}) {
            if (!network) continue;
            kept.push_back(network);
            if (network->ipsBegin) kept.push_back(network->ipsBegin);
        }
        Require(ipv4 == nullptr || (ipv4->ipsBegin != nullptr) == (fail >= 3));
        Require(ipv6 == nullptr || (ipv6->ipsBegin != nullptr) == (fail >= 6));
        std::sort(live.begin(), live.end());
        std::sort(kept.begin(), kept.end());
        WebRtcNetworkPointerVector filled{};
        std::memset(&filled, Fill, sizeof(filled));
        Require(live == kept && std::memcmp(&result, &filled, sizeof(result)) == 0);
        for (auto* network : {ipv4, ipv6}) {
            if (!network) continue;
            _ZN3rtc7NetworkD1Ev_nid_postfix(network);
            _ZdlPv_nid_postfix(network);
        }
    }
}

void TestGetAnyAddressNetworksUnpublished() {
    for (const std::size_t network : {1u, 2u}) {
        ProtectedPage page;
        auto* manager = static_cast<WebRtcNetworkManagerBase*>(page.Address());
        _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(manager);
        WebRtcNetworkPointerVector result{};
        std::memset(&result, Fill, sizeof(result));
        std::size_t networksAllocated = 0;
        afterAllocation = [&](std::size_t size) {
            if (size == sizeof(WebRtcNetwork) && ++networksAllocated == network) page.ReadOnly(true);
        };
        events.clear();
        RequireThrows<std::invalid_argument>([&] { _ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(&result, manager); });
        afterAllocation = nullptr;
        page.ReadOnly(false);
        std::vector<const void*> live;
        const void* lost = nullptr;
        std::size_t seen = 0;
        for (const auto& event : events) {
            if (event.kind == EventKind::Allocate) {
                live.push_back(event.first);
                if (event.second == reinterpret_cast<const void*>(sizeof(WebRtcNetwork)) && ++seen == network) lost = event.first;
            }
            if (event.kind != EventKind::Free) continue;
            const auto found = std::find(live.begin(), live.end(), event.first);
            Require(found != live.end());
            live.erase(found);
        }
        Require(lost != nullptr && std::find(live.begin(), live.end(), lost) == live.end());
        WebRtcNetworkPointerVector filled{};
        std::memset(&filled, Fill, sizeof(filled));
        Require(std::memcmp(&result, &filled, sizeof(result)) == 0 && !manager->ipv6AnyAddressNetwork);
        auto* ipv4 = manager->ipv4AnyAddressNetwork;
        if (network == 1) {
            Require(!ipv4 && live.empty());
            continue;
        }
        Require(ipv4 != nullptr && ipv4->ipsBegin != nullptr);
        std::vector<const void*> kept{ipv4, ipv4->ipsBegin};
        std::sort(live.begin(), live.end());
        std::sort(kept.begin(), kept.end());
        Require(live == kept);
        _ZN3rtc7NetworkD1Ev_nid_postfix(ipv4);
        _ZdlPv_nid_postfix(ipv4);
    }
}

struct TestNetworkMapNode {
    TestNetworkMapNode* left;
    TestNetworkMapNode* right;
    TestNetworkMapNode* parent;
    bool isBlack;
    WebRtcGuestString key;
    WebRtcNetwork* value;
};

static_assert(offsetof(TestNetworkMapNode, key) == 32);
static_assert(offsetof(TestNetworkMapNode, value) == 72);
static_assert(sizeof(TestNetworkMapNode) == 80);

WebRtcGuestString MakeGuestString(const char* text) {
    const std::size_t size = std::strlen(text);
    WebRtcGuestString string{};
    if (size <= WebRtcGuestStringInlineCapacity) {
        std::memcpy(string.buffer, text, size);
        string.buffer[size] = '\0';
        string.size = size;
        string.capacity = WebRtcGuestStringInlineCapacity;
        return string;
    }
    const std::size_t capacity = size | WebRtcGuestStringInlineCapacity;
    auto* data = static_cast<char*>(GuestStringStorage::Allocate(capacity + 1));
    std::memcpy(data, text, size);
    data[size] = '\0';
    string.pointer = data;
    string.size = size;
    string.capacity = capacity;
    return string;
}

WebRtcNetwork* MakeTestNetwork(WebRtcNetworkManagerBase* manager, std::int32_t family, const char* key) {
    auto* network = static_cast<WebRtcNetwork*>(_Znwm_nid_postfix(sizeof(WebRtcNetwork)));
    WebRtcNetwork image{};
    image.signalTypeChanged = WebRtcSigslotEmptySignal(&network->signalTypeChanged);
    image.signalNetworkPreferenceChanged = WebRtcSigslotEmptySignal(&network->signalNetworkPreferenceChanged);
    image.defaultLocalAddressProvider = manager;
    image.mdnsResponderProvider = &manager->mdnsResponderProviderVTable;
    image.name = MakeGuestString("eth");
    image.description = MakeGuestString("desc");
    image.prefix.family = family;
    image.key = MakeGuestString(key);
    auto* ips = static_cast<WebRtcInterfaceAddress*>(GuestStringStorage::Allocate(sizeof(WebRtcInterfaceAddress)));
    std::memset(ips, 0, sizeof(WebRtcInterfaceAddress));
    ips->family = family;
    image.ipsBegin = ips;
    image.ipsEnd = ips + 1;
    image.ipsCapacity = ips + 1;
    std::memcpy(network, &image, sizeof(image));
    return network;
}

TestNetworkMapNode* MakeTestMapNode(TestNetworkMapNode* parent, bool isBlack, const char* key, WebRtcNetwork* value) {
    auto* node = static_cast<TestNetworkMapNode*>(_Znwm_nid_postfix(sizeof(TestNetworkMapNode)));
    std::memset(node, 0, sizeof(*node));
    node->parent = parent;
    node->isBlack = isBlack;
    node->key = MakeGuestString(key);
    node->value = value;
    return node;
}

void TestCompleteDestructorEmpty() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    auto slotA = Slots();
    auto slotB = Slots();
    Connect(manager->signalNetworksChanged, slotA, 1, 0x11);
    Connect(manager->signalError, slotB, 2, 0x22);
    events.clear();
    Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0)(manager);
    Require(EmptySignal(manager->signalNetworksChanged) && EmptySignal(manager->signalError));
    const auto errDisconnect = IndexOf({EventKind::Disconnect, &slotB, &manager->signalError});
    const auto netDisconnect = IndexOf({EventKind::Disconnect, &slotA, &manager->signalNetworksChanged});
    Require(errDisconnect < netDisconnect);
    for (std::size_t index = ConstructedBytes; index < sizeof(storage.bytes); ++index)
        Require(storage.bytes[index] == Fill);
}

void TestCompleteDestructorFull() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    auto* netA = MakeTestNetwork(manager, WebRtcAfInet, "a");
    auto* netB = MakeTestNetwork(manager, WebRtcAfInet, "b");
    auto* netC = MakeTestNetwork(manager, WebRtcAfInet6, "c");
    auto* ipsA = netA->ipsBegin;
    auto* ipsB = netB->ipsBegin;
    auto* ipsC = netC->ipsBegin;

    auto* end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
    auto* nodeB = MakeTestMapNode(end, true, "lo0", netB);
    auto* nodeA = MakeTestMapNode(nodeB, false, "eth0", netA);
    auto* nodeC = MakeTestMapNode(nodeB, false, "wlan-long-interface-key", netC);
    char* keyC = nodeC->key.pointer;
    nodeB->left = nodeA;
    nodeB->right = nodeC;
    manager->networksMap[0] = nodeA;
    manager->networksMap[1] = nodeB;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(3));

    auto* vectorData = static_cast<WebRtcNetwork**>(GuestStringStorage::Allocate(4 * sizeof(WebRtcNetwork*)));
    vectorData[0] = netA;
    vectorData[1] = netB;
    vectorData[2] = netC;
    manager->networksBegin = vectorData;
    manager->networksEnd = vectorData + 3;
    manager->networksCapacity = vectorData + 4;

    WebRtcNetworkPointerVector any{};
    _ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(&any, manager);
    auto* ipv4 = manager->ipv4AnyAddressNetwork;
    auto* ipv6 = manager->ipv6AnyAddressNetwork;
    auto* ipv4Ips = ipv4->ipsBegin;
    auto* ipv6Ips = ipv6->ipsBegin;
    GuestStringStorage::Deallocate(any.begin, static_cast<std::size_t>(any.capacity - any.begin) * sizeof(WebRtcNetwork*));

    auto slotNet = Slots();
    auto slotErr = Slots();
    auto* netConn = Connect(manager->signalNetworksChanged, slotNet, 1, 0x11);
    auto* errConn = Connect(manager->signalError, slotErr, 2, 0x22);

    events.clear();
    Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0)(manager);
    const std::vector<Event> expected{
        {EventKind::Free, ipsA, nullptr},
        {EventKind::Free, netA, nullptr},
        {EventKind::Free, ipsB, nullptr},
        {EventKind::Free, netB, nullptr},
        {EventKind::Free, ipsC, nullptr},
        {EventKind::Free, netC, nullptr},
        {EventKind::Free, ipv6Ips, nullptr},
        {EventKind::Free, ipv6, nullptr},
        {EventKind::Free, ipv4Ips, nullptr},
        {EventKind::Free, ipv4, nullptr},
        {EventKind::Free, nodeA, nullptr},
        {EventKind::Free, keyC, nullptr},
        {EventKind::Free, nodeC, nullptr},
        {EventKind::Free, nodeB, nullptr},
        {EventKind::Free, vectorData, nullptr},
        {EventKind::Free, errConn, nullptr},
        {EventKind::Disconnect, &slotErr, &manager->signalError},
        {EventKind::Free, netConn, nullptr},
        {EventKind::Disconnect, &slotNet, &manager->signalNetworksChanged},
    };
    Require(events == expected);

    Require(!manager->ipv4AnyAddressNetwork && !manager->ipv6AnyAddressNetwork);
    Require(manager->networksMap[0] == &manager->networksMap[1] && !manager->networksMap[1] && !manager->networksMap[2]);
    Require(!manager->networksBegin && !manager->networksEnd && !manager->networksCapacity);
    Require(EmptySignal(manager->signalError) && EmptySignal(manager->signalNetworksChanged));
    for (std::size_t index = ConstructedBytes; index < sizeof(storage.bytes); ++index)
        Require(storage.bytes[index] == Fill);
}

void TestCompleteDestructorNullAndLargeMapEntry() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    auto* end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
    std::string largeKey(5000, 'k');
    auto* node = MakeTestMapNode(end, true, largeKey.c_str(), nullptr);
    void* rawKey = reinterpret_cast<void* const*>(node->key.pointer)[-1];
    manager->networksMap[0] = node;
    manager->networksMap[1] = node;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));

    events.clear();
    Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0)(manager);
    Require(events == std::vector<Event>{{EventKind::Free, rawKey, nullptr}, {EventKind::Free, node, nullptr}});
    Require(manager->networksMap[0] == &manager->networksMap[1] && !manager->networksMap[1] && !manager->networksMap[2]);
}

void TestCompleteDestructorInvalid() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    const auto destroy = Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0);
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(nullptr); });

    ProtectedPage readOnlyPage;
    auto* readOnly = static_cast<WebRtcNetworkManagerBase*>(readOnlyPage.Address());
    _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(readOnly);
    readOnlyPage.ReadOnly(true);
    RequireThrows<std::invalid_argument>([&] { destroy(readOnly); });
    readOnlyPage.Inaccessible();
    RequireThrows<std::invalid_argument>([&] { destroy(readOnly); });

    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    manager->networksMap[2] = nullptr;

    manager->networksMap[0] = nullptr;
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    manager->networksMap[0] = &manager->networksMap[1];

    auto* end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
    auto* badNode = MakeTestMapNode(end, true, "k", nullptr);
    badNode->parent = badNode;
    manager->networksMap[0] = badNode;
    manager->networksMap[1] = badNode;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    badNode->parent = end;
    badNode->key.capacity = 5;
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    badNode->key.capacity = WebRtcGuestStringInlineCapacity;
    badNode->left = badNode;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(2));
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    badNode->left = nullptr;
    manager->networksMap[0] = end;
    manager->networksMap[1] = nullptr;
    manager->networksMap[2] = nullptr;

    auto* net = MakeTestNetwork(manager, WebRtcAfInet, "dup");
    badNode->value = net;
    manager->networksMap[0] = badNode;
    manager->networksMap[1] = badNode;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    manager->ipv4AnyAddressNetwork = net;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty());
    manager->ipv4AnyAddressNetwork = nullptr;
    manager->networksMap[0] = end;
    manager->networksMap[1] = nullptr;
    manager->networksMap[2] = nullptr;
    _ZN3rtc7NetworkD1Ev_nid_postfix(net);
    _ZdlPv_nid_postfix(net);
    _ZdlPv_nid_postfix(badNode);

    std::array<WebRtcNetwork*, 2> vec{};
    manager->networksBegin = vec.data() + 1;
    manager->networksEnd = vec.data();
    manager->networksCapacity = vec.data() + 2;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    manager->networksBegin = vec.data();
    manager->networksEnd = vec.data() + 2;
    manager->networksCapacity = vec.data() + 1;
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    manager->networksBegin = nullptr;
    manager->networksEnd = vec.data() + 1;
    manager->networksCapacity = nullptr;
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    manager->networksEnd = nullptr;
    Require(events.empty());

    ProtectedPage badNetPage;
    badNetPage.Inaccessible();
    auto* validIpv4 = MakeTestNetwork(manager, WebRtcAfInet, "ok");
    manager->ipv4AnyAddressNetwork = validIpv4;
    manager->ipv6AnyAddressNetwork = static_cast<WebRtcNetwork*>(badNetPage.Address());
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty() && manager->ipv4AnyAddressNetwork == validIpv4);
    manager->ipv6AnyAddressNetwork = nullptr;
    destroy(manager);
    Require(!manager->ipv4AnyAddressNetwork);
}

void TestCompleteDestructorDuplicateAllocations() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    const auto destroy = Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0);
    auto* end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);

    auto* left = MakeTestMapNode(end, true, "shared-long-interface-key", nullptr);
    auto* right = MakeTestMapNode(left, false, "other-long-interface-key", nullptr);
    const WebRtcGuestString originalRightKey = right->key;
    left->right = right;
    right->key = left->key;
    manager->networksMap[0] = left;
    manager->networksMap[1] = left;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(2));
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty() && manager->networksMap[1] == left);
    right->key = originalRightKey;
    destroy(manager);
    Require(!manager->networksMap[1]);

    manager = Construct(storage);
    end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
    std::string largeText(5000, 'l');
    auto* largeLeft = MakeTestMapNode(end, true, largeText.c_str(), nullptr);
    auto* largeRight = MakeTestMapNode(largeLeft, false, "temp", nullptr);
    const WebRtcGuestString savedLargeRightKey = largeRight->key;
    std::vector<unsigned char> backing(GuestStringStorage::LargeAllocation + 192, 0);
    const auto alignedBase = (reinterpret_cast<std::uintptr_t>(backing.data()) + sizeof(void*) + 63) & ~static_cast<std::uintptr_t>(63);
    auto* firstLarge = reinterpret_cast<char*>(alignedBase);
    auto* secondLarge = reinterpret_cast<char*>(alignedBase + 32);
    reinterpret_cast<void**>(firstLarge)[-1] = backing.data();
    reinterpret_cast<void**>(secondLarge)[-1] = backing.data();
    largeLeft->right = largeRight;
    largeRight->key = largeLeft->key;
    const WebRtcGuestString savedLargeLeftKey = largeLeft->key;
    largeLeft->key.pointer = firstLarge;
    largeLeft->key.size = 1;
    largeLeft->key.capacity = GuestStringStorage::LargeAllocation - 1;
    largeRight->key.pointer = secondLarge;
    largeRight->key.size = 1;
    largeRight->key.capacity = GuestStringStorage::LargeAllocation - 1;
    manager->networksMap[0] = largeLeft;
    manager->networksMap[1] = largeLeft;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(2));
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty() && manager->networksMap[1] == largeLeft);
    largeLeft->key = savedLargeLeftKey;
    largeRight->key = savedLargeRightKey;
    destroy(manager);
    Require(!manager->networksMap[1]);

    manager = Construct(storage);
    end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
    auto* net = MakeTestNetwork(manager, WebRtcAfInet, "shared-net-key-value-12345");
    auto* node = MakeTestMapNode(end, true, "alias-temp", net);
    const WebRtcGuestString savedNodeKey = node->key;
    node->key = net->key;
    manager->networksMap[0] = node;
    manager->networksMap[1] = node;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty() && manager->networksMap[1] == node);
    node->key = savedNodeKey;
    destroy(manager);
    Require(!manager->networksMap[1]);

    manager = Construct(storage);
    end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
    auto* vecBuffer = static_cast<WebRtcNetwork**>(GuestStringStorage::Allocate(4 * sizeof(WebRtcNetwork*)));
    std::memset(vecBuffer, 0, 4 * sizeof(WebRtcNetwork*));
    auto* vecNode = MakeTestMapNode(end, true, "vec-alias-temp", nullptr);
    const WebRtcGuestString savedVecNodeKey = vecNode->key;
    vecNode->key.pointer = reinterpret_cast<char*>(vecBuffer);
    vecNode->key.size = 1;
    vecNode->key.capacity = 4 * sizeof(WebRtcNetwork*) - 1;
    manager->networksMap[0] = vecNode;
    manager->networksMap[1] = vecNode;
    manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    manager->networksBegin = vecBuffer;
    manager->networksEnd = vecBuffer;
    manager->networksCapacity = vecBuffer + 4;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty() && manager->networksMap[1] == vecNode && manager->networksBegin == vecBuffer);
    vecNode->key = savedVecNodeKey;
    destroy(manager);
    Require(!manager->networksMap[1] && !manager->networksBegin);
}

void TestCompleteDestructorNetworkPreflight() {
    static ManagerStorage storage;
    auto* manager = Construct(storage);
    const auto destroy = Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0);
    const void* const originalPrimary = manager->defaultLocalAddressProviderVTable;
    const void* const originalSecondary = manager->mdnsResponderProviderVTable;
    auto* ipv6 = MakeTestNetwork(manager, WebRtcAfInet6, "v6");
    auto* ipv4 = MakeTestNetwork(manager, WebRtcAfInet, "v4");
    const std::uint64_t originalCapacity = ipv4->name.capacity;
    ipv4->name.capacity = 5;
    manager->ipv6AnyAddressNetwork = ipv6;
    manager->ipv4AnyAddressNetwork = ipv4;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty());
    Require(manager->defaultLocalAddressProviderVTable == originalPrimary);
    Require(manager->mdnsResponderProviderVTable == originalSecondary);
    Require(manager->ipv6AnyAddressNetwork == ipv6 && manager->ipv4AnyAddressNetwork == ipv4);

    ipv4->name.capacity = originalCapacity;
    ipv6->signalTypeChanged.connectedSlotCount = 1;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { destroy(manager); });
    Require(events.empty());
    Require(manager->ipv6AnyAddressNetwork == ipv6 && manager->ipv4AnyAddressNetwork == ipv4);

    ipv6->signalTypeChanged.connectedSlotCount = 0;
    destroy(manager);
    Require(!manager->ipv6AnyAddressNetwork && !manager->ipv4AnyAddressNetwork);
}

void TestCompleteDestructorDetachBeforeFree() {
    const auto hasDestructiveEvent = [] {
        return std::any_of(events.begin(), events.end(), [](const Event& event) {
            return event.kind == EventKind::Free || event.kind == EventKind::Disconnect;
        });
    };
    const std::array<std::size_t, 4> targets{
        offsetof(WebRtcNetworkManagerBase, networksMap),
        offsetof(WebRtcNetworkManagerBase, networksBegin),
        offsetof(WebRtcNetworkManagerBase, ipv6AnyAddressNetwork),
        offsetof(WebRtcNetworkManagerBase, ipv4AnyAddressNetwork),
    };
    for (const std::size_t targetOffset : targets) {
        static ManagerStorage storage;
        auto* manager = Construct(storage);
        const auto destroy = Slot<ManagerFunction>(manager->defaultLocalAddressProviderVTable, 0);
        auto* end = reinterpret_cast<TestNetworkMapNode*>(&manager->networksMap[1]);
        auto* net = MakeTestNetwork(manager, WebRtcAfInet, "net");
        auto* node = MakeTestMapNode(end, true, "wlan-long-detach-key", net);
        manager->networksMap[0] = node;
        manager->networksMap[1] = node;
        manager->networksMap[2] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
        auto* vec = static_cast<WebRtcNetwork**>(GuestStringStorage::Allocate(sizeof(WebRtcNetwork*)));
        vec[0] = net;
        manager->networksBegin = vec;
        manager->networksEnd = vec + 1;
        manager->networksCapacity = vec + 1;
        auto* ipv6 = MakeTestNetwork(manager, WebRtcAfInet6, "v6");
        auto* ipv4 = MakeTestNetwork(manager, WebRtcAfInet, "v4");
        manager->ipv6AnyAddressNetwork = ipv6;
        manager->ipv4AnyAddressNetwork = ipv4;

        events.clear();
        throwingHostWrite = reinterpret_cast<std::uintptr_t>(manager) + targetOffset;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ThrowingHostWrite);
        RequireThrows<HostWriteFailure>([&] { destroy(manager); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        throwingHostWrite = 0;
        Require(!hasDestructiveEvent());

        if (manager->networksMap[1] == nullptr) {
            _ZN3rtc7NetworkD1Ev_nid_postfix(net);
            _ZdlPv_nid_postfix(net);
            GuestStringStorage::Deallocate(node->key.pointer, static_cast<std::size_t>(node->key.capacity) + 1);
            _ZdlPv_nid_postfix(node);
        }
        if (manager->networksBegin == nullptr)
            GuestStringStorage::Deallocate(vec, sizeof(WebRtcNetwork*));
        if (manager->ipv6AnyAddressNetwork == nullptr) {
            _ZN3rtc7NetworkD1Ev_nid_postfix(ipv6);
            _ZdlPv_nid_postfix(ipv6);
        }
        if (manager->ipv4AnyAddressNetwork == nullptr) {
            _ZN3rtc7NetworkD1Ev_nid_postfix(ipv4);
            _ZdlPv_nid_postfix(ipv4);
        }
        destroy(manager);
        Require(!manager->networksMap[1] && !manager->networksBegin &&
                !manager->ipv6AnyAddressNetwork && !manager->ipv4AnyAddressNetwork);
    }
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
        TestGetNetworks();
        TestGetNetworksInvalid();
        TestGetNetworksFailedWrites();
        TestGetAnyAddressNetworks();
        TestGetAnyAddressNetworksInvalid();
        TestGetAnyAddressNetworksAllocationFailure();
        TestGetAnyAddressNetworksThrowingCache();
        TestGetAnyAddressNetworksUnpublished();
        TestCompleteDestructorEmpty();
        TestCompleteDestructorFull();
        TestCompleteDestructorNullAndLargeMapEntry();
        TestCompleteDestructorInvalid();
        TestCompleteDestructorDuplicateAllocations();
        TestCompleteDestructorNetworkPreflight();
        TestCompleteDestructorDetachBeforeFree();
        TestInvalidObjects();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "libwebrtc NetworkManagerBase exception: %s\n", error.what());
        return 1;
    }
    std::puts("libwebrtc NetworkManagerBase tests passed");
}
