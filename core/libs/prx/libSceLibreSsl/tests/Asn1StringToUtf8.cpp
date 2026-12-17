#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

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

struct Case {
    int type;
    std::vector<unsigned char> input;
    std::vector<unsigned char> expected;
};

std::vector<Case> Cases() {
    return {
        {12, {'a', 'b', 'c'}, {'a', 'b', 'c'}},
        {12, {0xc3, 0xa9}, {0xc3, 0xa9}},
        {22, {'a', 'b', 'c'}, {'a', 'b', 'c'}},
        {19, {'H', 'i', ' ', '1'}, {'H', 'i', ' ', '1'}},
        {20, {0xe9}, {0xc3, 0xa9}},
        {30, {0x00, 0x68, 0x00, 0x69}, {'h', 'i'}},
        {30, {0x00, 0xe9}, {0xc3, 0xa9}},
        {30, {0x20, 0xac}, {0xe2, 0x82, 0xac}},
        {28, {0x00, 0x01, 0xf6, 0x00}, {0xf0, 0x9f, 0x98, 0x80}},
        {28, {0x00, 0x00, 0x00, 0x41}, {'A'}},
    };
}

void Run() {
    const long baseline = allocations;

    for (const Case& entry : Cases()) {
        Asn1String value{};
        value.type = entry.type;
        value.length = static_cast<int>(entry.input.size());
        value.data = const_cast<unsigned char*>(entry.input.data());
        unsigned char* output = nullptr;
        const int length = ASN1_STRING_to_UTF8_nid_postfix(&output, &value);
        Require(length == static_cast<int>(entry.expected.size()), "the conversion returns the UTF-8 length");
        Require(output != nullptr, "the conversion allocates an output");
        Require(std::memcmp(output, entry.expected.data(), entry.expected.size()) == 0, "the UTF-8 bytes match");
        Require(output[length] == 0, "the output is null terminated");
        free_nid_postfix(output);
        Require(allocations == baseline, "the conversion is released");
    }

    {
        Asn1String oddBmp{};
        unsigned char bytes[] = {0x00, 0x68, 0x00};
        oddBmp.type = 30;
        oddBmp.length = 3;
        oddBmp.data = bytes;
        unsigned char* output = nullptr;
        Require(ASN1_STRING_to_UTF8_nid_postfix(&output, &oddBmp) == -1, "an odd BMPString length is refused");
    }
    {
        Asn1String badUniversal{};
        unsigned char bytes[] = {0x00, 0x00, 0x01};
        badUniversal.type = 28;
        badUniversal.length = 3;
        badUniversal.data = bytes;
        unsigned char* output = nullptr;
        Require(ASN1_STRING_to_UTF8_nid_postfix(&output, &badUniversal) == -1, "a short UniversalString is refused");
    }
    {
        Asn1String unsupported{};
        unsigned char bytes[] = {0x01};
        unsupported.type = 2;
        unsupported.length = 1;
        unsupported.data = bytes;
        unsigned char* output = nullptr;
        Require(ASN1_STRING_to_UTF8_nid_postfix(&output, &unsupported) == -1, "an unsupported type is refused");
    }
    Require(ASN1_STRING_to_UTF8_nid_postfix(nullptr, nullptr) == -1, "a null value is refused");

    {
        Asn1String value{};
        unsigned char bytes[] = {'a'};
        value.type = 12;
        value.length = 1;
        value.data = bytes;
        bool threw = false;
        try {
            ASN1_STRING_to_UTF8_nid_postfix(nullptr, &value);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw, "a null output throws");
    }

    Require(allocations == baseline, "the checks leave the heap at its baseline");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ASN1_STRING_to_UTF8 tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl ASN1_STRING_to_UTF8 tests passed");
    return 0;
}
