#include "prx/libSceJson2/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <vector>

using namespace SceJson2;

struct Parameter { void* allocator; void* context; std::size_t bufferSize; std::int32_t mode; std::uint32_t reserved[3]; };
static void Require(bool valid, const char* message) {
    if (!valid) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}
struct ArrayTrace {
    std::map<void*, std::size_t> live;
    std::vector<std::size_t> requests;
    int budget = -1;
    unsigned notifications = 0;
};
static void* APS5_VABI AllocateArray(void*, std::size_t bytes, void* context) {
    auto& trace = *static_cast<ArrayTrace*>(context); trace.requests.push_back(bytes);
    if (trace.budget == 0) return nullptr;
    if (trace.budget > 0) --trace.budget;
    void* memory = std::malloc(bytes);
    Require(memory != nullptr, "Tracking allocator requires host memory");
    std::memset(memory, 0xa5, bytes); trace.live.emplace(memory, bytes); return memory;
}
static void APS5_VABI FreeArray(void*, void* memory, void* context) {
    if (!memory) return;
    auto& trace = *static_cast<ArrayTrace*>(context);
    Require(trace.live.erase(memory) == 1, "Array must release through its owning allocator"); std::free(memory);
}
static void APS5_VABI NotifyArray(void*, int error, std::size_t bytes, void* context) {
    auto& trace = *static_cast<ArrayTrace*>(context);
    Require(static_cast<unsigned>(error) == 0x80848102 && trace.requests.back() == bytes, "Array notification must identify the failed allocation"); ++trace.notifications;
}
static void* const ArrayVtable[]{nullptr, nullptr, reinterpret_cast<void*>(AllocateArray), reinterpret_cast<void*>(FreeArray), reinterpret_cast<void*>(NotifyArray)};
struct ArrayAllocator { void* const* vtable = ArrayVtable; };

static std::size_t Count(const ArrayTrace& trace) { return trace.requests.size(); }
static std::size_t Live(const ArrayTrace& trace) { return trace.live.size(); }

static Array MakeArray(ArrayTrace& trace, Array& array) {
    _ZN3sce4Json5ArrayC1Ev(&array);
    Value value{};
    for (int number : {10, 20, 30}) {
        _ZN3sce4Json5ValueC1El(&value, number);
        _ZN3sce4Json5Array9push_backERKNS0_5ValueE(&array, &value);
        _ZN3sce4Json5ValueD1Ev(&value);
    }
    (void)trace;
    return array;
}

static std::uint64_t HeaderCount(const void* items) {
    Require(items != nullptr, "Saved array header must exist");
    return reinterpret_cast<const std::uint64_t*>(items)[1];
}

static bool ParseThrows(Value* out, const char* text, std::size_t size) {
    try { static_cast<void>(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm(out, text, size)); }
    catch (...) { return true; }
    return false;
}

