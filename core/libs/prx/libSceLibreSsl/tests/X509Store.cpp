#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<unsigned char>;

constexpr std::uint64_t MallocFailureCode = (11ull << 24) | (0xfffull << 12) | 65;
constexpr std::uint64_t CertAlreadyInHashTableCode = (11ull << 24) | (0xfffull << 12) | 101;

struct Stack {
    std::int32_t num;
    char** data;
    std::int32_t sorted;
    std::int32_t numAlloc;
    int (APS5_VABI* comp)(const void*, const void*);
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

template<typename TAction>
void RequireThrows(TAction action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, message);
}

template<typename TAction>
void RequireInvalidArgument(TAction action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::exception&) {
    }
    Require(false, message);
}

template<typename TAction>
void RequireFault(TAction action, const char* function, const char* message) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        if (std::strncmp(error.what(), function, std::strlen(function)) == 0 && std::strstr(error.what(), "faults on")) return;
    }
    Require(false, message);
}

void RequireEmptyStack(const void* pointer, bool comparator, const char* message) {
    const auto* stack = static_cast<const Stack*>(pointer);
    Require(stack && stack->num == 0 && stack->sorted == 0 && stack->numAlloc == 4 && stack->data, message);
    Require((stack->comp != nullptr) == comparator, message);
    for (int index = 0; index < 4; ++index) Require(stack->data[index] == nullptr, message);
}

char* GuestString(const char* text) {
    auto* copy = static_cast<char*>(malloc_nid_postfix(std::strlen(text) + 1));
    std::strcpy(copy, text);
    return copy;
}

void NewStore() {
    auto* store = X509_STORE_new_nid_postfix();
    Require(store, "store is allocated");
    Require(store->cache == 1 && store->references == 1 && store->exData == nullptr, "store fields start as LibreSSL sets them");
    RequireEmptyStack(store->objects, true, "object cache is an empty stack with a comparator");
    RequireEmptyStack(store->lookupMethods, false, "lookup methods are an empty stack without a comparator");
    for (void* callback : store->callbacks) Require(callback == nullptr, "callbacks start unset");
    const auto* param = store->param;
    Require(param && param->name == nullptr && param->checkTime == 0 && param->inheritanceFlags == 0 && param->flags == 0
        && param->purpose == 0 && param->trust == 0 && param->depth == -1 && param->policies == nullptr, "verify parameters start zeroed with depth -1");
    const auto* id = param->id;
    Require(id && id->hosts == nullptr && id->hostFlags == 0 && id->peerName == nullptr && id->email == nullptr
        && id->emailLength == 0 && id->ip == nullptr && id->ipLength == 0, "verify parameter identity starts zeroed");
    X509_STORE_free_nid_postfix(store);
}

void Flags() {
    auto* store = X509_STORE_new_nid_postfix();
    Require(X509_STORE_set_flags_nid_postfix(store, 0x1) == 1 && store->param->flags == 0x1, "flags are set");
    Require(X509_STORE_set_flags_nid_postfix(store, 0x8000) == 1 && store->param->flags == 0x8001, "flags accumulate");
    Require(X509_STORE_set_flags_nid_postfix(store, 0) == 1 && store->param->flags == 0x8001, "no flags change nothing");
    for (std::uint64_t policy : {0x100ull, 0x200ull, 0x400ull, 0x80ull}) {
        store->param->flags = 0;
        Require(X509_STORE_set_flags_nid_postfix(store, policy) == 1 && store->param->flags == (policy | 0x80), "a policy flag turns on the policy check");
    }
    store->param->flags = 0;
    Require(X509_STORE_set_flags_nid_postfix(store, 0x8000000000000000ull) == 1 && store->param->flags == 0x8000000000000000ull, "all 64 flag bits are kept");
    Require(store->param->inheritanceFlags == 0, "inheritance flags are left alone");
    RequireInvalidArgument([] { X509_STORE_set_flags_nid_postfix(nullptr, 1); }, "null store");
    LibreSslX509 certificate {};
    RequireFault([&] { X509_STORE_add_cert_nid_postfix(nullptr, &certificate); }, "X509_STORE_add_cert_nid_postfix", "add_cert on a null store");
    auto* param = store->param;
    store->param = nullptr;
    RequireInvalidArgument([&] { X509_STORE_set_flags_nid_postfix(store, 1); }, "store without verify parameters");
    store->param = param;
    X509_STORE_free_nid_postfix(store);
}

