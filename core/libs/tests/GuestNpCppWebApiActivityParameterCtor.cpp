#include "prx/libSceNpCppWebApi/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::size_t ParameterBytes = 0x10;
constexpr std::size_t BaseOffset = 0x00;
constexpr std::size_t StateOffset = 0x08;
constexpr unsigned char FillByte = 0xA5;
constexpr auto UnmappedAddress = static_cast<std::uintptr_t>(0x10);

void Require(bool value, std::source_location at = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "NpCppWebApi activity parameter constructor check failed at line %u\n", at.line());
    std::abort();
}

template <typename TAction>
bool Faults(TAction&& action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

std::uint8_t* MapPages(std::size_t bytes, bool writable) {
#ifdef _WIN32
    const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, protection));
#else
    const int protection = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void* memory = mmap(nullptr, bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(memory);
#endif
}

void UnmapPages(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

bool ProtectReadOnly(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_READONLY, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_READ) == 0;
#endif
}

bool ProtectNone(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_NOACCESS, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_NONE) == 0;
#endif
}

template <typename TValue>
TValue Load(const void* object, std::size_t offset) {
    TValue value;
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

void RequireCleared(const void* object) {
    Require(Load<void*>(object, BaseOffset) == nullptr);
    Require(Load<void*>(object, StateOffset) == nullptr);
}

void RequireUnchanged(const void* object, std::size_t bytes, unsigned char expected) {
    const auto* values = static_cast<const unsigned char*>(object);
    for (std::size_t index = 0; index < bytes; ++index) {
        Require(values[index] == expected);
    }
}

using Constructor = int APS5_VABI (*)(void*);

void CheckValid(Constructor construct) {
    alignas(8) std::array<unsigned char, ParameterBytes + 0x10> storage{};
    storage.fill(FillByte);
    errno = 71;
    Require(construct(storage.data()) == 0);
    Require(errno == 71);
    RequireCleared(storage.data());
    for (std::size_t index = ParameterBytes; index < storage.size(); ++index) {
        Require(storage[index] == FillByte);
    }
}

void CheckNull(Constructor construct) {
    errno = 71;
    Require(Faults([&] { construct(nullptr); }));
    Require(errno == 71);
}

void CheckUnmapped(Constructor construct) {
    auto* unmapped = reinterpret_cast<void*>(UnmappedAddress);
    errno = 71;
    Require(Faults([&] { construct(unmapped); }));
    Require(errno == 71);
}

void CheckReadOnly(Constructor construct) {
    const std::size_t page = PageBytes();
    std::uint8_t* memory = MapPages(page, true);
    Require(memory != nullptr);
    std::memset(memory, FillByte, page);
    Require(ProtectReadOnly(memory, page));
    errno = 71;
    Require(Faults([&] { construct(memory); }));
    Require(errno == 71);
    RequireUnchanged(memory, ParameterBytes, FillByte);
    UnmapPages(memory, page);
}

void CheckStraddle(Constructor construct) {
    const std::size_t page = PageBytes();
    std::uint8_t* memory = MapPages(page * 2, true);
    Require(memory != nullptr);
    Require(ProtectNone(memory + page, page));
    constexpr std::size_t PrefixBytes = ParameterBytes / 2;
    std::uint8_t* straddling = memory + page - PrefixBytes;
    std::memset(straddling, FillByte, PrefixBytes);
    errno = 71;
    Require(Faults([&] { construct(straddling); }));
    Require(errno == 71);
    RequireUnchanged(straddling, PrefixBytes, FillByte);
    UnmapPages(memory, page * 2);
}

void CheckConstructor(Constructor construct) {
    CheckValid(construct);
    CheckNull(construct);
    CheckUnmapped(construct);
    CheckReadOnly(construct);
    CheckStraddle(construct);
}

}

int main() {
    CheckConstructor(&_ZN3sce2Np9CppWebApi10Activities2V114UserActivities11ActivityApi28ParameterToGetUserActivitiesC1Ev);
    CheckConstructor(&_ZN3sce2Np9CppWebApi10Activities2V114UserActivities11ActivityApi28ParameterToGetUserActivitiesC2Ev);
    std::puts("NpCppWebApi activity parameter constructor guest pointer tests passed");
    return 0;
}