int main() {
    ArrayTrace trace; ArrayAllocator allocator;
    Parameter parameter{&allocator, &trace, 16384, 2, {}};
    std::uint8_t initializer = 0;
    _ZN3sce4Json11InitializerC1Ev(&initializer);
    Require(_ZN3sce4Json11Initializer10initializeEPKNS0_14InitParameter2E(&initializer, reinterpret_cast<const InitParameter2*>(&parameter)) == 0, "Initialize array aliasing contract");

    {
        Array array{}; MakeArray(trace, array);
        ArrayIterator control{};
        const auto requests = Count(trace); const auto live = Live(trace);
        Require(_ZNK3sce4Json5Array5beginEv(&control, &array) == &control && control.state != nullptr, "Healthy begin must publish a bound iterator");
        Require(Count(trace) == requests + 1, "Healthy begin must allocate exactly one iterator state");
        _ZN3sce4Json5Array8iteratorD1Ev(&control);
        Require(Live(trace) == live, "Iterator teardown must release its state");
        _ZN3sce4Json5ArrayD1Ev(&array);
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto requests = Count(trace); const auto live = Live(trace);
        Require(_ZNK3sce4Json5Array5beginEv(reinterpret_cast<ArrayIterator*>(&array), &array) == reinterpret_cast<ArrayIterator*>(&array), "Begin with the result aliasing the array must return the result");
        Require(*reinterpret_cast<std::uint64_t*>(&array) == 0, "Begin with an aliased result must publish a null iterator over the array header");
        Require(Count(trace) == requests + 1 && Live(trace) == live, "The aliased begin must admit one iterator state and discard it");
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto requests = Count(trace); const auto live = Live(trace);
        Require(_ZNK3sce4Json5Array3endEv(reinterpret_cast<ArrayIterator*>(&array), &array) == reinterpret_cast<ArrayIterator*>(&array), "End with the result aliasing the array must return the result");
        Require(*reinterpret_cast<std::uint64_t*>(&array) == 0, "End with an aliased result must publish a null iterator over the array header");
        Require(Count(trace) == requests + 1 && Live(trace) == live, "The aliased end must admit one iterator state and discard it");
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        Value item{}; _ZN3sce4Json5ValueC1El(&item, 5);
        const auto requests = Count(trace);
        Require(_ZN3sce4Json5Array6insertERKNS1_8iteratorERKNS0_5ValueE(reinterpret_cast<ArrayIterator*>(&array), &array, &position, &item) == reinterpret_cast<ArrayIterator*>(&array), "Insert with the result aliasing the array must return the result");
        Require(*reinterpret_cast<std::uint64_t*>(&array) != 0, "Insert with an aliased result must publish its new iterator state over the array header");
        Require(HeaderCount(items) == 4, "Insert with an aliased result must still admit the new element");
        Require(Count(trace) == requests + 2, "Insert with an aliased result must allocate exactly the node and the result state");
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        void* oldState = nullptr;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        oldState = position.state;
        Value item{}; _ZN3sce4Json5ValueC1El(&item, 5);
        const auto requests = Count(trace);
        Require(_ZN3sce4Json5Array6insertERKNS1_8iteratorERKNS0_5ValueE(&position, &array, &position, &item) == &position, "Insert with the result aliasing the position must return the result");
        Require(position.state != nullptr && position.state != oldState, "Insert with a position-aliased result must publish a fresh state into the position buffer");
        Require(HeaderCount(items) == 4, "Insert with a position-aliased result must still admit the new element");
        Require(Count(trace) == requests + 2, "Insert with a position-aliased result must allocate exactly the node and the result state");
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        const auto requests = Count(trace); const auto live = Live(trace);
        Require(_ZN3sce4Json5Array5eraseERKNS1_8iteratorE(reinterpret_cast<ArrayIterator*>(&array), &array, &position) == reinterpret_cast<ArrayIterator*>(&array), "Erase with the result aliasing the array must return the result");
        auto* published = reinterpret_cast<void*>(*reinterpret_cast<std::uint64_t*>(&array));
        Require(published != nullptr, "Erase with an aliased result must publish its new iterator state over the array header");
        Require(HeaderCount(items) == 2, "Erase with an aliased result must still remove the element");
        Require(Count(trace) == requests + 1, "Erase with an aliased result must allocate only the result state");
        Require(Live(trace) == live, "Erase with an aliased result must release exactly the erased node");
        _ZN3sce4Json5Array8iteratorD1Ev(&position);
        FreeArray(nullptr, published, &trace);
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        void* oldState = nullptr;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        oldState = position.state;
        const auto requests = Count(trace); const auto live = Live(trace);
        Require(_ZN3sce4Json5Array5eraseERKNS1_8iteratorE(&position, &array, &position) == &position, "Erase with the result aliasing the position must return the result");
        Require(position.state != nullptr && position.state != oldState, "Erase with a position-aliased result must publish a fresh state into the position buffer");
        Require(HeaderCount(items) == 2, "Erase with a position-aliased result must still remove the element");
        Require(Count(trace) == requests + 1, "Erase with a position-aliased result must allocate only the result state");
        Require(Live(trace) == live, "Erase with a position-aliased result must release exactly the erased node");
        _ZN3sce4Json5Array8iteratorD1Ev(&position);
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        Value item{}; _ZN3sce4Json5ValueC1El(&item, 5);
        const auto requests = Count(trace);
        auto* result = reinterpret_cast<ArrayIterator*>(position.state);
        Require(_ZN3sce4Json5Array6insertERKNS1_8iteratorERKNS0_5ValueE(result, &array, &position, &item) == result, "Insert with the result aliasing the position state must return the result");
        Require(*reinterpret_cast<std::uint64_t*>(position.state) != 0, "Insert with a state-aliased result must publish its new iterator state over the position state");
        Require(HeaderCount(items) == 4, "Insert with a state-aliased result must still admit the new element");
        Require(Count(trace) == requests + 2, "Insert with a state-aliased result must allocate exactly the node and the result state");
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        Value item{}; _ZN3sce4Json5ValueC1El(&item, 5);
        const auto requests = Count(trace); const auto live = Live(trace);
        Require(_ZN3sce4Json5Array5eraseERKNS1_8iteratorE(reinterpret_cast<ArrayIterator*>(position.state), &array, &position) == reinterpret_cast<ArrayIterator*>(position.state), "Erase with the result aliasing the position state must return the result");
        Require(*reinterpret_cast<std::uint64_t*>(position.state) != 0, "Erase with a state-aliased result must publish its new iterator state over the position state");
        Require(HeaderCount(items) == 2, "Erase with a state-aliased result must still remove the element");
        Require(Count(trace) == requests + 1, "Erase with a state-aliased result must allocate only the result state");
        Require(Live(trace) == live, "Erase with a state-aliased result must release exactly the erased node");
        _ZN3sce4Json5Array8iteratorD1Ev(&position);
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto* items = array.items;
        ArrayIterator position{}; _ZNK3sce4Json5Array5beginEv(&position, &array);
        Value item{}; _ZN3sce4Json5ValueC1El(&item, 5);
        const auto requests = Count(trace);
        Require(_ZN3sce4Json5Array6insertERKNS1_8iteratorERKNS0_5ValueE(reinterpret_cast<ArrayIterator*>(&item), &array, &position, &item) == reinterpret_cast<ArrayIterator*>(&item), "Insert with the result aliasing the value must return the result");
        Require(*reinterpret_cast<std::uint64_t*>(&item) != 0, "Insert with a value-aliased result must publish its new iterator state over the value");
        Require(HeaderCount(items) == 4, "Insert with a value-aliased result must still admit the new element");
        Require(Count(trace) == requests + 2, "Insert with a value-aliased result must allocate exactly the node and the result state");
    }

    {
        Array source{}; MakeArray(trace, source);
        const auto requests = Count(trace);
        Array copy{};
        _ZN3sce4Json5ArrayC1ERKS1_(&copy, &source);
        Require(copy.items != nullptr && HeaderCount(copy.items) == 3, "A healthy array copy must deep-copy every element");
        Require(Count(trace) > requests, "A healthy array copy must allocate storage");
        _ZN3sce4Json5ArrayD1Ev(&copy);
    }

    {
        Array array{}; MakeArray(trace, array);
        const auto requests = Count(trace); const auto live = Live(trace);
        _ZN3sce4Json5ArrayC1ERKS1_(&array, &array);
        Require(*reinterpret_cast<std::uint64_t*>(&array) == 0, "Copying an array over itself must store the default header");
        Require(Count(trace) == requests && Live(trace) == live, "Self-copying must not allocate or release anything");
    }

    {
        alignas(8) unsigned char block[16]{};
        auto* source = reinterpret_cast<Array*>(&block[0]);
        auto* self = reinterpret_cast<Array*>(&block[4]);
        MakeArray(trace, *source);
        const auto requests = Count(trace); const auto live = Live(trace);
        _ZN3sce4Json5ArrayC1ERKS1_(self, source);
        std::uint64_t header = 1;
        std::memcpy(&header, self, sizeof(header));
        Require(header == 0, "Copying an array over partially overlapping storage must store the default header");
        Require(Count(trace) == requests && Live(trace) == live, "A partially-overlapping copy construction must not allocate or release anything");
    }

    {
        Array array{}; MakeArray(trace, array);
        ArrayIterator source{}; _ZNK3sce4Json5Array5beginEv(&source, &array);
        const auto requests = Count(trace);
        ArrayIterator copy{};
        _ZN3sce4Json5Array8iteratorC1ERKS2_(&copy, &source);
        Require(copy.state != nullptr && copy.state != source.state, "A healthy iterator copy must allocate and bind a fresh state");
        Require(Count(trace) == requests + 1, "A healthy iterator copy must allocate exactly one state");
        _ZN3sce4Json5Array8iteratorD1Ev(&copy);
        _ZN3sce4Json5Array8iteratorD1Ev(&source);
    }

    {
        Array array{}; MakeArray(trace, array);
        ArrayIterator iterator{}; _ZNK3sce4Json5Array5beginEv(&iterator, &array);
        const auto requests = Count(trace); const auto live = Live(trace);
        _ZN3sce4Json5Array8iteratorC1ERKS2_(&iterator, &iterator);
        Require(iterator.state == nullptr, "Copying an iterator over itself must store the default null iterator");
        Require(Count(trace) == requests && Live(trace) == live, "Self-copying an iterator must not allocate or release anything");
    }

    {
        char buffer[64];
        std::memset(buffer, 0, sizeof buffer);
        char* text = buffer + 8;
        std::memcpy(text, "[1,2]", 5);
        Require(ParseThrows(reinterpret_cast<Value*>(buffer), text, 5), "A parse destination overlapping its text buffer remains explicitly unsupported");
    }

    Require(_ZN3sce4Json11Initializer9terminateEv(&initializer) == 0, "Terminate the array aliasing contract");
    std::printf("guest_json_array_aliasing: OK\n");
    return 0;
}
