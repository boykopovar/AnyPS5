#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using GetBasic = LibreSslOcspBasicResponse* (APS5_VABI*)(LibreSslOcspResponse*);
using FreeBasic = void (APS5_VABI*)(LibreSslOcspBasicResponse*);
static_assert(std::is_same_v<decltype(&OCSP_response_get1_basic_nid_postfix), GetBasic>);
static_assert(std::is_same_v<decltype(&OCSP_BASICRESP_free_nid_postfix), FreeBasic>);

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL OCSP basic response check failed at line %u\n", location.line());
    std::abort();
}

std::unordered_map<void*, std::size_t> live;
int allocations = 0;
int failAt = -1;
int throwAt = -1;

bool Refuse() {
    if (allocations == throwAt) throw std::runtime_error("allocation interrupted");
    return allocations++ == failAt;
}

void* APS5_VABI Allocate(std::size_t bytes) {
    if (Refuse()) return nullptr;
    void* pointer = std::malloc(bytes ? bytes : 1);
    live.emplace(pointer, bytes);
    return pointer;
}

void APS5_VABI Free(void* pointer) {
    if (!pointer) return;
    Require(live.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Calloc(std::size_t count, std::size_t bytes) {
    if (Refuse()) return nullptr;
    void* pointer = std::calloc(count ? count : 1, bytes ? bytes : 1);
    live.emplace(pointer, count * bytes);
    return pointer;
}

void* APS5_VABI Reallocate(void* pointer, std::size_t bytes) {
    if (Refuse()) return nullptr;
    if (pointer) Require(live.erase(pointer) == 1);
    void* grown = std::realloc(pointer, bytes ? bytes : 1);
    live.emplace(grown, bytes);
    return grown;
}

void* APS5_VABI NoAlign(std::size_t, std::size_t) { throw std::runtime_error("unexpected align"); }
void* APS5_VABI NoRealign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected realign"); }
int APS5_VABI NoPosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void InitializeHeap() {
    void* const api[10] {reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free),
        reinterpret_cast<void*>(Calloc), reinterpret_cast<void*>(Reallocate),
        reinterpret_cast<void*>(NoAlign), reinterpret_cast<void*>(NoRealign),
        reinterpret_cast<void*>(NoPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api);
}

struct Asn1Type {
    int type;
    void* value;
};

struct Algorithm {
    LibreSslAsn1Object* algorithm;
    Asn1Type* parameter;
};

struct CertId {
    Algorithm* hashAlgorithm;
    Asn1String* issuerNameHash;
    Asn1String* issuerKeyHash;
    Asn1String* serialNumber;
};

struct Extension {
    LibreSslAsn1Object* object;
    int critical;
    Asn1String* value;
};

struct Buffer {
    std::size_t length;
    unsigned char* data;
    std::size_t capacity;
};

static_assert(sizeof(Asn1Type) == 16 && sizeof(Algorithm) == 16 && sizeof(CertId) == 32 && sizeof(Extension) == 24);
static_assert(sizeof(Buffer) == 24);

constexpr unsigned char GoodEc[] {
    0x30, 0x82, 0x01, 0x23, 0x0a, 0x01, 0x00, 0xa0, 0x82, 0x01, 0x1c, 0x30, 0x82, 0x01, 0x18, 0x06,
    0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x01, 0x04, 0x82, 0x01, 0x09, 0x30, 0x82,
    0x01, 0x05, 0x30, 0x81, 0xad, 0xa2, 0x16, 0x04, 0x14, 0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64,
    0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5, 0x25, 0x35, 0x5f, 0xfe, 0x1c, 0x18, 0x0f, 0x32,
    0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x38, 0x32, 0x30, 0x34, 0x34, 0x5a, 0x30, 0x65,
    0x30, 0x63, 0x30, 0x3b, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04,
    0x14, 0xaf, 0xe0, 0x56, 0x6d, 0x4c, 0x09, 0x8f, 0xf0, 0x0f, 0xa3, 0x37, 0x71, 0x89, 0x3f, 0x35,
    0x41, 0xe7, 0xf6, 0x89, 0xcd, 0x04, 0x14, 0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3,
    0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5, 0x25, 0x35, 0x5f, 0xfe, 0x1c, 0x02, 0x02, 0x12, 0x34, 0x80,
    0x00, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x33, 0x30, 0x30,
    0x30, 0x5a, 0xa0, 0x11, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x35, 0x30, 0x39,
    0x33, 0x30, 0x30, 0x30, 0x5a, 0xa1, 0x1b, 0x30, 0x19, 0x30, 0x17, 0x06, 0x09, 0x2b, 0x06, 0x01,
    0x05, 0x05, 0x07, 0x30, 0x01, 0x02, 0x04, 0x0a, 0x04, 0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x07, 0x08, 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x47,
    0x00, 0x30, 0x44, 0x02, 0x20, 0x72, 0x7f, 0x89, 0xc3, 0xe7, 0x25, 0xad, 0xb5, 0x0f, 0x65, 0xd0,
    0x17, 0x00, 0x78, 0xc0, 0xca, 0x02, 0x7a, 0xb7, 0x12, 0x42, 0x09, 0x09, 0xd4, 0x05, 0xa4, 0x9c,
    0x2b, 0x86, 0xee, 0x39, 0xb7, 0x02, 0x20, 0x63, 0x6d, 0x9c, 0xd7, 0x01, 0x48, 0x3a, 0xa1, 0x27,
    0x19, 0xfe, 0x22, 0x55, 0x9c, 0xcf, 0x88, 0xd7, 0xc9, 0xe0, 0xa9, 0xe1, 0xc0, 0x95, 0xdd, 0xd9,
    0xe7, 0x0b, 0x7e, 0x7f, 0xd6, 0x24, 0xf5,
};
constexpr unsigned char GoodEcKeyHash[] {
    0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5, 0x25,
    0x35, 0x5f, 0xfe, 0x1c,
};
constexpr unsigned char GoodEcProducedAt[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x38, 0x32, 0x30, 0x34, 0x34, 0x5a,
};
constexpr unsigned char GoodEcThisUpdate[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a,
};
constexpr unsigned char GoodEcNextUpdate[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x35, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a,
};
constexpr unsigned char GoodEcIssuerNameHash[] {
    0xaf, 0xe0, 0x56, 0x6d, 0x4c, 0x09, 0x8f, 0xf0, 0x0f, 0xa3, 0x37, 0x71, 0x89, 0x3f, 0x35, 0x41,
    0xe7, 0xf6, 0x89, 0xcd,
};
constexpr unsigned char GoodEcIssuerKeyHash[] {
    0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5, 0x25,
    0x35, 0x5f, 0xfe, 0x1c,
};
constexpr unsigned char GoodEcSerial[] {
    0x12, 0x34,
};
constexpr unsigned char GoodEcSignature[] {
    0x30, 0x44, 0x02, 0x20, 0x72, 0x7f, 0x89, 0xc3, 0xe7, 0x25, 0xad, 0xb5, 0x0f, 0x65, 0xd0, 0x17,
    0x00, 0x78, 0xc0, 0xca, 0x02, 0x7a, 0xb7, 0x12, 0x42, 0x09, 0x09, 0xd4, 0x05, 0xa4, 0x9c, 0x2b,
    0x86, 0xee, 0x39, 0xb7, 0x02, 0x20, 0x63, 0x6d, 0x9c, 0xd7, 0x01, 0x48, 0x3a, 0xa1, 0x27, 0x19,
    0xfe, 0x22, 0x55, 0x9c, 0xcf, 0x88, 0xd7, 0xc9, 0xe0, 0xa9, 0xe1, 0xc0, 0x95, 0xdd, 0xd9, 0xe7,
    0x0b, 0x7e, 0x7f, 0xd6, 0x24, 0xf5,
};
constexpr unsigned char RevokedRsa[] {
    0x30, 0x82, 0x01, 0x5a, 0x0a, 0x01, 0x00, 0xa0, 0x82, 0x01, 0x53, 0x30, 0x82, 0x01, 0x4f, 0x06,
    0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x01, 0x04, 0x82, 0x01, 0x40, 0x30, 0x82,
    0x01, 0x3c, 0x30, 0x81, 0xa6, 0xa2, 0x16, 0x04, 0x14, 0x9a, 0x85, 0xf4, 0x8f, 0x95, 0xf6, 0xee,
    0x9e, 0x3d, 0x9b, 0xb0, 0xaa, 0x7a, 0x75, 0x4f, 0xf2, 0xf0, 0x47, 0x3c, 0x9d, 0x18, 0x0f, 0x32,
    0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x38, 0x32, 0x30, 0x34, 0x34, 0x5a, 0x30, 0x7b,
    0x30, 0x79, 0x30, 0x3b, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04,
    0x14, 0xaf, 0xe0, 0x56, 0x6d, 0x4c, 0x09, 0x8f, 0xf0, 0x0f, 0xa3, 0x37, 0x71, 0x89, 0x3f, 0x35,
    0x41, 0xe7, 0xf6, 0x89, 0xcd, 0x04, 0x14, 0x9a, 0x85, 0xf4, 0x8f, 0x95, 0xf6, 0xee, 0x9e, 0x3d,
    0x9b, 0xb0, 0xaa, 0x7a, 0x75, 0x4f, 0xf2, 0xf0, 0x47, 0x3c, 0x9d, 0x02, 0x02, 0x00, 0x80, 0xa1,
    0x16, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x31, 0x30, 0x39, 0x33, 0x30, 0x30,
    0x30, 0x5a, 0xa0, 0x03, 0x0a, 0x01, 0x01, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31,
    0x34, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a, 0xa0, 0x11, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36,
    0x31, 0x31, 0x31, 0x36, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a, 0x30, 0x0d, 0x06, 0x09, 0x2a,
    0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x03, 0x81, 0x81, 0x00, 0x34, 0x5c,
    0x13, 0xbc, 0x9f, 0x99, 0xc3, 0x83, 0xad, 0xa0, 0x53, 0x09, 0x23, 0xab, 0x21, 0xd9, 0x93, 0xd6,
    0x8a, 0x89, 0x00, 0x6c, 0x1f, 0x4b, 0x80, 0x61, 0x44, 0x76, 0x2a, 0x50, 0xdc, 0x56, 0x68, 0x9d,
    0xba, 0x74, 0xcc, 0xb4, 0x33, 0x19, 0xd7, 0x75, 0x6a, 0x04, 0x5a, 0x11, 0xd0, 0x55, 0x90, 0x12,
    0x3d, 0xb4, 0x31, 0xf2, 0x45, 0x17, 0x3a, 0xa0, 0x11, 0xb1, 0xf7, 0x56, 0x1d, 0x0f, 0x82, 0x98,
    0x15, 0x3b, 0x13, 0x55, 0xbe, 0x24, 0xec, 0x8c, 0xf6, 0x36, 0xf2, 0xe1, 0xdb, 0x23, 0x9b, 0x29,
    0x4f, 0x8f, 0xff, 0x7d, 0xf0, 0x14, 0x0b, 0x78, 0x6c, 0x4c, 0x4b, 0x5a, 0x4c, 0x94, 0xa8, 0xe9,
    0x47, 0x6a, 0xa0, 0x24, 0x4d, 0xb7, 0xad, 0xe4, 0x5b, 0x41, 0xce, 0x6f, 0x05, 0x0d, 0x19, 0xe3,
    0xf1, 0x8b, 0x85, 0x5e, 0x04, 0xb6, 0x0a, 0x56, 0xca, 0xd8, 0x8f, 0xe2, 0xef, 0x1d,
};
constexpr unsigned char RevokedRsaKeyHash[] {
    0x9a, 0x85, 0xf4, 0x8f, 0x95, 0xf6, 0xee, 0x9e, 0x3d, 0x9b, 0xb0, 0xaa, 0x7a, 0x75, 0x4f, 0xf2,
    0xf0, 0x47, 0x3c, 0x9d,
};
constexpr unsigned char RevokedRsaProducedAt[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x38, 0x32, 0x30, 0x34, 0x34, 0x5a,
};
constexpr unsigned char RevokedRsaThisUpdate[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a,
};
constexpr unsigned char RevokedRsaNextUpdate[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x36, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a,
};
constexpr unsigned char RevokedRsaIssuerNameHash[] {
    0xaf, 0xe0, 0x56, 0x6d, 0x4c, 0x09, 0x8f, 0xf0, 0x0f, 0xa3, 0x37, 0x71, 0x89, 0x3f, 0x35, 0x41,
    0xe7, 0xf6, 0x89, 0xcd,
};
constexpr unsigned char RevokedRsaIssuerKeyHash[] {
    0x9a, 0x85, 0xf4, 0x8f, 0x95, 0xf6, 0xee, 0x9e, 0x3d, 0x9b, 0xb0, 0xaa, 0x7a, 0x75, 0x4f, 0xf2,
    0xf0, 0x47, 0x3c, 0x9d,
};
constexpr unsigned char RevokedRsaSerial[] {
    0x80,
};
constexpr unsigned char RevokedRsaSignature[] {
    0x34, 0x5c, 0x13, 0xbc, 0x9f, 0x99, 0xc3, 0x83, 0xad, 0xa0, 0x53, 0x09, 0x23, 0xab, 0x21, 0xd9,
    0x93, 0xd6, 0x8a, 0x89, 0x00, 0x6c, 0x1f, 0x4b, 0x80, 0x61, 0x44, 0x76, 0x2a, 0x50, 0xdc, 0x56,
    0x68, 0x9d, 0xba, 0x74, 0xcc, 0xb4, 0x33, 0x19, 0xd7, 0x75, 0x6a, 0x04, 0x5a, 0x11, 0xd0, 0x55,
    0x90, 0x12, 0x3d, 0xb4, 0x31, 0xf2, 0x45, 0x17, 0x3a, 0xa0, 0x11, 0xb1, 0xf7, 0x56, 0x1d, 0x0f,
    0x82, 0x98, 0x15, 0x3b, 0x13, 0x55, 0xbe, 0x24, 0xec, 0x8c, 0xf6, 0x36, 0xf2, 0xe1, 0xdb, 0x23,
    0x9b, 0x29, 0x4f, 0x8f, 0xff, 0x7d, 0xf0, 0x14, 0x0b, 0x78, 0x6c, 0x4c, 0x4b, 0x5a, 0x4c, 0x94,
    0xa8, 0xe9, 0x47, 0x6a, 0xa0, 0x24, 0x4d, 0xb7, 0xad, 0xe4, 0x5b, 0x41, 0xce, 0x6f, 0x05, 0x0d,
    0x19, 0xe3, 0xf1, 0x8b, 0x85, 0x5e, 0x04, 0xb6, 0x0a, 0x56, 0xca, 0xd8, 0x8f, 0xe2, 0xef, 0x1d,
};
constexpr unsigned char UnknownEc[] {
    0x30, 0x81, 0xed, 0x0a, 0x01, 0x00, 0xa0, 0x81, 0xe7, 0x30, 0x81, 0xe4, 0x06, 0x09, 0x2b, 0x06,
    0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x01, 0x04, 0x81, 0xd6, 0x30, 0x81, 0xd3, 0x30, 0x7c, 0xa2,
    0x16, 0x04, 0x14, 0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77,
    0x22, 0xb5, 0x25, 0x35, 0x5f, 0xfe, 0x1c, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31,
    0x34, 0x30, 0x38, 0x32, 0x30, 0x34, 0x34, 0x5a, 0x30, 0x51, 0x30, 0x4f, 0x30, 0x3a, 0x30, 0x09,
    0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14, 0xaf, 0xe0, 0x56, 0x6d, 0x4c,
    0x09, 0x8f, 0xf0, 0x0f, 0xa3, 0x37, 0x71, 0x89, 0x3f, 0x35, 0x41, 0xe7, 0xf6, 0x89, 0xcd, 0x04,
    0x14, 0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5,
    0x25, 0x35, 0x5f, 0xfe, 0x1c, 0x02, 0x01, 0x07, 0x82, 0x00, 0x18, 0x0f, 0x32, 0x30, 0x32, 0x36,
    0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a, 0x30, 0x0a, 0x06, 0x08, 0x2a,
    0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x47, 0x00, 0x30, 0x44, 0x02, 0x20, 0x39, 0x01,
    0x5b, 0x79, 0x92, 0x1a, 0x8f, 0x32, 0x38, 0xbd, 0x1a, 0x26, 0xc6, 0xa0, 0x57, 0x10, 0x98, 0x3b,
    0x9e, 0x15, 0xce, 0xbb, 0x96, 0x44, 0xac, 0xad, 0xde, 0x56, 0xd7, 0x90, 0xca, 0x20, 0x02, 0x20,
    0x31, 0xa6, 0xf4, 0xc3, 0x06, 0xb4, 0x6b, 0x62, 0x4d, 0xde, 0x8b, 0xd5, 0x0f, 0xd9, 0x32, 0x88,
    0x6d, 0x33, 0xf9, 0x85, 0x7b, 0xd0, 0x3c, 0x05, 0x9a, 0x26, 0xb0, 0xfd, 0x76, 0xe5, 0xc6, 0xd7,
};
constexpr unsigned char UnknownEcKeyHash[] {
    0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5, 0x25,
    0x35, 0x5f, 0xfe, 0x1c,
};
constexpr unsigned char UnknownEcProducedAt[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x38, 0x32, 0x30, 0x34, 0x34, 0x5a,
};
constexpr unsigned char UnknownEcThisUpdate[] {
    0x32, 0x30, 0x32, 0x36, 0x31, 0x31, 0x31, 0x34, 0x30, 0x39, 0x33, 0x30, 0x30, 0x30, 0x5a,
};
constexpr unsigned char UnknownEcIssuerNameHash[] {
    0xaf, 0xe0, 0x56, 0x6d, 0x4c, 0x09, 0x8f, 0xf0, 0x0f, 0xa3, 0x37, 0x71, 0x89, 0x3f, 0x35, 0x41,
    0xe7, 0xf6, 0x89, 0xcd,
};
constexpr unsigned char UnknownEcIssuerKeyHash[] {
    0x87, 0xa2, 0x7d, 0x80, 0x0e, 0xa9, 0x64, 0x87, 0xb3, 0x9d, 0xb3, 0xc1, 0x77, 0x22, 0xb5, 0x25,
    0x35, 0x5f, 0xfe, 0x1c,
};
constexpr unsigned char UnknownEcSerial[] {
    0x07,
};
constexpr unsigned char UnknownEcSignature[] {
    0x30, 0x44, 0x02, 0x20, 0x39, 0x01, 0x5b, 0x79, 0x92, 0x1a, 0x8f, 0x32, 0x38, 0xbd, 0x1a, 0x26,
    0xc6, 0xa0, 0x57, 0x10, 0x98, 0x3b, 0x9e, 0x15, 0xce, 0xbb, 0x96, 0x44, 0xac, 0xad, 0xde, 0x56,
    0xd7, 0x90, 0xca, 0x20, 0x02, 0x20, 0x31, 0xa6, 0xf4, 0xc3, 0x06, 0xb4, 0x6b, 0x62, 0x4d, 0xde,
    0x8b, 0xd5, 0x0f, 0xd9, 0x32, 0x88, 0x6d, 0x33, 0xf9, 0x85, 0x7b, 0xd0, 0x3c, 0x05, 0x9a, 0x26,
    0xb0, 0xfd, 0x76, 0xe5, 0xc6, 0xd7,
};

constexpr unsigned char Sha1Oid[] {0x2b, 0x0e, 0x03, 0x02, 0x1a};
constexpr unsigned char EcdsaSha256Oid[] {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02};
constexpr unsigned char RsaSha256Oid[] {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
constexpr unsigned char NonceOid[] {0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x02};
constexpr unsigned char NonceValue[] {0x04, 0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};

using Bytes = std::vector<unsigned char>;

Bytes Join(std::initializer_list<Bytes> parts) {
    Bytes result;
    for (const auto& part : parts) result.insert(result.end(), part.begin(), part.end());
    return result;
}

Bytes Tlv(unsigned char tag, std::initializer_list<Bytes> parts) {
    const Bytes content = Join(parts);
    Bytes result {tag};
    if (content.size() < 0x80) {
        result.push_back(static_cast<unsigned char>(content.size()));
    } else if (content.size() < 0x100) {
        result.insert(result.end(), {0x81, static_cast<unsigned char>(content.size())});
    } else {
        result.insert(result.end(), {0x82, static_cast<unsigned char>(content.size() >> 8), static_cast<unsigned char>(content.size())});
    }
    result.insert(result.end(), content.begin(), content.end());
    return result;
}

Bytes Raw(const unsigned char* data, std::size_t size) {
    return Bytes(data, data + size);
}

const Bytes BasicType {0x06, 0x09, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x01};
const Bytes Eoc {0x00, 0x00};

Bytes Response(const Bytes& basic, const Bytes& type = BasicType) {
    return Tlv(0x30, {{0x0a, 0x01, 0x00}, Tlv(0xa0, {Tlv(0x30, {type, Tlv(0x04, {basic})})})});
}

Bytes BasicOf(const unsigned char* der, std::size_t size) {
    const unsigned char* input = der;
    auto* response = d2i_OCSP_RESPONSE_nid_postfix(nullptr, &input, static_cast<std::int64_t>(size));
    Require(response && response->responseBytes);
    const auto* octets = static_cast<LibreSslOcspResponseBytes*>(response->responseBytes)->response;
    Bytes basic(octets->data, octets->data + octets->length);
    OCSP_RESPONSE_free_nid_postfix(response);
    return basic;
}

constexpr std::uint64_t Asn1(int reason) {
    return (std::uint64_t{13} << 24) | (std::uint64_t{0xfff} << 12) | static_cast<std::uint64_t>(reason);
}

constexpr std::uint64_t Buf(int reason) {
    return (std::uint64_t{7} << 24) | (std::uint64_t{0xfff} << 12) | static_cast<std::uint64_t>(reason);
}

constexpr std::uint64_t Ocsp(int reason) {
    return (std::uint64_t{39} << 24) | (std::uint64_t{0xfff} << 12) | static_cast<std::uint64_t>(reason);
}

std::vector<std::uint64_t> Errors() {
    std::vector<std::uint64_t> errors;
    while (const auto error = ERR_get_error_nid_postfix()) errors.push_back(error);
    return errors;
}

void RequireErrors(const std::vector<int>& reasons, std::source_location location = std::source_location::current()) {
    std::vector<std::uint64_t> expected;
    for (const int reason : reasons) expected.push_back(Asn1(reason));
    Require(Errors() == expected, location);
}

LibreSslOcspResponse* Decode(const Bytes& der) {
    const unsigned char* input = der.data();
    auto* response = d2i_OCSP_RESPONSE_nid_postfix(nullptr, &input, static_cast<std::int64_t>(der.size()));
    Require(response && input == der.data() + der.size());
    return response;
}

template<std::size_t TSize> bool Same(const Asn1String* string, int type, const unsigned char (&expected)[TSize]) {
    return string && string->type == type && string->length == static_cast<int>(TSize) && string->flags == 0 &&
        std::memcmp(string->data, expected, TSize) == 0;
}

template<std::size_t TSize> bool SameObject(const LibreSslAsn1Object* object, const unsigned char (&expected)[TSize]) {
    return object && object->length == static_cast<int>(TSize) && object->flags == 0x09 && object->nid == 0 &&
        std::memcmp(object->data, expected, TSize) == 0;
}

LibreSslOcspSingleResponse* Single(LibreSslOcspBasicResponse* basic, int index) {
    return static_cast<LibreSslOcspSingleResponse*>(OCSP_resp_get0_nid_postfix(basic, index));
}

struct Expected {
    const unsigned char* der;
    std::size_t size;
};

void TestGoodEc() {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Raw(GoodEc, sizeof(GoodEc)));
    const std::size_t responseAllocations = live.size();
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic != nullptr);
    RequireErrors({});
    const auto* data = basic->tbsResponseData;
    Require(data && !data->version && data->responderId && data->responderId->type == 1);
    Require(Same(data->responderId->value.byKey, 4, GoodEcKeyHash));
    Require(Same(data->producedAt, 24, GoodEcProducedAt));
    Require(OCSP_resp_count_nid_postfix(basic) == 1 && !Single(basic, 1));
    auto* single = Single(basic, 0);
    const auto* certId = static_cast<const CertId*>(single->certId);
    Require(SameObject(certId->hashAlgorithm->algorithm, Sha1Oid));
    Require(certId->hashAlgorithm->parameter && certId->hashAlgorithm->parameter->type == 5 && !certId->hashAlgorithm->parameter->value);
    Require(Same(certId->issuerNameHash, 4, GoodEcIssuerNameHash) && Same(certId->issuerKeyHash, 4, GoodEcIssuerKeyHash));
    Require(Same(certId->serialNumber, 2, GoodEcSerial));
    Require(single->certStatus->type == 0 && single->certStatus->value == reinterpret_cast<void*>(std::uintptr_t {1}));
    int reason = 77;
    Asn1String* revoked = nullptr;
    Asn1String* thisUpdate = nullptr;
    Asn1String* nextUpdate = nullptr;
    Require(OCSP_single_get0_status_nid_postfix(single, &reason, &revoked, &thisUpdate, &nextUpdate) == 0);
    Require(reason == 77 && !revoked && Same(thisUpdate, 24, GoodEcThisUpdate) && Same(nextUpdate, 24, GoodEcNextUpdate));
    Require(OCSP_check_validity_nid_postfix(thisUpdate, nextUpdate, std::int64_t {100} * 366 * 86400, -1) == 1);
    Require(!single->singleExtensions);
    const auto* extensions = data->responseExtensions;
    Require(sk_num_nid_postfix(extensions) == 1);
    const auto* nonce = static_cast<const Extension*>(sk_value_nid_postfix(extensions, 0));
    Require(SameObject(nonce->object, NonceOid) && nonce->critical == -1 && Same(nonce->value, 4, NonceValue));
    const auto* algorithm = static_cast<const Algorithm*>(basic->signatureAlgorithm);
    Require(SameObject(algorithm->algorithm, EcdsaSha256Oid) && !algorithm->parameter);
    Require(basic->signature->type == 3 && basic->signature->flags == 0x08 && basic->signature->length == static_cast<int>(sizeof(GoodEcSignature)));
    Require(std::memcmp(basic->signature->data, GoodEcSignature, sizeof(GoodEcSignature)) == 0);
    Require(!basic->certs);
    Require(OCSP_basic_verify_nid_postfix(basic, nullptr, nullptr, 0) == 0);
    Require(Errors() == std::vector<std::uint64_t>{Ocsp(118)});
    auto* second = OCSP_response_get1_basic_nid_postfix(response);
    Require(second && second != basic && second->tbsResponseData != basic->tbsResponseData);
    OCSP_BASICRESP_free_nid_postfix(second);
    Require(live.size() > responseAllocations);
    OCSP_BASICRESP_free_nid_postfix(basic);
    Require(live.size() == responseAllocations);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
    RequireErrors({});
}

void TestRevokedRsa() {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Raw(RevokedRsa, sizeof(RevokedRsa)));
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic != nullptr);
    RequireErrors({});
    Require(Same(basic->tbsResponseData->responderId->value.byKey, 4, RevokedRsaKeyHash));
    auto* single = Single(basic, 0);
    const auto* certId = static_cast<const CertId*>(single->certId);
    Require(Same(certId->serialNumber, 2, RevokedRsaSerial));
    Require(Same(certId->issuerNameHash, 4, RevokedRsaIssuerNameHash) && Same(certId->issuerKeyHash, 4, RevokedRsaIssuerKeyHash));
    const auto* info = static_cast<const LibreSslOcspRevokedInfo*>(single->certStatus->value);
    Require(single->certStatus->type == 1 && info && info->revocationReason->type == 10);
    int reason = 0;
    Asn1String* revoked = nullptr;
    Asn1String* thisUpdate = nullptr;
    Asn1String* nextUpdate = nullptr;
    Require(OCSP_single_get0_status_nid_postfix(single, &reason, &revoked, &thisUpdate, &nextUpdate) == 1);
    Require(reason == 1 && revoked == info->revocationTime && revoked->type == 24 && revoked->length == 15);
    Require(std::memcmp(revoked->data, "20261111093000Z", 15) == 0);
    Require(Same(thisUpdate, 24, RevokedRsaThisUpdate) && Same(nextUpdate, 24, RevokedRsaNextUpdate));
    Require(!basic->tbsResponseData->responseExtensions);
    const auto* algorithm = static_cast<const Algorithm*>(basic->signatureAlgorithm);
    Require(SameObject(algorithm->algorithm, RsaSha256Oid) && algorithm->parameter && algorithm->parameter->type == 5 && !algorithm->parameter->value);
    Require(basic->signature->length == static_cast<int>(sizeof(RevokedRsaSignature)));
    Require(std::memcmp(basic->signature->data, RevokedRsaSignature, sizeof(RevokedRsaSignature)) == 0);
    OCSP_BASICRESP_free_nid_postfix(basic);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
}

