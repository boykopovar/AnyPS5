#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/DomExports.hpp"
#include "prx/libSceNKWebKit/include/DomRangeExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <memory>
#include <new>
#include <source_location>
#include <stdexcept>

namespace {

using namespace NKWebKit;
using WebCoreAbi::Node;
using WebCoreAbi::OptionalBoundaryPoint;
using WebCoreAbi::SimpleRange;

constexpr OptionalBoundaryPoint (APS5_VABI* Before)(Node*) = _ZN7WebCore27makeBoundaryPointBeforeNodeERNS_4NodeE;
constexpr OptionalBoundaryPoint (APS5_VABI* After)(Node*) = _ZN7WebCore26makeBoundaryPointAfterNodeERNS_4NodeE;
constexpr SimpleRange (APS5_VABI* Contents)(Node*) = _ZN7WebCore30makeRangeSelectingNodeContentsERNS_4NodeE;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "DOM range check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template<typename Error, typename Function>
void RequireThrows(Function function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const Error&) {
        return;
    }
    Require(false, location);
}

void CheckContents(Node* node, unsigned length) {
    const auto count = node->refCountAndParentBit;
    {
        const auto range = Contents(node);
        Require(range.start.container.Get() == node && range.start.offset == 0);
        Require(range.end.container.Get() == node && range.end.offset == length);
        Require(node->refCountAndParentBit == count + 4);
    }
    Require(node->refCountAndParentBit == count);
}

void CheckSelection(Node* node, Node* parent, unsigned index) {
    const auto count = parent->refCountAndParentBit;
    const auto childCount = node->refCountAndParentBit;
    {
        const auto before = Before(node);
        Require(before.hasValue && before.value.container.Get() == parent && before.value.offset == index);
        Require(parent->refCountAndParentBit == count + 2);
        const auto after = After(node);
        Require(after.hasValue && after.value.container.Get() == parent && after.value.offset == index + 1);
        Require(parent->refCountAndParentBit == count + 4);
        alignas(SimpleRange) std::byte storage[sizeof(SimpleRange)];
        auto* range = reinterpret_cast<SimpleRange*>(storage);
        _ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_(range, &before.value, &after.value);
        range = std::launder(range);
        Require(range->start.container.Get() == parent && range->start.offset == index);
        Require(range->end.container.Get() == parent && range->end.offset == index + 1);
        Require(parent->refCountAndParentBit == count + 8);
        std::destroy_at(range);
        Require(parent->refCountAndParentBit == count + 4);
        Require(node->refCountAndParentBit == childCount);
    }
    Require(parent->refCountAndParentBit == count);
}

void CheckRoot(Node* node) {
    const auto count = node->refCountAndParentBit;
    Require(!Before(node).hasValue && !After(node).hasValue);
    Require(node->refCountAndParentBit == count);
}

void CheckTree() {
    const auto document = Html::ParseDocument(u"<!DOCTYPE html><body>A\U0001F642<!--note--><br><p><b>x</b></p>", false);
    auto* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    auto* doctype = _ZNK7WebCore8Document7doctypeEv(document.Get());
    Require(body && doctype);
    CheckRoot(document.Get());
    CheckContents(document.Get(), 2);
    CheckContents(doctype, 0);
    CheckContents(body, 4);
    unsigned index = 0;
    for (auto* child = body->firstChild; child; child = child->next)
        CheckSelection(child, body, index++);
    Require(index == 4);
    CheckContents(body->firstChild, 3);
    CheckContents(body->firstChild->next, 4);
    CheckContents(body->lastChild->previous, 0);
    CheckContents(body->lastChild, 1);
    const auto fragment = _ZN7WebCore8Document22createDocumentFragmentEv(document.Get());
    CheckRoot(fragment.Get());
    CheckContents(fragment.Get(), 0);
    const auto text = Dom::CreateTextNode(*document, WtfAbi::MakeString(u"abc"));
    CheckRoot(text.Get());
    CheckContents(text.Get(), 3);
    Dom::ParserAppendChild(*fragment, *text);
    CheckSelection(text.Get(), fragment.Get(), 0);
    CheckContents(fragment.Get(), 1);
}

