#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/FilteredBreakIteratorBuilderObject.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t UsingDefault = -127;
constexpr std::size_t BuilderSize = 48;

using Slot = const void*;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FilteredBreakIteratorBuilder object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "FilteredBreakIteratorBuilder object test failed: %s returned %lld, expected %lld\n", what,
                 static_cast<long long>(actual), static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

int liveAllocations = 0;
bool failAllocations = false;
void* nextAllocation = nullptr;
void* releasedPage = nullptr;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    ++liveAllocations;
    if (nextAllocation) return std::exchange(nextAllocation, nullptr);
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

struct ReadOnlyPage {
    void* base = nullptr;
    std::size_t size = 4096;

    ReadOnlyPage() {
#ifdef _WIN32
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
        Expect(base != nullptr, "a read-only page");
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(base != MAP_FAILED, "a read-only page");
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }
};

ReadOnlyPage* readOnlyPage = nullptr;

void* reuseOnRelease = nullptr;

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    if (memory && memory == reuseOnRelease) {
        reuseOnRelease = nullptr;
        std::int32_t reused = Success;
        _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC1ER10UErrorCode_nid_postfix(memory, &reused);
        _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(memory);
    }
    if (readOnlyPage && memory == readOnlyPage->base) {
        releasedPage = memory;
        return;
    }
    std::free(memory);
}

struct alignas(8) StringMemory {
    unsigned char bytes[64]{};
    std::u16string heap;

    explicit StringMemory(const std::u16string& text) {
        const auto length = static_cast<std::int32_t>(text.size());
        if (length <= 27) {
            const auto flags = static_cast<std::int16_t>((length << 5) | 2);
            std::memcpy(bytes + 8, &flags, sizeof(flags));
            std::memcpy(bytes + 10, text.data(), text.size() * sizeof(char16_t));
            return;
        }
        heap = text;
        const auto flags = static_cast<std::int16_t>(0xffe0 | 8);
        const char16_t* array = heap.data();
        std::memcpy(bytes + 8, &flags, sizeof(flags));
        std::memcpy(bytes + 12, &length, sizeof(length));
        std::memcpy(bytes + 16, &length, sizeof(length));
        std::memcpy(bytes + 24, &array, sizeof(array));
    }

    static StringMemory Bogus() {
        StringMemory string(u"");
        const std::int16_t flags = 1;
        std::memcpy(string.bytes + 8, &flags, sizeof(flags));
        return string;
    }

    const void* get() const {
        return bytes;
    }
};

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t index) {
    const Slot* table = nullptr;
    std::memcpy(&table, object, sizeof(table));
    return reinterpret_cast<TFunction>(const_cast<void*>(table[index]));
}

using Destroy = void (APS5_VABI*)(void*);
using Change = std::int8_t (APS5_VABI*)(void*, const void*, std::int32_t*);

std::int8_t Suppress(void* builder, const StringMemory& string, std::int32_t& status) {
    return SlotAt<Change>(builder, 3)(builder, string.get(), &status);
}

std::int8_t Unsuppress(void* builder, const StringMemory& string, std::int32_t& status) {
    return SlotAt<Change>(builder, 4)(builder, string.get(), &status);
}

void Exceptions() {
    std::int32_t status = Success;
    void* builder = _ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(&status);
    Expect(builder != nullptr, "createEmptyInstance");
    ExpectInt(status, Success, "createEmptyInstance status");
    ExpectInt(liveAllocations, 1, "the builder comes from uprv_malloc");
    const StringMemory mister(u"Mr.");
    const StringMemory doctor(u"Dr.");
    const StringMemory longer(u"Ph.D. and some more text past the stack buffer");
    ExpectInt(Suppress(builder, mister, status), 1, "a new exception");
    ExpectInt(Suppress(builder, doctor, status), 1, "a second exception");
    ExpectInt(Suppress(builder, longer, status), 1, "a heap string exception");
    const StringMemory again(u"Mr.");
    ExpectInt(Suppress(builder, again, status), 0, "a duplicate exception");
    ExpectInt(status, Success, "suppressBreakAfter status");
    ExpectInt(Unsuppress(builder, again, status), 1, "removing an exception by value");
    ExpectInt(Unsuppress(builder, mister, status), 0, "removing it twice");
    ExpectInt(Suppress(builder, mister, status), 1, "adding it again");
    const StringMemory empty(u"");
    ExpectInt(Unsuppress(builder, empty, status), 0, "removing an absent empty string");
    ExpectInt(Suppress(builder, empty, status), 1, "an empty exception");
    ExpectInt(Suppress(builder, empty, status), 0, "a duplicate empty exception");
    const StringMemory bogus = StringMemory::Bogus();
    ExpectInt(Suppress(builder, bogus, status), 1, "a bogus string is its own exception");
    ExpectInt(Suppress(builder, bogus, status), 0, "a duplicate bogus string");
    ExpectInt(Unsuppress(builder, bogus, status), 1, "removing the bogus string");
    status = IllegalArgument;
    ExpectInt(Suppress(builder, doctor, status), 0, "suppressBreakAfter with a failed status");
    ExpectInt(Unsuppress(builder, doctor, status), 0, "unsuppressBreakAfter with a failed status");
    status = UsingDefault;
    ExpectInt(Unsuppress(builder, doctor, status), 1, "a warning lets unsuppressBreakAfter run");
    ExpectInt(status, UsingDefault, "the warning stays");
    status = Success;
    ExpectInt(Unsuppress(builder, longer, status), 1, "removing the heap string");
    SlotAt<Destroy>(builder, 1)(builder);
    ExpectInt(liveAllocations, 0, "the deleting destructor frees the builder");
    Expect(Faults([builder, &status, &doctor] {
               _ZN6icu_6834SimpleFilteredBreakIteratorBuilder18suppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
                   builder, doctor.get(), &status);
           }),
           "a deleted builder is rejected");
}

