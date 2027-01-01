#include "prx/libSceJsc/include/ContentSearchUtilitiesExports.hpp"
#include "prx/libSceJsc/include/WtfSha1Exports.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using namespace Jsc::WtfAbi;

namespace {

struct BorrowedString {
    String value;
    explicit BorrowedString(StringImpl* impl) : value{impl} {}
    ~BorrowedString() { value.Release(); }
};

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Inspector lineEndings check failed at line %d\n", line);
        std::exit(1);
    }
}

#define Require(value) Check((value), __LINE__)

std::set<void*> liveAllocations;
unsigned allocateCalls = 0;
unsigned deallocateCalls = 0;
std::size_t lastAllocateSize = 0;
bool failNext = false;

void* TestAllocate(std::size_t size) {
    ++allocateCalls;
    lastAllocateSize = size;
    if (failNext) {
        failNext = false;
        return nullptr;
    }
    void* ptr = std::malloc(size);
    liveAllocations.insert(ptr);
    return ptr;
}

void TestDeallocate(void* ptr) {
    ++deallocateCalls;
    Require(liveAllocations.erase(ptr) == 1);
    std::free(ptr);
}

const PersistenceAllocator allocator{&TestAllocate, &TestDeallocate};

using Endings = std::vector<std::size_t>;

struct Result {
    Endings values;
    unsigned capacity;
};

SizeVector Garbage() {
    return {reinterpret_cast<std::size_t*>(static_cast<std::uintptr_t>(0x1234)), 77, 99};
}

Result Call(const String& string) {
    SizeVector vector = Garbage();
    const unsigned allocations = allocateCalls;
    const unsigned releases = deallocateCalls;
    Require(_ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string) == &vector);
    Require(allocateCalls == allocations + 1 && deallocateCalls == releases);
    Require(vector.buffer != nullptr && vector.size <= vector.capacity);
    Require(lastAllocateSize == static_cast<std::size_t>(vector.capacity) * sizeof(std::size_t));
    Result result{Endings(vector.buffer, vector.buffer + vector.size), vector.capacity};
    TestDeallocate(vector.buffer);
    return result;
}

Result Call8(const std::string& text) {
    StringImpl impl{2, static_cast<unsigned>(text.size()), text.data(), StringImplFlag8Bit};
    BorrowedString string{&impl};
    const Result result = Call(string.value);
    Require(impl.refCount == 2);
    return result;
}

Result Call16(const std::u16string& text) {
    StringImpl impl{2, static_cast<unsigned>(text.size()), text.data(), 0};
    BorrowedString string{&impl};
    return Call(string.value);
}

std::string Lines(unsigned count) {
    std::string text;
    for (unsigned index = 0; index < count; ++index) text += "x\n";
    text += "y";
    return text;
}

template<typename Exception, typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

void TestEndings() {
    const String null{nullptr};
    Require(Call(null).values == Endings({0}));
    Require(Call8("").values == Endings({0}));
    Require(Call8("abc").values == Endings({3, 3}));
    Require(Call8("a\nb").values == Endings({2, 3, 3}));
    Require(Call8("a\n").values == Endings({2, 2}));
    Require(Call8("\n").values == Endings({1, 1}));
    Require(Call8("\n\n").values == Endings({1, 2, 2}));
    Require(Call8("\na").values == Endings({1, 2, 2}));
    Require(Call8("ab\n\ncd\ne").values == Endings({3, 4, 7, 8, 8}));
    Require(Call8("a\rb\r\nc").values == Endings({5, 6, 6}));
    Require(Call8(std::string("a\0\nb", 4)).values == Endings({3, 4, 4}));

    Require(Call16(u"Ċਊ").values == Endings({2, 2}));
    Require(Call16(u"α\nβ").values == Endings({2, 3, 3}));
    Require(Call16(u"αĊ\n").values == Endings({3, 3}));
    Require(Call16(u"").values == Endings({0}));
}

