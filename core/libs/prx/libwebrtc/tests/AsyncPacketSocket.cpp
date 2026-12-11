#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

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
#include <utility>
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
    DisconnectAll,
    Manager,
    Delete,
    Invoke,
    GetLocalAddress,
    HostWrite,
};

struct Event {
    EventKind kind;
    const void* first;
    const void* second;
    const void* third;

    bool operator==(const Event&) const = default;
};

std::vector<Event> events;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AsyncPacketSocket check failed at line %u\n", location.line());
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
    events.push_back({EventKind::Free, pointer, nullptr, nullptr});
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
    events.push_back({EventKind::Connect, slots, signal, nullptr});
}

void APS5_VABI RecordDisconnect(void* slots, WebRtcSigslotSignal* signal) {
    events.push_back({EventKind::Disconnect, slots, signal, nullptr});
}

void APS5_VABI RecordDisconnectAll(void* slots) {
    events.push_back({EventKind::DisconnectAll, slots, nullptr, nullptr});
}

void APS5_VABI ClearingDisconnectAll(void* slots) {
    RecordDisconnectAll(slots);
    auto* hasSlots = static_cast<WebRtcSigslotHasSlots*>(slots);
    auto* root = hasSlots->senders.root;
    hasSlots->senders.root = nullptr;
    hasSlots->senders.beginNode = reinterpret_cast<WebRtcSigslotSenderNode*>(&hasSlots->senders.root);
    hasSlots->senders.size = 0;
    _ZdlPv_nid_postfix(root);
}

std::function<void()> managerAction;

void APS5_VABI RecordManager(std::uint8_t operation, WebRtcAnyInvocableState* from, WebRtcAnyInvocableState* to) {
    events.push_back({EventKind::Manager, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(operation)), from, to});
    if (managerAction)
        std::exchange(managerAction, nullptr)();
}

std::function<void(WebRtcSigslotHasSlots*)> disconnectAllAction;

void APS5_VABI ActingDisconnectAll(void* slots) {
    RecordDisconnectAll(slots);
    if (disconnectAllAction)
        std::exchange(disconnectAllAction, nullptr)(static_cast<WebRtcSigslotHasSlots*>(slots));
}

void APS5_VABI RecordInvoker(WebRtcAnyInvocableState* state, WebRtcAsyncPacketSocket* socket, const void* packet) {
    events.push_back({EventKind::Invoke, state, socket, packet});
}

void APS5_VABI RecordDelete(void* function) {
    events.push_back({EventKind::Delete, function, nullptr, nullptr});
}

void RecordHostWrite(std::uintptr_t address, std::size_t bytes) {
    events.push_back({EventKind::HostWrite, reinterpret_cast<const void*>(address), reinterpret_cast<const void*>(bytes), nullptr});
}

Event HostWrite(const void* address, std::size_t bytes) {
    return {EventKind::HostWrite, address, reinterpret_cast<const void*>(bytes), nullptr};
}

std::size_t IndexOf(const Event& event, std::size_t from = 0, std::source_location location = std::source_location::current()) {
    const auto found = std::find(events.begin() + static_cast<std::ptrdiff_t>(from), events.end(), event);
    Require(found != events.end(), location);
    return static_cast<std::size_t>(found - events.begin());
}

const int slotsVtable = 0;
const int ipVtable = 0;

std::int32_t localFamily = WebRtcAfUnspec;
std::size_t localHostnameCapacity = WebRtcGuestStringInlineCapacity;
std::uint64_t localHostnameSize = 0;
void* localHostnameAllocation = nullptr;
bool localHostnameExternal = false;
char* localHostnamePointer = nullptr;