void TestUnknownEc() {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Raw(UnknownEc, sizeof(UnknownEc)));
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic != nullptr);
    auto* single = Single(basic, 0);
    Require(single->certStatus->type == 2 && single->certStatus->value == reinterpret_cast<void*>(std::uintptr_t {1}));
    Asn1String* thisUpdate = nullptr;
    Asn1String* nextUpdate = thisUpdate;
    Require(OCSP_single_get0_status_nid_postfix(single, nullptr, nullptr, &thisUpdate, &nextUpdate) == 2);
    Require(Same(thisUpdate, 24, UnknownEcThisUpdate) && !nextUpdate && !single->nextUpdate);
    Require(Same(static_cast<const CertId*>(single->certId)->serialNumber, 2, UnknownEcSerial));
    Require(Same(basic->tbsResponseData->producedAt, 24, UnknownEcProducedAt));
    Require(std::memcmp(basic->signature->data, UnknownEcSignature, sizeof(UnknownEcSignature)) == 0);
    RequireErrors({});
    OCSP_BASICRESP_free_nid_postfix(basic);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
}

const Bytes Hash20(20, 0x11);
const Bytes Time {0x18, 0x0f, '2', '0', '2', '6', '1', '1', '1', '4', '0', '9', '3', '0', '0', '0', 'Z'};

