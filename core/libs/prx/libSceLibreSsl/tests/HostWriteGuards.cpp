#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/OcspResponse.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <sys/mman.h>
#include <unistd.h>
#else
#include <windows.h>
#endif
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "HostWriteGuards test failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct MappedPage {
    void* ptr = nullptr;
    std::size_t size = 0;

    explicit MappedPage(bool readOnly) {
#ifdef _WIN32
        SYSTEM_INFO info {};
        GetSystemInfo(&info);
        size = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        ptr = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(ptr != nullptr);
        if (readOnly) {
            DWORD oldProtect = 0;
            Require(VirtualProtect(ptr, size, PAGE_READONLY, &oldProtect) != 0);
        }
#else
        const long page = sysconf(_SC_PAGESIZE);
        size = static_cast<std::size_t>(page > 0 ? page : 4096);
        ptr = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(ptr != MAP_FAILED);
        if (readOnly) Require(mprotect(ptr, size, PROT_READ) == 0);
#endif
    }

    ~MappedPage() {
        if (!ptr) return;
#ifdef _WIN32
        VirtualFree(ptr, 0, MEM_RELEASE);
#else
        munmap(ptr, size);
#endif
    }

    void SetReadOnly() {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(ptr, size, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(ptr, size, PROT_READ) == 0);
#endif
    }
};

std::uintptr_t g_watchAddr = 0;
std::size_t g_watchSize = 0;
std::size_t g_watchHits = 0;

void WatchHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_watchAddr && bytes == g_watchSize) ++g_watchHits;
    errno = EIO;
}

struct HookScope {
    HookScope(void* address, std::size_t bytes) {
        g_watchAddr = reinterpret_cast<std::uintptr_t>(address);
        g_watchSize = bytes;
        g_watchHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&WatchHook);
    }

    ~HookScope() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestBignumHex2Bn() {
    MappedPage rwPage(false);
    MappedPage roPage(true);
    auto* rwSlot = static_cast<Bignum**>(rwPage.ptr);
    auto* roSlot = static_cast<Bignum**>(roPage.ptr);
    *rwSlot = nullptr;

    {
        HookScope hook(roSlot, sizeof(*roSlot));
        errno = 71;
        bool threw = false;
        try {
            (void)BN_hex2bn_nid_postfix(roSlot, "1a");
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 71);
        Require(g_watchHits == 1);
    }

    {
        HookScope hook(rwSlot, sizeof(*rwSlot));
        errno = 71;
        Require(BN_hex2bn_nid_postfix(rwSlot, "1a") == 2);
        Require(errno == 71);
        Require(g_watchHits == 2);
        Require(*rwSlot != nullptr);
        BN_free_nid_postfix(*rwSlot);
        *rwSlot = nullptr;
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage.ptr, rwPage.size);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            Require(BN_hex2bn_nid_postfix(rwSlot, "ff") == 2);
            Require(*rwSlot != nullptr);
            BN_free_nid_postfix(*rwSlot);
            *rwSlot = nullptr;
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage.ptr, rwPage.size);
    }
#endif
}

void TestEvpMdCtxDestroy() {
    MappedPage roPage(true);
    auto* roCtx = static_cast<EvpMdContext*>(roPage.ptr);

    {
        HookScope hook(roCtx, sizeof(*roCtx));
        errno = 73;
        bool threw = false;
        try {
            EVP_MD_CTX_destroy_nid_postfix(roCtx);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 73);
        Require(g_watchHits == 1);
    }

    EvpMdContext* ctx = EVP_MD_CTX_create_nid_postfix();
    Require(ctx != nullptr);
    {
        HookScope hook(ctx, sizeof(*ctx));
        errno = 73;
        EVP_MD_CTX_destroy_nid_postfix(ctx);
        Require(errno == 73);
        Require(g_watchHits == 2);
    }
}

