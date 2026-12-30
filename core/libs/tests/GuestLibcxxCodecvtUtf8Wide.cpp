#include "GuardedBuffer.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxCodecvtUtf8Wide.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <typeinfo>

namespace {

constexpr int Ok = 0;
constexpr int Partial = 1;
constexpr int Error = 2;
constexpr int NoConv = 3;
constexpr std::uint32_t GenerateHeader = 2;
constexpr std::uint32_t ConsumeHeader = 4;

long allocated = 0;

void* APS5_VABI Allocate(std::size_t size) {
    ++allocated;
    return std::malloc(size ? size : 1);
}

void APS5_VABI Release(void* pointer) {
    if (pointer != nullptr) --allocated;
    std::free(pointer);
}

void* APS5_VABI Callocate(std::size_t count, std::size_t size) {
    ++allocated;
    return std::calloc(count ? count : 1, size ? size : 1);
}

void* APS5_VABI UnexpectedReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

const std::array<void*, 10> heap{
    reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release), reinterpret_cast<void*>(Callocate),
    reinterpret_cast<void*>(UnexpectedReallocate), reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedReallocate),
    reinterpret_cast<void*>(UnexpectedPosixAlign),
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TError, typename TAction>
void RequireThrows(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const TError&) {
        thrown = true;
    }
    Require(thrown, location);
}

struct Facet {
    GuestLocale::LibcxxFacet base{};
    const void* locale{};
    std::uint64_t maxcode;
    std::uint32_t mode;

    explicit Facet(std::uint64_t maxcode = 0x10ffff, std::uint32_t mode = 0) : maxcode(maxcode), mode(mode) {}
};

static_assert(offsetof(Facet, maxcode) == 0x18 && offsetof(Facet, mode) == 0x20);

struct Encoded {
    int result;
    std::size_t read;
    std::string text;

    bool operator==(const Encoded&) const = default;
};

Encoded Encode(const Facet& facet, const std::u16string& input, std::size_t space = 64) {
    std::string output(64, '.');
    const char16_t* next = nullptr;
    char* end = nullptr;
    const int result = _ZNKSt3__114__codecvt_utf8IwE6do_outER11__mbstate_tPKwS5_RS5_PcS7_RS7__nid_postfix(&facet, nullptr, input.data(), input.data() + input.size(), &next, output.data(), output.data() + space, &end);
    const auto written = static_cast<std::size_t>(end - output.data());
    Require(written <= space && output.find_first_not_of('.', written) == std::string::npos);
    return {result, static_cast<std::size_t>(next - input.data()), output.substr(0, written)};
}

struct Decoded {
    int result;
    std::size_t read;
    std::u16string text;

    bool operator==(const Decoded&) const = default;
};

int Length(const Facet& facet, const std::string& input, std::size_t max) {
    return _ZNKSt3__114__codecvt_utf8IwE9do_lengthER11__mbstate_tPKcS5_m_nid_postfix(&facet, nullptr, input.data(), input.data() + input.size(), max);
}

Decoded Decode(const Facet& facet, const std::string& input, std::size_t space = 64) {
    std::u16string output(64, u'.');
    const char* next = nullptr;
    char16_t* end = nullptr;
    const int result = _ZNKSt3__114__codecvt_utf8IwE5do_inER11__mbstate_tPKcS5_RS5_PwS7_RS7__nid_postfix(&facet, nullptr, input.data(), input.data() + input.size(), &next, output.data(), output.data() + space, &end);
    const auto written = static_cast<std::size_t>(end - output.data());
    const auto read = static_cast<std::size_t>(next - input.data());
    Require(written <= space && output.find_first_not_of(u'.', written) == std::u16string::npos);
    Require(Length(facet, input, space) == static_cast<int>(read));
    return {result, read, output.substr(0, written)};
}

