#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EVP_PKEY accessor check failed at line %u\n", location.line());
    std::abort();
}

class ReadOnlyPage {
public:
    ReadOnlyPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr);
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0);
        bytes = static_cast<std::size_t>(page);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != nullptr && data != MAP_FAILED);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }

    LibreSsl3EvpPkey* Set(const LibreSsl3EvpPkey& value) {
        Require(sizeof(value) <= bytes);
        std::memcpy(data, &value, sizeof(value));
        return static_cast<LibreSsl3EvpPkey*>(data);
    }

    void Protect() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, bytes, PROT_READ) == 0);
#endif
    }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

template <typename TCall>
void RejectsKeepingErrno(TCall call, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool threw = false;
    try { call(); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw && errno == 71, location);
}

void Set1RsaGuestPointers() {
    LibreSsl3Rsa held{};
    held.references = 2;
    LibreSsl3Rsa offered{};
    offered.references = 1;
    RejectsKeepingErrno([&] { EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(reinterpret_cast<LibreSsl3EvpPkey*>(0x10), &offered); });
    Require(offered.references == 1);

    LibreSsl3EvpPkey initial{};
    initial.type = 6;
    initial.references = 1;
    initial.key = &held;
    ReadOnlyPage page;
    LibreSsl3EvpPkey* readOnly = page.Set(initial);
    page.Protect();
    RejectsKeepingErrno([&] { EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(readOnly, &offered); });
    Require(std::memcmp(readOnly, &initial, sizeof(initial)) == 0);
    Require(held.references == 2 && offered.references == 1);
}

int customFreeCalls;

void APS5_VABI FreeCustom(LibreSsl3EvpPkey*) {
    ++customFreeCalls;
}

int liveAllocations;
int finishCalls;

int APS5_VABI CountFinish(void*) {
    ++finishCalls;
    return 1;
}

struct TestKeyMethod {
    const char* name;
    void* operations[3];
    int (APS5_VABI* init)(void* key);
    int (APS5_VABI* finish)(void* key);
    int flags;
};

struct TestExData {
    int classIndex;
    void** slots;
    std::size_t slotCount;
};

struct TestDsa {
    int pad;
    std::int64_t version;
    void* parameters[7];
    int flags;
    void* montgomery;
    std::int32_t references;
    void* exData;
    const void* method;
};

struct TestDh {
    int pad;
    int version;
    void* p;
    void* g;
    std::int64_t length;
    void* publicKey;
    void* privateKey;
    int flags;
    void* montgomery;
    void* q;
    void* j;
    void* seed;
    int seedLength;
    void* counter;
    std::int32_t references;
    void* exData;
    const void* method;
};

struct TestEcxKey {
    int nid;
    int keyLength;
    unsigned char* privateKey;
    std::size_t privateKeyLength;
    unsigned char* publicKey;
    std::size_t publicKeyLength;
};

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    void* result = std::malloc(size ? size : 1);
    Require(result != nullptr);
    ++liveAllocations;
    return result;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer) return;
    --liveAllocations;
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) {
    void* result = Allocate_nid_no_patch(count * size);
    std::memset(result, 0, count * size);
    return result;
}

void* APS5_VABI Reallocate_nid_no_patch(void*, std::size_t) { throw std::runtime_error("unexpected reallocation"); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected realigned allocation"); }
int APS5_VABI PosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }

