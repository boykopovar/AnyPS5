#include "prx/libSceFiber/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t FiberErrorInvalid = static_cast<std::int32_t>(0x80590004);

void Require(bool condition) {
    if (!condition) std::abort();
}

void APS5_VABI Entry(std::uint64_t, std::uint64_t) {
    std::abort();
}

void CheckProtectedObjects(void* stack, std::size_t stackSize) {
#ifdef _WIN32
    SYSTEM_INFO systemInfo{};
    GetSystemInfo(&systemInfo);
    const std::size_t pageSize = systemInfo.dwPageSize;
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_READONLY, &oldProtection) != 0);
#else
    const long hostPageSize = sysconf(_SC_PAGESIZE);
    Require(hostPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(hostPageSize);
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_READ) == 0);
#endif
    auto* const readOnly = reinterpret_cast<FiberObject*>(pages + pageSize);
    constexpr std::size_t writableBytes = 0x80;
    auto* const writableHalf = pages + pageSize - writableBytes;
    auto* const partial = reinterpret_cast<FiberObject*>(writableHalf);
    std::fill_n(writableHalf, writableBytes, 0x5a);

    errno = 71;
    Require(_sceFiberInitializeImpl_nid_postfix(readOnly, "fiber", Entry, 0, stack, stackSize, nullptr, 0) == FiberErrorInvalid);
    Require(_sceFiberInitializeWithInternalOptionImpl(readOnly, "fiber", Entry, 0, nullptr, 0, nullptr, 0, 0) == FiberErrorInvalid);
    Require(sceFiberFinalize(readOnly) == FiberErrorInvalid);
    Require(_sceFiberInitializeImpl_nid_postfix(partial, "fiber", Entry, 0, stack, stackSize, nullptr, 0) == FiberErrorInvalid);
    Require(errno == 71);
    Require(std::all_of(writableHalf, pages + pageSize, [](unsigned char byte) { return byte == 0x5a; }));
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 2 * pageSize) == 0);
#endif
}

}

int main() {
    auto* const unmapped = reinterpret_cast<FiberObject*>(0x10);
    alignas(16) static std::uint8_t stack[16384];
    std::uint64_t value = 0;

    errno = 71;
    Require(sceFiberFinalize(unmapped) == FiberErrorInvalid);
    Require(sceFiberRun_nid_postfix(unmapped, 0, &value) == FiberErrorInvalid);
    Require(sceFiberSwitch(unmapped, 0, &value) == FiberErrorInvalid);
    Require(sceFiberRename(unmapped, "name") == FiberErrorInvalid);
    FiberInfo info{};
    info.size = sizeof(info);
    Require(sceFiberGetInfo(unmapped, &info) == FiberErrorInvalid);
    Require(errno == 71);

    Require(_sceFiberInitializeImpl_nid_postfix(unmapped, "fiber", Entry, 0, stack, sizeof(stack), nullptr, 0) == FiberErrorInvalid);
    Require(errno == 71);
    CheckProtectedObjects(stack, sizeof(stack));
    return 0;
}
