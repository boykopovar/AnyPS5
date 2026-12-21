#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

struct TestCertKey {
    void* x509;
    void* privatekey;
    const void* digest;
};

struct TestCert {
    TestCertKey* key;
    TestCertKey pkeys[8];
    unsigned char rest[56];
};

struct TestSession {
    unsigned char beforePeer[128];
    void* peer;
    std::int64_t verifyResult;
    std::int64_t timeout;
    std::int64_t time;
    std::int32_t references;
    std::int32_t padding;
    const void* cipher;
    unsigned char rest[56];
};

struct TestSsl {
    unsigned char beforeCert[80];
    TestCert* cert;
    unsigned char beforeSession[40];
    TestSession* session;
    unsigned char beforeVerifyResult[24];
    std::int64_t verifyResult;
    unsigned char rest[64];
};

static_assert(sizeof(TestCertKey) == 24 && sizeof(TestCert) == 256);
static_assert(sizeof(TestSession) == 232 && offsetof(TestSession, peer) == 128 && offsetof(TestSession, verifyResult) == 136 && offsetof(TestSession, references) == 160 && offsetof(TestSession, cipher) == 168);
static_assert(sizeof(TestSsl) == 232 && offsetof(TestSsl, cert) == 80 && offsetof(TestSsl, session) == 128 && offsetof(TestSsl, verifyResult) == 160);

static const LibreSslSsl* Connection(const TestSsl* ssl) {
    return reinterpret_cast<const LibreSslSsl*>(ssl);
}

static LibreSslSsl* MutableConnection(TestSsl* ssl) {
    return reinterpret_cast<LibreSslSsl*>(ssl);
}

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL session check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> static void RequireFault(TAction action, const char* function, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Require(message.starts_with(function) && message.find("faults on") != std::string::npos, location);
        return;
    }
    Require(false, location);
}

class GuardedPages {
public:
    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + bytes, bytes, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        bytes = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + bytes, bytes, PROT_NONE) == 0);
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
        Require(VirtualProtect(base, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, bytes, PROT_READ) == 0);
#endif
    }

private:
    unsigned char* base = nullptr;
    std::size_t bytes = 0;
};

static void TestGetSession() {
    TestSession session {};
    TestCert cert {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_session_nid_postfix(nullptr); }, "SSL_get_session_nid_postfix");
    Require(SSL_get_session_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.cert = &cert;
    ssl.session = &session;
    Require(reinterpret_cast<TestSession*>(SSL_get_session_nid_postfix(Connection(&ssl))) == &session);
}

static void TestCurrentCipher() {
    int cipher = 0;
    TestSession session {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_current_cipher_nid_postfix(nullptr); }, "SSL_get_current_cipher_nid_postfix");
    Require(SSL_get_current_cipher_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.session = &session;
    Require(SSL_get_current_cipher_nid_postfix(Connection(&ssl)) == nullptr);
    session.cipher = &cipher;
    Require(SSL_get_current_cipher_nid_postfix(Connection(&ssl)) == &cipher);
}

static void TestGetCertificate() {
    int x509 = 0;
    int other = 0;
    int key = 0;
    TestCert cert {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_certificate_nid_postfix(nullptr); }, "SSL_get_certificate_nid_postfix");
    Require(SSL_get_certificate_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.cert = &cert;
    RequireFault([&] { SSL_get_certificate_nid_postfix(Connection(&ssl)); }, "SSL_get_certificate_nid_postfix");
    cert.pkeys[0].x509 = &other;
    cert.pkeys[2].x509 = &x509;
    cert.pkeys[2].privatekey = &key;
    cert.key = &cert.pkeys[1];
    Require(SSL_get_certificate_nid_postfix(Connection(&ssl)) == nullptr);
    cert.key = &cert.pkeys[2];
    Require(SSL_get_certificate_nid_postfix(Connection(&ssl)) == &x509);
}

