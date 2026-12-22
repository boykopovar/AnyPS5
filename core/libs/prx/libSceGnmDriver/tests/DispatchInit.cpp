#include "prx/libSceGnmDriver/include/Api.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr std::uint32_t Untouched = 0xdeadbeefu;

void Require(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("Gnm dispatch default state: " + what);
}

constexpr std::uint32_t Header(std::uint32_t opcode, std::uint32_t bodyWords) {
    return 0xc0000000u | ((bodyWords - 1) << 16) | (opcode << 8);
}

bool WholePackets(const std::uint32_t* words, std::size_t count) {
    std::size_t at = 0;
    while (at < count) {
        if ((words[at] >> 30) != 3) return false;
        at += ((words[at] >> 16) & 0x3fffu) + 2;
    }
    return at == count;
}

class StraddlingBuffer {
public:
    static constexpr std::size_t Half = 0x10000;
    StraddlingBuffer() {
#ifdef _WIN32
        base_ = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, Half * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        DWORD previous = 0;
        if (!base_ || !VirtualProtect(base_ + Half, Half, PAGE_NOACCESS, &previous)) throw std::runtime_error("could not map a straddling buffer");
#else
        void* mapped = mmap(nullptr, Half * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped == MAP_FAILED) throw std::runtime_error("could not map a straddling buffer");
        base_ = static_cast<std::uint8_t*>(mapped);
        if (mprotect(base_ + Half, Half, PROT_NONE) != 0) throw std::runtime_error("could not protect a straddling buffer");
#endif
    }
    ~StraddlingBuffer() {
#ifdef _WIN32
        VirtualFree(base_, 0, MEM_RELEASE);
#else
        munmap(base_, Half * 2);
#endif
    }
    StraddlingBuffer(const StraddlingBuffer&) = delete;
    StraddlingBuffer& operator=(const StraddlingBuffer&) = delete;
    std::uint32_t* Words(std::size_t writable) {
        auto* words = reinterpret_cast<std::uint32_t*>(base_ + Half) - writable;
        for (std::size_t i = 0; i < writable; ++i) words[i] = Untouched;
        return words;
    }
    static bool UntouchedWords(const std::uint32_t* words, std::size_t writable) {
        for (std::size_t i = 0; i < writable; ++i)
            if (words[i] != Untouched) return false;
        return true;
    }

private:
    std::uint8_t* base_ = nullptr;
};

void TestDispatchInit() {
    std::array<std::uint32_t, 0x102> words{};
    words.fill(Untouched);
    Require(sceGnmDispatchInitDefaultHardwareState(words.data() + 1, 0xff) == 0, "a short buffer was accepted");
    Require(words.front() == Untouched && words[1] == Untouched && words.back() == Untouched, "a short buffer was written");
    Require(sceGnmDispatchInitDefaultHardwareState(nullptr, 0x100) == static_cast<std::uint32_t>(-1), "a null buffer was accepted");
    Require(sceGnmDispatchInitDefaultHardwareState(reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10}), 0x100) == static_cast<std::uint32_t>(-1), "an unwritable buffer was accepted");
    {
        StraddlingBuffer straddling;
        auto* partial = straddling.Words(0x40);
        Require(sceGnmDispatchInitDefaultHardwareState(partial, 0x100) == static_cast<std::uint32_t>(-1), "a partly unwritable buffer was accepted");
        Require(StraddlingBuffer::UntouchedWords(partial, 0x40), "a partly unwritable buffer was written");
    }
    Require(sceGnmDispatchInitDefaultHardwareState(words.data() + 1, 0x100) == 0x100, "the state is not 256 dwords");
    Require(words.front() == Untouched && words.back() == Untouched, "the state wrote outside its 256 dwords");
    const auto* cmd = words.data() + 1;
    Require(cmd[0] == (Header(0x76, 2) | 2u) && cmd[1] == 0x216 && cmd[2] == 0xffffffffu, "the state does not start with a compute SET_SH_REG");
    Require(WholePackets(cmd, 0x100), "the state is not whole PM4 packets");
    words.fill(Untouched);
    Require(sceGnmDispatchInitDefaultHardwareState(words.data() + 1, 0x101) == 0x100, "a longer buffer did not get 256 dwords");
    Require(words.back() == Untouched, "a longer buffer was written past 256 dwords");
}

}

int main() {
    try {
        TestDispatchInit();
        std::puts("gnm dispatch default state tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