void References() {
    X509_STORE_free_nid_postfix(nullptr);
    auto* store = X509_STORE_new_nid_postfix();
    store->references = 2;
    X509_STORE_free_nid_postfix(store);
    Require(store->references == 1 && store->param && store->param->depth == -1, "a shared store stays allocated");
    X509_STORE_free_nid_postfix(store);
}

void Identity() {
    auto* store = X509_STORE_new_nid_postfix();
    auto* id = store->param->id;
    id->peerName = GuestString("peer");
    id->email = GuestString("user@example.com");
    id->ip = reinterpret_cast<unsigned char*>(GuestString("ip"));
    auto* hosts = static_cast<Stack*>(malloc_nid_postfix(sizeof(Stack)));
    hosts->data = static_cast<char**>(malloc_nid_postfix(sizeof(char*) * 4));
    hosts->data[0] = GuestString("a.example");
    hosts->data[1] = nullptr;
    hosts->data[2] = GuestString("b.example");
    hosts->num = 3;
    hosts->numAlloc = 4;
    hosts->sorted = 0;
    hosts->comp = nullptr;
    id->hosts = hosts;
    store->exData = malloc_nid_postfix(sizeof(Stack));
    static_cast<Stack*>(store->exData)->data = nullptr;
    X509_STORE_free_nid_postfix(store);
}

void Unsupported() {
    auto* store = X509_STORE_new_nid_postfix();
    static_cast<Stack*>(store->objects)->num = 2;
    X509_STORE_free_nid_postfix(store);

    store = X509_STORE_new_nid_postfix();
    static_cast<Stack*>(store->objects)->data = nullptr;
    static_cast<Stack*>(store->objects)->num = 1;
    RequireInvalidArgument([&] { X509_STORE_free_nid_postfix(store); }, "null element array");
    Require(store->references == 1, "a malformed object stack keeps the reference");
    static_cast<Stack*>(store->objects)->num = 0;
    X509_STORE_free_nid_postfix(store);

    store = X509_STORE_new_nid_postfix();
    Require(X509_STORE_add_lookup_nid_postfix(store, X509_LOOKUP_file_nid_postfix()) != nullptr, "a lookup to keep");
    auto* objects = static_cast<Stack*>(store->objects);
    LibreSslX509Crl crl {};
    LibreSslX509Object entry{LibreSslX509LookupCrl, 0, &crl};
    objects->data[0] = reinterpret_cast<char*>(&entry);
    objects->num = 1;
    RequireThrows([&] { X509_STORE_free_nid_postfix(store); }, "a store holding a CRL");
    Require(store->references == 1 && static_cast<Stack*>(store->lookupMethods)->num == 1,
        "a refused free keeps the reference and the lookups");
    objects->data[0] = nullptr;
    objects->num = 0;
    X509_STORE_free_nid_postfix(store);
}

void LookupStack() {
    auto* store = X509_STORE_new_nid_postfix();
    auto* lookups = static_cast<Stack*>(store->lookupMethods);
    auto* method = X509_LOOKUP_file_nid_postfix();
    lookups->numAlloc = 0;
    RequireInvalidArgument([&] { X509_STORE_add_lookup_nid_postfix(store, method); }, "a stack without room to grow");
    Require(lookups->num == 0, "a refused lookup leaves the stack empty");
    lookups->numAlloc = 4;
    lookups->num = -1;
    RequireInvalidArgument([&] { X509_STORE_add_lookup_nid_postfix(store, method); }, "a negative count");
    lookups->num = 0;
    X509_STORE_free_nid_postfix(store);
}

void AddNullCrl() {
    ERR_clear_error_nid_postfix();
    auto* store = X509_STORE_new_nid_postfix();
    Require(store != nullptr, "allocate a CRL test store");
    std::array<unsigned char, sizeof(LibreSslX509Store)> before{};
    std::memcpy(before.data(), store, before.size());
    LibreSslPutError_nid_no_patch(8, 0xfff, 101);
    LibreSslPutError_nid_no_patch(8, 0xfff, 102);
    constexpr std::uint64_t firstError = 0x08fff065;
    constexpr std::uint64_t lastError = 0x08fff066;
    Require(X509_STORE_add_crl_nid_postfix(store, nullptr) == 0, "a null CRL returns zero");
    Require(X509_STORE_add_crl_nid_postfix(reinterpret_cast<LibreSslX509Store*>(1), nullptr) == 0, "a null CRL does not access the store");
    Require(ERR_peek_error_nid_postfix() == firstError, "a null CRL preserves the oldest queued error");
    Require(ERR_get_error_nid_postfix() == (std::uint64_t{8} << 24 | std::uint64_t{0xfff} << 12 | 101)
        && ERR_get_error_nid_postfix() == lastError && ERR_get_error_nid_postfix() == 0, "a null CRL preserves the full error queue");
    Require(std::memcmp(before.data(), store, before.size()) == 0, "a null CRL leaves the store unchanged");
    X509_STORE_free_nid_postfix(store);

    LibreSslX509Crl crl{};
    RequireFault([&] { X509_STORE_add_crl_nid_postfix(nullptr, &crl); }, "X509_STORE_add_crl_nid_postfix", "add_crl on a null store");
}

