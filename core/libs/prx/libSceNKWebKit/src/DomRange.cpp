/*
 * Copyright (C) 2020 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/BoundaryPoint.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/SimpleRange.cpp

#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/DomRangeExports.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"

#include <bit>
#include <cerrno>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using namespace NKWebKit::WebCoreAbi;
namespace Dom = NKWebKit::Dom;

template<typename T>
T& CheckedInput(T* pointer, const char* function) {
    if (reinterpret_cast<std::uintptr_t>(pointer) % alignof(T)) {
        Dom::RequireWebKit613(function);
        throw std::invalid_argument(std::string(function) + ": misaligned range input");
    }
    return Dom::Checked(pointer, function);
}

unsigned CountNodes(const Node* first, Node* Node::* link, const char* function) {
    unsigned count = 0;
    const Node* checkpoint = first;
    for (const Node* current = first; current;) {
        if (count == std::numeric_limits<unsigned>::max())
            throw std::invalid_argument(std::string(function) + ": too many siblings");
        ++count;
        if (std::has_single_bit(count)) checkpoint = current;
        current = CheckedInput(current, function).*link;
        if (current == checkpoint)
            throw std::invalid_argument(std::string(function) + ": cyclic sibling list");
    }
    return count;
}

unsigned ContentLength(Node& node, const char* function) {
    if (auto* data = Dom::As<CharacterData>(&node)) {
        auto* text = CheckedInput(data, function).data;
        return text ? CheckedInput(text, function).length : 0;
    }
    if (auto* container = Dom::As<ContainerNode>(&node))
        return CountNodes(CheckedInput(container, function).firstChild, &Node::next, function);
    return 0;
}

class RangeWrite {
public:
    template<typename T>
    RangeWrite(T* destination, const char* function) : guard(destination, sizeof(T)) {
        const int savedErrno = errno;
        const bool writable = guard.Open() && GuestWritable_nid_no_patch(destination, sizeof(T));
        errno = savedErrno;
        if (!writable)
            throw std::invalid_argument(std::string(function) + ": unwritable range storage");
    }

private:
    GuestArena::HostWrite guard;
};

OptionalBoundaryPoint PointAtNode(Node* pointer, unsigned adjustment, const char* function) {
    const Node& node = CheckedInput(pointer, function);
    if (!node.parentNode) return {};
    Node& parent = CheckedInput(node.parentNode, function);
    const unsigned index = CountNodes(node.previous, &Node::previous, function);
    if (index > std::numeric_limits<unsigned>::max() - adjustment)
        throw std::invalid_argument(std::string(function) + ": boundary offset overflow");
    auto& count = parent.refCountAndParentBit;
    const RangeWrite write(&count, function);
    if (!count || count > std::numeric_limits<unsigned>::max() - NodeRefCountIncrement)
        throw std::invalid_argument(std::string(function) + ": invalid node reference count");
    return {{Dom::Ref<Node>(&parent), index + adjustment}, true};
}

SimpleRange ContentsOf(Node& container, const char* function) {
    const unsigned length = ContentLength(container, function);
    auto& count = container.refCountAndParentBit;
    const RangeWrite write(&count, function);
    if (!count || count > std::numeric_limits<unsigned>::max() - 2 * NodeRefCountIncrement)
        throw std::invalid_argument(std::string(function) + ": invalid node reference count");
    return {{Dom::Ref<Node>(&container), 0}, {Dom::Ref<Node>(&container), length}};
}

template<typename A, typename B>
bool Overlap(const A* first, const B* second) {
    const auto a = reinterpret_cast<std::uintptr_t>(first);
    const auto b = reinterpret_cast<std::uintptr_t>(second);
    return a <= b ? b - a < sizeof(A) : a - b < sizeof(B);
}

void CheckRangeStorage(SimpleRange* self, const BoundaryPoint* start, const BoundaryPoint* end, const char* function) {
    Dom::RequireWebKit613(function);
    if (!self || reinterpret_cast<std::uintptr_t>(self) % alignof(SimpleRange))
        throw std::invalid_argument(std::string(function) + ": invalid range storage");
    if (Overlap(self, start) || Overlap(self, end) || (start != end && Overlap(start, end)))
        throw std::invalid_argument(std::string(function) + ": overlapping range storage");
    if (!CheckedInput(start, function).container || !CheckedInput(end, function).container)
        throw std::invalid_argument(std::string(function) + ": empty boundary point");
    const auto* first = start->container.Get();
    const auto* last = end->container.Get();
    if (Overlap(self, first) || Overlap(self, last) || (first != last && Overlap(first, last)))
        throw std::invalid_argument(std::string(function) + ": overlapping range containers");
    for (const auto* node : {first, last}) {
        if (Overlap(start, node) || Overlap(end, node))
            throw std::invalid_argument(std::string(function) + ": boundary point overlaps container");
        const unsigned required = first == last && start != end ? 2 * NodeRefCountIncrement : NodeRefCountIncrement;
        if (CheckedInput(node, function).refCountAndParentBit < required)
            throw std::invalid_argument(std::string(function) + ": missing boundary point reference");
    }
}

void CopyRange(SimpleRange* self, const BoundaryPoint* start, const BoundaryPoint* end, const char* function) {
    CheckRangeStorage(self, start, end, function);
    auto& first = start->container.Get()->refCountAndParentBit;
    auto& last = end->container.Get()->refCountAndParentBit;
    const unsigned limit = std::numeric_limits<unsigned>::max() - NodeRefCountIncrement;
    if (first > limit || last > limit || (&first == &last && first > limit - NodeRefCountIncrement))
        throw std::invalid_argument(std::string(function) + ": invalid node reference count");
    const RangeWrite output(self, function);
    const RangeWrite firstCount(&first, function);
    std::optional<RangeWrite> lastCount;
    if (&first != &last) lastCount.emplace(&last, function);
    new (self) SimpleRange{*start, *end};
}

void MoveRange(SimpleRange* self, BoundaryPoint* start, BoundaryPoint* end, const char* function) {
    CheckRangeStorage(self, start, end, function);
    if (start == end) throw std::invalid_argument(std::string(function) + ": repeated move source");
    const RangeWrite output(self, function);
    const RangeWrite firstSource(&start->container, function);
    const RangeWrite lastSource(&end->container, function);
    new (self) SimpleRange{std::move(*start), std::move(*end)};
}

}

extern "C" {

void APS5_VABI _ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_(SimpleRange* self, const BoundaryPoint* start, const BoundaryPoint* end) {
    CopyRange(self, start, end, __func__);
}

void APS5_VABI _ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_(SimpleRange* self, BoundaryPoint* start, BoundaryPoint* end) {
    MoveRange(self, start, end, __func__);
}

void APS5_VABI _ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_(SimpleRange* self, const BoundaryPoint* start, const BoundaryPoint* end) {
    CopyRange(self, start, end, __func__);
}

void APS5_VABI _ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_(SimpleRange* self, BoundaryPoint* start, BoundaryPoint* end) {
    MoveRange(self, start, end, __func__);
}

OptionalBoundaryPoint APS5_VABI _ZN7WebCore27makeBoundaryPointBeforeNodeERNS_4NodeE(Node* node) {
    return PointAtNode(node, 0, __func__);
}

OptionalBoundaryPoint APS5_VABI _ZN7WebCore26makeBoundaryPointAfterNodeERNS_4NodeE(Node* node) {
    return PointAtNode(node, 1, __func__);
}

SimpleRange APS5_VABI _ZN7WebCore30makeRangeSelectingNodeContentsERNS_4NodeE(Node* node) {
    return ContentsOf(CheckedInput(node, __func__), __func__);
}

}
