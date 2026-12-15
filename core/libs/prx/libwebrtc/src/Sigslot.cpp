// sigslot.h: Signal/Slot classes
//
// Written by Sarah Thompson (sarah@telergy.com) 2002.
//
// License: Public domain. You are free to use this code however you like, with
// the proviso that the author takes on no responsibility or liability for any
// use.

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/third_party/sigslot/sigslot.h */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace {

using SignalDisconnectFunction = void (APS5_VABI*)(void* slots, WebRtcSigslotSignal* signal);
using DisconnectAllFunction = void (APS5_VABI*)(void* slots);

template <typename T>
T* At(const void* base, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(base) + offset);
}

template <typename T>
T Read(const void* address, const char* message) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value))
        throw std::invalid_argument(message);
    return value;
}

template <typename T>
void Write(void* address, const T& value, const char* message) {
    if (!GuestPtr<T>(address).CopyOut(value))
        throw std::invalid_argument(message);
}

struct KeptErrno {
    int value;
    ~KeptErrno() { errno = value; }
};

void* NonNull(void* address, const char* message) {
    if (!address)
        throw std::invalid_argument(message);
    return address;
}

class HostAccess {
public:
    HostAccess(void* address, std::size_t bytes, const char* message) : kept{errno}, guard(NonNull(address, message), bytes) {
        const bool writable = guard.Open() && GuestWritable_nid_no_patch(address, bytes);
        errno = kept.value;
        if (!writable)
            throw std::invalid_argument(message);
    }
    ~HostAccess() { kept.value = errno; }
    HostAccess(const HostAccess&) = delete;
    HostAccess& operator=(const HostAccess&) = delete;

private:
    KeptErrno kept;
    GuestArena::HostWrite guard;
};

void RequireWritable(void* address, std::size_t bytes, const char* message) {
    const HostAccess access(address, bytes, message);
}

WebRtcSigslotListLinks* End(WebRtcSigslotSignal* signal) {
    return At<WebRtcSigslotListLinks>(signal, offsetof(WebRtcSigslotSignal, connectedSlots));
}

WebRtcSigslotListLinks** NextOf(WebRtcSigslotListLinks* links) {
    return At<WebRtcSigslotListLinks*>(links, offsetof(WebRtcSigslotListLinks, next));
}

WebRtcSigslotListLinks** PreviousOf(WebRtcSigslotListLinks* links) {
    return At<WebRtcSigslotListLinks*>(links, offsetof(WebRtcSigslotListLinks, previous));
}

std::uint64_t* CountOf(WebRtcSigslotSignal* signal) {
    return At<std::uint64_t>(signal, offsetof(WebRtcSigslotSignal, connectedSlotCount));
}

WebRtcSigslotListLinks** CurrentOf(WebRtcSigslotSignal* signal) {
    return At<WebRtcSigslotListLinks*>(signal, offsetof(WebRtcSigslotSignal, currentIterator));
}

void Erase(WebRtcSigslotSignal* signal, WebRtcSigslotListLinks* node, const WebRtcSigslotListLinks& links, bool advanceIterator) {
    const auto count = Read<std::uint64_t>(CountOf(signal), "sigslot signal has an unreadable connection count");
    if (count == 0 || !links.previous || !links.next)
        throw std::invalid_argument("sigslot signal has a corrupt connection list");
    const HostAccess nextAccess(NextOf(links.previous), sizeof(WebRtcSigslotListLinks*), "sigslot signal has an unwritable connection");
    const HostAccess previousAccess(PreviousOf(links.next), sizeof(WebRtcSigslotListLinks*), "sigslot signal has an unwritable connection");
    const HostAccess countAccess(CountOf(signal), sizeof(std::uint64_t), "sigslot signal has an unwritable connection count");
    std::optional<HostAccess> iteratorAccess;
    if (advanceIterator)
        iteratorAccess.emplace(CurrentOf(signal), sizeof(WebRtcSigslotListLinks*), "sigslot signal has an unwritable iterator");
    Write(NextOf(links.previous), links.next, "sigslot signal has an unwritable connection");
    Write(PreviousOf(links.next), links.previous, "sigslot signal has an unwritable connection");
    Write(CountOf(signal), count - 1, "sigslot signal has an unwritable connection count");
    _ZdlPv_nid_postfix(node);
    if (advanceIterator)
        Write(CurrentOf(signal), links.next, "sigslot signal has an unwritable iterator");
}

