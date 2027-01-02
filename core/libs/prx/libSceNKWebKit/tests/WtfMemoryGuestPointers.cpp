#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}


static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF memory guest pointer check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template <typename Function>
static bool FaultsAsNotImplemented(Function function, const char* name) {
    try {
        static_cast<void>(function());
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(name) + " not implemented";
    }
    return false;
}

static unsigned char* MapGuardedPage() {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, HostPageSize() * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(static_cast<unsigned char*>(pages) + HostPageSize(), HostPageSize(), PAGE_NOACCESS, &previous) != 0);
#else
    void* pages = mmap(nullptr, HostPageSize() * 2, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(pages != MAP_FAILED);
    Require(mprotect(static_cast<unsigned char*>(pages) + HostPageSize(), HostPageSize(), PROT_NONE) == 0);
#endif
    return static_cast<unsigned char*>(pages);
}

static void ProtectReadOnly(void* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, HostPageSize(), PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, HostPageSize(), PROT_READ) == 0);
#endif
}

static void UnmapPages(void* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, HostPageSize() * 2) == 0);
#endif
}

static std::uintptr_t g_expectedHostWriteAddress = 0;
static std::size_t g_expectedHostWriteSize = 0;
static std::size_t g_expectedHostWriteHits = 0;

static void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

static void TestTryMalloc() {
    auto* unwritable = reinterpret_cast<WTF::TryMallocReturnValue*>(0x10);
    unsigned char* page = MapGuardedPage();
    auto* readOnly = reinterpret_cast<WTF::TryMallocReturnValue*>(page);
    readOnly->data = page;
    ProtectReadOnly(page);

    for (auto* result : {unwritable, readOnly}) {
        Require(FaultsAsNotImplemented([&] { return _ZN3WTF13tryFastMallocEm(result, 16); }, "_ZN3WTF13tryFastMallocEm"));
        Require(FaultsAsNotImplemented([&] { return _ZN3WTF19tryFastZeroedMallocEm(result, 16); }, "_ZN3WTF19tryFastZeroedMallocEm"));
        Require(FaultsAsNotImplemented([&] { return _ZN3WTF13tryFastCallocEmm(result, 4, 4); }, "_ZN3WTF13tryFastCallocEmm"));
        Require(FaultsAsNotImplemented([&] { return _ZN3WTF13tryFastCallocEmm(result, SIZE_MAX, 2); }, "_ZN3WTF13tryFastCallocEmm"));
    }
    Require(readOnly->data == page);

    auto* block = static_cast<char*>(_ZN3WTF10fastMallocEm(8));
    std::memcpy(block, "realloc", 8);
    Require(FaultsAsNotImplemented([&] { return _ZN3WTF14tryFastReallocEPvm(unwritable, block, 64); }, "_ZN3WTF14tryFastReallocEPvm"));
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly);
        g_expectedHostWriteSize = sizeof(WTF::TryMallocReturnValue);
        g_expectedHostWriteHits = 0;
        errno = 0x47;
        Require(FaultsAsNotImplemented([&] { return _ZN3WTF14tryFastReallocEPvm(readOnly, block, 64); }, "_ZN3WTF14tryFastReallocEPvm"));
        Require(g_expectedHostWriteHits == 1 && errno == 0x47);
    }
    Require(readOnly->data == page && std::memcmp(block, "realloc", 8) == 0);

    unsigned char* resultPage = MapGuardedPage();
    auto* result = reinterpret_cast<WTF::TryMallocReturnValue*>(resultPage);
    result->data = nullptr;
    Require(_ZN3WTF14tryFastReallocEPvm(result, block, 64) == result && result->data != nullptr);
    Require(std::memcmp(result->data, "realloc", 8) == 0);
    _ZN3WTF8fastFreeEPv(result->data);
    Require(_ZN3WTF13tryFastCallocEmm(result, 4, 4) == result && result->data != nullptr);
    Require(std::memcmp(result->data, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16) == 0);
    _ZN3WTF8fastFreeEPv(result->data);
    UnmapPages(resultPage);
    UnmapPages(page);
}

