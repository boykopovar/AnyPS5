#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace NKWebKit::Dom {

struct TreePoint {
    Ref<Node> container;
    std::uint32_t offset{};
};

struct TreeSpan {
    TreePoint start;
    TreePoint end;
};

static_assert(sizeof(TreePoint) == 16);
static_assert(offsetof(TreePoint, offset) == 8);
static_assert(sizeof(TreeSpan) == 32);
static_assert(offsetof(TreeSpan, end) == 16);
static_assert(sizeof(std::optional<TreeSpan>) == 40);

std::uint32_t NodeIndexOf(const Node& node);
std::uint32_t ContentLengthOf(const Node& node);
Node* ChildAt(const Node& node, std::uint32_t index);
bool IsInside(const Node& node, const Node& container);
bool IsInSameTree(const Node& first, const Node& second);

std::partial_ordering TreeOrder(const TreePoint& first, const TreePoint& second);
std::partial_ordering TreeOrder(const TreePoint& point, const TreeSpan& span);
bool Contains(const TreeSpan& span, const TreePoint& point);
bool Intersects(const TreeSpan& span, const Node& node);

std::optional<TreeSpan> SpanSelecting(const Node& node);
String TextIn(const TreeSpan& span);

}