void APS5_VABI GetLocalAddress(WebRtcSocketAddress* result, const WebRtcAsyncPacketSocket* socket) {
    events.push_back({EventKind::GetLocalAddress, result, socket, nullptr});
    WebRtcSocketAddress address{};
    address.ip = {&ipVtable, localFamily, {.ip6 = {}}};
    address.port = 4000;
    address.hostname.capacity = localHostnameCapacity;
    address.hostname.size = localHostnameSize;
    if (localHostnameExternal) {
        address.hostname.pointer = localHostnamePointer;
    } else if (localHostnameCapacity > WebRtcGuestStringInlineCapacity) {
        address.hostname.pointer = static_cast<char*>(GuestStringStorage::Allocate(localHostnameCapacity + 1));
        std::memset(address.hostname.pointer, 'h', localHostnameCapacity);
        address.hostname.pointer[localHostnameCapacity] = 0;
        address.hostname.size = localHostnameCapacity;
        localHostnameAllocation = localHostnameCapacity + 1 >= GuestStringStorage::LargeAllocation
                                      ? reinterpret_cast<void* const*>(address.hostname.pointer)[-1]
                                      : address.hostname.pointer;
    }
    *result = address;
}

void* const socketVtable[] = {nullptr, nullptr, nullptr, nullptr, reinterpret_cast<void*>(&GetLocalAddress)};
void* const emptySlotVtable[] = {nullptr, nullptr, nullptr, nullptr, nullptr};

void InitSlots(WebRtcSigslotHasSlots& slots) {
    slots = {};
    slots.vtable = &slotsVtable;
    slots.signalConnect = reinterpret_cast<void*>(&RecordConnect);
    slots.signalDisconnect = reinterpret_cast<void*>(&RecordDisconnect);
    slots.disconnectAll = reinterpret_cast<void*>(&RecordDisconnectAll);
    slots.senders.beginNode = reinterpret_cast<WebRtcSigslotSenderNode*>(&slots.senders.root);
}