void FreeKeyData() {
    LibreSsl3Rsa assignedRsa{};
    assignedRsa.references = 2;
    LibreSsl3EvpPkey* rsaKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(rsaKey != nullptr && EVP_PKEY_assign_nid_postfix(rsaKey, 6, &assignedRsa) == 1);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaKey);
    Require(assignedRsa.references == 1);

    LibreSsl3Rsa pssRsa{};
    pssRsa.references = 2;
    LibreSsl3EvpPkey* pssKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(pssKey != nullptr && EVP_PKEY_assign_nid_postfix(pssKey, 912, &pssRsa) == 1);
    EVP_PKEY_free_nid_disambig1_nid_postfix(pssKey);
    Require(pssRsa.references == 1);

    LibreSsl3EcKey assignedEc{};
    assignedEc.references = 2;
    LibreSsl3EvpPkey* ecKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(ecKey != nullptr && EVP_PKEY_assign_nid_postfix(ecKey, 408, &assignedEc) == 1);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecKey);
    Require(assignedEc.references == 1);

    LibreSsl3PkeyAsn1Method guestMethod{};
    guestMethod.keyFree = FreeCustom;
    int guestData = 7;
    LibreSsl3EvpPkey* guestKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(guestKey != nullptr);
    guestKey->type = 28;
    guestKey->method = &guestMethod;
    guestKey->key = &guestData;
    const int callsBefore = customFreeCalls;
    EVP_PKEY_free_nid_disambig1_nid_postfix(guestKey);
    Require(customFreeCalls == callsBefore + 1 && guestData == 7);

    LibreSsl3PkeyAsn1Method silentMethod{};
    LibreSsl3EvpPkey* silentKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(silentKey != nullptr);
    silentKey->type = 28;
    silentKey->method = &silentMethod;
    silentKey->key = &guestData;
    EVP_PKEY_free_nid_disambig1_nid_postfix(silentKey);
    Require(customFreeCalls == callsBefore + 1 && guestData == 7);

    LibreSsl3EvpPkey* bareKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(bareKey != nullptr);
    bareKey->type = 28;
    bareKey->key = &guestData;
    EVP_PKEY_free_nid_disambig1_nid_postfix(bareKey);
    Require(guestData == 7);

    LibreSsl3EvpPkey* unreadable = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(unreadable != nullptr);
    unreadable->type = 6;
    unreadable->method = reinterpret_cast<const void*>(0x10);
    unreadable->key = &guestData;
    RejectsKeepingErrno([&] { EVP_PKEY_free_nid_disambig1_nid_postfix(unreadable); });
    Require(unreadable->references == 1 && unreadable->key == &guestData);
    unreadable->method = nullptr;
    unreadable->type = 28;
    EVP_PKEY_free_nid_disambig1_nid_postfix(unreadable);

    const int baseline = liveAllocations;
    const TestKeyMethod finishing{"test", {}, nullptr, CountFinish, 0};
    const auto newExData = [] {
        auto* data = static_cast<TestExData*>(Calloc_nid_no_patch(1, sizeof(TestExData)));
        data->slotCount = 2;
        data->slots = static_cast<void**>(Calloc_nid_no_patch(2, sizeof(void*)));
        return data;
    };
    const auto newNumber = [] {
        Bignum* number = BN_new_nid_postfix();
        Require(number != nullptr);
        return static_cast<void*>(number);
    };

    auto* dh = static_cast<TestDh*>(Calloc_nid_no_patch(1, sizeof(TestDh)));
    dh->references = 1;
    dh->p = newNumber();
    dh->g = newNumber();
    dh->privateKey = newNumber();
    dh->seed = Calloc_nid_no_patch(1, 4);
    dh->seedLength = 4;
    dh->exData = newExData();
    dh->method = &finishing;
    LibreSsl3EvpPkey* dhKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(dhKey != nullptr && EVP_PKEY_assign_nid_postfix(dhKey, 28, dh) == 1);
    Require(dhKey->type == 28 && dhKey->key == dh && dhKey->method == nullptr);
    finishCalls = 0;
    EVP_PKEY_free_nid_disambig1_nid_postfix(dhKey);
    Require(finishCalls == 1 && liveAllocations == baseline);

    auto* dsa = static_cast<TestDsa*>(Calloc_nid_no_patch(1, sizeof(TestDsa)));
    dsa->references = 2;
    for (void*& number : dsa->parameters) number = newNumber();
    dsa->exData = newExData();
    dsa->method = &finishing;
    LibreSsl3EvpPkey* dsaKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(dsaKey != nullptr && EVP_PKEY_assign_nid_postfix(dsaKey, 113, dsa) == 1);
    Require(dsaKey->type == 116 && dsaKey->key == dsa);
    finishCalls = 0;
    Require(EVP_PKEY_assign_nid_postfix(dsaKey, 28, nullptr) == 0);
    Require(dsa->references == 1 && finishCalls == 0 && dsaKey->type == 28 && dsaKey->key == nullptr);
    Require(EVP_PKEY_assign_nid_postfix(dsaKey, 116, dsa) == 1);
    EVP_PKEY_free_nid_disambig1_nid_postfix(dsaKey);
    Require(finishCalls == 1 && liveAllocations == baseline);

    for (const int type : {950, 952}) {
        auto* ecx = static_cast<TestEcxKey*>(Calloc_nid_no_patch(1, sizeof(TestEcxKey)));
        ecx->nid = type;
        ecx->keyLength = 32;
        ecx->privateKey = static_cast<unsigned char*>(Calloc_nid_no_patch(1, 32));
        ecx->privateKeyLength = 32;
        ecx->publicKey = static_cast<unsigned char*>(Calloc_nid_no_patch(1, 32));
        ecx->publicKeyLength = 32;
        LibreSsl3EvpPkey* ecxKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
        Require(ecxKey != nullptr && EVP_PKEY_assign_nid_postfix(ecxKey, type, ecx) == 1);
        Require(ecxKey->type == type && ecxKey->key == ecx);
        EVP_PKEY_free_nid_disambig1_nid_postfix(ecxKey);
        Require(liveAllocations == baseline);
    }

    auto* octets = static_cast<Asn1String*>(Calloc_nid_no_patch(1, sizeof(Asn1String)));
    octets->type = 4;
    const unsigned char secret[] = {1, 2, 3, 4};
    Require(ASN1_STRING_set_nid_postfix(octets, secret, sizeof(secret)) == 1);
    LibreSsl3EvpPkey* hmacKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(hmacKey != nullptr && EVP_PKEY_assign_nid_postfix(hmacKey, 855, octets) == 1);
    Require(hmacKey->type == 855 && hmacKey->key == octets && hmacKey->method == nullptr);
    LibreSsl3EcKey replacement{};
    replacement.references = 2;
    Require(EVP_PKEY_assign_nid_postfix(hmacKey, 408, &replacement) == 1);
    Require(liveAllocations == baseline + 1 && hmacKey->key == &replacement && replacement.references == 2);
    EVP_PKEY_free_nid_disambig1_nid_postfix(hmacKey);
    Require(liveAllocations == baseline && replacement.references == 1);

    LibreSslCmac* cmac = CMAC_CTX_new_nid_postfix();
    Require(cmac != nullptr);
    LibreSsl3EvpPkey* cmacKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(cmacKey != nullptr && EVP_PKEY_assign_nid_postfix(cmacKey, 894, cmac) == 1);
    Require(cmacKey->type == 894 && cmacKey->key == cmac);
    EVP_PKEY_free_nid_disambig1_nid_postfix(cmacKey);
    Require(ERR_get_error_nid_postfix() == 0);

    while (ERR_get_error_nid_postfix() != 0) {}
    for (const int type : {0, -1, 811, 815, 1034, 1087, 12345, std::numeric_limits<int>::max()}) {
        for (void* data : {static_cast<void*>(&guestData), static_cast<void*>(nullptr)}) {
            LibreSsl3EvpPkey* unknownKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
            Require(unknownKey != nullptr);
            Require(EVP_PKEY_assign_nid_postfix(unknownKey, type, data) == 0);
            Require(ERR_get_error_nid_postfix() == 0x06fff09c);
            Require(ERR_get_error_nid_postfix() == 0);
            Require(unknownKey->type == 0 && unknownKey->method == nullptr && unknownKey->key == nullptr);
            Require(unknownKey->references == 1);
            EVP_PKEY_free_nid_disambig1_nid_postfix(unknownKey);
        }
    }

    LibreSsl3EvpPkey zeroKey{};
    zeroKey.references = 1;
    ReadOnlyPage unknownPage;
    LibreSsl3EvpPkey* readOnlyUnknown = unknownPage.Set(zeroKey);
    unknownPage.Protect();
    Require(EVP_PKEY_assign_nid_postfix(readOnlyUnknown, 12345, &guestData) == 0);
    Require(ERR_get_error_nid_postfix() == 0x06fff09c);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(std::memcmp(readOnlyUnknown, &zeroKey, sizeof(zeroKey)) == 0);
    LibreSsl3PkeyAsn1Method noFree{};
    LibreSsl3EvpPkey methodOnly{};
    methodOnly.references = 1;
    methodOnly.method = &noFree;
    ReadOnlyPage methodPage;
    LibreSsl3EvpPkey* readOnlyMethod = methodPage.Set(methodOnly);
    methodPage.Protect();
    Require(EVP_PKEY_assign_nid_postfix(readOnlyMethod, 12345, &guestData) == 0);
    Require(ERR_get_error_nid_postfix() == 0x06fff09c);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(std::memcmp(readOnlyMethod, &methodOnly, sizeof(methodOnly)) == 0);

    LibreSsl3Rsa heldRsa{};
    heldRsa.references = 2;
    LibreSsl3EvpPkey* heldKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(heldKey != nullptr && EVP_PKEY_assign_nid_postfix(heldKey, 6, &heldRsa) == 1);
    Require(EVP_PKEY_assign_nid_postfix(heldKey, 12345, &guestData) == 0);
    Require(ERR_get_error_nid_postfix() == 0x06fff09c);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(heldKey->type == 6 && heldKey->key == nullptr && heldRsa.references == 1);
    heldRsa.references = 2;
    heldKey->key = &heldRsa;
    EVP_PKEY_free_nid_disambig1_nid_postfix(heldKey);
    Require(heldRsa.references == 1);
    Require(liveAllocations == 0);
}