Bytes CertIdDer(unsigned char serial) {
    return Tlv(0x30, {Tlv(0x30, {{0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a}, {0x05, 0x00}}), Tlv(0x04, {Hash20}), Tlv(0x04, {Hash20}), {0x02, 0x01, serial}});
}

Bytes Basic(const Bytes& responderId, const Bytes& singles, const Bytes& tail = {}) {
    return Tlv(0x30, {Tlv(0x30, {responderId, Time, Tlv(0x30, {singles})}), Tlv(0x30, {{0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02}}), {0x03, 0x02, 0x00, 0xaa}, tail});
}

const Bytes KeyId = Tlv(0xa2, {Tlv(0x04, {Hash20})});
const Bytes GoodSingle = Tlv(0x30, {CertIdDer(1), {0x80, 0x00}, Time});
const Bytes EcdsaSha256 = Join({{0x06, 0x08}, Raw(EcdsaSha256Oid, sizeof(EcdsaSha256Oid))});

void TestSynthetic() {
    ERR_clear_error_nid_postfix();
    const Bytes parameter = Join({{0x30, 0x80, 0x30, 0x80, 0x02, 0x01, 0x05}, Eoc, Eoc});
    const Bytes singleExtension = Tlv(0xa1, {Tlv(0x30, {Tlv(0x30, {{0x06, 0x03, 0x55, 0x1d, 0x13}, {0x01, 0x01, 0xff}, Tlv(0x04, {{0x30, 0x00}})})})});
    const Bytes data = Join({{0x30, 0x80}, Tlv(0xa0, {{0x02, 0x01, 0x00}}), {0xa2, 0x80, 0x24, 0x80}, Tlv(0x04, {Bytes(10, 0x11)}), Tlv(0x04, {Bytes(10, 0x11)}), Eoc, Eoc,
        Time, {0x30, 0x80}, GoodSingle, Tlv(0x30, {CertIdDer(2), {0xa1, 0x80, 0x38, 0x80, 0x04, 0x0f, '2', '0', '2', '6', '1', '1', '1', '1', '0', '9', '3', '0', '0', '0', 'Z'}, Eoc, Eoc,
        Time, Tlv(0xa0, {Time}), singleExtension}), Eoc, Eoc});
    const Bytes basic = Tlv(0x30, {data, Tlv(0x30, {{0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0a}, parameter}), {0x03, 0x03, 0x03, 0xab, 0xff},
        Tlv(0xa0, {{0x30, 0x00}})});
    auto* response = Decode(Response(basic));
    auto* decoded = OCSP_response_get1_basic_nid_postfix(response);
    Require(decoded != nullptr);
    RequireErrors({});
    const auto* responseData = decoded->tbsResponseData;
    const unsigned char zero[] {0x00};
    Require(Same(responseData->version, 2, zero));
    Require(responseData->responderId->type == 1 && responseData->responderId->value.byKey->length == 20);
    Require(std::memcmp(responseData->responderId->value.byKey->data, Hash20.data(), 20) == 0 && responseData->responderId->value.byKey->data[20] == 0);
    Require(OCSP_resp_count_nid_postfix(decoded) == 2);
    auto* second = Single(decoded, 1);
    Require(second->certStatus->type == 1);
    const auto* info = static_cast<const LibreSslOcspRevokedInfo*>(second->certStatus->value);
    Require(info->revocationTime->type == 24 && info->revocationTime->length == 15 && !info->revocationReason);
    Require(second->nextUpdate && second->nextUpdate->type == 24);
    Require(sk_num_nid_postfix(static_cast<LibreSslStack*>(second->singleExtensions)) == 1);
    const auto* constraints = static_cast<const Extension*>(sk_value_nid_postfix(static_cast<LibreSslStack*>(second->singleExtensions), 0));
    Require(constraints->critical == 0xff && constraints->value->length == 2);
    const auto* algorithm = static_cast<const Algorithm*>(decoded->signatureAlgorithm);
    Require(algorithm->parameter->type == 16 && algorithm->parameter->value);
    const auto* encoded = static_cast<const Asn1String*>(algorithm->parameter->value);
    Require(encoded->type == 16 && encoded->length == static_cast<int>(parameter.size()) && std::memcmp(encoded->data, parameter.data(), parameter.size()) == 0);
    Require(decoded->signature->flags == (0x08 | 3) && decoded->signature->length == 2);
    Require(decoded->signature->data[0] == 0xab && decoded->signature->data[1] == 0xf8);
    Require(decoded->certs && sk_num_nid_postfix(decoded->certs) == 0);
    OCSP_BASICRESP_free_nid_postfix(decoded);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());

    response = Decode(Response(Join({Basic(KeyId, GoodSingle), {0x00, 0x05}})));
    decoded = OCSP_response_get1_basic_nid_postfix(response);
    Require(decoded && decoded->tbsResponseData->responderId->type == 1 && !decoded->certs);
    RequireErrors({});
    OCSP_BASICRESP_free_nid_postfix(decoded);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());

    const Bytes tagged {0xa0, 0x03, 0x02, 0x01, 0x05};
    response = Decode(Response(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {EcdsaSha256, tagged}), {0x03, 0x01, 0x00}})));
    decoded = OCSP_response_get1_basic_nid_postfix(response);
    Require(decoded != nullptr);
    RequireErrors({});
    const auto* other = static_cast<const Algorithm*>(decoded->signatureAlgorithm)->parameter;
    const auto* otherValue = static_cast<const Asn1String*>(other->value);
    Require(other->type == -3 && otherValue->type == -3 && otherValue->length == static_cast<int>(tagged.size()));
    Require(std::memcmp(otherValue->data, tagged.data(), tagged.size()) == 0);
    Require(decoded->signature->length == 0 && !decoded->signature->data);
    OCSP_BASICRESP_free_nid_postfix(decoded);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());

    const unsigned char otherType[] {0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x30, 0x01, 0x03};
    response = Decode(Response(Basic(KeyId, GoodSingle), Join({{0x06, 0x09}, Raw(otherType, sizeof(otherType))})));
    Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr);
    Require(Errors() == std::vector<std::uint64_t>{Ocsp(104)});
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
}