void InitSignal(WebRtcSigslotSignal& signal) {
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

WebRtcSigslotSenderNode* SenderNode(WebRtcSigslotSenderNode* parent, void* sender, bool black) {
    auto* node = static_cast<WebRtcSigslotSenderNode*>(_Znwm_nid_postfix(sizeof(WebRtcSigslotSenderNode)));
    *node = {nullptr, nullptr, parent, black, sender};
    return node;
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
    unsigned char* Unreadable() const { return static_cast<unsigned char*>(address); }
    unsigned char* Readable() const { return Unreadable() + pageSize; }

private:
    void* address = nullptr;
    std::size_t pageSize = 0;
};

struct Fixture {
    Fixture() = default;
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    WebRtcAsyncPacketSocket* socket = nullptr;
    std::array<WebRtcSigslotHasSlots, 4> listeners{};
    std::array<WebRtcSigslotConnectionNode*, 4> nodes{};
    WebRtcSigslotSenderNode* root = nullptr;
    WebRtcSigslotSenderNode* left = nullptr;
    WebRtcSigslotSenderNode* right = nullptr;
    WebRtcCallbackListCallback* callbacks = nullptr;
};

void InitSocket(WebRtcAsyncPacketSocket& socket) {
    InitSlots(socket.slots);
    socket.slots.vtable = socketVtable + 2;
    InitSignal(socket.signalSentPacket);
    InitSignal(socket.signalReadyToSend);
    InitSignal(socket.signalAddressReady);
    InitSignal(socket.signalConnect);
    socket.onClose = {};
    socket.receivedPacketCallback.manager = &RecordManager;
    socket.receivedPacketCallback.invoker = nullptr;
}

void InitFixture(Fixture& fixture) {
    fixture.socket = new WebRtcAsyncPacketSocket{};
    auto& socket = *fixture.socket;
    InitSocket(socket);
    for (auto& listener : fixture.listeners)
        InitSlots(listener);
    fixture.nodes[0] = Connect(socket.signalSentPacket, fixture.listeners[0]);
    fixture.nodes[1] = Connect(socket.signalReadyToSend, fixture.listeners[1]);
    fixture.nodes[2] = Connect(socket.signalAddressReady, fixture.listeners[2]);
    fixture.nodes[3] = Connect(socket.signalConnect, fixture.listeners[3]);

    fixture.root = SenderNode(reinterpret_cast<WebRtcSigslotSenderNode*>(&socket.slots.senders.root), &fixture.listeners[1], true);
    fixture.left = SenderNode(fixture.root, &fixture.listeners[0], false);
    fixture.right = SenderNode(fixture.root, &fixture.listeners[2], false);
    fixture.root->left = fixture.left;
    fixture.root->right = fixture.right;
    socket.slots.senders = {fixture.left, fixture.root, 3};

    fixture.callbacks = static_cast<WebRtcCallbackListCallback*>(_Znwm_nid_postfix(4 * sizeof(WebRtcCallbackListCallback)));
    std::memset(fixture.callbacks, 0, 4 * sizeof(WebRtcCallbackListCallback));
    for (std::size_t index = 0; index < 3; ++index) {
        fixture.callbacks[index].removalTag = &fixture.listeners[index];
        fixture.callbacks[index].call = reinterpret_cast<void*>(index + 1);
        fixture.callbacks[index].destroy = index == 1 ? nullptr : reinterpret_cast<void*>(&RecordDelete);
    }
    socket.onClose = {fixture.callbacks, fixture.callbacks + 3, fixture.callbacks + 4, false};
    socket.receivedPacketCallback.invoker = reinterpret_cast<decltype(socket.receivedPacketCallback.invoker)>(&RecordInvoker);
    events.clear();
}

void TestDestructorOrder() {
    Fixture fixture;
    InitFixture(fixture);
    auto& socket = *fixture.socket;
    const void* firstFunction = fixture.callbacks[0].function;
    const void* thirdFunction = fixture.callbacks[2].function;
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(&socket);
    auto* state = &socket.receivedPacketCallback.state;
    Require(events == std::vector<Event>{
        {EventKind::Manager, reinterpret_cast<const void*>(1), state, state},
        {EventKind::Delete, thirdFunction, nullptr, nullptr},
        {EventKind::Delete, firstFunction, nullptr, nullptr},
        {EventKind::Free, fixture.callbacks, nullptr, nullptr},
        {EventKind::Free, fixture.nodes[3], nullptr, nullptr},
        {EventKind::Disconnect, &fixture.listeners[3], &socket.signalConnect, nullptr},
        {EventKind::Free, fixture.nodes[2], nullptr, nullptr},
        {EventKind::Disconnect, &fixture.listeners[2], &socket.signalAddressReady, nullptr},
        {EventKind::Free, fixture.nodes[1], nullptr, nullptr},
        {EventKind::Disconnect, &fixture.listeners[1], &socket.signalReadyToSend, nullptr},
        {EventKind::Free, fixture.nodes[0], nullptr, nullptr},
        {EventKind::Disconnect, &fixture.listeners[0], &socket.signalSentPacket, nullptr},
        {EventKind::DisconnectAll, &socket, nullptr, nullptr},
        {EventKind::Free, fixture.left, nullptr, nullptr},
        {EventKind::Free, fixture.right, nullptr, nullptr},
        {EventKind::Free, fixture.root, nullptr, nullptr},
    });
    Require(Empty(socket.signalSentPacket) && Empty(socket.signalReadyToSend) && Empty(socket.signalAddressReady) && Empty(socket.signalConnect));
    Require(socket.slots.senders.beginNode == reinterpret_cast<WebRtcSigslotSenderNode*>(&socket.slots.senders.root));
    Require(!socket.slots.senders.root && socket.slots.senders.size == 0);
    delete fixture.socket;
}

void TestDestructorOpensHostWrites() {
    Fixture fixture;
    InitFixture(fixture);
    auto& socket = *fixture.socket;
    WebRtcSigslotSignal* signals[] = {&socket.signalSentPacket, &socket.signalReadyToSend, &socket.signalAddressReady, &socket.signalConnect};
    socket.signalConnect.currentIterator = &fixture.nodes[3]->links;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordHostWrite);
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(&socket);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    auto* state = &socket.receivedPacketCallback.state;
    const auto manager = IndexOf({EventKind::Manager, reinterpret_cast<const void*>(1), state, state});
    for (std::size_t index = 0; index < 4; ++index) {
        Require(IndexOf(HostWrite(signals[index], sizeof(WebRtcSigslotSignal))) < manager);
        Require(IndexOf(HostWrite(&fixture.nodes[index]->links, sizeof(WebRtcSigslotListLinks))) < manager);
        const auto freed = IndexOf({EventKind::Free, fixture.nodes[index], nullptr, nullptr});
        Require(IndexOf(HostWrite(&signals[index]->connectedSlots.next, sizeof(void*)), manager) < freed);
        Require(IndexOf(HostWrite(&signals[index]->connectedSlots.previous, sizeof(void*)), manager) < freed);
        Require(IndexOf(HostWrite(&signals[index]->connectedSlotCount, sizeof(std::uint64_t)), manager) < freed);
        Require(IndexOf(HostWrite(&signals[index]->currentIterator, sizeof(void*)), freed) > freed);
    }
    Require(IndexOf(HostWrite(&socket.slots.senders, sizeof(WebRtcSigslotSenderSet))) < manager);
    const auto disconnectAll = IndexOf({EventKind::DisconnectAll, &socket, nullptr, nullptr});
    Require(IndexOf(HostWrite(&socket.slots.senders, sizeof(WebRtcSigslotSenderSet)), disconnectAll) <
            IndexOf({EventKind::Free, fixture.left, nullptr, nullptr}));
    Require(Empty(socket.signalSentPacket) && Empty(socket.signalReadyToSend) && Empty(socket.signalAddressReady) && Empty(socket.signalConnect));
    Require(!socket.slots.senders.root && socket.slots.senders.size == 0);
    delete fixture.socket;
}

