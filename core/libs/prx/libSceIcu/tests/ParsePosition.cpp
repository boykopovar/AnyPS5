#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/ParsePosition.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionC1Ev_nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionC2Ev_nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionC2Ei_nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*, std::int32_t)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionC2ERKS0__nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*, const Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionD0Ev_nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionD1Ev_nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionD2Ev_nid_postfix),
                             void (APS5_VABI*)(Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZN6icu_6813ParsePositionaSERKS0__nid_postfix),
                             Icu::ParsePosition* (APS5_VABI*)(Icu::ParsePosition*, const Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix),
                             bool (APS5_VABI*)(const Icu::ParsePosition*, const Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZNK6icu_6813ParsePosition5cloneEv_nid_postfix),
                             Icu::ParsePosition* (APS5_VABI*)(const Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix),
                             std::int32_t (APS5_VABI*)(const Icu::ParsePosition*)>);
static_assert(std::is_same_v<decltype(&_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix),
                             std::int32_t (APS5_VABI*)(const Icu::ParsePosition*)>);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU parse position check failed at line %u\n", location.line());
    std::abort();
}

std::vector<void*> g_liveBlocks;
bool g_allocationFails = false;
void* g_customAllocation = nullptr;

void* APS5_VABI TestAllocate(const void*, std::size_t size) {
    if (g_allocationFails) return nullptr;
    if (g_customAllocation) return g_customAllocation;
    void* block = std::malloc(size);
    if (!block) return nullptr;
    std::memset(block, 0xa5, size);
    g_liveBlocks.push_back(block);
    return block;
}

void* APS5_VABI TestReallocate(const void*, void* block, std::size_t size) {
    if (g_allocationFails) return nullptr;
    if (block) {
        const auto found = std::find(g_liveBlocks.begin(), g_liveBlocks.end(), block);
        Require(found != g_liveBlocks.end());
        g_liveBlocks.erase(found);
    }
    void* moved = std::realloc(block, size);
    if (moved) g_liveBlocks.push_back(moved);
    return moved;
}

void APS5_VABI TestRelease(const void*, void* block) {
    if (!block) return;
    if (block == g_customAllocation) {
        g_customAllocation = nullptr;
        return;
    }
    const auto found = std::find(g_liveBlocks.begin(), g_liveBlocks.end(), block);
    Require(found != g_liveBlocks.end());
    g_liveBlocks.erase(found);
    std::free(block);
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    errno = 61;
    try {
        action();
    } catch (const GuestFaultError&) {
        Require(errno == 61, location);
        return;
    }
    Require(false, location);
}

using Destructor = void (APS5_VABI*)(Icu::ParsePosition*);
using DynamicClassId = const void* (APS5_VABI*)(const Icu::ParsePosition*);

void CheckConstructorsAndAccessors() {
    Icu::ParsePosition first{};
    std::memset(&first, 0x5a, sizeof(first));
    _ZN6icu_6813ParsePositionC1Ev_nid_postfix(&first);
    Require(first.vtable != nullptr);
    Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(&first) == 0);
    Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(&first) == -1);
    Require(reinterpret_cast<DynamicClassId>(const_cast<void*>(first.vtable[2]))(&first) ==
            _ZN6icu_6813ParsePosition16getStaticClassIDEv_nid_postfix());

    Icu::ParsePosition second{};
    std::memset(&second, 0x5a, sizeof(second));
    _ZN6icu_6813ParsePositionC2Ev_nid_postfix(&second);
    Require(second.vtable == first.vtable);
    Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&first, &second));

    for (const std::int32_t value : {0, 1, -1, 42, std::numeric_limits<std::int32_t>::min(),
                                     std::numeric_limits<std::int32_t>::max()}) {
        Icu::ParsePosition indexed{};
        _ZN6icu_6813ParsePositionC2Ei_nid_postfix(&indexed, value);
        Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(&indexed) == value);
        Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(&indexed) == -1);
        _ZN6icu_6813ParsePositionD2Ev_nid_postfix(&indexed);
    }

    first.index = 17;
    first.errorIndex = 9;
    Icu::ParsePosition copied{};
    _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(&copied, &first);
    Require(copied.vtable == first.vtable);
    Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(&copied) == 17);
    Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(&copied) == 9);
    Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&first, &copied));

    copied.index = 18;
    Require(!_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&first, &copied));
    copied.index = 17;
    copied.errorIndex = 10;
    Require(!_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&first, &copied));

    const auto* const savedVtable = second.vtable;
    Require(_ZN6icu_6813ParsePositionaSERKS0__nid_postfix(&second, &first) == &second);
    Require(second.vtable == savedVtable);
    Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(&second) == 17);
    Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(&second) == 9);
    Require(_ZN6icu_6813ParsePositionaSERKS0__nid_postfix(&second, &second) == &second);
    Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&second, &first));

    reinterpret_cast<Destructor>(const_cast<void*>(copied.vtable[0]))(&copied);
    _ZN6icu_6813ParsePositionD1Ev_nid_postfix(&second);
    _ZN6icu_6813ParsePositionD2Ev_nid_postfix(&first);
    Require(g_liveBlocks.empty());
}

