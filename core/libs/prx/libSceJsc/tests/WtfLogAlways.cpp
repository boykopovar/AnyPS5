#include "prx/libSceJsc/include/WtfAssertionsExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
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

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTFLogAlwaysV check failed at line %d\n", line);
        std::exit(1);
    }
}

#define Require(value) Check((value), __LINE__)

constexpr std::uint32_t NoGeneralRegisters = 48;
constexpr std::uint32_t NoVectorRegisters = 176;

struct Arguments {
    std::uint64_t slots[4]{};
    unsigned char registers[176]{};

    VaList List() {
        return VaList{NoGeneralRegisters, NoVectorRegisters, slots, registers};
    }
};

void Log(const char* format, Arguments arguments = {}) {
    VaList list = arguments.List();
    WTFLogAlwaysV(format, &list);
}

int PrintToStandardError() {
    Arguments numbers;
    numbers.slots[0] = 41;
    numbers.slots[1] = reinterpret_cast<std::uint64_t>("text");
    Log("first %d %s", numbers);
    Log("second\n");
    Log("");
    Arguments name;
    name.slots[0] = reinterpret_cast<std::uint64_t>("third");
    name.slots[1] = static_cast<std::uint64_t>(-7);
    Log("%s %d\n", name);
    const std::string longFormat = std::string(5000, 'x') + "!";
    Log(longFormat.c_str());
    Log("100%% done");
    Log("end");
    fflush_nid_postfix(&_Stderr_nid_postfix);
    return 0;
}

void TestNullFormat() {
    Arguments arguments;
    VaList list = arguments.List();
    bool thrown = false;
    try {
        WTFLogAlwaysV(nullptr, &list);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

template <typename TAction>
void RequireInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

void TestGuardedPointers() {
    GuardedPages pages;
    Arguments arguments;
    VaList list = arguments.List();
    auto* guardFormat = reinterpret_cast<const char*>(pages.Guard());
    auto* guardArgs = reinterpret_cast<VaList*>(pages.Guard());
    auto* roArgs = reinterpret_cast<VaList*>(pages.ReadOnly());
    auto* straddlingArgs = reinterpret_cast<VaList*>(pages.Guard() - sizeof(std::uint32_t));
    unsigned char* unterminated = pages.Guard() - 4;
    std::memcpy(unterminated, "log!", 4);

    errno = EAGAIN;
    RequireInvalidArgument([&] { WTFLogAlwaysV(guardFormat, &list); });
    RequireInvalidArgument([&] { WTFLogAlwaysV(reinterpret_cast<const char*>(unterminated), &list); });
    RequireInvalidArgument([&] { WTFLogAlwaysV("ok\n", guardArgs); });
    RequireInvalidArgument([&] { WTFLogAlwaysV("ok\n", roArgs); });
    RequireInvalidArgument([&] { WTFLogAlwaysV("ok\n", straddlingArgs); });
    Require(errno == EAGAIN);

    unsigned char* boundaryFormat = pages.Guard() - 4;
    std::memcpy(boundaryFormat, "ok\n", 4);
    WTFLogAlwaysV(reinterpret_cast<const char*>(boundaryFormat), &list);
    Require(errno == EAGAIN);
}

}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "stderr") == 0) return PrintToStandardError();
    TestNullFormat();
    TestGuardedPointers();
    return 0;
}
