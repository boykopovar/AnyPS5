#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Release(void* block) { std::free(block); }
void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) { return std::calloc(count ? count : 1, bytes ? bytes : 1); }
void* APS5_VABI Reallocate(void* block, std::size_t bytes) { return std::realloc(block, bytes ? bytes : 1); }
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10]{
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 ASN1_STRING_data check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    Require(faulted && errno == 71, location);
}

void TestStringValue() {
    const unsigned char text[]{'a', 'b', 0x2c};
    auto* value = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    Require(value != nullptr);
    value->type = 12;
    Require(ASN1_STRING_set_nid_postfix(value, text, 3) == 1);
    Require(value->data != text);
    errno = 71;
    unsigned char* data = ASN1_STRING_data_nid_disambig1_nid_postfix(value);
    Require(data == value->data);
    Require(errno == 71);
    Require(value->length == 3);
    Require(data[0] == 'a' && data[1] == 'b' && data[2] == 0x2c);
    data[2] = 'c';
    Require(value->data[2] == 'c');
    errno = 71;
    const unsigned char* const constantData = ASN1_STRING_get0_data_nid_postfix(value);
    Require(constantData == value->data);
    Require(errno == 71);
    Require(constantData[0] == 'a' && constantData[1] == 'b' && constantData[2] == 'c');
    ASN1_OCTET_STRING_free_nid_postfix(value);

    Asn1String empty{};
    empty.length = 9;
    Require(ASN1_STRING_data_nid_disambig1_nid_postfix(&empty) == nullptr);
    Require(ASN1_STRING_get0_data_nid_postfix(&empty) == nullptr);
}

void TestGuestPointers() {
    auto* bad = reinterpret_cast<const Asn1String*>(std::uintptr_t{0x10});
    RequireFault([&] { ASN1_STRING_data_nid_disambig1_nid_postfix(nullptr); });
    RequireFault([&] { ASN1_STRING_data_nid_disambig1_nid_postfix(bad); });
    RequireFault([&] { ASN1_STRING_get0_data_nid_postfix(nullptr); });
    RequireFault([&] { ASN1_STRING_get0_data_nid_postfix(bad); });
}

}

int main() {
    InitializeHeap();
    TestStringValue();
    TestGuestPointers();
    std::puts("LibreSSL3 ASN1_STRING_data tests passed");
}