struct TestCrl {
    LibreSslX509Name issuer{};
    LibreSslX509CrlInfo info{};
    LibreSslX509Crl crl{};

    TestCrl(const char* issuerEncoding, unsigned char hashByte) {
        issuer.canonEnc = reinterpret_cast<unsigned char*>(const_cast<char*>(issuerEncoding));
        issuer.canonEnclen = static_cast<int>(std::strlen(issuerEncoding));
        info.issuer = &issuer;
        crl.crl = &info;
        crl.references = 1;
        std::memset(crl.sha1Hash, hashByte, sizeof(crl.sha1Hash));
        crl.sha1Hash[sizeof(crl.sha1Hash) - 1] = 0x5a;
    }
};

const LibreSslX509Object* StoredObject(const LibreSslX509Store* store, int index) {
    const auto* objects = static_cast<const Stack*>(store->objects);
    return reinterpret_cast<const LibreSslX509Object*>(objects->data[index]);
}

void ReleaseObjects(LibreSslX509Store* store) {
    auto* objects = static_cast<Stack*>(store->objects);
    for (int index = 0; index < objects->num; ++index) free_nid_postfix(objects->data[index]);
    objects->num = 0;
    X509_STORE_free_nid_postfix(store);
}

void AddCrl() {
    ERR_clear_error_nid_postfix();
    auto* store = X509_STORE_new_nid_postfix();
    Require(store != nullptr, "allocate a CRL store");
    TestCrl first("issuer a", 0x11);
    Require(X509_STORE_add_crl_nid_postfix(store, &first.crl) == 1, "a new CRL is stored");
    Require(first.crl.references == 2, "the store holds a CRL reference");
    Require(static_cast<const Stack*>(store->objects)->num == 1, "the store holds one object");
    Require(StoredObject(store, 0)->type == LibreSslX509LookupCrl && StoredObject(store, 0)->data == &first.crl,
        "the stored object is the CRL");
    Require(ERR_peek_error_nid_postfix() == 0, "storing a CRL queues no error");

    constexpr std::uint64_t alreadyStored = std::uint64_t{11} << 24 | std::uint64_t{0xfff} << 12 | 101;
    Require(X509_STORE_add_crl_nid_postfix(store, &first.crl) == 0, "the same CRL is refused");
    Require(ERR_get_error_nid_postfix() == alreadyStored && ERR_get_error_nid_postfix() == 0, "a refused CRL queues one error");
    Require(first.crl.references == 2, "a refused CRL keeps its references");

    TestCrl copy("issuer a", 0x11);
    Require(X509_STORE_add_crl_nid_postfix(store, &copy.crl) == 0, "a CRL with the same issuer and hash is refused");
    Require(ERR_get_error_nid_postfix() == alreadyStored, "a duplicate CRL queues the hash table error");
    Require(copy.crl.references == 1, "a duplicate CRL keeps its references");

    TestCrl newer("issuer a", 0x22);
    Require(X509_STORE_add_crl_nid_postfix(store, &newer.crl) == 1, "a CRL with another hash from the same issuer is stored");
    TestCrl other("issuer b", 0x11);
    Require(X509_STORE_add_crl_nid_postfix(store, &other.crl) == 1, "a CRL with the same hash from another issuer is stored");
    copy.crl.sha1Hash[0] = 0x12;
    Require(X509_STORE_add_crl_nid_postfix(store, &copy.crl) == 1, "every hash byte takes part in the match");
    Require(static_cast<const Stack*>(store->objects)->num == 4, "the store holds four CRLs");

    LibreSslX509Name subject{};
    subject.canonEnc = reinterpret_cast<unsigned char*>(const_cast<char*>("issuer a"));
    subject.canonEnclen = 8;
    unsigned char encoding[] = {0x30, 0x00};
    LibreSslX509CertInfo certificateInfo{};
    certificateInfo.subject = &subject;
    certificateInfo.enc.enc = encoding;
    certificateInfo.enc.len = sizeof(encoding);
    LibreSslX509 certificate{};
    certificate.certificateInfo = &certificateInfo;
    certificate.references = 1;
    Require(X509_STORE_add_cert_nid_postfix(store, &certificate) == 1, "a certificate named like a CRL issuer is stored beside it");
    Require(X509_STORE_add_cert_nid_postfix(store, &certificate) == 0, "the certificate is refused a second time");
    Require(ERR_get_error_nid_postfix() == alreadyStored, "a duplicate certificate queues the hash table error");
    Require(certificate.references == 2, "the store holds one certificate reference");
    Require(ERR_peek_error_nid_postfix() == 0, "no other error is queued");

    TestCrl missing("issuer a", 0x33);
    missing.crl.crl = nullptr;
    RequireInvalidArgument([&] { X509_STORE_add_crl_nid_postfix(store, &missing.crl); }, "a CRL without info is rejected");
    Require(missing.crl.references == 1, "a rejected CRL keeps its references");
    Require(static_cast<const Stack*>(store->objects)->num == 5, "a rejected CRL is not stored");
    RequireThrows([&] { X509_STORE_free_nid_postfix(store); }, "a store containing certificates and CRLs refuses free");
    Require(store->references == 1 && static_cast<const Stack*>(store->objects)->num == 5
        && certificate.references == 2 && first.crl.references == 2,
        "a refused mixed-store free leaves the store and retained objects intact");
    ReleaseObjects(store);
}