void Factories() {
    std::int32_t status = Success;
    void* builder = _ZN6icu_6828FilteredBreakIteratorBuilder14createInstanceER10UErrorCode_nid_postfix(&status);
    Expect(builder != nullptr, "the deprecated createInstance gives an empty builder");
    const StringMemory mister(u"Mr.");
    ExpectInt(Suppress(builder, mister, status), 1, "the deprecated builder starts empty");
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD0Ev_nid_postfix(builder);
    ExpectInt(liveAllocations, 0, "SimpleFilteredBreakIteratorBuilder::D0 frees the builder");
    Expect(Faults([builder] { _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(builder); }),
           "the deleting destructor forgets the freed address");

    status = Success;
    void* reused = _ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(&status);
    Expect(reused != nullptr, "createEmptyInstance gives a builder to reuse");
    reuseOnRelease = reused;
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD0Ev_nid_postfix(reused);
    Expect(reuseOnRelease == nullptr, "the release hook builds and destroys a new builder at the freed address");
    Expect(!Faults([reused] { _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(reused); }),
           "the deleting destructor forgets the address before freeing it, so a newer builder there keeps its record");
    ExpectInt(liveAllocations, 0, "the reused builder is released");

    ReadOnlyPage page;
    readOnlyPage = &page;
    nextAllocation = page.base;
    status = Success;
    Expect(Faults([&status] { _ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(&status); }),
           "createEmptyInstance faults when its memory cannot be written");
    readOnlyPage = nullptr;
    Expect(releasedPage == page.base, "createEmptyInstance frees memory it could not construct in");
    ExpectInt(liveAllocations, 0, "a failed construction leaves nothing allocated");

    status = IllegalArgument;
    Expect(_ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(&status) == nullptr,
           "createEmptyInstance with a failed status");
    ExpectInt(status, IllegalArgument, "a failed status stays");
    ExpectInt(liveAllocations, 0, "a failed status allocates nothing");
    status = Success;
    failAllocations = true;
    Expect(_ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(&status) == nullptr,
           "createEmptyInstance without memory");
    ExpectInt(status, MemoryAllocation, "createEmptyInstance memory error");
    failAllocations = false;
}

void Objects() {
    alignas(8) unsigned char object[BuilderSize + 8];
    std::memset(object, 0x5a, sizeof(object));
    std::int32_t status = IllegalArgument;
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC1ER10UErrorCode_nid_postfix(object, &status);
    ExpectInt(status, IllegalArgument, "the constructor leaves a failed status");
    ExpectInt(object[BuilderSize], 0x5a, "the constructor stays inside the 68.2 object size");
    status = Success;
    const StringMemory mister(u"Mr.");
    ExpectInt(Suppress(object, mister, status), 1, "a builder constructed with a failed status still collects");
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(object);
    status = Success;
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC2ER10UErrorCode_nid_postfix(object, &status);
    ExpectInt(Suppress(object, mister, status), 1, "a rebuilt builder starts empty");
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD2Ev_nid_postfix(object);
    _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(object);
    Expect(Faults([&object, &mister, &status] {
               _ZN6icu_6834SimpleFilteredBreakIteratorBuilder18suppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
                   object, mister.get(), &status);
           }),
           "a destroyed builder faults");
    alignas(8) unsigned char never[BuilderSize]{};
    Expect(Faults([&never] { _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(never); }),
           "destroying memory no constructor built faults");

    alignas(8) unsigned char base[16];
    std::memset(base, 0x5a, sizeof(base));
    _ZN6icu_6828FilteredBreakIteratorBuilderC2Ev_nid_postfix(base);
    ExpectInt(base[8], 0x5a, "the base constructor writes only the vtable pointer");
    _ZN6icu_6828FilteredBreakIteratorBuilderD1Ev_nid_postfix(base);
    _ZN6icu_6828FilteredBreakIteratorBuilderD2Ev_nid_postfix(base);
    ExpectInt(base[8], 0x5a, "the base destructors leave the object");
    void* heap = uprv_malloc_nid_postfix(8);
    _ZN6icu_6828FilteredBreakIteratorBuilderC2Ev_nid_postfix(heap);
    SlotAt<Destroy>(heap, 1)(heap);
    ExpectInt(liveAllocations, 0, "the base deleting destructor frees the object");
    _ZN6icu_6828FilteredBreakIteratorBuilderD0Ev_nid_postfix(uprv_malloc_nid_postfix(8));
    ExpectInt(liveAllocations, 0, "FilteredBreakIteratorBuilder::D0 frees the object");
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Exceptions();
    Factories();
    Objects();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU FilteredBreakIteratorBuilder object tests passed");
}