void RequireFailure(const Bytes& basic, const std::vector<int>& reasons, std::source_location location = std::source_location::current()) {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Response(basic));
    const std::size_t before = live.size();
    Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr, location);
    Require(live.size() == before, location);
    RequireErrors(reasons, location);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty(), location);
}

void TestMalformed() {
    const Bytes good = BasicOf(GoodEc, sizeof(GoodEc));
    RequireFailure({}, {123, 102, 58, 110});
    RequireFailure({0x05, 0x00}, {168, 58, 110});
    RequireFailure(Bytes(good.begin(), good.end() - 1), {155, 102, 58, 110});
    RequireFailure(Basic(Tlv(0xa3, {Tlv(0x04, {Hash20})}), GoodSingle), {143, 58, 58, 110});
    RequireFailure(Basic(Tlv(0xa2, {{0x05, 0x00}}), GoodSingle), {168, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(Basic(KeyId, Tlv(0x30, {CertIdDer(1), {0x83, 0x00}, Time})), {143, 58, 58, 58, 110});
    RequireFailure(Basic(KeyId, Tlv(0x30, {CertIdDer(1), {0x80, 0x01, 0x00}, Time})), {144, 58, 58, 58, 58, 58, 110});
    RequireFailure(Basic(KeyId, Tlv(0x30, {CertIdDer(1), {0x80, 0x00}})), {121, 58, 58, 110});
    RequireFailure(Basic(KeyId, Tlv(0x30, {CertIdDer(1), {0x80, 0x00}, Time, {0x05, 0x00}})), {168, 58, 58, 58, 110});
    RequireFailure(Basic(KeyId, Join({GoodSingle, Eoc})), {159, 58, 110});
    RequireFailure(Basic(KeyId, Tlv(0x30, {Tlv(0x30, {Tlv(0x30, {{0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a}, {0x05, 0x01, 0x00}}), Tlv(0x04, {Hash20}), Tlv(0x04, {Hash20}), {0x02, 0x01, 0x01}}), {0x80, 0x00}, Time})),
        {144, 58, 58, 58, 58, 58, 110});
    const Bytes badBoolean = Tlv(0xa1, {Tlv(0x30, {Tlv(0x30, {{0x06, 0x03, 0x55, 0x1d, 0x13}, {0x01, 0x02, 0xff, 0xff}, Tlv(0x04, {})})})});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle}), badBoolean}), Tlv(0x30, {{0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02}}), {0x03, 0x02, 0x00, 0xaa}}),
        {106, 58, 58, 58, 58, 110});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {{0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02}}), {0x03, 0x00}}), {152, 58, 110});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {{0x06, 0x00}}), {0x03, 0x02, 0x00, 0xaa}}), {216, 58, 58, 110});
    RequireFailure(Basic(KeyId, GoodSingle, {0xa0, 0x04, 0x30, 0x00, 0x05, 0x00}), {119, 110});
    RequireFailure(Basic(KeyId, GoodSingle, {0xa0, 0x02, 0x30, 0x00, 0x05, 0x00}), {148, 110});
    RequireFailure(Basic(KeyId, GoodSingle, {0x80, 0x00}), {120, 110});
    RequireFailure(Basic(KeyId, GoodSingle, {0xa0, 0x80, 0x30, 0x00}), {137, 110});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {{0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02}, {0x1e, 0x01, 0x00}}), {0x03, 0x02, 0x00, 0xaa}}),
        {214, 58, 58, 110});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {{0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02}, {0x31, 0x80, 0x05, 0x00}}), {0x03, 0x02, 0x00, 0xaa}}),
        {137, 58, 58, 110});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {{0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02}, {0x10, 0x00}}), {0x03, 0x02, 0x00, 0xaa}}),
        {156, 58, 58, 110});
    RequireFailure(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Join({{0x30, 0x80}, GoodSingle})}), Tlv(0x30, {EcdsaSha256}), {0x03, 0x02, 0x00, 0xaa}}), {137, 58, 110});
    Bytes primitive = Basic(KeyId, GoodSingle);
    primitive[0] = 0x10;
    RequireFailure(primitive, {149, 110});
    RequireFailure(Basic(KeyId, Tlv(0x30, {CertIdDer(1), {0x80, 0x00}, Time, Eoc})), {159, 58, 58, 110});
    RequireFailure(Basic(KeyId, Join({{0x30, 0x80}, CertIdDer(1), {0x80, 0x00}, Time})), {137, 58, 58, 110});
}

