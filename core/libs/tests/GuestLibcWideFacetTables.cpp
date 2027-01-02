#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/WideCharacterFacets.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr int CodecvtOk = 0;
constexpr int CodecvtPartial = 1;
constexpr int CodecvtError = 2;

int g_freed = 0;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) {
    ++g_freed;
    std::free(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer != nullptr ? 0 : 12;
}

template<typename TMethod>
TMethod Method(const void* facet, std::size_t slot) {
    const std::uintptr_t* table = nullptr;
    std::memcpy(&table, facet, sizeof(table));
    return reinterpret_cast<TMethod>(table[slot]);
}

template<std::size_t TSlots>
void CheckHead(const std::uintptr_t (&slots)[TSlots]) {
    Require(slots[0] == 0 && slots[1] == 0, "table head");
    for (std::size_t index = 2; index < TSlots; ++index) Require(slots[index] != 0, "every virtual is filled");
}

void CheckReferences(GuestLocale::Facet* facet) {
    const auto& table = *facet->vtable;
    table.retain(facet);
    table.retain(facet);
    Require(facet->references == 2 && table.release(facet) == nullptr, "a shared facet stays");
    Require(table.release(facet) == facet && facet->references == 0, "the last release returns the facet");
    table.destroy(facet);
    const int freed = g_freed;
    table.deleteObject(facet);
    Require(g_freed == freed + 1, "deleting a facet frees it once");
}

struct WideCtype {
    GuestLocale::Facet base;
    const short* classification;
    const void* lowerMap;
    const short* upperMap;
};
static_assert(offsetof(WideCtype, upperMap) == 0x20);

void CheckCtype() {
    CheckHead(_ZTVSt5ctypeIwE_nid_postfix);
    Require(sizeof(_ZTVSt5ctypeIwE_nid_postfix) == 144, "ctype table size");
    std::array<short, 256> classes{};
    std::array<short, 256> upper{};
    for (std::size_t index = 0; index < upper.size(); ++index) upper[index] = static_cast<short>(index >= 'a' && index <= 'z' ? index - 'a' + 'A' : index);
    for (std::size_t index = '0'; index <= '9'; ++index) classes[index] = 0x20;
    auto* facet = static_cast<WideCtype*>(_Znwm_nid_postfix(sizeof(WideCtype)));
    *facet = {{reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt5ctypeIwE_nid_postfix[2]), 0, 0}, classes.data(), nullptr, upper.data()};

    const auto is = Method<bool (APS5_VABI*)(const void*, short, char16_t)>(facet, 4);
    Require(is(facet, 0x20, u'7') && !is(facet, 0x20, u'x') && !is(facet, 0x40, u'7'), "is");
    const std::u16string text = u"ab12c";
    const char16_t* const first = text.data();
    const char16_t* const last = first + text.size();
    std::array<short, 5> masks{};
    Require(Method<const char16_t* (APS5_VABI*)(const void*, const char16_t*, const char16_t*, short*)>(facet, 5)(facet, first, last, masks.data()) == last &&
        masks == std::array<short, 5>{0, 0, 0x20, 0x20, 0}, "is over a range");
    using Scan = const char16_t* (APS5_VABI*)(const void*, short, const char16_t*, const char16_t*);
    Require(Method<Scan>(facet, 6)(facet, 0x20, first, last) == first + 2, "scan_is");
    Require(Method<Scan>(facet, 7)(facet, 0x20, first + 2, last) == first + 4, "scan_not");

    using Convert = char16_t (APS5_VABI*)(const void*, char16_t);
    using ConvertRange = const char16_t* (APS5_VABI*)(const void*, char16_t*, const char16_t*);
    Require(Method<Convert>(facet, 8)(facet, u'Q') == u'q', "tolower");
    std::u16string word = u"MiX";
    Require(Method<ConvertRange>(facet, 9)(facet, word.data(), word.data() + 3) == word.data() + 3 && word == u"mix", "tolower over a range");
    Require(Method<Convert>(facet, 10)(facet, u'q') == u'Q', "toupper");
    Require(Method<ConvertRange>(facet, 11)(facet, word.data(), word.data() + 3) == word.data() + 3 && word == u"MIX", "toupper over a range");

    Require(Method<char16_t (APS5_VABI*)(const void*, char)>(facet, 12)(facet, 'w') == u'w', "widen");
    std::u16string wide(3, u'\0');
    const char* const narrow = "cat";
    Require(Method<const char* (APS5_VABI*)(const void*, const char*, const char*, char16_t*)>(facet, 13)(facet, narrow, narrow + 3, wide.data()) == narrow + 3 && wide == u"cat", "widen over a range");
    const auto narrowOne = Method<char (APS5_VABI*)(const void*, char16_t, char)>(facet, 14);
    Require(narrowOne(facet, u'n', '?') == 'n' && narrowOne(facet, u'\u20ac', '?') == '?', "narrow");
    std::string bytes(3, '\0');
    wide[1] = u'\u20ac';
    Require(Method<const char16_t* (APS5_VABI*)(const void*, const char16_t*, const char16_t*, char, char*)>(facet, 15)(facet, wide.data(), wide.data() + 3, '#', bytes.data()) == wide.data() + 3 && bytes == "c#t", "narrow over a range");
    CheckReferences(&facet->base);
}