void TestCapacity() {
    Require(Call8("").capacity == 16);
    Require(Call8("a\nb").capacity == 16);

    const Result full = Call8(Lines(14));
    Require(full.values.size() == 16 && full.capacity == 16);
    Require(full.values[0] == 2 && full.values[13] == 28 && full.values[14] == 29 && full.values[15] == 29);

    const Result grown = Call8(Lines(15));
    Require(grown.values.size() == 17 && grown.capacity == 21);
    Require(Call8(Lines(19)).capacity == 21);
    Require(Call8(Lines(20)).capacity == 27);
    Require(Call8(Lines(25)).capacity == 27);
    Require(Call8(Lines(26)).capacity == 34);
    Require(Call8(Lines(32)).capacity == 34);
    Require(Call8(Lines(33)).capacity == 43);

    const Result large = Call8(Lines(1000));
    Require(large.values.size() == 1002 && large.capacity == 1031);
    for (unsigned index = 0; index < 1000; ++index) Require(large.values[index] == 2 * (index + 1));
    Require(large.values[1000] == 2001 && large.values[1001] == 2001);
}

std::uintptr_t g_watchedStart = 0;
std::size_t g_watchedBytes = 0;
std::size_t g_watchedTotal = 0;

void CountReadHook(std::uintptr_t address, std::size_t bytes) {
    if (address >= g_watchedStart && address < g_watchedStart + g_watchedBytes) g_watchedTotal += bytes;
}

void TestChunkCopies() {
    std::string text;
    for (unsigned index = 0; index < 5000; ++index) text += "x\n";
    StringImpl impl{2, static_cast<unsigned>(text.size()), text.data(), StringImplFlag8Bit};
    BorrowedString string{&impl};
    SizeVector vector = Garbage();
    g_watchedStart = reinterpret_cast<std::uintptr_t>(impl.data);
    g_watchedBytes = text.size();
    g_watchedTotal = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&CountReadHook);
    const bool completed = _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string.value) == &vector;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(completed);
    Require(g_watchedTotal == text.size());
    TestDeallocate(vector.buffer);
}

void TestChunkBoundary() {
    std::string text(4098, 'a');
    text[4096] = '\n';
    text[4097] = 'b';
    StringImpl impl{2, static_cast<unsigned>(text.size()), text.data(), StringImplFlag8Bit};
    BorrowedString string{&impl};
    SizeVector vector = Garbage();
    Require(_ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string.value) == &vector);
    Require(vector.size == 3 && vector.buffer[0] == 4097 && vector.buffer[1] == 4098 && vector.buffer[2] == 4098);
    TestDeallocate(vector.buffer);
}

void TestFailures() {
    const std::string text = "a\nb";
    StringImpl impl{2, 3, text.data(), StringImplFlag8Bit};
    BorrowedString string{&impl};
    SizeVector vector = Garbage();

    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(nullptr, &string.value); }));
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, nullptr); }));

    StringImpl missing{2, 3, nullptr, StringImplFlag8Bit};
    BorrowedString missingString{&missing};
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &missingString.value); }));
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, reinterpret_cast<const String*>(std::uintptr_t{0x10})); }));
    StringImpl* const badImplementation = reinterpret_cast<StringImpl*>(std::uintptr_t{0x10});
    alignas(String) unsigned char rawString[sizeof(String)]{};
    std::memcpy(rawString, &badImplementation, sizeof(badImplementation));
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, reinterpret_cast<const String*>(rawString)); }));
    StringImpl badCharacters{2, 3, reinterpret_cast<const void*>(std::uintptr_t{0x10}), StringImplFlag8Bit};
    BorrowedString badCharactersString{&badCharacters};
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &badCharactersString.value); }));
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memset(page, 0xa5, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0xa5, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(reinterpret_cast<SizeVector*>(page), &string.value); }));
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
    Require(vector.buffer == Garbage().buffer && vector.capacity == 77 && vector.size == 99);

    const unsigned allocations = allocateCalls;
    failNext = true;
    Require(Throws<std::bad_alloc>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string.value); }));
    Require(allocateCalls == allocations + 1);
    Require(vector.buffer == Garbage().buffer && vector.capacity == 77 && vector.size == 99);

    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    Require(Throws<std::runtime_error>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string.value); }));
    Require(allocateCalls == allocations + 1);
    Require(vector.buffer == Garbage().buffer && vector.capacity == 77 && vector.size == 99);
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
}

}

int main() {
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    TestEndings();
    TestCapacity();
    TestChunkCopies();
    TestChunkBoundary();
    TestFailures();
    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    Require(liveAllocations.empty());
    return 0;
}