void PushBack(WebRtcSigslotSignal* signal, const WebRtcSigslotConnection& connection) {
    auto* end = End(signal);
    auto* last = Read<WebRtcSigslotListLinks*>(PreviousOf(end), "sigslot signal has an unreadable connection list");
    const auto count = Read<std::uint64_t>(CountOf(signal), "sigslot signal has an unreadable connection count");
    if (!last)
        throw std::invalid_argument("sigslot signal has a corrupt connection list");
    const HostAccess signalAccess(signal, sizeof(*signal), "sigslot signal has an unwritable connection list");
    const HostAccess lastAccess(last, sizeof(WebRtcSigslotListLinks), "sigslot signal has an unwritable connection list");
    auto* node = static_cast<WebRtcSigslotConnectionNode*>(_Znwm_nid_postfix(sizeof(WebRtcSigslotConnectionNode)));
    std::optional<HostAccess> nodeAccess;
    try {
        nodeAccess.emplace(node, sizeof(*node), "sigslot connection is unwritable");
    } catch (...) {
        _ZdlPv_nid_postfix(node);
        throw;
    }
    auto* links = reinterpret_cast<WebRtcSigslotListLinks*>(node);
    Write(node, WebRtcSigslotConnectionNode{{last, end}, connection}, "sigslot connection is unwritable");
    Write(NextOf(last), links, "sigslot signal has an unwritable connection");
    Write(PreviousOf(end), links, "sigslot signal has an unwritable connection list");
    Write(CountOf(signal), count + 1, "sigslot signal has an unwritable connection count");
}

void APS5_VABI SignalBaseSlotDisconnect(WebRtcSigslotSignal* signal, void* slots) {
    if (!signal)
        throw std::invalid_argument("sigslot slot_disconnect requires a signal");
    auto* end = End(signal);
    auto* it = Read<WebRtcSigslotListLinks*>(NextOf(end), "sigslot signal has an unreadable connection list");
    while (it != end) {
        if (!it)
            throw std::invalid_argument("sigslot signal has a corrupt connection list");
        const auto node = Read<WebRtcSigslotConnectionNode>(it, "sigslot signal has an unreadable connection");
        if (node.connection.destination == slots) {
            const auto current = Read<WebRtcSigslotListLinks*>(CurrentOf(signal), "sigslot signal has an unreadable iterator");
            Erase(signal, it, node.links, current == it);
        }
        it = node.links.next;
    }
}

void APS5_VABI SignalBaseSlotDuplicate(WebRtcSigslotSignal* signal, const void* oldTarget, void* newTarget) {
    if (!signal)
        throw std::invalid_argument("sigslot slot_duplicate requires a signal");
    auto* end = End(signal);
    auto* it = Read<WebRtcSigslotListLinks*>(NextOf(end), "sigslot signal has an unreadable connection list");
    while (it != end) {
        if (!it)
            throw std::invalid_argument("sigslot signal has a corrupt connection list");
        auto connection = Read<WebRtcSigslotConnection>(At<WebRtcSigslotConnection>(it, offsetof(WebRtcSigslotConnectionNode, connection)),
                                                        "sigslot signal has an unreadable connection");
        if (connection.destination == oldTarget) {
            if (oldTarget == newTarget)
                throw std::invalid_argument("sigslot slot_duplicate onto the same target never ends");
            connection.destination = newTarget;
            PushBack(signal, connection);
        }
        it = Read<WebRtcSigslotListLinks*>(NextOf(it), "sigslot signal has an unreadable connection list");
    }
}

