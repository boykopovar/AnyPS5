#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libc/include/GuestStacks.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <vector>
#include <windows.h>

static constexpr int SCE_OK = 0;
static constexpr std::size_t GUARD_BYTES = 0x10000;
static constexpr std::size_t MARKED_BYTES = 0x10000;
static constexpr std::uint32_t MARKER = 0x77040000u;
static constexpr std::size_t WORKER_STACK_BYTES = 1u << 20;
static constexpr int WORKER_COUNT = 65;
static constexpr DWORD EXIT_LIMIT_MS = 10000;

struct Region {
    std::uintptr_t start;
    std::size_t bytes;
    DWORD state;
    DWORD protection;

    bool operator==(const Region&) const = default;
};

static HANDLE initialThread = nullptr;
static std::uintptr_t stackLow = 0;
static std::uintptr_t stackHigh = 0;
static std::span<std::uint32_t> lowestWords;
static std::vector<Region> before;

#define Require(value) do { if (!(value)) { std::fprintf(stderr, "WindowsInitialThreadExit failed at line %d\n", __LINE__); std::_Exit(1); } } while (false)

static std::vector<Region> StackRegions() {
    std::vector<Region> regions;
    for (auto cursor = stackLow - GUARD_BYTES; cursor < stackHigh;) {
        MEMORY_BASIC_INFORMATION memory{};
        Require(VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) == sizeof(memory));
        const auto end = std::min(reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize, stackHigh);
        regions.push_back({cursor, end - cursor, memory.State, memory.Protect});
        cursor = end;
    }
    return regions;
}

static void* APS5_VABI EmptyWorker(void*) {
    return nullptr;
}

static void* APS5_VABI AfterInitialThread(void*) {
    Require(WaitForSingleObject(initialThread, EXIT_LIMIT_MS) == WAIT_OBJECT_0);
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK && scePthreadAttrSetstacksize(&attr, WORKER_STACK_BYTES) == SCE_OK);
    for (int i = 0; i < WORKER_COUNT; ++i) {
        Pthread worker = nullptr;
        Require(scePthreadCreate(&worker, &attr, EmptyWorker, nullptr, nullptr) == SCE_OK);
        Require(scePthreadJoin(worker, nullptr) == SCE_OK);
    }
    Require(StackRegions() == before);
    Require(std::all_of(lowestWords.begin(), lowestWords.end(), [](std::uint32_t word) { return word == MARKER; }));
    std::_Exit(0);
}

static void APS5_VABI OnGuestStack(void*) {
    Require(scePthreadSelf() != nullptr);
    const auto* tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    stackLow = reinterpret_cast<std::uintptr_t>(tib->StackLimit);
    stackHigh = reinterpret_cast<std::uintptr_t>(tib->StackBase);
    lowestWords = {reinterpret_cast<std::uint32_t*>(stackLow), MARKED_BYTES / sizeof(std::uint32_t)};
    Require(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)) > stackLow + 2 * MARKED_BYTES);
    std::fill(lowestWords.begin(), lowestWords.end(), MARKER);
    before = StackRegions();
    Pthread observer = nullptr;
    Require(scePthreadCreate(&observer, nullptr, AfterInitialThread, nullptr, nullptr) == SCE_OK);
    scePthreadExit(nullptr);
}

int main() {
    Require(DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &initialThread, 0, FALSE, DUPLICATE_SAME_ACCESS));
    GuestStacks::EnterGuestMainStack_nid_no_patch(nullptr, OnGuestStack);
}