const char* Host(const LibreSslX509VerifyParam* param, int index) {
    const auto* hosts = static_cast<const Stack*>(param->id->hosts);
    return hosts && index < hosts->num ? hosts->data[index] : nullptr;
}

int HostCount(const LibreSslX509VerifyParam* param) {
    const auto* hosts = static_cast<const Stack*>(param->id->hosts);
    return hosts ? hosts->num : -1;
}

template<typename TAction>
void RequireRejected(TAction action, const char* message) {
    errno = 71;
    RequireInvalidArgument(action, message);
    Require(errno == 71, message);
}

class FencedPages {
public:
    FencedPages() {
#ifdef _WIN32
        data = static_cast<unsigned char*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "page allocation");
        DWORD previous = 0;
        Require(VirtualProtect(data + 4096, 4096, PAGE_NOACCESS, &previous) != 0, "fence protection");
#else
        void* mapped = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
        Require(mapped != MAP_FAILED, "page allocation");
        data = static_cast<unsigned char*>(mapped);
        Require(mprotect(data + 4096, 4096, PROT_NONE) == 0, "fence protection");
#endif
    }
    ~FencedPages() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, 8192);
#endif
    }
    template<typename T>
    T* ReadOnly(const T& value) {
        std::memcpy(data, &value, sizeof(T));
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(data, 4096, PAGE_READONLY, &previous) != 0, "read-only protection");
#else
        Require(mprotect(data, 4096, PROT_READ) == 0, "read-only protection");
#endif
        return reinterpret_cast<T*>(data);
    }
    char** Tail(std::size_t count) { return reinterpret_cast<char**>(data + 4096) - count; }

private:
    unsigned char* data = nullptr;
};

