#include "prx/libSceFiber/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t FiberErrorNull = static_cast<std::int32_t>(0x80590001);
constexpr std::int32_t FiberErrorInvalid = static_cast<std::int32_t>(0x80590004);
constexpr std::size_t FiberObjectBytes = 0x100;

void Require(bool condition) {
    if (!condition) std::abort();
}

void APS5_VABI Entry(std::uint64_t, std::uint64_t) {
    std::abort();
}

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO systemInfo{};
    GetSystemInfo(&systemInfo);
    return systemInfo.dwPageSize;
#else
    const long hostPageSize = sysconf(_SC_PAGESIZE);
    Require(hostPageSize > 0);
    return static_cast<std::size_t>(hostPageSize);
#endif
}

unsigned char* MapPages(std::size_t bytes) {
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    return pages;
#else
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    return pages;
#endif
}

void ProtectPages(unsigned char* pages, std::size_t bytes, bool writable) {
#ifdef _WIN32
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages, bytes, writable ? PAGE_READWRITE : PAGE_READONLY, &oldProtection) != 0);
#else
    Require(mprotect(pages, bytes, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0);
#endif
}

void ProtectNone(unsigned char* pages, std::size_t bytes) {
#ifdef _WIN32
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages, bytes, PAGE_NOACCESS, &oldProtection) != 0);
#else
    Require(mprotect(pages, bytes, PROT_NONE) == 0);
#endif
}

void UnmapSecondPage(unsigned char* pages, std::size_t pageSize) {
#ifdef _WIN32
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtection) != 0);
#else
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
}

void UnmapPages(unsigned char* pages, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, bytes) == 0);
#endif
}

void InitializeAt(FiberObject* object, const char* name) {
    Require(_sceFiberInitializeImpl_nid_postfix(object, name, Entry, 0, nullptr, 0, nullptr, 0) == 0);
}

void CheckValidAndNull() {
    alignas(8) std::uint8_t storage[FiberObjectBytes]{};
    auto* fiber = reinterpret_cast<FiberObject*>(storage);
    InitializeAt(fiber, "valid");
    FiberInfo info{};
    info.size = sizeof(info);
    Require(sceFiberRename(fiber, "renamed") == 0);
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(std::strcmp(info.name, "renamed") == 0);
    Require(sceFiberRename(nullptr, "name") == FiberErrorNull);
    Require(sceFiberRename(fiber, nullptr) == FiberErrorNull);
    Require(sceFiberRename(nullptr, nullptr) == FiberErrorNull);
    Require(sceFiberGetInfo(nullptr, &info) == FiberErrorNull);
    Require(sceFiberGetInfo(fiber, nullptr) == FiberErrorNull);
    Require(sceFiberFinalize(fiber) == 0);
}

void CheckUnmapped() {
    auto* const unmapped = reinterpret_cast<FiberObject*>(std::uintptr_t{0x10});
    alignas(8) std::uint8_t storage[FiberObjectBytes]{};
    auto* fiber = reinterpret_cast<FiberObject*>(storage);
    InitializeAt(fiber, "mapped");
    FiberInfo info{};
    info.size = sizeof(info);
    errno = 71;
    Require(sceFiberRename(unmapped, "name") == FiberErrorInvalid);
    Require(sceFiberGetInfo(unmapped, &info) == FiberErrorInvalid);
    Require(sceFiberRename(fiber, reinterpret_cast<const char*>(std::uintptr_t{0x10})) == FiberErrorInvalid);
    Require(sceFiberGetInfo(fiber, reinterpret_cast<FiberInfo*>(std::uintptr_t{0x10})) == FiberErrorInvalid);
    Require(errno == 71);
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(std::strcmp(info.name, "mapped") == 0);
    Require(sceFiberFinalize(fiber) == 0);
}

