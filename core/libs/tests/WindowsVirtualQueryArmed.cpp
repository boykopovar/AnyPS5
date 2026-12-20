#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <windows.h>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

int Protection(const void* address) {
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0, "the kernel query refused host memory");
    return info.protection;
}

}

int main() {
    try {
        constexpr std::size_t Page = 4096;
        constexpr std::size_t Block = 65536;
        auto* writable = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
        Require(writable != nullptr, "cannot allocate the test pages in the guest arena");
        GuestArena::GuestArenaCommit_nid_postfix(writable, Block, PAGE_READWRITE, Block);
        struct Release {
            std::uint8_t* base;
            ~Release() { GuestArena::GuestArenaRelease_nid_postfix(base, 65536); }
        } release{writable};
        auto* readOnly = writable + Block / 2;
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(readOnly), Page, PAGE_READONLY);
        Require((Protection(writable) & 2) != 0, "an unarmed read-write page reads as not writable");
        if (GuestWriteWatch::GuestWriteWatchArmWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(writable), Page) == 0u) {
            std::puts("virtual query of armed pages: skipped, write traps are unavailable");
            return 77;
        }
        Require((Protection(writable) & 2) != 0, "an armed page reads as not writable to the title's protection query");
        Require((Protection(readOnly) & 2) == 0, "a read-only page that is not armed reads as writable to the title's protection query");
        writable[16] = 1;
        Require((Protection(writable) & 2) != 0, "a fired page reads as not writable to the title's protection query");
        std::puts("virtual query of armed pages passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