void GuestPointers() {
    auto* unmappedStore = reinterpret_cast<LibreSslX509Store*>(0x10);
    auto* unmappedParam = reinterpret_cast<LibreSslX509VerifyParam*>(0x10);
    auto* unmappedCert = reinterpret_cast<LibreSslX509*>(0x10);
    auto* unmappedCrl = reinterpret_cast<LibreSslX509Crl*>(0x10);
    auto* method = X509_LOOKUP_file_nid_postfix();
    RequireRejected([&] { X509_STORE_set_flags_nid_postfix(unmappedStore, 1); }, "flags on an unmapped store");
    RequireRejected([&] { X509_STORE_add_lookup_nid_postfix(unmappedStore, method); }, "lookup on an unmapped store");
    RequireRejected([&] { X509_STORE_add_cert_nid_postfix(unmappedStore, unmappedCert); }, "add_cert on an unmapped store");
    RequireRejected([&] { X509_STORE_add_crl_nid_postfix(unmappedStore, unmappedCrl); }, "add_crl on an unmapped store");
    RequireRejected([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(unmappedParam, "a", 0); }, "host on unmapped verify parameters");

    auto* store = X509_STORE_new_nid_postfix();
    RequireRejected([&] { X509_STORE_add_cert_nid_postfix(store, unmappedCert); }, "add_cert with an unmapped certificate");
    {
        LibreSslX509 cert {};
        cert.references = 1;
        FencedPages pages;
        LibreSslX509* readOnlyCert = pages.ReadOnly(cert);
        RequireRejected([&] { X509_STORE_add_cert_nid_postfix(store, readOnlyCert); }, "add_cert with a read-only certificate");
        Require(readOnlyCert->references == 1, "rejected add_cert leaves read-only certificate unchanged");
    }
    RequireRejected([&] { X509_STORE_add_crl_nid_postfix(store, unmappedCrl); }, "add_crl with an unmapped CRL");
    {
        LibreSslX509Crl crl {};
        crl.references = 1;
        FencedPages pages;
        LibreSslX509Crl* readOnlyCrl = pages.ReadOnly(crl);
        RequireRejected([&] { X509_STORE_add_crl_nid_postfix(store, readOnlyCrl); }, "add_crl with a read-only CRL");
        Require(readOnlyCrl->references == 1, "rejected add_crl leaves read-only CRL unchanged");
    }
    auto* param = store->param;
    store->param = unmappedParam;
    RequireRejected([&] { X509_STORE_set_flags_nid_postfix(store, 1); }, "flags with unmapped verify parameters");
    store->param = param;
    {
        FencedPages pages;
        store->param = pages.ReadOnly(*param);
        RequireRejected([&] { X509_STORE_set_flags_nid_postfix(store, 0x100); }, "flags on read-only verify parameters");
        Require(store->param->flags == param->flags, "rejected flags leave the parameters unchanged");
        store->param = param;
    }

    auto* lookups = static_cast<Stack*>(store->lookupMethods);
    store->lookupMethods = reinterpret_cast<void*>(0x10);
    RequireRejected([&] { X509_STORE_add_lookup_nid_postfix(store, method); }, "an unmapped lookup stack");
    store->lookupMethods = lookups;
    char** const elements = lookups->data;
    lookups->num = 1;
    lookups->data = reinterpret_cast<char**>(0x10);
    RequireRejected([&] { X509_STORE_add_lookup_nid_postfix(store, method); }, "an unmapped lookup array");
    lookups->data = elements;
    elements[0] = reinterpret_cast<char*>(0x10);
    RequireRejected([&] { X509_STORE_add_lookup_nid_postfix(store, method); }, "an unmapped listed lookup");
    LibreSslX509Lookup other {};
    {
        FencedPages pages;
        char** tail = pages.Tail(2);
        tail[0] = tail[1] = reinterpret_cast<char*>(&other);
        lookups->data = tail;
        for (int count : {3, 4096, 0x7fffffff}) {
            lookups->num = count;
            RequireRejected([&] { X509_STORE_add_lookup_nid_postfix(store, method); }, "a lookup count past the array");
        }
        lookups->num = 2;
        other.method = method;
        Require(X509_STORE_add_lookup_nid_postfix(store, method) == &other, "a lookup at the end of the array is found");
    }
    elements[0] = nullptr;
    lookups->data = elements;
    lookups->num = 0;
    RequireRejected([&] { X509_STORE_add_lookup_nid_postfix(store, reinterpret_cast<LibreSslX509LookupMethod*>(0x10)); }, "an unmapped lookup method");

    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "kept.example", 0) == 1, "a name before rejected identities");
    auto* id = param->id;
    param->id = reinterpret_cast<LibreSslX509VerifyParamId*>(0x10);
    RequireRejected([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(param, "a", 0); }, "an unmapped identity");
    {
        FencedPages pages;
        param->id = pages.ReadOnly(*id);
        RequireRejected([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(param, "a", 0); }, "a read-only identity");
        RequireRejected([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(param, nullptr, 0); }, "clearing a read-only identity");
        param->id = id;
    }
    Require(HostCount(param) == 1 && std::strcmp(Host(param, 0), "kept.example") == 0, "rejected identities keep the list");
    X509_STORE_free_nid_postfix(store);
}

