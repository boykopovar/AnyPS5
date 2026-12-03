#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace GM = AgcDriver::GuestMemory;

constexpr std::size_t Pages = 96;

enum class State : std::uint8_t { ReadWrite, ReadOnly, None };

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Random {
    std::uint64_t state;
    std::uint64_t Next() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
    std::uint64_t Below(std::uint64_t bound) { return Next() % bound; }
};

bool Throws(const std::byte* pointer, std::size_t bytes, std::size_t alignment, bool writable) {
    try {
        GM::CheckRange(pointer, bytes, alignment, writable);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void Apply(std::byte* guest, std::array<State, Pages>& states, std::size_t page, std::size_t pageBytes, State state) {
    const bool readable = state != State::None;
    const bool writable = state == State::ReadWrite;
    GuestAllocations::Mutation mutation;
    mutation.Protect(guest + page * pageBytes, pageBytes, readable, writable, false, [&] {
#ifdef _WIN32
        const DWORD protection = writable ? PAGE_READWRITE : readable ? PAGE_READONLY : PAGE_NOACCESS;
        DWORD previous = 0;
        Require(VirtualProtect(guest + page * pageBytes, pageBytes, protection, &previous) != 0, "cannot protect a test page");
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(guest + page * pageBytes), pageBytes, protection);
#else
        const int protection = writable ? (PROT_READ | PROT_WRITE) : readable ? PROT_READ : PROT_NONE;
        Require(mprotect(guest + page * pageBytes, pageBytes, protection) == 0, "cannot protect a test page");
#endif
    });
    states[page] = state;
}

bool Expected(const std::array<State, Pages>& states, std::size_t first, std::size_t last, bool writable) {
    for (auto page = first; page <= last; ++page) {
        if (states[page] == State::None || (writable && states[page] != State::ReadWrite)) return false;
    }
    return true;
}

void PageStatesAgree() {
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const auto pageBytes = static_cast<std::size_t>(system.dwPageSize);
#else
    const auto hostPage = sysconf(_SC_PAGESIZE);
    Require(hostPage > 0, "cannot query the host page size");
    const auto pageBytes = static_cast<std::size_t>(hostPage);
#endif
    const std::size_t total = Pages * pageBytes;
    auto* guest = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(total, 16 * pageBytes));
    Require(guest != nullptr, "no arena for the page access test");
#ifdef _WIN32
    GuestArena::GuestArenaCommit_nid_postfix(guest, total, PAGE_READWRITE, total);
#else
    Require(mmap(guest, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == guest, "cannot map the page access test pages");
#endif
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(guest, total, true, true, true);
    }
    std::array<State, Pages> states{};
    states.fill(State::ReadWrite);
    Random random{0x9e3779b97f4a7c15ull};
    std::uint64_t accessibleTrue = 0, accessibleFalse = 0, writableFalse = 0;
    for (std::uint64_t step = 0; step < 150000; ++step) {
        if (step % 600 == 0) {
            const auto mix = random.Below(4);
            for (std::size_t page = 0; page < Pages; ++page) {
                const auto roll = random.Below(16);
                const State state = mix == 0 ? State::ReadWrite : roll < (mix == 1 ? 1u : 3u) ? State::None : roll < 6 ? State::ReadOnly : State::ReadWrite;
                if (state != states[page]) Apply(guest, states, page, pageBytes, state);
            }
        } else if (step % 97 == 0) {
            Apply(guest, states, random.Below(Pages), pageBytes, static_cast<State>(random.Below(3)));
        }
        const auto kind = random.Below(8);
        const auto firstPage = random.Below(Pages);
        const auto offset = kind == 0 ? pageBytes - 1 - random.Below(8) : random.Below(pageBytes);
        const auto begin = firstPage * pageBytes + offset;
        const auto longest = std::min<std::uint64_t>(total - begin, kind < 4 ? 2 * pageBytes : kind < 7 ? 24 * pageBytes : total);
        const auto bytes = static_cast<std::size_t>(kind == 7 ? longest : 1 + random.Below(longest));
        const bool writable = random.Below(2) != 0;
        const auto last = (begin + bytes - 1) / pageBytes;
        const bool expected = Expected(states, begin / pageBytes, last, writable);
        const auto* pointer = guest + begin;
        Require(GM::Accessible(pointer, bytes, writable) == expected, "Accessible disagrees with the page protections at step " + std::to_string(step));
        Require(Throws(pointer, bytes, 1, writable) == !expected, "CheckRange disagrees with the page protections at step " + std::to_string(step));
        if (expected) ++accessibleTrue;
        else ++accessibleFalse;
        if (!writable && !Expected(states, begin / pageBytes, last, true)) ++writableFalse;
    }
    Require(GM::Accessible(guest, 0, true) && GM::Accessible(guest + 5, 0), "a zero byte range is not accessible");
    Require(!GM::Accessible(nullptr, 1) && !GM::Accessible(guest, ~std::size_t{0}), "a null or overflowing range is accessible");
    Require(Throws(guest + 1, 4, 4, false) && Throws(nullptr, 4, 1, false) && Throws(guest, 4, 0, false), "CheckRange accepts a misaligned, null or zero aligned address");
    Require(accessibleTrue > 20000 && accessibleFalse > 20000 && writableFalse > 5000, "the page access test did not cover enough accessible, inaccessible and read-only ranges");
}

}

int main() {
    try {
        PageStatesAgree();
        std::cout << "Accessible and CheckRange agreed with the page protections for every query\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
