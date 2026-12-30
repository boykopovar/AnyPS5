#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/DomExports.hpp"
#include "prx/libSceNKWebKit/include/PositionQueryExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <source_location>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::ContainerNode;
using NKWebKit::WebCoreAbi::Node;
using NKWebKit::WebCoreAbi::Position;

using Query = Node* (APS5_VABI*)(const Position*);
constexpr Query Container = _ZNK7WebCore8Position13containerNodeEv;
constexpr Query Before = _ZNK7WebCore8Position25computeNodeBeforePositionEv;
constexpr Query After = _ZNK7WebCore8Position24computeNodeAfterPositionEv;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "Position query failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

void Invalid(Query query, const Position* position, std::source_location location = std::source_location::current()) {
    errno = EDOM;
    try {
        query(position);
    } catch (const std::invalid_argument&) {
        Require(errno == EDOM, location);
        return;
    }
    Require(false, location);
}

void Check(Position position, Node* container, Node* before, Node* after, std::source_location location = std::source_location::current()) {
    for (unsigned extra : {0u, 8u, 0xf0u, 0xf8u}) {
        const Position input{position.anchorNode, position.offset, static_cast<std::uint8_t>(position.flags | extra)};
        errno = ERANGE;
        Require(Container(&input) == container && Before(&input) == before && After(&input) == after, location);
        Require(errno == ERANGE, location);
    }
}

void ParsedPositions() {
    const auto document = NKWebKit::Html::ParseDocument(u"<body>text<!--note--><b>bold</b><br>", false);
    auto* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(body && body->firstChild && body->lastChild);
    Node* text = body->firstChild;
    Node* comment = text->next;
    Node* bold = body->lastChild->previous;
    Node* br = body->lastChild;
    Require(comment && bold && comment->next == bold);
    const auto bodyCount = body->refCountAndParentBit;
    const auto commentCount = comment->refCountAndParentBit;
    Check({body, 0, 0}, body, nullptr, text);
    Check({body, 1, 0}, body, text, comment);
    Check({body, 2, 0}, body, comment, bold);
    Check({body, 4, 0}, body, br, nullptr);
    Check({body, 5, 0}, body, nullptr, nullptr);
    Check({body, UINT32_MAX, 0}, body, nullptr, nullptr);
    Check({comment, 99, 1}, body, text, comment);
    Check({comment, 99, 2}, body, comment, bold);
    Check({text, 0, 1}, body, nullptr, text);
    Check({br, 0, 2}, body, br, nullptr);
    Check({body, 99, 3}, body, nullptr, text);
    Check({body, 99, 4}, body, br, nullptr);
    Check({text, 2, 0}, text, nullptr, nullptr);
    Check({br, 0, 0}, br, nullptr, nullptr);
    for (std::uint8_t tag = 0; tag < 8; ++tag) {
        Check({nullptr, 1, tag}, nullptr, nullptr, nullptr);
        if (tag > 4) Check({body, 1, tag}, nullptr, nullptr, nullptr);
    }
    const auto detached = _ZN7WebCore8Document22createDocumentFragmentEv(document.Get());
    Check({detached.Get(), 0, 1}, nullptr, nullptr, detached.Get());
    Check({detached.Get(), 0, 2}, nullptr, detached.Get(), nullptr);
    Check({detached.Get(), 0, 3}, detached.Get(), nullptr, nullptr);
    Check({detached.Get(), 0, 4}, detached.Get(), nullptr, nullptr);
    Require(body->refCountAndParentBit == bodyCount && comment->refCountAndParentBit == commentCount);
}

void UnalignedStorage() {
    Node first{};
    Node last{};
    first.next = &last;
    ContainerNode parent{};
    ContainerNode anchor{};
    anchor.nodeFlags = NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
    anchor.parentNode = &parent;
    anchor.firstChild = &first;
    anchor.lastChild = &last;
    alignas(ContainerNode) unsigned char nodeBytes[sizeof(ContainerNode) + 1];
    std::memcpy(nodeBytes + 1, &anchor, sizeof(anchor));
    auto* node = reinterpret_cast<Node*>(nodeBytes + 1);
    alignas(Position) unsigned char positionBytes[sizeof(Position) + 1];
    const Position input{node, 1, 0xf8};
    std::memcpy(positionBytes + 1, &input, sizeof(input));
    const auto* position = reinterpret_cast<const Position*>(positionBytes + 1);
    Require(Container(position) == node && Before(position) == &first && After(position) == &last);
    Check({node, 0, 1}, &parent, nullptr, node);
    Check({node, 0, 2}, &parent, node, nullptr);
    Check({node, 0, 3}, node, nullptr, &first);
    Check({node, 0, 4}, node, &last, nullptr);
}

void GuestMemory() {
    GuestPages pages;
    Node child{};
    auto* parent = new (pages.LastBytes(sizeof(ContainerNode) + sizeof(Position))) ContainerNode{};
    parent->nodeFlags = NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
    parent->firstChild = parent->lastChild = &child;
    child.parentNode = parent;
    const auto* readOnly = new (pages.LastBytes(sizeof(Position))) Position{parent, 1, 0xf8};
    pages.MakeReadOnly();
    Require(Container(readOnly) == parent && Before(readOnly) == &child && !After(readOnly));

    CutGuest<Position> cutPosition;
    for (auto query : {Container, Before, After}) {
        Invalid(query, nullptr);
        Invalid(query, cutPosition.Get());
    }
    CutGuest<Node> cutNode;
    Position inaccessible{cutNode.Get(), 0, 1};
    Invalid(Container, &inaccessible);
    Invalid(Before, &inaccessible);
    Require(After(&inaccessible) == cutNode.Get());
    inaccessible.flags = 2;
    Invalid(After, &inaccessible);
    Require(Before(&inaccessible) == cutNode.Get());

    ContainerNode broken{};
    broken.nodeFlags = NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
    broken.firstChild = cutNode.Get();
    Position offset{&broken, 1, 0};
    Invalid(After, &offset);
    Require(Before(&offset) == cutNode.Get());
    CutGuest<ContainerNode> cutContainer(broken);
    Position edge{cutContainer.Get(), 0, 4};
    Invalid(Before, &edge);
}

}

int main() {
    for (auto sdk : {0x06000000u, 0x08ffffffu, 0u}) {
        ProgramSdkVersion::Set(sdk);
        ParsedPositions();
    }
    UnalignedStorage();
    GuestMemory();
    const Position empty{};
    for (auto sdk : {0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(sdk);
        for (auto query : {Container, Before, After})
            Require(RefusesGuest([&] { query(&empty); }));
    }
    ProgramSdkVersion::Set(0x06000000u);
    return 0;
}