static void TestGetPrivateKey() {
    int x509 = 0;
    int key = 0;
    int other = 0;
    TestCert cert {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_privatekey_nid_postfix(nullptr); }, "SSL_get_privatekey_nid_postfix");
    Require(SSL_get_privatekey_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.cert = &cert;
    RequireFault([&] { SSL_get_privatekey_nid_postfix(Connection(&ssl)); }, "SSL_get_privatekey_nid_postfix");
    cert.pkeys[0].privatekey = &other;
    cert.pkeys[3].x509 = &x509;
    cert.pkeys[3].privatekey = &key;
    cert.key = &cert.pkeys[1];
    Require(SSL_get_privatekey_nid_postfix(Connection(&ssl)) == nullptr);
    cert.key = &cert.pkeys[3];
    Require(SSL_get_privatekey_nid_postfix(Connection(&ssl)) == &key);
}

static void TestSessionSetAndFree() {
    TestSession session {};
    session.references = 2;
    SSL_SESSION_free_nid_postfix(nullptr);
    SSL_SESSION_free_nid_postfix(reinterpret_cast<LibreSslSession*>(&session));
    Require(session.references == 1);
    TestSsl ssl {};
    session = {};
    session.references = 1;
    session.verifyResult = 21;
    Require(SSL_set_session_nid_postfix(MutableConnection(&ssl), reinterpret_cast<LibreSslSession*>(&session)) == 1);
    Require(ssl.session == &session && session.references == 2 && ssl.verifyResult == 21);
    Require(SSL_set_session_nid_postfix(MutableConnection(&ssl), nullptr) == 1);
    Require(ssl.session == nullptr && session.references == 1);
    session.references = 2;
    SSL_SESSION_free_nid_postfix(reinterpret_cast<LibreSslSession*>(&session));
    Require(session.references == 1);

    GuardedPages pages;
    auto* inaccessibleSsl = pages.Inaccessible<LibreSslSsl>();
    auto* inaccessibleSession = pages.Inaccessible<LibreSslSession>();
    TestSession other {};
    other.references = 1;
    other.verifyResult = 8;
    errno = 71;
    RequireFault([&] { SSL_set_session_nid_postfix(inaccessibleSsl, reinterpret_cast<LibreSslSession*>(&other)); }, "SSL_set_session_nid_postfix");
    Require(errno == 71 && other.references == 1);
    errno = 71;
    RequireFault([&] { SSL_set_session_nid_postfix(inaccessibleSsl, nullptr); }, "SSL_set_session_nid_postfix");
    Require(errno == 71);
    errno = 71;
    RequireFault([&] { SSL_set_session_nid_postfix(MutableConnection(&ssl), inaccessibleSession); }, "SSL_set_session_nid_postfix");
    Require(errno == 71 && ssl.session == nullptr);
    errno = 71;
    RequireFault([&] { SSL_SESSION_free_nid_postfix(inaccessibleSession); }, "SSL_SESSION_free_nid_postfix");
    Require(errno == 71);
    TestSsl staleSsl {};
    staleSsl.session = pages.Inaccessible<TestSession>();
    staleSsl.verifyResult = 11;
    TestSession fresh {};
    fresh.references = 3;
    fresh.verifyResult = 77;
    errno = 71;
    RequireFault([&] { SSL_set_session_nid_postfix(MutableConnection(&staleSsl), reinterpret_cast<LibreSslSession*>(&fresh)); }, "SSL_set_session_nid_postfix");
    Require(errno == 71 && fresh.references == 3 && staleSsl.session == pages.Inaccessible<TestSession>() && staleSsl.verifyResult == 11);
    {
        GuardedPages readOnlyPages;
        TestSession sessionBytes {};
        sessionBytes.references = 2;
        sessionBytes.verifyResult = 17;
        auto* readOnlySession = readOnlyPages.Writable<TestSession>();
        std::memcpy(readOnlySession, &sessionBytes, sizeof(sessionBytes));
        readOnlyPages.ReadOnly();
        errno = 71;
        RequireFault([&] { SSL_SESSION_free_nid_postfix(reinterpret_cast<LibreSslSession*>(readOnlySession)); }, "SSL_SESSION_free_nid_postfix");
        Require(errno == 71 && std::memcmp(readOnlySession, &sessionBytes, sizeof(sessionBytes)) == 0);
    }
    {
        GuardedPages readOnlyPages;
        TestSsl sslBytes {};
        sslBytes.verifyResult = 99;
        auto* readOnlySsl = readOnlyPages.Writable<TestSsl>();
        std::memcpy(readOnlySsl, &sslBytes, sizeof(sslBytes));
        TestSession candidate {};
        candidate.references = 1;
        candidate.verifyResult = 41;
        readOnlyPages.ReadOnly();
        errno = 71;
        RequireFault([&] { SSL_set_session_nid_postfix(MutableConnection(readOnlySsl), reinterpret_cast<LibreSslSession*>(&candidate)); }, "SSL_set_session_nid_postfix");
        Require(errno == 71 && std::memcmp(readOnlySsl, &sslBytes, sizeof(sslBytes)) == 0 && candidate.references == 1);
    }
    {
        GuardedPages readOnlyPages;
        TestSession sessionBytes {};
        sessionBytes.references = 1;
        sessionBytes.verifyResult = 58;
        auto* readOnlySession = readOnlyPages.Writable<TestSession>();
        std::memcpy(readOnlySession, &sessionBytes, sizeof(sessionBytes));
        TestSession existing {};
        existing.references = 1;
        TestSsl conn {};
        conn.session = &existing;
        conn.verifyResult = 33;
        readOnlyPages.ReadOnly();
        errno = 71;
        RequireFault([&] { SSL_set_session_nid_postfix(MutableConnection(&conn), reinterpret_cast<LibreSslSession*>(readOnlySession)); }, "SSL_set_session_nid_postfix");
        Require(errno == 71 && std::memcmp(readOnlySession, &sessionBytes, sizeof(sessionBytes)) == 0 && conn.session == &existing && existing.references == 1 && conn.verifyResult == 33);
    }
    Require(SSL_set_session_nid_postfix(MutableConnection(&ssl), reinterpret_cast<LibreSslSession*>(&other)) == 1);
    Require(ssl.session == &other && other.references == 2 && ssl.verifyResult == 8);
    Require(SSL_set_session_nid_postfix(MutableConnection(&ssl), nullptr) == 1);
    Require(ssl.session == nullptr && other.references == 1);
}

