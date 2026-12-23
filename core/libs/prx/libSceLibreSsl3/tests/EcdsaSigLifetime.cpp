#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Pkcs7.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using String = Asn1String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 ECDSA check failed at line %u\n", location.line());
    std::abort();
}

std::unordered_map<void*, std::size_t> allocations;
std::unordered_map<void*, std::size_t> zeroed;
int allocationsUntilFailure = -1;

bool FailAllocation() {
    if (allocationsUntilFailure == 0) {
        allocationsUntilFailure = -1;
        return true;
    }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    return false;
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    if (FailAllocation()) return nullptr;
    void* result = std::malloc(size);
    Require(result != nullptr);
    allocations.emplace(result, size);
    return result;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer) return;
    const auto found = allocations.find(pointer);
    Require(found != allocations.end());
    const auto cleared = zeroed.find(pointer);
    if (cleared != zeroed.end()) {
        const auto* bytes = static_cast<const unsigned char*>(pointer);
        for (std::size_t index = 0; index < cleared->second; ++index) Require(bytes[index] == 0);
        zeroed.erase(cleared);
    }
    allocations.erase(found);
    std::free(pointer);
}

void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) {
    if (FailAllocation()) return nullptr;
    if (!pointer) return Allocate_nid_no_patch(size);
    const auto found = allocations.find(pointer);
    Require(found != allocations.end());
    void* result = std::realloc(pointer, size);
    Require(result != nullptr);
    allocations.erase(found);
    allocations.emplace(result, size);
    return result;
}

void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) {
    if (FailAllocation()) return nullptr;
    void* result = std::calloc(count, size);
    Require(result != nullptr);
    allocations.emplace(result, count * size);
    return result;
}

void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

constexpr std::uint64_t Asn1Error(std::uint64_t reason) {
    return 0x0dfff000 | reason;
}

void ExpectError(std::uint64_t expected) {
    Require(ERR_get_error_nid_postfix() == expected);
    Require(ERR_get_error_nid_postfix() == 0);
}

Bignum* OwnedBignum() {
    auto* value = static_cast<Bignum*>(Allocate_nid_no_patch(sizeof(Bignum)));
    value->d = static_cast<std::uint64_t*>(Allocate_nid_no_patch(2 * sizeof(std::uint64_t)));
    value->d[0] = 1;
    value->d[1] = 0;
    value->top = 1;
    value->dmax = 2;
    value->neg = 0;
    value->flags = 1;
    return value;
}

String* OwnedString(unsigned char byte) {
    auto* value = static_cast<String*>(Allocate_nid_no_patch(sizeof(String)));
    auto* data = static_cast<unsigned char*>(Allocate_nid_no_patch(2));
    data[0] = byte;
    data[1] = 0;
    *value = {1, 2, data, 0};
    return value;
}

void SignatureNew() {
    LibreSsl3EcdsaSig* signature = ECDSA_SIG_new_nid_postfix();
    Require(signature != nullptr);
    Require(allocations.size() == 3 && allocations.at(signature) == sizeof(LibreSsl3EcdsaSig));
    const void* r = nullptr;
    const void* s = nullptr;
    ECDSA_SIG_get0_nid_postfix(signature, &r, &s);
    Require(r != nullptr && s != nullptr && r != s && r == signature->r && s == signature->s);
    for (const void* component : {r, s}) {
        const auto* value = static_cast<const Bignum*>(component);
        Require(allocations.at(const_cast<void*>(component)) == sizeof(Bignum));
        Require(value->d == nullptr && value->top == 0 && value->dmax == 0 && value->neg == 0 && value->flags == 1);
        Require(BN_num_bits_nid_postfix(value) == 0);
    }
    Require(ERR_get_error_nid_postfix() == 0);

    const unsigned char bytes[] = {0x01, 0x02};
    Require(BN_bin2bn_nid_postfix(bytes, 2, static_cast<Bignum*>(signature->r)) == signature->r);
    Require(BN_num_bits_nid_postfix(static_cast<const Bignum*>(signature->r)) == 9);
    Require(BN_set_word_nid_postfix(static_cast<Bignum*>(signature->s), 7) == 1);
    Require(BN_num_bits_nid_postfix(static_cast<const Bignum*>(signature->s)) == 3);

    const std::size_t before = allocations.size();
    allocationsUntilFailure = 0;
    Require(ECDSA_SIG_new_nid_postfix() == nullptr);
    Require(allocations.size() == before);
    ExpectError(Asn1Error(65));

    for (int failing = 1; failing <= 2; ++failing) {
        allocationsUntilFailure = failing;
        Require(ECDSA_SIG_new_nid_postfix() == nullptr);
        Require(allocationsUntilFailure == -1);
        Require(allocations.size() == before);
        Require(ERR_get_error_nid_postfix() == Asn1Error(65));
        ExpectError(Asn1Error(65));
    }

    ECDSA_SIG_free_nid_postfix(signature);
    Require(allocations.empty());
}

