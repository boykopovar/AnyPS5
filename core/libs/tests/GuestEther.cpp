#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void RequireAt(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "ether check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(condition) RequireAt((condition), __LINE__)

template<typename Action> static void RequireFaultAt(Action action, int line) {
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    RequireAt(faulted, line);
}
#define RequireFault(action) RequireFaultAt([&] { action; }, __LINE__)

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

struct MappedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t totalBytes = 0;

    explicit MappedPages(std::size_t count) : pageSize(PageSize()), totalBytes(pageSize * count) {
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
#else
        void* mapped = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~MappedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, totalBytes);
#endif
    }

    void ProtectPage(std::size_t pageIndex, bool allowRead, bool allowWrite) {
        unsigned char* target = base + pageIndex * pageSize;
#ifdef _WIN32
        DWORD protection = PAGE_NOACCESS;
        if (allowRead && allowWrite) protection = PAGE_READWRITE;
        else if (allowRead) protection = PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(target, pageSize, protection, &previous) != 0);
#else
        int protection = PROT_NONE;
        if (allowRead) protection |= PROT_READ;
        if (allowWrite) protection |= PROT_WRITE;
        Require(mprotect(target, pageSize, protection) == 0);
#endif
    }
};

static void ExpectOctets(const EtherAddress* address, const std::uint8_t (&expected)[6]) {
    Require(address != nullptr);
    Require(std::memcmp(address->octet, expected, sizeof(expected)) == 0);
}

int main() {
    const std::uint8_t mac[6] = {0x00, 0x11, 0x22, 0xaa, 0xbb, 0xcc};
    const EtherAddress* parsed = ether_aton_nid_postfix("00:11:22:aa:bb:cc");
    ExpectOctets(parsed, mac);
    Require(std::strcmp(ether_ntoa_nid_postfix(parsed), "00:11:22:aa:bb:cc") == 0);

    const std::uint8_t sparse[6] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05};
    ExpectOctets(ether_aton_nid_postfix("0:1:2:3:4:5"), sparse);

    const EtherAddress upper{{0x01, 0x0f, 0xa0, 0xff, 0x10, 0x00}};
    Require(std::strcmp(ether_ntoa_nid_postfix(&upper), "01:0f:a0:ff:10:00") == 0);

    Require(ether_aton_nid_postfix("00:11:22:33:44") == nullptr);
    Require(ether_aton_nid_postfix("zz:00:00:00:00:00") == nullptr);
    Require(ether_aton_nid_postfix(nullptr) == nullptr);
    Require(ether_ntoa_nid_postfix(nullptr) == nullptr);

    const std::uint8_t truncated[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    ExpectOctets(ether_aton_nid_postfix("100:0:0:0:0:0"), truncated);

    const std::uint8_t prefixed[6] = {0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    ExpectOctets(ether_aton_nid_postfix("  0x0a:0X0b:c:d:e:f"), prefixed);

    const std::uint8_t negativeOne[6] = {0xff, 0x00, 0x00, 0x00, 0x00, 0x00};
    ExpectOctets(ether_aton_nid_postfix("100000000:0:0:0:0:0"), truncated);
    ExpectOctets(ether_aton_nid_postfix("-1:0:0:0:0:0"), negativeOne);
    ExpectOctets(ether_aton_nid_postfix("-fffffffffffffffff:0:0:0:0:0"), negativeOne);

    MappedPages pages(2);
    pages.ProtectPage(1, false, false);

    *__error_nid_postfix() = 77;
    RequireFault(ether_ntoa_nid_postfix(reinterpret_cast<const EtherAddress*>(pages.base + pages.pageSize)));
    Require(*__error_nid_postfix() == 77);

    auto* straddling = reinterpret_cast<EtherAddress*>(pages.base + pages.pageSize - 3);
    straddling->octet[0] = 0x10;
    straddling->octet[1] = 0x20;
    straddling->octet[2] = 0x30;
    *__error_nid_postfix() = 78;
    RequireFault(ether_ntoa_nid_postfix(straddling));
    Require(*__error_nid_postfix() == 78);

    auto* exactAddress = reinterpret_cast<EtherAddress*>(pages.base + pages.pageSize - sizeof(EtherAddress));
    *exactAddress = upper;
    *__error_nid_postfix() = 79;
    Require(std::strcmp(ether_ntoa_nid_postfix(exactAddress), "01:0f:a0:ff:10:00") == 0);
    Require(*__error_nid_postfix() == 79);

    *__error_nid_postfix() = 80;
    RequireFault(ether_aton_nid_postfix(reinterpret_cast<const char*>(pages.base + pages.pageSize)));
    Require(*__error_nid_postfix() == 80);

    constexpr char sampleText[] = "00:11:22:aa:bb:cc";
    auto* exactText = reinterpret_cast<char*>(pages.base + pages.pageSize - sizeof(sampleText));
    std::memcpy(exactText, sampleText, sizeof(sampleText));
    *__error_nid_postfix() = 81;
    ExpectOctets(ether_aton_nid_postfix(exactText), mac);
    Require(*__error_nid_postfix() == 81);

    constexpr char spaceTerminatedText[] = "00:11:22:aa:bb:cc ";
    auto* spaceTerminated = reinterpret_cast<char*>(pages.base + pages.pageSize - (sizeof(spaceTerminatedText) - 1));
    std::memcpy(spaceTerminated, spaceTerminatedText, sizeof(spaceTerminatedText) - 1);
    *__error_nid_postfix() = 83;
    ExpectOctets(ether_aton_nid_postfix(spaceTerminated), mac);
    Require(*__error_nid_postfix() == 83);

    MappedPages boundedPages(3);
    std::memset(boundedPages.base, ' ', boundedPages.pageSize * 2);
    boundedPages.ProtectPage(2, false, false);
    *__error_nid_postfix() = 84;
    RequireFault(ether_aton_nid_postfix(reinterpret_cast<const char*>(boundedPages.base)));
    Require(*__error_nid_postfix() == 84);

    auto* unterminated = reinterpret_cast<char*>(pages.base + pages.pageSize - (sizeof(sampleText) - 1));
    std::memcpy(unterminated, sampleText, sizeof(sampleText) - 1);
    *__error_nid_postfix() = 82;
    RequireFault(ether_aton_nid_postfix(unterminated));
    Require(*__error_nid_postfix() == 82);
    return 0;
}