static void TestPeerCertChain() {
    TestSsl ssl {};
    int session = 0;
    Require(SSL_get_peer_cert_chain_nid_postfix(nullptr) == nullptr);
    Require(SSL_get_peer_cert_chain_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.session = reinterpret_cast<TestSession*>(&session);
    bool threw = false;
    try {
        SSL_get_peer_cert_chain_nid_postfix(Connection(&ssl));
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        threw = message.starts_with("SSL_get_peer_cert_chain_nid_postfix") && message.find("not implemented") != std::string::npos;
    }
    Require(threw);
    ssl.session = nullptr;
    GuardedPages pages;
    errno = 71;
    RequireFault([&] { SSL_get_peer_cert_chain_nid_postfix(pages.Inaccessible<LibreSslSsl>()); }, "SSL_get_peer_cert_chain_nid_postfix");
    Require(errno == 71);
    {
        GuardedPages readOnlyPages;
        TestSsl sslBytes {};
        auto* readOnlySsl = readOnlyPages.Writable<TestSsl>();
        std::memcpy(readOnlySsl, &sslBytes, sizeof(sslBytes));
        readOnlyPages.ReadOnly();
        Require(SSL_get_peer_cert_chain_nid_postfix(Connection(readOnlySsl)) == nullptr);
        Require(std::memcmp(readOnlySsl, &sslBytes, sizeof(sslBytes)) == 0);
    }
}

int main() {
    TestGetSession();
    TestCurrentCipher();
    TestGetCertificate();
    TestGetPrivateKey();
    TestSessionSetAndFree();
    TestPeerCertChain();
    return 0;
}
