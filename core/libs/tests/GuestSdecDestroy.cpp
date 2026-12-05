#include "prx/libSceVdecSavc/libSceVdecSavc.hpp"
#include "prx/libSceVdecSavc2/libSceVdecSavc2.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

using Decoder = std::array<std::uint64_t, 4>;

void CheckDestroy(int (*destroy)(void*), const char* name) {
    Require(destroy(nullptr) == 0, name);

    for (const std::uint64_t field : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{0xDEADBEEFCAFEF00Dull}}) {
        Decoder decoder{0x1111, field, 0, 0x4444};
        Require(destroy(decoder.data()) == 0, name);
        Require(decoder[0] == 0x1111 && decoder[1] == 0 && decoder[2] == 0 && decoder[3] == 0x4444, name);
    }
}

void CheckDestroySw2WithCodec() {
    for (const int expectedErrno : {0, 7, 42}) {
        errno = expectedErrno;
        Decoder decoder{0x1111, 0x2222, 0x3333, 0x4444};
        Require(sceSdecDestroySw2(decoder.data()) == 0, "sceSdecDestroySw2 must clear non-null codec and workspace");
        Require(decoder[0] == 0x1111 && decoder[1] == 0 && decoder[2] == 0 && decoder[3] == 0x4444, "sceSdecDestroySw2 must zero offsets 0x08 and 0x10");
        Require(errno == expectedErrno, "sceSdecDestroySw2 must preserve errno with codec");
    }
}

void CheckDestroySw2Unreadable() {
    for (const int expectedErrno : {0, 7, 42}) {
        for (void* unreadable : {reinterpret_cast<void*>(std::uintptr_t{0x10}), reinterpret_cast<void*>(~std::uintptr_t{0})}) {
            errno = expectedErrno;
            try {
                Require(sceSdecDestroySw2(unreadable) == 0, "sceSdecDestroySw2 must return 0 on unreadable decoder");
            } catch (...) {
                Require(false, "sceSdecDestroySw2 must not throw on unreadable decoder");
            }
            Require(errno == expectedErrno, "sceSdecDestroySw2 must preserve errno on unreadable decoder");
        }
    }
}

void CheckDestroySw2Unwritable() {
#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    auto* const pages = static_cast<std::byte*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, "VirtualAlloc failed");
    const auto protectReadOnly = [](void* addr, std::size_t len) {
        DWORD oldProtect = 0;
        Require(VirtualProtect(addr, len, PAGE_READONLY, &oldProtect) != 0, "VirtualProtect PAGE_READONLY failed");
    };
    const auto protectReadWrite = [](void* addr, std::size_t len) {
        DWORD oldProtect = 0;
        Require(VirtualProtect(addr, len, PAGE_READWRITE, &oldProtect) != 0, "VirtualProtect PAGE_READWRITE failed");
    };
#else
    const long nativePage = sysconf(_SC_PAGESIZE);
    Require(nativePage > 0, "sysconf _SC_PAGESIZE failed");
    const std::size_t pageSize = static_cast<std::size_t>(nativePage);
    auto* const pages = static_cast<std::byte*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED, "mmap failed");
    const auto protectReadOnly = [](void* addr, std::size_t len) {
        Require(mprotect(addr, len, PROT_READ) == 0, "mprotect PROT_READ failed");
    };
    const auto protectReadWrite = [](void* addr, std::size_t len) {
        Require(mprotect(addr, len, PROT_READ | PROT_WRITE) == 0, "mprotect PROT_READ|PROT_WRITE failed");
    };
#endif

    const Decoder initial{0x1111, 0x2222, 0x3333, 0x4444};
    std::byte* const splitTarget = pages + pageSize - sizeof(std::uint64_t) * 2;
    std::byte* const readOnlyTarget = pages + pageSize + sizeof(initial);
    std::memcpy(splitTarget, &initial, sizeof(initial));
    std::memcpy(readOnlyTarget, &initial, sizeof(initial));
    protectReadOnly(pages + pageSize, pageSize);

    for (const int expectedErrno : {7, 42}) {
        errno = expectedErrno;
        bool threw = false;
        try {
            sceSdecDestroySw2(splitTarget);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw, "sceSdecDestroySw2 must throw when +0x10 is read-only");
        Require(errno == expectedErrno, "sceSdecDestroySw2 must preserve errno when +0x10 is read-only");
        Decoder observed{};
        std::memcpy(&observed, splitTarget, sizeof(observed));
        Require(observed == initial, "sceSdecDestroySw2 must not partially clear +0x08 when +0x10 is read-only");

        errno = expectedErrno;
        threw = false;
        try {
            sceSdecDestroySw2(readOnlyTarget);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw, "sceSdecDestroySw2 must throw on fully read-only non-zero decoder");
        Require(errno == expectedErrno, "sceSdecDestroySw2 must preserve errno on fully read-only decoder");
    }

    protectReadWrite(pages + pageSize, pageSize);
    const Decoder alreadyZero{0x1111, 0, 0, 0x4444};
    std::memcpy(readOnlyTarget, &alreadyZero, sizeof(alreadyZero));
    protectReadOnly(pages + pageSize, pageSize);
    errno = 19;
    Require(sceSdecDestroySw2(readOnlyTarget) == 0, "sceSdecDestroySw2 must return 0 on read-only zeroed decoder");
    Require(errno == 19, "sceSdecDestroySw2 must preserve errno on read-only zeroed decoder");

    protectReadWrite(pages + pageSize, pageSize);
    std::byte* const prefixReadOnlyTarget = pages + pageSize - sizeof(std::uint64_t);
    std::memcpy(prefixReadOnlyTarget, &initial, sizeof(initial));
    protectReadOnly(pages, pageSize);
    errno = 23;
    Require(sceSdecDestroySw2(prefixReadOnlyTarget) == 0, "sceSdecDestroySw2 must succeed when +0x08..+0x17 are writable");
    Require(errno == 23, "sceSdecDestroySw2 must preserve errno with read-only +0x00");
    Decoder cleared{};
    std::memcpy(&cleared, prefixReadOnlyTarget, sizeof(cleared));
    Require(cleared[0] == 0x1111 && cleared[1] == 0 && cleared[2] == 0 && cleared[3] == 0x4444,
        "sceSdecDestroySw2 must clear only +0x08 and +0x10 when +0x00 is read-only");

#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
}

} // namespace

int main() {
    for (const int expectedErrno : {0, 7, 42}) {
        errno = expectedErrno;
        CheckDestroy([](void* decoder) { return sceSdecDestroySw(decoder); }, "sceSdecDestroySw");
        CheckDestroy([](void* decoder) { return sceSdecDestroySw2(decoder); }, "sceSdecDestroySw2");
        Require(errno == expectedErrno, "Destroy must not change errno");
    }
    CheckDestroySw2WithCodec();
    CheckDestroySw2Unreadable();
    CheckDestroySw2Unwritable();
    return 0;
}
