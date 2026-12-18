#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/SymbolRegistryAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using NKWebKit::WtfAbi::RegisteredSymbolImpl;
using NKWebKit::WtfAbi::RegisteredSymbolRef;
using NKWebKit::WtfAbi::Release;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBufferMask;
using NKWebKit::WtfAbi::StringBufferSubstring;
using NKWebKit::WtfAbi::StringHashFlag8Bit;
using NKWebKit::WtfAbi::StringHashFlagSymbol;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringRefCountIncrement;
using NKWebKit::WtfAbi::SymbolFlagIsPrivate;
using NKWebKit::WtfAbi::SymbolFlagIsRegistered;
using NKWebKit::WtfAbi::SymbolRegistry;
using NKWebKit::WtfAbi::SymbolRegistryType;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "SymbolRegistry check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename Fn>
void RequireInvalidArgument(Fn&& fn, int line) {
    bool caught = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Check(caught, line);
}

#define RequireThrowsInvalid(expr) RequireInvalidArgument([&]() { (void)(expr); }, __LINE__)

String Make8(const char* text) {
    return _ZN3WTF10StringImpl6createEPKhj(
        reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
}

String Make16(const char16_t* text, unsigned length) {
    return _ZN3WTF10StringImpl6createEPKDsj(text, length);
}

SymbolRegistry MakeRegistry(SymbolRegistryType type = SymbolRegistryType::PublicSymbol) {
    SymbolRegistry registry{};
    registry.table = nullptr;
    registry.symbolType = type;
    return registry;
}

unsigned TableMeta(const SymbolRegistry& registry, int offset) {
    Require(registry.table != nullptr);
    return reinterpret_cast<const unsigned*>(registry.table)[offset];
}

void TestPublicSymbolLookupAndIdentity() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);
    String firstKey = Make8("alpha");
    String secondKey = Make8("alpha");
    String otherKey = Make8("beta");

    RegisteredSymbolRef a = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, firstKey);
    Require(a.ptr != nullptr);
    Require(a.ptr->length == 5);
    Require((a.ptr->hashAndFlags & StringHashFlag8Bit) != 0);
    Require((a.ptr->hashAndFlags & StringHashFlagSymbol) != 0);
    Require((a.ptr->hashAndFlags & StringBufferMask) == StringBufferSubstring);
    Require(a.ptr->flags == SymbolFlagIsRegistered);
    Require((a.ptr->flags & SymbolFlagIsPrivate) == 0);
    Require(a.ptr->symbolRegistry == &registry);
    Require(a.ptr->owner == firstKey.impl);
    Require(a.ptr->refCount == StringRefCountIncrement * 2u);
    Require(firstKey.impl->refCount == StringRefCountIncrement * 2u);
    Require((a.ptr->hashForSymbolShiftedWithFlagCount & (1u << 31)) != 0);
    Require((a.ptr->hashForSymbolShiftedWithFlagCount & 0xFFu) == 0);
    Require(std::memcmp(a.ptr->data, "alpha", 5) == 0);
    Require(TableMeta(registry, -1) == 8u);
    Require(TableMeta(registry, -2) == 7u);
    Require(TableMeta(registry, -3) == 1u);
    Require(TableMeta(registry, -4) == 0u);

    RegisteredSymbolRef aAgain = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, secondKey);
    Require(aAgain.ptr == a.ptr);
    Require(a.ptr->refCount == StringRefCountIncrement * 3u);
    Require(TableMeta(registry, -3) == 1u);

    RegisteredSymbolRef b = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, otherKey);
    Require(b.ptr != nullptr);
    Require(b.ptr != a.ptr);
    Require(b.ptr->hashForSymbolShiftedWithFlagCount != a.ptr->hashForSymbolShiftedWithFlagCount);
    Require(b.ptr->owner == otherKey.impl);
    Require(TableMeta(registry, -3) == 2u);

    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(registry.table == nullptr);
    Require(a.ptr->symbolRegistry == nullptr);
    Require(b.ptr->symbolRegistry == nullptr);
    Require(a.ptr->refCount == StringRefCountIncrement * 2u);
    Require(b.ptr->refCount == StringRefCountIncrement);
}

void TestPrivateSymbolAndD2Destructor() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PrivateSymbol);
    String key = Make8("secret");
    RegisteredSymbolRef sym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, key);
    Require(sym.ptr != nullptr);
    Require(sym.ptr->flags == (SymbolFlagIsRegistered | SymbolFlagIsPrivate));
    Require(sym.ptr->symbolRegistry == &registry);

    SymbolRegistry empty = MakeRegistry(SymbolRegistryType::PublicSymbol);
    _ZN3WTF14SymbolRegistryD2Ev(&empty);
    Require(empty.table == nullptr);

    _ZN3WTF14SymbolRegistryD2Ev(&registry);
    Require(registry.table == nullptr);
    Require(sym.ptr->symbolRegistry == nullptr);
    Require(sym.ptr->refCount == StringRefCountIncrement);
}

