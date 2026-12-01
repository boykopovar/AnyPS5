#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <vector>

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

void APS5_VABI RecordManager(std::uint8_t operation, WebRtcAnyInvocableState* from, WebRtcAnyInvocableState* to) {
    events.push_back({EventKind::Manager, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(operation)), from, to});
}

void APS5_VABI RecordInvoker(WebRtcAnyInvocableState* state, WebRtcAsyncPacketSocket* socket, const void* packet) {
    events.push_back({EventKind::Invoke, state, socket, packet});
}

void APS5_VABI RecordDelete(void* function) {
    events.push_back({EventKind::Delete, function, nullptr, nullptr});
}

const int slotsVtable = 0;
const int ipVtable = 0;

std::int32_t localFamily = WebRtcAfUnspec;
std::size_t localHostnameCapacity = WebRtcGuestStringInlineCapacity;
std::uint64_t localHostnameSize = 0;
void* localHostnameAllocation = nullptr;

void APS5_VABI GetLocalAddress(WebRtcSocketAddress* result, const WebRtcAsyncPacketSocket* socket) {
    events.push_back({EventKind::GetLocalAddress, result, socket, nullptr});
    WebRtcSocketAddress address{};
    address.ip = {&ipVtable, localFamily, {.ip6 = {}}};
    address.port = 4000;
    address.hostname.capacity = localHostnameCapacity;
    address.hostname.size = localHostnameSize;
    if (localHostnameCapacity > WebRtcGuestStringInlineCapacity) {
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

WebRtcSigslotHasSlots Slots() {
    WebRtcSigslotHasSlots slots{};
    slots.vtable = &slotsVtable;
    slots.signalConnect = reinterpret_cast<void*>(&RecordConnect);
    slots.signalDisconnect = reinterpret_cast<void*>(&RecordDisconnect);
    slots.disconnectAll = reinterpret_cast<void*>(&RecordDisconnectAll);
    slots.senders.beginNode = reinterpret_cast<WebRtcSigslotSenderNode*>(&slots.senders.root);
    return slots;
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

struct Fixture {
    WebRtcAsyncPacketSocket* socket = nullptr;
    std::array<WebRtcSigslotHasSlots, 4> listeners{};
    std::array<WebRtcSigslotConnectionNode*, 4> nodes{};
    WebRtcSigslotSenderNode* root = nullptr;
    WebRtcSigslotSenderNode* left = nullptr;
    WebRtcSigslotSenderNode* right = nullptr;
    WebRtcCallbackListCallback* callbacks = nullptr;
};

void InitSocket(WebRtcAsyncPacketSocket& socket) {
    socket.slots = Slots();
    socket.slots.vtable = socketVtable + 2;
    InitSignal(socket.signalSentPacket);
    InitSignal(socket.signalReadyToSend);
    InitSignal(socket.signalAddressReady);
    InitSignal(socket.signalConnect);
    socket.onClose = {};
    socket.receivedPacketCallback.manager = &RecordManager;
    socket.receivedPacketCallback.invoker = nullptr;
}

Fixture MakeFixture() {
    Fixture fixture;
    fixture.socket = new WebRtcAsyncPacketSocket{};
    auto& socket = *fixture.socket;
    InitSocket(socket);
    for (auto& listener : fixture.listeners)
        listener = Slots();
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
    return fixture;
}

void TestDestructorOrder() {
    auto fixture = MakeFixture();
    auto& socket = *fixture.socket;
    _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(&socket);
    auto* state = &socket.receivedPacketCallback.state;
    Require(events == std::vector<Event>{
        {EventKind::Manager, reinterpret_cast<const void*>(1), state, state},
        {EventKind::Delete, fixture.callbacks[2].function, nullptr, nullptr},
        {EventKind::Delete, fixture.callbacks[0].function, nullptr, nullptr},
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
    std::array<WebRtcCallbackListCallback, 2> callbacks{};
    socket->onClose = {callbacks.data() + 1, callbacks.data(), callbacks.data() + 2, false};
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    socket->slots.disconnectAll = nullptr;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(socket); });
    Require(events.empty());

    InitSocket(*socket);
    auto listener = Slots();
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
        TestDestructorWithEmptyMembers();
        TestDestructorFailures();
        TestNotifyPacketReceived();
        TestCopySocketInformationToPacketInfo();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "libwebrtc AsyncPacketSocket exception: %s\n", error.what());
        return 1;
    }
    std::puts("libwebrtc AsyncPacketSocket tests passed");
}
