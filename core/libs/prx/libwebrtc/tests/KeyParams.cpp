#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc KeyParams check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction> void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

WebRtcKeyParams Filled() {
    WebRtcKeyParams params;
    std::memset(&params, 0xA5, sizeof(params));
    return params;
}

bool Unchanged(const WebRtcKeyParams& params) {
    WebRtcKeyParams filled = Filled();
    return std::memcmp(&params, &filled, sizeof(params)) == 0;
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size_ = info.dwPageSize;
        address_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address_ != nullptr);
#else
        size_ = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        address_ = mapped;
#endif
    }
    ~GuardedPage() {
        if (!address_)
            return;
#ifdef _WIN32
        VirtualFree(address_, 0, MEM_RELEASE);
#else
        munmap(address_, size_);
#endif
    }
    template<typename T>
    T* As() const {
        return static_cast<T*>(address_);
    }
    void SetReadOnly() const {
#ifdef _WIN32
        DWORD prev = 0;
        Require(VirtualProtect(address_, size_, PAGE_READONLY, &prev) != 0);
#else
        Require(mprotect(address_, size_, PROT_READ) == 0);
#endif
    }
    void SetInaccessible() const {
#ifdef _WIN32
        DWORD prev = 0;
        Require(VirtualProtect(address_, size_, PAGE_NOACCESS, &prev) != 0);
#else
        Require(mprotect(address_, size_, PROT_NONE) == 0);
#endif
    }

private:
    void* address_ = nullptr;
    std::size_t size_ = 0;
};

void TestEcdsa() {
    GuardedPage page;
    auto* params = page.As<WebRtcKeyParams>();
    *params = Filled();
    _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(params, WebRtcKeyTypeEcdsa);
    Require(params->type == WebRtcKeyTypeEcdsa);
    Require(params->curve == WebRtcEcNistP256);
    std::uint32_t publicExponent = 0;
    std::memcpy(&publicExponent, reinterpret_cast<const unsigned char*>(params) + 8, sizeof(publicExponent));
    Require(publicExponent == 0xA5A5A5A5u);
}

void TestRsa() {
    GuardedPage page;
    auto* params = page.As<WebRtcKeyParams>();
    *params = Filled();
    errno = 72;
    _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(params, WebRtcKeyTypeRsa);
    Require(errno == 72);
    Require(params->type == WebRtcKeyTypeRsa);
    Require(params->rsa.modSize == 2048);
    Require(params->rsa.publicExponent == 65537);
    const unsigned char expected[] = {0, 0, 0, 0, 0x00, 0x08, 0, 0, 0x01, 0x00, 0x01, 0x00};
    static_assert(sizeof(expected) == sizeof(WebRtcKeyParams));
    Require(std::memcmp(params, expected, sizeof(expected)) == 0);

    _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(params, WebRtcKeyTypeEcdsa);
    Require(params->type == WebRtcKeyTypeEcdsa && params->curve == WebRtcEcNistP256);
    Require(params->rsa.publicExponent == 65537);
}

void TestUnknownTypesThrow() {
    GuardedPage page;
    auto* params = page.As<WebRtcKeyParams>();
    for (std::int32_t type : {2, 3, -1, 0x7fffffff}) {
        *params = Filled();
        RequireThrows<std::invalid_argument>([&] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(params, type); });
        Require(Unchanged(*params));
    }
    RequireThrows<std::invalid_argument>([] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(nullptr, WebRtcKeyTypeEcdsa); });
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestGuardedParamsThrow() {
    GuardedPage guard;
    guard.SetInaccessible();
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(guard.As<WebRtcKeyParams>(), WebRtcKeyTypeEcdsa); });
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(guard.As<WebRtcKeyParams>(), WebRtcKeyTypeRsa); });

    GuardedPage readOnly;
    readOnly.SetReadOnly();
    const ScopedHostWriteHook hook;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly.As<WebRtcKeyParams>());
    g_expectedHostWriteSize = sizeof(WebRtcKeyParams);
    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(readOnly.As<WebRtcKeyParams>(), WebRtcKeyTypeEcdsa); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);
    errno = 73;
    RequireThrows<std::invalid_argument>([&] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(readOnly.As<WebRtcKeyParams>(), WebRtcKeyTypeRsa); });
    Require(g_expectedHostWriteHits == 2 && errno == 73);
    RequireThrows<std::invalid_argument>([] { _ZN3rtc9KeyParamsC1ENS_7KeyTypeE_nid_postfix(nullptr, WebRtcKeyTypeRsa); });
}

}

int main() {
    TestEcdsa();
    TestRsa();
    TestUnknownTypesThrow();
    TestGuardedParamsThrow();
    return 0;
}
