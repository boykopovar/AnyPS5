#include "prx/libwebrtc/libwebrtc.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc absl::EqualsIgnoreCase check failed at line %u\n", location.line());
    std::abort();
}

struct GuardedPage {
    char* address = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        address = static_cast<char*>(VirtualAlloc(nullptr, 2 * size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(address != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(address + size, size, PAGE_NOACCESS, &oldProtect) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        address = static_cast<char*>(mapped);
        Require(mprotect(address + size, size, PROT_NONE) == 0);
#endif
    }

    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, 2 * size);
#endif
    }

    char* Guard() const { return address + size; }
};

WebRtcStringView View(std::string_view text) {
    return {text.data(), text.size()};
}

bool Equals(WebRtcStringView first, WebRtcStringView second) {
    return _ZN4absl16EqualsIgnoreCaseENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEES4__nid_postfix(first, second);
}

bool Throws(WebRtcStringView first, WebRtcStringView second) {
    try {
        Equals(first, second);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

using ScalarCall = bool (APS5_VABI*)(const char*, std::size_t, const char*, std::size_t);

}

int main() {
    errno = 61;
    Require(Equals(View("opus"), View("opus")));
    Require(Equals(View("OPUS"), View("opus")));
    Require(Equals(View("oPuS"), View("OpUs")));
    Require(Equals(View("AZaz09"), View("azAZ09")));
    Require(!Equals(View("opus"), View("opus ")));
    Require(!Equals(View("opus"), View("opue")));
    Require(!Equals(View("@"), View("`")));
    Require(!Equals(View("["), View("{")));
    Require(!Equals(View("\xC4"), View("\xE4")));
    Require(Equals(View("\xC4"), View("\xC4")));
    Require(Equals(View(std::string_view("a\0B", 3)), View(std::string_view("A\0b", 3))));
    Require(Equals({nullptr, 0}, {nullptr, 0}));
    Require(Equals({nullptr, 0}, View("")));
    Require(!Equals({nullptr, 3}, View("ab")));

    std::string upper(1000, 'Q');
    std::string lower(1000, 'q');
    Require(Equals(View(upper), View(lower)));
    lower[700] = 'r';
    Require(!Equals(View(upper), View(lower)));

    const auto raw = reinterpret_cast<ScalarCall>(&_ZN4absl16EqualsIgnoreCaseENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEES4__nid_postfix);
    Require(raw("Opus", 4, "oPUS", 4));
    Require(!raw("Opus", 4, "oPUS", 3));
    Require(errno == 61);

    GuardedPage page;
    std::memcpy(page.Guard() - 4, "Opus", 4);
    Require(Equals({page.Guard() - 4, 4}, View("oPUS")));
    Require(Throws({page.Guard() - 4, 5}, View("oPUS!")));
    Require(Throws({page.Guard() - 4, 5}, View("Xpus!")));
    Require(Throws({page.Guard(), 4}, View("opus")));
    Require(Throws(View("opus"), {page.Guard(), 4}));
    Require(Throws({nullptr, 4}, View("opus")));
    Require(!Equals({page.Guard(), 4}, View("opus!")));
    Require(errno == 61);

    std::puts("libwebrtc absl::EqualsIgnoreCase tests passed");
    return 0;
}
