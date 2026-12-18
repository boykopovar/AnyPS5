#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::SymbolImpl;
using NKWebKit::WtfAbi::SymbolImplRef;

constexpr unsigned RefCountIncrement = 2u;
constexpr unsigned BufferSubstring = 2u;
constexpr unsigned Flag8BitBuffer = 1u << 2;
constexpr unsigned StringSymbol = 1u << 5;
constexpr unsigned SymbolFlagDefault = 0u;
constexpr unsigned SymbolFlagIsNullSymbol = 1u;
constexpr unsigned SymbolHashFlag = 1u << 31;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "SymbolImpl test failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename Exception, typename Function>
void RequireThrows(Function function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    Require(false, location);
}

using CreateNullSymbolFn = SymbolImplRef (APS5_VABI *)();
using CreateSymbolFn = SymbolImplRef (APS5_VABI *)(StringImpl&);
static_assert(std::is_same_v<decltype(&_ZN3WTF10SymbolImpl16createNullSymbolEv), CreateNullSymbolFn>);
static_assert(std::is_same_v<decltype(&_ZN3WTF10SymbolImpl6createERNS_10StringImplE), CreateSymbolFn>);
static_assert(std::is_standard_layout_v<SymbolImpl>);
static_assert(sizeof(SymbolImpl) == 40);
static_assert(offsetof(SymbolImpl, base) == 0);
static_assert(offsetof(SymbolImpl, owner) == 24);
static_assert(offsetof(SymbolImpl, hashForSymbolShiftedWithFlagCount) == 32);
static_assert(offsetof(SymbolImpl, flags) == 36);
static_assert(sizeof(SymbolImplRef) == 8);

unsigned NextExpectedHash(unsigned previous) {
    return (previous + 256u) | SymbolHashFlag;
}

void CheckSymbolHash(const SymbolImpl& symbol, unsigned previousHash) {
    Require((symbol.hashForSymbolShiftedWithFlagCount & SymbolHashFlag) != 0u);
    Require((symbol.hashForSymbolShiftedWithFlagCount & 0xFFu) == 0u);
    Require(symbol.hashForSymbolShiftedWithFlagCount == NextExpectedHash(previousHash));
}

void TestCreateNullSymbol() {
    const unsigned before = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    StringImpl* emptyOwner = nullptr;
    unsigned ownerRefsBefore = 0;
    unsigned hash1 = 0;
    {
        SymbolImplRef null1 = _ZN3WTF10SymbolImpl16createNullSymbolEv();
        Require(null1.ptr != nullptr);
        Require(null1.ptr->base.refCount == RefCountIncrement);
        Require(null1.ptr->base.length == 0u);
        Require(null1.ptr->base.data != nullptr);
        Require(*static_cast<const unsigned char*>(null1.ptr->base.data) == '\0');
        Require(null1.ptr->base.hashAndFlags == (Flag8BitBuffer | StringSymbol | BufferSubstring));
        Require(null1.ptr->owner != nullptr);
        Require(null1.ptr->owner->length == 0u);
        Require(null1.ptr->owner->data == null1.ptr->base.data);
        Require((null1.ptr->owner->refCount & 1u) == 1u);
        Require(null1.ptr->flags == SymbolFlagIsNullSymbol);
        CheckSymbolHash(*null1.ptr, before);
        hash1 = null1.ptr->hashForSymbolShiftedWithFlagCount;
        emptyOwner = null1.ptr->owner;
        ownerRefsBefore = emptyOwner->refCount;

        SymbolImplRef null2 = _ZN3WTF10SymbolImpl16createNullSymbolEv();
        Require(null2.ptr != nullptr);
        Require(null2.ptr != null1.ptr);
        Require(null2.ptr->owner == emptyOwner);
        Require(emptyOwner->refCount == ownerRefsBefore + RefCountIncrement);
        Require(null2.ptr->flags == SymbolFlagIsNullSymbol);
        CheckSymbolHash(*null2.ptr, hash1);
        Require(_ZN3WTF10SymbolImpl17nextHashForSymbolEv() == NextExpectedHash(null2.ptr->hashForSymbolShiftedWithFlagCount));
    }
    Require(emptyOwner != nullptr);
    Require(emptyOwner->refCount == ownerRefsBefore - RefCountIncrement);
    std::printf("SymbolImpl createNullSymbol: layout, static empty owner, refcounts, shared hash passed\n");
}

