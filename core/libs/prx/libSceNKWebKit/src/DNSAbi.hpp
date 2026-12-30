#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::NetworkAbi {

enum class DNSError : std::int32_t {
    Unknown,
    CannotResolve,
    Cancelled,
};

struct IPAddressVector {
    void* buffer;
    std::uint32_t capacity;
    std::uint32_t size;
};

struct DNSAddressesOrError {
    union {
        IPAddressVector addresses;
        DNSError error;
    };
    bool hasAddresses;
};

struct DNSCallable;

struct DNSCallableVtable {
    void (APS5_VABI* completeDestructor)(DNSCallable* self);
    void (APS5_VABI* deletingDestructor)(DNSCallable* self);
    void (APS5_VABI* call)(DNSCallable* self, DNSAddressesOrError* result);
};

struct DNSCallable {
    const DNSCallableVtable* vtable;
};

struct DNSCompletionHandler {
    DNSCallable* callable;
};

static_assert(sizeof(DNSAddressesOrError) == 24);
static_assert(offsetof(DNSAddressesOrError, addresses) == 0);
static_assert(offsetof(DNSAddressesOrError, error) == 0);
static_assert(offsetof(DNSAddressesOrError, hasAddresses) == 16);
static_assert(sizeof(DNSCompletionHandler) == 8);

}  // namespace NKWebKit::NetworkAbi