void RequireAllocationFailure(const Bytes& parameter, int fromEnd, const std::vector<int>& reasons, std::source_location location = std::source_location::current()) {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Response(Tlv(0x30, {Tlv(0x30, {KeyId, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {EcdsaSha256, parameter}), {0x03, 0x01, 0x00}})));
    const std::size_t before = live.size();
    allocations = 0;
    auto* decoded = OCSP_response_get1_basic_nid_postfix(response);
    const int total = allocations;
    Require(decoded != nullptr, location);
    OCSP_BASICRESP_free_nid_postfix(decoded);
    allocations = 0;
    failAt = total - fromEnd;
    Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr, location);
    failAt = -1;
    Require(live.size() == before, location);
    RequireErrors(reasons, location);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty(), location);
}

void TestAllocationFailures() {
    for (const auto& der : {Raw(GoodEc, sizeof(GoodEc)), Raw(RevokedRsa, sizeof(RevokedRsa)), Response(Basic(KeyId, Join({GoodSingle, GoodSingle, GoodSingle, GoodSingle})))}) {
        auto* response = Decode(der);
        const std::size_t before = live.size();
        allocations = 0;
        auto* basic = OCSP_response_get1_basic_nid_postfix(response);
        const int total = allocations;
        Require(basic && total > 20);
        OCSP_BASICRESP_free_nid_postfix(basic);
        for (int index = 0; index < total; ++index) {
            ERR_clear_error_nid_postfix();
            allocations = 0;
            failAt = index;
            Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr);
            failAt = -1;
            Require(live.size() == before);
            const auto errors = Errors();
            Require(errors.size() >= 2 && errors.front() == Asn1(65) && errors.back() == Asn1(110));
        }
        OCSP_RESPONSE_free_nid_postfix(response);
        Require(live.empty());
    }

    const Bytes basic = Basic(KeyId, GoodSingle);
    auto* response = Decode(Response(basic));
    const struct {
        int index;
        std::vector<int> reasons;
    } cases[] {{0, {65, 58, 110}}, {1, {65, 65, 58, 110}}, {2, {65, 65, 65, 58, 110}}, {3, {65, 65, 65, 65, 58, 110}}};
    for (const auto& item : cases) {
        ERR_clear_error_nid_postfix();
        allocations = 0;
        failAt = item.index;
        Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr);
        failAt = -1;
        RequireErrors(item.reasons);
    }
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());

    const Bytes constructed {0x24, 0x80, 0x04, 0x01, 0xaa, 0x00, 0x00};
    RequireAllocationFailure(constructed, 1, {65, 65, 58, 58, 110});
    RequireAllocationFailure(constructed, 2, {65, 58, 58, 110});
    RequireAllocationFailure(constructed, 3, {65, 58, 58, 110});
    const Bytes bits {0x03, 0x02, 0x00, 0xaa};
    RequireAllocationFailure(bits, 1, {65, 58, 58, 110});
    RequireAllocationFailure(bits, 2, {65, 65, 58, 58, 110});
}

