#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
#include <windows.h>

namespace {

constexpr std::size_t Block = 0x10000;
constexpr std::size_t HostPage = 0x1000;
constexpr std::int64_t DirectMemoryEnd = 0x300000000;
constexpr int ReadOnly = 1;
constexpr int ReadWrite = 3;

using ProtectPages = BOOL(WINAPI*)(void*, SIZE_T, DWORD, DWORD*);

ProtectPages hostProtect = nullptr;
const volatile std::uint32_t* collectedBeside = nullptr;
bool collectFailed = false;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

volatile std::uint32_t* MapBlock(std::uint32_t addresses) {
    std::int64_t physical = 0;
    void* mapping = nullptr;
    Require(sceKernelAllocateDirectMemory(0, DirectMemoryEnd, Block, Block, 0, &physical) == 0, "cannot allocate direct memory");
    for (std::uint32_t address = 0; address < addresses; ++address) {
        mapping = nullptr;
        Require(sceKernelMapDirectMemory(&mapping, Block, ReadWrite, 0, physical, Block) == 0, "cannot map direct memory");
    }
    return static_cast<volatile std::uint32_t*>(mapping);
}

bool Written(const volatile std::uint32_t* block) {
    std::array<void*, Block / HostPage> pages{};
    std::size_t count = pages.size();
    if (!GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(block), Block, pages.data(), &count, true)) collectFailed = true;
    return count != 0;
}

BOOL WINAPI CollectThenProtect(void* address, SIZE_T bytes, DWORD protection, DWORD* previous) {
    if (collectedBeside != nullptr) std::thread([] { Written(collectedBeside); }).join();
    return hostProtect(address, bytes, protection, previous);
}

void CollectBeforeProtectionCallsOf(const char* library) {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(library));
    const auto protect = reinterpret_cast<std::uintptr_t>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "VirtualProtect"));
    Require(base != 0 && protect != 0, "cannot find the library or VirtualProtect");
    hostProtect = reinterpret_cast<ProtectPages>(protect);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* imports = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; imports->Name != 0; ++imports) {
        for (auto* slot = reinterpret_cast<std::uintptr_t*>(base + imports->FirstThunk); *slot != 0; ++slot) {
            if (*slot != protect) continue;
            DWORD previous = 0;
            Require(hostProtect(slot, sizeof(*slot), PAGE_READWRITE, &previous) != 0, "cannot open the library's imports");
            *slot = reinterpret_cast<std::uintptr_t>(&CollectThenProtect);
            return;
        }
    }
    throw std::runtime_error("the library does not import VirtualProtect");
}

void Protect(volatile std::uint32_t* block, int protection) {
    Require(sceKernelMprotect(const_cast<std::uint32_t*>(block), Block, protection) == 0, "cannot protect direct memory");
}

void TestBlock(std::uint32_t addresses) {
    const std::string kind = "direct memory with " + std::to_string(addresses) + (addresses == 1u ? " address" : " addresses");
    volatile std::uint32_t* const block = MapBlock(addresses);
    block[0] = 1;
    Require(Written(block), "a store to new " + kind + " was not collected");
    Require(!Written(block), "a second collect of " + kind + " reported a store again");
    for (const bool beside : {false, true}) {
        Protect(block, ReadOnly);
        collectedBeside = beside ? block : nullptr;
        Protect(block, ReadWrite);
        collectedBeside = nullptr;
        Written(block);
        block[0] = 2;
        Require(Written(block), "a store to " + kind + " after sceKernelMprotect " + (beside ? "beside" : "without") + " a collect on another thread was not collected");
    }
    Require(!collectFailed, "cannot collect the writes to " + kind);
}

}

int main() {
    try {
        CollectBeforeProtectionCallsOf("libkernel.prx");
        for (const std::uint32_t addresses : {1u, 2u}) TestBlock(addresses);
        std::puts("windows mprotect write watch tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
