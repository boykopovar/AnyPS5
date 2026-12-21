#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

template <typename TAction>
void RequireFault(TAction action, const char* function) {
    errno = 71;
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        faulted = errno == 71 && message.starts_with(function) && message.find("faults on") != std::string::npos;
    }
    Require(faulted, "inaccessible guest object faults");
}

class GuardedPages {
public:
    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "guarded pages allocation");
        DWORD previous = 0;
        Require(VirtualProtect(base + bytes, bytes, PAGE_NOACCESS, &previous) != 0, "guarded pages protection");
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0, "page size");
        bytes = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "guarded pages mapping");
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + bytes, bytes, PROT_NONE) == 0, "guarded pages protection");
#endif
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, bytes * 2);
#endif
    }

    template <typename T>
    T* Inaccessible() const {
        return reinterpret_cast<T*>(base + bytes);
    }

    template <typename T>
    T* Writable() const {
        return reinterpret_cast<T*>(base);
    }

    void ReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, bytes, PAGE_READONLY, &previous) != 0, "guarded pages protection");
#else
        Require(mprotect(base, bytes, PROT_READ) == 0, "guarded pages protection");
#endif
    }

private:
    unsigned char* base = nullptr;
    std::size_t bytes = 0;
};

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

template<typename T>
T* NewGuest() {
    auto* value = static_cast<T*>(calloc_nid_postfix(1, sizeof(T)));
    Require(value != nullptr, "guest allocation");
    return value;
}