static void TestFastStrDup() {
    unsigned char* page = MapGuardedPage();
    auto* text = reinterpret_cast<char*>(page);
    const std::size_t pageSize = HostPageSize();
    std::memcpy(text + pageSize - 4, "abc", 4);
    char* dup = _ZN3WTF10fastStrDupEPKc(text + pageSize - 4);
    Require(std::strcmp(dup, "abc") == 0);
    _ZN3WTF8fastFreeEPv(dup);

    std::memset(text + pageSize - 300, 'x', 299);
    dup = _ZN3WTF10fastStrDupEPKc(text + pageSize - 300);
    Require(std::strlen(dup) == 299 && std::string(dup) == std::string(299, 'x'));
    _ZN3WTF8fastFreeEPv(dup);

    std::memset(text + pageSize - 300, 'x', 300);
    Require(FaultsAsNotImplemented([&] { return _ZN3WTF10fastStrDupEPKc(text + pageSize - 300); }, "_ZN3WTF10fastStrDupEPKc"));
    Require(FaultsAsNotImplemented([&] { return _ZN3WTF10fastStrDupEPKc(reinterpret_cast<const char*>(0x10)); }, "_ZN3WTF10fastStrDupEPKc"));
    Require(_ZN3WTF10fastStrDupEPKc(nullptr) == nullptr);
    UnmapPages(page);
}

static void TestFastBitVector() {
    auto* unreadableOwner = reinterpret_cast<WTF::FastBitVectorWordOwner*>(0x10);
    Require(FaultsAsNotImplemented([&] { _ZN3WTF13FastBitVector10clearRangeEmm(reinterpret_cast<WTF::FastBitVector*>(0x10), 0, 1); return 0; },
        "_ZN3WTF13FastBitVector10clearRangeEmm"));
    Require(FaultsAsNotImplemented([&] { _ZN3WTF22FastBitVectorWordOwner10resizeSlowEm(unreadableOwner, 64); return 0; },
        "_ZN3WTF22FastBitVectorWordOwner10resizeSlowEm"));

    WTF::FastBitVectorWordOwner source;
    _ZN3WTF22FastBitVectorWordOwner10resizeSlowEm(&source, 64);
    Require(source.numBits == 64);
    source.words[0] = 0x12345678;
    source.words[1] = 0x9ABCDEF0;
    Require(FaultsAsNotImplemented([&] { _ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_(&source, unreadableOwner); return 0; },
        "_ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_(unreadableOwner, &source); return 0; },
        "_ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_"));

    unsigned char* page = MapGuardedPage();
    auto* readOnly = reinterpret_cast<WTF::FastBitVector*>(page);
    readOnly->storage = source;
    ProtectReadOnly(page);
    _ZN3WTF13FastBitVector10clearRangeEmm(readOnly, 4, 36);
    Require(source.words[0] == 0x00000008 && source.words[1] == 0x9ABCDEF0);
    Require(FaultsAsNotImplemented([&] { _ZN3WTF22FastBitVectorWordOwner10resizeSlowEm(&readOnly->storage, 128); return 0; },
        "_ZN3WTF22FastBitVectorWordOwner10resizeSlowEm"));
    Require(FaultsAsNotImplemented([&] { _ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_(&readOnly->storage, &source); return 0; },
        "_ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_"));
    Require(readOnly->storage.words == source.words && readOnly->storage.numBits == 64);
    Require(source.words[0] == 0x00000008 && source.words[1] == 0x9ABCDEF0);

    WTF::FastBitVectorWordOwner copy;
    _ZN3WTF22FastBitVectorWordOwner13setEqualsSlowERKS0_(&copy, &readOnly->storage);
    Require(copy.numBits == 64 && copy.words != source.words && copy.words[0] == 0x00000008 && copy.words[1] == 0x9ABCDEF0);
    UnmapPages(page);
    _ZN3WTF8fastFreeEPv(copy.words);
    _ZN3WTF8fastFreeEPv(source.words);
}

static void TestFastBitVectorResizeThenClearRange() {
    WTF::FastBitVector bits;
    _ZN3WTF22FastBitVectorWordOwner10resizeSlowEm(&bits.storage, 64);
    Require(bits.storage.numBits == 64 && bits.storage.words != nullptr);
    bits.storage.words[0] = 0xFFFFFFFF;
    bits.storage.words[1] = 0xFFFFFFFF;
    _ZN3WTF13FastBitVector10clearRangeEmm(&bits, 4, 60);
    Require(bits.storage.words[0] == 0x0000000F && bits.storage.words[1] == 0xF0000000);
    _ZN3WTF13FastBitVector10clearRangeEmm(&bits, 0, 64);
    Require(bits.storage.words[0] == 0 && bits.storage.words[1] == 0);

    _ZN3WTF22FastBitVectorWordOwner10resizeSlowEm(&bits.storage, 65);
    Require(bits.storage.numBits == 65);
    bits.storage.words[2] = 0xFFFFFFFF;
    _ZN3WTF13FastBitVector10clearRangeEmm(&bits, 64, 65);
    Require(bits.storage.words[2] == 0xFFFFFFFE);
    _ZN3WTF8fastFreeEPv(bits.storage.words);
}

int main() {
    TestTryMalloc();
    TestFastStrDup();
    TestFastBitVector();
    TestFastBitVectorResizeThenClearRange();
    std::puts("WTF memory guest pointer tests passed");
    return 0;
}