void TestUtf16AndCrossWidthEquality() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);
    const char16_t wideAscii[] = u"hello";
    const char16_t wideUnicode[] = u"a\u03c0b";
    String ascii8 = Make8("hello");
    String ascii16 = Make16(wideAscii, 5);
    String uni16 = Make16(wideUnicode, 3);

    RegisteredSymbolRef s1 = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, ascii8);
    RegisteredSymbolRef s2 = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, ascii16);
    Require(s1.ptr == s2.ptr);
    Require((s1.ptr->hashAndFlags & StringHashFlag8Bit) != 0);

    RegisteredSymbolRef s3 = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, uni16);
    Require(s3.ptr != s1.ptr);
    Require((s3.ptr->hashAndFlags & StringHashFlag8Bit) == 0);
    Require(s3.ptr->length == 3);
    Require(std::memcmp(s3.ptr->data, wideUnicode, sizeof(char16_t) * 3) == 0);
    Require(TableMeta(registry, -3) == 2u);

    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(s1.ptr->symbolRegistry == nullptr);
    Require(s3.ptr->symbolRegistry == nullptr);
}

void TestEmptyKeyAndSubstringOwner() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);
    String empty = Make8("");
    RegisteredSymbolRef emptySym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, empty);
    Require(emptySym.ptr != nullptr);
    Require(emptySym.ptr->length == 0);
    Require(emptySym.ptr->symbolRegistry == &registry);

    String base = Make8("prefix-target-suffix");
    String sub = _ZNK3WTF6String20substringSharingImplEjj(&base, 7, 6);
    Require((sub.impl->hashAndFlags & StringBufferMask) == StringBufferSubstring);
    RegisteredSymbolRef subSym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, sub);
    Require(subSym.ptr != nullptr);
    Require(subSym.ptr->owner == base.impl);
    Require(subSym.ptr->length == 6);
    Require(std::memcmp(subSym.ptr->data, "target", 6) == 0);

    String plainTarget = Make8("target");
    RegisteredSymbolRef plainSym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, plainTarget);
    Require(plainSym.ptr == subSym.ptr);

    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(emptySym.ptr->symbolRegistry == nullptr);
    Require(subSym.ptr->symbolRegistry == nullptr);
}

void TestRehashAndGrowth() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);
    std::vector<RegisteredSymbolRef> refs;
    for (int i = 0; i < 40; ++i) {
        std::string text = "sym_" + std::to_string(i);
        String key = Make8(text.c_str());
        refs.push_back(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, key));
    }
    Require(TableMeta(registry, -1) >= 64u);
    Require(TableMeta(registry, -3) == 40u);
    Require(TableMeta(registry, -4) == 0u);

    for (int i = 0; i < 40; ++i) {
        std::string text = "sym_" + std::to_string(i);
        String key = Make8(text.c_str());
        RegisteredSymbolRef found = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, key);
        Require(found.ptr == refs[static_cast<std::size_t>(i)].ptr);
    }

    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(registry.table == nullptr);
    for (const auto& ref : refs) Require(ref.ptr->symbolRegistry == nullptr);
}

void TestDropBeforeDestroyAndReuseSlot() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);
    {
        String key = Make8("ephemeral");
        RegisteredSymbolRef sym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, key);
        Require(sym.ptr->refCount == StringRefCountIncrement * 2u);
    }
    Require(TableMeta(registry, -3) == 1u);
    {
        String key = Make8("ephemeral");
        RegisteredSymbolRef sym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, key);
        Require(sym.ptr != nullptr);
        Require(sym.ptr->refCount == StringRefCountIncrement * 2u);
    }
    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(registry.table == nullptr);
}

void TestStaticKeyOwner() {
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);
    static StringImpl staticKey{1u, 3u, "foo", StringHashFlag8Bit};
    String wrapper;
    wrapper.impl = &staticKey;
    RegisteredSymbolRef sym = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, wrapper);
    Require(sym.ptr != nullptr);
    Require(sym.ptr->owner == &staticKey);
    Require(staticKey.refCount == 3u);
    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(sym.ptr->symbolRegistry == nullptr);
    wrapper.impl = nullptr;
    sym.~RegisteredSymbolRef();
    new (&sym) RegisteredSymbolRef();
    Require(staticKey.refCount == 1u);
}

void TestInvalidArguments() {
    String valid = Make8("ok");
    String nullKey;
    SymbolRegistry registry = MakeRegistry(SymbolRegistryType::PublicSymbol);

    RequireThrowsInvalid(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(nullptr, valid));
    RequireThrowsInvalid(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, nullKey));

    SymbolRegistry badType{};
    badType.table = nullptr;
    badType.symbolType = static_cast<SymbolRegistryType>(2);
    RequireThrowsInvalid(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&badType, valid));

    RequireThrowsInvalid((_ZN3WTF14SymbolRegistryD1Ev(nullptr), 0));
    RequireThrowsInvalid((_ZN3WTF14SymbolRegistryD2Ev(nullptr), 0));

    _ZN3WTF14SymbolRegistryD1Ev(&registry);
}

}  // namespace

int main() {
    TestPublicSymbolLookupAndIdentity();
    TestPrivateSymbolAndD2Destructor();
    TestUtf16AndCrossWidthEquality();
    TestEmptyKeyAndSubstringOwner();
    TestRehashAndGrowth();
    TestDropBeforeDestroyAndReuseSlot();
    TestStaticKeyOwner();
    TestInvalidArguments();
    return 0;
}