void Hosts() {
    auto* store = X509_STORE_new_nid_postfix();
    auto* param = store->param;
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "example.com", 0) == 1, "a terminated name is set");
    Require(HostCount(param) == 1 && std::strcmp(Host(param, 0), "example.com") == 0, "the name is copied into a one-name list");
    const auto* hosts = static_cast<const Stack*>(param->id->hosts);
    Require(hosts->comp == nullptr && hosts->numAlloc == 4 && hosts->sorted == 0, "the host list is a plain stack");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "www.example.org.extra", 15) == 1, "a counted name is set");
    Require(HostCount(param) == 1 && std::strcmp(Host(param, 0), "www.example.org") == 0, "set replaces the list and copies the counted bytes");
    char unterminated[] = {'a', '.', 'b'};
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, unterminated, sizeof(unterminated)) == 1 && std::strcmp(Host(param, 0), "a.b") == 0,
        "a counted name needs no terminator");
    const char embedded[] = {'a', '\0', 'b'};
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, embedded, sizeof(embedded)) == 0, "an embedded NUL is refused");
    Require(HostCount(param) == 1 && std::strcmp(Host(param, 0), "a.b") == 0, "a refused name keeps the list");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "", 0) == 1 && param->id->hosts == nullptr, "an empty name clears the list");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "c.d", 0) == 1, "a name after clearing");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, nullptr, 5) == 1 && param->id->hosts == nullptr, "a null name clears the list");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, nullptr, 0) == 1 && param->id->hosts == nullptr, "clearing an empty list");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "kept.example", 0) == 1, "a name before unreadable ones");
    errno = 71;
    const auto* unreadable = reinterpret_cast<const char*>(0x10);
    RequireInvalidArgument([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(param, unreadable, 0); }, "an unreadable terminated name");
    RequireInvalidArgument([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(param, unreadable, 4); }, "an unreadable counted name");
    Require(errno == 71, "an unreadable name keeps errno");
    Require(HostCount(param) == 1 && std::strcmp(Host(param, 0), "kept.example") == 0, "an unreadable name keeps the list");
    static char longName[5001];
    std::memset(longName, 'a', 5000);
    longName[4999] = 'z';
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, longName, 0) == 1 && std::strcmp(Host(param, 0), longName) == 0, "a terminated name longer than a page");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, longName, 4500) == 1 && std::strlen(Host(param, 0)) == 4500 && std::strncmp(Host(param, 0), longName, 4500) == 0,
        "a counted name longer than a page");
    longName[4400] = '\0';
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, longName, 4500) == 0, "an embedded NUL past the first page is refused");
    Require(std::strlen(Host(param, 0)) == 4500 && std::strncmp(Host(param, 0), longName, 4400) == 0, "a refused long name keeps the list");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(param, "last.example", 0) == 1, "a name that the store frees");
    RequireInvalidArgument([] { X509_VERIFY_PARAM_set1_host_nid_postfix(nullptr, "a", 0); }, "null verify parameters");
    auto* id = param->id;
    param->id = nullptr;
    RequireInvalidArgument([&] { X509_VERIFY_PARAM_set1_host_nid_postfix(param, "a", 0); }, "verify parameters without an identity");
    param->id = id;
    X509_STORE_free_nid_postfix(store);
}

Bytes Cat(std::initializer_list<Bytes> parts) {
    Bytes joined;
    for (const auto& part : parts) joined.insert(joined.end(), part.begin(), part.end());
    return joined;
}

Bytes Tlv(unsigned char tag, const Bytes& content) {
    Bytes encoded{tag, static_cast<unsigned char>(content.size())};
    encoded.insert(encoded.end(), content.begin(), content.end());
    return encoded;
}

Bytes Name(const std::string& commonName) {
    if (commonName.empty()) return Tlv(0x30, {});
    return Tlv(0x30, Tlv(0x31, Tlv(0x30, Cat({Tlv(0x06, {0x55, 0x04, 0x03}), Tlv(0x0c, Bytes(commonName.begin(), commonName.end()))}))));
}

LibreSslX509* Certificate(const std::string& subject, unsigned char serial = 1) {
    const Bytes algorithm = Tlv(0x30, Tlv(0x06, {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b}));
    const Bytes validity = Tlv(0x30, Cat({Tlv(0x17, Bytes(13, '0')), Tlv(0x17, Bytes(13, '0'))}));
    const Bytes key = Tlv(0x30, Cat({Tlv(0x30, Tlv(0x06, {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01})), Tlv(0x03, {0x00, 0x05})}));
    const Bytes info = Tlv(0x30, Cat({Tlv(0x02, {serial}), algorithm, Name("Issuer"), validity, Name(subject), key}));
    const Bytes encoded = Tlv(0x30, Cat({info, algorithm, Tlv(0x03, {0x00, 0x01})}));
    const unsigned char* in = encoded.data();
    LibreSslX509* certificate = d2i_X509_nid_postfix(nullptr, &in, static_cast<std::int64_t>(encoded.size()));
    Require(certificate && in == encoded.data() + encoded.size(), "a test certificate decodes");
    return certificate;
}

const LibreSslX509Object* StoredAt(const LibreSslX509Store* store, int index) {
    return reinterpret_cast<const LibreSslX509Object*>(static_cast<const Stack*>(store->objects)->data[index]);
}