void TestCreateFrom8BitString() {
    const unsigned before = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    String text = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("hello"), 5u);
    Require(text.impl != nullptr);
    Require(text.impl->refCount == RefCountIncrement);
    const void* originalData = text.impl->data;
    StringImpl* originalImpl = text.impl;
    {
        SymbolImplRef symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(*text.impl);
        Require(symbol.ptr != nullptr);
        Require(symbol.ptr->base.refCount == RefCountIncrement);
        Require(symbol.ptr->base.length == 5u);
        Require(symbol.ptr->base.data == originalData);
        Require(symbol.ptr->base.hashAndFlags == (Flag8BitBuffer | StringSymbol | BufferSubstring));
        Require(symbol.ptr->owner == originalImpl);
        Require(symbol.ptr->flags == SymbolFlagDefault);
        CheckSymbolHash(*symbol.ptr, before);
        Require(originalImpl->refCount == RefCountIncrement * 2u);
        text = String();
        Require(originalImpl->refCount == RefCountIncrement);
        Require(std::memcmp(symbol.ptr->base.data, "hello", 5u) == 0);
    }
    std::printf("SymbolImpl create (8-bit): layout, owner lifetime, shared hash passed\n");
}

void TestCreateFrom16BitString() {
    const unsigned before = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    const char16_t chars[] = u"a\u03B1\u263A";
    String text = _ZN3WTF10StringImpl6createEPKDsj(chars, 3u);
    Require(text.impl != nullptr);
    StringImpl* originalImpl = text.impl;
    {
        SymbolImplRef symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(*text.impl);
        Require(symbol.ptr != nullptr);
        Require(symbol.ptr->base.refCount == RefCountIncrement);
        Require(symbol.ptr->base.length == 3u);
        Require(symbol.ptr->base.data == originalImpl->data);
        Require(symbol.ptr->base.hashAndFlags == (StringSymbol | BufferSubstring));
        Require(symbol.ptr->owner == originalImpl);
        Require(symbol.ptr->flags == SymbolFlagDefault);
        CheckSymbolHash(*symbol.ptr, before);
        Require(originalImpl->refCount == RefCountIncrement * 2u);
    }
    Require(originalImpl->refCount == RefCountIncrement);
    std::printf("SymbolImpl create (16-bit): 16-bit flag cleared, owner refcount balanced passed\n");
}

void TestCreateFromSubstring() {
    const char* raw = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    String parent = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(raw), static_cast<unsigned>(std::strlen(raw)));
    String sub = _ZNK3WTF6String20substringSharingImplEjj(&parent, 10u, 26u);
    Require(sub.impl != nullptr);
    Require((sub.impl->hashAndFlags & 3u) == BufferSubstring);
    Require(parent.impl->refCount == RefCountIncrement * 2u);
    Require(sub.impl->refCount == RefCountIncrement);
    StringImpl* parentImpl = parent.impl;
    const void* subData = sub.impl->data;
    const unsigned before = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    {
        SymbolImplRef symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(*sub.impl);
        Require(symbol.ptr != nullptr);
        Require(symbol.ptr->owner == parentImpl);
        Require(symbol.ptr->base.data == subData);
        Require(symbol.ptr->base.length == 26u);
        Require(symbol.ptr->base.hashAndFlags == (Flag8BitBuffer | StringSymbol | BufferSubstring));
        Require(symbol.ptr->flags == SymbolFlagDefault);
        CheckSymbolHash(*symbol.ptr, before);
        Require(sub.impl->refCount == RefCountIncrement);
        Require(parentImpl->refCount == RefCountIncrement * 3u);
        sub = String();
        Require(parentImpl->refCount == RefCountIncrement * 2u);
        parent = String();
        Require(parentImpl->refCount == RefCountIncrement);
        Require(std::memcmp(symbol.ptr->base.data, "abcdefghijklmnopqrstuvwxyz", 26u) == 0);
    }
    std::printf("SymbolImpl create (BufferSubstring): unwraps owner, balances refcounts passed\n");
}

