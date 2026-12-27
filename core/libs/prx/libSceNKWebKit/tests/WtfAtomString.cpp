#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WtfAbi::AtomString;
using NKWebKit::WtfAbi::EqualsLiteral;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringImplIs8Bit;
using NKWebKit::WtfAbi::StringImplIsAtom;
using NKWebKit::WtfAbi::StringImplIsSymbol;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "atom string check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

const unsigned char* Bytes(const char* text) {
    return reinterpret_cast<const unsigned char*>(text);
}

String Plain(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(Bytes(text.data()), static_cast<unsigned>(text.size()));
}

bool IsAtom(const String& string, std::string_view text) {
    return EqualsLiteral(string.impl, text) && string.impl->hashAndFlags & StringImplIsAtom;
}

void TestAddFindsTheSameString() {
    const String latin1 = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("first atom"), 10);
    const String utf16 = _ZN3WTF14AtomStringImpl3addEPKDsj(u"first atom", 10);
    const String literal = _ZN3WTF14AtomStringImpl10addLiteralEPKcj("first atom", 10);
    Require(IsAtom(latin1, "first atom"));
    Require(latin1.impl == utf16.impl && latin1.impl == literal.impl);
    Require(latin1.impl->refCount == 6);
    Require(latin1.impl->hashAndFlags >> 8 == _ZNK3WTF10StringImpl12hashSlowCaseEv(Plain("first atom").impl));
    Require(!_ZN3WTF14AtomStringImpl3addEPKhj(nullptr, 3).impl);
    Require(!_ZN3WTF14AtomStringImpl3addEPKDsj(nullptr, 3).impl);
    const String wide = _ZN3WTF14AtomStringImpl3addEPKDsj(u"\u4e2d", 1);
    Require(!(wide.impl->hashAndFlags & StringImplIs8Bit) && wide.impl->hashAndFlags & StringImplIsAtom);
}

bool IsSharedEmptyString(const String& string) {
    return string.impl && string.impl == NKWebKit::WtfAbi::EmptyStringImpl();
}

void TestEmptyText() {
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl10addLiteralEPKcj("", 0)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl10addLiteralEPKcj(nullptr, 0)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes(""), 0)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKDsj(u"", 0)));
    static const StringImpl latin1{1, 0, "", StringImplIs8Bit};
    static const StringImpl utf16{1, 0, u"", 0};
    static const StringImpl noCharacters{1, 0, nullptr, StringImplIs8Bit};
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&latin1)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&utf16)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&noCharacters)));
    const char text[] = "text";
    Require(IsSharedEmptyString(_ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(text, text).string));
    Require(IsSharedEmptyString(_ZN3WTF10AtomString16fromUTF8InternalEPKcS2_("", nullptr).string));
}

void TestAddExistingString() {
    const String plain = Plain("second atom");
    Require(!(plain.impl->hashAndFlags & StringImplIsAtom));
    Require(!_ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(plain.impl).impl);
    const String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(plain.impl);
    Require(atom.impl == plain.impl && IsAtom(atom, "second atom") && plain.impl->refCount == 4);
    const String copy = Plain("second atom");
    Require(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(copy.impl).impl == plain.impl);
    Require(_ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(copy.impl).impl == plain.impl);
    Require(!(copy.impl->hashAndFlags & StringImplIsAtom) && copy.impl->refCount == 2);
    const String empty = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(Plain("").impl);
    Require(empty.impl && !empty.impl->length);
}

void TestSubstring() {
    const String whole = Plain("the whole string");
    Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(whole.impl, 0, whole.impl->length).impl == whole.impl);
    Require(IsAtom(whole, "the whole string"));
    const String base = Plain("one two three");
    const String middle = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 4, 3);
    Require(IsAtom(middle, "two"));
    const String rest = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 8, 100);
    Require(IsAtom(rest, "three"));
    const String wide = _ZN3WTF10StringImpl6createEPKDsj(u"\u4e2d two", 5);
    Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(wide.impl, 2, 3).impl == middle.impl);
    const String outside = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 13, 1);
    Require(outside.impl && !outside.impl->length);
    Require(!_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(nullptr, 0, 1).impl);
}

void TestLookUpAndRelease() {
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("short lived"), 11).impl);
    {
        const String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("short lived"), 11);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("short lived"), 11).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKDsj(u"short lived", 11).impl == atom.impl);
        Require(atom.impl->refCount == 2);
    }
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("short lived"), 11).impl);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKDsj(u"short lived", 11).impl);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes(""), 0).impl);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKDsj(u"", 0).impl);
    const String empty = _ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(Plain("").impl);
    Require(empty.impl && !empty.impl->length);
}