void AddCertificates() {
    auto* store = X509_STORE_new_nid_postfix();
    auto* objects = static_cast<Stack*>(store->objects);
    LibreSslX509* b = Certificate("b");
    LibreSslX509* a = Certificate("a");
    LibreSslX509* longer = Certificate("aa");
    LibreSslX509* c = Certificate("c");
    LibreSslX509* empty = Certificate("");
    ERR_clear_error_nid_postfix();
    Require(X509_STORE_add_cert_nid_postfix(store, nullptr) == 0 && objects->num == 0 && ERR_peek_error_nid_postfix() == 0, "a null certificate is refused without an error");
    Require(X509_STORE_add_cert_nid_postfix(store, b) == 1 && b->references == 2, "an added certificate gains a reference");
    Require(objects->num == 1 && objects->sorted == 0 && StoredAt(store, 0)->type == LibreSslX509LookupX509 && StoredAt(store, 0)->data == b,
        "the store holds a certificate object for it");
    Require(X509_STORE_add_cert_nid_postfix(store, longer) == 1 && X509_STORE_add_cert_nid_postfix(store, a) == 1, "certificates with other subjects are added");
    Require(objects->num == 3 && objects->sorted == 0, "each push leaves the stack unsorted");
    Require(StoredAt(store, 0)->data == b && StoredAt(store, 1)->data == longer && StoredAt(store, 2)->data == a,
        "a shorter canonical encoding sorts first, and the new certificate goes last");
    Require(X509_STORE_add_cert_nid_postfix(store, c) == 1 && objects->num == 4 && objects->numAlloc == 8, "a fourth certificate grows the stack");
    Require(StoredAt(store, 0)->data == a && StoredAt(store, 1)->data == b && StoredAt(store, 2)->data == longer
        && StoredAt(store, 3)->data == c, "the lookup sorts the stored certificates before the push");
    Require(X509_STORE_add_cert_nid_postfix(store, b) == 0 && b->references == 2 && objects->sorted == 1,
        "a duplicate certificate is not re-added and keeps the stack sorted");
    Require(ERR_get_error_nid_postfix() == CertAlreadyInHashTableCode && ERR_get_error_nid_postfix() == 0,
        "a duplicate certificate queues X509_R_CERT_ALREADY_IN_HASH_TABLE");
    LibreSslX509* last = Certificate("z");
    Require(X509_STORE_add_cert_nid_postfix(store, empty) == 1 && X509_STORE_add_cert_nid_postfix(store, last) == 1 && objects->num == 6, "two more certificates");
    Require(StoredAt(store, 0)->data == empty && StoredAt(store, 1)->data == a && StoredAt(store, 2)->data == b
        && StoredAt(store, 3)->data == c && StoredAt(store, 4)->data == longer && StoredAt(store, 5)->data == last,
        "an empty subject sorts first");
    Require(ERR_peek_error_nid_postfix() == 0, "adding raises no error");

    auto* shared = X509_STORE_new_nid_postfix();
    Require(X509_STORE_add_cert_nid_postfix(shared, a) == 1 && a->references == 3, "a certificate can sit in two stores");
    X509_STORE_free_nid_postfix(shared);
    Require(a->references == 2, "freeing a store drops its reference");
    X509_STORE_free_nid_postfix(store);
    for (auto* certificate : {a, b, c, longer, empty, last}) {
        Require(certificate->references == 1, "freeing the store returns each certificate to its caller");
        X509_free_nid_postfix(certificate);
    }
}

void NullStore() {
    auto* store = X509_STORE_new_nid_postfix();
    LibreSslX509* first = Certificate("first");
    Require(X509_STORE_add_cert_nid_postfix(store, first) == 1, "the first certificate is added");
    RequireThrows([&] { X509_STORE_add_cert_nid_postfix(nullptr, first); }, "null store");
    Require(first->references == 2, "a null store takes no reference");
    X509_STORE_free_nid_postfix(store);
    Require(first->references == 1, "the certificate is back to its caller's reference");
    X509_free_nid_postfix(first);
}

void Comparator() {
    auto* store = X509_STORE_new_nid_postfix();
    const auto compare = static_cast<Stack*>(store->objects)->comp;
    LibreSslX509Object certificate{LibreSslX509LookupX509, 0, nullptr};
    LibreSslX509Object crl{LibreSslX509LookupCrl, 0, nullptr};
    LibreSslX509Object other{3, 0, nullptr};
    LibreSslX509Object unknown{3, 0, nullptr};
    const LibreSslX509Object* left = &certificate;
    const LibreSslX509Object* right = &crl;
    Require(compare(&left, &right) == -1 && compare(&right, &left) == 1, "objects of different types compare by type");
    left = &other;
    right = &unknown;
    RequireThrows([&] { compare(&left, &right); }, "objects of an unsupported type throw");
    left = &certificate;
    right = &certificate;
    RequireThrows([&] { compare(&left, &right); }, "a certificate object without a certificate");
    X509_STORE_free_nid_postfix(store);
}

