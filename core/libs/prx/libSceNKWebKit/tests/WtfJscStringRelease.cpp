#include "prx/libSceJsc/include/WtfStringCreateExports.hpp"
#include "prx/libSceNKWebKit/include/WtfAtomStringExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace NKWebKit::WtfAbi;

using JscImpl = Jsc::WtfAbi::StringImpl;
using JscString = Jsc::WtfAbi::String;

std::string context;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "%s:%u: check failed (%s)\n", location.file_name(), static_cast<unsigned>(location.line()), context.c_str());
    std::exit(1);
}

String Latin1(const std::string& text) {
    void* characters = nullptr;
    String result(CreateUninitialized(static_cast<unsigned>(text.size()), true, characters));
    std::memcpy(characters, text.data(), text.size());
    return result;
}

JscString Hand(String&& string) {
    return JscString(reinterpret_cast<JscImpl*>(std::exchange(string.impl, nullptr)));
}

std::string Read(const JscString& string) {
    const StringView view = ViewOf(reinterpret_cast<const StringImpl*>(string.impl));
    std::string text;
    for (unsigned index = 0; index < view.length; ++index) text.push_back(static_cast<char>(CodeUnitAt(view, index)));
    return text;
}

String Atom(const std::string& text) {
    return _ZN3WTF14AtomStringImpl3addEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

const StringImpl* ListedAtom(const std::string& text) {
    return _ZN3WTF14AtomStringImpl6lookUpEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size())).impl;
}

constexpr int ErrnoBefore = 1077;
constexpr int ErrnoOfCallback = 1088;

struct Buffer;

struct Callable : ExternalStringFreeCallable {
    Buffer* buffer;
};

struct Buffer {
    std::u16string wide;
    std::string narrow;
    Callable callable{};
    const JscString* target{nullptr};
    const SymbolRegistry* registry{nullptr};
    const void* freed{nullptr};
    const JscImpl* targetAtFree{nullptr};
    std::string order;
    unsigned size{0};
    unsigned keysAtFree{~0u};
    bool isAtomAtFree{false};
    int errnoAtFree{0};

    explicit Buffer(const std::string& text) : wide(text.begin(), text.end()), narrow(text) {}
    String Create(bool is8Bit);
};

void APS5_VABI DestroyCallable_nid_no_patch(ExternalStringFreeCallable* self) {
    static_cast<Callable*>(self)->buffer->order += 'd';
}

void APS5_VABI CallFree_nid_no_patch(ExternalStringFreeCallable* self, ExternalStringImpl* string, void* data, unsigned size) {
    Buffer& buffer = *static_cast<Callable*>(self)->buffer;
    buffer.order += string->data == data ? 'c' : '?';
    buffer.freed = data;
    buffer.size = size;
    buffer.errnoAtFree = std::exchange(errno, ErrnoOfCallback);
    if (buffer.target) buffer.targetAtFree = buffer.target->impl;
    if (buffer.registry) buffer.keysAtFree = buffer.registry->table.KeyCount();
    buffer.isAtomAtFree = ListedAtom(buffer.narrow) != nullptr;
}

const ExternalStringFreeVtable CallableVtable{DestroyCallable_nid_no_patch, DestroyCallable_nid_no_patch, CallFree_nid_no_patch};

String Buffer::Create(bool is8Bit) {
    callable = Callable{{&CallableVtable}, this};
    ExternalStringFreeFunction function{&callable};
    const auto length = static_cast<unsigned>(narrow.size());
    if (is8Bit) return _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(reinterpret_cast<const unsigned char*>(narrow.data()), length, &function);
    return _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(wide.data(), length, &function);
}

struct Operation {
    const char* name;
    const char* result;
    void (*run)(JscString& string);
};

