#include "prx/libSceJson2/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

using namespace SceJson2;

struct Parameter { void* allocator; void* context; std::size_t bufferSize; std::int32_t mode; std::uint32_t reserved[3]; };

static void Require(bool valid, const char* message) {
    if (!valid) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}

static unsigned long g_allocations = 0;

void* APS5_VABI CountAllocate(void*, std::size_t bytes, void*) {
    ++g_allocations;
    return std::malloc(bytes ? bytes : 8);
}

void APS5_VABI CountFree(void*, void* pointer, void*) {
    if (pointer) std::free(pointer);
}

void APS5_VABI CountNotify(void*, int, std::size_t, void*) {}

void* const AllocatorVtable[] = {
    nullptr, nullptr, reinterpret_cast<void*>(&CountAllocate), reinterpret_cast<void*>(&CountFree), reinterpret_cast<void*>(&CountNotify),
};

struct CountingAllocator { void* const* vtable; };

int main() {
    CountingAllocator allocator{AllocatorVtable};
    Parameter parameter{&allocator, nullptr, 0, 2, {}};
    std::uint8_t initializer = 0;
    _ZN3sce4Json11InitializerC1Ev(&initializer);
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_14InitParameter2E(&initializer, reinterpret_cast<const InitParameter2*>(&parameter)) == 0,
            "Initialize degenerate-source tests");

    for (const ValueType degenerateType : {static_cast<ValueType>(5), TypeArray, TypeObject}) {
        Value degenerate{};
        degenerate.type = degenerateType;
        alignas(Value) unsigned char storage[sizeof(Value)]{};
        Value* const destination = reinterpret_cast<Value*>(storage);
        destination->payload = 0x1122334455667788LL;
        const unsigned long before = g_allocations;
        _ZN3sce4Json5ValueC1ERKS1_(destination, &degenerate);
        Require(g_allocations == before, "A degenerate collection source must not allocate");
        Require(destination->type == TypeNull, "A degenerate source must leave the destination type null");
        Require(destination->parent == nullptr && destination->auxiliary == nullptr,
                "A degenerate source must leave null ownership metadata");
        Require(destination->payload == 0x1122334455667788LL,
                "Default construction must not change inactive payload bytes");
    }

    {
        Value destination{};
        _ZN3sce4Json5ValueC1El(&destination, 424242);
        Value source{};
        source.type = TypeObject;
        const unsigned long before = g_allocations;
        Value* const returned = _ZN3sce4Json5ValueaSERKS1_(&destination, &source);
        Require(g_allocations == before, "Assignment from a degenerate source must not allocate");
        Require(returned == &destination, "Assignment from a degenerate source must return the destination");
        Require(destination.type == TypeInteger && destination.integer == 424242,
                "A degenerate source must not modify the destination");
        _ZN3sce4Json5ValueD1Ev(&destination);
    }

    {
        Value destination{};
        _ZN3sce4Json5ValueC1El(&destination, 424242);
        Value source{};
        source.type = TypeArray;
        const unsigned long before = g_allocations;
        _ZN3sce4Json5Value3setERKS1_(&destination, &source);
        Require(g_allocations == before, "set from a degenerate source must not allocate");
        Require(destination.type == TypeInteger && destination.integer == 424242,
                "set from a degenerate source must leave the destination unchanged");
        _ZN3sce4Json5ValueD1Ev(&destination);
    }

    {
        Value left{};
        _ZN3sce4Json5ValueC1El(&left, 424242);
        Value right{};
        right.type = TypeObject;
        const unsigned long before = g_allocations;
        _ZN3sce4Json5Value4swapERS1_(&left, &right);
        Require(g_allocations == before, "swapping with a degenerate operand must not allocate");
        Require(left.type == TypeInteger && left.integer == 424242,
                "swapping with a degenerate operand must leave a healthy operand unchanged");
        Require(right.type == TypeObject && right.payload == 0,
                "swapping with a degenerate operand must leave the degenerate operand unchanged");
        _ZN3sce4Json5ValueD1Ev(&left);
    }
    {
        Value left{};
        left.type = TypeObject;
        Value right{};
        _ZN3sce4Json5ValueC1El(&right, 424242);
        const unsigned long before = g_allocations;
        _ZN3sce4Json5Value4swapERS1_(&left, &right);
        Require(g_allocations == before, "swapping with a degenerate operand must not allocate");
        Require(left.type == TypeObject && left.payload == 0,
                "swapping with a degenerate operand must leave the degenerate operand unchanged");
        Require(right.type == TypeInteger && right.integer == 424242,
                "swapping with a degenerate operand must leave a healthy operand unchanged");
        _ZN3sce4Json5ValueD1Ev(&right);
    }

    {
        Value degenerate{};
        degenerate.type = TypeArray;
        Require(_ZNK3sce4Json5Value8getArrayEv(&degenerate) == nullptr,
                "getArray on a degenerate source must return null");
        degenerate.type = TypeObject;
        Require(_ZNK3sce4Json5Value9getObjectEv(&degenerate) == nullptr,
                "getObject on a degenerate source must return null");
        degenerate.type = TypeString;
        Require(_ZNK3sce4Json5Value9getStringEv(&degenerate) == nullptr,
                "getString on a degenerate source must return null");
    }

    {
        const char document[] = "[1]";
        Value source{};
        Require(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm(&source, document, std::strlen(document)) == 0,
                "Parse the healthy source");
        Value destination{};
        _ZN3sce4Json5ValueC1ERKS1_(&destination, &source);
        Require(destination.type == TypeArray, "A healthy source must still copy");
        _ZN3sce4Json5ValueD1Ev(&destination);
        _ZN3sce4Json5ValueD1Ev(&source);
    }

    return 0;
}