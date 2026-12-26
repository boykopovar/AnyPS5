#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include <cstdint>
#include <cstdio>
#include <dlfcn.h>
#include <stdexcept>
#include <string_view>
#include <sys/mman.h>

static const void* failedAddress = nullptr;
static int calls = 0;

static void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

extern "C" int dladdr1(const void* address, Dl_info* info, void** extra, int flags) {
    using RealDladdr1 = int (*)(const void*, Dl_info*, void**, int);
    static const RealDladdr1 real = reinterpret_cast<RealDladdr1>(dlsym(RTLD_NEXT, "dladdr1"));
    if (address != failedAddress) return real(address, info, extra, flags);
    ++calls;
    return 0;
}

int main() {
    try {
        failedAddress = reinterpret_cast<const void*>(&Require);
        ModuleInfoForUnwind info{};
        info.st_size = sizeof(ModuleInfoForUnwind);
        bool threw = false;
        try {
            sceKernelGetModuleInfoForUnwind(reinterpret_cast<std::uint64_t>(&Require), 1, &info);
        } catch (const std::runtime_error& error) {
            threw = std::string_view(error.what()) == "sceKernelGetModuleInfoForUnwind: failed to query guest module information";
        }
        Require(calls == 1, "guest module lookup did not query the address exactly once");
        Require(threw, "failed guest module lookup must throw instead of reporting success");

        failedAddress = nullptr;
        info = ModuleInfoForUnwind{};
        info.st_size = sizeof(ModuleInfoForUnwind);
        Require(sceKernelGetModuleInfoForUnwind(reinterpret_cast<std::uint64_t>(&Require), 1, &info) == 0, "guest query of the test executable failed");
        Require(info.eh_frame_hdr_addr != 0 && info.eh_frame_addr != 0 && info.eh_frame_size != 0, "guest query of the test executable reported no unwind tables");

        info = ModuleInfoForUnwind{};
        info.st_size = sizeof(ModuleInfoForUnwind);
        Require(sceKernelGetModuleInfoForUnwind(reinterpret_cast<std::uint64_t>(&sceKernelGetModuleInfoForUnwind), 1, &info) == 0, "host query failed");
        Require(info.eh_frame_hdr_addr == 0 && info.eh_frame_addr == 0 && info.eh_frame_size == 0, "host query reported guest unwind tables");

        const auto hole = ::mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(hole != MAP_FAILED, "probe allocation failed");
        ::munmap(hole, 4096);
        ModuleInfoEx module{};
        module.st_size = sizeof(ModuleInfoEx);
        Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uint64_t>(hole), 1, &module) == SCE_KERNEL_ERROR_ESRCH, "unmapped address did not report ESRCH");
        Require(module.eh_frame_hdr_addr == 0 && module.segment_count == 0, "unmapped address reported module information");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
