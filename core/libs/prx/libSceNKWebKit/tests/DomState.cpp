#include "GuestObject.hpp"
#include "prx/libSceNKWebKit/include/DomStateExports.hpp"

using namespace NKWebKit::Tests;

namespace {

void CheckDocuments() {
    GuestObject<256> document;
    GuestObject<64> treeScope, node;
    treeScope.Put<void*>(8, document.Data());
    node.Put<void*>(40, treeScope.Data());
    document.Put<void*>(40, treeScope.Data());
    Require(_ZNK7WebCore4Node13ownerDocumentEv(node.Data()) == document.Data());
    Require(_ZNK7WebCore4Node13ownerDocumentEv(document.Data()) == nullptr);
    RequireInvalidArgument([] { _ZNK7WebCore4Node13ownerDocumentEv(nullptr); });

    GuestObject<256> window;
    window.Put<void*>(120, document.bytes.data() + 176);
    Require(_ZNK7WebCore9DOMWindow8documentEv(window.Data()) == document.Data());
    window.Put<void*>(120, nullptr);
    Require(_ZNK7WebCore9DOMWindow8documentEv(window.Data()) == nullptr);

    GuestObject<32> observer;
    auto before = observer;
    _ZN7WebCore26ContextDestructionObserver16contextDestroyedEv(observer.Data());
    Require(observer.Get<void*>(8) == nullptr && OnlyChanged(before, observer, 8, 8));
}

void CheckReferences() {
    GuestObject<64> element, map;
    element.Put<std::uint32_t>(24, 3);
    map.Put<void*>(8, element.Data());
    _ZN7WebCore12NamedNodeMap3refEv(map.Data());
    Require(element.Get<std::uint32_t>(24) == 5);

    GuestObject<48> declaration;
    declaration.Put<std::uint32_t>(28, 7);
    auto before = declaration;
    _ZN7WebCore27CSSComputedStyleDeclaration3refEv(declaration.Data());
    Require(declaration.Get<std::uint32_t>(28) == 8 && OnlyChanged(before, declaration, 28, 4));
}

void CheckValues() {
    GuestObject<32> result;
    Require(_ZN7WebCore7CSSRule10setCssTextERKN3WTF6StringE(result.Data(), nullptr, nullptr) == result.Data());
    for (std::size_t i = 0; i < 24; ++i) Require(result.bytes[i] == (i == 16 ? 1 : 0));
    Require(result.bytes[24] == Untouched);

    GuestObject<128> event;
    event.Put<std::int32_t>(96, 10 * 64 + 63);
    event.Put<std::int32_t>(100, -(2 * 64 + 1));
    Require(_ZNK7WebCore17MouseRelatedEvent1xEv(event.Data()) == 10);
    Require(_ZNK7WebCore17MouseRelatedEvent1yEv(event.Data()) == -2);

    GuestObject<128> port;
    port.Put<bool>(115, false);
    Require(_ZNK7WebCore11MessagePort18isLocallyReachableEv(port.Data()));
    port.Put<bool>(115, true);
    Require(!_ZNK7WebCore11MessagePort18isLocallyReachableEv(port.Data()));
}

void CheckResourceHandle() {
    GuestObject<16> handle, resource;
    handle.Put<void*>(0, resource.Data());
    Require(_ZNK7WebCore24CachedResourceHandleBase3getEv(handle.Data()) == resource.Data());
    Require(!_ZNK7WebCore24CachedResourceHandleBasentEv(handle.Data()));
    Require(_ZNK7WebCore24CachedResourceHandleBasecvMS0_PNS_14CachedResourceEEv(handle.Data()) == 0);
    handle.Put<void*>(0, nullptr);
    Require(_ZNK7WebCore24CachedResourceHandleBase3getEv(handle.Data()) == nullptr);
    Require(_ZNK7WebCore24CachedResourceHandleBasentEv(handle.Data()));
    Require(_ZNK7WebCore24CachedResourceHandleBasecvMS0_PNS_14CachedResourceEEv(handle.Data()) == -1);
}

void CheckItemIdentifier() {
    const auto valid = [](std::uint64_t process, std::uint64_t item) {
        GuestObject<16> identifier;
        identifier.Put(0, process);
        identifier.Put(8, item);
        return _ZNK7WebCore25BackForwardItemIdentifier7isValidEv(identifier.Data());
    };
    constexpr auto deleted = ~std::uint64_t{0};
    Require(!valid(0, 0));
    Require(valid(1, 0));
    Require(valid(0, 1));
    Require(valid(2, 3));
    Require(!valid(deleted, 0));
    Require(!valid(deleted, 3));
}

void CheckSimpleRange() {
    for (const auto construct : {_ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_, _ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_}) {
        GuestObject<64> node, range;
        GuestObject<16> start, end;
        node.Put<std::uint32_t>(24, 2);
        start.Put<void*>(0, node.Data());
        start.Put<std::uint32_t>(8, 4);
        end.Put<void*>(0, node.Data());
        end.Put<std::uint32_t>(8, 9);
        construct(range.Data(), start.Data(), end.Data());
        Require(node.Get<std::uint32_t>(24) == 6);
        Require(range.Get<void*>(0) == node.Data() && range.Get<std::uint32_t>(8) == 4);
        Require(range.Get<void*>(16) == node.Data() && range.Get<std::uint32_t>(24) == 9);
        Require(start.Get<void*>(0) == node.Data() && range.bytes[32] == Untouched);
    }
    for (const auto construct : {_ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_, _ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_}) {
        GuestObject<64> node, range;
        GuestObject<16> start, end;
        node.Put<std::uint32_t>(24, 6);
        start.Put<void*>(0, node.Data());
        start.Put<std::uint32_t>(8, 1);
        end.Put<void*>(0, node.Data());
        end.Put<std::uint32_t>(8, 2);
        construct(range.Data(), start.Data(), end.Data());
        Require(node.Get<std::uint32_t>(24) == 6);
        Require(range.Get<void*>(0) == node.Data() && range.Get<std::uint32_t>(8) == 1);
        Require(range.Get<void*>(16) == node.Data() && range.Get<std::uint32_t>(24) == 2);
        Require(start.Get<void*>(0) == nullptr && end.Get<void*>(0) == nullptr);
    }
}

}

int main() {
    CheckDocuments();
    CheckReferences();
    CheckValues();
    CheckResourceHandle();
    CheckItemIdentifier();
    CheckSimpleRange();
}