void TestCreateFromEmptyString() {
    String empty = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(""), 0u);
    Require(empty.impl != nullptr);
    Require((empty.impl->refCount & 1u) == 1u);
    const unsigned refsBefore = empty.impl->refCount;
    {
        SymbolImplRef symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(*empty.impl);
        Require(symbol.ptr != nullptr);
        Require(symbol.ptr->owner == empty.impl);
        Require(symbol.ptr->base.length == 0u);
        Require(symbol.ptr->flags == SymbolFlagDefault);
        Require(empty.impl->refCount == refsBefore + RefCountIncrement);
    }
    Require(empty.impl->refCount == refsBefore);
    std::printf("SymbolImpl create (empty string): static empty owner preserved passed\n");
}

void TestRefMovesAndLeak() {
    String text = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("move"), 4u);
    StringImpl* owner = text.impl;
    SymbolImpl* raw = nullptr;
    {
        SymbolImplRef first = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(*owner);
        SymbolImplRef moved(std::move(first));
        Require(first.ptr == nullptr);
        Require(moved.ptr != nullptr);
        SymbolImplRef assigned;
        assigned = std::move(moved);
        Require(moved.ptr == nullptr);
        Require(assigned.ptr != nullptr);
        raw = assigned.leakRef();
        Require(assigned.ptr == nullptr);
        Require(owner->refCount == RefCountIncrement * 2u);
    }
    Require(owner->refCount == RefCountIncrement * 2u);
    {
        SymbolImplRef adopt(raw);
        Require(adopt.ptr == raw);
    }
    Require(owner->refCount == RefCountIncrement);
    std::printf("SymbolImplRef move and leakRef semantics passed\n");
}

void TestInvalidInputs() {
    const unsigned before = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();

    using CreateSymbolPtr = SymbolImplRef (APS5_VABI *)(StringImpl*);
    auto createFromPtr = reinterpret_cast<CreateSymbolPtr>(reinterpret_cast<std::uintptr_t>(&_ZN3WTF10SymbolImpl6createERNS_10StringImplE));
    RequireThrows<std::invalid_argument>([&] { (void)createFromPtr(nullptr); });

    StringImpl nullData{RefCountIncrement, 0u, nullptr, Flag8BitBuffer};
    RequireThrows<std::invalid_argument>([&] { (void)_ZN3WTF10SymbolImpl6createERNS_10StringImplE(nullData); });
    Require(nullData.refCount == RefCountIncrement);

    const unsigned char bytes[] = "abc";
    SymbolImpl nullOwner{{RefCountIncrement, 3u, bytes, Flag8BitBuffer | BufferSubstring}, nullptr, 0u, 0u};
    RequireThrows<std::invalid_argument>([&] { (void)_ZN3WTF10SymbolImpl6createERNS_10StringImplE(nullOwner.base); });

    StringImpl subOwner{RefCountIncrement, 3u, bytes, Flag8BitBuffer | BufferSubstring};
    SymbolImpl nestedSub{{RefCountIncrement, 3u, bytes, Flag8BitBuffer | BufferSubstring}, &subOwner, 0u, 0u};
    RequireThrows<std::invalid_argument>([&] { (void)_ZN3WTF10SymbolImpl6createERNS_10StringImplE(nestedSub.base); });
    Require(subOwner.refCount == RefCountIncrement);

    StringImpl overflowing{std::numeric_limits<unsigned>::max() - 1u, 3u, bytes, Flag8BitBuffer};
    RequireThrows<std::overflow_error>([&] { (void)_ZN3WTF10SymbolImpl6createERNS_10StringImplE(overflowing); });
    Require(overflowing.refCount == std::numeric_limits<unsigned>::max() - 1u);

    Require(_ZN3WTF10SymbolImpl17nextHashForSymbolEv() == NextExpectedHash(before));
    std::printf("SymbolImpl invalid inputs throw without advancing hash counter passed\n");
}

}  // namespace

int main() {
    TestCreateNullSymbol();
    TestCreateFrom8BitString();
    TestCreateFrom16BitString();
    TestCreateFromSubstring();
    TestCreateFromEmptyString();
    TestRefMovesAndLeak();
    TestInvalidInputs();
    std::printf("SymbolImpl tests passed\n");
    return 0;
}
