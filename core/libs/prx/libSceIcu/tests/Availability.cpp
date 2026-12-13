#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <string>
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

void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("icu availability: " + message);
}

constexpr std::int32_t ZeroError = 0;
constexpr std::int32_t MissingResourceError = 2;

}

int main() {
    const auto locales = uloc_countAvailable_nid_postfix();
    Require(locales >= 0, "uloc_countAvailable returned a negative count");
    if (locales > 0) {
        Require(uloc_getAvailable_nid_postfix(0) != nullptr, "uloc_getAvailable returned null for index 0");
    }

    std::int32_t status = ZeroError;
    char maximized[64] = {};
    const auto length = uloc_addLikelySubtags_nid_postfix("en", maximized, 64, &status);
    Require(length >= 0, "uloc_addLikelySubtags returned a negative length");
    Require(status == ZeroError || status == MissingResourceError, "uloc_addLikelySubtags returned an unexpected status");
    if (status == ZeroError) {
        Require(std::string(maximized, static_cast<std::size_t>(length)) == "en_Latn_US",
            "uloc_addLikelySubtags did not maximize en to en_Latn_US");
    }

    status = ZeroError;
    char minimized[64] = {};
    const auto minimizedLength = uloc_minimizeSubtags_nid_postfix("en_Latn_US", minimized, 64, &status);
    Require(minimizedLength >= 0, "uloc_minimizeSubtags returned a negative length");
    Require(status == ZeroError || status == MissingResourceError, "uloc_minimizeSubtags returned an unexpected status");
    if (status == ZeroError) {
        Require(std::string(minimized, static_cast<std::size_t>(minimizedLength)) == "en",
            "uloc_minimizeSubtags did not minimize en_Latn_US to en");
    }

    status = ZeroError;
    char canonical[32] = {};
    const auto canonicalLength = uloc_getName_nid_postfix("EN-us", canonical, 32, &status);
    Require(status == ZeroError, "uloc_getName failed");
    Require(canonicalLength == 5, "uloc_getName returned the wrong length");
    Require(std::string(canonical, static_cast<std::size_t>(canonicalLength)) == "en_US",
        "uloc_getName did not canonicalize EN-us to en_US");

    status = ZeroError;
    char small[4] = {};
    Require(uloc_getName_nid_postfix("en_us", small, 4, &status) == 5, "uloc_getName did not report the required length");
    Require(status != ZeroError, "uloc_getName did not report the overflow");

    const std::uint16_t wide[] = {0x61, 0x62, 0x63};
    Require(ustr_hashUCharsN_nid_postfix(wide, 3) == 136518, "ustr_hashUCharsN hashed abc wrongly");
    Require(ustr_hashUCharsN_nid_postfix(wide, 0) == 0, "ustr_hashUCharsN hashed the empty string wrongly");
    Require(ustr_hashCharsN_nid_postfix("abc", 3) == 136518, "ustr_hashCharsN hashed abc wrongly");
    Require(ustr_hashCharsN_nid_postfix("", 0) == 0, "ustr_hashCharsN hashed the empty string wrongly");
    Require(ustr_hashICharsN_nid_postfix("abc", 3) == 136518, "ustr_hashICharsN hashed abc wrongly");
    Require(ustr_hashICharsN_nid_postfix("ABC", 3) == 136518, "ustr_hashICharsN ignored case");

    status = ZeroError;
    udata_setFileAccess_nid_postfix(0, &status);
    Require(status == ZeroError, "udata_setFileAccess failed");

    static int hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t, std::size_t) {
        ++hostWriteHits;
        errno = 99;
    });
    hostWriteHits = 0;
    errno = 71;
    status = ZeroError;
    Require(uloc_getName_nid_postfix("EN-us", canonical, 32, &status) == 5 && status == ZeroError,
        "uloc_getName under HostWrite hook failed");
    Require(hostWriteHits >= 2, "uloc_getName did not open HostWrite for status and output");
    Require(errno == 71, "uloc_getName did not preserve errno");

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t roSize = sysInfo.dwPageSize;
    void* const roPage = VirtualAlloc(nullptr, roSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(roPage != nullptr, "allocate read-only page failed");
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, roSize, PAGE_READONLY, &oldProtect) != 0, "protect read-only page failed");
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    Require(rawPageSize > 0, "query page size failed");
    const std::size_t roSize = static_cast<std::size_t>(rawPageSize);
    void* const roPage = mmap(nullptr, roSize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(roPage != MAP_FAILED, "allocate read-only page failed");
#endif
    hostWriteHits = 0;
    errno = 71;
    Require(uloc_addLikelySubtags_nid_postfix("en", static_cast<char*>(roPage), 16, &status) == 0,
        "uloc_addLikelySubtags allowed read-only output");
    Require(hostWriteHits > 0 && errno == 71, "uloc_addLikelySubtags failed HostWrite or errno check");
    hostWriteHits = 0;
    errno = 71;
    Require(uloc_minimizeSubtags_nid_postfix("en_Latn_US", minimized, 64, static_cast<std::int32_t*>(roPage)) == 0,
        "uloc_minimizeSubtags allowed read-only status");
    Require(hostWriteHits > 0 && errno == 71, "uloc_minimizeSubtags failed HostWrite or errno check");
    hostWriteHits = 0;
    errno = 71;
    udata_setFileAccess_nid_postfix(0, static_cast<std::int32_t*>(roPage));
    Require(hostWriteHits > 0 && errno == 71, "udata_setFileAccess failed HostWrite or errno check");
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifdef _WIN32
    Require(VirtualFree(roPage, 0, MEM_RELEASE) != 0, "free read-only page failed");
#else
    Require(munmap(roPage, roSize) == 0, "free read-only page failed");
#endif
    return 0;
}