struct WideCodecvt {
    const GuestLocale::FacetVtable* vtable;
    std::uint32_t references;
    GuestCLocale::Cvtvec conversion;
};

void CheckCodecvt() {
    CheckHead(_ZTVSt7codecvtIwc9_MbstatetE_nid_postfix);
    Require(sizeof(_ZTVSt7codecvtIwc9_MbstatetE_nid_postfix) == 104, "codecvt table size");
    auto* facet = static_cast<WideCodecvt*>(_Znwm_nid_postfix(sizeof(WideCodecvt)));
    *facet = {reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt7codecvtIwc9_MbstatetE_nid_postfix[2]), 0, _Getcvt_nid_postfix()};

    Require(!Method<bool (APS5_VABI*)(const void*)>(facet, 4)(facet), "always_noconv");
    const auto maxLength = Method<int (APS5_VABI*)(const void*)>(facet, 5);
    const auto encoding = Method<int (APS5_VABI*)(const void*)>(facet, 6);
    Require(maxLength(facet) == 1 && encoding(facet) == 1, "the C locale has single-byte characters");
    facet->conversion.page = 4;
    Require(maxLength(facet) == 4 && encoding(facet) == 0, "a longer character makes the length vary");

    using In = int (APS5_VABI*)(const void*, std::uint64_t*, const char*, const char*, const char**, char16_t*, char16_t*, char16_t**);
    using Out = int (APS5_VABI*)(const void*, std::uint64_t*, const char16_t*, const char16_t*, const char16_t**, char*, char*, char**);
    const char source[] = "a\xe2\x82\xac";
    std::uint64_t state[2]{};
    std::array<char16_t, 4> wide{};
    const char* sourceNext = nullptr;
    char16_t* wideNext = nullptr;
    Require(Method<In>(facet, 7)(facet, state, source, source + 4, &sourceNext, wide.data(), wide.data() + 4, &wideNext) == CodecvtOk &&
        sourceNext == source + 4 && wideNext == wide.data() + 2 && wide[0] == u'a' && wide[1] == u'\u20ac', "in");
    Require(Method<In>(facet, 7)(facet, state, source, source + 2, &sourceNext, wide.data(), wide.data() + 4, &wideNext) == CodecvtPartial && sourceNext == source + 1, "in with an unfinished character");
    const char invalid[] = "\xff";
    Require(Method<In>(facet, 7)(facet, state, invalid, invalid + 1, &sourceNext, wide.data(), wide.data() + 4, &wideNext) == CodecvtError && sourceNext == invalid, "in with an invalid byte");

    std::array<char, 8> bytes{};
    const char16_t* outNext = nullptr;
    char* bytesNext = nullptr;
    Require(Method<Out>(facet, 8)(facet, state, wide.data(), wide.data() + 2, &outNext, bytes.data(), bytes.data() + 8, &bytesNext) == CodecvtOk &&
        outNext == wide.data() + 2 && bytesNext == bytes.data() + 4 && std::memcmp(bytes.data(), source, 4) == 0, "out");
    Require(Method<int (APS5_VABI*)(const void*, std::uint64_t*, char*, char*, char**)>(facet, 9)(facet, state, bytes.data(), bytes.data() + 8, &bytesNext) == CodecvtOk && bytesNext == bytes.data(), "unshift");
    Require(Method<int (APS5_VABI*)(const void*, std::uint64_t*, const char*, const char*, std::size_t)>(facet, 10)(facet, state, source, source + 4, 2) == 4, "length");
    CheckReferences(reinterpret_cast<GuestLocale::Facet*>(facet));
}

}

int main() try {
    std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&TestAllocate);
    heapApi[1] = reinterpret_cast<void*>(&TestFree);
    heapApi[2] = reinterpret_cast<void*>(&TestCalloc);
    heapApi[3] = reinterpret_cast<void*>(&TestReallocate);
    heapApi[4] = reinterpret_cast<void*>(&TestAlign);
    heapApi[5] = reinterpret_cast<void*>(&TestRealign);
    heapApi[6] = reinterpret_cast<void*>(&TestPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckCtype();
    CheckCodecvt();
    std::puts("wide facet tables passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "wide facet tables: %s\n", error.what());
    return 1;
}