void TestEncode() {
    const Facet facet;
    Require(Encode(facet, u"") == Encoded{Ok, 0, ""});
    Require(Encode(facet, {0, 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff}) ==
            Encoded{Ok, 8, std::string("\0\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf", 18)});
    Require(Encode(facet, {u'a', 0xd800, u'b'}) == Encoded{Error, 1, "a"});
    Require(Encode(facet, {u'a', 0xdfff}) == Encoded{Error, 1, "a"});
    Require(Encode(facet, u"ab", 1) == Encoded{Partial, 1, "a"});
    Require(Encode(facet, {u'a', 0x80}, 2) == Encoded{Partial, 1, "a"});
    Require(Encode(facet, {u'a', 0x800}, 3) == Encoded{Partial, 1, "a"});
    Require(Encode(Facet(0x7f), {u'a', 0x7f, 0x80}) == Encoded{Error, 2, "a\x7f"});

    const Facet header(0x10ffff, GenerateHeader);
    Require(Encode(header, u"a") == Encoded{Ok, 1, "\xef\xbb\xbf" "a"});
    Require(Encode(header, u"") == Encoded{Ok, 0, "\xef\xbb\xbf"});
    Require(Encode(header, u"a", 2) == Encoded{Partial, 0, ""});
    Require(Encode(header, u"a", 3) == Encoded{Partial, 0, "\xef\xbb\xbf"});
    Require(Encode(Facet(0x10ffff, ConsumeHeader), u"a") == Encoded{Ok, 1, "a"});
    std::u16string text(9000, 0x20ac);
    std::string bytes(27000, '.');
    const char16_t* next = nullptr;
    char* end = nullptr;
    Require(_ZNKSt3__114__codecvt_utf8IwE6do_outER11__mbstate_tPKwS5_RS5_PcS7_RS7__nid_postfix(&facet, nullptr, text.data(), text.data() + text.size(), &next, bytes.data(), bytes.data() + bytes.size(), &end) == Ok);
    Require(end == bytes.data() + bytes.size() && bytes.substr(26997) == "\xe2\x82\xac" && bytes.substr(4095, 3) == "\xe2\x82\xac");
}

void TestDecode() {
    const Facet facet;
    Require(Decode(facet, "") == Decoded{Ok, 0, u""});
    Require(Decode(facet, std::string("\0\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf", 18)) ==
            Decoded{Ok, 18, {0, 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff}});
    for (const char* const invalid : {"\x80", "\xc1\xbf", "\xc2z", "\xe0\x9f\xbf", "\xed\xa0\x80", "\xe1z\x80", "\xe1\x80z", "\xf0\x90\x80\x80", "\xff"})
        Require(Decode(facet, std::string("a") + invalid) == Decoded{Error, 1, u"a"});
    for (const char* const incomplete : {"\xc2", "\xe1", "\xe1\x80", "\xe1z"})
        Require(Decode(facet, std::string("a") + incomplete) == Decoded{Partial, 1, u"a"});
    Require(Decode(facet, "abc", 2) == Decoded{Partial, 2, u"ab"});
    Require(Decode(facet, "a", 0) == Decoded{Partial, 0, u""});
    Require(Decode(Facet(0x7f), "a\xc2\x80") == Decoded{Error, 1, u"a"});
    Require(Decode(Facet(0x7ff), "\xdf\xbf\xe0\xa0\x80") == Decoded{Error, 2, {0x7ff}});
    Require(Decode(Facet(0x40), "@A") == Decoded{Error, 1, u"@"});

    const std::string marked = "\xef\xbb\xbf" "a";
    Require(Decode(facet, marked) == Decoded{Ok, 4, {0xfeff, u'a'}});
    const Facet header(0x10ffff, ConsumeHeader);
    Require(Decode(header, marked) == Decoded{Ok, 4, u"a"});
    Require(Decode(header, marked, 0) == Decoded{Partial, 3, u""});
    Require(Decode(header, "\xef\xbb") == Decoded{Partial, 0, u""});
    Require(Decode(header, marked.substr(0, 3) + marked) == Decoded{Ok, 7, {0xfeff, u'a'}});
    Require(Length(facet, "a\xc2\x80\xe2\x82\xac" "b", 3) == 6 && Length(facet, "abc", SIZE_MAX) == 3);
}

void TestProperties() {
    const Facet facet;
    char character = 'x';
    char* next = nullptr;
    Require(_ZNKSt3__114__codecvt_utf8IwE10do_unshiftER11__mbstate_tPcS4_RS4__nid_postfix(&facet, nullptr, &character, &character + 1, &next) == NoConv);
    Require(next == &character && character == 'x');
    Require(_ZNKSt3__114__codecvt_utf8IwE11do_encodingEv_nid_postfix(&facet) == 0 && !_ZNKSt3__114__codecvt_utf8IwE16do_always_noconvEv_nid_postfix(&facet));
    Require(_ZNKSt3__114__codecvt_utf8IwE13do_max_lengthEv_nid_postfix(&facet) == 3);
    const Facet generate(0x10ffff, GenerateHeader);
    const Facet consume(0x10ffff, ConsumeHeader);
    Require(_ZNKSt3__114__codecvt_utf8IwE13do_max_lengthEv_nid_postfix(&generate) == 3 && _ZNKSt3__114__codecvt_utf8IwE13do_max_lengthEv_nid_postfix(&consume) == 6);
}

