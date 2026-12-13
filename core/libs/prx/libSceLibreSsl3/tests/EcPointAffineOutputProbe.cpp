#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EC_POINT affine output probe check failed at line %u\n", location.line());
    std::abort();
}

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI Release(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

constexpr int P256 = 415;

const std::array<unsigned char, 32> GeneratorX{
    0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5, 0x63, 0xa4, 0x40, 0xf2,
    0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0, 0xf4, 0xa1, 0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96};
const std::array<unsigned char, 32> GeneratorY{
    0x4f, 0xe3, 0x42, 0xe2, 0xfe, 0x1a, 0x7f, 0x9b, 0x8e, 0xe7, 0xeb, 0x4a, 0x7c, 0x0f, 0x9e, 0x16,
    0x2b, 0xce, 0x33, 0x57, 0x6b, 0x31, 0x5e, 0xce, 0xcb, 0xb6, 0x40, 0x68, 0x37, 0xbf, 0x51, 0xf5};

LibreSsl3Bignum* AsNative(Bignum* value) {
    return reinterpret_cast<LibreSsl3Bignum*>(value);
}

std::vector<unsigned char> Bytes(const Bignum* value) {
    const int bits = BN_num_bits_nid_postfix(value);
    Require(bits >= 0);
    const int length = (bits + 7) / 8;
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    if (length != 0) Require(BN_bn2bin_nid_postfix(value, bytes.data()) == length);
    return bytes;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

unsigned char* ReservePage(bool writable) {
#ifdef _WIN32
    auto* base = static_cast<unsigned char*>(VirtualAlloc(nullptr, PageSize(), MEM_RESERVE | MEM_COMMIT,
        writable ? PAGE_READWRITE : PAGE_NOACCESS));
    Require(base != nullptr);
#else
    auto* base = static_cast<unsigned char*>(mmap(nullptr, PageSize(), writable ? (PROT_READ | PROT_WRITE) : PROT_NONE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
#endif
    return base;
}

void ReleasePage(unsigned char* base) {
#ifdef _WIN32
    Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(base, PageSize()) == 0);
#endif
}

bool Faults(EcGroup* group, EcPoint* point, LibreSsl3Bignum* x, LibreSsl3Bignum* y) {
    try {
        EC_POINT_get_affine_coordinates_GFp_nid_postfix(group, point, x, y, nullptr);
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

void CheckX509PrintMultiCharRdn() {
    constexpr int BioControlInfo = 3;
    const unsigned char oidCommonName[] = {0x55, 0x04, 0x03};
    const unsigned char oidEmailAddress[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x01};
    const unsigned char oidUserId[] = {0x09, 0x92, 0x26, 0x89, 0x93, 0xf2, 0x2c, 0x64, 0x01, 0x01};
    const unsigned char oidSerialNumber[] = {0x55, 0x04, 0x05};
    const unsigned char oidSha256WithRsa[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};

    unsigned char versionBytes[] = {0x02};
    unsigned char serialBytes[] = {0x01};
    unsigned char notBeforeBytes[] = "261117200104Z";
    unsigned char notAfterBytes[] = "361114200104Z";
    unsigned char commonNameBytes[] = "foo/bar";
    unsigned char emailBytes[] = "admin@example.com";
    unsigned char userIdBytes[] = "42";
    unsigned char serialNumberBytes[] = "99";

    LibreSsl3Asn1String version{1, 2, versionBytes, 0};
    LibreSsl3Asn1String serial{1, 2, serialBytes, 0};
    LibreSsl3Asn1String signature{0, 3, nullptr, 0};
    LibreSsl3Asn1String notBefore{13, 23, notBeforeBytes, 0};
    LibreSsl3Asn1String notAfter{13, 23, notAfterBytes, 0};
    LibreSsl3X509Validity validity{&notBefore, &notAfter};

    LibreSslAsn1Object commonNameObject{nullptr, nullptr, 13, sizeof(oidCommonName), oidCommonName, 0};
    LibreSslAsn1Object emailObject{nullptr, nullptr, 48, sizeof(oidEmailAddress), oidEmailAddress, 0};
    LibreSslAsn1Object userIdObject{nullptr, nullptr, 458, sizeof(oidUserId), oidUserId, 0};
    LibreSslAsn1Object serialNumberObject{nullptr, nullptr, 105, sizeof(oidSerialNumber), oidSerialNumber, 0};
    LibreSslAsn1Object algorithmObject{nullptr, nullptr, 0, sizeof(oidSha256WithRsa), oidSha256WithRsa, 0};
    LibreSsl3X509Algor algorithm{&algorithmObject, nullptr};

    LibreSsl3Asn1String commonNameValue{7, 12, commonNameBytes, 0};
    LibreSsl3Asn1String emailValue{17, 22, emailBytes, 0};
    LibreSsl3Asn1String userIdValue{2, 12, userIdBytes, 0};
    LibreSsl3Asn1String serialNumberValue{2, 19, serialNumberBytes, 0};

    LibreSslX509NameEntry issuerEntries[1] = {
        {&commonNameObject, &commonNameValue, 0, 1},
    };
    char* issuerPointers[1] = {reinterpret_cast<char*>(&issuerEntries[0])};
    LibreSslStack issuerStack{1, issuerPointers, 0, 1, nullptr};
    LibreSslX509Name issuer{&issuerStack, 0, nullptr, nullptr, 0};

    LibreSslX509NameEntry subjectEntries[4] = {
        {&commonNameObject, &commonNameValue, 0, 1},
        {&emailObject, &emailValue, 0, 1},
        {&userIdObject, &userIdValue, 0, 1},
        {&serialNumberObject, &serialNumberValue, 0, 1},
    };
    char* subjectPointers[4] = {
        reinterpret_cast<char*>(&subjectEntries[0]),
        reinterpret_cast<char*>(&subjectEntries[1]),
        reinterpret_cast<char*>(&subjectEntries[2]),
        reinterpret_cast<char*>(&subjectEntries[3]),
    };
    LibreSslStack subjectStack{4, subjectPointers, 0, 4, nullptr};
    LibreSslX509Name subject{&subjectStack, 0, nullptr, nullptr, 0};

    char* oneline = X509_NAME_oneline_nid_postfix(&subject, nullptr, 0);
    Require(oneline != nullptr);
    Require(std::string(oneline) == "/CN=foo/bar/emailAddress=admin@example.com/UID=42/serialNumber=99");
    free_nid_postfix(oneline);

    LibreSsl3CertificateInfo info{};
    info.version = &version;
    info.serialNumber = &serial;
    info.signature = &algorithm;
    info.issuer = &issuer;
    info.validity = &validity;
    info.subject = &subject;

    LibreSsl3Certificate certificate{};
    certificate.certInfo = &info;
    certificate.sigAlg = &algorithm;
    const LibreSsl3Asn1String* signaturePointer = &signature;
    std::memcpy(certificate.rest, &signaturePointer, sizeof(signaturePointer));

    LibreSsl::Bio* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr);
    Require(X509_print_nid_postfix(bio, &certificate) == 1);
    char* data = nullptr;
    const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioControlInfo, 0, &data);
    Require(length > 0 && data != nullptr);
    const std::string output(data, static_cast<std::size_t>(length));
    Require(output.find("Subject: CN=foo/bar/emailAddress=admin@example.com, UID=42/serialNumber=99\n") !=
        std::string::npos);
    Require(output.find("Serial Number: 1 (0x1)\n") != std::string::npos);
    BIO_free_nid_postfix(bio);
}

void Run() {
    EcGroup* group = EC_GROUP_new_by_curve_name_nid_postfix(P256);
    Require(group != nullptr);
    EcPoint* point = EC_POINT_new_nid_postfix(group);
    Require(point != nullptr);
    Bignum* generatorX = BN_bin2bn_nid_postfix(GeneratorX.data(), static_cast<int>(GeneratorX.size()), nullptr);
    Bignum* generatorY = BN_bin2bn_nid_postfix(GeneratorY.data(), static_cast<int>(GeneratorY.size()), nullptr);
    Require(generatorX != nullptr && generatorY != nullptr);
    Require(EC_POINT_set_affine_coordinates_GFp_nid_postfix(group, point, AsNative(generatorX), AsNative(generatorY), nullptr) == 1);

    unsigned char* guard = ReservePage(false);
    Require(Faults(group, point, reinterpret_cast<LibreSsl3Bignum*>(guard), nullptr));
    Require(Faults(group, point, nullptr, reinterpret_cast<LibreSsl3Bignum*>(guard)));
    ReleasePage(guard);

    unsigned char* recordPage = ReservePage(true);
    auto* record = reinterpret_cast<LibreSsl3Bignum*>(recordPage);
    unsigned char* limbGuard = ReservePage(false);
    record->data = reinterpret_cast<std::uint64_t*>(limbGuard);
    record->top = 1;
    record->capacity = 4;
    record->negative = 0;
    record->flags = 0;
    Require(Faults(group, point, record, nullptr));
    record->capacity = 2;
    Require(Faults(group, point, nullptr, record));
    ReleasePage(limbGuard);
    ReleasePage(recordPage);

    Require(EC_POINT_get_affine_coordinates_GFp_nid_postfix(group, point, nullptr, nullptr, nullptr) == 1);

    Bignum* x = BN_bin2bn_nid_postfix(nullptr, 0, nullptr);
    Bignum* y = BN_bin2bn_nid_postfix(nullptr, 0, nullptr);
    Require(x != nullptr && y != nullptr);
    Require(EC_POINT_get_affine_coordinates_GFp_nid_postfix(group, point, AsNative(x), AsNative(y), nullptr) == 1);
    Require(Bytes(x) == std::vector<unsigned char>(GeneratorX.begin(), GeneratorX.end()));
    Require(Bytes(y) == std::vector<unsigned char>(GeneratorY.begin(), GeneratorY.end()));

    Bignum* onlyX = BN_bin2bn_nid_postfix(nullptr, 0, nullptr);
    Require(onlyX != nullptr);
    Require(EC_POINT_get_affine_coordinates_GFp_nid_postfix(group, point, AsNative(onlyX), nullptr, nullptr) == 1);
    Require(Bytes(onlyX) == std::vector<unsigned char>(GeneratorX.begin(), GeneratorX.end()));

    Bignum* onlyY = BN_bin2bn_nid_postfix(nullptr, 0, nullptr);
    Require(onlyY != nullptr);
    Require(EC_POINT_get_affine_coordinates_GFp_nid_postfix(group, point, nullptr, AsNative(onlyY), nullptr) == 1);
    Require(Bytes(onlyY) == std::vector<unsigned char>(GeneratorY.begin(), GeneratorY.end()));

    BN_free_nid_postfix(onlyX);
    BN_free_nid_postfix(onlyY);
    BN_free_nid_postfix(x);
    BN_free_nid_postfix(y);
    BN_free_nid_postfix(generatorX);
    BN_free_nid_postfix(generatorY);
    EC_POINT_free_nid_postfix(point);
    EC_GROUP_free_nid_postfix(group);

    CheckX509PrintMultiCharRdn();
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "EC_POINT affine output probe threw: %s\n", error.what());
        return 1;
    }
    std::puts("LibreSSL3 EC_POINT affine output probe tests passed");
}
