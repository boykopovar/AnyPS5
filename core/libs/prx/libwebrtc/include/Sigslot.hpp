#pragma once

#include <cstddef>
#include <cstdint>

struct WebRtcSigslotListLinks {
    WebRtcSigslotListLinks* previous;
    WebRtcSigslotListLinks* next;
};

struct WebRtcSigslotConnection {
    void* emit;
    void* destination;
    unsigned char method[16];
};

struct WebRtcSigslotConnectionNode {
    WebRtcSigslotListLinks links;
    WebRtcSigslotConnection connection;
};

struct WebRtcSigslotSignal {
    void* slotDisconnect;
    void* slotDuplicate;
    WebRtcSigslotListLinks connectedSlots;
    std::uint64_t connectedSlotCount;
    WebRtcSigslotListLinks* currentIterator;
    bool eraseCurrentIterator;
};

struct WebRtcSigslotSenderNode {
    WebRtcSigslotSenderNode* left;
    WebRtcSigslotSenderNode* right;
    WebRtcSigslotSenderNode* parent;
    bool isBlack;
    void* sender;
};

struct WebRtcSigslotSenderSet {
    WebRtcSigslotSenderNode* beginNode;
    WebRtcSigslotSenderNode* root;
    std::uint64_t size;
};

struct WebRtcSigslotHasSlots {
    const void* vtable;
    void* signalConnect;
    void* signalDisconnect;
    void* disconnectAll;
    WebRtcSigslotSenderSet senders;
};

static_assert(sizeof(WebRtcSigslotListLinks) == 16);
static_assert(sizeof(WebRtcSigslotConnection) == 32);
static_assert(offsetof(WebRtcSigslotConnection, destination) == 8);
static_assert(sizeof(WebRtcSigslotConnectionNode) == 48);
static_assert(offsetof(WebRtcSigslotConnectionNode, connection) == 16);
static_assert(sizeof(WebRtcSigslotSignal) == 56);
static_assert(offsetof(WebRtcSigslotSignal, slotDuplicate) == 8);
static_assert(offsetof(WebRtcSigslotSignal, connectedSlots) == 16);
static_assert(offsetof(WebRtcSigslotSignal, connectedSlotCount) == 32);
static_assert(offsetof(WebRtcSigslotSignal, currentIterator) == 40);
static_assert(offsetof(WebRtcSigslotSignal, eraseCurrentIterator) == 48);
static_assert(sizeof(WebRtcSigslotSenderNode) == 40);
static_assert(offsetof(WebRtcSigslotSenderNode, isBlack) == 24);
static_assert(offsetof(WebRtcSigslotSenderNode, sender) == 32);
static_assert(sizeof(WebRtcSigslotSenderSet) == 24);
static_assert(offsetof(WebRtcSigslotSenderSet, root) == 8);
static_assert(sizeof(WebRtcSigslotHasSlots) == 56);
static_assert(offsetof(WebRtcSigslotHasSlots, signalDisconnect) == 16);
static_assert(offsetof(WebRtcSigslotHasSlots, disconnectAll) == 24);
static_assert(offsetof(WebRtcSigslotHasSlots, senders) == 32);

WebRtcSigslotSignal WebRtcSigslotEmptySignal(WebRtcSigslotSignal* signal);
void WebRtcSigslotCheckSignal(WebRtcSigslotSignal* signal);
void WebRtcSigslotCheckHasSlots(WebRtcSigslotHasSlots* slots);
void WebRtcSigslotDestroySignal(WebRtcSigslotSignal* signal);
void WebRtcSigslotDestroyHasSlots(WebRtcSigslotHasSlots* slots);