const std::array Operations{
    Operation{"append a Latin-1 character", "outside!", [](JscString& string) { _ZN3WTF6String6appendEh(&string, '!'); }},
    Operation{"append a character", "outside!", [](JscString& string) { _ZN3WTF6String6appendEDs(&string, u'!'); }},
    Operation{"append Latin-1 characters", "outside12", [](JscString& string) { _ZN3WTF6String6appendEPKhj(&string, reinterpret_cast<const unsigned char*>("12"), 2); }},
    Operation{"append characters", "outside12", [](JscString& string) { _ZN3WTF6String6appendEPKDsj(&string, u"12", 2); }},
    Operation{"append itself", "outsideoutside", [](JscString& string) { _ZN3WTF6String6appendERKS0_(&string, &string); }},
    Operation{"insert", "out-side", [](JscString& string) {
        const JscString dash = Hand(Latin1("-"));
        _ZN3WTF6String6insertERKS0_j(&string, &dash, 3);
    }},
    Operation{"remove", "ode", [](JscString& string) { _ZN3WTF6String6removeEjj(&string, 1, 4); }},
    Operation{"truncate", "out", [](JscString& string) { _ZN3WTF6String8truncateEj(&string, 3); }},
    Operation{"replace a character", "Outside", [](JscString& string) {
        const JscString capital = Hand(Latin1("O"));
        JscString replaced = _ZN3WTF10StringImpl7replaceEDsPS0_(string.impl, u'o', capital.impl);
        const JscString last(std::exchange(string.impl, replaced.Release()));
    }},
    Operation{"replace text", "inside", [](JscString& string) {
        const JscString from = Hand(Latin1("out"));
        const JscString to = Hand(Latin1("in"));
        JscString replaced = _ZN3WTF10StringImpl7replaceEPS0_S1_(string.impl, from.impl, to.impl);
        const JscString last(std::exchange(string.impl, replaced.Release()));
    }},
    Operation{"replace a range", "inside", [](JscString& string) {
        const JscString to = Hand(Latin1("in"));
        JscString replaced = _ZN3WTF10StringImpl7replaceEjjPS0_(string.impl, 0, 3, to.impl);
        const JscString last(std::exchange(string.impl, replaced.Release()));
    }},
    Operation{"assign", "other", [](JscString& string) {
        JscString other = Hand(Latin1("other"));
        const JscString last(std::exchange(string.impl, other.Release()));
    }},
};

void RequireFreedOnce(const Buffer& buffer, bool is8Bit, const JscString& result) {
    Require(buffer.order == "cd");
    Require(buffer.freed == (is8Bit ? static_cast<const void*>(buffer.narrow.data()) : buffer.wide.data()));
    Require(buffer.size == buffer.narrow.size() * (is8Bit ? 1 : 2) + 24);
    Require(buffer.targetAtFree == result.impl && !buffer.isAtomAtFree);
    Require(buffer.errnoAtFree == ErrnoBefore && errno == ErrnoOfCallback);
}

void TestExternalBuffer(const Operation& operation, bool is8Bit) {
    Buffer buffer("outside");
    JscString string = Hand(buffer.Create(is8Bit));
    buffer.target = &string;

    JscString shared(string.impl);
    string.impl->refCount += 2;
    operation.run(shared);
    Require(Read(shared) == operation.result && buffer.order.empty() && string.impl->refCount == 2);

    errno = ErrnoBefore;
    operation.run(string);
    RequireFreedOnce(buffer, is8Bit, string);
    Require(Read(string) == operation.result);
}

void TestSymbol(const Operation& operation, bool ownerIsLast) {
    Buffer buffer("outside");
    String owner = buffer.Create(true);
    JscString string = Hand(_ZN3WTF10SymbolImpl6createERNS_10StringImplE(owner.impl));
    buffer.target = &string;
    if (ownerIsLast) owner = String();
    Require(buffer.order.empty());

    errno = ErrnoBefore;
    operation.run(string);
    Require(Read(string) == operation.result);
    if (!ownerIsLast) {
        Require(buffer.order.empty() && owner.impl->refCount == 2);
        buffer.target = nullptr;
        return;
    }
    RequireFreedOnce(buffer, true, string);
}

void TestRegisteredSymbol(const Operation& operation, bool holdsReferences) {
    Buffer buffer("outside");
    SymbolRegistry registry{};
    String key = buffer.Create(true);
    JscString string = Hand(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &key));
    key = String();
    buffer.target = &string;
    buffer.registry = &registry;
    Require(registry.table.KeyCount() == 1 && string.impl->refCount == (holdsReferences ? 4u : 2u));

    errno = ErrnoBefore;
    operation.run(string);
    Require(Read(string) == operation.result);
    if (holdsReferences) {
        Require(registry.table.KeyCount() == 1 && buffer.order.empty());
    } else {
        Require(registry.table.KeyCount() == 0 && registry.table.DeletedCount() == 1 && !buffer.keysAtFree);
        RequireFreedOnce(buffer, true, string);
    }
    buffer.target = nullptr;
    buffer.registry = nullptr;
    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(buffer.order == "cd");
}

void TestSymbolAfterItsRegistry(const Operation& operation) {
    Buffer buffer("outside");
    SymbolRegistry registry{};
    String key = buffer.Create(true);
    JscString string = Hand(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &key));
    key = String();
    buffer.target = &string;
    _ZN3WTF14SymbolRegistryD1Ev(&registry);
    Require(string.impl->refCount == 2 && buffer.order.empty());

    errno = ErrnoBefore;
    operation.run(string);
    RequireFreedOnce(buffer, true, string);
}

