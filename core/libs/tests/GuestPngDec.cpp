#include "prx/libScePngDec/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "Decoder/Png.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <source_location>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void ClobberErrno(std::uintptr_t, std::size_t) { errno = 99; }

static void* gTamperContext = nullptr;
static std::uintptr_t gWatchReadStart = 0;
static std::uintptr_t gWatchReadEnd = 0;

static void TamperContextOnRead(std::uintptr_t address, std::size_t) {
    errno = 99;
    if (gTamperContext && address >= gWatchReadStart && address < gWatchReadEnd) {
        std::memset(static_cast<std::uint8_t*>(gTamperContext) + sizeof(void*), 0, 16);
    }
}

static void* gTrappedPngPage = nullptr;
static std::size_t gTrappedPngPageSize = 0;
static unsigned gTrappedPngReadCalls = 0;

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: PNG decoder assertion failed\n", location.file_name(), location.line());
    std::abort();
}

static void ResolveTrappedPngHook(std::uintptr_t address, std::size_t) {
    errno = 99;
    if (!gTrappedPngPage) return;
    const auto base = reinterpret_cast<std::uintptr_t>(gTrappedPngPage);
    if (address >= base && address < base + gTrappedPngPageSize) {
        ++gTrappedPngReadCalls;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(gTrappedPngPage, gTrappedPngPageSize, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(gTrappedPngPage, gTrappedPngPageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    }
}

static void ProtectTrappedPngPage(bool noAccess) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(gTrappedPngPage, gTrappedPngPageSize, noAccess ? PAGE_NOACCESS : PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(gTrappedPngPage, gTrappedPngPageSize, noAccess ? PROT_NONE : PROT_READ | PROT_WRITE) == 0);
#endif
}

static std::size_t PeakVirtualBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0);
    Require(counters.PeakPagefileUsage > 0);
    return static_cast<std::size_t>(counters.PeakPagefileUsage);
#elif defined(__APPLE__)
    rusage usage{};
    Require(getrusage(RUSAGE_SELF, &usage) == 0);
    Require(usage.ru_maxrss > 0);
    return static_cast<std::size_t>(usage.ru_maxrss);
#else
    std::FILE* status = std::fopen("/proc/self/status", "r");
    Require(status != nullptr);
    unsigned long peakKb = 0;
    bool found = false;
    char line[256];
    while (std::fgets(line, sizeof(line), status) != nullptr) {
        if (std::sscanf(line, "VmPeak: %lu kB", &peakKb) == 1) {
            found = true;
            break;
        }
    }
    Require(std::fclose(status) == 0);
    Require(found);
    Require(peakKb > 0);
    return static_cast<std::size_t>(peakKb) * 1024u;
#endif
}

template <typename Call>
static std::int32_t CallWithoutHugeAllocation(Call call) {
    const std::size_t before = PeakVirtualBytes();
    std::int32_t result = 0;
    bool threw = false;
    try {
        result = call();
    } catch (...) {
        threw = true;
    }
    const std::size_t after = PeakVirtualBytes();
    Require(!threw);
    Require(after >= before);
    Require(after < before + (256ull << 20));
    return result;
}

struct StreamFeed {
    const std::uint8_t* data;
    std::size_t remaining;
};

static std::int32_t APS5_VABI FeedStream(PngDecInputChunk* chunk, void* arg) {
    auto* feed = static_cast<StreamFeed*>(arg);
    if (!chunk || !feed) return -1;
    chunk->data = feed->data;
    chunk->size = static_cast<std::uint32_t>(feed->remaining);
    feed->remaining = 0;
    return 0;
}

class GuardedHandlePage {
public:
    GuardedHandlePage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
        Require(memory != nullptr);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        memory = static_cast<std::uint8_t*>(mmap(nullptr, pageSize * 3, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
#endif
        Protect(false);
        std::memset(memory + pageSize, 0x5A, pageSize);
    }

    ~GuardedHandlePage() {
#ifdef _WIN32
        Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(memory, pageSize * 3) == 0);
#endif
    }

    GuardedHandlePage(const GuardedHandlePage&) = delete;
    GuardedHandlePage& operator=(const GuardedHandlePage&) = delete;