void TestDestructorWithEmptyMembers() {
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    auto* root = SenderNode(reinterpret_cast<WebRtcSigslotSenderNode*>(&socket->slots.senders.root), socket, true);
    socket->slots.senders = {root, root, 1};
    socket->slots.disconnectAll = reinterpret_cast<void*>(&ClearingDisconnectAll);
    events.clear();
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket);
    auto* state = &socket->receivedPacketCallback.state;
    Require(events == std::vector<Event>{
        {EventKind::Manager, reinterpret_cast<const void*>(1), state, state},
        {EventKind::DisconnectAll, socket, nullptr, nullptr},
        {EventKind::Free, root, nullptr, nullptr},
    });
    delete socket;
}

void TestDestructorFailures() {
    RequireThrows<std::invalid_argument>([] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(nullptr); });

    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    socket->receivedPacketCallback.manager = nullptr;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    socket->onClose.sendInProgress = true;
    RequireThrows<std::runtime_error>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    std::memset(reinterpret_cast<unsigned char*>(&socket->onClose) + offsetof(WebRtcCallbackListReceivers, sendInProgress), 2, 1);
    RequireThrows<std::runtime_error>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    std::array<WebRtcCallbackListCallback, 2> callbacks{};
    socket->onClose = {callbacks.data() + 1, callbacks.data(), callbacks.data() + 2, false};
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    socket->slots.disconnectAll = nullptr;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    WebRtcSigslotHasSlots listener;
    InitSlots(listener);
    Connect(socket->signalReadyToSend, listener);
    socket->signalReadyToSend.connectedSlotCount = 0;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());
    socket->signalReadyToSend.connectedSlotCount = 1;
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket);
    Require(events.size() == 4 && events[0].kind == EventKind::Manager && events[2] == Event{EventKind::Disconnect, &listener, &socket->signalReadyToSend, nullptr});
    delete socket;
}

WebRtcCallbackListCallback* CloseCallbackStorage(std::size_t count) {
    auto* callbacks = static_cast<WebRtcCallbackListCallback*>(_Znwm_nid_postfix(count * sizeof(WebRtcCallbackListCallback)));
    std::memset(callbacks, 0, count * sizeof(WebRtcCallbackListCallback));
    for (std::size_t index = 0; index < count; ++index)
        callbacks[index].destroy = reinterpret_cast<void*>(&RecordDelete);
    return callbacks;
}

