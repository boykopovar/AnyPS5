#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/TreeRange.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::WebCoreAbi {

struct LiveRangeVtable {
    void (APS5_VABI* completeDestructor)(LiveRange* self);
    void (APS5_VABI* deletingDestructor)(LiveRange* self);
    Node* (APS5_VABI* startContainer)(const LiveRange* self);
    std::uint32_t (APS5_VABI* startOffset)(const LiveRange* self);
    Node* (APS5_VABI* endContainer)(const LiveRange* self);
    std::uint32_t (APS5_VABI* endOffset)(const LiveRange* self);
    bool (APS5_VABI* collapsed)(const LiveRange* self);
    bool (APS5_VABI* isLiveRange)(const LiveRange* self);
};

struct LiveRangePoint {
    Dom::TreePoint point;
    Dom::Ref<Node> childBefore;
};

struct LiveRange {
    const LiveRangeVtable* vtable{};
    std::uint32_t refCount{1};
    Dom::Ref<Document> ownerDocument;
    LiveRangePoint start;
    LiveRangePoint end;
    unsigned char isAssociatedWithSelection{};
};

static_assert(sizeof(LiveRangeVtable) == 64);
static_assert(sizeof(LiveRangePoint) == 24);
static_assert(offsetof(LiveRangePoint, childBefore) == 16);
static_assert(sizeof(LiveRange) == 80);
static_assert(offsetof(LiveRange, refCount) == 8);
static_assert(offsetof(LiveRange, ownerDocument) == 16);
static_assert(offsetof(LiveRange, start) == 24);
static_assert(offsetof(LiveRange, end) == 48);
static_assert(offsetof(LiveRange, isAssociatedWithSelection) == 72);

}

namespace NKWebKit::Dom {

using WebCoreAbi::LiveRange;

enum class RangeError : std::int32_t {
    None = -1,
    IndexSize = 0,
    WrongDocument = 2,
    NotFound = 5,
    InvalidNodeType = 20
};

class LiveRangeRef {
public:
    explicit LiveRangeRef(LiveRange& adopted) : range(&adopted) {}
    LiveRangeRef(LiveRangeRef&& other) noexcept : range(std::exchange(other.range, nullptr)) {}
    LiveRangeRef(const LiveRangeRef&) = delete;
    LiveRangeRef& operator=(const LiveRangeRef&) = delete;
    ~LiveRangeRef();

    LiveRange* Get() const { return range; }
    LiveRange& operator*() const { return *range; }
    LiveRange* operator->() const { return range; }

private:
    LiveRange* range;
};

static_assert(sizeof(LiveRangeRef) == 8);

LiveRangeRef CreateLiveRange(Document& document);
LiveRangeRef CreateLiveRange(Document& document, const TreeSpan& span);
void DestroyLiveRange(LiveRange& range);

TreeSpan SpanOf(const LiveRange& range);
RangeError CheckPoint(const Node& container, std::uint32_t offset);
RangeError SetStart(LiveRange& range, const TreePoint& point);
RangeError SetEnd(LiveRange& range, const TreePoint& point);
RangeError SelectNode(LiveRange& range, const Node& node);
RangeError SelectNodeContents(LiveRange& range, Node& node);
void Collapse(LiveRange& range, bool toStart);

void UpdateRangesBeforeRemoving(const Document& document, const Node& node);
void UpdateRangesBeforeRemovingChildren(const Document& document, ContainerNode& container);
void MoveRangesOfDetachedTree(Document& oldDocument, Document& newDocument, const Node& root);

}
