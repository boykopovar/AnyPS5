#include "prx/libSceIpmi/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libSceIpmi config estimator: %s\n", message);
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

}

int main() {
    alignas(8) unsigned char config[0x40];
    std::memset(config, 0, sizeof(config));

    Require(_ZN4IPMI7Session6Config25estimateSessionMemorySizeEv(config) == 0, "Session::Config size is zero");
    Require(_ZN4IPMI6Client6Config24estimateClientMemorySizeEv(config) == 0x1000, "Client::Config size is 0x1000");

    const std::uint64_t first[] = {0x200, 0x300};
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(first) == 0x400, "Server::Config takes the larger first value");
    const std::uint64_t second[] = {0x500, 0x100};
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(second) == 0x600, "Server::Config takes the larger second value");
    errno = 71;
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(first) == 0x400 && errno == 71, "Server::Config changed errno on a readable record");
    errno = 71;
    Require(Faults([] { _ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(nullptr); }) && errno == 71,
            "Server::Config accepted a null record");
    errno = 71;
    Require(Faults([] { _ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(reinterpret_cast<const void*>(0x10)); }) && errno == 71,
            "Server::Config accepted an unreadable record");
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr, "could not map a guarded record");
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0, "could not guard the record page");
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0, "could not query the page size");
    const auto page = static_cast<std::size_t>(pageSize);
    void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED, "could not map a guarded record");
    auto* memory = static_cast<unsigned char*>(mapping);
    Require(mprotect(memory + page, page, PROT_NONE) == 0, "could not guard the record page");
#endif
    auto* exact = reinterpret_cast<std::uint64_t*>(memory + page - sizeof(std::uint64_t) * 2);
    exact[0] = 0x500;
    exact[1] = 0x100;
    errno = 71;
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(exact) == 0x600 && errno == 71,
            "Server::Config rejected a record ending at a guard page");
    errno = 71;
    Require(Faults([&] { _ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(memory + page - sizeof(std::uint64_t)); }) && errno == 71,
            "Server::Config accepted a record crossing a guard page");
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0, "could not release the guarded record");
#else
    Require(munmap(memory, page * 2) == 0, "could not release the guarded record");
#endif

    alignas(8) unsigned char object[0x40];
    std::memset(object, 0x5a, sizeof(object));
    Require(_ZN4IPMI4impl10ClientImpl12tryGetResultEjPiPvPmm(object, 0, nullptr, nullptr, nullptr, 0) == 0,
            "ClientImpl::tryGetResult returns zero");
    Require(_ZN4IPMI4impl10ClientImpl17invokeAsyncMethodEjPKvmPjPKNS_6Client12EventNotifeeE(object, 0, nullptr, 0, nullptr, nullptr) == 0,
            "ClientImpl::invokeAsyncMethod returns zero");
    Require(_ZN4IPMI4impl11SessionImpl11tryDispatchEPvm(object, nullptr, 0) == 0, "SessionImpl::tryDispatch returns zero");
    for (std::size_t index = 0; index < sizeof(object); ++index) {
        Require(object[index] == 0x5a, "the query leaves the object untouched");
    }

    std::uint64_t above32Bits[] = {0xffffff80, 0};
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(above32Bits) == 0x100000080,
            "Server::Config preserves a first estimate above 32 bits");
    Require(above32Bits[0] == 0xffffff80 && above32Bits[1] == 0,
            "Server::Config changed the first input counts");
    std::uint64_t reversedAbove32Bits[] = {0, 0xffffff80};
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(reversedAbove32Bits) == 0x100000080,
            "Server::Config preserves a second estimate above 32 bits");
    Require(reversedAbove32Bits[0] == 0 && reversedAbove32Bits[1] == 0xffffff80,
            "Server::Config changed the reversed input counts");
    std::uint64_t equalAbove32Bits[] = {0x100000001, 0x100000001};
    Require(_ZNK4IPMI6Server6Config29estimateTempWorkingMemorySizeEv(equalAbove32Bits) == 0x100000101,
            "Server::Config adds its overhead to equal 64-bit counts");
    Require(equalAbove32Bits[0] == 0x100000001 && equalAbove32Bits[1] == 0x100000001,
            "Server::Config changed equal input counts");

    std::puts("libSceIpmi config estimator checks passed");
    return 0;
}