void CheckReadOnlyObject() {
    const std::size_t pageSize = HostPageSize();
    auto* pages = MapPages(pageSize);
    auto* fiber = reinterpret_cast<FiberObject*>(pages);
    InitializeAt(fiber, "readonly");
    ProtectPages(pages, pageSize, false);
    FiberInfo info{};
    info.size = sizeof(info);
    errno = 71;
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(std::strcmp(info.name, "readonly") == 0);
    Require(sceFiberRename(fiber, "blocked") == FiberErrorInvalid);
    Require(errno == 71);
    ProtectPages(pages, pageSize, true);
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(std::strcmp(info.name, "readonly") == 0);
    Require(sceFiberFinalize(fiber) == 0);
    UnmapPages(pages, pageSize);
}

std::size_t NameOffset(FiberObject* fiber, const char* name) {
    auto* bytes = reinterpret_cast<unsigned char*>(fiber);
    const auto length = std::strlen(name);
    auto* found = std::search(bytes, bytes + FiberObjectBytes, name, name + length);
    Require(found != bytes + FiberObjectBytes);
    const auto offset = static_cast<std::size_t>(found - bytes);
    Require(offset >= 8 && (offset & 7) == 0);
    return offset;
}

void CheckStraddlingObject() {
    const std::size_t pageSize = HostPageSize();
    Require(pageSize > FiberObjectBytes);
    auto* pages = MapPages(2 * pageSize);
    auto* probe = reinterpret_cast<FiberObject*>(pages);
    InitializeAt(probe, "straddle");
    const std::size_t nameOffset = NameOffset(probe, "straddle");
    Require(sceFiberFinalize(probe) == 0);
    auto* fiber = reinterpret_cast<FiberObject*>(pages + pageSize - nameOffset);
    Require((reinterpret_cast<std::uintptr_t>(fiber) & 7) == 0);
    InitializeAt(fiber, "straddle");
    UnmapSecondPage(pages, pageSize);
    FiberInfo info{};
    info.size = sizeof(info);
    errno = 71;
    Require(sceFiberGetInfo(fiber, &info) == FiberErrorInvalid);
    Require(sceFiberRename(fiber, "crossed") == FiberErrorInvalid);
    Require(errno == 71);
#ifdef _WIN32
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_READWRITE, &oldProtection) != 0);
#else
    Require(mprotect(pages + pageSize, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(std::strcmp(info.name, "straddle") == 0);
    Require(sceFiberFinalize(fiber) == 0);
    UnmapPages(pages, 2 * pageSize);
}

}

void CheckUnmappedContext() {
    constexpr std::uint32_t flagContextSizeCheck = 0x10;
    constexpr std::size_t contextBytes = 64u << 10;
    const std::size_t pageSize = HostPageSize();
    Require(contextBytes % pageSize == 0);
    auto* context = MapPages(contextBytes);
    Require((reinterpret_cast<std::uintptr_t>(context) & 15) == 0);
    alignas(8) std::uint8_t storage[FiberObjectBytes]{};
    auto* fiber = reinterpret_cast<FiberObject*>(storage);
    Require(_sceFiberInitializeWithInternalOptionImpl(fiber, "context", Entry, 0, context, contextBytes, nullptr, flagContextSizeCheck, 0) == 0);
    FiberInfo info{};
    info.size = sizeof(info);
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(info.size_context_margin == contextBytes);
    ProtectNone(context, contextBytes);
    errno = 71;
    Require(sceFiberGetInfo(fiber, &info) == FiberErrorInvalid);
    Require(errno == 71);
    ProtectPages(context, contextBytes, true);
    Require(sceFiberGetInfo(fiber, &info) == 0);
    Require(info.size_context_margin == contextBytes);
    Require(sceFiberFinalize(fiber) == 0);
    UnmapPages(context, contextBytes);
}

int main() {
    CheckValidAndNull();
    CheckUnmapped();
    CheckReadOnlyObject();
    CheckStraddlingObject();
    CheckUnmappedContext();
    return 0;
}
