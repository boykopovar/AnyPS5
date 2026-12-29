#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace {
bool failNextAllocation = false;
int liveAllocations = 0;
int allocationAttempts = 0;
int frees = 0;

struct TestPkey {
    int type;
    int saveType;
    int references;
    const void* ameth;
    void* engine;
    void* key;
    int saveParameters;
    void* attributes;
};

std::int32_t EcReferences(const EcKey* key) {
    std::int32_t references = 0;
    std::memcpy(&references, reinterpret_cast<const std::byte*>(key) + 48, sizeof(references));
    return references;
}

constexpr std::uint64_t ErrorCode(int library, int function, int reason) {
    return (static_cast<std::uint64_t>(library) << 24) |
           (static_cast<std::uint64_t>(function) << 12) |
           static_cast<std::uint64_t>(reason);
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::terminate();
}

void* APS5_VABI Allocate(std::size_t size) {
    ++allocationAttempts;
    if (failNextAllocation) {
        failNextAllocation = false;
        return nullptr;
    }
    void* const result = std::malloc(size);
    if (result) ++liveAllocations;
    return result;
}
void APS5_VABI Free(void* pointer) {
    if (pointer) {
        --liveAllocations;
        ++frees;
    }
    std::free(pointer);
}
void* APS5_VABI Calloc(std::size_t count, std::size_t size) {
    void* const result = std::calloc(count, size);
    if (result) ++liveAllocations;
    return result;
}
void* APS5_VABI Reallocate(void* pointer, std::size_t size) {
    void* const result = std::realloc(pointer, size);
    if (result && !pointer) ++liveAllocations;
    if (!result && size == 0 && pointer) --liveAllocations;
    return result;
}
void* APS5_VABI Align(std::size_t, std::size_t) {
    throw std::logic_error("unexpected aligned key allocation");
}
void* APS5_VABI Realign(void* pointer, std::size_t size, std::size_t alignment) {
    static_cast<void>(pointer);
    static_cast<void>(size);
    static_cast<void>(alignment);
    return nullptr;
}
int APS5_VABI PosixAlign(void** output, std::size_t alignment, std::size_t size) {
    static_cast<void>(output);
    static_cast<void>(alignment);
    static_cast<void>(size);
    return 12;
}

struct TestAsn1Method {
    int pkeyId;
    int pkeyBaseId;
    std::uint64_t pkeyFlags;
    void* unused[13];
    int (APS5_VABI* parameterMissing)(const void* pkey);
    int (APS5_VABI* parameterCopy)(void* to, const void* from);
};
static_assert(offsetof(TestAsn1Method, parameterMissing) == 120 && offsetof(TestAsn1Method, parameterCopy) == 128);

const void* missingKey = nullptr;
void* copiedTo = nullptr;
const void* copiedFrom = nullptr;
int APS5_VABI ParametersMissing(const void* pkey) {
    missingKey = pkey;
    return 1;
}
int APS5_VABI ParametersPresent(const void* pkey) {
    missingKey = pkey;
    return 0;
}
int APS5_VABI CopyParameters(void* to, const void* from) {
    copiedTo = to;
    copiedFrom = from;
    return 7;
}

void SetKey(std::uint64_t* key, int type, const void* method) {
    std::memset(key, 0, 56);
    std::memcpy(key, &type, sizeof(type));
    std::memcpy(key + 2, &method, sizeof(method));
}