void TestOcspBasicAdd1Cert() {
    MappedPage responsePage(false);
    MappedPage certPage(false);
    MappedPage roCertPage(false);

    auto* response = static_cast<LibreSslOcspBasicResponse*>(responsePage.ptr);
    std::memset(response, 0, sizeof(*response));

    auto* roCert = static_cast<LibreSslX509*>(roCertPage.ptr);
    std::memset(roCert, 0, sizeof(*roCert));
    roCert->references = 1;
    roCertPage.SetReadOnly();
    auto* roRefs = reinterpret_cast<std::int32_t*>(reinterpret_cast<std::byte*>(roCert) + offsetof(LibreSslX509, references));

    {
        HookScope hook(roRefs, sizeof(*roRefs));
        errno = 79;
        bool threw = false;
        try {
            (void)OCSP_basic_add1_cert_nid_postfix(response, roCert);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 79);
        Require(g_watchHits == 1);
    }

    auto* cert = static_cast<LibreSslX509*>(certPage.ptr);
    std::memset(cert, 0, sizeof(*cert));
    cert->references = 1;
    auto* refs = reinterpret_cast<std::int32_t*>(reinterpret_cast<std::byte*>(cert) + offsetof(LibreSslX509, references));

    {
        HookScope hook(refs, sizeof(*refs));
        errno = 79;
        Require(OCSP_basic_add1_cert_nid_postfix(response, cert) == 1);
        Require(errno == 79);
        Require(g_watchHits == 2);
        Require(cert->references == 2);
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(certPage.ptr, certPage.size);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(certPage.ptr), certPage.size)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(certPage.ptr), certPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(certPage.ptr), certPage.size, ignore, nullptr);
            Require(OCSP_basic_add1_cert_nid_postfix(response, cert) == 1);
            Require(cert->references == 3);
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(certPage.ptr, certPage.size);
    }
#endif
}

void TestSslCtxCallbacks() {
    MappedPage ctxPage(false);
    MappedPage internalPage(false);
    MappedPage roInternalPage(true);

    auto* ctx = static_cast<LibreSslCtx*>(ctxPage.ptr);
    std::memset(ctx, 0, sizeof(*ctx));
    auto* roInternal = static_cast<LibreSslCtxInternal*>(roInternalPage.ptr);
    ctx->internal = roInternal;

    auto* roInfoDest = reinterpret_cast<std::byte*>(roInternal) + offsetof(LibreSslCtxInternal, infoCallback);
    {
        HookScope hook(roInfoDest, sizeof(void*));
        errno = 83;
        bool threw = false;
        try {
            SSL_CTX_set_info_callback_nid_postfix(ctx, reinterpret_cast<void*>(0x1234));
        } catch (const std::runtime_error& error) {
            threw = std::string(error.what()).starts_with("SSL_CTX_set_info_callback_nid_postfix");
        }
        Require(threw);
        Require(errno == 83);
        Require(g_watchHits == 1);
    }

    auto* internal = static_cast<LibreSslCtxInternal*>(internalPage.ptr);
    std::memset(internal, 0, sizeof(*internal));
    ctx->internal = internal;

    auto* infoDest = reinterpret_cast<std::byte*>(internal) + offsetof(LibreSslCtxInternal, infoCallback);
    {
        HookScope hook(infoDest, sizeof(void*));
        errno = 83;
        SSL_CTX_set_info_callback_nid_postfix(ctx, reinterpret_cast<void*>(0x1234));
        Require(errno == 83);
        Require(g_watchHits == 2);
        Require(internal->infoCallback == reinterpret_cast<void*>(0x1234));
    }

    auto* verifyDest = reinterpret_cast<std::byte*>(internal) + offsetof(LibreSslCtxInternal, appVerifyCallback);
    {
        HookScope hook(verifyDest, 2 * sizeof(void*));
        errno = 83;
        SSL_CTX_set_cert_verify_callback_nid_postfix(ctx, reinterpret_cast<void*>(0x5678), reinterpret_cast<void*>(0x9abc));
        Require(errno == 83);
        Require(g_watchHits == 2);
        Require(internal->appVerifyCallback == reinterpret_cast<void*>(0x5678));
        Require(internal->appVerifyArg == reinterpret_cast<void*>(0x9abc));
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(internalPage.ptr, internalPage.size);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(internalPage.ptr), internalPage.size)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(internalPage.ptr), internalPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(internalPage.ptr), internalPage.size, ignore, nullptr);
            SSL_CTX_set_info_callback_nid_postfix(ctx, reinterpret_cast<void*>(0x4321));
            Require(internal->infoCallback == reinterpret_cast<void*>(0x4321));
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(internalPage.ptr, internalPage.size);
    }
#endif
}