int allocations = 0;
int callocs = 0;
int frees = 0;
int reallocations = 0;
int failCallocAt = 0;
int failAllocationAt = 0;
int failReallocationAt = 0;

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    if (++allocations == failAllocationAt) return nullptr;
    return std::malloc(size);
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (pointer) ++frees;
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) {
    if (++callocs == failCallocAt) return nullptr;
    return std::calloc(count, size);
}

void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) {
    if (++reallocations == failReallocationAt) return nullptr;
    return std::realloc(pointer, size);
}
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void Allocator() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch), reinterpret_cast<void*>(Calloc_nid_no_patch),
        reinterpret_cast<void*>(Reallocate_nid_no_patch), reinterpret_cast<void*>(Align_nid_no_patch), reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    auto* store = X509_STORE_new_nid_postfix();
    Require(store && allocations == 5 && callocs == 2 && frees == 0, "the store, two stacks and their arrays use malloc, the verify parameters calloc");
    X509_STORE_free_nid_postfix(store);
    Require(frees == 7, "free releases every block new allocated");
    for (int failing = 1; failing <= 2; ++failing) {
        allocations = callocs = frees = 0;
        failCallocAt = failing;
        Require(X509_STORE_new_nid_postfix() == nullptr, "a failed verify parameter allocation fails the store");
        Require(frees == allocations + failing - 1, "a failed store releases what it allocated");
    }
    failCallocAt = 0;

    store = X509_STORE_new_nid_postfix();
    allocations = callocs = frees = 0;
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(store->param, "a.example", 0) == 1 && allocations == 3 && frees == 0,
        "a first name allocates its copy, the stack and its array");
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(store->param, "b.example", 0) == 1 && allocations == 6 && frees == 3,
        "a new name frees the old list");
    allocations = frees = 0;
    failAllocationAt = 1;
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(store->param, "c.example", 0) == 0 && store->param->id->hosts == nullptr && frees == 3,
        "a failed copy leaves the list cleared");
    allocations = frees = 0;
    failAllocationAt = 2;
    Require(X509_VERIFY_PARAM_set1_host_nid_postfix(store->param, "d.example", 0) == 0 && store->param->id->hosts == nullptr && frees == 1,
        "a failed stack frees the copy");
    failAllocationAt = 0;
    X509_STORE_free_nid_postfix(store);

    store = X509_STORE_new_nid_postfix();
    std::array<LibreSslX509*, 4> certificates{Certificate("a"), Certificate("b"), Certificate("c"), Certificate("d")};
    ERR_clear_error_nid_postfix();
    allocations = frees = 0;
    failAllocationAt = 1;
    Require(X509_STORE_add_cert_nid_postfix(store, certificates[0]) == 0 && certificates[0]->references == 1 && frees == 0,
        "a failed object allocation leaves the certificate alone");
    Require(ERR_get_error_nid_postfix() == MallocFailureCode && ERR_get_error_nid_postfix() == 0, "a failed object allocation is a malloc failure");
    failAllocationAt = 0;
    for (int index = 0; index < 3; ++index) Require(X509_STORE_add_cert_nid_postfix(store, certificates[index]) == 1, "certificates fill the stack");
    allocations = frees = reallocations = 0;
    failReallocationAt = 1;
    Require(X509_STORE_add_cert_nid_postfix(store, certificates[3]) == 0 && certificates[3]->references == 1 && allocations == 1 && frees == 1,
        "a failed push frees the object and drops its reference");
    Require(static_cast<Stack*>(store->objects)->num == 3 && ERR_get_error_nid_postfix() == MallocFailureCode && ERR_get_error_nid_postfix() == 0,
        "a failed push keeps the stack and is a malloc failure");
    failReallocationAt = 0;
    Require(X509_STORE_add_cert_nid_postfix(store, certificates[3]) == 1, "the push succeeds once memory is back");
    X509_STORE_free_nid_postfix(store);
    for (auto* certificate : certificates) {
        Require(certificate->references == 1, "the store gave back every reference");
        X509_free_nid_postfix(certificate);
    }
}

} // namespace

int main(int argc, char**) {
    if (argc > 1) {
        Allocator();
        return 0;
    }
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    NewStore();
    Flags();
    GuestPointers();
    References();
    Identity();
    Unsupported();
    Hosts();
    LookupStack();
    AddNullCrl();
    AddCertificates();
    AddCrl();
    NullStore();
    Comparator();
}