void TestShrinkingRegistry() {
    SymbolRegistry registry{};
    std::vector<JscString> symbols;
    for (int index = 0; index < 1000; ++index) {
        const String name = Latin1("symbol " + std::to_string(index));
        symbols.push_back(Hand(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &name)));
    }
    const unsigned fullSize = registry.table.TableSize();
    for (int index = 20; index < 1000; ++index) _ZN3WTF6String6appendEh(&symbols[index], '!');
    Require(registry.table.KeyCount() == 20 && registry.table.TableSize() < fullSize / 8);
    for (int index = 0; index < 20; ++index) {
        const String name = Latin1("symbol " + std::to_string(index));
        const String again = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &name);
        Require(reinterpret_cast<const JscImpl*>(again.impl) == symbols[index].impl);
    }
    _ZN3WTF14SymbolRegistryD1Ev(&registry);
}

void RequireNewAtom(const std::string& text, const void* oldCharacters) {
    Require(!ListedAtom(text));
    const String again = Atom(text);
    Require(again.impl->hashAndFlags & StringImplIsAtom && again.impl->refCount == 2 && again.impl->data != oldCharacters);
    Require(EqualsLiteral(again.impl, text) && ListedAtom(text) == again.impl);
}

void TestAtom(const Operation& operation, bool is8Bit) {
    Buffer buffer("outside");
    String external = buffer.Create(is8Bit);
    JscString string = Hand(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(external.impl));
    Require(ListedAtom("outside") == external.impl && external.impl->hashAndFlags & StringImplIsAtom);
    buffer.target = &string;

    JscString held = Hand(std::move(external));
    operation.run(string);
    Require(Read(string) == operation.result && buffer.order.empty());
    Require(Read(held) == "outside" && held.impl->refCount == 2 && Hand(Atom("outside")).impl == held.impl);

    buffer.target = &held;
    errno = ErrnoBefore;
    operation.run(held);
    RequireFreedOnce(buffer, is8Bit, held);
    Require(Read(held) == operation.result);
    RequireNewAtom("outside", buffer.freed);
}

void TestEqualAtomsOfTwoThreads(const Operation& operation) {
    const String held = Atom("outside");
    std::thread([&] {
        JscString own = Hand(Atom("outside"));
        Require(reinterpret_cast<const StringImpl*>(own.impl) != held.impl);
        operation.run(own);
        Require(Read(own) == operation.result && !ListedAtom("outside"));
    }).join();
    Require(held.impl->refCount == 2 && EqualsLiteral(held.impl, "outside") && ListedAtom("outside") == held.impl);
}

void TestAtomOfAnotherThread(const Operation& operation) {
    JscString string = Hand(Atom("outside"));
    const auto* atom = reinterpret_cast<const StringImpl*>(string.impl);
    std::thread([&] {
        const String own = Atom("outside");
        operation.run(string);
        Require(Read(string) == operation.result);
        Require(own.impl != atom && own.impl->refCount == 2 && ListedAtom("outside") == own.impl);
    }).join();
    Require(!atom->refCount);
    const String again = Atom("outside");
    Require(again.impl == atom && atom->refCount == 2 && EqualsLiteral(atom, "outside"));
}

void TestManyAtoms() {
    constexpr int Count = 5000;
    std::vector<JscString> atoms;
    for (int index = 0; index < Count; ++index) atoms.push_back(Hand(Atom("atom " + std::to_string(index))));
    for (int index = 1; index < Count; index += 2) _ZN3WTF6String6appendEh(&atoms[index], '!');
    for (int index = 0; index < Count; ++index) {
        const StringImpl* listed = ListedAtom("atom " + std::to_string(index));
        Require(listed == (index % 2 ? nullptr : reinterpret_cast<const StringImpl*>(atoms[index].impl)));
    }
    for (int index = 0; index < Count; index += 2) _ZN3WTF6String6appendEh(&atoms[index], '!');
    for (int index = 0; index < Count; ++index) Require(!ListedAtom("atom " + std::to_string(index)) && Read(atoms[index]) == "atom " + std::to_string(index) + "!");
}

struct Program {
    std::uint32_t version;
    bool holdsReferences;
};

constexpr Program Programs[] = {{ProgramSdk::Sdk300, false}, {ProgramSdk::Sdk800, false}, {ProgramSdk::Sdk900, true}};

}

int main() {
    ProgramSdk::Install();
    for (const Program& program : Programs) {
        ProgramSdk::Use(program.version);
        for (const Operation& operation : Operations) {
            context = std::string(operation.name) + " in " + std::to_string(program.version >> 24) + ".00";
            TestExternalBuffer(operation, true);
            TestExternalBuffer(operation, false);
            TestSymbol(operation, true);
            TestSymbol(operation, false);
            TestRegisteredSymbol(operation, program.holdsReferences);
            TestSymbolAfterItsRegistry(operation);
            TestAtom(operation, true);
            TestAtom(operation, false);
            TestEqualAtomsOfTwoThreads(operation);
            TestAtomOfAnotherThread(operation);
        }
        if (!program.holdsReferences) TestShrinkingRegistry();
        TestManyAtoms();
    }
    ProgramSdk::Use(Programs[0].version);
    return 0;
}
