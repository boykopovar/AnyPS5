#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/DomExports.hpp"
#include "prx/libSceNKWebKit/include/DomRangeExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <new>
#include <source_location>
#include <stdexcept>

namespace {

using namespace NKWebKit;
using WebCoreAbi::BoundaryPoint;
using WebCoreAbi::SimpleRange;

using Copy = void (APS5_VABI*)(SimpleRange*, const BoundaryPoint*, const BoundaryPoint*);
using Move = void (APS5_VABI*)(SimpleRange*, BoundaryPoint*, BoundaryPoint*);
constexpr Copy Copies[]{
    _ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_,
    _ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_,
};
constexpr Move Moves[]{
    _ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_,
    _ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_,
};
constexpr auto Before = _ZN7WebCore27makeBoundaryPointBeforeNodeERNS_4NodeE;
constexpr auto After = _ZN7WebCore26makeBoundaryPointAfterNodeERNS_4NodeE;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "SimpleRange check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template<typename Function>
void Invalid(Function operation, std::source_location location = std::source_location::current()) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

void CheckConstructors() {
    const auto document = Html::ParseDocument(u"<body>x<p>y<!--z--></p>", false);
    auto* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(body && body->lastChild);
    auto* paragraph = Dom::As<Dom::Element>(body->lastChild);
    Require(paragraph && paragraph->lastChild);
    const auto bodyCount = body->refCountAndParentBit;
    const auto paragraphCount = paragraph->refCountAndParentBit;
    alignas(SimpleRange) std::byte storage[sizeof(SimpleRange)];
    auto* result = reinterpret_cast<SimpleRange*>(storage);

    for (auto copy : Copies) {
        const auto first = Before(paragraph);
        const auto last = After(paragraph->lastChild);
        Require(first.hasValue && last.hasValue);
        copy(result, &first.value, &last.value);
        result = std::launder(result);
        Require(result->start.container.Get() == body && result->start.offset == 1);
        Require(result->end.container.Get() == paragraph && result->end.offset == 2);
        Require(first.value.container.Get() == body && last.value.container.Get() == paragraph);
        Require(body->refCountAndParentBit == bodyCount + 4 && paragraph->refCountAndParentBit == paragraphCount + 4);
        std::destroy_at(result);
        Require(body->refCountAndParentBit == bodyCount + 2 && paragraph->refCountAndParentBit == paragraphCount + 2);

        copy(result, &first.value, &first.value);
        result = std::launder(result);
        Require(result->start.container.Get() == body && result->end.container.Get() == body);
        Require(result->start.offset == 1 && result->end.offset == 1);
        Require(body->refCountAndParentBit == bodyCount + 6);
        std::destroy_at(result);
        Require(body->refCountAndParentBit == bodyCount + 2);
    }
    Require(body->refCountAndParentBit == bodyCount && paragraph->refCountAndParentBit == paragraphCount);

    for (auto move : Moves) {
        auto first = Before(paragraph);
        auto last = After(paragraph);
        Require(first.hasValue && last.hasValue);
        move(result, &first.value, &last.value);
        result = std::launder(result);
        Require(!first.value.container && !last.value.container);
        Require(first.value.offset == 1 && last.value.offset == 2);
        Require(result->start.container.Get() == body && result->end.container.Get() == body);
        Require(result->start.offset == 1 && result->end.offset == 2);
        Require(body->refCountAndParentBit == bodyCount + 4);
        std::destroy_at(result);
        Require(body->refCountAndParentBit == bodyCount);
    }
}

void CheckBoundaryOwners() {
    using WebCoreAbi::Node;
    Node node{};
    node.refCountAndParentBit = 2;
    BoundaryPoint first{Dom::Ref<Node>(&node), 3};
    BoundaryPoint last{Dom::Ref<Node>(&node), 4};
    BoundaryPoint empty{};
    alignas(SimpleRange) std::byte storage[sizeof(SimpleRange)]{};
    auto* result = reinterpret_cast<SimpleRange*>(storage);
    CutGuest<Node> shortNode;
    alignas(Node) std::byte bytes[sizeof(Node) + 1]{};
    const auto reject = [&](auto construct) {
        Invalid([&] { construct(result, nullptr, &last); });
        Invalid([&] { construct(result, &first, &empty); });
        for (auto* bad : {shortNode.Get(), reinterpret_cast<Node*>(bytes + 1), reinterpret_cast<Node*>(&first)}) {
            BoundaryPoint malformed{Dom::Ref<Node>::Adopt(bad), 0};
            Invalid([&] { construct(result, &first, &malformed); });
            Require(malformed.container.Leak() == bad);
        }
        for (unsigned count : {0u, 1u, 2u, 3u}) {
            node.refCountAndParentBit = count;
            Invalid([&] { construct(result, &first, &last); });
            Require(node.refCountAndParentBit == count);
        }
        node.refCountAndParentBit = 6;
        Require(first.container.Get() == &node && last.container.Get() == &node);
        Require(first.offset == 3 && last.offset == 4);
        for (auto byte : storage) Require(byte == std::byte{});
    };
    for (auto copy : Copies) {
        reject(copy);
        node.refCountAndParentBit = std::numeric_limits<unsigned>::max() - 3;
        Invalid([&] { copy(result, &first, &first); });
        Require(node.refCountAndParentBit == std::numeric_limits<unsigned>::max() - 3);
        node.refCountAndParentBit = 6;
    }
    for (auto move : Moves) reject(move);
}

void CheckErrors() {
    const auto document = Html::ParseDocument(u"<body><p></p>", false);
    auto* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(body && body->firstChild);
    auto first = Before(body->firstChild);
    auto last = After(body->firstChild);
    GuestPages pages;
    auto* readOnly = new (pages.LastBytes(sizeof(BoundaryPoint))) BoundaryPoint(last.value);
    pages.MakeReadOnly();
    SimpleRange live{first.value, last.value};
    alignas(SimpleRange) std::byte bytes[sizeof(SimpleRange) + 1]{};
    std::memcpy(bytes + 1, &body, sizeof(body));
    auto* badOutput = reinterpret_cast<SimpleRange*>(bytes + 1);
    auto* badPoint = reinterpret_cast<BoundaryPoint*>(bytes + 1);
    const auto count = body->refCountAndParentBit;
    CutGuest<SimpleRange> cut;
    CutGuest<BoundaryPoint> shortPoint;
    alignas(SimpleRange) std::byte storage[sizeof(SimpleRange)];
    auto* result = reinterpret_cast<SimpleRange*>(storage);
    for (auto copy : Copies) {
        Invalid([&] { copy(badOutput, &first.value, &last.value); });
        Invalid([&] { copy(result, badPoint, &last.value); });
        Invalid([&] { copy(&live, &first.value, &live.end); });
        Invalid([&] { copy(nullptr, &first.value, &last.value); });
        Invalid([&] { copy(cut.Get(), &first.value, &last.value); });
        Invalid([&] { copy(result, &first.value, shortPoint.Get()); });
        copy(result, &first.value, readOnly);
        result = std::launder(result);
        Require(result->end.container.Get() == body && result->end.offset == 1);
        std::destroy_at(result);
    }
    for (auto move : Moves) {
        Invalid([&] { move(badOutput, &first.value, &last.value); });
        Invalid([&] { move(result, &first.value, badPoint); });
        Invalid([&] { move(&live, &live.start, &last.value); });
        Require(live.start.container.Get() == body && live.end.container.Get() == body);
        Invalid([&] { move(cut.Get(), &first.value, &last.value); });
        Invalid([&] { move(result, &first.value, &first.value); });
        Invalid([&] { move(result, &first.value, readOnly); });
        Require(first.value.container.Get() == body && last.value.container.Get() == body);
        Require(readOnly->container.Get() == body && body->refCountAndParentBit == count);
    }
    Require(cut.IsUntouched());
    std::destroy_at(readOnly);
    for (auto sdk : {0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(sdk);
        for (auto copy : Copies)
            Require(RefusesGuest([&] { copy(result, &first.value, &last.value); }));
        for (auto move : Moves)
            Require(RefusesGuest([&] { move(result, &first.value, &last.value); }));
    }
    ProgramSdkVersion::Set(0x06000000u);
    Require(first.value.container.Get() == body && last.value.container.Get() == body);
}

}

int main() {
    ProgramSdkVersion::Set(0x06000000u);
    CheckConstructors();
    CheckBoundaryOwners();
    CheckErrors();
    return 0;
}
