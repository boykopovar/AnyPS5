#include "prx/libc/include/Api.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace NKWebKit::WtfAbi;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template<typename TFunction>
bool Faults(TFunction function) {
    try {
        function();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

String Latin1(const std::string& text) {
    void* characters = nullptr;
    String result(CreateUninitialized(static_cast<unsigned>(text.size()), true, characters));
    std::memcpy(characters, text.data(), text.size());
    return result;
}

String Wide(const std::u16string& text) {
    void* characters = nullptr;
    String result(CreateUninitialized(static_cast<unsigned>(text.size()), false, characters));
    std::memcpy(characters, text.data(), text.size() * sizeof(char16_t));
    return result;
}

const SymbolImpl& SymbolOf(const String& string) {
    return *static_cast<const SymbolImpl*>(string.impl);
}

template<typename TObject, typename TMember>
std::ptrdiff_t OffsetOf(const TObject& object, const TMember& member) {
    return reinterpret_cast<const char*>(&member) - reinterpret_cast<const char*>(&object);
}

void TestLayouts() {
    const SymbolImpl symbol{};
    Require(OffsetOf(symbol, symbol.owner) == 24 && OffsetOf(symbol, symbol.hashForSymbolShiftedWithFlagCount) == 32 && OffsetOf(symbol, symbol.flags) == 36, "symbol layout");
    const RegisteredSymbolImpl registered{};
    Require(OffsetOf(registered, registered.symbolRegistry) == 40, "registered symbol layout");
    const ExternalStringImpl external{};
    Require(OffsetOf(external, external.free) == 24, "external string layout");
}

void TestSymbols() {
    const String base = Latin1("description");
    const String symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(base.impl);
    const SymbolImpl& impl = SymbolOf(symbol);
    Require(impl.refCount == 2 && impl.length == 11 && impl.data == base.impl->data, "a symbol shares the characters");
    Require(impl.hashAndFlags == (StringImplIs8Bit | StringImplIsSymbol | BufferSubstring), "symbol flags");
    Require(impl.owner == base.impl && base.impl->refCount == 4 && impl.flags == 0, "a symbol owns its string");

    const String again = _ZN3WTF17PrivateSymbolImpl6createERNS_10StringImplE(symbol.impl);
    Require(SymbolOf(again).owner == base.impl && base.impl->refCount == 6, "the owner is never a substring");
    Require(SymbolOf(again).flags == SymbolIsPrivate, "private symbol flags");
    Require(SymbolOf(again).hashForSymbolShiftedWithFlagCount == impl.hashForSymbolShiftedWithFlagCount + 256, "every symbol has its own hash");

    const String wide = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(Wide(u"\u20ac\u20ac").impl);
    Require(SymbolOf(wide).hashAndFlags == (StringImplIsSymbol | BufferSubstring), "16-bit symbol flags");
    Require(SymbolOf(wide).owner->refCount == 2, "the symbol keeps its string alive");

    const String null = _ZN3WTF10SymbolImpl16createNullSymbolEv();
    Require(SymbolOf(null).flags == SymbolIsNull && SymbolOf(null).length == 0 && SymbolOf(null).owner == EmptyStringImpl(), "null symbol");
}

void TestSymbolOwnerRelease() {
    const String base = Latin1("owner");
    {
        const String symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(base.impl);
        Require(base.impl->refCount == 4, "the symbol adds a reference");
    }
    Require(base.impl->refCount == 2, "a destroyed symbol releases its string");
}

void TestRegistry(SymbolRegistryType type) {
    SymbolRegistry registry{};
    registry.symbolType = type;
    const String key = Latin1("key");
    std::vector<String> symbols;
    {
        const String symbol = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &key);
        const auto& impl = *static_cast<const RegisteredSymbolImpl*>(symbol.impl);
        Require(impl.symbolRegistry == &registry, "the symbol knows its registry");
        Require(impl.flags == (type == SymbolRegistryType::PrivateSymbol ? 6u : 2u), "registered symbol flags");
        Require(impl.refCount == 2 && key.impl->refCount == 4, "only the caller holds the symbol, the symbol its string");
        const String wideKey = Wide(u"key");
        const String same = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &wideKey);
        Require(same.impl == symbol.impl && wideKey.impl->refCount == 2, "equal text gives the same symbol");
        const String fromSymbol = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &symbol);
        Require(fromSymbol.impl == symbol.impl && impl.refCount == 6, "a symbol is found by its text");
        Require(!(impl.hashAndFlags >> 8), "a lookup leaves no hash in the symbol");
    }
    Require(registry.table.KeyCount() == 0 && registry.table.DeletedCount() == 1 && key.impl->refCount == 2, "a dead symbol leaves the registry");
    const auto* slots = reinterpret_cast<const std::uintptr_t*>(registry.table.table);
    int deletedSlots = 0;
    for (unsigned slot = 0; slot < registry.table.TableSize(); ++slot) {
        if (slots[2 * slot] != UINTPTR_MAX) continue;
        ++deletedSlots;
        Require(static_cast<unsigned>(slots[2 * slot + 1]) == 0, "a removed key has no hash");
    }
    Require(deletedSlots == 1, "a removed key is marked in its 16-byte slot");
    for (int index = 0; index < 3000; ++index) {
        const String name = Latin1("symbol " + std::to_string(index));
        symbols.push_back(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &name));
    }
    Require(registry.table.KeyCount() == 3000 && registry.table.TableSize() == 8192, "table growth");
    for (int index = 0; index < 3000; ++index) {
        const String name = Latin1("symbol " + std::to_string(index));
        Require(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &name).impl == symbols[index].impl, "lookup after growth");
    }
    const String empty(EmptyStringImpl());
    Require(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &empty).impl->length == 0, "empty key");
    const String null;
    Require(Faults([&] { _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &null); }), "null key");
    symbols.erase(symbols.begin() + 100, symbols.end());
    Require(registry.table.KeyCount() == 100 && registry.table.TableSize() == 512, "the table shrinks with its symbols");
    for (int index = 0; index < 100; ++index) {
        const String name = Latin1("symbol " + std::to_string(index));
        Require(_ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &name).impl == symbols[index].impl, "lookup after shrinking");
    }

    if (type == SymbolRegistryType::PrivateSymbol) _ZN3WTF14SymbolRegistryD1Ev(&registry);
    else _ZN3WTF14SymbolRegistryD2Ev(&registry);
    Require(symbols[7].impl->refCount == 2 && !static_cast<RegisteredSymbolImpl*>(symbols[7].impl)->symbolRegistry, "symbols outlive the registry");
}

