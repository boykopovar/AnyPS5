#include "prx/libScePlayGo/include/Api.hpp"
#include "SceTypes.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <source_location>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrBadPointer = static_cast<int>(0x80B2000Au);
constexpr int kErrBadChunkId = static_cast<int>(0x80B2000Cu);
constexpr int kErrBadLocus = static_cast<int>(0x80B20010u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "PlayGo bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* Straddle(std::size_t width = sizeof(T), std::size_t overlap = 1) const {
        return reinterpret_cast<T*>(base + pageSize - width + overlap);
    }

    std::byte* Guard() const {
        return base + pageSize;
    }

    std::byte* BytesFromEnd(std::size_t bytesBeforeGuard) const {
        return base + pageSize - bytesBeforeGuard;
    }

    void FillWritable(std::uint8_t byte = kSentinel) const {
        std::memset(base, byte, pageSize);
    }

    bool WritableIsFilled(std::uint8_t byte = kSentinel) const {
        for (std::size_t i = 0; i < pageSize; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != byte) return false;
        }
        return true;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();
    std::uint8_t fill = kSentinel;

    explicit ReadOnlyPage(std::uint8_t byteFill = kSentinel) : fill(byteFill) {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, fill, pageSize);
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    template <typename T>
    T* As() const {
        return reinterpret_cast<T*>(base);
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != fill) return false;
        }
        return true;
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

struct TempWorkDir {
    std::filesystem::path original;
    std::filesystem::path tempDir;

    TempWorkDir() {
        original = std::filesystem::current_path();
        tempDir = original / ("playgo-bounds-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Require(std::filesystem::create_directories(tempDir));
        std::filesystem::current_path(tempDir);
    }

    ~TempWorkDir() {
        std::error_code ec;
        std::filesystem::current_path(original, ec);
        std::filesystem::remove_all(tempDir, ec);
    }

    TempWorkDir(const TempWorkDir&) = delete;
    TempWorkDir& operator=(const TempWorkDir&) = delete;
};

void ClearPlayGoEnv() {
#ifdef _WIN32
    _putenv_s("APS5_PLAYGO_UNLISTED_CHUNKS", "");
#else
    unsetenv("APS5_PLAYGO_UNLISTED_CHUNKS");
#endif
}

}