void CheckSiblingCycles() {
    const auto document = Html::ParseDocument(u"<body><br><br><br><br>", false);
    auto* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(body && body->firstChild && body->lastChild);
    auto* first = body->firstChild;
    auto* last = body->lastChild;
    const auto count = body->refCountAndParentBit;

    first->previous = first->next;
    RequireThrows<std::invalid_argument>([&] { Before(last); });
    RequireThrows<std::invalid_argument>([&] { After(last); });
    first->previous = nullptr;
    Require(body->refCountAndParentBit == count);

    last->next = last;
    RequireThrows<std::invalid_argument>([&] { Contents(body); });
    last->next = nullptr;
    Require(body->refCountAndParentBit == count);
    CheckSelection(last, body, 3);
    CheckContents(body, 4);
}

struct CountWrites {
    static inline std::uint32_t* target;
    static inline unsigned hits;
    const std::uint32_t original;

    explicit CountWrites(Node& node) : original(node.refCountAndParentBit) {
        target = &node.refCountAndParentBit;
        hits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t address, std::size_t size) {
            if (address == reinterpret_cast<std::uintptr_t>(target) && size == sizeof(*target)) ++hits;
        });
    }

    ~CountWrites() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        *target = original;
        target = nullptr;
    }
};

void CheckPairedRetains() {
    const auto document = Html::ParseDocument(u"<body><br>", false);
    auto* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(body && body->firstChild);
    const CountWrites watch(*body);
    auto& count = body->refCountAndParentBit;
    constexpr auto limit = std::numeric_limits<std::uint32_t>::max();
    count = limit - 4;
    CheckContents(body, 1);
    Require(count == limit - 4 && CountWrites::hits == 1);
    for (auto initial : {limit - 3, limit - 2}) {
        count = initial;
        CountWrites::hits = 0;
        RequireThrows<std::invalid_argument>([&] { Contents(body); });
        Require(count == initial && CountWrites::hits == 1);
    }
    {
        const auto point = Before(body->firstChild);
        Require(point.hasValue && count == limit && CountWrites::hits == 2);
    }
    Require(count == limit - 2);
}

void CheckLifetime() {
    const auto range = [] {
        const auto document = Html::ParseDocument(u"<body><p>x</p>", false);
        return Contents(_ZNK7WebCore8Document4bodyEv(document.Get()));
    }();
    auto* body = range.start.container.Get();
    Require(body && body == range.end.container.Get());
    Require(range.start.offset == 0 && range.end.offset == 1);
    Require(!body->parentNode && body->refCountAndParentBit == 4);
    CheckContents(body, 1);
}

void CheckInvalidInput() {
    alignas(Node) std::byte bytes[sizeof(Node) + 1]{};
    RequireThrows<std::invalid_argument>([&] { Before(reinterpret_cast<Node*>(bytes + 1)); });
    CutGuest<Node> truncated;
    RequireThrows<std::invalid_argument>([] { Before(nullptr); });
    RequireThrows<std::invalid_argument>([&] { After(truncated.Get()); });
    RequireThrows<std::invalid_argument>([&] { Contents(truncated.Get()); });
    GuestPages pages;
    auto* readOnly = new (pages.LastBytes(sizeof(Node))) Node{};
    readOnly->refCountAndParentBit = 2;
    pages.MakeReadOnly();
    CheckRoot(readOnly);
    RequireThrows<std::invalid_argument>([&] { Contents(readOnly); });
    Require(readOnly->refCountAndParentBit == 2);
}

}

int main() {
    for (auto sdk : {0x06000000u, 0x08ffffffu, 0u}) {
        ProgramSdkVersion::Set(sdk);
        CheckTree();
    }
    CheckSiblingCycles();
    CheckPairedRetains();
    CheckLifetime();
    CheckInvalidInput();
    for (auto sdk : {0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(sdk);
        RequireThrows<std::runtime_error>([] { Before(nullptr); });
        RequireThrows<std::runtime_error>([] { After(nullptr); });
        RequireThrows<std::runtime_error>([] { Contents(nullptr); });
    }
    ProgramSdkVersion::Set(0x06000000u);
    return 0;
}