Bytes Attribute(unsigned char type, const Bytes& value) {
    return Tlv(0x30, {{0x06, 0x03, 0x55, 0x04, type}, value});
}

Bytes Text(const char* value) {
    return Bytes(value, value + std::strlen(value));
}

Bytes NamedBasic(const Bytes& name) {
    return Basic(Tlv(0xa1, {name}), GoodSingle);
}

const Bytes PlainName = Tlv(0x30, {Tlv(0x31, {Attribute(6, Tlv(0x13, {Text("US")}))}), Tlv(0x31, {Attribute(3, Tlv(0x0c, {Text("Responder")}))})});

void RequireName(const Bytes& der, const std::vector<int>& sets, const Bytes& canonical, std::source_location location = std::source_location::current()) {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Response(NamedBasic(der)));
    const std::size_t before = live.size();
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic != nullptr, location);
    RequireErrors({}, location);
    const auto* responderId = basic->tbsResponseData->responderId;
    Require(responderId->type == 0, location);
    const auto* name = static_cast<const LibreSslX509Name*>(responderId->value.byName);
    Require(name && name->modified == 0, location);
    Require(sk_num_nid_postfix(name->entries) == static_cast<int>(sets.size()), location);
    for (std::size_t index = 0; index < sets.size(); ++index) {
        const auto* entry = static_cast<const LibreSslX509NameEntry*>(sk_value_nid_postfix(name->entries, static_cast<int>(index)));
        Require(entry->object && entry->value && entry->set == sets[index] && entry->size == 0, location);
    }
    const auto* bytes = static_cast<const Buffer*>(name->bytes);
    const std::size_t capacity = (der.size() + 3) / 3 * 4;
    Require(bytes && bytes->length == der.size() && bytes->capacity == capacity && live.at(bytes->data) == capacity, location);
    Require(std::memcmp(bytes->data, der.data(), der.size()) == 0, location);
    for (std::size_t index = der.size(); index < capacity; ++index) Require(bytes->data[index] == 0, location);
    Require(name->canonEnclen == static_cast<int>(canonical.size()) && (name->canonEnc != nullptr) == !canonical.empty(), location);
    if (!canonical.empty()) Require(std::memcmp(name->canonEnc, canonical.data(), canonical.size()) == 0, location);
    OCSP_BASICRESP_free_nid_postfix(basic);
    Require(live.size() == before, location);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty(), location);
}

void RequireCanonicalValue(const Bytes& value, const Bytes& canonical, std::source_location location = std::source_location::current()) {
    RequireName(Tlv(0x30, {Tlv(0x31, {Attribute(3, value)})}), {0}, Tlv(0x31, {Attribute(3, canonical)}), location);
}

void RequireThrowReleases(LibreSslOcspResponse* response, std::source_location location = std::source_location::current()) {
    const std::size_t before = live.size();
    bool thrown = false;
    try { OCSP_response_get1_basic_nid_postfix(response); } catch (const std::runtime_error&) { thrown = true; }
    throwAt = -1;
    Require(thrown && live.size() == before, location);
}

void RequireInterruptedAllocationsRelease(const Bytes& basic, std::source_location location = std::source_location::current()) {
    ERR_clear_error_nid_postfix();
    auto* response = Decode(Response(basic));
    const std::size_t before = live.size();
    allocations = 0;
    auto* decoded = OCSP_response_get1_basic_nid_postfix(response);
    const int total = allocations;
    Require(decoded && total > 20, location);
    OCSP_BASICRESP_free_nid_postfix(decoded);
    for (int index = 0; index < total; ++index) {
        ERR_clear_error_nid_postfix();
        allocations = 0;
        failAt = index;
        Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr, location);
        failAt = -1;
        Require(live.size() == before, location);
        allocations = 0;
        throwAt = index;
        RequireThrowReleases(response, location);
    }
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty(), location);
}

