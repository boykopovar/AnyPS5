#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {

using AgcDriver::Graphics::DccKeys;
using AgcDriver::Graphics::ReadDccKeys;
using AgcDriver::Graphics::Require;

constexpr std::size_t Block = 65536;

void* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the watched block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    Require(AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uint64_t>(block), bytes), "the test block is not watched");
    return block;
}

void Run() {
    auto* keys = static_cast<std::uint8_t*>(AllocateWatched(Block));
    const auto address = reinterpret_cast<std::uint64_t>(keys);
    for (const auto& [key, expected] : {std::pair{std::uint8_t{0xff}, DccKeys::Uncompressed}, std::pair{std::uint8_t{0x00}, DccKeys::Clear0000}, std::pair{std::uint8_t{0x40}, DccKeys::Clear0001}}) {
        for (const std::size_t count : {1u, 2u, 7u, 8u, 9u, 31u, 32u, 33u, 63u, 64u, 65u, 127u, 128u, 129u, 4097u}) {
            std::memset(keys, key, Block);
            Require(ReadDccKeys(address, count * 256u) == expected, "a surface whose keys are all one code does not read as that code");
            for (std::size_t flip = 0; flip < count; ++flip) {
                if (count > 129u && flip % 61u != 0u && flip + 1u < count) continue;
                keys[flip] ^= 0x01;
                Require(ReadDccKeys(address, count * 256u) == DccKeys::Mixed, "a surface with one differing key anywhere in its range does not read as mixed");
                keys[flip] ^= 0x01;
            }
            keys[count] ^= 0x01;
            Require(ReadDccKeys(address, count * 256u) == expected, "a key past the range changed what the range reads as");
        }
    }
}

}

int main() {
    try {
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("guest memory is not write-watched here: the key scan is not exercised");
            return VulkanTestSkipped;
        }
        Run();
        std::puts("dcc key scan tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
