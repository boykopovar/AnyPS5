#include "prx/libSceIcu/CharStringClone.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t UsingDefaultWarning = -127;
constexpr std::size_t ObjectSize = 64;
constexpr std::size_t Capacity = 8;
constexpr std::size_t NeedToRelease = 12;
constexpr std::size_t StackArray = 13;
constexpr std::size_t Length = 56;
constexpr std::int32_t StackCapacity = 40;
constexpr std::int32_t Untouched = 99;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "char string clone test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "char string clone test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    return false;
}

int liveAllocations = 0;
bool failAllocations = false;
std::vector<std::size_t> requests;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    requests.push_back(size);
    if (failAllocations) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

void ExpectRequests(std::vector<std::size_t> expected, const char* what) {
    ExpectInt(static_cast<std::int64_t>(requests.size()), static_cast<std::int64_t>(expected.size()), what);
    for (std::size_t i = 0; i < expected.size(); ++i) ExpectInt(static_cast<std::int64_t>(requests[i]), static_cast<std::int64_t>(expected[i]), what);
    requests.clear();
}

template <typename T>
T Get(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename T>
void Put(void* object, std::size_t offset, T value) {
    std::memcpy(static_cast<unsigned char*>(object) + offset, &value, sizeof(value));
}

struct alignas(8) String {
    unsigned char bytes[ObjectSize + 16];

    explicit String(const std::string& text) {
        std::memset(bytes, 0xa5, sizeof(bytes));
        Put<char*>(bytes, 0, Stack());
        Put<std::int32_t>(bytes, Capacity, StackCapacity);
        Put<std::int8_t>(bytes, NeedToRelease, 0);
        std::memcpy(Stack(), text.c_str(), text.size() + 1);
        Put<std::int32_t>(bytes, Length, static_cast<std::int32_t>(text.size()));
    }

    void* get() {
        return bytes;
    }

    char* Stack() {
        return reinterpret_cast<char*>(bytes + StackArray);
    }

    char* Data() const {
        return Get<char*>(bytes, 0);
    }

    bool OnStack() {
        return Data() == Stack() && Get<std::int32_t>(bytes, Capacity) == StackCapacity && Get<std::int8_t>(bytes, NeedToRelease) == 0;
    }

    void UseHeap(char* data, std::int32_t capacity, std::int32_t length) {
        Put<char*>(bytes, 0, data);
        Put<std::int32_t>(bytes, Capacity, capacity);
        Put<std::int8_t>(bytes, NeedToRelease, 1);
        Put<std::int32_t>(bytes, Length, length);
    }

    void Alias(char* data, std::int32_t capacity) {
        Put<char*>(bytes, 0, data);
        Put<std::int32_t>(bytes, Capacity, capacity);
        Put<std::int8_t>(bytes, NeedToRelease, 0);
    }

    bool CanaryIntact() const {
        for (std::size_t i = ObjectSize; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }
};

const auto Clone = &_ZNK6icu_6810CharString9cloneDataER10UErrorCode_nid_postfix;
const auto Orphan = &_ZN6icu_6815MaybeStackArrayIcLi40EE13orphanOrCloneEiRi_nid_postfix;

void Cloning() {
    String text("abc");
    std::int32_t status = Success;
    char* copy = Clone(text.get(), &status);
    ExpectRequests({4}, "cloneData asks for the length and the terminator");
    Expect(copy && std::memcmp(copy, "abc", 4) == 0, "cloneData copies the text and its terminator");
    ExpectInt(status, Success, "cloneData keeps a success status");
    Expect(text.OnStack() && text.CanaryIntact(), "cloneData leaves the string alone");
    uprv_free_nid_postfix(copy);

    String empty("");
    copy = Clone(empty.get(), &status);
    ExpectRequests({1}, "an empty string asks for the terminator");
    Expect(copy && copy[0] == 0, "an empty string clones its terminator");
    uprv_free_nid_postfix(copy);

    std::string longText(50, 'x');
    for (std::size_t i = 0; i < longText.size(); ++i) longText[i] = static_cast<char>('a' + i % 26);
    auto* heap = static_cast<char*>(uprv_malloc_nid_postfix(64));
    std::memcpy(heap, longText.c_str(), longText.size() + 1);
    String grown("");
    grown.UseHeap(heap, 64, 50);
    requests.clear();
    copy = Clone(grown.get(), &status);
    ExpectRequests({51}, "a heap string asks for its length and the terminator");
    Expect(copy && copy != heap && std::memcmp(copy, longText.c_str(), 51) == 0, "a heap string is copied, not handed over");
    Expect(grown.Data() == heap, "cloneData keeps the heap buffer");
    uprv_free_nid_postfix(copy);
    uprv_free_nid_postfix(heap);

    status = UsingDefaultWarning;
    copy = Clone(text.get(), &status);
    Expect(copy && std::memcmp(copy, "abc", 4) == 0, "a warning status still clones");
    ExpectInt(status, UsingDefaultWarning, "a warning status is kept");
    uprv_free_nid_postfix(copy);
    requests.clear();

    status = IllegalArgument;
    Expect(Clone(nullptr, &status) == nullptr, "a failed status returns null without reading the string");
    ExpectInt(status, IllegalArgument, "a failed status is kept");
    ExpectRequests({}, "a failed status allocates nothing");

    status = Success;
    failAllocations = true;
    copy = Clone(text.get(), &status);
    failAllocations = false;
    Expect(copy == nullptr, "a failed allocation returns null");
    ExpectInt(status, MemoryAllocationError, "a failed allocation sets U_MEMORY_ALLOCATION_ERROR");
    ExpectRequests({4}, "the failed allocation");
    ExpectInt(liveAllocations, 0, "every clone is freed");
}

void Orphaning() {
    auto* heap = static_cast<char*>(uprv_malloc_nid_postfix(64));
    std::memcpy(heap, "heap", 5);
    String owned("");
    owned.UseHeap(heap, 64, 4);
    requests.clear();
    std::int32_t capacity = Untouched;
    Expect(Orphan(owned.get(), 10, &capacity) == heap, "a heap array is handed over");
    ExpectInt(capacity, 10, "a handed over array reports the requested length, not its capacity");
    Expect(owned.OnStack() && owned.CanaryIntact(), "the array goes back to its stack array");
    ExpectInt(Get<std::int32_t>(owned.bytes, Length), 4, "orphanOrClone leaves the CharString length alone");
    ExpectRequests({}, "handing over allocates nothing");

    String negative("");
    negative.UseHeap(heap, 64, 4);
    Expect(Orphan(negative.get(), -5, &capacity) == heap, "a heap array is handed over for any length");
    ExpectInt(capacity, -5, "a handed over array reports a negative length as is");
    Expect(negative.OnStack(), "the array goes back to its stack array after a negative length");
    uprv_free_nid_postfix(heap);

    String text("stack text");
    capacity = Untouched;
    Expect(Orphan(text.get(), 0, &capacity) == nullptr, "a stack array with length 0 returns null");
    Expect(Orphan(text.get(), -1, &capacity) == nullptr, "a stack array with a negative length returns null");
    ExpectInt(capacity, Untouched, "returning null leaves the result capacity alone");
    ExpectRequests({}, "returning null allocates nothing");

    char* copy = Orphan(text.get(), 5, &capacity);
    ExpectRequests({5}, "a stack array is cloned with the requested length");
    Expect(copy && std::memcmp(copy, "stack", 5) == 0, "the clone holds the first bytes");
    ExpectInt(capacity, 5, "the clone reports its length");
    Expect(text.OnStack() && std::memcmp(text.Stack(), "stack text", 11) == 0, "cloning keeps the stack array");
    uprv_free_nid_postfix(copy);

    copy = Orphan(text.get(), 100, &capacity);
    ExpectRequests({40}, "the length is limited to the capacity");
    Expect(copy && std::memcmp(copy, text.Stack(), 40) == 0, "the clone holds the whole stack array");
    ExpectInt(capacity, 40, "the limited length");
    uprv_free_nid_postfix(copy);

    char outside[8] = {'o', 'u', 't', 's', 'i', 'd', 'e', '!'};
    String aliased("alias");
    aliased.Alias(outside, 8);
    copy = Orphan(aliased.get(), 20, &capacity);
    ExpectRequests({8}, "an aliased array is limited to its own capacity");
    Expect(copy && std::memcmp(copy, outside, 8) == 0, "an aliased array is cloned from the alias");
    ExpectInt(capacity, 8, "the aliased length");
    Expect(aliased.OnStack() && std::memcmp(aliased.Stack(), "alias", 6) == 0, "an aliased array goes back to its stack array");
    uprv_free_nid_postfix(copy);

    String failed("abc");
    failed.Alias(outside, 8);
    capacity = Untouched;
    failAllocations = true;
    Expect(Orphan(failed.get(), 4, &capacity) == nullptr, "a failed allocation returns null");
    failAllocations = false;
    ExpectRequests({4}, "the failed clone");
    ExpectInt(capacity, Untouched, "a failed allocation leaves the result capacity alone");
    Expect(failed.Data() == outside, "a failed allocation keeps the alias");
    ExpectInt(liveAllocations, 0, "every block is freed");
}

void Faulting() {
    String text("abc");
    std::int32_t status = Success;
    Expect(Faults([&] { Clone(text.get(), nullptr); }), "a null status faults");
    Expect(Faults([&] { Clone(nullptr, &status); }), "a null string faults");
    String unreadable("");
    unreadable.Alias(reinterpret_cast<char*>(std::uintptr_t{0x10}), StackCapacity);
    Put<std::int32_t>(unreadable.bytes, Length, 3);
    Expect(Faults([&] { Clone(unreadable.get(), &status); }), "an unreadable buffer faults");
    ExpectRequests({4}, "the clone of an unreadable buffer is allocated before the copy");
    ExpectInt(liveAllocations, 0, "cloneData frees its block when the copy faults");

    std::int32_t capacity = Untouched;
    Expect(Faults([&] { Orphan(nullptr, 4, &capacity); }), "a null array faults");
    Expect(Faults([&] { Orphan(unreadable.get(), 3, &capacity); }), "cloning an unreadable array faults");
    ExpectRequests({3}, "the clone of an unreadable array is allocated before the copy");
    ExpectInt(liveAllocations, 0, "orphanOrClone frees its clone when the copy faults");
    ExpectInt(capacity, Untouched, "a faulting clone leaves the result capacity alone");

    String stack("stack");
    Expect(Faults([&] { Orphan(stack.get(), 3, nullptr); }), "a null result capacity faults after the clone");
    ExpectRequests({3}, "the clone is allocated before the result capacity is written");
    ExpectInt(liveAllocations, 0, "orphanOrClone frees its clone when the result capacity faults");
    Expect(stack.OnStack() && std::memcmp(stack.Stack(), "stack", 6) == 0, "the stack array is unchanged");

    auto* heap = static_cast<char*>(uprv_malloc_nid_postfix(16));
    String owned("");
    owned.UseHeap(heap, 16, 0);
    requests.clear();
    Expect(Faults([&] { Orphan(owned.get(), 4, nullptr); }), "a null result capacity faults");
    ExpectRequests({}, "a handover allocates nothing");
    ExpectInt(liveAllocations, 1, "a faulting handover neither frees nor adopts the heap buffer");
    Expect(owned.Data() == heap && Get<std::int8_t>(owned.bytes, NeedToRelease) == 1,
           "the array keeps its heap buffer when the result capacity faults");
    uprv_free_nid_postfix(heap);
    ExpectInt(liveAllocations, 0, "the heap buffer is freed by its owner");
    requests.clear();
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Cloning();
    Orphaning();
    Faulting();
    ExpectInt(liveAllocations, 0, "every block from uprv_malloc is released");
    std::puts("guest ICU CharString clone tests passed");
}
