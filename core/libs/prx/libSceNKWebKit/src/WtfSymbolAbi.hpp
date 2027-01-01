#pragma once

#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

constexpr unsigned StringImplIs8Bit = 1u << 2;
constexpr unsigned StringImplIsAtom = 1u << 4;
constexpr unsigned StringImplIsSymbol = 1u << 5;
constexpr unsigned StringImplFlagCount = 8;

enum StringBufferOwnership : unsigned { BufferInternal, BufferOwned, BufferSubstring, BufferExternal };
constexpr unsigned StringImplOwnershipMask = 3;

constexpr unsigned SymbolIsNull = 0b001;
constexpr unsigned SymbolIsRegistered = 0b010;
constexpr unsigned SymbolIsPrivate = 0b100;

struct SymbolImpl : StringImpl {
    StringImpl* owner;
    unsigned hashForSymbolShiftedWithFlagCount;
    unsigned flags;
};

struct SymbolRegistry;

struct RegisteredSymbolImpl : SymbolImpl {
    SymbolRegistry* symbolRegistry;
};

struct SymbolRegistryKey {
    StringImpl* impl;
    unsigned hash;
};

struct SymbolRegistryTraits {
    using Entry = SymbolRegistryKey;
    using Key = SymbolRegistryKey;

    static bool IsEmpty(const Entry& entry) { return !entry.impl; }
    static bool IsDeleted(const Entry& entry) { return entry.impl == reinterpret_cast<StringImpl*>(-1); }
    static void MarkDeleted(Entry& entry) { entry = {reinterpret_cast<StringImpl*>(-1), 0}; }
    static const Key& KeyOf(const Entry& entry) { return entry; }
    static void Store(Entry& entry, const Key& key) { entry = key; }
    static unsigned Hash(const Key& key) { return key.hash; }
    static bool Matches(const Entry& entry, const Key& key);
};

enum class SymbolRegistryType : std::uint8_t { PublicSymbol, PrivateSymbol };

struct SymbolRegistry {
    HashTable<SymbolRegistryTraits> table;
    SymbolRegistryType symbolType;
};

void RemoveRegisteredSymbol(RegisteredSymbolImpl* symbol);

struct ExternalStringImpl;
struct ExternalStringFreeCallable;

struct ExternalStringFreeVtable {
    void (APS5_VABI* completeDestructor)(ExternalStringFreeCallable* self);
    void (APS5_VABI* deletingDestructor)(ExternalStringFreeCallable* self);
    void (APS5_VABI* call)(ExternalStringFreeCallable* self, ExternalStringImpl* string, void* buffer, unsigned size);
};

struct ExternalStringFreeCallable {
    const ExternalStringFreeVtable* vtable;
};

struct ExternalStringFreeFunction {
    ExternalStringFreeCallable* callable;
};

struct ExternalStringImpl : StringImpl {
    ExternalStringFreeFunction free;
};

struct StringBuffer {
    unsigned length;
    void* data;
};

static_assert(sizeof(SymbolImpl) == 40);
static_assert(sizeof(RegisteredSymbolImpl) == 48);
static_assert(sizeof(SymbolRegistryKey) == 16);
static_assert(offsetof(SymbolRegistryKey, impl) == 0);
static_assert(offsetof(SymbolRegistryKey, hash) == 8);
static_assert(sizeof(SymbolRegistry) == 16);
static_assert(offsetof(SymbolRegistry, table) == 0);
static_assert(offsetof(SymbolRegistry, symbolType) == 8);
static_assert(sizeof(ExternalStringImpl) == 32);
static_assert(sizeof(ExternalStringFreeVtable) == 24);
static_assert(sizeof(StringBuffer) == 16);
static_assert(offsetof(StringBuffer, length) == 0);
static_assert(offsetof(StringBuffer, data) == 8);

}  // namespace NKWebKit::WtfAbi