void* SignalDisconnectOf(void* destination) {
    if (!destination)
        throw std::invalid_argument("sigslot connection has no has_slots");
    const auto disconnect = Read<void*>(At<void*>(destination, offsetof(WebRtcSigslotHasSlots, signalDisconnect)),
                                        "sigslot connection has no readable has_slots");
    if (!disconnect || !GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(disconnect)))
        throw std::invalid_argument("sigslot has_slots has no signal_disconnect");
    return disconnect;
}

WebRtcSigslotSenderSet* SendersOf(WebRtcSigslotHasSlots* slots) {
    return At<WebRtcSigslotSenderSet>(slots, offsetof(WebRtcSigslotHasSlots, senders));
}

WebRtcSigslotSenderNode* SenderEndNode(WebRtcSigslotSenderSet* senders) {
    return At<WebRtcSigslotSenderNode>(senders, offsetof(WebRtcSigslotSenderSet, root));
}

std::vector<WebRtcSigslotSenderNode*> SenderNodesInDestroyOrder(WebRtcSigslotHasSlots* slots) {
    auto* senders = SendersOf(slots);
    auto* endNode = SenderEndNode(senders);
    const auto set = Read<WebRtcSigslotSenderSet>(senders, "sigslot has_slots has an unreadable sender set");
    std::vector<WebRtcSigslotSenderNode*> nodes;
    if (!set.root) {
        if (set.size != 0 || set.beginNode != endNode)
            throw std::invalid_argument("sigslot has_slots has a corrupt sender set");
        return nodes;
    }
    struct Pending {
        WebRtcSigslotSenderNode* node;
        WebRtcSigslotSenderNode* parent;
        bool leftSpine;
    };
    std::vector<Pending> pending{{set.root, endNode, true}};
    std::unordered_set<const WebRtcSigslotSenderNode*> visited;
    const WebRtcSigslotSenderNode* leftmost = nullptr;
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (nodes.size() >= set.size || !visited.insert(current.node).second)
            throw std::invalid_argument("sigslot has_slots has a corrupt sender set");
        const auto links = Read<WebRtcSigslotSenderNode>(current.node, "sigslot has_slots has an unreadable sender");
        if (links.parent != current.parent)
            throw std::invalid_argument("sigslot has_slots has a corrupt sender set");
        nodes.push_back(current.node);
        if (current.leftSpine && !links.left)
            leftmost = current.node;
        if (links.left)
            pending.push_back({links.left, current.node, current.leftSpine});
        if (links.right)
            pending.push_back({links.right, current.node, false});
    }
    if (nodes.size() != set.size || leftmost != set.beginNode)
        throw std::invalid_argument("sigslot has_slots has a corrupt sender set");
    return {nodes.rbegin(), nodes.rend()};
}

}

WebRtcSigslotSignal WebRtcSigslotEmptySignal(WebRtcSigslotSignal* signal) {
    if (!signal)
        throw std::invalid_argument("sigslot signal requires an object");
    WebRtcSigslotSignal image{};
    image.slotDisconnect = reinterpret_cast<void*>(&SignalBaseSlotDisconnect);
    image.slotDuplicate = reinterpret_cast<void*>(&SignalBaseSlotDuplicate);
    image.connectedSlots = {End(signal), End(signal)};
    image.connectedSlotCount = 0;
    image.currentIterator = End(signal);
    image.eraseCurrentIterator = false;
    return image;
}

