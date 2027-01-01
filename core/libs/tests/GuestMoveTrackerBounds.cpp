#include "prx/libSceMoveTracker/include/Api.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrNotInitialized = static_cast<int>(0x80ef0001);
constexpr int kErrInvalidArg = static_cast<int>(0x80ef0003);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "MoveTracker bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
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
        std::memset(base, kSentinel, pageSize);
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

    std::byte* Guard() const {
        return base + pageSize;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    ReadOnlyPage() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != kSentinel) return false;
        }
        return true;
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

}

int main() {
    GuardSpan span;
    ReadOnlyPage roPage;

    std::uint32_t total = 0x12345678u;
    std::uint32_t processing = 0x87654321u;

    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(nullptr, &processing) == kErrInvalidArg && errno == 71);
    Require(processing == 0x87654321u);
    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(&total, nullptr) == kErrInvalidArg && errno == 71);
    Require(total == 0x12345678u);

    constexpr const char* kSizeFunction = "sceMoveTrackerGetWorkingMemorySize";
    auto* roU32 = reinterpret_cast<std::uint32_t*>(roPage.base);
    for (std::size_t avail = 0; avail < sizeof(std::uint32_t); ++avail) {
        processing = 0x87654321u;
        errno = 71;
        Require(Faults([&] { sceMoveTrackerGetWorkingMemorySize(reinterpret_cast<std::uint32_t*>(span.Guard() - avail), &processing); }, kSizeFunction));
        Require(errno == 71 && processing == 0x87654321u);
    }
    processing = 0x87654321u;
    errno = 71;
    Require(Faults([&] { sceMoveTrackerGetWorkingMemorySize(roU32, &processing); }, kSizeFunction) && errno == 71);
    Require(processing == 0x87654321u && roPage.IsIntact(sizeof(std::uint32_t)));

    for (std::size_t avail = 0; avail < sizeof(std::uint32_t); ++avail) {
        total = 0x12345678u;
        errno = 71;
        Require(Faults([&] { sceMoveTrackerGetWorkingMemorySize(&total, reinterpret_cast<std::uint32_t*>(span.Guard() - avail)); }, kSizeFunction));
        Require(errno == 71 && total == 0xa00000u);
    }
    total = 0x12345678u;
    errno = 71;
    Require(Faults([&] { sceMoveTrackerGetWorkingMemorySize(&total, roU32); }, kSizeFunction) && errno == 71);
    Require(total == 0xa00000u && roPage.IsIntact(sizeof(std::uint32_t)));

    auto* exactTotal = reinterpret_cast<std::uint32_t*>(span.Guard() - 8);
    auto* exactProcessing = reinterpret_cast<std::uint32_t*>(span.Guard() - 4);
    *exactTotal = 0;
    *exactProcessing = 0;
    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(exactTotal, exactProcessing) == 0 && errno == 71);
    Require(*exactTotal == 0xa00000u && *exactProcessing == 0x800000u);

    errno = 71;
    Require(sceMoveTrackerInit(nullptr, 1, 0, 0) == kErrInvalidArg && errno == 71);
    errno = 71;
    Require(sceMoveTrackerInit(span.Guard(), 1, 0, 0) == kErrInvalidArg && errno == 71);
    errno = 71;
    Require(sceMoveTrackerInit(roPage.base, 1, 0, 0) == kErrInvalidArg && errno == 71 && roPage.IsIntact(16));

    void* const exactWork = span.Guard() - 1;
    errno = 71;
    Require(sceMoveTrackerInit(exactWork, 0, 0, 0) == kErrInvalidArg && errno == 71);
    errno = 71;
    Require(sceMoveTrackerInit(exactWork, 1, 8, 0) == kErrInvalidArg && errno == 71);
    errno = 71;
    Require(sceMoveTrackerInit(exactWork, 1, 0, 8) == kErrInvalidArg && errno == 71);

    const auto* roFloat = reinterpret_cast<const float*>(roPage.base);
    const auto* roFrame = reinterpret_cast<const MoveTrackerCameraFrame*>(roPage.base);
    const auto* roController = reinterpret_cast<const MoveTrackerControllerInput*>(roPage.base);
    auto* roState = reinterpret_cast<MoveTrackerState*>(roPage.base);

    for (const float* ptr : {static_cast<const float*>(nullptr), reinterpret_cast<const float*>(span.Guard()), roFloat}) {
        errno = 71;
        Require(sceMoveTrackerCalibrateYaw(1, ptr) == kErrNotInitialized && errno == 71);
    }
    for (const MoveTrackerCameraFrame* ptr : {static_cast<const MoveTrackerCameraFrame*>(nullptr), reinterpret_cast<const MoveTrackerCameraFrame*>(span.Guard()), roFrame}) {
        errno = 71;
        Require(sceMoveTrackerCameraUpdate(ptr) == kErrNotInitialized && errno == 71);
    }
    for (const MoveTrackerControllerInput* ptr : {static_cast<const MoveTrackerControllerInput*>(nullptr), reinterpret_cast<const MoveTrackerControllerInput*>(span.Guard()), roController}) {
        errno = 71;
        Require(sceMoveTrackerControllersUpdate(ptr) == kErrNotInitialized && errno == 71);
    }
    for (MoveTrackerState* ptr : {static_cast<MoveTrackerState*>(nullptr), reinterpret_cast<MoveTrackerState*>(span.Guard()), roState}) {
        errno = 71;
        Require(sceMoveTrackerGetState(1, 0, ptr) == kErrNotInitialized && errno == 71);
    }
    Require(roPage.IsIntact(128));

    return 0;
}
