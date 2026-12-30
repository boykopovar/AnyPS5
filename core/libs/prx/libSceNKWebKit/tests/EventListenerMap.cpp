#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

namespace {

using NKWebKit::WtfAbi::AtomString;
using NKWebKit::WtfAbi::StringImpl;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "EventListenerMap lookup failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

struct VectorHeader {
    const void* buffer;
    unsigned capacity;
    unsigned size;
};

struct ListenerVector {
    VectorHeader header;
    void* inlineListener;
};

struct IndirectEntry {
    StringImpl* type;
    ListenerVector* listeners;
};

struct InlineEntry {
    StringImpl* type;
    ListenerVector listeners;
};

static_assert(sizeof(VectorHeader) == 16);
static_assert(sizeof(IndirectEntry) == 16);
static_assert(sizeof(InlineEntry) == 32);

void* Find(const void* map, const AtomString* type) {
    return _ZNK7WebCore16EventListenerMap4findERKN3WTF10AtomStringE(map, type);
}

void CheckLookup() {
    const AtomString click{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("click", 5)};
    const AtomString alias{_ZN3WTF14AtomStringImpl3addEPKDsj(u"click", 5)};
    const AtomString distinct{_ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("click"), 5)};
    const AtomString focus{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("focus", 5)};
    const AtomString missing{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("blur", 4)};
    const AtomString nullType{};
    Require(click.string.impl && click.string.impl == alias.string.impl);
    Require(distinct.string.impl && distinct.string.impl != click.string.impl);

    std::array<IndirectEntry, 4> entries{};
    std::array<ListenerVector, 4> vectors{};
    const std::array<StringImpl*, 4> keys{focus.string.impl, nullptr, click.string.impl, click.string.impl};
    for (unsigned i = 0; i < entries.size(); ++i) {
        entries[i] = {keys[i], &vectors[i]};
        vectors[i].header = {&vectors[i].inlineListener, 1, 0};
    }
    const VectorHeader map{entries.data(), 4, 4};
    const auto before = entries;
    const auto payloads = vectors;
    const auto refs = click.string.impl->refCount;
    const auto calls = NotImplementedCalls_nid_no_patch();
    Require(Find(&map, &focus) == &vectors[0]);
    Require(Find(&map, &nullType) == &vectors[1]);
    Require(Find(&map, &alias) == &vectors[2]);
    Require(Find(&map, &missing) == nullptr);
    Require(Find(&map, &distinct) == nullptr);
    Require(Find(&map, &click) == &vectors[2]);
    Require(NotImplementedCalls_nid_no_patch() == calls);
    Require(click.string.impl->refCount == refs);
    Require(map.buffer == entries.data() && map.capacity == 4 && map.size == 4);
    Require(!std::memcmp(before.data(), entries.data(), sizeof(entries)));
    Require(!std::memcmp(payloads.data(), vectors.data(), sizeof(vectors)));

    const VectorHeader partial{entries.data(), 4, 2};
    Require(!Find(&partial, &click));
}

void CheckGuestReads() {
    GuestPages pages;
    auto* const guard = pages.LastBytes(0);
    const auto* unreadableType = reinterpret_cast<const AtomString*>(guard);
    const AtomString click{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("click", 5)};
    const AtomString focus{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("focus", 5)};
    const VectorHeader empty{nullptr, 0, 0};
    Require(!Find(&empty, unreadableType));

    auto* const key = pages.LastBytes(sizeof(StringImpl*));
    std::memcpy(key, &click.string.impl, sizeof(StringImpl*));
    pages.MakeReadOnly();
    const VectorHeader one{key, 1, 1};
    Require(!Find(&one, &focus));
    Require(RefusesGuest([&] { Find(&one, unreadableType); }));
    Require(RefusesGuest([&] { Find(&one, &click); }));

    const IndirectEntry borrowed{click.string.impl, reinterpret_cast<ListenerVector*>(guard)};
    const VectorHeader borrowedMap{&borrowed, 1, 1};
    Require(Find(&borrowedMap, &click) == guard);

    CutGuest<VectorHeader> cut;
    Require(RefusesGuest([&] { Find(cut.Get(), &click); }));
    Require(cut.IsUntouched());
    for (const VectorHeader invalid : {VectorHeader{nullptr, 1, 1}, VectorHeader{key, 1, 2}, VectorHeader{guard, 1, 1}})
        Require(RefusesGuest([&] { Find(&invalid, &click); }));
}

void CheckUnsupportedLayout() {
    const AtomString click{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("click", 5)};
    InlineEntry inPlace{click.string.impl, {}};
    inPlace.listeners.header = {&inPlace.listeners.inlineListener, 1, 0};
    const IndirectEntry indirect{click.string.impl, &inPlace.listeners};
    const VectorHeader modern{&inPlace, 1, 1};
    const VectorHeader legacy{&indirect, 1, 1};
    const VectorHeader empty{};
    Require(RefusesGuest([&] { Find(&modern, &click); }));
    Require(RefusesGuest([&] { Find(&legacy, &click); }));
    Require(RefusesGuest([&] { Find(&empty, &click); }));
    Require(RefusesGuest([] { Find(nullptr, nullptr); }));
}

}

int main() {
    for (const std::uint32_t sdk : {0U, 0x03200001U, 0x05ffffffU, 0x06000000U, 0x08ffffffU}) {
        ProgramSdkVersion::Set(sdk);
        CheckLookup();
        CheckGuestReads();
    }
    for (const std::uint32_t sdk : {0x09000000U, 0x11000001U}) {
        ProgramSdkVersion::Set(sdk);
        CheckUnsupportedLayout();
    }
    return 0;
}
