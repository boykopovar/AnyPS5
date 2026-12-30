#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <source_location>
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

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "getnameinfo guest access check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireGuestFault(TAction action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return;
    }
    Require(false);
}

class Pages {
public:
    Pages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
        DWORD previous;
        Require(VirtualProtect(data + size, size, PAGE_NOACCESS, &previous));
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        data = static_cast<char*>(mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(data != MAP_FAILED);
        Require(mprotect(data + size, size, PROT_NONE) == 0);
#endif
    }

    ~Pages() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size * 2);
#endif
    }

    char* End(std::size_t bytes = 0) { return data + size - bytes; }

    void ReadOnly() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(data, size, PAGE_READONLY, &previous));
#else
        Require(mprotect(data, size, PROT_READ) == 0);
#endif
    }

private:
    char* data = nullptr;
    std::size_t size = 0;
};

void FillLoopback(unsigned char* address) {
    const std::array<unsigned char, 16> v4{16, 2, 0x6d, 0x06, 127, 0, 0, 1};
    std::memcpy(address, v4.data(), v4.size());
}

}

int main() {
    Pages addresses;
    Pages hosts;
    Pages services;
    auto* mapped = reinterpret_cast<unsigned char*>(addresses.End(16));
    FillLoopback(mapped);
    addresses.ReadOnly();

    char host[128];
    char service[32];
    std::memset(host, 'H', sizeof(host));
    std::memset(service, 'S', sizeof(service));
    Require(getnameinfo_nid_postfix(mapped, 16, host, sizeof(host), service, sizeof(service), 10) == 0);
    Require(std::strcmp(host, "127.0.0.1") == 0 && std::strcmp(service, "27910") == 0);

    auto* edge = addresses.End(1);
    RequireGuestFault([&] { getnameinfo_nid_postfix(edge, 16, host, sizeof(host), nullptr, 0, 10); });
    RequireGuestFault([&] { getnameinfo_nid_postfix(addresses.End(), 16, host, sizeof(host), nullptr, 0, 10); });
    RequireGuestFault([&] {
        getnameinfo_nid_postfix(mapped, 16, hosts.End(), 16, nullptr, 0, 10);
    });
    RequireGuestFault([&] {
        getnameinfo_nid_postfix(mapped, 16, host, sizeof(host), services.End(), 8, 10);
    });

    auto* readOnlyHost = hosts.End(16);
    std::memset(readOnlyHost, 'H', 16);
    hosts.ReadOnly();
    RequireGuestFault([&] {
        getnameinfo_nid_postfix(mapped, 16, readOnlyHost, 16, nullptr, 0, 10);
    });
    Require(std::memcmp(readOnlyHost, "HHHHHHHHHHHHHHHH", 16) == 0);

    auto* readOnlyService = services.End(8);
    std::memset(readOnlyService, 'S', 8);
    services.ReadOnly();
    std::memset(host, 'H', sizeof(host));
    RequireGuestFault([&] {
        getnameinfo_nid_postfix(mapped, 16, host, sizeof(host), readOnlyService, 8, 10);
    });
    Require(std::all_of(std::begin(host), std::end(host), [](char value) { return value == 'H'; }));
    Require(std::memcmp(readOnlyService, "SSSSSSSS", 8) == 0);

    Pages localPages;
    auto* local = reinterpret_cast<unsigned char*>(localPages.End(8));
    const unsigned char unixAddress[]{8, 1, '/', 'v', 'a', 'r', '/', 's'};
    std::memcpy(local, unixAddress, sizeof(unixAddress));
    localPages.ReadOnly();
    std::memset(host, 'H', sizeof(host));
    Require(getnameinfo_nid_postfix(local, 8, host, sizeof(host), nullptr, 0, 0) == 0);
    Require(std::strcmp(host, "/var/s") == 0);
    RequireGuestFault([&] { getnameinfo_nid_postfix(local, 8, hosts.End(), 16, nullptr, 0, 0); });
    unsigned char shortLocal[]{1, 1, '/'};
    std::memset(host, 'H', sizeof(host));
    Require(getnameinfo_nid_postfix(shortLocal, 3, host, 1026, nullptr, 0, 0) == 0);
    Require(host[0] == 'H');

    Pages linkPages;
    auto* link = reinterpret_cast<unsigned char*>(linkPages.End(9));
    const unsigned char linkAddress[]{9, 18, 7, 0, 0, 0, 0, 0, 0};
    std::memcpy(link, linkAddress, sizeof(linkAddress));
    linkPages.ReadOnly();
    std::memset(host, 'H', sizeof(host));
    Require(getnameinfo_nid_postfix(link, 9, host, sizeof(host), nullptr, 0, 0) == 0);
    Require(std::strcmp(host, "link#7") == 0);
    RequireGuestFault([&] { getnameinfo_nid_postfix(linkPages.End(), 9, host, sizeof(host), nullptr, 0, 0); });
    unsigned char emptyHex[]{9, 18, 7, 0, 6, 0, 0, 1, 0};
    std::memset(host, 'H', sizeof(host));
    errno = 0;
    Require(getnameinfo_nid_postfix(emptyHex, 9, host, (std::size_t{1} << 31) + 1, nullptr, 0, 0) == 0);
    Require(host[0] == '\0' && host[1] == 'H' && errno == 0);

    Require(getnameinfo_nid_postfix(nullptr, 16, host, sizeof(host), nullptr, 0, 10) == 4);
    std::puts("getnameinfo guest access tests passed");
}
