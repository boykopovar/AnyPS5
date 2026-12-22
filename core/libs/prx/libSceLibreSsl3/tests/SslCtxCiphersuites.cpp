#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::size_t liveAllocations = 0;
bool failReallocation = false;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 SSL_CTX_set_ciphersuites check failed at line %u\n", location.line());
    std::abort();
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    void* pointer = std::malloc(size);
    Require(pointer != nullptr);
    ++liveAllocations;
    return pointer;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    Require(pointer != nullptr && liveAllocations != 0);
    --liveAllocations;
    std::free(pointer);
}

void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count, size);
    Require(pointer != nullptr);
    ++liveAllocations;
    return pointer;
}

void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) {
    if (failReallocation) return nullptr;
    if (!pointer) return Allocate_nid_no_patch(size);
    void* result = std::realloc(pointer, size);
    Require(result != nullptr);
    return result;
}

void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

constexpr std::array<std::pair<const char*, std::uint64_t>, 3> Suites{{
    {"TLS_AES_128_GCM_SHA256", 0x03001301u},
    {"TLS_AES_256_GCM_SHA384", 0x03001302u},
    {"TLS_CHACHA20_POLY1305_SHA256", 0x03001303u}
}};

constexpr std::array<const char*, 4> UnsupportedSuites{
    "TLS_AES_128_CCM_SHA256", "AEAD-AES128-CCM-SHA256", "TLS_AES_128_CCM_8_SHA256", "AEAD-AES128-CCM-8-SHA256"};

void RequireNoError(std::source_location location = std::source_location::current()) {
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void RequireNoCipherMatch(std::source_location location = std::source_location::current()) {
    Require(ERR_get_error_nid_postfix() == 0x14fff0b9u, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

LibreSslStack* Stored(const LibreSsl3SslCtx& context) {
    return static_cast<LibreSslStack*>(context.cipherListTls13);
}

std::uint64_t StoredId(const LibreSslStack* stack, int index) {
    Require(stack != nullptr && index < stack->num);
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(stack->data[index]));
}

class MappedContext {
public:
    MappedContext() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _page = VirtualAlloc(nullptr, _size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(_page != nullptr);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        _page = mmap(nullptr, _size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(_page != MAP_FAILED);
#endif
        std::memset(_page, 0, sizeof(LibreSsl3SslCtx));
    }

    ~MappedContext() {
        if (!_page) return;
#ifdef _WIN32
        VirtualFree(_page, 0, MEM_RELEASE);
#else
        munmap(_page, _size);
#endif
    }

    MappedContext(const MappedContext&) = delete;
    MappedContext& operator=(const MappedContext&) = delete;

    LibreSsl3SslCtx* Get() const { return static_cast<LibreSsl3SslCtx*>(_page); }
    void* Page() const { return _page; }
    std::size_t PageSize() const { return _size; }
    const LibreSsl3SslCtx& Ref() const { return *Get(); }

private:
    void* _page = nullptr;
    std::size_t _size = 0;
};

std::uintptr_t g_cipherHostWriteAddr = 0;
std::size_t g_cipherHostWriteHits = 0;

void CipherHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_cipherHostWriteAddr && bytes == sizeof(void*)) ++g_cipherHostWriteHits;
    errno = EIO;
}

void SingleSuites() {
    MappedContext context;
    const std::size_t before = liveAllocations;
    for (const auto& [name, id] : Suites) {
        Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), name) == 1);
        Require(liveAllocations == before + 2);
        const auto* stack = Stored(context.Ref());
        Require(stack != nullptr && stack->num == 1);
        Require(StoredId(stack, 0) == id);
    }
    for (const char* name : UnsupportedSuites) {
        Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), name) == 1);
        Require(liveAllocations == before + 2);
        const auto* stack = Stored(context.Ref());
        Require(stack != nullptr && stack->num == 0);
    }
    RequireNoError();
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == before);
}