void Run() {
    const long baseline = allocations;

    auto* certificate = NewGuest<LibreSslX509>();
    certificate->references = 1;
    auto* session = NewGuest<LibreSslSession>();
    session->references = 1;
    session->peer = certificate;
    auto* ssl = NewGuest<LibreSslSsl>();
    ssl->session = session;

    Require(SSL_get1_session_nid_postfix(ssl) == session, "the session is returned");
    Require(session->references == 2, "the session reference is taken");

    Require(SSL_get_peer_certificate_nid_postfix(ssl) == certificate, "the peer certificate is returned");
    Require(certificate->references == 2, "the peer certificate reference is taken");

    ssl->session = nullptr;
    Require(SSL_get1_session_nid_postfix(ssl) == nullptr, "a connection without a session has none");
    Require(SSL_get_peer_certificate_nid_postfix(ssl) == nullptr, "a connection without a session has no peer certificate");

    Require(SSL_get_peer_certificate_nid_postfix(nullptr) == nullptr, "a null connection has no peer certificate");

    ssl->session = session;
    session->peer = nullptr;
    Require(SSL_get_peer_certificate_nid_postfix(ssl) == nullptr, "a session without a peer has no peer certificate");

    ssl->session = nullptr;

    auto* setSession = NewGuest<LibreSslSession>();
    setSession->references = 1;
    setSession->verifyResult = 33;
    Require(SSL_set_session_nid_postfix(ssl, setSession) == 1, "the session is adopted");
    Require(ssl->session == setSession && setSession->references == 2 && ssl->verifyResult == 33, "the adopted session is referenced and its result copied");
    GuardedPages pages;
    auto* inaccessibleSsl = pages.Inaccessible<LibreSslSsl>();
    auto* inaccessibleSession = pages.Inaccessible<LibreSslSession>();
    RequireFault([&] { SSL_set_session_nid_postfix(inaccessibleSsl, setSession); }, "SSL_set_session_nid_postfix");
    Require(setSession->references == 2, "an inaccessible connection leaves the session untouched");
    RequireFault([&] { SSL_set_session_nid_postfix(inaccessibleSsl, nullptr); }, "SSL_set_session_nid_postfix");
    RequireFault([&] { SSL_set_session_nid_postfix(ssl, inaccessibleSession); }, "SSL_set_session_nid_postfix");
    Require(ssl->session == setSession && setSession->references == 2, "an inaccessible session leaves the connection untouched");
    RequireFault([&] { SSL_SESSION_free_nid_postfix(inaccessibleSession); }, "SSL_SESSION_free_nid_postfix");
    {
        GuardedPages readOnlyPages;
        auto* readOnlySession = readOnlyPages.Writable<LibreSslSession>();
        LibreSslSession sessionBytes {};
        sessionBytes.references = 2;
        sessionBytes.verifyResult = 17;
        std::memcpy(readOnlySession, &sessionBytes, sizeof(sessionBytes));
        readOnlyPages.ReadOnly();
        RequireFault([&] { SSL_SESSION_free_nid_postfix(readOnlySession); }, "SSL_SESSION_free_nid_postfix");
        Require(std::memcmp(readOnlySession, &sessionBytes, sizeof(sessionBytes)) == 0, "a read-only session is untouched by a free");
    }
    {
        GuardedPages readOnlyPages;
        auto* readOnlySsl = readOnlyPages.Writable<LibreSslSsl>();
        LibreSslSsl sslBytes {};
        sslBytes.session = setSession;
        sslBytes.verifyResult = 99;
        std::memcpy(readOnlySsl, &sslBytes, sizeof(sslBytes));
        auto* candidate = NewGuest<LibreSslSession>();
        candidate->references = 1;
        candidate->verifyResult = 41;
        readOnlyPages.ReadOnly();
        RequireFault([&] { SSL_set_session_nid_postfix(readOnlySsl, candidate); }, "SSL_set_session_nid_postfix");
        Require(std::memcmp(readOnlySsl, &sslBytes, sizeof(sslBytes)) == 0, "a read-only connection is untouched");
        Require(candidate->references == 1, "a refused session keeps its caller reference");
        free_nid_postfix(candidate);
    }
    {
        GuardedPages readOnlyPages;
        auto* readOnlySession = readOnlyPages.Writable<LibreSslSession>();
        LibreSslSession sessionBytes {};
        sessionBytes.references = 1;
        sessionBytes.verifyResult = 58;
        std::memcpy(readOnlySession, &sessionBytes, sizeof(sessionBytes));
        readOnlyPages.ReadOnly();
        RequireFault([&] { SSL_set_session_nid_postfix(ssl, readOnlySession); }, "SSL_set_session_nid_postfix");
        Require(std::memcmp(readOnlySession, &sessionBytes, sizeof(sessionBytes)) == 0, "a read-only candidate session is untouched");
        Require(ssl->session == setSession && setSession->references == 2 && ssl->verifyResult == 33, "a refused session leaves the connection untouched");
    }
    {
        GuardedPages oldPages;
        auto* oldSsl = oldPages.Writable<LibreSslSsl>();
        LibreSslSsl sslBytes {};
        sslBytes.session = oldPages.Inaccessible<LibreSslSession>();
        sslBytes.verifyResult = 11;
        std::memcpy(oldSsl, &sslBytes, sizeof(sslBytes));
        auto* fresh = NewGuest<LibreSslSession>();
        fresh->references = 3;
        fresh->verifyResult = 77;
        RequireFault([&] { SSL_set_session_nid_postfix(oldSsl, fresh); }, "SSL_set_session_nid_postfix");
        Require(fresh->references == 3, "an unreadable old session leaves the new reference count unchanged");
        Require(oldSsl->session == oldPages.Inaccessible<LibreSslSession>() && oldSsl->verifyResult == 11, "the connection keeps its unreadable session");
        free_nid_postfix(fresh);
    }
    Require(SSL_set_session_nid_postfix(ssl, nullptr) == 1, "the session is cleared");
    Require(ssl->session == nullptr && setSession->references == 1, "the cleared session keeps the caller reference");
    SSL_SESSION_free_nid_postfix(setSession);
    SSL_SESSION_free_nid_postfix(nullptr);

    RequireFault([&] { SSL_get_peer_cert_chain_nid_postfix(pages.Inaccessible<LibreSslSsl>()); }, "SSL_get_peer_cert_chain_nid_postfix");
    Require(SSL_get_peer_cert_chain_nid_postfix(nullptr) == nullptr, "a null connection has no peer chain");
    ssl->session = nullptr;
    Require(SSL_get_peer_cert_chain_nid_postfix(ssl) == nullptr, "a connection without a session has no peer chain");
    auto* chainSession = NewGuest<LibreSslSession>();
    ssl->session = chainSession;
    bool threw = false;
    try {
        SSL_get_peer_cert_chain_nid_postfix(ssl);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        threw = message.starts_with("SSL_get_peer_cert_chain_nid_postfix") && message.find("not implemented") != std::string::npos;
    }
    Require(threw, "a non-null session chain is unimplemented");
    ssl->session = nullptr;
    free_nid_postfix(chainSession);
    {
        GuardedPages readOnlyPages;
        auto* readOnlySsl = readOnlyPages.Writable<LibreSslSsl>();
        LibreSslSsl sslBytes {};
        std::memcpy(readOnlySsl, &sslBytes, sizeof(sslBytes));
        readOnlyPages.ReadOnly();
        Require(SSL_get_peer_cert_chain_nid_postfix(readOnlySsl) == nullptr, "a read-only connection without a session has no peer chain");
        Require(std::memcmp(readOnlySsl, &sslBytes, sizeof(sslBytes)) == 0, "a read-only connection is untouched by the chain query");
    }

    free_nid_postfix(ssl);
    free_nid_postfix(session);
    free_nid_postfix(certificate);
    Require(allocations == baseline, "the fixtures are released");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "session accessors threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl session accessor tests passed");
    return 0;
}