void TestLargeCloseCallbackStorage() {
    constexpr std::size_t count = GuestStringStorage::LargeAllocation / sizeof(WebRtcCallbackListCallback);
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    auto* callbacks = static_cast<WebRtcCallbackListCallback*>(GuestStringStorage::Allocate(count * sizeof(WebRtcCallbackListCallback)));
    void* const allocation = reinterpret_cast<void* const*>(callbacks)[-1];
    std::memset(callbacks, 0, count * sizeof(WebRtcCallbackListCallback));
    callbacks[0].destroy = reinterpret_cast<void*>(&RecordDelete);
    socket->onClose = {callbacks, callbacks + 1, callbacks + count, false};
    reinterpret_cast<void**>(callbacks)[-1] = nullptr;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());
    reinterpret_cast<void**>(callbacks)[-1] = allocation;
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket);
    Require(std::count(events.begin(), events.end(), Event{EventKind::Free, allocation, nullptr, nullptr}) == 1);
    Require(std::none_of(events.begin(), events.end(), [&](const Event& event) { return event.kind == EventKind::Free && event.first == callbacks; }));
    delete socket;
}

void TestCloseCallbacksReadAfterPacketCallback() {
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    auto* original = CloseCallbackStorage(1);
    socket->onClose = {original, original + 1, original + 1, false};
    WebRtcCallbackListCallback* grown = nullptr;
    std::array<const void*, 2> grownFunctions{};
    managerAction = [&] {
        grown = CloseCallbackStorage(2);
        grownFunctions = {grown[0].function, grown[1].function};
        std::memcpy(grown, original, sizeof(WebRtcCallbackListCallback));
        _ZdlPv_nid_postfix(original);
        socket->onClose = {grown, grown + 2, grown + 2, false};
    };
    events.clear();
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket);
    auto* state = &socket->receivedPacketCallback.state;
    Require(events == std::vector<Event>{
        {EventKind::Manager, reinterpret_cast<const void*>(1), state, state},
        {EventKind::Free, original, nullptr, nullptr},
        {EventKind::Delete, grownFunctions[1], nullptr, nullptr},
        {EventKind::Delete, grownFunctions[0], nullptr, nullptr},
        {EventKind::Free, grown, nullptr, nullptr},
        {EventKind::DisconnectAll, socket, nullptr, nullptr},
    });

    GuardedPages pages;
    InitSocket(*socket);
    managerAction = [&] { socket->onClose.sendInProgress = true; };
    events.clear();
    RequireThrows<std::runtime_error>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.size() == 1 && events[0].kind == EventKind::Manager);

    InitSocket(*socket);
    managerAction = [&] { socket->onClose = {pages.Unreadable(), pages.Unreadable() + sizeof(WebRtcCallbackListCallback), pages.Unreadable() + sizeof(WebRtcCallbackListCallback), false}; };
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.size() == 1 && events[0].kind == EventKind::Manager);

    InitSocket(*socket);
    auto* pending = CloseCallbackStorage(1);
    socket->onClose = {pending, pending + 1, pending + 1, false};
    managerAction = [&] { socket->signalSentPacket.connectedSlotCount = 1; };
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.size() == 1 && events[0].kind == EventKind::Manager);
    socket->signalSentPacket.connectedSlotCount = 0;
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket);
    delete socket;
}

void TestUnreadableCloseCallbacksThrowFirst() {
    GuardedPages pages;
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    socket->onClose = {pages.Unreadable(), pages.Unreadable() + sizeof(WebRtcCallbackListCallback), pages.Unreadable() + sizeof(WebRtcCallbackListCallback), false};
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    auto* readable = reinterpret_cast<WebRtcCallbackListCallback*>(pages.Readable());
    *readable = {};
    readable->destroy = reinterpret_cast<void*>(&RecordDelete);
    auto* first = pages.Readable() - sizeof(WebRtcCallbackListCallback);
    auto* end = pages.Readable() + sizeof(WebRtcCallbackListCallback);
    socket->onClose = {first, end, end, false};
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());
    delete socket;
}

struct SenderTree {
    WebRtcSigslotSenderNode* root = nullptr;
    WebRtcSigslotSenderNode* left = nullptr;
    WebRtcSigslotSenderNode* right = nullptr;
};

