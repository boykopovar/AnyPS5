#include "prx/libSceJsc/include/ContentSearchUtilitiesExports.hpp"
#include "prx/libSceJsc/include/WtfSha1Exports.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace Jsc::WtfAbi;

namespace {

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
    const String string{&impl};
    const Result result = Call(string);
    Require(impl.refCount == 2);
    return result;
}

Result Call16(const std::u16string& text) {
    StringImpl impl{2, static_cast<unsigned>(text.size()), text.data(), 0};
    const String string{&impl};
    return Call(string);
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

void TestFailures() {
    const std::string text = "a\nb";
    StringImpl impl{2, 3, text.data(), StringImplFlag8Bit};
    const String string{&impl};
    SizeVector vector = Garbage();

    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(nullptr, &string); }));
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, nullptr); }));

    StringImpl missing{2, 3, nullptr, StringImplFlag8Bit};
    const String missingString{&missing};
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &missingString); }));

    const unsigned allocations = allocateCalls;
    failNext = true;
    Require(Throws<std::bad_alloc>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string); }));
    Require(allocateCalls == allocations + 1);
    Require(vector.buffer == Garbage().buffer && vector.capacity == 77 && vector.size == 99);

    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    Require(Throws<std::runtime_error>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &string); }));
    Require(allocateCalls == allocations + 1);
    Require(vector.buffer == Garbage().buffer && vector.capacity == 77 && vector.size == 99);
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

struct MappedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t totalBytes = 0;

    explicit MappedPages(std::size_t count) : pageSize(PageSize()), totalBytes(pageSize * count) {
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
#else
        void* mapped = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~MappedPages() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(base, totalBytes) == 0);
#endif
    }

    unsigned char* Page(std::size_t index) const {
        return base + index * pageSize;
    }

    void ProtectNoAccess(std::size_t index) const {
        ProtectRange(Page(index), pageSize, false, false);
    }

    void ProtectReadOnly(std::size_t index) const {
        ProtectRange(Page(index), pageSize, true, false);
    }

    void ProtectReadWrite(std::size_t index) const {
        ProtectRange(Page(index), pageSize, true, true);
    }

    static void ProtectRange(void* address, std::size_t bytes, bool readable, bool writable) {
#ifdef _WIN32
        DWORD mode = PAGE_NOACCESS;
        if (readable && writable) mode = PAGE_READWRITE;
        else if (readable) mode = PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(address, bytes, mode, &previous) != 0);
#else
        int mode = PROT_NONE;
        if (readable) mode |= PROT_READ;
        if (writable) mode |= PROT_WRITE;
        Require(mprotect(address, bytes, mode) == 0);
#endif
    }
};

struct ReadHookState {
    std::uintptr_t targetStart = 0;
    std::uintptr_t targetEnd = 0;
    void* page = nullptr;
    std::size_t pageSize = 0;
    unsigned hits = 0;
};

ReadHookState* activeReadHook = nullptr;

void TestReadHook(std::uintptr_t address, std::size_t bytes) {
    if (!activeReadHook || bytes == 0) return;
    if (address < activeReadHook->targetEnd && address + bytes > activeReadHook->targetStart) {
        ++activeReadHook->hits;
        MappedPages::ProtectRange(activeReadHook->page, activeReadHook->pageSize, true, true);
    }
}

struct WriteHookState {
    std::uintptr_t targetStart = 0;
    std::uintptr_t targetEnd = 0;
    void* page = nullptr;
    std::size_t pageSize = 0;
    unsigned hits = 0;
};

WriteHookState* activeWriteHook = nullptr;

void TestWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (!activeWriteHook || bytes == 0) return;
    if (address < activeWriteHook->targetEnd && address + bytes > activeWriteHook->targetStart) {
        ++activeWriteHook->hits;
        MappedPages::ProtectRange(activeWriteHook->page, activeWriteHook->pageSize, true, true);
    }
}

