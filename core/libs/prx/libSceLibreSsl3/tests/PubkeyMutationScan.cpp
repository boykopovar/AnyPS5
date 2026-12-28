#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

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

const std::array<unsigned char, 91> Spki_ec_golden_spki = {
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
    0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
    0x42, 0x00, 0x04, 0x1e, 0x14, 0x73, 0x29, 0xb5, 0xc1, 0x46, 0x77, 0x9b,
    0x7d, 0x72, 0xa0, 0xe4, 0x1c, 0xae, 0x6c, 0x5d, 0x2a, 0x4d, 0x80, 0xe4,
    0x6d, 0x50, 0x58, 0x64, 0xdb, 0xd6, 0x7d, 0x2a, 0x9e, 0xfb, 0x7f, 0xcb,
    0x98, 0x30, 0x19, 0x49, 0xdb, 0xc6, 0xbf, 0xc5, 0x7b, 0x04, 0x99, 0x6f,
    0x21, 0x3a, 0xe4, 0xc2, 0x81, 0x2e, 0xa2, 0x1e, 0x23, 0xf5, 0x1b, 0x7f,
    0x94, 0xb3, 0x0a, 0x12, 0xe5, 0x4c, 0xde,
};

const std::array<unsigned char, 162> Spki_golden_spki = {
    0x30, 0x81, 0x9f, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7,
    0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x81, 0x8d, 0x00, 0x30, 0x81,
    0x89, 0x02, 0x81, 0x81, 0x00, 0xe9, 0xcc, 0xa3, 0xa9, 0xee, 0x70, 0x62,
    0x60, 0x02, 0xa0, 0xbe, 0xeb, 0x16, 0x93, 0x39, 0x8f, 0xbc, 0x8c, 0x1f,
    0x4d, 0xb6, 0x5e, 0x1b, 0x84, 0x98, 0xde, 0x7c, 0x3c, 0x71, 0x9e, 0x80,
    0x81, 0x39, 0xb3, 0x6a, 0x66, 0xe0, 0x5f, 0xf8, 0xe5, 0x48, 0x38, 0x53,
    0xbf, 0x5c, 0x83, 0x7b, 0x7d, 0x29, 0x9c, 0x2c, 0xb3, 0x07, 0xd1, 0x8b,
    0x56, 0x8d, 0xf3, 0x63, 0x37, 0x99, 0x66, 0x2e, 0x05, 0x2a, 0x15, 0x66,
    0x5c, 0xe7, 0xde, 0x8b, 0x70, 0xbd, 0x09, 0xc3, 0x9d, 0x09, 0x92, 0x49,
    0xa7, 0xbb, 0x41, 0x85, 0x97, 0xb3, 0x51, 0x11, 0xe1, 0x19, 0x77, 0xaf,
    0xcf, 0xa3, 0x6c, 0x82, 0x51, 0x9d, 0x9f, 0x96, 0xa2, 0x95, 0xee, 0xe8,
    0x1e, 0x15, 0xb9, 0x5f, 0xf9, 0x05, 0xb2, 0x83, 0x1f, 0x61, 0x1f, 0xf6,
    0x14, 0xdb, 0xe5, 0xd3, 0xd5, 0x74, 0x36, 0x53, 0xd5, 0x35, 0x53, 0xc3,
    0x6f, 0x02, 0x03, 0x01, 0x00, 0x01,
};

struct ScanResult {
    int decoded;
    int threw;
    int leaked;
};

ScanResult Probe(const unsigned char* data, std::size_t size) {
    ScanResult result{0, 0, 0};
    const long before = allocations;
    const unsigned char* cursor = data;
    LibreSsl3EvpPkey* key = nullptr;
    try {
        key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(size));
    } catch (const std::exception&) {
        result.threw = 1;
    }
    if (key) {
        result.decoded = 1;
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }
    if (allocations != before) result.leaked = 1;
    return result;
}

template<std::size_t N>
ScanResult Scan(const std::array<unsigned char, N>& spki, const char* name) {
    ScanResult total{};
    for (std::size_t length = 0; length < N; ++length) {
        const ScanResult one = Probe(spki.data(), length);
        total.decoded += one.decoded; total.threw += one.threw; total.leaked += one.leaked;
    }
    for (std::size_t index = 0; index < N; ++index) {
        for (int bit = 0; bit < 8; ++bit) {
            auto copy = spki;
            copy[index] ^= static_cast<unsigned char>(1u << bit);
            const ScanResult one = Probe(copy.data(), N);
            total.decoded += one.decoded; total.threw += one.threw; total.leaked += one.leaked;
        }
    }
    if (total.leaked || total.threw)
        std::fprintf(stderr, "%s: decoded=%d threw=%d leaked=%d\n", name, total.decoded, total.threw, total.leaked);
    return total;
}

}

int main() {
    RegisterHeap();
    int decoded = 0;
    int threw = 0;
    int leaked = 0;
    { const ScanResult r = Scan(Spki_ec_golden_spki, "ec_golden_spki"); decoded += r.decoded; threw += r.threw; leaked += r.leaked; }
    { const ScanResult r = Scan(Spki_golden_spki, "golden_spki"); decoded += r.decoded; threw += r.threw; leaked += r.leaked; }
    std::fprintf(stderr, "pubkey scan: decoded=%d threw=%d leaked=%d\n", decoded, threw, leaked);
    return leaked == 0 ? 0 : 1;
}
