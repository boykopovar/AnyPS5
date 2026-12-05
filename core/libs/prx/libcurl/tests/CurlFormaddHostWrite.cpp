#include "prx/libcurl/src/CurlHost.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::uintptr_t g_expectedFirst = 0;
std::uintptr_t g_expectedSecond = 0;
std::size_t g_expectedBytes = 0;
std::size_t g_hits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (bytes == g_expectedBytes && (address == g_expectedFirst || address == g_expectedSecond)) {
        ++g_hits;
    }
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

struct MappedPage {
    void* data = nullptr;
    std::size_t size = 0;

    MappedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        data = mapped == MAP_FAILED ? nullptr : mapped;
#endif
    }

    ~MappedPage() {
        if (!data) return;
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size);
#endif
    }

    bool SetReadOnly() const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        return VirtualProtect(data, size, PAGE_READONLY, &oldProtect) != 0;
#else
        return mprotect(data, size, PROT_READ) == 0;
#endif
    }

    bool SetReadWrite() const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        return VirtualProtect(data, size, PAGE_READWRITE, &oldProtect) != 0;
#else
        return mprotect(data, size, PROT_READ | PROT_WRITE) == 0;
#endif
    }
};

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

template <typename Fn>
bool Throws(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const std::exception&) {
        return true;
    }
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    MappedPage page;
    Require(page.data != nullptr, "page allocation failed");
    auto* slots = static_cast<guest_curl_httppost**>(page.data);
    guest_curl_httppost** first = &slots[0];
    guest_curl_httppost** last = &slots[1];
    *first = nullptr;
    *last = nullptr;

    {
        ScopedHostWriteHook hook;
        g_expectedFirst = reinterpret_cast<std::uintptr_t>(first);
        g_expectedSecond = reinterpret_cast<std::uintptr_t>(last);
        g_expectedBytes = sizeof(*first);

        g_hits = 0;
        errno = EINVAL;
        const auto rc = curl_formadd_nid_postfix(first, last, CURLFORM_COPYNAME, "key", CURLFORM_COPYCONTENTS, "val", CURLFORM_END);
        Require(rc == CURL_FORMADD_OK, "curl_formadd failed on writable page");
        Require(*first != nullptr && *last == *first, "curl_formadd did not populate form pointers");
        Require(g_hits >= 2, "curl_formadd did not open HostWrite for both output pointers");
        Require(errno == EINVAL, "curl_formadd clobbered errno");
        curl_formfree_nid_postfix(*first);
        *first = nullptr;
        *last = nullptr;

        Require(page.SetReadOnly(), "SetReadOnly failed");
        g_hits = 0;
        errno = EINVAL;
        Require(Throws([&] {
            curl_formadd_nid_postfix(first, last, CURLFORM_COPYNAME, "key", CURLFORM_COPYCONTENTS, "val", CURLFORM_END);
        }), "curl_formadd accepted read-only output pointers");
        Require(g_hits >= 1, "curl_formadd read-only path did not open HostWrite");
        Require(errno == EINVAL, "curl_formadd read-only path clobbered errno");
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        Require(page.SetReadWrite(), "SetReadWrite failed");
        *first = nullptr;
        *last = nullptr;
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page.data, page.size);

        errno = EINVAL;
        const auto rc = curl_formadd_nid_postfix(first, last, CURLFORM_COPYNAME, "watched", CURLFORM_COPYCONTENTS, "ok", CURLFORM_END);
        Require(rc == CURL_FORMADD_OK, "curl_formadd failed on write-watched page");
        Require(*first != nullptr && *last == *first, "curl_formadd did not write watched pointers");
        Require(errno == EINVAL, "curl_formadd clobbered errno on write-watched page");
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page.data, page.size);
        curl_formfree_nid_postfix(*first);
    }
#endif

    std::puts("libcurl formadd HostWrite tests passed");
    return 0;
}