void TestGuestPointers() {
    MappedPages pages(4);
    const std::size_t pageSize = pages.pageSize;

    const std::string sample = "a\nb";
    StringImpl validImpl{2, static_cast<unsigned>(sample.size()), sample.data(), StringImplFlag8Bit};
    const String validString{&validImpl};

    pages.ProtectNoAccess(1);

    const unsigned allocBeforeGuardResult = allocateCalls;
    auto* guardResult = reinterpret_cast<SizeVector*>(pages.Page(1));
    errno = ENOENT;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(guardResult, &validString); }));
    Require(errno == ENOENT);
    Require(allocateCalls == allocBeforeGuardResult);
    Require(liveAllocations.empty());

    auto* roResult = reinterpret_cast<SizeVector*>(pages.Page(2));
    *roResult = Garbage();
    pages.ProtectReadOnly(2);
    errno = EAGAIN;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(roResult, &validString); }));
    Require(errno == EAGAIN);
    Require(allocateCalls == allocBeforeGuardResult);
    Require(roResult->buffer == Garbage().buffer && roResult->capacity == 77 && roResult->size == 99);
    Require(liveAllocations.empty());
    pages.ProtectReadWrite(2);

    auto* straddlingBytes = pages.Page(1) - sizeof(SizeVector) / 2;
    std::memset(straddlingBytes, 0xA5, sizeof(SizeVector) / 2);
    auto* straddlingResult = reinterpret_cast<SizeVector*>(straddlingBytes);
    errno = EACCES;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(straddlingResult, &validString); }));
    Require(errno == EACCES);
    Require(allocateCalls == allocBeforeGuardResult);
    for (std::size_t i = 0; i < sizeof(SizeVector) / 2; ++i) Require(straddlingBytes[i] == 0xA5);
    Require(liveAllocations.empty());

    auto* wrapResult = reinterpret_cast<SizeVector*>(std::numeric_limits<std::uintptr_t>::max() - 4);
    const unsigned allocBeforeWrap = allocateCalls;
    errno = EINVAL;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(wrapResult, &validString); }));
    Require(errno == EINVAL);
    Require(allocateCalls == allocBeforeWrap);

    SizeVector vector = Garbage();
    auto* guardString = reinterpret_cast<const String*>(pages.Page(1));
    const unsigned allocBeforeReads = allocateCalls;
    errno = ENOENT;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, guardString); }));
    Require(errno == ENOENT);
    Require(allocateCalls == allocBeforeReads);
    Require(vector.buffer == Garbage().buffer && vector.capacity == 77 && vector.size == 99);

    auto* straddlingString = reinterpret_cast<String*>(pages.Page(1) - sizeof(String) / 2);
    errno = EAGAIN;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, straddlingString); }));
    Require(errno == EAGAIN);
    Require(allocateCalls == allocBeforeReads);

    const String guardImplString{reinterpret_cast<StringImpl*>(pages.Page(1))};
    errno = EACCES;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &guardImplString); }));
    Require(errno == EACCES);
    Require(allocateCalls == allocBeforeReads);

    auto* straddlingImpl = reinterpret_cast<StringImpl*>(pages.Page(1) - sizeof(StringImpl) / 2);
    const String straddlingImplString{straddlingImpl};
    errno = EPERM;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &straddlingImplString); }));
    Require(errno == EPERM);
    Require(allocateCalls == allocBeforeReads);

    StringImpl guardData8{2, 4, pages.Page(1), StringImplFlag8Bit};
    const String guardData8String{&guardData8};
    errno = ENOENT;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &guardData8String); }));
    Require(errno == ENOENT);
    Require(allocateCalls == allocBeforeReads);

    StringImpl guardData16{2, 2, pages.Page(1), 0};
    const String guardData16String{&guardData16};
    errno = EAGAIN;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &guardData16String); }));
    Require(errno == EAGAIN);
    Require(allocateCalls == allocBeforeReads);

    std::memset(pages.Page(0), '\n', pageSize);
    StringImpl prefixThenGuard8{2, static_cast<unsigned>(pageSize + 1), pages.Page(0), StringImplFlag8Bit};
    const String prefixThenGuard8String{&prefixThenGuard8};
    errno = EACCES;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &prefixThenGuard8String); }));
    Require(errno == EACCES);
    Require(allocateCalls == allocBeforeReads);

    auto* utf16Prefix = reinterpret_cast<char16_t*>(pages.Page(0));
    const std::size_t utf16UnitsPerPage = pageSize / sizeof(char16_t);
    for (std::size_t i = 0; i < utf16UnitsPerPage; ++i) utf16Prefix[i] = u'\n';
    StringImpl prefixThenGuard16{2, static_cast<unsigned>(utf16UnitsPerPage + 1), pages.Page(0), 0};
    const String prefixThenGuard16String{&prefixThenGuard16};
    errno = EPERM;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &prefixThenGuard16String); }));
    Require(errno == EPERM);
    Require(allocateCalls == allocBeforeReads);

    StringImpl wrapData16{2, 4, reinterpret_cast<const void*>(std::numeric_limits<std::uintptr_t>::max() - 3), 0};
    const String wrapData16String{&wrapData16};
    errno = EINVAL;
    Require(Throws<std::invalid_argument>([&] { _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(&vector, &wrapData16String); }));
    Require(errno == EINVAL);
    Require(allocateCalls == allocBeforeReads);

    const std::string longText = Lines(2500);
    Require(longText.size() > pageSize);
    MappedPages multiPage(3);
    std::memcpy(multiPage.Page(0), longText.data(), longText.size());
    StringImpl longImpl{2, static_cast<unsigned>(longText.size()), multiPage.Page(0), StringImplFlag8Bit};
    const String longString{&longImpl};
    const Result longResult = Call(longString);
    Require(longResult.values.size() == 2502);
    for (unsigned index = 0; index < 2500; ++index) Require(longResult.values[index] == 2 * (index + 1));
    Require(longResult.values[2500] == longText.size() && longResult.values[2501] == longText.size());

    std::u16string longText16;
    for (unsigned index = 0; index < 1500; ++index) longText16 += u"α\n";
    longText16 += u"β";
    Require(longText16.size() * sizeof(char16_t) > pageSize);
    std::memcpy(multiPage.Page(0), longText16.data(), longText16.size() * sizeof(char16_t));
    StringImpl longImpl16{2, static_cast<unsigned>(longText16.size()), multiPage.Page(0), 0};
    const String longString16{&longImpl16};
    const Result longResult16 = Call(longString16);
    Require(longResult16.values.size() == 1502);
    for (unsigned index = 0; index < 1500; ++index) Require(longResult16.values[index] == 2 * (index + 1));
    Require(longResult16.values[1500] == longText16.size() && longResult16.values[1501] == longText16.size());

    std::memcpy(pages.Page(2), "x\ny\nz", 5);
    pages.ProtectNoAccess(2);
    ReadHookState readState{
        reinterpret_cast<std::uintptr_t>(pages.Page(2)),
        reinterpret_cast<std::uintptr_t>(pages.Page(2)) + 5,
        pages.Page(2),
        pageSize,
        0,
    };
    activeReadHook = &readState;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&TestReadHook);
    StringImpl trappedImpl{2, 5, pages.Page(2), StringImplFlag8Bit};
    const String trappedString{&trappedImpl};
    const Result trappedResult = Call(trappedString);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    activeReadHook = nullptr;
    Require(readState.hits == 1);
    Require(trappedResult.values == Endings({2, 4, 5, 5}));

    auto* watchedResult = reinterpret_cast<SizeVector*>(pages.Page(3));
    *watchedResult = Garbage();
    pages.ProtectReadOnly(3);
    WriteHookState writeState{
        reinterpret_cast<std::uintptr_t>(watchedResult),
        reinterpret_cast<std::uintptr_t>(watchedResult) + sizeof(SizeVector),
        pages.Page(3),
        pageSize,
        0,
    };
    activeWriteHook = &writeState;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&TestWriteHook);
    Require(_ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(watchedResult, &validString) == watchedResult);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    activeWriteHook = nullptr;
    Require(writeState.hits >= 1);
    Require(watchedResult->buffer != nullptr && watchedResult->size == 3);
    Require(Endings(watchedResult->buffer, watchedResult->buffer + watchedResult->size) == Endings({2, 3, 3}));
    TestDeallocate(watchedResult->buffer);
}

}

int main() {
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    TestEndings();
    TestCapacity();
    TestFailures();
    TestGuestPointers();
    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    Require(liveAllocations.empty());
    return 0;
}
