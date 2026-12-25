#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceFreeType/include/MemoryAllocation.hpp"
#include "tests/CommandLineArgument.hpp"
#include <bit>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

constexpr int kOutOfMemory = 64;
constexpr int kInvalidArgument = 6;
constexpr int kArrayTooLarge = 10;

int g_frees = 0;
int g_allocations = 0;
int g_reallocations = 0;
bool g_failAllocation = false;
bool g_failReallocation = false;

void* APS5_VABI TestAlloc(FreeType::GuestMemoryRec* memory, std::int64_t size) {
    ++g_allocations;
    if (g_failAllocation) return nullptr;
    void* const block = std::malloc(static_cast<std::size_t>(size));
    if (block) std::memset(block, 0xa5, static_cast<std::size_t>(size));
    return block;
}

void APS5_VABI TestFree(FreeType::GuestMemoryRec* memory, void* block) {
    ++g_frees;
    std::free(block);
}

void* APS5_VABI TestRealloc(FreeType::GuestMemoryRec* memory, std::int64_t current, std::int64_t size, void* block) {
    ++g_reallocations;
    if (g_failReallocation) return nullptr;
    void* const grown = std::realloc(block, static_cast<std::size_t>(size));
    if (grown && size > current)
        std::memset(static_cast<unsigned char*>(grown) + current, 0xa5, static_cast<std::size_t>(size - current));
    return grown;
}

using SetHostWriteHookFn = void (*)(void (*)(std::uintptr_t, std::size_t));
SetHostWriteHookFn g_setHostWriteHook = nullptr;
std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        g_setHostWriteHook(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        g_setHostWriteHook(nullptr);
    }
};

}

template <typename TCall>
static bool Throws(TCall call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "FreeType legacy allocator check failed at line %d\n", line);
        std::exit(EXIT_FAILURE);
    }
}
#define Check(value) Require((value), __LINE__)

