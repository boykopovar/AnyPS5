#include "prx/libSceAudioSystem/libSceAudioSystem.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "AudioSystem bounds check failed at line %u\n", location.line());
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

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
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

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

template <typename Fn>
void RequireGuestFault(Fn fn, std::source_location location = std::source_location::current()) {
    try {
        fn();
    } catch (const std::runtime_error& err) {
        if (std::strstr(err.what(), "called with an input the console module faults on") != nullptr) return;
    }
    Require(false, location);
}

void TestStoredValueSlotBounds() {
    GuardSpan span;
    ReadOnlyPage roPage(nullptr, 0);

    Require(libSceAudioSystemUnknown_uoPBJTVWhrg_nid_no_patch(42) == 0);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_mS9gpe47Eio_nid_no_patch(nullptr); });
    Require(errno == 71);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_mS9gpe47Eio_nid_no_patch(reinterpret_cast<std::int32_t*>(span.Guard())); });
    Require(errno == 71);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_mS9gpe47Eio_nid_no_patch(reinterpret_cast<std::int32_t*>(span.Guard() - 2)); });
    Require(errno == 71);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_mS9gpe47Eio_nid_no_patch(reinterpret_cast<std::int32_t*>(roPage.base)); });
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactOut = reinterpret_cast<std::int32_t*>(span.Guard() - sizeof(std::int32_t));
    errno = 71;
    Require(libSceAudioSystemUnknown_mS9gpe47Eio_nid_no_patch(exactOut) == 0);
    Require(errno == 71);
    std::int32_t val = 0;
    std::memcpy(&val, exactOut, sizeof(val));
    Require(val == 42);
}

void TestPendingValueSlotBounds() {
    GuardSpan span;
    ReadOnlyPage roPage(nullptr, 0);

    Require(libSceAudioSystemUnknown_ds20PmJfSSk_nid_no_patch(77) == 0);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_FkFcs7NTFDo_nid_no_patch(nullptr); });
    Require(errno == 71);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_FkFcs7NTFDo_nid_no_patch(reinterpret_cast<std::int32_t*>(span.Guard())); });
    Require(errno == 71);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_FkFcs7NTFDo_nid_no_patch(reinterpret_cast<std::int32_t*>(span.Guard() - 2)); });
    Require(errno == 71);

    errno = 71;
    RequireGuestFault([&] { libSceAudioSystemUnknown_FkFcs7NTFDo_nid_no_patch(reinterpret_cast<std::int32_t*>(roPage.base)); });
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactOut = reinterpret_cast<std::int32_t*>(span.Guard() - sizeof(std::int32_t));
    errno = 71;
    Require(libSceAudioSystemUnknown_FkFcs7NTFDo_nid_no_patch(exactOut) == 0);
    Require(errno == 71);
    std::int32_t val = 0;
    std::memcpy(&val, exactOut, sizeof(val));
    Require(val == 77);

    errno = 71;
    Require(libSceAudioSystemUnknown_FkFcs7NTFDo_nid_no_patch(exactOut) == 0);
    Require(errno == 71);
    std::memcpy(&val, exactOut, sizeof(val));
    Require(val == 0);
}

}

int main() {
    TestStoredValueSlotBounds();
    TestPendingValueSlotBounds();
    return 0;
}