void TestRegistryWithoutType() {
    const String key = Latin1("key");
    for (const auto& [sdkVersion, flags] : {std::pair{ProgramSdk::Sdk300, 2u}, {ProgramSdk::Sdk800, 6u}, {ProgramSdk::Sdk900, 6u}}) {
        ProgramSdk::Use(sdkVersion);
        SymbolRegistry registry{};
        registry.symbolType = SymbolRegistryType::PrivateSymbol;
        {
            const String symbol = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &key);
            Require(static_cast<const RegisteredSymbolImpl*>(symbol.impl)->flags == flags, "the oldest registry ends before the type");
        }
        _ZN3WTF14SymbolRegistryD1Ev(&registry);
    }
}

void TestRegistryReferences() {
    const String key = Latin1("key");
    const String kept = Latin1("kept");
    for (const auto& [sdkVersion, holdsReferences] : {std::pair{ProgramSdk::Sdk300, false}, {ProgramSdk::Sdk800, false}, {ProgramSdk::Sdk900, true}}) {
        ProgramSdk::Use(sdkVersion);
        SymbolRegistry registry{};
        unsigned hash = 0;
        {
            const String symbol = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &key);
            hash = static_cast<const RegisteredSymbolImpl*>(symbol.impl)->hashForSymbolShiftedWithFlagCount;
            Require(symbol.impl->refCount == (holdsReferences ? 4u : 2u), "the registry holds its symbols from 9.00 on");
        }
        Require(registry.table.KeyCount() == (holdsReferences ? 1u : 0u) && key.impl->refCount == (holdsReferences ? 4u : 2u), "a released symbol stays in the registry from 9.00 on");
        {
            const String again = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &key);
            Require((static_cast<const RegisteredSymbolImpl*>(again.impl)->hashForSymbolShiftedWithFlagCount == hash) == holdsReferences, "a released key gives the same symbol from 9.00 on");
        }
        const String survivor = _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(&registry, &kept);
        _ZN3WTF14SymbolRegistryD1Ev(&registry);
        Require(survivor.impl->refCount == 2 && !static_cast<RegisteredSymbolImpl*>(survivor.impl)->symbolRegistry, "a symbol in use outlives the registry");
        Require(key.impl->refCount == 2, "the registry releases its symbols");
    }
    ProgramSdk::Use(0);
}