SenderTree MakeSenderTree(WebRtcAsyncPacketSocket& socket) {
    auto* endNode = reinterpret_cast<WebRtcSigslotSenderNode*>(&socket.slots.senders.root);
    SenderTree tree;
    tree.root = SenderNode(endNode, &socket.signalReadyToSend, true);
    tree.left = SenderNode(tree.root, &socket.signalSentPacket, false);
    tree.right = SenderNode(tree.root, &socket.signalAddressReady, false);
    tree.root->left = tree.left;
    tree.root->right = tree.right;
    socket.slots.senders = {tree.left, tree.root, 3};
    return tree;
}

void TestMalformedSenderSetsThrow() {
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    auto* endNode = reinterpret_cast<WebRtcSigslotSenderNode*>(&socket->slots.senders.root);
    const auto tree = MakeSenderTree(*socket);
    const std::vector<std::function<void()>> corruptions{
        [&] { tree.root->right = tree.left; },
        [&] { socket->slots.senders.size = 2; },
        [&] { socket->slots.senders.size = 4; },
        [&] { socket->slots.senders.beginNode = tree.root; },
        [&] { tree.right->parent = tree.left; },
        [&] { tree.root->parent = nullptr; },
        [&] { tree.left->left = tree.root; },
        [&] { socket->slots.senders = {endNode, nullptr, 1}; },
        [&] { socket->slots.senders = {tree.root, nullptr, 0}; },
    };
    for (const auto& corrupt : corruptions) {
        InitSocket(*socket);
        socket->slots.senders = {tree.left, tree.root, 3};
        *tree.root = {tree.left, tree.right, endNode, true, &socket->signalReadyToSend};
        *tree.left = {nullptr, nullptr, tree.root, false, &socket->signalSentPacket};
        *tree.right = {nullptr, nullptr, tree.root, false, &socket->signalAddressReady};
        corrupt();
        events.clear();
        RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
        Require(events.empty());
    }

    InitSocket(*socket);
    socket->slots.senders = {tree.left, tree.root, 3};
    *tree.root = {tree.left, tree.right, endNode, true, &socket->signalReadyToSend};
    *tree.left = {nullptr, nullptr, tree.root, false, &socket->signalSentPacket};
    *tree.right = {nullptr, nullptr, tree.root, false, &socket->signalAddressReady};
    socket->slots.disconnectAll = reinterpret_cast<void*>(&ActingDisconnectAll);
    disconnectAllAction = [&](WebRtcSigslotHasSlots* slots) { slots->senders.root->right = slots->senders.root->left; };
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    auto* state = &socket->receivedPacketCallback.state;
    Require(events == std::vector<Event>{
        {EventKind::Manager, reinterpret_cast<const void*>(1), state, state},
        {EventKind::DisconnectAll, socket, nullptr, nullptr},
    });

    tree.root->right = tree.right;
    InitSocket(*socket);
    socket->slots.senders = {tree.left, tree.root, 3};
    events.clear();
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket);
    Require(events == std::vector<Event>{
        {EventKind::Manager, reinterpret_cast<const void*>(1), state, state},
        {EventKind::DisconnectAll, socket, nullptr, nullptr},
        {EventKind::Free, tree.left, nullptr, nullptr},
        {EventKind::Free, tree.right, nullptr, nullptr},
        {EventKind::Free, tree.root, nullptr, nullptr},
    });
    delete socket;
}

void TestNotifyPacketReceived() {
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    const std::array<unsigned char, 64> packet{};
    events.clear();
    _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(socket, packet.data());
    Require(events.empty());

    socket->receivedPacketCallback.invoker = reinterpret_cast<decltype(socket->receivedPacketCallback.invoker)>(&RecordInvoker);
    _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(socket, packet.data());
    _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(socket, packet.data());
    const Event invoked{EventKind::Invoke, &socket->receivedPacketCallback.state, socket, packet.data()};
    Require(events == std::vector<Event>{invoked, invoked});

    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(nullptr, packet.data()); });
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(socket, nullptr); });
    Require(events.size() == 2);
    delete socket;
}