void WebRtcSigslotCheckSignal(WebRtcSigslotSignal* signal) {
    if (!signal)
        throw std::invalid_argument("sigslot signal requires an object");
    RequireWritable(signal, sizeof(*signal), "sigslot signal is unwritable");
    auto* end = End(signal);
    const auto count = Read<std::uint64_t>(CountOf(signal), "sigslot signal has an unreadable connection count");
    auto* previous = end;
    auto* it = Read<WebRtcSigslotListLinks*>(NextOf(end), "sigslot signal has an unreadable connection list");
    for (std::uint64_t index = 0; index < count; ++index) {
        if (!it || it == end)
            throw std::invalid_argument("sigslot signal has a corrupt connection list");
        const auto node = Read<WebRtcSigslotConnectionNode>(it, "sigslot signal has an unreadable connection");
        if (node.links.previous != previous)
            throw std::invalid_argument("sigslot signal has a corrupt connection list");
        RequireWritable(it, sizeof(WebRtcSigslotListLinks), "sigslot signal has an unwritable connection");
        SignalDisconnectOf(node.connection.destination);
        previous = it;
        it = node.links.next;
    }
    if (it != end || Read<WebRtcSigslotListLinks*>(PreviousOf(end), "sigslot signal has an unreadable connection list") != previous)
        throw std::invalid_argument("sigslot signal has a corrupt connection list");
}

void WebRtcSigslotCheckHasSlots(WebRtcSigslotHasSlots* slots) {
    if (!slots)
        throw std::invalid_argument("sigslot has_slots requires an object");
    if (!Read<void*>(At<void*>(slots, offsetof(WebRtcSigslotHasSlots, disconnectAll)), "sigslot has_slots is unreadable"))
        throw std::invalid_argument("sigslot has_slots has no disconnect_all");
    if (!SenderNodesInDestroyOrder(slots).empty())
        RequireWritable(SendersOf(slots), sizeof(WebRtcSigslotSenderSet), "sigslot has_slots has an unwritable sender set");
}

void WebRtcSigslotDestroySignal(WebRtcSigslotSignal* signal) {
    if (!signal)
        throw std::invalid_argument("sigslot signal requires an object");
    auto* end = End(signal);
    while (Read<std::uint64_t>(CountOf(signal), "sigslot signal has an unreadable connection count") != 0) {
        auto* front = Read<WebRtcSigslotListLinks*>(NextOf(end), "sigslot signal has an unreadable connection list");
        if (!front || front == end)
            throw std::invalid_argument("sigslot signal has a corrupt connection list");
        const auto node = Read<WebRtcSigslotConnectionNode>(front, "sigslot signal has an unreadable connection");
        void* destination = node.connection.destination;
        void* disconnect = SignalDisconnectOf(destination);
        Erase(signal, front, node.links, false);
        reinterpret_cast<SignalDisconnectFunction>(disconnect)(destination, signal);
    }
    const HostAccess iteratorAccess(CurrentOf(signal), sizeof(WebRtcSigslotListLinks*), "sigslot signal has an unwritable iterator");
    Write(CurrentOf(signal), end, "sigslot signal has an unwritable iterator");
}

void WebRtcSigslotDestroyHasSlots(WebRtcSigslotHasSlots* slots) {
    if (!slots)
        throw std::invalid_argument("sigslot has_slots requires an object");
    const auto disconnectAll = Read<void*>(At<void*>(slots, offsetof(WebRtcSigslotHasSlots, disconnectAll)),
                                           "sigslot has_slots is unreadable");
    if (!disconnectAll)
        throw std::invalid_argument("sigslot has_slots has no disconnect_all");
    reinterpret_cast<DisconnectAllFunction>(disconnectAll)(slots);
    const auto nodes = SenderNodesInDestroyOrder(slots);
    if (nodes.empty())
        return;
    auto* senders = SendersOf(slots);
    const HostAccess sendersAccess(senders, sizeof(*senders), "sigslot has_slots has an unwritable sender set");
    for (auto* node : nodes)
        _ZdlPv_nid_postfix(node);
    Write(senders, WebRtcSigslotSenderSet{SenderEndNode(senders), nullptr, 0}, "sigslot has_slots has an unwritable sender set");
}