struct FreeCall {
    ExternalStringImpl* string{nullptr};
    void* buffer{nullptr};
    unsigned size{0};
    int calls{0};
    int destructions{0};
};

struct Callable : ExternalStringFreeCallable {
    FreeCall* record;
};

void APS5_VABI DestroyCallable_nid_no_patch(ExternalStringFreeCallable* self) {
    ++static_cast<Callable*>(self)->record->destructions;
}

void APS5_VABI CallFree_nid_no_patch(ExternalStringFreeCallable* self, ExternalStringImpl* string, void* buffer, unsigned size) {
    FreeCall& record = *static_cast<Callable*>(self)->record;
    ++record.calls;
    record.string = string;
    record.buffer = buffer;
    record.size = size;
}

const ExternalStringFreeVtable CallableVtable{DestroyCallable_nid_no_patch, DestroyCallable_nid_no_patch, CallFree_nid_no_patch};

void TestExternalStrings() {
    const unsigned char narrow[] = "outside";
    FreeCall record;
    Callable callable{{&CallableVtable}, &record};
    ExternalStringFreeFunction function{&callable};
    {
        const String string = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(narrow, 7, &function);
        Require(!function.callable, "the free function moves into the string");
        Require(string.impl->data == narrow && string.impl->hashAndFlags == (StringImplIs8Bit | BufferExternal), "external 8-bit string");
        record.string = static_cast<ExternalStringImpl*>(string.impl);
    }
    Require(record.calls == 1 && record.destructions == 1 && record.buffer == narrow && record.size == 7 + 24, "releasing frees the buffer once");

    const char16_t wide[] = u"outside";
    function.callable = &callable;
    const String string = _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(wide, 7, &function);
    Require(string.impl->hashAndFlags == BufferExternal, "external 16-bit string");
    {
        const String symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(string.impl);
        Require(string.impl->refCount == 4, "an external string can own a symbol");
    }
    ++string.impl->refCount;
    --string.impl->refCount;
    const_cast<String&>(string) = String();
    Require(record.calls == 2 && record.buffer == wide && record.size == 14 + 24, "16-bit buffers count two bytes a character");
}

void TestAdopt() {
    StringBuffer buffer{4, _ZN3WTF10fastMallocEm(8)};
    std::memcpy(buffer.data, "abcd", 4);
    void* data = buffer.data;
    const String narrow = _ZN3WTF10StringImpl5adoptEONS_12StringBufferIhEE(&buffer);
    Require(narrow.impl->data == data && !buffer.data && narrow.impl->length == 4 && narrow.impl->hashAndFlags == (StringImplIs8Bit | BufferOwned), "adopted 8-bit buffer");
    StringBuffer wideBuffer{2, _ZN3WTF10fastMallocEm(4)};
    std::memcpy(wideBuffer.data, u"xy", 4);
    const String wide = _ZN3WTF10StringImpl5adoptEONS_12StringBufferIDsEE(&wideBuffer);
    Require(wide.impl->hashAndFlags == BufferOwned && !wideBuffer.data, "adopted 16-bit buffer");
    StringBuffer shrunk{0, _ZN3WTF10fastMallocEm(4)};
    Require(_ZN3WTF10StringImpl5adoptEONS_12StringBufferIhEE(&shrunk).impl == EmptyStringImpl() && shrunk.data, "an empty buffer stays with its owner");
    _ZN3WTF8fastFreeEPv(shrunk.data);
}

}

int main() {
    try {
        ProgramSdk::Install();
        TestLayouts();
        TestSymbols();
        TestSymbolOwnerRelease();
        TestRegistry(SymbolRegistryType::PublicSymbol);
        TestRegistry(SymbolRegistryType::PrivateSymbol);
        TestRegistryWithoutType();
        TestRegistryReferences();
        TestExternalStrings();
        TestAdopt();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "WTF symbol tests passed\n";
    return 0;
}