void CheckCloneAndDeletingDestructor() {
    Icu::ParsePosition source{};
    _ZN6icu_6813ParsePositionC2Ei_nid_postfix(&source, 123);
    source.errorIndex = 45;

    errno = 23;
    Icu::ParsePosition* cloned = _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&source);
    Require(errno == 23);
    Require(cloned != nullptr && cloned != &source);
    Require(g_liveBlocks.size() == 1 && g_liveBlocks.front() == cloned);
    Require(cloned->vtable == source.vtable);
    Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(cloned) == 123);
    Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(cloned) == 45);
    Require(_ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&source, cloned));

    reinterpret_cast<Destructor>(const_cast<void*>(cloned->vtable[1]))(cloned);
    Require(g_liveBlocks.empty());

    Icu::ParsePosition* secondClone = _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&source);
    Require(secondClone != nullptr && g_liveBlocks.size() == 1);
    _ZN6icu_6813ParsePositionD0Ev_nid_postfix(secondClone);
    Require(g_liveBlocks.empty());

    g_allocationFails = true;
    Require(_ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&source) == nullptr);
    g_allocationFails = false;
    Require(g_liveBlocks.empty());

    _ZN6icu_6813ParsePositionD1Ev_nid_postfix(&source);
}

void CheckGuestMemorySafety() {
    Icu::ParsePosition valid{};
    _ZN6icu_6813ParsePositionC1Ev_nid_postfix(&valid);
    auto* const unmapped = reinterpret_cast<Icu::ParsePosition*>(std::uintptr_t{0x10});

    RequireFault([&] { _ZN6icu_6813ParsePositionC1Ev_nid_postfix(nullptr); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2Ev_nid_postfix(nullptr); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2Ei_nid_postfix(nullptr, 1); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(nullptr, &valid); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(&valid, nullptr); });
    RequireFault([&] { _ZN6icu_6813ParsePositionD0Ev_nid_postfix(nullptr); });
    RequireFault([&] { _ZN6icu_6813ParsePositionD1Ev_nid_postfix(nullptr); });
    RequireFault([&] { _ZN6icu_6813ParsePositionD2Ev_nid_postfix(nullptr); });
    RequireFault([&] { _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(nullptr, &valid); });
    RequireFault([&] { _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(&valid, nullptr); });
    RequireFault([&] { _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(nullptr, &valid); });
    RequireFault([&] { _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(&valid, nullptr); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(nullptr); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(nullptr); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(nullptr); });

    RequireFault([&] { _ZN6icu_6813ParsePositionC1Ev_nid_postfix(unmapped); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2Ei_nid_postfix(unmapped, 5); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(&valid, unmapped); });
    RequireFault([&] { _ZN6icu_6813ParsePositionD1Ev_nid_postfix(unmapped); });
    RequireFault([&] { _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(&valid, unmapped); });
    RequireFault([&] { _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(unmapped, &valid); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(unmapped); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(unmapped); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(unmapped); });

    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
#endif
    void* pages = nullptr;
#ifdef _WIN32
    pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE, PAGE_NOACCESS);
    Require(pages != nullptr);
    Require(VirtualAlloc(pages, pageSize, MEM_COMMIT, PAGE_READWRITE) != nullptr);
#else
    pages = mmap(nullptr, pageSize * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED && mprotect(pages, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    auto* const roPos = static_cast<Icu::ParsePosition*>(pages);
    roPos->vtable = valid.vtable;
    roPos->index = 77;
    roPos->errorIndex = 88;
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(pages, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(pages, pageSize, PROT_READ) == 0);
#endif
    Require(_ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(roPos) == 77);
    Require(_ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(roPos) == 88);
    RequireFault([&] { _ZN6icu_6813ParsePositionC1Ev_nid_postfix(roPos); });
    RequireFault([&] { _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(roPos, &valid); });
    RequireFault([&] { _ZN6icu_6813ParsePositionD1Ev_nid_postfix(roPos); });
    RequireFault([&] { _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(roPos, &valid); });

    g_customAllocation = roPos;
    RequireFault([&] { _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(&valid); });
    Require(g_customAllocation == nullptr && g_liveBlocks.empty());

    auto* const splitPos = reinterpret_cast<Icu::ParsePosition*>(static_cast<char*>(pages) + pageSize - 8);
    RequireFault([&] { _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(splitPos); });
    RequireFault([&] { _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(splitPos); });
    RequireFault([&] { _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(splitPos, &valid); });

#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
    _ZN6icu_6813ParsePositionD1Ev_nid_postfix(&valid);
}

}

int main() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(nullptr, TestAllocate, TestReallocate, TestRelease, &status);
    Require(status == 0);
    CheckConstructorsAndAccessors();
    CheckCloneAndDeletingDestructor();
    CheckGuestMemorySafety();
    u_cleanup_nid_postfix();
    return 0;
}