void SignatureSet() {
    LibreSsl3EcdsaSig* signature = ECDSA_SIG_new_nid_postfix();
    Require(signature != nullptr);
    void* const initialR = signature->r;
    void* const initialS = signature->s;
    Require(initialR != nullptr && initialS != nullptr);
    Require(ECDSA_SIG_set0_nid_postfix(signature, nullptr, nullptr) == 0);
    Require(signature->r == initialR && signature->s == initialS && allocations.size() == 3);

    Bignum* r = OwnedBignum();
    Bignum* s = OwnedBignum();
    Require(ECDSA_SIG_set0_nid_postfix(signature, r, s) == 1);
    Require(signature->r == r && signature->s == s);
    Require(allocations.size() == 1 + 2 + 2 && !allocations.contains(initialR) && !allocations.contains(initialS));

    Require(ECDSA_SIG_set0_nid_postfix(signature, nullptr, s) == 0);
    Require(signature->r == r && signature->s == s);

    Bignum* r2 = OwnedBignum();
    Bignum* s2 = OwnedBignum();
    Require(ECDSA_SIG_set0_nid_postfix(signature, r2, s2) == 1);
    Require(signature->r == r2 && signature->s == s2);
    Require(allocations.size() == 1 + 2 + 2);

    Require(ECDSA_SIG_set0_nid_postfix(nullptr, nullptr, s2) == 0);
    Require(ECDSA_SIG_set0_nid_postfix(nullptr, r2, nullptr) == 0);
    Require(ECDSA_SIG_set0_nid_postfix(reinterpret_cast<LibreSsl3EcdsaSig*>(0x10), nullptr, nullptr) == 0);
    bool threw = false;
    try {
        ECDSA_SIG_set0_nid_postfix(nullptr, r2, s2);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    ECDSA_SIG_free_nid_postfix(signature);
    Require(allocations.empty());
    ECDSA_SIG_free_nid_postfix(nullptr);

    auto* badSig = reinterpret_cast<LibreSsl3EcdsaSig*>(0x10);
    Bignum* keepR = OwnedBignum();
    Bignum* keepS = OwnedBignum();
    threw = false;
    errno = 71;
    try {
        ECDSA_SIG_set0_nid_postfix(badSig, keepR, keepS);
    } catch (const std::invalid_argument&) {
        threw = errno == 71;
    }
    Require(threw);
    threw = false;
    errno = 71;
    try {
        ECDSA_SIG_free_nid_postfix(badSig);
    } catch (const std::invalid_argument&) {
        threw = errno == 71;
    }
    Require(threw);

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* roPage = static_cast<LibreSsl3EcdsaSig*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(roPage != nullptr);
    *roPage = {keepR, keepS};
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    const long hostPage = sysconf(_SC_PAGESIZE);
    Require(hostPage > 0);
    const std::size_t pageSize = static_cast<std::size_t>(hostPage);
    auto* roPage = static_cast<LibreSsl3EcdsaSig*>(mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(roPage != MAP_FAILED);
    *roPage = {keepR, keepS};
    Require(mprotect(roPage, pageSize, PROT_READ) == 0);
#endif
    threw = false;
    errno = 71;
    try {
        ECDSA_SIG_set0_nid_postfix(roPage, keepR, keepS);
    } catch (const std::invalid_argument&) {
        threw = errno == 71;
    }
    Require(threw && roPage->r == keepR && roPage->s == keepS);
#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
    BN_free_nid_postfix(keepR);
    BN_free_nid_postfix(keepS);
    Require(allocations.empty());
}

void TypeFree() {
    auto* stringType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *stringType = {};
    stringType->type = 2;
    stringType->value.pointer = OwnedString(7);
    zeroed.emplace(static_cast<String*>(stringType->value.pointer)->data, 1);
    ASN1_TYPE_free_nid_postfix(stringType);
    Require(allocations.empty());

    auto* objectType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *objectType = {};
    objectType->type = 6;
    auto* object = static_cast<LibreSslAsn1Object*>(Allocate_nid_no_patch(sizeof(LibreSslAsn1Object)));
    auto* objectData = static_cast<unsigned char*>(Allocate_nid_no_patch(2));
    objectData[0] = 1;
    objectData[1] = 2;
    *object = {nullptr, nullptr, 1, 2, objectData, 0x01 | 0x08};
    objectType->value.pointer = object;
    zeroed.emplace(objectData, 2);
    ASN1_TYPE_free_nid_postfix(objectType);
    Require(allocations.empty());

    auto* nullDataObjectType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *nullDataObjectType = {};
    nullDataObjectType->type = 6;
    auto* nullDataObject = static_cast<LibreSslAsn1Object*>(Allocate_nid_no_patch(sizeof(LibreSslAsn1Object)));
    *nullDataObject = {nullptr, nullptr, 1, 4, nullptr, 0x01 | 0x08};
    nullDataObjectType->value.pointer = nullDataObject;
    ASN1_TYPE_free_nid_postfix(nullDataObjectType);
    Require(allocations.empty());

    auto* innerType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *innerType = {};
    innerType->type = 2;
    innerType->value.pointer = OwnedString(9);
    zeroed.emplace(static_cast<String*>(innerType->value.pointer)->data, 1);
    auto* anyType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *anyType = {};
    anyType->type = -4;
    anyType->value.pointer = innerType;
    ASN1_TYPE_free_nid_postfix(anyType);
    Require(allocations.empty());

    auto* booleanType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *booleanType = {};
    booleanType->type = 1;
    booleanType->value.boolean = 0xff;
    ASN1_TYPE_free_nid_postfix(booleanType);
    Require(allocations.empty());

    auto* nullType = static_cast<Asn1Type*>(Allocate_nid_no_patch(sizeof(Asn1Type)));
    *nullType = {};
    nullType->type = 5;
    ASN1_TYPE_free_nid_postfix(nullType);
    Require(allocations.empty());

    ASN1_TYPE_free_nid_postfix(nullptr);

    bool faulted = false;
    try {
        ASN1_TYPE_free_nid_postfix(reinterpret_cast<Asn1Type*>(static_cast<std::uintptr_t>(0x10)));
    } catch (const std::runtime_error& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    Require(faulted);
    Require(allocations.empty());
}

void Pkcs7ObjectFree() {
    auto* shortName = static_cast<char*>(Allocate_nid_no_patch(3));
    std::memcpy(shortName, "sn", 3);
    auto* longName = static_cast<char*>(Allocate_nid_no_patch(3));
    std::memcpy(longName, "ln", 3);
    auto* oidData = static_cast<unsigned char*>(Allocate_nid_no_patch(2));
    oidData[0] = 0x2a;
    oidData[1] = 0x86;
    zeroed.emplace(oidData, 2);
    auto* pkcs7Type = static_cast<Asn1Object_nid_no_patch*>(Allocate_nid_no_patch(sizeof(Asn1Object_nid_no_patch)));
    *pkcs7Type = {shortName, longName, 0, 2, oidData, 0x01 | 0x04 | 0x08};

    auto* innerShortName = static_cast<char*>(Allocate_nid_no_patch(3));
    std::memcpy(innerShortName, "is", 3);
    auto* innerLongName = static_cast<char*>(Allocate_nid_no_patch(3));
    std::memcpy(innerLongName, "il", 3);
    auto* innerOidData = static_cast<unsigned char*>(Allocate_nid_no_patch(2));
    innerOidData[0] = 0x2b;
    innerOidData[1] = 0x0e;
    zeroed.emplace(innerOidData, 2);
    auto* innerObject = static_cast<Asn1Object_nid_no_patch*>(Allocate_nid_no_patch(sizeof(Asn1Object_nid_no_patch)));
    *innerObject = {innerShortName, innerLongName, 0, 2, innerOidData, 0x01 | 0x04 | 0x08};

    auto* asn1Value = static_cast<LibreSsl3Asn1Type*>(Allocate_nid_no_patch(sizeof(LibreSsl3Asn1Type)));
    *asn1Value = {6, innerObject};

    auto* pkcs7 = static_cast<LibreSsl3Pkcs7*>(Allocate_nid_no_patch(sizeof(LibreSsl3Pkcs7)));
    *pkcs7 = {};
    pkcs7->type = pkcs7Type;
    pkcs7->d = asn1Value;

    PKCS7_free_nid_postfix(pkcs7);
    Require(allocations.empty() && zeroed.empty());

    auto* stackOidData = static_cast<unsigned char*>(Allocate_nid_no_patch(2));
    stackOidData[0] = 0x55;
    stackOidData[1] = 0x04;
    zeroed.emplace(stackOidData, 2);
    Asn1Object_nid_no_patch stackObj{nullptr, nullptr, 0, 2, stackOidData, 0x08};
    auto* stackPkcs7 = static_cast<LibreSsl3Pkcs7*>(Allocate_nid_no_patch(sizeof(LibreSsl3Pkcs7)));
    *stackPkcs7 = {};
    stackPkcs7->type = &stackObj;

    PKCS7_free_nid_postfix(stackPkcs7);
    Require(stackObj.data == nullptr && stackObj.length == 0);
    Require(allocations.empty() && zeroed.empty());

    auto* stackShortName = static_cast<char*>(Allocate_nid_no_patch(3));
    std::memcpy(stackShortName, "ss", 3);
    auto* stackLongName = static_cast<char*>(Allocate_nid_no_patch(3));
    std::memcpy(stackLongName, "sl", 3);
    Asn1Object_nid_no_patch stackNamesObj{stackShortName, stackLongName, 0, 0, nullptr, 0x04};
    auto* stackNamesPkcs7 = static_cast<LibreSsl3Pkcs7*>(Allocate_nid_no_patch(sizeof(LibreSsl3Pkcs7)));
    *stackNamesPkcs7 = {};
    stackNamesPkcs7->type = &stackNamesObj;

    PKCS7_free_nid_postfix(stackNamesPkcs7);
    Require(stackNamesObj.shortName == nullptr && stackNamesObj.longName == nullptr);
    Require(allocations.empty() && zeroed.empty());
}

}

int main() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Callocate_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch), reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    SignatureNew();
    SignatureSet();
    TypeFree();
    Pkcs7ObjectFree();
    Require(allocations.empty() && zeroed.empty());
    std::puts("libSceLibreSsl3 ECDSA and ASN.1 type tests passed");
}