void TestInterruptedAllocations() {
    const Bytes values[] {
        {0x01, 0x01, 0xff}, {0x02, 0x01, 0x01}, {0x02, 0x01, 0x80}, {0x22, 0x03, 0x04, 0x01, 0x01}, {0x03, 0x01, 0x00}, {0x03, 0x02, 0x00, 0xaa},
        {0x04, 0x01, 0xaa}, {0x24, 0x80, 0x04, 0x01, 0xaa, 0x00, 0x00}, {0x05, 0x00}, {0x06, 0x01, 0x2a}, {0x0a, 0x01, 0x01},
        {0x0c, 0x01, 'A'}, {0x2c, 0x03, 0x0c, 0x01, 'A'}, {0x13, 0x01, 'A'}, {0x33, 0x03, 0x13, 0x01, 'A'}, {0x1e, 0x02, 0x00, 'A'},
        {0x1c, 0x04, 0x00, 0x00, 0x00, 'A'}, {0x30, 0x00}, {0x30, 0x80, 0x00, 0x00}, {0x31, 0x00}, {0x80, 0x01, 0xaa},
    };
    for (const auto& responder : {KeyId, Tlv(0xa1, {PlainName})})
        for (const auto& value : values)
            RequireInterruptedAllocationsRelease(Tlv(0x30, {Tlv(0x30, {responder, Time, Tlv(0x30, {GoodSingle})}), Tlv(0x30, {EcdsaSha256, value}), {0x03, 0x02, 0x00, 0xaa}}));
    for (const auto& value : {Bytes {0x03, 0x02, 0x00, 0xaa}, Bytes {0x0a, 0x01, 0xfe}, Bytes {0x2c, 0x03, 0x0c, 0x01, 'A'},
             Bytes {0x33, 0x03, 0x13, 0x01, 'A'}, Bytes {0x1e, 0x02, 0x00, 'A'}, Bytes {0x1c, 0x04, 0x00, 0x00, 0x00, 'A'}, Bytes {0x30, 0x00}})
        RequireInterruptedAllocationsRelease(NamedBasic(Tlv(0x30, {Tlv(0x31, {Attribute(3, value)})})));
    for (const auto& der : {Raw(GoodEc, sizeof(GoodEc)), Raw(RevokedRsa, sizeof(RevokedRsa)), Raw(UnknownEc, sizeof(UnknownEc))})
        RequireInterruptedAllocationsRelease(BasicOf(der.data(), der.size()));
    RequireInterruptedAllocationsRelease(Basic(KeyId, Join({GoodSingle, GoodSingle, GoodSingle, GoodSingle, GoodSingle})));
}

void TestUnimplementedContents() {
    const Bytes certificates = Tlv(0xa0, {Tlv(0x30, {{0x30, 0x00}})});
    const Bytes bits {0x03, 0x02, 0x20, 0xaa};
    const Bytes nameWithBits = Tlv(0x30, {Tlv(0x31, {Attribute(6, Tlv(0x13, {Text("US")})), Attribute(3, bits)})});
    for (const auto& basic : {Basic(Tlv(0xa1, {PlainName}), GoodSingle, certificates), Basic(KeyId, GoodSingle, certificates), NamedBasic(nameWithBits)}) {
        ERR_clear_error_nid_postfix();
        auto* response = Decode(Response(basic));
        RequireThrowReleases(response);
        OCSP_RESPONSE_free_nid_postfix(response);
        Require(live.empty());
    }
}

void TestResponderName() {
    RequireName(PlainName, {0, 1}, Join({Tlv(0x31, {Attribute(6, Tlv(0x0c, {Text("us")}))}), Tlv(0x31, {Attribute(3, Tlv(0x0c, {Text("responder")}))})}));
    RequireName({0x30, 0x00}, {}, {});
    RequireName({0x30, 0x02, 0x31, 0x00}, {}, {});

    const Bytes longer = Tlv(0x0c, {Text("AB")});
    const Bytes shorter = Tlv(0x0c, {Text("z")});
    RequireName(Tlv(0x30, {Tlv(0x31, {Attribute(10, longer), Attribute(3, longer), Attribute(3, shorter)}), {0x31, 0x00}, Tlv(0x31, {Attribute(6, shorter)})}), {0, 0, 0, 2},
        Join({Tlv(0x31, {Attribute(3, shorter), Attribute(3, Tlv(0x0c, {Text("ab")})), Attribute(10, Tlv(0x0c, {Text("ab")}))}), Tlv(0x31, {Attribute(6, shorter)})}));
    RequireName(Join({{0x30, 0x80, 0x31, 0x80}, Attribute(3, {0x33, 0x80, 0x13, 0x01, 'A', 0x13, 0x01, 'B', 0x00, 0x00}), Eoc, Eoc}), {0},
        Tlv(0x31, {Attribute(3, Tlv(0x0c, {Text("ab")}))}));

    RequireCanonicalValue(Tlv(0x13, {Text(" \t A  \r\n\v\fB c  ")}), Tlv(0x0c, {Text("a b c")}));
    RequireCanonicalValue(Tlv(0x0c, {Text("   ")}), {0x0c, 0x00});
    RequireCanonicalValue({0x0c, 0x00}, {0x0c, 0x00});
    RequireCanonicalValue(Tlv(0x0c, {{0xc3, 0x84, ' ', ' ', 0xc3, 0x84}}), Tlv(0x0c, {{0xc3, 0x84, ' ', 0xc3, 0x84}}));
    RequireCanonicalValue(Tlv(0x14, {{0xc4, 'X'}}), Tlv(0x0c, {{0xc3, 0x84, 'x'}}));
    RequireCanonicalValue(Tlv(0x16, {Text("A@B")}), Tlv(0x0c, {Text("a@b")}));
    RequireCanonicalValue(Tlv(0x1e, {{0x00, 'Q', 0x20, 0xac}}), Tlv(0x0c, {{'q', 0xe2, 0x82, 0xac}}));
    RequireCanonicalValue(Tlv(0x1c, {{0x00, 0x01, 0xf6, 0x00, 0x00, 0x00, 0x00, 'Q'}}), Tlv(0x0c, {{0xf0, 0x9f, 0x98, 0x80, 'q'}}));
    RequireCanonicalValue(Tlv(0x13, {Bytes(300, 'A')}), Tlv(0x0c, {Bytes(300, 'a')}));
    RequireCanonicalValue(Tlv(0x12, {Text(" 1  2 ")}), Tlv(0x12, {Text(" 1  2 ")}));
    RequireCanonicalValue({0x03, 0x03, 0x03, 0xab, 0xff}, {0x03, 0x03, 0x03, 0xab, 0xf8});
    RequireCanonicalValue({0x03, 0x01, 0x00}, {0x03, 0x01, 0x00});
    RequireCanonicalValue({0x0a, 0x01, 0x05}, {0x0a, 0x01, 0x05});
    RequireCanonicalValue({0x0a, 0x02, 0x00, 0x80}, {0x0a, 0x02, 0x00, 0x80});
    RequireCanonicalValue({0x0a, 0x01, 0xfe}, {0x1f, 0x82, 0x0a, 0x01, 0x02});
    RequireCanonicalValue({0x30, 0x80, 0x0c, 0x01, 'A', 0x00, 0x00}, {0x30, 0x80, 0x0c, 0x01, 'A', 0x00, 0x00});

    ERR_clear_error_nid_postfix();
    auto* response = Decode(Response(NamedBasic(PlainName)));
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic != nullptr);
    char text[64] {};
    Require(X509_NAME_oneline_nid_postfix(static_cast<LibreSslX509Name*>(basic->tbsResponseData->responderId->value.byName), text, sizeof(text)) == text);
    Require(std::strcmp(text, "/C=US/CN=Responder") == 0);
    Require(OCSP_basic_verify_nid_postfix(basic, nullptr, nullptr, 0) == 0);
    Require(Errors() == std::vector<std::uint64_t>{Ocsp(118)});
    OCSP_BASICRESP_free_nid_postfix(basic);
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
}