    void Protect(bool readOnly) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory + pageSize, pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(memory + pageSize, pageSize, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

    std::uint8_t* Data() const { return memory + pageSize; }

    std::uint8_t* End(std::size_t bytes) const {
        Require(bytes <= pageSize);
        return memory + pageSize * 2 - bytes;
    }

private:
    std::uint8_t* memory = nullptr;
    std::size_t pageSize = 0;
};

class PagedWorkMemory {
public:
    explicit PagedWorkMemory(std::size_t minBytes) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        pageCount = (minBytes + pageSize - 1) / pageSize;
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageCount * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        pageCount = (minBytes + pageSize - 1) / pageSize;
        data = static_cast<std::uint8_t*>(mmap(nullptr, pageCount * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(data != MAP_FAILED);
#endif
        std::memset(data, 0xA5, pageCount * pageSize);
    }

    ~PagedWorkMemory() {
#ifdef _WIN32
        Require(VirtualFree(data, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(data, pageCount * pageSize) == 0);
#endif
    }

    PagedWorkMemory(const PagedWorkMemory&) = delete;
    PagedWorkMemory& operator=(const PagedWorkMemory&) = delete;

    void ProtectPage(std::size_t index, bool readOnly) {
        Require(index < pageCount);
        std::uint8_t* const page = data + index * pageSize;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(page, pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(page, pageSize, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

    std::uint8_t* Data() const { return data; }
    std::size_t PageSize() const { return pageSize; }

private:
    std::uint8_t* data = nullptr;
    std::size_t pageSize = 0;
    std::size_t pageCount = 0;
};

struct RollbackHookState {
    GuardedHandlePage* handlePage = nullptr;
    PagedWorkMemory* work = nullptr;
    std::uintptr_t targetAddress = 0;
    std::size_t protectPageIndex = 0;
    bool protectWorkOnHandleWrite = false;
    bool toggleWorkPage = false;
    std::size_t workWriteCount = 0;
};

static RollbackHookState gRollbackHook{};

static void RollbackWriteHook(std::uintptr_t address, std::size_t) {
    errno = 99;
    if (gRollbackHook.toggleWorkPage && gRollbackHook.work && address == gRollbackHook.targetAddress) {
        const std::size_t count = gRollbackHook.workWriteCount++;
        if (count == 0) gRollbackHook.work->ProtectPage(gRollbackHook.protectPageIndex, true);
        else if (count == 1) gRollbackHook.work->ProtectPage(gRollbackHook.protectPageIndex, false);
        return;
    }
    if (gRollbackHook.handlePage && address == gRollbackHook.targetAddress) {
        gRollbackHook.handlePage->Protect(true);
        if (gRollbackHook.protectWorkOnHandleWrite && gRollbackHook.work) {
            gRollbackHook.work->ProtectPage(gRollbackHook.protectPageIndex, true);
        }
    }
}

static void CheckCreatePreservesLiveContext(const PngDecCreateParam& param, std::int32_t memorySize, const std::vector<std::uint8_t>& rgbPng) {
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80690001);
    GuardedHandlePage handlePage;
    auto* const partialHandle = handlePage.End(sizeof(void*) / 2);
    auto* const straddlingHandle = reinterpret_cast<void**>(partialHandle);

    std::vector<unsigned char> untouched(static_cast<std::size_t>(memorySize) + 16, 0xA5);
    errno = 71;
    Require(scePngDecCreate(&param, untouched.data(), static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(0x10)) == invalidAddr);
    Require(errno == 71);
    Require(std::all_of(untouched.begin(), untouched.end(), [](unsigned char byte) { return byte == 0xA5; }));

    errno = 71;
    Require(scePngDecCreate(&param, untouched.data(), static_cast<std::uint32_t>(memorySize), straddlingHandle) == invalidAddr);
    Require(errno == 71);
    Require(std::all_of(untouched.begin(), untouched.end(), [](unsigned char byte) { return byte == 0xA5; }));
    Require(std::all_of(partialHandle, partialHandle + sizeof(void*) / 2, [](std::uint8_t byte) { return byte == 0x5A; }));

    handlePage.Protect(true);
    errno = 71;
    Require(scePngDecCreate(&param, untouched.data(), static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handlePage.Data())) == invalidAddr);
    Require(errno == 71);
    Require(std::all_of(untouched.begin(), untouched.end(), [](unsigned char byte) { return byte == 0xA5; }));
    handlePage.Protect(false);

    void* overflowHandle = reinterpret_cast<void*>(0x12345678);
    errno = 71;
    Require(scePngDecCreate(&param, reinterpret_cast<void*>(UINTPTR_MAX - 8), static_cast<std::uint32_t>(memorySize), &overflowHandle) == invalidAddr);
    Require(errno == 71);
    Require(overflowHandle == reinterpret_cast<void*>(0x12345678));

    auto* const partialContext = handlePage.End(16);
    void* contextOutHandle = reinterpret_cast<void*>(0x12345678);
    errno = 71;
    Require(scePngDecCreate(&param, partialContext, static_cast<std::uint32_t>(memorySize), &contextOutHandle) == invalidAddr);
    Require(errno == 71);
    Require(contextOutHandle == reinterpret_cast<void*>(0x12345678));
    Require(std::all_of(partialContext, partialContext + 16, [](std::uint8_t byte) { return byte == 0x5A; }));

    std::vector<unsigned char> liveWork(static_cast<std::size_t>(memorySize) + 16, 0xA5);
    void* liveHandle = nullptr;
    Require(scePngDecCreate(&param, liveWork.data(), static_cast<std::uint32_t>(memorySize), &liveHandle) == 0);
    const std::vector<unsigned char> beforeWork = liveWork;

    StreamFeed feed{rgbPng.data(), rgbPng.size()};
    PngDecInputControlParam streamParam{};
    streamParam.input = FeedStream;
    streamParam.input_argument = &feed;
    streamParam.operation = 0x10;
    PngDecImageInfo info{};
    Require(scePngDecDecodeWithInputControl(liveHandle, &streamParam, &info) == 0);
    Require(info.image_width == 3 && info.image_height == 2);

    errno = 71;
    Require(scePngDecCreate(&param, liveWork.data(), static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(0x10)) == invalidAddr);
    Require(errno == 71);
    Require(liveWork == beforeWork);

    errno = 71;
    Require(scePngDecCreate(&param, liveWork.data(), static_cast<std::uint32_t>(memorySize), straddlingHandle) == invalidAddr);
    Require(errno == 71);
    Require(liveWork == beforeWork);
    Require(std::all_of(partialHandle, partialHandle + sizeof(void*) / 2, [](std::uint8_t byte) { return byte == 0x5A; }));

    handlePage.Protect(true);
    errno = 71;
    Require(scePngDecCreate(&param, liveWork.data(), static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handlePage.Data())) == invalidAddr);
    Require(errno == 71);
    Require(liveWork == beforeWork);
    handlePage.Protect(false);

    std::vector<std::uint8_t> streamImage(3 * 2 * 4, 0xCC);
    streamParam.operation = 0x20;
    streamParam.image_mem_addr = streamImage.data();
    streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
    streamParam.pixel_format = 0;
    streamParam.alpha_value = 0x77;
    streamParam.image_pitch = 3 * 4;
    Require(scePngDecDecodeWithInputControl(liveHandle, &streamParam, nullptr) == (3 << 16 | 2));
    for (std::size_t pixel = 0; pixel < 6; ++pixel) {
        for (std::size_t c = 0; c < 3; ++c) Require(streamImage[pixel * 4 + c] == static_cast<std::uint8_t>(10 + (pixel * 3 + c) * 13));
        Require(streamImage[pixel * 4 + 3] == 0x77);
    }

    std::vector<std::uint8_t> directImage(3 * 2 * 4, 0xCC);
    PngDecDecodeParam directParam{};
    directParam.png_mem_addr = rgbPng.data();
    directParam.image_mem_addr = directImage.data();
    directParam.png_mem_size = static_cast<std::uint32_t>(rgbPng.size());
    directParam.image_mem_size = static_cast<std::uint32_t>(directImage.size());
    directParam.pixel_format = 0;
    directParam.alpha_value = 0x77;
    Require(scePngDecDecode(liveHandle, &directParam, &info) == (3 << 16 | 2));
    Require(directImage == streamImage);
    Require(scePngDecDelete(liveHandle) == 0);

    const PngDecCreateParam replacementParam{sizeof(PngDecCreateParam), 1, 2000};
    const std::int32_t replacementSize = scePngDecQueryMemorySize(&replacementParam);
    Require(replacementSize > memorySize);

    {
        std::vector<unsigned char> rollbackWork(static_cast<std::size_t>(replacementSize) + 16, 0xA5);
        void* const handleSlot = handlePage.Data();
        Require(scePngDecCreate(&param, rollbackWork.data(), static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* rollbackHandle = nullptr;
        std::memcpy(&rollbackHandle, handleSlot, sizeof(rollbackHandle));
        const std::vector<unsigned char> expectedWork = rollbackWork;

        StreamFeed rollbackFeed{rgbPng.data(), rgbPng.size()};
        PngDecInputControlParam rollbackStream{};
        rollbackStream.input = FeedStream;
        rollbackStream.input_argument = &rollbackFeed;
        rollbackStream.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(rollbackHandle, &rollbackStream, &info) == 0);

        gRollbackHook = RollbackHookState{&handlePage, nullptr, reinterpret_cast<std::uintptr_t>(handleSlot), 0, false, false, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(scePngDecCreate(&replacementParam, rollbackWork.data(), static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        handlePage.Protect(false);
        Require(rollbackWork == expectedWork);

        std::vector<std::uint8_t> retainedImage(3 * 2 * 4, 0xCC);
        rollbackStream.operation = 0x20;
        rollbackStream.image_mem_addr = retainedImage.data();
        rollbackStream.image_mem_size = static_cast<std::uint32_t>(retainedImage.size());
        rollbackStream.pixel_format = 0;
        rollbackStream.alpha_value = 0x77;
        rollbackStream.image_pitch = 3 * 4;
        Require(scePngDecDecodeWithInputControl(rollbackHandle, &rollbackStream, nullptr) == (3 << 16 | 2));
        Require(retainedImage == streamImage);
        Require(scePngDecDelete(rollbackHandle) == 0);
    }

    {
        PagedWorkMemory work(static_cast<std::size_t>(replacementSize) + 4096);
        void* const handleSlot = handlePage.Data();
        std::uint8_t* const ctxAddr = work.Data();
        Require(scePngDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* unrecoveredHandle = nullptr;
        std::memcpy(&unrecoveredHandle, handleSlot, sizeof(unrecoveredHandle));

        StreamFeed lostFeed{rgbPng.data(), rgbPng.size()};
        PngDecInputControlParam lostStream{};
        lostStream.input = FeedStream;
        lostStream.input_argument = &lostFeed;
        lostStream.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(unrecoveredHandle, &lostStream, &info) == 0);

        gRollbackHook = RollbackHookState{&handlePage, &work, reinterpret_cast<std::uintptr_t>(handleSlot), 0, true, false, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(scePngDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        work.ProtectPage(0, false);
        handlePage.Protect(false);

        std::vector<std::uint8_t> lostImage(3 * 2 * 4, 0xCC);
        lostStream.operation = 0x20;
        lostStream.image_mem_addr = lostImage.data();
        lostStream.image_mem_size = static_cast<std::uint32_t>(lostImage.size());
        lostStream.pixel_format = 0;
        lostStream.alpha_value = 0x77;
        lostStream.image_pitch = 3 * 4;
        bool threw = false;
        try {
            static_cast<void>(scePngDecDecodeWithInputControl(unrecoveredHandle, &lostStream, nullptr));
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
        Require(scePngDecDelete(unrecoveredHandle) == 0);
    }

    {
        PagedWorkMemory work(static_cast<std::size_t>(replacementSize) + 16384);
        std::uint8_t* const ctxAddr = work.Data() + work.PageSize() - 16;
        void* const handleSlot = handlePage.Data();
        Require(scePngDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* partialHandle = nullptr;
        std::memcpy(&partialHandle, handleSlot, sizeof(partialHandle));
        std::vector<std::uint8_t> expectedContext(24);
        std::memcpy(expectedContext.data(), ctxAddr, expectedContext.size());

        StreamFeed partialFeed{rgbPng.data(), rgbPng.size()};
        PngDecInputControlParam partialStream{};
        partialStream.input = FeedStream;
        partialStream.input_argument = &partialFeed;
        partialStream.operation = 0x10;
        Require(scePngDecDecodeWithInputControl(partialHandle, &partialStream, &info) == 0);

        gRollbackHook = RollbackHookState{nullptr, &work, reinterpret_cast<std::uintptr_t>(ctxAddr), 1, false, true, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(scePngDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        const std::size_t writeAttempts = gRollbackHook.workWriteCount;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        work.ProtectPage(1, false);
        Require(writeAttempts == 2);
        Require(std::memcmp(ctxAddr, expectedContext.data(), expectedContext.size()) == 0);

        std::vector<std::uint8_t> partialImage(3 * 2 * 4, 0xCC);
        partialStream.operation = 0x20;
        partialStream.image_mem_addr = partialImage.data();
        partialStream.image_mem_size = static_cast<std::uint32_t>(partialImage.size());
        partialStream.pixel_format = 0;
        partialStream.alpha_value = 0x77;
        partialStream.image_pitch = 3 * 4;
        Require(scePngDecDecodeWithInputControl(partialHandle, &partialStream, nullptr) == (3 << 16 | 2));
        Require(partialImage == streamImage);
        Require(scePngDecDelete(partialHandle) == 0);
    }
}

static const std::uint8_t PALETTE_TRNS[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x02, 0x03, 0x00, 0x00, 0x00, 0x0F, 0xD8, 0xE5,
    0xB7, 0x00, 0x00, 0x00, 0x0C, 0x50, 0x4C, 0x54, 0x45, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0xFF, 0x00, 0xD6, 0x02, 0x8F, 0x7B, 0x00, 0x00, 0x00, 0x04, 0x74, 0x52, 0x4E,
    0x53, 0xFF, 0x00, 0xFF, 0x80, 0x13, 0x0A, 0x1E, 0x39, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41,
    0x54, 0x78, 0x9C, 0x63, 0x10, 0x60, 0xD8, 0x00, 0x00, 0x00, 0xE4, 0x00, 0xC1, 0x27, 0xA8, 0xE8,
    0x57, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t PALETTE_OPAQUE[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x03, 0x00, 0x00, 0x00, 0x45, 0x68, 0xFD,
    0x16, 0x00, 0x00, 0x00, 0x0C, 0x50, 0x4C, 0x54, 0x45, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0xFF, 0x00, 0xD6, 0x02, 0x8F, 0x7B, 0x00, 0x00, 0x00, 0x0E, 0x49, 0x44, 0x41,
    0x54, 0x78, 0xDA, 0x63, 0x60, 0x60, 0x64, 0x60, 0x62, 0x06, 0x00, 0x00, 0x11, 0x00, 0x07, 0x83,
    0xCA, 0x64, 0x64, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t PALETTE_1BIT_ADAM7[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x01, 0x03, 0x00, 0x00, 0x01, 0x3F, 0x7F, 0xAF,
    0xF1, 0x00, 0x00, 0x00, 0x06, 0x50, 0x4C, 0x54, 0x45, 0x10, 0x20, 0x30, 0xC0, 0xB0, 0xA0, 0x34,
    0xE7, 0xF7, 0xE1, 0x00, 0x00, 0x00, 0x0E, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0x68, 0x60,
    0x60, 0x60, 0x70, 0x00, 0x00, 0x02, 0xC6, 0x00, 0xC1, 0x12, 0x35, 0x36, 0x6C, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t GRAY16[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x00, 0x00, 0x81, 0xD9, 0xFC,
    0x15, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x10, 0x32, 0x59, 0x7D,
    0x16, 0x00, 0x03, 0x0C, 0x01, 0xBF, 0x6E, 0xB9, 0xC6, 0x5D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
    0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t GRAY16_TRNS[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x00, 0x00, 0x07, 0x4D, 0x8E,
    0xBB, 0x00, 0x00, 0x00, 0x02, 0x74, 0x52, 0x4E, 0x53, 0x12, 0x34, 0x2F, 0xD3, 0x49, 0x5E, 0x00,
    0x00, 0x00, 0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x10, 0x32, 0x11, 0x5A, 0xCD, 0xB0,
    0xFA, 0x2C, 0x03, 0x03, 0x00, 0x0B, 0xDF, 0x02, 0x7C, 0x4E, 0x3C, 0x25, 0x55, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t RGB16_TRNS[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x10, 0x02, 0x00, 0x00, 0x00, 0xAD, 0x44, 0x46,
    0x30, 0x00, 0x00, 0x00, 0x06, 0x74, 0x52, 0x4E, 0x53, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0x89,
    0xE4, 0x4E, 0xE6, 0x00, 0x00, 0x00, 0x23, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x10, 0x32,
    0x09, 0xAB, 0x98, 0xB5, 0x47, 0xE8, 0x7F, 0xD8, 0xFF, 0x59, 0xFF, 0x19, 0xFE, 0x33, 0x30, 0x30,
    0x36, 0x30, 0x32, 0x30, 0x34, 0x30, 0xFC, 0xFF, 0x0F, 0x00, 0x88, 0xFB, 0x0A, 0x69, 0xC3, 0x3F,
    0x47, 0x19, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t GRAY_ALPHA16[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x10, 0x04, 0x00, 0x00, 0x00, 0x88, 0x2F, 0x19,
    0xEC, 0x00, 0x00, 0x00, 0x19, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x10, 0x32, 0xB9, 0xF7,
    0x61, 0xF5, 0x59, 0x06, 0x20, 0xF8, 0xF7, 0xFF, 0xFF, 0x7F, 0xC6, 0x86, 0x46, 0x00, 0x48, 0x58,
    0x08, 0x8A, 0x8F, 0xC8, 0x5C, 0x92, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42,
    0x60, 0x82,
};

static const std::uint8_t RGBA16[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x10, 0x06, 0x00, 0x00, 0x00, 0x22, 0x26, 0xD1,
    0x67, 0x00, 0x00, 0x00, 0x2D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x01, 0x22, 0x00, 0xDD, 0xFF,
    0x00, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0x0D, 0xEF, 0xAB, 0xCD, 0x20, 0x01, 0xEE, 0xFE, 0xFF,
    0xFF, 0x00, 0x00, 0x01, 0x80, 0x40, 0xFF, 0xAB, 0x00, 0x00, 0xFF, 0xFF, 0x01, 0x02, 0x7F, 0xFE,
    0x80, 0xFF, 0x07, 0xD0, 0x10, 0x52, 0x90, 0xA2, 0xAC, 0x25, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
    0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static std::vector<std::uint8_t> RgbPng() {
    std::vector<std::uint8_t> rgb(3 * 2 * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i) rgb[i] = static_cast<std::uint8_t>(10 + i * 13);
    return Decoder::Png::Encode(rgb, 3, 2, 3);
}

static std::vector<std::uint8_t> RgbPngWidth(std::uint32_t width) {
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i) rgb[i] = static_cast<std::uint8_t>(i * 17 + 3);
    return Decoder::Png::Encode(rgb, width, 1, 3);
}

static PngDecDecodeParam DecodeParam(const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& image) {
    PngDecDecodeParam param{};
    param.png_mem_addr = png.data();
    param.image_mem_addr = image.data();
    param.png_mem_size = static_cast<std::uint32_t>(png.size());
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.pixel_format = 0;
    param.alpha_value = 0x77;
    param.image_pitch = 0;
    return param;
}

static void Check16BitImage(void* limitedHandle, void* enabledHandle, std::span<const std::uint8_t> png,
                            std::initializer_list<std::uint8_t> expected, std::uint16_t colorSpace,
                            std::uint32_t flags, std::uint32_t height = 2) {
    constexpr std::int32_t invalidSize = static_cast<std::int32_t>(0x80690002);
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x80690003);
    constexpr std::int32_t invalidWorkMemory = static_cast<std::int32_t>(0x80690005);
    const std::vector<std::uint8_t> input(png.begin(), png.end());
    const std::vector<std::uint8_t> expectedPixels(expected);
    Require(expectedPixels.size() == 2 * height * 4);
    for (const std::uint16_t format : {0, 1}) {
        for (const std::uint32_t padding : {0, 8}) {
            const std::uint32_t pitch = 8 + padding;
            const std::uint32_t size = pitch * height;
            std::vector<std::uint8_t> output(size + 16, 0xCC);
            PngDecDecodeParam decode = DecodeParam(input, output);
            decode.pixel_format = format;
            decode.image_pitch = padding == 0 ? 0 : pitch;
            decode.image_mem_size = size;
            PngDecImageInfo info{};
            Require(scePngDecDecode(limitedHandle, &decode, &info) == invalidWorkMemory);
            Require(info.image_width == 2 && info.image_height == height && info.bit_depth == 16);
            Require(info.color_space == colorSpace && info.image_flag == flags);
            Require(std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
            Require(scePngDecDecode(enabledHandle, &decode, format == 0 ? &info : nullptr) == static_cast<std::int32_t>(2 << 16 | height));
            Require(info.image_width == 2 && info.image_height == height && info.bit_depth == 16);
            Require(info.color_space == colorSpace && info.image_flag == flags);
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < 2; ++x) {
                    for (std::uint32_t channel = 0; channel < 4; ++channel) {
                        const std::uint32_t inputChannel = format == 1 && channel < 3 ? 2 - channel : channel;
                        Require(output[y * pitch + x * 4 + channel] == expectedPixels[y * 8 + x * 4 + inputChannel]);
                    }
                }
                for (std::uint32_t offset = 8; offset < pitch; ++offset) Require(output[y * pitch + offset] == 0xCC);
            }
            Require(std::all_of(output.begin() + size, output.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
            std::fill(output.begin(), output.end(), 0xCC);
            decode.image_mem_size = size - 1;
            for (void* handle : {limitedHandle, enabledHandle}) {
                Require(scePngDecDecode(handle, &decode, &info) == (padding == 0 ? invalidSize : invalidParam));
                Require(std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
                const auto validPitch = decode.image_pitch;
                decode.image_pitch = 7;
                Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
                Require(std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
                decode.image_pitch = validPitch;
            }
        }
    }
}

static void CheckDimensionReporting(std::uint32_t width, std::uint32_t height) {
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80690001);
    constexpr std::int32_t invalidSize = static_cast<std::int32_t>(0x80690002);
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x80690003);
    constexpr std::int32_t decodeError = static_cast<std::int32_t>(0x80690012);
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i) rgb[i] = static_cast<std::uint8_t>(i * 13 + 7);
    const auto png = Decoder::Png::Encode(rgb, width, height, 3);
    const PngDecCreateParam create{sizeof(PngDecCreateParam), 0, width};
    const auto memorySize = scePngDecQueryMemorySize(&create);
    Require(memorySize > 0);
    std::vector<std::uint8_t> memory(memorySize);
    void* handle = nullptr;
    Require(scePngDecCreate(&create, memory.data(), memorySize, &handle) == 0);
    const bool packed = width <= 32767 && height <= 32767;
    const auto result = packed ? static_cast<std::int32_t>(width << 16 | height) : 0;
    for (const std::uint16_t format : {0, 1}) {
        for (const std::uint32_t padding : {0, 8}) {
            const std::uint32_t pitch = width * 4 + padding;
            const std::uint32_t size = pitch * height;
            std::vector<std::uint8_t> image(size + 16, 0xCC);
            auto decode = DecodeParam(png, image);
            decode.pixel_format = format;
            decode.image_pitch = padding == 0 ? 0 : pitch;
            decode.image_mem_size = size;
            Require(scePngDecDecode(handle, &decode, nullptr) == (packed ? result : invalidAddr));
            if (!packed) Require(std::all_of(image.begin(), image.end(), [](auto byte) { return byte == 0xCC; }));
            PngDecImageInfo info{};
            Require(scePngDecDecode(handle, &decode, &info) == result);
            Require(info.image_width == width && info.image_height == height && info.color_space == 3 && info.bit_depth == 8 && info.image_flag == 0);
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < width; ++x) {
                    for (std::uint32_t channel = 0; channel < 3; ++channel) {
                        const auto inputChannel = format == 0 ? channel : 2 - channel;
                        Require(image[y * pitch + x * 4 + channel] == rgb[(static_cast<std::size_t>(y) * width + x) * 3 + inputChannel]);
                    }
                    Require(image[y * pitch + x * 4 + 3] == 0x77);
                }
                for (std::uint32_t offset = width * 4; offset < pitch; ++offset) Require(image[y * pitch + offset] == 0xCC);
            }
            Require(std::all_of(image.begin() + size, image.end(), [](auto byte) { return byte == 0xCC; }));
            if (packed) continue;
            std::fill(image.begin(), image.end(), 0xCC);
            decode.image_mem_size = 1;
            Require(scePngDecDecode(handle, &decode, nullptr) == invalidAddr);
            Require(scePngDecDecode(handle, &decode, &info) == (padding == 0 ? invalidSize : invalidParam));
            decode.image_mem_size = size;
            decode.image_pitch = 1;
            Require(scePngDecDecode(handle, &decode, nullptr) == invalidAddr);
            Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
            decode.image_mem_size = 0;
            Require(scePngDecDecode(handle, &decode, nullptr) == invalidSize);
            decode.image_mem_size = size;
            decode.pixel_format = 2;
            Require(scePngDecDecode(handle, &decode, nullptr) == invalidParam);
            decode.pixel_format = format;
            decode.png_mem_size = 8;
            Require(scePngDecDecode(handle, &decode, nullptr) == decodeError);
            Require(std::all_of(image.begin(), image.end(), [](auto byte) { return byte == 0xCC; }));
        }
    }
    Require(scePngDecDelete(handle) == 0);
}

struct PngChunk {
    const char* type;
    std::vector<std::uint8_t> data;
    bool badCrc = false;
};

static std::uint32_t ChunkCrc(const char* type, std::span<const std::uint8_t> data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    const auto update = [&crc](std::uint8_t byte) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0u);
    };
    for (int i = 0; i < 4; ++i) update(static_cast<std::uint8_t>(type[i]));
    for (const std::uint8_t byte : data) update(byte);
    return ~crc;
}

static std::vector<PngChunk> SplitChunks(std::span<const std::uint8_t> png) {
    static const char* const NAMES[] = {"IHDR", "PLTE", "tRNS", "IDAT", "IEND"};
    std::vector<PngChunk> chunks;
    for (std::size_t offset = 8; offset + 12 <= png.size();) {
        const std::uint32_t length = static_cast<std::uint32_t>(png[offset]) << 24 | png[offset + 1] << 16 | png[offset + 2] << 8 | png[offset + 3];
        const char* type = *std::find_if(std::begin(NAMES), std::end(NAMES), [&](const char* name) { return std::memcmp(name, &png[offset + 4], 4) == 0; });
        chunks.push_back({type, std::vector<std::uint8_t>(png.begin() + offset + 8, png.begin() + offset + 8 + length)});
        offset += 12 + length;
    }
    return chunks;
}

static std::vector<std::uint8_t> JoinChunks(const std::vector<PngChunk>& chunks) {
    std::vector<std::uint8_t> png = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    const auto append32 = [&png](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) png.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    for (const PngChunk& chunk : chunks) {
        append32(static_cast<std::uint32_t>(chunk.data.size()));
        png.insert(png.end(), chunk.type, chunk.type + 4);
        png.insert(png.end(), chunk.data.begin(), chunk.data.end());
        append32(ChunkCrc(chunk.type, chunk.data) ^ (chunk.badCrc ? 1u : 0u));
    }
    return png;
}

static std::vector<PngChunk> WithChunk(std::vector<PngChunk> chunks, std::size_t index, PngChunk chunk) {
    chunks.insert(chunks.begin() + static_cast<std::ptrdiff_t>(index), std::move(chunk));
    return chunks;
}

static std::int32_t DecodeWith(void* handle, const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& image, PngDecImageInfo& info) {
    std::fill(image.begin(), image.end(), 0xCC);
    std::memset(&info, 0xA5, sizeof(info));
    PngDecDecodeParam decode = DecodeParam(png, image);
    return scePngDecDecode(handle, &decode, &info);
}

static std::int32_t ParseWith(const std::vector<std::uint8_t>& png, PngDecImageInfo& info) {
    std::memset(&info, 0xA5, sizeof(info));
    const PngDecParseParam parse{png.data(), static_cast<std::uint32_t>(png.size()), 0};
    return scePngDecParseHeader(&parse, &info);
}

static void CheckShortIdat(void* handle) {
    constexpr auto decodeError = static_cast<std::int32_t>(0x80690012);
    constexpr std::uint32_t width = 2;
    constexpr std::uint32_t height = 3;
    constexpr std::uint32_t pitch = 12;
    const std::vector<std::uint8_t> rgb = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18};
    const auto png = Decoder::Png::Encode(rgb, width, height, 3, {0, Decoder::Png::FILTER_NONE});
    const auto chunks = SplitChunks(png);
    Require(chunks.size() == 3 && std::strcmp(chunks[1].type, "IDAT") == 0);
    constexpr std::size_t idatStart = 8 + 12 + 13 + 8;
    constexpr std::size_t storedBlockHeader = 2 + 5;
    constexpr std::size_t filteredRowSize = 1 + width * 3;

    for (const auto format : {0, 1}) {
        for (const auto rows : {0, 1, 2}) {
            const std::size_t remaining = storedBlockHeader + rows * filteredRowSize + filteredRowSize - 1;
            const std::vector<std::uint8_t> cut(png.begin(), png.begin() + idatStart + remaining);
            auto shortChunks = chunks;
            shortChunks[1].data.resize(remaining);
            for (const auto& input : {cut, JoinChunks(shortChunks)}) {
                std::vector<std::uint8_t> output(pitch * height, 0xCC);
                auto expected = output;
                for (int y = 0; y < rows; ++y) {
                    for (std::size_t x = 0; x < width; ++x) {
                        const auto source = (y * width + x) * 3;
                        const auto destination = y * pitch + x * 4;
                        expected[destination] = rgb[source + (format == 0 ? 0 : 2)];
                        expected[destination + 1] = rgb[source + 1];
                        expected[destination + 2] = rgb[source + (format == 0 ? 2 : 0)];
                        expected[destination + 3] = 0x77;
                    }
                }
                auto decode = DecodeParam(input, output);
                decode.pixel_format = format;
                decode.image_pitch = pitch;
                PngDecImageInfo info{};
                Require(scePngDecDecode(handle, &decode, &info) == decodeError);
                Require(info.image_width == width && info.image_height == height);
                Require(output == expected);
            }
        }
    }
}

static void CheckIdatChecksum(void* handle) {
    constexpr auto decodeError = static_cast<std::int32_t>(0x80690012);
    constexpr std::size_t width = 4;
    constexpr std::size_t height = 4;
    constexpr std::size_t rowSize = width * 4;
    std::vector<std::uint8_t> pixels(rowSize * height);
    for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<std::uint8_t>(i + 1);
    auto chunks = SplitChunks(Decoder::Png::Encode(pixels, width, height, 4, {0, Decoder::Png::FILTER_NONE}));
    Require(chunks.size() == 3 && std::strcmp(chunks[1].type, "IDAT") == 0);
    auto& compressed = chunks[1].data;
    Require(compressed.size() >= 4);
    std::vector<std::uint8_t> image(pixels.size() + rowSize);
    PngDecImageInfo info{};
    compressed.push_back(0);
    Require(DecodeWith(handle, JoinChunks(chunks), image, info) == (width << 16 | height));
    Require(std::equal(pixels.begin(), pixels.end(), image.begin()));
    compressed.pop_back();

    for (auto byte = compressed.end() - 4; byte != compressed.end(); ++byte) *byte ^= 0x55;
    std::fill(pixels.end() - rowSize, pixels.end(), 0xCC);
    pixels.resize(image.size(), 0xCC);
    for (std::size_t trailer = 0; trailer <= 4; ++trailer) {
        auto input = chunks;
        if (trailer != 0) {
            const auto split = compressed.end() - trailer;
            input[1].data.resize(compressed.size() - trailer);
            input.insert(input.begin() + 2, PngChunk{"IDAT", {split, compressed.end()}});
        }
        Require(DecodeWith(handle, JoinChunks(input), image, info) == decodeError);
        Require(info.image_width == width && info.image_height == height);
        Require(image == pixels);
    }
}

static void CheckChunkRules(void* handle, const std::vector<std::uint8_t>& rgbPng) {
    constexpr std::int32_t invalidData = static_cast<std::int32_t>(0x80690010);
    constexpr std::int32_t decodeError = static_cast<std::int32_t>(0x80690012);
    constexpr std::int32_t rgbResult = 3 << 16 | 2;
    const auto untouched = [](const std::vector<std::uint8_t>& image) {
        return std::all_of(image.begin(), image.end(), [](std::uint8_t byte) { return byte == 0xCC; });
    };
    const std::vector<PngChunk> rgb = SplitChunks(rgbPng);
    Require(rgb.size() == 3 && std::strcmp(rgb[1].type, "IDAT") == 0);
    std::vector<std::uint8_t> reference(3 * 2 * 4);
    std::vector<std::uint8_t> image(3 * 2 * 4);
    PngDecImageInfo info{};
    Require(DecodeWith(handle, rgbPng, reference, info) == rgbResult);
    const PngChunk text{"tEXt", {'k', 0, 'v'}};
    const PngChunk unknownCritical{"ABCD", {1}};
    const PngChunk invalidName{"aB1d", {1}};
    const PngChunk validPalette{"PLTE", {255, 0, 0}};
    const PngChunk invalidPalette{"PLTE", {255, 0, 0, 1}};
    const std::vector<PngChunk> grayscale = SplitChunks(std::span<const std::uint8_t>(GRAY16, sizeof(GRAY16)));
    const std::vector<PngChunk> grayscaleAlpha = SplitChunks(std::span<const std::uint8_t>(GRAY_ALPHA16, sizeof(GRAY_ALPHA16)));

    auto badHeaderCrc = rgb;
    badHeaderCrc[0].badCrc = true;
    auto duplicateHeaderBadCrc = WithChunk(rgb, 1, rgb[0]);
    duplicateHeaderBadCrc[1].badCrc = true;
    const std::vector<std::pair<std::vector<std::uint8_t>, std::int32_t>> headerErrors = {
        {JoinChunks(badHeaderCrc), decodeError},
        {JoinChunks(WithChunk(rgb, 1, unknownCritical)), decodeError},
        {JoinChunks(WithChunk(rgb, 1, invalidName)), decodeError},
        {JoinChunks(WithChunk(rgb, 0, unknownCritical)), decodeError},
        {JoinChunks(WithChunk(rgb, 1, rgb[0])), invalidData},
        {JoinChunks(duplicateHeaderBadCrc), invalidData},
        {JoinChunks(WithChunk(WithChunk(rgb, 1, {"PLTE", std::vector<std::uint8_t>(10)}), 2, {"PLTE", std::vector<std::uint8_t>(12)})), invalidData},
        {JoinChunks(WithChunk(rgb, 1, {"PLTE", {}})), invalidData},
        {JoinChunks(WithChunk(rgb, 1, invalidPalette)), invalidData},
        {JoinChunks(WithChunk(rgb, 1, {"PLTE", std::vector<std::uint8_t>(769)})), invalidData},
        {JoinChunks(WithChunk(WithChunk(rgb, 1, validPalette), 2, validPalette)), invalidData},
        {JoinChunks(WithChunk(grayscale, 1, validPalette)), invalidData},
        {JoinChunks(WithChunk(grayscaleAlpha, 1, validPalette)), invalidData},
        {JoinChunks({rgb[0], rgb[2]}), decodeError},
        {JoinChunks(WithChunk(rgb, 0, {"tRNS", {0, 1, 0, 2, 0, 3}})), invalidData},
        {JoinChunks(WithChunk(rgb, 0, rgb[1])), invalidData},
        {JoinChunks(WithChunk(rgb, 0, rgb[2])), decodeError},
        {std::vector<std::uint8_t>(rgbPng.begin(), rgbPng.begin() + 8), decodeError},
        {std::vector<std::uint8_t>(rgbPng.begin(), rgbPng.begin() + 20), decodeError},
        {std::vector<std::uint8_t>(rgbPng.begin(), rgbPng.begin() + 33), decodeError},
        {std::vector<std::uint8_t>(rgbPng.begin(), rgbPng.begin() + 40), decodeError},
    };
    for (const auto& [png, result] : headerErrors) {
        Require(ParseWith(png, info) == result);
        Require(DecodeWith(handle, png, image, info) == result);
        Require(untouched(image));
    }

    auto ignoredTextCrc = WithChunk(rgb, 1, text);
    ignoredTextCrc[1].badCrc = true;
    auto trailingData = rgbPng;
    trailingData.insert(trailingData.end(), {0, 0, 0, 1, 'A', 'B'});
    const std::vector<std::vector<std::uint8_t>> accepted = {
        JoinChunks(ignoredTextCrc),
        JoinChunks(WithChunk(rgb, 0, text)),
        JoinChunks(WithChunk(rgb, 1, validPalette)),
        JoinChunks(WithChunk(rgb, 1, {"PLTE", std::vector<std::uint8_t>(768, 0x80)})),
        JoinChunks({rgb[0], rgb[1], {"IEND", {1}}}),
        trailingData,
    };
    for (const auto& png : accepted) {
        Require(ParseWith(png, info) == 0 && info.image_width == 3 && info.image_flag == 0);
        Require(DecodeWith(handle, png, image, info) == rgbResult && image == reference);
    }

    auto badEndCrc = rgb;
    badEndCrc[2].badCrc = true;
    auto badEndTextCrc = WithChunk(rgb, 2, text);
    badEndTextCrc[2].badCrc = true;
    const std::vector<std::pair<std::vector<std::uint8_t>, std::int32_t>> imageErrors = {
        {JoinChunks(badEndCrc), decodeError},
        {JoinChunks({rgb[0], rgb[1]}), decodeError},
        {JoinChunks(WithChunk(rgb, 2, rgb[0])), invalidData},
        {JoinChunks(WithChunk(rgb, 2, validPalette)), invalidData},
        {JoinChunks(WithChunk(rgb, 2, unknownCritical)), decodeError},
        {JoinChunks(WithChunk(rgb, 2, invalidName)), decodeError},
        {JoinChunks({rgb[0], rgb[1], text}), decodeError},
        {JoinChunks(badEndTextCrc), rgbResult},
    };
    for (const auto& [png, result] : imageErrors) {
        Require(ParseWith(png, info) == 0);
        Require(DecodeWith(handle, png, image, info) == result && image == reference);
    }
    Require(DecodeWith(handle, JoinChunks(WithChunk(WithChunk(rgb, 2, text), 3, rgb[1])), image, info) == decodeError && image == reference);

    const std::vector<PngChunk> rgba = SplitChunks(std::span<const std::uint8_t>(RGBA16, sizeof(RGBA16)));
    Require(ParseWith(JoinChunks(WithChunk(rgba, 1, validPalette)), info) == 0 && info.color_space == 19);

    const std::vector<PngChunk> palette = SplitChunks(std::span<const std::uint8_t>(PALETTE_TRNS, sizeof(PALETTE_TRNS)));
    Require(palette.size() == 5 && std::strcmp(palette[1].type, "PLTE") == 0 && std::strcmp(palette[2].type, "tRNS") == 0);
    const std::vector<std::uint8_t> transparent = {255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128};
    const std::vector<std::uint8_t> opaque = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255};
    const std::vector<std::uint8_t> shortPalette = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
    std::vector<std::uint8_t> paletteImage(2 * 2 * 4);
    auto shortPlte = palette;
    shortPlte[1].data.resize(10);
    auto shortPlteBadCrc = shortPlte;
    shortPlteBadCrc[1].badCrc = true;
    auto longPlte = palette;
    longPlte[1].data.resize(257 * 3);
    auto noEntries = palette;
    noEntries[1].data.clear();
    const std::vector<std::vector<std::uint8_t>> paletteErrors = {
        JoinChunks({palette[0], palette[2], palette[3], palette[4]}),
        JoinChunks(shortPlte),
        JoinChunks(shortPlteBadCrc),
        JoinChunks(longPlte),
        JoinChunks(noEntries),
        JoinChunks(WithChunk(palette, 2, palette[1])),
        JoinChunks({palette[0], palette[3], palette[1], palette[4]}),
    };
    for (const auto& png : paletteErrors) {
        Require(ParseWith(png, info) == invalidData);
        Require(DecodeWith(handle, png, paletteImage, info) == invalidData);
        Require(untouched(paletteImage));
    }

    auto twoEntries = palette;
    twoEntries[1].data.resize(6);
    auto badTransparencyCrc = palette;
    badTransparencyCrc[2].badCrc = true;
    auto longTransparency = palette;
    longTransparency[1].data.resize(768);
    longTransparency[2].data.resize(256);
    const std::vector<std::tuple<std::vector<std::uint8_t>, std::uint32_t, std::vector<std::uint8_t>>> paletteImages = {
        {JoinChunks({twoEntries[0], twoEntries[1], twoEntries[3], twoEntries[4]}), 0, shortPalette},
        {JoinChunks(twoEntries), 0, shortPalette},
        {JoinChunks(badTransparencyCrc), 0, opaque},
        {JoinChunks(WithChunk({palette[0], palette[1], palette[3], palette[4]}, 2, {"tRNS", {}})), 0, opaque},
        {JoinChunks({palette[0], palette[2], palette[1], palette[3], palette[4]}), 0, opaque},
        {JoinChunks(WithChunk(palette, 3, {"tRNS", {0, 0, 0, 0}})), 2, transparent},
        {JoinChunks(WithChunk(badTransparencyCrc, 3, palette[2])), 2, transparent},
        {JoinChunks(longTransparency), 2, transparent},
    };
    for (const auto& [png, flag, expected] : paletteImages) {
        Require(ParseWith(png, info) == 0 && info.image_flag == flag);
        Require(DecodeWith(handle, png, paletteImage, info) == (2 << 16 | 2));
        Require(info.image_flag == flag && paletteImage == expected);
    }
}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80690001);
    constexpr std::int32_t invalidSize = static_cast<std::int32_t>(0x80690002);
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x80690003);
    constexpr std::int32_t invalidHandle = static_cast<std::int32_t>(0x80690004);
    constexpr std::int32_t invalidWorkMemory = static_cast<std::int32_t>(0x80690005);
    constexpr std::int32_t invalidData = static_cast<std::int32_t>(0x80690010);
    constexpr std::int32_t decodeError = static_cast<std::int32_t>(0x80690012);

    const PngDecCreateParam param{sizeof(PngDecCreateParam), 0, 1920};
    errno = 71;
    const std::int32_t memorySize = scePngDecQueryMemorySize(&param);
    Require(memorySize == 69264);
    Require(errno == 71);
    Require(scePngDecQueryMemorySize(nullptr) == invalidAddr);
    errno = 71;
    Require(scePngDecQueryMemorySize(reinterpret_cast<const PngDecCreateParam*>(0x10)) == invalidAddr);
    Require(errno == 71);
    const PngDecCreateParam badSize{sizeof(PngDecCreateParam) - 1, 0, 1920};
    Require(scePngDecQueryMemorySize(&badSize) == invalidSize);
    const PngDecCreateParam badAttribute{sizeof(PngDecCreateParam), 2, 1920};
    Require(scePngDecQueryMemorySize(&badAttribute) == invalidParam);
    const PngDecCreateParam zeroWidth{sizeof(PngDecCreateParam), 0, 0};
    Require(scePngDecQueryMemorySize(&zeroWidth) == invalidParam);
    const PngDecCreateParam hugeWidth{sizeof(PngDecCreateParam), 0, 1000002};
    Require(scePngDecQueryMemorySize(&hugeWidth) == invalidParam);
    const PngDecCreateParam overWidth{sizeof(PngDecCreateParam), 1, 1000001};
    Require(scePngDecQueryMemorySize(&overWidth) == invalidParam);
    const PngDecCreateParam maxWidth{sizeof(PngDecCreateParam), 1, 1000000};
    Require(scePngDecQueryMemorySize(&maxWidth) == 16054416);

    std::vector<unsigned char> memory(static_cast<std::size_t>(memorySize) + 1);
    unsigned char* unaligned = memory.data() + 1;
    void* handle = nullptr;
    Require(scePngDecCreate(nullptr, unaligned, static_cast<std::uint32_t>(memorySize), &handle) == invalidAddr);
    Require(scePngDecCreate(&badSize, unaligned, static_cast<std::uint32_t>(memorySize), &handle) == invalidSize);
    Require(scePngDecCreate(&overWidth, unaligned, static_cast<std::uint32_t>(memorySize), &handle) == invalidParam);
    Require(scePngDecCreate(&param, nullptr, static_cast<std::uint32_t>(memorySize), &handle) == invalidAddr);
    Require(scePngDecCreate(&param, nullptr, 0, &handle) == invalidAddr);
    Require(scePngDecCreate(&param, unaligned, static_cast<std::uint32_t>(memorySize), nullptr) == invalidAddr);
    std::vector<unsigned char> untouchedMemory(memory.size(), 0xCC);
    Require(scePngDecCreate(&param, untouchedMemory.data(), static_cast<std::uint32_t>(memorySize), nullptr) == invalidAddr);
    Require(std::all_of(untouchedMemory.begin(), untouchedMemory.end(), [](unsigned char byte) { return byte == 0xCC; }));
    Require(scePngDecCreate(reinterpret_cast<const PngDecCreateParam*>(0x10), unaligned, static_cast<std::uint32_t>(memorySize), &handle) == invalidAddr);
    Require(scePngDecCreate(&param, unaligned, static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(0x10)) == invalidAddr);
    Require(scePngDecCreate(&param, reinterpret_cast<void*>(0x10), static_cast<std::uint32_t>(memorySize), &handle) == invalidAddr);
    Require(scePngDecCreate(&param, unaligned, static_cast<std::uint32_t>(memorySize) - 1, &handle) == invalidSize);
    Require(handle == nullptr);
    errno = 71;
    Require(scePngDecCreate(&param, unaligned, static_cast<std::uint32_t>(memorySize), &handle) == 0);
    Require(errno == 71);
    Require(reinterpret_cast<std::uintptr_t>(handle) % 16 == 0);
    Require(static_cast<unsigned char*>(handle) >= unaligned && static_cast<unsigned char*>(handle) < unaligned + 16);

    const std::vector<std::uint8_t> rgbPng = RgbPng();
    PngDecImageInfo info{};
    const PngDecParseParam parse{rgbPng.data(), static_cast<std::uint32_t>(rgbPng.size()), 0};
    errno = 71;
    Require(scePngDecParseHeader(&parse, &info) == 0);
    Require(errno == 71);
    Require(info.image_width == 3 && info.image_height == 2 && info.color_space == 3 && info.bit_depth == 8 && info.image_flag == 0);
    const PngDecParseParam parsePalette{PALETTE_TRNS, sizeof(PALETTE_TRNS), 0};
    Require(scePngDecParseHeader(&parsePalette, &info) == 0);
    Require(info.color_space == 4 && info.bit_depth == 2 && info.image_flag == 2);
    for (const std::uint32_t size : {69u, 71u, 73u, 80u}) {
        const PngDecParseParam truncatedPalette{PALETTE_TRNS, size, 0};
        Require(scePngDecParseHeader(&truncatedPalette, &info) == decodeError);
    }
    const PngDecParseParam imageDataHeader{PALETTE_TRNS, 81, 0};
    Require(scePngDecParseHeader(&imageDataHeader, &info) == 0 && info.image_flag == 2);
    Require(scePngDecParseHeader(nullptr, &info) == invalidAddr);
    Require(scePngDecParseHeader(&parse, nullptr) == invalidAddr);
    Require(scePngDecParseHeader(reinterpret_cast<const PngDecParseParam*>(0x10), &info) == invalidAddr);
    Require(scePngDecParseHeader(&parse, reinterpret_cast<PngDecImageInfo*>(0x10)) == invalidAddr);
    PngDecParseParam parseBadPng = parse;
    parseBadPng.png_mem_addr = reinterpret_cast<const void*>(0x10);
    Require(scePngDecParseHeader(&parseBadPng, &info) == invalidAddr);
    PngDecParseParam parseHugeUnmapped = parse;
    parseHugeUnmapped.png_mem_addr = reinterpret_cast<const void*>(0x10);
    parseHugeUnmapped.png_mem_size = 0xFFFF0000u;
    errno = 71;
    Require(CallWithoutHugeAllocation([&] { return scePngDecParseHeader(&parseHugeUnmapped, &info); }) == invalidAddr);
    Require(errno == 71);
    const PngDecParseParam parseNull{nullptr, 16, 0};
    Require(scePngDecParseHeader(&parseNull, &info) == invalidAddr);
    const PngDecParseParam parseEmpty{rgbPng.data(), 0, 0};
    Require(scePngDecParseHeader(&parseEmpty, &info) == invalidSize);
    const std::uint8_t garbage[40] = {1, 2, 3};
    const PngDecParseParam parseGarbage{garbage, sizeof(garbage), 0};
    Require(scePngDecParseHeader(&parseGarbage, &info) == invalidData);
    Require(scePngDecParseHeader(&parseGarbage, nullptr) == invalidAddr);
    const PngDecParseParam parseNullEmpty{nullptr, 0, 0};
    Require(scePngDecParseHeader(&parseNullEmpty, &info) == invalidAddr);
    const PngDecParseParam parseReserved{rgbPng.data(), static_cast<std::uint32_t>(rgbPng.size()), 1};
    info = {};
    Require(scePngDecParseHeader(&parseReserved, &info) == invalidParam);
    Require(info.image_width == 0 && info.image_height == 0);

    std::vector<std::uint8_t> image(3 * 2 * 4);
    PngDecDecodeParam decode = DecodeParam(rgbPng, image);
    info = {};
    Require(scePngDecDecode(reinterpret_cast<void*>(0x20), &decode, &info) == invalidHandle);
    Require(scePngDecDecode(handle, reinterpret_cast<const PngDecDecodeParam*>(0x10), &info) == invalidAddr);
    Require(scePngDecDecode(handle, &decode, reinterpret_cast<PngDecImageInfo*>(0x10)) == invalidAddr);
    PngDecDecodeParam decodeBadPng = decode;
    decodeBadPng.png_mem_addr = reinterpret_cast<const void*>(0x10);
    Require(scePngDecDecode(handle, &decodeBadPng, &info) == invalidAddr);
    PngDecDecodeParam decodeHugeUnmapped = decode;
    decodeHugeUnmapped.png_mem_addr = reinterpret_cast<const void*>(0x10);
    decodeHugeUnmapped.png_mem_size = 0xFFFF0000u;
    errno = 71;
    Require(CallWithoutHugeAllocation([&] { return scePngDecDecode(handle, &decodeHugeUnmapped, &info); }) == invalidAddr);
    Require(errno == 71);
    PngDecDecodeParam decodeBadImage = decode;
    decodeBadImage.image_mem_addr = reinterpret_cast<void*>(0x10);
    Require(scePngDecDecode(handle, &decodeBadImage, &info) == invalidAddr);
    Require(scePngDecDecode(handle, &decode, &info) == (3 << 16 | 2));
    Require(info.image_width == 3 && info.image_height == 2 && info.color_space == 3);
    for (std::size_t pixel = 0; pixel < 6; ++pixel) {
        for (std::size_t c = 0; c < 3; ++c) Require(image[pixel * 4 + c] == static_cast<std::uint8_t>(10 + (pixel * 3 + c) * 13));
        Require(image[pixel * 4 + 3] == 0x77);
    }

    {
#ifdef _WIN32
        SYSTEM_INFO systemInfo{};
        GetSystemInfo(&systemInfo);
        const std::size_t trappedPageSize = systemInfo.dwPageSize;
        auto* trappedPage = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, trappedPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(trappedPage != nullptr);
#else
        const long trappedPageLong = sysconf(_SC_PAGESIZE);
        Require(trappedPageLong > 0);
        const std::size_t trappedPageSize = static_cast<std::size_t>(trappedPageLong);
        auto* trappedPage = static_cast<std::uint8_t*>(mmap(nullptr, trappedPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(trappedPage != MAP_FAILED);
#endif
        Require(rgbPng.size() <= trappedPageSize);
        std::memcpy(trappedPage, rgbPng.data(), rgbPng.size());
        gTrappedPngPage = trappedPage;
        gTrappedPngPageSize = trappedPageSize;
        gTrappedPngReadCalls = 0;
        ProtectTrappedPngPage(true);
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ResolveTrappedPngHook);
        const PngDecParseParam trappedParse{trappedPage, static_cast<std::uint32_t>(rgbPng.size()), 0};
        info = {};
        errno = 71;
        Require(scePngDecParseHeader(&trappedParse, &info) == 0);
        Require(errno == 71);
        Require(info.image_width == 3 && info.image_height == 2 && info.color_space == 3);
        Require(gTrappedPngReadCalls >= 1);
        ProtectTrappedPngPage(true);
        std::vector<std::uint8_t> trappedImage(3 * 2 * 4, 0xCC);
        PngDecDecodeParam trappedDecode = DecodeParam(rgbPng, trappedImage);
        trappedDecode.png_mem_addr = trappedPage;
        info = {};
        errno = 71;
        Require(scePngDecDecode(handle, &trappedDecode, &info) == (3 << 16 | 2));
        Require(errno == 71);
        Require(info.image_width == 3 && info.image_height == 2 && info.color_space == 3);
        Require(gTrappedPngReadCalls >= 2);
        for (std::size_t pixel = 0; pixel < 6; ++pixel) {
            for (std::size_t c = 0; c < 3; ++c) Require(trappedImage[pixel * 4 + c] == static_cast<std::uint8_t>(10 + (pixel * 3 + c) * 13));
            Require(trappedImage[pixel * 4 + 3] == 0x77);
        }
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
        gTrappedPngPage = nullptr;
        gTrappedPngPageSize = 0;
#ifdef _WIN32
        Require(VirtualFree(trappedPage, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(trappedPage, trappedPageSize) == 0);
#endif
    }

    const PngDecCreateParam narrowParam{sizeof(PngDecCreateParam), 0, 9};
    std::vector<unsigned char> narrowMemory(static_cast<std::size_t>(memorySize));
    void* narrowHandle = nullptr;
    Require(scePngDecCreate(&narrowParam, narrowMemory.data(), static_cast<std::uint32_t>(memorySize), &narrowHandle) == 0);
    const std::vector<std::uint8_t> alignedWidthPng = RgbPngWidth(16);
    std::vector<std::uint8_t> alignedWidthImage(16 * 4, 0xCC);
    PngDecDecodeParam narrowDecode = DecodeParam(alignedWidthPng, alignedWidthImage);
    Require(scePngDecDecode(narrowHandle, &narrowDecode, &info) == (16 << 16 | 1));
    Require(info.image_width == 16 && info.image_height == 1);

    const std::vector<std::uint8_t> oversizedWidthPng = RgbPngWidth(17);
    std::vector<std::uint8_t> oversizedWidthImage(17 * 4, 0xCC);
    narrowDecode = DecodeParam(oversizedWidthPng, oversizedWidthImage);
    info = {};
    Require(scePngDecDecode(narrowHandle, &narrowDecode, &info) == invalidWorkMemory);
    Require(info.image_width == 17 && info.image_height == 1);
    Require(std::all_of(oversizedWidthImage.begin(), oversizedWidthImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    Require(scePngDecDelete(narrowHandle) == 0);

    constexpr std::uint32_t pitch = 3 * 4 + 8;
    std::vector<std::uint8_t> padded(pitch * 2, 0xEE);
    decode = DecodeParam(rgbPng, padded);
    decode.pixel_format = 1;
    decode.image_pitch = pitch;
    Require(scePngDecDecode(handle, &decode, nullptr) == (3 << 16 | 2));
    for (std::size_t y = 0; y < 2; ++y) {
        for (std::size_t x = 0; x < 3; ++x) {
            const std::uint8_t* pixel = &padded[y * pitch + x * 4];
            const std::size_t source = (y * 3 + x) * 3;
            Require(pixel[0] == static_cast<std::uint8_t>(10 + (source + 2) * 13));
            Require(pixel[2] == static_cast<std::uint8_t>(10 + source * 13));
        }
    }
    for (std::size_t x = 3 * 4; x < pitch; ++x) Require(padded[x] == 0xEE);

    std::vector<std::uint8_t> invalidPitchImage(3 * 2 * 4 + 8, 0xCC);
    decode = DecodeParam(rgbPng, invalidPitchImage);
    decode.image_pitch = 3 * 4 + 2;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    Require(std::all_of(invalidPitchImage.begin(), invalidPitchImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

    decode = DecodeParam(rgbPng, invalidPitchImage);
    decode.image_pitch = pitch;
    decode.image_mem_size = pitch + 3 * 4;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    Require(std::all_of(invalidPitchImage.begin(), invalidPitchImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

    std::vector<std::uint8_t> fullPitchImage(pitch * 2, 0xCC);
    decode = DecodeParam(rgbPng, fullPitchImage);
    decode.image_pitch = pitch;
    Require(scePngDecDecode(handle, &decode, &info) == (3 << 16 | 2));

    std::vector<std::uint8_t> opaqueAlphaImage(3 * 2 * 4, 0xCC);
    decode = DecodeParam(rgbPng, opaqueAlphaImage);
    decode.alpha_value = 0xFF;
    Require(scePngDecDecode(handle, &decode, &info) == (3 << 16 | 2));
    for (std::size_t pixel = 0; pixel < 6; ++pixel) Require(opaqueAlphaImage[pixel * 4 + 3] == 0xFF);

    std::vector<std::uint8_t> exactPitchImage(3 * 2 * 4, 0xCC);
    decode = DecodeParam(rgbPng, exactPitchImage);
    decode.image_pitch = 3 * 4;
    Require(scePngDecDecode(handle, &decode, &info) == (3 << 16 | 2));
    for (std::size_t pixel = 0; pixel < 6; ++pixel) {
        for (std::size_t c = 0; c < 3; ++c) Require(exactPitchImage[pixel * 4 + c] == static_cast<std::uint8_t>(10 + (pixel * 3 + c) * 13));
        Require(exactPitchImage[pixel * 4 + 3] == 0x77);
    }

    const std::vector<std::uint8_t> palettePng(PALETTE_TRNS, PALETTE_TRNS + sizeof(PALETTE_TRNS));
    std::vector<std::uint8_t> paletteImage(2 * 2 * 4);
    decode = DecodeParam(palettePng, paletteImage);
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(paletteImage == std::vector<std::uint8_t>({255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128}));
    Require(info.image_flag == 2);

    const std::vector<std::uint8_t> opaquePalettePng(PALETTE_OPAQUE, PALETTE_OPAQUE + sizeof(PALETTE_OPAQUE));
    std::vector<std::uint8_t> opaquePaletteImage(2 * 2 * 4, 0xCC);
    decode = DecodeParam(opaquePalettePng, opaquePaletteImage);
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(opaquePaletteImage == std::vector<std::uint8_t>({255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255}));
    Require(info.color_space == 4 && info.image_flag == 0);
    decode.pixel_format = 1;
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(opaquePaletteImage == std::vector<std::uint8_t>({0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255, 0, 255, 255, 255}));

    const std::vector<std::uint8_t> lowDepthPalettePng(PALETTE_1BIT_ADAM7, PALETTE_1BIT_ADAM7 + sizeof(PALETTE_1BIT_ADAM7));
    decode = DecodeParam(lowDepthPalettePng, opaquePaletteImage);
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(opaquePaletteImage == std::vector<std::uint8_t>({192, 176, 160, 255, 16, 32, 48, 255, 16, 32, 48, 255, 192, 176, 160, 255}));
    Require(info.color_space == 4 && info.bit_depth == 1 && info.image_flag == 1);

    constexpr std::size_t paletteSize = 256 * 4;
    std::vector<std::uint8_t> indexedImage(paletteSize + 10, 0xCC);
    decode = DecodeParam(palettePng, indexedImage);
    decode.pixel_format = 132;
    decode.image_mem_size = paletteSize + 4;
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(info.color_space == 4 && info.bit_depth == 2 && info.image_flag == 2);
    Require(std::equal(paletteImage.begin(), paletteImage.end(), indexedImage.begin()));
    Require(std::all_of(indexedImage.begin() + paletteImage.size(), indexedImage.begin() + paletteSize,
                        [](std::uint8_t byte) { return byte == 0xCC; }));
    const std::uint8_t tightlyPacked[] = {0, 1, 2, 3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC};
    Require(std::equal(std::begin(tightlyPacked), std::end(tightlyPacked), indexedImage.begin() + paletteSize));
    --decode.image_mem_size;
    Require(scePngDecDecode(handle, &decode, &info) == invalidSize);

    std::fill(indexedImage.begin(), indexedImage.end(), 0xCC);
    decode = DecodeParam(lowDepthPalettePng, indexedImage);
    decode.pixel_format = 132;
    decode.image_pitch = 5;
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(info.color_space == 4 && info.bit_depth == 1 && info.image_flag == 1);
    const std::uint8_t indexedPalette[] = {16, 32, 48, 255, 192, 176, 160, 255};
    Require(std::equal(std::begin(indexedPalette), std::end(indexedPalette), indexedImage.begin()));
    const std::uint8_t paddedIndices[] = {1, 0, 0xCC, 0xCC, 0xCC, 0, 1, 0xCC, 0xCC, 0xCC};
    Require(std::equal(std::begin(paddedIndices), std::end(paddedIndices), indexedImage.begin() + paletteSize));
    --decode.image_mem_size;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    decode.image_pitch = 1;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);

    auto oversizedPalette = SplitChunks(lowDepthPalettePng);
    oversizedPalette[1].data.insert(oversizedPalette[1].data.end(), {1, 2, 3, 4, 5, 6});
    const auto oversizedPalettePng = JoinChunks(oversizedPalette);
    std::fill(indexedImage.begin(), indexedImage.end(), 0xA5);
    decode = DecodeParam(oversizedPalettePng, indexedImage);
    decode.pixel_format = 132;
    Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
    Require(std::equal(std::begin(indexedPalette), std::end(indexedPalette), indexedImage.begin()));
    Require(std::all_of(indexedImage.begin() + sizeof(indexedPalette), indexedImage.begin() + paletteSize,
                        [](std::uint8_t byte) { return byte == 0xA5; }));
    const std::uint8_t interlacedIndices[] = {1, 0, 0, 1};
    Require(std::equal(std::begin(interlacedIndices), std::end(interlacedIndices), indexedImage.begin() + paletteSize));

    auto shortPalette = SplitChunks(opaquePalettePng);
    shortPalette[1].data.resize(6);
    shortPalette[2].data = {0x78, 0x9C, 0x63, 0x60, 0xFC, 0xCF, 0x70, 0x82, 0x01, 0x00, 0x05, 0x97, 0x01, 0xC9};
    for (const auto& alpha : {std::vector<std::uint8_t>{0x31}, std::vector<std::uint8_t>{0x31, 0x32, 0x33}}) {
        const auto shortPalettePng = JoinChunks(WithChunk(shortPalette, 2, {"tRNS", alpha}));
        std::fill(indexedImage.begin(), indexedImage.end(), 0x5A);
        decode = DecodeParam(shortPalettePng, indexedImage);
        decode.pixel_format = 132;
        decode.alpha_value = 0x80;
        Require(scePngDecDecode(handle, &decode, &info) == (2 << 16 | 2));
        const bool hasTransparency = alpha.size() == 1;
        Require(info.image_flag == (hasTransparency ? 2u : 0u));
        Require(indexedImage[0] == 255 && indexedImage[1] == 0 && indexedImage[2] == 0);
        Require(indexedImage[3] == (hasTransparency ? 0x31 : 0xFF));
        Require(indexedImage[4] == 0 && indexedImage[5] == 255 && indexedImage[6] == 0 && indexedImage[7] == 255);
        Require(std::all_of(indexedImage.begin() + 8, indexedImage.begin() + paletteSize,
                            [](std::uint8_t byte) { return byte == 0x5A; }));
        const std::uint8_t unmodifiedIndices[] = {1, 255, 200, 0};
        Require(std::equal(std::begin(unmodifiedIndices), std::end(unmodifiedIndices), indexedImage.begin() + paletteSize));
    }

    decode = DecodeParam(rgbPng, indexedImage);
    decode.pixel_format = 132;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);

    const std::vector<std::uint8_t> gray16Png(GRAY16, GRAY16 + sizeof(GRAY16));
    std::vector<std::uint8_t> gray16Image(2 * 4, 0xCC);
    decode = DecodeParam(gray16Png, gray16Image);
    Require(scePngDecDecode(handle, &decode, &info) == invalidWorkMemory);
    Require(std::all_of(gray16Image.begin(), gray16Image.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    Require(info.bit_depth == 16);

    decode = DecodeParam(rgbPng, image);
    Require(scePngDecDecode(nullptr, &decode, &info) == invalidHandle);
    Require(scePngDecDecode(handle, nullptr, &info) == invalidAddr);
    decode.png_mem_addr = nullptr;
    Require(scePngDecDecode(handle, &decode, &info) == invalidAddr);
    decode = DecodeParam(rgbPng, image);
    decode.image_mem_addr = nullptr;
    Require(scePngDecDecode(handle, &decode, &info) == invalidAddr);
    decode = DecodeParam(rgbPng, image);
    decode.png_mem_addr = nullptr;
    decode.png_mem_size = 0;
    Require(scePngDecDecode(handle, &decode, &info) == invalidAddr);
    std::vector<std::uint8_t> misalignedImage(3 * 2 * 4 + 1, 0xCC);
    decode = DecodeParam(rgbPng, misalignedImage);
    decode.image_mem_addr = misalignedImage.data() + 1;
    decode.image_mem_size = static_cast<std::uint32_t>(misalignedImage.size() - 1);
    Require(scePngDecDecode(handle, &decode, &info) == invalidAddr);
    Require(std::all_of(misalignedImage.begin(), misalignedImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    decode = DecodeParam(rgbPng, image);
    decode.png_mem_size = 0;
    Require(scePngDecDecode(handle, &decode, &info) == invalidSize);
    decode = DecodeParam(rgbPng, image);
    decode.pixel_format = 2;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    std::vector<std::uint8_t> invalidAlphaImage(3 * 2 * 4, 0xCC);
    decode = DecodeParam(rgbPng, invalidAlphaImage);
    decode.alpha_value = 0x100;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    Require(std::all_of(invalidAlphaImage.begin(), invalidAlphaImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    decode.alpha_value = 0xFFFF;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    Require(std::all_of(invalidAlphaImage.begin(), invalidAlphaImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    decode = DecodeParam(rgbPng, image);
    decode.image_pitch = 3 * 4 - 1;
    Require(scePngDecDecode(handle, &decode, &info) == invalidParam);
    decode = DecodeParam(rgbPng, image);
    decode.image_mem_size = 3 * 2 * 4 - 1;
    Require(scePngDecDecode(handle, &decode, &info) == invalidSize);
    const std::vector<std::uint8_t> garbagePng(garbage, garbage + sizeof(garbage));
    decode = DecodeParam(garbagePng, image);
    Require(scePngDecDecode(handle, &decode, &info) == invalidData);
    const std::vector<std::uint8_t> truncatedPng(rgbPng.begin(), rgbPng.begin() + 40);
    decode = DecodeParam(truncatedPng, image);
    Require(scePngDecDecode(handle, &decode, &info) == decodeError);

    void* deepHandle = nullptr;
    const PngDecCreateParam deepParam{sizeof(PngDecCreateParam), 1, 1920};
    const auto deepSize = scePngDecQueryMemorySize(&deepParam);
    Require(deepSize == 85136);
    std::vector<unsigned char> deepMemory(static_cast<std::size_t>(deepSize));
    Require(scePngDecCreate(&deepParam, deepMemory.data(), static_cast<std::uint32_t>(deepSize), &deepHandle) == 0);
    Check16BitImage(handle, deepHandle, GRAY16, {0x12, 0x12, 0x12, 0x77, 0xAB, 0xAB, 0xAB, 0x77}, 2, 0, 1);
    Check16BitImage(handle, deepHandle, GRAY16_TRNS, {0x12, 0x12, 0x12, 0, 0x12, 0x12, 0x12, 0xFF, 0xAB, 0xAB, 0xAB, 0xFF, 0, 0, 0, 0xFF}, 2, 2);
    Check16BitImage(handle, deepHandle, RGB16_TRNS, {0x12, 0x56, 0x9A, 0, 0x12, 0x56, 0x9A, 0xFF, 0xFF, 0, 0x80, 0xFF, 0, 0x80, 0xFF, 0xFF}, 3, 2);
    Check16BitImage(handle, deepHandle, GRAY_ALPHA16, {0x12, 0x12, 0x12, 0xDE, 0xAB, 0xAB, 0xAB, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0x80}, 18, 0);
    Check16BitImage(handle, deepHandle, RGBA16, {0x12, 0x56, 0x9A, 0x0D, 0xAB, 0x20, 0xEE, 0xFF, 0, 0x80, 0xFF, 0, 0xFF, 1, 0x7F, 0x80}, 19, 0);
    decode = DecodeParam(rgbPng, image);
    errno = 71;
    Require(scePngDecDecode(deepHandle, &decode, &info) == (3 << 16 | 2));
    Require(errno == 71);
    errno = 71;
    Require(scePngDecDelete(deepHandle) == 0);
    Require(errno == 71);

    CheckChunkRules(handle, rgbPng);
    CheckShortIdat(handle);
    CheckIdatChecksum(handle);

    Require(scePngDecDelete(nullptr) == invalidHandle);
    Require(scePngDecDelete(static_cast<unsigned char*>(handle) + 1) == invalidHandle);
    Require(scePngDecDelete(reinterpret_cast<void*>(0x20)) == invalidHandle);
    errno = 71;
    Require(scePngDecDecodeWithInputControl(handle, nullptr, &info) == invalidAddr);
    Require(errno == 71);
    errno = 71;
    Require(scePngDecDecodeWithInputControl(handle, reinterpret_cast<const PngDecInputControlParam*>(0x10), &info) == invalidAddr);
    Require(errno == 71);
    Require(scePngDecDelete(handle) == 0);
    Require(scePngDecDelete(handle) == invalidHandle);
    Require(scePngDecDecode(handle, &decode, &info) == invalidHandle);

    for (const std::uint32_t dimension : {32767, 32768, 65536}) {
        CheckDimensionReporting(dimension, 1);
        CheckDimensionReporting(1, dimension);
    }
    {
        std::vector<unsigned char> tamperedMemory(static_cast<std::size_t>(memorySize) + 16);
        void* tamperedHandle = nullptr;
        Require(scePngDecCreate(&param, tamperedMemory.data(), static_cast<std::uint32_t>(memorySize), &tamperedHandle) == 0);
        std::vector<std::uint8_t> tamperedImage(3 * 2 * 4, 0xCC);
        const PngDecDecodeParam tamperedDecode = DecodeParam(rgbPng, tamperedImage);
        gTamperContext = tamperedHandle;
        gWatchReadStart = reinterpret_cast<std::uintptr_t>(rgbPng.data());
        gWatchReadEnd = gWatchReadStart + rgbPng.size();
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(TamperContextOnRead);
        info = {};
        errno = 71;
        Require(scePngDecDecode(tamperedHandle, &tamperedDecode, &info) == (3 << 16 | 2));
        Require(errno == 71);
        gTamperContext = nullptr;
        gWatchReadStart = 0;
        gWatchReadEnd = 0;
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
        Require(scePngDecDelete(tamperedHandle) == 0);
    }
    CheckCreatePreservesLiveContext(param, memorySize, rgbPng);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    return 0;
}
