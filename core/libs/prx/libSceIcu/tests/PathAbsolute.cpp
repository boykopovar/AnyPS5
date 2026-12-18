#include "prx/libSceIcu/libSceIcu.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(std::is_same_v<decltype(&uprv_pathIsAbsolute_nid_postfix), std::int8_t (APS5_VABI*)(const char*)>);

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU absolute path check failed at line %u\n", location.line());
    std::abort();
}

void Check(const char* path, bool expected) {
    errno = 73;
    Require(uprv_pathIsAbsolute_nid_postfix(path) == expected);
    Require(errno == 73);
}

}

int main() {
    Check(nullptr, false);
    for (const char* path : {"", "relative", ".", "../app0", "C:", "C:/app0", "\\app0", "\\\\server"})
        Check(path, false);
    for (const char* path : {"/", "//", "/app0", "/../app0"}) Check(path, true);
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    auto* memory = static_cast<char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous));
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* memory = static_cast<char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    memory[page - 1] = '/';
    Check(memory + page - 1, true);
    memory[page - 1] = 'a';
    Check(memory + page - 1, false);
    errno = 73;
    try {
        uprv_pathIsAbsolute_nid_postfix(memory + page);
        Require(false);
    } catch (const std::invalid_argument&) {
        Require(errno == 73);
    }
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE));
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}