void MixedList() {
    MappedContext context;
    const std::size_t before = liveAllocations;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(),
        "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_CCM_8_SHA256:TLS_AES_128_GCM_SHA256") == 1);
    const auto* stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 2);
    Require(StoredId(stack, 0) == 0x03001303u);
    Require(StoredId(stack, 1) == 0x03001301u);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(),
        "TLS_AES_256_GCM_SHA384:TLS_AES_256_GCM_SHA384") == 1);
    stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 2);
    Require(StoredId(stack, 0) == 0x03001302u);
    Require(StoredId(stack, 1) == 0x03001302u);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(),
        "TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:"
        "TLS_AES_128_CCM_SHA256:TLS_AES_128_CCM_8_SHA256") == 1);
    stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 3);
    for (int index = 0; index < stack->num; ++index) Require(StoredId(stack, index) == Suites[index].second);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(),
        "AEAD-AES128-CCM-SHA256:TLS_AES_128_CCM_8_SHA256:AEAD-AES256-GCM-SHA384:TLS_AES_128_CCM_SHA256") == 1);
    stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 1 && StoredId(stack, 0) == 0x03001302u);
    RequireNoError();
    Require(liveAllocations == before + 2);
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == before);
}

void UnmatchedLists() {
    MappedContext context;
    const std::size_t before = liveAllocations;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), "TLS_AES_128_GCM_SHA256") == 1);
    const auto* stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 1 && StoredId(stack, 0) == 0x03001301u);
    for (const char* list : {":", "::", "TLS_AES_128_SHA256", "TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256",
                             "junk", "TLS_AES_128_GCM_SHA256:junk", "junk:TLS_AES_128_GCM_SHA256",
                             "TLS_AES_128_GCM_SHA256_", "tls_aes_128_gcm_sha256", " TLS_AES_128_GCM_SHA256",
                             "TLS_AES_128_GCM_SHA256 ", "TLS_AES_128_GCM_SHA256;TLS_AES_256_GCM_SHA384",
                             "TLS_AES_128_CCM_SHA256:junk", "junk:TLS_AES_128_CCM_SHA256", "TLS_AES_128_CCM_SHA256:",
                             "TLS_AES_128_CCM_SHA25", "tls_aes_128_ccm_sha256"}) {
        Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), list) == 0);
        RequireNoCipherMatch();
        Require(Stored(context.Ref()) == stack && stack->num == 1 && StoredId(stack, 0) == 0x03001301u);
        Require(liveAllocations == before + 2);
    }
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == before);
}

void EmptyList() {
    MappedContext context;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), "TLS_AES_128_GCM_SHA256") == 1);
    const std::size_t before = liveAllocations;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), "") == 1);
    const auto* stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 0);
    RequireNoError();
    Require(liveAllocations == before);
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == 0);
}

void AliasNames() {
    MappedContext context;
    const std::size_t before = liveAllocations;
    constexpr std::array<std::pair<const char*, std::uint64_t>, 3> aliases{{
        {"AEAD-AES128-GCM-SHA256", 0x03001301u},
        {"AEAD-AES256-GCM-SHA384", 0x03001302u},
        {"AEAD-CHACHA20-POLY1305-SHA256", 0x03001303u}
    }};
    for (const auto& [name, id] : aliases) {
        Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), name) == 1);
        const auto* stack = Stored(context.Ref());
        Require(stack != nullptr && stack->num == 1);
        Require(StoredId(stack, 0) == id);
    }
    Require(liveAllocations == before + 2);
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == 0);
}

void ParentContextSuites() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    auto* const parent = reinterpret_cast<LibreSsl3SslCtx*>(context);
    const std::size_t before = liveAllocations;
    for (const auto& [name, id] : Suites) {
        static_cast<void>(id);
        Require(SSL_CTX_set_ciphersuites_nid_postfix(parent, name) == 1);
    }
    Require(SSL_CTX_set_ciphersuites_nid_postfix(parent, "TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384") == 1);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(parent, "junk") == 0);
    Require(ERR_get_error_nid_postfix() == 0x14fff0b9u);
    RequireNoError();
    Require(liveAllocations == before);
    SSL_CTX_free_nid_postfix(context);
}

