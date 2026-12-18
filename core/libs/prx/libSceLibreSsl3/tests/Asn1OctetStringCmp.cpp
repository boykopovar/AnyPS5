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

Asn1String String(std::int32_t type, unsigned char* data, std::int32_t length) {
    Asn1String value{};
    value.type = type;
    value.data = data;
    value.length = length;
    return value;
}

void Run() {
    const long baseline = allocations;

    {
        unsigned char first[] = {0x01, 0x02, 0x03};
        unsigned char second[] = {0x01, 0x02, 0x03};
        const Asn1String left = String(4, first, 3);
        const Asn1String right = String(4, second, 3);
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) == 0, "equal strings compare equal");
    }

    {
        unsigned char first[] = {0x01, 0x02, 0x03, 0x04};
        unsigned char second[] = {0x01, 0x02, 0x03};
        const Asn1String left = String(4, first, 4);
        const Asn1String right = String(4, second, 3);
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) == 1, "a longer first string compares greater");
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&right, &left) == -1, "a shorter first string compares less");
    }

    {
        unsigned char first[] = {0x01, 0x00};
        unsigned char second[] = {0x00, 0xff};
        const Asn1String left = String(4, first, 2);
        const Asn1String right = String(4, second, 2);
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) > 0, "a greater first byte compares greater");
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&right, &left) < 0, "a smaller first byte compares less");
    }

    {
        unsigned char first[] = {0x01, 0x02};
        unsigned char second[] = {0x01, 0x03};
        const Asn1String left = String(4, first, 2);
        const Asn1String right = String(4, second, 2);
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) < 0, "a later differing byte decides the order");
    }

    {
        unsigned char data[] = {0x01, 0x02};
        const Asn1String left = String(3, data, 2);
        const Asn1String right = String(4, data, 2);
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) < 0, "the type breaks a content tie");
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&right, &left) > 0, "the type breaks a content tie in reverse");
    }

    {
        std::array<unsigned char, 128> first{};
        std::array<unsigned char, 128> second{};
        std::memset(first.data(), 0x5a, first.size());
        std::memset(second.data(), 0x5a, second.size());
        const Asn1String left = String(4, first.data(), static_cast<std::int32_t>(first.size()));
        const Asn1String right = String(4, second.data(), static_cast<std::int32_t>(second.size()));
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) == 0, "long equal strings compare equal");
        second[100] = 0x5b;
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) < 0, "a late differing byte decides the order");
        first[100] = 0x5c;
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&left, &right) > 0, "a late greater byte decides the order");
    }

    {
        unsigned char data[] = {0x01};
        const Asn1String value = String(4, data, 1);
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(nullptr, &value) == -1, "a null first string compares less");
        Require(ASN1_OCTET_STRING_cmp_nid_postfix(&value, nullptr) == -1, "a null second string compares less");
    }

    Require(allocations == baseline, "the comparison checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ASN1_OCTET_STRING_cmp tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 ASN1_OCTET_STRING_cmp tests passed");
    return 0;
}
