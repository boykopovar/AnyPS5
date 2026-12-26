#include "prx/libSceLibreSsl/include/Api.hpp"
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

struct ValueCase {
    std::int64_t value;
    std::array<unsigned char, 9> content;
    std::int32_t length;
};

const ValueCase Cases[] = {
    {0, {0x00}, 1},
    {1, {0x01}, 1},
    {-1, {0x01}, 1},
    {127, {0x7f}, 1},
    {128, {0x80}, 1},
    {-128, {0x80}, 1},
    {-129, {0x81}, 1},
    {255, {0xff}, 1},
    {256, {0x01, 0x00}, 2},
    {32768, {0x80, 0x00}, 2},
    {2147483647, {0x7f, 0xff, 0xff, 0xff}, 4},
    {-2147483648, {0x80, 0x00, 0x00, 0x00}, 4},
    {4294967295LL, {0xff, 0xff, 0xff, 0xff}, 4},
    {4294967296LL, {0x01, 0x00, 0x00, 0x00, 0x00}, 5},
    {281474976710655LL, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, 6},
    {9223372036854775807LL, {0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, 8},
    {-9223372036854775807LL - 1, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 8},
};

void CheckRoundTrip(const ValueCase& test) {
    Asn1String integer{};
    Require(ASN1_INTEGER_set_nid_postfix(&integer, test.value) == 1, "the integer is set");
    Require(integer.type == (test.value < 0 ? 0x102 : 2), "the value carries its integer type and sign flag");
    Require(integer.length == test.length, "the content length is minimal");
    Require(integer.data != nullptr, "the content is allocated");
    Require(std::memcmp(integer.data, test.content.data(), static_cast<std::size_t>(test.length)) == 0,
            "the content is the minimal magnitude encoding");
    Require(ASN1_INTEGER_get_nid_postfix(&integer) == test.value, "the value reads back");
    free_nid_postfix(integer.data);
}

void Run() {
    const long baseline = allocations;
    for (const auto& test : Cases) CheckRoundTrip(test);
    Require(allocations == baseline, "the integer fixtures are released");

    Asn1String negative{};
    Require(ASN1_INTEGER_set_nid_postfix(&negative, -300) == 1, "the magnitude is set");
    Require(negative.type == 0x102, "the sign flag is kept in the type");
    Require(negative.length == 2 && negative.data[0] == 0x01 && negative.data[1] == 0x2c, "the magnitude is 300");
    Require(ASN1_INTEGER_get_nid_postfix(&negative) == -300, "the magnitude reads back as a negative value");
    free_nid_postfix(negative.data);
    Require(allocations == baseline, "the negative fixture is released");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ASN1_INTEGER tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl ASN1_INTEGER value tests passed");
    return 0;
}