void TestMalformedResponderName() {
    RequireFailure(NamedBasic({0x05, 0x00}), {168, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(NamedBasic({}), {123, 102, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(NamedBasic(Join({PlainName, {0x05, 0x00}})), {119, 58, 58, 58, 110});
    RequireFailure(Basic(Tlv(0x81, {PlainName}), GoodSingle), {120, 58, 58, 58, 110});
    RequireFailure(NamedBasic({0x30, 0x02, 0x30, 0x00}), {168, 58, 58, 58, 58, 58, 58, 58, 110});
    const auto withValue = [](const Bytes& value) { return NamedBasic(Tlv(0x30, {Tlv(0x31, {Attribute(3, value)})})); };
    RequireFailure(withValue({0x01, 0x01, 0xff}), {140, 58, 58, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(withValue({}), {121, 58, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(withValue({0x0c, 0x01, 0xff}), {134, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(withValue({0x1e, 0x02, 0xd8, 0x00}), {124, 58, 58, 58, 58, 58, 58, 110});
    RequireFailure(withValue({0x1c, 0x04, 0x00, 0x11, 0x00, 0x00}), {124, 58, 58, 58, 58, 58, 58, 110});

    for (std::size_t size = 0; size < PlainName.size(); ++size) {
        ERR_clear_error_nid_postfix();
        auto* response = Decode(Response(NamedBasic(Bytes(PlainName.begin(), PlainName.begin() + static_cast<std::ptrdiff_t>(size)))));
        const std::size_t before = live.size();
        Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr && live.size() == before);
        const auto errors = Errors();
        Require(errors.size() == 9 && errors[1] == Asn1(102) && errors.back() == Asn1(110));
        OCSP_RESPONSE_free_nid_postfix(response);
        Require(live.empty());
    }
}

void RequireResponderNameAllocationFailures(const Bytes& name, int unreported) {
    auto* response = Decode(Response(NamedBasic(name)));
    const std::size_t before = live.size();
    allocations = 0;
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    const int total = allocations;
    Require(basic && total > 20);
    OCSP_BASICRESP_free_nid_postfix(basic);
    const std::vector<std::uint64_t> outer {Asn1(58), Asn1(58), Asn1(58), Asn1(58), Asn1(58), Asn1(58), Asn1(110)};
    std::vector<std::uint64_t> bufferNew {Buf(65), Asn1(65)};
    bufferNew.insert(bufferNew.end(), outer.begin(), outer.end());
    std::vector<std::uint64_t> bufferGrow {Buf(65)};
    bufferGrow.insert(bufferGrow.end(), outer.begin(), outer.end());
    int bufferNews = 0;
    int bufferGrows = 0;
    int withoutReason = 0;
    for (int index = 0; index < total; ++index) {
        ERR_clear_error_nid_postfix();
        allocations = 0;
        failAt = index;
        Require(OCSP_response_get1_basic_nid_postfix(response) == nullptr);
        failAt = -1;
        Require(live.size() == before);
        const auto errors = Errors();
        if (errors == bufferNew) ++bufferNews;
        else if (errors == bufferGrow) ++bufferGrows;
        else if (errors == outer) ++withoutReason;
        else Require(errors.size() >= 2 && errors.front() == Asn1(65) && errors.back() == Asn1(110));
    }
    Require(bufferNews == 1 && bufferGrows == 1 && withoutReason == unreported);
    for (int index = 0; index < total; ++index) {
        allocations = 0;
        throwAt = index;
        RequireThrowReleases(response);
    }
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
}

void TestResponderNameAllocationFailures() {
    RequireResponderNameAllocationFailures(PlainName, 1);
    const Bytes attribute = Attribute(3, Tlv(0x0c, {Text("A")}));
    RequireResponderNameAllocationFailures(Tlv(0x30, {Tlv(0x31, {attribute, attribute, attribute, attribute, attribute})}), 2);
}

template<typename TAction> void RequireRejected(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool rejected = false;
    try { action(); } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        rejected = message.starts_with("OCSP_response_get1_basic_nid_postfix") && message.find("faults on") != std::string::npos && errno == 71;
    }
    Require(rejected, location);
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
        DWORD previous{};
        Require(VirtualProtect(data + bytes, bytes, PAGE_NOACCESS, &previous) != 0);
#else
        bytes = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        data = static_cast<unsigned char*>(mapped);
        Require(mprotect(data + bytes, bytes, PROT_NONE) == 0);
#endif
    }
    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes * 2);
#endif
    }
    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;
    unsigned char* Tail(const unsigned char* value, std::size_t size) {
        std::memcpy(data + bytes - size, value, size);
        return data + bytes - size;
    }
private:
    unsigned char* data = nullptr;
    std::size_t bytes = 0;
};

void TestUnreadablePointers() {
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(static_cast<LibreSslOcspResponse*>(unmapped)); });
    RequireRejected([] { OCSP_response_get1_basic_nid_postfix(nullptr); });
    auto* response = Decode(Raw(GoodEc, sizeof(GoodEc)));
    auto* bytes = static_cast<LibreSslOcspResponseBytes*>(response->responseBytes);
    void* const savedBytes = response->responseBytes;
    LibreSslAsn1Object* const savedType = bytes->responseType;
    Asn1String* const savedOctets = bytes->response;
    const std::size_t before = live.size();

    response->responseBytes = unmapped;
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    response->responseBytes = savedBytes;
    bytes->responseType = static_cast<LibreSslAsn1Object*>(unmapped);
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    bytes->responseType = savedType;
    bytes->response = static_cast<Asn1String*>(unmapped);
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    bytes->response = savedOctets;
    bytes->response = nullptr;
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    bytes->response = savedOctets;
    unsigned char* const savedOctetData = savedOctets->data;
    savedOctets->data = nullptr;
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    savedOctets->data = savedOctetData;
    Require(live.size() == before);

    GuardedPage typePage;
    const unsigned char* const savedTypeData = savedType->data;
    const int savedTypeLength = savedType->length;
    savedType->data = typePage.Tail(savedTypeData, static_cast<std::size_t>(savedTypeLength));
    savedType->length = INT_MAX;
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    savedType->data = savedTypeData;
    savedType->length = savedTypeLength;

    GuardedPage octetPage;
    unsigned char* const savedData = savedOctets->data;
    const int savedLength = savedOctets->length;
    savedOctets->data = octetPage.Tail(savedData, static_cast<std::size_t>(savedLength));
    savedOctets->length = INT_MAX;
    RequireRejected([&] { OCSP_response_get1_basic_nid_postfix(response); });
    savedOctets->length = savedLength;
    Require(live.size() == before);
    ERR_clear_error_nid_postfix();
    auto* basic = OCSP_response_get1_basic_nid_postfix(response);
    Require(basic != nullptr && OCSP_resp_count_nid_postfix(basic) == 1);
    RequireErrors({});
    OCSP_BASICRESP_free_nid_postfix(basic);
    savedOctets->data = savedData;
    OCSP_RESPONSE_free_nid_postfix(response);
    Require(live.empty());
}

}

int main() {
    InitializeHeap();
    TestGoodEc();
    TestRevokedRsa();
    TestUnknownEc();
    TestSynthetic();
    TestMalformed();
    TestAllocationFailures();
    TestResponderName();
    TestMalformedResponderName();
    TestResponderNameAllocationFailures();
    TestInterruptedAllocations();
    TestUnimplementedContents();
    TestUnreadablePointers();
    OCSP_BASICRESP_free_nid_postfix(nullptr);
    std::puts("libSceLibreSsl OCSP basic response decode tests passed");
}