int main() {
    ClearPlayGoEnv();
    const TempWorkDir workDir;
    const GuardSpan span;
    const ReadOnlyPage roPage;

    PlayGoInitParams init{};
    Require(scePlayGoInitialize(nullptr) == kErrBadPointer);
    Require(scePlayGoInitialize(&init) == 0);

    Require(scePlayGoOpen(nullptr, nullptr) == kErrBadPointer);
    Require(scePlayGoOpen(reinterpret_cast<int*>(span.Guard()), nullptr) == kErrBadPointer);
    Require(scePlayGoOpen(span.Straddle<int>(), nullptr) == kErrBadPointer);
    Require(scePlayGoOpen(roPage.As<int>(), nullptr) == kErrBadPointer);
    Require(roPage.IsIntact(sizeof(int)));

    auto* exactHandle = span.ExactEnd<int>();
    *exactHandle = 0;
    Require(scePlayGoOpen(exactHandle, nullptr) == 0);
    const int handle = *exactHandle;
    Require(handle == 1);

    for (auto fn : {scePlayGoGetChunkId, scePlayGoGetInstallChunkId}) {
        std::uint32_t outCount = 77;
        Require(fn(handle, nullptr, 0, nullptr) == kErrBadPointer);
        errno = 71;
        Require(fn(handle, nullptr, 0, reinterpret_cast<std::uint32_t*>(span.Guard())) == kErrBadPointer);
        Require(errno == 71);
        span.FillWritable();
        errno = 71;
        Require(fn(handle, nullptr, 0, span.Straddle<std::uint32_t>()) == kErrBadPointer);
        Require(errno == 71);
        Require(span.WritableIsFilled());
        errno = 71;
        Require(fn(handle, nullptr, 0, roPage.As<std::uint32_t>()) == kErrBadPointer);
        Require(errno == 71);

        auto* exactEntries = span.ExactEnd<std::uint32_t>();
        *exactEntries = 0;
        Require(fn(handle, nullptr, 0, exactEntries) == 0);
        Require(*exactEntries == 1000);

        Require(fn(handle, reinterpret_cast<std::uint16_t*>(span.Guard()), 1, &outCount) == kErrBadPointer);
        span.FillWritable();
        errno = 71;
        Require(fn(handle, span.Straddle<std::uint16_t>(), 1, &outCount) == kErrBadPointer);
        Require(errno == 71);
        Require(span.WritableIsFilled());
        span.FillWritable();
        errno = 71;
        Require(fn(handle, reinterpret_cast<std::uint16_t*>(span.BytesFromEnd(sizeof(std::uint16_t))), 4, &outCount) == kErrBadPointer);
        Require(errno == 71);
        Require(span.WritableIsFilled());
        Require(fn(handle, roPage.As<std::uint16_t>(), 1, &outCount) == kErrBadPointer);
        Require(outCount == 77);

        std::uint16_t localId = 9;
        errno = 71;
        Require(fn(handle, &localId, 1, reinterpret_cast<std::uint32_t*>(span.Guard())) == kErrBadPointer);
        Require(errno == 71);
        Require(localId == 9);
        span.FillWritable();
        errno = 71;
        Require(fn(handle, &localId, 1, span.Straddle<std::uint32_t>()) == kErrBadPointer);
        Require(errno == 71);
        Require(localId == 9);
        Require(span.WritableIsFilled());
        errno = 71;
        Require(fn(handle, &localId, 1, roPage.As<std::uint32_t>()) == kErrBadPointer);
        Require(errno == 71);
        Require(localId == 9);

        std::uint16_t localIds[4] = {9, 8, 7, 6};
        const std::uint16_t expectedIds[4] = {9, 8, 7, 6};
        errno = 71;
        Require(fn(handle, localIds, 4, reinterpret_cast<std::uint32_t*>(span.Guard())) == kErrBadPointer);
        Require(errno == 71);
        Require(std::memcmp(localIds, expectedIds, sizeof(localIds)) == 0);
        span.FillWritable();
        errno = 71;
        Require(fn(handle, localIds, 4, span.Straddle<std::uint32_t>()) == kErrBadPointer);
        Require(errno == 71);
        Require(std::memcmp(localIds, expectedIds, sizeof(localIds)) == 0);
        Require(span.WritableIsFilled());
        errno = 71;
        Require(fn(handle, localIds, 4, roPage.As<std::uint32_t>()) == kErrBadPointer);
        Require(errno == 71);
        Require(std::memcmp(localIds, expectedIds, sizeof(localIds)) == 0);

        auto* exactIdOut = span.ExactEnd<std::uint16_t>();
        *exactIdOut = 99;
        Require(fn(handle, exactIdOut, 1, &outCount) == 0);
        Require(*exactIdOut == 0 && outCount == 1);

        auto* exactFourIds = reinterpret_cast<std::uint16_t*>(span.BytesFromEnd(4 * sizeof(std::uint16_t)));
        std::memset(exactFourIds, 0x5A, 4 * sizeof(std::uint16_t));
        std::uint32_t fourCount = 0;
        Require(fn(handle, exactFourIds, 4, &fourCount) == 0);
        Require(fourCount == 4 && exactFourIds[0] == 0 && exactFourIds[1] == 1 && exactFourIds[2] == 2 && exactFourIds[3] == 3);
    }

    auto* exactChunk = span.ExactEnd<std::uint16_t>();
    *exactChunk = 0;
    auto* twoChunks = reinterpret_cast<std::uint16_t*>(span.Guard() - sizeof(std::uint16_t) - 1);
    const std::uint16_t zeroChunk = 0;
    std::memcpy(twoChunks, &zeroChunk, sizeof(zeroChunk));

    std::int64_t eta = -1;
    std::int8_t locusBuf[2]{};
    PlayGoProgress progress{};
    for (const std::uint16_t* badChunks : {
             static_cast<const std::uint16_t*>(nullptr),
             reinterpret_cast<const std::uint16_t*>(span.Guard()),
             static_cast<const std::uint16_t*>(span.Straddle<std::uint16_t>())}) {
        Require(scePlayGoGetEta(handle, badChunks, 1, &eta) == kErrBadPointer);
        Require(scePlayGoGetLocus(handle, badChunks, 1, locusBuf) == kErrBadPointer);
        Require(scePlayGoGetProgress(handle, badChunks, 1, &progress) == kErrBadPointer);
        Require(scePlayGoPrefetch(handle, badChunks, 1, 3) == kErrBadPointer);
    }
    Require(scePlayGoGetEta(handle, twoChunks, 2, &eta) == kErrBadPointer);
    Require(scePlayGoGetLocus(handle, twoChunks, 2, locusBuf) == kErrBadPointer);
    Require(scePlayGoGetProgress(handle, twoChunks, 2, &progress) == kErrBadPointer);
    Require(scePlayGoPrefetch(handle, twoChunks, 2, 3) == kErrBadPointer);
    Require(scePlayGoPrefetch(handle, exactChunk, 1, 3) == 0);

    Require(scePlayGoGetEta(handle, exactChunk, 1, nullptr) == kErrBadPointer);
    Require(scePlayGoGetEta(handle, exactChunk, 1, reinterpret_cast<std::int64_t*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetEta(handle, exactChunk, 1, span.Straddle<std::int64_t>()) == kErrBadPointer);
    Require(scePlayGoGetEta(handle, exactChunk, 1, roPage.As<std::int64_t>()) == kErrBadPointer);
    auto* exactEta = span.ExactEnd<std::int64_t>();
    *exactEta = 77;
    Require(scePlayGoGetEta(handle, exactChunk, 1, exactEta) == 0);
    Require(*exactEta == 0);

    Require(scePlayGoGetLocus(handle, exactChunk, 1, nullptr) == kErrBadPointer);
    Require(scePlayGoGetLocus(handle, exactChunk, 1, reinterpret_cast<std::int8_t*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetLocus(handle, exactChunk, 1, roPage.As<std::int8_t>()) == kErrBadPointer);
    auto* twoValidChunks = reinterpret_cast<std::uint16_t*>(span.base);
    twoValidChunks[0] = 0;
    twoValidChunks[1] = 1;
    Require(scePlayGoGetLocus(handle, twoValidChunks, 2, reinterpret_cast<std::int8_t*>(span.BytesFromEnd(1))) == kErrBadPointer);
    auto* exactTwoLoci = reinterpret_cast<std::int8_t*>(span.BytesFromEnd(2));
    exactTwoLoci[0] = 0;
    exactTwoLoci[1] = 0;
    Require(scePlayGoGetLocus(handle, twoValidChunks, 2, exactTwoLoci) == 0);
    Require(exactTwoLoci[0] == 3 && exactTwoLoci[1] == 3);

    Require(scePlayGoGetProgress(handle, exactChunk, 1, nullptr) == kErrBadPointer);
    Require(scePlayGoGetProgress(handle, exactChunk, 1, reinterpret_cast<PlayGoProgress*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetProgress(handle, exactChunk, 1, span.Straddle<PlayGoProgress>()) == kErrBadPointer);
    Require(scePlayGoGetProgress(handle, exactChunk, 1, roPage.As<PlayGoProgress>()) == kErrBadPointer);
    auto* exactProgress = span.ExactEnd<PlayGoProgress>();
    *exactProgress = {0, 0};
    Require(scePlayGoGetProgress(handle, exactChunk, 1, exactProgress) == 0);
    Require(exactProgress->progress_size == 1 && exactProgress->total_size == 1);

    Require(scePlayGoGetInstallSpeed(handle, nullptr) == kErrBadPointer);
    Require(scePlayGoGetInstallSpeed(handle, reinterpret_cast<std::int32_t*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetInstallSpeed(handle, span.Straddle<std::int32_t>()) == kErrBadPointer);
    Require(scePlayGoGetInstallSpeed(handle, roPage.As<std::int32_t>()) == kErrBadPointer);
    auto* exactSpeed = span.ExactEnd<std::int32_t>();
    Require(scePlayGoGetInstallSpeed(handle, exactSpeed) == 0);

    Require(scePlayGoGetLanguageMask(handle, nullptr) == kErrBadPointer);
    Require(scePlayGoGetLanguageMask(handle, reinterpret_cast<std::uint64_t*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetLanguageMask(handle, span.Straddle<std::uint64_t>()) == kErrBadPointer);
    Require(scePlayGoGetLanguageMask(handle, roPage.As<std::uint64_t>()) == kErrBadPointer);
    auto* exactMask = span.ExactEnd<std::uint64_t>();
    Require(scePlayGoGetLanguageMask(handle, exactMask) == 0);

    for (auto fn : {scePlayGoGetOptionalChunk, scePlayGoGetSupportedOptionalChunk}) {
        Require(fn(handle, 1, nullptr) == kErrBadPointer);
        Require(fn(handle, 1, reinterpret_cast<PlayGoOptionalChunk*>(span.Guard())) == kErrBadPointer);
        Require(fn(handle, 1, span.Straddle<PlayGoOptionalChunk>()) == kErrBadPointer);
        Require(fn(handle, 1, roPage.As<PlayGoOptionalChunk>()) == kErrBadPointer);
        auto* exactOpt = span.ExactEnd<PlayGoOptionalChunk>();
        exactOpt->bitmask = 0;
        Require(fn(handle, 1, exactOpt) == 0);
        Require(exactOpt->bitmask == 0x1F);
    }

    auto* exactOptIn = span.ExactEnd<PlayGoOptionalChunk>();
    exactOptIn->bitmask = 0x1F;
    std::uint32_t disc = 9;
    for (const PlayGoOptionalChunk* badOpt : {
             static_cast<const PlayGoOptionalChunk*>(nullptr),
             reinterpret_cast<const PlayGoOptionalChunk*>(span.Guard()),
             static_cast<const PlayGoOptionalChunk*>(span.Straddle<PlayGoOptionalChunk>())}) {
        Require(scePlayGoGetRequiredDisc(handle, 1, badOpt, &disc) == kErrBadPointer);
        Require(scePlayGoPrefetchOptionalChunk(handle, 1, badOpt) == kErrBadPointer);
        Require(scePlayGoRequestOptionalChunk(handle, 1, badOpt) == kErrBadPointer);
    }
    Require(scePlayGoPrefetchOptionalChunk(handle, 1, exactOptIn) == 0);
    Require(scePlayGoRequestOptionalChunk(handle, 1, exactOptIn) == 0);
    const PlayGoOptionalChunk validOptIn{0x1F};
    Require(scePlayGoGetRequiredDisc(handle, 1, &validOptIn, nullptr) == kErrBadPointer);
    Require(scePlayGoGetRequiredDisc(handle, 1, &validOptIn, reinterpret_cast<std::uint32_t*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetRequiredDisc(handle, 1, &validOptIn, span.Straddle<std::uint32_t>()) == kErrBadPointer);
    Require(scePlayGoGetRequiredDisc(handle, 1, &validOptIn, roPage.As<std::uint32_t>()) == kErrBadPointer);
    auto* exactDisc = span.ExactEnd<std::uint32_t>();
    *exactDisc = 9;
    Require(scePlayGoGetRequiredDisc(handle, 1, &validOptIn, exactDisc) == 0);
    Require(*exactDisc == 0);

    Require(scePlayGoGetToDoList(handle, nullptr, 0, nullptr) == kErrBadPointer);
    Require(scePlayGoGetToDoList(handle, nullptr, 0, reinterpret_cast<std::uint32_t*>(span.Guard())) == kErrBadPointer);
    Require(scePlayGoGetToDoList(handle, nullptr, 0, span.Straddle<std::uint32_t>()) == kErrBadPointer);
    Require(scePlayGoGetToDoList(handle, nullptr, 0, roPage.As<std::uint32_t>()) == kErrBadPointer);
    auto* exactTodoEntries = span.ExactEnd<std::uint32_t>();
    *exactTodoEntries = 99;
    Require(scePlayGoGetToDoList(handle, nullptr, 0, exactTodoEntries) == 0);
    Require(*exactTodoEntries == 0);

    Require(scePlayGoSetToDoList(handle, nullptr, 1) == kErrBadPointer);
    Require(scePlayGoSetToDoList(handle, reinterpret_cast<const PlayGoToDo*>(span.Guard()), 1) == kErrBadPointer);
    Require(scePlayGoSetToDoList(handle, span.Straddle<PlayGoToDo>(), 1) == kErrBadPointer);
    auto* twoTodos = reinterpret_cast<PlayGoToDo*>(span.Guard() - sizeof(PlayGoToDo) - 1);
    const PlayGoToDo todoEntry{0, 3, 0};
    std::memcpy(twoTodos, &todoEntry, sizeof(todoEntry));
    Require(scePlayGoSetToDoList(handle, twoTodos, 2) == kErrBadPointer);
    auto* exactTodo = span.ExactEnd<PlayGoToDo>();
    *exactTodo = {0, 3, 0};
    Require(scePlayGoSetToDoList(handle, exactTodo, 1) == 0);
    *exactTodo = {1000, 3, 0};
    Require(scePlayGoSetToDoList(handle, exactTodo, 1) == kErrBadChunkId);
    *exactTodo = {0, 1, 0};
    Require(scePlayGoSetToDoList(handle, exactTodo, 1) == kErrBadLocus);

    Require(roPage.IsIntact(sizeof(PlayGoProgress)));
    Require(scePlayGoClose(handle) == 0);
    Require(scePlayGoTerminate() == 0);
    return 0;
}
