#include "prx/libSceLibcInternal/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "eui64 check failed\n");
        std::abort();
    }
}

static void ExpectParse(const char* text, const std::uint8_t (&expected)[8]) {
    GuestEui64 id{};
    Require(eui64_aton_nid_postfix(text, &id) == 0);
    Require(std::memcmp(id.octet, expected, sizeof(expected)) == 0);
}

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

static std::uint8_t* AllocatePages(std::size_t bytes) {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* pages = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED);
#endif
    return static_cast<std::uint8_t*>(pages);
}

static void ProtectPages(std::uint8_t* pages, std::size_t bytes, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(pages, bytes, readable ? PROT_READ : PROT_NONE) == 0);
#endif
}

template <typename Action>
static bool Faults(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void CheckGuestPointers(int only) {
    const auto selected = [only](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    std::uint8_t* const none = AllocatePages(page * 2);
    ProtectPages(none + page, page, false);
    std::uint8_t* const frozen = AllocatePages(page * 2);
    ProtectPages(frozen + page, page, true);
    const std::uint8_t canonical[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    static const char identifier[] = "00-11-22-33-44-55-66-77";
    const GuestEui64 wanted{{0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77}};
    GuestEui64 id{};
    char out[32];
    char* const edge = reinterpret_cast<char*>(frozen + page - 10);
    GuestEui64* const readOnly = reinterpret_cast<GuestEui64*>(frozen + page);
    GuestEui64* const straddlingId = reinterpret_cast<GuestEui64*>(frozen + page - 4);

    if (selected(1)) Require(Faults([&] { eui64_aton_nid_postfix(reinterpret_cast<const char*>(none + page), &id); }));
    if (selected(2)) {
        char* const unterminated = reinterpret_cast<char*>(none + page - (sizeof(identifier) - 1));
        std::memcpy(unterminated, identifier, sizeof(identifier) - 1);
        Require(Faults([&] { eui64_aton_nid_postfix(unterminated, &id); }));
    }
    if (selected(3)) {
        char* const terminated = reinterpret_cast<char*>(none + page - sizeof(identifier));
        std::memcpy(terminated, identifier, sizeof(identifier));
        Require(eui64_aton_nid_postfix(terminated, &id) == 0);
        Require(std::memcmp(id.octet, canonical, sizeof(canonical)) == 0);
    }
    if (selected(4)) Require(Faults([&] { eui64_aton_nid_postfix(identifier, readOnly); }));
    if (selected(5)) {
        Require(Faults([&] { eui64_aton_nid_postfix(identifier, straddlingId); }));
    }
    if (selected(6)) Require(eui64_aton_nid_postfix("not an id", readOnly) == -1);
    if (selected(7)) {
        std::memset(out, 'x', sizeof(out));
        Require(Faults([&] { eui64_ntoa_nid_postfix(reinterpret_cast<const GuestEui64*>(none + page), out, sizeof(out)); }));
    }
    if (selected(8)) {
        std::memset(out, 'x', sizeof(out));
        Require(Faults([&] { eui64_ntoa_nid_postfix(reinterpret_cast<const GuestEui64*>(none + page - 4), out, sizeof(out)); }));
        Require(out[0] == 'x');
    }
    if (selected(9)) Require(Faults([&] { eui64_ntoa_nid_postfix(&wanted, reinterpret_cast<char*>(frozen + page), 24); }));
    if (selected(10)) {
        std::memset(edge, 'x', 10);
        Require(Faults([&] { eui64_ntoa_nid_postfix(&wanted, edge, 24); }));
    }
    if (selected(11)) {
        std::memset(edge, 'x', 10);
        Require(eui64_ntoa_nid_postfix(&wanted, edge, 10) == -1);
        Require(std::memcmp(edge, "00-11-22-3", 9) == 0 && edge[9] == '\0');
    }
    if (selected(12)) Require(eui64_ntoa_nid_postfix(&wanted, reinterpret_cast<char*>(frozen + page), 0) == -1);
    if (selected(13)) {
        std::string longest(1000, ' ');
        longest += identifier;
        Require(longest.size() == 1023);
        GuestEui64 parsed{};
        Require(eui64_aton_nid_postfix(longest.c_str(), &parsed) == 0);
        Require(std::memcmp(parsed.octet, canonical, sizeof(canonical)) == 0);
        std::string tooLong(1001, ' ');
        tooLong += identifier;
        GuestEui64 untouched{{1, 2, 3, 4, 5, 6, 7, 8}};
        Require(eui64_aton_nid_postfix(tooLong.c_str(), &untouched) == -1);
        Require(untouched.octet[0] == 1 && untouched.octet[7] == 8);
    }
}

int main(int argc, char** argv) {
    const std::uint8_t canonical[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    ExpectParse("00-11-22-33-44-55-66-77", canonical);
    ExpectParse("00:11:22:33:44:55:66:77", canonical);
    ExpectParse("0x0011223344556677", canonical);
    const std::uint8_t mac[8] = {0x00, 0x11, 0x22, 0xff, 0xfe, 0x33, 0x44, 0x55};
    ExpectParse("00-11-22-33-44-55", mac);
    ExpectParse("00:11:22:33:44:55", mac);

    GuestEui64 id{};
    Require(eui64_aton_nid_postfix("not an id", &id) == -1);
    Require(eui64_aton_nid_postfix("00-11-22", &id) == -1);
    Require(eui64_aton_nid_postfix("00-11-22-33-44-55-66-77", nullptr) == -1);

    char text[32];
    std::memset(text, 'x', sizeof(text));
    const GuestEui64 wanted{{0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77}};
    std::memset(text, 'x', sizeof(text));
    Require(eui64_ntoa_nid_postfix(&wanted, text, 24) == 0);
    Require(std::strcmp(text, "00-11-22-33-44-55-66-77") == 0);

    std::memset(text, 'x', sizeof(text));
    Require(eui64_ntoa_nid_postfix(&wanted, text, 23) == -1);
    Require(eui64_ntoa_nid_postfix(nullptr, text, 24) == -1);
    Require(std::strcmp(text, "00-11-22-33-44-55-66-7") == 0);
    CheckGuestPointers(argc > 1 ? std::atoi(argv[1]) : 0);
    return 0;
}