void TestReleaseOnAnotherThread() {
    constexpr unsigned Count = 5000;
    std::vector<String> atoms;
    for (unsigned index = 0; index < Count; ++index) atoms.push_back(_ZN3WTF10AtomString6numberEj(index).string);
    std::thread([&] { atoms.clear(); }).join();
    for (unsigned index = 0; index < Count; index += 2) {
        const std::string text = std::to_string(index);
        const String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size()));
        Require(IsAtom(atom, text) && atom.impl->refCount == 2);
    }
    for (unsigned index = Count; index < 4 * Count; ++index) atoms.push_back(_ZN3WTF10AtomString6numberEj(index).string);
    for (unsigned index = Count; index < 4 * Count; ++index) Require(IsAtom(atoms[index - Count], std::to_string(index)));
}

std::vector<String> AtomsHoldingTheirBase(unsigned first, unsigned count) {
    std::vector<String> parts;
    for (unsigned index = first; index < first + count; ++index) {
        const std::string text = "a base string that is long enough to be shared " + std::to_string(index);
        const String base = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size()));
        parts.push_back(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 1, base.impl->length - 1));
        Require(base.impl->refCount == 4);
    }
    return parts;
}

void TestReleaseOfAtomsHoldingAtoms() {
    std::vector<String> parts = AtomsHoldingTheirBase(0, 3000);
    std::thread([&] { parts.clear(); }).join();
    for (unsigned index = 0; index < 20000; ++index) parts.push_back(_ZN3WTF10AtomString6numberEj(index).string);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("a base string that is long enough to be shared 7"), 48).impl);

    const std::string text = " base string that is long enough to be shared 7";
    const String own = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size()));
    std::atomic<bool> isReleased{false};
    std::vector<String> remote;
    std::atomic<bool> isMade{false};
    std::thread owner([&] {
        remote = AtomsHoldingTheirBase(0, 500);
        isMade = true;
        isMade.notify_one();
        isReleased.wait(false);
    });
    isMade.wait(false);
    remote.clear();
    Require(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size())).impl == own.impl);
    isReleased = true;
    isReleased.notify_one();
    owner.join();
}

void TestReleasedAtomIsUsedAgain() {
    String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("used again"), 10);
    StringImpl* const impl = atom.impl;
    std::thread([&] { atom = String(); }).join();
    Require(impl->refCount == 0);
    const String first = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("used again"), 10);
    const String second = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("used again"), 10);
    Require(first.impl == impl && second.impl == impl && impl->refCount == 4);
}

void TestReleasedAtomsEndWithTheirThread() {
    const String base = Plain("a base string that is long enough to be shared");
    String part;
    std::atomic<int> step{0};
    std::thread owner([&] {
        part = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 1, 40);
        step = 1;
        step.notify_one();
        step.wait(1);
    });
    step.wait(0);
    Require(base.impl->refCount == 4);
    part = String();
    Require(base.impl->refCount == 4);
    step = 2;
    step.notify_one();
    owner.join();
    Require(base.impl->refCount == 2);
}

void TestFoundWhileAnotherThreadReleases() {
    String released = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("found meanwhile"), 15);
    StringImpl* const impl = std::exchange(released.impl, nullptr);
    {
        const String found = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("found meanwhile"), 15);
        Require(found.impl == impl && impl->refCount == 4);
        std::thread([&] { _ZN3WTF10StringImpl7destroyEPS0_(impl); }).join();
        Require(impl->refCount == 2);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("found meanwhile"), 15).impl == impl);
    }
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("found meanwhile"), 15).impl);
}

struct AddingFree : NKWebKit::WtfAbi::ExternalStringFreeCallable {
    std::string text;
    String added;
};

void APS5_VABI DestroyAddingFree(NKWebKit::WtfAbi::ExternalStringFreeCallable*) {}

void APS5_VABI AddText(NKWebKit::WtfAbi::ExternalStringFreeCallable* self, NKWebKit::WtfAbi::ExternalStringImpl*, void*, unsigned) {
    auto& free = *static_cast<AddingFree*>(self);
    free.added = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(free.text.c_str()), static_cast<unsigned>(free.text.size()));
}

constexpr NKWebKit::WtfAbi::ExternalStringFreeVtable AddingFreeVtable{DestroyAddingFree, DestroyAddingFree, AddText};

void ReleaseAnAtomThatAdds(AddingFree& free) {
    NKWebKit::WtfAbi::ExternalStringFreeFunction function{&free};
    String external = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(Bytes("external"), 8, &function);
    Require(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(external.impl).impl == external.impl);
    std::thread([&] { external = String(); }).join();
    Require(!free.added.impl);
}

void AddUntilTheSweepAddsToo() {
    AddingFree free{{&AddingFreeVtable}, {}, {}};
    ReleaseAnAtomThatAdds(free);
    std::vector<String> atoms;
    while (!free.added.impl && atoms.size() < 5000) {
        free.text = "swept " + std::to_string(atoms.size());
        atoms.push_back(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes(free.text.c_str()), static_cast<unsigned>(free.text.size())));
    }
    Require(free.added.impl && atoms.back().impl == free.added.impl);
    Require(IsAtom(free.added, free.text) && free.added.impl->refCount == 4);
    atoms.clear();
    free.added = String();
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes(free.text.c_str()), static_cast<unsigned>(free.text.size())).impl);
}

