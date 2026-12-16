#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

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
    std::fprintf(stderr, "LibreSSL3 ASN1_STRING_to_UTF8 check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

template<typename TAction>
void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    RequireThrows<std::invalid_argument>(action, location);
}

bool BytesAre(const unsigned char* text, std::size_t length, const unsigned char* expected, std::size_t expectedLength) {
    if (!text || length != expectedLength) return false;
    for (std::size_t index = 0; index < length; ++index) if (text[index] != expected[index]) return false;
    return text[length] == 0;
}

constexpr int Utf8String = 12;
constexpr int UniversalStringType = 28;
constexpr int BmpString = 30;

void TestUtf8PassThrough() {
    unsigned char text[] = {'h', 0xc3, 0xa9, 'y'};
    Asn1String value{4, Utf8String, text, 0};
    unsigned char* result = nullptr;
    errno = 71;
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &value) == 4);
    Require(errno == 71);
    Require(BytesAre(result, 4, text, 4));
    free_nid_postfix(result);
}

void TestBmpString() {
    const unsigned char text[] = {0x00, 0x41, 0x20, 0xac};
    const unsigned char expected[] = {'A', 0xe2, 0x82, 0xac};
    Asn1String value{4, BmpString, const_cast<unsigned char*>(text), 0};
    unsigned char* result = nullptr;
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &value) == 4);
    Require(BytesAre(result, 4, expected, 4));
    free_nid_postfix(result);
}

void TestUniversalString() {
    const unsigned char text[] = {0x00, 0x01, 0xf6, 0x00};
    const unsigned char expected[] = {0xf0, 0x9f, 0x98, 0x80};
    Asn1String value{4, UniversalStringType, const_cast<unsigned char*>(text), 0};
    unsigned char* result = nullptr;
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &value) == 4);
    Require(BytesAre(result, 4, expected, 4));
    free_nid_postfix(result);
}

void TestTerminatedString() {
    unsigned char text[] = {'o', 'k', 0, 'x'};
    Asn1String value{-1, Utf8String, text, 0};
    unsigned char* result = nullptr;
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &value) == 2);
    Require(BytesAre(result, 2, text, 2));
    free_nid_postfix(result);
}

void TestErrors() {
    unsigned char text[] = {'a'};
    unsigned char* result = nullptr;
    Asn1String unsupported{1, 2, text, 0};
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &unsupported) == -1);
    Require(result == nullptr);
    unsigned char oddBmp[] = {0x00, 0x41, 0x00};
    Asn1String odd{3, BmpString, oddBmp, 0};
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &odd) == -1);
    unsigned char invalidUtf8[] = {0x80};
    Asn1String invalid{1, Utf8String, invalidUtf8, 0};
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &invalid) == -1);
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, nullptr) == -1);
    Asn1String valid{1, Utf8String, text, 0};
    ERR_clear_error_nid_postfix();
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(nullptr, &valid) == -1);
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(nullptr, &unsupported) == -1);
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(nullptr, &odd) == -1);
    Require(ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(nullptr, reinterpret_cast<Asn1String*>(std::uintptr_t{0x10})) == -1);
    Require(ERR_get_error_nid_postfix() == 0);
    Asn1String terminated{-1, Utf8String, nullptr, 0};
    RequireInvalidArgument([&] { ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &terminated); });
    Asn1String missing{3, Utf8String, nullptr, 0};
    RequireInvalidArgument([&] { ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, &missing); });
}

void TestGuestPointers() {
    unsigned char text[] = {'a'};
    Asn1String value{1, Utf8String, text, 0};
    unsigned char* result = nullptr;
    auto* badInput = reinterpret_cast<unsigned char**>(std::uintptr_t{0x10});
    RequireThrows<std::runtime_error>([&] { ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(badInput, &value); });
    auto* badString = reinterpret_cast<Asn1String*>(std::uintptr_t{0x10});
    RequireInvalidArgument([&] { ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&result, badString); });
}

}

int main() {
    InitializeHeap();
    TestUtf8PassThrough();
    TestBmpString();
    TestUniversalString();
    TestTerminatedString();
    TestErrors();
    TestGuestPointers();
    std::puts("LibreSSL3 ASN1_STRING_to_UTF8 tests passed");
}
