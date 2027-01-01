#include "prx/libSceJsc/include/WtfStringCreateExports.hpp"
#include "prx/libSceNKWebKit/include/WtfAtomStringExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>

using Impl = NKWebKit::WtfAbi::StringImpl;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "StringImpl::destroy check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

constexpr unsigned Flag8Bit = 1u << 2;
constexpr unsigned FlagAtom = 1u << 4;

Impl* FromJsc(Jsc::WtfAbi::String string) {
    return reinterpret_cast<Impl*>(string.Release());
}

Impl* Make(unsigned ownership, const void* data, unsigned length, std::size_t bytes = sizeof(Impl)) {
    auto* impl = static_cast<Impl*>(_ZN3WTF10fastMallocEm(bytes));
    Require(impl != nullptr);
    impl->refCount = 2;
    impl->length = length;
    impl->data = data;
    impl->hashAndFlags = Flag8Bit | ownership;
    return impl;
}

template<typename Error, typename Function> bool Throws(Function function) {
    try {
        function();
    } catch (const Error&) {
        return true;
    }
    return false;
}

void FreesLibSceJscStrings() {
    const unsigned char text[] = "destroyed";
    Impl* copied = FromJsc(_ZN3WTF10StringImpl6createEPKh(text));
    Require(copied != nullptr && copied->refCount == 2 && copied->length == 9);
    _ZN3WTF10StringImpl7destroyEPS0_(copied);

    static const unsigned char borrowed[] = "borrowed";
    Impl* view = FromJsc(_ZN3WTF10StringImpl20createWithoutCopyingEPKhj(borrowed, 8));
    Require(view != nullptr && view->data == borrowed);
    _ZN3WTF10StringImpl7destroyEPS0_(view);
    Require(std::memcmp(borrowed, "borrowed", 8) == 0);
}

void FreesOwnedBuffers() {
    auto* characters = static_cast<unsigned char*>(_ZN3WTF10fastMallocEm(4));
    std::memcpy(characters, "own!", 4);
    _ZN3WTF10StringImpl7destroyEPS0_(Make(1, characters, 4));
}

void ReleasesSubstringOwners() {
    const unsigned char text[] = "substring owner";
    Impl* owner = FromJsc(_ZN3WTF10StringImpl6createEPKh(text));
    owner->refCount += 2;
    Impl* shared = Make(2, owner->data, 9, sizeof(Impl) + sizeof(Impl*));
    *reinterpret_cast<Impl**>(reinterpret_cast<unsigned char*>(shared) + sizeof(Impl)) = owner;
    _ZN3WTF10StringImpl7destroyEPS0_(shared);
    Require(owner->refCount == 2);

    Impl* last = Make(2, owner->data, 9, sizeof(Impl) + sizeof(Impl*));
    *reinterpret_cast<Impl**>(reinterpret_cast<unsigned char*>(last) + sizeof(Impl)) = owner;
    _ZN3WTF10StringImpl7destroyEPS0_(last);
}

void RemovesAtomsFromTheTable() {
    static const unsigned char characters[] = "destroyed atom";
    NKWebKit::WtfAbi::String added = _ZN3WTF14AtomStringImpl3addEPKhj(characters, 14);
    Impl* atom = std::exchange(added.impl, nullptr);
    Require(atom->refCount == 2 && (atom->hashAndFlags & FlagAtom));
    _ZN3WTF10StringImpl7destroyEPS0_(atom);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(characters, 14).impl);
}

void LeavesAtomsOfOtherTablesAllocated() {
    static const unsigned char characters[] = "x";
    Impl* atom = Make(0, characters, 1);
    atom->hashAndFlags |= FlagAtom;
    _ZN3WTF10StringImpl7destroyEPS0_(atom);
    Require(atom->refCount == 0 && atom->data == characters);
    _ZN3WTF8fastFreeEPv(atom);
}

void ReleasesAtomsUnderSymbols() {
    static const unsigned char characters[] = "atom under a symbol";
    {
        const NKWebKit::WtfAbi::String symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(_ZN3WTF14AtomStringImpl3addEPKhj(characters, 19).impl);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(characters, 19).impl != nullptr);
    }
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(characters, 19).impl);
}

struct FreeCalls : NKWebKit::WtfAbi::ExternalStringFreeCallable {
    unsigned calls;
    unsigned destructions;
};

void APS5_VABI DestroyFree_nid_no_patch(NKWebKit::WtfAbi::ExternalStringFreeCallable* self) {
    ++static_cast<FreeCalls*>(self)->destructions;
}

void APS5_VABI CallFree_nid_no_patch(NKWebKit::WtfAbi::ExternalStringFreeCallable* self, NKWebKit::WtfAbi::ExternalStringImpl*, void*, unsigned) {
    ++static_cast<FreeCalls*>(self)->calls;
}

void FreesTheBufferOfExternalAtoms() {
    static const unsigned char characters[] = "external atom";
    static const NKWebKit::WtfAbi::ExternalStringFreeVtable vtable{DestroyFree_nid_no_patch, DestroyFree_nid_no_patch, CallFree_nid_no_patch};
    FreeCalls record{{&vtable}, 0, 0};
    NKWebKit::WtfAbi::ExternalStringFreeFunction function{&record};
    {
        const NKWebKit::WtfAbi::String string = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(characters, 13, &function);
        const NKWebKit::WtfAbi::String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(string.impl);
        Require(atom.impl == string.impl && (atom.impl->hashAndFlags & FlagAtom) && !record.calls);
    }
    Require(record.calls == 1 && record.destructions == 1);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(characters, 13).impl);
}

void RejectsNull() {
    Require(Throws<std::invalid_argument>([] { _ZN3WTF10StringImpl7destroyEPS0_(nullptr); }));
}

}

int main() {
    FreesLibSceJscStrings();
    FreesOwnedBuffers();
    ReleasesSubstringOwners();
    RemovesAtomsFromTheTable();
    LeavesAtomsOfOtherTablesAllocated();
    ReleasesAtomsUnderSymbols();
    FreesTheBufferOfExternalAtoms();
    RejectsNull();
    std::puts("StringImpl::destroy tests passed");
    return 0;
}
