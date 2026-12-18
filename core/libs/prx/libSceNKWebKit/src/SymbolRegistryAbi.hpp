#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace NKWebKit::WtfAbi {

struct SymbolRegistry;

struct SymbolImpl : StringImpl {
    StringImpl* owner;
    unsigned hashForSymbolShiftedWithFlagCount;
    unsigned flags;
};

struct RegisteredSymbolImpl : SymbolImpl {
    SymbolRegistry* symbolRegistry;
};

enum class SymbolRegistryType : std::uint8_t {
    PublicSymbol = 0,
    PrivateSymbol = 1,
};

struct SymbolRegistry {
    StringImpl** table;
    SymbolRegistryType symbolType;
};

inline constexpr unsigned StringRefCountFlagIsStatic = 0x1u;
inline constexpr unsigned StringRefCountIncrement = 0x2u;
inline constexpr unsigned StringBufferMask = 0x3u;
inline constexpr unsigned StringBufferInternal = 0x0u;
inline constexpr unsigned StringBufferOwned = 0x1u;
inline constexpr unsigned StringBufferSubstring = 0x2u;
inline constexpr unsigned StringBufferExternal = 0x3u;
inline constexpr unsigned StringHashFlag8Bit = 1u << 2;
inline constexpr unsigned StringHashFlagAtom = 1u << 4;
inline constexpr unsigned StringHashFlagSymbol = 1u << 5;
inline constexpr unsigned StringHashFlagCount = 8u;

inline constexpr unsigned SymbolFlagDefault = 0u;
inline constexpr unsigned SymbolFlagIsNullSymbol = 0b001u;
inline constexpr unsigned SymbolFlagIsRegistered = 0b010u;
inline constexpr unsigned SymbolFlagIsPrivate = 0b100u;

void ReleaseRegisteredSymbol(StringImpl* impl);

struct RegisteredSymbolRef {
    RegisteredSymbolImpl* ptr;
    RegisteredSymbolRef() : ptr(nullptr) {}
    explicit RegisteredSymbolRef(RegisteredSymbolImpl* value) : ptr(value) {}
    RegisteredSymbolRef(const RegisteredSymbolRef& other) : ptr(other.ptr) {
        if (ptr) ptr->refCount += StringRefCountIncrement;
    }
    RegisteredSymbolRef(RegisteredSymbolRef&& other) noexcept : ptr(std::exchange(other.ptr, nullptr)) {}
    ~RegisteredSymbolRef() { ReleaseRegisteredSymbol(ptr); }
    RegisteredSymbolRef& operator=(RegisteredSymbolRef other) noexcept {
        std::swap(ptr, other.ptr);
        return *this;
    }
};

static_assert(sizeof(SymbolImpl) == 40);
static_assert(alignof(SymbolImpl) == 8);
static_assert(offsetof(SymbolImpl, owner) == 24);
static_assert(offsetof(SymbolImpl, hashForSymbolShiftedWithFlagCount) == 32);
static_assert(offsetof(SymbolImpl, flags) == 36);
static_assert(sizeof(RegisteredSymbolImpl) == 48);
static_assert(alignof(RegisteredSymbolImpl) == 8);
static_assert(offsetof(RegisteredSymbolImpl, symbolRegistry) == 40);
static_assert(sizeof(SymbolRegistryType) == 1);
static_assert(sizeof(SymbolRegistry) == 16);
static_assert(alignof(SymbolRegistry) == 8);
static_assert(offsetof(SymbolRegistry, table) == 0);
static_assert(offsetof(SymbolRegistry, symbolType) == 8);
static_assert(sizeof(RegisteredSymbolRef) == 8);
static_assert(alignof(RegisteredSymbolRef) == 8);
static_assert(offsetof(RegisteredSymbolRef, ptr) == 0);
static_assert(!std::is_trivially_destructible_v<RegisteredSymbolRef>);

}  // namespace NKWebKit::WtfAbi