void NullArguments() {
    MappedContext context;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(nullptr, "TLS_AES_128_GCM_SHA256") == 0);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), nullptr) == 0);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(nullptr, nullptr) == 0);
    RequireNoError();
    Require(context.Ref().cipherListTls13 == nullptr);
    Require(liveAllocations == 0);
}

void ReallocationFailure() {
    MappedContext context;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), "TLS_AES_128_GCM_SHA256") == 1);
    auto* stack = Stored(context.Ref());
    const std::size_t before = liveAllocations;
    failReallocation = true;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(),
        "TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:"
        "AEAD-AES128-GCM-SHA256:AEAD-AES256-GCM-SHA384") == 0);
    RequireNoCipherMatch();
    failReallocation = false;
    Require(Stored(context.Ref()) == stack && stack->num == 1 && StoredId(stack, 0) == 0x03001301u);
    Require(liveAllocations == before);
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == 0);
}

class ReadOnlyPage {
public:
    explicit ReadOnlyPage(const void* initial, std::size_t size) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _page = VirtualAlloc(nullptr, _size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(_page != nullptr);
        if (initial && size > 0) std::memcpy(_page, initial, size);
        DWORD oldProtect = 0;
        Require(VirtualProtect(_page, _size, PAGE_READONLY, &oldProtect) != 0);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        _page = mmap(nullptr, _size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(_page != MAP_FAILED);
        if (initial && size > 0) std::memcpy(_page, initial, size);
        Require(mprotect(_page, _size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!_page) return;
#ifdef _WIN32
        VirtualFree(_page, 0, MEM_RELEASE);
#else
        munmap(_page, _size);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;

    template<typename T> T* As() const { return static_cast<T*>(_page); }

private:
    void* _page = nullptr;
    std::size_t _size = 0;
};

void LongList() {
    MappedContext context;
    const std::size_t before = liveAllocations;
    std::string list;
    while (list.size() <= (std::size_t{1} << 21)) list += "TLS_AES_128_CCM_SHA256:";
    list += "TLS_AES_256_GCM_SHA384";
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), list.c_str()) == 1);
    Require(liveAllocations == before + 2);
    const auto* stack = Stored(context.Ref());
    Require(stack != nullptr && stack->num == 1 && StoredId(stack, 0) == 0x03001302u);
    RequireNoError();
    sk_free_nid_postfix(Stored(context.Ref()));
    Require(liveAllocations == before);
}

void UnreadableList() {
    MappedContext context;
    errno = 71;
    bool thrown = false;
    try {
        SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), reinterpret_cast<const char*>(0x10));
    } catch (const std::runtime_error&) {
        thrown = errno == 71;
    }
    Require(thrown);
    Require(context.Ref().cipherListTls13 == nullptr);
    Require(liveAllocations == 0);
}