void CheckPacketInfo(std::int32_t family, std::size_t hostnameCapacity, std::uint64_t overhead) {
    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    WebRtcPacketInfo info{};
    std::memset(&info, 0x5a, sizeof(info));
    WebRtcPacketInfo expected{};
    std::memcpy(&expected, &info, sizeof(info));
    expected.packetSizeBytes = 1234;
    expected.ipOverheadBytes = overhead;
    localFamily = family;
    localHostnameCapacity = hostnameCapacity;
    localHostnameAllocation = nullptr;
    events.clear();
    _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(1234, socket, &info);
    Require(std::memcmp(&info, &expected, sizeof(info)) == 0);
    Require(events.size() >= 1 && events[0].kind == EventKind::GetLocalAddress && events[0].first && events[0].second == socket);
    if (hostnameCapacity > WebRtcGuestStringInlineCapacity)
        Require(events.size() == 2 && events[1] == Event{EventKind::Free, localHostnameAllocation, nullptr, nullptr});
    else
        Require(events.size() == 1);
    delete socket;
}

void TestCopySocketInformationToPacketInfo() {
    CheckPacketInfo(WebRtcAfInet, 31, 20);
    CheckPacketInfo(WebRtcAfInet6, WebRtcGuestStringInlineCapacity, 40);
    CheckPacketInfo(WebRtcAfInet6, GuestStringStorage::LargeAllocation, 40);
    CheckPacketInfo(WebRtcAfUnspec, WebRtcGuestStringInlineCapacity, 0);
    CheckPacketInfo(1, WebRtcGuestStringInlineCapacity, 0);

    auto* socket = new WebRtcAsyncPacketSocket{};
    InitSocket(*socket);
    WebRtcPacketInfo info{};
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(1, nullptr, &info); });
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(1, socket, nullptr); });
    socket->slots.vtable = nullptr;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(1, socket, &info); });
    socket->slots.vtable = emptySlotVtable + 2;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(1, socket, &info); });

    socket->slots.vtable = socketVtable + 2;
    localFamily = WebRtcAfInet;
    localHostnameCapacity = WebRtcGuestStringInlineCapacity;
    localHostnameSize = WebRtcGuestStringInlineCapacity + 1;
    info.ipOverheadBytes = 77;
    events.clear();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(9, socket, &info); });
    Require(info.packetSizeBytes == 9 && info.ipOverheadBytes == 77 && events.size() == 1);

    GuardedPages pages;
    localHostnameExternal = true;
    const std::vector<std::pair<char*, std::size_t>> malformed{
        {nullptr, WebRtcGuestStringInlineCapacity + 1},
        {nullptr, GuestStringStorage::LargeAllocation},
        {reinterpret_cast<char*>(pages.Readable()), GuestStringStorage::LargeAllocation - 1},
        {reinterpret_cast<char*>(pages.Readable()) + 64, GuestStringStorage::LargeAllocation},
        {reinterpret_cast<char*>(pages.Readable()) + 64, SIZE_MAX},
    };
    std::memset(pages.Readable(), 0, 128);
    for (const auto& [pointer, capacity] : malformed) {
        localHostnamePointer = pointer;
        localHostnameCapacity = capacity;
        localHostnameSize = 1;
        info.packetSizeBytes = 0;
        events.clear();
        RequireThrows<std::invalid_argument>([&] { _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(9, socket, &info); });
        Require(info.packetSizeBytes == 9 && info.ipOverheadBytes == 77 && events.size() == 1 && events[0].kind == EventKind::GetLocalAddress);
    }
    localHostnameExternal = false;
    localHostnamePointer = nullptr;
    localHostnameCapacity = WebRtcGuestStringInlineCapacity;
    localHostnameSize = 0;
    delete socket;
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
        TestDestructorOrder();
        TestDestructorOpensHostWrites();
        TestDestructorWithEmptyMembers();
        TestDestructorFailures();
        TestLargeCloseCallbackStorage();
        TestCloseCallbacksReadAfterPacketCallback();
        TestUnreadableCloseCallbacksThrowFirst();
        TestMalformedSenderSetsThrow();
        TestNotifyPacketReceived();
        TestCopySocketInformationToPacketInfo();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "libwebrtc AsyncPacketSocket exception: %s\n", error.what());
        return 1;
    }
    std::puts("libwebrtc AsyncPacketSocket tests passed");
}
