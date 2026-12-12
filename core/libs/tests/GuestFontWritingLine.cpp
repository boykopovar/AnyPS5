#include "prx/libSceFont/include/Api.hpp"
#include "prx/libSceFont/include/FontTypes.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Font writing line check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template <typename F>
static bool Throws(F f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

struct AllocationState {
    std::size_t live = 0;
    std::uint32_t lastSize = 0;
    bool fail = false;
    FontMemory* clearOnAlloc = nullptr;
};

static void* APS5_VABI Allocate(void* object, std::uint32_t size) {
    auto& state = *static_cast<AllocationState*>(object);
    state.lastSize = size;
    if (state.fail) return nullptr;
    void* allocation = std::malloc(size);
    if (allocation) {
        ++state.live;
        if (state.clearOnAlloc) {
            state.clearOnAlloc->iface = nullptr;
            state.clearOnAlloc->mspace_handle = nullptr;
        }
    }
    return allocation;
}

static void APS5_VABI Deallocate(void* object, void* allocation) {
    auto& state = *static_cast<AllocationState*>(object);
    Require(allocation && state.live > 0);
    --state.live;
    std::free(allocation);
}

constexpr std::uint64_t SPACE_BEFORE = std::uint64_t{1} << 30;
constexpr std::uint64_t SPACE_AFTER = std::uint64_t{1} << 31;

static std::uint64_t Attribute(std::uint64_t level, std::uint64_t flags = 0) {
    return 0xFA | (level << 8) | flags;
}

static bool Same(const FontWritingMetrics& a, const FontWritingMetrics& b) {
    return a.advanceX == b.advanceX && a.advanceY == b.advanceY && a.Extent.top == b.Extent.top &&
           a.Extent.bottom == b.Extent.bottom && a.Extent.left == b.Extent.left && a.Extent.right == b.Extent.right;
}

static bool SpaceIs(void* line, float advance, float head, float inner, float tail) {
    float gotAdvance = -1.0f;
    float gotHead = -1.0f;
    float gotInner = -1.0f;
    float gotTail = -1.0f;
    return sceFontWritingLineGetOrderingSpace(line, &gotAdvance, &gotHead, &gotInner, &gotTail) == SCE_FONT_OK && gotAdvance == advance &&
           gotHead == head && gotInner == inner && gotTail == tail;
}

static bool StepIs(const FontWritingLineStep* step, float x, float progress, const FontWritingMetrics& run, void* orderer) {
    return step && step->x == x && step->y == 0.0f && step->advanceX == 0.0f && step->advanceY == 0.0f &&
           step->spacingProgress == progress && step->writingOrderer == orderer && step->Adjusting.x == 0.0f &&
           step->Adjusting.y == 0.0f && Same(step->Metrics, run);
}

static bool OrderIs(void* line, const std::uint64_t* levels, const std::size_t* order, std::size_t count) {
    static int orderers[16];
    const FontWritingMetrics run{1.0f, 0.0f, {-1.0f, 1.0f, 0.0f, 1.0f}};
    if (sceFontWritingLineClear(line) != SCE_FONT_OK) return false;
    for (std::size_t i = 0; i < count; ++i) {
        if (sceFontWritingLineWritesOrder(line, Attribute(levels[i]), &run, &orderers[i]) != SCE_FONT_OK) return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const FontWritingLineStep* step = sceFontWritingLineRefersRenderStep(line);
        if (!step || step->writingOrderer != &orderers[order[i]]) return false;
    }
    return sceFontWritingLineRefersRenderStep(line) == nullptr;
}

int main() {
    AllocationState allocations;
    FontMemoryInterface memoryInterface{};
    memoryInterface.alloc = Allocate;
    memoryInterface.dealloc = Deallocate;
    FontMemory memory{};
    void* line = nullptr;
    Require(sceFontCreateWritingLine(nullptr, 0x12, nullptr, &line) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, &line) == SCE_FONT_ERROR_INVALID_MEMORY);
    {
        void* sentinel = &allocations;
        errno = 71;
        Require(sceFontCreateWritingLine(reinterpret_cast<const FontMemory*>(0x1), 0x12, nullptr, &sentinel) == SCE_FONT_ERROR_INVALID_MEMORY);
        Require(errno == 71 && sentinel == &allocations);
        Require(sceFontCreateWritingLine(reinterpret_cast<const FontMemory*>(static_cast<std::uintptr_t>(-4096)), 0x12, nullptr, &sentinel) == SCE_FONT_ERROR_INVALID_MEMORY && sentinel == &allocations);
    }
    {
        constexpr std::size_t regionSize = 4096;
#ifdef _WIN32
        auto* region = static_cast<std::byte*>(VirtualAlloc(nullptr, regionSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#else
        auto* region = static_cast<std::byte*>(mmap(nullptr, regionSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
#endif
        Require(region != nullptr);
        std::memcpy(region, &memory, sizeof(memory));
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(region, regionSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        Require(mprotect(region, regionSize, PROT_NONE) == 0);
#endif
        void* sentinel = &allocations;
        errno = 71;
        Require(sceFontCreateWritingLine(reinterpret_cast<const FontMemory*>(region), 0x12, nullptr, &sentinel) == SCE_FONT_ERROR_INVALID_MEMORY);
        Require(errno == 71 && sentinel == &allocations);
#ifdef _WIN32
        VirtualFree(region, 0, MEM_RELEASE);
#else
        munmap(region, regionSize);
#endif
    }
    {
        constexpr std::size_t regionSize = 4096;
#ifdef _WIN32
        auto* readable = static_cast<std::byte*>(VirtualAlloc(nullptr, regionSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        auto* guarded = static_cast<std::byte*>(VirtualAlloc(nullptr, regionSize, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS));
#else
        auto* readable = static_cast<std::byte*>(mmap(nullptr, regionSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        auto* guarded = static_cast<std::byte*>(mmap(nullptr, regionSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
#endif
        Require(readable != nullptr && guarded != nullptr);
        FontMemory readableMemory{};
        readableMemory.mem_kind = 0xF00;
        readableMemory.iface = reinterpret_cast<const FontMemoryInterface*>(guarded);
        std::memcpy(readable, &readableMemory, sizeof(readableMemory));
        void* sentinel = &allocations;
        errno = 71;
        Require(sceFontCreateWritingLine(reinterpret_cast<const FontMemory*>(readable), 0x12, nullptr, &sentinel) == SCE_FONT_ERROR_INVALID_MEMORY);
        Require(errno == 71 && sentinel == &allocations);
#ifdef _WIN32
        VirtualFree(readable, 0, MEM_RELEASE);
        VirtualFree(guarded, 0, MEM_RELEASE);
#else
        munmap(readable, regionSize);
        munmap(guarded, regionSize);
#endif
    }
    memory.mem_kind = 0xF00;
    memory.mspace_handle = &allocations;
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, &line) == SCE_FONT_ERROR_INVALID_MEMORY);
    memory.iface = &memoryInterface;
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, reinterpret_cast<void**>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71 && allocations.live == 0);
    {
        FontMemory mutableMemory = memory;
        allocations.clearOnAlloc = &mutableMemory;
        errno = 71;
        Require(sceFontCreateWritingLine(&mutableMemory, 0x12, nullptr, reinterpret_cast<void**>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
        Require(errno == 71 && allocations.live == 0 && mutableMemory.iface == nullptr && mutableMemory.mspace_handle == nullptr);
        allocations.clearOnAlloc = nullptr;
    }
    for (int form : {0, 0x10, 0x13}) Require(sceFontCreateWritingLine(&memory, form, nullptr, &line) == SCE_FONT_ERROR_INVALID_PARAMETER && !line);
    std::uint16_t detail = 0x0FD5;
    Require(sceFontCreateWritingLine(&memory, 0x12, &detail, &line) == SCE_FONT_ERROR_INVALID_PARAMETER && !line);
    allocations.fail = true;
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, &line) == SCE_FONT_ERROR_ALLOCATION_FAILED && !line);
    allocations.fail = false;
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, &line) == SCE_FONT_OK && line);
    Require(allocations.lastSize == 2208 && allocations.live == 1);
    void* ltr = nullptr;
    Require(sceFontCreateWritingLine(&memory, 0x12, nullptr, &ltr) == SCE_FONT_OK && ltr != nullptr && ltr != line);
    void* rtl = nullptr;
    Require(sceFontCreateWritingLine(&memory, 0x11, nullptr, &rtl) == SCE_FONT_OK && rtl != nullptr);

    FontWritingMetrics metrics{1.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    Require(SpaceIs(line, 0.0f, 0.0f, 0.0f, 0.0f));
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);
    Require(sceFontWritingLineGetRenderMetrics(line, &metrics) == SCE_FONT_OK && Same(metrics, {}));

    int a = 0;
    int b = 0;
    int c = 0;
    int d = 0;
    const FontWritingMetrics runA{10.0f, 0.0f, {-8.0f, 2.0f, 1.0f, 9.0f}};
    const FontWritingMetrics runB{6.0f, 0.0f, {-12.0f, 3.0f, -1.0f, 5.0f}};
    const FontWritingMetrics runC{8.0f, 0.0f, {-4.0f, 1.0f, 2.0f, 5.0f}};
    const FontWritingMetrics runD{4.0f, 0.0f, {-4.0f, 1.0f, 0.0f, 20.0f}};

    Require(sceFontWritingLineWritesOrder(nullptr, Attribute(0), &runA, &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontWritingLineWritesOrder(line, 1, &runA, &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontWritingLineWritesOrder(line, 0x1FB, &runA, &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runA, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0x7F), &runA, &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), reinterpret_cast<const FontWritingMetrics*>(0x10), &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);

    Require(sceFontWritingLineWritesOrder(line, 0, &runA, &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    allocations.fail = true;
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runA, &a) == SCE_FONT_ERROR_ALLOCATION_FAILED);
    allocations.fail = false;
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runA, &a) == SCE_FONT_OK);
    Require(allocations.lastSize == 64);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runB, &b) == SCE_FONT_OK);
    Require(SpaceIs(line, 16.0f, 1.0f, 0.0f, 1.0f));
    Require(sceFontWritingLineGetRenderMetrics(line, &metrics) == SCE_FONT_OK && Same(metrics, {}));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 0.0f, 0.0f, runA, &a));
    Require(sceFontWritingLineGetRenderMetrics(line, &metrics) == SCE_FONT_OK && Same(metrics, {}));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 10.0f, 0.0f, runB, &b));
    Require(sceFontWritingLineGetRenderMetrics(line, &metrics) == SCE_FONT_OK && Same(metrics, {10.0f, 0.0f, {-8.0f, 2.0f, 1.0f, 9.0f}}));
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);
    Require(sceFontWritingLineGetRenderMetrics(line, &metrics) == SCE_FONT_OK && Same(metrics, {16.0f, 0.0f, {-12.0f, 3.0f, 1.0f, 15.0f}}));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 0.0f, 0.0f, runA, &a));
    Require(sceFontWritingLineGetRenderMetrics(line, &metrics) == SCE_FONT_OK && Same(metrics, {}));

    Require(sceFontWritingLineWritesOrder(line, Attribute(0x7E), nullptr, &d) == SCE_FONT_OK);
    Require(SpaceIs(line, 0.0f, 0.0f, 0.0f, 0.0f));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 0.0f, 0.0f, {}, &d));
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);

    Require(sceFontWritingLineClear(line) == SCE_FONT_OK);
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runA, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(1), &runB, &b) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(1), &runC, &c) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runD, &d) == SCE_FONT_OK);
    Require(SpaceIs(line, 28.0f, 1.0f, 0.0f, -16.0f));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 0.0f, 0.0f, runA, &a));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 10.0f, 0.0f, runC, &c));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 18.0f, 0.0f, runB, &b));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 24.0f, 0.0f, runD, &d));
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);

    Require(sceFontWritingLineClear(line) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runA, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(1), &runB, &b) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(2), &runC, &c) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(2), &runD, &d) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(1), &runA, &b) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runB, &a) == SCE_FONT_OK);
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 0.0f, 0.0f, runA, &a));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 10.0f, 0.0f, runA, &b));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 20.0f, 0.0f, runC, &c));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 28.0f, 0.0f, runD, &d));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 32.0f, 0.0f, runB, &b));
    Require(StepIs(sceFontWritingLineRefersRenderStep(line), 38.0f, 0.0f, runB, &a));
    Require(sceFontWritingLineRefersRenderStep(line) == nullptr);

    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0, SPACE_AFTER), &runA, &a) == SCE_FONT_OK);
    Require(SpaceIs(ltr, 10.0f, 1.0f, 0.0f, 1.0f));
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0), &runC, &c) == SCE_FONT_OK);
    Require(SpaceIs(ltr, 18.0f, 1.0f, 3.0f, 3.0f));
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0, SPACE_BEFORE), &runB, &b) == SCE_FONT_OK);
    Require(SpaceIs(ltr, 24.0f, 1.0f, 5.0f, 1.0f));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 0.0f, 0.0f, runA, &a));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 10.0f, 3.0f / 5.0f, runC, &c));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 18.0f, 1.0f, runB, &b));
    Require(sceFontWritingLineRefersRenderStep(ltr) == nullptr);

    Require(sceFontWritingLineClear(ltr) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0, SPACE_AFTER), &runA, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(1), &runC, &c) == SCE_FONT_OK);
    Require(SpaceIs(ltr, 18.0f, 1.0f, 3.0f, 3.0f));
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(1), &runB, &b) == SCE_FONT_OK);
    Require(SpaceIs(ltr, 24.0f, 1.0f, 0.0f, 3.0f));
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(1, SPACE_AFTER), &runD, &d) == SCE_FONT_OK);
    Require(SpaceIs(ltr, 28.0f, 1.0f, -16.0f, 3.0f));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 0.0f, 0.0f, runA, &a));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 10.0f, 1.0f / -16.0f, runD, &d));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 14.0f, 1.0f, runB, &b));
    Require(StepIs(sceFontWritingLineRefersRenderStep(ltr), 20.0f, 1.0f, runC, &c));
    Require(sceFontWritingLineRefersRenderStep(ltr) == nullptr);

    Require(sceFontWritingLineWritesOrder(rtl, Attribute(0, SPACE_AFTER), &runA, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(rtl, Attribute(0), &runC, &c) == SCE_FONT_OK);
    Require(SpaceIs(rtl, 18.0f, 5.0f, 15.0f, 9.0f));
    Require(StepIs(sceFontWritingLineRefersRenderStep(rtl), 0.0f, 0.0f, runC, &c));
    Require(StepIs(sceFontWritingLineRefersRenderStep(rtl), 8.0f, 1.0f, runA, &a));
    Require(sceFontWritingLineRefersRenderStep(rtl) == nullptr);
    Require(sceFontWritingLineGetRenderMetrics(rtl, &metrics) == SCE_FONT_OK && Same(metrics, {18.0f, 0.0f, {-8.0f, 2.0f, 2.0f, 17.0f}}));


    const std::uint64_t nested[] = {0, 1, 2, 3, 1, 1, 0};
    const std::size_t nestedOrder[] = {0, 5, 4, 2, 3, 1, 6};
    Require(OrderIs(ltr, nested, nestedOrder, 7));
    const std::uint64_t repeated[] = {0, 1, 1, 2, 2, 0, 1, 2, 2, 0};
    const std::size_t repeatedOrder[] = {0, 3, 4, 2, 1, 5, 7, 8, 6, 9};
    Require(OrderIs(ltr, repeated, repeatedOrder, 10));
    const std::uint64_t skipped[] = {0, 2, 3, 3, 2, 1, 0};
    const std::size_t skippedOrder[] = {0, 5, 1, 3, 2, 4, 6};
    Require(OrderIs(ltr, skipped, skippedOrder, 7));

    const FontWritingMetrics runE{10.0f, 3.0f, {-8.0f, 2.0f, 1.0f, 9.0f}};
    const FontWritingMetrics runF{6.0f, -1.0f, {-12.0f, 3.0f, -1.0f, 5.0f}};
    Require(sceFontWritingLineClear(ltr) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0), &runE, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0), &runF, &b) == SCE_FONT_OK);
    auto* adjusted = const_cast<FontWritingLineStep*>(sceFontWritingLineRefersRenderStep(ltr));
    Require(adjusted && adjusted->x == 0.0f && adjusted->y == 0.0f && adjusted->writingOrderer == &a);
    adjusted->Adjusting = {2.0f, 5.0f};
    const FontWritingLineStep* second = sceFontWritingLineRefersRenderStep(ltr);
    Require(second && second->x == 10.0f && second->y == 3.0f && second->Adjusting.x == 0.0f && second->Adjusting.y == 0.0f);
    Require(sceFontWritingLineGetRenderMetrics(ltr, &metrics) == SCE_FONT_OK && Same(metrics, {12.0f, 8.0f, {-3.0f, 7.0f, 3.0f, 11.0f}}));
    Require(sceFontWritingLineRefersRenderStep(ltr) == nullptr);
    Require(sceFontWritingLineGetRenderMetrics(ltr, &metrics) == SCE_FONT_OK && Same(metrics, {16.0f, 2.0f, {-9.0f, 7.0f, 3.0f, 15.0f}}));

    const FontWritingMetrics runG{6.0f, 0.0f, {0.0f, 8.0f, 0.0f, 6.0f}};
    const FontWritingMetrics runH{5.0f, 0.0f, {2.0f, 12.0f, 1.0f, 4.0f}};
    Require(sceFontWritingLineClear(ltr) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0), &runG, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0), &runH, &b) == SCE_FONT_OK);
    Require(sceFontWritingLineRefersRenderStep(ltr) != nullptr);
    Require(sceFontWritingLineRefersRenderStep(ltr) != nullptr);
    Require(sceFontWritingLineGetRenderMetrics(ltr, &metrics) == SCE_FONT_OK && Same(metrics, {6.0f, 0.0f, {0.0f, 8.0f, 0.0f, 6.0f}}));
    Require(sceFontWritingLineRefersRenderStep(ltr) == nullptr);
    Require(sceFontWritingLineGetRenderMetrics(ltr, &metrics) == SCE_FONT_OK && Same(metrics, {11.0f, 0.0f, {0.0f, 12.0f, 0.0f, 10.0f}}));

    const FontWritingMetrics runI{4.0f, 0.0f, {2.0f, 8.0f, 3.0f, 5.0f}};
    Require(sceFontWritingLineClear(ltr) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(ltr, Attribute(0), &runI, &c) == SCE_FONT_OK);
    Require(sceFontWritingLineRefersRenderStep(ltr) != nullptr);
    Require(sceFontWritingLineRefersRenderStep(ltr) == nullptr);
    Require(sceFontWritingLineGetRenderMetrics(ltr, &metrics) == SCE_FONT_OK && Same(metrics, {4.0f, 0.0f, {2.0f, 8.0f, 3.0f, 5.0f}}));

    float space = 7.0f;
    Require(sceFontWritingLineGetOrderingSpace(rtl, nullptr, nullptr, &space, nullptr) == SCE_FONT_OK && space == 15.0f);
    Require(Throws([&] { sceFontWritingLineGetOrderingSpace(rtl, &space, &space, &space, nullptr); }));
    Require(sceFontWritingLineGetOrderingSpace(nullptr, &space, nullptr, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER && space == 0.0f);
    Require(sceFontWritingLineGetRenderMetrics(nullptr, &metrics) == SCE_FONT_ERROR_INVALID_PARAMETER && Same(metrics, {}));
    Require(sceFontWritingLineGetRenderMetrics(rtl, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontWritingLineGetRenderMetrics(ltr, reinterpret_cast<FontWritingMetrics*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontWritingLineGetRenderMetrics(nullptr, reinterpret_cast<FontWritingMetrics*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontWritingLineGetOrderingSpace(rtl, nullptr, nullptr, reinterpret_cast<float*>(0x10), nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontWritingLineGetOrderingSpace(rtl, reinterpret_cast<float*>(0x10), nullptr, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontWritingLineClear(nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);


    Require(sceFontWritingLineClear(rtl) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(rtl, Attribute(1), &runA, &a) == SCE_FONT_OK);
    Require(SpaceIs(rtl, runA.advanceX, runA.Extent.right, 0.0f, runA.advanceX - runA.Extent.left));

    Require(sceFontWritingLineClear(rtl) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(rtl, Attribute(1, SPACE_BEFORE), &runA, &a) == SCE_FONT_OK);
    Require(sceFontWritingLineWritesOrder(rtl, Attribute(1), &runC, &c) == SCE_FONT_OK);
    Require(SpaceIs(rtl, 18.0f, 17.0f, 4.0f, 16.0f));
    Require(StepIs(sceFontWritingLineRefersRenderStep(rtl), 0.0f, 0.0f, runC, &c));
    Require(StepIs(sceFontWritingLineRefersRenderStep(rtl), 8.0f, 1.0f, runA, &a));
    Require(!sceFontWritingLineRefersRenderStep(rtl));
    const std::uint64_t arabic[] = {1, 1, 1};
    const std::size_t visual[] = {2, 1, 0};
    Require(OrderIs(rtl, arabic, visual, 3));
    const std::uint64_t withDigits[] = {1, 1, 2};
    Require(OrderIs(rtl, withDigits, visual, 3));

    int notALine = 0;
    Require(sceFontWritingLineRefersRenderStep(nullptr) == nullptr);
    Require(sceFontWritingLineClear(&notALine) == SCE_FONT_ERROR_INVALID_WRITING);
    Require(sceFontWritingLineRefersRenderStep(&notALine) == nullptr);
    space = 7.0f;
    Require(sceFontWritingLineGetOrderingSpace(&notALine, &space, &space, &space, &space) == SCE_FONT_ERROR_INVALID_WRITING && space == 0.0f);
    metrics = runA;
    Require(sceFontWritingLineGetRenderMetrics(&notALine, &metrics) == SCE_FONT_ERROR_INVALID_WRITING && Same(metrics, {}));
    Require(sceFontWritingLineWritesOrder(&notALine, 0, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontWritingLineWritesOrder(&notALine, Attribute(0), nullptr, &a) == SCE_FONT_ERROR_INVALID_WRITING);
    void* bogus = &notALine;
    Require(sceFontDestroyWritingLine(&bogus) == SCE_FONT_ERROR_INVALID_WRITING && bogus == &notALine);

    memory.mem_kind = 0;
    Require(sceFontWritingLineClear(line) == SCE_FONT_ERROR_INVALID_WRITING);
    Require(sceFontWritingLineWritesOrder(line, Attribute(0), &runA, &a) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontDestroyWritingLine(&line) == SCE_FONT_ERROR_INVALID_WRITING && line);
    memory.mem_kind = 0xF00;
    void* destroyed = line;
    Require(sceFontDestroyWritingLine(&line) == SCE_FONT_OK && line == nullptr);
    Require(sceFontDestroyWritingLine(&line) == SCE_FONT_ERROR_INVALID_PARAMETER && line == nullptr);
    Require(sceFontDestroyWritingLine(nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontDestroyWritingLine(reinterpret_cast<void**>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER && errno == 71);
    Require(sceFontWritingLineClear(destroyed) == SCE_FONT_ERROR_INVALID_WRITING);
    Require(sceFontWritingLineWritesOrder(destroyed, Attribute(0), &runA, &a) == SCE_FONT_ERROR_INVALID_WRITING);
    Require(sceFontDestroyWritingLine(&ltr) == SCE_FONT_OK && ltr == nullptr);
    Require(sceFontDestroyWritingLine(&rtl) == SCE_FONT_OK && rtl == nullptr);
    Require(allocations.live == 0);
    std::puts("font writing line: ok");
}