void TestSslSocketBio() {
    LibreSsl::Bio* templateBio = LibreSslNewSocketBio_nid_no_patch(-1);
    Require(templateBio != nullptr && templateBio->method != nullptr && templateBio->method->control != nullptr && templateBio->method->destroy != nullptr);
    const LibreSsl::BioMethod* socketMethod = templateBio->method;
    Require(BIO_free_nid_postfix(templateBio) == 1);

    MappedPage roPage(false);
    auto* roBio = static_cast<LibreSsl::Bio*>(roPage.ptr);
    std::memset(roBio, 0, sizeof(*roBio));
    roBio->method = socketMethod;
    roBio->references = 1;
    roBio->initialized = 0;
    roBio->shutdown = 1;
    roPage.SetReadOnly();

    {
        HookScope hook(roBio, sizeof(*roBio));
        errno = 89;
        bool threw = false;
        try {
            (void)socketMethod->control(roBio, 9, 0, nullptr);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 89);
        Require(g_watchHits == 1);
    }

    {
        HookScope hook(roBio, sizeof(*roBio));
        errno = 89;
        bool threw = false;
        try {
            (void)socketMethod->destroy(roBio);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 89);
        Require(g_watchHits == 1);
    }

    MappedPage rwPage(false);
    auto* rwBio = static_cast<LibreSsl::Bio*>(rwPage.ptr);
    std::memset(rwBio, 0, sizeof(*rwBio));
    rwBio->method = socketMethod;
    rwBio->references = 1;
    rwBio->initialized = 0;
    rwBio->shutdown = 0;

    {
        HookScope hook(rwBio, sizeof(*rwBio));
        errno = 89;
        Require(socketMethod->control(rwBio, 9, 1, nullptr) == 1);
        Require(errno == 89);
        Require(g_watchHits == 1);
        Require(rwBio->shutdown == 1);
    }

    rwBio->flags = 0x15;
    {
        HookScope hook(rwBio, sizeof(*rwBio));
        errno = 89;
        Require(socketMethod->destroy(rwBio) == 1);
        Require(errno == 89);
        Require(g_watchHits == 1);
        Require(rwBio->initialized == 0);
        Require(rwBio->flags == 0);
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage.ptr, rwPage.size);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            Require(socketMethod->control(rwBio, 9, 0, nullptr) == 1);
            Require(rwBio->shutdown == 0);

            rwBio->shutdown = 1;
            rwBio->initialized = 0;
            rwBio->flags = 0x15;
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            Require(socketMethod->destroy(rwBio) == 1);
            Require(rwBio->initialized == 0);
            Require(rwBio->flags == 0);
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage.ptr, rwPage.size);
    }
#endif
}

void TestRandBytes() {
    MappedPage roPage(true);
    MappedPage rwPage(false);
    auto* roBuffer = static_cast<unsigned char*>(roPage.ptr);
    auto* rwBuffer = static_cast<unsigned char*>(rwPage.ptr);

    {
        HookScope hook(roBuffer, 32);
        errno = 91;
        bool threw = false;
        try {
            (void)RAND_bytes_nid_postfix(roBuffer, 32);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 91);
        Require(g_watchHits >= 1);
    }

    {
        HookScope hook(rwBuffer, 32);
        errno = 91;
        Require(RAND_bytes_nid_postfix(rwBuffer, 32) == 1);
        Require(errno == 91);
        Require(g_watchHits >= 1);
    }

    {
        HookScope hook(rwBuffer, 512);
        errno = 91;
        Require(RAND_bytes_nid_postfix(rwBuffer, 512) == 1);
        Require(errno == 91);
        Require(g_watchHits >= 1);
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage.ptr, rwPage.size);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size)) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            Require(RAND_bytes_nid_postfix(rwBuffer, 32) == 1);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.ptr), rwPage.size, ignore, nullptr);
            Require(RAND_bytes_nid_postfix(rwBuffer, 512) == 1);
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage.ptr, rwPage.size);
    }
#endif
}

}

int main() {
    const std::array<void*, 10> api {};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestBignumHex2Bn();
    TestEvpMdCtxDestroy();
    TestOcspBasicAdd1Cert();
    TestSslCtxCallbacks();
    TestSslSocketBio();
    TestRandBytes();
    return 0;
}
