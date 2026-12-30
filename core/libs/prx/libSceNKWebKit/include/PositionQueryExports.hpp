#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/NodeAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WebCoreAbi {

struct Position {
    Node* anchorNode;
    std::uint32_t offset;
    std::uint8_t flags;
};

static_assert(sizeof(Position) == 16);
static_assert(offsetof(Position, anchorNode) == 0);
static_assert(offsetof(Position, offset) == 8);
static_assert(offsetof(Position, flags) == 12);

}

extern "C" {

NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore8Position13containerNodeEv(const NKWebKit::WebCoreAbi::Position* self);
NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore8Position25computeNodeBeforePositionEv(const NKWebKit::WebCoreAbi::Position* self);
NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore8Position24computeNodeAfterPositionEv(const NKWebKit::WebCoreAbi::Position* self);

}