void TestCopyParametersThroughMethod() {
    std::uint64_t to[7];
    std::uint64_t from[7];
    TestAsn1Method missing{};
    missing.parameterMissing = ParametersMissing;
    missing.parameterCopy = CopyParameters;
    SetKey(to, 116, &missing);
    SetKey(from, 116, &missing);
    Require(EVP_PKEY_copy_parameters_nid_postfix(to, from) == 0, "missing parameters fail");
    Require(missingKey == from && copiedTo == nullptr, "param_missing is asked about the source and param_copy is not called");
    Require(ERR_get_error_nid_postfix() == ErrorCode(6, 0xfff, 103) && ERR_get_error_nid_postfix() == 0, "missing parameters queue EVP_R_MISSING_PARAMETERS");

    TestAsn1Method present{};
    present.parameterMissing = ParametersPresent;
    present.parameterCopy = CopyParameters;
    SetKey(from, 116, &present);
    Require(EVP_PKEY_copy_parameters_nid_postfix(to, from) == 7, "param_copy's result is returned");
    Require(copiedTo == to && copiedFrom == from && ERR_get_error_nid_postfix() == 0, "param_copy receives both keys and queues nothing");

    TestAsn1Method empty{};
    SetKey(from, 116, &empty);
    copiedTo = nullptr;
    Require(EVP_PKEY_copy_parameters_nid_postfix(to, from) == 0 && copiedTo == nullptr, "a method without param_copy returns 0");
    Require(ERR_get_error_nid_postfix() == 0, "a method without param_copy queues nothing");

    SetKey(from, 116, reinterpret_cast<const void*>(0x10));
    bool threw = false;
    try {
        EVP_PKEY_copy_parameters_nid_postfix(to, from);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "an unreadable method throws");
}
}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free), reinterpret_cast<void*>(Calloc),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign),
        reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    void* pkey = EVP_PKEY_new_nid_postfix();
    Require(pkey != nullptr, "allocates a key");
    int fields[3];
    std::memcpy(fields, pkey, sizeof(fields));
    Require(fields[0] == 0 && fields[1] == 0, "a new key has type and save_type EVP_PKEY_NONE");
    Require(fields[2] == 1, "a new key holds one reference");
    const int extra = 2;
    std::memcpy(static_cast<std::byte*>(pkey) + 8, &extra, sizeof(extra));
    EVP_PKEY_free_nid_postfix(pkey);
    std::memcpy(fields, pkey, sizeof(fields));
    Require(fields[2] == 1, "freeing a shared key only drops one reference");
    EVP_PKEY_free_nid_postfix(pkey);
    EVP_PKEY_free_nid_postfix(nullptr);
    Require(liveAllocations == 0, "key lifecycle releases its allocation");
    TestCopyParametersThroughMethod();

    constexpr std::uint64_t firstSentinel = ErrorCode(2, 3, 17);
    constexpr std::uint64_t secondSentinel = ErrorCode(4, 5, 19);
    const int allocationsBeforeUnsupportedType = allocationAttempts;
    const int freesBeforeUnsupportedType = frees;
    LibreSslPutError_nid_no_patch(2, 3, 17);
    LibreSslPutError_nid_no_patch(4, 5, 19);
    const int result = SSL_CTX_use_PrivateKey_ASN1_nid_postfix(
        0, nullptr, reinterpret_cast<const unsigned char*>(static_cast<std::uintptr_t>(1)), -77);
    Require(result == 0, "an unsupported EVP_PKEY_NONE type fails before reading context or DER");
    Require(ERR_get_error_nid_postfix() == firstSentinel && ERR_get_error_nid_postfix() == secondSentinel,
        "the unsupported key type preserves earlier errors in FIFO order");
    Require(ERR_get_error_nid_postfix() == ErrorCode(6, 0xfff, 156), "unsupported algorithm error is first");
    Require(ERR_get_error_nid_postfix() == ErrorCode(13, 0xfff, 163), "ASN.1 unknown key type error is second");
    Require(ERR_get_error_nid_postfix() == ErrorCode(20, 0xfff, 13), "SSL ASN.1 wrapper error is last");
    Require(ERR_get_error_nid_postfix() == 0, "the wrapper adds exactly three errors");
    Require(allocationAttempts == allocationsBeforeUnsupportedType + 1, "EVP_PKEY_NONE allocates one temporary key");
    Require(frees == freesBeforeUnsupportedType + 1 && liveAllocations == 0, "unsupported key type frees its temporary key");

    constexpr std::uint64_t allocationSentinel = ErrorCode(2, 3, 23);
    const int allocationsBeforeFailure = allocationAttempts;
    const int freesBeforeFailure = frees;
    LibreSslPutError_nid_no_patch(2, 3, 23);
    failNextAllocation = true;
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(
        0, nullptr, reinterpret_cast<const unsigned char*>(static_cast<std::uintptr_t>(1)), -77) == 0,
        "a failed EVP_PKEY allocation returns zero");
    Require(ERR_get_error_nid_postfix() == allocationSentinel, "allocation failure preserves existing errors");
    Require(ERR_get_error_nid_postfix() == ErrorCode(6, 0xfff, 65), "EVP_PKEY allocation failure queues EVP malloc first");
    Require(ERR_get_error_nid_postfix() == ErrorCode(13, 0xfff, 6), "d2i queues ASN.1 EVP-library after allocation failure");
    Require(ERR_get_error_nid_postfix() == ErrorCode(20, 0xfff, 13), "SSL appends ASN.1-library after d2i failure");
    Require(ERR_get_error_nid_postfix() == 0, "allocation failure adds exactly three errors after the sentinel");
    Require(allocationAttempts == allocationsBeforeFailure + 1, "the OOM path attempts one EVP_PKEY allocation");
    Require(frees == freesBeforeFailure, "the OOM path does not free an unallocated key");
    Require(liveAllocations == 0, "a failed key allocation leaves no live key");

    try {
        EVP_PKEY_get1_EC_KEY_nid_postfix(nullptr);
        Require(false, "null pkey throws invalid_argument");
    } catch (const std::invalid_argument&) {}

    void* const nonEcKey = EVP_PKEY_new_nid_postfix();
    Require(nonEcKey != nullptr, "allocates non-EC key");
    Require(EVP_PKEY_get1_EC_KEY_nid_postfix(nonEcKey) == nullptr, "non-EC key returns nullptr");
    Require(ERR_get_error_nid_postfix() == ErrorCode(6, 0xfff, 142), "queues ReasonExpectingAnEcKey");
    EVP_PKEY_free_nid_postfix(nonEcKey);

    void* const emptyEcKey = EVP_PKEY_new_nid_postfix();
    Require(emptyEcKey != nullptr, "allocates empty EC key");
    auto* const emptyTestPkey = static_cast<TestPkey*>(emptyEcKey);
    emptyTestPkey->type = 408;
    emptyTestPkey->saveType = 408;
    try {
        EVP_PKEY_get1_EC_KEY_nid_postfix(emptyEcKey);
        Require(false, "EC key without object throws");
    } catch (const std::invalid_argument&) {}
    EVP_PKEY_free_nid_postfix(emptyEcKey);

    EcKey* const createdEc = EC_KEY_new_by_curve_name_nid_postfix(415);
    Require(createdEc != nullptr, "allocates curve key");
    Require(EcReferences(createdEc) == 1, "new EC key has one reference");

    void* const validEcPkey = EVP_PKEY_new_nid_postfix();
    Require(validEcPkey != nullptr, "allocates valid EC pkey");
    auto* const validTestPkey = static_cast<TestPkey*>(validEcPkey);
    validTestPkey->type = 408;
    validTestPkey->saveType = 408;
    validTestPkey->key = createdEc;

    EcKey* const retrievedEc = EVP_PKEY_get1_EC_KEY_nid_postfix(validEcPkey);
    Require(retrievedEc == createdEc, "retrieves same EC key pointer");
    Require(EcReferences(retrievedEc) == 2, "increments EC key references");

    EVP_PKEY_free_nid_postfix(validEcPkey);
    Require(liveAllocations == 0, "freeing valid EC pkey releases its EVP_PKEY allocation");
    Require(EcReferences(retrievedEc) == 1, "EVP_PKEY_free drops one EC key reference");
    EC_KEY_free_nid_postfix(retrievedEc);

    EcKey* const soleEc = EC_KEY_new_by_curve_name_nid_postfix(415);
    Require(soleEc != nullptr, "allocates sole curve key");
    void* const soleEcPkey = EVP_PKEY_new_nid_postfix();
    Require(soleEcPkey != nullptr, "allocates sole EC pkey");
    auto* const soleTestPkey = static_cast<TestPkey*>(soleEcPkey);
    soleTestPkey->type = 408;
    soleTestPkey->saveType = 408;
    soleTestPkey->key = soleEc;
    EVP_PKEY_free_nid_postfix(soleEcPkey);
    Require(liveAllocations == 0, "freeing sole EC pkey releases all allocations");

    EcKey* const amethEc = EC_KEY_new_by_curve_name_nid_postfix(415);
    Require(amethEc != nullptr, "allocates curve key for unknown ameth check");
    void* const amethEcPkey = EVP_PKEY_new_nid_postfix();
    Require(amethEcPkey != nullptr, "allocates EC pkey for unknown ameth check");
    auto* const amethTestPkey = static_cast<TestPkey*>(amethEcPkey);
    int dummyAmeth = 0;
    amethTestPkey->type = 408;
    amethTestPkey->saveType = 408;
    amethTestPkey->ameth = &dummyAmeth;
    amethTestPkey->key = amethEc;
    bool unknownAmethThrew = false;
    try {
        EVP_PKEY_free_nid_postfix(amethEcPkey);
    } catch (const std::exception&) {
        unknownAmethThrew = true;
    }
    Require(unknownAmethThrew, "EC key with unknown ameth throws on EVP_PKEY_free");
    Require(amethTestPkey->references == 1 && EcReferences(amethEc) == 1, "throwing EVP_PKEY_free preserves EC key references");
    amethTestPkey->ameth = nullptr;
    EVP_PKEY_free_nid_postfix(amethEcPkey);
    Require(liveAllocations == 0, "clearing unknown ameth releases EC pkey allocations");

    LibreSslRsa* const nullAmethRsa = RSA_new_nid_postfix();
    Require(nullAmethRsa != nullptr && nullAmethRsa->references == 1, "allocates RSA key for null ameth check");
    void* const nullAmethRsaPkey = EVP_PKEY_new_nid_postfix();
    Require(nullAmethRsaPkey != nullptr, "allocates RSA pkey for null ameth check");
    auto* const nullAmethRsaTestPkey = static_cast<TestPkey*>(nullAmethRsaPkey);
    nullAmethRsaTestPkey->type = 6;
    nullAmethRsaTestPkey->saveType = 6;
    nullAmethRsaTestPkey->key = nullAmethRsa;
    Require(EVP_PKEY_get1_RSA_nid_postfix(nullAmethRsaPkey) == nullAmethRsa, "retrieves null-ameth RSA key");
    Require(nullAmethRsa->references == 2, "EVP_PKEY_get1_RSA increments RSA reference count");
    EVP_PKEY_free_nid_postfix(nullAmethRsaPkey);
    Require(nullAmethRsa->references == 1, "EVP_PKEY_free drops RSA reference when ameth is null");
    RSA_free_nid_postfix(nullAmethRsa);
    Require(liveAllocations == 0, "freeing null-ameth RSA pkey releases all allocations");

    EcKey* const replacedEc = EC_KEY_new_by_curve_name_nid_postfix(415);
    Require(replacedEc != nullptr, "allocates replaced curve key");
    void* const replacedEcPkey = EVP_PKEY_new_nid_postfix();
    Require(replacedEcPkey != nullptr, "allocates replaced EC pkey");
    auto* const replacedTestPkey = static_cast<TestPkey*>(replacedEcPkey);
    replacedTestPkey->type = 408;
    replacedTestPkey->saveType = 408;
    replacedTestPkey->key = replacedEc;
    Require(EVP_PKEY_get1_EC_KEY_nid_postfix(replacedEcPkey) == replacedEc, "retrieves replaced EC key");
    Require(EcReferences(replacedEc) == 2, "replaced EC key holds two references");
    Require(EVP_PKEY_set1_RSA_nid_postfix(replacedEcPkey, nullptr) == 0, "assigning a null RSA key returns zero");
    Require(EcReferences(replacedEc) == 1, "replacing an EC key drops its EVP_PKEY reference");
    Require(replacedTestPkey->type == 6 && replacedTestPkey->key == nullptr, "replaced key becomes an empty RSA key");
    Require(replacedTestPkey->ameth != nullptr, "replaced key carries the RSA method");
    EVP_PKEY_free_nid_postfix(replacedEcPkey);
    EC_KEY_free_nid_postfix(replacedEc);
    Require(liveAllocations == 0, "replacing and freeing an EC key releases all allocations");

    void* const pkeyA = EVP_PKEY_new_nid_postfix();
    void* const pkeyB = EVP_PKEY_new_nid_postfix();
    static_cast<TestPkey*>(pkeyA)->type = 408;
    static_cast<TestPkey*>(pkeyB)->type = 6;
    Require(EVP_PKEY_copy_parameters_nid_postfix(pkeyA, pkeyB) == 0, "mismatched types return zero");
    Require(ERR_get_error_nid_postfix() == ErrorCode(6, 0xfff, 101), "queues ReasonDifferentKeyTypes");
    EVP_PKEY_free_nid_postfix(pkeyA);
    EVP_PKEY_free_nid_postfix(pkeyB);
    Require(liveAllocations == 0, "cleanup leaves no live allocations");

    return 0;
}