int main(int count, char** arguments) {
    Check(count == 3);
    const bool patched = std::strcmp(arguments[2], "patched") == 0;
    Check(patched || std::strcmp(arguments[2], "unpatched") == 0);
    const char* const allocSymbol = patched ? "Uw+BZJpflxk" : "FT_Alloc_nid_postfix";
    const char* const qAllocSymbol = patched ? "hz-J3hohXW8" : "FT_QAlloc_nid_postfix";
    const char* const reallocSymbol = patched ? "HVSaZbxYi2s" : "FT_Realloc_nid_postfix";
    const char* const qReallocSymbol = patched ? "KVbmKCGGowg" : "FT_QRealloc_nid_postfix";
    const char* const freeSymbol = patched ? "fHMsRluEMfI" : "FT_Free_nid_postfix";
#ifdef _WIN32
    const auto module = LoadLibraryW(ArgumentPath(arguments, 1).c_str());
    Check(module != nullptr);
    const auto allocAddress = GetProcAddress(module, allocSymbol);
    const auto qAllocAddress = GetProcAddress(module, qAllocSymbol);
    const auto reallocAddress = GetProcAddress(module, reallocSymbol);
    const auto qReallocAddress = GetProcAddress(module, qReallocSymbol);
    const auto freeAddress = GetProcAddress(module, freeSymbol);
    g_setHostWriteHook = &GuestArena::GuestArenaSetHostWriteHook_nid_no_patch;
#else
    const auto module = dlopen(arguments[1], RTLD_NOW | RTLD_LOCAL);
    if (module == nullptr) std::fprintf(stderr, "%s\n", dlerror());
    Check(module != nullptr);
    const auto allocAddress = dlsym(module, allocSymbol);
    const auto qAllocAddress = dlsym(module, qAllocSymbol);
    const auto reallocAddress = dlsym(module, reallocSymbol);
    const auto qReallocAddress = dlsym(module, qReallocSymbol);
    const auto freeAddress = dlsym(module, freeSymbol);
    g_setHostWriteHook = std::bit_cast<SetHostWriteHookFn>(dlsym(module, "GuestArenaSetHostWriteHook_nid_no_patch"));
    Check(g_setHostWriteHook != nullptr);
#endif
    Check(allocAddress != nullptr);
    Check(qAllocAddress != nullptr);
    Check(reallocAddress != nullptr);
    Check(qReallocAddress != nullptr);
    Check(freeAddress != nullptr);
    const auto alloc = std::bit_cast<decltype(&FT_Alloc_nid_postfix)>(allocAddress);
    const auto qAlloc = std::bit_cast<decltype(&FT_QAlloc_nid_postfix)>(qAllocAddress);
    const auto resize = std::bit_cast<decltype(&FT_Realloc_nid_postfix)>(reallocAddress);
    const auto qResize = std::bit_cast<decltype(&FT_QRealloc_nid_postfix)>(qReallocAddress);
    const auto release = std::bit_cast<decltype(&FT_Free_nid_postfix)>(freeAddress);

    FreeType::GuestMemoryRec memory{nullptr, TestAlloc, TestFree, TestRealloc};

    auto blockPtr = std::make_unique<void*>(reinterpret_cast<void*>(0x12345678));
    void*& block = *blockPtr;
    Check(alloc(&memory, 64, &block) == 0);
    Check(block != nullptr);
    for (int index = 0; index < 64; ++index)
        Check(static_cast<unsigned char*>(block)[index] == 0);

    release(&memory, &block);
    Check(block == nullptr);
    Check(g_frees == 1);

    block = reinterpret_cast<void*>(0x12345678);
    Check(qAlloc(&memory, 48, &block) == 0);
    Check(block != nullptr);
    for (int index = 0; index < 48; ++index)
        Check(static_cast<unsigned char*>(block)[index] == 0xa5);
    release(&memory, &block);
    Check(block == nullptr);
    Check(g_frees == 2);

    release(&memory, &block);
    Check(g_frees == 2);

    Check(qAlloc(&memory, 16, &block) == 0 && block != nullptr);
    void* const retained = block;
    const int allocations = g_allocations;
    release(nullptr, &block);
    Check(block == retained && g_frees == 2);
    for (int index = 0; index < 16; ++index)
        Check(static_cast<unsigned char*>(block)[index] == 0xa5);
    release(&memory, nullptr);
    release(nullptr, nullptr);
    Check(block == retained && g_frees == 2 && g_allocations == allocations);
    release(&memory, &block);
    Check(block == nullptr && g_frees == 3);

    for (const auto allocate : {alloc, qAlloc}) {
        const int allocations = g_allocations;
        block = reinterpret_cast<void*>(0x12345678);
        Check(allocate(&memory, 0, &block) == 0 && block == nullptr);
        for (const auto size : {std::int64_t{-1}, std::int64_t{-8}, std::numeric_limits<std::int64_t>::min()}) {
            block = reinterpret_cast<void*>(0x12345678);
            Check(allocate(&memory, size, &block) == kInvalidArgument && block == nullptr);
        }
        Check(g_allocations == allocations);
    }
    Check(g_frees == 3);

    g_failAllocation = true;
    Check(alloc(&memory, 32, &block) == kOutOfMemory && block == nullptr);
    Check(qAlloc(&memory, 32, &block) == kOutOfMemory && block == nullptr);
    g_failAllocation = false;
    Check(g_frees == 3);

    for (const auto reallocate : {resize, qResize}) {
        const bool zeroing = reallocate == resize;
        block = reinterpret_cast<void*>(0x12345678);
        Check(reallocate(&memory, 0, 64, &block) == 0);
        Check(block != nullptr);
        for (int index = 0; index < 64; ++index)
            Check(static_cast<unsigned char*>(block)[index] == 0);

        for (int index = 0; index < 64; ++index)
            static_cast<unsigned char*>(block)[index] = static_cast<unsigned char>(index * 7 + 1);
        Check(reallocate(&memory, 64, 128, &block) == 0);
        Check(block != nullptr);
        for (int index = 0; index < 64; ++index)
            Check(static_cast<unsigned char*>(block)[index] == static_cast<unsigned char>(index * 7 + 1));
        for (int index = 64; index < 128; ++index)
            Check(static_cast<unsigned char*>(block)[index] == (zeroing ? 0 : 0xa5));
        release(&memory, &block);
        Check(block == nullptr);
    }

    {
        void* const sentinel = reinterpret_cast<void*>(0x12345678);
        const int allocations = g_allocations;
        const int reallocations = g_reallocations;
        const int frees = g_frees;
        for (const auto reallocate : {resize, qResize}) {
            block = sentinel;
            Check(reallocate(&memory, -1, 64, &block) == kInvalidArgument && block == sentinel);
            block = sentinel;
            Check(reallocate(&memory, 64, -1, &block) == kInvalidArgument && block == sentinel);
            block = sentinel;
            Check(reallocate(&memory, std::numeric_limits<std::int64_t>::min(), 64, &block) == kInvalidArgument && block == sentinel);
            block = sentinel;
            Check(reallocate(&memory, 64, 2147483648ll, &block) == kArrayTooLarge && block == sentinel);
        }
        Check(g_allocations == allocations && g_reallocations == reallocations && g_frees == frees);
    }

    for (const auto reallocate : {resize, qResize}) {
        block = reinterpret_cast<void*>(0x12345678);
        Check(qAlloc(&memory, 32, &block) == 0 && block != nullptr);
        const int frees = g_frees;
        Check(reallocate(&memory, 32, 0, &block) == 0 && block == nullptr);
        Check(g_frees == frees + 1);
        block = nullptr;
        Check(reallocate(&memory, 0, 0, &block) == 0 && block == nullptr);
        Check(g_frees == frees + 1);
    }

    g_failReallocation = true;
    block = reinterpret_cast<void*>(0x12345678);
    Check(qAlloc(&memory, 64, &block) == 0 && block != nullptr);
    {
        void* const original = block;
        const int frees = g_frees;
        const int reallocations = g_reallocations;
        Check(resize(&memory, 64, 128, &block) == kOutOfMemory && block == original);
        Check(qResize(&memory, 64, 128, &block) == kOutOfMemory && block == original);
        Check(g_reallocations == reallocations + 2);
        Check(g_frees == frees);
        release(&memory, &block);
        Check(block == nullptr);
        Check(g_frees == frees + 1);
    }
    g_failReallocation = false;

    g_failAllocation = true;
    block = reinterpret_cast<void*>(0x12345678);
    Check(resize(&memory, 0, 32, &block) == kOutOfMemory && block == nullptr);
    Check(qResize(&memory, 0, 32, &block) == kOutOfMemory && block == nullptr);
    g_failAllocation = false;

    {
        auto* const unmappedMemory = reinterpret_cast<FreeType::GuestMemoryRec*>(std::uintptr_t{0x10});
        auto** const unmappedBlock = reinterpret_cast<void**>(std::uintptr_t{0x10});
        static void* const readOnlyBlock = reinterpret_cast<void*>(0x12345678);
        auto** const readOnly = const_cast<void**>(&readOnlyBlock);
        const int allocations = g_allocations;
        const int reallocations = g_reallocations;
        const int frees = g_frees;
        for (const auto allocate : {alloc, qAlloc}) {
            block = reinterpret_cast<void*>(0x12345678);
            Check(Throws([&] { allocate(unmappedMemory, 32, &block); }) && block == reinterpret_cast<void*>(0x12345678));
            Check(Throws([&] { allocate(&memory, 32, unmappedBlock); }));
            {
                const ScopedHostWriteHook hook;
                g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly);
                g_expectedHostWriteSize = sizeof(void*);
                g_expectedHostWriteHits = 0;
                errno = 0x55;
                Check(Throws([&] { allocate(&memory, 32, readOnly); }));
                Check(g_expectedHostWriteHits == 1 && errno == 0x55);
            }
        }
        for (const auto reallocate : {resize, qResize}) {
            block = nullptr;
            Check(Throws([&] { reallocate(unmappedMemory, 0, 32, &block); }) && block == nullptr);
            Check(Throws([&] { reallocate(&memory, 0, 32, unmappedBlock); }));
            Check(Throws([&] { reallocate(&memory, 0, 32, readOnly); }));
        }
        Check(qAlloc(&memory, 16, &block) == 0 && block != nullptr);
        void* const owned = block;
        Check(Throws([&] { release(unmappedMemory, &block); }) && block == owned);
        Check(Throws([&] { release(&memory, unmappedBlock); }));
        Check(Throws([&] { release(&memory, readOnly); }));
        Check(readOnlyBlock == reinterpret_cast<void*>(0x12345678));
        Check(g_allocations == allocations + 1 && g_reallocations == reallocations && g_frees == frees);
        release(&memory, &block);
        Check(block == nullptr && g_frees == frees + 1);
    }

#ifdef _WIN32
    Check(FreeLibrary(module) != 0);
#else
    Check(dlclose(module) == 0);
#endif
}
