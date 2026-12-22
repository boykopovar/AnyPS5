#include "prx/libSceFios2/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "guest_fios2_psarc_dearchiver_guest_pointers check failed at line %d\n", line);
        std::abort();
    }
}
#define REQUIRE(condition) Require((condition), __LINE__)

constexpr std::int32_t FilterNotHandled = static_cast<std::int32_t>(0x8082001Du);

struct PsarcDescriptorTest {
    std::uint64_t size;
    std::uint64_t workBufferSize;
    std::uint64_t workBuffer;
    std::uint64_t flags;
    std::uint64_t reserved[3];
};
static_assert(sizeof(PsarcDescriptorTest) == 0x38);

void SetPageProtection(void* address, std::size_t size, bool readable, bool writable) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    const DWORD protect = !readable ? PAGE_NOACCESS : (writable ? PAGE_READWRITE : PAGE_READONLY);
    REQUIRE(VirtualProtect(address, size, protect, &oldProtect) != 0);
#else
    const int prot = !readable ? PROT_NONE : (writable ? (PROT_READ | PROT_WRITE) : PROT_READ);
    REQUIRE(mprotect(address, size, prot) == 0);
#endif
}

struct GuardedMemory {
    std::size_t pageSize = 0;
    void* unmapped = nullptr;
    void* readOnly = nullptr;
    void* writable = nullptr;
    void* boundary = nullptr;

    GuardedMemory() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        unmapped = VirtualAlloc(nullptr, pageSize, MEM_RESERVE, PAGE_NOACCESS);
        REQUIRE(unmapped != nullptr);
        readOnly = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        REQUIRE(readOnly != nullptr);
        writable = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        REQUIRE(writable != nullptr);
        boundary = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        REQUIRE(boundary != nullptr);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        unmapped = mmap(nullptr, pageSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(unmapped != MAP_FAILED);
        readOnly = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(readOnly != MAP_FAILED);
        writable = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(writable != MAP_FAILED);
        boundary = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(boundary != MAP_FAILED);
#endif
        std::memset(readOnly, 0, pageSize);
        std::memset(writable, 0, pageSize);
        std::memset(boundary, 0, pageSize * 2);
    }

    ~GuardedMemory() {
#ifdef _WIN32
        VirtualFree(unmapped, 0, MEM_RELEASE);
        VirtualFree(readOnly, 0, MEM_RELEASE);
        VirtualFree(writable, 0, MEM_RELEASE);
        VirtualFree(boundary, 0, MEM_RELEASE);
#else
        munmap(unmapped, pageSize);
        munmap(readOnly, pageSize);
        munmap(writable, pageSize);
        munmap(boundary, pageSize * 2);
#endif
    }
};

void FillValidDescriptor(PsarcDescriptorTest& descriptor, void* workBuffer, std::size_t workBufferSize) {
    descriptor = {};
    descriptor.size = sizeof(PsarcDescriptorTest);
    descriptor.workBufferSize = workBufferSize;
    descriptor.workBuffer = reinterpret_cast<std::uint64_t>(workBuffer);
}

}

int main() {
    GuardedMemory memory;
    alignas(64) std::uint8_t workBuffer[0x100]{};

    REQUIRE(sceFiosIOFilterPsarcDearchiver(nullptr, 0, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(memory.unmapped, 0, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(memory.unmapped, 1, nullptr) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(memory.unmapped, 2, memory.writable) == SCE_FIOS_ERROR_BAD_PTR);

    auto* partial = reinterpret_cast<PsarcDescriptorTest*>(static_cast<std::byte*>(memory.boundary) + memory.pageSize - 0x10);
    FillValidDescriptor(*partial, workBuffer, sizeof(workBuffer));
    SetPageProtection(static_cast<std::byte*>(memory.boundary) + memory.pageSize, memory.pageSize, false, false);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(partial, 0, nullptr) == SCE_FIOS_ERROR_BAD_PTR);

    auto* readOnlyDescriptor = static_cast<PsarcDescriptorTest*>(memory.readOnly);
    FillValidDescriptor(*readOnlyDescriptor, workBuffer, sizeof(workBuffer));
    SetPageProtection(memory.readOnly, memory.pageSize, true, false);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(readOnlyDescriptor, 0, nullptr) == SCE_FIOS_OK);

    auto* writableDescriptor = static_cast<PsarcDescriptorTest*>(memory.writable);
    FillValidDescriptor(*writableDescriptor, workBuffer, sizeof(workBuffer));
    REQUIRE(sceFiosIOFilterPsarcDearchiver(writableDescriptor, 0, nullptr) == SCE_FIOS_OK);

    char description[64]{};
    REQUIRE(sceFiosIOFilterPsarcDearchiver(readOnlyDescriptor, 2, description) == SCE_FIOS_OK);
    REQUIRE(std::strcmp(description, "description not implemented") == 0);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(writableDescriptor, 2, memory.unmapped) == SCE_FIOS_ERROR_BAD_PTR);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(writableDescriptor, 2, nullptr) == FilterNotHandled);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(writableDescriptor, 1, nullptr) == SCE_FIOS_OK);
    REQUIRE(sceFiosIOFilterPsarcDearchiver(writableDescriptor, 1, nullptr) == SCE_FIOS_OK);
    return 0;
}
