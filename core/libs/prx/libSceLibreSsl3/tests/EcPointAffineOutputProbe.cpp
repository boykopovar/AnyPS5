#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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

bool ThrowsNotImplemented(EcGroup* group, EcPoint* point, LibreSsl3Bignum* x, LibreSsl3Bignum* y) {
    try {
        EC_POINT_get_affine_coordinates_GFp_nid_postfix(group, point, x, y, nullptr);
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("not implemented") != std::string::npos;
    }
    return false;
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
    Require(ThrowsNotImplemented(group, point, reinterpret_cast<LibreSsl3Bignum*>(guard), nullptr));
    Require(ThrowsNotImplemented(group, point, nullptr, reinterpret_cast<LibreSsl3Bignum*>(guard)));
    ReleasePage(guard);

    unsigned char* recordPage = ReservePage(true);
    auto* record = reinterpret_cast<LibreSsl3Bignum*>(recordPage);
    unsigned char* limbGuard = ReservePage(false);
    record->data = reinterpret_cast<std::uint64_t*>(limbGuard);
    record->top = 1;
    record->capacity = 4;
    record->negative = 0;
    record->flags = 0;
    Require(ThrowsNotImplemented(group, point, record, nullptr));
    record->capacity = 0;
    Require(ThrowsNotImplemented(group, point, nullptr, record));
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