void TestLifecycle() {
    Facet facet(5, 6);
    int locale = 0;
    facet.locale = &locale;
    _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(&facet.base, 0);
    Require(facet.base.sharedOwners == -1 && facet.locale == nullptr && facet.maxcode == 5 && facet.mode == 6);
    const auto* const vtable = facet.base.vtable;
    const auto* const type = reinterpret_cast<const LibcException::TypeRecord* const*>(vtable)[-1];
    const auto& derived = _ZTINSt3__114__codecvt_utf8IwEE_nid_postfix;
    Require(std::strcmp(derived.name, "NSt3__114__codecvt_utf8IwEE") == 0 && derived.base == type);
    Require(std::strcmp(type->name, "NSt3__17codecvtIwc11__mbstate_tEE") == 0);
    _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(&facet.base, 3);
    Require(facet.base.sharedOwners == 2);

    const auto* const conversions = reinterpret_cast<int (APS5_VABI* const*)(const void*)>(vtable) + 3;
    for (int slot = 0; slot < 7; ++slot) RequireThrows<std::runtime_error>([&] { conversions[slot](&facet); });

    using ClassType = __cxxabiv1::__class_type_info;
    void* upcast = &facet;
    using Upcast = bool (APS5_VABI*)(const std::type_info*, const ClassType*, void**);
    const auto& facetType = _ZTINSt3__16locale5facetE_nid_postfix;
    const auto up = reinterpret_cast<Upcast>(const_cast<void*>(derived.vtable[5]));
    Require(up(reinterpret_cast<const std::type_info*>(&derived), reinterpret_cast<const ClassType*>(&facetType), &upcast) && upcast == &facet);

    const GuestLocale::LibcxxFacetVtable replaced{};
    facet.base.vtable = &replaced;
    _ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix(&facet.base);
    Require(facet.base.vtable == vtable);

    auto* const allocated = static_cast<GuestLocale::LibcxxFacet*>(_Znwm_nid_postfix(sizeof(Facet)));
    _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(allocated, 0);
    allocated->vtable->onZeroShared(allocated);
}

void TestNamedLocale() {
    Facet facet;
    _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(&facet.base, 0);
    Require(facet.locale == nullptr);
    const long before = allocated;
    const auto* const vtable = facet.base.vtable;
    facet.locale = calloc_nid_postfix(1, 0x40);
    Require(facet.locale != nullptr && allocated == before + 1);
    const GuestLocale::LibcxxFacetVtable derived{};
    facet.base.vtable = &derived;
    _ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix(&facet.base);
    Require(allocated == before && facet.base.vtable == vtable);

    auto* const object = static_cast<Facet*>(_Znwm_nid_postfix(sizeof(Facet)));
    _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(&object->base, 0);
    object->locale = calloc_nid_postfix(1, 0x40);
    Require(allocated == before + 2);
    object->base.vtable->onZeroShared(&object->base);
    Require(allocated == before);
}

void TestInvalid() {
    const Facet facet;
    const char* next = nullptr;
    char16_t character = 0;
    char16_t* end = nullptr;
    const char text[] = "ab";
    const auto decode = [&](const void* self, const char* first, const char* last, const char** consumed) {
        _ZNKSt3__114__codecvt_utf8IwE5do_inER11__mbstate_tPKcS5_RS5_PwS7_RS7__nid_postfix(self, nullptr, first, last, consumed, &character, &character + 1, &end);
    };
    RequireThrows<std::invalid_argument>([&] { decode(nullptr, text, text + 1, &next); });
    RequireThrows<std::invalid_argument>([&] { decode(&facet, text + 1, text, &next); });
    RequireThrows<std::invalid_argument>([&] { decode(&facet, nullptr, text, &next); });
    RequireThrows<std::invalid_argument>([&] { decode(&facet, text, text + 1, nullptr); });
    GuardedBuffer guarded;
    auto* const last = guarded.At<char>(1);
    *last = 'z';
    RequireThrows<std::invalid_argument>([&] { decode(&facet, last + 1, last + 2, &next); });
    decode(&facet, last, last + 1, &next);
    Require(next == last + 1 && character == u'z');
    RequireThrows<std::invalid_argument>([] { _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(nullptr, 0); });
    RequireThrows<std::invalid_argument>([] { _ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNKSt3__114__codecvt_utf8IwE13do_max_lengthEv_nid_postfix(nullptr); });
}

}

int main() {
    ApplicationHeapRegister_nid_no_patch(heap.data());
    TestNamedLocale();
    TestEncode();
    TestDecode();
    TestProperties();
    TestLifecycle();
    TestInvalid();
    std::puts("libc++ codecvt_utf8<wchar_t> tests passed");
    return 0;
}