void UnreadableAndReadOnlyContext() {
    errno = 71;
    bool thrown = false;
    try {
        SSL_CTX_set_ciphersuites_nid_postfix(reinterpret_cast<LibreSsl3SslCtx*>(std::uintptr_t{1}), "TLS_AES_128_GCM_SHA256");
    } catch (const std::runtime_error&) {
        thrown = errno == 71;
    }
    Require(thrown);
    Require(liveAllocations == 0);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(reinterpret_cast<LibreSsl3SslCtx*>(std::uintptr_t{1}), "BOGUS") == 0);
    RequireNoCipherMatch();
    Require(liveAllocations == 0);

    LibreSsl3SslCtx sentinelPrototype{};
    std::memset(&sentinelPrototype, 0xa5, sizeof(sentinelPrototype));
    const ReadOnlyPage sentinelPage(&sentinelPrototype, sizeof(sentinelPrototype));
    auto* const sentinelCtx = sentinelPage.As<LibreSsl3SslCtx>();
    Require(SSL_CTX_set_ciphersuites_nid_postfix(sentinelCtx, "BOGUS") == 0);
    RequireNoCipherMatch();
    Require(std::memcmp(sentinelPage.As<void>(), &sentinelPrototype, sizeof(sentinelPrototype)) == 0);
    Require(liveAllocations == 0);
    g_cipherHostWriteAddr = reinterpret_cast<std::uintptr_t>(&sentinelCtx->cipherListTls13);
    g_cipherHostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&CipherHostWriteHook);
    errno = 71;
    thrown = false;
    try {
        SSL_CTX_set_ciphersuites_nid_postfix(sentinelCtx, "TLS_AES_128_GCM_SHA256");
    } catch (const std::runtime_error&) {
        thrown = errno == 71;
    }
    Require(thrown && g_cipherHostWriteHits == 1);
    Require(std::memcmp(sentinelPage.As<void>(), &sentinelPrototype, sizeof(sentinelPrototype)) == 0);
    Require(liveAllocations == 0);

    MappedContext writableContext;
    g_cipherHostWriteAddr = reinterpret_cast<std::uintptr_t>(&writableContext.Get()->cipherListTls13);
    g_cipherHostWriteHits = 0;
    errno = 71;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(writableContext.Get(), "TLS_AES_128_GCM_SHA256") == 1);
    Require(errno == 71 && g_cipherHostWriteHits == 2);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    sk_free_nid_postfix(Stored(writableContext.Ref()));
    writableContext.Get()->cipherListTls13 = nullptr;
    Require(liveAllocations == 0);

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(writableContext.Page(), writableContext.PageSize());
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(writableContext.Page()), writableContext.PageSize())) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(writableContext.Page()), writableContext.PageSize(), ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(writableContext.Page()), writableContext.PageSize(), ignore, nullptr);
            Require(SSL_CTX_set_ciphersuites_nid_postfix(writableContext.Get(), "TLS_AES_128_GCM_SHA256") == 1);
            const auto* trackedStack = Stored(writableContext.Ref());
            Require(trackedStack != nullptr && trackedStack->num == 1 && StoredId(trackedStack, 0) == 0x03001301u);
            sk_free_nid_postfix(Stored(writableContext.Ref()));
            writableContext.Get()->cipherListTls13 = nullptr;
            Require(liveAllocations == 0);
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(writableContext.Page(), writableContext.PageSize());
    }
#endif

    auto* const existingStack = sk_new_nid_postfix(nullptr);
    Require(existingStack != nullptr);
    const std::size_t before = liveAllocations;
    LibreSsl3SslCtx ownedPrototype{};
    ownedPrototype.cipherListTls13 = existingStack;
    const ReadOnlyPage ownedPage(&ownedPrototype, sizeof(ownedPrototype));
    errno = 71;
    thrown = false;
    try {
        SSL_CTX_set_ciphersuites_nid_postfix(ownedPage.As<LibreSsl3SslCtx>(), "TLS_AES_128_GCM_SHA256");
    } catch (const std::runtime_error&) {
        thrown = errno == 71;
    }
    Require(thrown);
    Require(liveAllocations == before);
    Require(ownedPage.As<LibreSsl3SslCtx>()->cipherListTls13 == existingStack);
    sk_free_nid_postfix(existingStack);
    Require(liveAllocations == 0);
}

}

int main() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Callocate_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch), reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    SingleSuites();
    MixedList();
    UnmatchedLists();
    EmptyList();
    AliasNames();
    ParentContextSuites();
    NullArguments();
    ReallocationFailure();
    LongList();
    UnreadableList();
    UnreadableAndReadOnlyContext();
    Require(liveAllocations == 0);
    std::puts("libSceLibreSsl3 SSL_CTX_set_ciphersuites tests passed");
}
