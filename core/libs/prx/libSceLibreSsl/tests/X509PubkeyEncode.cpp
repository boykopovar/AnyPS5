#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>
#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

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

const std::vector<unsigned char> Expected = {
    0x30, 0x15, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d,
    0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x04, 0x00, 0x01, 0x02, 0x03};

constexpr unsigned char RealSpki[] = {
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

constexpr unsigned char RealPublicKey[] = {
    0x30, 0x81, 0x89, 0x02, 0x81, 0x81, 0x00, 0xe9, 0xcc, 0xa3, 0xa9, 0xee,
    0x70, 0x62, 0x60, 0x02, 0xa0, 0xbe, 0xeb, 0x16, 0x93, 0x39, 0x8f, 0xbc,
    0x8c, 0x1f, 0x4d, 0xb6, 0x5e, 0x1b, 0x84, 0x98, 0xde, 0x7c, 0x3c, 0x71,
    0x9e, 0x80, 0x81, 0x39, 0xb3, 0x6a, 0x66, 0xe0, 0x5f, 0xf8, 0xe5, 0x48,
    0x38, 0x53, 0xbf, 0x5c, 0x83, 0x7b, 0x7d, 0x29, 0x9c, 0x2c, 0xb3, 0x07,
    0xd1, 0x8b, 0x56, 0x8d, 0xf3, 0x63, 0x37, 0x99, 0x66, 0x2e, 0x05, 0x2a,
    0x15, 0x66, 0x5c, 0xe7, 0xde, 0x8b, 0x70, 0xbd, 0x09, 0xc3, 0x9d, 0x09,
    0x92, 0x49, 0xa7, 0xbb, 0x41, 0x85, 0x97, 0xb3, 0x51, 0x11, 0xe1, 0x19,
    0x77, 0xaf, 0xcf, 0xa3, 0x6c, 0x82, 0x51, 0x9d, 0x9f, 0x96, 0xa2, 0x95,
    0xee, 0xe8, 0x1e, 0x15, 0xb9, 0x5f, 0xf9, 0x05, 0xb2, 0x83, 0x1f, 0x61,
    0x1f, 0xf6, 0x14, 0xdb, 0xe5, 0xd3, 0xd5, 0x74, 0x36, 0x53, 0xd5, 0x35,
    0x53, 0xc3, 0x6f, 0x02, 0x03, 0x01, 0x00, 0x01,
};

constexpr unsigned char RealOid[] = {
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01,
};

void Run() {
    const long baseline = allocations;
    unsigned char oid[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
    LibreSslAsn1Object object{};
    object.length = static_cast<int>(sizeof(oid));
    object.data = oid;
    LibreSslAsn1TypeValue parameter{};
    parameter.type = 5;
    LibreSslX509Algor algor{};
    algor.algorithm = &object;
    algor.parameter = &parameter;
    unsigned char bitsValue[] = {0x01, 0x02, 0x03};
    Asn1String bits{};
    bits.length = 3;
    bits.type = 3;
    bits.data = bitsValue;
    LibreSslX509Pubkey key{&algor, &bits, nullptr};

    Require(i2d_X509_PUBKEY_nid_postfix(&key, nullptr) == static_cast<int>(Expected.size()), "encoded length");
    unsigned char* allocated = nullptr;
    Require(i2d_X509_PUBKEY_nid_postfix(&key, &allocated) == static_cast<int>(Expected.size()), "allocated encoding length");
    Require(allocated != nullptr, "allocated encoding");
    Require(std::memcmp(allocated, Expected.data(), Expected.size()) == 0, "allocated encoding matches");
    free_nid_postfix(allocated);
#ifndef _WIN32
    const auto pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapped = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "a mapped output pointer slot");
    auto* outputSlot = static_cast<unsigned char**>(mapped);
    *outputSlot = nullptr;
    Require(mprotect(mapped, pageSize, PROT_READ) == 0, "a read-only output pointer slot");
    bool refused = false;
    try {
        i2d_X509_PUBKEY_nid_postfix(&key, outputSlot);
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused, "an unwritable output pointer throws");
    Require(allocations == baseline, "a failed output pointer publication frees the new output");
    munmap(mapped, pageSize);
#endif

    std::array<unsigned char, 32> buffer{};
    unsigned char* cursor = buffer.data();
    Require(i2d_X509_PUBKEY_nid_postfix(&key, &cursor) == static_cast<int>(Expected.size()), "buffer encoding length");
    Require(cursor == buffer.data() + Expected.size(), "the output pointer advances");
    Require(std::memcmp(buffer.data(), Expected.data(), Expected.size()) == 0, "buffer encoding matches");

    Require(i2d_X509_PUBKEY_nid_postfix(nullptr, nullptr) == 0, "a null key has no encoding");
    LibreSslAsn1Object empty{};
    LibreSslX509Algor emptyAlgor{};
    emptyAlgor.algorithm = &empty;
    LibreSslX509Pubkey emptyKey{&emptyAlgor, &bits, nullptr};
    bool threw = false;
    try {
        i2d_X509_PUBKEY_nid_postfix(&emptyKey, nullptr);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, "an algorithm without an object throws");
    parameter.type = 99;
    threw = false;
    try {
        i2d_X509_PUBKEY_nid_postfix(&key, nullptr);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, "an unsupported parameter throws");
    parameter.type = 5;

    LibreSslAsn1TypeValue integerParameter{};
    integerParameter.type = 2;
    unsigned char integerBytes[] = {0x80};
    Asn1String integerValue{1, 2, integerBytes, 0};
    integerParameter.value.pointer = &integerValue;
    algor.parameter = &integerParameter;
    const std::vector<unsigned char> expectedInteger = {
        0x30, 0x17, 0x30, 0x0f, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d,
        0x01, 0x01, 0x01, 0x02, 0x02, 0x00, 0x80, 0x03, 0x04, 0x00, 0x01, 0x02, 0x03};
    std::array<unsigned char, 32> integerBuffer{};
    unsigned char* integerCursor = integerBuffer.data();
    Require(i2d_X509_PUBKEY_nid_postfix(&key, &integerCursor) == static_cast<int>(expectedInteger.size()),
            "an integer parameter is encoded");
    Require(std::memcmp(integerBuffer.data(), expectedInteger.data(), expectedInteger.size()) == 0,
            "an integer parameter keeps its sign byte");

    LibreSslAsn1TypeValue booleanParameter{};
    booleanParameter.type = 1;
    booleanParameter.value.pointer = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    algor.parameter = &booleanParameter;
    const std::vector<unsigned char> expectedBoolean = {
        0x30, 0x13, 0x30, 0x0b, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d,
        0x01, 0x01, 0x01, 0x03, 0x04, 0x00, 0x01, 0x02, 0x03};
    std::array<unsigned char, 32> booleanBuffer{};
    unsigned char* booleanCursor = booleanBuffer.data();
    Require(i2d_X509_PUBKEY_nid_postfix(&key, &booleanCursor) == static_cast<int>(expectedBoolean.size()),
            "an absent boolean parameter is omitted");
    Require(std::memcmp(booleanBuffer.data(), expectedBoolean.data(), expectedBoolean.size()) == 0,
            "the omitted boolean changes the DER");
    booleanParameter.value.pointer = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    algor.parameter = &booleanParameter;
    const std::vector<unsigned char> expectedBooleanTrue = {
        0x30, 0x16, 0x30, 0x0e, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d,
        0x01, 0x01, 0x01, 0x01, 0x01, 0xff, 0x03, 0x04, 0x00, 0x01, 0x02, 0x03};
    std::array<unsigned char, 32> booleanTrueBuffer{};
    unsigned char* booleanTrueCursor = booleanTrueBuffer.data();
    Require(i2d_X509_PUBKEY_nid_postfix(&key, &booleanTrueCursor) == static_cast<int>(expectedBooleanTrue.size()),
            "a present boolean parameter is encoded");
    Require(std::memcmp(booleanTrueBuffer.data(), expectedBooleanTrue.data(), expectedBooleanTrue.size()) == 0,
            "a present boolean true is encoded as 0xff");
    algor.parameter = &parameter;
    const auto encoded = [](const LibreSslX509Pubkey& value) {
        std::array<unsigned char, 64> output{};
        unsigned char* next = output.data();
        const int length = i2d_X509_PUBKEY_nid_postfix(&value, &next);
        return std::vector<unsigned char>(output.data(), output.data() + length);
    };
    const auto endsWith = [](const std::vector<unsigned char>& der, const std::vector<unsigned char>& tail) {
        return der.size() >= tail.size() && std::memcmp(der.data() + der.size() - tail.size(), tail.data(), tail.size()) == 0;
    };
    unsigned char alignedValue[] = {0x01, 0x02, 0x03};
    Asn1String aligned{3, 3, alignedValue, 0x08};
    Require(encoded({&algor, &aligned, nullptr}) == Expected, "the unused-bit flag with no unused bits is octet aligned");
    unsigned char discardedValue[] = {0x01, 0x02, 0x03};
    Asn1String discarded{3, 3, discardedValue, 0x08 | 1};
    Require(endsWith(encoded({&algor, &discarded, nullptr}), {0x03, 0x04, 0x01, 0x01, 0x02, 0x02}),
            "discarded bits are masked");
    unsigned char trailingValue[] = {0x80, 0x00};
    Asn1String trailing{2, 3, trailingValue, 0};
    Require(endsWith(encoded({&algor, &trailing, nullptr}), {0x03, 0x02, 0x07, 0x80}), "trailing zeros stay trimmed");
    unsigned char negativeByte[] = {0x01};
    Asn1String negativeValue{1, 0x102, negativeByte, 0};
    LibreSslAsn1TypeValue negativeParameter{};
    negativeParameter.type = 0x102;
    negativeParameter.value.pointer = &negativeValue;
    LibreSslX509Algor negativeAlgor{};
    negativeAlgor.algorithm = &object;
    negativeAlgor.parameter = &negativeParameter;
    Require(endsWith(encoded({&negativeAlgor, &bits, nullptr}), {0x02, 0x01, 0xff, 0x03, 0x04, 0x00, 0x01, 0x02, 0x03}),
            "a negative integer parameter is encoded in two's complement");
    unsigned char paddedValue[] = {0x01, 0x02, 0xfc};
    Asn1String padded{3, 3, paddedValue, 0x08 | 2};
    LibreSslX509Pubkey paddedKey{&algor, &padded, nullptr};
    Require(i2d_X509_PUBKEY_nid_postfix(&paddedKey, nullptr) == static_cast<int>(Expected.size()),
            "zeroed discarded bits keep the DER length");
    Require(allocations == baseline, "the heap returns to its baseline");
}

void CheckRealKey() {
    LibreSslAsn1Object object{};
    object.length = static_cast<int>(sizeof(RealOid));
    object.data = const_cast<unsigned char*>(RealOid);
    LibreSslAsn1TypeValue parameter{};
    parameter.type = 5;
    LibreSslX509Algor algor{};
    algor.algorithm = &object;
    algor.parameter = &parameter;
    Asn1String bits{};
    bits.length = static_cast<int>(sizeof(RealPublicKey));
    bits.type = 3;
    bits.data = const_cast<unsigned char*>(RealPublicKey);
    LibreSslX509Pubkey key{&algor, &bits, nullptr};

    Require(i2d_X509_PUBKEY_nid_postfix(&key, nullptr) == static_cast<int>(sizeof(RealSpki)), "real key length");
    std::array<unsigned char, 256> buffer{};
    unsigned char* cursor = buffer.data();
    Require(i2d_X509_PUBKEY_nid_postfix(&key, &cursor) == static_cast<int>(sizeof(RealSpki)), "real key encoding length");
    Require(std::memcmp(buffer.data(), RealSpki, sizeof(RealSpki)) == 0, "the SPKI matches the key's own encoding");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
        CheckRealKey();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "i2d_X509_PUBKEY threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl i2d_X509_PUBKEY tests passed");
    return 0;
}
