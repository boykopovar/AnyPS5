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

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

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

const std::array<unsigned char, 91> EcSpki = {
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
    0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
    0x42, 0x00, 0x04, 0x1e, 0x14, 0x73, 0x29, 0xb5, 0xc1, 0x46, 0x77, 0x9b,
    0x7d, 0x72, 0xa0, 0xe4, 0x1c, 0xae, 0x6c, 0x5d, 0x2a, 0x4d, 0x80, 0xe4,
    0x6d, 0x50, 0x58, 0x64, 0xdb, 0xd6, 0x7d, 0x2a, 0x9e, 0xfb, 0x7f, 0xcb,
    0x98, 0x30, 0x19, 0x49, 0xdb, 0xc6, 0xbf, 0xc5, 0x7b, 0x04, 0x99, 0x6f,
    0x21, 0x3a, 0xe4, 0xc2, 0x81, 0x2e, 0xa2, 0x1e, 0x23, 0xf5, 0x1b, 0x7f,
    0x94, 0xb3, 0x0a, 0x12, 0xe5, 0x4c, 0xde,
};

void Run() {
    const long baseline = allocations;
    const unsigned char* cursor = EcSpki.data();
    LibreSsl3EvpPkey* key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(EcSpki.size()));
    Require(key != nullptr, "the EC SPKI decodes");
    Require(cursor == EcSpki.data() + EcSpki.size(), "the decode consumes the whole SPKI");
    Require(i2d_PUBKEY_nid_postfix(key, nullptr) == static_cast<int>(EcSpki.size()), "the encoded length matches");
    unsigned char* allocated = nullptr;
    Require(i2d_PUBKEY_nid_postfix(key, &allocated) == static_cast<int>(EcSpki.size()), "the allocated length matches");
    Require(allocated != nullptr, "an output is allocated");
    Require(std::memcmp(allocated, EcSpki.data(), EcSpki.size()) == 0, "the re-encoded EC SPKI is byte-identical");
    const unsigned char* secondCursor = allocated;
    LibreSsl3EvpPkey* redecoded = d2i_PUBKEY_nid_postfix(nullptr, &secondCursor, static_cast<std::int64_t>(EcSpki.size()));
    Require(redecoded != nullptr && secondCursor == allocated + EcSpki.size(), "the re-encoded SPKI decodes again");
    Require(i2d_PUBKEY_nid_postfix(redecoded, nullptr) == static_cast<int>(EcSpki.size()), "the redecoded length matches");
    free_nid_postfix(allocated);
    EVP_PKEY_free_nid_disambig1_nid_postfix(redecoded);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    Require(allocations == baseline, "the SPKI fixtures are released");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "EC SPKI tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 EC SPKI golden tests passed");
    return 0;
}