void TestReleaseThatAddsText() {
    std::thread(&AddUntilTheSweepAddsToo).join();

    AddingFree free{{&AddingFreeVtable}, "added at the end", {}};
    std::thread([&] { ReleaseAnAtomThatAdds(free); }).join();
    Require(EqualsLiteral(free.added.impl, "added at the end") && free.added.impl->refCount == 2);
    Require(!(free.added.impl->hashAndFlags & StringImplIsAtom));
}

struct ThreadExitMemory {
    ~ThreadExitMemory() {
        static std::vector<std::vector<unsigned char>> blocks;
        for (std::size_t size = 16; size <= 512; size += 8) {
            for (int index = 0; index < 400; ++index) blocks.emplace_back(size, static_cast<unsigned char>(0x55));
        }
    }
};

void TestThreadExit() {
    String survivor;
    std::thread([&] {
        Require(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes("first"), 5).impl);
        static thread_local ThreadExitMemory memory;
        static_cast<void>(memory);
        survivor = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("survivor"), 8);
        Require(IsAtom(survivor, "survivor"));
    }).join();
    Require(EqualsLiteral(survivor.impl, "survivor") && survivor.impl->refCount == 2);
    Require(!(survivor.impl->hashAndFlags & StringImplIsAtom));
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("survivor"), 8).impl);
    const String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(survivor.impl);
    Require(atom.impl == survivor.impl && IsAtom(atom, "survivor"));
}

void TestStaticString() {
    static const StringImpl literal{1, 12, "static atom!", StringImplIs8Bit};
    const String atom = _ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&literal);
    Require(IsAtom(atom, "static atom!") && atom.impl != &literal);
    Require(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&literal).impl == atom.impl);

    static StringImpl base{1, 14, "whole literal!", StringImplIs8Bit};
    const String whole = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(&base, 0, 14);
    Require(IsAtom(whole, "whole literal!") && whole.impl != &base);
    Require(base.refCount == 1 && !(base.hashAndFlags & StringImplIsAtom));
}

void TestSymbol() {
    const String text = Plain("text of a symbol");
    const String symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(text.impl);
    const String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(symbol.impl);
    Require(atom.impl != symbol.impl && IsAtom(atom, "text of a symbol"));
    Require(!(atom.impl->hashAndFlags & StringImplIsSymbol) && !(symbol.impl->hashAndFlags & StringImplIsAtom));
    Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(symbol.impl, 0, symbol.impl->length).impl == atom.impl);
}

void TestNumbers() {
    Require(IsAtom(_ZN3WTF10AtomString6numberEi(std::numeric_limits<int>::min()).string, "-2147483648"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEj(4294967295u).string, "4294967295"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEm(std::numeric_limits<std::uint64_t>::max()).string, "18446744073709551615"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEy(18446744073709551615ull).string, "18446744073709551615"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEi(0).string, "0"));
}

void TestUtf8AndCase() {
    const char text[] = "caf\xc3\xa9 rest";
    const AtomString whole = _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(text, nullptr);
    const AtomString part = _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(text, text + 5);
    Require(whole.string.impl->length == 9 && part.string.impl->length == 4);
    Require(IsAtom(part.string, "caf\xe9"));
    const AtomString mixed{_ZN3WTF14AtomStringImpl3addEPKhj(Bytes("MiXed 1"), 7)};
    const AtomString lower = _ZNK3WTF10AtomString23convertToASCIILowercaseEv(&mixed);
    const AtomString upper = _ZNK3WTF10AtomString23convertToASCIIUppercaseEv(&mixed);
    Require(IsAtom(lower.string, "mixed 1") && IsAtom(upper.string, "MIXED 1"));
    Require(_ZNK3WTF10AtomString23convertToASCIILowercaseEv(&lower).string.impl == lower.string.impl);
    const AtomString null{String()};
    Require(!_ZNK3WTF10AtomString23convertToASCIILowercaseEv(&null).string.impl);
}

}

int main() {
    TestAddFindsTheSameString();
    TestEmptyText();
    TestAddExistingString();
    TestSubstring();
    TestLookUpAndRelease();
    TestReleaseOnAnotherThread();
    TestReleaseOfAtomsHoldingAtoms();
    TestReleasedAtomIsUsedAgain();
    TestReleasedAtomsEndWithTheirThread();
    TestFoundWhileAnotherThreadReleases();
    TestReleaseThatAddsText();
    TestThreadExit();
    TestStaticString();
    TestSymbol();
    TestNumbers();
    TestUtf8AndCase();
    return 0;
}
