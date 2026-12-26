#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Direct memory protect-for-pid check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

static constexpr int ProtRead = 0x1;
static constexpr int ProtReadWrite = 0x3;

static int MapAt(int64_t phys, std::size_t len, int prot) {
    void* address = nullptr;
    const int result = sceKernelMapDirectMemory(&address, len, prot, 0, phys, 0);
    if (result == 0) Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), len) == 0);
    return result;
}

int main() {
    constexpr std::size_t block = 2 * 1024 * 1024;
    constexpr std::size_t half = block / 2;
    const int self = getpid_nid_postfix();
    const auto size = static_cast<int64_t>(sceKernelGetDirectMemorySize());
    int64_t phys = -1;
    Require(sceKernelAllocateDirectMemory(0, size, block, block, 0, &phys) == 0);
    void* address = nullptr;
    Require(sceKernelMapDirectMemory(&address, block, ProtReadWrite, 0, phys, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(address);
    bytes[0] = 0x11;

    *__error_nid_postfix() = 71;
    Require(sceKernelProtectDirectMemoryForPID(phys, block, ProtReadWrite, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(*__error_nid_postfix() == 71);
    Require(sceKernelProtectDirectMemoryForPID(phys, block, ProtReadWrite, -1) == SCE_KERNEL_ERROR_ESRCH);
    Require(*__error_nid_postfix() == 3);
    Require(sceKernelProtectDirectMemoryForPID(phys, block, ProtReadWrite, self + 1) == SCE_KERNEL_ERROR_ESRCH);
    *__error_nid_postfix() = 71;
    Require(sceKernelProtectDirectMemoryForPID(phys + 1, block - 1, ProtRead, self) == SCE_KERNEL_ERROR_EINVAL);
    Require(*__error_nid_postfix() == 22);
    Require(sceKernelProtectDirectMemoryForPID(phys + static_cast<int64_t>(block), block, ProtRead, self) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelProtectDirectMemoryForPID(phys, 0, ProtRead, self) == 0);
    Require(MapAt(phys, block, ProtReadWrite) == 0);

    Require(sceKernelProtectDirectMemoryForPID(phys, block, ProtRead, self) == 0);
    bytes[0] = 0x22;
    Require(bytes[0] == 0x22);
    Require(MapAt(phys, block, ProtReadWrite) == SCE_KERNEL_ERROR_EACCES);
    Require(MapAt(phys, block, ProtRead) == 0);
    Require(sceKernelProtectDirectMemoryForPID(phys, block, 0, self) == 0);
    Require(MapAt(phys, block, ProtRead) == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelProtectDirectMemoryForPID(phys, block, ProtReadWrite, self) == 0);
    Require(MapAt(phys, block, ProtReadWrite) == 0);

    Require(sceKernelProtectDirectMemoryForPID(phys, half, ProtRead, self) == 0);
    Require(MapAt(phys, block, ProtReadWrite) == SCE_KERNEL_ERROR_EACCES);
    Require(MapAt(phys, half, ProtReadWrite) == SCE_KERNEL_ERROR_EACCES);
    Require(MapAt(phys + static_cast<int64_t>(half), half, ProtReadWrite) == 0);
    void* unlimited = nullptr;
    Require(DoMapDirect(&unlimited, block, ProtReadWrite, 0, phys, 0, KeepMemoryType, false) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(unlimited), block) == 0);

    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), block) == 0);
    Require(sceKernelReleaseDirectMemory(phys, block) == 0);
    Require(!LimitDirectMemoryProtection(phys, block, ProtRead));
    int64_t again = -1;
    Require(sceKernelAllocateDirectMemory(phys, phys + static_cast<int64_t>(block), block, block, 0, &again) == 0 && again == phys);
    Require(MapAt(phys, block, ProtReadWrite) == 0);
    Require(sceKernelReleaseDirectMemory(phys, block) == 0);
    return 0;
}