void AssignNullKeySetsBaseType() {
    const std::array<std::array<int, 2>, 14> types{{{6, 6}, {19, 6}, {28, 28}, {66, 116}, {67, 116}, {70, 116},
        {113, 116}, {116, 116}, {408, 408}, {855, 855}, {894, 894}, {912, 912}, {950, 950}, {952, 952}}};
    ERR_clear_error_nid_postfix();
    for (const auto& [type, baseType] : types) {
        LibreSsl3EvpPkey* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
        Require(key != nullptr);
        errno = 71;
        Require(EVP_PKEY_assign_nid_postfix(key, type, nullptr) == 0);
        Require(key->type == baseType && key->key == nullptr && key->method == nullptr && key->references == 1);
        Require(errno == 71 && ERR_peek_last_error_nid_postfix() == 0);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }

    LibreSsl3EvpPkey* ecKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(ecKey != nullptr);
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(ecKey, nullptr) == 0);
    Require(ecKey->type == 408 && ecKey->key == nullptr && ERR_peek_last_error_nid_postfix() == 0);
    LibreSsl3EcKey ec{};
    ec.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(ecKey, &ec) == 1);
    Require(ecKey->type == 408 && ecKey->key == &ec && ec.references == 2);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecKey);
    Require(ec.references == 1);

    LibreSsl3Rsa aliasRsa{};
    aliasRsa.references = 2;
    LibreSsl3EvpPkey* aliasKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(aliasKey != nullptr && EVP_PKEY_assign_nid_postfix(aliasKey, 19, &aliasRsa) == 1);
    Require(aliasKey->type == 6 && aliasKey->key == &aliasRsa);
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(aliasKey) == &aliasRsa && aliasRsa.references == 3);
    EVP_PKEY_free_nid_disambig1_nid_postfix(aliasKey);
    Require(aliasRsa.references == 2);
    Require(liveAllocations == 0);
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == sizeof(LibreSsl3EvpPkey)) ++g_expectedHostWriteHits;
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

}

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Calloc_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(Align_nid_no_patch), reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    LibreSsl3EvpPkey key{};
    key.references = 1;
    LibreSsl3Rsa rsa{};
    rsa.references = 1;
    Require(EVP_PKEY_assign_nid_postfix(&key, 6, &rsa) == 1);
    Require(key.type == 6 && key.key == &rsa && key.method == nullptr);
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&key) == &rsa);
    Require(rsa.references == 2);
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&key) == &rsa);
    Require(rsa.references == 3);

    LibreSsl3EcKey ec{};
    ec.references = 1;
    LibreSsl3EvpPkey other{};
    other.references = 1;
    other.type = 408;
    other.key = &ec;
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&other) == nullptr);
    Require(ERR_get_error_nid_postfix() == 0x06fff07f);
    for (const int type : {6, 912}) {
        LibreSsl3EvpPkey empty{};
        empty.references = 1;
        empty.type = type;
        Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&empty) == nullptr);
        Require(ERR_get_error_nid_postfix() == 0);
    }

    LibreSsl3EvpPkey assigned{};
    assigned.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&assigned, &ec) == 1);
    Require(assigned.type == 408 && assigned.key == &ec && ec.references == 2);

    LibreSsl3EvpPkey empty{};
    empty.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&empty, nullptr) == 0);
    Require(empty.type == 408 && empty.key == nullptr);

    LibreSsl3EvpPkey rsaKey{};
    rsaKey.references = 1;
    LibreSsl3Rsa firstRsa{};
    firstRsa.references = 1;
    LibreSsl3Rsa secondRsa{};
    secondRsa.references = 1;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&rsaKey, &firstRsa) == 1);
    Require(rsaKey.type == 6 && rsaKey.key == &firstRsa && rsaKey.method != nullptr);
    Require(firstRsa.references == 2);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&rsaKey, &secondRsa) == 1);
    Require(firstRsa.references == 1 && secondRsa.references == 2);
    Require(rsaKey.key == &secondRsa && rsaKey.method != nullptr);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&rsaKey, &secondRsa) == 1);
    Require(secondRsa.references == 2 && rsaKey.key == &secondRsa);

    LibreSsl3EvpPkey nullRsaKey{};
    nullRsaKey.references = 1;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&nullRsaKey, nullptr) == 0);
    Require(nullRsaKey.type == 6 && nullRsaKey.key == nullptr && nullRsaKey.method != nullptr);

    LibreSsl3EcKey replacedEc{};
    replacedEc.references = 1;
    LibreSsl3EvpPkey ecKey{};
    ecKey.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, &replacedEc) == 1);
    Require(replacedEc.references == 2);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&ecKey, &firstRsa) == 1);
    Require(replacedEc.references == 1 && firstRsa.references == 2);
    LibreSsl3EcKey secondEc{};
    secondEc.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, &secondEc) == 1);
    Require(firstRsa.references == 1 && secondEc.references == 2);
    Require(ecKey.type == 408 && ecKey.key == &secondEc && ecKey.method == nullptr);
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, &secondEc) == 1);
    Require(secondEc.references == 2 && ecKey.key == &secondEc);
    secondEc.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, &secondEc) == 1);
    Require(secondEc.references == 1 && ecKey.key == &secondEc);
    secondEc.references = 2;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, &replacedEc) == 1);
    Require(secondEc.references == 1 && replacedEc.references == 2 && ecKey.key == &replacedEc);
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, nullptr) == 0);
    Require(replacedEc.references == 1 && ecKey.type == 408 && ecKey.key == nullptr);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&ecKey, &firstRsa) == 1);
    Require(firstRsa.references == 2);

    LibreSsl3Rsa replacedPss{};
    replacedPss.references = 2;
    LibreSsl3EvpPkey pssKey{};
    pssKey.references = 1;
    pssKey.type = 912;
    pssKey.key = &replacedPss;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&pssKey, &firstRsa) == 1);
    Require(replacedPss.references == 1 && firstRsa.references == 3 && pssKey.type == 6);

    LibreSsl3PkeyAsn1Method customMethod{};
    customMethod.keyFree = FreeCustom;
    LibreSsl3EvpPkey customKey{};
    customKey.references = 1;
    customKey.method = &customMethod;
    customKey.key = &customKey;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&customKey, &firstRsa) == 1);
    Require(customFreeCalls == 1 && customKey.type == 6 && customKey.key == &firstRsa);
    Require(firstRsa.references == 4);

    LibreSsl3EvpPkey overflowKey{};
    overflowKey.references = 1;
    LibreSsl3Rsa overflowRsa{};
    overflowRsa.references = std::numeric_limits<std::int32_t>::max();
    bool overflowed = false;
    try {
        EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&overflowKey, &overflowRsa);
    } catch (const std::overflow_error&) {
        overflowed = true;
    }
    Require(overflowed && overflowRsa.references == std::numeric_limits<std::int32_t>::max());
    Require(overflowKey.type == 6 && overflowKey.key == &overflowRsa && overflowKey.method != nullptr);

    const std::int32_t rsaReferences = rsa.references;
    const std::int32_t ecReferences = ec.references;
    Require(key.type == 6 && key.key == &rsa && rsaReferences > 1);
    Require(EVP_PKEY_assign_nid_postfix(&key, 408, &ec) == 1);
    Require(rsa.references == rsaReferences - 1 && ec.references == ecReferences);
    Require(key.type == 408 && key.key == &ec && key.method == nullptr);
    bool threw = false;
    try {
        EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        EVP_PKEY_assign_nid_postfix(nullptr, 6, &rsa);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(nullptr, &rsa);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    Set1RsaGuestPointers();
    FreeKeyData();
    AssignNullKeySetsBaseType();
    {
        const ScopedHostWriteHook hostWriteHook;
        static const LibreSsl3EvpPkey readOnlyKey{1};
        const int ecRefsBefore = ec.references;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&readOnlyKey);
        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_assign_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey), 6, &rsa);
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1);

        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_set1_EC_KEY_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey), &ec);
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1 && ec.references == ecRefsBefore);

        LibreSsl3EvpPkey hostWriteAssignKey{};
        hostWriteAssignKey.references = 1;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&hostWriteAssignKey);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        Require(EVP_PKEY_assign_nid_postfix(&hostWriteAssignKey, 6, &rsa) == 1);
        Require(errno == EBUSY && g_expectedHostWriteHits == 2 && hostWriteAssignKey.type == 6 && hostWriteAssignKey.key == &rsa);

        LibreSsl3EvpPkey hostWriteEcKey{};
        hostWriteEcKey.references = 1;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&hostWriteEcKey);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&hostWriteEcKey, &ec) == 1);
        Require(errno == EBUSY && g_expectedHostWriteHits == 2 && hostWriteEcKey.type == 408 && hostWriteEcKey.key == &ec && ec.references == ecRefsBefore + 1);

        const int rsaRefsBefore = rsa.references;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&readOnlyKey);
        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey), &rsa);
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1 && rsa.references == rsaRefsBefore);

        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_free_nid_disambig1_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey));
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1);

        ReadOnlyPage writablePage;
        LibreSsl3EvpPkey initialWritable{};
        initialWritable.references = 2;
        LibreSsl3EvpPkey* hostWriteRsaKey = writablePage.Set(initialWritable);
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(hostWriteRsaKey);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(hostWriteRsaKey, &rsa) == 1);
        Require(errno == EBUSY && g_expectedHostWriteHits == 1 && hostWriteRsaKey->type == 6 && hostWriteRsaKey->key == &rsa && rsa.references == rsaRefsBefore + 1);

        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        EVP_PKEY_free_nid_disambig1_nid_postfix(hostWriteRsaKey);
        Require(errno == EBUSY && g_expectedHostWriteHits == 1 && hostWriteRsaKey->references == 1 && rsa.references == rsaRefsBefore + 1);

        Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(hostWriteRsaKey, nullptr) == 0);
        Require(rsa.references == rsaRefsBefore);
    }

    Require(ERR_get_error_nid_postfix() == 0);
    std::puts("libSceLibreSsl3 EVP_PKEY accessor tests passed");
}
